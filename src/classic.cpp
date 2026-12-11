// CLEO 4's own opcodes (CLEO_CALL, labels, memory, strings, text, ini files) for PC scripts. Addresses are 0AC6/0DD0
// labels or handles from opcodes that give pointers; a plain number is a PC address and is refused. Windows DLLs and
// calls to PC functions (0AA2-0AA8) have nothing to reach on Android: they report failure and skip their arguments.
#include "cleo_api.h"
#include "utils.h"
#include "strutils.h"
#include "xdl.h"
#include <map>
#include <algorithm>
#include <cctype>

namespace cleo
{
	const uint32_t SCRIPT_NAME = 0x10, SCRIPT_BASE_IP = 0x18, SCRIPT_LOCALS = 0x6C, SCRIPT_COND = 0x115, SCRIPT_NOT_FLAG = 0x122;
	const int kLocals = 40;	// mobile scripts have 40 locals; the two timers follow at index 40 and 41

	ptr *pActiveScripts;
	void (*AddMessageJumpQ)(const char *key, uint16_t *text, uint32_t time, uint16_t flag, bool brief);
	void (*SetHelpMessage)(const char *key, uint16_t *text, bool quick, bool permanent, bool brief, uint32_t);

	// A script value as an address: a label or a handle; a PC address would crash, so it gives NULL
	ptr Address(int32_t value)
	{
		uint32_t tag = uint32_t(value) & 0xC0000000;
		if (tag == 0xC0000000 || tag == 0x80000000) return cast<ptr>(FromHandle(uint32_t(value)));
		if (value) utils::log("CLEO: address 0x%08X is not a label or handle; ignored", uint32_t(value));
		return NULL;
	}

	struct Frame { ptr ret; bool invert; int32_t locals[kLocals]; };
	std::map<Thread, std::vector<Frame>> frames;

	// 0AB1: label, argument count, the arguments, then the variables for 0AB2's values, ended by 0
	OpcodeResult CLEO_CALL(Thread t)
	{
		int32_t label = GetInt(t), count = GetInt(t);
		int32_t args[kLocals] = {};
		for (int i = 0; i < count; i++)
		{
			int32_t v = GetInt(t);
			if (i < kLocals) args[i] = v;
		}
		Frame f;
		f.ret = Ip(t);
		f.invert = *cast<uint8_t *>(t + SCRIPT_NOT_FLAG) != 0;
		*cast<uint8_t *>(t + SCRIPT_NOT_FLAG) = 0;
		int32_t *locals = cast<int32_t *>(t + SCRIPT_LOCALS);
		memcpy(f.locals, locals, sizeof(f.locals));
		frames[t].push_back(f);
		memcpy(locals, args, sizeof(int32_t) * std::min(count, kLocals));
		ptr base = *cast<ptr *>(t + SCRIPT_BASE_IP);
		Ip(t) = label < 0 ? base - label : base + label;
		return OR_CONTINUE;
	}

	// 0AB2: the values go to the caller's variables; a 8AB1 call inverts the function's condition result
	OpcodeResult CLEO_RETURN(Thread t)
	{
		int32_t count = GetInt(t);
		std::vector<int32_t> values;
		while (*Ip(t)) values.push_back(GetInt(t));
		Ip(t)++;
		auto it = frames.find(t);
		if (it == frames.end() || it->second.empty())
		{
			utils::log("CLEO: 0AB2 without 0AB1");
			return OR_CONTINUE;
		}
		Frame f = it->second.back();
		it->second.pop_back();
		memcpy(cast<int32_t *>(t + SCRIPT_LOCALS), f.locals, sizeof(f.locals));
		Ip(t) = f.ret;
		for (size_t i = 0; *Ip(t); i++)
		{
			int32_t *v = GetVarPointer(t);
			if (i < values.size() && int32_t(i) < count) *v = values[i];
		}
		Ip(t)++;
		if (f.invert) *cast<uint8_t *>(t + SCRIPT_COND) ^= 1;
		return OR_CONTINUE;
	}

	OpcodeResult GET_LABEL_POINTER(Thread t)	// 0AC6
	{
		int32_t label = GetInt(t);
		ptr base = *cast<ptr *>(t + SCRIPT_BASE_IP);
		SetInt(t, int32_t(LabelHandle(label < 0 ? base - label : base + label)));
		return OR_CONTINUE;
	}

	OpcodeResult WRITE_MEMORY(Thread t)		// 0A8C; more than 4 bytes fills them with the value's low byte
	{
		ptr p = Address(GetInt(t));
		int32_t size = GetInt(t), value = GetInt(t);
		GetInt(t);	// virtual protect
		if (!p || size <= 0) return OR_CONTINUE;
		if (size <= 4) memcpy(p, &value, size_t(size));
		else memset(p, value & 0xFF, size_t(size));
		return OR_CONTINUE;
	}

	OpcodeResult READ_MEMORY(Thread t)		// 0A8D
	{
		ptr p = Address(GetInt(t));
		int32_t size = std::min(GetInt(t), 4);
		GetInt(t);
		int32_t value = 0;
		if (p && size > 0) memcpy(&value, p, size_t(size));
		SetInt(t, value);
		return OR_CONTINUE;
	}

	// printf with the script's arguments, ended by 0: %s takes a string or a string's handle
	std::string Format(Thread t, const char *fmt)
	{
		std::string out;
		char spec[32], piece[512], sbuf[512];
		for (const char *p = fmt; *p; p++)
		{
			if (*p != '%') { out += *p; continue; }
			if (p[1] == '%') { out += '%'; p++; continue; }
			size_t n = 0;
			spec[n++] = *p++;
			while (*p && strchr("-+ #0123456789.lh", *p) && n < sizeof(spec) - 2) spec[n++] = *p++;
			if (!*p) break;
			char c = *p;
			spec[n++] = c; spec[n] = 0;
			if (!*Ip(t)) { out += spec; continue; }
			if (c == 's') snprintf(piece, sizeof(piece), spec, ReadStringPointer(t, sbuf, sizeof(sbuf)));
			else if (strchr("fFeEgGaA", c)) snprintf(piece, sizeof(piece), spec, double(GetFloat(t)));
			else
			{
				std::string s;	// without l and h: script values are 32-bit
				for (const char *q = spec; *q; q++) if (*q != 'l' && *q != 'h') s += *q;
				snprintf(piece, sizeof(piece), s.c_str(), GetInt(t));
			}
			out += piece;
		}
		SkipVarArgs(t);
		return out;
	}

	OpcodeResult STRING_FORMAT(Thread t)		// 0AD3
	{
		uint8_t type = OperandType(t);
		size_t room = type == 0x0A || type == 0x0B || type == 0x0C || type == 0x0D ? 8 :
					  type >= 0x10 && type <= 0x13 ? 16 : 0;
		char *dst = room ? cast<char *>(GetVarPointer(t)) : cast<char *>(Address(GetInt(t)));
		char fbuf[512];
		std::string s = Format(t, ReadStringPointer(t, fbuf, sizeof(fbuf)));
		if (!dst) return OR_CONTINUE;
		if (room) strncpy(dst, s.c_str(), room);
		else strcpy(dst, s.c_str());
		return OR_CONTINUE;
	}

	// Game text is 16-bit; the messages keep the pointer, so each print gets a buffer that lives on
	uint16_t *Wide(const std::string &s)
	{
		static uint16_t ring[16][512];
		static int next;
		uint16_t *w = ring[next++ & 15];
		size_t i = 0;
		for (; i < s.size() && i < 511; i++) w[i] = uint8_t(s[i]);
		w[i] = 0;
		return w;
	}

	OpcodeResult PRINT_HELP_FORMATTED(Thread t)	// 0ACE
	{
		char fbuf[512];
		std::string s = Format(t, ReadStringPointer(t, fbuf, sizeof(fbuf)));
		if (SetHelpMessage) SetHelpMessage(NULL, Wide(s), false, false, false, 0);
		return OR_CONTINUE;
	}

	OpcodeResult PRINT_FORMATTED(Thread t)	// 0AD0
	{
		char fbuf[512];
		const char *fmt = ReadStringPointer(t, fbuf, sizeof(fbuf));
		std::string f = fmt;
		uint32_t time = uint32_t(GetInt(t));
		std::string s = Format(t, f.c_str());
		if (AddMessageJumpQ) AddMessageJumpQ(NULL, Wide(s), time, 0, false);
		return OR_CONTINUE;
	}

	OpcodeResult GET_TEXT_LABEL_STRING(Thread t)	// 0ADE: an integer variable gets a handle to the text
	{
		char key[16];
		ReadString(t, key, sizeof(key));
		static char ring[8][1024];
		static int next;
		char *s = ring[next++ & 7];
		s[0] = 0;
		if (uint16_t *w = GxtText(key))
		{
			size_t i = 0;
			for (; w[i] && i < 1023; i++) s[i] = char(w[i]);
			s[i] = 0;
		}
		uint8_t type = OperandType(t);
		if (type == 0x02 || type == 0x03 || type == 0x07 || type == 0x08) SetInt(t, int32_t(ToHandle(s)));
		else WriteString(t, s);
		return OR_CONTINUE;
	}

	OpcodeResult ADD_TEXT_LABEL(Thread t)		// 0ADF
	{
		char key[16], buf[1024];
		ReadString(t, key, sizeof(key));
		AddGxt(key, ReadStringPointer(t, buf, sizeof(buf)));
		return OR_CONTINUE;
	}

	OpcodeResult REMOVE_TEXT_LABEL(Thread t)	// 0AE0
	{
		char key[16];
		RemoveGxt(ReadString(t, key, sizeof(key)));
		return OR_CONTINUE;
	}

	OpcodeResult TEST_CHEAT(Thread t)			// 0ADC: no keyboard to type a cheat on
	{
		char buf[32];
		ReadString(t, buf, sizeof(buf));
		SetCondition(t, false);
		return OR_CONTINUE;
	}

	OpcodeResult GET_SCRIPT_STRUCT_NAMED(Thread t)	// 0AAA
	{
		char name[16];
		ReadString(t, name, sizeof(name));
		ptr found = NULL;
		for (ptr s = pActiveScripts ? *pActiveScripts : NULL; s && !found; s = *cast<ptr *>(s))
			if (!strncasecmp(cast<const char *>(s + SCRIPT_NAME), name, 8)) found = s;
		SetInt(t, int32_t(ToHandle(found)));
		return OR_CONTINUE;
	}

	OpcodeResult LOAD_DYNAMIC_LIBRARY(Thread t)	// 0AA2
	{
		char buf[256];
		ReadString(t, buf, sizeof(buf));
		SetInt(t, 0);
		SetCondition(t, false);
		return OR_CONTINUE;
	}

	OpcodeResult GET_DYNAMIC_LIBRARY_PROCEDURE(Thread t)	// 0AA4
	{
		char buf[256];
		ReadString(t, buf, sizeof(buf));
		GetInt(t);
		SetInt(t, 0);
		SetCondition(t, false);
		return OR_CONTINUE;
	}

	OpcodeResult CALL_FUNCTION(Thread t)	// 0AA5, 0AA7, 0AA8: a PC function; the result variable keeps its value
	{
		utils::log("CLEO: a call to PC address 0x%08X skipped", uint32_t(GetInt(t)));
		SkipVarArgs(t);
		return OR_CONTINUE;
	}

	// Ini files, as GetPrivateProfileString reads them; "cleo\x.ini" is x.ini in this plugin's folder
	bool IniRead(Thread t, std::string &value)
	{
		char pbuf[256], sbuf[128], kbuf[128];
		std::string path = ReadStringPointer(t, pbuf, sizeof(pbuf));
		std::string section = ReadStringPointer(t, sbuf, sizeof(sbuf));
		std::string key = ReadStringPointer(t, kbuf, sizeof(kbuf));
		std::replace(path.begin(), path.end(), '\\', '/');
		if (!strncasecmp(path.c_str(), "cleo/", 5)) path.erase(0, 5);
		FILE *f = fopen((StorageDir() + path).c_str(), "rb");
		if (!f) return false;
		auto trim = [](std::string s) {
			size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
			return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
		};
		char line[1024];
		bool in = false, found = false;
		while (fgets(line, sizeof(line), f))
		{
			std::string l = trim(line);
			if (l.empty() || l[0] == ';') continue;
			if (l[0] == '[')
			{
				size_t e = l.find(']');
				in = e != std::string::npos && !strcasecmp(trim(l.substr(1, e - 1)).c_str(), trim(section).c_str());
				continue;
			}
			size_t eq = l.find('=');
			if (!in || eq == std::string::npos || strcasecmp(trim(l.substr(0, eq)).c_str(), trim(key).c_str())) continue;
			value = trim(l.substr(eq + 1));
			if (value.size() >= 2 && (value[0] == '"' || value[0] == '\'') && value.back() == value[0])
				value = value.substr(1, value.size() - 2);
			found = true;
			break;
		}
		fclose(f);
		return found;
	}

	OpcodeResult READ_INT_FROM_INI_FILE(Thread t)	// 0AF0
	{
		std::string v;
		bool ok = IniRead(t, v);
		const char *s = v.c_str();
		while (*s == ' ' || *s == '\t') s++;
		bool hex = s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
		int32_t *var = GetVarPointer(t);
		if (ok) *var = int32_t(strtol(s, NULL, hex ? 16 : 10));
		SetCondition(t, ok);
		return OR_CONTINUE;
	}

	OpcodeResult READ_FLOAT_FROM_INI_FILE(Thread t)	// 0AF2
	{
		std::string v;
		bool ok = IniRead(t, v);
		float *var = cast<float *>(GetVarPointer(t));
		if (ok) *var = strtof(v.c_str(), NULL);
		SetCondition(t, ok);
		return OR_CONTINUE;
	}

	OpcodeResult READ_STRING_FROM_INI_FILE(Thread t)	// 0AF4
	{
		std::string v;
		bool ok = IniRead(t, v);
		if (ok) WriteString(t, v.c_str());
		else SkipParams(t, 1);
		SetCondition(t, ok);
		return OR_CONTINUE;
	}

	OpcodeResult STRING_CMP(Thread t)	// 0D49 (NewOpcodes): the variable gets strcmp's result; true when they're the same
	{
		char a[512], b[512];
		std::string sa = ReadStringPointer(t, a, sizeof(a));
		int r = strcmp(sa.c_str(), ReadStringPointer(t, b, sizeof(b)));
		SetInt(t, r);
		SetCondition(t, r == 0);
		return OR_CONTINUE;
	}

	void ForgetScriptCalls(Thread t) { frames.erase(t); }
	void ResetClassic() { frames.clear(); }

	void RegisterClassic(void *game)
	{
		pActiveScripts = cast<ptr *>(xdl_sym(game, "_ZN11CTheScripts14pActiveScriptsE", NULL));
		AddMessageJumpQ = cast<decltype(AddMessageJumpQ)>(xdl_sym(game, "_ZN9CMessages15AddMessageJumpQEPKcPsjtb", NULL));
		SetHelpMessage = cast<decltype(SetHelpMessage)>(xdl_sym(game, "_ZN4CHud14SetHelpMessageEPKcPsbbbj", NULL));
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0AB1, CLEO_CALL }, { 0x0AB2, CLEO_RETURN }, { 0x0AC6, GET_LABEL_POINTER },
			{ 0x0A8C, WRITE_MEMORY }, { 0x0A8D, READ_MEMORY }, { 0x0AD3, STRING_FORMAT },
			{ 0x0ACE, PRINT_HELP_FORMATTED }, { 0x0AD0, PRINT_FORMATTED }, { 0x0ADE, GET_TEXT_LABEL_STRING },
			{ 0x0ADF, ADD_TEXT_LABEL }, { 0x0AE0, REMOVE_TEXT_LABEL }, { 0x0ADC, TEST_CHEAT },
			{ 0x0AAA, GET_SCRIPT_STRUCT_NAMED }, { 0x0AA2, LOAD_DYNAMIC_LIBRARY },
			{ 0x0AA4, GET_DYNAMIC_LIBRARY_PROCEDURE }, { 0x0AA5, CALL_FUNCTION }, { 0x0AA7, CALL_FUNCTION },
			{ 0x0AA8, CALL_FUNCTION }, { 0x0AF0, READ_INT_FROM_INI_FILE }, { 0x0AF2, READ_FLOAT_FROM_INI_FILE },
			{ 0x0AF4, READ_STRING_FROM_INI_FILE }, { 0x0D49, STRING_CMP } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		utils::log("CLEO 4 opcodes: on");
	}
}

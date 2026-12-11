// CLEO 4's own opcodes (labels, memory, strings, text, ini files; CLEO_CALL is CLEO 5's, in cleo5.cpp) for PC scripts. Addresses are 0AC6/0DD0
// labels, handles from opcodes that give pointers, or PC addresses that pcmem.cpp finds 2.11's match of. Windows DLLs
// (0AA2-0AA4) have nothing to reach on Android: they report failure.
#include "cleo_api.h"
#include "utils.h"
#include "strutils.h"
#include "xdl.h"
#include <algorithm>
#include <cctype>

namespace cleo
{
	const uint32_t SCRIPT_NAME = 0x10, SCRIPT_BASE_IP = 0x18;

	ptr *pActiveScripts;

	ptr Address(int32_t value);	// pcmem.cpp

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


	// Ini files, as GetPrivateProfileString reads them; "cleo\x.ini" is x.ini in this plugin's folder
	bool IniRead(Thread t, std::string &value);	// cleo5.cpp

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

	void ResetClassic() { ResetClassic5(); ResetAudio(); }

	void RegisterClassic(void *game)
	{
		pActiveScripts = cast<ptr *>(xdl_sym(game, "_ZN11CTheScripts14pActiveScriptsE", NULL));
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0AC6, GET_LABEL_POINTER },
			{ 0x0A8C, WRITE_MEMORY }, { 0x0A8D, READ_MEMORY }, { 0x0AD3, STRING_FORMAT },
			{ 0x0ADE, GET_TEXT_LABEL_STRING },
			{ 0x0ADF, ADD_TEXT_LABEL }, { 0x0AE0, REMOVE_TEXT_LABEL }, { 0x0ADC, TEST_CHEAT },
			{ 0x0AAA, GET_SCRIPT_STRUCT_NAMED }, { 0x0AA2, LOAD_DYNAMIC_LIBRARY },
			{ 0x0AA4, GET_DYNAMIC_LIBRARY_PROCEDURE }, { 0x0AF0, READ_INT_FROM_INI_FILE }, { 0x0AF2, READ_FLOAT_FROM_INI_FILE },
			{ 0x0AF4, READ_STRING_FROM_INI_FILE }, { 0x0D49, STRING_CMP } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		utils::log("CLEO 4 opcodes: on");
	}
}

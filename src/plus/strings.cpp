// CLEO+ Misc.cpp, the opcodes that need no game structure: strings, seeded random numbers, the frame counter and the
// local time. A string written in place (COPY_STRING, SET_STRING_UPPER and the rest) is a buffer's handle (0AC8) or
// a string variable.
#include "plus.h"
#include <ctime>
#include <sys/time.h>

namespace cleo::plus
{
	uint32_t *frameCounter;

	// The first character of a one-character string parameter
	char ReadChar(Thread t)
	{
		char buf[8];
		return ReadStringPointer(t, buf, sizeof(buf))[0];
	}

	// A writable string: an integer parameter is a buffer's handle, a string variable its own storage
	char *WritableString(Thread t)
	{
		uint8_t type = OperandType(t);
		if (type >= 1 && type <= 8) return cast<char *>(FromHandle(uint32_t(GetInt(t))));
		return cast<char *>(GetVarPointer(t));
	}

	OpcodeResult FRAME_MOD(Thread t)
	{
		int frame = GetInt(t);
		SetCondition(t, frame != 0 && *frameCounter % uint32_t(frame) == 0);
		return OR_CONTINUE;
	}

	OpcodeResult RANDOM_PERCENT(Thread t)
	{
		int percent = GetInt(t);
		SetCondition(t, rand() % 101 < percent);
		return OR_CONTINUE;
	}

	OpcodeResult GET_STRING_LENGTH(Thread t)
	{
		char buf[128];
		int len = int(strnlen(ReadStringPointer(t, buf, sizeof(buf)), 128));
		SetInt(t, len);
		SetCondition(t, len > 0);
		return OR_CONTINUE;
	}

	OpcodeResult COPY_STRING(Thread t)
	{
		char buf[128];
		const char *s = ReadStringPointer(t, buf, sizeof(buf));
		size_t size = strnlen(s, 128);
		std::string copy(s, size);		// the destination may be the source
		if (char *dst = WritableString(t)) { memcpy(dst, copy.data(), size); dst[size] = 0; }
		return OR_CONTINUE;
	}

	OpcodeResult GET_LOCAL_TIME(Thread t)
	{
		timeval tv;
		gettimeofday(&tv, NULL);
		tm local;
		localtime_r(&tv.tv_sec, &local);
		int values[8] = { local.tm_year + 1900, local.tm_mon + 1, local.tm_wday, local.tm_mday, local.tm_hour,
						  local.tm_min, local.tm_sec, int(tv.tv_usec / 1000) };
		for (int v : values) SetInt(t, v);
		return OR_CONTINUE;
	}

	OpcodeResult IS_STRING_EQUAL(Thread t)
	{
		char a[128], b[128];
		std::string sa = ReadStringPointer(t, a, sizeof(a)), sb = ReadStringPointer(t, b, sizeof(b));
		int maxSize = GetInt(t), caseSensitive = GetInt(t);
		char ignore = ReadChar(t);
		if (!caseSensitive)
		{
			for (char &c : sa) c = char(toupper(c));
			for (char &c : sb) c = char(toupper(c));
		}
		bool equal = true;
		for (int i = 0; i < maxSize && i < int(sa.size()) && i < int(sb.size()); i++)
			if (sa[i] != ignore && sb[i] != ignore && sa[i] != sb[i]) { equal = false; break; }
		SetCondition(t, equal);
		return OR_CONTINUE;
	}

	OpcodeResult IS_STRING_COMMENT(Thread t)
	{
		char buf[128];
		const char *s = ReadStringPointer(t, buf, sizeof(buf));
		while (*s == ' ') s++;
		SetCondition(t, *s == '#' || *s == ';' || (s[0] == '/' && s[1] == '/'));
		return OR_CONTINUE;
	}

	// The PC game's C library generator (MSVC's rand), so a seed gives the PC's numbers; the game's own isn't touched
	struct SeededRand
	{
		uint32_t state;
		int Next() { state = state * 214013u + 2531011u; return int((state >> 16) & 0x7FFF); }
	};
	const float kRandMax = 32767.0f;

	OpcodeResult GENERATE_RANDOM_INT_IN_RANGE_WITH_SEED(Thread t)
	{
		SeededRand r{ uint32_t(GetInt(t)) };
		int lo = GetInt(t), hi = GetInt(t) - 1;
		SetInt(t, lo + int(r.Next() * (1.0f / (kRandMax + 1.0f)) * float(hi - lo + 1)));	// plugin-sdk's Random
		return OR_CONTINUE;
	}

	OpcodeResult GENERATE_RANDOM_FLOAT_IN_RANGE_WITH_SEED(Thread t)
	{
		SeededRand r{ uint32_t(GetInt(t)) };
		float lo = GetFloat(t), hi = GetFloat(t);
		SetFloat(t, fmaf(float(r.Next()) / kRandMax, hi - lo, lo));
		return OR_CONTINUE;
	}

	OpcodeResult SET_STRING_UPPER(Thread t)
	{
		if (char *s = cast<char *>(FromHandle(uint32_t(GetInt(t))))) for (; *s; s++) *s = char(toupper(*s));
		return OR_CONTINUE;
	}

	OpcodeResult SET_STRING_LOWER(Thread t)
	{
		if (char *s = cast<char *>(FromHandle(uint32_t(GetInt(t))))) for (; *s; s++) *s = char(tolower(*s));
		return OR_CONTINUE;
	}

	OpcodeResult STRING_FIND(Thread t)
	{
		int mode = GetInt(t);
		char a[128], b[128];
		std::string s = ReadStringPointer(t, a, sizeof(a)), find = ReadStringPointer(t, b, sizeof(b));
		size_t found = mode == 0 ? s.find(find) : mode == 1 ? s.rfind(find) : std::string::npos;
		SetInt(t, found == std::string::npos ? -1 : int(found));
		SetCondition(t, found != std::string::npos);
		return OR_CONTINUE;
	}

	OpcodeResult CUT_STRING_AT(Thread t)
	{
		char *s = cast<char *>(FromHandle(uint32_t(GetInt(t))));
		int index = GetInt(t);
		if (s && index >= 0) s[index] = 0;
		return OR_CONTINUE;
	}

	OpcodeResult IS_STRING_CHARACTER_AT(Thread t)
	{
		char buf[128];
		std::string s = ReadStringPointer(t, buf, sizeof(buf));
		char c = ReadChar(t);
		int index = GetInt(t);
		SetCondition(t, index >= 0 && index <= int(s.size()) && s.c_str()[index] == c);
		return OR_CONTINUE;
	}

	bool RegisterStrings()
	{
		if (!Sym(frameCounter, "_ZN6CTimer14m_FrameCounterE")) return false;
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0E45, FRAME_MOD }, { 0x0E4D, RANDOM_PERCENT }, { 0x0D4C, GET_STRING_LENGTH }, { 0x0D4D, COPY_STRING },
			{ 0x0D2D, GET_LOCAL_TIME }, { 0x0E80, IS_STRING_EQUAL }, { 0x0E81, IS_STRING_COMMENT },
			{ 0x0EBC, GENERATE_RANDOM_INT_IN_RANGE_WITH_SEED }, { 0x0EBD, GENERATE_RANDOM_FLOAT_IN_RANGE_WITH_SEED },
			{ 0x0EC2, SET_STRING_UPPER }, { 0x0EC3, SET_STRING_LOWER }, { 0x0EC4, STRING_FIND }, { 0x0EC5, CUT_STRING_AT },
			{ 0x0EC6, IS_STRING_CHARACTER_AT } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		return true;
	}
}

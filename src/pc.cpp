// PC scripts (.cs) as they are: PC's scripts have 32 locals with the timers TIMERA and TIMERB at @32 and @33, 2.11's
// have 40 with the timers at @40 and @41. Each command of a PC script is fixed once, just before it first runs: its
// operands that name local 32 or 33 name 40 or 41 instead. Commands are found from the opcode's parameter count
// (pc_params.h), so data in a script is never touched.
#include "pc.h"
#include "pc_params.h"
#include <cstring>

namespace pc
{
	static void fix_local(uint8_t *p)
	{
		uint16_t v;
		memcpy(&v, p, 2);
		if (v == 32 || v == 33) { v += 8; memcpy(p, &v, 2); }
	}

	// The size of the operand at p, fixing a local it names; 0 if the type is unknown
	static uint32_t operand(uint8_t *p, uint8_t *end)
	{
		uint8_t t = p[0];
		switch (t)
		{
		case 0x00: return 1;
		case 0x01: case 0x06: return 5;
		case 0x04: return 2;
		case 0x02: case 0x05: case 0x0A: case 0x10: return 3;
		case 0x03: case 0x0B: case 0x11: fix_local(p + 1); return 3;	// a local, an 8 or 16 byte text local
		case 0x07: case 0x0C: case 0x12:	// a global array; its index can be a local
			if (!(p[6] & 0x80)) fix_local(p + 3);
			return 7;
		case 0x08: case 0x0D: case 0x13:	// a local array
			fix_local(p + 1);
			if (!(p[6] & 0x80)) fix_local(p + 3);
			return 7;
		case 0x09: return 9;
		case 0x0E: return p + 1 < end ? 2 + p[1] : 0;
		case 0x0F: return 17;
		default: return 8;	// 8 characters of text with no type byte
		}
	}

	uint32_t fix_command(uint8_t *ip, uint8_t *end)
	{
		if (end - ip < 2) return 0;
		uint16_t op;
		memcpy(&op, ip, 2);
		op &= 0x7FFF;
		uint8_t count = op < kPcParamsSize ? kPcParams[op] : 0xFE;
		if (count == 0xFE) return 0;	// an opcode we don't know: left as it is
		uint8_t *p = ip + 2;
		for (uint32_t i = 0; count == 0xFF || i < count; i++)
		{
			if (p >= end) return 0;
			bool last = count == 0xFF && *p == 0;
			uint32_t n = operand(p, end);
			if (!n) return 0;
			p += n;
			if (last) break;
		}
		return uint32_t(p - ip);
	}
}

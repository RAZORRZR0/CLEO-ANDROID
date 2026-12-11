// PC addresses in scripts, on 2.11: a PC SA 1.0 US variable or function is found by name in pc_map.h (from Plugin SDK)
// and 2.11's own one of that name is used. Calls (0AA5-0AA8) pass the arguments by 2.11's signature of the function:
// floats in float registers, pointers translated (handles, labels and PC variables), the rest in integer registers.
#include "cleo_api.h"
#include "pc_map.h"
#include "utils.h"
#include "xdl.h"
#include <cxxabi.h>
#include <algorithm>
#include <string>
#include <unordered_set>
#include <vector>

namespace core { bool running_pc(); ptr near_ptr(uint32_t v); void near_pool_init(); }

// uint64_t cleo_call(void *fn, const uint64_t x[8], const uint64_t d[8], float *s0): the call, with x0-x7 and d0-d7 set;
// gives x0, and s0 through the last argument (a float result)
asm(R"(
	.text
	.balign 4
	.global cleo_call
	.hidden cleo_call
	.type cleo_call, %function
cleo_call:
	stp x29, x30, [sp, #-32]!
	mov x29, sp
	str x19, [sp, #16]
	mov x19, x3
	mov x16, x0
	mov x17, x1
	ldp d0, d1, [x2]
	ldp d2, d3, [x2, #16]
	ldp d4, d5, [x2, #32]
	ldp d6, d7, [x2, #48]
	ldp x0, x1, [x17]
	ldp x2, x3, [x17, #16]
	ldp x4, x5, [x17, #32]
	ldp x6, x7, [x17, #48]
	blr x16
	str s0, [x19]
	ldr x19, [sp, #16]
	ldp x29, x30, [sp], #32
	ret
	.size cleo_call, . - cleo_call
)");
extern "C" uint64_t cleo_call(void *fn, const uint64_t *x, const uint64_t *d, float *s0);

namespace cleo
{
	extern float lastFloat;		// cleo5.cpp: 0AE9 reads it
	void *game_handle;
	const size_t kSymbols = sizeof(kPcSymbols) / sizeof(kPcSymbols[0]);
	std::vector<void *> resolved(kSymbols, (void *)1);	// 1: not looked up yet
	std::unordered_set<uint32_t> logged;

	void *Resolve(size_t i)
	{
		if (resolved[i] == (void *)1) resolved[i] = xdl_sym(game_handle, kPcSymbols[i].symbol, NULL);
		return resolved[i];
	}

	void LogOnce(uint32_t pc, const char *what, const char *symbol = "")
	{
		if (logged.insert(pc).second) utils::log("CLEO: PC 0x%06X %s%s", pc, what, symbol);
	}

	// The last entry at or before pc
	size_t Find(uint32_t pc)
	{
		const PcSymbol *e = std::upper_bound(kPcSymbols, kPcSymbols + kSymbols, pc, [](uint32_t a, const PcSymbol &s) { return a < s.pc; });
		return e == kPcSymbols ? kSymbols : size_t(e - kPcSymbols - 1);
	}

	std::vector<size_t> mobileSize(kSymbols);	// 2.11's symbol sizes, as resolved

	// A PC variable's address, or one inside it, as 2.11's; NULL if PC SA has no variable there that 2.11 has too, or
	// the offset is into a structure (their fields are elsewhere on 2.11) or past either side's end
	ptr PcData(uint32_t pc)
	{
		size_t i = Find(pc);
		if (i == kSymbols || !kPcSymbols[i].data) { LogOnce(pc, "is no PC variable that 2.11 has"); return NULL; }
		uint32_t offset = pc - kPcSymbols[i].pc;
		if (offset && offset >= kPcSymbols[i].size)
		{
			LogOnce(pc, kPcSymbols[i].size ? "is past PC variable " : "is a field of PC structure ", kPcSymbols[i].symbol);
			return NULL;
		}
		if (resolved[i] == (void *)1) resolved[i] = xdl_sym(game_handle, kPcSymbols[i].symbol, &mobileSize[i]);
		ptr p = cast<ptr>(resolved[i]);
		if (!p) { LogOnce(pc, "has no 2.11 symbol ", kPcSymbols[i].symbol); return NULL; }
		if (offset && mobileSize[i] && offset >= mobileSize[i]) { LogOnce(pc, "is past 2.11's ", kPcSymbols[i].symbol); return NULL; }
		return p + offset;
	}

	// A PC function's 2.11 address and signature
	void *PcFunction(uint32_t pc, std::string &signature)
	{
		size_t i = Find(pc);
		if (i == kSymbols || kPcSymbols[i].pc != pc || kPcSymbols[i].data) { LogOnce(pc, "is no PC function that 2.11 has"); return NULL; }
		void *f = Resolve(i);
		if (!f) { LogOnce(pc, "has no 2.11 symbol ", kPcSymbols[i].symbol); return NULL; }
		int status = 0;
		char *d = abi::__cxa_demangle(kPcSymbols[i].symbol, NULL, NULL, &status);
		signature = d && !status ? d : "";
		free(d);
		return f;
	}

	// PC field offsets with 2.11's (Plugin SDK's VALIDATE_OFFSETs; 2.11's from plus/game.h): type, PC, 2.11, size.
	// shortcut: only the fields both sides are known for; pointer fields (64-bit here) are left out
	struct Field { uint8_t type; uint16_t pc, mobile, size; };
	const Field kFields[] = {
		{ TYPE_RAW, 0x04, 0x08, 16 },		// CPlaceable position and heading (any entity)
		{ TYPE_RAW, 0x22, 0x32, 2 },		// CEntity model index
		{ TYPE_PED, 0x484, 0x548, 1 },		// created by
		{ TYPE_PED, 0x530, 0x54c, 4 },		// ped state
		{ TYPE_PED, 0x534, 0x550, 4 },		// move state
		{ TYPE_PED, 0x540, 0x6ac, 4 },		// health
		{ TYPE_PED, 0x544, 0x6b0, 4 },		// max health
		{ TYPE_PED, 0x548, 0x6b4, 4 },		// armour
		{ TYPE_PED, 0x598, 0x720, 4 },		// ped type
		{ TYPE_PED, 0x718, 0x8dc, 1 },		// selected weapon slot
		{ TYPE_VEHICLE, 0x45C, 0x59c, 2 },	// alarm
		{ TYPE_VEHICLE, 0x49C, 0x608, 4 },	// gas pedal
		{ TYPE_VEHICLE, 0x4A0, 0x60c, 4 },	// brake pedal
		{ TYPE_VEHICLE, 0x4A4, 0x610, 1 },	// created by
		{ TYPE_VEHICLE, 0x4C0, 0x634, 4 },	// health
		{ TYPE_VEHICLE, 0x594, 0x738, 4 },	// vehicle subclass
		{ TYPE_OBJECT, 0x13C, 0x1a0, 1 },	// object type (created by)
	};

	// A PC offset into a ped, vehicle or object as 2.11's; -1 if unknown
	int32_t PcField(uint8_t type, uint32_t offset)
	{
		if (!offset) return 0;
		if (type == TYPE_PED && offset >= 0x5A0 && offset < 0x5A0 + 13 * 0x1C && (offset - 0x5A0) % 0x1C < 0x14)
			return 0x730 + (offset - 0x5A0) / 0x1C * 0x20 + (offset - 0x5A0) % 0x1C;	// CWeapon: 0x1C on PC, 0x20 here
		for (const Field &f : kFields)
			if ((f.type == type || f.type == TYPE_RAW) && offset >= f.pc && offset < f.pc + f.size)
				return f.mobile + (offset - f.pc);
		return -1;
	}

	// A script value as an address: a handle, a label, or a PC variable; NULL otherwise. In a PC script a ped's,
	// vehicle's or object's field is found at 2.11's offset
	ptr Address(int32_t value)
	{
		uint32_t tag = uint32_t(value) & 0xC0000000;
		if (tag == 0xC0000000 || tag == 0x80000000)
		{
			uint8_t type = tag == 0x80000000 ? HandleType(uint32_t(value)) : 0;
			if ((type == TYPE_PED || type == TYPE_VEHICLE || type == TYPE_OBJECT) && core::running_pc())
			{
				uint32_t offset = uint32_t(value) & 0x3FFF;	// within the handle's slot
				int32_t mobile = PcField(type, offset);
				if (mobile < 0) { LogOnce(0x80000000 | type << 16 | offset, "field offset is unknown on 2.11; type ", std::to_string(type).c_str()); return NULL; }
				return cast<ptr>(FromHandle(uint32_t(value) - offset)) + mobile;
			}
			return cast<ptr>(FromHandle(uint32_t(value)));
		}
		if (ptr p = core::near_ptr(uint32_t(value))) return p;
		return value ? PcData(uint32_t(value)) : NULL;
	}

	// The parameter types of a demangled signature: 'p' pointer or reference, 'f' float, 'd' double, 'i' anything else
	std::string ParamKinds(const std::string &sig)
	{
		size_t open = std::string::npos;
		int depth = 0;
		for (size_t i = 0; i < sig.size(); i++)		// the last top-level "(...)"
		{
			if (sig[i] == '(') { if (!depth) open = i; depth++; }
			else if (sig[i] == ')') depth--;
		}
		std::string kinds, cur;
		if (open == std::string::npos) return kinds;
		depth = 0;
		for (size_t i = open + 1; i < sig.size(); i++)
		{
			char c = sig[i];
			if (c == '(' || c == '<') depth++;
			if ((c == ')' || c == '>') && depth-- == 0) c = ',';	// the end of the list
			if (c == ',' && depth <= 0)
			{
				while (!cur.empty() && cur.back() == ' ') cur.pop_back();
				while (!cur.empty() && cur[0] == ' ') cur.erase(0, 1);
				if (!cur.empty() && cur != "void")
					kinds += cur.find_first_of("*&") != std::string::npos ? 'p' : cur == "float" ? 'f' : cur == "double" ? 'd' : 'i';
				cur.clear();
				if (sig[i] == ')') break;
				continue;
			}
			cur += c;
		}
		return kinds;
	}

	// 0AA5-0AA8: address, [struct,] count, pop, arguments (the last C argument first), [result]
	OpcodeResult PcCall(Thread t, bool method, bool result)
	{
		uint32_t pc = uint32_t(GetInt(t));
		int32_t object = method ? GetInt(t) : 0;
		int32_t count = GetInt(t);
		GetInt(t);	// pop: the PC stack's business
		struct Arg { int32_t v; ptr text; };
		std::vector<Arg> args;
		static char texts[5][512];
		for (int32_t i = 0; i < count && *Ip(t); i++)
		{
			if (IsStringType(OperandType(t)))
			{
				char *b = texts[args.size() % 5];
				ReadString(t, b, sizeof(texts[0]));
				args.push_back({ 0, cast<ptr>(b) });
			}
			else args.push_back({ GetInt(t), NULL });
		}
		ptr out = NULL;
		if (result)
		{
			out = Ip(t);
			SkipParams(t, 1);
		}
		SkipVarArgs(t);
		auto finish = [&](int32_t value, bool ok) {
			if (out) { ptr after = Ip(t); Ip(t) = out; SetInt(t, value); Ip(t) = after; }
			SetCondition(t, ok);
			return OR_CONTINUE;
		};
		std::string sig;
		void *f = PcFunction(pc, sig);
		if (!f) return finish(0, false);
		std::string kinds = ParamKinds(sig);
		if (method) kinds.insert(0, "p");
		std::vector<Arg> c;	// in C order
		if (method) c.push_back({ object, NULL });
		for (auto it = args.rbegin(); it != args.rend(); ++it) c.push_back(*it);
		if (c.size() != kinds.size())
		{	// 2.11's function takes other arguments than PC's: the registers would be wrong
			utils::log("CLEO: PC 0x%06X is %s on 2.11, not called with %zu arguments", pc, sig.c_str(), c.size());
			return finish(0, false);
		}
		uint64_t x[8] = {}, d[8] = {};
		size_t nx = 0, nd = 0;
		for (size_t i = 0; i < c.size(); i++)
		{
			char k = i < kinds.size() ? kinds[i] : 'i';
			if (k == 'f' || k == 'd')
			{
				if (nd == 8) { LogOnce(pc, "takes more than 8 float arguments"); return finish(0, false); }
				float fv;
				memcpy(&fv, &c[i].v, 4);
				if (k == 'd') { double dv = fv; memcpy(&d[nd++], &dv, 8); }
				else { d[nd] = 0; memcpy(&d[nd++], &fv, 4); }
				continue;
			}
			if (nx == 8) { LogOnce(pc, "takes more than 8 integer arguments"); return finish(0, false); }
			if (k == 'p')
			{
				ptr p = c[i].text ? c[i].text : Address(c[i].v);
				if (!p && c[i].v) { utils::log("CLEO: PC 0x%06X: argument %zu (0x%08X) isn't an address here; not called", pc, i, uint32_t(c[i].v)); return finish(0, false); }
				x[nx++] = uint64_t(p);
			}
			else x[nx++] = uint64_t(int64_t(c[i].v));
		}
		float s0 = 0;
		uint64_t r = cleo_call(f, x, d, &s0);
		lastFloat = s0;
		// a pointer comes back as a handle; a number as it is
		int32_t value = (r >> 32) && (r >> 32) != 0xFFFFFFFF ? int32_t(ToHandle(cast<void *>(r))) : int32_t(r);
		return finish(value, true);
	}

	OpcodeResult CALL_FUNCTION(Thread t) { return PcCall(t, false, false); }			// 0AA5
	OpcodeResult CALL_METHOD(Thread t) { return PcCall(t, true, false); }				// 0AA6
	OpcodeResult CALL_FUNCTION_RETURN(Thread t) { return PcCall(t, false, true); }		// 0AA7
	OpcodeResult CALL_METHOD_RETURN(Thread t) { return PcCall(t, true, true); }		// 0AA8

	void RegisterPcCalls(void *game)
	{
		game_handle = game;
		RegisterOpcode(0x0AA5, CALL_FUNCTION);
		RegisterOpcode(0x0AA6, CALL_METHOD);
		RegisterOpcode(0x0AA7, CALL_FUNCTION_RETURN);
		RegisterOpcode(0x0AA8, CALL_METHOD_RETURN);
		utils::log("CLEO: %zu PC functions and variables mapped to 2.11", kSymbols);
		core::near_pool_init();
	}
}

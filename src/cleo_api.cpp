#include "cleo_api.h"
#include "utils.h"
#include "xdl.h"
#include <unordered_map>

namespace core { ptr to_ptr(uint32_t addr, bool correct_ib); }

namespace cleo
{
	const uint32_t SCRIPT_IP = 0x20;
	// A handle is 0x80000000 | slot << 14 | offset, so scripts can add offsets to it as to a PC pointer; a block larger
	// than 16 KB takes consecutive slots. 0DD0's labels are 0xC0000000 | offset.
	const uint32_t kHandleTag = 0x80000000, kHandleMask = 0x3FFFFFFF, kSlotShift = 14, kSlotSpan = 1u << kSlotShift,
				   kSlots = 1u << 16;

	int32_t *ScriptParams;
	void (*CollectParameters)(Thread, int16_t);
	int32_t *(*GetPointerToScriptVariable)(Thread, uint8_t);
	void (*UpdateCompareFlag)(Thread, bool);
	void (*ReadTextLabelFromScript)(Thread, char *, uint8_t);

	Handler handlers[0x8000];
	struct Slot { const void *p; uint16_t count; uint8_t type; };	// count: slots of the block, in its first slot
	std::vector<Slot> slots(1);				// slot 0 is null
	std::vector<uint32_t> free_slots;
	std::unordered_map<const void *, uint32_t> handles;

	bool init(void *game)
	{
		ScriptParams = cast<int32_t *>(xdl_sym(game, "ScriptParams", NULL));
		CollectParameters = cast<decltype(CollectParameters)>(xdl_sym(game, "_ZN14CRunningScript17CollectParametersEs", NULL));
		GetPointerToScriptVariable = cast<decltype(GetPointerToScriptVariable)>(xdl_sym(game, "_ZN14CRunningScript26GetPointerToScriptVariableEh", NULL));
		UpdateCompareFlag = cast<decltype(UpdateCompareFlag)>(xdl_sym(game, "_ZN14CRunningScript17UpdateCompareFlagEh", NULL));
		ReadTextLabelFromScript = cast<decltype(ReadTextLabelFromScript)>(xdl_sym(game, "_ZN14CRunningScript23ReadTextLabelFromScriptEPch", NULL));
		return ScriptParams && CollectParameters && GetPointerToScriptVariable && UpdateCompareFlag && ReadTextLabelFromScript;
	}

	void RegisterOpcode(uint16_t op, Handler handler) { handlers[op & 0x7FFF] = handler; }
	Handler FindOpcode(uint16_t op) { return handlers[op & 0x7FFF]; }

	ptr &Ip(Thread t) { return *cast<ptr *>(t + SCRIPT_IP); }
	uint8_t OperandType(Thread t) { return *Ip(t); }

	int32_t GetInt(Thread t) { CollectParameters(t, 1); return ScriptParams[0]; }
	float GetFloat(Thread t) { CollectParameters(t, 1); return *cast<float *>(&ScriptParams[0]); }
	int32_t *GetVarPointer(Thread t) { return GetPointerToScriptVariable(t, 0); }
	void SetInt(Thread t, int32_t value) { *GetVarPointer(t) = value; }
	void SetFloat(Thread t, float value) { *cast<float *>(GetVarPointer(t)) = value; }
	void SetCondition(Thread t, bool value) { UpdateCompareFlag(t, value); }

	// Bytes after the type byte, by type (0x0E: a length byte and that many characters)
	int ParamSize(ptr ip)
	{
		switch (ip[0])
		{
		case 0x00: return 0;
		case 0x04: return 1;
		case 0x02: case 0x03: case 0x05: case 0x0A: case 0x0B: case 0x10: case 0x11: return 2;
		case 0x01: case 0x06: return 4;
		case 0x07: case 0x08: case 0x0C: case 0x0D: case 0x12: case 0x13: return 6;
		case 0x09: return 8;
		case 0x0E: return 1 + ip[1];
		case 0x0F: return 16;
		default: return 0;
		}
	}

	void SkipParams(Thread t, int count)
	{
		while (count-- > 0) Ip(t) += 1 + ParamSize(Ip(t));
	}

	void SkipVarArgs(Thread t)
	{
		while (*Ip(t)) SkipParams(t, 1);
		Ip(t)++;
	}

	bool IsStringType(uint8_t type) { return type >= 0x09 && type <= 0x13; }

	char *ReadString(Thread t, char *buf, size_t size)
	{
		if (!size) return buf;
		memset(buf, 0, size);
		uint8_t type = OperandType(t);
		if (IsStringType(type))
		{
			// it copies at most size characters and doesn't always end them
			char tmp[256] = {};
			ReadTextLabelFromScript(t, tmp, 255);
			strncpy(buf, tmp, size - 1);
		} else
		if (type)
		{
			const char *s = cast<const char *>(FromHandle(uint32_t(GetInt(t))));
			if (s) strncpy(buf, s, size - 1);
		}
		return buf;
	}

	const char *ReadStringPointer(Thread t, char *buf, size_t size)
	{
		uint8_t type = OperandType(t);
		if (type && !IsStringType(type))
		{
			const char *s = cast<const char *>(FromHandle(uint32_t(GetInt(t))));
			return s ? s : "";
		}
		return ReadString(t, buf, size);
	}

	void WriteString(Thread t, const char *s)
	{
		uint8_t type = OperandType(t);
		size_t room = type == 0x0A || type == 0x0B || type == 0x0C || type == 0x0D ? 8 :
					  type >= 0x10 && type <= 0x13 ? 16 : 0;
		int32_t *var = GetVarPointer(t);
		if (room)
		{
			strncpy(cast<char *>(var), s, room);
			return;
		}
		// an integer variable holds the handle of a buffer to write to
		char *dst = cast<char *>(FromHandle(uint32_t(*var)));
		if (dst) strcpy(dst, s);
	}

	uint32_t ToHandle(const void *p, uint32_t size, uint8_t type)
	{
		if (!p) return 0;
		auto it = handles.find(p);
		if (it != handles.end()) return it->second;
		uint32_t n = size > kSlotSpan ? (size + kSlotSpan - 1) / kSlotSpan : 1, first = 0;
		if (n == 1 && !free_slots.empty()) { first = free_slots.back(); free_slots.pop_back(); }
		else
		{
			if (slots.size() + n > kSlots)
			{
				utils::log("CLEO: out of pointer handles");
				return 0;
			}
			first = uint32_t(slots.size());
			slots.resize(slots.size() + n);
		}
		for (uint32_t i = 0; i < n; i++)
			slots[first + i] = { cast<const uint8_t *>(p) + i * kSlotSpan, uint16_t(i ? 0 : n), type };
		uint32_t h = kHandleTag | first << kSlotShift;
		handles[p] = h;
		return h;
	}

	uint32_t HandleSlot(uint32_t handle)
	{
		if ((handle & ~kHandleMask) != kHandleTag) return 0;
		uint32_t i = (handle & kHandleMask) >> kSlotShift;
		return i < slots.size() ? i : 0;
	}

	void *FromHandle(uint32_t handle)
	{
		if ((handle & ~kHandleMask) == kHandleTag)
		{
			uint32_t i = HandleSlot(handle);
			return i && slots[i].p ? const_cast<uint8_t *>(cast<const uint8_t *>(slots[i].p) + (handle & (kSlotSpan - 1))) : NULL;
		}
		return core::to_ptr(handle, false);
	}

	uint8_t HandleType(uint32_t handle) { return slots[HandleSlot(handle)].type; }

	void ForgetHandle(uint32_t handle)
	{
		uint32_t i = HandleSlot(handle);
		if (!i || !slots[i].p || !slots[i].count) return;
		handles.erase(slots[i].p);
		for (uint32_t j = 0, n = slots[i].count; j < n; j++)
		{
			slots[i + j] = { NULL, 0, 0 };
			free_slots.push_back(i + j);
		}
	}
}

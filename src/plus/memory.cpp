// CLEO+ Memory.cpp: structure and memory access. Addresses are handles (0AC8, CLEO+ opcodes that give a pointer) or
// 0DD0 labels; a string result is a handle to it.
#include "plus.h"

namespace core { void mem_write(ptr addr, const void *data, size_t size, bool protect); }

namespace cleo::plus
{
	ptr Address(Thread t) { return cast<ptr>(FromHandle(uint32_t(GetInt(t)))); }

	bool IsStringOperand(Thread t) { return OperandType(t) > 8; }

	OpcodeResult READ_STRUCT_OFFSET(Thread t)
	{
		ptr struc = Address(t);
		uint32_t offset = uint32_t(GetInt(t)), size = std::min(uint32_t(GetInt(t)), 4u);
		if (IsStringOperand(t)) { SetInt(t, int32_t(ToHandle(struc ? struc + offset : NULL))); return OR_CONTINUE; }
		int32_t result = 0;
		if (struc) memcpy(&result, struc + offset, size);
		SetInt(t, result);
		return OR_CONTINUE;
	}

	OpcodeResult WRITE_STRUCT_OFFSET(Thread t)
	{
		ptr struc = Address(t);
		uint32_t offset = uint32_t(GetInt(t)), size = std::min(uint32_t(GetInt(t)), 4u);
		if (IsStringOperand(t))
		{
			// a string's pointer, 64-bit here
			char buf[128];
			const char *s = ReadStringPointer(t, buf, sizeof(buf));
			if (struc) *cast<const char **>(struc + offset) = s == buf ? strdup(buf) : s;
			return OR_CONTINUE;
		}
		int32_t value = GetInt(t);
		if (struc) memcpy(struc + offset, &value, size);
		return OR_CONTINUE;
	}

	OpcodeResult COPY_MEMORY(Thread t)
	{
		ptr from = Address(t), to = Address(t);
		int32_t size = GetInt(t);
		if (from && to && size > 0) memmove(to, from, size_t(size));
		return OR_CONTINUE;
	}

	// size in bytes, whole arm64 instructions
	OpcodeResult MAKE_NOP(Thread t)
	{
		ptr address = Address(t);
		uint32_t size = uint32_t(GetInt(t)) & ~3u;
		if (!address || !size) return OR_CONTINUE;
		std::vector<uint32_t> nops(size / 4, 0xD503201F);
		core::mem_write(address, nops.data(), size, true);
		return OR_CONTINUE;
	}

	OpcodeResult READ_STRUCT_OFFSET_MULTI(Thread t)
	{
		ptr struc = Address(t);
		uint32_t offset = uint32_t(GetInt(t)), count = uint32_t(GetInt(t)), size = std::min(uint32_t(GetInt(t)), 4u);
		for (uint32_t i = 0; i < count && *Ip(t); i++)
		{
			int32_t *var = GetVarPointer(t);
			*var = 0;
			if (struc) memcpy(var, struc + offset + i * size, size);
		}
		SkipVarArgs(t);
		return OR_CONTINUE;
	}

	OpcodeResult WRITE_STRUCT_OFFSET_MULTI(Thread t)
	{
		ptr struc = Address(t);
		uint32_t offset = uint32_t(GetInt(t)), count = uint32_t(GetInt(t)), size = std::min(uint32_t(GetInt(t)), 4u);
		for (uint32_t i = 0; i < count && *Ip(t); i++)
		{
			int32_t value = GetInt(t);
			if (struc) memcpy(struc + offset + i * size, &value, size);
		}
		SkipVarArgs(t);
		return OR_CONTINUE;
	}

	OpcodeResult WRITE_STRUCT_PARAM(Thread t)
	{
		int32_t *struc = cast<int32_t *>(Address(t));
		int32_t param = GetInt(t), value = GetInt(t);
		if (struc) struc[param] = value;
		return OR_CONTINUE;
	}

	OpcodeResult READ_STRUCT_PARAM(Thread t)
	{
		int32_t *struc = cast<int32_t *>(Address(t));
		int32_t param = GetInt(t);
		SetInt(t, struc ? struc[param] : 0);
		return OR_CONTINUE;
	}

	bool RegisterMemory()
	{
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0D4E, READ_STRUCT_OFFSET }, { 0x0E28, WRITE_STRUCT_OFFSET }, { 0x0D4F, WRITE_STRUCT_OFFSET },
			{ 0x0D27, COPY_MEMORY }, { 0x0E6A, MAKE_NOP }, { 0x0EE2, READ_STRUCT_OFFSET_MULTI },
			{ 0x0EE3, WRITE_STRUCT_OFFSET_MULTI }, { 0x0D37, WRITE_STRUCT_PARAM }, { 0x0D38, READ_STRUCT_PARAM } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		return true;
	}
}

#include "plus.h"
#include "../utils.h"
#include "../core.h"

namespace cleo::plus
{
	void *game;
	void utils_log_missing(const char *name) { utils::log("CLEO+: symbol not found: %s", name); }

	// CLEO 4's memory opcodes, which CLEO+ scripts use for their quaternions and matrices
	OpcodeResult ALLOCATE_MEMORY(Thread t)		// 0AC8
	{
		int32_t size = GetInt(t);
		if (IsPcScript(t))	// placed so the script can subtract 0AC7's value from it, as on PC (core.cpp)
		{
			void *p = size > 0 ? core::near_block(size_t(size)) : NULL;
			uint32_t v = core::near_value(p);
			if (size > 0 && !v) utils::log("CLEO: PC scripts' memory is full (%d bytes asked)", size);
			SetInt(t, int32_t(v));
			return OR_CONTINUE;
		}
		void *p = size > 0 ? calloc(1, size_t(size)) : NULL;
		SetInt(t, int32_t(ToHandle(p, uint32_t(size > 0 ? size : 0))));
		return OR_CONTINUE;
	}

	OpcodeResult FREE_MEMORY(Thread t)			// 0AC9
	{
		uint32_t h = uint32_t(GetInt(t));
		if (core::near_ptr(h)) { core::near_free(core::near_ptr(h)); return OR_CONTINUE; }
		void *p = FromHandle(h);
		ForgetHandle(h);
		// only what 0AC8 gave: a label or game address isn't ours to free
		if (p && (h & 0xC0000000) == 0x80000000) free(p);
		return OR_CONTINUE;
	}
}

namespace cleo
{
	void ResetPlus() { plus::ResetLists(); plus::ResetTimers(); plus::ResetEvents(); plus::ResetDrawing(); }
	void OnScriptEnd(Thread t) { plus::ForgetScriptEvents(t); ForgetScriptCalls(t); }

	void RegisterPlus()
	{
		void *game = xdl_open("libGame.so", XDL_DEFAULT);
		if (!game) return;
		plus::game = game;
		RegisterOpcode(0x0AC8, plus::ALLOCATE_MEMORY);
		RegisterOpcode(0x0AC9, plus::FREE_MEMORY);
		// in this order: the later groups use the game objects RegisterEntity resolves
		const struct { const char *name; bool (*reg)(); } groups[] = {
			{ "math", plus::RegisterMath }, { "lists", plus::RegisterList }, { "memory", plus::RegisterMemory },
			{ "local timers", plus::RegisterTimer }, { "strings", plus::RegisterStrings },
			{ "entities", plus::RegisterEntity }, { "world", plus::RegisterWorld },
			{ "intelligence", plus::RegisterIntelligence },
			{ "bones", plus::RegisterBones }, { "drawing", plus::RegisterDrawing }, { "events", plus::RegisterEvents } };
		std::string status;
		for (auto &group : groups)
			status += std::string(status.empty() ? "" : ", ") + group.name + (group.reg() ? " on" : " off");
		utils::log("CLEO+: %s", status.c_str());
	}
}

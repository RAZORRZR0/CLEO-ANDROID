#include "plus.h"
#include "../utils.h"

namespace cleo::plus
{
	void *game;
	void utils_log_missing(const char *name) { utils::log("CLEO+: symbol not found: %s", name); }

	// CLEO 4's memory opcodes, which CLEO+ scripts use for their quaternions and matrices
	OpcodeResult ALLOCATE_MEMORY(Thread t)		// 0AC8
	{
		int32_t size = GetInt(t);
		void *p = size > 0 ? calloc(1, size_t(size)) : NULL;
		SetInt(t, int32_t(ToHandle(p, uint32_t(size > 0 ? size : 0))));
		return OR_CONTINUE;
	}

	OpcodeResult FREE_MEMORY(Thread t)			// 0AC9
	{
		uint32_t h = uint32_t(GetInt(t));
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

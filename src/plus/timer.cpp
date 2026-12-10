// CLEO+ Timer.cpp: the on-screen timer and counters for a script's local variables.
// COnscreenTimer names a variable by its offset from CTheScripts::ScriptSpace, a 32-bit offset the game adds
// unsigned. A CLEO script's locals live in CTheScripts::ScriptsArray, below ScriptSpace on 2.11, so such a variable
// gets a mirror slot mapped above ScriptSpace: the game counts there, and the slots and the locals are copied both
// ways around COnscreenTimer::Process. Mirrored entries are kept out of saves and cleared when scripts are reloaded.
#include "plus.h"
#include "../utils.h"
#include <sys/mman.h>

namespace core { bool hook(const char *name, void *func, void *orig); }

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

namespace cleo::plus
{
	struct Counter { uint32_t varId, maxVarId; uint8_t rest[0x44 - 8]; };
	static_assert(sizeof(Counter) == 0x44);
	const uint32_t kCounters = 0x40, kCounterColour = 0x40;	// in COnscreenTimer, in Counter

	ptr scriptSpace, onscnTimer;
	void (*AddClock)(ptr, uint32_t, char *, bool);
	void (*AddCounter)(ptr, uint32_t, uint16_t, char *, uint16_t);
	void (*AddCounterCounter)(ptr, uint32_t, uint32_t, char *, uint16_t);
	void (*ClearClock)(ptr, uint32_t);
	void (*ClearCounter)(ptr, uint32_t);
	void (*SetCounterFlash)(ptr, uint32_t, uint8_t);
	void (*SetClockBeep)(ptr, uint32_t, uint32_t);
	void (*SetCounterColour)(ptr, uint32_t, uint8_t);

	uint32_t &ClockVar() { return *cast<uint32_t *>(onscnTimer); }
	Counter &CounterAt(int i) { return cast<Counter *>(onscnTimer + kCounters)[i]; }

	const int kSlots = 32;
	int32_t *mirror;		// kSlots ints, less than 4 GB above ScriptSpace
	struct Slot { int32_t *local; int32_t synced; } slots[kSlots];

	bool MapMirror()
	{
		const size_t size = 0x4000;
		for (uintptr_t step = 16 << 20; step < (3ull << 30); step += 16 << 20)
		{
			uintptr_t hint = (uintptr_t(scriptSpace) + step) & ~uintptr_t(size - 1);
			void *p = mmap(cast<void *>(hint), size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
			if (p == MAP_FAILED) continue;
			if (p == cast<void *>(hint)) { mirror = cast<int32_t *>(p); return true; }
			munmap(p, size);	// a kernel without MAP_FIXED_NOREPLACE put it elsewhere
		}
		return false;
	}

	uint32_t Offset(const void *p) { return uint32_t(cast<const uint8_t *>(p) - scriptSpace); }
	bool IsMirror(uint32_t id) { return mirror && id >= Offset(mirror) && id < Offset(mirror + kSlots); }

	// The variable's id for COnscreenTimer; 0 when it can't have one
	uint32_t VarId(int32_t *var, bool create)
	{
		intptr_t off = cast<ptr>(var) - scriptSpace;
		if (off > 0 && off < intptr_t(0xFFFFFFFF)) return uint32_t(off);
		for (int i = 0; i < kSlots; i++)
			if (slots[i].local == var) return Offset(&mirror[i]);
		if (!create || !mirror) return 0;
		for (int i = 0; i < kSlots; i++)
			if (!slots[i].local)
			{
				slots[i] = { var, *var };
				mirror[i] = *var;
				return Offset(&mirror[i]);
			}
		utils::log("CLEO+: more than %d local timers and counters", kSlots);
		return 0;
	}

	// The slot is freed once neither the clock nor a counter uses it
	void ReleaseUnused()
	{
		for (int i = 0; i < kSlots; i++)
		{
			if (!slots[i].local) continue;
			uint32_t id = Offset(&mirror[i]);
			bool used = ClockVar() == id;
			for (int c = 0; c < 4; c++) used |= CounterAt(c).varId == id || CounterAt(c).maxVarId == id;
			if (!used) slots[i].local = NULL;
		}
	}

	void (*TimerProcess_)(ptr);
	void TimerProcess(ptr self)
	{
		for (int i = 0; i < kSlots; i++)
			if (slots[i].local && *slots[i].local != slots[i].synced) mirror[i] = *slots[i].local;	// the script set it
		TimerProcess_(self);
		for (int i = 0; i < kSlots; i++)
			if (slots[i].local) *slots[i].local = slots[i].synced = mirror[i];
	}

	// A mirror's id means nothing in another session: saves don't get it
	void (*TimerSave_)();
	void TimerSave()
	{
		uint32_t saved[9], *ids[9] = { &ClockVar() };
		for (int c = 0; c < 4; c++) { ids[1 + c * 2] = &CounterAt(c).varId; ids[2 + c * 2] = &CounterAt(c).maxVarId; }
		for (int i = 0; i < 9; i++) { saved[i] = *ids[i]; if (IsMirror(*ids[i])) *ids[i] = 0; }
		TimerSave_();
		for (int i = 0; i < 9; i++) *ids[i] = saved[i];
	}

	void ResetTimers()
	{
		if (!onscnTimer) return;
		for (int i = 0; i < kSlots; i++)
			if (slots[i].local)
			{
				uint32_t id = Offset(&mirror[i]);
				ClearClock(onscnTimer, id);
				ClearCounter(onscnTimer, id);
				slots[i].local = NULL;
			}
	}

	int FreeCounterLine()
	{
		for (int i = 0; i < 4; i++) if (!CounterAt(i).varId) return i;
		return -1;
	}

	OpcodeResult DISPLAY_ONSCREEN_TIMER_LOCAL(Thread t)
	{
		uint32_t id = VarId(GetVarPointer(t), true);
		int direction = GetInt(t);
		if (id) AddClock(onscnTimer, id, NULL, direction);
		ReleaseUnused();
		return OR_CONTINUE;
	}

	OpcodeResult DISPLAY_ONSCREEN_TIMER_WITH_STRING_LOCAL(Thread t)
	{
		uint32_t id = VarId(GetVarPointer(t), true);
		int direction = GetInt(t);
		char text[16];
		ReadString(t, text, sizeof(text));
		if (id) AddClock(onscnTimer, id, text, direction);
		ReleaseUnused();
		return OR_CONTINUE;
	}

	OpcodeResult DISPLAY_ONSCREEN_COUNTER_LOCAL(Thread t)
	{
		uint32_t id = VarId(GetVarPointer(t), true);
		int type = GetInt(t), line = FreeCounterLine();
		if (id && line >= 0) AddCounter(onscnTimer, id, uint16_t(type), NULL, uint16_t(line));
		ReleaseUnused();
		return OR_CONTINUE;
	}

	OpcodeResult DISPLAY_ONSCREEN_COUNTER_WITH_STRING_LOCAL(Thread t)
	{
		uint32_t id = VarId(GetVarPointer(t), true);
		int type = GetInt(t), line = FreeCounterLine();
		char text[16];
		ReadString(t, text, sizeof(text));
		if (id && line >= 0) AddCounter(onscnTimer, id, uint16_t(type), text, uint16_t(line));
		ReleaseUnused();
		return OR_CONTINUE;
	}

	void AddTwoCounters(uint32_t id, uint32_t maxId, char *text)
	{
		int line = FreeCounterLine();
		if (!id || !maxId || line < 0) return;
		AddCounterCounter(onscnTimer, id, maxId, text, uint16_t(line));
		CounterAt(line).rest[kCounterColour - 8] = 3;	// AddCounterCounter leaves the colour as it was
	}

	OpcodeResult DISPLAY_TWO_ONSCREEN_COUNTERS_LOCAL(Thread t)
	{
		uint32_t id = VarId(GetVarPointer(t), true), maxId = VarId(GetVarPointer(t), true);
		AddTwoCounters(id, maxId, NULL);
		ReleaseUnused();
		return OR_CONTINUE;
	}

	OpcodeResult DISPLAY_TWO_ONSCREEN_COUNTERS_WITH_STRING_LOCAL(Thread t)
	{
		uint32_t id = VarId(GetVarPointer(t), true), maxId = VarId(GetVarPointer(t), true);
		char text[16];
		ReadString(t, text, sizeof(text));
		AddTwoCounters(id, maxId, text);
		ReleaseUnused();
		return OR_CONTINUE;
	}

	OpcodeResult CLEAR_ONSCREEN_TIMER_LOCAL(Thread t)
	{
		if (uint32_t id = VarId(GetVarPointer(t), false)) ClearClock(onscnTimer, id);
		ReleaseUnused();
		return OR_CONTINUE;
	}

	OpcodeResult CLEAR_ONSCREEN_COUNTER_LOCAL(Thread t)
	{
		if (uint32_t id = VarId(GetVarPointer(t), false)) ClearCounter(onscnTimer, id);
		ReleaseUnused();
		return OR_CONTINUE;
	}

	OpcodeResult SET_ONSCREEN_COUNTER_FLASH_WHEN_FIRST_DISPLAYED_LOCAL(Thread t)
	{
		uint32_t id = VarId(GetVarPointer(t), false);
		int flash = GetInt(t);
		if (id) SetCounterFlash(onscnTimer, id, uint8_t(flash));
		return OR_CONTINUE;
	}

	OpcodeResult SET_TIMER_BEEP_COUNTDOWN_TIME_LOCAL(Thread t)
	{
		uint32_t id = VarId(GetVarPointer(t), false);
		int secs = GetInt(t);
		if (id) SetClockBeep(onscnTimer, id, uint32_t(secs));
		return OR_CONTINUE;
	}

	OpcodeResult SET_ONSCREEN_COUNTER_COLOUR_LOCAL(Thread t)
	{
		uint32_t id = VarId(GetVarPointer(t), false);
		int colour = GetInt(t);
		if (id) SetCounterColour(onscnTimer, id, uint8_t(colour));
		return OR_CONTINUE;
	}

	bool RegisterTimer()
	{
		if (!Sym(scriptSpace, "_ZN11CTheScripts11ScriptSpaceE") || !Sym(onscnTimer, "_ZN12CUserDisplay10OnscnTimerE") ||
			!Sym(AddClock, "_ZN14COnscreenTimer8AddClockEjPcb") ||
			!Sym(AddCounter, "_ZN14COnscreenTimer10AddCounterEjtPct") ||
			!Sym(AddCounterCounter, "_ZN14COnscreenTimer17AddCounterCounterEjjPct") ||
			!Sym(ClearClock, "_ZN14COnscreenTimer10ClearClockEj") ||
			!Sym(ClearCounter, "_ZN14COnscreenTimer12ClearCounterEj") ||
			!Sym(SetCounterFlash, "_ZN14COnscreenTimer33SetCounterFlashWhenFirstDisplayedEjh") ||
			!Sym(SetClockBeep, "_ZN14COnscreenTimer25SetClockBeepCountdownSecsEjj") ||
			!Sym(SetCounterColour, "_ZN14COnscreenTimer18SetCounterColourIDEjh"))
			return false;
		if (!MapMirror())
		{
			utils::log("CLEO+: no memory above ScriptSpace for local timers");
			return false;
		}
		if (!core::hook("_ZN14COnscreenTimer7ProcessEv", cast<void *>(TimerProcess), &TimerProcess_) ||
			!core::hook("_ZN14COnscreenTimer4SaveEv", cast<void *>(TimerSave), &TimerSave_))
			return false;
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0E4E, DISPLAY_ONSCREEN_TIMER_LOCAL }, { 0x0E4F, DISPLAY_ONSCREEN_TIMER_WITH_STRING_LOCAL },
			{ 0x0E50, DISPLAY_ONSCREEN_COUNTER_LOCAL }, { 0x0E51, DISPLAY_ONSCREEN_COUNTER_WITH_STRING_LOCAL },
			{ 0x0E52, DISPLAY_TWO_ONSCREEN_COUNTERS_LOCAL }, { 0x0E53, DISPLAY_TWO_ONSCREEN_COUNTERS_WITH_STRING_LOCAL },
			{ 0x0E54, CLEAR_ONSCREEN_TIMER_LOCAL }, { 0x0E55, CLEAR_ONSCREEN_COUNTER_LOCAL },
			{ 0x0E56, SET_ONSCREEN_COUNTER_FLASH_WHEN_FIRST_DISPLAYED_LOCAL }, { 0x0E57, SET_TIMER_BEEP_COUNTDOWN_TIME_LOCAL },
			{ 0x0E58, SET_ONSCREEN_COUNTER_COLOUR_LOCAL } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		return true;
	}
}

// CLEO+'s Intelligence opcodes. CLEO+ caches every ped's task tree each frame from a hook; here the opcodes walk
// the ped's CTaskManager when asked, in the same order (5 primary then 5 secondary, each root to leaf), so the
// answers match without a per-frame cost.
#include "game.h"

namespace cleo::plus
{
	// CPedIntelligence holds its CTaskManager at +8: 5 primary tasks, then 6 secondary from +0x28
	// (CPedIntelligence::GetTaskFighting, CTaskManager::GetTaskSecondary, FindActiveTaskByType)
	const int kTaskManager = 0x8, kSecondary = 0x28, kLockOnTarget = 0x8e0;	// CPed::SetWeaponLockOnTarget
	static void (*ClearTasks)(void *, bool, bool);
	static void *(*GetSimplestActiveTask)(void *);

	static int TaskType(void *task) { return (*cast<int (**)(void *)>(*cast<uint8_t **>(task) + 0x28))(task); }
	static void *SubTask(void *task) { return (*cast<void *(**)(void *)>(*cast<uint8_t **>(task) + 0x18))(task); }
	static uint8_t *TaskManager(void *ped)
	{
		uint8_t *intelligence = ped ? At<uint8_t *>(ped, off::PedIntelligence) : NULL;
		return intelligence ? intelligence + kTaskManager : NULL;
	}

	enum
	{
		USING_GUN = 1, FIGHTING = 2, FALLEN = 4, ENTERING_CAR = 8, EXITING_CAR = 16, PRIMARY_ANIM = 32,
		SECONDARY_ANIM = 64, ROOT_NOT_IMPORTANT = 128, KILLING = 256
	};
	struct Tasks
	{
		unsigned flags = 0;
		void *killTarget = NULL;
	};

	static bool NotImportant(int type, void *ped)
	{
		switch (type)
		{
		case 912: case 709: case 725: case 711: case 401: case 917: case 1201: case 1207: case 1216: case 907: case 0:
		case 1: case 203: case 421: case 1214: case 1215: case 418: case 417: case 508: case 514: case 510: case 919:
		case 509: case 256:
			return true;
		case 927: case 909: case 908: case 910: case 911:	// fleeing, but not really running
			return At<int>(ped, off::MoveState) <= 4;
		}
		return false;
	}

	// What CLEO+'s CacheOnePedTask records, for one task; first is the root of the first task tree
	static void Note(Tasks &r, void *ped, void *task, bool secondary, bool first)
	{
		int type = TaskType(task), targetAt = 0;
		switch (type)
		{
		case 1101: case 1000: targetAt = 0x20; break;			// complex arrest, kill on foot: the ped they're given
		case 1100: case 506: case 507: targetAt = 0x10; break;	// simple tasks' first field
		case 1032: case 1105: case 505: targetAt = 0x18; break;	// complex tasks' first field
		case 208: case 209: r.flags |= FALLEN; break;
		case 1017: r.flags |= USING_GUN; break;
		case 1016: r.flags |= FIGHTING; break;
		case 701: case 700: r.flags |= ENTERING_CAR; break;
		case 714: case 704: case 716: r.flags |= EXITING_CAR; break;
		case 401: r.flags |= secondary ? SECONDARY_ANIM : PRIMARY_ANIM; break;
		}
		if (first && !(r.flags & KILLING))
		{
			void *sub = type == 243 ? SubTask(task) : task;	// in a group, what it does there
			if (sub && NotImportant(TaskType(sub), ped)) r.flags |= ROOT_NOT_IMPORTANT;
		}
		if (targetAt)
		{
			r.flags |= KILLING;
			r.killTarget = At<void *>(task, targetAt);
		}
	}

	// Calls visit(task, secondary) on every task until it returns true; returns that task
	template <typename F> static void *Walk(void *ped, F visit)
	{
		uint8_t *tm = TaskManager(ped);
		if (!tm) return NULL;
		for (int s = 0; s < 2; s++)
			for (int i = 0; i < 5; i++)
				for (void *task = At<void *>(tm, (s ? kSecondary : 0) + i * 8); task; task = SubTask(task))
					if (visit(task, s == 1)) return task;
		return NULL;
	}
	static Tasks Read(void *ped)
	{
		Tasks r;
		bool first = true;
		Walk(ped, [&](void *task, bool secondary) { Note(r, ped, task, secondary, first); first = false; return false; });
		return r;
	}
	static bool PlayingAnim(const Tasks &r, int include)
	{
		return (include == 1 && r.flags & PRIMARY_ANIM) || (include == 2 && r.flags & SECONDARY_ANIM) ||
			   (include == 3 && r.flags & (PRIMARY_ANIM | SECONDARY_ANIM));
	}

	OpcodeResult IS_CHAR_DOING_TASK_ID(Thread t)
	{
		void *ped = Ped(t);
		int type = GetInt(t);
		SetCondition(t, Walk(ped, [&](void *task, bool) { return TaskType(task) == type; }) != NULL);
		return OR_CONTINUE;
	}
	OpcodeResult GET_CHAR_TASK_POINTER_BY_ID(Thread t)
	{
		void *ped = Ped(t);
		int type = GetInt(t);
		void *task = Walk(ped, [&](void *task, bool) { return TaskType(task) == type; });
		SetInt(t, ToHandle(task));
		SetCondition(t, task != NULL);
		return OR_CONTINUE;
	}
	OpcodeResult GET_CHAR_KILL_TARGET_CHAR(Thread t)
	{
		void *ped = Ped(t);
		void *target = ped ? Read(ped).killTarget : NULL;
		// CLEO+ falls back on the ped the player targets; this is the one the player's weapon locks on
		if (!target && ped && At<int>(ped, off::PedType) <= 1) target = At<void *>(ped, kLockOnTarget);
		int ref = target && TypeOf(target) == ENTITY_PED ? g.GetPedRef(target) : -1;
		SetInt(t, ref);
		SetCondition(t, ref > 0);
		return OR_CONTINUE;
	}
	static OpcodeResult Flag(Thread t, unsigned flag)
	{
		void *ped = Ped(t);
		SetCondition(t, ped && Read(ped).flags & flag);
		return OR_CONTINUE;
	}
	OpcodeResult IS_CHAR_USING_GUN(Thread t) { return Flag(t, USING_GUN); }
	OpcodeResult IS_CHAR_FIGHTING(Thread t) { return Flag(t, FIGHTING); }
	OpcodeResult IS_CHAR_FALLEN_ON_GROUND(Thread t) { return Flag(t, FALLEN); }
	OpcodeResult IS_CHAR_ENTERING_ANY_CAR(Thread t) { return Flag(t, ENTERING_CAR); }
	OpcodeResult IS_CHAR_EXITING_ANY_CAR(Thread t) { return Flag(t, EXITING_CAR); }
	OpcodeResult IS_CHAR_PLAYING_ANY_SCRIPT_ANIMATION(Thread t)
	{
		void *ped = Ped(t);
		int include = GetInt(t);
		SetCondition(t, ped && PlayingAnim(Read(ped), include));
		return OR_CONTINUE;
	}
	OpcodeResult IS_CHAR_DOING_ANY_IMPORTANT_TASK(Thread t)
	{
		void *ped = Ped(t);
		int include = GetInt(t);
		bool result = true;
		if (ped)
		{
			Tasks r = Read(ped);
			if (r.flags & ROOT_NOT_IMPORTANT && !(r.flags & KILLING)) result = PlayingAnim(r, include);
		}
		SetCondition(t, result);
		return OR_CONTINUE;
	}
	OpcodeResult CLEAR_CHAR_PRIMARY_TASKS(Thread t)
	{
		void *ped = Ped(t);
		if (ped && At<void *>(ped, off::PedIntelligence)) ClearTasks(At<void *>(ped, off::PedIntelligence), true, false);
		return OR_CONTINUE;
	}
	OpcodeResult CLEAR_CHAR_SECONDARY_TASKS(Thread t)
	{
		void *ped = Ped(t);
		if (ped && At<void *>(ped, off::PedIntelligence)) ClearTasks(At<void *>(ped, off::PedIntelligence), false, true);
		return OR_CONTINUE;
	}
	OpcodeResult GET_CHAR_SIMPLEST_ACTIVE_TASK(Thread t)
	{
		uint8_t *tm = TaskManager(Ped(t));
		void *task = tm ? GetSimplestActiveTask(tm) : NULL;
		SetInt(t, task ? TaskType(task) : -1);
		SetInt(t, task ? ToHandle(task) : -1);
		SetCondition(t, task != NULL);
		return OR_CONTINUE;
	}

	bool RegisterIntelligence()
	{
		if (!Sym(ClearTasks, "_ZN16CPedIntelligence10ClearTasksEbb") ||
			!Sym(GetSimplestActiveTask, "_ZNK12CTaskManager21GetSimplestActiveTaskEv"))
			return false;
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0E42, IS_CHAR_DOING_TASK_ID }, { 0x0E43, GET_CHAR_TASK_POINTER_BY_ID }, { 0x0E44, GET_CHAR_KILL_TARGET_CHAR },
			{ 0x0E46, IS_CHAR_USING_GUN }, { 0x0E47, IS_CHAR_FIGHTING }, { 0x0E48, IS_CHAR_FALLEN_ON_GROUND },
			{ 0x0E49, IS_CHAR_ENTERING_ANY_CAR }, { 0x0E4A, IS_CHAR_EXITING_ANY_CAR },
			{ 0x0E4B, IS_CHAR_PLAYING_ANY_SCRIPT_ANIMATION }, { 0x0E4C, IS_CHAR_DOING_ANY_IMPORTANT_TASK },
			{ 0x0E96, CLEAR_CHAR_PRIMARY_TASKS }, { 0x0E97, CLEAR_CHAR_SECONDARY_TASKS }, { 0x0EFF, GET_CHAR_SIMPLEST_ACTIVE_TASK } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		return true;
	}
}

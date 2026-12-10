// CLEO+'s hook-based opcodes: script events, damage "last frame", extended entity vars and Input. The game
// functions CLEO+ patches inside are hooked by symbol at their entry or exit instead, which is where its patch
// points sit or what they amount to (noted where it differs).
#include "game.h"
#include <algorithm>
#include <list>
#include <unordered_map>
#include <vector>

namespace cleo::plus
{
	// -- per entity data, keyed by the entity and dropped by its destructor
	struct Vars
	{
		uint64_t id;
		std::vector<int32_t> data;
	};
	struct PedData
	{
		void *damager = NULL;
		int weapon = 0, part = 0;
		float intensity = 0;
		bool ignoreDamageAnims = false;
		std::list<Vars> vars;
	};
	struct CarData
	{
		void *damager = NULL;
		int type = 0;
		float intensity = 0;
		std::list<Vars> vars;
	};
	struct ObjectData
	{
		std::list<Vars> vars;
	};
	static std::unordered_map<void *, PedData> peds;
	static std::unordered_map<void *, CarData> cars;
	static std::unordered_map<void *, ObjectData> objects;

	// -- script events
	enum Event
	{
		SaveConfirmation, CharDelete, CharCreate, CarDelete, CarCreate, ObjectDelete, ObjectCreate, OnMenu, CharProcess,
		CarProcess, ObjectProcess, BuildingProcess, CharDamage, CarWeaponDamage, BulletImpact, BeforeGameProcess,
		AfterGameProcess, kEvents
	};
	struct ScriptEvent
	{
		Thread script;
		int32_t label;
		int32_t *vars[4];
	};
	static std::vector<ScriptEvent> events[kEvents];
	const int kScriptIp = 0x20, kScriptBaseIp = 0x18, kScriptWakeTime = 0x11c;
	static void (*ScriptProcess)(Thread);
	static uint8_t *scriptSpace;

	// The script runs from the event's label until RETURN_SCRIPT_EVENT, then goes on where it was
	static void Run(Event e, int32_t a = 0, int32_t b = 0, int32_t c = 0, int32_t d = 0)
	{
		if (events[e].empty()) return;
		std::vector<ScriptEvent> list = events[e];	// a handler may add or remove events
		for (ScriptEvent &ev : list)
		{
			ptr ip = At<ptr>(ev.script, kScriptIp);
			uint32_t wake = At<uint32_t>(ev.script, kScriptWakeTime);
			At<ptr>(ev.script, kScriptIp) = ev.label >= 0 ? scriptSpace + ev.label : At<ptr>(ev.script, kScriptBaseIp) - ev.label;
			At<uint32_t>(ev.script, kScriptWakeTime) = 0;
			const int32_t args[4] = { a, b, c, d };
			for (int i = 0; i < 4; i++)
				if (ev.vars[i]) *ev.vars[i] = args[i];
			ScriptProcess(ev.script);
			At<ptr>(ev.script, kScriptIp) = ip;
			At<uint32_t>(ev.script, kScriptWakeTime) = wake;
		}
	}
	static bool (*EntityPreRenderHooked)();
	static OpcodeResult AddEvent(Thread t, Event e, int nvars)
	{
		bool on = GetInt(t) != 0;
		int32_t label = GetInt(t);
		ScriptEvent ev = { t, label, {} };
		for (int i = 0; i < nvars; i++) ev.vars[i] = GetVarPointer(t);
		auto &list = events[e];
		if (on) list.push_back(ev);
		else	// the ones of this script and label, with these variables
			for (auto it = list.begin(); it != list.end();)
				if (it->script == t && it->label == label && std::equal(ev.vars, ev.vars + nvars, it->vars)) it = list.erase(it);
				else ++it;
		if (e == ObjectProcess || e == BuildingProcess) EntityPreRenderHooked();
		return OR_CONTINUE;
	}
	OpcodeResult RETURN_SCRIPT_EVENT(Thread t) { return OR_INTERRUPT; }
	OpcodeResult SET_SCRIPT_EVENT_SAVE_CONFIRMATION(Thread t) { return AddEvent(t, SaveConfirmation, 1); }
	OpcodeResult SET_SCRIPT_EVENT_CHAR_DELETE(Thread t) { return AddEvent(t, CharDelete, 1); }
	OpcodeResult SET_SCRIPT_EVENT_CHAR_CREATE(Thread t) { return AddEvent(t, CharCreate, 1); }
	OpcodeResult SET_SCRIPT_EVENT_CAR_DELETE(Thread t) { return AddEvent(t, CarDelete, 1); }
	OpcodeResult SET_SCRIPT_EVENT_CAR_CREATE(Thread t) { return AddEvent(t, CarCreate, 1); }
	OpcodeResult SET_SCRIPT_EVENT_OBJECT_DELETE(Thread t) { return AddEvent(t, ObjectDelete, 1); }
	OpcodeResult SET_SCRIPT_EVENT_OBJECT_CREATE(Thread t) { return AddEvent(t, ObjectCreate, 1); }
	OpcodeResult SET_SCRIPT_EVENT_ON_MENU(Thread t) { return AddEvent(t, OnMenu, 1); }
	OpcodeResult SET_SCRIPT_EVENT_CHAR_PROCESS(Thread t) { return AddEvent(t, CharProcess, 1); }
	OpcodeResult SET_SCRIPT_EVENT_CAR_PROCESS(Thread t) { return AddEvent(t, CarProcess, 1); }
	OpcodeResult SET_SCRIPT_EVENT_OBJECT_PROCESS(Thread t) { return AddEvent(t, ObjectProcess, 1); }
	OpcodeResult SET_SCRIPT_EVENT_BUILDING_PROCESS(Thread t) { return AddEvent(t, BuildingProcess, 1); }
	OpcodeResult SET_SCRIPT_EVENT_CHAR_DAMAGE(Thread t) { return AddEvent(t, CharDamage, 1); }
	OpcodeResult SET_SCRIPT_EVENT_CAR_WEAPON_DAMAGE(Thread t) { return AddEvent(t, CarWeaponDamage, 1); }
	OpcodeResult SET_SCRIPT_EVENT_BULLET_IMPACT(Thread t) { return AddEvent(t, BulletImpact, 4); }
	OpcodeResult SET_SCRIPT_EVENT_BEFORE_GAME_PROCESS(Thread t) { return AddEvent(t, BeforeGameProcess, 0); }
	OpcodeResult SET_SCRIPT_EVENT_AFTER_GAME_PROCESS(Thread t) { return AddEvent(t, AfterGameProcess, 0); }

	// -- game state the hooks keep
	static int saveSlot = -1, pendingSaveSlot = -1, scriptInits = 0;
	static bool pausedLastFrame = false;
	static bool *userPause, *codePause;
	static uint8_t *mobileMenu;
	// Input: GetPadState's 20 buttons as they were last frame; CPad's DisablePlayerControls bits CLEO+ owns
	const int kPadDisableControls = 0x110, kPadLastTimeTouched = 0x134;	// CPad::GetPedWalkLeftRight, CIdleCam
	static bool buttonsLastFrame[2][20];
	static bool disableControls[2], disableMovement[2], disabledControls[2], disabledMovement[2], disableCamera;
	static int cameraDepth;		// inside a follow camera's Process
	static int16_t (*GetPadState)(Thread, uint16_t, uint16_t);
	static uint8_t *(*GetPad)(int);

	static void UpdateInput()
	{
		for (int pad = 0; pad < 2; pad++)
		{
			for (int id = 0; id < 20; id++) buttonsLastFrame[pad][id] = GetPadState(0, pad, id) != 0;	// it doesn't use the script
			uint16_t &disable = At<uint16_t>(GetPad(pad), kPadDisableControls);
			if (disableMovement[pad]) { disable |= 1; disabledMovement[pad] = true; }
			else if (disabledMovement[pad]) { disable &= ~1; disabledMovement[pad] = false; }
			if (disableControls[pad]) { disable |= 2; disabledControls[pad] = true; }
			else if (disabledControls[pad]) { disable &= ~2; disabledControls[pad] = false; }
		}
	}

	// -- hooks
	template <typename F> static void ForEachPed(F f)
	{
		for (int index = 0, ref; (ref = NextInPool(*g.pedPool, g.GetPedRef, g.GetPed, index)) != -1;) f(g.GetPed(ref), ref);
	}

	static void (*GameProcess_)();
	static void GameProcess()
	{
		ClearDrawings();
		Run(BeforeGameProcess);
		// a ped CPed::PreRender skips, as CLEO+: state 50 isn't drawn
		if (!events[CharProcess].empty())
			ForEachPed([](void *ped, int ref) { if (At<int>(ped, off::PedState) == 50) Run(CharProcess, ref); });
		GameProcess_();
		if (!*userPause && !*codePause) pausedLastFrame = false;
		Run(AfterGameProcess);
	}
	static void (*ScriptsProcess_)();
	static void ScriptsProcess()
	{
		ScriptsProcess_();
		for (auto &p : peds) { p.second.damager = NULL; p.second.weapon = p.second.part = 0; p.second.intensity = 0; }
		for (auto &c : cars) { c.second.damager = NULL; c.second.type = 0; c.second.intensity = 0; }
	}
	static void (*PedPreRender_)(void *);
	static void PedPreRender(void *ped)
	{
		if (!events[CharProcess].empty()) Run(CharProcess, g.GetPedRef(ped));
		PedPreRender_(ped);
	}
	static void (*VehiclePreRender_)(void *);
	static void VehiclePreRender(void *car)
	{
		VehiclePreRender_(car);
		if (!events[CarProcess].empty()) Run(CarProcess, g.GetVehicleRef(car));
	}
	static void (*EntityPreRender_)(void *);
	static void EntityPreRender(void *e)
	{
		int type = TypeOf(e);
		if (type == ENTITY_BUILDING && !events[BuildingProcess].empty()) Run(BuildingProcess, ToHandle(e));
		else if (type == ENTITY_OBJECT && !events[ObjectProcess].empty()) Run(ObjectProcess, g.GetObjectRef(e));
		EntityPreRender_(e);
	}
	static bool HookEntityPreRender()	// it runs for everything drawn: only once a script wants it
	{
		static bool hooked = Hook("_ZN7CEntity9PreRenderEv", cast<void *>(EntityPreRender), &EntityPreRender_);
		return hooked;
	}
	static void (*PedCtor_)(void *, unsigned);
	static void PedCtor(void *ped, unsigned type)
	{
		PedCtor_(ped, type);
		if (!events[CharCreate].empty()) Run(CharCreate, g.GetPedRef(ped));
	}
	static void (*VehicleCtor_)(void *, uint8_t);
	static void VehicleCtor(void *car, uint8_t createdBy)
	{
		VehicleCtor_(car, createdBy);
		if (!events[CarCreate].empty()) Run(CarCreate, g.GetVehicleRef(car));
	}
	static void (*ObjectInit_)(void *);
	static void ObjectInit(void *object)
	{
		ObjectInit_(object);
		if (!events[ObjectCreate].empty()) Run(ObjectCreate, g.GetObjectRef(object));
	}
	static void (*PedDtor_)(void *);
	static void PedDtor(void *ped)
	{
		if (!events[CharDelete].empty()) Run(CharDelete, g.GetPedRef(ped));
		peds.erase(ped);
		OnPedDelete(ped);
		PedDtor_(ped);
	}
	static void (*VehicleDtor_)(void *);
	static void VehicleDtor(void *car)
	{
		if (!events[CarDelete].empty()) Run(CarDelete, g.GetVehicleRef(car));
		cars.erase(car);
		VehicleDtor_(car);
	}
	static void (*ObjectDtor_)(void *);
	static void ObjectDtor(void *object)
	{
		if (!events[ObjectDelete].empty()) Run(ObjectDelete, g.GetObjectRef(object));
		objects.erase(object);
		OnObjectDelete(object);
		ObjectDtor_(object);
	}
	// CPedDamageResponseCalculator: damager 0, damage 8, body part 0xc, weapon 0x10 (its constructor)
	static void (*ComputeDamageResponse_)(void *, void *, void *, bool);
	static void ComputeDamageResponse(void *calc, void *ped, void *response, bool speak)
	{
		ComputeDamageResponse_(calc, ped, response, speak);
		PedData &d = peds[ped];
		d.damager = At<void *>(calc, 0);
		d.intensity = At<float>(calc, 8);
		d.part = At<int>(calc, 0xc);
		d.weapon = At<int>(calc, 0x10);
		Run(CharDamage, g.GetPedRef(ped));
	}
	// shortcut: fires on every call with damage, also on a car that then takes none (CLEO+ patches past the checks)
	static void (*InflictDamage_)(void *, void *, int, float, V3);
	static void InflictDamage(void *car, void *damager, int type, float intensity, V3 at)
	{
		if (intensity != 0.0f)
		{
			CarData &d = cars[car];
			d.damager = damager;
			d.type = type;
			d.intensity = intensity;
			Run(CarWeaponDamage, g.GetVehicleRef(car));
		}
		InflictDamage_(car, damager, type, intensity, at);
	}
	static void (*ComputeDamageAnim_)(void *, void *, bool);
	static void ComputeDamageAnim(void *event, void *ped, bool b)
	{
		auto it = peds.find(ped);
		if (it != peds.end() && it->second.ignoreDamageAnims) return;
		ComputeDamageAnim_(event, ped, b);
	}
	static void (*DoBulletImpact_)(void *, void *, void *, V3 *, V3 *, void *, int);
	static void DoBulletImpact(void *weapon, void *owner, void *victim, V3 *start, V3 *end, void *colPoint, int i)
	{
		if (!events[BulletImpact].empty())
			Run(BulletImpact, ToHandle(owner), ToHandle(victim), At<int>(weapon, 0), ToHandle(colPoint));
		DoBulletImpact_(weapon, owner, victim, start, end, colPoint, i);
	}
	static bool (*GenericSave_)(int);
	static bool GenericSave(int slot)
	{
		saveSlot = slot;
		Run(SaveConfirmation, slot + 1);
		return GenericSave_(slot);
	}
	static void (*MenuLoadSlot_)(int);
	static void MenuLoadSlot(int slot)
	{
		pendingSaveSlot = slot;		// the load starts the scripts again, which takes it (ResetEvents)
		MenuLoadSlot_(slot);
	}
	// after everything of the frame, so events see a button as just pressed for one whole frame
	static void (*AfterFade_)();
	static void AfterFade()
	{
		AfterFade_();
		DrawAfterFade();
		UpdateInput();
	}
	static void (*MenuRender_)(void *);
	static void MenuRender(void *menu)
	{
		if (At<int>(menu, 0x24) || At<void *>(menu, 0x30))	// a screen is up (MobileMenu::Render draws nothing otherwise)
		{
			Run(OnMenu, !pausedLastFrame);
			pausedLastFrame = true;
			UpdateInput();
		}
		MenuRender_(menu);
	}
	// SET_CAMERA_CONTROL: the follow cameras read the touch camera through these four
	static void (*FollowPed_)(void *, const V3 &, float, float, float, bool);
	static void FollowPed(void *cam, const V3 &v, float a, float b, float c, bool d) { cameraDepth++; FollowPed_(cam, v, a, b, c, d); cameraDepth--; }
	static void (*FollowCar_)(void *, const V3 &, float, float, float, bool);
	static void FollowCar(void *cam, const V3 &v, float a, float b, float c, bool d) { cameraDepth++; FollowCar_(cam, v, a, b, c, d); cameraDepth--; }
	static void (*FollowPedMouse_)(void *, const V3 &, float, float, float);
	static void FollowPedMouse(void *cam, const V3 &v, float a, float b, float c) { cameraDepth++; FollowPedMouse_(cam, v, a, b, c); cameraDepth--; }
	static bool CameraOff() { return disableCamera && cameraDepth > 0; }
	static int16_t (*LookLeftRight_)(void *), (*LookUpDown_)(void *);
	static int16_t LookLeftRight(void *pad) { return CameraOff() ? 0 : LookLeftRight_(pad); }
	static int16_t LookUpDown(void *pad) { return CameraOff() ? 0 : LookUpDown_(pad); }
	static float (*AimLeftRight_)(void *, void *, bool *), (*AimUpDown_)(void *, void *, bool *);
	static float AimLeftRight(void *pad, void *ped, bool *b) { return CameraOff() ? 0.0f : AimLeftRight_(pad, ped, b); }
	static float AimUpDown(void *pad, void *ped, bool *b) { return CameraOff() ? 0.0f : AimUpDown_(pad, ped, b); }

	// -- opcodes on what the hooks keep
	OpcodeResult GET_CURRENT_SAVE_SLOT(Thread t) { SetInt(t, saveSlot + 1); return OR_CONTINUE; }
	OpcodeResult IS_GAME_FIRST_START(Thread t) { SetCondition(t, scriptInits <= 1); return OR_CONTINUE; }
	OpcodeResult GET_CHAR_DAMAGE_LAST_FRAME(Thread t)
	{
		void *ped = Ped(t);
		auto it = ped ? peds.find(ped) : peds.end();
		PedData none;
		const PedData &d = it != peds.end() ? it->second : none;
		SetInt(t, ToHandle(d.damager));
		SetInt(t, d.weapon);
		SetInt(t, d.part);
		SetFloat(t, d.intensity);
		SetCondition(t, d.intensity > 0.0f);
		return OR_CONTINUE;
	}
	OpcodeResult GET_CAR_WEAPON_DAMAGE_LAST_FRAME(Thread t)
	{
		void *car = Vehicle(t);
		auto it = car ? cars.find(car) : cars.end();
		CarData none;
		const CarData &d = it != cars.end() ? it->second : none;
		SetInt(t, d.damager && TypeOf(d.damager) == ENTITY_PED ? g.GetPedRef(d.damager) : -1);
		SetInt(t, d.type);
		SetFloat(t, d.intensity);
		SetCondition(t, d.intensity != 0.0f);
		return OR_CONTINUE;
	}
	OpcodeResult SET_CHAR_IGNORE_DAMAGE_ANIMS(Thread t)
	{
		void *ped = Ped(t);
		bool set = GetInt(t) == 1;
		if (ped) peds[ped].ignoreDamageAnims = set;
		return OR_CONTINUE;
	}

	// -- extended vars: CLEO+ names a set by CKeyGen::GetUppercaseKey, and "AUTO" by the script
	static uint32_t (*GetUppercaseKey)(const char *);
	static uint64_t VarsId(Thread t)
	{
		char buf[100];
		uint32_t key = GetUppercaseKey(ReadStringPointer(t, buf, sizeof(buf)));
		return key == 2949658545u ? uint64_t(t) : key;
	}
	static Vars *Find(std::list<Vars> &list, uint64_t id)
	{
		for (Vars &v : list)
			if (v.id == id) return &v;
		return NULL;
	}
	static OpcodeResult InitVars(Thread t, std::list<Vars> *list)
	{
		uint64_t id = VarsId(t);
		int total = GetInt(t);
		bool ok = list && total > 0;
		if (ok)
		{
			list->remove_if([&](const Vars &v) { return v.id == id; });
			list->push_back({ id, std::vector<int32_t>(total) });
		}
		SetCondition(t, ok);
		return OR_CONTINUE;
	}
	static OpcodeResult SetVar(Thread t, std::list<Vars> *list)
	{
		uint64_t id = VarsId(t);
		int var = GetInt(t) - 1;
		int32_t value = GetInt(t);
		Vars *v = list ? Find(*list, id) : NULL;
		bool ok = v && var >= 0 && var < int(v->data.size());	// CLEO+ writes past the set's end; not here
		if (ok) v->data[var] = value;
		SetCondition(t, ok);
		return OR_CONTINUE;
	}
	static OpcodeResult GetVar(Thread t, std::list<Vars> *list)
	{
		uint64_t id = VarsId(t);
		int var = GetInt(t) - 1;
		Vars *v = list ? Find(*list, id) : NULL;
		bool ok = v && var >= 0 && var < int(v->data.size());
		SetCondition(t, ok);
		SetInt(t, ok ? v->data[var] : 0);
		return OR_CONTINUE;
	}
	static std::list<Vars> *PedVars(Thread t) { void *e = Ped(t); return e ? &peds[e].vars : NULL; }
	static std::list<Vars> *CarVars(Thread t) { void *e = Vehicle(t); return e ? &cars[e].vars : NULL; }
	static std::list<Vars> *ObjectVars(Thread t) { void *e = Object(t); return e ? &objects[e].vars : NULL; }
	OpcodeResult INIT_EXTENDED_CHAR_VARS(Thread t) { return InitVars(t, PedVars(t)); }
	OpcodeResult SET_EXTENDED_CHAR_VAR(Thread t) { return SetVar(t, PedVars(t)); }
	OpcodeResult GET_EXTENDED_CHAR_VAR(Thread t) { return GetVar(t, PedVars(t)); }
	OpcodeResult INIT_EXTENDED_CAR_VARS(Thread t) { return InitVars(t, CarVars(t)); }
	OpcodeResult SET_EXTENDED_CAR_VAR(Thread t) { return SetVar(t, CarVars(t)); }
	OpcodeResult GET_EXTENDED_CAR_VAR(Thread t) { return GetVar(t, CarVars(t)); }
	OpcodeResult INIT_EXTENDED_OBJECT_VARS(Thread t) { return InitVars(t, ObjectVars(t)); }
	OpcodeResult SET_EXTENDED_OBJECT_VAR(Thread t) { return SetVar(t, ObjectVars(t)); }
	OpcodeResult GET_EXTENDED_OBJECT_VAR(Thread t) { return GetVar(t, ObjectVars(t)); }

	// -- Input. Android has no mouse wheel or Windows keys to ask about; buttons are what GetPadState reads
	static float *mouseAccelHorizontal;
	OpcodeResult IS_MOUSE_WHEEL_UP(Thread t) { SetCondition(t, false); return OR_CONTINUE; }
	OpcodeResult IS_MOUSE_WHEEL_DOWN(Thread t) { SetCondition(t, false); return OR_CONTINUE; }
	OpcodeResult GET_MOUSE_SENSIBILITY(Thread t) { SetFloat(t, *mouseAccelHorizontal); return OR_CONTINUE; }
	OpcodeResult IS_KEY_JUST_PRESSED(Thread t) { GetInt(t); SetCondition(t, false); return OR_CONTINUE; }
	static bool JustPressed(int pad, int id)
	{
		return pad >= 0 && pad < 2 && id >= 0 && id < 20 && GetPadState(0, pad, id) && !buttonsLastFrame[pad][id];
	}
	OpcodeResult IS_BUTTON_JUST_PRESSED(Thread t)
	{
		int pad = GetInt(t), id = GetInt(t);
		SetCondition(t, JustPressed(pad, id));
		return OR_CONTINUE;
	}
	OpcodeResult SET_CAMERA_CONTROL(Thread t) { disableCamera = GetInt(t) == 0; return OR_CONTINUE; }
	static bool (*GetTarget)(void *, bool);
	OpcodeResult IS_AIM_BUTTON_PRESSED(Thread t)
	{
		int pad = GetInt(t);
		SetCondition(t, pad >= 0 && pad < 2 && GetTarget(GetPad(pad), false));
		return OR_CONTINUE;
	}
	OpcodeResult SET_PLAYER_CONTROL_PAD(Thread t)
	{
		int pad = GetInt(t), set = GetInt(t);
		if (pad >= 0 && pad < 2) disableControls[pad] = !set;
		return OR_CONTINUE;
	}
	OpcodeResult SET_PLAYER_CONTROL_PAD_MOVEMENT(Thread t)
	{
		int pad = GetInt(t), set = GetInt(t);
		if (pad >= 0 && pad < 2) disableMovement[pad] = !set;
		return OR_CONTINUE;
	}
	OpcodeResult IS_ANY_FIRE_BUTTON_PRESSED(Thread t)
	{
		int pad = GetInt(t);
		SetCondition(t, pad >= 0 && pad < 2 && (GetPadState(0, pad, 17) || GetPadState(0, pad, 7)));	// circle, R2: the pad layout
		return OR_CONTINUE;
	}
	OpcodeResult IS_SELECT_MENU_JUST_PRESSED(Thread t) { SetCondition(t, JustPressed(0, 16)); return OR_CONTINUE; }	// cross
	OpcodeResult GET_TIME_NOT_TOUCHING_PAD(Thread t)
	{
		int pad = GetInt(t);
		SetInt(t, pad >= 0 && pad < 2 ? int(*g.timeMs - At<uint32_t>(GetPad(pad), kPadLastTimeTouched)) : 0);
		return OR_CONTINUE;
	}

	void ResetEvents()
	{
		for (auto &list : events) list.clear();
		peds.clear();
		cars.clear();
		objects.clear();
		for (int pad = 0; pad < 2; pad++) disableControls[pad] = disableMovement[pad] = false;
		disableCamera = false;
		scriptInits++;
		saveSlot = pendingSaveSlot;
		pendingSaveSlot = -1;
	}
	void ForgetScriptEvents(Thread t)
	{
		for (auto &list : events)
			list.erase(std::remove_if(list.begin(), list.end(), [&](const ScriptEvent &e) { return e.script == t; }), list.end());
	}

	bool RegisterEvents()
	{
		EntityPreRenderHooked = HookEntityPreRender;
		bool ok =
			Sym(ScriptProcess, "_ZN14CRunningScript7ProcessEv") && Sym(scriptSpace, "_ZN11CTheScripts11ScriptSpaceE") &&
			Sym(userPause, "_ZN6CTimer11m_UserPauseE") && Sym(codePause, "_ZN6CTimer11m_CodePauseE") &&
			Sym(GetPadState, "_ZN14CRunningScript11GetPadStateEtt") && Sym(GetPad, "_ZN4CPad6GetPadEi") &&
			Sym(GetTarget, "_ZN4CPad9GetTargetEb") && Sym(GetUppercaseKey, "_ZN7CKeyGen15GetUppercaseKeyEPKc") &&
			Sym(mouseAccelHorizontal, "_ZN7CCamera20m_fMouseAccelHorzntlE") &&
			Hook("_ZN5CGame7ProcessEv", cast<void *>(GameProcess), &GameProcess_) &&
			Hook("_ZN11CTheScripts7ProcessEv", cast<void *>(ScriptsProcess), &ScriptsProcess_) &&
			Hook("_ZN4CPed9PreRenderEv", cast<void *>(PedPreRender), &PedPreRender_) &&
			Hook("_ZN8CVehicle9PreRenderEv", cast<void *>(VehiclePreRender), &VehiclePreRender_) &&
			Hook("_ZN4CPedC2Ej", cast<void *>(PedCtor), &PedCtor_) &&
			Hook("_ZN8CVehicleC2Eh", cast<void *>(VehicleCtor), &VehicleCtor_) &&
			Hook("_ZN7CObject4InitEv", cast<void *>(ObjectInit), &ObjectInit_) &&
			Hook("_ZN4CPedD2Ev", cast<void *>(PedDtor), &PedDtor_) &&
			Hook("_ZN8CVehicleD2Ev", cast<void *>(VehicleDtor), &VehicleDtor_) &&
			Hook("_ZN7CObjectD2Ev", cast<void *>(ObjectDtor), &ObjectDtor_) &&
			Hook("_ZN28CPedDamageResponseCalculator21ComputeDamageResponseEP4CPedR18CPedDamageResponseb",
				 cast<void *>(ComputeDamageResponse), &ComputeDamageResponse_) &&
			Hook("_ZN8CVehicle13InflictDamageEP7CEntity11eWeaponTypef7CVector", cast<void *>(InflictDamage), &InflictDamage_) &&
			Hook("_ZN12CEventDamage17ComputeDamageAnimEP4CPedb", cast<void *>(ComputeDamageAnim), &ComputeDamageAnim_) &&
			Hook("_ZN7CWeapon14DoBulletImpactEP7CEntityS1_P7CVectorS3_P9CColPointi", cast<void *>(DoBulletImpact), &DoBulletImpact_) &&
			Hook("_ZN19CGenericGameStorage11GenericSaveEi", cast<void *>(GenericSave), &GenericSave_) &&
			Hook("_Z13Menu_LoadSloti", cast<void *>(MenuLoadSlot), &MenuLoadSlot_) &&
			Hook("_ZN10MobileMenu6RenderEv", cast<void *>(MenuRender), &MenuRender_) &&
			Hook("_Z22Render2dStuffAfterFadev", cast<void *>(AfterFade), &AfterFade_) &&
			Hook("_ZN4CCam20Process_FollowPed_SAERK7CVectorfffb", cast<void *>(FollowPed), &FollowPed_) &&
			Hook("_ZN4CCam20Process_FollowCar_SAERK7CVectorfffb", cast<void *>(FollowCar), &FollowCar_) &&
			Hook("_ZN4CCam26Process_FollowPedWithMouseERK7CVectorfff", cast<void *>(FollowPedMouse), &FollowPedMouse_) &&
			Hook("_ZN4CPad19LookAroundLeftRightEv", cast<void *>(LookLeftRight), &LookLeftRight_) &&
			Hook("_ZN4CPad16LookAroundUpDownEv", cast<void *>(LookUpDown), &LookUpDown_) &&
			Hook("_ZN4CPad18AimWeaponLeftRightEP4CPedPb", cast<void *>(AimLeftRight), &AimLeftRight_) &&
			Hook("_ZN4CPad15AimWeaponUpDownEP4CPedPb", cast<void *>(AimUpDown), &AimUpDown_);
		if (!ok) return false;
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0ED0, RETURN_SCRIPT_EVENT }, { 0x0ED1, SET_SCRIPT_EVENT_SAVE_CONFIRMATION }, { 0x0ED2, SET_SCRIPT_EVENT_CHAR_DELETE },
			{ 0x0ED3, SET_SCRIPT_EVENT_CHAR_CREATE }, { 0x0ED4, SET_SCRIPT_EVENT_CAR_DELETE }, { 0x0ED5, SET_SCRIPT_EVENT_CAR_CREATE },
			{ 0x0ED6, SET_SCRIPT_EVENT_OBJECT_DELETE }, { 0x0ED7, SET_SCRIPT_EVENT_OBJECT_CREATE }, { 0x0ED8, SET_SCRIPT_EVENT_ON_MENU },
			{ 0x0EDA, SET_SCRIPT_EVENT_CHAR_PROCESS }, { 0x0EDB, SET_SCRIPT_EVENT_CAR_PROCESS },
			{ 0x0EDC, SET_SCRIPT_EVENT_OBJECT_PROCESS }, { 0x0EDD, SET_SCRIPT_EVENT_BUILDING_PROCESS },
			{ 0x0EDE, SET_SCRIPT_EVENT_CHAR_DAMAGE }, { 0x0EDF, SET_SCRIPT_EVENT_CAR_WEAPON_DAMAGE },
			{ 0x0EE0, SET_SCRIPT_EVENT_BULLET_IMPACT }, { 0x0F0B, SET_SCRIPT_EVENT_BEFORE_GAME_PROCESS },
			{ 0x0F0C, SET_SCRIPT_EVENT_AFTER_GAME_PROCESS }, { 0x0E2C, GET_CURRENT_SAVE_SLOT }, { 0x0E2D, IS_GAME_FIRST_START },
			{ 0x0EB5, GET_CHAR_DAMAGE_LAST_FRAME }, { 0x0EB6, GET_CAR_WEAPON_DAMAGE_LAST_FRAME },
			{ 0x0ED9, SET_CHAR_IGNORE_DAMAGE_ANIMS }, { 0x0E14, INIT_EXTENDED_CHAR_VARS }, { 0x0E15, SET_EXTENDED_CHAR_VAR },
			{ 0x0E16, GET_EXTENDED_CHAR_VAR }, { 0x0E17, INIT_EXTENDED_CAR_VARS }, { 0x0E18, SET_EXTENDED_CAR_VAR },
			{ 0x0E19, GET_EXTENDED_CAR_VAR }, { 0x0E1A, INIT_EXTENDED_OBJECT_VARS }, { 0x0E1B, SET_EXTENDED_OBJECT_VAR },
			{ 0x0E1C, GET_EXTENDED_OBJECT_VAR }, { 0x0E10, IS_MOUSE_WHEEL_UP }, { 0x0E11, IS_MOUSE_WHEEL_DOWN },
			{ 0x0E23, GET_MOUSE_SENSIBILITY }, { 0x0E3D, IS_KEY_JUST_PRESSED }, { 0x0E3E, IS_BUTTON_JUST_PRESSED },
			{ 0x0E60, SET_CAMERA_CONTROL }, { 0x0E67, IS_AIM_BUTTON_PRESSED }, { 0x0E68, SET_PLAYER_CONTROL_PAD },
			{ 0x0E69, SET_PLAYER_CONTROL_PAD_MOVEMENT }, { 0x0E8D, IS_ANY_FIRE_BUTTON_PRESSED },
			{ 0x0E6E, IS_SELECT_MENU_JUST_PRESSED }, { 0x0F13, GET_TIME_NOT_TOUCHING_PAD } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		return true;
	}
}

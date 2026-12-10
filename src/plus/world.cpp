// CLEO+'s opcodes on the world rather than one entity: Misc.cpp's game state, camera, models, weapons and effects,
// and Environment, Screen, Types, ScriptEntities, Pickup, Colpoint, Audio, Coop and NoSave. What only Windows has
// (SA-MP, the clipboard) and the second player, which Android's touch controls can't drive, answer "not there".
#include "game.h"
#include <algorithm>
#include <cmath>
#include <dlfcn.h>
#include <set>

namespace cleo::plus
{
	static int32_t *scriptSpace, *onAMissionFlag;
	static bool *cutsceneRunning, *cheatsActive, *takePhoto, *displayHud, *dontDisplayRadar;
	static int32_t *itemToFlash, *exitEnterState;
	static uint32_t *frameCounter;
	static int16_t *oldWeather, *newWeather, *forcedWeather;
	static float *rain, *underWaterness, *mouseAccelH;
	static uint8_t *clockHours, *clockMinutes, *rsGlobal, *scriptSprites, *effectSystems, *pickups, *carGenerators;
	static uint8_t *streamingInfo, *usedObjects, *resourceManager, *pedColModel;
	static void **extraObjectsDir, *fxMan;
	static float (*GetDayNightBalance)();
	static void *(*GetWeaponInfo)(int, int8_t);
	static int8_t (*GetWeaponSkill)(void *, int);
	static int (*GetActualScriptThingIndex)(int, uint8_t);
	static void *(*FindFxSystemBP)(void *, const char *);
	static void (*AddParticle)(void *, V3 *, V3 *, float, void *, float, float, float, uint8_t);
	static void (*FxPrtMultCtor)(void *, float, float, float, float, float, float, float);
	static void (*RequestModel)(int, int), (*RequestSpecialModel)(int, const char *, int), (*RemoveModel)(int);
	static void (*SetMissionDoesntRequireModel)(int), (*LoadAllRequestedModels)(bool), (*RemoveAllUnusedModels)();
	static bool (*IsObjectInCdImage)(int);
	static void (*TimerSuspend)(), (*TimerResume)();
	static void (*AddToResourceManager)(void *, int, unsigned, void *);
	static bool (*RemoveFromResourceManager)(void *, int, unsigned, void *);
	static void *(*GetModelInfoByName)(const char *, int *);
	static void *(*AddPedModel)(int);
	static void (*SetColModel)(void *, void *, bool);
	static void *(*FindItem)(void *, const char *, unsigned &, unsigned &);
	static void (*PassTime)(unsigned);
	static void (*Find3rdPersonCamTargetVector)(void *, float, V3, V3 &, V3 &);
	static bool (*CalcScreenCoors)(const V3 &, V3 *, float *, float *, bool, bool);
	static bool (*ProcessLineOfSight)(const V3 &, const V3 &, void *, void *&, bool, bool, bool, bool, bool, bool, bool, bool);
	static void **ignoreEntity;
	static int (*GetActualPickupIndex)(int);
	static float (*GetEffectsVolume)(void *), (*GetMusicVolume)(void *);
	static void *audioHardware;
	static void *(*CreateObject)(int, bool);
	static void (*SetOrientation)(void *, float, float, float);
	static void (*UpdateRW)(void *), (*UpdateRwFrame)(void *), (*SetupBigBuilding)(void *);
	static void (*ClearSpaceForMissionEntity)(const V3 &, void *);
	static void (*WorldAdd)(void *);
	static float (*FindGroundZForCoord)(float, float);
	static float (*FindGroundZFor3DCoord)(float, float, float, bool *, void **);
	static float (*DistanceToBase)(void *);
	static ptr lastScript;
	std::set<int> specialCharacters;		// LOAD_SPECIAL_CHARACTER_FOR_ID's ids, for GET_MODEL_DOESNT_EXIST_IN_RANGE

	static uint8_t *Cam() { return g.camera + off::Cams + At<uint8_t>(g.camera, off::ActiveCam) * off::CamSize; }
	static RwMatrix *CameraMatrix() { return At<RwMatrix *>(g.camera, off::Matrix); }
	static void Out3(Thread t, V3 v) { SetFloat(t, v.x); SetFloat(t, v.y); SetFloat(t, v.z); }
	static V3 In3(Thread t) { V3 v; v.x = GetFloat(t); v.y = GetFloat(t); v.z = GetFloat(t); return v; }
	static V3 Transform(const RwMatrix *m, V3 p)
	{
		return { m->right.x * p.x + m->up.x * p.y + m->at.x * p.z + m->pos.x,
				 m->right.y * p.x + m->up.y * p.y + m->at.y * p.z + m->pos.y,
				 m->right.z * p.x + m->up.z * p.y + m->at.z * p.z + m->pos.z };
	}

	// -- game state
	OpcodeResult IS_ON_MISSION(Thread t) { SetCondition(t, *onAMissionFlag && scriptSpace[*onAMissionFlag / 4]); return OR_CONTINUE; }
	OpcodeResult SET_ON_MISSION(Thread t) { int v = GetInt(t); if (*onAMissionFlag) scriptSpace[*onAMissionFlag / 4] = v; return OR_CONTINUE; }
	OpcodeResult IS_ON_SAMP(Thread t) { SetCondition(t, false); return OR_CONTINUE; }
	OpcodeResult IS_ON_CUTSCENE(Thread t) { SetCondition(t, *cutsceneRunning); return OR_CONTINUE; }
	OpcodeResult IS_ON_SCRIPTED_CUTSCENE(Thread t) { SetCondition(t, At<bool>(g.camera, off::WideScreen)); return OR_CONTINUE; }
	OpcodeResult IS_CHEAT_ACTIVE(Thread t) { int i = GetInt(t); SetCondition(t, i >= 0 && i < 111 && cheatsActive[i]); return OR_CONTINUE; }
	OpcodeResult CHANGE_PLAYER_MONEY(Thread t)
	{
		int player = GetInt(t), mode = GetInt(t), value = GetInt(t);
		if (player < 0 || player > 1) return OR_CONTINUE;
		uint8_t *info = g.players + player * off::PlayerInfoSize;
		int32_t &money = At<int32_t>(info, off::Money);
		if (mode == 0) money = At<int32_t>(info, off::DisplayMoney) = value;
		else if (mode == 1) money += value;
		else if (mode == 2) money -= value;
		return OR_CONTINUE;
	}
	OpcodeResult PASS_TIME(Thread t) { PassTime(unsigned(GetInt(t))); return OR_CONTINUE; }
	OpcodeResult GET_TEXTURE_FROM_SPRITE(Thread t)
	{
		int id = GetInt(t);	// 038F's, from 1
		SetInt(t, id >= 1 && id <= 128 ? ToHandle(At<void *>(scriptSprites, (id - 1) * 8)) : 0);
		return OR_CONTINUE;
	}
	OpcodeResult GET_LOADED_LIBRARY(Thread t)
	{
		char buf[128];
		void *lib = dlopen(ReadStringPointer(t, buf, sizeof(buf)), RTLD_NOW | RTLD_NOLOAD);
		if (lib) dlclose(lib);	// NOLOAD took a reference
		SetInt(t, ToHandle(lib));
		SetCondition(t, lib != NULL);
		return OR_CONTINUE;
	}
	OpcodeResult READ_CLIPBOARD_DATA_TO(Thread t) { SkipParams(t, 2); SetCondition(t, false); return OR_CONTINUE; }
	OpcodeResult WRITE_CLIPBOARD_DATA_FROM(Thread t) { SkipParams(t, 2); SetCondition(t, false); return OR_CONTINUE; }

	// -- scripts: a script's handle, from GET_LAST_CREATED_CUSTOM_SCRIPT
	const int kScriptGosubStack = 0x28, kScriptGosubSp = 0x68, kScriptLocals = 0x6C;
	OpcodeResult SET_SCRIPT_VAR(Thread t)
	{
		uint8_t *script = GetPtr<uint8_t>(t);
		unsigned var = unsigned(GetInt(t));
		int32_t value = GetInt(t);
		if (script && var < 40) At<int32_t>(script, kScriptLocals + var * 4) = value;
		return OR_CONTINUE;
	}
	OpcodeResult GET_SCRIPT_VAR(Thread t)
	{
		uint8_t *script = GetPtr<uint8_t>(t);
		unsigned var = unsigned(GetInt(t));
		SetInt(t, script && var < 40 ? At<int32_t>(script, kScriptLocals + var * 4) : 0);
		return OR_CONTINUE;
	}
	OpcodeResult RETURN_TIMES(Thread t)
	{
		int times = GetInt(t);
		uint16_t &sp = At<uint16_t>(t, kScriptGosubSp);
		sp = uint16_t(std::max(0, int(sp) - times));
		Ip(t) = At<ptr>(t, kScriptGosubStack + sp * 8);
		return OR_CONTINUE;
	}
	OpcodeResult STREAM_CUSTOM_SCRIPT_FROM_LABEL(Thread t)
	{
		// as 0A92: the arguments after the label become the new script's first locals
		ptr s = StartScriptAt(t, GetInt(t));
		for (int i = 0; uint8_t type = OperandType(t); i++)
		{
			if (type >= 0x09 && type <= 0x13) { SkipParams(t, 1); continue; }	// a string has no room in a local
			int32_t v = GetInt(t);
			if (s && i < 40) At<int32_t>(s, kScriptLocals + i * 4) = v;
		}
		SkipVarArgs(t);
		lastScript = s;
		return OR_CONTINUE;
	}
	OpcodeResult GET_LAST_CREATED_CUSTOM_SCRIPT(Thread t) { SetInt(t, ToHandle(lastScript)); SetCondition(t, lastScript != NULL); return OR_CONTINUE; }

	// -- camera
	OpcodeResult GET_CURRENT_CAMERA_MODE(Thread t) { SetInt(t, At<int16_t>(Cam(), off::CamMode)); return OR_CONTINUE; }
	OpcodeResult GET_FADE_ALPHA(Thread t)
	{
		float a = At<float>(g.camera, off::FadeAlpha);
		SetFloat(t, a);
		SetCondition(t, a > 0.0f);
		return OR_CONTINUE;
	}
	OpcodeResult LOCATE_CAMERA_DISTANCE_TO_COORDINATES(Thread t)
	{
		V3 p = In3(t);
		float r = GetFloat(t);
		SetCondition(t, DistSq(At<V3>(Cam(), off::CamSource), p) <= r * r);
		return OR_CONTINUE;
	}
	OpcodeResult GET_OFFSET_FROM_CAMERA_IN_WORLD_COORDS(Thread t)
	{
		V3 offset = In3(t);
		RwMatrix *m = CameraMatrix();
		Out3(t, m ? Transform(m, offset) : V3{ 0, 0, 0 });
		return OR_CONTINUE;
	}
	OpcodeResult GET_OFFSET_FROM_MATRIX_IN_WORLD_COORDS(Thread t)
	{
		RwMatrix *m = GetPtr<RwMatrix>(t);
		V3 offset = In3(t);
		Out3(t, m ? Transform(m, offset) : V3{ 0, 0, 0 });
		return OR_CONTINUE;
	}
	OpcodeResult GET_THIRD_PERSON_CAMERA_TARGET(Thread t)
	{
		float range = GetFloat(t);
		V3 src = In3(t), cam = { 0, 0, 0 }, point = { 0, 0, 0 };
		Find3rdPersonCamTargetVector(g.camera, range, src, cam, point);
		Out3(t, cam);
		Out3(t, point);
		return OR_CONTINUE;
	}
	OpcodeResult GET_DISTANCE_MULTIPLIER(Thread t)
	{
		SetFloat(t, At<float>(g.camera, off::LodMultiplier));
		SetFloat(t, At<float>(g.camera, off::GenerationMultiplier));
		return OR_CONTINUE;
	}
	static float Angle(float a)
	{
		while (a < 0.0f) a += 360.0f;
		return a;
	}
	OpcodeResult GET_ACTIVE_CAMERA_ROTATION(Thread t)
	{
		RwMatrix *m = CameraMatrix();
		if (!m) { Out3(t, { 0, 0, 0 }); return OR_CONTINUE; }
		const float deg = 57.295776f;
		V3 r = m->right, u = m->up;
		float x = Angle(atan2f(r.z, sqrtf(r.x * r.x + r.y * r.y)) * -deg - 270.0f);
		float z = Angle(atan2f(r.x, r.y) * -deg - 180.0f);
		float y = Angle(atan2f(u.z, sqrtf(u.x * u.x + u.y * u.y)) * -deg - 270.0f);
		Out3(t, { x, y, z });
		return OR_CONTINUE;
	}
	OpcodeResult GET_CLOSEST_WATER_DISTANCE(Thread t)
	{
		SetFloat(t, At<float>(g.camera, off::DistanceToWater));
		SetFloat(t, At<float>(g.camera, off::HeightOfNearestWater));
		return OR_CONTINUE;
	}
	OpcodeResult GET_CAMERA_STRUCT(Thread t) { SetInt(t, ToHandle(g.camera)); SetInt(t, ToHandle(Cam())); return OR_CONTINUE; }
	OpcodeResult GET_CAMERA_ROTATION_INPUT_VALUES(Thread t)
	{
		SetFloat(t, At<float>(Cam(), off::CamBeta) * -57.295776f);
		SetFloat(t, At<float>(Cam(), off::CamAlpha) * 57.295776f);
		return OR_CONTINUE;
	}
	OpcodeResult SET_CAMERA_ROTATION_INPUT_VALUES(Thread t)
	{
		float x = GetFloat(t), y = GetFloat(t);
		At<float>(Cam(), off::CamBeta) = x * -0.01745329252f;
		At<float>(Cam(), off::CamAlpha) = y * 0.01745329252f;
		return OR_CONTINUE;
	}

	// -- models
	OpcodeResult GET_MODEL_TYPE(Thread t)
	{
		void *mi = ModelInfo(GetInt(t));
		SetInt(t, mi ? (*cast<int (**)(void *)>(*cast<uint8_t **>(mi) + off::GetModelTypeSlot))(mi) : -1);
		return OR_CONTINUE;
	}
	OpcodeResult GET_MODEL_INFO(Thread t)
	{
		void *mi = ModelInfo(GetInt(t));
		SetInt(t, ToHandle(mi));
		SetCondition(t, mi != NULL);
		return OR_CONTINUE;
	}
	OpcodeResult GET_MODEL_PED_TYPE_AND_STAT(Thread t)
	{
		void *mi = ModelInfo(GetInt(t));
		SetInt(t, mi ? At<int>(mi, off::PedModelPedType) : -1);
		SetInt(t, mi ? At<int>(mi, off::PedModelStatType) : -1);
		SetCondition(t, mi != NULL);
		return OR_CONTINUE;
	}
	OpcodeResult GET_MODEL_BY_NAME(Thread t)
	{
		char buf[128];
		int id = -1;
		void *mi = GetModelInfoByName(ReadStringPointer(t, buf, sizeof(buf)), &id);
		SetInt(t, id);
		SetCondition(t, mi && id > -1);
		return OR_CONTINUE;
	}
	OpcodeResult GET_MODEL_NAME_POINTER(Thread t)
	{
		void *mi = ModelInfo(GetInt(t));
		SetInt(t, mi ? ToHandle(cast<uint8_t *>(mi) + 0xc) : 0);	// the name CFileLoader copies in
		return OR_CONTINUE;
	}
	OpcodeResult IS_MODEL_AVAILABLE_BY_NAME(Thread t)
	{
		char buf[128];
		unsigned offset = 0, size = 0;
		const char *name = ReadStringPointer(t, buf, sizeof(buf));
		SetCondition(t, *extraObjectsDir && FindItem(*extraObjectsDir, name, offset, size));
		return OR_CONTINUE;
	}
	OpcodeResult GET_MODEL_DOESNT_EXIST_IN_RANGE(Thread t)
	{
		int start = GetInt(t), end = GetInt(t), found = -1;
		for (int id = std::max(start, 0); id <= end && id < 20000; id++)
		{
			bool loaded = At<uint8_t>(streamingInfo, id * 0x14 + 0x10) == 1;
			if (!IsObjectInCdImage(id) || (!loaded && specialCharacters.count(id))) { found = id; break; }
		}
		SetInt(t, found);
		SetCondition(t, found != -1);
		return OR_CONTINUE;
	}
	OpcodeResult REQUEST_PRIORITY_MODEL(Thread t)
	{
		int model = GetInt(t);
		RequestModel(model, 0x2 | 0x4 | 0x8);	// keep in memory, mission required, priority
		AddToResourceManager(resourceManager, model, 2, t);
		return OR_CONTINUE;
	}
	OpcodeResult LOAD_ALL_PRIORITY_MODELS_NOW(Thread t)
	{
		TimerSuspend();
		LoadAllRequestedModels(false);
		TimerResume();
		return OR_CONTINUE;
	}
	OpcodeResult LOAD_SPECIAL_CHARACTER_FOR_ID(Thread t)
	{
		int id = GetInt(t);
		char buf[128];
		const char *name = ReadStringPointer(t, buf, sizeof(buf));
		if (id < 0 || id >= 20000) return OR_CONTINUE;
		if (!ModelInfo(id))
		{
			uint8_t *mi = cast<uint8_t *>(AddPedModel(id));
			if (!mi) return OR_CONTINUE;
			SetColModel(mi, pedColModel, false);
			At<int>(mi, off::PedModelPedType) = 4;		// PED_TYPE_CIVMALE
			At<int>(mi, off::PedModelStatType) = 41;
			// the rest as the special characters' base model, CFileLoader::LoadPedObject's fields 0x50-0x73
			if (uint8_t *base = cast<uint8_t *>(ModelInfo(290)))
			{
				At<int>(mi, 0x50) = At<int>(base, 0x50);
				memcpy(mi + 0x5c, base + 0x5c, 0x74 - 0x5c);
			}
		}
		specialCharacters.insert(id);
		RequestSpecialModel(id, name, 0x2 | 0x4);
		AddToResourceManager(resourceManager, id, 2, t);
		return OR_CONTINUE;
	}
	OpcodeResult UNLOAD_SPECIAL_CHARACTER_FROM_ID(Thread t)
	{
		int id = GetInt(t);
		if (RemoveFromResourceManager(resourceManager, id, 2, t)) SetMissionDoesntRequireModel(id);
		void *mi = ModelInfo(id);
		if (mi && At<uint16_t>(mi, off::RefCount) == 0) RemoveModel(id);
		return OR_CONTINUE;
	}
	OpcodeResult REMOVE_ALL_UNUSED_MODELS(Thread t) { RemoveAllUnusedModels(); return OR_CONTINUE; }
	OpcodeResult REMOVE_MODEL_IF_UNUSED(Thread t)
	{
		int id = GetInt(t);
		void *mi = ModelInfo(id);
		if (mi && At<uint16_t>(mi, off::RefCount) == 0) RemoveModel(id);
		return OR_CONTINUE;
	}

	// -- weapons: CWeaponInfo has PC's layout (0x70, no pointers)
	OpcodeResult IS_WEAPON_FIRE_TYPE(Thread t)
	{
		int type = GetInt(t), fire = GetInt(t);
		void *wi = GetWeaponInfo(type, 1);
		SetCondition(t, wi && At<int>(wi, 0) == fire);
		return OR_CONTINUE;
	}
	OpcodeResult GET_CURRENT_CHAR_WEAPONINFO(Thread t)
	{
		void *ped = Ped(t);
		void *wi = NULL;
		if (ped)
		{
			int type = At<int>(cast<uint8_t *>(ped) + off::Weapons + At<int8_t>(ped, off::CurrentWeapon) * off::WeaponSize, off::WeaponType);
			wi = GetWeaponInfo(type, GetWeaponSkill(ped, type));
		}
		SetInt(t, ToHandle(wi));
		SetCondition(t, wi != NULL);
		return OR_CONTINUE;
	}
	OpcodeResult GET_WEAPONINFO(Thread t)
	{
		int id = GetInt(t), skill = GetInt(t);
		void *wi = NULL;
		if (id >= 0 && id < 70 && skill >= 0 && skill <= 3)	// CLEO+ passes anything else on, "unsafe": not here
			wi = GetWeaponInfo(id, id >= 22 && id <= 32 ? skill : 1);
		SetInt(t, ToHandle(wi));
		SetCondition(t, wi != NULL);
		return OR_CONTINUE;
	}
	static uint8_t *WeaponInfo(Thread t) { return GetPtr<uint8_t>(t); }
	OpcodeResult GET_WEAPONINFO_MODELS(Thread t)
	{
		uint8_t *wi = WeaponInfo(t);
		SetInt(t, wi ? At<int>(wi, 0xc) : -1);
		SetInt(t, wi ? At<int>(wi, 0x10) : -1);
		return OR_CONTINUE;
	}
	OpcodeResult GET_WEAPONINFO_FLAGS(Thread t) { uint8_t *wi = WeaponInfo(t); SetInt(t, wi ? At<int>(wi, 0x18) : 0); return OR_CONTINUE; }
	OpcodeResult GET_WEAPONINFO_ANIMGROUP(Thread t) { uint8_t *wi = WeaponInfo(t); SetInt(t, wi ? At<int>(wi, 0x1c) : 0); return OR_CONTINUE; }
	OpcodeResult GET_WEAPONINFO_TOTAL_CLIP(Thread t) { uint8_t *wi = WeaponInfo(t); SetInt(t, wi ? At<int16_t>(wi, 0x20) : 0); return OR_CONTINUE; }
	OpcodeResult GET_WEAPONINFO_FIRE_TYPE(Thread t) { uint8_t *wi = WeaponInfo(t); SetInt(t, wi ? At<int>(wi, 0) : 0); return OR_CONTINUE; }
	OpcodeResult GET_WEAPONINFO_SLOT(Thread t) { uint8_t *wi = WeaponInfo(t); SetInt(t, wi ? At<int>(wi, 0x14) : 0); return OR_CONTINUE; }

	// -- effects: CTheScripts::ScriptEffectSystemArray holds 16-byte { used, FxSystem_c * at 8 }
	static void *ScriptFx(int handle)
	{
		int i = handle >= 0 ? GetActualScriptThingIndex(handle, 1) : -1;
		return i >= 0 ? At<void *>(effectSystems, i * 16 + 8) : NULL;
	}
	OpcodeResult GET_FX_SYSTEM_POINTER(Thread t)
	{
		void *fx = ScriptFx(GetInt(t));
		SetInt(t, ToHandle(fx));
		SetCondition(t, fx != NULL);
		return OR_CONTINUE;
	}
	OpcodeResult ADD_FX_SYSTEM_PARTICLE(Thread t)
	{
		int handle = GetInt(t);
		V3 pos = In3(t), vel = In3(t);
		float size = GetFloat(t), brightness = GetFloat(t), r = GetFloat(t), gr = GetFloat(t), b = GetFloat(t),
			  a = GetFloat(t), lastFactor = GetFloat(t);
		if (void *fx = ScriptFx(handle))
		{
			alignas(16) uint8_t mult[64];	// FxPrtMult_c, read as the particle is made
			FxPrtMultCtor(mult, r, gr, b, a, size, 0.0f, lastFactor);
			AddParticle(fx, &pos, &vel, 0.0f, mult, -1.0f, brightness, 0.0f, 0);
		}
		return OR_CONTINUE;
	}
	OpcodeResult IS_FX_SYSTEM_AVAILABLE_WITH_NAME(Thread t)
	{
		char buf[128];
		SetCondition(t, FindFxSystemBP(fxMan, ReadStringPointer(t, buf, sizeof(buf))) != NULL);
		return OR_CONTINUE;
	}

	// -- Environment
	OpcodeResult GET_CURRENT_WEATHER(Thread t) { SetInt(t, *oldWeather); return OR_CONTINUE; }
	OpcodeResult GET_NEXT_WEATHER(Thread t) { SetInt(t, *newWeather); return OR_CONTINUE; }
	OpcodeResult SET_NEXT_WEATHER(Thread t) { *newWeather = int16_t(GetInt(t)); return OR_CONTINUE; }
	OpcodeResult GET_RAIN_INTENSITY(Thread t) { SetFloat(t, *rain); return OR_CONTINUE; }
	OpcodeResult SET_RAIN_INTENSITY(Thread t) { *rain = GetFloat(t); return OR_CONTINUE; }
	OpcodeResult GET_CURRENT_HOUR(Thread t) { SetInt(t, *clockHours); return OR_CONTINUE; }
	OpcodeResult GET_CURRENT_MINUTE(Thread t) { SetInt(t, *clockMinutes); return OR_CONTINUE; }
	OpcodeResult GET_DAY_NIGHT_BALANCE(Thread t) { SetFloat(t, GetDayNightBalance()); return OR_CONTINUE; }
	OpcodeResult GET_UNDERWATERNESS(Thread t) { SetFloat(t, *underWaterness); return OR_CONTINUE; }
	OpcodeResult GET_FORCED_WEATHER(Thread t)
	{
		SetInt(t, *forcedWeather);	// -1 when none, as CLEO+ also writes it
		SetCondition(t, *forcedWeather != -1);
		return OR_CONTINUE;
	}

	// -- Screen: positions in the game's 640x448 script space
	static float ScreenW() { return float(At<int>(rsGlobal, 0x8)); }
	static float ScreenH() { return float(At<int>(rsGlobal, 0xc)); }
	OpcodeResult GET_CURRENT_RESOLUTION(Thread t) { SetInt(t, At<int>(rsGlobal, 0x8)); SetInt(t, At<int>(rsGlobal, 0xc)); return OR_CONTINUE; }
	OpcodeResult GET_FIXED_XY_ASPECT_RATIO(Thread t)
	{
		float x = GetFloat(t), y = GetFloat(t);
		SetFloat(t, x / (ScreenW() / (ScreenH() * 1.33333333f)));
		SetFloat(t, y / 1.07142857f);
		return OR_CONTINUE;
	}
	OpcodeResult CONVERT_3D_TO_SCREEN_2D(Thread t)
	{
		V3 p = In3(t);
		bool nearClip = GetInt(t) != 0, farClip = GetFloat(t) != 0.0f;
		V3 s = { 0, 0, 0 };
		float w = 0, h = 0;
		bool ok = CalcScreenCoors(p, &s, &w, &h, farClip, nearClip);
		SetFloat(t, s.x / ScreenW() * 640.0f);
		SetFloat(t, s.y / ScreenH() * 448.0f);
		SetFloat(t, w / ScreenW() * 8.0f);
		SetFloat(t, h / ScreenH() * 8.0f);
		SetCondition(t, ok);
		return OR_CONTINUE;
	}
	static bool HudVisible() { return *displayHud && !At<bool>(g.camera, off::WideScreen) && !*takePhoto; }
	OpcodeResult IS_HUD_VISIBLE(Thread t) { SetCondition(t, HudVisible()); return OR_CONTINUE; }
	OpcodeResult IS_RADAR_VISIBLE(Thread t)
	{
		SetCondition(t, HudVisible() && *exitEnterState != 1 && *exitEnterState != 2 && !*dontDisplayRadar &&
							(*itemToFlash != 8 || (*frameCounter & 8)));
		return OR_CONTINUE;
	}

	// -- Types
	OpcodeResult GET_VEHICLE_SUBCLASS(Thread t) { void *v = Vehicle(t); SetInt(t, v ? At<int>(v, off::VehSubClass) : -1); return OR_CONTINUE; }
	OpcodeResult GET_ENTITY_TYPE(Thread t)
	{
		void *e = GetPtr<void>(t);
		const int types[] = { 0, 1, 4, 3, 2, 0, 0, 0 };	// building, object, ped, vehicle as CLEO+ numbers them
		SetInt(t, e ? types[TypeOf(e)] : 0);
		return OR_CONTINUE;
	}

	// -- ScriptEntities
	OpcodeResult IS_CAR_SCRIPT_CONTROLLED(Thread t) { void *v = Vehicle(t); SetCondition(t, v && At<uint8_t>(v, off::VehCreatedBy) == 2); return OR_CONTINUE; }
	OpcodeResult MARK_CAR_AS_NEEDED(Thread t) { if (void *v = Vehicle(t)) At<uint8_t>(v, off::VehCreatedBy) = 2; return OR_CONTINUE; }
	OpcodeResult IS_CHAR_SCRIPT_CONTROLLED(Thread t) { void *p = Ped(t); SetCondition(t, p && At<uint8_t>(p, off::PedCreatedBy) == 2); return OR_CONTINUE; }
	OpcodeResult MARK_CHAR_AS_NEEDED(Thread t) { if (void *p = Ped(t)) At<uint8_t>(p, off::PedCreatedBy) = 2; return OR_CONTINUE; }
	OpcodeResult IS_OBJECT_SCRIPT_CONTROLLED(Thread t)
	{
		void *o = Object(t);
		uint8_t by = o ? At<uint8_t>(o, off::ObjectCreatedBy) : 0;
		SetCondition(t, by == 2 || by == 6);	// OBJECT_MISSION, OBJECT_MISSION2
		return OR_CONTINUE;
	}
	OpcodeResult MARK_OBJECT_AS_NEEDED(Thread t) { if (void *o = Object(t)) At<uint8_t>(o, off::ObjectCreatedBy) = 6; return OR_CONTINUE; }	// a CLEO script's

	// -- Pickup: CPickups::aPickUps, 620 packed 0x24-byte entries
	const int kPickupSize = 0x24, kPickups = 620;
	OpcodeResult GET_PICKUP_THIS_COORD(Thread t)
	{
		V3 p = In3(t);
		bool onlyAvailable = GetInt(t) != 0;
		int found = 0;
		for (int i = 0; i < kPickups; i++)
		{
			uint8_t *pu = pickups + i * kPickupSize;
			const int16_t *c = cast<const int16_t *>(pu + 0x14);
			V3 q = { c[0] / 8.0f, c[1] / 8.0f, c[2] / 8.0f };
			if (DistSq(p, q) < 0.25f && (!onlyAvailable || At<uint8_t>(pu, 0x20)))
			{
				found = i | At<uint16_t>(pu, 0x1e) << 16;
				SetInt(t, found);
				SetCondition(t, true);
				return OR_CONTINUE;
			}
		}
		SetInt(t, 0);
		SetCondition(t, false);
		return OR_CONTINUE;
	}
	static uint8_t *Pickup(Thread t)
	{
		int i = GetActualPickupIndex(GetInt(t));
		return i >= 0 && i < kPickups ? pickups + i * kPickupSize : NULL;
	}
	OpcodeResult GET_PICKUP_MODEL(Thread t) { uint8_t *p = Pickup(t); SetInt(t, p ? At<int16_t>(p, 0x1c) : -1); SetCondition(t, p != NULL); return OR_CONTINUE; }
	OpcodeResult GET_PICKUP_POINTER(Thread t) { uint8_t *p = Pickup(t); SetInt(t, ToHandle(p)); SetCondition(t, p != NULL); return OR_CONTINUE; }
	OpcodeResult GET_PICKUP_TYPE(Thread t) { uint8_t *p = Pickup(t); SetInt(t, p ? At<uint8_t>(p, 0x20) : -1); SetCondition(t, p != NULL); return OR_CONTINUE; }

	// -- Colpoint: CColPoint has PC's layout (0x2c, no pointers)
	OpcodeResult GET_COLLISION_BETWEEN_POINTS(Thread t)
	{
		V3 from = In3(t), to = In3(t);
		bool f[8];
		for (bool &b : f) b = GetInt(t) != 0;
		void *ignore = GetPtr<void>(t);
		uint8_t *colPoint = GetPtr<uint8_t>(t);
		alignas(16) uint8_t own[64] = {};
		if (!colPoint) colPoint = own;	// the script needn't give one
		void *hit = NULL;
		*ignoreEntity = ignore;
		bool ok = ProcessLineOfSight(from, to, colPoint, hit, f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]);
		*ignoreEntity = NULL;
		Out3(t, ok ? At<V3>(colPoint, 0) : V3{ 0, 0, 0 });
		SetInt(t, ok ? ToHandle(hit) : 0);
		SetCondition(t, ok);
		return OR_CONTINUE;
	}
	OpcodeResult GET_COLPOINT_NORMAL_VECTOR(Thread t) { uint8_t *c = GetPtr<uint8_t>(t); Out3(t, c ? At<V3>(c, 0x10) : V3{ 0, 0, 0 }); return OR_CONTINUE; }
	OpcodeResult GET_COLPOINT_DEPTH(Thread t) { uint8_t *c = GetPtr<uint8_t>(t); SetFloat(t, c ? At<float>(c, 0x28) : 0.0f); return OR_CONTINUE; }
	OpcodeResult GET_COLPOINT_SURFACE(Thread t) { uint8_t *c = GetPtr<uint8_t>(t); SetInt(t, c ? c[0x23] : 0); return OR_CONTINUE; }
	OpcodeResult GET_COLPOINT_LIGHTING(Thread t)
	{
		uint8_t *c = GetPtr<uint8_t>(t);
		bool night = GetInt(t) != 0;
		SetInt(t, c ? (night ? c[0x25] & 0x0F : c[0x25] & 0xF0) : 0);
		return OR_CONTINUE;
	}
	OpcodeResult GET_COLPOINT_COORDINATES(Thread t) { uint8_t *c = GetPtr<uint8_t>(t); Out3(t, c ? At<V3>(c, 0) : V3{ 0, 0, 0 }); return OR_CONTINUE; }

	// -- Audio
	OpcodeResult GET_AUDIO_SFX_VOLUME(Thread t) { SetFloat(t, GetEffectsVolume(audioHardware)); return OR_CONTINUE; }
	OpcodeResult GET_AUDIO_RADIO_VOLUME(Thread t) { SetFloat(t, GetMusicVolume(audioHardware)); return OR_CONTINUE; }
	OpcodeResult GET_AUDIOSTREAM_INTERNAL(Thread t) { GetInt(t); SetInt(t, 0); return OR_CONTINUE; }	// no CLEO audio streams here

	// -- Coop: no second player on Android
	OpcodeResult SET_CHAR_SECOND_PLAYER(Thread t) { SkipParams(t, 3); return OR_CONTINUE; }
	OpcodeResult DISABLE_SECOND_PLAYER(Thread t) { GetInt(t); return OR_CONTINUE; }
	OpcodeResult FIX_TWO_PLAYERS_SEPARATED_CARS(Thread t) { GetInt(t); return OR_CONTINUE; }

	// -- NoSave
	OpcodeResult SET_CAR_GENERATOR_NO_SAVE(Thread t)
	{
		int ref = GetInt(t);
		if (ref >= 0 && ref < 500) carGenerators[ref * 0x20 + 0x1c] = 0xFF;	// an IPL's, so not saved
		return OR_CONTINUE;
	}
	OpcodeResult CREATE_OBJECT_NO_SAVE(Thread t)
	{
		int model = GetInt(t);
		V3 p = In3(t);
		int offset = GetInt(t), fixGround = GetInt(t);
		if (model < 0) model = At<int>(usedObjects, -model * 0x1c + 0x18);
		uint8_t *mi = cast<uint8_t *>(ModelInfo(model));
		void *o = mi ? CreateObject(model, true) : NULL;
		if (!o) { SetInt(t, -1); return OR_CONTINUE; }
		mi[0x26] = 0xFF;	// alpha
		At<uint8_t>(o, off::ObjectCreatedBy) = 6;
		if (p.z <= -100.0f) p.z = FindGroundZForCoord(p.x, p.y);
		else if (fixGround)
		{
			bool found = false;
			void *entity = NULL;
			float z = FindGroundZFor3DCoord(p.x, p.y, p.z, &found, &entity);
			if (found) p.z = z;
		}
		if (offset) p.z += DistanceToBase(o);
		Pos(o) = p;
		SetOrientation(o, 0, 0, 0);
		if (void *m = At<void *>(o, off::Matrix)) UpdateRW(m);
		UpdateRwFrame(o);
		if ((*cast<void *(**)(void *)>(*cast<uint8_t **>(mi) + 0x20))(mi)) SetupBigBuilding(o);	// AsLodAtomicModelInfoPtr
		ClearSpaceForMissionEntity(p, o);
		WorldAdd(o);
		SetInt(t, g.GetObjectRef(o));
		return OR_CONTINUE;
	}

	bool RegisterWorld()
	{
		bool ok =
			Sym(scriptSpace, "_ZN11CTheScripts11ScriptSpaceE") && Sym(onAMissionFlag, "_ZN11CTheScripts14OnAMissionFlagE") &&
			Sym(cutsceneRunning, "_ZN12CCutsceneMgr10ms_runningE") && Sym(cheatsActive, "_ZN6CCheat15m_aCheatsActiveE") &&
			Sym(takePhoto, "_ZN7CWeapon13ms_bTakePhotoE") && Sym(displayHud, "_ZN11CTheScripts11bDisplayHudE") &&
			Sym(dontDisplayRadar, "_ZN4CHud23bScriptDontDisplayRadarE") && Sym(itemToFlash, "_ZN4CHud13m_ItemToFlashE") &&
			Sym(exitEnterState, "_ZN17CEntryExitManager17ms_exitEnterStateE") &&
			Sym(frameCounter, "_ZN6CTimer14m_FrameCounterE") && Sym(oldWeather, "_ZN8CWeather14OldWeatherTypeE") &&
			Sym(newWeather, "_ZN8CWeather14NewWeatherTypeE") && Sym(forcedWeather, "_ZN8CWeather17ForcedWeatherTypeE") &&
			Sym(rain, "_ZN8CWeather4RainE") && Sym(underWaterness, "_ZN8CWeather14UnderWaternessE") &&
			Sym(mouseAccelH, "_ZN7CCamera20m_fMouseAccelHorzntlE") && Sym(clockHours, "_ZN6CClock18ms_nGameClockHoursE") &&
			Sym(clockMinutes, "_ZN6CClock20ms_nGameClockMinutesE") && Sym(rsGlobal, "RsGlobal") &&
			Sym(scriptSprites, "_ZN11CTheScripts13ScriptSpritesE") &&
			Sym(effectSystems, "_ZN11CTheScripts23ScriptEffectSystemArrayE") && Sym(pickups, "_ZN8CPickups8aPickUpsE") &&
			Sym(carGenerators, "_ZN17CTheCarGenerators17CarGeneratorArrayE") &&
			Sym(streamingInfo, "_ZN10CStreaming16ms_aInfoForModelE") && Sym(usedObjects, "_ZN11CTheScripts15UsedObjectArrayE") &&
			Sym(resourceManager, "_ZN11CTheScripts21ScriptResourceManagerE") &&
			Sym(pedColModel, "_ZN14CTempColModels15ms_colModelPed1E") &&
			Sym(extraObjectsDir, "_ZN10CStreaming19ms_pExtraObjectsDirE") && Sym(fxMan, "g_fxMan") &&
			Sym(GetDayNightBalance, "_Z18GetDayNightBalancev") &&
			Sym(GetWeaponInfo, "_ZN11CWeaponInfo13GetWeaponInfoE11eWeaponTypea") &&
			Sym(GetWeaponSkill, "_ZN4CPed14GetWeaponSkillE11eWeaponType") &&
			Sym(GetActualScriptThingIndex, "_ZN11CTheScripts25GetActualScriptThingIndexEih") &&
			Sym(FindFxSystemBP, "_ZN11FxManager_c14FindFxSystemBPEPc") &&
			Sym(AddParticle, "_ZN10FxSystem_c11AddParticleEP5RwV3dS1_fP11FxPrtMult_cfffh") &&
			Sym(FxPrtMultCtor, "_ZN11FxPrtMult_cC1Efffffff") && Sym(RequestModel, "_ZN10CStreaming12RequestModelEii") &&
			Sym(RequestSpecialModel, "_ZN10CStreaming19RequestSpecialModelEiPKci") &&
			Sym(RemoveModel, "_ZN10CStreaming11RemoveModelEi") &&
			Sym(SetMissionDoesntRequireModel, "_ZN10CStreaming28SetMissionDoesntRequireModelEi") &&
			Sym(LoadAllRequestedModels, "_ZN10CStreaming22LoadAllRequestedModelsEb") &&
			Sym(RemoveAllUnusedModels, "_ZN10CStreaming21RemoveAllUnusedModelsEv") &&
			Sym(IsObjectInCdImage, "_ZN10CStreaming17IsObjectInCdImageEi") && Sym(TimerSuspend, "_ZN6CTimer7SuspendEv") &&
			Sym(TimerResume, "_ZN6CTimer6ResumeEv") &&
			Sym(AddToResourceManager, "_ZN22CScriptResourceManager20AddToResourceManagerEijP14CRunningScript") &&
			Sym(RemoveFromResourceManager, "_ZN22CScriptResourceManager25RemoveFromResourceManagerEijP14CRunningScript") &&
			Sym(GetModelInfoByName, "_ZN10CModelInfo12GetModelInfoEPKcPi") && Sym(AddPedModel, "_ZN10CModelInfo11AddPedModelEi") &&
			Sym(SetColModel, "_ZN14CBaseModelInfo11SetColModelEP9CColModelb") &&
			Sym(FindItem, "_ZN10CDirectory8FindItemEPKcRjS2_") && Sym(PassTime, "_ZN10CGameLogic8PassTimeEj") &&
			Sym(Find3rdPersonCamTargetVector, "_ZN7CCamera28Find3rdPersonCamTargetVectorEf7CVectorRS0_S1_") &&
			Sym(CalcScreenCoors, "_ZN7CSprite15CalcScreenCoorsERK5RwV3dPS0_PfS4_bb") &&
			Sym(ProcessLineOfSight, "_ZN6CWorld18ProcessLineOfSightERK7CVectorS2_R9CColPointRP7CEntitybbbbbbbb") &&
			Sym(ignoreEntity, "_ZN6CWorld13pIgnoreEntityE") &&
			Sym(GetActualPickupIndex, "_ZN8CPickups20GetActualPickupIndexEi") && Sym(audioHardware, "AEAudioHardware") &&
			Sym(GetEffectsVolume, "_ZN16CAEAudioHardware29GetEffectsMasterScalingFactorEv") &&
			Sym(GetMusicVolume, "_ZN16CAEAudioHardware27GetMusicMasterScalingFactorEv") &&
			Sym(CreateObject, "_ZN7CObject6CreateEib") && Sym(SetOrientation, "_ZN10CPlaceable14SetOrientationEfff") &&
			Sym(UpdateRW, "_ZNK7CMatrix8UpdateRWEv") && Sym(UpdateRwFrame, "_ZN7CEntity13UpdateRwFrameEv") &&
			Sym(SetupBigBuilding, "_ZN7CEntity16SetupBigBuildingEv") &&
			Sym(ClearSpaceForMissionEntity, "_ZN11CTheScripts26ClearSpaceForMissionEntityERK7CVectorP7CEntity") &&
			Sym(WorldAdd, "_ZN6CWorld3AddEP7CEntity") && Sym(FindGroundZForCoord, "_ZN6CWorld19FindGroundZForCoordEff") &&
			Sym(FindGroundZFor3DCoord, "_ZN6CWorld21FindGroundZFor3DCoordEfffPbPP7CEntity") &&
			Sym(DistanceToBase, "_ZN7CEntity40GetDistanceFromCentreOfMassToBaseOfModelEv");
		if (!ok) return false;
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0E1D, IS_ON_MISSION }, { 0x0F16, SET_ON_MISSION }, { 0x0E20, IS_ON_SAMP }, { 0x0E25, IS_ON_CUTSCENE },
			{ 0x0EB7, IS_ON_SCRIPTED_CUTSCENE }, { 0x0E5D, IS_CHEAT_ACTIVE }, { 0x0E5E, CHANGE_PLAYER_MONEY },
			{ 0x0EBB, PASS_TIME }, { 0x0E3C, GET_TEXTURE_FROM_SPRITE }, { 0x0EFE, GET_LOADED_LIBRARY },
			{ 0x0B20, READ_CLIPBOARD_DATA_TO }, { 0x0B21, WRITE_CLIPBOARD_DATA_FROM }, { 0x0D2E, SET_SCRIPT_VAR },
			{ 0x0D2F, GET_SCRIPT_VAR }, { 0x0F0A, RETURN_TIMES }, { 0x0E6F, STREAM_CUSTOM_SCRIPT_FROM_LABEL },
			{ 0x0E70, GET_LAST_CREATED_CUSTOM_SCRIPT }, { 0x0E64, GET_CURRENT_CAMERA_MODE }, { 0x0EC7, GET_FADE_ALPHA },
			{ 0x0EBE, LOCATE_CAMERA_DISTANCE_TO_COORDINATES }, { 0x0EB2, GET_OFFSET_FROM_CAMERA_IN_WORLD_COORDS },
			{ 0x0D0A, GET_OFFSET_FROM_MATRIX_IN_WORLD_COORDS }, { 0x0F0E, GET_THIRD_PERSON_CAMERA_TARGET },
			{ 0x0F0F, GET_DISTANCE_MULTIPLIER }, { 0x0F10, GET_ACTIVE_CAMERA_ROTATION }, { 0x0F11, GET_CLOSEST_WATER_DISTANCE },
			{ 0x0F12, GET_CAMERA_STRUCT }, { 0x0F14, GET_CAMERA_ROTATION_INPUT_VALUES },
			{ 0x0F15, SET_CAMERA_ROTATION_INPUT_VALUES }, { 0x0E7F, GET_MODEL_TYPE }, { 0x0EF8, GET_MODEL_INFO },
			{ 0x0EBA, GET_MODEL_PED_TYPE_AND_STAT }, { 0x0E9C, GET_MODEL_BY_NAME }, { 0x0F17, GET_MODEL_NAME_POINTER },
			{ 0x0E9D, IS_MODEL_AVAILABLE_BY_NAME }, { 0x0E9E, GET_MODEL_DOESNT_EXIST_IN_RANGE },
			{ 0x0E98, REQUEST_PRIORITY_MODEL }, { 0x0E99, LOAD_ALL_PRIORITY_MODELS_NOW },
			{ 0x0E9A, LOAD_SPECIAL_CHARACTER_FOR_ID }, { 0x0E9B, UNLOAD_SPECIAL_CHARACTER_FROM_ID },
			{ 0x0E9F, REMOVE_ALL_UNUSED_MODELS }, { 0x0EA3, REMOVE_MODEL_IF_UNUSED }, { 0x0E26, IS_WEAPON_FIRE_TYPE },
			{ 0x0E83, GET_CURRENT_CHAR_WEAPONINFO }, { 0x0E84, GET_WEAPONINFO }, { 0x0E85, GET_WEAPONINFO_MODELS },
			{ 0x0E86, GET_WEAPONINFO_FLAGS }, { 0x0E87, GET_WEAPONINFO_ANIMGROUP }, { 0x0E88, GET_WEAPONINFO_TOTAL_CLIP },
			{ 0x0E89, GET_WEAPONINFO_FIRE_TYPE }, { 0x0E8A, GET_WEAPONINFO_SLOT }, { 0x0EBF, GET_FX_SYSTEM_POINTER },
			{ 0x0EC0, ADD_FX_SYSTEM_PARTICLE }, { 0x0EC1, IS_FX_SYSTEM_AVAILABLE_WITH_NAME },
			{ 0x0D59, GET_CURRENT_WEATHER }, { 0x0E04, GET_NEXT_WEATHER }, { 0x0E05, SET_NEXT_WEATHER },
			{ 0x0E06, GET_RAIN_INTENSITY }, { 0x0E07, SET_RAIN_INTENSITY }, { 0x0E40, GET_CURRENT_HOUR },
			{ 0x0E41, GET_CURRENT_MINUTE }, { 0x0E6C, GET_DAY_NIGHT_BALANCE }, { 0x0E6D, GET_UNDERWATERNESS },
			{ 0x0EB0, GET_FORCED_WEATHER }, { 0x0E0E, GET_CURRENT_RESOLUTION }, { 0x0E0F, GET_FIXED_XY_ASPECT_RATIO },
			{ 0x0E3F, CONVERT_3D_TO_SCREEN_2D }, { 0x0EB9, IS_HUD_VISIBLE }, { 0x0EB8, IS_RADAR_VISIBLE },
			{ 0x0E12, GET_VEHICLE_SUBCLASS }, { 0x0E13, GET_ENTITY_TYPE }, { 0x0E08, IS_CAR_SCRIPT_CONTROLLED },
			{ 0x0E09, MARK_CAR_AS_NEEDED }, { 0x0E0A, IS_CHAR_SCRIPT_CONTROLLED }, { 0x0E0B, MARK_CHAR_AS_NEEDED },
			{ 0x0E0C, IS_OBJECT_SCRIPT_CONTROLLED }, { 0x0E0D, MARK_OBJECT_AS_NEEDED }, { 0x0E33, GET_PICKUP_THIS_COORD },
			{ 0x0E34, GET_PICKUP_MODEL }, { 0x0E38, GET_PICKUP_POINTER }, { 0x0E39, GET_PICKUP_TYPE },
			{ 0x0D3A, GET_COLLISION_BETWEEN_POINTS }, { 0x0D3B, GET_COLPOINT_NORMAL_VECTOR }, { 0x0D3E, GET_COLPOINT_DEPTH },
			{ 0x0D3C, GET_COLPOINT_SURFACE }, { 0x0E6B, GET_COLPOINT_LIGHTING }, { 0x0EE1, GET_COLPOINT_COORDINATES },
			{ 0x0E21, GET_AUDIO_SFX_VOLUME }, { 0x0E22, GET_AUDIO_RADIO_VOLUME }, { 0x0E3B, GET_AUDIOSTREAM_INTERNAL },
			{ 0x0EA0, SET_CHAR_SECOND_PLAYER }, { 0x0EA1, DISABLE_SECOND_PLAYER }, { 0x0EA2, FIX_TWO_PLAYERS_SEPARATED_CARS },
			{ 0x0E02, SET_CAR_GENERATOR_NO_SAVE }, { 0x0E01, CREATE_OBJECT_NO_SAVE } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		return true;
	}
}

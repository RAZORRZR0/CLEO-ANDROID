// CLEO+ Misc.cpp's ped, vehicle and object opcodes, and CLEO 4's pointer opcodes (0A96-0A98, 0AEA-0AEC) that
// scripts pair with the entity ones. An invalid handle reads as zero instead of crashing the game.
#include "game.h"
#include <cmath>

namespace cleo::plus
{
	Game g;
	static void (*SetRwObjectAlpha)(void *, int);
	static bool (*OurPedCanSeeThisEntity)(void *, void *, bool);
	static void (*ObjectDamage)(void *, float, V3 *, V3 *, void *, int);
	static float (*DistanceToBase)(void *);
	static void (*SetWindowOpenFlag)(void *, uint8_t), (*ClearWindowOpenFlag)(void *, uint8_t);
	static float (*FindGroundZFor3DCoord)(float, float, float, bool *, void **);
	static bool (*ProcessVerticalLine)(const V3 &, float, void *, void *&, bool, bool, bool, bool, bool, bool, void *);
	static void (*SetClumpAlpha)(void *, int);
	static float (*GetDayNightBalance)();

	bool InitGame()
	{
		return Sym(g.GetPed, "_ZN6CPools6GetPedEi") && Sym(g.GetVehicle, "_ZN6CPools10GetVehicleEi") &&
			   Sym(g.GetObject, "_ZN6CPools9GetObjectEi") && Sym(g.GetPedRef, "_ZN6CPools9GetPedRefEP4CPed") &&
			   Sym(g.GetVehicleRef, "_ZN6CPools13GetVehicleRefEP8CVehicle") &&
			   Sym(g.GetObjectRef, "_ZN6CPools12GetObjectRefEP7CObject") &&
			   Sym(g.pedPool, "_ZN6CPools11ms_pPedPoolE") && Sym(g.vehiclePool, "_ZN6CPools15ms_pVehiclePoolE") &&
			   Sym(g.objectPool, "_ZN6CPools14ms_pObjectPoolE") && Sym(g.players, "_ZN6CWorld7PlayersE") &&
			   Sym(g.camera, "TheCamera") && Sym(g.modelInfo, "_ZN10CModelInfo16ms_modelInfoPtrsE") &&
			   Sym(g.timeMs, "_ZN6CTimer22m_snTimeInMillisecondsE");
	}

	void *Ped(Thread t) { return g.GetPed(GetInt(t)); }
	void *Vehicle(Thread t) { return g.GetVehicle(GetInt(t)); }
	void *Object(Thread t) { return g.GetObject(GetInt(t)); }

	V3 &Pos(void *e)
	{
		void *m = At<void *>(e, off::Matrix);
		return m ? At<V3>(m, 0x30) : At<V3>(e, off::PlacementPos);
	}

	void *ModelInfo(int model) { return model >= 0 && model < 20000 ? g.modelInfo[model] : NULL; }

	int NextInPool(uint8_t *pool, int (*ref)(void *), void *(*get)(int), int &index)
	{
		uint8_t *byteMap = At<uint8_t *>(pool, 0x8);
		for (int size = At<int>(pool, 0x10); index >= 0 && index < size; index++)
		{
			if (byteMap[index] & 0x80) continue;
			void *e = get((index << 8) | byteMap[index]);
			index++;
			if (e) return ref(e);
		}
		return -1;
	}

	static RwMatrix *MatrixOf(void *e) { return At<RwMatrix *>(e, off::Matrix); }
	static float Heading(void *e)
	{
		RwMatrix *m = MatrixOf(e);
		return m ? atan2f(-m->up.x, m->up.y) : At<float>(e, off::PlacementPos + 12);
	}
	static void SetCoords(void *e, float x, float y, float z) { Pos(e) = { x, y, z }; }

#define ENTITY_OP(name, get) OpcodeResult name(Thread t) { void *e = get(t); if (!e) { SetCondition(t, false);
#define END return OR_CONTINUE; }

	// -- simple fields
	ENTITY_OP(GET_CHAR_PEDSTATE, Ped) SetInt(t, 0); return OR_CONTINUE; } SetInt(t, At<int>(e, off::PedState)); END
	ENTITY_OP(GET_CHAR_MOVE_STATE, Ped) SetInt(t, 0); return OR_CONTINUE; } SetInt(t, At<int>(e, off::MoveState)); END
	ENTITY_OP(SET_CHAR_ARRESTED, Ped) return OR_CONTINUE; } At<int>(e, off::PedState) = 63; END	// PEDSTATE_ARRESTED
	ENTITY_OP(IS_CHAR_ON_FIRE, Ped) return OR_CONTINUE; } SetCondition(t, At<void *>(e, off::PedFire) != NULL); END
	ENTITY_OP(GET_CHAR_STAT_ID, Ped) SetInt(t, -1); return OR_CONTINUE; }
		void *stats = At<void *>(e, off::PedStats); SetInt(t, stats ? At<int>(stats, 0) : -1); END
	ENTITY_OP(GET_CHAR_FEAR, Ped) SetInt(t, 0); return OR_CONTINUE; }
		void *stats = At<void *>(e, off::PedStats); SetInt(t, stats ? At<uint8_t>(stats, 0x24) : 0); END	// no pointers: PC's
	ENTITY_OP(GET_CHAR_RANDOM_SEED, Ped) SetInt(t, 0); return OR_CONTINUE; } SetInt(t, At<uint16_t>(e, off::RandomSeed)); END
	ENTITY_OP(GET_CAR_RANDOM_SEED, Vehicle) SetInt(t, 0); return OR_CONTINUE; } SetInt(t, At<uint16_t>(e, off::RandomSeed)); END
	ENTITY_OP(GET_OBJECT_RANDOM_SEED, Object) SetInt(t, 0); return OR_CONTINUE; } SetInt(t, At<uint16_t>(e, off::RandomSeed)); END
	ENTITY_OP(GET_CHAR_COLLISION_SURFACE, Ped) SetInt(t, 0); return OR_CONTINUE; } SetInt(t, At<uint8_t>(e, off::ContactSurface)); END
	ENTITY_OP(GET_CAR_COLLISION_SURFACE, Vehicle) SetInt(t, 0); return OR_CONTINUE; } SetInt(t, At<uint8_t>(e, off::ContactSurface)); END
	ENTITY_OP(GET_CHAR_COLLISION_LIGHTING, Ped) SetFloat(t, 0); return OR_CONTINUE; } SetFloat(t, At<float>(e, off::SurfaceBrightness)); END
	ENTITY_OP(GET_CAR_COLLISION_LIGHTING, Vehicle) SetFloat(t, 0); return OR_CONTINUE; } SetFloat(t, At<float>(e, off::SurfaceBrightness)); END
	ENTITY_OP(GET_CAR_COLLISION_INTENSITY, Vehicle) SetFloat(t, 0); SetCondition(t, false); return OR_CONTINUE; }
		float v = At<float>(e, off::DamageIntensity); SetFloat(t, v); SetCondition(t, v > 0.0f); END
	ENTITY_OP(GET_CAR_COLLISION_COORDINATES, Vehicle) for (int i = 0; i < 3; i++) SetFloat(t, 0); return OR_CONTINUE; }
		V3 p = At<V3>(e, off::LastCollisionPos); SetFloat(t, p.x); SetFloat(t, p.y); SetFloat(t, p.z); END
	ENTITY_OP(GET_CAR_PEDALS, Vehicle) SetFloat(t, 0); SetFloat(t, 0); return OR_CONTINUE; }
		SetFloat(t, At<float>(e, off::GasPedal)); SetFloat(t, At<float>(e, off::BrakePedal)); END
	ENTITY_OP(GET_CAR_ANIMGROUP, Vehicle) SetInt(t, 0); return OR_CONTINUE; } SetInt(t, At<uint8_t>(At<void *>(e, off::Handling), off::AnimGroup)); END
	ENTITY_OP(GET_CAR_VALUE, Vehicle) SetInt(t, 0); return OR_CONTINUE; } SetInt(t, At<int>(At<void *>(e, off::Handling), off::MonetaryValue)); END
	ENTITY_OP(IS_CAR_CONVERTIBLE, Vehicle) return OR_CONTINUE; }
		SetCondition(t, At<uint32_t>(At<void *>(e, off::Handling), off::ModelFlags) & 0x800); END	// MF_CONVERTIBLE
	ENTITY_OP(IS_CAR_OWNED_BY_PLAYER, Vehicle) return OR_CONTINUE; } SetCondition(t, At<uint64_t>(e, off::VehicleFlags) >> 17 & 1); END
	ENTITY_OP(SET_CAR_OWNED_BY_PLAYER, Vehicle) GetInt(t); return OR_CONTINUE; }
		uint64_t &f = At<uint64_t>(e, off::VehicleFlags); f = GetInt(t) == 1 ? f | 1ull << 17 : f & ~(1ull << 17); END
	ENTITY_OP(IS_CHAR_WEAPON_VISIBLE_SET, Ped) SetCondition(t, true); return OR_CONTINUE; }
		void *data = At<void *>(e, off::PlayerData); SetCondition(t, !data || At<uint16_t>(data, off::RenderWeaponBits) >> 12 & 1); END

	static int Proofs(void *e, int bit) { return At<uint32_t>(e, off::PhysicalFlags) >> bit & 1; }
	static void ProofsOut(Thread t, void *e)
	{
		// bullet, fire, explosion, collision, melee: CPhysical's flag bits
		const int bits[] = { 18, 19, 23, 20, 21 };
		for (int b : bits) SetInt(t, e ? Proofs(e, b) : 0);
	}
	OpcodeResult GET_CHAR_PROOFS(Thread t) { ProofsOut(t, Ped(t)); return OR_CONTINUE; }
	OpcodeResult GET_CAR_PROOFS(Thread t) { ProofsOut(t, Vehicle(t)); return OR_CONTINUE; }
	OpcodeResult GET_OBJECT_PROOFS(Thread t) { ProofsOut(t, Object(t)); return OR_CONTINUE; }

	static void ReallyInAir(Thread t, void *e) { SetCondition(t, e && !Proofs(e, 9) && !Proofs(e, 8)); }	// solid surface, water
	OpcodeResult IS_CHAR_REALLY_IN_AIR(Thread t) { ReallyInAir(t, Ped(t)); return OR_CONTINUE; }
	OpcodeResult IS_CAR_REALLY_IN_AIR(Thread t) { ReallyInAir(t, Vehicle(t)); return OR_CONTINUE; }
	OpcodeResult IS_OBJECT_REALLY_IN_AIR(Thread t) { ReallyInAir(t, Object(t)); return OR_CONTINUE; }

	// -- health and weapons
	static float MaxHealth(void *ped)
	{
		int type = At<int>(ped, off::PedType);
		return type <= 1 ? float(At<uint8_t>(g.players + type * off::PlayerInfoSize, off::MaxHealth)) : At<float>(ped, off::PedMaxHealth);
	}
	ENTITY_OP(GET_CHAR_MAX_HEALTH, Ped) SetFloat(t, 0); return OR_CONTINUE; } SetFloat(t, MaxHealth(e)); END
	ENTITY_OP(GET_CHAR_HEALTH_PERCENT, Ped) SetFloat(t, 0); return OR_CONTINUE; }
		SetFloat(t, At<float>(e, off::PedHealth) / MaxHealth(e) * 100.0f); END

	static uint8_t *ActiveWeapon(void *ped) { return cast<uint8_t *>(ped) + off::Weapons + At<int8_t>(ped, off::CurrentWeapon) * off::WeaponSize; }
	ENTITY_OP(GET_CHAR_WEAPON_STATE, Ped) SetInt(t, 0); return OR_CONTINUE; } SetInt(t, At<int>(ActiveWeapon(e), off::WeaponState)); END
	ENTITY_OP(GET_CHAR_WEAPON_CLIP, Ped) SetInt(t, 0); return OR_CONTINUE; } SetInt(t, At<int>(ActiveWeapon(e), off::WeaponClip)); END

	ENTITY_OP(GET_TIME_CHAR_IS_DEAD, Ped) SetInt(t, -1); return OR_CONTINUE; }
		uint32_t state = At<uint32_t>(e, off::PedState);
		SetInt(t, state == 54 || state == 55 ? int(*g.timeMs - At<uint32_t>(e, off::PedDeathTime)) : -1); END	// DIE, DEAD
	ENTITY_OP(GET_TIME_CAR_IS_DEAD, Vehicle) SetInt(t, -1); return OR_CONTINUE; }
		SetInt(t, At<float>(e, off::VehHealth) <= 0.0f ? int(*g.timeMs - At<uint32_t>(e, off::VehDeathTime)) : -1); END
	ENTITY_OP(DONT_DELETE_CHAR_UNTIL_TIME, Ped) GetInt(t); return OR_CONTINUE; }
		uint32_t time = GetInt(t) + *g.timeMs; uint32_t &f = At<uint32_t>(e, off::PedKeepUntil); if (f < time) f = time; END
	ENTITY_OP(DONT_DELETE_CAR_UNTIL_TIME, Vehicle) GetInt(t); return OR_CONTINUE; }
		uint32_t time = GetInt(t) + *g.timeMs; uint32_t &f = At<uint32_t>(e, off::VehKeepUntil); if (f < time) f = time; END

	// -- vehicles
	ENTITY_OP(GET_TRAILER_FROM_CAR, Vehicle) SetInt(t, -1); return OR_CONTINUE; }
		void *v = At<void *>(e, off::Trailer); int ref = v ? g.GetVehicleRef(v) : -1; SetInt(t, ref); SetCondition(t, ref != -1); END
	ENTITY_OP(GET_CAR_FROM_TRAILER, Vehicle) SetInt(t, -1); return OR_CONTINUE; }
		void *v = At<void *>(e, off::Tractor); int ref = v ? g.GetVehicleRef(v) : -1; SetInt(t, ref); SetCondition(t, ref != -1); END
	ENTITY_OP(CAR_HORN, Vehicle) return OR_CONTINUE; }
		At<uint32_t>(e, off::Horn) = 1;
		(*cast<void (**)(void *)>(*cast<uint8_t **>(e) + off::PlayCarHornSlot))(e); END
	ENTITY_OP(SET_CAR_ALARM, Vehicle) GetInt(t); return OR_CONTINUE; }
		int mode = GetInt(t); if (mode >= 0 && mode <= 2) At<uint16_t>(e, off::Alarm) = mode == 0 ? 0 : mode == 1 ? 0xFFFF : 0xFFFE; END
	ENTITY_OP(GET_CAR_ALARM, Vehicle) SetInt(t, -1); return OR_CONTINUE; }
		uint16_t a = At<uint16_t>(e, off::Alarm); SetInt(t, a == 0 ? 0 : a == 0xFFFF ? 1 : 2); END
	ENTITY_OP(SET_CAR_DOOR_WINDOW_STATE, Vehicle) GetInt(t); GetInt(t); return OR_CONTINUE; }
		uint8_t door = uint8_t(GetInt(t)); if (GetInt(t)) SetWindowOpenFlag(e, door); else ClearWindowOpenFlag(e, door); END
	ENTITY_OP(DOES_CAR_HAVE_PART_NODE, Vehicle) GetInt(t); return OR_CONTINUE; }
		int node = GetInt(t);	// CAutomobile's, as on PC
		SetCondition(t, node >= 0 && node < 25 && At<void *>(e, off::CarNodes + node * 8) != NULL); END

	static V3 FromObjectSpace(void *e, V3 p)
	{
		RwMatrix *m = MatrixOf(e);
		if (!m) { V3 &o = Pos(e); return { o.x + p.x, o.y + p.y, o.z + p.z }; }
		return { m->right.x * p.x + m->up.x * p.y + m->at.x * p.z + m->pos.x,
				 m->right.y * p.x + m->up.y * p.y + m->at.y * p.z + m->pos.y,
				 m->right.z * p.x + m->up.z * p.y + m->at.z * p.z + m->pos.z };
	}
	OpcodeResult GET_CAR_DUMMY_COORD(Thread t)
	{
		void *v = Vehicle(t);
		int dummy = GetInt(t), world = GetInt(t), invertX = GetInt(t);
		V3 p = { 0, 0, 0 };
		void *mi = v ? ModelInfo(At<int16_t>(v, off::ModelIndex)) : NULL;
		void *vs = mi ? At<void *>(mi, off::VehicleStruct) : NULL;
		if (vs && dummy >= 0 && dummy < 15) p = At<V3>(vs, dummy * 12);
		bool found = p.x != 0.0f && p.y != 0.0f && p.z != 0.0f;
		if (invertX) p.x = -p.x;
		if (world && v) p = FromObjectSpace(v, p);
		SetFloat(t, p.x); SetFloat(t, p.y); SetFloat(t, p.z);
		SetCondition(t, found);
		return OR_CONTINUE;
	}

	// -- position and alpha
	ENTITY_OP(SET_CHAR_COORDINATES_SIMPLE, Ped) SkipParams(t, 3); return OR_CONTINUE; }
		float x = GetFloat(t), y = GetFloat(t), z = GetFloat(t); SetCoords(e, x, y, z); END
	ENTITY_OP(SET_CAR_COORDINATES_SIMPLE, Vehicle) SkipParams(t, 3); return OR_CONTINUE; }
		float x = GetFloat(t), y = GetFloat(t), z = GetFloat(t); SetCoords(e, x, y, z); END

	static void ModelAlpha(Thread t, void *e)
	{
		int alpha = GetInt(t);
		bool ok = e && At<void *>(e, off::RwObject);
		if (ok) SetRwObjectAlpha(e, alpha);
		SetCondition(t, ok);
	}
	OpcodeResult SET_CAR_MODEL_ALPHA(Thread t) { ModelAlpha(t, Vehicle(t)); return OR_CONTINUE; }
	OpcodeResult SET_CHAR_MODEL_ALPHA(Thread t) { ModelAlpha(t, Ped(t)); return OR_CONTINUE; }
	OpcodeResult SET_OBJECT_MODEL_ALPHA(Thread t) { ModelAlpha(t, Object(t)); return OR_CONTINUE; }

	ENTITY_OP(GET_OBJECT_CENTRE_OF_MASS_TO_BASE_OF_MODEL, Object) SetFloat(t, 0); return OR_CONTINUE; } SetFloat(t, DistanceToBase(e)); END
	OpcodeResult SIMULATE_OBJECT_DAMAGE(Thread t)
	{
		void *o = Object(t);
		float damage = GetFloat(t);
		int type = GetInt(t);
		if (o) ObjectDamage(o, damage, NULL, NULL, NULL, type);
		return OR_CONTINUE;
	}

	OpcodeResult FIX_CHAR_GROUND_BRIGHTNESS_AND_FADE_IN(Thread t)
	{
		void *ped = Ped(t);
		int ground = GetInt(t), brightness = GetInt(t), fade = GetInt(t);
		if (!ped) return OR_CONTINUE;
		if (fade && At<void *>(ped, off::RwObject)) SetClumpAlpha(At<void *>(ped, off::RwObject), 0);
		V3 &pos = Pos(ped);
		if (ground)
		{
			bool found = false;
			void *entity = NULL;
			float z = FindGroundZFor3DCoord(pos.x, pos.y, pos.z, &found, &entity);
			if (found) pos.z = DistanceToBase(ped) + z;
		}
		if (brightness)
		{
			alignas(16) uint8_t colPoint[64] = {};	// CColPoint, PC's layout
			void *entity = NULL;
			if (ProcessVerticalLine(pos, -100.0f, colPoint, entity, true, false, false, true, false, false, NULL))
			{
				uint8_t lighting = colPoint[0x25];
				float day = float(lighting & 0xF), night = float(lighting >> 4);
				if (night < 0.001f) night = day * 0.9f;
				else if (day < 0.001f) day = fminf(night * 1.1f, 1.0f);
				float balance = GetDayNightBalance();
				At<float>(ped, off::SurfaceBrightness) = day * (1.0f / 30.0f) * (1.0f - balance) + night * (1.0f / 30.0f) * balance;
			}
		}
		return OR_CONTINUE;
	}

	// -- distances
	static OpcodeResult Locate(Thread t, void *a, void *b)
	{
		float r = GetFloat(t);
		SetCondition(t, a && b && DistSq(Pos(a), Pos(b)) <= r * r);
		return OR_CONTINUE;
	}
	OpcodeResult LOCATE_CHAR_DISTANCE_TO_CHAR(Thread t) { void *a = Ped(t), *b = Ped(t); return Locate(t, a, b); }
	OpcodeResult LOCATE_CHAR_DISTANCE_TO_CAR(Thread t) { void *a = Ped(t), *b = Vehicle(t); return Locate(t, a, b); }
	OpcodeResult LOCATE_CHAR_DISTANCE_TO_OBJECT(Thread t) { void *a = Ped(t), *b = Object(t); return Locate(t, a, b); }
	OpcodeResult LOCATE_CAR_DISTANCE_TO_OBJECT(Thread t) { void *a = Vehicle(t), *b = Object(t); return Locate(t, a, b); }
	OpcodeResult LOCATE_CAR_DISTANCE_TO_CAR(Thread t) { void *a = Vehicle(t), *b = Vehicle(t); return Locate(t, a, b); }
	OpcodeResult LOCATE_OBJECT_DISTANCE_TO_OBJECT(Thread t) { void *a = Object(t), *b = Object(t); return Locate(t, a, b); }
	static OpcodeResult LocateCoords(Thread t, void *e)
	{
		V3 p; p.x = GetFloat(t); p.y = GetFloat(t); p.z = GetFloat(t);
		float r = GetFloat(t);
		SetCondition(t, e && DistSq(Pos(e), p) <= r * r);
		return OR_CONTINUE;
	}
	OpcodeResult LOCATE_CHAR_DISTANCE_TO_COORDINATES(Thread t) { return LocateCoords(t, Ped(t)); }
	OpcodeResult LOCATE_CAR_DISTANCE_TO_COORDINATES(Thread t) { return LocateCoords(t, Vehicle(t)); }
	OpcodeResult LOCATE_OBJECT_DISTANCE_TO_COORDINATES(Thread t) { return LocateCoords(t, Object(t)); }
	OpcodeResult LOCATE_ENTITY_DISTANCE_TO_ENTITY(Thread t) { void *a = GetPtr<void>(t), *b = GetPtr<void>(t); return Locate(t, a, b); }
	OpcodeResult GET_ENTITY_COORDINATES(Thread t)
	{
		void *e = GetPtr<void>(t);
		V3 p = e ? Pos(e) : V3{ 0, 0, 0 };
		SetFloat(t, p.x); SetFloat(t, p.y); SetFloat(t, p.z);
		return OR_CONTINUE;
	}
	OpcodeResult GET_ENTITY_HEADING(Thread t) { void *e = GetPtr<void>(t); SetFloat(t, e ? Heading(e) : 0.0f); return OR_CONTINUE; }

	// -- pools
	static bool IsCop(void *p)
	{
		int16_t model = At<int16_t>(p, off::ModelIndex);
		return At<int>(p, off::PedType) == 6 || (model >= 280 && model <= 288);	// the police garage's peds aren't PED_TYPE_COP
	}
	static void *ClosestCop(void *except, V3 pos, float radius, int alive, int inCar, int onFoot, void *seenBy)
	{
		void *closest = NULL;
		float best = 0.0f;
		for (int index = 0, ref; (ref = NextInPool(*g.pedPool, g.GetPedRef, g.GetPed, index)) != -1;)
		{
			void *p = g.GetPed(ref);
			if (p == except) continue;
			if (At<void *>(p, off::PedVehicle) ? onFoot && !inCar : inCar && !onFoot) continue;
			if (alive && At<float>(p, off::PedHealth) <= 0.0f) continue;
			float d = DistSq(Pos(p), pos);
			if (radius < 1000.0f && d > radius * radius) continue;
			if (!IsCop(p)) continue;
			if (seenBy && !OurPedCanSeeThisEntity(p, seenBy, false)) continue;
			if (closest && best < d) continue;
			closest = p; best = d;
		}
		return closest;
	}
	OpcodeResult GET_CLOSEST_COP_NEAR_CHAR(Thread t)
	{
		void *ped = Ped(t);
		float radius = GetFloat(t);
		int alive = GetInt(t), inCar = GetInt(t), onFoot = GetInt(t), seenInFront = GetInt(t);
		void *cop = ped ? ClosestCop(ped, Pos(ped), radius, alive, inCar, onFoot, seenInFront ? ped : NULL) : NULL;
		SetInt(t, cop ? g.GetPedRef(cop) : -1);
		SetCondition(t, cop != NULL);
		return OR_CONTINUE;
	}
	OpcodeResult GET_CLOSEST_COP_NEAR_POS(Thread t)
	{
		V3 pos; pos.x = GetFloat(t); pos.y = GetFloat(t); pos.z = GetFloat(t);
		float radius = GetFloat(t);
		int alive = GetInt(t), inCar = GetInt(t), onFoot = GetInt(t);
		void *cop = ClosestCop(NULL, pos, radius, alive, inCar, onFoot, NULL);
		SetInt(t, cop ? g.GetPedRef(cop) : -1);
		SetCondition(t, cop != NULL);
		return OR_CONTINUE;
	}
	static OpcodeResult NextAny(Thread t, uint8_t **pool, int (*ref)(void *), void *(*get)(int))
	{
		int index = GetInt(t);
		int found = NextInPool(*pool, ref, get, index);
		SetInt(t, index);
		SetInt(t, found);
		SetCondition(t, found != -1);
		return OR_CONTINUE;
	}
	OpcodeResult GET_ANY_CHAR_NO_SAVE_RECURSIVE(Thread t) { return NextAny(t, g.pedPool, g.GetPedRef, g.GetPed); }
	OpcodeResult GET_ANY_CAR_NO_SAVE_RECURSIVE(Thread t) { return NextAny(t, g.vehiclePool, g.GetVehicleRef, g.GetVehicle); }
	OpcodeResult GET_ANY_OBJECT_NO_SAVE_RECURSIVE(Thread t) { return NextAny(t, g.objectPool, g.GetObjectRef, g.GetObject); }

	// -- CLEO 4's: an entity's pointer, as a handle, and back
	OpcodeResult GET_PED_POINTER(Thread t) { SetInt(t, ToHandle(Ped(t))); return OR_CONTINUE; }
	OpcodeResult GET_VEHICLE_POINTER(Thread t) { SetInt(t, ToHandle(Vehicle(t))); return OR_CONTINUE; }
	OpcodeResult GET_OBJECT_POINTER(Thread t) { SetInt(t, ToHandle(Object(t))); return OR_CONTINUE; }
	static OpcodeResult Ref(Thread t, int (*ref)(void *), int type)
	{
		void *e = GetPtr<void>(t);
		SetInt(t, e && TypeOf(e) == type ? ref(e) : -1);
		return OR_CONTINUE;
	}
	OpcodeResult GET_PED_REF(Thread t) { return Ref(t, g.GetPedRef, ENTITY_PED); }
	OpcodeResult GET_VEHICLE_REF(Thread t) { return Ref(t, g.GetVehicleRef, ENTITY_VEHICLE); }
	OpcodeResult GET_OBJECT_REF(Thread t) { return Ref(t, g.GetObjectRef, ENTITY_OBJECT); }

	bool RegisterEntity()
	{
		if (!InitGame() || !Sym(SetRwObjectAlpha, "_ZN7CEntity16SetRwObjectAlphaEi") ||
			!Sym(OurPedCanSeeThisEntity, "_ZN4CPed22OurPedCanSeeThisEntityEP7CEntityb") ||
			!Sym(ObjectDamage, "_ZN7CObject12ObjectDamageEfP7CVectorS1_P7CEntity11eWeaponType") ||
			!Sym(DistanceToBase, "_ZN7CEntity40GetDistanceFromCentreOfMassToBaseOfModelEv") ||
			!Sym(SetWindowOpenFlag, "_ZN8CVehicle17SetWindowOpenFlagEh") ||
			!Sym(ClearWindowOpenFlag, "_ZN8CVehicle19ClearWindowOpenFlagEh") ||
			!Sym(FindGroundZFor3DCoord, "_ZN6CWorld21FindGroundZFor3DCoordEfffPbPP7CEntity") ||
			!Sym(ProcessVerticalLine, "_ZN6CWorld19ProcessVerticalLineERK7CVectorfR9CColPointRP7CEntitybbbbbbP15CStoredCollPoly") ||
			!Sym(SetClumpAlpha, "_ZN18CVisibilityPlugins13SetClumpAlphaEP7RpClumpi") ||
			!Sym(GetDayNightBalance, "_Z18GetDayNightBalancev"))
			return false;
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0A96, GET_PED_POINTER }, { 0x0A97, GET_VEHICLE_POINTER }, { 0x0A98, GET_OBJECT_POINTER },
			{ 0x0AEA, GET_PED_REF }, { 0x0AEB, GET_VEHICLE_REF }, { 0x0AEC, GET_OBJECT_REF },
			{ 0x0E24, FIX_CHAR_GROUND_BRIGHTNESS_AND_FADE_IN }, { 0x0E32, SET_CHAR_COORDINATES_SIMPLE },
			{ 0x0E59, GET_TRAILER_FROM_CAR }, { 0x0E5A, GET_CAR_FROM_TRAILER }, { 0x0E5B, GET_CAR_DUMMY_COORD },
			{ 0x0E5F, CAR_HORN }, { 0x0E61, SET_CAR_ALARM }, { 0x0E00, GET_CAR_ALARM }, { 0x0D39, GET_CHAR_MAX_HEALTH },
			{ 0x0E5C, GET_CHAR_HEALTH_PERCENT }, { 0x0E65, GET_CAR_COLLISION_INTENSITY },
			{ 0x0E66, GET_CAR_COLLISION_COORDINATES }, { 0x0D0F, SET_CAR_MODEL_ALPHA }, { 0x0D10, SET_CHAR_MODEL_ALPHA },
			{ 0x0D11, SET_OBJECT_MODEL_ALPHA }, { 0x0D33, SET_CAR_DOOR_WINDOW_STATE },
			{ 0x0E71, GET_OBJECT_CENTRE_OF_MASS_TO_BASE_OF_MODEL }, { 0x0E82, DOES_CAR_HAVE_PART_NODE },
			{ 0x0E8B, GET_CHAR_WEAPON_STATE }, { 0x0E8C, GET_CHAR_WEAPON_CLIP }, { 0x0E8E, GET_CHAR_COLLISION_SURFACE },
			{ 0x0E8F, GET_CHAR_COLLISION_LIGHTING }, { 0x0E90, GET_CAR_COLLISION_SURFACE },
			{ 0x0E91, GET_CAR_COLLISION_LIGHTING }, { 0x0E92, IS_CHAR_REALLY_IN_AIR }, { 0x0E93, IS_CAR_REALLY_IN_AIR },
			{ 0x0E94, IS_OBJECT_REALLY_IN_AIR }, { 0x0E95, SIMULATE_OBJECT_DAMAGE }, { 0x0EA4, IS_CHAR_ON_FIRE },
			{ 0x0EA5, GET_CLOSEST_COP_NEAR_CHAR }, { 0x0EA6, GET_CLOSEST_COP_NEAR_POS },
			{ 0x0EA7, GET_ANY_CHAR_NO_SAVE_RECURSIVE }, { 0x0EA8, GET_ANY_CAR_NO_SAVE_RECURSIVE },
			{ 0x0EA9, GET_ANY_OBJECT_NO_SAVE_RECURSIVE }, { 0x0EAA, SET_CHAR_ARRESTED }, { 0x0EAB, GET_CHAR_PEDSTATE },
			{ 0x0EAC, GET_CHAR_PROOFS }, { 0x0EAD, GET_CAR_PROOFS }, { 0x0EAE, GET_OBJECT_PROOFS },
			{ 0x0EAF, IS_CHAR_WEAPON_VISIBLE_SET }, { 0x0EB1, GET_CHAR_STAT_ID }, { 0x0EB4, SET_CAR_COORDINATES_SIMPLE },
			{ 0x0EC8, GET_CHAR_RANDOM_SEED }, { 0x0EC9, GET_CAR_RANDOM_SEED }, { 0x0ECA, GET_OBJECT_RANDOM_SEED },
			{ 0x0ECB, GET_CHAR_MOVE_STATE }, { 0x0ECC, DONT_DELETE_CHAR_UNTIL_TIME },
			{ 0x0ECD, DONT_DELETE_CAR_UNTIL_TIME }, { 0x0ECE, GET_TIME_CHAR_IS_DEAD }, { 0x0ECF, GET_TIME_CAR_IS_DEAD },
			{ 0x0EE4, LOCATE_CHAR_DISTANCE_TO_CHAR }, { 0x0EE5, LOCATE_CHAR_DISTANCE_TO_CAR },
			{ 0x0EE6, LOCATE_CHAR_DISTANCE_TO_OBJECT }, { 0x0EE7, LOCATE_CAR_DISTANCE_TO_OBJECT },
			{ 0x0EE8, LOCATE_CAR_DISTANCE_TO_CAR }, { 0x0EE9, LOCATE_OBJECT_DISTANCE_TO_OBJECT },
			{ 0x0EEA, LOCATE_CHAR_DISTANCE_TO_COORDINATES }, { 0x0EEB, LOCATE_CAR_DISTANCE_TO_COORDINATES },
			{ 0x0EEC, LOCATE_OBJECT_DISTANCE_TO_COORDINATES }, { 0x0EED, LOCATE_ENTITY_DISTANCE_TO_ENTITY },
			{ 0x0EEE, GET_ENTITY_COORDINATES }, { 0x0EEF, GET_ENTITY_HEADING }, { 0x0EF5, IS_CAR_OWNED_BY_PLAYER },
			{ 0x0EF6, SET_CAR_OWNED_BY_PLAYER }, { 0x0EF9, GET_CAR_ANIMGROUP }, { 0x0EFA, GET_CHAR_FEAR },
			{ 0x0EFB, IS_CAR_CONVERTIBLE }, { 0x0EFC, GET_CAR_VALUE }, { 0x0EFD, GET_CAR_PEDALS } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		return true;
	}
}

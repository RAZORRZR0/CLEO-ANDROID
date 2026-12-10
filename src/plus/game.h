#pragma once
// 2.11 arm64 layouts CLEO+ reads, each found in the code that uses it: the function named beside it reads or writes
// the field (PC offsets in the comments where the mobile one differs only by the wider pointers).
#include "plus.h"

namespace cleo::plus
{
	template <typename T> inline T &At(const void *p, int offset) { return *cast<T *>(cast<uintptr_t>(p) + offset); }

	namespace off
	{
		// CEntity (CEntity::CEntity)
		constexpr int Matrix = 0x18, PlacementPos = 0x08, RwObject = 0x20, EntityFlags = 0x28, RandomSeed = 0x30,
					  ModelIndex = 0x32, TypeStatus = 0x5a;
		// CPhysical (CPhysical::CPhysical)
		constexpr int PhysicalFlags = 0x64, ContactSurface = 0xea, DamageIntensity = 0x124, LastCollisionPos = 0x13c,
					  SurfaceBrightness = 0x188;
		// CPed (CPed::CPed, SetPedState, SetMoveState, SetCharCreatedBy, GetWeaponSkill, FindPlayerVehicle,
		// CPedDamageResponseCalculator::AccountForPedArmour)
		constexpr int PedIntelligence = 0x538, PlayerData = 0x540, PedCreatedBy = 0x548, PedState = 0x54c,
					  MoveState = 0x550, PedFlags = 0x584, PedHealth = 0x6ac, PedMaxHealth = 0x6b0, PedArmour = 0x6b4,
					  PedKeepUntil = 0x6b8, PedVehicle = 0x708, PedType = 0x720, PedStats = 0x728, Weapons = 0x730,
					  WeaponSize = 0x20, CurrentWeapon = 0x8dc, PedFire = 0x900, PedDeathTime = 0x92c;
		// CWeapon: type, state, ammo in clip
		constexpr int WeaponType = 0, WeaponState = 4, WeaponClip = 8;
		// CPlayerPedData::m_bRenderWeapon, bit 12 (CPed::Render)
		constexpr int RenderWeaponBits = 0x48;
		// CVehicle (SetVehicleCreatedBy, ProcessCarAlarm, CAutomobile::BreakTowLink, BlowUpCar, PlayCarHorn,
		// CCarCtrl::PossiblyRemoveVehicle, CBoat::CBoat, CAutomobile::GetComponentWorldPosition)
		constexpr int Handling = 0x4a8, VehicleFlags = 0x568, Alarm = 0x59c, Driver = 0x5a0, GasPedal = 0x608,
					  BrakePedal = 0x60c, VehCreatedBy = 0x610, VehHealth = 0x634, Tractor = 0x638, Trailer = 0x640,
					  VehKeepUntil = 0x658, VehDeathTime = 0x660, Horn = 0x6a4, VehSubClass = 0x738, CarNodes = 0x800;
		constexpr int PlayCarHornSlot = 0x1b8;	// CVehicle's vtable, as CVehicle::PlayHornIfNecessary calls it
		// tHandlingData, PC's layout (cHandlingDataMgr::LoadHandlingData)
		constexpr int ModelFlags = 0xcc, MonetaryValue = 0xd8, AnimGroup = 0xde;
		// CObject::ObjectCreatedBy (CPools::SaveObjectPool)
		constexpr int ObjectCreatedBy = 0x1a0;
		// CPlayerInfo, 0x1d8 each in CWorld::Players (CCrime::ReportCrime, CPlayerInfo::AddHealth)
		constexpr int PlayerInfoSize = 0x1d8, Money = 0xf0, DisplayMoney = 0xf4, MaxHealth = 0x18b;
		// CBaseModelInfo, CPedModelInfo (CBaseModelInfo::AddRef, CModelInfo::IsCarModel, CFileLoader::LoadPedObject)
		constexpr int RefCount = 0x22, GetModelTypeSlot = 0x28, PedModelPedType = 0x54, PedModelStatType = 0x58;
		constexpr int VehicleStruct = 0x90;		// CVehicleModelInfo, dummy positions first (CTrailer::GetTowHitchPos)
		// CCamera (GetLookDirection, SetWideScreenOn, GetScreenFadeStatus, CCam::GetVectorsReadyForRW,
		// Find3rdPersonQuickAimPitch)
		constexpr int ActiveCam = 0x5f, Cams = 0x178, CamSize = 0x228, WideScreen = 0x43, FadeAlpha = 0xc28,
					  DistanceToWater = 0xe8, HeightOfNearestWater = 0xec, LodMultiplier = 0xf4, GenerationMultiplier = 0xf8;
		constexpr int CamMode = 0x0e, CamAlpha = 0x84, CamBeta = 0x94, CamSource = 0x174;
	}

	enum EntityType { ENTITY_BUILDING = 1, ENTITY_VEHICLE, ENTITY_PED, ENTITY_OBJECT, ENTITY_DUMMY };
	inline int TypeOf(const void *e) { return At<uint8_t>(e, off::TypeStatus) & 7; }

	struct Game
	{
		void *(*GetPed)(int);
		void *(*GetVehicle)(int);
		void *(*GetObject)(int);
		int (*GetPedRef)(void *);
		int (*GetVehicleRef)(void *);
		int (*GetObjectRef)(void *);
		uint8_t **pedPool, **vehiclePool, **objectPool;	// CPool: objects, byte map, size at 0x10
		uint8_t *players;			// CWorld::Players
		uint8_t *camera;			// TheCamera
		void **modelInfo;			// CModelInfo::ms_modelInfoPtrs
		uint32_t *timeMs;			// CTimer::m_snTimeInMilliseconds
	};
	extern Game g;
	bool InitGame();

	void *Ped(Thread t);			// the next parameter, a ped's script handle
	void *Vehicle(Thread t);
	void *Object(Thread t);
	V3 &Pos(void *entity);			// the matrix's position, or the placement's without a matrix
	void *ModelInfo(int model);
	// the pool's next live entry from index on: its script handle, and index moved past it; -1 at the end
	int NextInPool(uint8_t *pool, int (*ref)(void *), void *(*get)(int), int &index);
	inline float DistSq(const V3 &a, const V3 &b)
	{
		float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
		return x * x + y * y + z * z;
	}
}

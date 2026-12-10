// CLEO+'s Bones opcodes: a ped's bone matrices and animation frames. Layouts from CPed::GetBonePosition,
// RpAnimBlendClumpFindBone and CAnimBlendClumpData::ForAllFrames: frames are 0x20 apart at +0x20 of the clump's
// blend data, each { flags, CVector offset at 4, interpolation frame at 0x10, bone id at 0x18 }.
#include "game.h"

namespace cleo::plus
{
	const int kPedFlagsWithMatrices = 0x58c, kMatricesUpdated = 0x400, kFrames = 0x20, kFrameSize = 0x20;
	static void (*UpdateRpHAnim)(void *);
	static void *(*GetAnimHierarchy)(void *);
	static int (*HAnimIDGetIndex)(void *, int);
	static RwMatrix *(*GetMatrixArray)(void *);
	static int32_t *clumpOffset;

	OpcodeResult GET_CHAR_BONE_MATRIX(Thread t)
	{
		uint8_t *ped = cast<uint8_t *>(Ped(t));
		int bone = GetInt(t);
		void *clump = ped ? At<void *>(ped, off::RwObject) : NULL;
		RwMatrix *m = NULL;
		if (clump)
		{
			uint64_t &flags = At<uint64_t>(ped, kPedFlagsWithMatrices);
			if (!(flags & kMatricesUpdated))	// as CPed::GetBonePosition: once a frame
			{
				UpdateRpHAnim(ped);
				flags |= kMatricesUpdated;
			}
			void *hierarchy = GetAnimHierarchy(clump);
			if (!hierarchy) m = At<RwMatrix *>(ped, off::Matrix);
			else
			{
				int i = HAnimIDGetIndex(hierarchy, bone);
				m = i >= 0 ? GetMatrixArray(hierarchy) + i : NULL;
			}
		}
		SetInt(t, ToHandle(m));
		SetCondition(t, m != NULL);
		return OR_CONTINUE;
	}
	OpcodeResult GET_CHAR_BONE(Thread t)
	{
		void *ped = Ped(t);
		int bone = GetInt(t);	// CLEO+ indexes the frames by it directly; only inside the clump here
		void *clump = ped ? At<void *>(ped, off::RwObject) : NULL;
		uint8_t *data = clump ? At<uint8_t *>(clump, *clumpOffset) : NULL;
		uint8_t *frame = data && bone >= 0 && bone < At<int>(data, 0x10) ? At<uint8_t *>(data, kFrames) + bone * kFrameSize : NULL;
		SetInt(t, ToHandle(frame));
		SetCondition(t, frame != NULL);
		return OR_CONTINUE;
	}
	OpcodeResult GET_BONE_OFFSET_VECTOR(Thread t) { uint8_t *f = GetPtr<uint8_t>(t); SetInt(t, f ? ToHandle(f + 4) : 0); return OR_CONTINUE; }
	OpcodeResult GET_BONE_QUAT(Thread t) { uint8_t *f = GetPtr<uint8_t>(t); SetInt(t, f ? ToHandle(At<void *>(f, 0x10)) : 0); return OR_CONTINUE; }	// its quaternion is first

	bool RegisterBones()
	{
		if (!Sym(UpdateRpHAnim, "_ZN7CEntity13UpdateRpHAnimEv") || !Sym(GetAnimHierarchy, "_Z29GetAnimHierarchyFromSkinClumpP7RpClump") ||
			!Sym(HAnimIDGetIndex, "_Z17RpHAnimIDGetIndexP16RpHAnimHierarchyi") ||
			!Sym(GetMatrixArray, "_Z30RpHAnimHierarchyGetMatrixArrayP16RpHAnimHierarchy") || !Sym(clumpOffset, "ClumpOffset"))
			return false;
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0D0B, GET_CHAR_BONE_MATRIX }, { 0x0D30, GET_CHAR_BONE }, { 0x0D31, GET_BONE_OFFSET_VECTOR }, { 0x0D32, GET_BONE_QUAT } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		return true;
	}
}

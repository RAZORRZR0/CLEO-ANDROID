// CLEO+ MathRelated.cpp: angles, easing, noise, clamps, quaternions and matrices. The quaternions and matrices are
// script memory (0AC8, or an 0DD0 label) or game objects, passed as handles.
#include "plus.h"
#include "SimplexNoise.h"
#include <algorithm>

namespace cleo::plus
{
	float (*GetATanOfXY)(float, float);
	void (*QuatSlerp)(Quat *, const Quat &, const Quat &, float);
	void (*QuatMultiply)(Quat *, const Quat &, const Quat &);
	void (*QuatSetFromMatrix)(Quat *, const RwMatrix &);
	void (*MatrixSetRotate)(void *, const Quat &);			// CMatrix
	void *(*RtQuatRotate)(Quat *, const V3 *, float, int);
	void *(*RwMatrixRotate)(RwMatrix *, const V3 *, float, int);
	void (*CreateMatFromVec)(void *, RwMatrix *, V3 *, V3 *);	// Fx_c, on g_fx
	void *g_fx;

	const float PI = 3.14159265359f;

	void Normalise(Quat &q)
	{
		float sq = q.imag.x * q.imag.x + q.imag.y * q.imag.y + q.imag.z * q.imag.z + q.real * q.real;
		if (sq == 0.0f) { q.real = 1.0f; return; }
		float k = 1.0f / sqrtf(sq);
		q.imag.x *= k; q.imag.y *= k; q.imag.z *= k; q.real *= k;
	}

	V3 Norm(V3 v)
	{
		float l = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
		return l > 0.0f ? V3{ v.x / l, v.y / l, v.z / l } : V3{ 1.0f, 0.0f, 0.0f };	// CVector::Normalise's fallback
	}
	V3 Cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
	float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

	float Degrees360(float angle)
	{
		while (angle < 0.0f) angle += 360.0f;
		return angle;
	}

	OpcodeResult GET_ANGLE_FROM_TWO_COORDS(Thread t)
	{
		float cx = GetFloat(t), cy = GetFloat(t), ex = GetFloat(t), ey = GetFloat(t);
		float dx = ex - cx, dy = ey - cy, r = sqrtf(dx * dx + dy * dy);
		dx /= r; dy /= r;
		float result = Degrees360(GetATanOfXY(dx, dy) * 57.295776f - 90.0f);
		SetFloat(t, std::isnan(result) ? 0.0f : result);
		return OR_CONTINUE;
	}

	OpcodeResult QUAT_SLERP(Thread t)
	{
		Quat *from = GetPtr<Quat>(t), *to = GetPtr<Quat>(t);
		float f = GetFloat(t);
		Quat *result = GetPtr<Quat>(t);
		if (from && to && result) QuatSlerp(result, *from, *to, f);
		return OR_CONTINUE;
	}

	// Tween.js's easing functions (MIT), as CLEO+ has them
	float EaseBounceOut(float k)
	{
		if (k < (1.0f / 2.75f)) return 7.5625f * k * k;
		if (k < (2.0f / 2.75f)) { k -= 1.5f / 2.75f; return 7.5625f * k * k + 0.75f; }
		if (k < (2.5f / 2.75f)) { k -= 2.25f / 2.75f; return 7.5625f * k * k + 0.9375f; }
		k -= 2.625f / 2.75f;
		return 7.5625f * k * k + 0.984375f;
	}

	float Ease(float k, int mode, int way)
	{
		const float s = 1.70158f, s2 = 2.5949095f;
		switch (mode)
		{
		case 1:	// quadratic
			if (way == 0) return k * k;
			if (way == 1) return k * (2.0f - k);
			if (way == 2) { if ((k *= 2.0f) < 1.0f) return 0.5f * k * k; k -= 1.0f; return -0.5f * (k * (k - 2.0f) - 1.0f); }
			return 0.0f;
		case 2:	// cubic
			if (way == 0) return k * k * k;
			if (way == 1) { k -= 1.0f; return 1.0f + k * k * k; }
			if (way == 2) { if ((k *= 2.0f) < 1.0f) return 0.5f * k * k * k; k -= 2.0f; return 0.5f * (k * k * k + 2.0f); }
			return 0.0f;
		case 3:	// quartic
			if (way == 0) return k * k * k * k;
			if (way == 1) { k -= 1.0f; return 1.0f - k * k * k * k; }
			if (way == 2) { if ((k *= 2.0f) < 1.0f) return 0.5f * k * k * k * k; k -= 2.0f; return -0.5f * (k * k * k * k - 2.0f); }
			return 0.0f;
		case 4:	// quintic (CLEO+'s in-out always takes the second half's formula)
			if (way == 0) return k * k * k * k * k;
			if (way == 1) { k -= 1.0f; return 1.0f - k * k * k * k * k; }
			if (way == 2) { k = k * 2.0f - 2.0f; return 0.5f * (k * k * k * k * k + 2.0f); }
			return 0.0f;
		case 5:	// sinusoidal
			if (way == 0) return 1.0f - cosf(k * PI / 2.0f);
			if (way == 1) return sinf(k * PI / 2.0f);
			if (way == 2) return 0.5f * (1.0f - cosf(PI * k));
			return 0.0f;
		case 6:	// exponential
			if (way == 0) return k == 0.0f ? 0.0f : powf(1024.0f, k - 1.0f);
			if (way == 1) return k == 1.0f ? 1.0f : 1.0f - powf(2.0f, -10.0f * k);
			if (way == 2)
			{
				if (k == 0.0f) return 0.0f;
				if (k == 1.0f) return 1.0f;
				if ((k *= 2.0f) < 1.0f) return 0.5f * powf(1024.0f, k - 1.0f);
				return 0.5f * (-powf(2.0f, -10.0f * (k - 1.0f)) + 2.0f);
			}
			return 0.0f;
		case 7:	// circular
			if (way == 0) return 1.0f - sqrtf(1.0f - k * k);
			if (way == 1) { k -= 1.0f; return sqrtf(1.0f - k * k); }
			if (way == 2) { if ((k *= 2.0f) < 1.0f) return -0.5f * (sqrtf(1.0f - k * k) - 1.0f); k -= 2.0f; return 0.5f * (sqrtf(1.0f - k * k) + 1.0f); }
			return 0.0f;
		case 8:	// elastic
			if (way == 0) { k -= 1.0f; return -powf(2.0f, 10.0f * k) * sinf((k - 0.1f) * (2.0f * PI) / 0.4f); }
			if (way == 1) return powf(2.0f, -10.0f * k) * sinf((k - 0.1f) * (2.0f * PI) / 0.4f) + 1.0f;
			if (way == 2)
			{
				if ((k *= 2.0f) < 1.0f) { k -= 1.0f; return -0.5f * powf(2.0f, 10.0f * k) * sinf((k - 0.1f) * (2.0f * PI) / 0.4f); }
				k -= 1.0f;
				return powf(2.0f, -10.0f * k) * sinf((k - 0.1f) * (2.0f * PI) / 0.4f) * 0.5f + 1.0f;
			}
			return 0.0f;
		case 9:	// back
			if (way == 0) return k * k * ((s + 1.0f) * k - s);
			if (way == 1) { k -= 1.0f; return k * k * ((s + 1.0f) * k + s) + 1.0f; }
			if (way == 2) { if ((k *= 2.0f) < 1.0f) return 0.5f * (k * k * ((s2 + 1.0f) * k - s2)); k -= 2.0f; return 0.5f * (k * k * ((s2 + 1.0f) * k + s2) + 2.0f); }
			return 0.0f;
		case 10:	// bounce (CLEO+'s out returns 0)
			if (way == 0) return 1.0f - EaseBounceOut(1.0f - k);
			if (way == 2) return k < 0.5f ? (1.0f - EaseBounceOut(1.0f - k * 2.0f)) * 0.5f : EaseBounceOut(k * 2.0f - 1.0f) * 0.5f + 0.5f;
			return 0.0f;
		default:	// linear
			return k;
		}
	}

	OpcodeResult EASE(Thread t)
	{
		float k = GetFloat(t);
		int mode = GetInt(t), way = GetInt(t);
		SetFloat(t, Ease(k, mode, way));
		return OR_CONTINUE;
	}

	OpcodeResult PERLIN_NOISE(Thread t)
	{
		SetFloat(t, SimplexNoise::noise(GetFloat(t)));
		return OR_CONTINUE;
	}

	OpcodeResult PERLIN_NOISE_FRACTAL(Thread t)
	{
		float f = GetFloat(t);
		int octaves = GetInt(t);
		float frequency = GetFloat(t), amplitude = GetFloat(t), lacunarity = GetFloat(t), persistence = GetFloat(t);
		SetFloat(t, SimplexNoise(frequency, amplitude, lacunarity, persistence).fractal(octaves, f));
		return OR_CONTINUE;
	}

	OpcodeResult PERLIN_NOISE_FRACTAL_2D(Thread t)
	{
		float x = GetFloat(t), y = GetFloat(t);
		int octaves = GetInt(t);
		float frequency = GetFloat(t), amplitude = GetFloat(t), lacunarity = GetFloat(t), persistence = GetFloat(t);
		SetFloat(t, SimplexNoise(frequency, amplitude, lacunarity, persistence).fractal(octaves, x, y));
		return OR_CONTINUE;
	}

	OpcodeResult PERLIN_NOISE_FRACTAL_3D(Thread t)
	{
		float x = GetFloat(t), y = GetFloat(t), z = GetFloat(t);
		int octaves = GetInt(t);
		float frequency = GetFloat(t), amplitude = GetFloat(t), lacunarity = GetFloat(t), persistence = GetFloat(t);
		SetFloat(t, SimplexNoise(frequency, amplitude, lacunarity, persistence).fractal(octaves, x, y, z));
		return OR_CONTINUE;
	}

	OpcodeResult GET_COORD_FROM_ANGLED_DISTANCE(Thread t)
	{
		float x = GetFloat(t), y = GetFloat(t), angle = -GetFloat(t) * 0.0174533f, dist = GetFloat(t);
		SetFloat(t, x + sinf(angle) * dist);
		SetFloat(t, y + cosf(angle) * dist);
		return OR_CONTINUE;
	}

	OpcodeResult CLAMP_FLOAT(Thread t)
	{
		float f = GetFloat(t), lo = GetFloat(t), hi = GetFloat(t);
		SetFloat(t, std::isnan(f) ? 0.0f : std::clamp(f, lo, hi));
		return OR_CONTINUE;
	}

	OpcodeResult CLAMP_INT(Thread t)
	{
		int i = GetInt(t), lo = GetInt(t), hi = GetInt(t);
		SetInt(t, std::clamp(i, lo, hi));
		return OR_CONTINUE;
	}

	OpcodeResult SET_MATRIX_ROTATION_FROM_QUAT(Thread t)
	{
		void *matrix = GetPtr<void>(t);
		Quat *quat = GetPtr<Quat>(t);
		if (matrix && quat) MatrixSetRotate(matrix, *quat);
		return OR_CONTINUE;
	}

	OpcodeResult SET_QUAT_FROM_MATRIX(Thread t)
	{
		RwMatrix *matrix = GetPtr<RwMatrix>(t);
		Quat *quat = GetPtr<Quat>(t);
		if (matrix && quat) QuatSetFromMatrix(quat, *matrix);
		return OR_CONTINUE;
	}

	OpcodeResult ROTATE_QUAT_ON_AXIS(Thread t)
	{
		Quat *quat = GetPtr<Quat>(t);
		V3 axis{ GetFloat(t), GetFloat(t), GetFloat(t) };
		float angle = GetFloat(t);
		int combine = GetInt(t);
		if (quat) RtQuatRotate(quat, &axis, angle, combine);
		return OR_CONTINUE;
	}

	OpcodeResult GET_NORMALISED_QUAT(Thread t)
	{
		Quat *src = GetPtr<Quat>(t), *dst = GetPtr<Quat>(t);
		if (!src || !dst) return OR_CONTINUE;
		Quat q = *src;
		Normalise(q);
		*dst = q;
		return OR_CONTINUE;
	}

	OpcodeResult MULTIPLY_QUATS(Thread t)
	{
		Quat *q1 = GetPtr<Quat>(t), *q2 = GetPtr<Quat>(t), *result = GetPtr<Quat>(t);
		if (q1 && q2 && result) QuatMultiply(result, *q1, *q2);
		return OR_CONTINUE;
	}

	OpcodeResult INITIALISE_QUAT(Thread t)
	{
		Quat *quat = GetPtr<Quat>(t);
		Quat q{ { GetFloat(t), GetFloat(t), GetFloat(t) }, GetFloat(t) };
		if (quat) *quat = q;
		return OR_CONTINUE;
	}

	OpcodeResult GET_QUAT_ELEMENTS(Thread t)
	{
		Quat *quat = GetPtr<Quat>(t);
		Quat q = quat ? *quat : Quat{};
		SetFloat(t, q.imag.x); SetFloat(t, q.imag.y); SetFloat(t, q.imag.z); SetFloat(t, q.real);
		return OR_CONTINUE;
	}

	OpcodeResult CONVERT_DIRECTION_TO_QUAT(Thread t)
	{
		Quat *quat = GetPtr<Quat>(t);
		V3 forward = Norm({ GetFloat(t), GetFloat(t), GetFloat(t) });
		if (!quat) return OR_CONTINUE;
		// as CLEO+ does it, keeping its quirks: zero components nudged, and the later branches overwrite the first
		if (forward.x == 0.0f) forward.x = 0.001f;
		if (forward.y == 0.0f) forward.y = 0.001f;
		if (forward.z == 0.0f) forward.z = 0.001f;
		V3 up{ 0.0f, 0.0f, 1.0f };
		float d = Dot(up, forward);
		up = Norm({ up.x - forward.x * d, up.y - forward.y * d, up.z - forward.z * d });
		V3 v = Norm(forward), v2 = Cross(up, v), v3 = Cross(v, v2);
		float m00 = v2.x, m01 = v2.y, m02 = v2.z, m10 = v3.x, m11 = v3.y, m12 = v3.z, m20 = v.x, m21 = v.y, m22 = v.z;
		Quat &q = *quat;
		float n8 = m00 + m11 + m22;
		if (n8 > 0.0f)
		{
			float n = sqrtf(n8 + 1.0f);
			q.real = n * 0.5f; n = 0.5f / n;
			q.imag = { (m12 - m21) * n, (m20 - m02) * n, (m01 - m10) * n };
		}
		if (m00 >= m11 && m00 >= m22)
		{
			float n7 = sqrtf(1.0f + m00 - m11 - m22), n4 = 0.5f / n7;
			q.imag = { 0.5f * n7, (m01 + m10) * n4, (m02 + m20) * n4 };
			q.real = (m12 - m21) * n4;
		}
		if (m11 > m22)
		{
			float n6 = sqrtf(1.0f + m11 - m00 - m22), n3 = 0.5f / n6;
			q.imag = { (m10 + m01) * n3, 0.5f * n6, (m21 + m12) * n3 };
			q.real = (m20 - m02) * n3;
		} else
		{
			float n5 = sqrtf(1.0f + m22 - m00 - m11), n2 = 0.5f / n5;
			q.imag = { (m20 + m02) * n2, (m21 + m12) * n2, 0.5f * n5 };
			q.real = (m01 - m10) * n2;
		}
		Normalise(q);
		return OR_CONTINUE;
	}

	OpcodeResult ROTATE_MATRIX_ON_AXIS(Thread t)
	{
		RwMatrix *matrix = GetPtr<RwMatrix>(t);
		V3 axis{ GetFloat(t), GetFloat(t), GetFloat(t) };
		float angle = GetFloat(t);
		int combine = GetInt(t);
		if (matrix) RwMatrixRotate(matrix, &axis, angle, combine);
		return OR_CONTINUE;
	}

	float AxisAngle(V3 v) { return Degrees360(GetATanOfXY(v.z, sqrtf(v.x * v.x + v.y * v.y)) * 57.295776f - 90.0f); }

	OpcodeResult GET_MATRIX_X_ANGLE(Thread t)
	{
		RwMatrix *m = GetPtr<RwMatrix>(t);
		SetFloat(t, m ? AxisAngle(m->right) : 0.0f);
		return OR_CONTINUE;
	}

	OpcodeResult GET_MATRIX_Y_ANGLE(Thread t)
	{
		RwMatrix *m = GetPtr<RwMatrix>(t);
		SetFloat(t, m ? AxisAngle(m->up) : 0.0f);
		return OR_CONTINUE;
	}

	OpcodeResult GET_MATRIX_Z_ANGLE(Thread t)
	{
		RwMatrix *m = GetPtr<RwMatrix>(t);
		SetFloat(t, m ? Degrees360(GetATanOfXY(m->right.x, m->right.y) * 57.295776f - 90.0f) : 0.0f);
		return OR_CONTINUE;
	}

	OpcodeResult LERP(Thread t)
	{
		float a = GetFloat(t), b = GetFloat(t), f = GetFloat(t);
		SetFloat(t, a * (1.0f - f) + b * f);
		return OR_CONTINUE;
	}

	OpcodeResult SET_MATRIX_LOOK_DIRECTION(Thread t)
	{
		RwMatrix *matrix = GetPtr<RwMatrix>(t);
		V3 origin{ GetFloat(t), GetFloat(t), GetFloat(t) }, direction{ GetFloat(t), GetFloat(t), GetFloat(t) };
		if (matrix) CreateMatFromVec(g_fx, matrix, &origin, &direction);
		return OR_CONTINUE;
	}

	bool RegisterMath()
	{
		if (!Sym(GetATanOfXY, "_ZN8CGeneral11GetATanOfXYEff") ||
			!Sym(QuatSlerp, "_ZN11CQuaternion5SlerpERKS_S1_f") ||
			!Sym(QuatMultiply, "_ZN11CQuaternion8MultiplyERKS_S1_") ||
			!Sym(QuatSetFromMatrix, "_ZN11CQuaternion3SetERK11RwMatrixTag") ||
			!Sym(MatrixSetRotate, "_ZN7CMatrix9SetRotateERK11CQuaternion") ||
			!Sym(RtQuatRotate, "_Z12RtQuatRotateP6RtQuatPK5RwV3df15RwOpCombineType") ||
			!Sym(RwMatrixRotate, "_Z14RwMatrixRotateP11RwMatrixTagPK5RwV3df15RwOpCombineType") ||
			!Sym(CreateMatFromVec, "_ZN4Fx_c16CreateMatFromVecEP11RwMatrixTagP7CVectorS3_") ||
			!Sym(g_fx, "g_fx"))
			return false;
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0E27, GET_ANGLE_FROM_TWO_COORDS }, { 0x0D1E, QUAT_SLERP }, { 0x0E1F, EASE }, { 0x0E03, PERLIN_NOISE },
			{ 0x0E29, PERLIN_NOISE_FRACTAL }, { 0x0EF1, PERLIN_NOISE_FRACTAL_2D }, { 0x0EF2, PERLIN_NOISE_FRACTAL_3D },
			{ 0x0EF0, GET_COORD_FROM_ANGLED_DISTANCE }, { 0x0EF4, CLAMP_FLOAT }, { 0x0EF7, CLAMP_INT },
			{ 0x0D16, SET_MATRIX_ROTATION_FROM_QUAT }, { 0x0D17, SET_QUAT_FROM_MATRIX }, { 0x0D18, ROTATE_QUAT_ON_AXIS },
			{ 0x0D19, GET_NORMALISED_QUAT }, { 0x0D1A, MULTIPLY_QUATS }, { 0x0D24, INITIALISE_QUAT },
			{ 0x0D29, GET_QUAT_ELEMENTS }, { 0x0EB3, CONVERT_DIRECTION_TO_QUAT }, { 0x0D01, ROTATE_MATRIX_ON_AXIS },
			{ 0x0D02, GET_MATRIX_X_ANGLE }, { 0x0D03, GET_MATRIX_Y_ANGLE }, { 0x0D04, GET_MATRIX_Z_ANGLE },
			{ 0x0EF3, LERP }, { 0x0F0D, SET_MATRIX_LOOK_DIRECTION } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		return true;
	}
}

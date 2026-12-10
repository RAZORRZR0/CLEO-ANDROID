#pragma once
// CLEO+ (github.com/JuniorDjjr/CLEOPlus, MIT, see LICENSE.CLEOPlus) on GTA SA 2.11 arm64: its opcodes, reading their
// parameters through cleo_api.h. Game functions come from libGame.so's exported symbols.
#include "../cleo_api.h"
#include "xdl.h"

namespace cleo::plus
{
	using namespace cleo;

	struct V3 { float x, y, z; };
	struct Quat { V3 imag; float real; };
	struct RwMatrix { V3 right; uint32_t flags; V3 up; uint32_t pad1; V3 at; uint32_t pad2; V3 pos; uint32_t pad3; };
	static_assert(sizeof(Quat) == 16 && sizeof(RwMatrix) == 64);

	extern void *game;
	void utils_log_missing(const char *name);
	template <typename T> bool Sym(T &out, const char *name)
	{
		out = cast<T>(xdl_sym(game, name, NULL));
		if (!out) utils_log_missing(name);
		return out != NULL;
	}

	// each registers its opcodes; false if a game symbol it needs is missing
	bool RegisterMath();
	bool RegisterList();
	bool RegisterMemory();
	void ResetLists();
	bool RegisterTimer();
	bool RegisterStrings();
	bool RegisterEntity();
	bool RegisterWorld();
	bool RegisterIntelligence();
	bool RegisterBones();
	void ResetTimers();
	bool RegisterEvents();
	void ResetEvents();
	void ForgetScriptEvents(Thread t);
	bool RegisterDrawing();
	void ResetDrawing();
	void ClearDrawings();
	void DrawAfterFade();
	void OnPedDelete(void *ped);
	void OnObjectDelete(void *object);
}

#pragma once
// The CLEO 4 SDK's opcode calls (CLEO_GetIntOpcodeParam and the rest) for opcodes added by this plugin, such as
// CLEO+'s, on 2.11 arm64. Script variables are 32-bit and pointers 64-bit, so a pointer reaches a script as a handle
// (ToHandle) and comes back through FromHandle, which also takes 0DD0's labels.
#include "common.h"

namespace cleo
{
	enum OpcodeResult { OR_CONTINUE = 0, OR_INTERRUPT = 1, OR_NATIVE = 2 };	// OR_NATIVE: read nothing, run the game's command
	typedef ptr Thread;		// CRunningScript
	typedef OpcodeResult (*Handler)(Thread);

	bool init(void *game);
	void RegisterOpcode(uint16_t op, Handler handler);
	Handler FindOpcode(uint16_t op);

	ptr &Ip(Thread t);
	uint8_t OperandType(Thread t);		// the next parameter's type byte (0 ends a variable argument list)
	int32_t GetInt(Thread t);
	float GetFloat(Thread t);
	void SetInt(Thread t, int32_t value);
	void SetFloat(Thread t, float value);
	int32_t *GetVarPointer(Thread t);
	void SkipParams(Thread t, int count);
	void SkipVarArgs(Thread t);			// to past the 0 that ends a variable argument list
	char *ReadString(Thread t, char *buf, size_t size);
	const char *ReadStringPointer(Thread t, char *buf, size_t size);	// an integer parameter is taken as a string's handle
	void WriteString(Thread t, const char *s);
	void SetCondition(Thread t, bool value);

	// type marks what a handle points at (a ped, a vehicle...) for PC offset translation; size reserves room for offsets
	uint32_t ToHandle(const void *p, uint32_t size = 0, uint8_t type = 0);
	void *FromHandle(uint32_t handle);
	uint8_t HandleType(uint32_t handle);
	enum { TYPE_RAW = 0, TYPE_PED, TYPE_VEHICLE, TYPE_OBJECT };	// what 0A96-0A98's pointers point at
	bool IsStringType(uint8_t type);	// a string literal or string variable parameter
	void ForgetHandle(uint32_t handle);
	template <typename T> T *GetPtr(Thread t) { return cast<T *>(FromHandle(uint32_t(GetInt(t)))); }

	ptr StartScriptAt(Thread parent, int32_t label);	// a copy of parent's script from its label, or NULL
	ptr StreamScript(const std::string &path);			// a script file started now (0A92), or NULL
	bool IsCustom(Thread t);
	bool IsPcScript(Thread t);	// a .cs, or started by one							// a script of ours, not the game's
	const std::string *ScriptPath(Thread t);			// a script of ours: its file
	bool EndCustomScript(Thread t);						// as if it ran 004E; false if it isn't ours
	bool Hook(const char *symbol, void *func, void *orig);	// a libGame function by its symbol, logged if it fails
	void OnScriptEnd(Thread t);		// CLEO+ drops what belongs to a script that ends for good (its events)

	uint32_t LabelHandle(ptr p);		// a place in script code as a 0DD0/0AC6 label
	const std::string &StorageDir();	// this plugin's Mod Loader folder, with a trailing slash
	uint16_t *GxtText(const char *key);	// .fxt and 0ADF text first, then the game's
	void AddGxt(const char *key, const char *text);
	void RemoveGxt(const char *key);
	void RegisterClassic(void *game);	// CLEO 4's own opcodes (src/classic.cpp)
	void ResetClassic();
	void ForgetScriptCalls(Thread t);	// 0AB1 frames of a script that ends

	void RegisterCleo5(void *game);	// CLEO 5's opcodes (src/cleo5.cpp), after CLEO 4's and CLEO+'s, which some replace
	void ResetClassic5();
	void RegisterPcCalls(void *game);
	void RegisterAudio(void *game);	// audio streams (src/audio.cpp); AudioFrame runs them every frame
	void AudioFrame();
	void ResetAudio();	// 0AA5-0AA8 on PC addresses (src/pcmem.cpp)
	void RegisterPlus();	// CLEO+'s opcodes (src/plus)
	void ResetPlus();		// drops what scripts made (lists), when they are loaded again
}

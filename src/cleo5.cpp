// CLEO 5's opcodes (github.com/cleolibrary/CLEO5, MIT) on GTA SA 2.11 arm64, with CLEO 5's behaviour: CLEO functions
// with their own scope and string arguments, script files started by scripts, maths and bits, memory, text, files and
// folders, ini files, game entities and debugging. Paths go as CLEO 5 resolves them: relative to the script's work
// folder (the game's for a PC script, this plugin's for an Android one, unless 0A99 changed it), "cleo\" and "cleo:" to this plugin's folder, "root:" to the game's,
// "user:" to the saves', "modules:" to cleo_modules. Audio (0AAC-0AC5, 2500-250C) is still to come.
#include "cleo_api.h"
#include "utils.h"
#include "text.h"
#include "ui.h"
#include "ini.h"
#include "plus/game.h"
#include "plus/plus.h"
#include <map>
#include <array>
#include <list>
#include <random>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <dirent.h>
#include <fnmatch.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cleo
{
	using plus::g;
	using plus::At;
	namespace off = plus::off;

	// CRunningScript, 2.11 arm64 (CRunningScript::Init, UpdateCompareFlag, the 0050 handler)
	const uint32_t S_NAME = 0x10, S_BASE = 0x18, S_IP = 0x20, S_STACK = 0x28, S_SP = 0x68, S_LOCALS = 0x6C,
				   S_COND = 0x115, S_LOGIC = 0x120, S_NOT = 0x122, S_MISSION = 0x12C;
	const int kStack = 8, kLocals = 40;
	template <typename T> inline T &F(Thread t, uint32_t o) { return *cast<T *>(t + o); }

	struct Game5
	{
		void (*AddMessage)(const char *, uint16_t *, uint32_t, uint16_t, bool);
		void (*AddMessageJumpQ)(const char *, uint16_t *, uint32_t, uint16_t, bool);
		void (*AddBigMessage)(uint16_t *, uint32_t, uint16_t);
		void (*SetHelpMessage)(const char *, uint16_t *, bool, bool, bool, uint32_t);
		void (*ReadParametersForNewlyStartedScript)(Thread, Thread);
		void (*WipeMissionLocals)();
		int32_t *missionLocals;
		uint8_t *introTextLines;		// CTheScripts::IntroTextLines, 96 CTextLine of 0x44, PC's layout
		uint16_t *introTextCount;
		void (*VehicleCheat)(int);
		float (*FindGroundZForCoord)(float, float);
		uint8_t *mobileMenu;			// gMobileMenu: the map's target blip at 0x68, its x and y at 0x84
		ptr *activeScripts, *idleScripts;
		void (*RemoveScriptFromList)(Thread, ptr *);
		void (*AddScriptToList)(Thread, ptr *);
		void (*ShutdownThisScript)(Thread);
	} G;

	int32_t *Locals(Thread t) { return F<uint8_t>(t, S_MISSION) && G.missionLocals ? G.missionLocals : cast<int32_t *>(t + S_LOCALS); }

	// ---- per script: work folder, CLEO function calls, debug mode, entity searches ----

	struct Call
	{
		ptr ret, base, stack[kStack];
		uint16_t sp, logic;
		uint8_t cond, notFlag, argc;
		int32_t locals[kLocals];
		std::list<std::string> strings;		// string arguments, which the function's locals hold as handles
		std::vector<uint32_t> handles;
	};
	struct State
	{
		std::string workDir;				// "" is the game's folder
		std::vector<Call> calls;
		bool debug = false, save = false;
		int search[3] = {};					// 0AE1-0AE3's next pool index
		std::array<uint8_t, 256> keys{};		// for 2080, 2082
	};
	std::map<Thread, State> states;
	State &St(Thread t) { return states[t]; }
	int32_t sharedVars[0x400];
	bool screenLog = true;

	void ForgetScriptCalls(Thread t)
	{
		auto it = states.find(t);
		if (it == states.end()) return;
		for (Call &c : it->second.calls)
			for (uint32_t h : c.handles) ForgetHandle(h);
		states.erase(it);
	}

	void ResetClassic5()
	{
		for (auto &s : states) for (Call &c : s.second.calls) for (uint32_t h : c.handles) ForgetHandle(h);
		states.clear();
		memset(sharedVars, 0, sizeof(sharedVars));
	}

	// ---- paths ----

	std::string GameDir()		// Android/data/<package>/files/, two folders up from modloader/CLEO/
	{
		std::string d = StorageDir();
		for (int i = 0; i < 2 && d.size() > 1; i++) d.erase(d.find_last_of('/', d.size() - 2) + 1);
		return d;
	}

	std::string Normalize(std::string p)
	{
		std::replace(p.begin(), p.end(), '\\', '/');
		std::string out;
		size_t i = 0;
		while (i <= p.size())
		{
			size_t e = p.find('/', i);
			if (e == std::string::npos) e = p.size();
			std::string part = p.substr(i, e - i);
			if (part == "..") { if (out.size() > 1) out.erase(out.find_last_of('/', out.size() - 2) + 1); }
			else if (!part.empty() && part != ".") out += part + (e < p.size() ? "/" : "");
			else if (part.empty() && i == 0) out += "/";
			i = e + 1;
		}
		return out;
	}

	std::string ScriptDir(Thread t)
	{
		const std::string *p = ScriptPath(t);
		return p ? p->substr(0, p->find_last_of('/') + 1) : StorageDir();
	}

	std::string Resolve(Thread t, const std::string &path, const char *workDir = NULL)
	{
		std::string p = path;
		std::replace(p.begin(), p.end(), '\\', '/');
		auto prefix = [&](const char *pre) { size_t n = strlen(pre); return !strncasecmp(p.c_str(), pre, n) ? (p.erase(0, n), true) : false; };
		std::string base;
		if (prefix("root:")) base = GameDir();
		else if (prefix("user:")) base = GameDir();
		else if (prefix("cleo:")) base = StorageDir();
		else if (prefix("modules:")) base = StorageDir() + "cleo_modules/";
		else if (prefix("cleo/")) base = StorageDir();
		else if (!strcasecmp(p.c_str(), "cleo")) { p.clear(); base = StorageDir(); }
		else if (p[0] == '/') return Normalize(p);
		else if (workDir) base = Resolve(t, workDir) + "/";
		else
		{
			// the work folder: as 0A99 set it, else the game's for PC scripts (as CLEO 5) and this folder for Android's
			const std::string &w = St(t).workDir;
			base = !w.empty() ? w + "/" : IsPcScript(t) ? GameDir() : StorageDir();
		}
		while (!p.empty() && p[0] == '/') p.erase(0, 1);
		return Normalize(base + p);
	}

	std::string ReadPath(Thread t, const char *workDir = NULL)
	{
		char buf[512];
		return Resolve(t, ReadStringPointer(t, buf, sizeof(buf)), workDir);
	}

	// A string as an output: into a string variable, or as a handle of a buffer that lives on into an integer one
	void WriteText(Thread t, const std::string &s)
	{
		uint8_t type = OperandType(t);
		if (IsStringType(type)) { WriteString(t, s.c_str()); return; }
		static char ring[16][512];		// fixed buffers: their handles are made once
		static int next;
		char *b = ring[next++ & 15];
		snprintf(b, 512, "%s", s.c_str());
		SetInt(t, int32_t(ToHandle(b, 512)));
	}

	// ---- CLEO functions (0AB1), as CLEO 5 runs them: a new scope for the locals, the gosub stack and the condition ----

	void Jump(Thread t, int32_t label)
	{
		ptr base = F<ptr>(t, S_BASE);
		Ip(t) = label < 0 ? base - label : base + label;
	}

	OpcodeResult CLEO_CALL(Thread t)	// 0AB1
	{
		int32_t label = 0;
		if (IsStringType(OperandType(t)))
		{
			char buf[256];
			utils::log("CLEO: 0AB1 module export '%s' isn't supported; skipped", ReadString(t, buf, sizeof(buf)));
			SkipVarArgs(t);
			return OR_CONTINUE;
		}
		label = GetInt(t);
		int32_t n = OperandType(t) ? GetInt(t) : 0;
		Call c;
		int32_t args[kLocals] = {};
		for (int32_t i = 0; i < n; i++)
		{
			int32_t v;
			if (IsStringType(OperandType(t)))
			{
				char buf[512];
				c.strings.emplace_back(ReadString(t, buf, sizeof(buf)));
				v = int32_t(ToHandle(c.strings.back().c_str(), uint32_t(c.strings.back().size() + 1)));
				c.handles.push_back(uint32_t(v));
			}
			else v = GetInt(t);
			if (i < kLocals) args[i] = v;
		}
		c.ret = Ip(t);		// the variables for the returned values start here
		c.base = F<ptr>(t, S_BASE);
		memcpy(c.stack, t + S_STACK, sizeof(c.stack));
		c.sp = F<uint16_t>(t, S_SP);
		c.cond = F<uint8_t>(t, S_COND);
		c.logic = F<uint16_t>(t, S_LOGIC);
		c.notFlag = F<uint8_t>(t, S_NOT);
		c.argc = uint8_t(std::min(n, kLocals));
		int32_t *locals = Locals(t);
		memcpy(c.locals, locals, sizeof(c.locals));
		St(t).calls.push_back(std::move(c));
		memset(t + S_STACK, 0, sizeof(ptr) * kStack);
		F<uint16_t>(t, S_SP) = 0;
		F<uint8_t>(t, S_COND) = 0;
		F<uint16_t>(t, S_LOGIC) = 0;
		F<uint8_t>(t, S_NOT) = 0;
		memcpy(locals, args, sizeof(args));
		Jump(t, label);
		return OR_CONTINUE;
	}

	int VarArgCount(Thread t)
	{
		ptr saved = Ip(t);
		int n = 0;
		while (*Ip(t)) { SkipParams(t, 1); n++; }
		Ip(t) = saved;
		return n;
	}

	struct Returned { std::vector<int32_t> values; std::vector<std::string> texts; std::vector<bool> isText; };

	// Back to the caller with the values (strings stay strings); the condition joins the caller's as a command's would
	OpcodeResult FinishReturn(Thread t, const Returned &r)
	{
		State &st = St(t);
		Call c = std::move(st.calls.back());
		st.calls.pop_back();
		bool result = F<uint8_t>(t, S_COND) != 0;
		F<ptr>(t, S_BASE) = c.base;
		memcpy(t + S_STACK, c.stack, sizeof(c.stack));
		F<uint16_t>(t, S_SP) = c.sp;
		memcpy(Locals(t), c.locals, sizeof(c.locals));
		if (c.notFlag) result = !result;
		uint16_t lo = c.logic;
		if (lo >= 1 && lo <= 8) { result = c.cond && result; lo--; }
		else if (lo >= 21 && lo <= 28) { result = c.cond || result; lo = lo == 21 ? 0 : lo - 1; }
		F<uint8_t>(t, S_COND) = result;
		F<uint16_t>(t, S_LOGIC) = lo;
		F<uint8_t>(t, S_NOT) = 0;
		Ip(t) = c.ret;
		for (size_t i = 0; *Ip(t); i++)
		{
			if (i >= r.values.size()) { SkipParams(t, 1); continue; }
			if (r.isText[i]) WriteText(t, r.texts[i]);
			else *GetVarPointer(t) = r.values[i];
		}
		Ip(t)++;
		for (uint32_t h : c.handles) ForgetHandle(h);
		return OR_CONTINUE;
	}

	// The command's values up to count, the rest skipped with the 0 that ends them
	OpcodeResult CleoReturn(Thread t, int count)
	{
		Returned r;
		for (int i = 0; i < count && *Ip(t); i++)
		{
			bool text = IsStringType(OperandType(t));
			char buf[512];
			r.texts.push_back(text ? ReadString(t, buf, sizeof(buf)) : "");
			r.values.push_back(text ? 0 : GetInt(t));
			r.isText.push_back(text);
		}
		SkipVarArgs(t);
		if (St(t).calls.empty())
		{
			utils::log("CLEO: a function return without 0AB1 in '%.8s'", t + S_NAME);
			return OR_CONTINUE;
		}
		return FinishReturn(t, r);
	}

	OpcodeResult CLEO_RETURN(Thread t)		// 0AB2: the count, then the values
	{
		int count = *Ip(t) ? GetInt(t) : 0;
		return CleoReturn(t, count);
	}

	OpcodeResult CLEO_RETURN_WITH(Thread t)	// 2002
	{
		int count = VarArgCount(t) - 1;
		bool result = GetInt(t) != 0;
		F<uint8_t>(t, S_COND) = result;
		F<uint16_t>(t, S_LOGIC) = 0;
		return CleoReturn(t, std::max(count, 0));
	}

	OpcodeResult CLEO_RETURN_FAIL(Thread t)	// 2003
	{
		F<uint8_t>(t, S_COND) = 0;
		F<uint16_t>(t, S_LOGIC) = 0;
		return CleoReturn(t, 0);
	}

	OpcodeResult GET_CLEO_ARG_COUNT(Thread t)	// 2000
	{
		State &st = St(t);
		SetInt(t, st.calls.empty() ? 0 : st.calls.back().argc);
		return OR_CONTINUE;
	}

	OpcodeResult RETURN(Thread t)	// 0051: inside a CLEO function with no gosub left, it returns from the function
	{
		if (F<uint16_t>(t, S_SP) == 0 && !St(t).calls.empty())
			return FinishReturn(t, Returned());	// no values: the caller's result variables keep theirs
		return OR_NATIVE;
	}

	OpcodeResult GOSUB_IF_FALSE(Thread t)	// 0AA0
	{
		int32_t label = GetInt(t);
		if (F<uint8_t>(t, S_COND)) return OR_CONTINUE;
		uint16_t &sp = F<uint16_t>(t, S_SP);
		if (sp >= kStack) { utils::log("CLEO: gosub stack full in '%.8s'", t + S_NAME); return OR_CONTINUE; }
		cast<ptr *>(t + S_STACK)[sp++] = Ip(t);
		Jump(t, label);
		return OR_CONTINUE;
	}

	OpcodeResult RETURN_IF_FALSE(Thread t)	// 0AA1
	{
		if (F<uint8_t>(t, S_COND)) return OR_CONTINUE;
		uint16_t &sp = F<uint16_t>(t, S_SP);
		if (sp == 0) { utils::log("CLEO: return_if_false without gosub in '%.8s'", t + S_NAME); return OR_CONTINUE; }
		Ip(t) = cast<ptr *>(t + S_STACK)[--sp];
		return OR_CONTINUE;
	}

	// ---- scripts ----

	OpcodeResult STREAM_CUSTOM_SCRIPT(Thread t)	// 0A92: the file, then the new script's first locals
	{
		std::string path = ReadPath(t, "cleo:");
		ptr s = StreamScript(path);
		SetCondition(t, s != NULL);
		if (!s) { utils::log("CLEO: can't start script '%s'", path.c_str()); SkipVarArgs(t); return OR_CONTINUE; }
		St(s).workDir = St(t).workDir;
		G.ReadParametersForNewlyStartedScript(t, s);
		return OR_CONTINUE;
	}

	OpcodeResult LOAD_AND_LAUNCH_CUSTOM_MISSION(Thread t)	// 0A94: a .cm, with the mission's locals
	{
		std::string path = ReadPath(t, "cleo:") + ".cm";
		ptr s = StreamScript(path);
		SetCondition(t, s != NULL);
		if (!s || !G.missionLocals) { utils::log("CLEO: can't start mission '%s'", path.c_str()); SkipVarArgs(t); return OR_CONTINUE; }
		F<uint8_t>(s, S_MISSION) = 1;
		if (G.WipeMissionLocals) G.WipeMissionLocals();
		G.ReadParametersForNewlyStartedScript(t, cast<Thread>(G.missionLocals) - S_LOCALS);
		return OR_CONTINUE;
	}

	OpcodeResult SAVE_THIS_CUSTOM_SCRIPT(Thread t)	// 0A95
	{
		State &st = St(t);
		if (!st.save) utils::log("CLEO: '%.8s' asks to be saved; saving custom scripts isn't supported yet", t + S_NAME);
		st.save = true;
		return OR_CONTINUE;
	}

	OpcodeResult IS_GAME_VERSION_ORIGINAL(Thread t) { SetCondition(t, true); return OR_CONTINUE; }	// 0AA9

	OpcodeResult SET_CLEO_SHARED_VAR(Thread t)	// 0AB3
	{
		int32_t i = GetInt(t), v = GetInt(t);
		if (i >= 0 && i < 0x400) sharedVars[i] = v;
		return OR_CONTINUE;
	}

	OpcodeResult GET_CLEO_SHARED_VAR(Thread t)	// 0AB4
	{
		int32_t i = GetInt(t);
		SetInt(t, i >= 0 && i < 0x400 ? sharedVars[i] : 0);
		return OR_CONTINUE;
	}

	bool SameName(Thread s, const char *name) { return !strncasecmp(cast<const char *>(s + S_NAME), name, 7); }

	void EndGameScript(Thread s)	// as 0459 ends one
	{
		G.RemoveScriptFromList(s, G.activeScripts);
		G.AddScriptToList(s, G.idleScripts);
		G.ShutdownThisScript(s);
	}

	OpcodeResult TERMINATE_ALL_SCRIPTS_WITH_THIS_NAME(Thread t)	// 0459: the game's scripts, not custom ones
	{
		char name[16];
		ReadString(t, name, sizeof(name));
		for (ptr s = *G.activeScripts; s; )
		{
			ptr next = *cast<ptr *>(s);
			if (!IsCustom(s) && SameName(s, name)) EndGameScript(s);
			s = next;
		}
		return OR_CONTINUE;
	}

	OpcodeResult TERMINATE_ALL_CUSTOM_SCRIPTS_WITH_THIS_NAME(Thread t)	// 0ABA
	{
		char name[16];
		ReadString(t, name, sizeof(name));
		bool self = false;
		for (ptr s = *G.activeScripts; s; )
		{
			ptr next = *cast<ptr *>(s);
			if (IsCustom(s) && SameName(s, name))
			{
				if (s == t) self = true;
				else EndCustomScript(s);
			}
			s = next;
		}
		if (self) { EndCustomScript(t); return OR_INTERRUPT; }
		return OR_CONTINUE;
	}

	Thread ScriptAt(int32_t address)
	{
		ptr p = cast<ptr>(FromHandle(uint32_t(address)));
		for (ptr s = *G.activeScripts; s; s = *cast<ptr *>(s)) if (s == p) return s;
		return NULL;
	}

	OpcodeResult GET_THIS_SCRIPT_STRUCT(Thread t) { SetInt(t, int32_t(ToHandle(t, 0x130))); return OR_CONTINUE; }	// 0A9F
	OpcodeResult GET_SCRIPT_STRUCT_JUST_CREATED(Thread t)	// 2404: StartNewScript puts new scripts first in the list
	{
		SetInt(t, int32_t(ToHandle(*G.activeScripts, 0x130)));
		return OR_CONTINUE;
	}
	OpcodeResult IS_SCRIPT_RUNNING(Thread t) { SetCondition(t, ScriptAt(GetInt(t)) != NULL); return OR_CONTINUE; }	// 2405
	OpcodeResult TERMINATE_SCRIPT(Thread t)	// 2408
	{
		Thread s = ScriptAt(GetInt(t));
		if (!s) return OR_CONTINUE;
		if (IsCustom(s)) { EndCustomScript(s); return s == t ? OR_INTERRUPT : OR_CONTINUE; }
		EndGameScript(s);
		return s == t ? OR_INTERRUPT : OR_CONTINUE;
	}

	// ---- maths and bits ----

	template <typename Op> OpcodeResult Binary(Thread t, Op op) { int32_t a = GetInt(t), b = GetInt(t); SetInt(t, op(a, b)); return OR_CONTINUE; }
	template <typename Op> OpcodeResult Compound(Thread t, Op op) { int32_t *v = GetVarPointer(t); int32_t b = GetInt(t); *v = op(*v, b); return OR_CONTINUE; }
	#define BIN(name, expr) OpcodeResult name(Thread t) { return Binary(t, [](int32_t a, int32_t b) { return int32_t(expr); }); }
	#define CMP(name, expr) OpcodeResult name(Thread t) { return Compound(t, [](int32_t a, int32_t b) { return int32_t(expr); }); }
	BIN(INT_ADD, a + b) BIN(INT_SUB, a - b) BIN(INT_MUL, a * b) BIN(INT_DIV, b ? a / b : 0)
	BIN(BIT_AND, a & b) BIN(BIT_OR, a | b) BIN(BIT_XOR, a ^ b) BIN(MOD, b ? a % b : 0)
	BIN(BIT_SHR, a >> (b & 31)) BIN(BIT_SHL, uint32_t(a) << (b & 31))
	CMP(BIT_AND_COMPOUND, a & b) CMP(BIT_OR_COMPOUND, a | b) CMP(BIT_XOR_COMPOUND, a ^ b) CMP(MOD_COMPOUND, b ? a % b : 0)
	CMP(BIT_SHR_COMPOUND, a >> (b & 31)) CMP(BIT_SHL_COMPOUND, uint32_t(a) << (b & 31))
	#undef BIN
	#undef CMP
	OpcodeResult BIT_NOT(Thread t) { int32_t a = GetInt(t); SetInt(t, ~a); return OR_CONTINUE; }
	OpcodeResult BIT_NOT_COMPOUND(Thread t) { int32_t *v = GetVarPointer(t); *v = ~*v; return OR_CONTINUE; }
	OpcodeResult SIGN_EXTEND(Thread t)	// 0B1E
	{
		int32_t *v = GetVarPointer(t);
		int32_t size = GetInt(t);
		if (size <= 0 || size > 4) return OR_CONTINUE;
		uint32_t high = 0xFFFFFFFFu << (size * 8 - 1);
		*v = int32_t(*v & (1u << (size * 8 - 1)) ? uint32_t(*v) | high : uint32_t(*v) & ~high);
		return OR_CONTINUE;
	}
	OpcodeResult POW(Thread t) { float a = GetFloat(t), b = GetFloat(t); SetFloat(t, powf(a, b)); return OR_CONTINUE; }
	OpcodeResult LOG(Thread t) { float a = GetFloat(t), b = GetFloat(t); SetFloat(t, logf(a) / logf(b)); return OR_CONTINUE; }
	OpcodeResult IS_BIT_SET(Thread t) { uint32_t v = uint32_t(GetInt(t)); int32_t b = GetInt(t); SetCondition(t, b >= 0 && b < 32 && (v >> b) & 1); return OR_CONTINUE; }
	OpcodeResult SET_BIT(Thread t) { int32_t *v = GetVarPointer(t); int32_t b = GetInt(t); if (b >= 0 && b < 32) *v |= 1 << b; return OR_CONTINUE; }
	OpcodeResult CLEAR_BIT(Thread t) { int32_t *v = GetVarPointer(t); int32_t b = GetInt(t); if (b >= 0 && b < 32) *v &= ~(1 << b); return OR_CONTINUE; }
	OpcodeResult TOGGLE_BIT(Thread t)
	{
		int32_t *v = GetVarPointer(t);
		int32_t b = GetInt(t);
		bool on = GetInt(t) != 0;
		if (b >= 0 && b < 32) *v = on ? *v | 1 << b : *v & ~(1 << b);
		return OR_CONTINUE;
	}
	OpcodeResult IS_TRUTHY(Thread t)	// 2704
	{
		if (IsStringType(OperandType(t))) { char buf[4]; SetCondition(t, ReadString(t, buf, sizeof(buf))[0] != 0); }
		else SetCondition(t, GetInt(t) != 0);
		return OR_CONTINUE;
	}
	std::mt19937 rng{ std::random_device{}() };
	// 2705-2707: one of the values, then the variable
	OpcodeResult PickRandom(Thread t, bool text)
	{
		int n = VarArgCount(t) - 1;
		if (n < 1) { SkipVarArgs(t); return OR_CONTINUE; }
		int pick = std::uniform_int_distribution<int>(0, n - 1)(rng);
		SkipParams(t, pick);
		char buf[512];
		std::string s = text ? ReadStringPointer(t, buf, sizeof(buf)) : "";
		int32_t v = text ? 0 : GetInt(t);
		SkipParams(t, n - pick - 1);
		if (text) WriteText(t, s);
		else SetInt(t, v);
		SkipVarArgs(t);
		return OR_CONTINUE;
	}
	OpcodeResult PICK_RANDOM_INT(Thread t) { return PickRandom(t, false); }
	OpcodeResult PICK_RANDOM_TEXT(Thread t) { return PickRandom(t, true); }
	OpcodeResult RANDOM_CHANCE(Thread t)
	{
		float p = GetFloat(t);
		SetCondition(t, std::uniform_real_distribution<float>(0.0f, 100.0f)(rng) < p);
		return OR_CONTINUE;
	}

	// ---- memory ----

	OpcodeResult GET_VAR_POINTER(Thread t)	// 0AC7: for a PC script, a value it can subtract from 0AC8's (core.cpp)
	{
		int32_t *p = GetVarPointer(t);
		uint32_t near = IsPcScript(t) ? core::near_value(p) : 0;
		SetInt(t, int32_t(near ? near : ToHandle(p, 4)));
		return OR_CONTINUE;
	}
	OpcodeResult FREE_DYNAMIC_LIBRARY(Thread t) { GetInt(t); return OR_CONTINUE; }	// 0AA3: 0AA2 never loads one
	float lastFloat;	// what a call (pcmem.cpp) returned in its float register, for 0AE9
	OpcodeResult POP_FLOAT(Thread t) { SetFloat(t, lastFloat); return OR_CONTINUE; }	// 0AE9
	ptr Address(int32_t value);	// pcmem.cpp: a handle, a label or a PC variable
	ptr Addr(Thread t) { return Address(GetInt(t)); }
	OpcodeResult COPY_MEMORY(Thread t)	// 2400
	{
		ptr src = Addr(t), dst = Addr(t);
		int32_t size = GetInt(t);
		if (src && dst && size > 0) memmove(dst, src, size_t(size));
		return OR_CONTINUE;
	}
	OpcodeResult READ_MEMORY_WITH_OFFSET(Thread t)	// 2401
	{
		ptr p = Addr(t);
		int32_t o = GetInt(t), size = std::clamp(GetInt(t), 0, 4);
		int32_t v = 0;
		if (p && size) memcpy(&v, p + o, size_t(size));
		SetInt(t, v);
		return OR_CONTINUE;
	}
	OpcodeResult WRITE_MEMORY_WITH_OFFSET(Thread t)	// 2402
	{
		ptr p = Addr(t);
		int32_t o = GetInt(t), size = GetInt(t);
		if (IsStringType(OperandType(t)))
		{
			char buf[512] = {};
			ReadString(t, buf, sizeof(buf));
			if (p && size > 0) memcpy(p + o, buf, size_t(std::min(size, int32_t(sizeof(buf)))));
			return OR_CONTINUE;
		}
		int32_t v = GetInt(t);
		if (!p || size <= 0) return OR_CONTINUE;
		if (size == 2 || size == 4 || size == 1) memcpy(p + o, &v, size_t(size));
		else memset(p + o, v & 0xFF, size_t(size));
		return OR_CONTINUE;
	}
	OpcodeResult FORGET_MEMORY(Thread t) { ForgetHandle(uint32_t(GetInt(t))); return OR_CONTINUE; }	// 2403
	OpcodeResult IS_MEMORY_EQUAL(Thread t)	// 2407
	{
		ptr a = Addr(t), b = Addr(t);
		int32_t size = GetInt(t);
		SetCondition(t, a && b && size >= 0 && !memcmp(a, b, size_t(size)));
		return OR_CONTINUE;
	}

	// ---- text ----

	uint16_t *Wide(const std::string &s);
	std::string Format(Thread t, const char *fmt);
	std::string ReadFormatted(Thread t)
	{
		char buf[512];
		std::string fmt = ReadStringPointer(t, buf, sizeof(buf));
		return Format(t, fmt.c_str());
	}
	void Help(const std::string &s) { if (G.SetHelpMessage) G.SetHelpMessage(NULL, Wide(s), true, false, false, 0); }
	void Message(const std::string &s, int32_t time, bool now)
	{
		auto add = now ? G.AddMessageJumpQ : G.AddMessage;
		if (add) add(NULL, Wide(s), uint32_t(time), 0, false);
	}
	void Big(const std::string &s, int32_t time, int32_t style)
	{
		if (G.AddBigMessage) G.AddBigMessage(Wide(s), uint32_t(time), uint16_t(std::clamp(style - 1, 0, 6)));
	}
	OpcodeResult PRINT_HELP_STRING(Thread t) { char b[512]; Help(ReadStringPointer(t, b, sizeof(b))); return OR_CONTINUE; }	// 0ACA
	OpcodeResult PRINT_BIG_STRING(Thread t)	// 0ACB
	{
		char b[512];
		std::string s = ReadStringPointer(t, b, sizeof(b));
		int32_t time = GetInt(t), style = GetInt(t);
		Big(s, time, style);
		return OR_CONTINUE;
	}
	OpcodeResult PrintString(Thread t, bool now)
	{
		char b[512];
		std::string s = ReadStringPointer(t, b, sizeof(b));
		Message(s, GetInt(t), now);
		return OR_CONTINUE;
	}
	OpcodeResult PRINT_STRING(Thread t) { return PrintString(t, false); }		// 0ACC
	OpcodeResult PRINT_STRING_NOW(Thread t) { return PrintString(t, true); }	// 0ACD
	OpcodeResult PRINT_HELP_FORMATTED(Thread t) { Help(ReadFormatted(t)); return OR_CONTINUE; }	// 0ACE
	OpcodeResult PRINT_BIG_FORMATTED(Thread t)	// 0ACF
	{
		char b[512];
		std::string fmt = ReadStringPointer(t, b, sizeof(b));
		int32_t time = GetInt(t), style = GetInt(t);
		Big(Format(t, fmt.c_str()), time, style);
		return OR_CONTINUE;
	}
	OpcodeResult PrintFormatted(Thread t, bool now)
	{
		char b[512];
		std::string fmt = ReadStringPointer(t, b, sizeof(b));
		int32_t time = GetInt(t);
		Message(Format(t, fmt.c_str()), time, now);
		return OR_CONTINUE;
	}
	OpcodeResult PRINT_FORMATTED(Thread t) { return PrintFormatted(t, false); }		// 0AD0
	OpcodeResult PRINT_FORMATTED_NOW(Thread t) { return PrintFormatted(t, true); }	// 0AD1

	// 0AD4, 0ADA: sscanf into the variables; %s goes into a string variable, or the buffer an integer one's handle names
	int Scan(Thread t, const char *src, const char *format, int *consumed = NULL)
	{
		std::vector<void *> out;
		std::vector<std::pair<std::string, size_t>> texts;	// for string variables: scanned text, its output index
		std::vector<uint8_t> types;
		std::vector<ptr> textIps;
		const char *f = format;
		auto nextIsString = [&]() {
			while (*f)
			{
				if (*f++ != '%') continue;
				if (*f == '%' || *f == '*') { f++; continue; }
				while (*f && isdigit((unsigned char)*f)) f++;
				return *f == 's' || *f == '[';
			}
			return false;
		};
		static char textBuf[35][512];
		while (*Ip(t) && out.size() < 35)
		{
			bool str = nextIsString();
			uint8_t type = OperandType(t);
			if (IsStringType(type))
			{
				textIps.push_back(Ip(t));
				SkipParams(t, 1);
				textBuf[out.size()][0] = 0;
				out.push_back(textBuf[out.size()]);
				texts.push_back({ "", out.size() - 1 });
			}
			else if (str) out.push_back(FromHandle(uint32_t(GetInt(t))));
			else out.push_back(GetVarPointer(t));
		}
		SkipVarArgs(t);
		ptr after = Ip(t);
		std::string fmt = format;
		if (consumed) { *consumed = 0; fmt += "%n"; out.push_back(consumed); }	// how far it read; %n isn't counted
		while (out.size() < 36) out.push_back(NULL);
		int n = sscanf(src, fmt.c_str(), out[0], out[1], out[2], out[3], out[4], out[5], out[6], out[7], out[8], out[9], out[10],
					   out[11], out[12], out[13], out[14], out[15], out[16], out[17], out[18], out[19], out[20], out[21],
					   out[22], out[23], out[24], out[25], out[26], out[27], out[28], out[29], out[30], out[31], out[32],
					   out[33], out[34], out[35]);
		for (size_t i = 0; i < textIps.size(); i++)
		{
			Ip(t) = textIps[i];
			WriteString(t, textBuf[texts[i].second]);
		}
		Ip(t) = after;
		return n;
	}
	OpcodeResult SCAN_STRING(Thread t)	// 0AD4
	{
		char a[512], b[512];
		std::string src = ReadStringPointer(t, a, sizeof(a)), fmt = ReadStringPointer(t, b, sizeof(b));
		int32_t *count = GetVarPointer(t);
		int wanted = VarArgCount(t);
		*count = Scan(t, src.c_str(), fmt.c_str());
		SetCondition(t, *count == wanted);
		return OR_CONTINUE;
	}
	OpcodeResult GET_NAME_OF_VEHICLE_MODEL(Thread t)	// 0ADB: the model's game name key, as the game reads it (CCurrentVehicle)
	{
		uint32_t model = uint32_t(GetInt(t));
		std::string name;
		if (void *mi = model < 20000 && g.modelInfo ? g.modelInfo[model] : NULL) name.assign(cast<const char *>(mi) + 0x62, strnlen(cast<const char *>(mi) + 0x62, 8));
		WriteText(t, name);
		return OR_CONTINUE;
	}
	OpcodeResult STRING_FLOAT_FORMAT(Thread t)	// 0AED
	{
		float v = GetFloat(t);
		char b[64], out[64];
		snprintf(out, sizeof(out), ReadStringPointer(t, b, sizeof(b)), double(v));
		WriteText(t, out);
		return OR_CONTINUE;
	}
	std::string Text(Thread t) { char b[512]; return ReadStringPointer(t, b, sizeof(b)); }
	std::string Lower(std::string s) { for (char &c : s) c = char(tolower((unsigned char)c)); return s; }
	OpcodeResult IS_TEXT_EMPTY(Thread t) { SetCondition(t, Text(t).empty()); return OR_CONTINUE; }	// 2600
	template <typename Test> OpcodeResult TextTest(Thread t, Test test)
	{
		std::string a = Text(t), b = Text(t);
		if (GetInt(t)) { a = Lower(a); b = Lower(b); }
		SetCondition(t, test(a, b));
		return OR_CONTINUE;
	}
	OpcodeResult IS_TEXT_EQUAL(Thread t) { return TextTest(t, [](const std::string &a, const std::string &b) { return a == b; }); }
	OpcodeResult IS_TEXT_IN_TEXT(Thread t) { return TextTest(t, [](const std::string &a, const std::string &b) { return a.find(b) != std::string::npos; }); }
	OpcodeResult IS_TEXT_PREFIX(Thread t) { return TextTest(t, [](const std::string &a, const std::string &b) { return a.compare(0, b.size(), b) == 0; }); }
	OpcodeResult IS_TEXT_SUFFIX(Thread t)
	{
		return TextTest(t, [](const std::string &a, const std::string &b) { return a.size() >= b.size() && a.compare(a.size() - b.size(), b.size(), b) == 0; });
	}
	OpcodeResult GET_TEXT_LENGTH(Thread t) { SetInt(t, int32_t(Text(t).size())); return OR_CONTINUE; }	// 2608
	OpcodeResult ADD_TEXT_LABEL_FORMATTED(Thread t)	// 2609
	{
		char key[16];
		ReadString(t, key, sizeof(key));
		AddGxt(key, ReadFormatted(t).c_str());
		return OR_CONTINUE;
	}
	OpcodeResult DISPLAY_TEXT_FORMATTED(Thread t)	// 2605: as 033E, with the text itself under a new key
	{
		float x = GetFloat(t), y = GetFloat(t);
		std::string s = ReadFormatted(t);
		if (!G.introTextLines || *G.introTextCount >= 96) return OR_CONTINUE;
		static unsigned counter;
		char key[8];
		snprintf(key, sizeof(key), "\x01" "CL%04X", counter++ & 0xFFFF);
		AddGxt(key, s.c_str());
		uint8_t *line = G.introTextLines + 0x44 * *G.introTextCount;
		memcpy(line + 0x2C, &x, 4);
		memcpy(line + 0x30, &y, 4);
		strncpy(cast<char *>(line + 0x34), key, 8);
		(*G.introTextCount)++;
		return OR_CONTINUE;
	}
	OpcodeResult LoadFxt(Thread t, bool unload)	// 2606, 2607
	{
		std::string path = ReadPath(t);
		uint32_t size = 0;
		char *raw = cast<char *>(utils::load_binary_file(path, size));
		if (!raw || !size) { free(raw); SetCondition(t, false); return OR_CONTINUE; }
		std::string text(raw, size);
		free(raw);
		text::load_gxt_entries_from_text(&text[0], size, unload);
		SetCondition(t, true);
		return OR_CONTINUE;
	}
	OpcodeResult LOAD_FXT(Thread t) { return LoadFxt(t, false); }
	OpcodeResult UNLOAD_FXT(Thread t) { return LoadFxt(t, true); }

	// ---- debugging: messages go to cleo.log, and on screen ----

	void Trace(Thread t, const std::string &s)
	{
		utils::log("[%.8s] %s", t + S_NAME, s.c_str());
		if (screenLog) ui::screen_log(s);
	}
	OpcodeResult DEBUG_ON(Thread t) { St(t).debug = true; return OR_CONTINUE; }		// 00C3
	OpcodeResult DEBUG_OFF(Thread t) { St(t).debug = false; return OR_CONTINUE; }	// 00C4
	OpcodeResult WRITE_DEBUG(Thread t)	// 0662
	{
		std::string s = Text(t);
		if (St(t).debug) Trace(t, s);
		return OR_CONTINUE;
	}
	OpcodeResult WRITE_DEBUG_WITH_INT(Thread t)	// 0663
	{
		std::string s = Text(t);
		int32_t v = GetInt(t);
		if (St(t).debug) Trace(t, s + " " + std::to_string(v));
		return OR_CONTINUE;
	}
	OpcodeResult WRITE_DEBUG_WITH_FLOAT(Thread t)	// 0664
	{
		std::string s = Text(t);
		float v = GetFloat(t);
		char b[32];
		snprintf(b, sizeof(b), " %g", double(v));
		if (St(t).debug) Trace(t, s + b);
		return OR_CONTINUE;
	}
	OpcodeResult BREAKPOINT(Thread t)	// 2100: logged; nothing pauses on a phone
	{
		GetInt(t);
		Trace(t, "breakpoint: " + ReadFormatted(t));
		return OR_CONTINUE;
	}
	OpcodeResult TRACE(Thread t) { Trace(t, ReadFormatted(t)); return OR_CONTINUE; }	// 2101
	OpcodeResult LOG_TO_FILE(Thread t)	// 2102
	{
		std::string path = ReadPath(t);
		bool stamp = GetInt(t) != 0;
		std::string s = ReadFormatted(t);
		if (FILE *f = fopen(path.c_str(), "ab"))
		{
			if (stamp)
			{
				time_t now = time(NULL);
				char b[32];
				strftime(b, sizeof(b), "%d/%m/%Y %H:%M:%S ", localtime(&now));
				fputs(b, f);
			}
			fputs(s.c_str(), f);
			fputs("\r\n", f);
			fclose(f);
		}
		return OR_CONTINUE;
	}

	// ---- files and folders ----

	enum { TYPE_FILE = 0x10, TYPE_FIND = 0x11 };
	struct Find { DIR *dir; std::string pattern; };
	FILE *FileArg(Thread t)
	{
		uint32_t h = uint32_t(GetInt(t));
		return HandleType(h) == TYPE_FILE ? cast<FILE *>(FromHandle(h)) : NULL;
	}

	OpcodeResult SET_CURRENT_DIRECTORY(Thread t)	// 0A99: 0 the game's folder, 1 the saves', 2 the script's, or a path
	{
		std::string dir;
		if (IsStringType(OperandType(t))) dir = ReadPath(t);
		else
		{
			int32_t i = GetInt(t);
			dir = i == 2 ? ScriptDir(t) : GameDir();
		}
		while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
		St(t).workDir = dir;
		return OR_CONTINUE;
	}

	OpcodeResult OPEN_FILE(Thread t)	// 0A9A: the mode is a string, or (CLEO 3) up to four characters in an integer
	{
		std::string path = ReadPath(t);
		char mode[16] = {};
		if (IsStringType(OperandType(t))) ReadString(t, mode, sizeof(mode));
		else { int32_t m = GetInt(t); memcpy(mode, &m, 4); }
		FILE *f = fopen(path.c_str(), mode);
		SetInt(t, f ? int32_t(ToHandle(f, 0, TYPE_FILE)) : 0);
		SetCondition(t, f != NULL);
		return OR_CONTINUE;
	}
	OpcodeResult CLOSE_FILE(Thread t)	// 0A9B
	{
		uint32_t h = uint32_t(GetInt(t));
		if (HandleType(h) != TYPE_FILE) return OR_CONTINUE;
		if (FILE *f = cast<FILE *>(FromHandle(h))) fclose(f);
		ForgetHandle(h);
		return OR_CONTINUE;
	}
	OpcodeResult GET_FILE_SIZE(Thread t)	// 0A9C
	{
		FILE *f = FileArg(t);
		int32_t size = 0;
		if (f) { long at = ftell(f); fseek(f, 0, SEEK_END); size = int32_t(ftell(f)); fseek(f, at, SEEK_SET); }
		SetInt(t, size);
		return OR_CONTINUE;
	}
	OpcodeResult READ_FROM_FILE(Thread t)	// 0A9D: into the variable, at most its 4 bytes... or more, as on PC
	{
		FILE *f = FileArg(t);
		int32_t size = GetInt(t);
		int32_t *v = GetVarPointer(t);
		*v = 0;
		if (f && size > 0) fread(v, 1, size_t(size), f);
		return OR_CONTINUE;
	}
	OpcodeResult WRITE_TO_FILE(Thread t)	// 0A9E
	{
		FILE *f = FileArg(t);
		int32_t size = GetInt(t);
		uint8_t type = OperandType(t);
		char buf[512] = {};
		const void *src;
		if (type == 0x02 || type == 0x03 || type == 0x07 || type == 0x08) src = GetVarPointer(t);
		else if (IsStringType(type)) { ReadString(t, buf, sizeof(buf)); src = buf; size = std::min<int32_t>(size, sizeof(buf)); }
		else { int32_t v = GetInt(t); memcpy(buf, &v, 4); src = buf; size = std::min(size, 4); }
		if (f && size > 0) { fwrite(src, 1, size_t(size), f); fflush(f); }
		return OR_CONTINUE;
	}
	bool IsFile(const std::string &p) { struct stat s; return !stat(p.c_str(), &s) && S_ISREG(s.st_mode); }
	bool IsDir(const std::string &p) { struct stat s; return !stat(p.c_str(), &s) && S_ISDIR(s.st_mode); }
	OpcodeResult DOES_FILE_EXIST(Thread t) { SetCondition(t, IsFile(ReadPath(t))); return OR_CONTINUE; }		// 0AAB
	OpcodeResult DOES_DIRECTORY_EXIST(Thread t) { SetCondition(t, IsDir(ReadPath(t))); return OR_CONTINUE; }	// 0AE4
	OpcodeResult CREATE_DIRECTORY(Thread t) { SetCondition(t, mkdir(ReadPath(t).c_str(), 0777) == 0); return OR_CONTINUE; }	// 0AE5
	OpcodeResult FILE_SEEK(Thread t)	// 0AD5
	{
		FILE *f = FileArg(t);
		int32_t o = GetInt(t), origin = GetInt(t);
		SetCondition(t, f && fseek(f, o, origin) == 0);
		return OR_CONTINUE;
	}
	OpcodeResult IS_END_OF_FILE_REACHED(Thread t)	// 0AD6
	{
		FILE *f = FileArg(t);
		SetCondition(t, !f || feof(f) || ferror(f));
		return OR_CONTINUE;
	}
	OpcodeResult READ_STRING_FROM_FILE(Thread t)	// 0AD7: a line, without its line break
	{
		FILE *f = FileArg(t);
		ptr out = Ip(t);
		SkipParams(t, 1);
		int32_t size = GetInt(t);
		std::string line(size > 0 ? size_t(size) : 1, '\0');
		bool ok = f && size > 0 && fgets(&line[0], size, f);
		if (ok)
		{
			line.resize(strlen(line.c_str()));
			while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
			ptr after = Ip(t);
			Ip(t) = out;
			WriteText(t, line);
			Ip(t) = after;
		}
		SetCondition(t, ok || size == 0);
		return OR_CONTINUE;
	}
	OpcodeResult WRITE_STRING_TO_FILE(Thread t)	// 0AD8
	{
		FILE *f = FileArg(t);
		std::string s = Text(t);
		bool ok = f && fputs(s.c_str(), f) >= 0;
		if (f) fflush(f);
		SetCondition(t, ok);
		return OR_CONTINUE;
	}
	OpcodeResult WRITE_FORMATTED_STRING_TO_FILE(Thread t)	// 0AD9
	{
		FILE *f = FileArg(t);
		std::string s = ReadFormatted(t);
		if (f) { fputs(s.c_str(), f); fflush(f); }
		return OR_CONTINUE;
	}
	OpcodeResult SCAN_FILE(Thread t)	// 0ADA: a line of the file through 0AD4's scan
	{
		FILE *f = FileArg(t);
		char fbuf[512];
		std::string fmt = ReadStringPointer(t, fbuf, sizeof(fbuf));
		int32_t *count = GetVarPointer(t);
		char rest[4096] = {};
		long at = f ? ftell(f) : 0;
		if (f) fread(rest, 1, sizeof(rest) - 1, f);
		int used = 0;	// as fscanf, the file moves on past what was read
		*count = Scan(t, rest, fmt.c_str(), &used);
		if (f) fseek(f, at + used, SEEK_SET);
		SetCondition(t, true);
		return OR_CONTINUE;
	}
	bool NextMatch(Find &fd, std::string &name)
	{
		while (dirent *e = readdir(fd.dir))
		{
			if (!fnmatch(fd.pattern.c_str(), e->d_name, FNM_CASEFOLD)) { name = e->d_name; return true; }
		}
		return false;
	}
	OpcodeResult FIND_FIRST_FILE(Thread t)	// 0AE6
	{
		std::string mask = ReadPath(t);
		size_t slash = mask.find_last_of('/');
		Find *fd = new Find{ opendir(mask.substr(0, slash + 1).c_str()), mask.substr(slash + 1) };
		std::string name;
		if (!fd->dir || !NextMatch(*fd, name))
		{
			if (fd->dir) closedir(fd->dir);
			delete fd;
			SetInt(t, -1);
			SkipParams(t, 1);
			SetCondition(t, false);
			return OR_CONTINUE;
		}
		SetInt(t, int32_t(ToHandle(fd, 0, TYPE_FIND)));
		WriteText(t, name);
		SetCondition(t, true);
		return OR_CONTINUE;
	}
	OpcodeResult FIND_NEXT_FILE(Thread t)	// 0AE7
	{
		uint32_t h = uint32_t(GetInt(t));
		Find *fd = HandleType(h) == TYPE_FIND ? cast<Find *>(FromHandle(h)) : NULL;
		std::string name;
		if (!fd || !NextMatch(*fd, name)) { SkipParams(t, 1); SetCondition(t, false); return OR_CONTINUE; }
		WriteText(t, name);
		SetCondition(t, true);
		return OR_CONTINUE;
	}
	OpcodeResult FIND_CLOSE(Thread t)	// 0AE8
	{
		uint32_t h = uint32_t(GetInt(t));
		if (HandleType(h) != TYPE_FIND) return OR_CONTINUE;
		Find *fd = cast<Find *>(FromHandle(h));
		if (fd) { closedir(fd->dir); delete fd; }
		ForgetHandle(h);
		return OR_CONTINUE;
	}
	bool RemoveTree(const std::string &p)
	{
		if (DIR *d = opendir(p.c_str()))
		{
			while (dirent *e = readdir(d))
			{
				std::string n = e->d_name;
				if (n == "." || n == "..") continue;
				std::string c = p + "/" + n;
				if (IsDir(c) ? !RemoveTree(c) : unlink(c.c_str()) != 0) { closedir(d); return false; }
			}
			closedir(d);
		}
		return rmdir(p.c_str()) == 0;
	}
	bool CopyFile(const std::string &a, const std::string &b)
	{
		FILE *in = fopen(a.c_str(), "rb");
		if (!in) return false;
		FILE *out = fopen(b.c_str(), "wb");
		if (!out) { fclose(in); return false; }
		char buf[65536];
		size_t n;
		bool ok = true;
		while ((n = fread(buf, 1, sizeof(buf), in)) > 0) ok &= fwrite(buf, 1, n, out) == n;
		fclose(in);
		return fclose(out) == 0 && ok;
	}
	bool CopyTree(const std::string &a, const std::string &b)
	{
		DIR *d = opendir(a.c_str());
		if (!d) return false;
		mkdir(b.c_str(), 0777);
		bool ok = true;
		while (dirent *e = readdir(d))
		{
			std::string n = e->d_name;
			if (n == "." || n == "..") continue;
			ok &= IsDir(a + "/" + n) ? CopyTree(a + "/" + n, b + "/" + n) : CopyFile(a + "/" + n, b + "/" + n);
		}
		closedir(d);
		return ok;
	}
	OpcodeResult DELETE_FILE(Thread t) { SetCondition(t, unlink(ReadPath(t).c_str()) == 0); return OR_CONTINUE; }	// 0B00
	OpcodeResult DELETE_DIRECTORY(Thread t)	// 0B01
	{
		std::string p = ReadPath(t);
		bool all = GetInt(t) != 0;
		SetCondition(t, all ? RemoveTree(p) : rmdir(p.c_str()) == 0);
		return OR_CONTINUE;
	}
	template <bool Dir> OpcodeResult Move(Thread t)	// 0B02, 0B03
	{
		std::string a = ReadPath(t), b = ReadPath(t);
		SetCondition(t, (Dir ? IsDir(a) : IsFile(a)) && rename(a.c_str(), b.c_str()) == 0);
		return OR_CONTINUE;
	}
	OpcodeResult COPY_FILE(Thread t) { std::string a = ReadPath(t), b = ReadPath(t); SetCondition(t, CopyFile(a, b)); return OR_CONTINUE; }		// 0B04
	OpcodeResult COPY_DIRECTORY(Thread t) { std::string a = ReadPath(t), b = ReadPath(t); SetCondition(t, CopyTree(a, b)); return OR_CONTINUE; }	// 0B05
	OpcodeResult GET_FILE_POSITION(Thread t) { FILE *f = FileArg(t); SetInt(t, f ? int32_t(ftell(f)) : 0); return OR_CONTINUE; }	// 2300
	OpcodeResult READ_BLOCK_FROM_FILE(Thread t)	// 2301
	{
		FILE *f = FileArg(t);
		int32_t size = GetInt(t);
		ptr p = Addr(t);
		SetCondition(t, f && p && size >= 0 && fread(p, 1, size_t(size), f) == size_t(size));
		return OR_CONTINUE;
	}
	OpcodeResult WRITE_BLOCK_TO_FILE(Thread t)	// 2302
	{
		FILE *f = FileArg(t);
		int32_t size = GetInt(t);
		ptr p = Addr(t);
		bool ok = f && p && size >= 0 && fwrite(p, 1, size_t(size), f) == size_t(size);
		if (f) fflush(f);
		SetCondition(t, ok);
		return OR_CONTINUE;
	}
	OpcodeResult RESOLVE_FILEPATH(Thread t) { WriteText(t, ReadPath(t)); return OR_CONTINUE; }	// 2303
	OpcodeResult GET_SCRIPT_FILENAME(Thread t)	// 2304: -1 is this script
	{
		int32_t a = GetInt(t);
		bool full = GetInt(t) != 0;
		Thread s = a == -1 ? t : ScriptAt(a);
		const std::string *p = s ? ScriptPath(s) : NULL;
		if (!p) { SkipParams(t, 1); SetCondition(t, false); return OR_CONTINUE; }
		WriteText(t, full ? *p : p->substr(p->find_last_of('/') + 1));
		SetCondition(t, true);
		return OR_CONTINUE;
	}
	OpcodeResult GET_FILE_WRITE_TIME(Thread t)	// 2305
	{
		std::string p = ReadPath(t);
		struct stat st;
		bool ok = !stat(p.c_str(), &st);
		struct tm tm = {};
		if (ok) localtime_r(&st.st_mtime, &tm);
		int32_t v[7] = { tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, 0 };
		for (int i = 0; i < 7; i++) SetInt(t, ok ? v[i] : 0);
		SetCondition(t, ok);
		return OR_CONTINUE;
	}

	// ---- ini files: written in place, as WritePrivateProfileString does ----

	std::string IniPath(Thread t) { return ReadPath(t); }
	void IniArgs(Thread t, std::string &path, std::string &section, std::string &key)
	{
		path = IniPath(t);
		section = Text(t);
		key = Text(t);
	}
	OpcodeResult IniWrite(Thread t, const std::string &value)
	{
		std::string path, section, key;
		IniArgs(t, path, section, key);
		auto f = ini::load_or_new(path);
		f->set(section, key, value);
		SetCondition(t, f->save());
		return OR_CONTINUE;
	}
	bool IniRead(Thread t, std::string &value)	// 0AF0, 0AF2, 0AF4 (classic.cpp)
	{
		std::string path, section, key;
		IniArgs(t, path, section, key);
		auto f = ini::load(path);
		return f && f->get(section, key, value);
	}
	OpcodeResult WRITE_INT_TO_INI_FILE(Thread t) { return IniWrite(t, std::to_string(GetInt(t))); }	// 0AF1
	OpcodeResult WRITE_FLOAT_TO_INI_FILE(Thread t)	// 0AF3
	{
		char b[32];
		snprintf(b, sizeof(b), "%g", double(GetFloat(t)));
		return IniWrite(t, b);
	}
	OpcodeResult WRITE_STRING_TO_INI_FILE(Thread t) { return IniWrite(t, Text(t)); }	// 0AF5
	OpcodeResult DELETE_SECTION_FROM_INI_FILE(Thread t)	// 2800
	{
		std::string path = IniPath(t), section = Text(t);
		auto f = ini::load(path);
		SetCondition(t, f && f->remove_section(section) && f->save());
		return OR_CONTINUE;
	}
	OpcodeResult DELETE_KEY_FROM_INI_FILE(Thread t)	// 2801
	{
		std::string path, section, key;
		IniArgs(t, path, section, key);
		auto f = ini::load(path);
		SetCondition(t, f && f->remove_key(section, key) && f->save());
		return OR_CONTINUE;
	}

	// ---- game entities ----

	const int kVehScanner = 0x190, kPedScanner = 0x228;	// CPedIntelligence's scanners' 16 entities (its constructor)
	const int kCurrentGear = 0x628, kNumGears = 0x76;		// CVehicle (CAutomobile::ProcessAI), tHandlingData (PC's)
	const int kPlayerTarget = 0x988;						// CPlayerPed::m_pPlayerTargettedPed (its constructor)
	inline uint64_t VFlags(void *v) { return At<uint64_t>(v, off::VehicleFlags); }
	inline bool VFlag(void *v, int bit) { return (VFlags(v) >> bit) & 1; }
	enum { VF_ENGINE_ON = 4, VF_FADE_OUT = 18, VF_DROWNING = 30, VF_SIREN = 47 };

	OpcodeResult STORE_CLOSEST_ENTITIES(Thread t)	// 0AB5
	{
		void *ped = plus::Ped(t);
		void *intel = ped ? At<void *>(ped, off::PedIntelligence) : NULL;
		int32_t car = -1, other = -1;
		for (int i = 0; intel && i < 16 && car == -1; i++)
			if (void *v = At<void *>(intel, kVehScanner + i * 8))
				if (At<int32_t>(v, off::VehCreatedBy) != 2 && !VFlag(v, VF_FADE_OUT)) car = g.GetVehicleRef(v);
		for (int i = 0; intel && i < 16 && other == -1; i++)
			if (void *p = At<void *>(intel, kPedScanner + i * 8))
				if (At<int32_t>(p, off::PedCreatedBy) == 1) other = g.GetPedRef(p);
		SetInt(t, car);
		SetInt(t, other);
		return OR_CONTINUE;
	}
	OpcodeResult GET_TARGET_BLIP_COORDS(Thread t)	// 0AB6: the map's marker
	{
		int32_t blip = G.mobileMenu ? At<int32_t>(G.mobileMenu, 0x68) : 0;
		if (!blip) { SkipParams(t, 3); SetCondition(t, false); return OR_CONTINUE; }
		float x = At<float>(G.mobileMenu, 0x84), y = At<float>(G.mobileMenu, 0x88);
		SetFloat(t, x);
		SetFloat(t, y);
		SetFloat(t, G.FindGroundZForCoord ? G.FindGroundZForCoord(x, y) : 0.0f);
		SetCondition(t, true);
		return OR_CONTINUE;
	}
	OpcodeResult GET_CAR_NUMBER_OF_GEARS(Thread t)	// 0AB7
	{
		void *v = plus::Vehicle(t);
		void *h = v ? At<void *>(v, off::Handling) : NULL;
		SetInt(t, h ? At<uint8_t>(h, kNumGears) : 0);
		return OR_CONTINUE;
	}
	OpcodeResult GET_CAR_CURRENT_GEAR(Thread t) { void *v = plus::Vehicle(t); SetInt(t, v ? At<uint8_t>(v, kCurrentGear) : 0); return OR_CONTINUE; }	// 0AB8
	OpcodeResult IS_CAR_SIREN_ON(Thread t) { void *v = plus::Vehicle(t); SetCondition(t, v && VFlag(v, VF_SIREN)); return OR_CONTINUE; }			// 0ABD
	OpcodeResult IS_CAR_ENGINE_ON(Thread t) { void *v = plus::Vehicle(t); SetCondition(t, v && VFlag(v, VF_ENGINE_ON)); return OR_CONTINUE; }		// 0ABE
	OpcodeResult CLEO_SET_CAR_ENGINE_ON(Thread t)	// 0ABF
	{
		void *v = plus::Vehicle(t);
		bool on = GetInt(t) != 0;
		if (v) At<uint64_t>(v, off::VehicleFlags) = on ? VFlags(v) | 1ull << VF_ENGINE_ON : VFlags(v) & ~(1ull << VF_ENGINE_ON);
		return OR_CONTINUE;
	}
	void *(*FindPlayerPed)(int);
	OpcodeResult GET_CHAR_PLAYER_IS_TARGETING(Thread t)	// 0AD2
	{
		void *ped = FindPlayerPed ? FindPlayerPed(GetInt(t)) : (GetInt(t), nullptr);
		void *target = ped ? At<void *>(ped, kPlayerTarget) : NULL;
		if (!target && ped) target = At<void *>(ped, 0x8e0);	// CPed::m_pTargetedObject (SetWeaponLockOnTarget)
		bool ok = target && plus::TypeOf(target) == plus::ENTITY_PED;
		SetInt(t, ok ? g.GetPedRef(target) : -1);
		SetCondition(t, ok);
		return OR_CONTINUE;
	}
	OpcodeResult SPAWN_VEHICLE_BY_CHEATING(Thread t)	// 0ADD
	{
		int32_t model = GetInt(t);
		void *mi = model >= 0 && model < 20000 && g.modelInfo ? g.modelInfo[model] : NULL;
		// GetModelType is the vtable's slot off::GetModelTypeSlot; 6 is a vehicle
		if (mi && (*cast<int (**)(void *)>(*cast<uint8_t **>(mi) + off::GetModelTypeSlot))(mi) == 6 && G.VehicleCheat)
			G.VehicleCheat(model);
		return OR_CONTINUE;
	}
	// 0AE1-0AE3: the next entity in the sphere from where the last search stopped
	template <int Kind> OpcodeResult RandomInSphere(Thread t)
	{
		plus::V3 c = { GetFloat(t), GetFloat(t), GetFloat(t) };
		float r = GetFloat(t);
		bool next = GetInt(t) != 0;
		int32_t filter = Kind == 2 ? 0 : GetInt(t);
		uint8_t *pool = Kind == 0 ? *g.pedPool : Kind == 1 ? *g.vehiclePool : *g.objectPool;
		auto ref = Kind == 0 ? g.GetPedRef : Kind == 1 ? g.GetVehicleRef : g.GetObjectRef;
		auto get = Kind == 0 ? g.GetPed : Kind == 1 ? g.GetVehicle : g.GetObject;
		int &index = St(t).search[Kind];
		if (!next) index = 0;
		int32_t found = -1;
		for (int h; (h = plus::NextInPool(pool, ref, get, index)) != -1; )
		{
			void *e = get(h);
			if (Kind == 0)
			{
				if (filter != -1 && At<int32_t>(e, off::PedType) < 2) continue;	// the player
				int state = At<int32_t>(e, off::PedState);
				if (filter == 1 && (state == 54 || state == 55)) continue;	// dying, dead
			}
			if (Kind == 1)
			{
				if (VFlag(e, VF_FADE_OUT)) continue;
				if (filter && ((At<uint8_t>(e, off::TypeStatus) >> 3) == 5 || VFlag(e, VF_DROWNING))) continue;	// wrecked
			}
			if (r < 1000.0f && plus::DistSq(plus::Pos(e), c) > r * r) continue;
			found = h;
			break;
		}
		if (found == -1) index = 0;
		SetInt(t, found);
		SetCondition(t, found != -1);
		return OR_CONTINUE;
	}

	// 0A96-0A98 hand out entity pointers marked with their type, so PC offsets added to them can be translated
	OpcodeResult GET_PED_POINTER(Thread t) { SetInt(t, int32_t(ToHandle(plus::Ped(t), 0x1000, TYPE_PED))); return OR_CONTINUE; }
	OpcodeResult GET_VEHICLE_POINTER(Thread t) { SetInt(t, int32_t(ToHandle(plus::Vehicle(t), 0x1000, TYPE_VEHICLE))); return OR_CONTINUE; }
	OpcodeResult GET_OBJECT_POINTER(Thread t) { SetInt(t, int32_t(ToHandle(plus::Object(t), 0x1000, TYPE_OBJECT))); return OR_CONTINUE; }

	// ---- keys: a phone has none, so the table holds what 2083/2084 press, and the touch controls press the PC keys
	// they stand for (PadKey) ----

	uint8_t keyDown[256];
	// The PC's default keys for the touch controls, read as the game reads them (the jetpack's CTaskSimpleJetPack::
	// ProcessControlInput): W A S D for the movement stick, Left Shift for accelerate (the jetpack's up)
	struct Pad
	{
		void *(*get)(int);
		int16_t (*upDown)(void *), (*leftRight)(void *), (*accelerate)(void *);
		bool found = plus::Sym(get, "_ZN4CPad6GetPadEi") && plus::Sym(upDown, "_ZN4CPad16GetPedWalkUpDownEv") &&
			plus::Sym(leftRight, "_ZN4CPad19GetPedWalkLeftRightEv") && plus::Sym(accelerate, "_ZN4CPad13GetAccelerateEv");
	};
	bool PadKey(int32_t k)
	{
		const int16_t kDead = 32;	// of 128: a thumb resting on the stick isn't a key
		static Pad pad;
		void *p = pad.found ? pad.get(0) : NULL;
		if (!p) return false;
		switch (k)
		{
		case 'W': return pad.upDown(p) < -kDead;
		case 'S': return pad.upDown(p) > kDead;
		case 'A': return pad.leftRight(p) < -kDead;
		case 'D': return pad.leftRight(p) > kDead;
		case 0xA0: return pad.accelerate(p) > 0;	// Left Shift only: PC menus take Shift (either one) as Accept
		default: return false;
		}
	}
	bool KeyDown(int32_t k) { return k > 0 && k < 256 && (keyDown[k] || PadKey(k)); }
	bool JustPressed(Thread t, int32_t k)
	{
		if (k <= 0 || k >= 256) return false;
		auto &seen = St(t).keys;	// as the keys were when this script last looked
		bool down = KeyDown(k), r = down && !seen[k];
		seen[k] = down;
		return r;
	}
	OpcodeResult IS_KEY_PRESSED(Thread t) { SetCondition(t, KeyDown(GetInt(t))); return OR_CONTINUE; }			// 0AB0
	OpcodeResult IS_KEY_JUST_PRESSED(Thread t) { SetCondition(t, JustPressed(t, GetInt(t))); return OR_CONTINUE; }	// 2080
	template <bool Just> OpcodeResult KeyInRange(Thread t)	// 2081, 2082
	{
		int32_t lo = std::max(GetInt(t), 1), hi = std::min(GetInt(t), 255), found = -1;
		for (int32_t k = lo; k <= hi && found == -1; k++) if (Just ? JustPressed(t, k) : KeyDown(k)) found = k;
		SetInt(t, found);
		SetCondition(t, found != -1);
		return OR_CONTINUE;
	}
	OpcodeResult EMULATE_KEY_PRESS(Thread t) { int32_t k = GetInt(t); if (k > 0 && k < 256) keyDown[k] = 1; return OR_CONTINUE; }	// 2083
	OpcodeResult EMULATE_KEY_RELEASE(Thread t) { int32_t k = GetInt(t); if (k > 0 && k < 256) keyDown[k] = 0; return OR_CONTINUE; }	// 2084
	OpcodeResult GET_CONTROLLER_KEY(Thread t) { GetInt(t); GetInt(t); SetInt(t, -1); SetCondition(t, false); return OR_CONTINUE; }	// 2085: no keyboard bindings
	OpcodeResult GET_KEY_NAME(Thread t)	// 2086: Windows' virtual key names for the common keys
	{
		int32_t k = GetInt(t);
		char b[16];
		if ((k >= '0' && k <= '9') || (k >= 'A' && k <= 'Z')) snprintf(b, sizeof(b), "%c", char(k));
		else if (k >= 0x70 && k <= 0x87) snprintf(b, sizeof(b), "F%d", k - 0x6F);
		else
		{
			const char *n = k == 0x20 ? "Space" : k == 0x0D ? "Enter" : k == 0x1B ? "Esc" : k == 0x09 ? "Tab" : k == 0x10 ? "Shift" :
							k == 0x11 ? "Ctrl" : k == 0x12 ? "Alt" : k == 0x25 ? "Left" : k == 0x26 ? "Up" : k == 0x27 ? "Right" :
							k == 0x28 ? "Down" : k == 0x08 ? "Backspace" : NULL;
			if (!n) { SkipParams(t, 1); SetCondition(t, false); return OR_CONTINUE; }
			snprintf(b, sizeof(b), "%s", n);
		}
		WriteText(t, b);
		SetCondition(t, true);
		return OR_CONTINUE;
	}

	void RegisterCleo5(void *game)
	{
		auto sym = [game](auto &out, const char *name) {
			out = cast<std::remove_reference_t<decltype(out)>>(xdl_sym(game, name, NULL));
			if (!out) utils::log("CLEO 5: symbol not found: %s", name);
		};
		sym(G.AddMessage, "_ZN9CMessages10AddMessageEPKcPsjtb");
		sym(G.AddMessageJumpQ, "_ZN9CMessages15AddMessageJumpQEPKcPsjtb");
		sym(G.AddBigMessage, "_ZN9CMessages13AddBigMessageEPsjt");
		sym(G.SetHelpMessage, "_ZN4CHud14SetHelpMessageEPKcPsbbbj");
		sym(G.ReadParametersForNewlyStartedScript, "_ZN14CRunningScript35ReadParametersForNewlyStartedScriptEPS_");
		sym(G.WipeMissionLocals, "_ZN11CTheScripts39WipeLocalVariableMemoryForMissionScriptEv");
		sym(G.missionLocals, "_ZN11CTheScripts31LocalVariablesForCurrentMissionE");
		sym(G.introTextLines, "_ZN11CTheScripts14IntroTextLinesE");
		sym(G.introTextCount, "_ZN11CTheScripts31NumberOfIntroTextLinesThisFrameE");
		sym(G.VehicleCheat, "_ZN6CCheat12VehicleCheatEi");
		sym(G.FindGroundZForCoord, "_ZN6CWorld19FindGroundZForCoordEff");
		sym(G.mobileMenu, "gMobileMenu");
		sym(G.activeScripts, "_ZN11CTheScripts14pActiveScriptsE");
		sym(G.idleScripts, "_ZN11CTheScripts12pIdleScriptsE");
		sym(G.RemoveScriptFromList, "_ZN14CRunningScript20RemoveScriptFromListEPPS_");
		sym(G.AddScriptToList, "_ZN14CRunningScript15AddScriptToListEPPS_");
		sym(G.ShutdownThisScript, "_ZN14CRunningScript18ShutdownThisScriptEv");
		sym(FindPlayerPed, "_Z13FindPlayerPedi");
		if (!G.ReadParametersForNewlyStartedScript || !G.activeScripts || !G.RemoveScriptFromList)
		{
			utils::log("CLEO 5 opcodes: off");
			return;
		}
		const struct { uint16_t op; Handler h; } ops[] = {
			// scripts and functions
			{ 0x0051, RETURN }, { 0x0459, TERMINATE_ALL_SCRIPTS_WITH_THIS_NAME }, { 0x0A92, STREAM_CUSTOM_SCRIPT },
			{ 0x0A94, LOAD_AND_LAUNCH_CUSTOM_MISSION }, { 0x0A95, SAVE_THIS_CUSTOM_SCRIPT }, { 0x0A9F, GET_THIS_SCRIPT_STRUCT },
			{ 0x0AA0, GOSUB_IF_FALSE }, { 0x0AA1, RETURN_IF_FALSE }, { 0x0AA9, IS_GAME_VERSION_ORIGINAL },
			{ 0x0AB1, CLEO_CALL }, { 0x0AB2, CLEO_RETURN }, { 0x0AB3, SET_CLEO_SHARED_VAR }, { 0x0AB4, GET_CLEO_SHARED_VAR },
			{ 0x0ABA, TERMINATE_ALL_CUSTOM_SCRIPTS_WITH_THIS_NAME }, { 0x2000, GET_CLEO_ARG_COUNT },
			{ 0x2002, CLEO_RETURN_WITH }, { 0x2003, CLEO_RETURN_FAIL }, { 0x2404, GET_SCRIPT_STRUCT_JUST_CREATED },
			{ 0x2405, IS_SCRIPT_RUNNING }, { 0x2408, TERMINATE_SCRIPT },
			// maths and bits
			{ 0x0A8E, INT_ADD }, { 0x0A8F, INT_SUB }, { 0x0A90, INT_MUL }, { 0x0A91, INT_DIV }, { 0x0AEE, POW }, { 0x0AEF, LOG },
			{ 0x0B10, BIT_AND }, { 0x0B11, BIT_OR }, { 0x0B12, BIT_XOR }, { 0x0B13, BIT_NOT }, { 0x0B14, MOD },
			{ 0x0B15, BIT_SHR }, { 0x0B16, BIT_SHL }, { 0x0B17, BIT_AND_COMPOUND }, { 0x0B18, BIT_OR_COMPOUND },
			{ 0x0B19, BIT_XOR_COMPOUND }, { 0x0B1A, BIT_NOT_COMPOUND }, { 0x0B1B, MOD_COMPOUND }, { 0x0B1C, BIT_SHR_COMPOUND },
			{ 0x0B1D, BIT_SHL_COMPOUND }, { 0x0B1E, SIGN_EXTEND }, { 0x2700, IS_BIT_SET }, { 0x2701, SET_BIT },
			{ 0x2702, CLEAR_BIT }, { 0x2703, TOGGLE_BIT }, { 0x2704, IS_TRUTHY }, { 0x2705, PICK_RANDOM_INT },
			{ 0x2706, PICK_RANDOM_INT }, { 0x2707, PICK_RANDOM_TEXT }, { 0x2708, RANDOM_CHANCE },
			// memory
			{ 0x0A96, GET_PED_POINTER }, { 0x0A97, GET_VEHICLE_POINTER }, { 0x0A98, GET_OBJECT_POINTER },
			{ 0x0AA3, FREE_DYNAMIC_LIBRARY }, { 0x0AC7, GET_VAR_POINTER }, { 0x0AE9, POP_FLOAT },
			{ 0x2400, COPY_MEMORY }, { 0x2401, READ_MEMORY_WITH_OFFSET }, { 0x2402, WRITE_MEMORY_WITH_OFFSET },
			{ 0x2403, FORGET_MEMORY }, { 0x2407, IS_MEMORY_EQUAL },
			// text
			{ 0x0ACA, PRINT_HELP_STRING }, { 0x0ACB, PRINT_BIG_STRING }, { 0x0ACC, PRINT_STRING }, { 0x0ACD, PRINT_STRING_NOW },
			{ 0x0ACE, PRINT_HELP_FORMATTED }, { 0x0ACF, PRINT_BIG_FORMATTED }, { 0x0AD0, PRINT_FORMATTED },
			{ 0x0AD1, PRINT_FORMATTED_NOW }, { 0x0AD4, SCAN_STRING }, { 0x0ADB, GET_NAME_OF_VEHICLE_MODEL },
			{ 0x0AED, STRING_FLOAT_FORMAT }, { 0x2600, IS_TEXT_EMPTY }, { 0x2601, IS_TEXT_EQUAL }, { 0x2602, IS_TEXT_IN_TEXT },
			{ 0x2603, IS_TEXT_PREFIX }, { 0x2604, IS_TEXT_SUFFIX }, { 0x2605, DISPLAY_TEXT_FORMATTED }, { 0x2606, LOAD_FXT },
			{ 0x2607, UNLOAD_FXT }, { 0x2608, GET_TEXT_LENGTH }, { 0x2609, ADD_TEXT_LABEL_FORMATTED },
			// debugging
			{ 0x00C3, DEBUG_ON }, { 0x00C4, DEBUG_OFF }, { 0x0662, WRITE_DEBUG }, { 0x0663, WRITE_DEBUG_WITH_INT },
			{ 0x0664, WRITE_DEBUG_WITH_FLOAT }, { 0x2100, BREAKPOINT }, { 0x2101, TRACE }, { 0x2102, LOG_TO_FILE },
			// files and folders
			{ 0x0A99, SET_CURRENT_DIRECTORY }, { 0x0A9A, OPEN_FILE }, { 0x0A9B, CLOSE_FILE }, { 0x0A9C, GET_FILE_SIZE },
			{ 0x0A9D, READ_FROM_FILE }, { 0x0A9E, WRITE_TO_FILE }, { 0x0AAB, DOES_FILE_EXIST }, { 0x0AD5, FILE_SEEK },
			{ 0x0AD6, IS_END_OF_FILE_REACHED }, { 0x0AD7, READ_STRING_FROM_FILE }, { 0x0AD8, WRITE_STRING_TO_FILE },
			{ 0x0AD9, WRITE_FORMATTED_STRING_TO_FILE }, { 0x0ADA, SCAN_FILE }, { 0x0AE4, DOES_DIRECTORY_EXIST },
			{ 0x0AE5, CREATE_DIRECTORY }, { 0x0AE6, FIND_FIRST_FILE }, { 0x0AE7, FIND_NEXT_FILE }, { 0x0AE8, FIND_CLOSE },
			{ 0x0B00, DELETE_FILE }, { 0x0B01, DELETE_DIRECTORY }, { 0x0B02, Move<false> }, { 0x0B03, Move<true> },
			{ 0x0B04, COPY_FILE }, { 0x0B05, COPY_DIRECTORY }, { 0x2300, GET_FILE_POSITION }, { 0x2301, READ_BLOCK_FROM_FILE },
			{ 0x2302, WRITE_BLOCK_TO_FILE }, { 0x2303, RESOLVE_FILEPATH }, { 0x2304, GET_SCRIPT_FILENAME },
			{ 0x2305, GET_FILE_WRITE_TIME },
			// ini files
			{ 0x0AF1, WRITE_INT_TO_INI_FILE }, { 0x0AF3, WRITE_FLOAT_TO_INI_FILE }, { 0x0AF5, WRITE_STRING_TO_INI_FILE },
			{ 0x2800, DELETE_SECTION_FROM_INI_FILE }, { 0x2801, DELETE_KEY_FROM_INI_FILE },
			// game entities
			{ 0x0AB5, STORE_CLOSEST_ENTITIES }, { 0x0AB6, GET_TARGET_BLIP_COORDS }, { 0x0AB7, GET_CAR_NUMBER_OF_GEARS },
			{ 0x0AB8, GET_CAR_CURRENT_GEAR }, { 0x0ABD, IS_CAR_SIREN_ON }, { 0x0ABE, IS_CAR_ENGINE_ON },
			{ 0x0ABF, CLEO_SET_CAR_ENGINE_ON }, { 0x0AD2, GET_CHAR_PLAYER_IS_TARGETING }, { 0x0ADD, SPAWN_VEHICLE_BY_CHEATING },
			// keys
			{ 0x0AB0, IS_KEY_PRESSED }, { 0x2080, IS_KEY_JUST_PRESSED }, { 0x2081, KeyInRange<false> },
			{ 0x2082, KeyInRange<true> }, { 0x2083, EMULATE_KEY_PRESS }, { 0x2084, EMULATE_KEY_RELEASE },
			{ 0x2085, GET_CONTROLLER_KEY }, { 0x2086, GET_KEY_NAME },
			{ 0x0AE1, RandomInSphere<0> }, { 0x0AE2, RandomInSphere<1> }, { 0x0AE3, RandomInSphere<2> } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		utils::log("CLEO 5 opcodes: on");
	}
}

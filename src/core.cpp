// CLEO for GTA San Andreas 2.11 (arm64), loaded by Mod Loader as a native plugin.
// Scripts (.csa start with the game, .csi start from the menu, .cs are PC scripts that start with the game) and .fxt text go in this plugin's Mod Loader folder.
#include "core.h"
#include "core_menu.h"
#include "utils.h"
#include "strutils.h"
#include "text.h"
#include "pc.h"
#include "touch.h"
#include "ui.h"
#include "cleo_api.h"
#include "shadowhook.h"
#include "xdl.h"
#include <algorithm>
#include <map>
#include <link.h>
#include <elf.h>

namespace core
{
	const char *kGame = "libGame.so";
	// GNU build ID of the 2.11 arm64 libGame.so: every offset below was read from this build
	const uint8_t kBuildId[20] = { 0x84, 0xa3, 0xaf, 0x6e, 0x60, 0x20, 0x3e, 0xfe, 0x45, 0xdc,
								   0x9f, 0x06, 0xb7, 0x7c, 0xe5, 0xca, 0x9e, 0x9d, 0xac, 0xc9 };
	const char *kVersionName = "2.11.311";
	const uint32_t kVersionCode = 4234641;
	const uint32_t VER_GTASA_2_00_OR_HIGHER = 17; // what 0DD6 reported for 2.00 and later

	// CRunningScript, 2.11 arm64
	const uint32_t SCRIPT_NEXT = 0x00, SCRIPT_PREV = 0x08, SCRIPT_NAME = 0x10, SCRIPT_BASE_IP = 0x18, SCRIPT_IP = 0x20,
				   SCRIPT_WAKE_TIME = 0x11C, SCRIPT_NOT_FLAG = 0x122;

	void *game;
	uintptr_t image_base;
	ptr exec_start; size_t exec_size;	// libGame.so code, for 0DDA
	uint32_t image_size;				// libGame.so's mapped span, .bss included
	std::string storage_dir;			// this plugin's Mod Loader folder, with a trailing slash

	struct t_script
	{
		std::string name;
		std::string path;	// the file it came from
		int32_t invokable_id;
		ptr handle;		// CRunningScript, from CTheScripts::StartNewScript
		ptr code;		// in script_code_buf
		uint32_t code_size;
		bool wait_passed;
		bool clone;		// CLEO+'s STREAM_CUSTOM_SCRIPT_FROM_LABEL's: ends for good, unlike a file's
		uint32_t context[32];
		bool pc = false;				// a PC script (.cs), fixed for 2.11 as it runs (pc.cpp)
		std::vector<bool> fixed;		// by code offset: the commands pc::fix_command has seen

		t_script() : handle(NULL), code(NULL), code_size(0), wait_passed(false), clone(false) { memset(context, 0, sizeof(context)); }
	};

	std::vector<t_script *> scripts;
	t_script *running_script;	// the custom script whose command runs now
	bool running_pc() { return running_script && running_script->pc; }
	// code of streamed scripts (0A92, 0A94) that ended, by file, for the next start of the same file
	std::map<std::string, std::vector<std::pair<ptr, uint32_t>>> free_code;

	// Scripts run from here; a script's base IP inside it marks it as ours
	const uint32_t kScriptBufSize = 4 * 1024 * 1024;
	uint8_t script_code_buf[kScriptBufSize];
	uint32_t script_code_buf_offset = 0;

	// Script variables are 32-bit, so 0DD0 gives a label as this tag plus its offset in script_code_buf
	const uint32_t kLabelTag = 0xC0000000;

	struct t_mutex_var { uint32_t id, value; };
	std::vector<t_mutex_var> mutex_vars;

	template <typename T> inline T &field(ptr structure, uint32_t offset) { return *cast<T *>(structure + offset); }

	t_script *get_script_using_handle(ptr handle)
	{
		for (t_script *s : scripts)
			if (s->handle == handle)
				return s;
		return NULL;
	}

	uint32_t *CTimer__m_snTimeInMilliseconds;
	int32_t *ScriptParams;
	ptr *CTheScripts__pActiveScripts;
	ptr (*CTheScripts__StartNewScript)(ptr ip);
	int32_t *(*CRunningScript__GetPointerToScriptVariable)(ptr thiz, uint8_t type);
	void (*CRunningScript__CollectParameters)(ptr thiz, int16_t count);
	void (*CRunningScript__UpdateCompareFlag)(ptr thiz, bool flag);
	int32_t (*OS_ScreenGetWidth)();
	int32_t (*OS_ScreenGetHeight)();

	int32_t *var(ptr handle) { return CRunningScript__GetPointerToScriptVariable(handle, 0); }
	int32_t *params(ptr handle, int16_t count) { CRunningScript__CollectParameters(handle, count); return ScriptParams; }

	// A 32-bit script value as an address: libGame.so offset when correct_ib, a 0DD0 label, or a low absolute address
	// PC scripts reach memory they allocate through a local array, indexed by (block - &0@) / 4: a distance between two
	// pointers. These values keep that distance: libGame (its script locals) and blocks mapped above it, as an offset
	// from libGame plus kNearBase, a range no PC address, CLEO handle or label uses
	const uint32_t kNearBase = 0x10000000, kNearSpan = 0x70000000;
	uint32_t near_value(const void *p)
	{
		uintptr_t d = uintptr_t(p) - image_base;
		return p && d < kNearSpan ? kNearBase + uint32_t(d) : 0;
	}
	uint8_t *pool;
	size_t pool_size;
	// Only what near_value can have made: libGame (script locals) or the pool. Any other value in the range is a
	// PC address or a number the script computed, and writing there crashed the game
	ptr near_ptr(uint32_t v)
	{
		if (v - kNearBase >= kNearSpan) return NULL;
		ptr p = cast<ptr>(image_base + (v - kNearBase));
		return v - kNearBase < image_size || (pool && size_t(p - pool) < pool_size) ? p : NULL;
	}
	void *near_alloc(size_t size)	// zeroed pages in the first hole above libGame that fits; the space there is packed
	{
		std::vector<std::pair<uintptr_t, uintptr_t>> maps;
		if (FILE *f = fopen("/proc/self/maps", "r"))
		{
			char line[512];
			unsigned long a, b;
			while (fgets(line, sizeof(line), f)) if (sscanf(line, "%lx-%lx", &a, &b) == 2) maps.push_back({ a, b });
			fclose(f);
		}
		std::sort(maps.begin(), maps.end());
		uintptr_t from = (image_base + image_size + 0xFFF) & ~uintptr_t(0xFFF), limit = image_base + kNearSpan;
		int tries = 0, err = 0;
		for (size_t i = 0; i < maps.size(); i++)
		{
			uintptr_t hole = std::max(from, maps[i].second), next = i + 1 < maps.size() ? maps[i + 1].first : limit;
			if (hole >= limit) break;
			if (next < hole + size || maps[i].second < from && next < from) continue;
			const int kFixedNoReplace = 0x100000;	// MAP_FIXED_NOREPLACE: never over a mapping
			void *p = mmap(cast<void *>(hole), size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | kFixedNoReplace, -1, 0);
			if (p == cast<void *>(hole)) return p;
			if (!tries++) err = p == MAP_FAILED ? errno : -1;
			if (p != MAP_FAILED) munmap(p, size);	// an old kernel took it as a hint and put it elsewhere
		}
		utils::log("CLEO: no room near libGame for a PC script's %zu bytes (%zu mappings, %d tries, first error %d)", size, maps.size(), tries, err);
		return NULL;
	}

	// Once the game has loaded, the space near libGame is full; so a pool is taken at start and blocks come from it
	std::map<size_t, size_t> pool_free, pool_used;	// offset -> size
	void near_pool_init()
	{
		for (size_t size = 1 << 20; size >= 64 << 10 && !pool; size /= 2)
			if ((pool = cast<uint8_t *>(near_alloc(size)))) pool_size = size;
		if (pool) pool_free[0] = pool_size;
		utils::log(pool ? "CLEO: %zu KB for PC scripts' memory" : "CLEO: no memory for PC scripts' 0AC8", pool_size >> 10);
	}
	void *near_block(size_t size)	// zeroed, first fit
	{
		size = (std::max<size_t>(size, 1) + 15) & ~size_t(15);
		for (auto it = pool_free.begin(); it != pool_free.end(); ++it)
		{
			if (it->second < size) continue;
			size_t at = it->first, left = it->second - size;
			pool_free.erase(it);
			if (left) pool_free[at + size] = left;
			pool_used[at] = size;
			memset(pool + at, 0, size);
			return pool + at;
		}
		return NULL;
	}
	bool near_free(void *p)	// false when it isn't a pool block
	{
		auto u = pool_used.find(size_t(cast<uint8_t *>(p) - pool));
		if (!pool || u == pool_used.end()) return false;
		size_t at = u->first, size = u->second;
		pool_used.erase(u);
		auto next = pool_free.find(at + size);
		if (next != pool_free.end()) { size += next->second; pool_free.erase(next); }
		auto prev = pool_free.lower_bound(at);
		if (prev != pool_free.begin() && (--prev)->first + prev->second == at) prev->second += size;
		else pool_free[at] = size;
		return true;
	}

	ptr to_ptr(uint32_t addr, bool correct_ib)
	{
		if (correct_ib) return cast<ptr>(image_base + addr);
		if ((addr & kLabelTag) == kLabelTag && (addr & ~kLabelTag) < kScriptBufSize) return script_code_buf + (addr & ~kLabelTag);
		// 0DD1 gives offsets (a 64-bit address doesn't fit a script variable) and nothing is mapped this low on arm64:
		// so scripts written for 32-bit CLEO, which add offsets to 0DD1's result and read with add_ib 0, still work
		if (addr && addr < image_size) return cast<ptr>(image_base + addr);
		if (ptr p = near_ptr(addr)) return p;
		return cast<ptr>(uintptr_t(addr));
	}

	void mem_write(ptr addr, const void *data, size_t size, bool protect)
	{
		if (protect)
		{
			uintptr_t page = uintptr_t(addr) & ~uintptr_t(PAGE_SIZE - 1);
			mprotect(cast<void *>(page), uintptr_t(addr) + size - page, PROT_READ | PROT_WRITE | PROT_EXEC);
		}
		memcpy(addr, data, size);
		__builtin___clear_cache(cast<char *>(addr), cast<char *>(addr + size));
	}

	t_script *preload_script(std::string fname, const uint8_t *code, uint32_t code_size, bool is_invokable, uint32_t invokable_id)
	{
		if (code_size > kScriptBufSize - script_code_buf_offset)
		{
			utils::log("no room for script '%s' (%u bytes)", fname.c_str(), code_size);
			return NULL;
		}
		t_script *script = new t_script();
		script->path = storage_dir + fname;
		script->code = &script_code_buf[script_code_buf_offset];
		script_code_buf_offset += (code_size + 3) & ~3u;
		memcpy(script->code, code, code_size);
		script->invokable_id = is_invokable ? invokable_id : -1;
		script->name = fname;
		script->code_size = code_size;
		scripts.push_back(script);
		if (is_invokable)
			text::set_gxt_invokable_script_name(invokable_id, fname);
		return script;
	}

	void preload_scripts()
	{
		std::vector<std::string> files;
		utils::list_files_in_dir(storage_dir, files);
		script_code_buf_offset = 0;
		for (t_script *s : scripts)
			delete s;
		scripts.clear();
		free_code.clear();
		text::init();
		ui::delete_menu();
		cleo::ResetPlus();
		cleo::ResetClassic();
		preload_script("menu", sa_menu_script, sizeof(sa_menu_script), false, 0);
		uint32_t invokable_count = 0;
		for (const std::string &fname : files)
		{
			std::string ext = strutils::get_ext(fname);
			bool is_invokable = ext == "csi", is_pc = ext == "cs";
			if (ext == "csa" || is_invokable || is_pc)
			{
				uint32_t code_size = 0;
				uint8_t *code = utils::load_binary_file(storage_dir + fname, code_size);
				if (!code || !code_size)
				{
					utils::log("can't read script '%s'", fname.c_str());
					free(code);
					continue;
				}
				if (t_script *s = preload_script(fname, code, code_size, is_invokable, invokable_count))
					s->pc = is_pc;
				if (is_invokable)
					invokable_count++;
				free(code);
				utils::log("script '%s' with size %u preloaded", fname.c_str(), code_size);
			} else
			if (ext == "fxt")
			{
				uint32_t size = 0;
				LPSTR text_raw = cast<LPSTR>(utils::load_binary_file(storage_dir + fname, size));
				if (text_raw && size)
				{
					std::string text(text_raw, size);
					text::load_gxt_entries_from_text(&text[0], size);
					utils::log("fxt '%s' loaded", fname.c_str());
				} else
					utils::log("can't read fxt '%s'", fname.c_str());
				free(text_raw);
			}
		}
		utils::log("total preloaded scripts %zu", scripts.size());
	}

	ptr start_script(t_script *script)
	{
		ptr handle = CTheScripts__StartNewScript(script->code);
		// Labels in CLEO scripts are negative offsets from the base IP, which the game's own jumps already handle
		field<ptr>(handle, SCRIPT_BASE_IP) = script->code;
		strncpy(cast<char *>(handle + SCRIPT_NAME), script->name.c_str(), 7);
		return handle;
	}

	// A copy of the script running parent, from its label (a negative offset from the base IP, as in a CLEO file)
	ptr start_script_at(ptr parent, int32_t label)
	{
		t_script *from = get_script_using_handle(parent);
		if (!from || label > 0 || uint32_t(-label) >= from->code_size)
			return NULL;
		t_script *script = new t_script(*from);
		script->invokable_id = -1;
		script->clone = true;
		script->wait_passed = true;
		script->pc = running_script && running_script->pc;	// started by a PC script: one too
		script->handle = start_script(script);
		if (!script->handle)
		{
			delete script;
			return NULL;
		}
		field<ptr>(script->handle, SCRIPT_IP) = script->code - label;
		scripts.push_back(script);
		return script->handle;
	}

	void (*CRunningScript__RemoveScriptFromList)(ptr thiz, ptr *list);
	void (*CRunningScript__AddScriptToList)(ptr thiz, ptr *list);
	void (*CRunningScript__ShutdownThisScript)(ptr thiz);
	ptr *CTheScripts__pIdleScripts;

	// 0A92, 0A94: a script file started by a script; it ends for good, and its code is kept for the next start
	ptr stream_script(const std::string &path)
	{
		uint32_t size = 0;
		uint8_t *code = utils::load_binary_file(path, size);
		if (!code || !size)
		{
			free(code);
			return NULL;
		}
		ptr place = NULL;
		auto &spare = free_code[path];
		for (size_t i = 0; i < spare.size(); i++)
			if (spare[i].second >= size) { place = spare[i].first; spare.erase(spare.begin() + i); break; }
		if (!place && size > kScriptBufSize - script_code_buf_offset)
		{
			utils::log("no room for script '%s' (%u bytes)", path.c_str(), size);
			free(code);
			return NULL;
		}
		if (!place)
		{
			place = &script_code_buf[script_code_buf_offset];
			script_code_buf_offset += (size + 3) & ~3u;
		}
		memcpy(place, code, size);
		free(code);
		t_script *script = new t_script();
		script->code = place;
		script->code_size = size;
		script->path = path;
		script->name = path.substr(path.find_last_of('/') + 1);
		script->invokable_id = -1;
		script->clone = true;
		script->wait_passed = true;
		script->pc = running_script && running_script->pc;	// started by a PC script: one too
		script->handle = start_script(script);
		if (!script->handle)
		{
			free_code[path].push_back({ place, size });
			delete script;
			return NULL;
		}
		scripts.push_back(script);
		utils::log("started script '%s'", path.c_str());
		return script->handle;
	}

	// Ends a script of ours as 004E does: a file's stays for the menu or a restart, a copy's goes
	void end_script(t_script *script)
	{
		ptr handle = script->handle;
		cleo::OnScriptEnd(handle);
		if (!script->clone)
		{
			field<uint32_t>(handle, SCRIPT_WAKE_TIME) = 0xFFFFFFFF;
			return;
		}
		utils::log("terminating script '%s'", script->name.c_str());
		bool shared = false;	// STREAM_CUSTOM_SCRIPT_FROM_LABEL's copies share their parent's code
		for (t_script *s : scripts) if (s != script && s->code == script->code) shared = true;
		if (!shared && !script->path.empty()) free_code[script->path].push_back({ script->code, script->code_size });
		scripts.erase(std::find(scripts.begin(), scripts.end(), script));
		delete script;
		CRunningScript__RemoveScriptFromList(handle, CTheScripts__pActiveScripts);
		CRunningScript__AddScriptToList(handle, CTheScripts__pIdleScripts);
		CRunningScript__ShutdownThisScript(handle);
	}

	void launch_scripts()
	{
		mutex_vars.clear();
		for (t_script *script : scripts)
		{
			// .csi scripts start from the menu and don't wait
			script->handle = script->invokable_id == -1 ? start_script(script) : NULL;
			script->wait_passed = script->invokable_id != -1;
			if (script->handle)
				utils::log("started script '%s'", script->name.c_str());
		}
	}

	// CTheScripts::Save must not see our scripts: take them out of the active list and put them back after
	void (*SA_CTheScripts__Save_)();
	void SA_CTheScripts__Save()
	{
		ptr first = NULL;
		for (ptr cur = *CTheScripts__pActiveScripts; cur; cur = field<ptr>(cur, SCRIPT_NEXT))
		{
			if (!get_script_using_handle(cur))
			{
				if (!first)
					*CTheScripts__pActiveScripts = first = cur;
				continue;
			}
			ptr prev = field<ptr>(cur, SCRIPT_PREV), next = field<ptr>(cur, SCRIPT_NEXT);
			if (prev) field<ptr>(prev, SCRIPT_NEXT) = next;
			if (next) field<ptr>(next, SCRIPT_PREV) = prev;
		}
		if (!first)
			*CTheScripts__pActiveScripts = NULL;
		SA_CTheScripts__Save_();
		ptr last = *CTheScripts__pActiveScripts;
		while (last && field<ptr>(last, SCRIPT_NEXT))
			last = field<ptr>(last, SCRIPT_NEXT);
		for (t_script *script : scripts)
		{
			if (!script->handle)
				continue;
			field<ptr>(script->handle, SCRIPT_PREV) = last;
			field<ptr>(script->handle, SCRIPT_NEXT) = NULL;
			if (last) field<ptr>(last, SCRIPT_NEXT) = script->handle;
			else *CTheScripts__pActiveScripts = script->handle;
			last = script->handle;
		}
	}

	bool bCTheScripts__Load = false;

	void (*SA_CTheScripts__Load_)();
	void SA_CTheScripts__Load()
	{
		bCTheScripts__Load = true;
		SA_CTheScripts__Load_();
		bCTheScripts__Load = false;
		preload_scripts();
		launch_scripts();
	}

	void (*CTheScripts__Init_)();
	void CTheScripts__Init()
	{
		CTheScripts__Init_();
		if (!bCTheScripts__Load)
		{
			preload_scripts();
			launch_scripts();
		}
	}

	ptr CTextHandle = NULL;
	uint16_t *(*CText__Get_)(ptr thiz, LPCSTR name);
	uint16_t *CText__Get(ptr thiz, LPCSTR name)
	{
		CTextHandle = thiz;
		uint16_t *e = text::get_gxt_entry(name);
		return e ? e : CText__Get_(thiz, name);
	}

	uint16_t *GetGxtEntry(LPCSTR name, bool useCustom)
	{
		if (!CTextHandle || !name || !name[0])
			return NULL;
		uint16_t *e = useCustom ? text::get_gxt_entry(name) : NULL;
		return e ? e : CText__Get_(CTextHandle, name);
	}

	void (*AND_TouchEvent_)(int32_t, int32_t, int32_t, int32_t);
	void AND_TouchEvent(int32_t type, int32_t num, int32_t x, int32_t y)
	{
		// 2.11 sends a finger's moves as more downs: only the first is the touch, the rest are holds
		static bool down[10];
		e_touch t = e_touch(type);
		if (num >= 0 && num < 10)
		{
			if (t == TOUCH_DOWN && down[num]) t = TOUCH_HOLD;
			down[num] = t == TOUCH_DOWN || t == TOUCH_HOLD;
		}
		// a finger the UI takes stays the UI's until it lifts; one the game saw first stays the game's
		static bool ui_finger[10];
		bool ours = num >= 0 && num < 10 && ui_finger[num];
		int32_t w = OS_ScreenGetWidth(), h = OS_ScreenGetHeight();
		bool taken = w > 0 && h > 0 && touch::touch_event(t, num, x, y, w, h);
		if (num >= 0 && num < 10)
		{
			if (t == TOUCH_DOWN) ui_finger[num] = ours = taken;
			if (t == TOUCH_UP) ui_finger[num] = false;
		}
		if (!ours)
			AND_TouchEvent_(type, num, x, y);
	}

	bool read_str_8byte(ptr handle, std::string &str)
	{
		ptr &ip = field<ptr>(handle, SCRIPT_IP);
		str.assign(cast<const char *>(ip), strnlen(cast<const char *>(ip), 8));
		ip += 8;
		return true;
	}

	bool custom_opcode(t_script &script, uint16_t op);
	ptr *CModelInfo__ms_modelInfoPtrs;

	bool invokable_running(int32_t id)
	{
		for (t_script *s : scripts)
			if (s->invokable_id == id)
				return s->handle && field<uint32_t>(s->handle, SCRIPT_WAKE_TIME) != 0xFFFFFFFF;
		return false;
	}

	// Every script command goes through here (Process's inlined copy of this is redirected to it in init_code)
	bool (*CRunningScript__ProcessOneCommand_)(ptr thiz);
	bool CRunningScript__ProcessOneCommand(ptr handle)
	{
		ptr base = field<ptr>(handle, SCRIPT_BASE_IP);
		if (base < script_code_buf || base >= script_code_buf + kScriptBufSize)
			return CRunningScript__ProcessOneCommand_(handle);
		t_script *script = get_script_using_handle(handle);
		if (!script)
			return CRunningScript__ProcessOneCommand_(handle);
		// after the start custom scripts are idle for a few seconds
		if (!script->wait_passed)
		{
			field<uint32_t>(handle, SCRIPT_WAKE_TIME) = *CTimer__m_snTimeInMilliseconds + 3000;
			script->wait_passed = true;
			return true;
		}
		running_script = script;
		if (script->pc)
		{
			ptr ip = field<ptr>(handle, SCRIPT_IP);
			size_t at = size_t(ip - script->code);
			if (at < script->code_size)
			{
				if (script->fixed.empty()) script->fixed.resize(script->code_size);
				if (!script->fixed[at])
				{
					script->fixed[at] = true;
					pc::fix_command(ip, script->code + script->code_size);
				}
			}
		}
		const uint16_t OP_KEY = 0xE1, OP_NOT_KEY = 0x80E1, OP_ENDTHREAD = 0x4E, OP_ENDCUSTOMTHREAD = 0x05DC, OP_TERMINATE_CUSTOM = 0x0A93;
		ptr &ip = field<ptr>(handle, SCRIPT_IP);
		uint16_t op = *cast<uint16_t *>(ip);
		// 00E1 with the touch point form reads the screen zones
		if ((op == OP_KEY || op == OP_NOT_KEY) && *cast<uint16_t *>(ip + 2) == 0x304 && ip[4] == 0x04)
		{
			field<uint8_t>(handle, SCRIPT_NOT_FLAG) = op == OP_NOT_KEY;
			CRunningScript__UpdateCompareFlag(handle, touch::point_touched(ip[5]));
			ip += 6;
			return false;
		}
		if (op == OP_ENDTHREAD || op == OP_ENDCUSTOMTHREAD || op == OP_TERMINATE_CUSTOM)
		{
			end_script(script);
			return true;
		}
		ip += 2;
		if (cleo::Handler h = cleo::FindOpcode(op))
		{
			field<uint8_t>(handle, SCRIPT_NOT_FLAG) = op >> 15;
			cleo::OpcodeResult res = h(handle);
			if (res != cleo::OR_NATIVE)
				return res == cleo::OR_INTERRUPT;
			ip -= 2;		// the handler read nothing: the game's own command runs
			return CRunningScript__ProcessOneCommand_(handle);
		}
		if (custom_opcode(*script, op))
			return false;
		ip -= 2;
		return CRunningScript__ProcessOneCommand_(handle);
	}

	// "AB ?? CD" in libGame.so's code; index picks the match
	ptr find_pattern(const char *pattern, uint32_t index)
	{
		std::vector<int> bytes;
		for (const char *p = pattern; *p; )
		{
			if (*p == ' ') { p++; continue; }
			if (p[0] == '?') { bytes.push_back(-1); p += p[1] == '?' ? 2 : 1; continue; }
			char *end;
			bytes.push_back(int(strtoul(std::string(p, 2).c_str(), &end, 16)));
			p += p[1] ? 2 : 1;
		}
		if (bytes.empty() || !exec_start)
			return NULL;
		for (size_t i = 0; i + bytes.size() <= exec_size; i++)
		{
			size_t j = 0;
			while (j < bytes.size() && (bytes[j] < 0 || exec_start[i + j] == bytes[j]))
				j++;
			if (j == bytes.size() && index-- == 0)
				return exec_start + i;
		}
		return NULL;
	}

	bool custom_opcode(t_script &script, uint16_t op)
	{
		ptr h = script.handle;
		switch (op)
		{
		case 0x0DD0: // get_label_addr: tagged, so script variables can hold it
		{
			int32_t *v = var(h);
			int32_t offset = params(h, 1)[0];
			ptr label = offset >= 0 ? script.code + offset : script.code - offset;
			*v = int32_t(kLabelTag | uint32_t(label - script_code_buf));
			return true;
		}
		case 0x0DD1: // get_func_addr_by_cstr_name: offset from libGame.so, use it with correct_ib
		{
			int32_t *v = var(h);
			LPCSTR name = cast<LPCSTR>(to_ptr(params(h, 1)[0], false));
			void *sym = xdl_sym(game, name, NULL);
			if (!sym) sym = xdl_dsym(game, name, NULL);
			*v = sym ? int32_t(uintptr_t(sym) - image_base) : 0;
			return true;
		}
		case 0x0DD2: // context_call_func: the address is an offset from libGame.so
		{
			uint32_t func = params(h, 1)[0];
			typedef uint64_t (*fn)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
			uint32_t *c = script.context;
			c[0] = uint32_t(cast<fn>(image_base + func)(c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7]));
			return true;
		}
		case 0x0DD3: // context_set_reg
		{
			int32_t *p = params(h, 2);
			if (uint32_t(p[0]) < 32) script.context[p[0]] = p[1];
			return true;
		}
		case 0x0DD4: // context_get_reg
		{
			int32_t *v = var(h);
			uint32_t reg = params(h, 1)[0];
			*v = reg < 32 ? script.context[reg] : 0;
			return true;
		}
		case 0x0DD5: *var(h) = 1; return true;							// get_platform: Android
		case 0x0DD6: *var(h) = VER_GTASA_2_00_OR_HIGHER; return true;	// get_game_version
		case 0x0DD7: *var(h) = 0; return true;							// get_image_base: 64-bit, use correct_ib instead
		case 0x0DD8: // read_mem
		{
			int32_t *v = var(h);
			int32_t *p = params(h, 3);
			*v = 0;
			if (p[1] == 8)	// a pointer: into libGame.so it fits as an offset, which 0DDE and the add_ib 0 reads take
			{
				uintptr_t q;
				memcpy(&q, to_ptr(p[0], p[2]), 8);
				*v = q - image_base < image_size ? int32_t(q - image_base) : int32_t(q);
			}
			else
				memcpy(v, to_ptr(p[0], p[2]), std::min<uint32_t>(p[1], 4));
			return true;
		}
		case 0x0DD9: // write_mem
		{
			int32_t *p = params(h, 5);
			int32_t val = p[1];
			mem_write(to_ptr(p[0], p[3]), &val, std::min<uint32_t>(p[2], 4), p[4]);
			return true;
		}
		case 0x0DDA: // search_mem: offset from libGame.so
		{
			int32_t *v = var(h);
			int32_t *p = params(h, 2);
			ptr found = find_pattern(cast<LPCSTR>(to_ptr(p[0], false)), p[1]);
			*v = found ? int32_t(found - cast<ptr>(image_base)) : 0;
			return true;
		}
		case 0x0DDB: // get_game_version_ex
		{
			int32_t *id = var(h), *ver = var(h), *code = var(h);
			char package[256] = {};
			if (FILE *f = fopen("/proc/self/cmdline", "rb")) { fread(package, 1, sizeof(package) - 1, f); fclose(f); }
			*id = strutils::str_hash(package);
			*ver = strutils::str_hash(kVersionName);
			*code = kVersionCode;
			return true;
		}
		case 0x0DDC: // set_mutex_var
		{
			int32_t *p = params(h, 2);
			for (t_mutex_var &mv : mutex_vars)
				if (mv.id == uint32_t(p[0])) { mv.value = p[1]; return true; }
			mutex_vars.push_back({ uint32_t(p[0]), uint32_t(p[1]) });
			return true;
		}
		case 0x0DDD: // get_mutex_var
		{
			int32_t *v = var(h);
			uint32_t id = params(h, 1)[0];
			*v = 0;
			for (t_mutex_var &mv : mutex_vars)
				if (mv.id == id) { *v = mv.value; break; }
			return true;
		}
		case 0x0DDE: // call_func: "i" and "ref" go in x0-x7, "f" in s0-s7
		{
			int32_t *p = params(h, 2);
			uintptr_t addr = uintptr_t(to_ptr(p[0], p[1]));
			uint64_t ints[8] = {};
			float floats[8] = {};
			int ni = 0, nf = 0;
			int32_t *res = NULL;
			bool res_float = false;
			while (true)
			{
				ptr &ip = field<ptr>(h, SCRIPT_IP);
				if (*ip == 0) { ip++; break; }
				std::string str;
				read_str_8byte(h, str);
				str = strutils::str_to_lower(str);
				if (str == "i" || str == "ref")
				{
					uint64_t v = str == "i" ? uint64_t(uint32_t(params(h, 1)[0])) : uint64_t(uintptr_t(var(h)));
					if (ni == 8) { utils::log("call_func: more than 8 int params"); exit(1); }
					ints[ni++] = v;
				} else
				if (str == "f")
				{
					if (nf == 8) { utils::log("call_func: more than 8 float params"); exit(1); }
					memcpy(&floats[nf++], &params(h, 1)[0], 4);
				} else
				if (str == "resi" || str == "resf")
				{
					res = var(h);
					res_float = str == "resf";
				} else
				{
					utils::log("call_func: unknown param type '%s'", str.c_str());
					exit(1);
				}
			}
			#define ARGS ints[0], ints[1], ints[2], ints[3], ints[4], ints[5], ints[6], ints[7], \
						 floats[0], floats[1], floats[2], floats[3], floats[4], floats[5], floats[6], floats[7]
			typedef uint64_t (*fn_i)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t,
									 float, float, float, float, float, float, float, float);
			typedef float (*fn_f)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t,
								  float, float, float, float, float, float, float, float);
			if (res_float)
			{
				float r = cast<fn_f>(addr)(ARGS);
				memcpy(res, &r, 4);
			} else
			{
				uint64_t r = cast<fn_i>(addr)(ARGS);
				if (res) *res = int32_t(r);
			}
			#undef ARGS
			return true;
		}
		case 0x0DE0: // get_touch_point_state
		{
			int32_t *v = var(h);
			int32_t *p = params(h, 2);
			*v = touch::point_touched_timed(p[0], p[1]);
			return true;
		}
		case 0x0DE1: // get_touch_slide_state
		{
			int32_t *v = var(h);
			int32_t *p = params(h, 4);
			*v = touch::point_slide_done(p[0], p[1], p[2], p[3]);
			return true;
		}
		case 0x0DE2: *var(h) = touch::menu_button_pressed(); return true;
		case 0x0DE3:
		{
			int32_t *v = var(h);
			*v = touch::menu_button_pressed_timed(params(h, 1)[0]);
			return true;
		}
		case 0x0DE4: { int32_t *v = var(h); params(h, 1); *v = 0; return true; } // PSP controls
		case 0x0DE5: { int32_t *v = var(h); params(h, 2); *v = 0; return true; }
		case 0x0DE6: // draw_vehicle_picker model: the car spawner's controls and the model's name, for this frame
		{
			uint32_t model = params(h, 1)[0];
			const uint16_t *name = NULL;
			if (CModelInfo__ms_modelInfoPtrs && model < 20000)
				if (ptr mi = CModelInfo__ms_modelInfoPtrs[model])
					name = GetGxtEntry(cast<LPCSTR>(mi + 0x62), false);	// CVehicleModelInfo's game name key, as CCurrentVehicle reads it
			ui::show_vehicle_picker(name);
			return true;
		}
		case 0x0DEE: // invokable_script_stats
		{
			int32_t count = 0;
			for (t_script *s : scripts)
				if (s->invokable_id != -1)
					count++;
			int32_t *p_count = var(h), *p_page_count = var(h);
			*p_count = count;
			*p_page_count = count / 12 + 1;
			return true;
		}
		case 0x0DEF: // start_invokable_script
		{
			int32_t *v = var(h);
			int32_t id = params(h, 1)[0];
			for (t_script *s : scripts)
			{
				if (s->invokable_id != id)
					continue;
				if (!s->handle)
				{
					utils::log("starting invokable script '%s'", s->name.c_str());
					s->handle = start_script(s);
					*v = 0;
				} else
				if (field<uint32_t>(s->handle, SCRIPT_WAKE_TIME) == 0xFFFFFFFF)
				{
					utils::log("restarting invokable script '%s'", s->name.c_str());
					field<ptr>(s->handle, SCRIPT_IP) = s->code;
					field<uint32_t>(s->handle, SCRIPT_WAKE_TIME) = 0;
					*v = 1;
				} else
				{	// a second tap stops it: menu scripts that loop become toggles
					utils::log("stopping invokable script '%s'", s->name.c_str());
					cleo::OnScriptEnd(s->handle);
					field<uint32_t>(s->handle, SCRIPT_WAKE_TIME) = 0xFFFFFFFF;
					*v = 2;
				}
				return true;
			}
			utils::log("invokable script %d not found", id);
			*v = -1;
			return true;
		}
		case 0x0DF0: ui::show_arrow(); return true;
		case 0x0DF1: ui::hide_arrow(); return true;
		case 0x0DF2: // create_menu
		{
			int32_t *p = params(h, 2);
			LPCSTR data = cast<LPCSTR>(to_ptr(p[0], false));
			uint32_t item_count = p[1];
			uint8_t flags = data[0];
			bool bItemsUseGxt = flags & 1, bGxtTrimToFit = flags & 2;
			const uint32_t maxItemStrSize = bGxtTrimToFit ? 20 : 0;
			data += 4;
			std::string title = data;
			data += title.size() + 1;
			std::string titleclose = data;
			data += titleclose.size() + 1;
			std::vector<wide_string> items;
			std::vector<int32_t> ids;	// the main menu's items are CSI_<id>: show which of those scripts run
			while (*data && item_count)
			{
				std::string a_item = data;
				int32_t id = -1;
				if (sscanf(a_item.c_str(), "CSI_%d", &id) != 1) id = -1;
				ids.push_back(id);
				data += a_item.size() + 1;
				wide_string w_item = strutils::wstr_from_ansi(a_item.c_str());
				if (bItemsUseGxt)
					if (uint16_t *wstr = GetGxtEntry(a_item.c_str(), true))
						if (wstr[0])
						{
							w_item = wstr;
							if (maxItemStrSize && w_item.size() > maxItemStrSize)
								w_item.erase(maxItemStrSize);
						}
				items.push_back(w_item);
				item_count--;
			}
			ui::create_menu(title, titleclose, items, ids, invokable_running);
			return true;
		}
		case 0x0DF3: ui::delete_menu(); return true;
		case 0x0DF4: // get_menu_touched_item_index
		{
			int32_t *v = var(h);
			*v = ui::get_menu_touched_item_index(params(h, 1)[0]);
			return true;
		}
		case 0x0DF5: ui::set_menu_active_item_index(params(h, 1)[0]); return true;
		case 0x0DF6: *var(h) = ui::get_menu_active_item_index(); return true;
		default:
			return false;
		}
	}

	// libGame.so's build ID and its code segment
	bool find_game()
	{
		struct ctx { bool match; uintptr_t base; ptr exec; size_t size; uint32_t span; } c = {};
		dl_iterate_phdr([](dl_phdr_info *info, size_t, void *out) -> int {
			if (!info->dlpi_name || !strstr(info->dlpi_name, "libGame.so")) return 0;
			ctx &c = *cast<ctx *>(out);
			c.base = info->dlpi_addr;
			for (int i = 0; i < info->dlpi_phnum; i++)
			{
				const ElfW(Phdr) &ph = info->dlpi_phdr[i];
				if (ph.p_type == PT_LOAD) c.span = std::max<uint32_t>(c.span, uint32_t(ph.p_vaddr + ph.p_memsz));
				if (ph.p_type == PT_LOAD && (ph.p_flags & PF_X) && !c.exec)
				{
					c.exec = cast<ptr>(info->dlpi_addr + ph.p_vaddr);
					c.size = ph.p_memsz;
				}
				if (ph.p_type != PT_NOTE) continue;
				const uint8_t *p = cast<const uint8_t *>(info->dlpi_addr + ph.p_vaddr), *end = p + ph.p_memsz;
				while (p + 12 <= end)
				{
					const ElfW(Nhdr) *n = cast<const ElfW(Nhdr) *>(p);
					const uint8_t *name = p + 12, *desc = name + ((n->n_namesz + 3) & ~3u);
					if (n->n_type == NT_GNU_BUILD_ID && n->n_descsz == sizeof(kBuildId))
						c.match = memcmp(desc, kBuildId, sizeof(kBuildId)) == 0;
					p = desc + ((n->n_descsz + 3) & ~3u);
				}
			}
			return 1;
		}, &c);
		image_base = c.base;
		exec_start = c.exec;
		exec_size = c.size;
		image_size = c.span;
		return c.match;
	}

	template <typename T> bool sym(T &out, LPCSTR name)
	{
		out = cast<T>(xdl_sym(game, name, NULL));
		if (!out) utils::log("symbol not found: %s", name);
		return out != NULL;
	}

	bool hook(LPCSTR name, void *func, void *orig)
	{
		if (shadowhook_hook_sym_name(kGame, name, func, cast<void **>(orig)))
			return true;
		utils::log("hook failed: %s (%s)", name, shadowhook_to_errmsg(shadowhook_get_errno()));
		return false;
	}

	// CRunningScript::Process has ProcessOneCommand inlined: point its command loop at the real one, which is hooked.
	// Found by its bytes: mov x0, x19; blr x8; tst w0, #0xff; b.ne <exit>; then the loop start reads the IP from [x19, #0x20]
	bool redirect_command_loop()
	{
		size_t size = 0;
		uint32_t *f = cast<uint32_t *>(xdl_sym(game, "_ZN14CRunningScript7ProcessEv", &size));
		ptr poc = cast<ptr>(xdl_sym(game, "_ZN14CRunningScript17ProcessOneCommandEv", NULL));
		if (!f || !poc || !size)
			return false;
		const uint32_t n = size / 4;
		for (uint32_t i = 0; i + 8 <= n; i++)
		{
			if (f[i] != 0xAA1303E0 || f[i + 1] != 0xD63F0100 || f[i + 2] != 0x72001C1F || (f[i + 3] & 0xFF00001F) != 0x54000001 ||
				f[i + 4] != 0x79400288 || f[i + 5] != 0xF940126A || f[i + 6] != 0x11000508 || f[i + 7] != 0x79000288)
				continue;
			uint32_t *loop = &f[i + 4];
			// the b.ne's target, the loop's exit
			int32_t imm19 = int32_t(f[i + 3] << 8) >> 13;
			ptr exit = cast<ptr>(&f[i + 3]) + imm19 * 4;
			auto rel = [](void *from, void *to) { return int64_t(cast<ptr>(to) - cast<ptr>(from)) / 4; };
			uint32_t code[5];
			code[0] = 0xAA1303E0;												// mov x0, x19
			code[1] = 0x94000000 | (rel(&loop[1], poc) & 0x3FFFFFF);			// bl ProcessOneCommand
			code[2] = 0x72001C1F;												// tst w0, #0xff
			code[3] = 0x54000001 | ((rel(&loop[3], exit) & 0x7FFFF) << 5);		// b.ne <exit>
			code[4] = 0x14000000 | (rel(&loop[4], loop) & 0x3FFFFFF);			// b <loop>
			mem_write(cast<ptr>(loop), code, sizeof(code), true);
			return true;
		}
		return false;
	}

	bool init_code()
	{
		sym(CModelInfo__ms_modelInfoPtrs, "_ZN10CModelInfo16ms_modelInfoPtrsE");	// optional: 0DE6 shows names when found
		if (!sym(CTimer__m_snTimeInMilliseconds, "_ZN6CTimer22m_snTimeInMillisecondsE") ||
			!sym(ScriptParams, "ScriptParams") ||
			!sym(CTheScripts__pActiveScripts, "_ZN11CTheScripts14pActiveScriptsE") ||
			!sym(CTheScripts__StartNewScript, "_ZN11CTheScripts14StartNewScriptEPh") ||
			!sym(CTheScripts__pIdleScripts, "_ZN11CTheScripts12pIdleScriptsE") ||
			!sym(CRunningScript__RemoveScriptFromList, "_ZN14CRunningScript20RemoveScriptFromListEPPS_") ||
			!sym(CRunningScript__AddScriptToList, "_ZN14CRunningScript15AddScriptToListEPPS_") ||
			!sym(CRunningScript__ShutdownThisScript, "_ZN14CRunningScript18ShutdownThisScriptEv") ||
			!sym(CRunningScript__GetPointerToScriptVariable, "_ZN14CRunningScript26GetPointerToScriptVariableEh") ||
			!sym(CRunningScript__CollectParameters, "_ZN14CRunningScript17CollectParametersEs") ||
			!sym(CRunningScript__UpdateCompareFlag, "_ZN14CRunningScript17UpdateCompareFlagEh") ||
			!sym(OS_ScreenGetWidth, "_Z17OS_ScreenGetWidthv") ||
			!sym(OS_ScreenGetHeight, "_Z18OS_ScreenGetHeightv"))
			return false;
		if (cleo::init(game))
		{
			cleo::RegisterClassic(game);
			cleo::RegisterPlus();
			cleo::RegisterCleo5(game);
			cleo::RegisterPcCalls(game);
			cleo::RegisterAudio(game);
		}
		else
			utils::log("CLEO opcode interface: a game symbol is missing; CLEO+ opcodes off");
		if (!redirect_command_loop())
		{
			utils::log("CRunningScript::Process: command loop not found");
			return false;
		}
		return hook("_ZN14CRunningScript17ProcessOneCommandEv", cast<void *>(CRunningScript__ProcessOneCommand), &CRunningScript__ProcessOneCommand_) &&
			   hook("_ZN11CTheScripts4InitEv", cast<void *>(CTheScripts__Init), &CTheScripts__Init_) &&
			   hook("_ZN11CTheScripts4LoadEv", cast<void *>(SA_CTheScripts__Load), &SA_CTheScripts__Load_) &&
			   hook("_ZN11CTheScripts4SaveEv", cast<void *>(SA_CTheScripts__Save), &SA_CTheScripts__Save_) &&
			   hook("_ZN5CText3GetEPKc", cast<void *>(CText__Get), &CText__Get_) &&
			   hook("_Z14AND_TouchEventiiii", cast<void *>(AND_TouchEvent), &AND_TouchEvent_);
	}

	void initialize()
	{
		// Mod Loader sets ML_PLUGIN_DIR only while it loads this plugin
		const char *dir = getenv("ML_PLUGIN_DIR");
		if (!dir)
		{
			__android_log_print(ANDROID_LOG_ERROR, "CLEO", "ML_PLUGIN_DIR not set; load CLEO with Mod Loader");
			return;
		}
		storage_dir = strutils::path_normalize(dir, strutils::tspMake);
		utils::set_log_file(storage_dir + "cleo.log");
		utils::log(VERSION_STR);
		if (!find_game())
		{
			utils::log("not GTA SA 2.11 arm64; doing nothing");
			return;
		}
		game = xdl_open(kGame, XDL_DEFAULT);
		if (!game)
		{
			utils::log("libGame.so not loaded");
			return;
		}
		if (!init_code())
		{
			utils::log("initialize failed");
			return;
		}
		if (!ui::init(game))
			utils::log("menu drawing not available");
		utils::log("initialize success, scripts from %s", storage_dir.c_str());
	}

	// a static object, so it runs after this file's globals are constructed
	static struct Startup { Startup() { initialize(); } } startup;
}

namespace cleo
{
	ptr StartScriptAt(Thread parent, int32_t label) { return core::start_script_at(parent, label); }
	ptr StreamScript(const std::string &path) { return core::stream_script(path); }
	bool IsCustom(Thread t) { return core::get_script_using_handle(t) != NULL; }
	bool IsPcScript(Thread t) { core::t_script *s = core::get_script_using_handle(t); return s && s->pc; }
	const std::string *ScriptPath(Thread t)
	{
		core::t_script *s = core::get_script_using_handle(t);
		return s ? &s->path : NULL;
	}
	bool EndCustomScript(Thread t)
	{
		core::t_script *s = core::get_script_using_handle(t);
		if (s) core::end_script(s);
		return s != NULL;
	}
	uint32_t LabelHandle(ptr p) { return core::kLabelTag | uint32_t(p - core::script_code_buf); }
	const std::string &StorageDir() { return core::storage_dir; }
	uint16_t *GxtText(const char *key) { return core::GetGxtEntry(key, true); }
	void AddGxt(const char *key, const char *text) { text::add_gxt_entry(key, text); }
	void RemoveGxt(const char *key) { text::remove_gxt_entry(key); }
	bool Hook(const char *symbol, void *func, void *orig) { return core::hook(symbol, func, orig); }
}

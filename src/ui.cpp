#include "ui.h"
#include "utils.h"
#include "touch.h"
#include "strutils.h"
#include "shadowhook.h"
#include "xdl.h"
#include "ini.h"
#include "keyboard.h"
#include "cleo_api.h"
#include <dirent.h>
#include <memory>
#include <algorithm>
#include <cmath>

namespace ui
{
	enum eAlign
	{
		eAlignCenter,
		eAlignLeft,
		eAlignRight
	};

	void on_draw();


	// @CSprite2d::Draw2DPolygon
	void (*CSprite2d__Draw2DPolygon)(float, float, float, float, float, float, float, float, uint8_t *);

	// @CHud::Draw
	void (*CHud__Draw_)();
	void CHud__Draw()
	{
		CHud__Draw_();
		on_draw();
	}

	// @CFont::Details, the same layout as 2.00 (checked against the CFont setters in 2.11)
	#pragma pack(push, 1)
	struct _CFont__Details
	{
		uint32_t	m_dwColor;				// 0x00
		float		m_fScaleX;	 			// 0x04
		float		m_fScaleY;	 			// 0x08
		float		m_fSlant;	 			// 0x0C
		float		m_fSlantRefPointX;		// 0x10
		float		m_fSlantRefPointY;		// 0x14
		bool		m_bLeftJustify;			// 0x18
		bool		m_bCentre;				// 0x19
		bool		m_bRightJustify;		// 0x1A
		bool		m_bBackground;			// 0x1B
		bool		m_bBackGroundOnlyText;	// 0x1C
		bool		m_bProp;				// 0x1D
		bool		m_bUnk0;				// 0x1E
		bool		m_bFlash;				// 0x1F
		float		m_fAlpha; 				// 0x20
		uint32_t	m_dwBackgroundColor;	// 0x24
		float		m_fWrapx;	 			// 0x28
		float		m_fCentreSize; 			// 0x2C
		float		m_fRightJustifyWrap;	// 0x30
		uint8_t		m_bFontStyle;			// 0x34
		uint8_t		m_bFontStyle_unk;		// 0x35
		uint8_t		m_bDropShadowPosition;	// 0x36
		uint32_t	m_dwDropColor;			// 0x37
		uint8_t		m_bEdge1;				// 0x3B
		uint8_t		m_bEdge2;				// 0x3C
		uint8_t		padding[3];				// 0x3D
	} *CFont__Details;
	#pragma pack(pop)
	static_assert(sizeof(_CFont__Details) == 0x40);

	void (*CFont__SetFontStyle)(uint8_t);
	void (*CFont__PrintString)(float, float, uint16_t *);
	int32_t (*OS_ScreenGetWidth)();
	int32_t (*OS_ScreenGetHeight)();

	float trans_x(float x) { return x * OS_ScreenGetWidth(); }
	float trans_y(float y) { return y * OS_ScreenGetHeight(); }

	void draw_poly(float topleftx, float toplefty, float toprightx, float toprighty,
				   float bottomleftx, float bottomlefty, float bottomrightx, float bottomrighty, uint8_t *rgba)
	{
		CSprite2d__Draw2DPolygon(trans_x(topleftx), trans_y(toplefty), trans_x(toprightx), trans_y(toprighty),
								 trans_x(bottomleftx), trans_y(bottomlefty), trans_x(bottomrightx), trans_y(bottomrighty), rgba);
	}

	static uint16_t unistr[512];
	uint16_t *ansi_to_unicode(LPCSTR str)
	{
		strutils::wstr_from_ansi(unistr, str);
		return unistr;
	}

	// Drawing in the HUD's language: dark translucent fills, thin white outlines, round buttons, the game's fonts.
	// Sizes are in screen heights (h) so they stay square on any aspect ratio; x and y are still 0..1 of the screen.
	float aspect() { return float(OS_ScreenGetWidth()) / float(OS_ScreenGetHeight()); }
	float hx(float h) { return h / aspect(); }	// a width of h screen heights, in screen widths

	void rect(float x1, float y1, float x2, float y2, const uint8_t *c)
	{
		draw_poly(x1, y1, x2, y1, x1, y2, x2, y2, const_cast<uint8_t *>(c));
	}

	void outline(float x1, float y1, float x2, float y2, float t, const uint8_t *c)	// t in screen heights
	{
		rect(x1, y1, x2, y1 + t, c); rect(x1, y2 - t, x2, y2, c);
		rect(x1, y1 + t, x1 + hx(t), y2 - t, c); rect(x2 - hx(t), y1 + t, x2, y2 - t, c);
	}

	void disc(float cx, float cy, float r, const uint8_t *c)	// r in screen heights
	{
		const int n = 28;
		for (int i = 0; i < n; i++)
		{
			float a = 2 * M_PI * i / n, b = 2 * M_PI * (i + 1) / n;
			float x1 = cx + hx(r * cosf(a)), y1 = cy + r * sinf(a), x2 = cx + hx(r * cosf(b)), y2 = cy + r * sinf(b);
			draw_poly(cx, cy, x1, y1, cx, cy, x2, y2, const_cast<uint8_t *>(c));
		}
	}

	void bar(float x1, float y1, float x2, float y2, float t, const uint8_t *c)	// a line t screen heights thick
	{
		float dx = (x2 - x1) * aspect(), dy = y2 - y1, len = sqrtf(dx * dx + dy * dy);
		float nx = hx(-dy / len * t / 2), ny = dx / len * t / 2;
		draw_poly(x1 + nx, y1 + ny, x2 + nx, y2 + ny, x1 - nx, y1 - ny, x2 - nx, y2 - ny, const_cast<uint8_t *>(c));
	}

	const uint8_t kWhite[4] = { 255, 255, 255, 255 }, kDim[4] = { 0, 0, 0, 110 }, kPanel[4] = { 0, 0, 0, 205 },
				  kLine[4] = { 255, 255, 255, 40 }, kBorder[4] = { 255, 255, 255, 38 }, kPress[4] = { 255, 255, 255, 26 },
				  kOn[4] = { 54, 154, 64, 255 }, kSoft[4] = { 255, 255, 255, 150 };
	enum { kFontPricedown = 3, kFontMenu = 2 };

	void text(const uint16_t *str, float x, float y, eAlign align, float size, const uint8_t *c, uint8_t font)
	{	// size: the cap height in screen heights, roughly
		_CFont__Details *fd = CFont__Details, saved = *fd;
		fd->m_bCentre = align == eAlignCenter; fd->m_bLeftJustify = align == eAlignLeft; fd->m_bRightJustify = align == eAlignRight;
		CFont__SetFontStyle(font);
		fd->m_fScaleY = size * 48;
		fd->m_fScaleX = fd->m_fScaleY * (font == kFontPricedown ? 0.55f : 0.5f);
		memcpy(&fd->m_dwColor, c, 4);
		fd->m_bBackground = false; fd->m_bFlash = false; fd->m_bProp = true;
		fd->m_bDropShadowPosition = 0; fd->m_bEdge1 = 1; fd->m_bEdge2 = 1; fd->m_dwDropColor = 0xFF000000;
		fd->m_fWrapx = 9999; fd->m_fCentreSize = 9999; fd->m_fRightJustifyWrap = 0;
		CFont__PrintString(trans_x(x), trans_y(y), const_cast<uint16_t *>(str));
		*fd = saved;
	}

	// the "CLEO" tab: shown for a few seconds after loading; tapping it opens the menu like the swipe down does

	uint32_t tab_until;					// tick count when the tab goes
	bool tab_tapped;					// read once by the menu script's swipe check
	const float kTabW = 0.30f, kTabH = 0.085f, kTabTop = 0.02f;	// in screen heights

	void show_arrow()
	{
		static bool shown;				// only once, at the start
		if (!shown) { shown = true; tab_until = utils::get_tick_count() + 8000; }
	}
	void hide_arrow() { tab_until = 0; }
	bool take_open_request() { bool t = tab_tapped; tab_tapped = false; return t; }

	void draw_tab()
	{
		uint32_t now = utils::get_tick_count();
		if (now >= tab_until) return;
		float fade = std::min(1.0f, (tab_until - now) / 600.0f);	// fades out over its last 0.6 s
		uint8_t fill[4] = { 0, 0, 0, uint8_t(170 * fade) }, line[4] = { 255, 255, 255, uint8_t(170 * fade) },
				white[4] = { 255, 255, 255, uint8_t(255 * fade) };
		float w = hx(kTabW), x1 = 0.5f - w / 2, x2 = 0.5f + w / 2, y1 = kTabTop, y2 = kTabTop + kTabH;
		rect(x1, y1, x2, y2, fill);
		outline(x1, y1, x2, y2, 0.003f, line);
		text(ansi_to_unicode("CLEO"), 0.5f - hx(0.035f), y1 + 0.018f, eAlignCenter, 0.05f, white, kFontPricedown);
		float cx = 0.5f + hx(0.09f), cy = y1 + kTabH / 2;	// a chevron pointing down: swipe or tap
		bar(cx - hx(0.018f), cy - 0.01f, cx, cy + 0.01f, 0.006f, white);
		bar(cx, cy + 0.01f, cx + hx(0.018f), cy - 0.01f, 0.006f, white);
	}

	// menu: a scrolling list; a clean tap on a row picks it, a drag scrolls

	std::string menu_name;
	std::vector<wide_string> menu_items;
	std::vector<int32_t> menu_item_ids;	// the menu script's id for each row of the main menu, -1 otherwise
	bool (*menu_item_on)(int32_t id);	// is that script running
	bool menu_open;
	uint32_t menu_drawn_at;				// the menu takes touches only while it shows: not under the game's pause menu
	int32_t menu_scroll;				// first row shown
	int32_t menu_selected_item = -1;	// what the script reads: a row, or -2 to close
	uint32_t menu_selected_item_time;

	// Settings: the main menu's last row opens the ini files in this folder, then one file's keys, edited in place
	// (Mod Loader's editor's conventions: a tap toggles 0/1, cycles {a|b} options; numbers and text use the keyboard)
	enum { PAGE_MENU, PAGE_FILES, PAGE_KEYS } page;
	std::vector<std::string> ini_paths;		// relative to this folder, without ".ini"
	std::shared_ptr<ini::File> ini_file;	// the file PAGE_KEYS shows
	std::string ini_name;
	struct key_row { bool header; std::string section; size_t key; };	// a section's name, or one of its keys
	std::vector<key_row> key_rows;

	void find_inis(const std::string &dir, const std::string &rel)
	{
		DIR *d = opendir(dir.c_str());
		if (!d) return;
		while (dirent *e = readdir(d))
		{
			std::string n = e->d_name;
			if (n == "." || n == "..") continue;
			if (e->d_type == DT_DIR) find_inis(dir + n + "/", rel + n + "/");
			else if (n.size() > 4 && !strcasecmp(n.c_str() + n.size() - 4, ".ini")) ini_paths.push_back(rel + n.substr(0, n.size() - 4));
		}
		closedir(d);
		std::sort(ini_paths.begin(), ini_paths.end());
	}

	void open_ini(const std::string &name)
	{
		ini_name = name;
		ini_file = ini::load(cleo::StorageDir() + name + ".ini");
		key_rows.clear();
		if (!ini_file) return;
		std::string section = "\x01";
		for (size_t i = 0; i < ini_file->keys.size(); i++)
		{
			const ini::Key &k = ini_file->keys[i];
			if (strcasecmp(k.section.c_str(), section.c_str()))
			{
				section = k.section;
				if (!section.empty()) key_rows.push_back({ true, section, 0 });
			}
			key_rows.push_back({ false, section, i });
		}
	}

	// "SUBTITLE_MODE" -> "Subtitle mode", "TEXT_3D_SIZE" -> "Text 3D size", "useHDR" -> "Use HDR": sentence case; a word
	// with a digit, or one in capitals inside a mixed-case key, is kept in capitals
	std::string key_label(const std::string &key)
	{
		bool mixed = std::any_of(key.begin(), key.end(), ::islower);
		std::string words = ini::words(key), out;
		size_t i = 0;
		while (i < words.size())
		{
			size_t e = words.find(' ', i);
			if (e == std::string::npos) e = words.size();
			std::string w = words.substr(i, e - i);
			bool keep = std::any_of(w.begin(), w.end(), ::isdigit) || (mixed && w.size() > 1 && std::none_of(w.begin(), w.end(), ::islower));
			if (!keep) for (char &c : w) c = char(tolower((unsigned char)c));
			if (out.empty() && !w.empty()) w[0] = char(toupper((unsigned char)w[0]));
			out += (out.empty() ? "" : " ") + w;
			i = e + 1;
		}
		return out;
	}

	std::string ini_value(const key_row &row) { return ini_file->value(ini_file->keys[row.key]); }

	// a value the keyboard gave: a number inside the comment's range, or what was typed
	std::string checked(const ini::Key &k, const std::string &typed)
	{
		std::string v = ini::trim(typed);
		if (!k.range) return v;
		char *end;
		double d = strtod(v.c_str(), &end);
		if (v.empty() || *end) return "";
		d = std::max(k.lo, std::min(k.hi, d));
		char b[32];
		if (k.real) snprintf(b, sizeof(b), "%g", d);
		else snprintf(b, sizeof(b), "%lld", (long long)llround(d));
		return b;
	}

	void save_value(const std::string &name, const std::string &section, const std::string &key, const std::string &v)
	{
		auto f = ini::load(cleo::StorageDir() + name + ".ini");
		if (!f) return;
		f->set(section, key, v);
		if (!f->save()) utils::log("settings: can't save '%s.ini'", name.c_str());
		if (page == PAGE_KEYS && ini_name == name) open_ini(name);	// the rows show the file as saved
	}

	void edit_key(const key_row &row)
	{
		const ini::Key &k = ini_file->keys[row.key];
		std::string v = ini_file->value(k), next = ini::next_value(k, v);
		if (!next.empty()) { save_value(ini_name, k.section, k.key, next); return; }
		bool numeric = !v.empty() && strspn(v.c_str(), "-+.0123456789") == v.size();
		int kind = k.range ? (k.real ? 2 : 1) : k.number || numeric ? (v.find('.') != std::string::npos ? 2 : 1) : 0;
		std::string title = key_label(k.key);
		if (k.range)
		{
			char b[64];
			snprintf(b, sizeof(b), " (%g to %g)", k.lo, k.hi);
			title += b;
		}
		std::string name = ini_name, section = k.section, key = k.key;
		ini::Key copy = k;
		keyboard::prompt(title, v, kind, [name, section, key, copy](const std::string &typed) {
			std::string value = checked(copy, typed);
			if (!value.empty() || !copy.range) save_value(name, section, key, value);
		});
	}

	// layout, in screen heights from the panel's top and left
	const float kPanelW = 1.10f, kPanelTop = 0.07f, kPanelBottom = 0.93f, kHeaderH = 0.15f, kRowMinH = 0.105f, kPad = 0.04f,
				kFooterH = 0.065f;
	float panel_x1() { return 0.5f - hx(kPanelW) / 2; }
	float panel_x2() { return 0.5f + hx(kPanelW) / 2; }
	bool settings_row() { return page == PAGE_MENU && !menu_item_ids.empty(); }	// the main menu's "Settings"
	int32_t item_count()
	{
		if (page == PAGE_FILES) return int32_t(ini_paths.size());
		if (page == PAGE_KEYS) return int32_t(key_rows.size());
		return int32_t(menu_items.size()) + settings_row();
	}
	const char *footer_text()
	{
		if (page == PAGE_FILES) return ini_paths.empty() ? "No ini files in the CLEO folder" : "Ini files in the CLEO folder";
		if (page == PAGE_KEYS) return "Changes apply when the script starts";
		return menu_item_ids.empty() ? "" : "Tap to start, tap again to stop";
	}
	bool has_footer() { return footer_text()[0] != 0; }
	float list_top() { return kPanelTop + kHeaderH; }
	float list_bottom() { return kPanelBottom - (has_footer() ? kFooterH : 0.01f); }
	int32_t rows_visible() { return std::max(1, int32_t((list_bottom() - list_top()) / kRowMinH)); }
	float row_h() { return (list_bottom() - list_top()) / rows_visible(); }	// whole rows fill the list: no dead band
	int32_t max_scroll() { return std::max(0, item_count() - rows_visible()); }
	float close_cx() { return panel_x2() - hx(kHeaderH / 2); }
	float close_cy() { return kPanelTop + kHeaderH / 2; }
	const float kCloseR = 0.042f;

	// the finger on the menu
	struct { bool down; int32_t num; float x0, y0; int32_t scroll0, row; bool dragging, on_close, outside; } finger;

	void create_menu(std::string name, std::string, std::vector<wide_string> &items, std::vector<int32_t> &ids,
					 bool (*item_on)(int32_t))
	{
		menu_name = name;
		menu_items = items;
		menu_item_ids = ids;
		menu_item_on = item_on;
		bool any = false;
		for (int32_t id : ids) any |= id >= 0;
		if (!any) menu_item_ids.clear();
		menu_open = true;
		page = PAGE_MENU;
		menu_scroll = 0;
		menu_selected_item = -1;
		menu_selected_item_time = 0;
		finger = {};
	}

	// -1 when nothing was picked, -2 for close, else the row; maxtime: how long a pick stays valid
	int32_t get_menu_touched_item_index(uint32_t maxtime)
	{
		if (utils::get_tick_count() < menu_selected_item_time + maxtime)
		{
			menu_selected_item_time = 0;
			return menu_selected_item;
		}
		return -1;
	}

	void delete_menu()
	{
		menu_open = false;
		page = PAGE_MENU;
		ini_file.reset();
		menu_selected_item = -1;
		menu_selected_item_time = 0;
		finger = {};
	}

	// scripts save and restore the scroll position with these
	void set_menu_active_item_index(int32_t index) { menu_scroll = std::max(0, std::min(index, max_scroll())); }
	int32_t get_menu_active_item_index() { return menu_open ? (page == PAGE_MENU ? menu_scroll : 0) : -1; }
	bool menu_active() { return menu_open; }

	void pick(int32_t item)
	{
		menu_selected_item = item;
		menu_selected_item_time = utils::get_tick_count();
	}

	int32_t row_at(float x, float y)
	{
		if (x < panel_x1() || x > panel_x2() || y < list_top() || y >= list_top() + rows_visible() * row_h()) return -1;
		int32_t r = menu_scroll + int32_t((y - list_top()) / row_h());
		return r < item_count() ? r : -1;
	}

	bool on_close(float x, float y)
	{
		float dx = (x - close_cx()) * aspect(), dy = y - close_cy();
		return dx * dx + dy * dy < (kCloseR * 1.6f) * (kCloseR * 1.6f);	// a generous target
	}

	// the ring: closes the menu, or goes back a page in the settings
	void back()
	{
		if (page == PAGE_KEYS) { page = PAGE_FILES; menu_scroll = 0; ini_file.reset(); }
		else if (page == PAGE_FILES) { page = PAGE_MENU; menu_scroll = 0; }
		else pick(-2);
	}

	void tap_row(int32_t row)
	{
		if (page == PAGE_FILES) { open_ini(ini_paths[row]); page = PAGE_KEYS; menu_scroll = 0; return; }
		if (page == PAGE_KEYS) { if (!key_rows[row].header && ini_file) edit_key(key_rows[row]); return; }
		if (settings_row() && row == int32_t(menu_items.size()))
		{
			ini_paths.clear();
			find_inis(cleo::StorageDir(), "");
			page = PAGE_FILES;
			menu_scroll = 0;
			return;
		}
		pick(row);
	}

	// every touch goes here first; true when the menu or the tab took it (then the game doesn't get it)
	bool handle_touch(e_touch type, uint32_t num, float x, float y)
	{
		if (!menu_open || utils::get_tick_count() - menu_drawn_at > 250)
		{
			if (menu_open) { finger.down = false; return false; }
			if (type == TOUCH_DOWN && utils::get_tick_count() < tab_until)
			{
				float w = hx(kTabW) / 2 + hx(0.03f);
				if (fabsf(x - 0.5f) < w && y < kTabTop + kTabH + 0.04f) { tab_tapped = true; tab_until = 0; return true; }
			}
			return false;
		}
		if (type == TOUCH_DOWN)
		{
			if (finger.down) return true;	// one finger drives the menu
			bool outside = x < panel_x1() || x > panel_x2() || y < kPanelTop || y > kPanelBottom;
			finger = { true, int32_t(num), x, y, menu_scroll, row_at(x, y), false, on_close(x, y), outside };
			return true;
		}
		if (!finger.down || int32_t(num) != finger.num) return true;
		if (type == TOUCH_HOLD)
		{
			float dy = y - finger.y0;
			if (!finger.dragging && fabsf(dy) > 0.025f) finger.dragging = true;
			if (finger.dragging && !finger.outside)
				menu_scroll = std::max(0, std::min(finger.scroll0 - int32_t(lroundf(dy / row_h())), max_scroll()));
			return true;
		}
		if (type == TOUCH_UP)
		{
			if (!finger.dragging)
			{
				if (finger.on_close && on_close(x, y)) back();
				else if (finger.outside && (x < panel_x1() || x > panel_x2() || y < kPanelTop || y > kPanelBottom)) { page = PAGE_MENU; pick(-2); }
				else if (finger.row >= 0 && row_at(x, y) == finger.row) tap_row(finger.row);
			}
			finger.down = false;
		}
		return true;
	}

	void draw_menu()
	{
		menu_drawn_at = utils::get_tick_count();
		float x1 = panel_x1(), x2 = panel_x2();
		rect(0, 0, 1, 1, kDim);
		rect(x1, kPanelTop, x2, kPanelBottom, kPanel);
		outline(x1, kPanelTop, x2, kPanelBottom, 0.003f, kBorder);
		// header: the title, the close button
		const char *title = page == PAGE_FILES ? "Settings" : page == PAGE_KEYS ? ini_name.c_str() : menu_name.c_str();
		text(ansi_to_unicode(title), x1 + hx(kPad), kPanelTop + 0.035f, eAlignLeft, 0.075f, kWhite, kFontPricedown);
		bool close_down = finger.down && finger.on_close && !finger.dragging;
		uint8_t ring[4] = { 255, 255, 255, 230 }, fill[4] = { 0, 0, 0, uint8_t(close_down ? 120 : 200) };
		disc(close_cx(), close_cy(), kCloseR, ring);
		disc(close_cx(), close_cy(), kCloseR - 0.005f, close_down ? kPress : fill);
		float k = kCloseR * 0.42f;
		if (page == PAGE_MENU)
		{	// a cross: close
			bar(close_cx() - hx(k), close_cy() - k, close_cx() + hx(k), close_cy() + k, 0.007f, kWhite);
			bar(close_cx() - hx(k), close_cy() + k, close_cx() + hx(k), close_cy() - k, 0.007f, kWhite);
		}
		else
		{	// a chevron: back
			float cx = close_cx() - hx(k * 0.25f);
			bar(cx + hx(k * 0.6f), close_cy() - k, cx - hx(k * 0.5f), close_cy(), 0.007f, kWhite);
			bar(cx - hx(k * 0.5f), close_cy(), cx + hx(k * 0.6f), close_cy() + k, 0.007f, kWhite);
		}
		rect(x1 + hx(kPad), list_top() - 0.003f, x2 - hx(kPad), list_top(), kBorder);
		// rows
		int32_t n = std::min(rows_visible(), item_count() - menu_scroll);
		float right = x2 - hx(kPad) - hx(0.02f);
		auto pill = [&](float y) {	// ON: the one colour in the menu
			float pw = hx(0.12f), py1 = y + row_h() / 2 - 0.026f, py2 = y + row_h() / 2 + 0.026f;
			rect(right - pw, py1, right, py2, kOn);
			text(ansi_to_unicode("ON"), right - pw / 2, py1 + 0.026f - 0.0142f, eAlignCenter, 0.034f, kWhite, kFontMenu);
		};
		for (int32_t i = 0; i < n; i++)
		{
			int32_t item = menu_scroll + i;
			float y = list_top() + i * row_h(), ty = y + row_h() / 2 - 0.0175f;
			bool header = page == PAGE_KEYS && key_rows[item].header;
			if (finger.down && !finger.dragging && finger.row == item && !header)
				rect(x1 + 0.003f, y, x2 - 0.003f, y + row_h(), kPress);
			if (i) rect(x1 + hx(kPad), y, x2 - hx(kPad), y + 0.0015f, kLine);
			if (page == PAGE_FILES)
				text(ansi_to_unicode(ini_paths[item].c_str()), x1 + hx(kPad), ty, eAlignLeft, 0.042f, kWhite, kFontMenu);
			else if (header)	// a section: quieter, set apart from its keys by the line above
				text(ansi_to_unicode(key_rows[item].section.c_str()), x1 + hx(kPad), y + row_h() - 0.045f, eAlignLeft, 0.03f, kSoft, kFontMenu);
			else if (page == PAGE_KEYS)
			{
				const ini::Key &k = ini_file->keys[key_rows[item].key];
				std::string label = ini::label(k, ini_value(key_rows[item]));
				text(ansi_to_unicode(key_label(k.key).c_str()), x1 + hx(kPad), ty, eAlignLeft, 0.042f, kWhite, kFontMenu);
				if (label == "On") pill(y);
				else
				{
					if (label.size() > 24) label = label.substr(0, 23) + "...";
					text(ansi_to_unicode(label.empty() ? "-" : label.c_str()), right, ty, eAlignRight, 0.042f, kSoft, kFontMenu);
				}
			}
			else if (item == int32_t(menu_items.size()))	// the main menu's last row
				text(ansi_to_unicode("Settings"), x1 + hx(kPad), ty, eAlignLeft, 0.042f, kWhite, kFontMenu);
			else
			{
				text(menu_items[item].c_str(), x1 + hx(kPad), ty, eAlignLeft, 0.042f, kWhite, kFontMenu);
				if (item < int32_t(menu_item_ids.size()) && menu_item_ids[item] >= 0 && menu_item_on && menu_item_on(menu_item_ids[item]))
					pill(y);	// this script is running, a tap stops it
			}
		}
		// a scroll bar when the list is longer than the panel
		if (max_scroll() > 0)
		{
			float top = list_top() + 0.01f, h = rows_visible() * row_h() - 0.02f, bx = x2 - hx(0.018f);
			float th = std::max(0.05f, h * rows_visible() / item_count()), ty = top + (h - th) * menu_scroll / max_scroll();
			rect(bx, top, bx + hx(0.006f), top + h, kLine);
			rect(bx, ty, bx + hx(0.006f), ty + th, kSoft);
		}
		if (has_footer())
			text(ansi_to_unicode(footer_text()), 0.5f, kPanelBottom - kFooterH + 0.018f, eAlignCenter,
				 0.03f, kSoft, kFontMenu);
	}

	// the vehicle picker's controls, drawn on the screen zones the car spawner reads (see gtasa.car_spawn.txt):
	// previous and next on the middle left and right, spawn in the centre, close at the bottom left

	wide_string picker_name;
	uint32_t picker_until;			// drawn while the script keeps asking for it

	void show_vehicle_picker(const uint16_t *name)
	{
		picker_name = name ? name : (const uint16_t *)u"";
		picker_until = utils::get_tick_count() + 250;
	}

	void round_button(float cx, float cy, float r, bool pressed)
	{
		uint8_t ring[4] = { 255, 255, 255, 230 }, fill[4] = { 0, 0, 0, 170 };
		disc(cx, cy, r, ring);
		disc(cx, cy, r - 0.005f, pressed ? kPress : fill);
	}

	void draw_picker()
	{
		if (utils::get_tick_count() >= picker_until) return;
		const float r = 0.075f, t = 0.011f, k = r * 0.32f;
		float lx = 0.11f, rx = 0.89f, cy = 0.5f;
		round_button(lx, cy, r, touch::point_touched(2));
		bar(lx + hx(k * 0.5f), cy - k, lx - hx(k * 0.5f), cy, t, kWhite);
		bar(lx - hx(k * 0.5f), cy, lx + hx(k * 0.5f), cy + k, t, kWhite);
		round_button(rx, cy, r, touch::point_touched(8));
		bar(rx - hx(k * 0.5f), cy - k, rx + hx(k * 0.5f), cy, t, kWhite);
		bar(rx + hx(k * 0.5f), cy, rx - hx(k * 0.5f), cy + k, t, kWhite);
		// close, bottom left
		float qx = 0.11f, qy = 0.84f, q = 0.055f, x = q * 0.4f;
		round_button(qx, qy, q, touch::point_touched(3));
		bar(qx - hx(x), qy - x, qx + hx(x), qy + x, 0.007f, kWhite);
		bar(qx - hx(x), qy + x, qx + hx(x), qy - x, 0.007f, kWhite);
		// spawn: the one coloured thing on screen, inside the centre zone
		float sw = hx(0.40f), sy1 = 0.555f, sy2 = 0.645f;
		rect(0.5f - sw / 2, sy1, 0.5f + sw / 2, sy2, touch::point_touched(5) ? kPress : kOn);
		text(ansi_to_unicode("SPAWN"), 0.5f, (sy1 + sy2) / 2 - 0.0175f, eAlignCenter, 0.042f, kWhite, kFontMenu);
		// the vehicle's name, as the game shows it when you get in
		text(picker_name.c_str(), 0.5f, 0.09f, eAlignCenter, 0.08f, kWhite, kFontPricedown);
	}

	// Script debug output (0662-0664, 2100-2102): the last lines at the top left, each for a few seconds
	struct log_line { wide_string text; uint32_t until; };
	std::vector<log_line> log_lines;

	void screen_log(const std::string &line)
	{
		if (log_lines.size() == 6) log_lines.erase(log_lines.begin());
		log_lines.push_back({ ansi_to_unicode(line.substr(0, 90).c_str()), utils::get_tick_count() + 6000 });
	}

	void draw_log()
	{
		uint32_t now = utils::get_tick_count();
		log_lines.erase(std::remove_if(log_lines.begin(), log_lines.end(), [now](const log_line &l) { return now >= l.until; }), log_lines.end());
		float y = 0.16f;
		for (const log_line &l : log_lines)
		{
			text(l.text.c_str(), hx(0.03f), y, eAlignLeft, 0.03f, kWhite, 1);
			y += 0.04f;
		}
	}

	void on_draw()
	{
		draw_tab();
		draw_picker();
		draw_log();
		keyboard::run_results();
		cleo::AudioFrame();
		if (menu_open) draw_menu();
	}

	bool init(void *game)
	{
		CSprite2d__Draw2DPolygon = cast<decltype(CSprite2d__Draw2DPolygon)>(xdl_sym(game, "_ZN9CSprite2d13Draw2DPolygonEffffffffRK5CRGBA", NULL));
		CFont__Details = cast<_CFont__Details *>(xdl_sym(game, "_ZN5CFont7DetailsE", NULL));
		CFont__SetFontStyle = cast<decltype(CFont__SetFontStyle)>(xdl_sym(game, "_ZN5CFont12SetFontStyleEh", NULL));
		CFont__PrintString = cast<decltype(CFont__PrintString)>(xdl_sym(game, "_ZN5CFont11PrintStringEffPs", NULL));
		OS_ScreenGetWidth = cast<decltype(OS_ScreenGetWidth)>(xdl_sym(game, "_Z17OS_ScreenGetWidthv", NULL));
		OS_ScreenGetHeight = cast<decltype(OS_ScreenGetHeight)>(xdl_sym(game, "_Z18OS_ScreenGetHeightv", NULL));
		if (!keyboard::init(game)) utils::log("menu: no keyboard; settings can be toggled, not typed");
		if (!CSprite2d__Draw2DPolygon || !CFont__Details || !CFont__SetFontStyle || !CFont__PrintString || !OS_ScreenGetWidth || !OS_ScreenGetHeight)
			return false;
		return shadowhook_hook_sym_name("libGame.so", "_ZN4CHud4DrawEv", cast<void *>(CHud__Draw), cast<void **>(&CHud__Draw_)) != NULL;
	}
}

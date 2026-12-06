#include "ui.h"
#include "utils.h"
#include "touch.h"
#include "strutils.h"
#include "shadowhook.h"
#include "xdl.h"

namespace ui
{
	enum eAlign
	{
		eAlignCenter,
		eAlignLeft,
		eAlignRight
	};

	enum eStyle
	{
		eStyleSimple,
		eStyleClassic,
		eStyleSpecial
	};

	void on_draw();

	uint8_t menu_arrow_color[4] = { 55, 127, 175, 100 };
	uint8_t menu_arrow_selected_alpha = 180;
	uint8_t menu_selected_item_font_color[4] = { 40, 235, 24, 255 };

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

	void print_string(uint16_t *str, float x, float y, eAlign align, float scalex, float scaley, uint8_t *rgba, eStyle style)
	{
		// save current font settings
		_CFont__Details	*fd = CFont__Details;
		_CFont__Details fdbcp = *fd;
		// align
		fd->m_bCentre = align == eAlignCenter;
		fd->m_bLeftJustify = align == eAlignLeft;
		fd->m_bRightJustify = align == eAlignRight;
		// style
		switch (style)
		{
		case eStyleClassic:
			CFont__SetFontStyle(3);
			scalex *= 1.9;
			scaley *= 1.5;
			break;
		case eStyleSimple:
			CFont__SetFontStyle(2);
			scalex *= 1.4;
			scaley *= 1.3;
			break;
		case eStyleSpecial:
			CFont__SetFontStyle(0);
			break;
		}
		fd->m_fScaleX = scalex;
		fd->m_fScaleY = scaley;
		memcpy(&fd->m_dwColor, rgba, 4);
		fd->m_bBackground = false;
		fd->m_bFlash = false;
		fd->m_bProp = true;
		fd->m_bDropShadowPosition = 1;
		fd->m_bEdge1 = 0;
		fd->m_bEdge2 = 0;
		fd->m_dwDropColor = 0xFF000000;
		CFont__PrintString(trans_x(x), trans_y(y), str);
		// restore font settings
		*fd = fdbcp;
	}

	// arrow

	static uint16_t unistr[512];
	uint16_t *ansi_to_unicode(LPCSTR str, bool localize = false)
	{
	    strutils::wstr_from_ansi(unistr, str);
	    return unistr;
	}

	// draws arrow, length is 0..1
	void draw_arrow(float length)
	{
		uint8_t arrow_color[4] = { 255, 10, 10, 190 };
		float width = 0.08, top = 0.15, left = 0.5 - width / 2, h = length / 1.75;
		draw_poly(left, top, left + width, top, left, top + h, left + width, top + h, arrow_color);
		float aextent = 0.027, awidth = 0.12;
		draw_poly(left - aextent, top + h, left + width + aextent, top + h, 0.5, top + h + awidth, 0.5, top + h + awidth, arrow_color);
		uint8_t font_color[4] = { 252, 250, 250, 255 };
		print_string(ansi_to_unicode("OPEN CLEO MENU", true), 0.5, top - 0.05, eAlignCenter, 0.65, 1.5, font_color, eStyleClassic);
	}

	uint32_t arrow_draw_until_time;		// time in ticks til arrow must be drawn
	uint32_t arrow_frames;				// indicates arrow current draw stage

	// shows arrow, called from scripts
	void show_arrow()
	{
		static bool bShowArrow = true;	// arrow shows only at start
		if (bShowArrow)
		{
			bShowArrow = false;
			const uint32_t arrow_draw_time = 7000;
			arrow_draw_until_time = utils::get_tick_count() + arrow_draw_time;
			arrow_frames = 0;
		}
	}

	// hides arrow, called from scripts
	void hide_arrow()
	{
		arrow_draw_until_time = 0;
		arrow_frames = 0;
	}

	// menu

	std::string menu_name;								// title
	std::string menu_close_name;						// close button title
	std::vector<wide_string> menu_items;				// item names
	int32_t menu_active_page = -1;						// active page index, -1 when menu is not active
	int32_t menu_active_item = -1;						// active item index in menu_items
	int32_t menu_page_count;							// total page count, set on create
	int32_t menu_selected_item;							// selected item index in menu_items, updated on touch handle
	uint32_t menu_selected_item_time;					// time in ticks when menu_selected_item was selected
	const int32_t menu_items_per_page = 8;				// max items per page
	int32_t menu_arrow_left_highlight_frames_left;		// frames to draw left arrow highlighted
	int32_t menu_arrow_right_highlight_frames_left;		// frames to draw right arrow highlighted
	int32_t menu_item_highlight_frames_left;			// frames to draw selected item highlighted
	const int32_t menu_highlight_frames = 3;			// frame count for highlight to be active
	// updated on draw
	float menu_close_points[4];							// close button rect coords					[x1,y1,x2,y2]
	float menu_arrow_left_points[8];					// left arrow coords for checking touches 	[x1,y1,x2,y2] * 4
	float menu_arrow_right_points[8];					// right arrow coords for checking touches 	[x1,y1,x2,y2] * 4
	float menu_item_points[menu_items_per_page * 4];	// item coords for checking touches 		[x1,y1,x2,y2] * menu_items_per_page
	uint32_t menu_item_points_current;					// current page item count
	uint32_t hud_draw_time;

	// creates menu, called from scripts
	void create_menu(std::string name, std::string closename, std::vector<wide_string> &items)
	{
		menu_name = name;
		menu_close_name = closename;
		menu_items = items;
		menu_active_page = 0;
		menu_active_item = 0;
		menu_selected_item = -1;
		menu_selected_item_time = 0;
		menu_arrow_left_highlight_frames_left = 0;
		menu_arrow_right_highlight_frames_left = 0;
		menu_item_highlight_frames_left = 0;
		menu_page_count = menu_items.size() / menu_items_per_page;
		if (menu_items.size() % menu_items_per_page)
			menu_page_count++;
	}

	// get menu touched item index
	// resets touch state
	// returns -1 if no menu touch occured, -2 for close button, 0 and above for item indexes
	// maxtime - touch valid time
	int32_t get_menu_touched_item_index(uint32_t maxtime)
	{
		if (utils::get_tick_count() < menu_selected_item_time + maxtime)
		{
			// utils::log("menu_selected_item %d", menu_selected_item);
			menu_selected_item_time = 0; // reset touch state
			return menu_selected_item;
		}
		return -1;
	}

	// deletes menu, called from scripts or on restart
	void delete_menu()
	{
		menu_active_page = -1;
		menu_active_item = -1;
		menu_selected_item = -1;
		menu_selected_item_time = 0;
		menu_page_count = 0;
	}

	void set_menu_active_item_index(int32_t index)
	{
		if (index >= 0 && index < menu_items.size())
		{
			menu_active_item = index;
			menu_active_page = menu_active_item / menu_items_per_page;
		}
	}

	int32_t get_menu_active_item_index()
	{
		return menu_active_item;
	}
	
	// checks if coords are inside properly defined rect
	bool coords_inside_rect(float x, float y, float x1, float y1, float x2, float y2)
	{
		return (x >= x1 && y >= y1 && x <= x2 && y <= y2);
	}

	// checks if coords are approximately inside 2d poly with 4 verts
	bool coords_approx_inside_rect(float x, float y, float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4)
	{
		float center_x = (x1 + x2 + x3 + x4) / 4, center_y = (y1 + y2 + y3 + y4) / 4;
		float radius = sqrt((x1 - center_x) * (x1 - center_x) + (y1 - center_y) * (y1 - center_y));
		radius += radius / 2;

		float dist = sqrt((x - center_x) * (x - center_x) + (y - center_y) * (y - center_y));
		return dist < radius;
	}

	// handles touches, called in @touch::touch_event()
	void handle_touch(float x, float y)
	{
		// check if menu is active
		if (menu_active_page == -1) return;
		// items
		for (int32_t i = 0; i < menu_item_points_current; i++)
		{
			if (coords_inside_rect(x, y, menu_item_points[i * 4], menu_item_points[i * 4 + 1], menu_item_points[i * 4 + 2], menu_item_points[i * 4 + 3]))
			{
				menu_selected_item = menu_active_page * menu_items_per_page + i;
				menu_selected_item_time = utils::get_tick_count();
				menu_item_highlight_frames_left = menu_highlight_frames;
				return;
			}
		}
		// close button
		if (coords_inside_rect(x, y, menu_close_points[0], menu_close_points[1], menu_close_points[2], menu_close_points[3]))
		{
			menu_selected_item = -2;
			menu_selected_item_time = utils::get_tick_count();
			return;
		}
		// arrows
		if (menu_page_count > 1)
		{
			if (coords_approx_inside_rect(x, y, menu_arrow_left_points[0], menu_arrow_left_points[1], menu_arrow_left_points[2], menu_arrow_left_points[3],
												menu_arrow_left_points[4], menu_arrow_left_points[5], menu_arrow_left_points[6], menu_arrow_left_points[7]))
			{
				if (menu_active_page-- == 0)
					menu_active_page = menu_page_count - 1;
				menu_active_item = menu_active_page * menu_items_per_page; // compat
				menu_arrow_left_highlight_frames_left = menu_highlight_frames;
				return;
			}
			if (coords_approx_inside_rect(x, y, menu_arrow_right_points[0], menu_arrow_right_points[1], menu_arrow_right_points[2], menu_arrow_right_points[3],
												menu_arrow_right_points[4], menu_arrow_right_points[5], menu_arrow_right_points[6], menu_arrow_right_points[7]))
			{
				if (menu_active_page++ == menu_page_count - 1)
					menu_active_page = 0;
				menu_active_item = menu_active_page * menu_items_per_page; // compat
				menu_arrow_right_highlight_frames_left = menu_highlight_frames;
				return;
			}
		}
	}

	// menu must be active in order this to be called
	void draw_menu()
	{
		// draw rect
		float width = 0.3, height = 0.8, top = 0.12, left = 0.5 - width / 2;
		uint8_t rect_color[4] = { 55, 127, 175, 150 };
		draw_poly(left, top, left + width, top, left, top + height, left + width, top + height, rect_color);
		// draw title
		uint8_t font_color[4] = { 252, 250, 250, 255 };
		print_string(ansi_to_unicode(menu_name.c_str()), 0.5, top - 0.03, eAlignCenter, 0.8, 1.8, font_color, eStyleClassic);
		// draw close button
		menu_close_points[0] = 0.2;
		menu_close_points[1] = 0.87;
		menu_close_points[2] = menu_close_points[0] + 0.1;
		menu_close_points[3] = menu_close_points[1] + 0.1;
		//draw_poly(menu_close_points[0], menu_close_points[1], menu_close_points[2], menu_close_points[1],
		//		  menu_close_points[0], menu_close_points[3], menu_close_points[2], menu_close_points[3], rect_color);
		print_string(ansi_to_unicode(menu_close_name.c_str()), menu_close_points[0], menu_close_points[1], eAlignLeft, 0.6, 1.6, font_color, eStyleClassic);
		// draw page num if needed
		if (menu_page_count > 1)
		{
			char str[32];
			sprintf(str, "%d of %d", menu_active_page + 1, menu_page_count);
			print_string(ansi_to_unicode(str), 0.61, top + 0.04, eAlignCenter, 0.4f, 0.8f, font_color, eStyleSimple);
		}
		// draw items
		if (menu_active_page < 0 || menu_active_page > menu_page_count - 1)
			menu_active_page = 0;
		int32_t start_item = menu_active_page * menu_items_per_page;
		int32_t menu_items_this_page = (start_item + menu_items_per_page > menu_items.size()) ? menu_items.size() - start_item : menu_items_per_page;
		top = 0.2;
		menu_item_points_current = menu_items_this_page;
		for (int32_t i = 0; i < menu_items_this_page; i++)
		{
			uint8_t font_color[4] = { 252, 250, 250, 255 };
			if (menu_selected_item == start_item + i && menu_item_highlight_frames_left)
			{
				memcpy(font_color, menu_selected_item_font_color, sizeof(font_color));
				menu_item_highlight_frames_left--;
			}

			print_string((uint16_t *)menu_items[start_item + i].c_str(), 0.5, top, eAlignCenter, 0.5, 1.5, font_color, eStyleSimple);
			top += 0.01;
			menu_item_points[i * 4] = 0.5 - width / 2.5;
			menu_item_points[i * 4 + 1] = top;
			top += 0.07;
			menu_item_points[i * 4 + 2] = 0.5 + width / 2.5;
			menu_item_points[i * 4 + 3] = top;
			top += 0.01;
		}
		// draw arrows if needed
		if (menu_page_count > 1)
		{
			// left arrow
			float awidth = 0.08, aheight = 0.2, aextent = 0.015, right = left + width;
			uint8_t arrow_left_color[4];
			memcpy(arrow_left_color, menu_arrow_color, sizeof(menu_arrow_color));
			if (menu_arrow_left_highlight_frames_left)
			{
				arrow_left_color[3] = menu_arrow_selected_alpha;
				menu_arrow_left_highlight_frames_left--;
			}
			menu_arrow_left_points[0] = left - awidth - aextent;
			menu_arrow_left_points[1] = 0.5;
			menu_arrow_left_points[2] = left - aextent;
			menu_arrow_left_points[3] = 0.5 - aheight / 2;
			menu_arrow_left_points[4] = left - aextent;
			menu_arrow_left_points[5] = 0.5 + aheight / 2;
			menu_arrow_left_points[6] = left - awidth - aextent;
			menu_arrow_left_points[7] = 0.5;
			draw_poly(menu_arrow_left_points[0], menu_arrow_left_points[1], menu_arrow_left_points[2], menu_arrow_left_points[3],
					  menu_arrow_left_points[6], menu_arrow_left_points[7],
					  menu_arrow_left_points[4], menu_arrow_left_points[5],
					  arrow_left_color);
			// right arrow
			uint8_t arrow_right_color[4];
			memcpy(arrow_right_color, menu_arrow_color, sizeof(menu_arrow_color));
			if (menu_arrow_right_highlight_frames_left)
			{
				arrow_right_color[3] = menu_arrow_selected_alpha;
				menu_arrow_right_highlight_frames_left--;
			}
			menu_arrow_right_points[0] = right + awidth + aextent;
			menu_arrow_right_points[1] = 0.5;
			menu_arrow_right_points[2] = right + aextent;
			menu_arrow_right_points[3] = 0.5 - aheight / 2;
			menu_arrow_right_points[4] = right + aextent;
			menu_arrow_right_points[5] = 0.5 + aheight / 2;
			menu_arrow_right_points[6] = right + awidth + aextent;
			menu_arrow_right_points[7] = 0.5;
			draw_poly(menu_arrow_right_points[0], menu_arrow_right_points[1], menu_arrow_right_points[2], menu_arrow_right_points[3],
					  menu_arrow_right_points[6], menu_arrow_right_points[7],
					  menu_arrow_right_points[4], menu_arrow_right_points[5],
					  arrow_right_color);
		}
	}

	// common
	void on_draw()
	{
		// arrow
		uint32_t time = utils::get_tick_count();
		hud_draw_time = time;
		if (time < arrow_draw_until_time || arrow_frames > 0)
		{
			const int32_t arrow_frames_max = 40, arrow_freeze_frames_max = 20;

			draw_arrow(arrow_frames < arrow_frames_max ? (float)arrow_frames / (float)arrow_frames_max : 1.0);

			if (arrow_frames++ == arrow_frames_max + arrow_freeze_frames_max)
				arrow_frames = 0;
		}
		// menu
		if (menu_active_page != -1)
			draw_menu();
	}

	bool init(void *game)
	{
		CSprite2d__Draw2DPolygon = cast<decltype(CSprite2d__Draw2DPolygon)>(xdl_sym(game, "_ZN9CSprite2d13Draw2DPolygonEffffffffRK5CRGBA", NULL));
		CFont__Details = cast<_CFont__Details *>(xdl_sym(game, "_ZN5CFont7DetailsE", NULL));
		CFont__SetFontStyle = cast<decltype(CFont__SetFontStyle)>(xdl_sym(game, "_ZN5CFont12SetFontStyleEh", NULL));
		CFont__PrintString = cast<decltype(CFont__PrintString)>(xdl_sym(game, "_ZN5CFont11PrintStringEffPs", NULL));
		OS_ScreenGetWidth = cast<decltype(OS_ScreenGetWidth)>(xdl_sym(game, "_Z17OS_ScreenGetWidthv", NULL));
		OS_ScreenGetHeight = cast<decltype(OS_ScreenGetHeight)>(xdl_sym(game, "_Z18OS_ScreenGetHeightv", NULL));
		if (!CSprite2d__Draw2DPolygon || !CFont__Details || !CFont__SetFontStyle || !CFont__PrintString || !OS_ScreenGetWidth || !OS_ScreenGetHeight)
			return false;
		return shadowhook_hook_sym_name("libGame.so", "_ZN4CHud4DrawEv", cast<void *>(CHud__Draw), cast<void **>(&CHud__Draw_)) != NULL;
	}
}

#pragma once

#include "common.h"
#include "core.h"
#include "touch.h"

namespace ui
{
	bool init(void *game);

	void show_arrow();					// the "CLEO" tab, for a few seconds after loading
	void hide_arrow();
	bool take_open_request();			// the tab was tapped: open the menu as the swipe down does
	// ids: the menu script's id per item (-1 if none); item_on tells which of those are running
	void create_menu(std::string name, std::string closename, std::vector<wide_string> &items, std::vector<int32_t> &ids,
					 bool (*item_on)(int32_t));
	int32_t get_menu_touched_item_index(uint32_t maxtime);
	void delete_menu();
	void set_menu_active_item_index(int32_t index);
	int32_t get_menu_active_item_index();
	bool menu_active();
	void show_vehicle_picker(const uint16_t *name);	// for this frame; the car spawner calls it every frame
	void screen_log(const std::string &line);		// a debug line from a script, shown for a few seconds

	bool handle_touch(e_touch type, uint32_t num, float x, float y);	// true: the UI took it
}

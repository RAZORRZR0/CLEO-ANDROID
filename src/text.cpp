#include "text.h"
#include "core.h"
#include "utils.h"
#include "strutils.h"
#include <unordered_map>

using namespace strutils;

namespace text
{
	const char CSI_ENTRY[] = "CSI_%d";

	// keyed by name: a 32-bit hash collides among the hundreds of thousands of keys that .fxt files can bring
	std::unordered_map<std::string, uint16_t *> gxt_entries;
	
	void init()
	{
		for (auto &e : gxt_entries)
			delete[] e.second;
		gxt_entries.clear();
		// startup string replacement shown in GTA3 and GTAVC
		add_gxt_entry("SPLASH", VERSION_STR);
		// script menu
		add_gxt_entry("CLDSC", VERSION_STR "~n~" COPYRIGHT "~n~" WEBPAGE); // SA, LCS, VCS PSP
		add_gxt_entry("CLMNU", "Scripts");
		add_gxt_entry("CLMNUD", "Touch screen up or down to select a script, center to start it");
		add_gxt_entry("CLMNUN", "No scripts yet. Put .csi files in Mod Loader's CLEO folder");
		add_gxt_entry("CLMNU0", "Script not found");
		add_gxt_entry("CLMNU1", "Script stopped");
		add_gxt_entry("CLMNU2", "<CLEO MENU > Touch screen left or right to select script, center to start, any other screen part to dismiss");
		add_gxt_entry("CLMNUL", "LEFT");
		add_gxt_entry("CLMNUT", "UP");
		add_gxt_entry("CLMNUB", "DOWN");
		add_gxt_entry("CLMNUR", "RIGHT");
		add_gxt_entry("CLMNUS", "DISMISS");
		for (int32_t i = 0; i < 108; i++)
		{
			char str[16];
			sprintf(str, CSI_ENTRY, i);
			add_gxt_entry(str, "-");
		}
	}

	void add_gxt_entry(std::string name, std::string str)
	{
	    uint16_t *w = new uint16_t[str.length() + 1];
		wstr_from_ansi(w, str.c_str());
		// the old text isn't freed: a message shown or in the brief may still point to it (0ADF replaces often)
		gxt_entries[name] = w;
	}

	void set_gxt_invokable_script_name(uint32_t num, std::string str)
	{
		if (gxt_entries.size())
		{
			char name[64];
			sprintf(name, CSI_ENTRY, num);
			if (gxt_entries.find(name) != gxt_entries.end())
			{
				str = str_to_lower(str);
				str = str_replace(str, "gta3", "");	
				str = str_replace(str, "gtavcs", "");
				str = str_replace(str, "gtavc", "");
				str = str_replace(str, "gtasa", "");
				str = str_replace(str, "gtalcs", "");				
				str = str_replace(str, "csi", "");
				str = str_replace(str, ".", "");
				str = str_replace(str, "_", " ");
				uint16_t *w = new uint16_t[str.length() + 1];
				wstr_from_ansi(w, str.c_str());
				delete[] gxt_entries[name];
				gxt_entries[name] = w;
			}
		}
	}

	uint16_t *get_gxt_entry(std::string name)
	{
		auto it = gxt_entries.find(name);
		return it != gxt_entries.end() ? it->second : NULL;
	}

	// the text isn't freed: messages on screen and in the brief may still point to it
	void remove_gxt_entry(std::string name) { gxt_entries.erase(name); }

	void load_gxt_entries_from_text(LPSTR text, uint32_t size, bool remove)
	{
		// read all lines
		std::string line;
		int32_t i = 0;
		while (i < size)
		{
			if (text[i] == '\r' || text[i] == '\n' || i == size - 1)
			{
				if (i == size - 1)
					line += text[i];
				if (line.size() > 3)
				{
					char *str = (char *)line.c_str();
					if (str[0] >= 'A' && str[0] <= 'z')
					{
						char *space = strstr(str, "\x20");
						if (space != NULL && str < space)
						{
							std::string e_name;
							while (str < space)
							{
								e_name += *str;
								str++;
							}
							str++;
							if (line.size() > e_name.size() + 1)
							{
								//utils::log("'%s' '%s'", e_name.c_str(), str);
								if (remove) remove_gxt_entry(e_name);
								else add_gxt_entry(e_name, std::string(str));
							}
						}
					}
					line.clear();
				}
			} else
			{
				line += text[i];
			}
			i++;
		}
	}
}
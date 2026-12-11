#pragma once
#include <functional>
#include <string>

// Android's keyboard in a dialog (Mod Loader's ml.Input, java/input.dex), for typing values in the menu
namespace keyboard
{
	bool init(void *game);
	// kind: 0 text, 1 integer, 2 decimal. done runs on the game thread, from run_results, with what was entered
	void prompt(const std::string &title, const std::string &value, int kind, std::function<void(const std::string &)> done);
	void run_results();		// each frame
}

#pragma once
// Ini files edited in place, as Windows' GetPrivateProfileString and WritePrivateProfileString see them, for the ini
// opcodes and the menu's settings editor. Sections and keys match without case; comments and layout are kept.
#include <string>
#include <vector>
#include <memory>

namespace ini
{
	struct Key
	{
		size_t line;						// index in File::lines
		size_t vpos, vlen;					// the value's place in that line
		std::string section, key;
		// for the editor, from "{a|b|c}", "{0=Off|1=On}" or "{min..max}" in the key's comment (on its line or just above),
		// the convention Mod Loader's and Proper Shaders' editors use
		std::vector<std::pair<std::string, std::string>> options;	// value, label
		double lo = 0, hi = 0;
		bool range = false, real = false;
		bool number = false;				// a 0/1 the comments show takes other numbers too
	};

	struct File
	{
		std::string path;
		std::vector<std::string> lines;
		std::vector<Key> keys;
		bool crlf = false;

		std::string value(const Key &k) const { return lines[k.line].substr(k.vpos, k.vlen); }
		const Key *find(const std::string &section, const std::string &key) const;
		bool get(const std::string &section, const std::string &key, std::string &out) const;	// quotes taken off
		void set(const std::string &section, const std::string &key, const std::string &value);	// adds what's missing
		bool remove_key(const std::string &section, const std::string &key);
		bool remove_section(const std::string &section);
		bool save() const;
		void parse();					// keys from lines
	};

	std::shared_ptr<File> load(const std::string &path);	// NULL if it can't be read
	std::shared_ptr<File> load_or_new(const std::string &path);	// empty if it doesn't exist yet

	// For the editor
	std::string next_value(const Key &k, const std::string &v);	// the value a tap gives, "" if it needs typing
	std::string label(const Key &k, const std::string &v);		// how the value shows
	std::string words(const std::string &key);					// "FastRenderQueue" -> "Fast Render Queue"
	std::string trim(const std::string &s);
}

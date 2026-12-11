#include "ini.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <cctype>
#include <strings.h>

namespace ini
{
	std::string trim(const std::string &s)
	{
		size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
		return a == std::string::npos ? "" : s.substr(a, b - a + 1);
	}

	static bool same(const std::string &a, const std::string &b) { return !strcasecmp(trim(a).c_str(), trim(b).c_str()); }

	// The "{...}" spec of a comment into options or a range; dependency marks like {+Base.X} and {file} are skipped
	static void parse_spec(Key &k, const std::string &comment)
	{
		for (size_t p = comment.find('{'); p != std::string::npos; p = comment.find('{', p + 1))
		{
			size_t e = comment.find('}', p);
			if (e == std::string::npos) return;
			std::string spec = comment.substr(p + 1, e - p - 1);
			if (spec.empty() || spec[0] == '+' || spec == "file") continue;
			size_t d = spec.find("..");
			if (d != std::string::npos && spec.find('|') == std::string::npos)
			{
				// each bound on its own: strtod would read "1..10" as "1." and stop in the middle
				std::string lo = trim(spec.substr(0, d)), hi = trim(spec.substr(d + 2));
				char *e1, *e2;
				double a = strtod(lo.c_str(), &e1), b = strtod(hi.c_str(), &e2);
				if (!lo.empty() && !hi.empty() && !*e1 && !*e2 && b > a) { k.lo = a; k.hi = b; k.range = true; k.real = lo.find('.') != std::string::npos || hi.find('.') != std::string::npos; return; }
				continue;
			}
			if (spec.find('|') == std::string::npos) continue;
			for (size_t s = 0; s <= spec.size(); )
			{
				size_t bar = spec.find('|', s);
				if (bar == std::string::npos) bar = spec.size();
				std::string o = trim(spec.substr(s, bar - s));
				size_t eq = o.find('=');
				if (!o.empty()) k.options.emplace_back(trim(o.substr(0, eq)), eq == std::string::npos ? o : trim(o.substr(eq + 1)));
				s = bar + 1;
			}
			return;
		}
	}

	void File::parse()
	{
		keys.clear();
		std::string section, above;		// above: the comment lines just before a key
		for (size_t i = 0; i < lines.size(); i++)
		{
			const std::string &l = lines[i];
			std::string t = trim(l);
			if (t.empty()) { above.clear(); continue; }
			if (t[0] == ';' || t[0] == '#') { above += t; continue; }
			if (t[0] == '[') { section = t.substr(1, t.find(']') - 1); above.clear(); continue; }
			size_t eq = l.find('=');
			if (eq == std::string::npos) { above.clear(); continue; }
			Key k;
			k.line = i; k.section = trim(section); k.key = trim(l.substr(0, eq));
			size_t cm = l.find(';', eq);
			size_t vs = l.find_first_not_of(" \t", eq + 1), ve = cm == std::string::npos ? l.size() : cm;
			if (vs == std::string::npos || vs > ve) vs = ve;
			while (ve > vs && isspace((unsigned char)l[ve - 1])) ve--;
			k.vpos = vs; k.vlen = ve - vs;
			parse_spec(k, cm == std::string::npos ? "" : l.substr(cm));
			if (k.options.empty() && !k.range) parse_spec(k, above);
			// shortcut: a lone digit 2-9 in the comments ("2 bottom left") marks a number; misses "0 to 10"
			const std::string notes = above + (cm == std::string::npos ? "" : l.substr(cm));
			for (size_t c = 0; c < notes.size() && !k.number; c++)
				k.number = notes[c] >= '2' && notes[c] <= '9' && (c == 0 || (!isalnum((unsigned char)notes[c - 1]) && notes[c - 1] != '.')) &&
						   (c + 1 == notes.size() || (!isalnum((unsigned char)notes[c + 1]) && notes[c + 1] != '.' && notes[c + 1] != '%'));
			above.clear();
			keys.push_back(std::move(k));
		}
	}

	std::shared_ptr<File> load(const std::string &path)
	{
		FILE *f = fopen(path.c_str(), "rb");
		if (!f) return NULL;
		auto file = std::make_shared<File>();
		file->path = path;
		char buf[2048];
		while (fgets(buf, sizeof(buf), f))
		{
			std::string l = buf;
			if (l.size() >= 2 && l[l.size() - 2] == '\r') file->crlf = true;
			while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
			file->lines.push_back(l);
		}
		fclose(f);
		if (!file->lines.empty() && file->lines[0].compare(0, 3, "\xEF\xBB\xBF") == 0) file->lines[0].erase(0, 3);
		file->parse();
		return file;
	}

	std::shared_ptr<File> load_or_new(const std::string &path)
	{
		auto file = load(path);
		if (!file) { file = std::make_shared<File>(); file->path = path; file->crlf = true; }
		return file;
	}

	const Key *File::find(const std::string &section, const std::string &key) const
	{
		for (const Key &k : keys)
			if (same(k.section, section) && same(k.key, key)) return &k;
		return NULL;
	}

	// As Windows reads it: everything after the '=', an inline comment included, quotes taken off
	bool File::get(const std::string &section, const std::string &key, std::string &out) const
	{
		const Key *k = find(section, key);
		if (!k) return false;
		const std::string &l = lines[k->line];
		out = trim(l.substr(l.find('=') + 1));
		if (out.size() >= 2 && (out[0] == '"' || out[0] == '\'') && out.back() == out[0]) out = out.substr(1, out.size() - 2);
		return true;
	}

	void File::set(const std::string &section, const std::string &key, const std::string &value)
	{
		if (const Key *k = find(section, key))
		{
			std::string &l = lines[k->line];
			// only the value changes: the spacing around it and a comment after it stay; an empty value before a comment
			// gets a space to keep them apart
			bool gap = k->vlen == 0 && k->vpos < l.size() && !isspace((unsigned char)l[k->vpos]);
			l = l.substr(0, k->vpos) + value + (gap ? " " : "") + l.substr(k->vpos + k->vlen);
			parse();
			return;
		}
		// the end of the section, before its trailing blank lines; a new section at the end of the file
		size_t at = std::string::npos;
		bool in = false;
		for (size_t i = 0; i < lines.size(); i++)
		{
			std::string t = trim(lines[i]);
			if (!t.empty() && t[0] == '[')
			{
				if (in) break;
				in = same(t.substr(1, t.find(']') - 1), section);
				if (in) at = i + 1;
				continue;
			}
			if (in && !t.empty()) at = i + 1;
		}
		if (at == std::string::npos)
		{
			if (!lines.empty() && !trim(lines.back()).empty()) lines.push_back("");
			lines.push_back("[" + section + "]");
			at = lines.size();
		}
		lines.insert(lines.begin() + at, key + "=" + value);
		parse();
	}

	bool File::remove_key(const std::string &section, const std::string &key)
	{
		const Key *k = find(section, key);
		if (!k) return false;
		lines.erase(lines.begin() + k->line);
		parse();
		return true;
	}

	bool File::remove_section(const std::string &section)
	{
		bool found = false;
		for (size_t i = 0; i < lines.size(); )
		{
			std::string t = trim(lines[i]);
			if (t.empty() || t[0] != '[' || !same(t.substr(1, t.find(']') - 1), section)) { i++; continue; }
			size_t e = i + 1;
			while (e < lines.size() && (trim(lines[e]).empty() || trim(lines[e])[0] != '[')) e++;
			lines.erase(lines.begin() + i, lines.begin() + e);
			found = true;
		}
		if (found) parse();
		return found;
	}

	bool File::save() const
	{
		FILE *f = fopen(path.c_str(), "wb");
		if (!f) return false;
		for (const std::string &l : lines) { fputs(l.c_str(), f); fputs(crlf ? "\r\n" : "\n", f); }
		return fclose(f) == 0;
	}

	std::string next_value(const Key &k, const std::string &v)
	{
		if (!k.options.empty())
		{
			for (size_t i = 0; i < k.options.size(); i++)
				if (!strcasecmp(k.options[i].first.c_str(), v.c_str())) return k.options[(i + 1) % k.options.size()].first;
			return k.options[0].first;
		}
		if (k.range || k.number) return "";		// typed on the keyboard
		if (v == "0") return "1";
		if (v == "1") return "0";
		if (!strcasecmp(v.c_str(), "true")) return "false";
		if (!strcasecmp(v.c_str(), "false")) return "true";
		return "";
	}

	std::string label(const Key &k, const std::string &v)
	{
		for (auto &o : k.options) if (!strcasecmp(o.first.c_str(), v.c_str())) return o.second;
		if (k.options.empty() && !k.range && !k.number && (v == "0" || v == "1")) return v == "1" ? "On" : "Off";
		if (!strcasecmp(v.c_str(), "true")) return "On";
		if (!strcasecmp(v.c_str(), "false")) return "Off";
		return v.size() > 16 ? v.substr(0, 15) + "~" : v;
	}

	std::string words(const std::string &key)
	{
		std::string out;
		for (size_t i = 0; i < key.size(); i++)
		{
			const unsigned char c = key[i], p = i ? key[i - 1] : 0, n = i + 1 < key.size() ? key[i + 1] : 0;
			const bool split = (isupper(c) && (islower(p) || (isupper(p) && islower(n)))) || (isdigit(c) && isalpha(p));
			if (split && !out.empty() && out.back() != ' ') out += ' ';
			out += c == '_' ? ' ' : char(c);
		}
		return out;
	}
}

// CLEO+ List.cpp: int, float and string lists a script holds by handle. An unknown or deleted list handle is
// ignored (its value parameter still read), where CLEO+ would crash; errors go to cleo.log.
#include "plus.h"
#include "../utils.h"
#include <list>
#include <set>

namespace cleo::plus
{
	struct ScriptList
	{
		int type;	// 0 int, 1 float, 2 string
		std::list<int32_t> ints;
		std::list<float> floats;
		std::list<std::string> strings;
	};
	std::set<ScriptList *> lists;

	void ResetLists()
	{
		for (ScriptList *l : lists)
		{
			ForgetHandle(ToHandle(l));
			delete l;
		}
		lists.clear();
	}

	ScriptList *GetList(Thread t, const char *op)
	{
		ScriptList *l = cast<ScriptList *>(FromHandle(uint32_t(GetInt(t))));
		if (lists.count(l)) return l;
		utils::log("CLEO+ %s: not a list", op);
		return NULL;
	}

	template <typename L> typename L::iterator At(L &l, size_t index) { auto it = l.begin(); std::advance(it, index); return it; }

	OpcodeResult CREATE_LIST(Thread t)
	{
		int type = GetInt(t);
		if (type < 0 || type > 2)
		{
			utils::log("CLEO+ CREATE_LIST: unknown type %d", type);
			SetInt(t, 0);
			return OR_CONTINUE;
		}
		ScriptList *l = new ScriptList{ type };
		lists.insert(l);
		SetInt(t, int32_t(ToHandle(l)));
		return OR_CONTINUE;
	}

	OpcodeResult DELETE_LIST(Thread t)
	{
		uint32_t h = uint32_t(GetInt(t));
		ScriptList *l = cast<ScriptList *>(FromHandle(h));
		if (lists.erase(l))
		{
			ForgetHandle(h);
			delete l;
		}
		return OR_CONTINUE;
	}

	OpcodeResult LIST_ADD(Thread t)
	{
		ScriptList *l = GetList(t, "LIST_ADD");
		if (l && l->type == 0) l->ints.push_back(GetInt(t));
		else if (l && l->type == 1) l->floats.push_back(GetFloat(t));
		else SkipParams(t, 1);
		return OR_CONTINUE;
	}

	OpcodeResult LIST_ADD_STRING(Thread t)
	{
		ScriptList *l = GetList(t, "LIST_ADD_STRING");
		char buf[128];
		std::string value = ReadStringPointer(t, buf, sizeof(buf));
		if (l && l->type == 2) l->strings.push_back(value);
		return OR_CONTINUE;
	}

	OpcodeResult LIST_REMOVE_VALUE(Thread t)
	{
		ScriptList *l = GetList(t, "LIST_REMOVE_VALUE");
		if (l && l->type == 0) l->ints.remove(GetInt(t));
		else if (l && l->type == 1) l->floats.remove(GetFloat(t));
		else SkipParams(t, 1);
		return OR_CONTINUE;
	}

	OpcodeResult LIST_REMOVE_STRING_VALUE(Thread t)
	{
		ScriptList *l = GetList(t, "LIST_REMOVE_STRING_VALUE");
		char buf[128];
		std::string value = ReadStringPointer(t, buf, sizeof(buf));
		if (l && l->type == 2) l->strings.remove(value);
		return OR_CONTINUE;
	}

	template <typename L> void EraseAt(L &l, uint32_t index) { if (index < l.size()) l.erase(At(l, index)); }

	OpcodeResult LIST_REMOVE_INDEX(Thread t)
	{
		ScriptList *l = GetList(t, "LIST_REMOVE_INDEX");
		uint32_t index = uint32_t(GetInt(t));
		if (!l) return OR_CONTINUE;
		if (l->type == 0) EraseAt(l->ints, index);
		else if (l->type == 1) EraseAt(l->floats, index);
		else EraseAt(l->strings, index);
		return OR_CONTINUE;
	}

	// [from, to), clamped to the list (CLEO+ doesn't check)
	template <typename L> void EraseRange(L &l, int from, int to)
	{
		from = std::clamp(from, 0, int(l.size()));
		to = std::clamp(to, from, int(l.size()));
		l.erase(At(l, from), At(l, to));
	}

	OpcodeResult LIST_REMOVE_INDEX_RANGE(Thread t)
	{
		ScriptList *l = GetList(t, "LIST_REMOVE_INDEX_RANGE");
		int from = GetInt(t), to = GetInt(t);
		if (!l) return OR_CONTINUE;
		if (l->type == 0) EraseRange(l->ints, from, to);
		else if (l->type == 1) EraseRange(l->floats, from, to);
		else EraseRange(l->strings, from, to);
		return OR_CONTINUE;
	}

	OpcodeResult GET_LIST_SIZE(Thread t)
	{
		ScriptList *l = GetList(t, "GET_LIST_SIZE");
		SetInt(t, !l ? 0 : l->type == 0 ? int32_t(l->ints.size()) : l->type == 1 ? int32_t(l->floats.size()) : int32_t(l->strings.size()));
		return OR_CONTINUE;
	}

	OpcodeResult GET_LIST_VALUE_BY_INDEX(Thread t)
	{
		ScriptList *l = GetList(t, "GET_LIST_VALUE_BY_INDEX");
		uint32_t index = uint32_t(GetInt(t));
		if (l && l->type == 0 && index < l->ints.size()) SetInt(t, *At(l->ints, index));
		else if (l && l->type == 1 && index < l->floats.size()) SetFloat(t, *At(l->floats, index));
		else SetInt(t, 0);
		return OR_CONTINUE;
	}

	OpcodeResult GET_LIST_STRING_VALUE_BY_INDEX(Thread t)
	{
		ScriptList *l = GetList(t, "GET_LIST_STRING_VALUE_BY_INDEX");
		uint32_t index = uint32_t(GetInt(t));
		WriteString(t, l && l->type == 2 && index < l->strings.size() ? At(l->strings, index)->c_str() : "");
		return OR_CONTINUE;
	}

	template <typename L, typename V> void ReplaceAt(L &l, uint32_t index, V value) { if (index < l.size()) *At(l, index) = value; }
	template <typename L, typename V> void InsertAt(L &l, uint32_t index, V value) { if (index < l.size()) l.insert(At(l, index), value); }

	OpcodeResult REPLACE_LIST_VALUE_BY_INDEX(Thread t)
	{
		ScriptList *l = GetList(t, "REPLACE_LIST_VALUE_BY_INDEX");
		uint32_t index = uint32_t(GetInt(t));
		if (l && l->type == 0) ReplaceAt(l->ints, index, GetInt(t));
		else if (l && l->type == 1) ReplaceAt(l->floats, index, GetFloat(t));
		else SkipParams(t, 1);
		return OR_CONTINUE;
	}

	OpcodeResult REPLACE_LIST_STRING_VALUE_BY_INDEX(Thread t)
	{
		ScriptList *l = GetList(t, "REPLACE_LIST_STRING_VALUE_BY_INDEX");
		uint32_t index = uint32_t(GetInt(t));
		char buf[128];
		std::string value = ReadStringPointer(t, buf, sizeof(buf));
		if (l && l->type == 2) ReplaceAt(l->strings, index, value);
		return OR_CONTINUE;
	}

	// before the index; as in CLEO+, not past the end
	OpcodeResult INSERT_LIST_VALUE_BY_INDEX(Thread t)
	{
		ScriptList *l = GetList(t, "INSERT_LIST_VALUE_BY_INDEX");
		uint32_t index = uint32_t(GetInt(t));
		if (l && l->type == 0) InsertAt(l->ints, index, GetInt(t));
		else if (l && l->type == 1) InsertAt(l->floats, index, GetFloat(t));
		else SkipParams(t, 1);
		return OR_CONTINUE;
	}

	OpcodeResult INSERT_LIST_STRING_VALUE_BY_INDEX(Thread t)
	{
		ScriptList *l = GetList(t, "INSERT_LIST_STRING_VALUE_BY_INDEX");
		uint32_t index = uint32_t(GetInt(t));
		char buf[128];
		std::string value = ReadStringPointer(t, buf, sizeof(buf));
		if (l && l->type == 2) InsertAt(l->strings, index, value);
		return OR_CONTINUE;
	}

	OpcodeResult RESET_LIST(Thread t)
	{
		if (ScriptList *l = GetList(t, "RESET_LIST")) { l->ints.clear(); l->floats.clear(); l->strings.clear(); }
		return OR_CONTINUE;
	}

	OpcodeResult REVERSE_LIST(Thread t)
	{
		if (ScriptList *l = GetList(t, "REVERSE_LIST")) { l->ints.reverse(); l->floats.reverse(); l->strings.reverse(); }
		return OR_CONTINUE;
	}

	bool RegisterList()
	{
		const struct { uint16_t op; Handler h; } ops[] = {
			{ 0x0E72, CREATE_LIST }, { 0x0E73, DELETE_LIST }, { 0x0E74, LIST_ADD }, { 0x0E7B, LIST_ADD_STRING },
			{ 0x0E75, LIST_REMOVE_VALUE }, { 0x0E7C, LIST_REMOVE_STRING_VALUE }, { 0x0E76, LIST_REMOVE_INDEX },
			{ 0x0E7D, LIST_REMOVE_INDEX_RANGE }, { 0x0E77, GET_LIST_SIZE }, { 0x0E78, GET_LIST_VALUE_BY_INDEX },
			{ 0x0E7A, GET_LIST_STRING_VALUE_BY_INDEX }, { 0x0F06, REPLACE_LIST_VALUE_BY_INDEX },
			{ 0x0F07, REPLACE_LIST_STRING_VALUE_BY_INDEX }, { 0x0F08, INSERT_LIST_VALUE_BY_INDEX },
			{ 0x0F09, INSERT_LIST_STRING_VALUE_BY_INDEX }, { 0x0E79, RESET_LIST }, { 0x0E7E, REVERSE_LIST } };
		for (auto &o : ops) RegisterOpcode(o.op, o.h);
		return true;
	}
}

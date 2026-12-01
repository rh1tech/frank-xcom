#pragma once
/*
 * Copyright 2010-2016 OpenXcom Developers.
 *
 * This file is part of OpenXcom.
 *
 * OpenXcom is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * OpenXcom is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *e
 * You should have received a copy of the GNU General Public License
 * along with OpenXcom.  If not, see <http://www.gnu.org/licenses/>.
 */
#include <map>
#include <vector>
#include <string>
#include "LocalizedText.h"
#include "../Savegame/Soldier.h"

namespace OpenXcom
{
enum TextDirection { DIRECTION_LTR, DIRECTION_RTL };
enum TextWrapping { WRAP_AUTO, WRAP_WORDS, WRAP_LETTERS };

class TextList;
class ExtraStrings;
class LanguagePlurality;

#ifdef FRANK_XCOM
/**
 * frank-xcom: the strings of a language packed in one buffer, sorted by ID
 * (a std::map of std::strings spent some 120 bytes on each of ~2000 strings
 * besides the text). What Language uses of std::map<std::string,
 * LocalizedText>: strings are set while it loads, then looked up; the first
 * lookup after a change packs them.
 */
class FrankStringTable
{
	mutable std::map<std::string, std::string> _pending;          // set since the last packing
	mutable std::string _chars;                                   // ID NUL text NUL, ...
	mutable std::vector<std::pair<unsigned, unsigned> > _index;   // ID, text offsets, sorted by ID
	void pack() const;
	int search(const std::string &id) const;
public:
	struct value_type
	{
		std::string first;
		LocalizedText second;
	};
	class const_iterator
	{
		const FrankStringTable *_t;
		size_t _i;
		mutable value_type _v;
	public:
		const_iterator(const FrankStringTable *t, size_t i) : _t(t), _i(i) {}
		const value_type *operator->() const;
		const_iterator &operator++() { ++_i; return *this; }
		bool operator==(const const_iterator &o) const { return _i == o._i; }
		bool operator!=(const const_iterator &o) const { return _i != o._i; }
	};
	std::string &operator[](const std::string &id) { return _pending[id]; }
	const_iterator find(const std::string &id) const;
	const_iterator begin() const { pack(); return const_iterator(this, 0); }
	const_iterator end() const { pack(); return const_iterator(this, _index.size()); }
};
typedef FrankStringTable LanguageStrings;
#else
typedef std::map<std::string, LocalizedText> LanguageStrings;
#endif

/**
 * Contains strings used throughout the game for localization.
 * Languages are just a set of strings identified by an ID string.
 */
class Language
{
private:
	LanguageStrings _strings;
	LanguagePlurality *_handler;
	TextDirection _direction;
	TextWrapping _wrap;

	static std::map<std::string, std::string> _names;
	static std::vector<std::string> _rtl, _cjk;

	/// Parses a text string loaded from an external file.
	std::string loadString(const std::string &s) const;
	/// Loads the language from a YAML file.
	void load(const std::string &filename);
public:
	/// Creates a blank language.
	Language();
	/// Cleans up the language.
	~Language();
	/// Gets list of languages in the data directory.
	static void getList(std::vector<std::string> &files, std::vector<std::string> &names);
	/// Checks if a language is in the supported name list.
	static bool isSupported(const std::string& lang) { return _names.find(lang) != _names.end(); }
	/// Loads the language from an external file.
	void loadFile(const std::string &filename);
	/// Loads the language from a ruleset file.
	void loadRule(const std::map<std::string, ExtraStrings*> &extraStrings, const std::string &id);
	/// Outputs the language to a HTML file.
	void toHtml(const std::string &filename) const;
	/// Get a localized text.
	LocalizedText getString(const std::string &id) const;
	/// Get a quantity-depended localized text.
	LocalizedText getString(const std::string &id, unsigned n) const;
	/// Get a gender-depended localized text.
	LocalizedText getString(const std::string &id, SoldierGender gender) const;
	/// Gets the direction of text in this language.
	TextDirection getTextDirection() const;
	/// Gets the wrapping of text in this language.
	TextWrapping getTextWrapping() const;
};

}

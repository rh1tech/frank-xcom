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
 *
 * You should have received a copy of the GNU General Public License
 * along with OpenXcom.  If not, see <http://www.gnu.org/licenses/>.
 */
#include <string>
#include <vector>
#include "../Savegame/Soldier.h"

namespace OpenXcom
{

/**
 * Pool of soldier names to generate random names.
 * Each pool contains a set of first names (male or female) and last names.
 * The first names define the soldier's gender, and are randomly associated
 * with a last name.
 */
#ifdef FRANK_XCOM
/**
 * frank-xcom: a list of names in one buffer (34 pools of hundreds of names
 * were half a megabyte as separate strings); what SoldierNamePool uses of
 * std::vector<std::string>.
 */
class FrankNames
{
	std::string _chars;            // the names, each ended by a NUL
	std::vector<unsigned> _starts;
public:
	void push_back(const std::string &name) { _starts.push_back(_chars.size()); _chars += name; _chars += '\0'; }
	bool empty() const { return _starts.empty(); }
	size_t size() const { return _starts.size(); }
	std::string operator[](size_t i) const { return std::string(_chars.c_str() + _starts[i]); }
	void shrink() { _chars.shrink_to_fit(); _starts.shrink_to_fit(); }
};
#endif

class SoldierNamePool
{
private:
#ifdef FRANK_XCOM
	FrankNames _maleFirst, _femaleFirst, _maleLast, _femaleLast;
#else
	std::vector<std::string> _maleFirst, _femaleFirst, _maleLast, _femaleLast;
#endif
	std::vector<int> _lookWeights;
	int _totalWeight, _femaleFrequency;
public:
	/// Creates a blank pool.
	SoldierNamePool();
	/// Cleans up the pool.
	~SoldierNamePool();
	/// Loads the pool from YAML.
	void load(const std::string &filename);
	/// Generates a new name from the pool.
	std::string genName(SoldierGender *gender, int femaleFrequency) const;
	/// Generates an int representing the index of the soldier's look, when passed the maximum index value.
	size_t genLook(size_t numLooks);
};

}

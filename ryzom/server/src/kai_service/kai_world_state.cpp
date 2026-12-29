// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  bierdosenhalter
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License as
// published by the Free Software Foundation, either version 3 of the
// License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Affero General Public License for more details.
//
// You should have received a copy of the GNU Affero General Public License
// along with this program.  If not, see <http://www.gnu.org/licenses/>.

#include "stdpch.h"

#include "kai_world_state.h"

#include "ai_script_data_manager.h"

#include <cstdlib>

using namespace std;

const char *const CKaiWorldState::FLAG_SET = "kai";

// Flag values are plain numbers: setFlag and the dataSetVar native write
// floats, and text written by other code is untrusted. strtod consumes the
// whole string (apart from surrounding blanks) or the flag reads as unset.
static bool parseFlagValue(const string &text, float &value)
{
	const char *begin = text.c_str();
	char *end = NULL;
	const double parsed = strtod(begin, &end);
	if (end == begin)
		return false;
	while (*end == ' ' || *end == '\t')
		++end;
	value = (float)parsed;
	return *end == '\0';
}

CKaiWorldState &CKaiWorldState::instance()
{
	static CKaiWorldState worldState;
	return worldState;
}

CKaiWorldState::CKaiWorldState()
	: _DataManager(NULL)
{
}

CKaiWorldState::CKaiWorldState(CAIScriptDataManager *dataManager)
	: _DataManager(dataManager)
{
}

CAIScriptDataManager *CKaiWorldState::manager() const
{
	if (_DataManager)
		return _DataManager;
	return CAIScriptDataManager::getInstance();
}

bool CKaiWorldState::isFlagSet(const string &flagName) const
{
	if (!KAI_SCHEDULE::validFlagName(flagName))
		return false;
	float value = 0.0f;
	if (!parseFlagValue(manager()->getVar_s(string(FLAG_SET) + ":" + flagName), value))
		return false;
	return value > 0.0f;
}

bool CKaiWorldState::setFlag(const string &flagName, float value)
{
	if (!KAI_SCHEDULE::validFlagName(flagName))
	{
		nlwarning("KAI world state: invalid flag name '%s'", flagName.c_str());
		return false;
	}
	manager()->setVar(string(FLAG_SET) + ":" + flagName, value);
	nlinfo("KAI world state: flag '%s' set to %g", flagName.c_str(), (double)value);
	return true;
}

bool CKaiWorldState::clearFlag(const string &flagName)
{
	if (!KAI_SCHEDULE::validFlagName(flagName))
	{
		nlwarning("KAI world state: invalid flag name '%s'", flagName.c_str());
		return false;
	}
	manager()->deleteVar(string(FLAG_SET) + ":" + flagName);
	nlinfo("KAI world state: flag '%s' cleared", flagName.c_str());
	return true;
}

float CKaiWorldState::flagValue(const string &flagName) const
{
	if (!KAI_SCHEDULE::validFlagName(flagName))
		return 0.0f;
	float value = 0.0f;
	if (!parseFlagValue(manager()->getVar_s(string(FLAG_SET) + ":" + flagName), value))
		return 0.0f;
	return value;
}

void CKaiWorldState::listFlags(vector<pair<string, string> > &flags) const
{
	flags.clear();
	const TVariableSets &sets = manager()->getPersistentVariables().getVariableSet();
	TVariableSets::const_iterator itSet = sets.find(string(FLAG_SET));
	if (itSet == sets.end())
		return;
	const TVariables &vars = itSet->second.Variables;
	for (TVariables::const_iterator itVar = vars.begin(); itVar != vars.end(); ++itVar)
		flags.push_back(make_pair(itVar->first, itVar->second));
}

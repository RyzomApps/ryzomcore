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

#include "kai_outfit.h"

using namespace std;
using namespace NLMISC;

namespace
{
	// Resolved `offduty` sheet names, one entry per name (the script count is
	// small). An unknown name keeps its Unknown entry so it warns once per
	// name instead of once per slot change.
	map<string, CSheetId> OffDutySheets;

	// Resolved `swim` sheet names (NPC-213), same warning-once rule.
	map<string, CSheetId> SwimSheets;

	// NPC-244: script look names are bare look sheet names (`fyhc2`), but the
	// sheet_id.bin keys carry the type suffix (`fyhc2.creature`). Resolving the
	// bare name resolved to Unknown and silently disabled the outfit swap.
	CSheetId resolveLookSheet(const string &name)
	{
		return CSheetId(name, "creature");
	}
}

namespace KAI_OUTFIT
{

bool resolveOffDutySheet(const string &name, CSheetId &sheet)
{
	map<string, CSheetId>::const_iterator it = OffDutySheets.find(name);
	if (it != OffDutySheets.end())
	{
		sheet = it->second;
		return sheet != CSheetId::Unknown;
	}
	const CSheetId resolved = resolveLookSheet(name);
	if (resolved == CSheetId::Unknown)
		nlwarning("KAI outfit: offduty sheet '%s' is not a known sheet; outfit swap off for it",
			name.c_str());
	OffDutySheets[name] = resolved;
	sheet = resolved;
	return resolved != CSheetId::Unknown;
}

bool resolveSwimSheet(const string &name, CSheetId &sheet)
{
	map<string, CSheetId>::const_iterator it = SwimSheets.find(name);
	if (it != SwimSheets.end())
	{
		sheet = it->second;
		return sheet != CSheetId::Unknown;
	}
	const CSheetId resolved = resolveLookSheet(name);
	if (resolved == CSheetId::Unknown)
		nlwarning("KAI outfit: swim sheet '%s' is not a known sheet; swim outfit off for it",
			name.c_str());
	SwimSheets[name] = resolved;
	sheet = resolved;
	return resolved != CSheetId::Unknown;
}

} // namespace KAI_OUTFIT

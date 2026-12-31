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

// Duty outfit swaps (NPC-186): a guard with an `offduty <look sheet>` property
// in its npc block wears that look in its free-time routine slots and its
// armor look in work slots, gaps and fights. Visual only: the swap writes the
// client look sheet mirror property in place (see kai_outfit.h). Off by
// default, so guard behavior is exactly as before this CVar.
CVariable<bool> KaiGuardOutfitEnabled("kai", "KaiGuardOutfitEnabled",
	"KAI: guards swap to their offduty look sheet in free-time routine slots (NPC-186).",
	false, 0, true);

namespace
{
	// Resolved `offduty` sheet names, one entry per name (the script count is
	// small). An unknown name keeps its Unknown entry so it warns once per
	// name instead of once per slot change.
	map<string, CSheetId> OffDutySheets;
}

namespace KAI_OUTFIT
{

bool guardOutfitEnabled()
{
	return KaiGuardOutfitEnabled.get();
}

bool resolveOffDutySheet(const string &name, CSheetId &sheet)
{
	map<string, CSheetId>::const_iterator it = OffDutySheets.find(name);
	if (it != OffDutySheets.end())
	{
		sheet = it->second;
		return sheet != CSheetId::Unknown;
	}
	const CSheetId resolved(name);
	if (resolved == CSheetId::Unknown)
		nlwarning("KAI outfit: offduty sheet '%s' is not a known sheet; outfit swap off for it",
			name.c_str());
	OffDutySheets[name] = resolved;
	sheet = resolved;
	return resolved != CSheetId::Unknown;
}

} // namespace KAI_OUTFIT

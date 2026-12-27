// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  Jan BOON (Kaetemi) <jan.boon@kaetemi.be>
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
#include "kai_update_class.h"

using namespace std;
using namespace NLMISC;

// kai_update_class CVars (cfg channel: read at service init). Masks are
// 2^n-1 for an update period of 2^n ticks; 0 means: update every tick,
// which is the legacy cadence of every NPC group.
CVariable<bool> KaiUpdateClassEnabled("kai_update_class", "KaiUpdateClassEnabled",
	"Enable KAI NPC group update priority classes (NPC-51/NPC-57). Off: every NPC group stays a candidate on every manager tick, as before.",
	false, 0, true);
CVariable<bool> LogKaiUpdateClasses("kai_update_class", "LogKaiUpdateClasses",
	"Log NPC group update class transitions (alias, class, new and old mask).",
	false, 0, true);
CVariable<uint32> KaiUpdateClassFightMask("kai_update_class", "KaiUpdateClassFightMask",
	"NPC groups in fight. Mask 2^n-1: update every 2^n ticks. 0: every tick (default, legacy cadence), 1: every 2nd tick, 3: every 4th tick.",
	0, 0, true);
CVariable<uint32> KaiUpdateClassVisibleMask("kai_update_class", "KaiUpdateClassVisibleMask",
	"NPC groups visible to a player, not in fight. Mask 2^n-1: update every 2^n ticks. 0: every tick (default, legacy cadence), 3: every 4th tick.",
	0, 0, true);
CVariable<uint32> KaiUpdateClassFarMask("kai_update_class", "KaiUpdateClassFarMask",
	"NPC groups with no player nearby, not in fight. Mask 2^n-1: update every 2^n ticks. 0: every tick (default, legacy cadence), 15: every 16th tick, 31: every 32nd tick.",
	0, 0, true);

bool CKaiUpdateClass::isEnabled()
{
	return KaiUpdateClassEnabled;
}

uint32 CKaiUpdateClass::getMask(EClass cls)
{
	if (!KaiUpdateClassEnabled)
		return 0;
	switch (cls)
	{
	case Fight:
		return KaiUpdateClassFightMask;
	case Visible:
		return KaiUpdateClassVisibleMask;
	case Far:
		return KaiUpdateClassFarMask;
	default:
		// Unknown class: keep the legacy cadence.
		return 0;
	}
}

const char* CKaiUpdateClass::className(EClass cls)
{
	switch (cls)
	{
	case Fight:
		return "fight";
	case Visible:
		return "visible";
	case Far:
		return "far";
	default:
		return "invalid";
	}
}

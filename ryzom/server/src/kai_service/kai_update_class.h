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

#ifndef KAI_UPDATE_CLASS_H
#define KAI_UPDATE_CLASS_H

#include "nel/misc/types_nl.h"
#include "nel/misc/variable.h"

// kai_update_class CVars (cfg channel, read at service init).
extern NLMISC::CVariable<bool> KaiUpdateClassEnabled;
extern NLMISC::CVariable<bool> LogKaiUpdateClasses;
extern NLMISC::CVariable<uint32> KaiUpdateClassFightMask;
extern NLMISC::CVariable<uint32> KaiUpdateClassVisibleMask;
extern NLMISC::CVariable<uint32> KaiUpdateClassFarMask;

/*
 * KAI NPC group update priority classes (NPC-51 / NPC-57)
 *
 * CManager::update() (ai_mgr.cpp) walks the spawned groups of a manager and
 * skips a group while ((groupIndex + gameCycle()) & getUpdatePriority()) !=
 * 0. CSpawnGroup::getUpdatePriority() returns 0, so every NPC group was a
 * candidate on every tick; only the fauna groups of the same manager used
 * the mask (ai_grp_fauna.h). A mask is 2^n-1 for a period of 2^n ticks:
 * 0 every tick, 1 every 2nd tick, 3 every 4th, 15 every 16th, 31 every
 * 32nd.
 *
 * CKaiUpdateClass sorts each NPC group into one of three classes, from the
 * state the group update already knows:
 *
 * - Fight  : the group behaviour profile is a fight profile, or the group
 *   has aggro or a return-aggro hit place.
 * - Visible: no fight, and at least one alive bot of the group has players
 *   around (_GroupInVision, NPC-50).
 * - Far    : no fight, no player nearby.
 *
 * Fight keeps the smallest mask, Far the largest. All three masks default to
 * 0, so with the feature on or off an untuned shard updates every NPC group
 * every tick, exactly as before (ADR 020 feature flag). Suggested tuning for
 * a shard: fight 1 (every 2nd tick), visible 3 (every 4th tick), far 15
 * (every 16th tick).
 *
 * A group is classified at the end of its own update(), so a class change
 * takes effect on the next manager tick. A Far group therefore reacts to an
 * approaching player or to an attack with the throttle latency of the far
 * mask: with far mask 15 that is at most 15 ticks (about 1.2 s at 12 Hz),
 * which is the same latency the fauna groups of this manager already accept.
 * AISStat::GrpFastUpdCtr and GrpSlowUpdCtr (ai_mgr.cpp) count the mask 1 and
 * mask 31 visits, so the effect of the tuning shows up in the tick stats.
 */
class CKaiUpdateClass
{
public:
	enum EClass
	{
		Fight = 0,
		Visible,
		Far,
		Count,
	};

	// True when the class system is enabled (KaiUpdateClassEnabled).
	static bool isEnabled();

	// Update priority mask of a class, 0: update every tick.
	// Returns 0 for an unknown class and when the feature is off.
	static uint32 getMask(EClass cls);

	// Class name, for the transition log.
	static const char* className(EClass cls);
};

#endif

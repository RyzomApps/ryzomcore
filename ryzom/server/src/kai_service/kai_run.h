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

#ifndef KAI_RUN_H
#define KAI_RUN_H

#include "nel/misc/types_nl.h"

/*
 * KAI run boosting (NPC-185)
 * ==========================
 *
 * KAI movement profiles read the group profile parameter `running` (the same
 * parameter the primitive and the engine fight profiles use). A group that
 * already carries `running` from its source data keeps it: the tracker only
 * owns the parameter when KAI added it itself.
 *
 * One tracker lives per KAI binding. Several urgent reasons may overlap
 * (a civilian fleeing through a fight, a guard responding and then engaged
 * itself). The parameter is added once, when the first reason starts and no
 * `running` is present already; it is removed once, when the last owned
 * reason ends and the group is no longer in a fight.
 *
 * When the last reason ends during a fight the stop is deferred so the
 * engine fight profile can finish with run speed; the integrator flushes the
 * pending stop on group_attack_end. Ordinary patrols, routines, social walks,
 * handovers and wandering never acquire a reason, so they stay walking.
 *
 * This module is pure state: no groups, profiles, messages or timers.
 */

namespace KAI_RUN
{
	enum EKaiRunReason : uint8
	{
		KAI_RUN_REASON_NONE = 0,
		KAI_RUN_REASON_DANGER_FLEE = 1 << 0,     // civilian danger flee to refuge
		KAI_RUN_REASON_GUARD_RESPONSE = 1 << 1,  // guard responding to a nearby fight
		KAI_RUN_REASON_GUARD_FIGHT = 1 << 2      // guard engaged in its own fight
	};

	enum EKaiRunAction : uint8
	{
		KAI_RUN_ACTION_NONE = 0,
		KAI_RUN_ACTION_ADD,    // add `running` to the group and persistent group
		KAI_RUN_ACTION_REMOVE, // remove the KAI-owned `running`
		KAI_RUN_ACTION_DEFER   // owned stop deferred until the fight ends
	};

	class CKaiRunState
	{
	public:
		CKaiRunState();

		/// Start a reason. alreadyRunning is true when the spawn or persistent
		/// group already has `running` (source data, engine fight profile, a
		/// previous KAI boost). Returns ADD only when KAI has to add the
		/// parameter; NONE when the reason is already active, the parameter
		/// already exists or KAI already owns it.
		EKaiRunAction begin(EKaiRunReason reason, bool alreadyRunning);

		/// End a reason. Returns REMOVE when KAI owned the parameter and this
		/// was the last active reason, DEFER when the group is still in a
		/// fight, NONE otherwise (other reasons remain or the source owned it).
		EKaiRunAction end(EKaiRunReason reason, bool inFight);

		/// Finish a deferred stop after the fight ends.
		EKaiRunAction flush();

		/// Drop all state (despawn, release, respawn). Returns REMOVE when a
		/// KAI-owned parameter has to be removed immediately.
		EKaiRunAction reset();

		bool active() const { return _Reasons != 0; }
		bool ownsParameter() const { return _Owned; }
		bool stopPending() const { return _RemovePending; }
		uint8 reasons() const { return _Reasons; }

	private:
		uint8 _Reasons;      // active reason bits
		bool _Owned;         // KAI added `running` and has to remove it
		bool _RemovePending; // owned stop deferred until a fight ends
	};

} // namespace KAI_RUN

#endif // KAI_RUN_H

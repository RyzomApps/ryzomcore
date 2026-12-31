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

#ifndef KAI_GUARD_POST_H
#define KAI_GUARD_POST_H

#include "nel/misc/types_nl.h"

#include "kai_schedule.h"

#include <map>

/*
 * KAI guard post fight handling (NPC-64)
 * ======================================
 *
 * A guard NPC stands at its post (the work slot of its routine, anchored by
 * the NPC-48 role rules). When a fight starts the engine combat takes over:
 * the guard leaves the post to fight. While engaged, routine slot boundaries
 * do nothing; the spot at the post stays released into its retention grace
 * (NPC-66). When the attack ends (group_attack_end) the guard returns to the
 * nearest valid slot for the fight-end minute: that is the duty slot at the
 * post while the work slot is still running, otherwise whatever slot the
 * clock holds then (or none, during a gap), and re-claims its spot.
 *
 * This layer holds only the engaged flag per guard; the slot, spot and lease
 * live in the routine controller (NPC-43). The integrator (script runtime,
 * NPC-74) calls fightBegin on `bot_begin_fight` / `group_under_attack`,
 * fightEnd on `group_attack_end` and despawn on `group_despawned`, and passes
 * schedule boundaries through onBoundary.
 */

namespace KAI_GUARD_POST
{

	class CKaiGuardPosts
	{
	public:
		/// Attach or replace a guard (the controller must stay alive, it is
		/// the runtime binding's controller).
		void registerGuard(uint32 alias, KAI_SCHEDULE::CKaiRoutineController *controller);

		/// Detach a guard; does not stop its controller (despawn goes through
		/// despawn() before the binding is dropped).
		void unregisterGuard(uint32 alias);

		bool isRegistered(uint32 alias) const;
		size_t registeredCount() const { return _Guards.size(); }

		/// True while the guard is engaged in a fight.
		bool inFight(uint32 alias) const;

		/// bot_begin_fight / group_under_attack at nowTick: leave the post
		/// (interrupt the routine, spot released into retention grace).
		/// Returns the controller event (INTERRUPTED, or NONE when the guard
		/// was in a gap - the engine fight still takes over, the flag is set).
		/// A second fight event while engaged is a no-op (NONE).
		KAI_SCHEDULE::CKaiRoutineController::EEvent fightBegin(uint32 alias, uint64 nowTick);

		/// group_attack_end at nowTick: return to the nearest valid slot for
		/// minuteOfDay (the duty slot at the post while it is running) and
		/// re-claim its spot. NONE when the guard is not engaged; otherwise the
		/// resume event (RESUMED, also when the clock is in a gap: then no slot
		/// is entered and no spot held).
		KAI_SCHEDULE::CKaiRoutineController::EEvent fightEnd(uint32 alias, uint16 minuteOfDay, uint8 dayType, uint64 nowTick);

		/// Schedule boundary: nothing while engaged; otherwise the controller
		/// enters the new slot. NONE for an unknown alias.
		KAI_SCHEDULE::CKaiRoutineController::EEvent onBoundary(uint32 alias, uint16 minuteOfDay, uint8 dayType, uint64 nowTick);

		/// group_despawned at nowTick: stop the routine (spot released into
		/// grace), clear the engaged flag. The registration stays until the
		/// binding is unregistered.
		KAI_SCHEDULE::CKaiRoutineController::EEvent despawn(uint32 alias, uint64 nowTick);

	private:
		struct SGuard
		{
			KAI_SCHEDULE::CKaiRoutineController *Controller;
			bool InFight;
		};
		std::map<uint32, SGuard> _Guards;
	};

} // namespace KAI_GUARD_POST

#endif // KAI_GUARD_POST_H

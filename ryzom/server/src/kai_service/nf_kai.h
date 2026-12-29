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

#ifndef KAI_NF_KAI_H
#define KAI_NF_KAI_H

#include "nel/misc/types_nl.h"

#include "kai_schedule.h"
#include "kai_ambient.h"
#include "kai_roles.h"

/*
 * NPC-93: read-only views on what the routine layer decided, behind the KAI
 * script natives of nf_kai.cpp (doc/kai_script_format.md section 6.5). The
 * helpers are pure: they take the controller or runner and the Ryzom clock
 * tick the native hands them, so tests can drive them without a state
 * instance. They store nothing.
 */
namespace KAI_NF
{
	/// Name of the routine activity of the current slot ("work", "eat",
	/// "chat", "wander", "look", "sleep"); empty outside a slot and on a
	/// stay fallback (the NPC keeps its position, no row to run).
	inline std::string kaiActivityValue(const KAI_SCHEDULE::CKaiRoutineController &controller)
	{
		if (!controller.hasSlot() || controller.slot().Row == NULL)
			return std::string();
		return std::string(KAI_SCHEDULE::activityName(controller.slot().Row->Activity));
	}

	/// Ticks to the end of the current slot, in schedule-layer ticks
	/// (KAI_TICKS_PER_MINUTE = 30 per Ryzom minute); 0 outside a slot. The
	/// window is the table's (from, to): a jittered boundary shifts the real
	/// transition, the count stays against the table's to.
	inline uint64 kaiSlotRemainingValue(const KAI_SCHEDULE::CKaiRoutineController &controller, uint64 nowRyzomTick)
	{
		if (!controller.hasSlot())
			return 0;
		const KAI_SCHEDULE::SKaiRoutineSlot &slot = controller.slot();
		const uint16 minuteOfDay = KAI_SCHEDULE::ryzomMinuteOfTick(nowRyzomTick);
		if (minuteOfDay >= slot.To)
			return 0;
		return (uint64)(slot.To - minuteOfDay) * KAI_SCHEDULE::KAI_TICKS_PER_MINUTE;
	}

	/// True when the NPC is neither in a slot nor interrupted: the routine
	/// has no row to run right now (day gap, or the slot variants lost
	/// their daily rolls for this NPC).
	inline bool kaiIsInGapValue(const KAI_SCHEDULE::CKaiRoutineController &controller)
	{
		return !controller.hasSlot() && !controller.isInterrupted();
	}

	/// True while a higher-priority activity (combat, dialogue) holds the NPC:
	/// the slot is gone, but this is not a gap.
	inline bool kaiIsInterruptedValue(const KAI_SCHEDULE::CKaiRoutineController &controller)
	{
		return controller.isInterrupted();
	}

	/// Day type the routine layer applies to a Ryzom day: "festival" on the
	/// festival weekday of the Ryzom week, "workday" on all other days.
	inline std::string kaiDayTypeValue(uint32 ryzomDay)
	{
		return std::string(KAI_SCHEDULE::kaiDayTypeFromRyzomDay(ryzomDay) == KAI_SCHEDULE::KAI_DAY_FESTIVAL ? "festival" : "workday");
	}

	/// Season of a Ryzom day in the KAI convention (kai_ambient.h):
	/// KAI_AMB_SPRING..KAI_AMB_WINTER = 1..4, seasons of
	/// KAI_AMBIENT_SEASON_LENGTH_DAYS days, day 0 is spring. Same day count
	/// the ambient pool filters on, not the shard season data.
	inline uint8 kaiSeasonValue(uint32 ryzomDay)
	{
		return KAI_AMBIENT::seasonOfRyzomDay(ryzomDay);
	}

	/// Routine role of the NPC: "npc", "merchant", "guard", "giver" or
	/// "trainer" (the `role` property of the group, see kai_roles.h).
	inline std::string kaiRoleValue(const KAI_SCHEDULE::CKaiRoutineController &controller)
	{
		return std::string(KAI_ROLES::roleName(controller.role()));
	}

	/// True while the scheduling district the NPC is registered in is
	/// backstage (NPC-69); an NPC without a district is never backstage.
	inline bool kaiIsBackstageValue(const KAI_SCHEDULE::CKaiScheduleRunner &runner, uint32 alias)
	{
		return runner.isDistrictBackstage(runner.districtOf(alias));
	}
}

#endif // KAI_NF_KAI_H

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

#ifndef KAI_OUTFIT_H
#define KAI_OUTFIT_H

#include "nel/misc/types_nl.h"
#include "nel/misc/sheet_id.h"

#include "kai_schedule.h"

#include <string>

/*
 * KAI guard duty outfit swaps (NPC-186)
 * ======================================
 *
 * A guard (or the guard chief, role giver) with an `offduty <look sheet>`
 * property in its npc block wears its heavy armor look (the client look sheet
 * of its spawn, the botsheet default when the primitive sets none) on duty and
 * the light-armor off-duty look in its free-time routine slots. The swap is
 * visual only: it writes the client look sheet
 * property through the mirror (CMirrors::initSheet), which the client takes
 * as an in-place entity look update. The server combat sheet lives in a
 * separate mirror property (DSPropertySHEET_SERVER, set by initSheetServer at
 * spawn), so combat behaviour, stats and looting never see the swap, and the
 * bot's own _ServerSheet/_ClientSheet stay untouched: no despawn/respawn, no
 * repop, no equipment change.
 *
 * Duty and leisure follow the real routine slot, like the NPC-184 ambient
 * gate: the work slot is duty (watch, post or, for a registered patrol, the
 * route slots KAI_PATROL::isPatrolDutySlot matches), every other slot
 * (eat, chat, wander, look, sleep) is leisure, a slotless gap and any fight
 * are duty. The look data carries its own gear: the heavy armor look sheets
 * render armor and helmet, the light-armor look sheets (the fyros `fyhc*` /
 * `fyfc*` civil01 shape family) render the light armor without a helmet.
 *
 * The look sheet resolution lives in kai_outfit.cpp, the mirror
 * writes next to the meal outfit helper in kai_script_runtime.cpp; the gate
 * below is pure so the tests can pin the semantics.
 */
namespace KAI_OUTFIT
{
	/// What a routine slot asks a guard to wear.
	enum EKaiOutfit : uint8
	{
		KAI_OUTFIT_ARMOR = 0,    // the spawn look: heavy armor and helmet
		KAI_OUTFIT_LEISURE = 1   // the `offduty` look sheet: light armor, no helmet
	};

	/// True when this slot is free time for a guard: every non-work activity.
	inline bool leisureOutfitSlot(uint8 activity)
	{
		return activity != KAI_SCHEDULE::KAI_ACT_WORK;
	}

	/// The outfit one routine slot asks for: a work slot is armor (a registered
	/// patrol duty slot included), every other slot is leisure, a slotless gap
	/// is armor, and a forced duty (fight start, guard response) is always armor.
	inline EKaiOutfit outfitForSlot(uint8 activity, bool hasSlot, bool forcedDuty)
	{
		if (forcedDuty || !hasSlot)
			return KAI_OUTFIT_ARMOR;
		return leisureOutfitSlot(activity) ? KAI_OUTFIT_LEISURE : KAI_OUTFIT_ARMOR;
	}

	/// NPC-213: true when this slot asks a citizen with a `swim <look sheet>`
	/// property to swim: citizens (role 'npc') only, a free-time slot, never
	/// forced duty or a slotless gap. Duty roles (guard, giver, trainer,
	/// merchant) never swim.
	inline bool swimOutfitSlot(const std::string &role, bool hasSwim, uint8 activity, bool hasSlot, bool forcedDuty)
	{
		if (!hasSwim || forcedDuty || !hasSlot || role != "npc")
			return false;
		return leisureOutfitSlot(activity);
	}

	/// NPC-243: a swim-eligible free-time slot shows the swim look in water or
	/// on a shore/swim waypoint (`;swim` flag in the waypoint table), so
	/// citizens at the beach strip even when the water cell is not reached.
	inline bool swimOutfitApplies(bool inWater, bool swimWaypoint)
	{
		return inWater || swimWaypoint;
	}

	/// NPC-255: the leisure outfit carries no hand weapon; armor shows it.
	/// The weapon is carried by the VPA hand slots, not by the look sheet, so
	/// the outfit swap must clear and restore them explicitly.
	inline bool weaponsSuppressedForOutfit(EKaiOutfit outfit)
	{
		return outfit == KAI_OUTFIT_LEISURE;
	}

	/// Resolves one `offduty <look sheet>` name to its sheet id (a bare look
	/// name resolves as a `.creature` sheet, NPC-244), warning once per
	/// unknown name. Returns false for an unknown sheet.
	bool resolveOffDutySheet(const std::string &name, NLMISC::CSheetId &sheet);

	/// NPC-213: resolves one `swim <look sheet>` name to its sheet id (a bare
	/// look name resolves as a `.creature` sheet, NPC-244), warning once per
	/// unknown name. Returns false for an unknown sheet.
	bool resolveSwimSheet(const std::string &name, NLMISC::CSheetId &sheet);
}

#endif // KAI_OUTFIT_H

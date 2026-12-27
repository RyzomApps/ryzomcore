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

#include "kai_roles.h"

#include <sstream>

using namespace KAI_SCHEDULE;

namespace KAI_ROLES
{
	const char *roleName(EKaiRole role)
	{
		switch (role)
		{
		case KAI_ROLE_NPC: return "npc";
		case KAI_ROLE_MERCHANT: return "merchant";
		case KAI_ROLE_GUARD: return "guard";
		case KAI_ROLE_GIVER: return "giver";
		case KAI_ROLE_TRAINER: return "trainer";
		case KAI_ROLE_COUNT:
		default:
			return "npc";
		}
	}

	bool roleFromName(const std::string &name, EKaiRole &role)
	{
		if (name == "npc")
			role = KAI_ROLE_NPC;
		else if (name == "merchant")
			role = KAI_ROLE_MERCHANT;
		else if (name == "guard")
			role = KAI_ROLE_GUARD;
		else if (name == "giver")
			role = KAI_ROLE_GIVER;
		else if (name == "trainer")
			role = KAI_ROLE_TRAINER;
		else
			return false;
		return true;
	}

	bool isAnchoredRole(EKaiRole role)
	{
		return role == KAI_ROLE_GIVER || role == KAI_ROLE_TRAINER;
	}

	bool validateSchedule(EKaiRole role, const std::string &post, const KAI_SCHEDULE::SKaiSchedule &schedule,
		const SRoleRules &rules, std::string &error, size_t *badRow)
	{
		error.clear();
		if (badRow != NULL)
			*badRow = (size_t)-1;

		if (rules.BreakChancePercent > 100)
		{
			error = "break chance " + std::to_string((uint32)rules.BreakChancePercent) + " is not a percentage (0..100)";
			return false;
		}
		if (rules.BreakMinutes > rules.MaxOffPostMinutes)
		{
			error = "break window " + std::to_string((uint32)rules.BreakMinutes)
				+ " minutes exceeds the max off-post limit of " + std::to_string((uint32)rules.MaxOffPostMinutes) + " minutes";
			return false;
		}

		if (!isAnchoredRole(role))
			return true;

		if (post.empty())
		{
			error = std::string("role '") + roleName(role) + "' requires a post";
			return false;
		}

		if (rules.AllowFree)
			return true;

		for (size_t i = 0; i < schedule.Rows.size(); ++i)
		{
			const SKaiSlotRow &row = schedule.Rows[i];
			if (row.Activity != KAI_ACT_WORK)
			{
				if (badRow != NULL)
					*badRow = i;
				error = "row " + std::to_string((uint32)(i + 1)) + ": role '" + roleName(role)
					+ "' may only work at '" + post + "', found activity '" + activityName(row.Activity) + "'";
				return false;
			}
			const std::string &waypoint = schedule.waypointName(row.Waypoint);
			if (waypoint != post)
			{
				if (badRow != NULL)
					*badRow = i;
				error = "row " + std::to_string((uint32)(i + 1)) + ": role '" + roleName(role)
					+ "' must work at post '" + post + "', found waypoint '"
					+ (waypoint.empty() ? std::string("-") : waypoint) + "'";
				return false;
			}
		}
		return true;
	}

	SKaiBreakPlan planBreak(EKaiRole role, const std::string &post, const KAI_SCHEDULE::SKaiSchedule &schedule,
		uint32 alias, uint32 ryzomDay, const SRoleRules &rules)
	{
		SKaiBreakPlan plan;
		if (!isAnchoredRole(role) || post.empty() || rules.BreakMinutes == 0
			|| rules.BreakChancePercent == 0 || rules.BreakSteps == 0)
			return plan;

		const uint32 roll = kaiDayHash(alias, ryzomDay, 0, KAI_HASH_STREAM_ROLE_BREAK) % 100;
		if (roll >= rules.BreakChancePercent)
			return plan;

		// Longest work row at the post that still has room for the break and
		// for the return to the post before the row ends.
		size_t best = (size_t)-1;
		uint32 bestSpan = 0;
		for (size_t i = 0; i < schedule.Rows.size(); ++i)
		{
			const SKaiSlotRow &row = schedule.Rows[i];
			if (row.Activity != KAI_ACT_WORK)
				continue;
			if (schedule.waypointName(row.Waypoint) != post)
				continue;
			if (row.To <= row.From)
				continue;
			const uint32 span = (uint32)(row.To - row.From);
			if (span <= (uint32)rules.BreakMinutes + 1)
				continue;
			if (best == (size_t)-1 || span > bestSpan)
			{
				best = i;
				bestSpan = span;
			}
		}
		if (best == (size_t)-1)
			return plan;

		const SKaiSlotRow &row = schedule.Rows[best];
		const uint16 minStart = row.From;
		const uint16 maxStart = (uint16)(row.To - rules.BreakMinutes - 1);
		const uint32 range = (uint32)(maxStart - minStart) + 1;
		const uint32 offset = kaiDayHash(alias, ryzomDay, row.Waypoint, KAI_HASH_STREAM_ROLE_BREAK_OFFSET) % range;
		plan.Active = true;
		plan.FromMinute = (uint16)(minStart + offset);
		plan.ToMinute = (uint16)(plan.FromMinute + rules.BreakMinutes);
		plan.ReturnMinute = plan.ToMinute;
		plan.PostWaypoint = row.Waypoint;
		plan.Steps = rules.BreakSteps;
		return plan;
	}
}

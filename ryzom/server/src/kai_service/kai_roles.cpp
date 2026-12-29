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

#include "kai_roles.h"

#include <cstdio>
#include <sstream>
#include <utility>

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

	uint8 traitForAlias(uint8 baseTrait, uint32 alias, uint32 ryzomDay)
	{
		if (baseTrait > KAI_TRAIT_MAX)
			baseTrait = KAI_TRAIT_MAX;
		const uint32 roll = KAI_SCHEDULE::kaiDayHash(alias, ryzomDay, 0, KAI_HASH_STREAM_TRAIT);
		const sint32 delta = (sint32)(roll % (2u * KAI_TRAIT_VARIATION + 1u)) - (sint32)KAI_TRAIT_VARIATION;
		sint32 value = (sint32)baseTrait + delta;
		if (value < 0)
			value = 0;
		if (value > (sint32)KAI_TRAIT_MAX)
			value = (sint32)KAI_TRAIT_MAX;
		return (uint8)value;
	}

	uint16 inverseScalePercent(uint8 trait)
	{
		if (trait > KAI_TRAIT_MAX)
			trait = KAI_TRAIT_MAX;
		return (uint16)(150 - trait);
	}

	uint16 forwardScalePercent(uint8 trait)
	{
		if (trait > KAI_TRAIT_MAX)
			trait = KAI_TRAIT_MAX;
		return (uint16)(50 + trait);
	}

	uint32 scaledByPercent(uint32 base, uint16 percent)
	{
		const uint64 scaled = ((uint64)base * percent) / 100;
		return scaled == 0 ? 1u : (uint32)scaled;
	}

	static uint32 scaledChancePercent(uint32 basePercent, uint16 percent)
	{
		uint64 scaled = ((uint64)basePercent * percent) / 100;
		if (scaled > 100)
			scaled = 100;
		return (uint32)scaled;
	}

	uint32 fleeDistanceMeters(uint8 confidence, uint32 baseMeters)
	{
		return scaledByPercent(baseMeters, inverseScalePercent(confidence));
	}

	uint32 dangerWaitTicks(uint8 confidence, uint32 baseTicks)
	{
		return scaledByPercent(baseTicks, inverseScalePercent(confidence));
	}

	uint32 wanderPauseTicks(uint8 energy, uint32 baseTicks)
	{
		return scaledByPercent(baseTicks, inverseScalePercent(energy));
	}

	uint32 chatterIntervalTicks(uint8 energy, uint32 baseTicks)
	{
		return scaledByPercent(baseTicks, inverseScalePercent(energy));
	}

	uint32 sceneStartChancePercent(uint8 sociability, uint32 basePercent)
	{
		return scaledChancePercent(basePercent, forwardScalePercent(sociability));
	}

	uint32 gatheringJoinChancePercent(uint8 sociability, uint32 basePercent)
	{
		return scaledChancePercent(basePercent, forwardScalePercent(sociability));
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

	namespace
	{
		std::string coverageClockText(uint16 minutes)
		{
			char buffer[8];
			const uint32 hours = (uint32)minutes / 60;
			const uint32 mins = (uint32)minutes % 60;
			snprintf(buffer, sizeof(buffer), "%02u:%02u", hours, mins);
			return std::string(buffer);
		}

		void addPostCoverage(const KAI_SCHEDULE::SKaiSchedule &schedule, const std::string &waypoint,
			uint8 dayType, std::vector<uint16> &counts)
		{
			std::vector<uint8> covered(KAI_MINUTES_PER_DAY, 0);
			for (size_t r = 0; r < schedule.Rows.size(); ++r)
			{
				const SKaiSlotRow &row = schedule.Rows[r];
				if (row.Activity != KAI_ACT_WORK)
					continue;
				if (schedule.waypointName(row.Waypoint) != waypoint)
					continue;
				if (!dayMaskMatches(row.DayMask, dayType))
					continue;
				const uint32 to = row.To > KAI_MINUTES_PER_DAY ? (uint32)KAI_MINUTES_PER_DAY : (uint32)row.To;
				for (uint32 m = row.From; m < to; ++m)
					covered[m] = 1;
			}
			for (uint32 m = 0; m < KAI_MINUTES_PER_DAY; ++m)
				counts[m] += covered[m];
		}

		void collectCoverageRanges(const std::vector<uint16> &counts, bool doubleCover,
			std::vector<std::pair<uint16, uint16> > &ranges)
		{
			bool active = false;
			uint16 start = 0;
			for (uint32 m = 0; m <= KAI_MINUTES_PER_DAY; ++m)
			{
				bool hit = false;
				if (m < KAI_MINUTES_PER_DAY)
					hit = doubleCover ? (counts[m] >= 2) : (counts[m] == 0);
				if (hit && !active)
				{
					active = true;
					start = (uint16)m;
				}
				else if (!hit && active)
				{
					active = false;
					ranges.push_back(std::make_pair(start, (uint16)m));
				}
			}
		}

		std::string coverageRangesText(const std::vector<std::pair<uint16, uint16> > &ranges)
		{
			std::string text;
			for (size_t i = 0; i < ranges.size(); ++i)
			{
				if (i != 0)
					text += ", ";
				text += coverageClockText(ranges[i].first);
				text += "-";
				text += coverageClockText(ranges[i].second);
			}
			return text;
		}

		bool checkPostDayCoverage(const std::string &postName, const std::string &dayLabel,
			const std::vector<uint16> &counts, std::string &error, std::vector<std::string> *warnings)
		{
			std::vector<std::pair<uint16, uint16> > overlap;
			collectCoverageRanges(counts, true, overlap);
			if (!overlap.empty())
			{
				error = "post '" + postName + "'" + dayLabel + ": double cover " + coverageRangesText(overlap);
				return false;
			}
			if (warnings != NULL)
			{
				std::vector<std::pair<uint16, uint16> > uncovered;
				collectCoverageRanges(counts, false, uncovered);
				if (!uncovered.empty())
					warnings->push_back("post '" + postName + "'" + dayLabel + ": uncovered " + coverageRangesText(uncovered));
			}
			return true;
		}
	}

	bool validatePostCoverage(const KAI_SCHEDULE::SKaiPostTable &posts,
		const std::vector<SKaiPostGuard> &guards,
		std::string &error, std::vector<std::string> *warnings)
	{
		error.clear();
		if (warnings != NULL)
			warnings->clear();

		for (size_t i = 0; i < guards.size(); ++i)
		{
			if (posts.findPost(guards[i].Post) == 0)
			{
				error = "unknown post '" + guards[i].Post + "'";
				return false;
			}
			if (guards[i].Schedule == NULL)
			{
				error = "post '" + guards[i].Post + "': guard has no schedule";
				return false;
			}
		}

		for (size_t p = 1; p <= posts.postCount(); ++p)
		{
			const uint16 postId = (uint16)p;
			const std::string &postName = posts.postName(postId);
			const std::string &waypoint = posts.postWaypoint(postId);
			std::vector<uint16> workday(KAI_MINUTES_PER_DAY, 0);
			std::vector<uint16> festival(KAI_MINUTES_PER_DAY, 0);
			for (size_t i = 0; i < guards.size(); ++i)
			{
				if (guards[i].Post != postName)
					continue;
				addPostCoverage(*guards[i].Schedule, waypoint, KAI_DAY_WORKDAY, workday);
				addPostCoverage(*guards[i].Schedule, waypoint, KAI_DAY_FESTIVAL, festival);
			}
			if (workday == festival)
			{
				if (!checkPostDayCoverage(postName, "", workday, error, warnings))
					return false;
			}
			else
			{
				if (!checkPostDayCoverage(postName, " (workday)", workday, error, warnings))
					return false;
				if (!checkPostDayCoverage(postName, " (festival)", festival, error, warnings))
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

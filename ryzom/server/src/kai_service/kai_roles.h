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

#ifndef KAI_ROLES_H
#define KAI_ROLES_H

#include "nel/misc/types_nl.h"

#include "kai_schedule.h"

#include <string>
#include <vector>

/*
 * KAI roles (NPC-48)
 * ==================
 *
 * A template declares one role: npc (default), merchant, guard, giver or
 * trainer. Givers and trainers are anchored to their post (06 Routine
 * Design.md): their routine may only contain `work` rows at that post, never
 * a wander/free slot or a row at another waypoint. `allowFree` lifts the load
 * restriction for an explicitly authored exception.
 *
 * A rare break is not a schedule row: at most one window per Ryzom day is
 * picked from the same day hash as the routine variants. The NPC takes a
 * short walk of a few steps away from the post inside one work slot and is
 * back at the post before the slot ends. The break only shifts the position;
 * the NPC stays spawned and reachable.
 *
 * Hash streams reserved for the role layer:
 *   0xFFFD  break day roll (one day in BreakChancePercent)
 *   0xFFFC  break start offset inside the work slot
 */

namespace KAI_ROLES
{
	/// Role names accepted by the script `role` property and the table layer.
	enum EKaiRole : uint8
	{
		KAI_ROLE_NPC = 0,
		KAI_ROLE_MERCHANT,
		KAI_ROLE_GUARD,
		KAI_ROLE_GIVER,
		KAI_ROLE_TRAINER,
		KAI_ROLE_COUNT
	};

	const char *roleName(EKaiRole role);
	bool roleFromName(const std::string &name, EKaiRole &role);

	/// True for giver and trainer: fixed post, work-only routine, no wander.
	bool isAnchoredRole(EKaiRole role);

	/// Role rules/limits. Defaults follow 06 Routine Design.md: 15 minute
	/// break, 1 day in 10, 5 steps away, never more than 15 minutes away.
	struct SRoleRules
	{
		bool AllowFree;
		uint16 BreakMinutes;
		uint16 BreakChancePercent;
		uint16 MaxOffPostMinutes;
		uint8 BreakSteps;

		SRoleRules()
			: AllowFree(false)
			, BreakMinutes(15)
			, BreakChancePercent(10)
			, MaxOffPostMinutes(15)
			, BreakSteps(5)
		{
		}
	};

	/// Validate a role against its schedule at load time.
	///
	/// For giver/trainer:
	///   - `post` must not be empty;
	///   - every schedule row must be activity `work` at that post, unless
	///     rules.AllowFree is set;
	///   - the break window may not exceed rules.MaxOffPostMinutes and the
	///     chance must be a percentage (0..100).
	/// `badRow` receives the 0-based schedule row that failed, when one did.
	/// `error` is a short message naming the row (1-based) and the violation.
	bool validateSchedule(EKaiRole role, const std::string &post, const KAI_SCHEDULE::SKaiSchedule &schedule,
		const SRoleRules &rules, std::string &error, size_t *badRow = NULL);

	/// One guard schedule assigned to a post (the template's `post` field).
	struct SKaiPostGuard
	{
		std::string Post;
		const KAI_SCHEDULE::SKaiSchedule *Schedule;

		SKaiPostGuard()
			: Schedule(NULL)
		{
		}

		SKaiPostGuard(const std::string &post, const KAI_SCHEDULE::SKaiSchedule *schedule)
			: Post(post)
			, Schedule(schedule)
		{
		}
	};

	/// Validate the guard coverage of every post in `posts` (NPC-118).
	///
	/// A guard whose `Post` names an unknown post is rejected. For every
	/// post, each Ryzom day type is checked minute by minute: a minute
	/// covered by two guard schedules at the post is a double cover and
	/// rejects the table with the post name and minute range in `error`;
	/// minutes covered by no guard are appended to `warnings` as ranges
	/// (one warning per post and day type, without a day label when both day
	/// types have the same coverage). A guard only counts for work rows at
	/// the waypoint of its post; other activities and waypoints do not cover
	/// the post. Empty post table and guards list return true.
	bool validatePostCoverage(const KAI_SCHEDULE::SKaiPostTable &posts,
		const std::vector<SKaiPostGuard> &guards,
		std::string &error, std::vector<std::string> *warnings = NULL);

	/// Hash streams used by the role layer; the routine streams live in
	/// kai_schedule.h (anti-repeat 0xFFFF, jitter 0xFFFE).
	const uint16 KAI_HASH_STREAM_ROLE_BREAK = 0xFFFD;
	const uint16 KAI_HASH_STREAM_ROLE_BREAK_OFFSET = 0xFFFC;

	/// One day's rare break of an anchored NPC. Inactive on all other days.
	struct SKaiBreakPlan
	{
		bool Active;
		uint16 FromMinute;    // minute of day the walk starts
		uint16 ToMinute;      // minute of day the NPC is back at the post
		uint16 ReturnMinute;  // == ToMinute: routine resumes at the post
		uint16 PostWaypoint;  // index of the post in SKaiSchedule::Waypoints
		uint8 Steps;          // steps away from the post (then the same back)

		SKaiBreakPlan()
			: Active(false)
			, FromMinute(0)
			, ToMinute(0)
			, ReturnMinute(0)
			, PostWaypoint(0)
			, Steps(0)
		{
		}
	};

	/// Deterministic break plan of one anchored NPC on one Ryzom day:
	/// one window at most, inside the longest `work` row at the post, chosen
	/// from hash(alias, day, stream). The window ends before the row ends so
	/// the NPC is back at the post while the work slot continues.
	SKaiBreakPlan planBreak(EKaiRole role, const std::string &post, const KAI_SCHEDULE::SKaiSchedule &schedule,
		uint32 alias, uint32 ryzomDay, const SRoleRules &rules);
}

#endif // KAI_ROLES_H

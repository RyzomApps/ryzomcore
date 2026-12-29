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
 *   0xFFFA  template trait variation of one NPC
 *
 * Template traits (NPC-100) come from the header lines of a schedule table
 * (see kai_schedule.h): confidence, energy, sociability, 0..100. They are
 * per-template; every NPC gets its own +-10 of each trait from the day hash,
 * so ten guards of one template are not clones. The scaling helpers below
 * give the integrator the numbers to apply: confidence the flee distance and
 * the wait of the danger response, energy the wander pause and the chatter
 * interval, sociability the chance to start a scene or join a gathering.
 * A trait of 50 (the default of a template that declares none) scales 100%.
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

	/// Hash stream of the per-NPC trait variation (NPC-100).
	const uint16 KAI_HASH_STREAM_TRAIT = 0xFFFA;

	/// Spread of one trait around the template value (NPC-100).
	const uint8 KAI_TRAIT_VARIATION = 10;

	/// +-10 of one trait for one NPC on one Ryzom day, deterministic and
	/// clamped to 0..KAI_SCHEDULE::KAI_TRAIT_MAX.
	uint8 traitForAlias(uint8 baseTrait, uint32 alias, uint32 ryzomDay);

	/// Percent multiplier of a distance or an interval that shrinks as the
	/// trait grows: 150% at 0, 100% at KAI_TRAIT_DEFAULT, 50% at 100.
	uint16 inverseScalePercent(uint8 trait);

	/// Percent multiplier of a chance that grows as the trait grows:
	/// 50% at 0, 100% at KAI_TRAIT_DEFAULT, 150% at 100.
	uint16 forwardScalePercent(uint8 trait);

	/// base * percent / 100, never below 1.
	uint32 scaledByPercent(uint32 base, uint16 percent);

	/// Distance in meters at which the NPC starts to flee (NPC-86): a low
	/// confidence NPC reacts from further away, a high confidence one stands
	/// its ground until the threat is close.
	uint32 fleeDistanceMeters(uint8 confidence, uint32 baseMeters);

	/// How long the danger response keeps the NPC away or waiting (NPC-86):
	/// low confidence waits longer than high confidence.
	uint32 dangerWaitTicks(uint8 confidence, uint32 baseTicks);

	/// Pause of a wander slot (NPC-53): an energetic NPC pauses less.
	uint32 wanderPauseTicks(uint8 energy, uint32 baseTicks);

	/// Interval of ambient chatter (NPC-53/88): an energetic NPC chatters more
	/// often, i.e. a shorter interval.
	uint32 chatterIntervalTicks(uint8 energy, uint32 baseTicks);

	/// Chance in percent that the NPC starts a scene (NPC-68) or joins a
	/// gathering (NPC-85): a sociable NPC starts more often. Clamped to 100.
	uint32 sceneStartChancePercent(uint8 sociability, uint32 basePercent);
	uint32 gatheringJoinChancePercent(uint8 sociability, uint32 basePercent);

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

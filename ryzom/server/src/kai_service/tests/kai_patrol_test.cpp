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

// NPC-60: patrol loop with pauses, freepoint markers and dwell jitter.

#include "stdpch.h"
#include "kai_patrol.h"
#include "kai_schedule.h"

#include <gtest/gtest.h>

using namespace KAI_PATROL;
using namespace KAI_FREEPOINT;

namespace
{
	struct SRecord
	{
		uint32 Alias;
		uint32 Point;
		uint8 Phase;
	};

	static void record(void *context, uint32 alias, uint32 pointIndex, uint8 phase)
	{
		std::vector<SRecord> *out = static_cast<std::vector<SRecord> *>(context);
		SRecord r;
		r.Alias = alias;
		r.Point = pointIndex;
		r.Phase = phase;
		out->push_back(r);
	}

	const uint64 T = 1000000; // arbitrary absolute Ryzom tick
}

TEST(KaiPatrolPlan, ParsesPointsAndJitter)
{
	SKaiPatrolPlan plan;
	std::string error;
	ASSERT_TRUE(parsePlan("# patrol\njitter;30\n10;1\n20;2;600\n\n30;0;45 # no marker\n", "plan.patrol", plan, error));
	ASSERT_EQ(plan.Points.size(), 3u);
	ASSERT_EQ(plan.DwellJitterTicks, 30);
	ASSERT_EQ(plan.Points[0].CellId, 10u);
	ASSERT_EQ(plan.Points[0].SpotId, 1u);
	ASSERT_EQ(plan.Points[0].DwellTicks, KAI_PATROL_DEFAULT_DWELL_TICKS);
	ASSERT_EQ(plan.Points[1].DwellTicks, 600u);
	ASSERT_EQ(plan.Points[2].SpotId, 0u);
	ASSERT_EQ(plan.Points[2].DwellTicks, 45u);
}

TEST(KaiPatrolPlan, RejectsWholeFileWithLineErrors)
{
	SKaiPatrolPlan plan;
	std::string error;

	error = "";
	ASSERT_FALSE(parsePlan("10;1\nabc;2\n", "plan.patrol", plan, error));
	ASSERT_NE(error.find("plan.patrol:2: invalid cell id 'abc'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parsePlan("10;1;0\n", "plan.patrol", plan, error));
	ASSERT_NE(error.find("dwell ticks must be at least 1"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parsePlan("10;1;99999\n", "plan.patrol", plan, error)); // > KAI_PATROL_MAX_DWELL_TICKS
	ASSERT_NE(error.find("invalid dwell ticks"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parsePlan("jitter;30\njitter;40\n10;1\n", "plan.patrol", plan, error));
	ASSERT_NE(error.find("expected one 'jitter;<ticks>' line"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parsePlan("# only comments\n", "plan.patrol", plan, error));
	ASSERT_NE(error.find("plan has no points"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parsePlan("10\n", "plan.patrol", plan, error));
	ASSERT_NE(error.find("expected 'cell;spot' or 'cell;spot;dwellTicks'"), std::string::npos) << error;
}

TEST(KaiPatrolDwellJitter, ShiftedPerAliasAndDayWithinBounds)
{
	SKaiPatrolPlan plan;
	std::string error;
	ASSERT_TRUE(parsePlan("jitter;120\n10;1;300\n", "plan.patrol", plan, error));

	// deterministic for one alias/day/point
	ASSERT_EQ(dwellTicksFor(plan, 42, 7, 0), dwellTicksFor(plan, 42, 7, 0));
	// always within +- jitter and at least 1 tick
	for (uint32 alias = 0; alias < 50; ++alias)
	{
		for (uint32 day = 0; day < 10; ++day)
		{
			const uint32 d = dwellTicksFor(plan, alias, day, 0);
			ASSERT_GE(d, 180u);
			ASSERT_LE(d, 420u);
		}
	}
	// no jitter: exact
	SKaiPatrolPlan plain;
	ASSERT_TRUE(parsePlan("10;1;300\n", "plan.patrol", plain, error));
	ASSERT_EQ(dwellTicksFor(plain, 42, 7, 0), 300u);
}

TEST(KaiPatrolLoop, WalkPauseNextPointLooped)
{
	SKaiPatrolPlan plan;
	std::string error;
	ASSERT_TRUE(parsePlan("0;0;100\n0;0;50\n", "plan.patrol", plan, error));

	CKaiPatrolRunner runner;
	std::vector<SRecord> fired;
	runner.setCallback(record, &fired);
	CKaiFreepoints spots; // no markers on this plan

	runner.registerNpc(1, &plan, T);
	ASSERT_EQ(fired.size(), 1u);
	ASSERT_EQ(fired[0].Phase, (uint8)KAI_PATROL_TRAVEL);
	ASSERT_EQ(fired[0].Point, 0u);

	runner.arrive(1, T, &spots);
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_PAUSE);

	// nothing before the dwell ends
	ASSERT_FALSE(runner.update(T + 99, &spots));
	// dwell end: released, next point
	ASSERT_TRUE(runner.update(T + 100, &spots));
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_TRAVEL);
	ASSERT_EQ(runner.pointOf(1), 1u);

	runner.arrive(1, T + 100, &spots);
	ASSERT_TRUE(runner.update(T + 150, &spots)); // second dwell (50 ticks)
	ASSERT_EQ(runner.pointOf(1), 0u); // loop wraps
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_TRAVEL);
}

TEST(KaiPatrolMarker, SecondNpcWaitsUntilLeaseAndGraceEnd)
{
	SKaiPatrolPlan plan;
	std::string error;
	ASSERT_TRUE(parsePlan("10;1;300\n", "plan.patrol", plan, error));
	// Separate plan copy and no watch key: NPC 2 patrols solo on the same marker.
	SKaiPatrolPlan otherPlan;
	ASSERT_TRUE(parsePlan("10;1;300\n", "plan.patrol", otherPlan, error));

	CKaiPatrolRunner runner;
	std::vector<SRecord> fired;
	runner.setCallback(record, &fired);
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(10, 1));

	runner.registerNpc(1, &plan, T);
	runner.arrive(1, T, &spots);
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_PAUSE);
	ASSERT_TRUE(spots.isHeldBy(10, 1, 1, T));

	runner.registerNpc(2, &otherPlan, T);
	runner.arrive(2, T, &spots);
	ASSERT_EQ(runner.phaseOf(2), (uint8)KAI_PATROL_WAIT_SPOT); // marker taken
	ASSERT_EQ(fired.back().Alias, 2u);
	ASSERT_EQ(fired.back().Phase, (uint8)KAI_PATROL_WAIT_SPOT);

	// retry while NPC 1 still holds the lease: processed, nothing fires
	ASSERT_FALSE(runner.update(T + 30, &spots));
	ASSERT_EQ(runner.phaseOf(2), (uint8)KAI_PATROL_WAIT_SPOT);

	// NPC 1 dwell ends at T+300: releases into retention grace, walks on
	ASSERT_TRUE(runner.update(T + 300, &spots));
	ASSERT_EQ(runner.pointOf(1), 0u); // single point loop
	ASSERT_TRUE(spots.isReservedBy(10, 1, 1, T + 301)); // grace (300 ticks)
	ASSERT_EQ(runner.phaseOf(2), (uint8)KAI_PATROL_WAIT_SPOT); // grace still blocks NPC 2

	// grace over at T+600: NPC 2 claims and pauses
	ASSERT_TRUE(runner.update(T + 601, &spots));
	ASSERT_EQ(runner.phaseOf(2), (uint8)KAI_PATROL_PAUSE);
	ASSERT_TRUE(spots.isHeldBy(10, 1, 2, T + 601));
}

TEST(KaiPatrolMarker, SameOwnerKeepsSpotThroughGrace)
{
	SKaiPatrolPlan plan;
	std::string error;
	ASSERT_TRUE(parsePlan("10;1;300\n", "plan.patrol", plan, error));

	CKaiPatrolRunner runner;
	std::vector<SRecord> fired;
	runner.setCallback(record, &fired);
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(10, 1));

	runner.registerNpc(1, &plan, T);
	runner.arrive(1, T, &spots);

	runner.interrupt(1, T + 10, &spots);
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_INTERRUPTED);
	ASSERT_TRUE(spots.isReservedBy(10, 1, 1, T + 11)); // released into grace
	ASSERT_EQ(fired.back().Phase, (uint8)KAI_PATROL_INTERRUPTED);

	// pending dwell entry drops: nothing fires at the old dwell end
	ASSERT_FALSE(runner.update(T + 300, &spots));

	runner.resume(1);
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_TRAVEL);
	runner.arrive(1, T + 20, &spots);
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_PAUSE);
	ASSERT_TRUE(spots.isHeldBy(10, 1, 1, T + 20)); // renewed inside its own grace
}

TEST(KaiPatrolUnregister, ReleasesHeldSpotAndDropsPendingWork)
{
	SKaiPatrolPlan plan;
	std::string error;
	ASSERT_TRUE(parsePlan("10;1;300\n", "plan.patrol", plan, error));

	CKaiPatrolRunner runner;
	std::vector<SRecord> fired;
	runner.setCallback(record, &fired);
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(10, 1));

	runner.registerNpc(1, &plan, T);
	runner.arrive(1, T, &spots);
	runner.unregisterNpc(1, T + 10, &spots);
	ASSERT_FALSE(runner.isRegistered(1));
	ASSERT_TRUE(spots.isReservedBy(10, 1, 1, T + 11)); // grace after despawn
	ASSERT_FALSE(runner.update(T + 300, &spots)); // stale dwell entry drops
}

TEST(KaiPatrolOffscreen, PatrolKeepsRunningWhileDistrictBackstage)
{
	// NPC-99: an off=patrol row leaves the patrol loop running while the
	// schedule district is backstage and does not place the NPC itself.
	KAI_SCHEDULE::SKaiSchedule schedule;
	std::string error;
	ASSERT_TRUE(KAI_SCHEDULE::parseTable("06:00;12:00;work;wp_a;z;off=patrol\n", "off.sched", schedule, error)) << error;
	const uint64 dayStart = 2 * KAI_SCHEDULE::KAI_DAY_IN_TICKS;
	const uint64 t06 = dayStart + 360 * KAI_SCHEDULE::KAI_TICKS_PER_MINUTE;
	KAI_SCHEDULE::CKaiScheduleRunner scheduleRunner;
	scheduleRunner.registerNpc(1, &schedule, t06, 0, 0, 7);
	ASSERT_TRUE(scheduleRunner.setDistrictPresence(7, false, t06));
	EXPECT_EQ(scheduleRunner.offscreenMode(1), (uint8)KAI_SCHEDULE::KAI_OFF_PATROL);
	EXPECT_EQ(scheduleRunner.districtTotalOccupancy(7), (size_t)0);

	SKaiPatrolPlan plan;
	ASSERT_TRUE(parsePlan("0;0;100\n0;0;200\n", "plan.patrol", plan, error)) << error;
	CKaiPatrolRunner patrol;
	std::vector<SRecord> fired;
	patrol.setCallback(record, &fired);
	CKaiFreepoints spots;
	patrol.registerNpc(1, &plan, T);
	patrol.arrive(1, T, &spots);
	EXPECT_TRUE(patrol.update(T + 100, &spots));
	EXPECT_EQ(patrol.phaseOf(1), (uint8)KAI_PATROL_TRAVEL);
	EXPECT_EQ(patrol.pointOf(1), 1u);
	EXPECT_TRUE(scheduleRunner.isDistrictBackstage(7));
}

TEST(KaiPatrolReplace, StaleEntriesFromOldRegistrationDrop)
{
	SKaiPatrolPlan plan;
	std::string error;
	ASSERT_TRUE(parsePlan("0;0;100\n", "plan.patrol", plan, error));

	CKaiPatrolRunner runner;
	std::vector<SRecord> fired;
	runner.setCallback(record, &fired);
	CKaiFreepoints spots;

	runner.registerNpc(1, &plan, T);
	runner.arrive(1, T, &spots); // dwell entry armed for T+100
	runner.registerNpc(1, &plan, T); // replace: new generation, back to point 0 TRAVEL
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_TRAVEL);
	ASSERT_FALSE(runner.update(T + 100, &spots)); // old dwell entry drops
	runner.arrive(1, T + 10, &spots);
	ASSERT_TRUE(runner.update(T + 110, &spots)); // new dwell (100 ticks from T+10)
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_TRAVEL);
}

TEST(KaiPatrolGate, OnlyWorkSlotOnRouteWaypointAllowsPatrol)
{
	std::vector<std::string> route;
	route.push_back("wp_route2_01");
	route.push_back("wp_route2_02");
	EXPECT_TRUE(isPatrolDutySlot(KAI_SCHEDULE::KAI_ACT_WORK, "wp_route2_01", route));
	EXPECT_TRUE(isPatrolDutySlot(KAI_SCHEDULE::KAI_ACT_WORK, "wp_route2_02", route));
	EXPECT_FALSE(isPatrolDutySlot(KAI_SCHEDULE::KAI_ACT_WORK, "wp_route2_21", route));
	EXPECT_FALSE(isPatrolDutySlot(KAI_SCHEDULE::KAI_ACT_WORK, "wp_tavern_table_1", route));
	EXPECT_FALSE(isPatrolDutySlot(KAI_SCHEDULE::KAI_ACT_EAT, "wp_route2_01", route));
	EXPECT_FALSE(isPatrolDutySlot(KAI_SCHEDULE::KAI_ACT_CHAT, "wp_route2_01", route));
	EXPECT_FALSE(isPatrolDutySlot(KAI_SCHEDULE::KAI_ACT_WANDER, "wp_route2_01", route));
	EXPECT_FALSE(isPatrolDutySlot(KAI_SCHEDULE::KAI_ACT_LOOK, "wp_route2_01", route));
	EXPECT_FALSE(isPatrolDutySlot(KAI_SCHEDULE::KAI_ACT_SLEEP, "wp_route2_01", route));
	EXPECT_FALSE(isPatrolDutySlot(KAI_SCHEDULE::KAI_ACT_WORK, "", route));
	std::vector<std::string> empty;
	EXPECT_FALSE(isPatrolDutySlot(KAI_SCHEDULE::KAI_ACT_WORK, "wp_route2_01", empty));
}

TEST(KaiPatrolFormation, LateralOffsetsForCrewSizes)
{
	EXPECT_DOUBLE_EQ(formationLateralOffset(0, 1, 2.0), 0.0);
	EXPECT_DOUBLE_EQ(formationLateralOffset(0, 0, 2.0), 0.0);
	EXPECT_DOUBLE_EQ(formationLateralOffset(3, 3, 2.0), 0.0);
	EXPECT_DOUBLE_EQ(formationLateralOffset(0, 2, 2.0), -1.0);
	EXPECT_DOUBLE_EQ(formationLateralOffset(1, 2, 2.0), 1.0);
	EXPECT_DOUBLE_EQ(formationLateralOffset(0, 3, 2.0), -2.0);
	EXPECT_DOUBLE_EQ(formationLateralOffset(1, 3, 2.0), 0.0);
	EXPECT_DOUBLE_EQ(formationLateralOffset(2, 3, 2.0), 2.0);
}

TEST(KaiPatrolWatch, MembersSharePointPhaseAndDwell)
{
	// NPC-210: guards of one watch share the leader's point, phase and dwell.
	SKaiPatrolPlan plan;
	std::string error;
	ASSERT_TRUE(parsePlan("0;0;100\n0;0;60\n", "route.patrol", plan, error));

	CKaiPatrolRunner runner;
	std::vector<SRecord> fired;
	runner.setCallback(record, &fired);
	CKaiFreepoints spots;

	runner.registerNpc(1, &plan, T, "patrol/route_1.plan");
	runner.registerNpc(2, &plan, T + 5, "patrol/route_1.plan"); // joins watch 1
	ASSERT_EQ(runner.watchSize(1), 2u);
	ASSERT_EQ(runner.watchLeader(1), 1u);
	ASSERT_EQ(runner.watchLeader(2), 1u);
	ASSERT_EQ(runner.slotOf(1), 0u);
	ASSERT_EQ(runner.slotOf(2), 1u);
	ASSERT_EQ(runner.phaseOf(2), (uint8)KAI_PATROL_TRAVEL);

	// A follower arriving before the leader does not advance the watch.
	runner.arrive(2, T + 6, &spots);
	ASSERT_EQ(runner.phaseOf(2), (uint8)KAI_PATROL_TRAVEL);
	ASSERT_FALSE(runner.update(T + 60, &spots));

	// The leader's arrival pauses the whole watch on the leader's dwell.
	runner.arrive(1, T + 10, &spots);
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_PAUSE);
	ASSERT_EQ(runner.phaseOf(2), (uint8)KAI_PATROL_PAUSE);
	ASSERT_EQ(runner.pointOf(1), 0u);
	ASSERT_EQ(runner.pointOf(2), 0u);

	// One shared dwell: at T+110 both walk on to point 1.
	ASSERT_FALSE(runner.update(T + 109, &spots));
	ASSERT_TRUE(runner.update(T + 110, &spots));
	ASSERT_EQ(runner.pointOf(1), 1u);
	ASSERT_EQ(runner.pointOf(2), 1u);
	ASSERT_EQ(runner.phaseOf(2), (uint8)KAI_PATROL_TRAVEL);

	fired.clear();
	runner.arrive(1, T + 110, &spots); // leader dwell 60 for point 1
	ASSERT_EQ(fired.size(), 2u); // watch transition fires every member
	ASSERT_EQ(fired[0].Alias, 1u);
	ASSERT_EQ(fired[0].Phase, (uint8)KAI_PATROL_PAUSE);
	ASSERT_EQ(fired[1].Alias, 2u);
	ASSERT_EQ(fired[1].Phase, (uint8)KAI_PATROL_PAUSE);
}

TEST(KaiPatrolWatch, LeaderLeavesAndSmallestAliasTakesOver)
{
	// NPC-210 split/rejoin: a member leaving does not stop the watch.
	SKaiPatrolPlan plan;
	std::string error;
	ASSERT_TRUE(parsePlan("0;0;100\n", "route.patrol", plan, error));

	CKaiPatrolRunner runner;
	std::vector<SRecord> fired;
	runner.setCallback(record, &fired);
	CKaiFreepoints spots;

	runner.registerNpc(3, &plan, T, "patrol/route_2.plan");
	runner.registerNpc(1, &plan, T, "patrol/route_2.plan"); // slot 0, leader stays 3
	ASSERT_EQ(runner.watchSize(1), 2u);
	ASSERT_EQ(runner.watchLeader(3), 3u);
	ASSERT_EQ(runner.slotOf(1), 0u);
	ASSERT_EQ(runner.slotOf(3), 1u);

	runner.arrive(3, T, &spots);
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_PAUSE);

	// Shift end of the leader: the watch keeps running under alias 1.
	runner.interrupt(3, T + 10, &spots);
	ASSERT_EQ(runner.phaseOf(3), (uint8)KAI_PATROL_INTERRUPTED);
	ASSERT_EQ(runner.watchSize(3), 0u); // out of the watch while registered
	ASSERT_EQ(runner.watchLeader(1), 1u);
	ASSERT_EQ(runner.watchSize(1), 1u);
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_PAUSE);

	// Shared dwell re-armed under the new leader: at T+100 the watch walks on.
	ASSERT_TRUE(runner.update(T + 100, &spots));
	ASSERT_EQ(runner.pointOf(1), 0u); // single point loop
	ASSERT_EQ(runner.phaseOf(1), (uint8)KAI_PATROL_TRAVEL);
	ASSERT_EQ(runner.phaseOf(3), (uint8)KAI_PATROL_INTERRUPTED); // interrupted member waits

	// Rejoin: the freed member mirrors the shared watch point again.
	runner.resume(3);
	ASSERT_EQ(runner.watchSize(3), 2u);
	ASSERT_EQ(runner.watchLeader(3), 1u);
	ASSERT_EQ(runner.pointOf(3), 0u);
	ASSERT_EQ(runner.phaseOf(3), (uint8)KAI_PATROL_TRAVEL);

	// Its arrival is ignored while leader 1 owns the watch.
	runner.arrive(3, T + 110, &spots);
	ASSERT_EQ(runner.phaseOf(3), (uint8)KAI_PATROL_TRAVEL);
	runner.arrive(1, T + 115, &spots);
	ASSERT_EQ(runner.phaseOf(3), (uint8)KAI_PATROL_PAUSE);
}

TEST(KaiPatrolWatch, WatchKeySharesPlanCopiesPointerKeyKeepsSolo)
{
	// The runtime parses one plan copy per binding; the watch key (the patrol
	// assignment file) shares the watch across copies.
	SKaiPatrolPlan plan1;
	SKaiPatrolPlan plan2;
	std::string error;
	ASSERT_TRUE(parsePlan("0;0;100\n", "route.patrol", plan1, error));
	ASSERT_TRUE(parsePlan("0;0;100\n", "route.patrol", plan2, error));

	CKaiPatrolRunner runner;
	std::vector<SRecord> fired;
	runner.setCallback(record, &fired);
	CKaiFreepoints spots;

	runner.registerNpc(1, &plan1, T, "patrol/route_3.plan");
	runner.registerNpc(2, &plan2, T, "patrol/route_3.plan");
	ASSERT_EQ(runner.watchSize(2), 2u);
	ASSERT_EQ(runner.watchLeader(2), 1u);
	runner.arrive(1, T, &spots);
	ASSERT_EQ(runner.phaseOf(2), (uint8)KAI_PATROL_PAUSE); // shared state across copies

	CKaiPatrolRunner solo;
	solo.setCallback(record, &fired);
	solo.registerNpc(1, &plan1, T);
	solo.registerNpc(2, &plan2, T); // no key: plan pointer separates the watches
	ASSERT_EQ(solo.watchSize(1), 1u);
	ASSERT_EQ(solo.watchSize(2), 1u);
	solo.arrive(1, T, &spots);
	ASSERT_EQ(solo.phaseOf(2), (uint8)KAI_PATROL_TRAVEL); // own timer stays independent
}

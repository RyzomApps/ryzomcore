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

// NPC-86: civilian danger response - unanchored civilians leave the routine
// on a nearby fight, cower at their refuge until it ends, then resume the
// slot valid at release.

#include "stdpch.h"
#include "kai_danger.h"
#include "kai_speech_throttle.h"

#include <gtest/gtest.h>

using namespace KAI_SCHEDULE;
using namespace KAI_FREEPOINT;
using namespace KAI_ROLES;
using namespace KAI_DANGER;

namespace
{
	// Waypoint intern order: wp_post = 1, wp_fire = 2, wp_well = 3.
	const char *TableCivilian =
		"06:00;12:00;work;wp_post;town\n"
		"12:00;13:00;eat;wp_fire;town\n"
		"13:00;18:00;chat;wp_well;town\n";

	const char *RefugesExact =
		"wp_post;wp_cellar;town\n"
		"wp_well;wp_cellar;town\n";

	const char *RefugesMixed =
		"wp_post;wp_cellar;town\n"
		"wp_post;wp_forest;-\n"
		"*;wp_forest;-\n";
}

TEST(KaiDanger, CivilianFleesCowersAndResumes)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableCivilian, "npc.sched", table, error)) << error;
	CKaiRefugeTable refuges;
	ASSERT_TRUE(parseRefugeTable(RefugesExact, "npc.refuge", refuges, error)) << error;

	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	ASSERT_TRUE(spots.addSpot(100, 2));
	ASSERT_TRUE(spots.addSpot(100, 3));
	CKaiRoutineController npc;
	npc.setSchedule(&table, 42);
	npc.setFreepoints(&spots, 100);

	CKaiDangerResponses danger;
	danger.setRefugeTable(&refuges);
	danger.registerNpc(42, &npc, KAI_ROLE_NPC);

	// In the work slot at the post (spot 1).
	ASSERT_EQ(npc.deriveAt(360, KAI_DAY_WORKDAY, 10800), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_EQ(npc.heldSpot(), (uint32)1);

	// Fight nearby: leaves the routine, spot goes into retention grace, the
	// refuge mapping of wp_post is the flee target.
	ASSERT_EQ(danger.fightBegin(42, 11000), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	ASSERT_EQ(danger.dangerState(42), KAI_DANGER_FLEEING);
	EXPECT_EQ(danger.refugeOf(42), "wp_cellar");
	ASSERT_FALSE(npc.hasSlot());
	ASSERT_TRUE(spots.isReservedBy(100, 1, 42, 11000));
	// A second fight event while in danger is a no-op.
	ASSERT_EQ(danger.fightBegin(42, 11050), CKaiRoutineController::KAI_ROUTINE_NONE);

	// Reaching the refuge turns fleeing into cowering.
	danger.arrival(42, 11300);
	ASSERT_EQ(danger.dangerState(42), KAI_DANGER_COWERING);

	// Boundaries do nothing while cowering (12:00 eat slot not entered).
	ASSERT_EQ(danger.onBoundary(42, 720, KAI_DAY_WORKDAY, 21600), CKaiRoutineController::KAI_ROUTINE_NONE);
	ASSERT_FALSE(npc.hasSlot());

	// Attack ends at 10:30: resume the slot valid at release (the work
	// slot), re-claim the spot, calm again.
	ASSERT_EQ(danger.fightEnd(42, 630, KAI_DAY_WORKDAY, 21600), CKaiRoutineController::KAI_ROUTINE_RESUMED);
	ASSERT_FALSE(danger.inDanger(42));
	EXPECT_EQ(danger.refugeOf(42), "");
	ASSERT_TRUE(npc.hasSlot());
	ASSERT_EQ(npc.slot().Row->Waypoint, (uint16)1);
	ASSERT_EQ(npc.heldSpot(), (uint32)1);
}

TEST(KaiDanger, AnchoredRolesAndViewersStayPut)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableCivilian, "npc.sched", table, error)) << error;
	CKaiRefugeTable refuges;
	ASSERT_TRUE(parseRefugeTable(RefugesExact, "npc.refuge", refuges, error)) << error;

	CKaiRoutineController guard, giver, viewer;
	guard.setSchedule(&table, 10);
	giver.setSchedule(&table, 11);
	viewer.setSchedule(&table, 12);

	CKaiDangerResponses danger;
	danger.setRefugeTable(&refuges);
	danger.registerNpc(10, &guard, KAI_ROLE_GUARD);
	danger.registerNpc(11, &giver, KAI_ROLE_GIVER);
	danger.registerNpc(12, &viewer, KAI_ROLE_MERCHANT);

	// All three sit in the chat slot (13:00-18:00) at 14:00.
	ASSERT_EQ(guard.deriveAt(840, KAI_DAY_WORKDAY, 25200), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_EQ(giver.deriveAt(840, KAI_DAY_WORKDAY, 25200), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_EQ(viewer.deriveAt(840, KAI_DAY_WORKDAY, 25200), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);

	// Fight at 14:10: guard and giver stay in their routine, unbothered.
	ASSERT_EQ(danger.fightBegin(10, 25800), CKaiRoutineController::KAI_ROUTINE_NONE);
	ASSERT_EQ(danger.fightBegin(11, 25800), CKaiRoutineController::KAI_ROUTINE_NONE);
	ASSERT_FALSE(danger.inDanger(10));
	ASSERT_FALSE(danger.inDanger(11));
	ASSERT_TRUE(guard.hasSlot());
	ASSERT_TRUE(giver.hasSlot());

	// An active attraction viewer stays at the attraction...
	danger.setAttractionViewer(12, true);
	ASSERT_EQ(danger.fightBegin(12, 25800), CKaiRoutineController::KAI_ROUTINE_NONE);
	ASSERT_FALSE(danger.inDanger(12));
	ASSERT_TRUE(viewer.hasSlot());
	// ...and reacts normally once the attraction ends.
	danger.setAttractionViewer(12, false);
	ASSERT_EQ(danger.fightBegin(12, 25900), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	ASSERT_TRUE(danger.inDanger(12));
	ASSERT_FALSE(viewer.hasSlot());
}

TEST(KaiDanger, GapFleeUsesAnyWaypointRefugeAndGapResumeIsNothing)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableCivilian, "npc.sched", table, error)) << error;
	CKaiRefugeTable refuges;
	ASSERT_TRUE(parseRefugeTable(RefugesMixed, "npc.refuge", refuges, error)) << error;

	CKaiRoutineController npc;
	npc.setSchedule(&table, 42);

	CKaiDangerResponses danger;
	danger.setRefugeTable(&refuges);
	danger.registerNpc(42, &npc, KAI_ROLE_NPC);

	// Fight at 18:30, in the gap after the last slot: no slot to leave, but
	// the civilian still flees (the controller interrupts even in a gap);
	// with no waypoint the '*' row gives the target.
	ASSERT_EQ(danger.fightBegin(42, 33300), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	ASSERT_EQ(danger.dangerState(42), KAI_DANGER_FLEEING);
	EXPECT_EQ(danger.refugeOf(42), "wp_forest");

	// Attack still ends in the gap: resume enters nothing, danger clears.
	ASSERT_EQ(danger.fightEnd(42, 1110, KAI_DAY_WORKDAY, 33400), CKaiRoutineController::KAI_ROUTINE_NONE);
	ASSERT_FALSE(danger.inDanger(42));
	ASSERT_FALSE(npc.hasSlot());
}

TEST(KaiDanger, ExactZoneRowWinsOverAnyZoneRow)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableCivilian, "npc.sched", table, error)) << error;
	CKaiRefugeTable refuges;
	ASSERT_TRUE(parseRefugeTable(RefugesMixed, "npc.refuge", refuges, error)) << error;

	CKaiRoutineController npc;
	npc.setSchedule(&table, 42);

	CKaiDangerResponses danger;
	danger.setRefugeTable(&refuges);
	danger.registerNpc(42, &npc, KAI_ROLE_MERCHANT);

	// Fight at the post (zone town): the exact-zone wp_post row wins over
	// the any-zone wp_post row and over the '*' row.
	ASSERT_EQ(npc.deriveAt(360, KAI_DAY_WORKDAY, 10800), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_EQ(danger.fightBegin(42, 11000), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	EXPECT_EQ(danger.refugeOf(42), "wp_cellar");

	// Standalone lookup: an unmatched waypoint falls back to the '*' row.
	std::string refuge;
	ASSERT_TRUE(refuges.findRefuge("wp_other", "town", refuge));
	EXPECT_EQ(refuge, "wp_forest");
	ASSERT_TRUE(refuges.findRefuge("", "matis", refuge));
	EXPECT_EQ(refuge, "wp_forest");
}

TEST(KaiDanger, RefugeTableParser)
{
	std::string error;

	// empty file is a valid empty table
	{
		CKaiRefugeTable refuges;
		ASSERT_TRUE(parseRefugeTable("# nothing here\n\n", "empty.refuge", refuges, error));
		EXPECT_EQ(refuges.rowCount(), (size_t)0);
		std::string refuge;
		EXPECT_FALSE(refuges.findRefuge("wp_post", "town", refuge));
	}

	// bad field count
	{
		CKaiRefugeTable refuges;
		ASSERT_FALSE(parseRefugeTable("wp_post;wp_cellar\n", "bad.refuge", refuges, error));
		EXPECT_NE(error.find("bad.refuge:1: expected 3 fields"), std::string::npos) << error;
		EXPECT_EQ(refuges.rowCount(), (size_t)0);
	}
	// '*' is not a refuge name
	{
		CKaiRefugeTable refuges;
		ASSERT_FALSE(parseRefugeTable("wp_post;*;town\n", "bad.refuge", refuges, error));
		EXPECT_NE(error.find("bad.refuge:1: '*' is only allowed as the from name"), std::string::npos) << error;
	}
	// bad zone name
	{
		CKaiRefugeTable refuges;
		ASSERT_FALSE(parseRefugeTable("wp_post;wp_cellar;bad zone\n", "bad.refuge", refuges, error));
		EXPECT_NE(error.find("invalid zone name 'bad zone'"), std::string::npos) << error;
	}
	// duplicate (from, zone) mapping
	{
		CKaiRefugeTable refuges;
		ASSERT_FALSE(parseRefugeTable("wp_post;wp_cellar;town\nwp_post;wp_forest;town\n", "bad.refuge", refuges, error));
		EXPECT_NE(error.find("bad.refuge:2: duplicate refuge mapping (wp_post, town)"), std::string::npos) << error;
	}
	// comments and blanks are skipped, line numbers keep counting
	{
		CKaiRefugeTable refuges;
		ASSERT_FALSE(parseRefugeTable("# head\n\nwp_post;wp_cellar;town\n# mid\nbad name;wp_x;-\n", "bad.refuge", refuges, error));
		EXPECT_NE(error.find("bad.refuge:5: invalid from waypoint name 'bad name'"), std::string::npos) << error;
	}
}

TEST(KaiDanger, DespawnAndRegistrationHousekeeping)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableCivilian, "npc.sched", table, error)) << error;
	CKaiRefugeTable refuges;
	ASSERT_TRUE(parseRefugeTable(RefugesExact, "npc.refuge", refuges, error)) << error;

	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	CKaiRoutineController npc;
	npc.setSchedule(&table, 42);
	npc.setFreepoints(&spots, 100);

	CKaiDangerResponses danger;
	danger.setRefugeTable(&refuges);
	danger.registerNpc(42, &npc, KAI_ROLE_NPC);
	ASSERT_EQ(npc.deriveAt(360, KAI_DAY_WORKDAY, 10800), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_EQ(danger.fightBegin(42, 11000), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);

	// Despawn while fleeing: routine stopped, danger cleared, the post spot
	// is reserved by grace and frees afterwards.
	ASSERT_EQ(danger.despawn(42, 11200), CKaiRoutineController::KAI_ROUTINE_STOPPED);
	ASSERT_FALSE(danger.inDanger(42));
	ASSERT_TRUE(danger.isRegistered(42));
	ASSERT_TRUE(spots.isReservedBy(100, 1, 42, 11200));
	ASSERT_EQ(spots.ownerOf(100, 1, 11501), KAI_FREEPOINT_FREE);

	// Unknown aliases do nothing; unregister drops the NPC.
	ASSERT_EQ(danger.fightBegin(7, 11200), CKaiRoutineController::KAI_ROUTINE_NONE);
	ASSERT_EQ(danger.fightEnd(7, 630, KAI_DAY_WORKDAY, 11200), CKaiRoutineController::KAI_ROUTINE_NONE);
	ASSERT_EQ(danger.despawn(7, 11200), CKaiRoutineController::KAI_ROUTINE_NONE);
	ASSERT_EQ(danger.dangerState(7), KAI_DANGER_CALM);
	EXPECT_EQ(danger.refugeOf(7), "");
	danger.unregisterNpc(42);
	ASSERT_FALSE(danger.isRegistered(42));
	ASSERT_EQ(danger.registeredCount(), (size_t)0);
}

TEST(KaiDanger, PanicSpeechSharesTheGroupBudget)
{
	// NPC-212: danger speech runs through the shared conflict episode: the same
	// cry from another emitter is suppressed by the duplicate window, a new
	// cower line is spaced by the fear window, and a fresh episode resets both.
	KAI_SPEECH::CKaiSpeechThrottle throttle;
	const KAI_SPEECH::SThrottleConfig cfg;
	const uint64 sec = KAI_SPEECH::KAI_SPEECH_TICKS_PER_SECOND;
	ASSERT_EQ(throttle.allowUtterance(1, 7, KAI_SPEECH::KAI_SPEECH_EPISODE_DANGER, "The guards! Run!", 0, cfg),
		KAI_SPEECH::KAI_SPEECH_ALLOW);
	ASSERT_EQ(throttle.allowUtterance(1, 7, KAI_SPEECH::KAI_SPEECH_EPISODE_DANGER, "The guards! Run!", 20 * sec, cfg),
		KAI_SPEECH::KAI_SPEECH_SUPPRESS_DUPLICATE);
	ASSERT_EQ(throttle.allowUtterance(1, 7, KAI_SPEECH::KAI_SPEECH_EPISODE_DANGER, "Back to the refuge!", 25 * sec, cfg),
		KAI_SPEECH::KAI_SPEECH_SUPPRESS_FEAR);
	// After the episode and the repeat window the group speaks freely again.
	ASSERT_EQ(throttle.allowUtterance(1, 7, KAI_SPEECH::KAI_SPEECH_EPISODE_GENERAL, "Back to the refuge!", 130 * sec, cfg),
		KAI_SPEECH::KAI_SPEECH_ALLOW);
}

TEST(KaiDanger, OngoingFightGate)
{
	// NPC-246: a calm civilian inside a fight's radius reacts, an already
	// fleeing one, an attraction viewer, a busy NPC and anything outside the
	// radius stays calm.
	EXPECT_TRUE(shouldReactToOngoingFight(true, false, false, false, 3.0, 4.0, 10.0));
	EXPECT_FALSE(shouldReactToOngoingFight(false, false, false, false, 0.0, 0.0, 10.0));
	EXPECT_FALSE(shouldReactToOngoingFight(true, true, false, false, 0.0, 0.0, 10.0));
	EXPECT_FALSE(shouldReactToOngoingFight(true, false, true, false, 0.0, 0.0, 10.0));
	EXPECT_FALSE(shouldReactToOngoingFight(true, false, false, true, 0.0, 0.0, 10.0));
	EXPECT_FALSE(shouldReactToOngoingFight(true, false, false, false, 3.0, 4.0, 4.9));
	EXPECT_FALSE(shouldReactToOngoingFight(true, false, false, false, 0.0, 0.0, 0.0));
}

TEST(KaiDanger, EntersOngoingFightAfterStartFlees)
{
	// NPC-246: a fight started while the civilian was outside the radius did
	// not reach it; when it later walks into the area the ongoing-fight gate
	// fires the danger response and interrupts its routine.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableCivilian, "npc.sched", table, error)) << error;
	CKaiRefugeTable refuges;
	ASSERT_TRUE(parseRefugeTable(RefugesExact, "npc.refuge", refuges, error)) << error;
	CKaiRoutineController npc;
	npc.setSchedule(&table, 42);
	CKaiDangerResponses danger;
	danger.setRefugeTable(&refuges);
	danger.registerNpc(42, &npc, KAI_ROLE_NPC);
	ASSERT_EQ(npc.deriveAt(360, KAI_DAY_WORKDAY, 10800), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);

	// At fight start the civilian is 30 m away: outside the 25 m radius, calm.
	EXPECT_FALSE(shouldReactToOngoingFight(true, danger.inDanger(42), danger.isAttractionViewer(42),
		false, 30.0, 0.0, 25.0));
	EXPECT_TRUE(npc.hasSlot());
	EXPECT_FALSE(danger.inDanger(42));

	// It walks into the area: the scan gate allows the reaction and the
	// normal danger trigger interrupts its routine.
	ASSERT_TRUE(shouldReactToOngoingFight(true, danger.inDanger(42), danger.isAttractionViewer(42),
		false, 10.0, 0.0, 25.0));
	ASSERT_EQ(danger.fightBegin(42, 12000), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	EXPECT_EQ(danger.dangerState(42), KAI_DANGER_FLEEING);
	EXPECT_EQ(danger.refugeOf(42), "wp_cellar");
	EXPECT_FALSE(npc.hasSlot());
}

TEST(KaiDanger, ChooseNextRefugeFurtherFromThreat)
{
	std::vector<SRefugeCandidate> candidates;
	candidates.push_back(SRefugeCandidate("wp_current", -10.0, 0.0));
	candidates.push_back(SRefugeCandidate("wp_side", 5.0, 0.0));
	candidates.push_back(SRefugeCandidate("wp_far", 20.0, 0.0));
	std::string chosen;
	double tx = 0.0, ty = 0.0;
	// The candidate matching the current refuge is ignored; the farthest
	// target from the threat wins.
	EXPECT_TRUE(chooseNextRefuge(0.0, 0.0, 0.0, 0.0, 60.0, 2.0, "wp_current", candidates, chosen, tx, ty));
	EXPECT_EQ(chosen, "wp_far");
	EXPECT_DOUBLE_EQ(tx, 20.0);
	EXPECT_DOUBLE_EQ(ty, 0.0);

	// The target is clamped to the flee max distance from the NPC.
	std::vector<SRefugeCandidate> farCandidates;
	farCandidates.push_back(SRefugeCandidate("wp_far", 300.0, 0.0));
	EXPECT_TRUE(chooseNextRefuge(0.0, 0.0, -100.0, 0.0, 60.0, 2.0, "wp_current", farCandidates, chosen, tx, ty));
	EXPECT_EQ(chosen, "wp_far");
	EXPECT_DOUBLE_EQ(tx, 60.0);
	EXPECT_DOUBLE_EQ(ty, 0.0);

	// None farther (or only the current refuge): stay at the safe spot.
	std::vector<SRefugeCandidate> nearCandidates;
	nearCandidates.push_back(SRefugeCandidate("wp_near", 1.0, 0.0));
	EXPECT_FALSE(chooseNextRefuge(0.0, 0.0, 0.0, 0.0, 60.0, 2.0, "wp_current", nearCandidates, chosen, tx, ty));
	std::vector<SRefugeCandidate> currentOnly;
	currentOnly.push_back(SRefugeCandidate("wp_current", -10.0, 0.0));
	EXPECT_FALSE(chooseNextRefuge(0.0, 0.0, 0.0, 0.0, 60.0, 2.0, "wp_current", currentOnly, chosen, tx, ty));
}

TEST(KaiDanger, FurtherFleeHopIsBoundedAndResetsOnRelease)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableCivilian, "npc.sched", table, error)) << error;
	CKaiRoutineController npc;
	npc.setSchedule(&table, 42);
	ASSERT_EQ(npc.deriveAt(360, KAI_DAY_WORKDAY, 10800), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	CKaiDangerResponses danger;
	danger.registerNpc(42, &npc, KAI_ROLE_NPC);
	ASSERT_EQ(danger.fightBegin(42, 11000), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	danger.arrival(42, 11200);
	ASSERT_EQ(danger.dangerState(42), KAI_DANGER_COWERING);
	EXPECT_EQ(danger.hopCount(42), (uint32)0);
	EXPECT_TRUE(danger.canReroute(42, 2, 11300));

	// First hop: another refuge, back to fleeing, cooldown starts.
	ASSERT_TRUE(danger.reroute(42, "wp_forest", 2, 11300, 100));
	EXPECT_EQ(danger.dangerState(42), KAI_DANGER_FLEEING);
	EXPECT_EQ(danger.refugeOf(42), "wp_forest");
	EXPECT_EQ(danger.hopCount(42), (uint32)1);
	EXPECT_FALSE(danger.canReroute(42, 2, 11350));
	EXPECT_FALSE(danger.reroute(42, "wp_forest", 2, 11350, 100));
	// A different refuge while cooling down still waits.
	EXPECT_FALSE(danger.reroute(42, "wp_cave", 2, 11350, 100));
	// After the cooldown the second (last) hop is allowed.
	EXPECT_TRUE(danger.reroute(42, "wp_cave", 2, 11400, 100));
	EXPECT_EQ(danger.hopCount(42), (uint32)2);
	EXPECT_FALSE(danger.canReroute(42, 2, 20000));
	EXPECT_FALSE(danger.reroute(42, "wp_other", 2, 20000, 100));

	// No qualifying candidate defers the next attempt without a hop.
	danger.arrival(42, 20000);
	danger.deferReroute(42, 20000, 100);
	EXPECT_EQ(danger.hopCount(42), (uint32)2);
	EXPECT_FALSE(danger.canReroute(42, 3, 20050));
	EXPECT_TRUE(danger.canReroute(42, 3, 20100));
	EXPECT_FALSE(danger.canReroute(42, 2, 20100));

	// Fight end clears the hop count for the next danger episode.
	ASSERT_EQ(danger.fightEnd(42, 630, KAI_DAY_WORKDAY, 20100), CKaiRoutineController::KAI_ROUTINE_RESUMED);
	EXPECT_EQ(danger.hopCount(42), (uint32)0);
	EXPECT_FALSE(danger.canReroute(42, 2, 20200));
}

TEST(KaiDanger, FleeTargetClamp)
{
	double tx = 0.0, ty = 0.0;

	// Unbounded (0) and negative limits return the refuge itself.
	clampFleeTarget(0.0, 0.0, 300.0, 400.0, 0.0, tx, ty);
	EXPECT_DOUBLE_EQ(tx, 300.0);
	EXPECT_DOUBLE_EQ(ty, 400.0);
	clampFleeTarget(0.0, 0.0, 300.0, 400.0, -5.0, tx, ty);
	EXPECT_DOUBLE_EQ(tx, 300.0);
	EXPECT_DOUBLE_EQ(ty, 400.0);

	// A refuge already within the limit is used unchanged.
	clampFleeTarget(10.0, 0.0, 25.0, 0.0, 60.0, tx, ty);
	EXPECT_DOUBLE_EQ(tx, 25.0);
	EXPECT_DOUBLE_EQ(ty, 0.0);
	clampFleeTarget(10.0, 0.0, 70.0, 0.0, 60.0, tx, ty);
	EXPECT_DOUBLE_EQ(tx, 70.0);
	EXPECT_DOUBLE_EQ(ty, 0.0);

	// A farther refuge is clamped to the limit on the way to it.
	clampFleeTarget(0.0, 0.0, 300.0, 400.0, 60.0, tx, ty);
	EXPECT_DOUBLE_EQ(tx, 36.0);
	EXPECT_DOUBLE_EQ(ty, 48.0);
	EXPECT_NEAR(sqrt(tx * tx + ty * ty), 60.0, 1e-9);

	// Standing on the refuge returns the refuge itself (no NaN scaling).
	clampFleeTarget(300.0, 400.0, 300.0, 400.0, 60.0, tx, ty);
	EXPECT_DOUBLE_EQ(tx, 300.0);
	EXPECT_DOUBLE_EQ(ty, 400.0);
}

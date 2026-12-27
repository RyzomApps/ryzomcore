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

// NPC-77: viewer attraction points.

#include "stdpch.h"
#include "kai_attraction.h"

#include <gtest/gtest.h>

using namespace KAI_ATTRACTION;

namespace
{

SKaiAttractionParams makeParams(uint32 capacity = 2, uint32 assignIntervalTicks = 50)
{
	SKaiAttractionParams params;
	params.Radius = 20.0;
	params.StandRadius = 3.0;
	params.Capacity = capacity;
	params.DurationTicks = 600;
	params.WatchTicks = 200;
	params.CooldownTicks = 300;
	params.AssignIntervalTicks = assignIntervalTicks;
	return params;
}

SKaiAttractionCandidate makeCandidate(uint32 alias, double x, double y, bool free = true)
{
	SKaiAttractionCandidate candidate;
	candidate.Alias = alias;
	candidate.X = x;
	candidate.Y = y;
	candidate.Free = free;
	return candidate;
}

} // namespace

TEST(KaiAttraction, ValidatesAndCreatesViewingSpots)
{
	CKaiAttractionManager manager;
	SKaiAttractionParams params = makeParams();

	// Invalid arguments are refused and create nothing.
	EXPECT_FALSE(manager.startEvent(0, 100.0, 100.0, params, 1000));
	params.Capacity = 0;
	EXPECT_FALSE(manager.startEvent(500, 100.0, 100.0, params, 1000));
	params.Capacity = (uint32)KAI_ATTRACTION_MAX_CAPACITY + 1;
	EXPECT_FALSE(manager.startEvent(500, 100.0, 100.0, params, 1000));
	params = makeParams();
	params.Radius = 0.0;
	EXPECT_FALSE(manager.startEvent(500, 100.0, 100.0, params, 1000));
	params = makeParams();
	params.StandRadius = -1.0;
	EXPECT_FALSE(manager.startEvent(500, 100.0, 100.0, params, 1000));
	params = makeParams();
	params.DurationTicks = 0;
	EXPECT_FALSE(manager.startEvent(500, 100.0, 100.0, params, 1000));
	params = makeParams();
	params.WatchTicks = 0;
	EXPECT_FALSE(manager.startEvent(500, 100.0, 100.0, params, 1000));
	EXPECT_EQ(manager.activeEventCount(), (size_t)0);

	// A valid event registers one viewing spot per capacity slot.
	params = makeParams();
	ASSERT_TRUE(manager.startEvent(500, 100.0, 100.0, params, 1000));
	EXPECT_EQ(manager.activeEventCount(), (size_t)1);
	EXPECT_TRUE(manager.hasEvent(500));
	EXPECT_FALSE(manager.hasEvent(501));
	// A second start with the same id while active is refused.
	EXPECT_FALSE(manager.startEvent(500, 100.0, 100.0, params, 1010));
	EXPECT_EQ(manager.spots().spotCount(500), (size_t)2);
	EXPECT_EQ(manager.spots().ownerOf(500, 1, 1000), KAI_FREEPOINT::KAI_FREEPOINT_FREE);
	EXPECT_EQ(manager.spots().ownerOf(500, 2, 1000), KAI_FREEPOINT::KAI_FREEPOINT_FREE);

	const SKaiAttractionEvent *event = manager.findEvent(500);
	ASSERT_TRUE(event != NULL);
	EXPECT_DOUBLE_EQ(event->Radius, 20.0);
	EXPECT_EQ(event->Capacity, (uint32)2);
	EXPECT_EQ(event->ViewerCount, (uint32)0);
	EXPECT_EQ(event->StartTick, (uint64)1000);
	EXPECT_EQ(event->EndTick, (uint64)1600);
	EXPECT_EQ(event->NextAssignTick, (uint64)1000);
	EXPECT_TRUE(manager.wantsViewers(1000));

	// An empty candidate list still advances the assign interval.
	std::vector<SKaiAttractionCandidate> candidates;
	std::vector<SKaiAttractionAssignment> assigned;
	EXPECT_EQ(manager.assignViewers(1000, candidates, assigned), (size_t)0);
	EXPECT_EQ(assigned.size(), (size_t)0);
	EXPECT_FALSE(manager.wantsViewers(1049));
	EXPECT_TRUE(manager.wantsViewers(1050));
	// The event end itself ends the assign window even before update().
	EXPECT_FALSE(manager.wantsViewers(1600));
}

TEST(KaiAttraction, PicksClosestFreeCandidatesWithinRadius)
{
	CKaiAttractionManager manager;
	SKaiAttractionParams params = makeParams(2);
	ASSERT_TRUE(manager.startEvent(500, 100.0, 100.0, params, 1000));

	std::vector<SKaiAttractionCandidate> candidates;
	candidates.push_back(makeCandidate(101, 105.0, 100.0));         // dist 5, tie with 106: alias wins
	candidates.push_back(makeCandidate(102, 100.0, 104.0));         // dist 4
	candidates.push_back(makeCandidate(103, 130.0, 100.0));         // outside radius 20
	candidates.push_back(makeCandidate(104, 100.0, 101.0));         // dist 1
	candidates.push_back(makeCandidate(105, 100.0, 100.0, false));  // busy: not free
	candidates.push_back(makeCandidate(106, 105.0, 100.0));         // dist 5, tie with 101
	candidates.push_back(makeCandidate(500, 100.0, 100.0));         // event source watches nothing
	candidates.push_back(makeCandidate(0, 100.0, 100.0));           // invalid alias

	std::vector<SKaiAttractionAssignment> assigned;
	EXPECT_EQ(manager.assignViewers(1000, candidates, assigned), (size_t)2);
	ASSERT_EQ(assigned.size(), (size_t)2);
	// Ranking: 104 (dist 1), 102 (dist 4); capacity 2 is full.
	EXPECT_EQ(assigned[0].Alias, (uint32)104);
	EXPECT_EQ(assigned[0].EventId, (uint32)500);
	EXPECT_EQ(assigned[0].SpotId, (uint32)1);
	EXPECT_NEAR(assigned[0].TargetX, 103.0, 1e-9); // spot 1: angle 0
	EXPECT_NEAR(assigned[0].TargetY, 100.0, 1e-9);
	EXPECT_DOUBLE_EQ(assigned[0].EventX, 100.0);
	EXPECT_DOUBLE_EQ(assigned[0].EventY, 100.0);
	EXPECT_EQ(assigned[0].WatchUntilTick, (uint64)1200); // min(1000 + 200, 1600)

	EXPECT_EQ(assigned[1].Alias, (uint32)102);
	EXPECT_EQ(assigned[1].SpotId, (uint32)2);
	EXPECT_NEAR(assigned[1].TargetX, 97.0, 1e-9); // spot 2: angle pi
	EXPECT_NEAR(assigned[1].TargetY, 100.0, 1e-9);
	EXPECT_EQ(assigned[1].WatchUntilTick, (uint64)1200);

	// Spot ownership and viewer state match the assignments.
	EXPECT_EQ(manager.spots().ownerOf(500, 1, 1000), (uint32)104);
	EXPECT_EQ(manager.spots().ownerOf(500, 2, 1000), (uint32)102);
	EXPECT_EQ(manager.viewerCount(), (size_t)2);
	EXPECT_TRUE(manager.isWatching(104));
	EXPECT_TRUE(manager.isWatching(102));
	EXPECT_FALSE(manager.isWatching(101));
	EXPECT_FALSE(manager.isWatching(103));
	EXPECT_FALSE(manager.isWatching(105));
	EXPECT_FALSE(manager.isWatching(500));

	SKaiAttractionViewer viewer;
	ASSERT_TRUE(manager.viewerOf(104, viewer));
	EXPECT_EQ(viewer.EventId, (uint32)500);
	EXPECT_EQ(viewer.SpotId, (uint32)1);
	EXPECT_EQ(viewer.WatchUntilTick, (uint64)1200);
	EXPECT_DOUBLE_EQ(viewer.EventX, 100.0);
	EXPECT_DOUBLE_EQ(viewer.EventY, 100.0);
	EXPECT_FALSE(manager.viewerOf(101, viewer));

	const SKaiAttractionEvent *event = manager.findEvent(500);
	ASSERT_TRUE(event != NULL);
	EXPECT_EQ(event->ViewerCount, (uint32)2);
	// Full capacity: nothing due, another call assigns nobody.
	EXPECT_FALSE(manager.wantsViewers(1000));
	std::vector<SKaiAttractionAssignment> again;
	EXPECT_EQ(manager.assignViewers(1000, candidates, again), (size_t)0);
	EXPECT_EQ(again.size(), (size_t)0);
}

TEST(KaiAttraction, EqualDistanceTieBreaksByAlias)
{
	CKaiAttractionManager manager;
	SKaiAttractionParams params = makeParams(1);
	ASSERT_TRUE(manager.startEvent(950, 100.0, 100.0, params, 1000));

	std::vector<SKaiAttractionCandidate> candidates;
	candidates.push_back(makeCandidate(60, 100.0, 102.0));
	candidates.push_back(makeCandidate(40, 100.0, 102.0)); // same distance, lower alias
	std::vector<SKaiAttractionAssignment> assigned;
	ASSERT_EQ(manager.assignViewers(1000, candidates, assigned), (size_t)1);
	ASSERT_EQ(assigned.size(), (size_t)1);
	EXPECT_EQ(assigned[0].Alias, (uint32)40);
}

TEST(KaiAttraction, WatchEndReleasesIntoCooldownAndRefills)
{
	CKaiAttractionManager manager;
	SKaiAttractionParams params = makeParams(2);
	params.DurationTicks = 1000; // event ends at 2000
	params.WatchTicks = 200;
	params.CooldownTicks = 300;
	ASSERT_TRUE(manager.startEvent(600, 0.0, 0.0, params, 1000));

	std::vector<SKaiAttractionCandidate> candidates;
	candidates.push_back(makeCandidate(1, 1.0, 0.0));
	candidates.push_back(makeCandidate(2, 2.0, 0.0));
	candidates.push_back(makeCandidate(3, 3.0, 0.0));

	std::vector<SKaiAttractionAssignment> assigned;
	ASSERT_EQ(manager.assignViewers(1000, candidates, assigned), (size_t)2);
	ASSERT_EQ(assigned.size(), (size_t)2);
	EXPECT_EQ(assigned[0].Alias, (uint32)1);
	EXPECT_EQ(assigned[1].Alias, (uint32)2);
	EXPECT_EQ(manager.spots().ownerOf(600, 1, 1000), (uint32)1);
	EXPECT_EQ(manager.spots().ownerOf(600, 2, 1000), (uint32)2);

	// One tick before the watch ends: nobody is released.
	std::vector<SKaiAttractionRelease> released;
	EXPECT_FALSE(manager.update(1199, released));
	EXPECT_EQ(released.size(), (size_t)0);
	EXPECT_TRUE(manager.isWatching(1));
	EXPECT_TRUE(manager.isWatching(2));

	// At 1200 both watches end: spots are free at once (grace 0), both
	// NPCs are on cooldown until 1500.
	EXPECT_TRUE(manager.update(1200, released));
	ASSERT_EQ(released.size(), (size_t)2);
	EXPECT_EQ(released[0].Alias, (uint32)1);
	EXPECT_EQ(released[1].Alias, (uint32)2);
	EXPECT_EQ(released[0].EventId, (uint32)600);
	EXPECT_FALSE(manager.isWatching(1));
	EXPECT_FALSE(manager.isWatching(2));
	EXPECT_TRUE(manager.isOnCooldown(1, 1499));
	EXPECT_TRUE(manager.isOnCooldown(2, 1499));
	EXPECT_FALSE(manager.isOnCooldown(1, 1500));
	EXPECT_FALSE(manager.isOnCooldown(2, 1500));
	EXPECT_EQ(manager.spots().ownerOf(600, 1, 1200), KAI_FREEPOINT::KAI_FREEPOINT_FREE);
	EXPECT_EQ(manager.spots().ownerOf(600, 2, 1200), KAI_FREEPOINT::KAI_FREEPOINT_FREE);

	// Event still active: the next due pass fills the free slots. 1 and 2
	// are cooling down, so only 3 is picked, at spot 1.
	EXPECT_TRUE(manager.wantsViewers(1200));
	std::vector<SKaiAttractionAssignment> refill;
	ASSERT_EQ(manager.assignViewers(1200, candidates, refill), (size_t)1);
	ASSERT_EQ(refill.size(), (size_t)1);
	EXPECT_EQ(refill[0].Alias, (uint32)3);
	EXPECT_EQ(refill[0].SpotId, (uint32)1);
	EXPECT_EQ(refill[0].WatchUntilTick, (uint64)1400);
	EXPECT_EQ(manager.spots().ownerOf(600, 1, 1200), (uint32)3);
	EXPECT_EQ(manager.findEvent(600)->ViewerCount, (uint32)1);

	// At 1400 viewer 3 finishes as well; nobody else is free (1, 2, 3 all
	// have cooldowns running), so no assignment at 1400.
	released.clear();
	EXPECT_TRUE(manager.update(1400, released));
	ASSERT_EQ(released.size(), (size_t)1);
	EXPECT_EQ(released[0].Alias, (uint32)3);
	std::vector<SKaiAttractionAssignment> none;
	EXPECT_EQ(manager.assignViewers(1400, candidates, none), (size_t)0);
	// At 1500 the cooldowns of 1 and 2 ended, the assign timer is due and
	// the event still runs until 2000: one of them is picked again.
	EXPECT_FALSE(manager.isOnCooldown(1, 1500));
	std::vector<SKaiAttractionAssignment> later;
	EXPECT_GE(manager.assignViewers(1500, candidates, later), (size_t)1);
	ASSERT_FALSE(later.empty());
	EXPECT_TRUE(later[0].Alias == 1 || later[0].Alias == 2);
}

TEST(KaiAttraction, EventEndReleasesAllAndCapsWatchTime)
{
	CKaiAttractionManager manager;
	SKaiAttractionParams params = makeParams(2);
	params.DurationTicks = 500;  // ends at 1500
	params.WatchTicks = 1000;    // longer than the event
	params.CooldownTicks = 250;
	ASSERT_TRUE(manager.startEvent(700, 50.0, 50.0, params, 1000));

	std::vector<SKaiAttractionCandidate> candidates;
	candidates.push_back(makeCandidate(10, 51.0, 50.0));
	candidates.push_back(makeCandidate(11, 52.0, 50.0));
	std::vector<SKaiAttractionAssignment> assigned;
	ASSERT_EQ(manager.assignViewers(1000, candidates, assigned), (size_t)2);
	// Watch time is capped by the event end.
	EXPECT_EQ(assigned[0].WatchUntilTick, (uint64)1500);
	EXPECT_EQ(assigned[1].WatchUntilTick, (uint64)1500);

	std::vector<SKaiAttractionRelease> released;
	EXPECT_FALSE(manager.update(1499, released));
	EXPECT_EQ(released.size(), (size_t)0);
	EXPECT_TRUE(manager.hasEvent(700));
	EXPECT_TRUE(manager.isWatching(10));

	EXPECT_TRUE(manager.update(1500, released));
	ASSERT_EQ(released.size(), (size_t)2);
	EXPECT_EQ(released[0].Alias, (uint32)10);
	EXPECT_EQ(released[1].Alias, (uint32)11);
	EXPECT_FALSE(manager.hasEvent(700));
	EXPECT_EQ(manager.activeEventCount(), (size_t)0);
	EXPECT_EQ(manager.viewerCount(), (size_t)0);
	EXPECT_FALSE(manager.isWatching(10));
	EXPECT_TRUE(manager.isOnCooldown(10, 1749));
	EXPECT_FALSE(manager.isOnCooldown(10, 1750));
	EXPECT_EQ(manager.spots().ownerOf(700, 1, 1500), KAI_FREEPOINT::KAI_FREEPOINT_FREE);
	EXPECT_EQ(manager.spots().ownerOf(700, 2, 1500), KAI_FREEPOINT::KAI_FREEPOINT_FREE);

	// Early end (source fight over) releases the viewers immediately.
	params = makeParams(1);
	params.DurationTicks = 1000;
	params.WatchTicks = 300;
	ASSERT_TRUE(manager.startEvent(701, 0.0, 0.0, params, 2000));
	std::vector<SKaiAttractionCandidate> one;
	one.push_back(makeCandidate(20, 1.0, 0.0));
	std::vector<SKaiAttractionAssignment> early;
	ASSERT_EQ(manager.assignViewers(2000, one, early), (size_t)1);
	EXPECT_TRUE(manager.isWatching(20));
	released.clear();
	EXPECT_TRUE(manager.endEvent(701, 2100, released));
	ASSERT_EQ(released.size(), (size_t)1);
	EXPECT_EQ(released[0].Alias, (uint32)20);
	EXPECT_EQ(released[0].EventId, (uint32)701);
	EXPECT_FALSE(manager.hasEvent(701));
	EXPECT_FALSE(manager.isWatching(20));
	EXPECT_EQ(manager.spots().ownerOf(701, 1, 2100), KAI_FREEPOINT::KAI_FREEPOINT_FREE);
	EXPECT_FALSE(manager.endEvent(701, 2100, released)); // already gone

	// Despawn/unbind removes the viewer and frees the spot.
	ASSERT_TRUE(manager.startEvent(702, 0.0, 0.0, params, 3000));
	std::vector<SKaiAttractionCandidate> two;
	two.push_back(makeCandidate(30, 1.0, 0.0));
	std::vector<SKaiAttractionAssignment> gone;
	ASSERT_EQ(manager.assignViewers(3000, two, gone), (size_t)1);
	released.clear();
	EXPECT_TRUE(manager.removeNpc(30, 3050, released));
	ASSERT_EQ(released.size(), (size_t)1);
	EXPECT_FALSE(manager.isWatching(30));
	EXPECT_EQ(manager.spots().ownerOf(702, 1, 3050), KAI_FREEPOINT::KAI_FREEPOINT_FREE);
	EXPECT_EQ(manager.findEvent(702)->ViewerCount, (uint32)0);
	EXPECT_FALSE(manager.removeNpc(30, 3050, released)); // no longer a viewer
}

TEST(KaiAttraction, MultipleEventsPickDistinctCandidates)
{
	CKaiAttractionManager manager;
	SKaiAttractionParams params = makeParams(1);
	params.DurationTicks = 1000;
	ASSERT_TRUE(manager.startEvent(800, 0.0, 0.0, params, 1000));
	ASSERT_TRUE(manager.startEvent(801, 2.0, 0.0, params, 1000));

	std::vector<SKaiAttractionCandidate> candidates;
	candidates.push_back(makeCandidate(1, 1.0, 0.0));
	candidates.push_back(makeCandidate(2, 1.5, 0.0));
	std::vector<SKaiAttractionAssignment> assigned;
	ASSERT_EQ(manager.assignViewers(1000, candidates, assigned), (size_t)2);
	ASSERT_EQ(assigned.size(), (size_t)2);
	// Event 800 is visited first and takes the closest candidate (1 at
	// dist 1, alias 1); event 801 then takes 2.
	EXPECT_EQ(assigned[0].EventId, (uint32)800);
	EXPECT_EQ(assigned[0].Alias, (uint32)1);
	EXPECT_EQ(assigned[1].EventId, (uint32)801);
	EXPECT_EQ(assigned[1].Alias, (uint32)2);
	EXPECT_EQ(manager.spots().ownerOf(800, 1, 1000), (uint32)1);
	EXPECT_EQ(manager.spots().ownerOf(801, 1, 1000), (uint32)2);
	// The source id 800 itself is never chosen if offered as candidate.
	EXPECT_FALSE(manager.isWatching(800));
}

TEST(KaiAttraction, FullViewingSpotsBlockAssignment)
{
	CKaiAttractionManager manager;
	SKaiAttractionParams params = makeParams(2);
	ASSERT_TRUE(manager.startEvent(900, 10.0, 10.0, params, 1000));

	// Spot 1 of the event cell is held by an external owner: only spot 2
	// can be claimed by viewers.
	ASSERT_EQ(manager.spots().claim(900, 1, 9999, 1000, 10000, 0), KAI_FREEPOINT::KAI_CLAIM_OK);
	std::vector<SKaiAttractionCandidate> candidates;
	candidates.push_back(makeCandidate(1, 11.0, 10.0));
	candidates.push_back(makeCandidate(2, 12.0, 10.0));
	std::vector<SKaiAttractionAssignment> assigned;
	ASSERT_EQ(manager.assignViewers(1000, candidates, assigned), (size_t)1);
	ASSERT_EQ(assigned.size(), (size_t)1);
	EXPECT_EQ(assigned[0].Alias, (uint32)1);
	EXPECT_EQ(assigned[0].SpotId, (uint32)2);
	EXPECT_EQ(manager.findEvent(900)->ViewerCount, (uint32)1);

	// One capacity slot is left, but no free viewing spot: nothing is
	// claimed, the next candidate stays in its routine.
	EXPECT_TRUE(manager.wantsViewers(1050));
	std::vector<SKaiAttractionAssignment> none;
	EXPECT_EQ(manager.assignViewers(1050, candidates, none), (size_t)0);
	EXPECT_EQ(none.size(), (size_t)0);
	EXPECT_FALSE(manager.isWatching(2));
	EXPECT_EQ(manager.findEvent(900)->ViewerCount, (uint32)1);
}

TEST(KaiAttraction, StaleSpotsBeyondCapacityAreNotUsed)
{
	CKaiAttractionManager manager;
	SKaiAttractionParams params = makeParams(4);
	ASSERT_TRUE(manager.startEvent(950, 10.0, 10.0, params, 1000));
	std::vector<SKaiAttractionCandidate> candidates;
	candidates.push_back(makeCandidate(1, 11.0, 10.0));
	std::vector<SKaiAttractionAssignment> assigned;
	ASSERT_EQ(manager.assignViewers(1000, candidates, assigned), (size_t)1);
	EXPECT_EQ(assigned[0].SpotId, (uint32)1);

	// End the wide event and start a new one under the same id with a
	// smaller capacity. The cell still holds the old spots 2..4; only the
	// new event's spot 1 may be used.
	std::vector<SKaiAttractionRelease> released;
	ASSERT_TRUE(manager.endEvent(950, 1100, released));
	ASSERT_EQ(released.size(), (size_t)1);
	params = makeParams(1);
	ASSERT_TRUE(manager.startEvent(950, 10.0, 10.0, params, 1500));
	ASSERT_EQ(manager.spots().spotCount(950), (size_t)4);
	ASSERT_EQ(manager.spots().claim(950, 1, 9999, 1500, 10000, 0), KAI_FREEPOINT::KAI_CLAIM_OK);

	std::vector<SKaiAttractionAssignment> none;
	EXPECT_EQ(manager.assignViewers(1500, candidates, none), (size_t)0);
	EXPECT_EQ(none.size(), (size_t)0);
	EXPECT_FALSE(manager.isWatching(1));
	EXPECT_EQ(manager.findEvent(950)->ViewerCount, (uint32)0);
}

TEST(KaiAttraction, FreeActivityHelperAndClear)
{
	EXPECT_TRUE(isFreeTimeActivity(KAI_SCHEDULE::KAI_ACT_WANDER));
	EXPECT_TRUE(isFreeTimeActivity(KAI_SCHEDULE::KAI_ACT_CHAT));
	EXPECT_TRUE(isFreeTimeActivity(KAI_SCHEDULE::KAI_ACT_LOOK));
	EXPECT_FALSE(isFreeTimeActivity(KAI_SCHEDULE::KAI_ACT_WORK));
	EXPECT_FALSE(isFreeTimeActivity(KAI_SCHEDULE::KAI_ACT_EAT));
	EXPECT_FALSE(isFreeTimeActivity(KAI_SCHEDULE::KAI_ACT_SLEEP));

	CKaiAttractionManager manager;
	SKaiAttractionParams params = makeParams(2);
	ASSERT_TRUE(manager.startEvent(1000, 0.0, 0.0, params, 1000));
	std::vector<SKaiAttractionCandidate> candidates;
	candidates.push_back(makeCandidate(1, 1.0, 0.0));
	std::vector<SKaiAttractionAssignment> assigned;
	ASSERT_EQ(manager.assignViewers(1000, candidates, assigned), (size_t)1);
	EXPECT_EQ(manager.activeEventCount(), (size_t)1);
	EXPECT_EQ(manager.viewerCount(), (size_t)1);
	EXPECT_EQ(manager.spots().cellCount(), (size_t)1);

	manager.clear();
	EXPECT_EQ(manager.activeEventCount(), (size_t)0);
	EXPECT_EQ(manager.viewerCount(), (size_t)0);
	EXPECT_EQ(manager.spots().cellCount(), (size_t)0);
	EXPECT_FALSE(manager.isWatching(1));
	EXPECT_FALSE(manager.isOnCooldown(1, 1000));
}

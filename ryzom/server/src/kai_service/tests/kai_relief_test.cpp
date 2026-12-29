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

// NPC-119: spot transfer and guard relief handover states.

#include "stdpch.h"
#include "kai_relief.h"

#include <gtest/gtest.h>

using namespace KAI_FREEPOINT;
using namespace KAI_RELIEF;

TEST(KaiRelief, SharedReliefShiftSamePostAndClamped)
{
	// NPC-120: both guards of a post use the relief stream keyed by post id,
	// so they get the same shift/minute regardless of their own aliases.
	const uint32 postId = 1;
	const uint32 day = 7;
	const uint16 jitter = 30;
	EXPECT_EQ(kaiReliefShift(postId, day, 0, 0), (sint16)0);
	EXPECT_EQ(kaiReliefShift(postId, day, 0, jitter), (sint16)-2);
	EXPECT_EQ(kaiReliefShift(2, day, 0, jitter), (sint16)-9);
	EXPECT_EQ(kaiReliefShift(postId, day + 1, 0, jitter), (sint16)28);
	EXPECT_EQ(kaiReliefShift(postId, day, 1, jitter), (sint16)23);
	// Not the per-alias jitter stream (alias 42, same day/slot/jitter -> -14).
	EXPECT_EQ(kaiSlotJitter(42, day, 0, jitter), (sint16)-14);
	EXPECT_NE(kaiReliefShift(postId, day, 0, jitter), kaiSlotJitter(42, day, 0, jitter));

	// Both guards pass the same post/day/slot inputs: same boundary minute.
	EXPECT_EQ(kaiReliefBoundaryMinute(360, postId, day, 0, jitter), (uint16)358);
	EXPECT_EQ(kaiReliefBoundaryMinute(360, postId, day, 0, jitter), kaiReliefBoundaryMinute(360, postId, day, 0, jitter));
	EXPECT_EQ(kaiReliefBoundaryTick(day, 360, postId, 0, 0), (uint64)day * KAI_DAY_IN_TICKS + (uint64)360 * KAI_TICKS_PER_MINUTE);
	EXPECT_EQ(kaiReliefBoundaryTick(day, 360, postId, 0, jitter), (uint64)day * KAI_DAY_IN_TICKS + (uint64)358 * KAI_TICKS_PER_MINUTE);
	// Clamp to the day edges.
	EXPECT_EQ(kaiReliefBoundaryMinute(2, postId, day, 0, jitter), (uint16)0);
	EXPECT_EQ(kaiReliefBoundaryMinute(1438, postId, day, 0, jitter), (uint16)1436);
}

TEST(KaiRelief, TransferNeverExposesFreeSpotAndRefusesNonOwner)
{
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	ASSERT_TRUE(spots.addSpot(100, 2));
	ASSERT_EQ(spots.claim(100, 1, 11, 1000, 500, 300), KAI_CLAIM_OK); // expiry 1500, grace until 1800

	// Non-owner, invalid and unknown transfers are refused; the owner stays.
	EXPECT_FALSE(spots.transfer(100, 1, 99, 22, 1100, 200));
	EXPECT_FALSE(spots.transfer(100, 1, 11, KAI_FREEPOINT_FREE, 1100, 200));
	EXPECT_FALSE(spots.transfer(100, 1, KAI_FREEPOINT_FREE, 22, 1100, 200));
	EXPECT_FALSE(spots.transfer(100, 1, 11, 11, 1100, 200));
	EXPECT_FALSE(spots.transfer(100, 1, 11, 22, 1100, 0));
	EXPECT_FALSE(spots.transfer(99, 1, 11, 22, 1100, 200));
	EXPECT_FALSE(spots.transfer(100, 99, 11, 22, 1100, 200));
	EXPECT_EQ(spots.ownerOf(100, 1, 1100), (uint32)11);
	EXPECT_TRUE(spots.isHeldBy(100, 1, 11, 1100));

	// Transfer moves the lease in one step: never free in between, no grace.
	ASSERT_TRUE(spots.transfer(100, 1, 11, 22, 1100, 200));
	EXPECT_EQ(spots.ownerOf(100, 1, 1100), (uint32)22);
	EXPECT_TRUE(spots.isHeldBy(100, 1, 22, 1100));
	EXPECT_FALSE(spots.isHeldBy(100, 1, 11, 1100));
	EXPECT_FALSE(spots.release(100, 1, 11, 1100, 0)); // outgoing released by the transfer
	EXPECT_EQ(spots.ownerOf(100, 1, 1100), (uint32)22);
	EXPECT_TRUE(spots.isHeldBy(100, 1, 22, 1299));
	EXPECT_EQ(spots.ownerOf(100, 1, 1300), (uint32)KAI_FREEPOINT_FREE); // grace 0

	// An owner whose lease ran out into grace cannot transfer anymore.
	ASSERT_EQ(spots.claim(100, 2, 33, 100, 40, 100), KAI_CLAIM_OK); // expiry 140, grace until 240
	EXPECT_FALSE(spots.transfer(100, 2, 33, 44, 140, 50));
	EXPECT_EQ(spots.ownerOf(100, 2, 140), (uint32)33);
}

TEST(KaiRelief, EarlyArrivalWaitsThenSwapsAtBoundary)
{
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	CKaiReliefPosts relief;
	ASSERT_TRUE(relief.addPost(1, 100, 1, 200));
	EXPECT_FALSE(relief.addPost(1, 100, 1, 200));
	EXPECT_FALSE(relief.addPost(0, 100, 1, 200));
	EXPECT_EQ(relief.state(1), KAI_RELIEF_UNCOVERED);

	EXPECT_FALSE(relief.beginRelief(1, 11, 22, 2000, 1000, spots)); // outgoing holds nothing yet
	ASSERT_EQ(spots.claim(100, 1, 11, 1000, 5000, 500), KAI_CLAIM_OK); // expiry 6000
	ASSERT_TRUE(relief.beginRelief(1, 11, 22, 2000, 1000, spots));
	EXPECT_EQ(relief.state(1), KAI_RELIEF_COVERED);
	EXPECT_EQ(relief.holder(1), (uint32)11);
	EXPECT_EQ(relief.incoming(1), (uint32)22);
	EXPECT_EQ(relief.boundaryTick(1), (uint64)2000);

	// Early arrival waits; the outgoing keeps the spot until the boundary.
	EXPECT_EQ(relief.arrive(22, 1800), KAI_RELIEF_ARRIVED);
	EXPECT_EQ(relief.state(1), KAI_RELIEF_INCOMING_WAITING);
	EXPECT_EQ(relief.lateIncoming(1), (uint32)0);
	std::vector<SReliefEvent> events;
	EXPECT_EQ(relief.update(1900, spots, &events), (uint32)0);
	EXPECT_TRUE(events.empty());
	EXPECT_EQ(spots.ownerOf(100, 1, 1900), (uint32)11);
	EXPECT_EQ(relief.state(1), KAI_RELIEF_INCOMING_WAITING);

	// At the boundary the transfer swaps directly; no free moment, no grace.
	EXPECT_EQ(relief.update(2000, spots, &events), (uint32)1);
	ASSERT_EQ(events.size(), (size_t)1);
	EXPECT_EQ(events[0].PostId, (uint32)1);
	EXPECT_EQ(events[0].Event, KAI_RELIEF_SWAPPED);
	EXPECT_EQ(events[0].Outgoing, (uint32)11);
	EXPECT_EQ(events[0].Incoming, (uint32)22);
	EXPECT_FALSE(events[0].Late);
	EXPECT_EQ(events[0].Tick, (uint64)2000);
	EXPECT_EQ(relief.state(1), KAI_RELIEF_COVERED);
	EXPECT_EQ(relief.holder(1), (uint32)22);
	EXPECT_EQ(relief.incoming(1), (uint32)0);
	EXPECT_EQ(relief.swaps(1), (uint32)1);
	EXPECT_EQ(relief.lateIncoming(1), (uint32)0);
	EXPECT_EQ(spots.ownerOf(100, 1, 2000), (uint32)22);
	EXPECT_TRUE(spots.isHeldBy(100, 1, 22, 2000));
	EXPECT_FALSE(spots.release(100, 1, 11, 2000, 0));
	EXPECT_EQ(spots.ownerOf(100, 1, 2000), (uint32)22);
	EXPECT_TRUE(spots.isHeldBy(100, 1, 22, 2299)); // default 300 tick lease, expiry 2300
	EXPECT_FALSE(spots.isHeldBy(100, 1, 22, 2300));
}

TEST(KaiRelief, LateArrivalInsideMaxWaitSwapsAndCounts)
{
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	CKaiReliefPosts relief;
	ASSERT_TRUE(relief.addPost(1, 100, 1, 200)); // maxWait 200, deadline 2200
	ASSERT_EQ(spots.claim(100, 1, 11, 1000, 5000, 500), KAI_CLAIM_OK);
	ASSERT_TRUE(relief.beginRelief(1, 11, 22, 2000, 1000, spots));

	std::vector<SReliefEvent> events;
	EXPECT_EQ(relief.update(2000, spots, &events), (uint32)0); // no arrival yet, inside maxWait
	EXPECT_EQ(relief.state(1), KAI_RELIEF_SWAPPING);
	EXPECT_EQ(spots.ownerOf(100, 1, 2000), (uint32)11);

	EXPECT_EQ(relief.arrive(22, 2150), KAI_RELIEF_LATE_ARRIVED);
	EXPECT_EQ(relief.state(1), KAI_RELIEF_SWAPPING);
	EXPECT_EQ(relief.lateIncoming(1), (uint32)1);
	EXPECT_EQ(relief.update(2150, spots, &events), (uint32)1);
	ASSERT_EQ(events.size(), (size_t)1);
	EXPECT_EQ(events[0].Event, KAI_RELIEF_LATE_SWAPPED);
	EXPECT_TRUE(events[0].Late);
	EXPECT_EQ(relief.state(1), KAI_RELIEF_COVERED);
	EXPECT_EQ(relief.holder(1), (uint32)22);
	EXPECT_EQ(relief.swaps(1), (uint32)1);
	EXPECT_EQ(relief.lateIncoming(1), (uint32)1);
	EXPECT_EQ(spots.ownerOf(100, 1, 2150), (uint32)22);
	EXPECT_TRUE(spots.isHeldBy(100, 1, 22, 2150));
}

TEST(KaiRelief, NoArrivalMaxWaitKeepsOutgoingAndCounts)
{
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	ASSERT_TRUE(spots.addSpot(100, 2));
	CKaiReliefPosts relief;
	ASSERT_TRUE(relief.addPost(1, 100, 1, 100)); // deadline 2100
	ASSERT_TRUE(relief.addPost(2, 100, 2, 50));  // deadline 3050
	ASSERT_EQ(spots.claim(100, 1, 11, 1000, 5000, 500), KAI_CLAIM_OK);
	ASSERT_EQ(spots.claim(100, 2, 31, 1000, 5000, 500), KAI_CLAIM_OK);
	ASSERT_TRUE(relief.beginRelief(1, 11, 22, 2000, 1000, spots));
	ASSERT_TRUE(relief.beginRelief(2, 31, 32, 3000, 1000, spots));

	std::vector<SReliefEvent> events;
	EXPECT_EQ(relief.update(2000, spots, &events), (uint32)0); // post 1 boundary passed, waiting
	EXPECT_EQ(relief.state(1), KAI_RELIEF_SWAPPING);
	EXPECT_EQ(relief.update(2100, spots, &events), (uint32)1); // post 1 maxWait expires
	ASSERT_EQ(events.size(), (size_t)1);
	EXPECT_EQ(events[0].PostId, (uint32)1);
	EXPECT_EQ(events[0].Event, KAI_RELIEF_MAX_WAIT);
	EXPECT_EQ(events[0].Outgoing, (uint32)11);
	EXPECT_EQ(events[0].Incoming, (uint32)22);
	EXPECT_EQ(events[0].Tick, (uint64)2100);
	EXPECT_EQ(relief.state(1), KAI_RELIEF_COVERED);
	EXPECT_EQ(relief.holder(1), (uint32)11);
	EXPECT_EQ(relief.incoming(1), (uint32)0);
	EXPECT_EQ(relief.lateIncoming(1), (uint32)1);
	EXPECT_EQ(relief.maxWaitExpired(1), (uint32)1);
	EXPECT_EQ(relief.swaps(1), (uint32)0);
	EXPECT_EQ(spots.ownerOf(100, 1, 2200), (uint32)11);
	EXPECT_EQ(relief.lateIncomingTotal(), (uint32)1);
	EXPECT_EQ(relief.maxWaitExpiredTotal(), (uint32)1);

	// An arrival after the deadline expires the handover too: outgoing holds.
	events.clear();
	EXPECT_EQ(relief.arrive(32, 3051), KAI_RELIEF_MAX_WAIT);
	EXPECT_EQ(relief.state(2), KAI_RELIEF_COVERED);
	EXPECT_EQ(relief.holder(2), (uint32)31);
	EXPECT_EQ(relief.incoming(2), (uint32)0);
	EXPECT_EQ(relief.lateIncoming(2), (uint32)1);
	EXPECT_EQ(relief.maxWaitExpired(2), (uint32)1);
	EXPECT_EQ(relief.update(3060, spots, &events), (uint32)0);
	EXPECT_TRUE(events.empty());
	EXPECT_EQ(spots.ownerOf(100, 2, 3060), (uint32)31);
}

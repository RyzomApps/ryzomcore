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

// NPC-119: spot transfer and guard relief handover states.

#include "stdpch.h"
#include "kai_relief.h"

#include <gtest/gtest.h>

using namespace KAI_FREEPOINT;
using namespace KAI_RELIEF;
using namespace KAI_SCHEDULE;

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

TEST(KaiRelief, FullDayTwoGuardsFourSwapsLateAndMissing)
{
	// NPC-121: one full Ryzom day with two guards alternating every 6 h:
	// four swaps at 06:00, 12:00, 18:00 and 24:00, the 12:00 one late
	// inside maxWait, then a missing relief at the next 06:00 where the
	// outgoing guard keeps the post. The post spot is never free.
	CKaiFreepoints spots;
	CKaiReliefPosts relief;
	const uint32 postId = 1;
	const uint32 cell = 100;
	const uint32 spot = 1;
	const uint32 guardA = 11;
	const uint32 guardB = 22;
	const uint32 maxWait = 200;
	const uint32 lease = 2 * KAI_SCHEDULE::KAI_DAY_IN_TICKS;
	ASSERT_TRUE(spots.addSpot(cell, spot));
	ASSERT_TRUE(relief.addPost(postId, cell, spot, maxWait));
	ASSERT_EQ(spots.claim(cell, spot, guardA, 0, 5 * KAI_SCHEDULE::KAI_DAY_IN_TICKS, 300), KAI_CLAIM_OK);

	const uint64 boundaries[4] = {
		(uint64)360 * KAI_SCHEDULE::KAI_TICKS_PER_MINUTE,
		(uint64)720 * KAI_SCHEDULE::KAI_TICKS_PER_MINUTE,
		(uint64)1080 * KAI_SCHEDULE::KAI_TICKS_PER_MINUTE,
		(uint64)1440 * KAI_SCHEDULE::KAI_TICKS_PER_MINUTE
	};
	std::vector<SReliefEvent> events;
	uint32 expectedHolder = guardA;
	for (uint32 i = 0; i < 4; ++i)
	{
		const uint64 boundary = boundaries[i];
		const uint32 outgoing = expectedHolder;
		const uint32 incoming = (outgoing == guardA) ? guardB : guardA;
		ASSERT_TRUE(relief.beginRelief(postId, outgoing, incoming, boundary, boundary - 200, spots)) << "shift " << i;
		const bool late = (i == 1);
		const uint64 arrivalTick = late ? boundary + 50 : boundary - 100;
		const EReliefEvent arrival = relief.arrive(incoming, arrivalTick);
		EXPECT_EQ(arrival, late ? KAI_RELIEF_LATE_ARRIVED : KAI_RELIEF_ARRIVED) << "shift " << i;
		EXPECT_EQ(spots.ownerOf(cell, spot, arrivalTick), outgoing) << "shift " << i;
		if (!late)
		{
			// Early arrival waits: the update before the boundary does nothing.
			events.clear();
			EXPECT_EQ(relief.update(arrivalTick, spots, &events, lease), (uint32)0) << "shift " << i;
			EXPECT_TRUE(events.empty()) << "shift " << i;
			EXPECT_EQ(relief.update(boundary - 25, spots, &events, lease), (uint32)0) << "shift " << i;
			EXPECT_EQ(relief.state(postId), KAI_RELIEF_INCOMING_WAITING) << "shift " << i;
			EXPECT_EQ(spots.ownerOf(cell, spot, boundary - 1), outgoing) << "shift " << i;
		}
		// The swap happens on the boundary tick; a late relief swaps when it
		// shows up (inside maxWait).
		const uint64 swapTick = late ? arrivalTick : boundary;
		events.clear();
		EXPECT_EQ(relief.update(swapTick, spots, &events, lease), (uint32)1) << "shift " << i;
		ASSERT_EQ(events.size(), (size_t)1) << "shift " << i;
		EXPECT_EQ(events[0].Event, late ? KAI_RELIEF_LATE_SWAPPED : KAI_RELIEF_SWAPPED) << "shift " << i;
		EXPECT_EQ(events[0].Outgoing, outgoing) << "shift " << i;
		EXPECT_EQ(events[0].Incoming, incoming) << "shift " << i;
		EXPECT_EQ(events[0].Late, late) << "shift " << i;
		EXPECT_EQ(events[0].Tick, swapTick) << "shift " << i;
		EXPECT_EQ(spots.ownerOf(cell, spot, swapTick), incoming) << "shift " << i;
		EXPECT_TRUE(spots.isHeldBy(cell, spot, incoming, swapTick)) << "shift " << i;
		EXPECT_FALSE(spots.release(cell, spot, outgoing, swapTick, 0)) << "shift " << i;
		EXPECT_EQ(relief.state(postId), KAI_RELIEF_COVERED) << "shift " << i;
		EXPECT_EQ(relief.holder(postId), incoming) << "shift " << i;
		expectedHolder = incoming;
	}
	EXPECT_EQ(relief.swaps(postId), (uint32)4);
	EXPECT_EQ(relief.lateIncoming(postId), (uint32)1);
	EXPECT_EQ(relief.maxWaitExpired(postId), (uint32)0);
	EXPECT_EQ(expectedHolder, guardA); // four swaps end with guard A again
	EXPECT_EQ(spots.ownerOf(cell, spot, boundaries[3]), guardA);

	// Missing relief at 06:00 next day: guard B never arrives, guard A keeps
	// the post through maxWait; counters record the missed relief.
	const uint64 missingBoundary = (uint64)1800 * KAI_SCHEDULE::KAI_TICKS_PER_MINUTE; // day 1 06:00
	ASSERT_TRUE(relief.beginRelief(postId, guardA, guardB, missingBoundary, missingBoundary - 200, spots));
	EXPECT_EQ(relief.update(missingBoundary - 25, spots, &events, lease), (uint32)0);
	EXPECT_EQ(relief.state(postId), KAI_RELIEF_COVERED);
	events.clear();
	EXPECT_EQ(relief.update(missingBoundary + maxWait, spots, &events, lease), (uint32)1);
	ASSERT_EQ(events.size(), (size_t)1);
	EXPECT_EQ(events[0].Event, KAI_RELIEF_MAX_WAIT);
	EXPECT_EQ(events[0].Outgoing, guardA);
	EXPECT_EQ(events[0].Incoming, guardB);
	EXPECT_EQ(relief.state(postId), KAI_RELIEF_COVERED);
	EXPECT_EQ(relief.holder(postId), guardA);
	EXPECT_EQ(relief.lateIncoming(postId), (uint32)2);
	EXPECT_EQ(relief.maxWaitExpired(postId), (uint32)1);
	EXPECT_EQ(relief.swaps(postId), (uint32)4);
	EXPECT_EQ(spots.ownerOf(cell, spot, missingBoundary + maxWait), guardA);
	EXPECT_TRUE(spots.isHeldBy(cell, spot, guardA, missingBoundary + maxWait));
	EXPECT_EQ(relief.swapsTotal(), (uint32)4);
	EXPECT_EQ(relief.lateIncomingTotal(), (uint32)2);
	EXPECT_EQ(relief.maxWaitExpiredTotal(), (uint32)1);
}

TEST(KaiRelief, Bench200PostsThreeDays)
{
	// NPC-121 bench: 200 posts, two guards each, four swaps per day for
	// three days = 2400 handovers through transfers. Time guard < 2 s.
	const uint32 postCount = 200;
	const uint32 days = 3;
	const uint32 swapsPerDay = 4;
	const uint64 dayTicks = KAI_SCHEDULE::KAI_DAY_IN_TICKS;
	const uint32 lease = 4 * KAI_SCHEDULE::KAI_DAY_IN_TICKS;

	CKaiFreepoints spots;
	CKaiReliefPosts relief;
	std::vector<uint32> holder(postCount, 0);
	std::vector<uint32> other(postCount, 0);
	for (uint32 p = 0; p < postCount; ++p)
	{
		const uint32 postId = p + 1;
		const uint32 cell = 1000 + p;
		const uint32 a = 10000 + p * 2;
		const uint32 b = a + 1;
		ASSERT_TRUE(spots.addSpot(cell, 1));
		ASSERT_TRUE(relief.addPost(postId, cell, 1, 200));
		ASSERT_EQ(spots.claim(cell, 1, a, 0, lease, 300), KAI_CLAIM_OK);
		holder[p] = a;
		other[p] = b;
	}

	std::vector<SReliefEvent> events;
	uint32 expectedSwaps = 0;
	const uint64 start = NLMISC::CTime::getPerformanceTime();
	for (uint32 d = 0; d < days; ++d)
	{
		for (uint32 s = 0; s < swapsPerDay; ++s)
		{
			const uint64 boundary = (uint64)d * dayTicks + (uint64)(s + 1) * 360 * KAI_SCHEDULE::KAI_TICKS_PER_MINUTE;
			for (uint32 p = 0; p < postCount; ++p)
			{
				const uint32 postId = p + 1;
				const uint32 outgoing = holder[p];
				const uint32 incoming = other[p];
				ASSERT_TRUE(relief.beginRelief(postId, outgoing, incoming, boundary, boundary - 200, spots));
				ASSERT_EQ(relief.arrive(incoming, boundary - 100), KAI_RELIEF_ARRIVED);
			}
			events.clear();
			EXPECT_EQ(relief.update(boundary - 25, spots, &events, lease), (uint32)0);
			events.clear();
			const uint32 swapped = relief.update(boundary, spots, &events, lease);
			ASSERT_EQ(swapped, postCount);
			ASSERT_EQ(events.size(), (size_t)postCount);
			for (uint32 p = 0; p < postCount; ++p)
			{
				const uint32 next = other[p];
				holder[p] = next;
				other[p] = (next == 10000 + p * 2) ? (10001 + p * 2) : (10000 + p * 2);
			}
			expectedSwaps += postCount;
		}
	}
	const double seconds = NLMISC::CTime::ticksToSecond(NLMISC::CTime::getPerformanceTime() - start);
	EXPECT_EQ(expectedSwaps, (uint32)(postCount * days * swapsPerDay));
	EXPECT_EQ(relief.swapsTotal(), expectedSwaps);
	EXPECT_EQ(relief.lateIncomingTotal(), (uint32)0);
	EXPECT_EQ(relief.maxWaitExpiredTotal(), (uint32)0);
	EXPECT_LT(seconds, 2.0);
}

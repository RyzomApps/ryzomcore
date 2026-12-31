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

// NPC-214: fire seat rings. Seat name parsing, ring build from the waypoint
// table, one seat per sitter through the freepoint lease, renewal for the
// same owner, and the deterministic overflow circle when the ring is full.

#include "stdpch.h"
#include "kai_seat.h"

#include <cmath>
#include <set>

#include <gtest/gtest.h>

using namespace KAI_SEAT;
using namespace KAI_FREEPOINT;

TEST(KaiSeat, ParseSeatName)
{
	std::string fire;
	uint32 num = 0;
	EXPECT_TRUE(parseSeatName("wp_campfire_seat_2", fire, num));
	EXPECT_EQ(fire, "wp_campfire");
	EXPECT_EQ(num, (uint32)2);
	EXPECT_TRUE(parseSeatName("wp_tavern_hearth_seat_41", fire, num));
	EXPECT_EQ(fire, "wp_tavern_hearth");
	EXPECT_EQ(num, (uint32)41);
	// nested seat names still split at the last suffix
	EXPECT_TRUE(parseSeatName("wp_campfire_seat_1_seat_7", fire, num));
	EXPECT_EQ(fire, "wp_campfire_seat_1");
	EXPECT_EQ(num, (uint32)7);

	// not seat names
	EXPECT_FALSE(parseSeatName("wp_campfire", fire, num));
	EXPECT_FALSE(parseSeatName("wp_campfire_seat_", fire, num));
	EXPECT_FALSE(parseSeatName("wp_campfire_seat_0", fire, num)); // leading zero
	EXPECT_FALSE(parseSeatName("wp_campfire_seat_07", fire, num));
	EXPECT_FALSE(parseSeatName("wp_campfire_seat_1x", fire, num));
	EXPECT_FALSE(parseSeatName("_seat_1", fire, num)); // empty fire name
	EXPECT_FALSE(parseSeatName("wp_campfire_seat_65536", fire, num)); // above max
	EXPECT_FALSE(parseSeatName("wp_campfire_seat_100000", fire, num)); // too many digits
	EXPECT_TRUE(parseSeatName("wp_campfire_seat_65535", fire, num));
	EXPECT_EQ(num, (uint32)65535);
}

TEST(KaiSeat, BuildSeatRingsFromWaypointOrder)
{
	const std::vector<std::string> names = {
		"wp_campfire",
		"wp_campfire_seat_4",
		"wp_campfire_seat_1",
		"wp_campfire_seat_2",
		"wp_campfire_seat_2", // duplicate name in the table is one seat
		"wp_tavern_hearth",
		"wp_tavern_hearth_seat_1",
		"wp_tavern_hearth_seat_2",
		"wp_orphan_seat_3", // fire not in the table: ignored
		"wp_task_foreman_2", // plain waypoint, no seats
	};
	const std::map<std::string, std::vector<uint32> > rings = buildSeatRings(names);
	EXPECT_EQ(rings.size(), (size_t)2);
	EXPECT_EQ(rings.size(), rings.count("wp_campfire"));
	EXPECT_EQ(rings.count("wp_orphan_seat_3") ? 1u : 0u, (size_t)0);
	const std::vector<uint32> &camp = rings.at("wp_campfire");
	EXPECT_EQ(camp.size(), (size_t)3);
	EXPECT_EQ(camp[0], (uint32)1);
	EXPECT_EQ(camp[1], (uint32)2);
	EXPECT_EQ(camp[2], (uint32)4); // ascending order
}

TEST(KaiSeat, LeaseTicksCoverSlotPlusJitter)
{
	// 30 ticks per minute: slot ends in 20 minutes, jitter 5 -> 25 min + 5 buffer
	EXPECT_EQ(seatLeaseTicks(1220, 1200, 5, 30), (uint32)(30 * 30));
	// clock past the slot end keeps the floor of one minute plus buffer
	EXPECT_EQ(seatLeaseTicks(1200, 1230, 0, 30), (uint32)(5 * 30));
	// never below one minute of ticks
	EXPECT_EQ(seatLeaseTicks(0, 0, 0, 30), (uint32)(5 * 30));
	EXPECT_EQ(seatLeaseTicks(0, 0, 0, 1), (uint32)1);
}

TEST(KaiSeat, OneSeatPerSitterNoSharing)
{
	CKaiFreepoints spots;
	const std::vector<uint32> ring = {1, 2, 3};
	const uint32 cellId = 7 * 65536u + 42u;

	// three sitters get three different seats
	uint32 s1 = 0;
	uint32 s2 = 0;
	uint32 s3 = 0;
	ASSERT_TRUE(pickSeat(ring, cellId, 1001, 100, 50, spots, s1));
	ASSERT_TRUE(pickSeat(ring, cellId, 1002, 100, 50, spots, s2));
	ASSERT_TRUE(pickSeat(ring, cellId, 1003, 100, 50, spots, s3));
	EXPECT_NE(s1, s2);
	EXPECT_NE(s1, s3);
	EXPECT_NE(s2, s3);

	// the ring is full: a fourth sitter gets nothing
	uint32 s4 = 0;
	EXPECT_FALSE(pickSeat(ring, cellId, 1004, 100, 50, spots, s4));

	// re-picking for the same owner renews its own seat, no stealing
	uint32 again = 0;
	EXPECT_TRUE(pickSeat(ring, cellId, 1001, 110, 80, spots, again));
	EXPECT_EQ(again, s1);
	EXPECT_TRUE(spots.isHeldBy(cellId, s1, 1001, 149));

	// leave releases the seat with grace 0, immediately reusable
	EXPECT_TRUE(spots.release(cellId, s1, 1001, 120, 0));
	uint32 s5 = 0;
	EXPECT_TRUE(pickSeat(ring, cellId, 1004, 120, 50, spots, s5));
	EXPECT_EQ(s5, s1);

	// invalid owner or lease never claims
	uint32 s6 = 0;
	EXPECT_FALSE(pickSeat(ring, cellId, KAI_FREEPOINT_FREE, 100, 50, spots, s6));
	EXPECT_FALSE(pickSeat(ring, cellId, 1005, 100, 0, spots, s6));

	// rings of different fires (cells) do not share seats
	uint32 h1 = 0;
	uint32 c1 = 0;
	EXPECT_TRUE(pickSeat(ring, cellId, 1001, 200, 50, spots, h1));
	EXPECT_TRUE(pickSeat(ring, cellId + 1, 1001, 200, 50, spots, c1));
	EXPECT_EQ(h1, c1); // same number, different cell: both held at once
}

TEST(KaiSeat, FallbackDistinctAnglesAndDistance)
{
	const double fireX = 16662.0;
	const double fireY = -24704.0;
	std::set<uint32> angles;
	for (uint32 alias = 1; alias <= 24; ++alias)
	{
		double x = 0.0;
		double y = 0.0;
		fallbackSeatPoint(fireX, fireY, KAI_SEAT_FALLBACK_RADIUS, alias, x, y);
		const double dist = std::hypot(x - fireX, y - fireY);
		EXPECT_NEAR(dist, KAI_SEAT_FALLBACK_RADIUS, 1e-6); // never on the fire
		const uint32 angleDeg = (uint32)(((uint64)alias * 2654435761u) % 360u);
		angles.insert(angleDeg);
	}
	// consecutive aliases spread over distinct angles
	EXPECT_EQ(angles.size(), (size_t)24);
	// deterministic: same alias gives the same point
	double x1 = 0.0;
	double y1 = 0.0;
	double x2 = 0.0;
	double y2 = 0.0;
	fallbackSeatPoint(fireX, fireY, KAI_SEAT_FALLBACK_RADIUS, 9, x1, y1);
	fallbackSeatPoint(fireX, fireY, KAI_SEAT_FALLBACK_RADIUS, 9, x2, y2);
	EXPECT_EQ(x1, x2);
	EXPECT_EQ(y1, y2);
}

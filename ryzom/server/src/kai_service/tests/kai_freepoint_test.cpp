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

// NPC-42: freepoint occupancy with a short lease.

#include "stdpch.h"
#include "kai_freepoint.h"

#include <gtest/gtest.h>

using namespace KAI_FREEPOINT;

TEST(KaiFreepoint, TwoNpcsNeverHoldSameSpot)
{
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(10, 1));
	ASSERT_TRUE(spots.addSpot(10, 2));
	ASSERT_TRUE(spots.addSpot(20, 1)); // same spot id in another cell is a different spot
	ASSERT_FALSE(spots.addSpot(10, 1)); // duplicate
	ASSERT_FALSE(spots.addSpot(10, KAI_FREEPOINT_FREE));
	EXPECT_EQ(spots.cellCount(), (size_t)2);
	EXPECT_EQ(spots.spotCount(10), (size_t)2);
	EXPECT_EQ(spots.spotCount(20), (size_t)1);
	EXPECT_EQ(spots.spotCount(99), (size_t)0);

	// NPC A claims cell 10 spot 1 at tick 100 for 50 ticks.
	EXPECT_EQ(spots.claim(10, 1, 1001, 100, 50), KAI_CLAIM_OK);
	EXPECT_EQ(spots.ownerOf(10, 1, 100), (uint32)1001);
	EXPECT_TRUE(spots.isHeldBy(10, 1, 1001, 100));
	EXPECT_FALSE(spots.isHeldBy(10, 1, 2002, 100));

	// NPC B cannot take it while the lease is valid.
	EXPECT_EQ(spots.claim(10, 1, 2002, 110, 50), KAI_CLAIM_TAKEN);
	EXPECT_EQ(spots.ownerOf(10, 1, 110), (uint32)1001);

	// B takes another spot in the same cell; both hold distinct spots.
	EXPECT_EQ(spots.claim(10, 2, 2002, 110, 50), KAI_CLAIM_OK);
	EXPECT_TRUE(spots.isHeldBy(10, 1, 1001, 110));
	EXPECT_TRUE(spots.isHeldBy(10, 2, 2002, 110));
	EXPECT_EQ(spots.claim(10, 2, 1001, 115, 50), KAI_CLAIM_TAKEN);

	// Leave: A releases; someone else can claim it now.
	EXPECT_FALSE(spots.release(10, 1, 2002)); // not the owner
	EXPECT_TRUE(spots.isHeldBy(10, 1, 1001, 120));
	EXPECT_TRUE(spots.release(10, 1, 1001));
	EXPECT_FALSE(spots.release(10, 1, 1001)); // already free
	EXPECT_EQ(spots.ownerOf(10, 1, 120), KAI_FREEPOINT_FREE);
	EXPECT_EQ(spots.claim(10, 1, 2002, 120, 50), KAI_CLAIM_OK);
	EXPECT_EQ(spots.ownerOf(10, 1, 120), (uint32)2002);

	// The same spot id in cell 20 is still free.
	EXPECT_EQ(spots.ownerOf(20, 1, 120), KAI_FREEPOINT_FREE);
	EXPECT_EQ(spots.claim(20, 1, 3003, 120, 50), KAI_CLAIM_OK);

	// Unknown spots and invalid claims.
	EXPECT_EQ(spots.claim(10, 99, 1001, 120, 50), KAI_CLAIM_NO_SPOT);
	EXPECT_EQ(spots.claim(99, 1, 1001, 120, 50), KAI_CLAIM_NO_SPOT);
	EXPECT_EQ(spots.claim(10, 1, KAI_FREEPOINT_FREE, 120, 50), KAI_CLAIM_INVALID);
	EXPECT_EQ(spots.claim(10, 1, 1001, 120, 0), KAI_CLAIM_INVALID);
	EXPECT_FALSE(spots.release(10, 99, 1001));
	EXPECT_EQ(spots.ownerOf(10, 99, 120), KAI_FREEPOINT_FREE);
}

TEST(KaiFreepoint, LeaseExpiresLazily)
{
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(1, 7));

	// A claims at tick 100 with a 50-tick lease (valid for ticks 100..149).
	EXPECT_EQ(spots.claim(1, 7, 11, 100, 50), KAI_CLAIM_OK);
	EXPECT_TRUE(spots.isHeldBy(1, 7, 11, 149));
	EXPECT_EQ(spots.ownerOf(1, 7, 149), (uint32)11);

	// At the expiry tick the lease is gone, without any sweep.
	EXPECT_FALSE(spots.isHeldBy(1, 7, 11, 150));
	EXPECT_EQ(spots.ownerOf(1, 7, 150), KAI_FREEPOINT_FREE);
	EXPECT_EQ(spots.expire(1, 150), (uint32)1); // housekeeping clears it once
	EXPECT_EQ(spots.expire(1, 150), (uint32)0);

	// After expiry B can claim it; the old owner cannot release B's lease.
	EXPECT_EQ(spots.claim(1, 7, 22, 150, 50), KAI_CLAIM_OK);
	EXPECT_EQ(spots.ownerOf(1, 7, 150), (uint32)22);
	EXPECT_FALSE(spots.release(1, 7, 11));
	EXPECT_EQ(spots.ownerOf(1, 7, 151), (uint32)22);

	// Same owner before expiry renews the lease.
	EXPECT_EQ(spots.claim(1, 7, 22, 160, 50), KAI_CLAIM_RENEWED);
	EXPECT_EQ(spots.ownerOf(1, 7, 199), (uint32)22);
	EXPECT_EQ(spots.ownerOf(1, 7, 209), (uint32)22);
	EXPECT_EQ(spots.ownerOf(1, 7, 210), KAI_FREEPOINT_FREE);

	// renew() extends a valid lease only.
	EXPECT_EQ(spots.claim(1, 7, 33, 300, 20), KAI_CLAIM_OK); // expiry 320
	EXPECT_FALSE(spots.renew(1, 7, 22, 310, 20)); // not the owner
	EXPECT_TRUE(spots.renew(1, 7, 33, 310, 20));  // expiry 330
	EXPECT_TRUE(spots.isHeldBy(1, 7, 33, 329));
	EXPECT_FALSE(spots.isHeldBy(1, 7, 33, 330));
	EXPECT_FALSE(spots.renew(1, 7, 33, 330, 20)); // already expired
	EXPECT_FALSE(spots.renew(1, 7, 33, 330, 0));

	// An expired lease can be claimed again by the same owner as a fresh claim.
	EXPECT_EQ(spots.claim(1, 7, 33, 330, 20), KAI_CLAIM_OK);
	EXPECT_EQ(spots.ownerOf(1, 7, 331), (uint32)33);
}

TEST(KaiFreepoint, FindFreeSpotAndReleaseAll)
{
	CKaiFreepoints spots;
	// Add out of order: the spot list is kept sorted by spot id.
	ASSERT_TRUE(spots.addSpot(5, 30));
	ASSERT_TRUE(spots.addSpot(5, 10));
	ASSERT_TRUE(spots.addSpot(5, 20));
	ASSERT_TRUE(spots.addSpot(6, 10));

	uint32 spot = 0;
	ASSERT_TRUE(spots.findFreeSpot(5, 101, 1000, spot));
	EXPECT_EQ(spot, (uint32)10);
	EXPECT_EQ(spots.claim(5, spot, 101, 1000, 100), KAI_CLAIM_OK); // expiry 1100

	// Spot 10 is now own/taken: the next free spot is 20.
	ASSERT_TRUE(spots.findFreeSpot(5, 101, 1000, spot));
	EXPECT_EQ(spot, (uint32)20);
	ASSERT_TRUE(spots.findFreeSpot(5, 102, 1000, spot));
	EXPECT_EQ(spot, (uint32)20);
	EXPECT_EQ(spots.claim(5, 20, 102, 1000, 20), KAI_CLAIM_OK); // expiry 1020

	ASSERT_TRUE(spots.findFreeSpot(5, 103, 1000, spot));
	EXPECT_EQ(spot, (uint32)30);
	EXPECT_EQ(spots.claim(5, 30, 103, 1000, 100), KAI_CLAIM_OK); // expiry 1100
	EXPECT_FALSE(spots.findFreeSpot(5, 104, 1000, spot)); // cell 5 is full

	// At 1005 spot 20 is still 102's lease: 102 finds its own spot, 104 finds none.
	ASSERT_TRUE(spots.findFreeSpot(5, 102, 1005, spot));
	EXPECT_EQ(spot, (uint32)20);
	EXPECT_FALSE(spots.findFreeSpot(5, 104, 1005, spot));

	// Spot 20 expires at tick 1020: it shows up as free lazily, no sweep needed.
	ASSERT_TRUE(spots.findFreeSpot(5, 104, 1020, spot));
	EXPECT_EQ(spot, (uint32)20);
	EXPECT_EQ(spots.ownerOf(5, 20, 1020), KAI_FREEPOINT_FREE);
	EXPECT_EQ(spots.claim(5, 20, 104, 1020, 100), KAI_CLAIM_OK); // expiry 1120

	// At 1100 the leases of 101 (10) and 103 (30) expire: 10 is the first free.
	ASSERT_TRUE(spots.findFreeSpot(5, 105, 1100, spot));
	EXPECT_EQ(spot, (uint32)10);
	EXPECT_FALSE(spots.findFreeSpot(5, 105, 1099, spot)); // all valid at 1099
	EXPECT_FALSE(spots.findFreeSpot(99, 0, 1000, spot));  // unknown cell
}

TEST(KaiFreepoint, ReleaseAllOwner)
{
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(1, 1));
	ASSERT_TRUE(spots.addSpot(1, 2));
	ASSERT_TRUE(spots.addSpot(2, 1));

	EXPECT_EQ(spots.claim(1, 1, 50, 100, 100), KAI_CLAIM_OK);
	EXPECT_EQ(spots.claim(2, 1, 50, 100, 100), KAI_CLAIM_OK);
	EXPECT_EQ(spots.claim(1, 2, 60, 100, 100), KAI_CLAIM_OK);

	EXPECT_EQ(spots.releaseAll(50), (uint32)2);
	EXPECT_EQ(spots.ownerOf(1, 1, 101), KAI_FREEPOINT_FREE);
	EXPECT_EQ(spots.ownerOf(2, 1, 101), KAI_FREEPOINT_FREE);
	EXPECT_EQ(spots.ownerOf(1, 2, 101), (uint32)60); // other owner untouched
	EXPECT_EQ(spots.releaseAll(50), (uint32)0);
	EXPECT_EQ(spots.releaseAll(KAI_FREEPOINT_FREE), (uint32)0);
}

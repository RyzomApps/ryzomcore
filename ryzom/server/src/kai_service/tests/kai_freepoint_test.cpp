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
// NPC-66: retention grace after leave and after lease expiry.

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
	EXPECT_TRUE(spots.isReservedBy(10, 1, 1001, 100));
	EXPECT_FALSE(spots.isHeldBy(10, 1, 2002, 100));
	EXPECT_FALSE(spots.isReservedBy(10, 1, 2002, 100));
	EXPECT_FALSE(spots.isHeldBy(10, 1, KAI_FREEPOINT_FREE, 100));
	EXPECT_FALSE(spots.isReservedBy(10, 1, KAI_FREEPOINT_FREE, 100));

	// NPC B cannot take it while the lease is valid.
	EXPECT_EQ(spots.claim(10, 1, 2002, 110, 50), KAI_CLAIM_TAKEN);
	EXPECT_EQ(spots.ownerOf(10, 1, 110), (uint32)1001);

	// B takes another spot in the same cell; both hold distinct spots.
	EXPECT_EQ(spots.claim(10, 2, 2002, 110, 50), KAI_CLAIM_OK);
	EXPECT_TRUE(spots.isHeldBy(10, 1, 1001, 110));
	EXPECT_TRUE(spots.isHeldBy(10, 2, 2002, 110));
	EXPECT_EQ(spots.claim(10, 2, 1001, 115, 50), KAI_CLAIM_TAKEN);

	// Leave with grace 0: A releases and someone else can claim it now.
	EXPECT_FALSE(spots.release(10, 1, 2002, 120, 0)); // not the owner
	EXPECT_TRUE(spots.isHeldBy(10, 1, 1001, 120));
	EXPECT_TRUE(spots.release(10, 1, 1001, 120, 0));
	EXPECT_FALSE(spots.release(10, 1, 1001, 120, 0)); // already released
	EXPECT_EQ(spots.ownerOf(10, 1, 120), KAI_FREEPOINT_FREE);
	EXPECT_FALSE(spots.isReservedBy(10, 1, 1001, 120));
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
	EXPECT_FALSE(spots.release(10, 99, 1001, 120));
	EXPECT_EQ(spots.ownerOf(10, 99, 120), KAI_FREEPOINT_FREE);
	EXPECT_FALSE(spots.isHeldBy(10, 99, 1001, 120));
	EXPECT_FALSE(spots.isReservedBy(10, 99, 1001, 120));
}

TEST(KaiFreepoint, LeaseExpiresIntoGrace)
{
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(1, 7));
	ASSERT_TRUE(spots.addSpot(2, 5));

	// A claims at tick 100 with a 50-tick lease and 100 ticks of grace:
	// held for ticks 100..149, reserved in grace for ticks 150..249.
	EXPECT_EQ(spots.claim(1, 7, 11, 100, 50, 100), KAI_CLAIM_OK);
	EXPECT_TRUE(spots.isHeldBy(1, 7, 11, 149));
	EXPECT_EQ(spots.ownerOf(1, 7, 149), (uint32)11);

	// At 150 the lease is gone but the spot stays reserved for 11.
	EXPECT_FALSE(spots.isHeldBy(1, 7, 11, 150));
	EXPECT_TRUE(spots.isReservedBy(1, 7, 11, 150));
	EXPECT_EQ(spots.ownerOf(1, 7, 150), (uint32)11);
	EXPECT_EQ(spots.claim(1, 7, 22, 150, 50), KAI_CLAIM_TAKEN);
	EXPECT_EQ(spots.expire(1, 150), (uint32)0); // grace still running, no sweep

	// The previous owner returns inside the grace window: lease restarts.
	EXPECT_EQ(spots.claim(1, 7, 11, 200, 50, 100), KAI_CLAIM_RENEWED); // expiry 250, grace until 350
	EXPECT_TRUE(spots.isHeldBy(1, 7, 11, 249));
	EXPECT_FALSE(spots.isHeldBy(1, 7, 11, 250));
	EXPECT_TRUE(spots.isReservedBy(1, 7, 11, 250));
	EXPECT_EQ(spots.expire(1, 250), (uint32)0);

	// At 350 the grace is over; the spot is free lazily.
	EXPECT_EQ(spots.ownerOf(1, 7, 350), KAI_FREEPOINT_FREE);
	EXPECT_FALSE(spots.isReservedBy(1, 7, 11, 350));
	EXPECT_EQ(spots.expire(1, 350), (uint32)1); // housekeeping clears it once
	EXPECT_EQ(spots.expire(1, 350), (uint32)0);

	// After grace another owner can claim it; the old owner cannot release it.
	EXPECT_EQ(spots.claim(1, 7, 22, 350, 50, 0), KAI_CLAIM_OK);
	EXPECT_EQ(spots.ownerOf(1, 7, 350), (uint32)22);
	EXPECT_FALSE(spots.release(1, 7, 11, 351, 0));
	EXPECT_EQ(spots.ownerOf(1, 7, 351), (uint32)22);

	// renew() extends an active lease only, never a grace reservation.
	EXPECT_EQ(spots.claim(1, 7, 33, 400, 20, 10), KAI_CLAIM_OK); // expiry 420, grace until 430
	EXPECT_FALSE(spots.renew(1, 7, 22, 410, 20)); // not the owner
	EXPECT_TRUE(spots.renew(1, 7, 33, 410, 20));  // expiry 430
	EXPECT_TRUE(spots.isHeldBy(1, 7, 33, 429));
	EXPECT_FALSE(spots.isHeldBy(1, 7, 33, 430));
	EXPECT_TRUE(spots.isReservedBy(1, 7, 33, 430));
	EXPECT_FALSE(spots.renew(1, 7, 33, 430, 20)); // lease ran out into grace
	EXPECT_FALSE(spots.renew(1, 7, 33, 430, 0));

	// A fresh claim by the same owner after grace is a plain claim.
	EXPECT_EQ(spots.claim(1, 7, 33, 440, 20, 10), KAI_CLAIM_OK);
	EXPECT_EQ(spots.ownerOf(1, 7, 441), (uint32)33);

	// Default grace applies when no grace argument is given.
	EXPECT_EQ(spots.claim(2, 5, 44, 1000, 50), KAI_CLAIM_OK); // expiry 1050
	EXPECT_TRUE(spots.isHeldBy(2, 5, 44, 1049));
	EXPECT_FALSE(spots.isHeldBy(2, 5, 44, 1050));
	EXPECT_TRUE(spots.isReservedBy(2, 5, 44, 1050 + KAI_FREEPOINT_DEFAULT_GRACE_TICKS - 1));
	EXPECT_FALSE(spots.isReservedBy(2, 5, 44, 1050 + KAI_FREEPOINT_DEFAULT_GRACE_TICKS));
	EXPECT_EQ(spots.ownerOf(2, 5, 1050 + KAI_FREEPOINT_DEFAULT_GRACE_TICKS), KAI_FREEPOINT_FREE);
}

TEST(KaiFreepoint, RetentionAfterLeaveKeepsSeat)
{
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(3, 9));

	// 40 claims at 1000 for 100 ticks (held until 1100) and leaves at 1080
	// with 40 ticks of grace: reserved for 40 until 1120.
	EXPECT_EQ(spots.claim(3, 9, 40, 1000, 100, 60), KAI_CLAIM_OK);
	EXPECT_TRUE(spots.release(3, 9, 40, 1080, 40));
	EXPECT_FALSE(spots.isHeldBy(3, 9, 40, 1080));
	EXPECT_TRUE(spots.isReservedBy(3, 9, 40, 1080));
	EXPECT_EQ(spots.ownerOf(3, 9, 1080), (uint32)40);

	// A passer-by cannot steal the seat during the grace window.
	EXPECT_EQ(spots.claim(3, 9, 41, 1100, 50), KAI_CLAIM_TAKEN);
	uint32 spot = 0;
	EXPECT_FALSE(spots.findFreeSpot(3, 41, 1100, spot));
	ASSERT_TRUE(spots.findFreeSpot(3, 40, 1100, spot)); // the previous owner finds it
	EXPECT_EQ(spot, (uint32)9);

	// 40 comes back before the grace ends: the lease restarts.
	EXPECT_EQ(spots.claim(3, 9, 40, 1119, 50, 60), KAI_CLAIM_RENEWED); // expiry 1169
	EXPECT_TRUE(spots.isHeldBy(3, 9, 40, 1119));
	EXPECT_EQ(spots.ownerOf(3, 9, 1119), (uint32)40);

	// Leave again with grace 0: free at once, the next NPC may sit down.
	EXPECT_TRUE(spots.release(3, 9, 40, 1150, 0));
	EXPECT_FALSE(spots.isHeldBy(3, 9, 40, 1150));
	EXPECT_FALSE(spots.isReservedBy(3, 9, 40, 1150));
	EXPECT_EQ(spots.ownerOf(3, 9, 1150), KAI_FREEPOINT_FREE);
	EXPECT_EQ(spots.claim(3, 9, 41, 1150, 50), KAI_CLAIM_OK);
	EXPECT_EQ(spots.ownerOf(3, 9, 1150), (uint32)41);

	// Only an active lease of the owner can be released, and only once.
	EXPECT_FALSE(spots.release(3, 9, 40, 1151, 0));
	EXPECT_TRUE(spots.release(3, 9, 41, 1151, 0));
	EXPECT_FALSE(spots.release(3, 9, 41, 1151, 0));
}

TEST(KaiFreepoint, FindFreeSpotAndLazyExpiry)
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
	EXPECT_EQ(spots.claim(5, spot, 101, 1000, 100, 0), KAI_CLAIM_OK); // expiry 1100

	// Spot 10 is now own/taken: the next free spot is 20.
	ASSERT_TRUE(spots.findFreeSpot(5, 101, 1000, spot));
	EXPECT_EQ(spot, (uint32)10); // own spot stays available
	ASSERT_TRUE(spots.findFreeSpot(5, 102, 1000, spot));
	EXPECT_EQ(spot, (uint32)20);
	EXPECT_EQ(spots.claim(5, 20, 102, 1000, 20, 0), KAI_CLAIM_OK); // expiry 1020

	ASSERT_TRUE(spots.findFreeSpot(5, 103, 1000, spot));
	EXPECT_EQ(spot, (uint32)30);
	EXPECT_EQ(spots.claim(5, 30, 103, 1000, 100, 0), KAI_CLAIM_OK); // expiry 1100
	EXPECT_FALSE(spots.findFreeSpot(5, 104, 1000, spot)); // cell 5 is full

	// At 1005 spot 20 is still 102's lease: 102 finds its own spot, 104 finds none.
	ASSERT_TRUE(spots.findFreeSpot(5, 102, 1005, spot));
	EXPECT_EQ(spot, (uint32)20);
	EXPECT_FALSE(spots.findFreeSpot(5, 104, 1005, spot));

	// Spot 20 expires at tick 1020 (grace 0): it shows up as free lazily.
	ASSERT_TRUE(spots.findFreeSpot(5, 104, 1020, spot));
	EXPECT_EQ(spot, (uint32)20);
	EXPECT_EQ(spots.ownerOf(5, 20, 1020), KAI_FREEPOINT_FREE);
	EXPECT_EQ(spots.claim(5, 20, 104, 1020, 100, 0), KAI_CLAIM_OK); // expiry 1120

	// At 1100 the leases of 101 (10) and 103 (30) expire: 10 is the first free.
	ASSERT_TRUE(spots.findFreeSpot(5, 105, 1100, spot));
	EXPECT_EQ(spot, (uint32)10);
	EXPECT_FALSE(spots.findFreeSpot(5, 105, 1099, spot)); // all valid at 1099
	EXPECT_FALSE(spots.findFreeSpot(99, 0, 1000, spot));  // unknown cell
}

TEST(KaiFreepoint, ReleaseAllEntersRetention)
{
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(1, 1));
	ASSERT_TRUE(spots.addSpot(1, 2));
	ASSERT_TRUE(spots.addSpot(2, 1));

	EXPECT_EQ(spots.claim(1, 1, 50, 100, 100, 50), KAI_CLAIM_OK); // expiry 200, grace until 250
	EXPECT_EQ(spots.claim(2, 1, 50, 100, 100, 50), KAI_CLAIM_OK);
	EXPECT_EQ(spots.claim(1, 2, 60, 100, 100, 50), KAI_CLAIM_OK);

	// 50 is interrupted at 150: both spots enter retention until 170.
	EXPECT_EQ(spots.releaseAll(50, 150, 20), (uint32)2);
	EXPECT_FALSE(spots.isHeldBy(1, 1, 50, 150));
	EXPECT_TRUE(spots.isReservedBy(1, 1, 50, 150));
	EXPECT_EQ(spots.ownerOf(1, 1, 150), (uint32)50);
	EXPECT_EQ(spots.ownerOf(2, 1, 150), (uint32)50);
	EXPECT_EQ(spots.releaseAll(50, 150, 20), (uint32)0); // nothing active left

	// Other owners stay untouched.
	EXPECT_TRUE(spots.isHeldBy(1, 2, 60, 150));
	EXPECT_EQ(spots.ownerOf(1, 2, 150), (uint32)60);

	// During grace a passer-by is refused; at 170 the spot is free lazily.
	EXPECT_EQ(spots.claim(1, 1, 70, 169, 10, 0), KAI_CLAIM_TAKEN);
	EXPECT_EQ(spots.ownerOf(1, 1, 170), KAI_FREEPOINT_FREE);
	EXPECT_EQ(spots.claim(1, 1, 70, 170, 10, 0), KAI_CLAIM_OK);
	EXPECT_EQ(spots.releaseAll(KAI_FREEPOINT_FREE, 150, 20), (uint32)0);
}

TEST(KaiFreepoint, ExpireSweepsEndedRetention)
{
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(1, 1));
	ASSERT_TRUE(spots.addSpot(1, 2));

	EXPECT_EQ(spots.claim(1, 1, 10, 100, 50, 100), KAI_CLAIM_OK);  // expiry 150, grace until 250
	EXPECT_EQ(spots.claim(1, 2, 20, 100, 300, 100), KAI_CLAIM_OK); // expiry 400, grace until 500

	// Spot 1's lease ends at 150 into grace; expire does not clear it yet.
	EXPECT_FALSE(spots.isHeldBy(1, 1, 10, 150));
	EXPECT_EQ(spots.expire(1, 150), (uint32)0);
	EXPECT_TRUE(spots.isReservedBy(1, 1, 10, 249));

	// At 250 the grace ends: expire clears spot 1 and leaves held spot 2.
	EXPECT_EQ(spots.expire(1, 250), (uint32)1);
	EXPECT_EQ(spots.expire(1, 250), (uint32)0);
	EXPECT_EQ(spots.ownerOf(1, 1, 250), KAI_FREEPOINT_FREE);
	EXPECT_TRUE(spots.isHeldBy(1, 2, 20, 250));
	EXPECT_EQ(spots.expire(1, 250), (uint32)0);

	EXPECT_EQ(spots.claim(1, 1, 30, 250, 50, 0), KAI_CLAIM_OK);
	EXPECT_EQ(spots.expire(1, 251), (uint32)0);

	// By 600 both spots ended their lease and grace: both are swept.
	EXPECT_EQ(spots.expire(1, 600), (uint32)2);
	EXPECT_EQ(spots.ownerOf(1, 1, 600), KAI_FREEPOINT_FREE);
	EXPECT_EQ(spots.ownerOf(1, 2, 600), KAI_FREEPOINT_FREE);
}

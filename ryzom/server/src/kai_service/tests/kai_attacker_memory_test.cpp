// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2027  bierdosenhalter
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

// NPC-248: the attacker memory decisions - a player who attacked an NPC and
// then stepped into the water (or hid behind an obstacle the bot has no path
// around) stays the attacker: the aggro side holds him in the retention queue
// until he is reachable again or the deadline passes, the witness side delays
// the no-kill regret so he keeps reading hostile for that time.

#include "stdpch.h"
#include "kai_attacker_memory.h"

#include <gtest/gtest.h>

using namespace KAI_ATTACKER_MEMORY;

TEST(KaiAttackerMemory, SecondsToTicks)
{
	// The Ryzom clock: 1 tick = 0.1 s. 0 stays 0 (feature off).
	EXPECT_EQ(attackerMemoryTicks(60), (uint32)600);
	EXPECT_EQ(attackerMemoryTicks(1), (uint32)10);
	EXPECT_EQ(attackerMemoryTicks(0), (uint32)0);
}

TEST(KaiAttackerMemory, ReachableAgainGatesWaterLeashAndNoPath)
{
	// In the water: never reachable, whatever else is true.
	EXPECT_FALSE(attackerReachableAgain(true, false, 100.f, true));
	// Not a valid aggro target (dead, gone, out of the leash place).
	EXPECT_FALSE(attackerReachableAgain(false, false, 100.f, false));
	// Out of the water and a valid target: reachable.
	EXPECT_TRUE(attackerReachableAgain(false, false, 0.f, true));
	// Lost without a path: standing still behind the same obstacle must not
	// retry the path search every tick; only a real move makes it worth it.
	EXPECT_FALSE(attackerReachableAgain(false, true, KAI_ATTACKER_MEMORY_NO_PATH_MOVE_M - 1.f, true));
	EXPECT_TRUE(attackerReachableAgain(false, true, KAI_ATTACKER_MEMORY_NO_PATH_MOVE_M, true));
}

TEST(KaiAttackerMemory, RetentionDecision)
{
	// An attacker who left the mirror is dropped without a lost-aggro message.
	EXPECT_EQ(attackerMemoryAction(false, true, false), DropAttacker);
	EXPECT_EQ(attackerMemoryAction(false, false, true), DropAttacker);
	// Reachable again: the entry goes back into the live list, deadline or not.
	EXPECT_EQ(attackerMemoryAction(true, true, false), RestoreAttacker);
	EXPECT_EQ(attackerMemoryAction(true, true, true), RestoreAttacker);
	// Still unreachable: hold while the deadline stands, expire with it.
	// That expiry is the attacker timeout, not an instant forget at the water edge.
	EXPECT_EQ(attackerMemoryAction(true, false, false), HoldAttacker);
	EXPECT_EQ(attackerMemoryAction(true, false, true), ExpireAttacker);
}

TEST(KaiAttackerMemory, NoKillSofteningWaitsForTheCooldown)
{
	const uint64 episodeTick = 1000;
	const uint64 applyTick = episodeTick + attackerMemoryTicks(60); // 1600
	// While the fight episode of that player is active the regret waits.
	EXPECT_FALSE(noKillSofteningDue(true, applyTick, applyTick + 100));
	// Before the cooldown ends the attacker stays hostile.
	EXPECT_FALSE(noKillSofteningDue(false, applyTick, applyTick - 1));
	// From the apply tick on the regret may be written.
	EXPECT_TRUE(noKillSofteningDue(false, applyTick, applyTick));
	EXPECT_TRUE(noKillSofteningDue(false, applyTick, applyTick + 500));
}

TEST(KaiAttackerMemory, NoKillSofteningStalePrune)
{
	// A pending regret older than the memory it belongs to is dropped.
	EXPECT_FALSE(noKillSofteningStale(1000, 1000, 1200));
	EXPECT_FALSE(noKillSofteningStale(1000, 2200, 1200));
	EXPECT_TRUE(noKillSofteningStale(1000, 2201, 1200));
}

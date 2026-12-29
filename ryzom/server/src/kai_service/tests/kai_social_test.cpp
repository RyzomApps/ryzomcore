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

// NPC-132: passive social greeting decision support - free-time eligibility,
// edge trigger, per-pair cooldown and one greeter per player per scan tick.

#include "stdpch.h"
#include "kai_social.h"

#include <gtest/gtest.h>

#include <set>
#include <vector>

using namespace KAI_SOCIAL;
using namespace KAI_SCHEDULE;

TEST(KaiSocial, SocialActivityAllowsFreeTimeAndGapOnly)
{
	EXPECT_TRUE(isSocialActivity(true, false, KAI_ACT_CHAT));
	EXPECT_TRUE(isSocialActivity(true, false, KAI_ACT_LOOK));
	EXPECT_TRUE(isSocialActivity(true, false, KAI_ACT_WANDER));
	EXPECT_TRUE(isSocialActivity(false, false, KAI_ACT_WORK));
	EXPECT_FALSE(isSocialActivity(true, false, KAI_ACT_WORK));
	EXPECT_FALSE(isSocialActivity(true, false, KAI_ACT_EAT));
	EXPECT_FALSE(isSocialActivity(true, false, KAI_ACT_SLEEP));
	EXPECT_FALSE(isSocialActivity(true, true, KAI_ACT_CHAT));
	EXPECT_FALSE(isSocialActivity(false, true, KAI_ACT_WORK));
}

TEST(KaiSocial, EdgeTriggerAndCooldown)
{
	CKaiSocialTracker tracker;
	const SPairKey key(1, 42, 7);
	const uint64 cooldown = 1200;

	// First entry into range: greet candidate.
	EXPECT_TRUE(tracker.noteInRange(key, 100, cooldown));
	EXPECT_TRUE(tracker.isInRange(key));

	// Staying in range never repeats, even after the cooldown passes.
	tracker.markGreeted(key, 100);
	EXPECT_FALSE(tracker.noteInRange(key, 200, cooldown));
	EXPECT_FALSE(tracker.noteInRange(key, 1400, cooldown));
	EXPECT_FALSE(tracker.inCooldown(key, 200, cooldown));
	EXPECT_TRUE(tracker.inCooldown(key, 1299, cooldown));
	EXPECT_FALSE(tracker.inCooldown(key, 1300, cooldown));

	// Leaving and re-entering inside the cooldown marks in range without a greet.
	tracker.noteOutOfRange(key);
	EXPECT_FALSE(tracker.noteInRange(key, 300, cooldown));
	EXPECT_TRUE(tracker.isInRange(key));

	// Re-entering after the cooldown expires greets again.
	tracker.noteOutOfRange(key);
	EXPECT_TRUE(tracker.noteInRange(key, 1500, cooldown));
}

TEST(KaiSocial, RetainNpcRangeClearsPlayersThatLeft)
{
	CKaiSocialTracker tracker;
	const SPairKey p7(1, 42, 7);
	const SPairKey p8(1, 42, 8);
	const SPairKey otherNpc(1, 43, 7);
	const SPairKey otherInstance(2, 42, 7);
	EXPECT_TRUE(tracker.noteInRange(p7, 100, 1000));
	EXPECT_TRUE(tracker.noteInRange(p8, 100, 1000));
	EXPECT_TRUE(tracker.noteInRange(otherNpc, 100, 1000));
	EXPECT_TRUE(tracker.noteInRange(otherInstance, 100, 1000));

	std::set<uint32> inRange;
	inRange.insert(8);
	tracker.retainNpcRange(1, 42, inRange, 120);

	EXPECT_FALSE(tracker.isInRange(p7));
	EXPECT_TRUE(tracker.isInRange(p8));
	EXPECT_TRUE(tracker.isInRange(otherNpc));
	EXPECT_TRUE(tracker.isInRange(otherInstance));
	EXPECT_EQ(tracker.inRangeCount(), (size_t)3);
}

TEST(KaiSocial, NearestGreeterWinsPerPlayer)
{
	std::vector<SGreetCandidate> candidates;
	candidates.push_back(SGreetCandidate(SPairKey(1, 42, 7), 100.0));
	candidates.push_back(SGreetCandidate(SPairKey(1, 43, 7), 25.0));
	candidates.push_back(SGreetCandidate(SPairKey(1, 42, 8), 36.0));
	candidates.push_back(SGreetCandidate(SPairKey(2, 44, 7), 9.0));

	std::vector<SGreetCandidate> winners;
	chooseNearestPerPlayer(candidates, winners);
	ASSERT_EQ(winners.size(), (size_t)3);

	// Per (instance, player): one winner, nearest distance.
	std::map<SPairKey, double> byKey;
	for (size_t i = 0; i < winners.size(); ++i)
		byKey[winners[i].Key] = winners[i].DistanceSq;
	EXPECT_EQ(byKey.size(), (size_t)3);
	// Player 7 in instance 1 is greeted by alias 43, not alias 42.
	bool foundInstance1Player7 = false;
	for (size_t i = 0; i < winners.size(); ++i)
	{
		if (winners[i].Key.InstanceNumber == 1 && winners[i].Key.PlayerIndex == 7)
		{
			foundInstance1Player7 = true;
			EXPECT_EQ(winners[i].Key.GroupAlias, (uint32)43);
			EXPECT_DOUBLE_EQ(winners[i].DistanceSq, 25.0);
		}
		if (winners[i].Key.InstanceNumber == 1 && winners[i].Key.PlayerIndex == 8)
		{
			EXPECT_EQ(winners[i].Key.GroupAlias, (uint32)42);
			EXPECT_DOUBLE_EQ(winners[i].DistanceSq, 36.0);
		}
		if (winners[i].Key.InstanceNumber == 2 && winners[i].Key.PlayerIndex == 7)
		{
			EXPECT_EQ(winners[i].Key.GroupAlias, (uint32)44);
			EXPECT_DOUBLE_EQ(winners[i].DistanceSq, 9.0);
		}
	}
	EXPECT_TRUE(foundInstance1Player7);
}

TEST(KaiSocial, GreetHashIsDeterministic)
{
	EXPECT_EQ(socialHash(42, 7, 1000), socialHash(42, 7, 1000));
	EXPECT_NE(socialHash(42, 7, 1000), socialHash(43, 7, 1000));
	EXPECT_NE(socialHash(42, 7, 1000), socialHash(42, 8, 1000));
}

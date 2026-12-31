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

// NPC-61: reaction gates - greet bands by fame/faction, pair cooldowns,
// call-for-help neighbour burst with NPC cooldown.

#include "stdpch.h"
#include "kai_reaction.h"

#include <gtest/gtest.h>

using namespace KAI_REACTION;

TEST(KaiReaction, FameBandsAndFactionOverride)
{
	EXPECT_EQ(CKaiReactions::fameBand(-101, false), (uint8)0);
	EXPECT_EQ(CKaiReactions::fameBand(-100, false), (uint8)1);
	EXPECT_EQ(CKaiReactions::fameBand(0, false), (uint8)1);
	EXPECT_EQ(CKaiReactions::fameBand(99, false), (uint8)1);
	EXPECT_EQ(CKaiReactions::fameBand(100, false), (uint8)2);
	EXPECT_EQ(CKaiReactions::fameBand(10000, true), (uint8)5);
	EXPECT_EQ(CKaiReactions::fameBand(-500, true), (uint8)3);
}

TEST(KaiReaction, GreetChoosesBandAndGatesPairCooldown)
{
	CKaiReactions reactions;
	reactions.registerNpc(42);

	SKaiReaction r = reactions.greet(42, 7, 150, false, 1000);
	ASSERT_EQ(r.Kind, KAI_REACT_GREET);
	EXPECT_EQ(r.LineIndex, (uint8)2);

	// Same pair within cooldown: quiet.
	SKaiReaction again = reactions.greet(42, 7, 150, false, 1099);
	EXPECT_EQ(again.Kind, KAI_REACT_NONE);

	// Cooldown expired.
	EXPECT_EQ(reactions.greet(42, 7, 150, false, 1100).Kind, KAI_REACT_GREET);

	// A different player is unaffected by the pair cooldown.
	EXPECT_EQ(reactions.greet(42, 8, -200, false, 1099).Kind, KAI_REACT_GREET);

	// Unknown NPC reacts to nothing.
	EXPECT_EQ(reactions.greet(9, 7, 150, false, 1200).Kind, KAI_REACT_NONE);
}

TEST(KaiReaction, TargetFollowZoneHaveSeparatePairCooldowns)
{
	CKaiReactions reactions;
	reactions.registerNpc(42);

	ASSERT_EQ(reactions.playerTarget(42, 7, 1000).Kind, KAI_REACT_TARGET);
	EXPECT_EQ(reactions.playerTarget(42, 7, 1050).Kind, KAI_REACT_NONE);
	// Other kinds for the same pair are independent.
	ASSERT_EQ(reactions.playerFollow(42, 7, 1050).Kind, KAI_REACT_FOLLOW);
	ASSERT_EQ(reactions.zoneEnter(42, 7, 1050).Kind, KAI_REACT_ZONE_ENTER);
	EXPECT_EQ(reactions.playerFollow(42, 7, 1100).Kind, KAI_REACT_NONE);

	// Re-register drops cooldowns.
	reactions.registerNpc(42);
	EXPECT_EQ(reactions.playerFollow(42, 7, 1100).Kind, KAI_REACT_FOLLOW);

	// Unregistered NPC is quiet.
	reactions.unregisterNpc(42);
	EXPECT_EQ(reactions.zoneEnter(42, 7, 1200).Kind, KAI_REACT_NONE);
	EXPECT_FALSE(reactions.isRegistered(42));
}

TEST(KaiReaction, CallForHelpGatesAndDedupesNeighbours)
{
	CKaiReactions reactions;
	reactions.registerNpc(42);

	std::vector<uint32> neighbours;
	neighbours.push_back(43);
	neighbours.push_back(44);
	neighbours.push_back(43);
	neighbours.push_back(42); // self: removed

	std::vector<uint32> out;
	ASSERT_TRUE(reactions.callForHelp(42, neighbours, out, 1000));
	ASSERT_EQ(out.size(), (size_t)2);
	EXPECT_EQ(out[0], (uint32)43);
	EXPECT_EQ(out[1], (uint32)44);

	// Within the NPC help cooldown: quiet, out untouched: the gated path
	// leaves the caller's vector alone (see the callForHelp contract).
	EXPECT_FALSE(reactions.callForHelp(42, neighbours, out, 1299));
	EXPECT_EQ(out.size(), (size_t)2);
	EXPECT_EQ(out[0], (uint32)43);
	EXPECT_EQ(out[1], (uint32)44);

	// Cooldown expired: burst again.
	ASSERT_TRUE(reactions.callForHelp(42, neighbours, out, 1300));
	EXPECT_EQ(out.size(), (size_t)2);

	// Unknown NPC returns false.
	EXPECT_FALSE(reactions.callForHelp(9, neighbours, out, 1400));

	// An NPC with no neighbours still stamps its cooldown.
	std::vector<uint32> none;
	ASSERT_TRUE(reactions.callForHelp(42, none, out, 1700));
	EXPECT_EQ(out.size(), (size_t)0);
	EXPECT_FALSE(reactions.callForHelp(42, neighbours, out, 1999));

	EXPECT_EQ(reactions.registeredCount(), (size_t)1);
}

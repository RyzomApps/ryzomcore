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

// NPC-186: guard duty outfit swaps - the slot gate that decides armor vs.
// off-duty look (kai_outfit.h).

#include "stdpch.h"
#include "kai_outfit.h"

#include <gtest/gtest.h>

using namespace KAI_OUTFIT;

TEST(KaiOutfit, SlotGateFollowsTheRoutineSlot)
{
	// Work slots are duty, every other slot is leisure.
	EXPECT_EQ(KAI_OUTFIT_ARMOR, outfitForSlot(KAI_SCHEDULE::KAI_ACT_WORK, true, false));
	EXPECT_EQ(KAI_OUTFIT_LEISURE, outfitForSlot(KAI_SCHEDULE::KAI_ACT_EAT, true, false));
	EXPECT_EQ(KAI_OUTFIT_LEISURE, outfitForSlot(KAI_SCHEDULE::KAI_ACT_CHAT, true, false));
	EXPECT_EQ(KAI_OUTFIT_LEISURE, outfitForSlot(KAI_SCHEDULE::KAI_ACT_WANDER, true, false));
	EXPECT_EQ(KAI_OUTFIT_LEISURE, outfitForSlot(KAI_SCHEDULE::KAI_ACT_LOOK, true, false));
	EXPECT_EQ(KAI_OUTFIT_LEISURE, outfitForSlot(KAI_SCHEDULE::KAI_ACT_SLEEP, true, false));

	// The activity enum drives the gate directly (leisureOutfitSlot).
	EXPECT_FALSE(leisureOutfitSlot(KAI_SCHEDULE::KAI_ACT_WORK));
	EXPECT_TRUE(leisureOutfitSlot(KAI_SCHEDULE::KAI_ACT_EAT));
}

TEST(KaiOutfit, GapAndForcedDutyAlwaysArm)
{
	// A slotless gap arms the guard, whatever activity it is standing in.
	EXPECT_EQ(KAI_OUTFIT_ARMOR, outfitForSlot(KAI_SCHEDULE::KAI_ACT_EAT, false, false));
	EXPECT_EQ(KAI_OUTFIT_ARMOR, outfitForSlot(KAI_SCHEDULE::KAI_ACT_WORK, false, false));

	// A forced duty (fight start, guard response) arms in any slot.
	EXPECT_EQ(KAI_OUTFIT_ARMOR, outfitForSlot(KAI_SCHEDULE::KAI_ACT_EAT, true, true));
	EXPECT_EQ(KAI_OUTFIT_ARMOR, outfitForSlot(KAI_SCHEDULE::KAI_ACT_SLEEP, true, true));
}

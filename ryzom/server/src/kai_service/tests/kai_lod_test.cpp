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

// NPC-98: LOD tiers - candidate mapping, hysteresis, transition events.
// The module is pure clock/state math: no native calls, no VM.

#include "stdpch.h"
#include "kai_lod.h"

#include <gtest/gtest.h>

using namespace KAI_LOD;

namespace
{
	CKaiBudgetQueue makeQueue(uint32 size)
	{
		CKaiBudgetQueue queue;
		queue.init(size);
		return queue;
	}

	struct CollectHandler : IKaiBudgetHandler
	{
		struct Change
		{
			uint32 Instance;
			uint32 OldTier;
			uint32 NewTier;
		};
		std::vector<Change> Changes;

		bool processEntry(const TKaiBudgetEntry &entry) override
		{
			if (entry.Task == KAI_LOD_TASK_CHANGE)
			{
				Change c;
				c.Instance = entry.Instance;
				c.OldTier = entry.ParamA;
				c.NewTier = entry.ParamB;
				Changes.push_back(c);
			}
			return true;
		}
	};
}

TEST(KaiLod, CandidateMapping)
{
	EXPECT_EQ(CKaiLod::candidateTier(CKaiUpdateClass::Fight, false), CKaiLod::Close);
	EXPECT_EQ(CKaiLod::candidateTier(CKaiUpdateClass::Visible, false), CKaiLod::Close);
	EXPECT_EQ(CKaiLod::candidateTier(CKaiUpdateClass::Visible, true), CKaiLod::Close);
	EXPECT_EQ(CKaiLod::candidateTier(CKaiUpdateClass::Far, true), CKaiLod::Middle);
	EXPECT_EQ(CKaiLod::candidateTier(CKaiUpdateClass::Far, false), CKaiLod::Far);
}

TEST(KaiLod, DisabledStaysClose)
{
	KaiLodEnabled.setValue(false);
	CKaiBudgetQueue queue = makeQueue(32);
	CKaiLod lod;
	lod.attachQueue(&queue);
	EXPECT_EQ(lod.update(1, CKaiUpdateClass::Far, false, 1000), CKaiLod::Close);
	EXPECT_EQ(lod.update(1, CKaiUpdateClass::Far, false, 2000), CKaiLod::Close);
	EXPECT_EQ(lod.trackedGroups(), (uint32)0);
	EXPECT_EQ(lod.tierChanges(), (uint64)0);
	EXPECT_TRUE(queue.empty());
}

TEST(KaiLod, DropHysteresis)
{
	KaiLodEnabled.setValue(true);
	KaiLodDropSeconds.setValue(4); // 40 ticks
	KaiLodWakeSeconds.setValue(2);  // 20 ticks
	CKaiLod lod;

	// First classification takes the candidate immediately.
	EXPECT_EQ(lod.update(7, CKaiUpdateClass::Visible, true, 0), CKaiLod::Close);
	EXPECT_EQ(lod.tierCount(CKaiLod::Close), (uint32)1);

	// Out of vision: Middle candidate, drop needs 40 ticks of holding
	// (window: tick 1 + 40 = 41).
	EXPECT_EQ(lod.update(7, CKaiUpdateClass::Far, true, 1), CKaiLod::Close);
	EXPECT_EQ(lod.update(7, CKaiUpdateClass::Far, true, 40), CKaiLod::Close);
	EXPECT_EQ(lod.update(7, CKaiUpdateClass::Far, true, 41), CKaiLod::Middle);

	// District empties: Far candidate, drop window again from tick 42.
	EXPECT_EQ(lod.update(7, CKaiUpdateClass::Far, false, 42), CKaiLod::Middle);
	EXPECT_EQ(lod.update(7, CKaiUpdateClass::Far, false, 81), CKaiLod::Middle);
	EXPECT_EQ(lod.update(7, CKaiUpdateClass::Far, false, 82), CKaiLod::Far);
	EXPECT_EQ(lod.tierCount(CKaiLod::Far), (uint32)1);
	EXPECT_EQ(lod.tierCount(CKaiLod::Close), (uint32)0);
}

TEST(KaiLod, FlappingAtVisionEdgeNeverSwitches)
{
	KaiLodEnabled.setValue(true);
	KaiLodDropSeconds.setValue(4);
	KaiLodWakeSeconds.setValue(2);
	CKaiLod lod;

	EXPECT_EQ(lod.update(9, CKaiUpdateClass::Visible, true, 0), CKaiLod::Close);
	// Alternate visible / not visible every tick: every candidate change
	// restarts the drop window, so the tier holds at Close.
	for (uint64 tick = 1; tick < 200; ++tick)
	{
		const CKaiUpdateClass::EClass cls = (tick % 2 == 0) ? CKaiUpdateClass::Visible : CKaiUpdateClass::Far;
		EXPECT_EQ(lod.update(9, cls, true, tick), CKaiLod::Close) << "tick " << tick;
	}
	EXPECT_EQ(lod.tierChanges(), (uint64)0);
}

TEST(KaiLod, WakeWindowAndTransitionEvents)
{
	KaiLodEnabled.setValue(true);
	KaiLodDropSeconds.setValue(4);
	KaiLodWakeSeconds.setValue(2);
	CKaiBudgetQueue queue = makeQueue(32);
	CKaiLod lod;
	lod.attachQueue(&queue);

	// Close -> Middle -> Far over the drop windows.
	lod.update(5, CKaiUpdateClass::Visible, true, 0);
	lod.update(5, CKaiUpdateClass::Far, true, 10);
	lod.update(5, CKaiUpdateClass::Far, true, 50); // Middle
	lod.update(5, CKaiUpdateClass::Far, false, 51);
	lod.update(5, CKaiUpdateClass::Far, false, 91); // Far

	// Player comes back: Close candidate needs the wake window (20 ticks).
	lod.update(5, CKaiUpdateClass::Visible, true, 92);
	lod.update(5, CKaiUpdateClass::Visible, true, 111); // 19 ticks, still Far
	lod.update(5, CKaiUpdateClass::Visible, true, 112); // wakes

	EXPECT_EQ(lod.tierOf(5), CKaiLod::Close);
	EXPECT_EQ(lod.tierChanges(), (uint64)3);

	CollectHandler handler;
	EXPECT_EQ(queue.runBudget(100000, handler), (uint32)3);
	ASSERT_EQ(handler.Changes.size(), (size_t)3);
	EXPECT_EQ(handler.Changes[0].Instance, (uint32)5);
	EXPECT_EQ(handler.Changes[0].OldTier, (uint32)CKaiLod::Close);
	EXPECT_EQ(handler.Changes[0].NewTier, (uint32)CKaiLod::Middle);
	EXPECT_EQ(handler.Changes[1].OldTier, (uint32)CKaiLod::Middle);
	EXPECT_EQ(handler.Changes[1].NewTier, (uint32)CKaiLod::Far);
	EXPECT_EQ(handler.Changes[2].OldTier, (uint32)CKaiLod::Far);
	EXPECT_EQ(handler.Changes[2].NewTier, (uint32)CKaiLod::Close);
}

TEST(KaiLod, FightHoldsClose)
{
	KaiLodEnabled.setValue(true);
	KaiLodDropSeconds.setValue(0); // immediate drops
	KaiLodWakeSeconds.setValue(0);
	CKaiLod lod;

	lod.update(3, CKaiUpdateClass::Far, false, 0);
	EXPECT_EQ(lod.tierOf(3), CKaiLod::Far);
	// A fight is Close from the next classification, wake window 0.
	lod.update(3, CKaiUpdateClass::Fight, false, 1);
	EXPECT_EQ(lod.tierOf(3), CKaiLod::Close);
	// The fight ends and the group is still out of vision: drop again.
	lod.update(3, CKaiUpdateClass::Far, false, 2);
	EXPECT_EQ(lod.tierOf(3), CKaiLod::Far);
}

TEST(KaiLod, CountersAndDetach)
{
	KaiLodEnabled.setValue(true);
	KaiLodDropSeconds.setValue(0);
	KaiLodWakeSeconds.setValue(0);
	CKaiLod lod;

	lod.update(1, CKaiUpdateClass::Visible, true, 0);
	lod.update(2, CKaiUpdateClass::Far, true, 0);
	lod.update(3, CKaiUpdateClass::Far, false, 0);
	EXPECT_EQ(lod.tierCount(CKaiLod::Close), (uint32)1);
	EXPECT_EQ(lod.tierCount(CKaiLod::Middle), (uint32)1);
	EXPECT_EQ(lod.tierCount(CKaiLod::Far), (uint32)1);
	EXPECT_EQ(lod.trackedGroups(), (uint32)3);
	EXPECT_EQ(lod.tierCount(CKaiLod::Count), (uint32)0);

	lod.detach(3);
	EXPECT_EQ(lod.tierCount(CKaiLod::Far), (uint32)0);
	EXPECT_EQ(lod.trackedGroups(), (uint32)2);
	lod.detach(999); // unknown group: no effect
	lod.detach(1);
	lod.detach(2);
	EXPECT_EQ(lod.trackedGroups(), (uint32)0);
	EXPECT_EQ(lod.tierCount(CKaiLod::Close), (uint32)0);

	lod.update(4, CKaiUpdateClass::Far, false, 10);
	lod.clearAll();
	EXPECT_EQ(lod.trackedGroups(), (uint32)0);
	EXPECT_EQ(lod.tierCount(CKaiLod::Far), (uint32)0);
	EXPECT_EQ(lod.tierChanges(), (uint64)0);
}

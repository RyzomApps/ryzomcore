// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  Ryzom Core contributors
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

// FI-64: the pure active spot selection (FISHING::selectActiveSpots in game_share/fishing.h):
// candidate pool per region, FishingActiveSpotCount active candidates picked over it,
// rotationIndex advancing the window. The EGS CFishingSpotManager feeds its candidate pools and
// the CVar-derived rotation index into this helper, so the shipped behaviour (all spots active)
// and the rotation share are proven here without a shard.

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

#include "nel/misc/types_nl.h"
#include "game_share/fishing.h"

using namespace FISHING;

TEST(FishingActiveSpots, AllCandidatesActiveWhenActiveCountZero)
{
	// CVar default (FishingActiveSpotCount 0): every candidate stays active, the shipped behaviour.
	EXPECT_EQ(selectActiveSpots(5, 0, 0), std::vector<uint32>({ 0, 1, 2, 3, 4 }));
	// The rotation index cannot shrink the selection while activeCount is 0.
	EXPECT_EQ(selectActiveSpots(5, 0, 7), std::vector<uint32>({ 0, 1, 2, 3, 4 }));
}

TEST(FishingActiveSpots, AllCandidatesActiveWhenActiveCountCoversPool)
{
	// Range rule: activeCount >= candidateCount is the same all-active selection.
	EXPECT_EQ(selectActiveSpots(3, 3, 0), std::vector<uint32>({ 0, 1, 2 }));
	EXPECT_EQ(selectActiveSpots(3, 9, 2), std::vector<uint32>({ 0, 1, 2 }));
}

TEST(FishingActiveSpots, EmptyPoolSelectsNothing)
{
	EXPECT_TRUE(selectActiveSpots(0, 0, 0).empty());
	EXPECT_TRUE(selectActiveSpots(0, 4, 3).empty());
}

TEST(FishingActiveSpots, InitialWindowPicksFirstActiveCount)
{
	// rotationIndex 0 (no rotation yet): the window is the first activeCount candidates.
	const std::vector<uint32> sel = selectActiveSpots(6, 2, 0);
	ASSERT_EQ(2u, sel.size());
	EXPECT_EQ(std::vector<uint32>({ 0, 1 }), sel);
}

TEST(FishingActiveSpots, WindowRotatesByOnePerRotationIndex)
{
	// 6 candidates, 2 active: each rotation advances the window by one candidate position.
	EXPECT_EQ(selectActiveSpots(6, 2, 1), std::vector<uint32>({ 1, 2 }));
	EXPECT_EQ(selectActiveSpots(6, 2, 2), std::vector<uint32>({ 2, 3 }));
	// The window wraps over the candidate ring: position 5 plus position 0.
	EXPECT_EQ(selectActiveSpots(6, 2, 5), std::vector<uint32>({ 0, 5 }));
}

TEST(FishingActiveSpots, RotationIsPeriodicWithCandidateCount)
{
	// rotationIndex values that differ by a multiple of candidateCount select the same window.
	EXPECT_EQ(selectActiveSpots(6, 2, 6), selectActiveSpots(6, 2, 0));
	EXPECT_EQ(selectActiveSpots(6, 2, 13), selectActiveSpots(6, 2, 1));
}

TEST(FishingActiveSpots, SelectionIsSortedAndDeterministic)
{
	// Equal inputs always give the equal, ascending selection (the manager diffs on it).
	const std::vector<uint32> first = selectActiveSpots(7, 3, 5);
	const std::vector<uint32> second = selectActiveSpots(7, 3, 5);
	EXPECT_EQ(first, second);
	EXPECT_TRUE(std::is_sorted(first.begin(), first.end()));
	EXPECT_EQ(3u, first.size());
}

TEST(FishingActiveSpots, EveryCandidateGetsAnEqualShareOverOnePeriod)
{
	// Over candidateCount rotations every candidate is active exactly activeCount times:
	// 6 candidates, 2 active, rotations 0..5 -> 12 active slots = 6 candidates * 2.
	uint32 hits[6] = { 0, 0, 0, 0, 0, 0 };
	for (uint32 k = 0; k < 6; ++k)
	{
		const std::vector<uint32> sel = selectActiveSpots(6, 2, k);
		ASSERT_EQ(2u, sel.size());
		for (size_t i = 0; i < sel.size(); ++i)
			++hits[sel[i]];
	}
	for (uint32 c = 0; c < 6; ++c)
		EXPECT_EQ(2u, hits[c]);
}

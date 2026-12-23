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

// FI-62: the pure spot stock rules (FISHING::SStockState in game_share/fishing.h): consume,
// respawn cooldown and the spot range check. CFishingSpot (EGS) delegates to this state, so the
// exhaustion and refill behaviour the shipped spots show is proven here without a shard.

#include <gtest/gtest.h>

#include "nel/misc/types_nl.h"
#include "nel/misc/vector_2f.h"
#include "game_share/fishing.h"

using namespace FISHING;
using NLMISC::TGameCycle;

namespace {
// A spot with the given stock/max stock and a refill of one point per 'ticks' updates.
SStockState makeStock(uint16 stock, uint16 maxStock, TGameCycle ticks)
{
	SStockState state;
	state.Stock = stock;
	state.MaxStock = maxStock;
	state.RespawnTicks = ticks;
	if (stock < maxStock && ticks > 0)
		state.RespawnCounter = ticks;
	return state;
}
}

TEST(FishingStock, ConsumeFromEmptySpotIsRefused)
{
	// Fresh empty spot (counter not yet armed by a consume): refusal changes nothing and arms nothing.
	SStockState state;
	state.MaxStock = 3;
	state.RespawnTicks = 10;
	EXPECT_FALSE(state.consume());
	EXPECT_EQ(0, state.Stock);
	EXPECT_EQ(0u, state.RespawnCounter);
}

TEST(FishingStock, ConsumeArmsCooldownOnlyOnTheFirstConsume)
{
	SStockState state = makeStock(3, 3, 10);
	ASSERT_TRUE(state.consume());
	EXPECT_EQ(2, state.Stock);
	EXPECT_EQ(10u, state.RespawnCounter);

	// A second consume must not restart the running cooldown.
	ASSERT_TRUE(state.consume());
	EXPECT_EQ(1, state.Stock);
	EXPECT_EQ(10u, state.RespawnCounter);
}

TEST(FishingStock, RefillHappensAfterExactlyRespawnTicks)
{
	SStockState state = makeStock(1, 3, 4);
	for (uint32 i = 0; i < 3; ++i)
	{
		state.update();
		EXPECT_EQ(1, state.Stock) << "no refill before the cooldown ends (tick " << i << ")";
	}
	state.update();
	EXPECT_EQ(2, state.Stock);
}

TEST(FishingStock, TwoCastSessionsOnTheLastStockOnlyOneLanding)
{
	// Two sessions can be active on a one-stock spot; landCatch claims the stock before granting
	// the fish, so the second consume returns false and that session must not land a catch.
	SStockState state = makeStock(1, 1, 0);
	EXPECT_TRUE(state.consume());
	EXPECT_FALSE(state.consume());
	EXPECT_EQ(0, state.Stock);
}

TEST(FishingStock, OnlyOnePointRefillsPerCooldownCycle)
{
	SStockState state = makeStock(1, 3, 4);
	state.update();
	state.update();
	state.update();
	state.update(); // refill: 1 -> 2, counter is rearmed for the next point
	EXPECT_EQ(2, state.Stock);

	// The rest of the same cycle must not refill a second point.
	state.update();
	state.update();
	state.update();
	EXPECT_EQ(2, state.Stock);

	state.update();
	EXPECT_EQ(3, state.Stock);
}

TEST(FishingStock, FullStockNeverRefillsOrCountsDown)
{
	SStockState state = makeStock(3, 3, 4);
	for (uint32 i = 0; i < 20; ++i)
		state.update();
	EXPECT_EQ(3, state.Stock);
	EXPECT_EQ(0u, state.RespawnCounter);
}

TEST(FishingStock, RefillStopsAtMaxStock)
{
	SStockState state = makeStock(2, 3, 2);
	for (uint32 i = 0; i < 50; ++i)
		state.update();
	EXPECT_EQ(3, state.Stock);
	EXPECT_EQ(0u, state.RespawnCounter);
}

TEST(FishingStock, ZeroRespawnTicksNeverRefills)
{
	SStockState state = makeStock(1, 3, 0);
	ASSERT_TRUE(state.consume());
	EXPECT_EQ(0, state.Stock);
	for (uint32 i = 0; i < 20; ++i)
		state.update();
	EXPECT_EQ(0, state.Stock);
}

TEST(FishingStock, CanRefillOnlyWhenDepletedWithPositiveRespawn)
{
	SStockState full = makeStock(3, 3, 4);
	EXPECT_FALSE(full.canRefill());

	SStockState noRespawn = makeStock(1, 3, 0);
	EXPECT_FALSE(noRespawn.canRefill());

	SStockState depleted = makeStock(1, 3, 4);
	EXPECT_TRUE(depleted.canRefill());

	// Refill one point at a time up to max stock; then no more refill is possible.
	SStockState refilling = makeStock(2, 3, 2);
	for (uint32 i = 0; i < 10 && refilling.canRefill(); ++i)
		refilling.update();
	EXPECT_EQ(3, refilling.Stock);
	EXPECT_FALSE(refilling.canRefill());
}

TEST(FishingStockInRange, BoundaryCountsAsInRange)
{
	const NLMISC::CVector2f center(10.0f, 20.0f);
	// radius 5 + extra range 3: the point exactly at 8 m from the center is in range.
	EXPECT_TRUE(SStockState::inRange(NLMISC::CVector2f(18.0f, 20.0f), center, 5.0f, 3.0f));
	// Inside the spot radius itself is trivially in range.
	EXPECT_TRUE(SStockState::inRange(NLMISC::CVector2f(12.0f, 20.0f), center, 5.0f, 0.0f));
}

TEST(FishingStockInRange, JustOutsideRangeIsRejected)
{
	const NLMISC::CVector2f center(10.0f, 20.0f);
	EXPECT_FALSE(SStockState::inRange(NLMISC::CVector2f(18.1f, 20.0f), center, 5.0f, 3.0f));
	EXPECT_FALSE(SStockState::inRange(NLMISC::CVector2f(10.0f, 28.1f), center, 5.0f, 3.0f));
}

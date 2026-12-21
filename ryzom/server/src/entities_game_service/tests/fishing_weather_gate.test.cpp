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

// FI-65: the deposit-style refill gate for fishing spots (FISHING::nameListAllows in
// game_share/fishing.h). The forage deposits gate availability with CDeposit::matchSeason/
// matchWeather/matchTimeOfDay whitelists (empty filter = all); CFishingSpotManager::tickUpdate
// applies the same semantics to the stock refill of CFishingSpot.

#include <gtest/gtest.h>

#include "nel/misc/types_nl.h"
#include "game_share/fishing.h"

using namespace FISHING;

TEST(FishingWeatherGate, EmptyListAllowsEveryKey)
{
	// Shipped behaviour: an empty whitelist gate never closes, not even for an unknown key.
	EXPECT_TRUE(nameListAllows("", "best"));
	EXPECT_TRUE(nameListAllows("", "unknown"));
}

TEST(FishingWeatherGate, ListedKeyIsAllowed)
{
	EXPECT_TRUE(nameListAllows("best;good", "good"));
	EXPECT_TRUE(nameListAllows("spring;autumn", "autumn"));
}

TEST(FishingWeatherGate, UnlistedKeyIsRefused)
{
	// Closed gate: the deposit match* semantics refuse a key outside the whitelist.
	EXPECT_FALSE(nameListAllows("best;good", "worst"));
	EXPECT_FALSE(nameListAllows("winter", "summer"));
}

TEST(FishingWeatherGate, KeysMatchCaseInsensitivelyAndTolerateSpaces)
{
	// CSeason::toString spells "Winter", shards may write "winter"; both must match.
	EXPECT_TRUE(nameListAllows(" Winter ; best\t", "winter"));
	EXPECT_TRUE(nameListAllows(" winter ", "WINTER"));
}

TEST(FishingWeatherGate, UnknownWeatherIsRefusedByNonEmptyList)
{
	// weatherKeyName() reports "unknown" outside the four tiers: a listed whitelist stays closed.
	EXPECT_FALSE(nameListAllows("best;good;bad;worst", "unknown"));
}

TEST(FishingWeatherGate, BlankEntriesAreIgnored)
{
	// "best;;" and a trailing ';' are typos a shard can write; the listed key still matches.
	EXPECT_TRUE(nameListAllows("best;;", "best"));
	EXPECT_TRUE(nameListAllows("good;", "good"));
}

TEST(FishingWeatherGate, ClosedGateFreezesTheRespawnCooldown)
{
	// CFishingSpot::update(false) skips SStockState::update(), so closed ticks freeze the
	// counter: after 'closed' frozen ticks the refill still takes exactly RespawnTicks open ticks.
	SStockState state;
	state.Stock = 2;
	state.MaxStock = 3;
	state.RespawnTicks = 4;
	ASSERT_TRUE(state.consume()); // 2 -> 1, arms the cooldown
	EXPECT_EQ(1, state.Stock);
	EXPECT_EQ(4u, state.RespawnCounter);

	for (uint32 i = 0; i < 3; ++i)
		EXPECT_EQ(1, state.Stock); // closed gate: EGS does not call update(), nothing moves

	for (uint32 i = 0; i < 3; ++i)
	{
		state.update();
		EXPECT_EQ(1, state.Stock) << "no refill before the cooldown ends (open tick " << i << ")";
	}
	state.update();
	EXPECT_EQ(2, state.Stock);
}

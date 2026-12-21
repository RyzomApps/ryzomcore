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

// The parser and range checks of one fishing spot definition (game_share/fishing.h).

#include <gtest/gtest.h>

#include <limits>

#include "nel/misc/types_nl.h"
#include "game_share/fishing.h"

using namespace FISHING;

namespace {
bool parse(const std::string &visualSheet, const std::string &lootTable, double x, double y, const std::string &radius, const std::string &stock, const std::string &respawn, SSpotDef &spot)
{
	std::string error;
	return parseSpotDef(visualSheet, lootTable, x, y, radius, stock, respawn, spot, error);
}

std::string errorOf(const std::string &radius, const std::string &stock, const std::string &respawn)
{
	SSpotDef spot;
	std::string error;
	if (parseSpotDef("fishing_spot.forage_source", "fishing_fish.loot", 0.0, 0.0, radius, stock, respawn, spot, error))
		return std::string();
	return error;
}
}

TEST(FishingSpotDef, ValidDefinition)
{
	SSpotDef spot;
	ASSERT_TRUE(parse("fishing_spot.forage_source", "fishing_fish.loot", 16654.0, -24634.0, "7.0", "5", "60", spot));
	EXPECT_EQ("fishing_spot.forage_source", spot.VisualSheet);
	EXPECT_FLOAT_EQ(16654.0f, spot.X);
	EXPECT_FLOAT_EQ(-24634.0f, spot.Y);
	EXPECT_FLOAT_EQ(7.0f, spot.Radius);
	EXPECT_EQ(5, spot.Stock);
	EXPECT_EQ(60u, spot.RespawnSeconds);
	EXPECT_EQ("fishing_fish.loot", spot.LootTable);
}

TEST(FishingSpotDef, MissingSheetsRejected)
{
	SSpotDef spot;
	std::string error;
	EXPECT_FALSE(parseSpotDef("", "fishing_fish.loot", 0.0, 0.0, "7.0", "5", "60", spot, error));
	EXPECT_NE("", error);
	EXPECT_FALSE(parseSpotDef("fishing_spot.forage_source", "", 0.0, 0.0, "7.0", "5", "60", spot, error));
	EXPECT_NE("", error);
}

TEST(FishingSpotDef, MalformedNumbersRejected)
{
	EXPECT_NE("", errorOf("abc", "5", "60"));
	EXPECT_NE("", errorOf("7.0", "5x", "60"));
	EXPECT_NE("", errorOf("7.0", "5", ""));
	EXPECT_NE("", errorOf("7.0", "-1", "60"));
	EXPECT_NE("", errorOf("7.0", "5", "-5"));
}

TEST(FishingSpotDef, CoordinatesOutOfRange)
{
	SSpotDef spot;
	EXPECT_FALSE(parse("s", "l.loot", 1e9, 0.0, "7.0", "5", "60", spot));
	EXPECT_FALSE(parse("s", "l.loot", 0.0, -200000.0, "7.0", "5", "60", spot));
	// 'nan' and 'inf' parse as numbers: they must not survive either.
	EXPECT_FALSE(parse("s", "l.loot", std::numeric_limits<double>::quiet_NaN(), 0.0, "7.0", "5", "60", spot));
	EXPECT_FALSE(parse("s", "l.loot", 0.0, std::numeric_limits<double>::infinity(), "7.0", "5", "60", spot));
}

TEST(FishingSpotDef, RespawnSecondsClamped)
{
	// 1e9 can no longer reach the (TGameCycle)(respawnSeconds * 10) math unbounded.
	SSpotDef spot;
	ASSERT_TRUE(parse("s", "l.loot", 0.0, 0.0, "7.0", "5", "100000000", spot));
	EXPECT_EQ(604800u, spot.RespawnSeconds); // 604800 * 10 still fits in a sint32 TGameCycle
}

TEST(FishingSpotDef, StockClamped)
{
	SSpotDef spot;
	ASSERT_TRUE(parse("s", "l.loot", 0.0, 0.0, "7.0", "70000", "60", spot));
	EXPECT_EQ(65535, spot.Stock);
}

TEST(FishingSpotDef, RadiusDefaultAndClamp)
{
	SSpotDef spot;
	ASSERT_TRUE(parse("s", "l.loot", 0.0, 0.0, "0", "5", "60", spot));
	EXPECT_FLOAT_EQ(2.0f, spot.Radius); // non-positive radius keeps the documented default
	ASSERT_TRUE(parse("s", "l.loot", 0.0, 0.0, "5000", "5", "60", spot));
	EXPECT_FLOAT_EQ(100.0f, spot.Radius);
}

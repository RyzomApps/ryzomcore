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

// The parser and range checks of one fishing spot line (game_share/fishing.h, FI-52).

#include <gtest/gtest.h>

#include "nel/misc/types_nl.h"
#include "game_share/fishing.h"

using namespace FISHING;

namespace {
bool parse(const std::string &line, SSpotLine &spot)
{
	std::string error;
	return parseSpotLine(line, spot, error);
}

std::string errorOf(const std::string &line)
{
	SSpotLine spot;
	std::string error;
	if (parseSpotLine(line, spot, error))
		return std::string();
	return error;
}
}

TEST(FishingSpotLine, ValidLine)
{
	SSpotLine spot;
	ASSERT_TRUE(parse("spot fishing_spot.forage_source 16654 -24634 7.0 5 60 fishing_fish.loot # test", spot));
	EXPECT_EQ("fishing_spot.forage_source", spot.VisualSheet);
	EXPECT_FLOAT_EQ(16654.0f, spot.X);
	EXPECT_FLOAT_EQ(-24634.0f, spot.Y);
	EXPECT_FLOAT_EQ(7.0f, spot.Radius);
	EXPECT_EQ(5, spot.Stock);
	EXPECT_EQ(60u, spot.RespawnSeconds);
	EXPECT_EQ("fishing_fish.loot", spot.LootTable);
}

TEST(FishingSpotLine, SilentLines)
{
	// comment-only, empty and foreign-keyword lines: false with an empty error (init() stays quiet)
	EXPECT_EQ("", errorOf(""));
	EXPECT_EQ("", errorOf("   "));
	EXPECT_EQ("", errorOf("# a comment"));
	EXPECT_EQ("", errorOf("loot fishing_fish.loot 3"));
}

TEST(FishingSpotLine, MalformedRejected)
{
	EXPECT_NE("", errorOf("spot fishing_spot.forage_source 16654 -24634 7.0 5 60"));
	EXPECT_NE("", errorOf("spot fishing_spot.forage_source x -24634 7.0 5 60 fishing_fish.loot"));
}

TEST(FishingSpotLine, CoordinatesOutOfRange)
{
	SSpotLine spot;
	EXPECT_FALSE(parse("spot s 1e9 0 7.0 5 60 l.loot", spot));
	EXPECT_FALSE(parse("spot s 0 -200000 7.0 5 60 l.loot", spot));
	// 'nan' and 'inf' parse as doubles in a stream: they must not survive either
	EXPECT_FALSE(parse("spot s nan 0 7.0 5 60 l.loot", spot));
	EXPECT_FALSE(parse("spot s 0 inf 7.0 5 60 l.loot", spot));
}

TEST(FishingSpotLine, RespawnSecondsClampedOrRejected)
{
	// -5 and 1e9 can no longer reach the (TGameCycle)(respawnSeconds * 10) math unbounded
	SSpotLine spot;
	EXPECT_FALSE(parse("spot s 0 0 7.0 5 -5 l.loot", spot));
	ASSERT_TRUE(parse("spot s 0 0 7.0 5 100000000 l.loot", spot));
	EXPECT_EQ(604800u, spot.RespawnSeconds); // 604800 * 10 still fits in a sint32 TGameCycle
}

TEST(FishingSpotLine, StockClampedOrRejected)
{
	SSpotLine spot;
	EXPECT_FALSE(parse("spot s 0 0 7.0 -1 60 l.loot", spot));
	ASSERT_TRUE(parse("spot s 0 0 7.0 70000 60 l.loot", spot));
	EXPECT_EQ(65535, spot.Stock);
}

TEST(FishingSpotLine, RadiusDefaultAndClamp)
{
	SSpotLine spot;
	ASSERT_TRUE(parse("spot s 0 0 0 5 60 l.loot", spot));
	EXPECT_FLOAT_EQ(2.0f, spot.Radius); // non-positive radius keeps the documented default
	ASSERT_TRUE(parse("spot s 0 0 5000 5 60 l.loot", spot));
	EXPECT_FLOAT_EQ(100.0f, spot.Radius);
}

// FI-59: optional trailing region field of a spot line.

TEST(FishingSpotLine, RegionDefaultsToDesert)
{
	SSpotLine spot;
	ASSERT_TRUE(parse("spot s 0 0 7.0 5 60 l.loot", spot));
	EXPECT_EQ(SpotRegionDesert, spot.Region);
}

TEST(FishingSpotLine, RegionParsesEachName)
{
	const struct
	{
		const char *Name;
		ESpotRegion Region;
	} cases[] = {
		{"forest", SpotRegionForest},
		{"desert", SpotRegionDesert},
		{"jungle", SpotRegionJungle},
		{"lake", SpotRegionLake},
		{"roots", SpotRegionRoots},
	};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
	{
		SSpotLine spot;
		std::string line = std::string("spot s 0 0 7.0 5 60 l.loot ") + cases[i].Name;
		ASSERT_TRUE(parse(line, spot)) << cases[i].Name;
		EXPECT_EQ(cases[i].Region, spot.Region) << cases[i].Name;
	}
}

TEST(FishingSpotLine, UnknownRegionRefused)
{
	SSpotLine spot;
	EXPECT_FALSE(parse("spot s 0 0 7.0 5 60 l.loot swamp", spot));
	EXPECT_NE("", errorOf("spot s 0 0 7.0 5 60 l.loot swamp"));
	EXPECT_FALSE(parse("spot s 0 0 7.0 5 60 l.loot FOREST", spot));
	EXPECT_FALSE(parse("spot s 0 0 7.0 5 60 l.loot forest extra", spot));
}

TEST(FishingSpotLine, RegionParserBounds)
{
	ESpotRegion region = SpotRegionForest;
	EXPECT_TRUE(parseSpotRegion("roots", region));
	EXPECT_EQ(SpotRegionRoots, region);
	EXPECT_FALSE(parseSpotRegion("", region));
	EXPECT_FALSE(parseSpotRegion("forests", region));
	EXPECT_EQ(SpotRegionRoots, region); // a refused name leaves the output untouched
}

// FI-59: region -> master skill branch and the SFI fallback.

TEST(FishingRegionSkill, MapsEachRegionToMasterBranch)
{
	EXPECT_EQ(SKILLS::SFIFFAEM, regionSkill(SpotRegionForest));
	EXPECT_EQ(SKILLS::SFIFDAEM, regionSkill(SpotRegionDesert));
	EXPECT_EQ(SKILLS::SFIFJAEM, regionSkill(SpotRegionJungle));
	EXPECT_EQ(SKILLS::SFIFLAEM, regionSkill(SpotRegionLake));
	EXPECT_EQ(SKILLS::SFIFPAEM, regionSkill(SpotRegionRoots));
}

TEST(FishingRegionSkill, InvalidRegionFallsBackToSFI)
{
	EXPECT_EQ(SKILLS::SFI, regionSkill((ESpotRegion)-1));
	EXPECT_EQ(SKILLS::SFI, regionSkill((ESpotRegion)99));
}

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

// The achievements definitions file (player_manager/achievement_defs.cpp): the fishing counters the
// hooks feed, and the lines the parser must refuse.

#include <gtest/gtest.h>

#include "nel/misc/app_context.h"
#include "nel/misc/types_nl.h"

#include "player_manager/achievement_defs.h"

using namespace NLMISC;
using namespace std;

// One NeL context for the whole test executable (nlassert, nlwarning).
static CApplicationContext s_Context;

namespace {
// a fame resolver that knows no faction: the fishing lines need none
bool noFaction(const string & /*faction*/, sint32 & /*index*/)
{
	return false;
}

// the fishing lines of data_shard/egs/achievements.txt, plus the lines the parser must refuse
const char *fishingDefs = "category occupations ico_hammer.tga\n"
                          "achievement fish_catch_1 occupations ico_prospecting.tga counter fish_catches 1\n"
                          "achievement fish_catch_25 occupations ico_prospecting.tga counter fish_catches 25\n"
                          "achievement fish_catch_100 occupations ico_prospecting.tga counter fish_catches 100\n"
                          "achievement fish_catch_500 occupations ico_prospecting.tga counter fish_catches 500\n"
                          "achievement fish_quality_100 occupations ico_prospecting.tga counter best_fish_quality 100 hidden\n"
                          "achievement fish_quality_250 occupations ico_prospecting.tga counter best_fish_quality 250\n"
                          "achievement fish_arrowfish occupations ico_prospecting.tga counter fish_it_fishing_arrowfish 1 hidden # Arrow Fish\n"
                          "achievement fish_stingfish occupations ico_prospecting.tga counter fish_it_fishing_stingfish 1 hidden # Sting Fish\n"
                          "achievement fish_kavor occupations ico_prospecting.tga counter fish_it_fishing_kavor 1 hidden # Kavor\n"
                          "achievement fish_drux occupations ico_prospecting.tga counter fish_it_fishing_drux 1 hidden # Drux\n"
                          "achievement fish_skirr occupations ico_prospecting.tga counter fish_it_fishing_skirr 1 hidden # Skirr\n"
                          "achievement fish_trik occupations ico_prospecting.tga counter fish_it_fishing_trik 1 hidden # Trik\n"
                          "achievement fish_vornek occupations ico_prospecting.tga counter fish_it_fishing_vornek 1 hidden # Vornek\n"
                          "achievement fish_zurex occupations ico_prospecting.tga counter fish_it_fishing_zurex 1 hidden # Zurex\n"
                          "achievement fish_kaldr occupations ico_prospecting.tga counter fish_it_fishing_kaldr 1 hidden # Kaldr\n"
                          "achievement fish_skorvax occupations ico_prospecting.tga counter fish_it_fishing_skorvax 1 hidden # Skorvax\n"
                          "achievement all_fish occupations ico_prospecting.tga meta fish_arrowfish,fish_stingfish,fish_kavor,fish_drux,fish_skirr,fish_trik,fish_vornek,fish_zurex,fish_kaldr,fish_skorvax\n"
                          // nothing after the prefix is a species: refused
                          "achievement bad_prefix occupations ico_prospecting.tga counter fish_ 1\n"
                          // a counter that no hook feeds: refused
                          "achievement bad_name occupations ico_prospecting.tga counter best_fish 1\n";

// the parsed fishing block, with the two refused lines skipped
CAchievementDefs parseFishingDefs(uint &skipped)
{
	CAchievementDefs defs;
	skipped = defs.parse(fishingDefs, noFaction);
	return defs;
}

const CAchievementDef *find(const CAchievementDefs &defs, const string &id)
{
	map<string, uint32>::const_iterator it = defs.IndexById.find(id);
	return it == defs.IndexById.end() ? NULL : &defs.Achievements[it->second];
}
}

TEST(AchievementDefs, FishingCountersAreKnown)
{
	uint skipped = 0;
	const CAchievementDefs defs = parseFishingDefs(skipped);

	// the seventeen fishing lines of the sample are kept, the two bogus ones are the only skips
	EXPECT_EQ(2u, skipped);
	EXPECT_EQ(17u, defs.Achievements.size());

	// the counters the fishing hooks feed (achievement_manager.cpp::onFishCaught)
	EXPECT_STREQ("fish_catches", AchCounterFishCatches);
	EXPECT_STREQ("fish_", AchCounterFishPrefix);
	EXPECT_STREQ("best_fish_quality", AchCounterBestFishQuality);

	const char *catchIds[] = { "fish_catch_1", "fish_catch_25", "fish_catch_100", "fish_catch_500" };
	const uint32 catchTargets[] = { 1, 25, 100, 500 };
	for (uint i = 0; i < 4; ++i)
	{
		const CAchievementDef *def = find(defs, catchIds[i]);
		ASSERT_TRUE(def != NULL) << catchIds[i];
		EXPECT_EQ(AchCounter, def->Kind);
		EXPECT_EQ(string(AchCounterFishCatches), def->Arg);
		EXPECT_EQ(catchTargets[i], def->Target);
	}

	const CAchievementDef *quality = find(defs, "fish_quality_250");
	ASSERT_TRUE(quality != NULL);
	EXPECT_EQ(AchCounter, quality->Kind);
	EXPECT_EQ(string(AchCounterBestFishQuality), quality->Arg);
	EXPECT_EQ(250u, quality->Target);
	EXPECT_FALSE(quality->Hidden);

	// the species flags are fish_<the sheet of the fish item, without its extension>: every species a
	// loot table can yield (the two starter fish plus the eight Burning Desert fish) has its own step
	const char *speciesIds[] = { "arrowfish", "stingfish", "kavor", "drux", "skirr", "trik", "vornek", "zurex", "kaldr", "skorvax" };
	for (uint i = 0; i < 10; ++i)
	{
		const CAchievementDef *species = find(defs, string("fish_") + speciesIds[i]);
		ASSERT_TRUE(species != NULL) << speciesIds[i];
		EXPECT_EQ(AchCounter, species->Kind);
		EXPECT_EQ(string(AchCounterFishPrefix) + "it_fishing_" + speciesIds[i], species->Arg);
		EXPECT_TRUE(species->Hidden);
	}
}

TEST(AchievementDefs, UnknownFishingCountersAreRefused)
{
	uint skipped = 0;
	const CAchievementDefs defs = parseFishingDefs(skipped);

	// a bare prefix names no species, and best_fish is not a counter a hook feeds
	EXPECT_EQ(NULL, find(defs, "bad_prefix"));
	EXPECT_EQ(NULL, find(defs, "bad_name"));
}

TEST(AchievementDefs, MetaOverTheSpeciesFlags)
{
	uint skipped = 0;
	const CAchievementDefs defs = parseFishingDefs(skipped);

	const CAchievementDef *meta = find(defs, "all_fish");
	ASSERT_TRUE(meta != NULL);
	EXPECT_EQ(AchMeta, meta->Kind);
	// all ten species steps are members, and the meta is done when all of them are done
	ASSERT_EQ(10u, meta->Members.size());
	EXPECT_EQ(10u, meta->Target);
	for (uint i = 0; i < meta->Members.size(); ++i)
	{
		const CAchievementDef &member = defs.Achievements[meta->Members[i]];
		EXPECT_EQ(AchCounter, member.Kind);
		EXPECT_EQ(0, member.Arg.compare(0, strlen(AchCounterFishPrefix), AchCounterFishPrefix));
	}
}

TEST(AchievementDefs, MetaOfAnUnknownStepIsRefused)
{
	CAchievementDefs defs;
	const uint skipped = defs.parse(
	    "category occupations ico_hammer.tga\n"
	    "achievement fish_arrowfish occupations ico_prospecting.tga counter fish_it_fishing_arrowfish 1 hidden\n"
	    "achievement all_fish occupations ico_prospecting.tga meta fish_arrowfish,fish_ghostfish\n",
	    noFaction);

	EXPECT_EQ(1u, skipped);
	EXPECT_EQ(1u, defs.Achievements.size());
	EXPECT_EQ(NULL, find(defs, "all_fish"));
}

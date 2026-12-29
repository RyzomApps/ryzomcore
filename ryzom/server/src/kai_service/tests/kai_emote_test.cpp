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

// NPC-129: the KAI emote animation catalog - 79 valid names, the situation
// lists and the pick helper.

#include "stdpch.h"
#include "kai_emote.h"

#include <gtest/gtest.h>

#include <algorithm>

using namespace KAI_EMOTE;

namespace
{
	// The expected situation layer, restated here on purpose: a typo added to the
	// table in kai_emote.cpp has to fail here instead of shipping silently.
	struct SSituationExpect
	{
		const char *Name;
		std::vector<std::string> Emotes;
	};

	const std::vector<SSituationExpect> &expectedSituations()
	{
		static const std::vector<SSituationExpect> expected = {
			{"GREET", {"smile", "wave", "bow", "agree", "thank", "bye"}},
			{"HOSTILE", {"gesture", "wicked", "go_away", "angry", "point", "suspicious"}},
			{"ALERT", {"alert", "point", "firm", "serious"}},
			{"FEAR", {"fearful_insecure_nervous_panic_scared", "cry", "unhappy", "kneel"}},
			{"RELIEF", {"relieved_sigh", "smile", "calm"}},
			{"POINT", {"point", "pointleft", "pointright", "pointback", "alert"}},
			{"CHEER", {"applaud", "cheer", "laugh", "lol", "giggle"}},
			{"DANCE", {"dance", "playful", "silly", "cheer", "giggle"}},
			{"TRAIN", {"exercise", "firm", "serious", "alert"}},
			{"WIN", {"heroic", "victory", "brave_great", "cheer", "applaud"}},
			{"GRIEF", {"cry", "sad", "kneel", "praying", "unhappy"}},
			{"DRUNK", {"drunk", "burp", "smack", "silly", "laugh"}},
			{"EAT", {"hungry", "smack", "thank"}},
			{"SLEEP", {"sleepy_yawn_tired", "afk"}},
			{"RELAX", {"relaxed", "relieved_sigh", "calm", "sleepy_yawn_tired"}},
			{"CHAT", {"smile", "laugh", "giggle", "playful", "curious", "puzzled_thoughtful_troubled",
				"surprised", "suspicious", "shifty", "calm", "serious", "doubtful"}},
			{"INTERACT", {"agree", "disagree", "wait", "impatient", "point", "pointleft", "pointright",
				"pointback", "thank", "apologize", "forgive", "blush", "go_away", "follow", "youandme"}},
		};
		return expected;
	}
}

TEST(KaiEmote, CatalogHas79SortedNames)
{
	const std::vector<std::string> &all = allEmotes();
	EXPECT_EQ(79u, all.size());
	EXPECT_TRUE(std::is_sorted(all.begin(), all.end()));
	// No duplicate slipped into the raw list.
	std::vector<std::string> unique = all;
	unique.erase(std::unique(unique.begin(), unique.end()), unique.end());
	EXPECT_EQ(all.size(), unique.size());
	for (const std::string &name : all)
		EXPECT_TRUE(isValidEmote(name)) << name;
}

TEST(KaiEmote, KnownNamesAreValid)
{
	const char *const valid[] = {
		"afk", "agree", "applaud", "brave_great", "cheer", "dance", "drunk", "exercise",
		"heroic", "victory", "point", "pointleft", "pointright", "pointback", "smile",
		"thank", "wave", "youandme", "sleepy_yawn_tired", "relieved_sigh",
		"fearful_insecure_nervous_panic_scared", "ashamed_disgusted_desillusioned_loathing_pitying",
		"cold_contemptuous_disdainful_haughty_megalomaniac_obnoxious",
		"indifferent_neutral_noclue_resigned", "puzzled_thoughtful_troubled", "discreet_hardsilence",
		"revengeful_spitful", "none", "over", "rice",
	};
	for (const char *name : valid)
		EXPECT_TRUE(isValidEmote(name)) << name;
}

TEST(KaiEmote, NonEmotesAreRejected)
{
	// appreciate: the name KAI scripts used before the catalog existed, never a
	// client animation. breakdance: listed in list.emot without animation state.
	// FBT: beta test animation. firework_01..30: item/FX behaviours EGS rejects.
	const char *const invalid[] = {
		"", "appreciate", "breakdance", "FBT", "firework_01", "firework_30", "Smile", "smile ",
		" smile", "sm iles", "happy", "nod", "shrug", "wave_hand", "APPRECIATE",
	};
	for (const char *name : invalid)
		EXPECT_FALSE(isValidEmote(name)) << name;
}

TEST(KaiEmote, EverySituationListIsValid)
{
	const std::vector<SSituationExpect> &expected = expectedSituations();
	EXPECT_EQ((uint32)SITUATION_COUNT, (uint32)expected.size());

	for (uint32 i = 0; i < (uint32)SITUATION_COUNT; ++i)
	{
		const EKaiEmoteSituation situation = (EKaiEmoteSituation)i;
		const char *name = situationName(situation);
		ASSERT_TRUE(name != NULL);
		EXPECT_STREQ(expected[i].Name, name);

		const std::vector<std::string> &emotes = situationEmotes(situation);
		EXPECT_EQ(expected[i].Emotes, emotes) << name;
		EXPECT_FALSE(emotes.empty()) << name;
		for (const std::string &emote : emotes)
			EXPECT_TRUE(isValidEmote(emote)) << name << ": " << emote;

		EKaiEmoteSituation found = SITUATION_COUNT;
		ASSERT_TRUE(situationFromName(name, found));
		EXPECT_EQ(situation, found);
	}
}

TEST(KaiEmote, UnknownSituationNamesFail)
{
	EKaiEmoteSituation situation = GREET;
	EXPECT_FALSE(situationFromName("greet", situation));
	EXPECT_FALSE(situationFromName("HOSTILE ", situation));
	EXPECT_FALSE(situationFromName("", situation));
	EXPECT_FALSE(situationFromName("SMILE", situation));

	EXPECT_TRUE(situationFromName("INTERACT", situation));
	EXPECT_EQ(INTERACT, situation);

	// Out of range situations must not touch the table.
	EXPECT_TRUE(situationFromName("GREET", situation));
	EXPECT_TRUE(situationName(SITUATION_COUNT) == NULL);
	EXPECT_TRUE(situationEmotes(SITUATION_COUNT).empty());
	EXPECT_TRUE(pickEmote(SITUATION_COUNT, 3, NULL) == NULL);
}

TEST(KaiEmote, PickIsDeterministicAndStaysInsideTheList)
{
	const std::vector<std::string> &chat = situationEmotes(CHAT);
	ASSERT_FALSE(chat.empty());
	const uint32 size = (uint32)chat.size();

	for (uint32 value = 0; value < 4 * size; ++value)
	{
		const std::string *picked = pickEmote(CHAT, value, NULL);
		ASSERT_TRUE(picked != NULL);
		EXPECT_EQ(chat[value % size], *picked) << value;
		EXPECT_TRUE(isValidEmote(*picked));
	}

	// The same roll always gives the same animation of the same situation.
	const std::string *first = pickEmote(WIN, 12345u, NULL);
	const std::string *again = pickEmote(WIN, 12345u, NULL);
	ASSERT_TRUE(first != NULL && again != NULL);
	EXPECT_EQ(*first, *again);
}

TEST(KaiEmote, PickAvoidsTheLastAnimation)
{
	// Two entries: both rolls with the previous pick land on the other one.
	const std::string *sleep = pickEmote(SLEEP, 0, NULL);
	ASSERT_TRUE(sleep != NULL);
	EXPECT_STREQ("sleepy_yawn_tired", sleep->c_str());
	const std::string *other = pickEmote(SLEEP, 0, sleep);
	ASSERT_TRUE(other != NULL);
	EXPECT_STREQ("afk", other->c_str());

	const std::string *second = pickEmote(SLEEP, 1, NULL);
	ASSERT_TRUE(second != NULL);
	EXPECT_STREQ("afk", second->c_str());
	const std::string *rolled = pickEmote(SLEEP, 1, second);
	ASSERT_TRUE(rolled != NULL);
	EXPECT_STREQ("sleepy_yawn_tired", rolled->c_str());

	// Every situation: rolling exactly on the last entry steps to the next one.
	for (uint32 i = 0; i < (uint32)SITUATION_COUNT; ++i)
	{
		const EKaiEmoteSituation situation = (EKaiEmoteSituation)i;
		const std::vector<std::string> &emotes = situationEmotes(situation);
		ASSERT_FALSE(emotes.empty());
		for (uint32 index = 0; index < (uint32)emotes.size(); ++index)
		{
			const std::string *picked = pickEmote(situation, index, &emotes[index]);
			ASSERT_TRUE(picked != NULL);
			EXPECT_NE(emotes[index], *picked) << situationName(situation) << " index " << index;
			EXPECT_TRUE(isValidEmote(*picked));
		}
		// A last value that is not part of the list changes nothing.
		const std::string foreign = "appreciate";
		const std::string *unaffected = pickEmote(situation, 0, &foreign);
		ASSERT_TRUE(unaffected != NULL);
		EXPECT_EQ(emotes[0], *unaffected);
	}
}

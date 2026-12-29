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

#include "stdpch.h"

#include "kai_emote.h"

#include <algorithm>
#include <initializer_list>
#include <set>

using namespace std;

namespace KAI_EMOTE
{
	namespace
	{
		// The 79 emote animation states of
		// game_element/anim/anim_set/homin/fy_hom_emots_a__.animation_set
		// (leveldesign classic-next-2). Keep in sync with doc/kai_emote_catalog.md.
		const char *const RawEmotes[] = {
			"afk",
			"agree",
			"alert",
			"angry",
			"apologize",
			"applaud",
			"ashamed_disgusted_desillusioned_loathing_pitying",
			"blush",
			"bow",
			"brave_great",
			"burp",
			"bye",
			"calm",
			"cheer",
			"cold_contemptuous_disdainful_haughty_megalomaniac_obnoxious",
			"cry",
			"curious",
			"dance",
			"disagree",
			"discreet_hardsilence",
			"doubtful",
			"dramatic",
			"drunk",
			"exercise",
			"fearful_insecure_nervous_panic_scared",
			"firm",
			"follow",
			"forgive",
			"gesture",
			"giggle",
			"go_away",
			"guilty",
			"heroic",
			"hungry",
			"impatient",
			"indifferent_neutral_noclue_resigned",
			"interested",
			"kiss",
			"kneel",
			"laugh",
			"lol",
			"none",
			"over",
			"petulant",
			"playful",
			"point",
			"pointback",
			"pointleft",
			"pointright",
			"pompous",
			"praying",
			"puzzled_thoughtful_troubled",
			"relaxed",
			"relieved_sigh",
			"revengeful_spitful",
			"rice",
			"righteous",
			"roar",
			"sad",
			"serious",
			"shifty",
			"shocked",
			"silly",
			"sincerely",
			"sleepy_yawn_tired",
			"smack",
			"smile",
			"squeamish",
			"surprised",
			"suspicious",
			"thank",
			"thirsty",
			"unhappy",
			"unwilling",
			"victory",
			"wait",
			"wave",
			"wicked",
			"youandme",
		};

		const vector<string> &sortedNames()
		{
			static vector<string> names;
			if (names.empty())
			{
				const uint32 count = (uint32)(sizeof(RawEmotes) / sizeof(RawEmotes[0]));
				for (uint32 i = 0; i < count; ++i)
					names.push_back(RawEmotes[i]);
				sort(names.begin(), names.end());
			}
			return names;
		}

		const set<string> &nameSet()
		{
			static set<string> names;
			if (names.empty())
			{
				const vector<string> &all = sortedNames();
				names.insert(all.begin(), all.end());
			}
			return names;
		}

		vector<string> makeList(initializer_list<const char *> names)
		{
			vector<string> list;
			for (const char *name : names)
				list.push_back(name);
			return list;
		}

		struct SSituation
		{
			const char *Name;
			vector<string> Emotes;

			SSituation(const char *name, const vector<string> &emotes)
				: Name(name)
				, Emotes(emotes)
			{
			}
		};

		// Situation table, in the order of EKaiEmoteSituation.
		const vector<SSituation> &situationTable()
		{
			static vector<SSituation> table;
			if (table.empty())
			{
				table.push_back(SSituation("GREET", makeList(
					{"smile", "wave", "bow", "agree", "thank", "bye"})));
				table.push_back(SSituation("HOSTILE", makeList(
					{"gesture", "wicked", "go_away", "angry", "point", "suspicious"})));
				table.push_back(SSituation("ALERT", makeList(
					{"alert", "point", "firm", "serious"})));
				table.push_back(SSituation("FEAR", makeList(
					{"fearful_insecure_nervous_panic_scared", "cry", "unhappy", "kneel"})));
				table.push_back(SSituation("RELIEF", makeList(
					{"relieved_sigh", "smile", "calm"})));
				table.push_back(SSituation("POINT", makeList(
					{"point", "pointleft", "pointright", "pointback", "alert"})));
				table.push_back(SSituation("CHEER", makeList(
					{"applaud", "cheer", "laugh", "lol", "giggle"})));
				table.push_back(SSituation("DANCE", makeList(
					{"dance", "playful", "silly", "cheer", "giggle"})));
				table.push_back(SSituation("TRAIN", makeList(
					{"exercise", "firm", "serious", "alert"})));
				table.push_back(SSituation("WIN", makeList(
					{"heroic", "victory", "brave_great", "cheer", "applaud"})));
				table.push_back(SSituation("GRIEF", makeList(
					{"cry", "sad", "kneel", "praying", "unhappy"})));
				table.push_back(SSituation("DRUNK", makeList(
					{"drunk", "burp", "smack", "silly", "laugh"})));
				table.push_back(SSituation("EAT", makeList(
					{"hungry", "smack", "thank"})));
				table.push_back(SSituation("SLEEP", makeList(
					{"sleepy_yawn_tired", "afk"})));
				table.push_back(SSituation("RELAX", makeList(
					{"relaxed", "relieved_sigh", "calm", "sleepy_yawn_tired"})));
				table.push_back(SSituation("CHAT", makeList(
					{"smile", "laugh", "giggle", "playful", "curious", "puzzled_thoughtful_troubled",
						"surprised", "suspicious", "shifty", "calm", "serious", "doubtful"})));
				table.push_back(SSituation("INTERACT", makeList(
					{"agree", "disagree", "wait", "impatient", "point", "pointleft", "pointright",
						"pointback", "thank", "apologize", "forgive", "blush", "go_away", "follow",
						"youandme"})));
			}
			return table;
		}
	}

	bool isValidEmote(const string &name)
	{
		return nameSet().find(name) != nameSet().end();
	}

	const vector<string> &allEmotes()
	{
		return sortedNames();
	}

	const char *situationName(EKaiEmoteSituation situation)
	{
		const vector<SSituation> &table = situationTable();
		if (situation >= SITUATION_COUNT || (uint32)situation >= (uint32)table.size())
			return NULL;
		return table[(uint32)situation].Name;
	}

	bool situationFromName(const string &name, EKaiEmoteSituation &situation)
	{
		const vector<SSituation> &table = situationTable();
		for (uint32 i = 0; i < (uint32)table.size() && i < SITUATION_COUNT; ++i)
		{
			if (name == table[i].Name)
			{
				situation = (EKaiEmoteSituation)i;
				return true;
			}
		}
		return false;
	}

	const vector<string> &situationEmotes(EKaiEmoteSituation situation)
	{
		static const vector<string> empty;
		const vector<SSituation> &table = situationTable();
		if (situation >= SITUATION_COUNT || (uint32)situation >= (uint32)table.size())
			return empty;
		return table[(uint32)situation].Emotes;
	}

	const string *pickEmote(EKaiEmoteSituation situation, uint32 randValue, const string *last)
	{
		const vector<string> &list = situationEmotes(situation);
		if (list.empty())
			return NULL;

		const uint32 size = (uint32)list.size();
		uint32 index = randValue % size;
		// A repeated pick must not repeat the previous animation as long as the
		// situation has another entry to offer.
		if (last != NULL && size > 1 && list[index] == *last)
			index = (index + 1) % size;
		return &list[index];
	}
}

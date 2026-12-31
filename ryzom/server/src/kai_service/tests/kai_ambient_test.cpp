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

// NPC-88: contextual barks - condition tokens in the ambient pool,
// priority tiers and last-line memory.

#include "stdpch.h"
#include "kai_ambient.h"
#include "kai_speech_throttle.h"

#include <gtest/gtest.h>

using namespace KAI_AMBIENT;

namespace
{
	SKaiAmbientContext ctx(uint16 minute, uint8 dayType, uint8 season, const char *role)
	{
		SKaiAmbientContext context;
		context.MinuteOfDay = minute;
		context.DayType = dayType;
		context.Season = season;
		context.Role = role;
		return context;
	}
}

TEST(KaiAmbient, ParseDefaultsAndConditionTokens)
{
	SKaiAmbientPool pool;
	std::string error;
	const std::string text =
		"# old unconditional row\n"
		"work;P_FORGE;say\n"
		"chat;P_MARKET;say;role=merchant;win=480-720;season=summer;prio=10\n"
		"chat;P_FESTIVAL;shout;day=festival;prio=20\n";
	ASSERT_TRUE(parsePool(text, "ambient.txt", pool, error)) << error;
	ASSERT_EQ(pool.entryCount(), (size_t)3);

	const std::vector<SAmbientEntry> &work = pool.entries(KAI_SCHEDULE::KAI_ACT_WORK);
	ASSERT_EQ(work.size(), (size_t)1);
	EXPECT_TRUE(work[0].Role.empty());
	EXPECT_EQ(work[0].WinStart, (uint16)0);
	EXPECT_EQ(work[0].WinEnd, (uint16)KAI_SCHEDULE::KAI_MINUTES_PER_DAY);
	EXPECT_EQ(work[0].DayType, (uint8)KAI_SCHEDULE::KAI_DAY_ANY);
	EXPECT_EQ(work[0].Season, (uint8)KAI_AMB_SEASON_ANY);
	EXPECT_EQ(work[0].Priority, (uint8)0);

	const std::vector<SAmbientEntry> &chat = pool.entries(KAI_SCHEDULE::KAI_ACT_CHAT);
	ASSERT_EQ(chat.size(), (size_t)2);
	EXPECT_EQ(chat[0].Role, "merchant");
	EXPECT_EQ(chat[0].WinStart, (uint16)480);
	EXPECT_EQ(chat[0].WinEnd, (uint16)720);
	EXPECT_EQ(chat[0].Season, (uint8)KAI_AMB_SUMMER);
	EXPECT_EQ(chat[0].Priority, (uint8)10);
	EXPECT_EQ(chat[1].DayType, (uint8)KAI_SCHEDULE::KAI_DAY_FESTIVAL);
	EXPECT_EQ(chat[1].Mode, (uint8)KAI_AMB_SHOUT);

	// Rejects name file and line.
	EXPECT_FALSE(parsePool("work;P;x=1\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("ambient.txt:1:"), std::string::npos);
	EXPECT_FALSE(parsePool("work;P;say;nop=1\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("unknown condition token"), std::string::npos);
	EXPECT_FALSE(parsePool("work;P;say;token\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("key=value"), std::string::npos);
	EXPECT_FALSE(parsePool("work;P;say;role=Merchant\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("role"), std::string::npos);
	EXPECT_FALSE(parsePool("work;P;say;role=a;role=b\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("repeated role"), std::string::npos);
	EXPECT_FALSE(parsePool("work;P;say;win=720-480\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("win"), std::string::npos);
	EXPECT_FALSE(parsePool("work;P;say;win=1440-1441\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("win"), std::string::npos);
	EXPECT_FALSE(parsePool("work;P;say;win=100\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("win"), std::string::npos);
	EXPECT_FALSE(parsePool("work;P;say;day=monday\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("day"), std::string::npos);
	EXPECT_FALSE(parsePool("work;P;say;season=mudseason\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("season"), std::string::npos);
	EXPECT_FALSE(parsePool("work;P;say;prio=101\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("prio"), std::string::npos);
	EXPECT_FALSE(parsePool("work;P\n", "ambient.txt", pool, error)); // only 2 fields
	EXPECT_NE(error.find("activity;phraseId;mode"), std::string::npos);
}

TEST(KaiAmbient, SeasonFromRyzomDay)
{
	EXPECT_EQ(seasonOfRyzomDay(0), (uint8)KAI_AMB_SPRING);
	EXPECT_EQ(seasonOfRyzomDay(KAI_AMBIENT_SEASON_LENGTH_DAYS - 1), (uint8)KAI_AMB_SPRING);
	EXPECT_EQ(seasonOfRyzomDay(KAI_AMBIENT_SEASON_LENGTH_DAYS), (uint8)KAI_AMB_SUMMER);
	EXPECT_EQ(seasonOfRyzomDay(2 * KAI_AMBIENT_SEASON_LENGTH_DAYS), (uint8)KAI_AMB_AUTUMN);
	EXPECT_EQ(seasonOfRyzomDay(3 * KAI_AMBIENT_SEASON_LENGTH_DAYS), (uint8)KAI_AMB_WINTER);
	EXPECT_EQ(seasonOfRyzomDay(4 * KAI_AMBIENT_SEASON_LENGTH_DAYS), (uint8)KAI_AMB_SPRING);
}

TEST(KaiAmbient, PickEntryConditionsAndPriority)
{
	SKaiAmbientPool pool;
	std::string error;
	const std::string text =
		"chat;P_ANY;say\n"
		"chat;P_MARKET;say;role=merchant;win=480-720;prio=10\n"
		"chat;P_FESTIVAL;say;day=festival;prio=20\n"
		"chat;P_SUMMER;say;season=summer;prio=5\n";
	ASSERT_TRUE(parsePool(text, "ambient.txt", pool, error)) << error;
	const std::string *noLast = NULL;

	// A workday outside the market window: only the unconditional row matches.
	const SAmbientEntry *picked = pickEntry(pool, KAI_SCHEDULE::KAI_ACT_CHAT, ctx(400, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_WINTER, "merchant"), noLast, 0);
	ASSERT_TRUE(picked != NULL);
	EXPECT_EQ(picked->PhraseId, "P_ANY");

	// Wrong role: the merchant row does not match.
	picked = pickEntry(pool, KAI_SCHEDULE::KAI_ACT_CHAT, ctx(600, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_WINTER, "guard"), noLast, 0);
	EXPECT_EQ(picked->PhraseId, "P_ANY");

	// Inside the window on a festival winter day: the festival row wins.
	picked = pickEntry(pool, KAI_SCHEDULE::KAI_ACT_CHAT, ctx(600, KAI_SCHEDULE::KAI_DAY_FESTIVAL, KAI_AMB_WINTER, "merchant"), noLast, 0);
	EXPECT_EQ(picked->PhraseId, "P_FESTIVAL");

	// Window edges are inclusive at start, exclusive at end.
	picked = pickEntry(pool, KAI_SCHEDULE::KAI_ACT_CHAT, ctx(480, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_SUMMER, "merchant"), noLast, 0);
	EXPECT_EQ(picked->PhraseId, "P_MARKET");
	picked = pickEntry(pool, KAI_SCHEDULE::KAI_ACT_CHAT, ctx(720, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_SUMMER, "merchant"), noLast, 0);
	EXPECT_EQ(picked->PhraseId, "P_SUMMER"); // market row out at the edge, season row prio 5 wins

	// Summer without a higher-priority row: the season row wins over the plain row.
	picked = pickEntry(pool, KAI_SCHEDULE::KAI_ACT_CHAT, ctx(400, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_SUMMER, "guard"), noLast, 0);
	EXPECT_EQ(picked->PhraseId, "P_SUMMER");

	// Last-line memory: the just-said line is not repeated.
	const std::string last = "P_SUMMER";
	picked = pickEntry(pool, KAI_SCHEDULE::KAI_ACT_CHAT, ctx(400, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_SUMMER, "guard"), &last, 0);
	EXPECT_EQ(picked->PhraseId, "P_ANY");

	// A pool with only the last line matches nothing.
	SKaiAmbientPool single;
	ASSERT_TRUE(parsePool("chat;P_ONE;say", "ambient.txt", single, error)) << error;
	const std::string lastOnly = "P_ONE";
	EXPECT_TRUE(pickEntry(single, KAI_SCHEDULE::KAI_ACT_CHAT, ctx(600, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_SPRING, ""), &lastOnly, 0) == NULL);
	EXPECT_TRUE(pickEntry(single, KAI_SCHEDULE::KAI_ACT_CHAT, ctx(600, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_SPRING, ""), noLast, 0) != NULL);

	// Unknown activity: no entries.
	EXPECT_TRUE(pickEntry(pool, KAI_SCHEDULE::KAI_ACT_SLEEP, ctx(600, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_SPRING, ""), noLast, 0) == NULL);
}

TEST(KaiAmbient, PickEntryTiesUseRandomValue)
{
	SKaiAmbientPool pool;
	std::string error;
	ASSERT_TRUE(parsePool("chat;P_A;say;prio=7\nchat;P_B;say;prio=7\n", "ambient.txt", pool, error)) << error;
	const std::string *noLast = NULL;
	// Reservoir sampling inside the tier: even picks the later row, odd the first.
	EXPECT_EQ(pickEntry(pool, KAI_SCHEDULE::KAI_ACT_CHAT, ctx(600, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_SPRING, ""), noLast, 0)->PhraseId, "P_B");
	EXPECT_EQ(pickEntry(pool, KAI_SCHEDULE::KAI_ACT_CHAT, ctx(600, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_SPRING, ""), noLast, 1)->PhraseId, "P_A");
	// A lower-priority row never wins over the tier.
	ASSERT_TRUE(parsePool("chat;P_A;say;prio=7\nchat;P_B;say;prio=7\nchat;P_C;say;prio=3\n", "ambient.txt", pool, error)) << error;
	EXPECT_EQ(pickEntry(pool, KAI_SCHEDULE::KAI_ACT_CHAT, ctx(600, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_SPRING, ""), noLast, 4)->PhraseId, "P_B");
}

TEST(KaiAmbient, ParseAnimToken)
{
	SKaiAmbientPool pool;
	std::string error;
	const std::string text =
		"chat;P_PLAIN;say\n"
		"chat;P_LAUGH;say;role=merchant;anim=laugh;win=480-720;prio=15\n"
		"work;P_YAWN;shout;anim=sleepy_yawn_tired\n";
	ASSERT_TRUE(parsePool(text, "ambient.txt", pool, error)) << error;

	const std::vector<SAmbientEntry> &chat = pool.entries(KAI_SCHEDULE::KAI_ACT_CHAT);
	ASSERT_EQ(chat.size(), (size_t)2);
	EXPECT_TRUE(chat[0].Anim.empty());
	EXPECT_EQ(chat[1].Anim, "laugh");
	EXPECT_EQ(chat[1].Role, "merchant");
	EXPECT_EQ(chat[1].WinStart, (uint16)480);
	EXPECT_EQ(chat[1].WinEnd, (uint16)720);
	EXPECT_EQ(chat[1].Priority, (uint8)15);
	const std::vector<SAmbientEntry> &work = pool.entries(KAI_SCHEDULE::KAI_ACT_WORK);
	ASSERT_EQ(work.size(), (size_t)1);
	EXPECT_EQ(work[0].Anim, "sleepy_yawn_tired");

	// Matching and picking stay unchanged and keep the animation with the row.
	const std::string *noLast = NULL;
	const SAmbientEntry *picked = pickEntry(pool, KAI_SCHEDULE::KAI_ACT_CHAT,
		ctx(600, KAI_SCHEDULE::KAI_DAY_WORKDAY, KAI_AMB_WINTER, "merchant"), noLast, 0);
	ASSERT_TRUE(picked != NULL);
	EXPECT_EQ(picked->PhraseId, "P_LAUGH");
	EXPECT_EQ(picked->Anim, "laugh");

	// Unknown emote name rejects the file with file:line.
	EXPECT_FALSE(parsePool("chat;P;say;anim=appreciate\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("ambient.txt:1:"), std::string::npos);
	EXPECT_NE(error.find("unknown animation emote 'appreciate'"), std::string::npos);
	// Repeated anim token rejects the file.
	EXPECT_FALSE(parsePool("chat;P;say;anim=laugh;anim=smile\n", "ambient.txt", pool, error));
	EXPECT_NE(error.find("repeated anim token"), std::string::npos);
}

// NPC-168: txt= carries the literal text of a line; invalid literals (empty,
// brackets, semicolon, non-printable, > 200) reject the file.
TEST(KaiAmbient, ParseTxtToken)
{
	SKaiAmbientPool pool;
	std::string error;
	const std::string text =
		"chat;P_PLAIN;say\n"
		"chat;P_MARKET;say;txt=Fyros goods on the stall.;role=merchant;prio=10\n";
	ASSERT_TRUE(parsePool(text, "ambient.txt", pool, error)) << error;

	const std::vector<SAmbientEntry> &chat = pool.entries(KAI_SCHEDULE::KAI_ACT_CHAT);
	ASSERT_EQ(chat.size(), (size_t)2);
	EXPECT_TRUE(chat[0].Txt.empty());
	EXPECT_EQ(chat[1].Txt, "Fyros goods on the stall.");
	EXPECT_EQ(chat[1].Role, "merchant");

	EXPECT_FALSE(parsePool("chat;P;say;txt=a[b]\n", "ambient.txt", pool, error));
	EXPECT_FALSE(parsePool("chat;P;say;txt=a;b\n", "ambient.txt", pool, error)); // ';' splits the line before parsing
	EXPECT_FALSE(parsePool("chat;P;say;txt=\n", "ambient.txt", pool, error));
	const std::string longTxt(201, 'x');
	EXPECT_FALSE(parsePool("chat;P;say;txt=" + longTxt + "\n", "ambient.txt", pool, error));
	// Repeated txt token rejects the file.
	EXPECT_FALSE(parsePool("chat;P;say;txt=a;txt=b\n", "ambient.txt", pool, error));
}

// NPC-172 follow-up: a say/shout txt= line is spoken as a raw sentence
// (npcChatToChannelSentence), so it needs no phrase row; only an emot= literal
// is looked up by phrase id and gets registered with IOS.
TEST(KaiAmbient, TxtDeliveryPicksSentenceOrPhraseRow)
{
	SKaiAmbientPool pool;
	std::string error;
	const std::string text =
		"chat;P_PLAIN;say\n"
		"chat;P_MARKET;say;txt=Fyros goods on the stall.\n"
		"chat;P_WINE;shout;txt=Wine for sale!\n"
		"chat;P_WAVE;emot;txt=The merchant waves a hand.\n";
	ASSERT_TRUE(parsePool(text, "ambient.txt", pool, error)) << error;

	const std::vector<SAmbientEntry> &chat = pool.entries(KAI_SCHEDULE::KAI_ACT_CHAT);
	ASSERT_EQ(chat.size(), (size_t)4);
	// phrase id lookup: nothing to send raw, nothing to register
	EXPECT_FALSE(needsPhraseRow(chat[0]));
	EXPECT_TRUE(chat[0].Txt.empty());
	// say and shout literals go out as sentences
	EXPECT_FALSE(needsPhraseRow(chat[1]));
	EXPECT_FALSE(needsPhraseRow(chat[2]));
	// the emote literal needs its phrase row
	EXPECT_TRUE(needsPhraseRow(chat[3]));
}

// AUDIT-150: the manager only chats for registered NPCs, so the script binding
// is the registration point. attachNpc replaces the entry of an alias (rebind
// and hot reload refresh schedule and role), detachNpc removes it and an
// unknown alias changes nothing.
TEST(KaiAmbient, RegisterAndReleaseOnTheScriptBinding)
{
	KAI_SCHEDULE::SKaiSchedule schedule;
	KAI_SCHEDULE::SKaiSchedule reloaded;
	CKaiAmbient ambient;
	EXPECT_EQ(ambient.registeredCount(), (size_t)0);

	ambient.attachNpc(101, &schedule, "merchant");
	ambient.attachNpc(102, &schedule, "guard");
	EXPECT_EQ(ambient.registeredCount(), (size_t)2);

	// The same alias is replaced, not appended.
	ambient.attachNpc(101, &reloaded, "guard");
	EXPECT_EQ(ambient.registeredCount(), (size_t)2);

	ambient.detachNpc(101);
	EXPECT_EQ(ambient.registeredCount(), (size_t)1);
	ambient.detachNpc(101);
	EXPECT_EQ(ambient.registeredCount(), (size_t)1);
	ambient.detachNpc(102);
	EXPECT_EQ(ambient.registeredCount(), (size_t)0);
}

TEST(KaiAmbient, SpeechLineKeyPrefersTheSpokenText)
{
	SAmbientEntry entry;
	entry.PhraseId = "P_MARKET";
	EXPECT_EQ(speechLineKey(entry), "P_MARKET");
	entry.Txt = "The market is busy.";
	EXPECT_EQ(speechLineKey(entry), "The market is busy.");
}

TEST(KaiAmbient, ChatterSharesTheScriptSpeechBudget)
{
	// NPC-212: ambient chatter uses the same line key and the same per-group
	// gate as the script `say` lines: a script line and an ambient entry with
	// the same wording collide inside the duplicate window, and the group can
	// speak again once episode and window are over.
	KAI_SPEECH::CKaiSpeechThrottle throttle;
	const KAI_SPEECH::SThrottleConfig cfg;
	const uint64 sec = KAI_SPEECH::KAI_SPEECH_TICKS_PER_SECOND;
	SAmbientEntry entry;
	entry.PhraseId = "P_SMITH";
	entry.Txt = "Mind the embers, homin.";
	const std::string line = speechLineKey(entry);
	ASSERT_EQ(throttle.allowUtterance(1, 42, KAI_SPEECH::KAI_SPEECH_EPISODE_GENERAL, line, 0, cfg),
		KAI_SPEECH::KAI_SPEECH_ALLOW);
	ASSERT_EQ(throttle.allowUtterance(1, 42, KAI_SPEECH::KAI_SPEECH_EPISODE_GENERAL, line, 30 * sec, cfg),
		KAI_SPEECH::KAI_SPEECH_SUPPRESS_DUPLICATE);
	ASSERT_EQ(throttle.allowUtterance(1, 42, KAI_SPEECH::KAI_SPEECH_EPISODE_GENERAL, line, 130 * sec, cfg),
		KAI_SPEECH::KAI_SPEECH_ALLOW);
}

TEST(KaiAmbient, DutyGuardAnimationGate)
{
	// NPC-184: a guard in a work slot (watch, post, patrol duty) plays no
	// ambient animation; free-time slots and all other roles keep theirs.
	EXPECT_FALSE(ambientAnimationAllowedForRole("guard", KAI_SCHEDULE::KAI_ACT_WORK));
	EXPECT_TRUE(ambientAnimationAllowedForRole("guard", KAI_SCHEDULE::KAI_ACT_LOOK));
	EXPECT_TRUE(ambientAnimationAllowedForRole("guard", KAI_SCHEDULE::KAI_ACT_WANDER));
	EXPECT_TRUE(ambientAnimationAllowedForRole("guard", KAI_SCHEDULE::KAI_ACT_CHAT));
	EXPECT_TRUE(ambientAnimationAllowedForRole("guard", KAI_SCHEDULE::KAI_ACT_EAT));
	EXPECT_TRUE(ambientAnimationAllowedForRole("merchant", KAI_SCHEDULE::KAI_ACT_WORK));
	EXPECT_TRUE(ambientAnimationAllowedForRole("giver", KAI_SCHEDULE::KAI_ACT_WORK));
	EXPECT_TRUE(ambientAnimationAllowedForRole("npc", KAI_SCHEDULE::KAI_ACT_WORK));
}

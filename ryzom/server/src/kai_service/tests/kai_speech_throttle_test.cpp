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

// NPC-196/NPC-212: one combat episode speaks one clear call plus spaced
// follow-ups. All conflict kinds share one per-group episode, alarm lines call
// once per attacker with a retry spacer, danger/fear lines are spaced wider, and
// the gate must drop the re-fired alarm lines, keep the designed order of
// scripted scene and death notice lines, and stay bounded in memory.

#include "stdpch.h"
#include "kai_speech_throttle.h"

#include <gtest/gtest.h>

using namespace KAI_SPEECH;

namespace
{
	// KAI ticks: 10 per Ryzom second.
	const uint64 SEC = 10;
	const uint32 INSTANCE = 1;

	SThrottleConfig config(uint32 episodeSeconds, uint32 followupSeconds, uint32 maxLines, uint32 duplicateSeconds)
	{
		SThrottleConfig cfg;
		cfg.EpisodeSeconds = episodeSeconds;
		cfg.FollowupSeconds = followupSeconds;
		cfg.MaxLines = maxLines;
		cfg.DuplicateSeconds = duplicateSeconds;
		return cfg;
	}

	// The shape of the fight handlers of dyron_guard.kai: the episode opens on
	// group_under_attack and the same line re-fires while the fight runs.
	SThrottleConfig fightConfig()
	{
		return config(90, 20, 3, 120);
	}
}

TEST(KaiSpeechThrottle, DefaultConfigMatchesFightSpam)
{
	SThrottleConfig cfg;
	ASSERT_EQ(cfg.EpisodeSeconds, 90u);
	ASSERT_EQ(cfg.FollowupSeconds, 20u);
	ASSERT_EQ(cfg.MaxLines, 3u);
	ASSERT_EQ(cfg.DuplicateSeconds, 120u);
	ASSERT_EQ(cfg.AlarmRetrySeconds, 45u);
	ASSERT_EQ(cfg.FearSeconds, 45u);

	const uint64 start = 1000 * SEC;
	CKaiSpeechThrottle throttle;
	// The alarm call of the attack is spoken.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 10, KAI_SPEECH_EPISODE_FIGHT_START,
		"To arms! Intruders on the west road!", start, cfg), KAI_SPEECH_ALLOW);
	// bot_begin_fight re-fires on the next hit: too close to the call.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 10, KAI_SPEECH_EPISODE_FIGHT_START,
		"You picked the wrong fight.", start + 5 * SEC, cfg), KAI_SPEECH_SUPPRESS_INTERVAL);
	// A later firing of the same handler line is caught as a repeat.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 10, KAI_SPEECH_EPISODE_FIGHT_START,
		"To arms! Intruders on the west road!", start + 40 * SEC, cfg), KAI_SPEECH_SUPPRESS_DUPLICATE);
	// A different line may follow the call once the follow-up gap passed.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 10, KAI_SPEECH_EPISODE_FIGHT_START,
		"You picked the wrong fight.", start + 30 * SEC, cfg), KAI_SPEECH_ALLOW);
}

TEST(KaiSpeechThrottle, RepeatWindowOutlivesTheEpisode)
{
	const SThrottleConfig cfg = config(10, 5, 3, 120);
	const uint64 start = 0;
	CKaiSpeechThrottle throttle;
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 11, KAI_SPEECH_EPISODE_FIGHT_START, "Help!", start, cfg),
		KAI_SPEECH_ALLOW);
	// The episode of the kind is over (10 s), the repeat window is not.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 11, KAI_SPEECH_EPISODE_FIGHT_START, "Help!", 11 * SEC, cfg),
		KAI_SPEECH_SUPPRESS_DUPLICATE);
	// After the repeat window the same call may open a new episode.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 11, KAI_SPEECH_EPISODE_FIGHT_START, "Help!", 130 * SEC, cfg),
		KAI_SPEECH_ALLOW);
}

TEST(KaiSpeechThrottle, EpisodeBudgetCapsTheFollowUps)
{
	const SThrottleConfig cfg = config(90, 0, 2, 0);
	CKaiSpeechThrottle throttle;
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 12, KAI_SPEECH_EPISODE_FIGHT, "a", 0, cfg), KAI_SPEECH_ALLOW);
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 12, KAI_SPEECH_EPISODE_FIGHT, "b", SEC, cfg), KAI_SPEECH_ALLOW);
	// Third line of the same episode: the budget is spent.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 12, KAI_SPEECH_EPISODE_FIGHT, "c", 2 * SEC, cfg),
		KAI_SPEECH_SUPPRESS_BUDGET);
	// The next episode of the kind starts with a fresh budget.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 12, KAI_SPEECH_EPISODE_FIGHT, "d", 100 * SEC, cfg),
		KAI_SPEECH_ALLOW);
}

TEST(KaiSpeechThrottle, ConflictKindsShareOneEpisode)
{
	const SThrottleConfig cfg = config(90, 20, 3, 120);
	CKaiSpeechThrottle throttle;
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 13, KAI_SPEECH_EPISODE_FIGHT_START, "To arms!", 0, cfg),
		KAI_SPEECH_ALLOW);
	// Switching kind does not open a fresh episode: the closing line inside the
	// follow-up gap of the attack call is dropped.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 13, KAI_SPEECH_EPISODE_FIGHT_END, "The road is clear.", 5 * SEC, cfg),
		KAI_SPEECH_SUPPRESS_INTERVAL);
	// After the gap the closing line speaks inside the same episode and spends
	// its shared budget instead of refilling it.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 13, KAI_SPEECH_EPISODE_FIGHT_END, "The road is clear.", 25 * SEC, cfg),
		KAI_SPEECH_ALLOW);
	// Routine speech keeps its own general phase and does not wait for the
	// conflict gap.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 13, KAI_SPEECH_EPISODE_GENERAL, "Good day, homin.", 26 * SEC, cfg),
		KAI_SPEECH_ALLOW);
}

TEST(KaiSpeechThrottle, AlarmCallsOncePerAttackerWithRetry)
{
	const SThrottleConfig cfg = config(90, 20, 3, 120);
	CKaiSpeechThrottle throttle;
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 50, KAI_SPEECH_EPISODE_ALARM, "To arms!", 0, cfg, true, 100),
		KAI_SPEECH_ALLOW);
	// Same attacker: the identical alarm line waits for the retry spacer.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 50, KAI_SPEECH_EPISODE_ALARM, "To arms!", 30 * SEC, cfg, true, 100),
		KAI_SPEECH_SUPPRESS_ALARM);
	// Another attacker is a fresh call once the follow-up gap passed.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 50, KAI_SPEECH_EPISODE_ALARM, "To arms!", 25 * SEC, cfg, true, 200),
		KAI_SPEECH_ALLOW);
	// Same attacker and line after the retry spacer may call again.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 50, KAI_SPEECH_EPISODE_ALARM, "To arms!", 50 * SEC, cfg, true, 100),
		KAI_SPEECH_ALLOW);
}

TEST(KaiSpeechThrottle, NewAttackerStillCallsWhenBudgetIsSpent)
{
	const SThrottleConfig cfg = config(90, 20, 1, 120);
	CKaiSpeechThrottle throttle;
	// The alarm call spends the single line of the shared episode.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 51, KAI_SPEECH_EPISODE_ALARM, "To arms!", 0, cfg, true, 100),
		KAI_SPEECH_ALLOW);
	// An ordinary fight line has no budget left.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 51, KAI_SPEECH_EPISODE_FIGHT, "Hold the line!", 25 * SEC, cfg),
		KAI_SPEECH_SUPPRESS_BUDGET);
	// A fresh attacker still gets its one alarm call in the same episode.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 51, KAI_SPEECH_EPISODE_ALARM, "To arms!", 26 * SEC, cfg, true, 200),
		KAI_SPEECH_ALLOW);
}

TEST(KaiSpeechThrottle, AlarmLineDoesNotRepeatAnotherSystemsSentence)
{
	const SThrottleConfig cfg = config(90, 20, 3, 120);
	CKaiSpeechThrottle throttle;
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 52, KAI_SPEECH_EPISODE_FIGHT_START, "To arms!", 0, cfg),
		KAI_SPEECH_ALLOW);
	// The same sentence from the alarm path is a repeat, not a fresh call.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 52, KAI_SPEECH_EPISODE_ALARM, "To arms!", 25 * SEC, cfg, true, 100),
		KAI_SPEECH_SUPPRESS_DUPLICATE);
	// A different wording of the alarm still speaks.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 52, KAI_SPEECH_EPISODE_ALARM, "Guards, to me!", 26 * SEC, cfg, true, 100),
		KAI_SPEECH_ALLOW);
}

TEST(KaiSpeechThrottle, FearLinesAreSpacedWider)
{
	const SThrottleConfig cfg = config(90, 20, 3, 120);
	CKaiSpeechThrottle throttle;
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 53, KAI_SPEECH_EPISODE_DANGER, "Help me!", 0, cfg),
		KAI_SPEECH_ALLOW);
	// Past the normal follow-up gap, inside the fear window: still silenced.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 53, KAI_SPEECH_EPISODE_DANGER, "Run for the guards!", 25 * SEC, cfg),
		KAI_SPEECH_SUPPRESS_FEAR);
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 53, KAI_SPEECH_EPISODE_DANGER, "Run for the guards!", 50 * SEC, cfg),
		KAI_SPEECH_ALLOW);
}

TEST(KaiSpeechThrottle, SceneBeatDoesNotRefillConflictBudget)
{
	const SThrottleConfig cfg = config(90, 20, 2, 120);
	CKaiSpeechThrottle throttle;
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 54, KAI_SPEECH_EPISODE_FIGHT_START, "Alarm one", 0, cfg),
		KAI_SPEECH_ALLOW);
	// A scripted scene beat during the fight speaks without spending the
	// conflict budget.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 54, KAI_SPEECH_EPISODE_SCENE, "Beat line", 5 * SEC, cfg, false),
		KAI_SPEECH_ALLOW);
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 54, KAI_SPEECH_EPISODE_FIGHT, "Fight follow-up", 25 * SEC, cfg),
		KAI_SPEECH_ALLOW);
	// The budget of two conflict lines is now spent.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 54, KAI_SPEECH_EPISODE_FIGHT, "Fight third line", 55 * SEC, cfg),
		KAI_SPEECH_SUPPRESS_BUDGET);
}

TEST(KaiSpeechThrottle, RoutineSpeechAndAmbientShareOneStream)
{
	const SThrottleConfig cfg = config(90, 20, 3, 120);
	CKaiSpeechThrottle throttle;
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 55, KAI_SPEECH_EPISODE_GENERAL, "Good day, homin.", 0, cfg),
		KAI_SPEECH_ALLOW);
	// Ambient chatter with the same wording is a repeat inside the window.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 55, KAI_SPEECH_EPISODE_GENERAL, "Good day, homin.", 10 * SEC, cfg),
		KAI_SPEECH_SUPPRESS_DUPLICATE);
	// Another ambient line is spaced by the shared follow-up gap.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 55, KAI_SPEECH_EPISODE_GENERAL, "The market is busy.", 15 * SEC, cfg),
		KAI_SPEECH_SUPPRESS_INTERVAL);
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 55, KAI_SPEECH_EPISODE_GENERAL, "The market is busy.", 30 * SEC, cfg),
		KAI_SPEECH_ALLOW);
}

TEST(KaiSpeechThrottle, AlternatingRepeatsAreCaught)
{
	const SThrottleConfig cfg = config(90, 20, 3, 120);
	CKaiSpeechThrottle throttle;
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 14, KAI_SPEECH_EPISODE_FIGHT, "Help!", 0, cfg), KAI_SPEECH_ALLOW);
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 14, KAI_SPEECH_EPISODE_FIGHT, "Guards!", 30 * SEC, cfg),
		KAI_SPEECH_ALLOW);
	// Neither line may come back inside the repeat window, even when the
	// handler alternates between them.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 14, KAI_SPEECH_EPISODE_FIGHT, "Help!", 50 * SEC, cfg),
		KAI_SPEECH_SUPPRESS_DUPLICATE);
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 14, KAI_SPEECH_EPISODE_FIGHT, "Guards!", 55 * SEC, cfg),
		KAI_SPEECH_SUPPRESS_DUPLICATE);
}

TEST(KaiSpeechThrottle, SceneLinesKeepTheirOrder)
{
	const SThrottleConfig cfg = config(90, 20, 2, 120);
	CKaiSpeechThrottle throttle;
	// A scripted scene beat chain is spoken beat by beat: no interval, no budget.
	const char *beats[] = { "beat one", "beat two", "beat three", "beat four" };
	for (uint32 i = 0; i < 4; ++i)
	{
		ASSERT_EQ(throttle.allowUtterance(INSTANCE, 15, KAI_SPEECH_EPISODE_SCENE, beats[i], i * SEC, cfg, false),
			KAI_SPEECH_ALLOW);
	}
	// A repeated beat line inside the repeat window is still a repeat.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 15, KAI_SPEECH_EPISODE_SCENE, "beat one", 5 * SEC, cfg, false),
		KAI_SPEECH_SUPPRESS_DUPLICATE);
}

TEST(KaiSpeechThrottle, SwitchesOffSpeakEveryLine)
{
	// Follow-up gap and budget off, repeat window off: the behavior before the
	// gate, reachable through the CVars.
	const SThrottleConfig cfg = config(90, 0, 0, 0);
	CKaiSpeechThrottle throttle;
	for (uint32 i = 0; i < 8; ++i)
	{
		ASSERT_EQ(throttle.allowUtterance(INSTANCE, 16, KAI_SPEECH_EPISODE_FIGHT_START, "To arms!", i * SEC, cfg),
			KAI_SPEECH_ALLOW);
	}
	ASSERT_EQ(throttle.suppressedCount(), 0u);
}

TEST(KaiSpeechThrottle, GroupsDoNotShareTheirSpeechMemory)
{
	const SThrottleConfig cfg = fightConfig();
	CKaiSpeechThrottle throttle;
	ASSERT_EQ(throttle.allowUtterance(1, 20, KAI_SPEECH_EPISODE_FIGHT_START, "To arms!", 0, cfg), KAI_SPEECH_ALLOW);
	// Same alias in another instance, and another alias in the same instance,
	// both speak their own call.
	ASSERT_EQ(throttle.allowUtterance(2, 20, KAI_SPEECH_EPISODE_FIGHT_START, "To arms!", SEC, cfg), KAI_SPEECH_ALLOW);
	ASSERT_EQ(throttle.allowUtterance(1, 21, KAI_SPEECH_EPISODE_FIGHT_START, "To arms!", SEC, cfg), KAI_SPEECH_ALLOW);
	// Only the first group already spoke it.
	ASSERT_EQ(throttle.allowUtterance(1, 20, KAI_SPEECH_EPISODE_FIGHT_START, "To arms!", 2 * SEC, cfg),
		KAI_SPEECH_SUPPRESS_DUPLICATE);
}

TEST(KaiSpeechThrottle, ForgetDropsTheMemoryOfAGroup)
{
	const SThrottleConfig cfg = fightConfig();
	CKaiSpeechThrottle throttle;
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 30, KAI_SPEECH_EPISODE_FIGHT_START, "To arms!", 0, cfg),
		KAI_SPEECH_ALLOW);
	throttle.forget(INSTANCE, 30);
	ASSERT_EQ(throttle.entryCount(), 0u);
	// A rebound alias starts clean: the call is spoken again.
	ASSERT_EQ(throttle.allowUtterance(INSTANCE, 30, KAI_SPEECH_EPISODE_FIGHT_START, "To arms!", SEC, cfg),
		KAI_SPEECH_ALLOW);
}

TEST(KaiSpeechThrottle, SpeakerRotationStaysInsideTheLivingBots)
{
	CKaiSpeechThrottle throttle;
	// One line per utterance, rotating over the bots of the group.
	ASSERT_EQ(throttle.speakerBotIndex(INSTANCE, 40, 3), 0u);
	ASSERT_EQ(throttle.speakerBotIndex(INSTANCE, 40, 3), 1u);
	ASSERT_EQ(throttle.speakerBotIndex(INSTANCE, 40, 3), 2u);
	ASSERT_EQ(throttle.speakerBotIndex(INSTANCE, 40, 3), 0u);
	// A group that lost bots shrinks the rotation without an out-of-range index.
	ASSERT_EQ(throttle.speakerBotIndex(INSTANCE, 40, 1), 0u);
	ASSERT_EQ(throttle.speakerBotIndex(INSTANCE, 40, 0), 0u);
	// Another group starts its own rotation.
	ASSERT_EQ(throttle.speakerBotIndex(INSTANCE, 41, 2), 0u);
	ASSERT_EQ(throttle.speakerBotIndex(INSTANCE, 41, 2), 1u);
}

TEST(KaiSpeechThrottle, MemoryStaysBoundedAcrossAliasChurn)
{
	const SThrottleConfig cfg = config(90, 20, 3, 120);
	CKaiSpeechThrottle throttle;
	// A long alias churn (respawns, leveldesign reloads) at one tick.
	for (uint32 alias = 100; alias < 100 + KAI_SPEECH_ENTRY_MAX + 900; ++alias)
	{
		ASSERT_EQ(throttle.allowUtterance(INSTANCE, alias, KAI_SPEECH_EPISODE_GENERAL, "Hello, citizen.", 0, cfg),
			KAI_SPEECH_ALLOW);
	}
	const size_t churned = throttle.entryCount();
	// Later: every episode and repeat window of the churn is over, the sweep
	// drops the entries instead of keeping them for the life of the service.
	throttle.allowUtterance(INSTANCE, 99999, KAI_SPEECH_EPISODE_GENERAL, "Hello, citizen.", 10000 * SEC, cfg);
	ASSERT_LE(throttle.entryCount(), 2u);
	ASSERT_GT(churned, 0u);
}

TEST(KaiSpeechThrottle, NamesDescribeTheDecisions)
{
	ASSERT_STREQ(episodeKindName(KAI_SPEECH_EPISODE_FIGHT_START), "fight_start");
	ASSERT_STREQ(episodeKindName(KAI_SPEECH_EPISODE_ALARM), "alarm");
	ASSERT_STREQ(episodeKindName(KAI_SPEECH_EPISODE_COUNT), "unknown");
	ASSERT_STREQ(speechGateName(KAI_SPEECH_ALLOW), "allow");
	ASSERT_STREQ(speechGateName(KAI_SPEECH_SUPPRESS_BUDGET), "budget");
	ASSERT_STREQ(speechGateName(KAI_SPEECH_SUPPRESS_ALARM), "alarm");
	ASSERT_STREQ(speechGateName(KAI_SPEECH_SUPPRESS_FEAR), "fear");
}

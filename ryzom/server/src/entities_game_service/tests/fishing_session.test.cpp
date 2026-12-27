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

// The fishing session state machine (game_share/fishing.h): bite time, strike window and ping slack.

#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
#include <vector>

#include "nel/misc/types_nl.h"
#include "game_share/fishing.h"

using namespace FISHING;
using NLMISC::TGameCycle;

namespace {
SConfig makeConfig(TGameCycle window = 15, TGameCycle slack = 3, TGameCycle maxDuration = 300)
{
	SConfig config;
	config.StrikeWindow = window;
	config.StrikeSlack = slack;
	config.MaxDuration = maxDuration;
	config.BiteMaxTicks = 10; // the fixed bar budget the timing tests use (FI-121)
	return config;
}
}

TEST(FishingSession, BeginsInWaitingAndOpensBiteAtAbsoluteCycle)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 100, 25));
	EXPECT_EQ(PhaseWaiting, session.phase());
	EXPECT_TRUE(session.isActive());

	EXPECT_EQ(EventNone, session.update(124).Type);
	EXPECT_EQ(PhaseWaiting, session.phase());

	const SEvent bite = session.update(125);
	EXPECT_EQ(EventBiteStarted, bite.Type);
	EXPECT_EQ(PhaseBite, session.phase());
	EXPECT_EQ(125u, session.biteCycle());
	EXPECT_EQ(140u, session.windowEndCycle());
}

TEST(FishingSession, WindowEndsAtBitePlusWindowEvenWhenTickIsLate)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10));

	// The server notices the bite two ticks late; the window still ends at 10 + 15.
	const SEvent bite = session.update(12);
	EXPECT_EQ(EventBiteStarted, bite.Type);
	EXPECT_EQ(25u, session.windowEndCycle());
	EXPECT_EQ(EventNone, session.update(28).Type);
	EXPECT_EQ(PhaseBite, session.phase());
}

TEST(FishingSession, StrikeInsideWindowOpensTensionDrill)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	const SEvent result = session.onAction(ActionStrike, 20);
	EXPECT_EQ(EventDrillDartChanged, result.Type);
	EXPECT_EQ(OutcomeNone, result.Outcome);
	EXPECT_EQ(PhaseDrill, session.phase());
	EXPECT_TRUE(session.isActive());
}

TEST(FishingSession, StrikeIsAcceptedAtWindowStartAndEndWithSlack)
{
	{
		CFishingSession session;
		ASSERT_TRUE(session.begin(makeConfig(15, 3), 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		EXPECT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, 10).Type);
	}
	{
		CFishingSession session;
		ASSERT_TRUE(session.begin(makeConfig(15, 3), 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		// Window ends at 25, slack lasts through tick 28 inclusive.
		EXPECT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, 28).Type);
	}
	{
		CFishingSession session;
		ASSERT_TRUE(session.begin(makeConfig(15, 3), 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		EXPECT_EQ(OutcomeSpooked, session.onAction(ActionStrike, 29).Outcome);
	}
}

TEST(FishingSession, StrikeDeadlineIsTheBiteBarEnd)
{
	// FI-113: the phrase ends the bite-phase action bar at strikeDeadlineCycle(), so the bar
	// length the player sees is the window the nominal stanza grade can still strike in.
	{
		CFishingSession session;
		ASSERT_TRUE(session.begin(makeConfig(15, 3), 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		// Window 10..25 plus slack 3: the bar ends on tick 28, inclusive-accepted.
		EXPECT_EQ(28u, session.strikeDeadlineCycle());
		EXPECT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, 28).Type);
	}
	{
		CFishingSession session;
		ASSERT_TRUE(session.begin(makeConfig(15, 3), 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		EXPECT_EQ(OutcomeSpooked, session.onAction(ActionStrike, 29).Outcome);
	}
	{
		// A wider stanza grade (FI_STRIKE_WINDOW x1.5) keeps its extra time silently: the bar is
		// the guaranteed minimum, never a promise of more time than the base grade has.
		SConfig config = makeConfig(15, 3);
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		EXPECT_EQ(28u, session.strikeDeadlineCycle());
		SActionParams easy;
		easy.StrikeWindowFactor = 1.5f;
		EXPECT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, easy, 32).Type);
	}
}

TEST(FishingSession, StrikeBeforeBiteAbortsTheCast)
{
	// FI-113/FI-121: a Strike before the bite ends the cast on the tick it arrives, with the
	// no-XP abort outcome; the fish was never hooked, so it must not spook and not pay XP.
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10));

	const SEvent result = session.onAction(ActionStrike, 9);
	EXPECT_EQ(EventOutcome, result.Type);
	EXPECT_EQ(OutcomeAborted, result.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
	EXPECT_FALSE(session.isActive());

	const SEvent second = session.onAction(ActionStrike, 10);
	EXPECT_EQ(EventNone, second.Type);
	EXPECT_EQ(OutcomeAborted, session.outcome());
}

TEST(FishingSession, StrikeBeforeBiteAbortsTheNoBiteCastToo)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10, false));

	const SEvent result = session.onAction(ActionStrike, 5);
	EXPECT_EQ(EventOutcome, result.Type);
	EXPECT_EQ(OutcomeAborted, result.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());

	// A repeated Strike cannot farm anything: the session is done.
	const SEvent second = session.onAction(ActionStrike, 6);
	EXPECT_EQ(EventNone, second.Type);
	EXPECT_EQ(OutcomeAborted, session.outcome());
}

TEST(FishingSession, MissingTheWindowSpooksTheFish)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(15, 3), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	// The session spooks once even the easy strike grade (x1.5) can no longer strike:
	// window 10..33 plus slack 3 ends at 36, spook at 37.
	EXPECT_EQ(EventNone, session.update(36).Type);
	const SEvent timedOut = session.update(37);
	EXPECT_EQ(EventOutcome, timedOut.Type);
	EXPECT_EQ(OutcomeSpooked, timedOut.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
}

TEST(FishingSession, SecondActionAfterTheEndIsIgnored)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	ASSERT_EQ(OutcomeSpooked, session.onAction(ActionStrike, 29).Outcome);

	const SEvent second = session.onAction(ActionStrike, 30);
	EXPECT_EQ(EventNone, second.Type);
	EXPECT_EQ(OutcomeSpooked, session.outcome());
}

TEST(FishingSession, AbortEndsActiveSessionAndIgnoresIdleOne)
{
	CFishingSession session;
	session.abort();
	EXPECT_EQ(PhaseNone, session.phase());
	EXPECT_EQ(OutcomeNone, session.outcome());

	ASSERT_TRUE(session.begin(makeConfig(), 0, 10));
	session.abort();
	EXPECT_EQ(PhaseDone, session.phase());
	EXPECT_EQ(OutcomeAborted, session.outcome());
	EXPECT_EQ(EventNone, session.update(20).Type);
}

TEST(FishingSession, CannotBeginTwiceAndRejectsNegativeDelay)
{
	CFishingSession session;
	EXPECT_FALSE(session.begin(makeConfig(), 0, -1));

	ASSERT_TRUE(session.begin(makeConfig(), 0, 10));
	EXPECT_FALSE(session.begin(makeConfig(), 0, 10));
}

TEST(FishingSession, MaxDurationExpiresBeforeBiteIfConfiguredSo)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(15, 3, 20), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	// Needed end is max(20, BiteMaxTicks 10 + 15 + 3 + 1) = 29 so the window is not cut short.
	EXPECT_EQ(EventNone, session.update(28).Type);
	EXPECT_EQ(OutcomeExpired, session.update(30).Outcome);
}

TEST(FishingSession, CastWithoutBiteEndsWhenTheCastBarRunsOut)
{
	// FI-121: the client watches the fixed-length cast bar (FI-71), so the no-bite close waits
	// for the bar end (BiteMaxTicks + StrikeWindow + StrikeSlack + 1), not the rolled bite cycle.
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10, false));
	EXPECT_EQ(PhaseWaiting, session.phase());
	EXPECT_TRUE(session.isActive());

	// Past the rolled bite cycle the cast keeps waiting; nothing happens mid-bar.
	EXPECT_EQ(EventNone, session.update(9).Type);
	EXPECT_EQ(EventNone, session.update(10).Type);
	EXPECT_EQ(PhaseWaiting, session.phase());

	// The bar budget ends at 10 + 15 + 3 + 1 = 29; tick 28 is still inside, tick 29 closes.
	const TGameCycle barEnd = waitClosedTicks(makeConfig());
	EXPECT_EQ(29u, barEnd);
	EXPECT_EQ(EventNone, session.update(barEnd - 1).Type);

	const SEvent outcome = session.update(barEnd);
	EXPECT_EQ(EventOutcome, outcome.Type);
	EXPECT_EQ(OutcomeNoBite, outcome.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
	EXPECT_FALSE(session.isActive());
}

TEST(FishingSession, NoBiteCloseIgnoresTheRolledDelay)
{
	// Owner 2026-12-25: the bar froze at 90-95 percent because the close followed the rolled
	// delay. Every no-bite cast closes on the fixed budget (10 + 15 + 3 + 1 = 29 ticks),
	// whatever the roll inside minBite..maxBite was.
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 3, false));
	for (TGameCycle tick = 4; tick < 29; ++tick)
	{
		EXPECT_EQ(EventNone, session.update(tick).Type);
		EXPECT_EQ(PhaseWaiting, session.phase());
	}
	const SEvent outcome = session.update(29);
	EXPECT_EQ(EventOutcome, outcome.Type);
	EXPECT_EQ(OutcomeNoBite, outcome.Outcome);
}

TEST(FishingSession, NoBiteFocusDrainEndIgnoresTheRolledBiteCycle)
{
	// Review finding 2026-12-26: CFishingPhrase::drainCastFocus caps the cast FOCUS drain at
	// biteCycle() only while a bite is coming (biteWillCome()); a no-bite cast drains to
	// waitClosedCycle(), the fixed bar end. Two no-bite casts with the same config must pay the
	// same focus whatever the hidden rolled bite delay was.
	CFishingSession earlyRoll, lateRoll;
	ASSERT_TRUE(earlyRoll.begin(makeConfig(), 0, 2, false));
	ASSERT_TRUE(lateRoll.begin(makeConfig(), 1000, 9, false));

	// The hidden rolled bite ticks differ and neither bite ever opens.
	EXPECT_FALSE(earlyRoll.biteWillCome());
	EXPECT_FALSE(lateRoll.biteWillCome());
	EXPECT_EQ(2u, earlyRoll.biteCycle());
	EXPECT_EQ(1009u, lateRoll.biteCycle());

	// The drain end is the fixed wait close for both casts: same elapsed ticks, same focus cost.
	const TGameCycle barEnd = waitClosedTicks(makeConfig());
	EXPECT_EQ(29u, barEnd);
	EXPECT_EQ(earlyRoll.startCycle() + barEnd, earlyRoll.waitClosedCycle());
	EXPECT_EQ(lateRoll.startCycle() + barEnd, lateRoll.waitClosedCycle());
	const sint32 earlyDrain = focusDrainForTicks(40, 1.5f, 8.0f, earlyRoll.waitClosedCycle() - earlyRoll.startCycle());
	const sint32 lateDrain = focusDrainForTicks(40, 1.5f, 8.0f, lateRoll.waitClosedCycle() - lateRoll.startCycle());
	EXPECT_EQ(earlyDrain, lateDrain);
	// Regression guard: the old bite-cycle cap made the late-roll cast drain far less focus.
	EXPECT_GT(lateDrain, focusDrainForTicks(40, 1.5f, 8.0f, lateRoll.biteCycle() - lateRoll.startCycle()));

	// A bite cast keeps the bite-tick cap: biteWillCome() is true while it counts toward a bite.
	CFishingSession biteCast;
	ASSERT_TRUE(biteCast.begin(makeConfig(), 0, 10));
	EXPECT_TRUE(biteCast.biteWillCome());
	EXPECT_EQ(10u, biteCast.biteCycle());
}

TEST(FishingSession, StrikeWhileWaitingAbortsBeforeTheBarEnd)
{
	// FI-121: an early Strike closes the waiting phase on its own tick, without waiting for the
	// bar to run out (FI-113: no spam, no XP).
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10, false));

	const SEvent strike = session.onAction(ActionStrike, 5);
	EXPECT_EQ(EventOutcome, strike.Type);
	EXPECT_EQ(OutcomeAborted, strike.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
}

TEST(FishingSession, ActionsAfterANoBiteCastAreIgnored)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10, false));
	ASSERT_EQ(OutcomeNoBite, session.update(waitClosedTicks(makeConfig())).Outcome);

	const SEvent late = session.onAction(ActionStrike, 11);
	EXPECT_EQ(EventNone, late.Type);
	EXPECT_EQ(OutcomeNoBite, session.outcome());
}

TEST(FishingSession, WrongActionInBiteWindowSpooks)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	const SEvent wrong = session.onAction(ActionHold, 12);
	EXPECT_EQ(EventStrikeResult, wrong.Type);
	EXPECT_EQ(OutcomeSpooked, wrong.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
}

TEST(FishingSession, LandedStrikeStartsTheTensionDrill)
{
	SConfig config = makeConfig();
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	const SEvent start = session.onAction(ActionStrike, 20);
	EXPECT_EQ(EventDrillDartChanged, start.Type);
	EXPECT_EQ(OutcomeNone, start.Outcome);
	EXPECT_EQ(PhaseDrill, session.phase());
	EXPECT_TRUE(session.isActive());
	EXPECT_FLOAT_EQ(config.DrillTensionStart, session.tension());
	EXPECT_FLOAT_EQ(0.0f, session.tiredness());
	// The session must outlive the tension drill worst case (budget + 1 from the strike).
	EXPECT_EQ(20u + fightBudgetTicks(config) + 1u, session.endCycle());
}

TEST(FishingSession, DefaultConfigKeepsTheTensionDrillForProfilelessFish)
{
	SConfig config = makeConfig();
	EXPECT_EQ(2, config.FightPulls);

	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	EXPECT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, 20).Type);
	EXPECT_EQ(PhaseDrill, session.phase());
}

TEST(FishingSession, ZeroPullStrikeLandsDirectlyWithoutDrill)
{
	SConfig config = makeConfig();
	config.FightPulls = 0;
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	SActionParams params;
	params.StrikeQuality = 12;
	const SEvent landed = session.onAction(ActionStrike, params, 20);
	EXPECT_EQ(EventStrikeResult, landed.Type);
	EXPECT_EQ(OutcomeLanded, landed.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
	EXPECT_FALSE(session.isActive());
	EXPECT_EQ(12, session.strikeQualityBonus());
	// A direct landing never opens the drill: neutral drill values stay untouched.
	EXPECT_EQ(0.0f, session.tiredness());
}

TEST(FishingSession, ZeroPullKeepsSpookAndStaminaRules)
{
	SConfig config = makeConfig();
	config.FightPulls = 0;
	{
		// Early strike before the bite aborts the cast without spooking it (FI-113/FI-121).
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		const SEvent early = session.onAction(ActionStrike, 5);
		EXPECT_EQ(EventOutcome, early.Type);
		EXPECT_EQ(OutcomeAborted, early.Outcome);
		EXPECT_EQ(PhaseDone, session.phase());
	}
	{
		// Late strike after window plus slack still spooks.
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		const SEvent late = session.onAction(ActionStrike, 29);
		EXPECT_EQ(EventStrikeResult, late.Type);
		EXPECT_EQ(OutcomeSpooked, late.Outcome);
	}
	{
		// No stamina keeps the bite window open; the next paid strike lands directly.
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		SActionParams noStamina;
		noStamina.StaminaAvailable = false;
		EXPECT_EQ(EventNone, session.onAction(ActionStrike, noStamina, 12).Type);
		EXPECT_EQ(PhaseBite, session.phase());
		const SEvent landed = session.onAction(ActionStrike, 13);
		EXPECT_EQ(EventStrikeResult, landed.Type);
		EXPECT_EQ(OutcomeLanded, landed.Outcome);
	}
}

TEST(FishingSession, DrillFightWearDefaultsToZeroAndIsCarriedByConfig)
{
	// Default config and a drill config without wear both keep the rod untouched.
	SConfig plain;
	EXPECT_EQ(0.0f, plain.FightWear);

	SConfig config = makeConfig();
	CFishingSession noWear;
	ASSERT_TRUE(noWear.begin(config, 0, 10));
	EXPECT_EQ(0.0f, noWear.fightWear());

	config.FightWear = 0.25f;
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	EXPECT_EQ(0.25f, session.fightWear());
}

TEST(FishingQuality, CapCatchQualityLimitsToRodQuality)
{
	// A rod caps the computed catch quality, like a forage tool caps the harvested material.
	EXPECT_EQ((uint16)100, capCatchQuality(200, 100));
	EXPECT_EQ((uint16)50, capCatchQuality(50, 100));

	// The computed value and the rod cap both stay inside the 1..250 quality range.
	EXPECT_EQ((uint16)1, capCatchQuality(0, 100));
	EXPECT_EQ((uint16)250, capCatchQuality(300, 250));
	EXPECT_EQ((uint16)250, capCatchQuality(300, 400));

	// A rod without a quality value (0) does not cap the computed quality.
	EXPECT_EQ((uint16)100, capCatchQuality(100, 0));
	EXPECT_EQ((uint16)250, capCatchQuality(400, 0));
}

TEST(FishingItemTags, BaitAndChumTagsAreDistinctAndFailClosed)
{
	// A tagged raw material matches its own tag, including when it carries both tags.
	EXPECT_TRUE(hasItemTag(ItemTagBait, ItemTagBait));
	EXPECT_TRUE(hasItemTag(ItemTagChum, ItemTagChum));
	EXPECT_TRUE(hasItemTag(ItemTagBait | ItemTagChum, ItemTagBait));
	EXPECT_TRUE(hasItemTag(ItemTagBait | ItemTagChum, ItemTagChum));
	// A bait-only item is not chum, and untagged raw material is neither bait nor chum.
	EXPECT_FALSE(hasItemTag(ItemTagBait, ItemTagChum));
	EXPECT_FALSE(hasItemTag(ItemTagChum, ItemTagBait));
	EXPECT_FALSE(hasItemTag(0, ItemTagBait));
	EXPECT_FALSE(hasItemTag(0, ItemTagChum));
}

// FI-73: tension drill config with a fixed dart seed. The dart roller is deterministic per seed
// and never lets the fish pull the same direction more than MaxDartRunLength darts in a row.
static SConfig makeTensionDrillConfig(uint32 seed = 0u)
{
	SConfig config = makeConfig();
	config.FightDartSeed = seed;
	return config;
}

TEST(FishingActionStanzas, DartRollNeverStreaksAndKeepsTheSplit)
{
	// FI-73: the dart roll uses a well-mixed roller and the fish never pulls the same direction
	// more than MaxDartRunLength darts in a row. Neutral holds keep the run count, so a hold
	// cannot reset a shore or sea run either.
	uint32 shore = 0, neutral = 0, sea = 0, total = 0;
	for (uint32 seed = 0; seed < 64; ++seed)
	{
		SConfig config = makeTensionDrillConfig(seed);
		config.DrillRunRate = 0.0f;
		config.DrillSulkRate = 0.0f;
		config.DrillTiredRate = 0.0f; // the fish never tires: only the darts roll
		config.DrillDartTicks = 5;
		config.DrillTimeLimitTicks = 200000;

		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		SActionParams params;
		ASSERT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, params, 20).Type);

		EDartDirection lastDirection = DartNeutral;
		uint32 runLength = 0;
		TGameCycle now = 20;
		for (uint32 roll = 0; roll < 200; ++roll)
		{
			const EDartDirection dart = session.dart();
			if (dart != DartNeutral)
			{
				if (dart == lastDirection)
					++runLength;
				else
				{
					lastDirection = dart;
					runLength = 1;
				}
				EXPECT_LE(runLength, (uint32)MaxDartRunLength);
			}
			if (dart == DartShore)
				++shore;
			else if (dart == DartSea)
				++sea;
			else
				++neutral;
			++total;

			if (roll + 1 < 200)
			{
				now += config.DrillDartTicks;
				ASSERT_EQ(EventDrillDartChanged, session.update(now).Type);
			}
		}
	}

	// 64 seeds x 200 darts = 12800 rolls: fair tolerances around the 40/20/40 split.
	EXPECT_GT(shore, total * 35 / 100);
	EXPECT_LT(shore, total * 45 / 100);
	EXPECT_GT(neutral, total * 15 / 100);
	EXPECT_LT(neutral, total * 25 / 100);
	EXPECT_GT(sea, total * 35 / 100);
	EXPECT_LT(sea, total * 45 / 100);
}

TEST(FishingActionStanzas, DartRollIsDeterministicPerSeed)
{
	auto firstDarts = [](uint32 seed) {
		SConfig config = makeTensionDrillConfig(seed);
		config.DrillRunRate = 0.0f;
		config.DrillSulkRate = 0.0f;
		config.DrillTiredRate = 0.0f;
		config.DrillDartTicks = 5;
		config.DrillTimeLimitTicks = 200000;
		CFishingSession session;
		session.begin(config, 0, 10);
		session.update(10);
		SActionParams params;
		session.onAction(ActionStrike, params, 20);
		std::vector<EDartDirection> darts;
		darts.push_back(session.dart());
		TGameCycle now = 20;
		for (int roll = 0; roll < 63; ++roll)
		{
			now += config.DrillDartTicks;
			session.update(now);
			darts.push_back(session.dart());
		}
		return darts;
	};

	const std::vector<EDartDirection> zeroA = firstDarts(0);
	const std::vector<EDartDirection> zeroB = firstDarts(0);
	const std::vector<EDartDirection> other = firstDarts(1664525u);
	EXPECT_TRUE(zeroA == zeroB);
	EXPECT_TRUE(zeroA != other);
	// Seed 0 uses the full roller: all three dart kinds appear within the first 64 darts instead
	// of the roller sticking on a zero state.
	EXPECT_GT(std::count(zeroA.begin(), zeroA.end(), DartShore), 0);
	EXPECT_GT(std::count(zeroA.begin(), zeroA.end(), DartNeutral), 0);
	EXPECT_GT(std::count(zeroA.begin(), zeroA.end(), DartSea), 0);
}

TEST(FishingActionStanzas, StrikeGradeScalesWindowAndAddsQuality)
{
	{
		// Hard strike: window x0.65 of 15 ticks = 10 ticks; bite at 10 -> accepted through 23.
		SConfig config = makeConfig();
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		SActionParams hard;
		hard.StrikeWindowFactor = 0.65f;
		hard.StrikeQuality = 30;
		EXPECT_EQ(OutcomeSpooked, session.onAction(ActionStrike, hard, 24).Outcome);
	}
	{
		SConfig config = makeConfig();
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		SActionParams hard;
		hard.StrikeWindowFactor = 0.65f;
		hard.StrikeQuality = 30;
		// FI-73: an accepted strike opens the tension drill, it does not land at once.
		EXPECT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, hard, 23).Type);
		EXPECT_EQ(PhaseDrill, session.phase());
		EXPECT_EQ(30, session.strikeQualityBonus());
	}
	{
		// Easy strike: window x1.5 of 15 = 23 ticks; the update timeout waits for it.
		SConfig config = makeConfig();
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		EXPECT_EQ(EventNone, session.update(28).Type); // past base 15+slack, inside easy window
		EXPECT_EQ(PhaseBite, session.phase());
		SActionParams easy;
		easy.StrikeWindowFactor = 1.5f;
		EXPECT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, easy, 36).Type);
		EXPECT_EQ(PhaseDrill, session.phase());
	}
	{
		SConfig config = makeConfig();
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		const SEvent spooked = session.update(37);
		EXPECT_EQ(EventOutcome, spooked.Type);
		EXPECT_EQ(OutcomeSpooked, spooked.Outcome);
	}
	{
		// A broken window factor (0, negative, NaN) is read as the Hard grade: the tightest window
		// 15 x 0.65 = 10 ticks, bite at 10 -> accepted through 23, spooked at 24.
		SConfig config = makeConfig();
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		SActionParams broken;
		broken.StrikeWindowFactor = 0.0f;
		EXPECT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, broken, 23).Type);
		// The window is not widened into the slack: 24 is already outside it.
		CFishingSession missed;
		ASSERT_TRUE(missed.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, missed.update(10).Type);
		broken.StrikeWindowFactor = std::numeric_limits<float>::quiet_NaN();
		EXPECT_EQ(OutcomeSpooked, missed.onAction(ActionStrike, broken, 24).Outcome);
	}
}

// FI-73 / FI-90 tension drill: Reel and Give start a short stroke bar whose tension step applies
// at the bar end; drift is switched off in these tests so only the strokes move the bar.

TEST(FishingActionStanzas, TensionDrillStrokeLockAppliesStepAtBarEnd)
{
	SConfig config = makeTensionDrillConfig();
	config.DrillRunRate = 0.0f;
	config.DrillSulkRate = 0.0f;
	config.DrillDartTicks = 1000;
	config.DrillTiredRate = 0.0f; // the fish never tires in this test
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	SActionParams params;
	const SEvent start = session.onAction(ActionStrike, params, 20);
	EXPECT_EQ(EventDrillDartChanged, start.Type);
	EXPECT_EQ(PhaseDrill, session.phase());
	EXPECT_FLOAT_EQ(50.0f, session.tension());
	EXPECT_FLOAT_EQ(0.0f, session.tiredness());

	// Strike is not a drill stanza anymore: refused, nothing moves.
	EXPECT_EQ(EventNone, session.onAction(ActionStrike, params, 21).Type);
	EXPECT_FLOAT_EQ(50.0f, session.tension());

	// FI-90: a Reel click starts the bar (tension stays) and locks further drill clicks until
	// the bar ends; the step applies at the bar end, reported by EventDrillStrokeCompleted.
	SActionParams reel;
	reel.ReelProgress = 10;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, reel, 21).Type);
	EXPECT_TRUE(session.drillStrokeRunning(22));
	EXPECT_FLOAT_EQ(50.0f, session.tension());
	EXPECT_EQ(EventNone, session.onAction(ActionGive, params, 22).Type); // locked: no state change
	EXPECT_FLOAT_EQ(50.0f, session.tension());
	const SEvent done = session.update(36); // bar 21..36 (DrillActionTicks 15)
	EXPECT_EQ(EventDrillStrokeCompleted, done.Type);
	EXPECT_FALSE(session.drillStrokeRunning(36));
	EXPECT_FLOAT_EQ(60.0f, session.tension());

	// Give lowers only at its own bar end.
	SActionParams give;
	give.GiveProgress = 25;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionGive, give, 37).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(52).Type);
	EXPECT_FLOAT_EQ(35.0f, session.tension());

	// FI-90: progress outside 1..25 is refused before it can move the line (untrusted impulse
	// values): there is no silent clamp into the valid range anymore.
	reel.ReelProgress = 0;
	EXPECT_EQ(EventNone, session.onAction(ActionReel, reel, 53).Type);
	reel.ReelProgress = 100;
	EXPECT_EQ(EventNone, session.onAction(ActionReel, reel, 54).Type);
	give.GiveProgress = -5;
	EXPECT_EQ(EventNone, session.onAction(ActionGive, give, 55).Type);
	EXPECT_FLOAT_EQ(35.0f, session.tension()); // the refused clicks never touched the bar

	// The edges of the accepted range still start a stroke: 1 and 25.
	reel.ReelProgress = 25;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, reel, 56).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(71).Type);
	EXPECT_FLOAT_EQ(60.0f, session.tension()); // 35 + 25
	give.GiveProgress = 1;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionGive, give, 72).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(87).Type);
	EXPECT_FLOAT_EQ(59.0f, session.tension()); // 60 - 1

	// FI-140 green band at fight start (tiredness 0): 28..72; tension near 90 warns about the snap.
	float lo = 0.0f;
	float hi = 0.0f;
	session.greenBand(lo, hi);
	EXPECT_FLOAT_EQ(28.0f, lo);
	EXPECT_FLOAT_EQ(72.0f, hi);
	EXPECT_FALSE(session.snapWarning());
	reel.ReelProgress = 25;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, reel, 88).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(103).Type); // 59 -> 84
	reel.ReelProgress = 6;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, reel, 104).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(119).Type); // 84 -> 90
	EXPECT_TRUE(session.snapWarning());
	EXPECT_EQ(PhaseDrill, session.phase()); // the snap only fires at the snap tension itself
}

// FI-122: a drill click at exactly the bar-end tick, before update() has run, resolves the due
// stroke first (its step, autocatch or loss applies); the click itself starts nothing and the
// pending stroke is never overwritten.
TEST(FishingActionStanzas, StrokeClickAtExactBarEndResolvesPendingStrokeFirst)
{
	SConfig config = makeTensionDrillConfig();
	config.DrillRunRate = 0.0f;
	config.DrillSulkRate = 0.0f;
	config.DrillDartTicks = 1000;
	config.DrillTiredRate = 0.0f; // the fish never tires in this test
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	SActionParams params;
	ASSERT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, params, 20).Type);

	SActionParams reel;
	reel.ReelProgress = 10;
	SActionParams give;
	give.GiveProgress = 25;

	// Reel bar 71..86; Give clicked at exactly 86, before update(86): the Reel step applies, the
	// Give is refused with no bar and no state change.
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, reel, 71).Type);
	const SEvent boundary = session.onAction(ActionGive, give, 86);
	EXPECT_EQ(EventDrillStrokeCompleted, boundary.Type);
	EXPECT_FLOAT_EQ(60.0f, session.tension()); // 50 + 10, the Give step never applied
	EXPECT_FALSE(session.drillStrokeRunning(86)); // resolved: nothing pending, no new stroke
	EXPECT_EQ(PhaseDrill, session.phase());
	EXPECT_EQ(EventNone, session.update(86).Type); // no second resolution on the same tick
	// The next tick accepts a new stroke as usual.
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionGive, give, 87).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(102).Type);
	EXPECT_FLOAT_EQ(35.0f, session.tension());

	// A tired Reel resolves its autocatch on the boundary click: the fish lands, nothing is lost.
	SConfig tiredCfg = makeTensionDrillConfig();
	tiredCfg.DrillRunRate = 0.0f;
	tiredCfg.DrillSulkRate = 0.0f;
	tiredCfg.DrillDartTicks = 1000;
	tiredCfg.DrillTiredRate = 100.0f; // tired after ten ticks inside the band
	CFishingSession tired;
	ASSERT_TRUE(tired.begin(tiredCfg, 0, 10));
	ASSERT_EQ(EventBiteStarted, tired.update(10).Type);
	ASSERT_EQ(EventDrillDartChanged, tired.onAction(ActionStrike, params, 20).Type);
	ASSERT_EQ(EventDrillTiredReached, tired.update(30).Type);
	EXPECT_TRUE(tired.tiredEnough());
	EXPECT_EQ(EventDrillStrokeStarted, tired.onAction(ActionReel, reel, 31).Type); // bar 31..46
	const SEvent landed = tired.onAction(ActionGive, give, 46);
	EXPECT_EQ(EventStrikeResult, landed.Type);
	EXPECT_EQ(OutcomeLanded, landed.Outcome);
	EXPECT_EQ(PhaseDone, tired.phase());
	EXPECT_FALSE(tired.isActive());
}

TEST(FishingActionStanzas, TensionDrillSnapsWhileNotTiredAndEscapesWhenSlack)
{
	SConfig config = makeTensionDrillConfig();
	config.DrillRunRate = 0.0f;
	config.DrillSulkRate = 0.0f;
	config.DrillDartTicks = 1000;
	config.DrillTiredRate = 0.0f; // the fish never tires in this test
	SActionParams params;

	// FI-90: reeling a fish that is not tired yet to the snap tension loses the line at the
	// stroke's bar end, not at the click.
	CFishingSession snapped;
	ASSERT_TRUE(snapped.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, snapped.update(10).Type);
	ASSERT_EQ(EventDrillDartChanged, snapped.onAction(ActionStrike, params, 20).Type);
	SActionParams reel;
	reel.ReelProgress = 25;
	EXPECT_EQ(EventDrillStrokeStarted, snapped.onAction(ActionReel, reel, 21).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, snapped.update(36).Type); // 50 -> 75
	EXPECT_EQ(PhaseDrill, snapped.phase());
	EXPECT_EQ(EventDrillStrokeStarted, snapped.onAction(ActionReel, reel, 37).Type);
	const SEvent snapEvent = snapped.update(52); // 75 -> 100 at the bar end
	EXPECT_EQ(EventOutcome, snapEvent.Type);
	EXPECT_EQ(OutcomeLost, snapEvent.Outcome);
	EXPECT_EQ(PhaseDone, snapped.phase());

	// Slack: the fish escapes only after the line stays at or below the limit for the grace
	// ticks; the grace opens when the stroke's step lands. Start low: a clamped 25 step from
	// tension 50 cannot reach the slack limit.
	config.DrillTensionStart = 25.0f;
	CFishingSession escaper;
	ASSERT_TRUE(escaper.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, escaper.update(10).Type);
	ASSERT_EQ(EventDrillDartChanged, escaper.onAction(ActionStrike, params, 20).Type);
	SActionParams give;
	give.GiveProgress = 25;
	EXPECT_EQ(EventDrillStrokeStarted, escaper.onAction(ActionGive, give, 21).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, escaper.update(36).Type); // 25 -> 0, below the slack limit
	EXPECT_EQ(PhaseDrill, escaper.phase());
	EXPECT_EQ(EventNone, escaper.update(37).Type); // grace opened at 36, ends at 41
	EXPECT_EQ(EventNone, escaper.update(40).Type);
	const SEvent escaped = escaper.update(41);
	EXPECT_EQ(EventOutcome, escaped.Type);
	EXPECT_EQ(OutcomeLost, escaped.Outcome);

	// A stroke back above the slack resets the grace timer. FI-121: the Give step applies at its
	// bar end even when the next click arrives at exactly that tick (it resolves the stroke
	// first), and the saving stroke must resolve inside the grace window, so a short bar here.
	config.DrillActionTicks = 3;
	CFishingSession saver;
	ASSERT_TRUE(saver.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, saver.update(10).Type);
	ASSERT_EQ(EventDrillDartChanged, saver.onAction(ActionStrike, params, 20).Type);
	EXPECT_EQ(EventDrillStrokeStarted, saver.onAction(ActionGive, give, 21).Type); // bar 21..24
	const SEvent slackened = saver.onAction(ActionReel, reel, 24); // click at the bar end: resolves first
	EXPECT_EQ(EventDrillStrokeCompleted, slackened.Type); // 25 -> 0, grace opens at 24
	EXPECT_FLOAT_EQ(0.0f, saver.tension());
	EXPECT_EQ(EventDrillStrokeStarted, saver.onAction(ActionReel, reel, 25).Type); // bar 25..28
	const SEvent saved = saver.update(28); // stroke ends before the grace deadline (24 + 5)
	EXPECT_EQ(EventDrillStrokeCompleted, saved.Type); // tension 25, grace reset
	EXPECT_FLOAT_EQ(25.0f, saver.tension());
	EXPECT_EQ(EventNone, saver.update(29).Type); // grace reset: the deadline tick stays quiet
	EXPECT_EQ(PhaseDrill, saver.phase());
}

TEST(FishingActionStanzas, TensionDrillTiresInsideTheBandAndLandsOnOneReel)
{
	SConfig config = makeTensionDrillConfig();
	config.DrillRunRate = 0.0f;
	config.DrillSulkRate = 0.0f;
	config.DrillDartTicks = 1000;
	config.DrillTiredRate = 10.0f; // 1 tiredness per tick
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	SActionParams params;
	ASSERT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, params, 20).Type);

	// Inside the band the fish tires; at tiredness 50 the FI-140 band has grown to 22 +
	// 0.5 * 78 = 61 half-width, i.e. the whole bar, so even tension 75 keeps tiring.
	EXPECT_EQ(EventNone, session.update(70).Type); // 50 ticks: tiredness 50
	EXPECT_FLOAT_EQ(50.0f, session.tiredness());
	SActionParams reel;
	reel.ReelProgress = 25;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, reel, 71).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(86).Type); // tension 75
	EXPECT_EQ(EventNone, session.update(91).Type);
	// The completion update resolves the stroke and returns before the drill tick, so the 21
	// ticks 71..91 advance in one lump at 91: 50 + 2.1 * 10 = 71 (was frozen outside the old
	// static 35..65 band).
	EXPECT_FLOAT_EQ(71.0f, session.tiredness());

	// Back inside the band the fish tires to the threshold and reports it once; at this
	// tiredness the FI-140 band already covers the whole bar.
	SActionParams give;
	give.GiveProgress = 25;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionGive, give, 92).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(107).Type); // tension 50
	const SEvent tired = session.update(157); // 66 more ticks inside the band: tiredness 100
	EXPECT_EQ(EventDrillTiredReached, tired.Type);
	EXPECT_TRUE(session.tiredEnough());
	float lo = 0.0f;
	float hi = 0.0f;
	session.greenBand(lo, hi);
	EXPECT_FLOAT_EQ(0.0f, lo);
	EXPECT_FLOAT_EQ(100.0f, hi);

	// FI-90 autocatch: one tired Reel lands at its bar end, no land tension needed.
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, reel, 158).Type);
	const SEvent landed = session.update(173);
	EXPECT_EQ(EventStrikeResult, landed.Type);
	EXPECT_EQ(OutcomeLanded, landed.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
}

// FI-90: once the fish is tired enough the snap and slack checks stop; Give cannot lose it.
TEST(FishingActionStanzas, TensionDrillTiredFishCannotSnapOrEscape)
{
	SConfig config = makeTensionDrillConfig();
	config.DrillRunRate = 0.0f;
	config.DrillSulkRate = 0.0f;
	config.DrillDartTicks = 1000;
	config.DrillTiredRate = 100.0f; // tired after ten ticks inside the band (10 per tick)
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	SActionParams params;
	ASSERT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, params, 20).Type);
	EXPECT_EQ(EventDrillTiredReached, session.update(30).Type);
	EXPECT_TRUE(session.tiredEnough());

	SActionParams give;
	give.GiveProgress = 25;
	// Two Give strokes bring the line to tension 0, under the slack limit; a tired fish
	// escapes neither there nor at the snap edge.
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionGive, give, 31).Type); // 50 -> 25 at bar end
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(46).Type);
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionGive, give, 47).Type); // 25 -> 0 at bar end
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(62).Type);
	EXPECT_FLOAT_EQ(0.0f, session.tension());
	EXPECT_EQ(EventNone, session.update(63).Type); // slack grace does not apply while tired
	EXPECT_EQ(EventNone, session.update(69).Type);
	EXPECT_EQ(PhaseDrill, session.phase());
}

// FI-90: the hard drill deadline ends a tired fight with the distinct timeout outcome; the
// timeLeftDs of the snapshot counts down from the limit and a stroke ending on the deadline
// tick resolves before the timeout.
TEST(FishingActionStanzas, DrillTimeLimitEndsTiredFightWithTimeoutOutcome)
{
	SConfig config = makeTensionDrillConfig();
	config.DrillRunRate = 0.0f;
	config.DrillSulkRate = 0.0f;
	config.DrillDartTicks = 1000;
	config.DrillTiredRate = 0.0f; // the fish never tires in this test
	config.DrillTimeLimitTicks = 30;
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	SActionParams params;
	ASSERT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, params, 20).Type);

	EXPECT_EQ((uint16)30, session.drillTimeLeftDs(20));
	EXPECT_EQ((uint16)10, session.drillTimeLeftDs(40));
	EXPECT_EQ((uint16)1, session.drillTimeLeftDs(49));
	// A stroke that is still running when the deadline hits is cancelled, not resolved.
	SActionParams reel;
	reel.ReelProgress = 10;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, reel, 45).Type); // bar 45..60
	const SEvent timedOut = session.update(50);
	EXPECT_EQ(EventOutcome, timedOut.Type);
	EXPECT_EQ(OutcomeTimeout, timedOut.Outcome); // distinct from OutcomeExpired (idle cast reel-in)
	EXPECT_EQ(PhaseDone, session.phase());
	EXPECT_FALSE(session.drillStrokeRunning(50));
	EXPECT_EQ((uint16)0, session.drillTimeLeftDs(50));

	// FI-90: there is no unlimited-drill sentinel anymore - begin() refuses a config without a
	// positive drill deadline. Outside the drill the snapshot reports 0.
	SConfig noDeadline = config;
	noDeadline.DrillTimeLimitTicks = 0;
	CFishingSession refused;
	EXPECT_FALSE(refused.begin(noDeadline, 0, 10));
	EXPECT_FALSE(refused.isActive());

	// The default config carries the 1200 tick (120 s) deadline; waiting still reports 0.
	const SConfig defaulted = makeTensionDrillConfig();
	CFishingSession idle;
	ASSERT_TRUE(idle.begin(defaulted, 0, 10));
	EXPECT_EQ((uint16)0, idle.drillTimeLeftDs(5)); // waiting: no drill yet
	ASSERT_EQ(EventBiteStarted, idle.update(10).Type);
	ASSERT_EQ(EventDrillDartChanged, idle.onAction(ActionStrike, params, 20).Type);
	EXPECT_EQ((uint16)1200, idle.drillTimeLeftDs(20));

	// A limit longer than the field saturates at 6000 instead of wrapping: the client rejects
	// anything above it.
	SConfig huge = config;
	huge.DrillTimeLimitTicks = 100000;
	CFishingSession longFight;
	ASSERT_TRUE(longFight.begin(huge, 0, 10));
	ASSERT_EQ(EventBiteStarted, longFight.update(10).Type);
	ASSERT_EQ(EventDrillDartChanged, longFight.onAction(ActionStrike, params, 20).Type);
	EXPECT_EQ((uint16)6000, longFight.drillTimeLeftDs(20));

	// A landing stroke that ends exactly on the deadline tick wins over the timeout.
	SConfig tired = config;
	tired.DrillTiredRate = 100.0f; // tired after ten ticks inside the band
	tired.DrillTimeLimitTicks = 15;
	tired.DrillActionTicks = 5;
	CFishingSession lander;
	ASSERT_TRUE(lander.begin(tired, 0, 10));
	ASSERT_EQ(EventBiteStarted, lander.update(10).Type);
	ASSERT_EQ(EventDrillDartChanged, lander.onAction(ActionStrike, params, 20).Type);
	EXPECT_EQ(EventDrillTiredReached, lander.update(30).Type); // deadline at 35, tired at 30
	reel.ReelProgress = 10;
	EXPECT_EQ(EventDrillStrokeStarted, lander.onAction(ActionReel, reel, 30).Type); // bar 30..35
	const SEvent landed = lander.update(35); // stroke resolves before the deadline
	EXPECT_EQ(EventStrikeResult, landed.Type);
	EXPECT_EQ(OutcomeLanded, landed.Outcome);
}

TEST(FishingActionStanzas, StaminaRefusalMovesNoTension)
{
	SConfig config = makeTensionDrillConfig();
	config.DrillRunRate = 0.0f;
	config.DrillSulkRate = 0.0f;
	config.DrillDartTicks = 1000;
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	SActionParams params;
	ASSERT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, params, 20).Type);

	params.StaminaAvailable = false;
	params.ReelProgress = 10;
	params.GiveProgress = 10;
	EXPECT_EQ(EventNone, session.onAction(ActionReel, params, 21).Type);
	EXPECT_EQ(EventNone, session.onAction(ActionGive, params, 22).Type);
	EXPECT_FLOAT_EQ(50.0f, session.tension());
	EXPECT_EQ(PhaseDrill, session.phase());

	// With stamina the same strokes move the tension, at the bar end (FI-90).
	params.StaminaAvailable = true;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, params, 23).Type);
	EXPECT_FLOAT_EQ(50.0f, session.tension());
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(38).Type);
	EXPECT_FLOAT_EQ(60.0f, session.tension());
}

TEST(FishingActionStanzas, ClickedStaminaCostIsChargedExceptWaitingCancel)
{
	// FI-56 / network review: the clicked stanza cost travels in SActionParams and every
	// accepted nominal action pays it; only the Waiting-cancel Reel stays free.
	SActionParams defaults;
	EXPECT_EQ(0, defaults.StaminaCost);

	SActionParams params;
	params.StaminaCost = 15;
	EXPECT_TRUE(isNominalAction(ActionStrike, PhaseBite));
	EXPECT_EQ(15, actionStaminaCost(params, ActionStrike, PhaseBite));
	EXPECT_EQ(15, actionStaminaCost(params, ActionGive, PhaseDrill));
	EXPECT_EQ(15, actionStaminaCost(params, ActionReel, PhaseDrill));
	EXPECT_EQ(0, actionStaminaCost(params, ActionStrike, PhaseDrill));
	EXPECT_EQ(0, actionStaminaCost(params, ActionGive, PhaseBite));

	EXPECT_TRUE(isNominalAction(ActionReel, PhaseWaiting));
	EXPECT_EQ(0, actionStaminaCost(params, ActionReel, PhaseWaiting));

	// A negative cost never turns into stamina gain; the phrase clamps it to 0 in build().
	params.StaminaCost = -5;
	EXPECT_EQ(0, actionStaminaCost(params, ActionStrike, PhaseBite));

	// The running phrase receives the clicked cost through a copy of the action params.
	params.StaminaCost = 30;
	const SActionParams carried = params;
	EXPECT_EQ(30, carried.StaminaCost);
}

TEST(FishingActionStanzas, ReelInWaitingCancelsWithoutProgress)
{
	SConfig config = makeConfig();
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	SActionParams params;
	// Give line while waiting is ignored; reel cancels the cast.
	EXPECT_EQ(EventNone, session.onAction(ActionGive, params, 5).Type);
	EXPECT_EQ(PhaseWaiting, session.phase());
	const SEvent cancel = session.onAction(ActionReel, params, 6);
	EXPECT_EQ(EventOutcome, cancel.Type);
	EXPECT_EQ(OutcomeAborted, cancel.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
}

TEST(FishingActionStanzas, StrikeWithoutStaminaKeepsTheBiteWindowOpen)
{
	SConfig config = makeConfig();
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	SActionParams params;
	params.StaminaAvailable = false;
	params.StrikeQuality = 15;
	EXPECT_EQ(EventNone, session.onAction(ActionStrike, params, 12).Type);
	EXPECT_EQ(PhaseBite, session.phase());
	EXPECT_EQ(0, session.strikeQualityBonus());
	params.StaminaAvailable = true;
	EXPECT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, params, 13).Type);
	EXPECT_EQ(PhaseDrill, session.phase());
	EXPECT_EQ(15, session.strikeQualityBonus());
}

TEST(FishingQualityBand, BandMinFollowsRawMaterialGrades)
{
	EXPECT_EQ((uint16)1, bandMinForQualityMax(50));
	EXPECT_EQ((uint16)51, bandMinForQualityMax(100));
	EXPECT_EQ((uint16)101, bandMinForQualityMax(150));
	EXPECT_EQ((uint16)151, bandMinForQualityMax(200));
	EXPECT_EQ((uint16)201, bandMinForQualityMax(250));
	EXPECT_EQ((uint16)1, bandMinForQualityMax(10)); // clamped to 50
	EXPECT_EQ((uint16)201, bandMinForQualityMax(300)); // clamped to 250
}

TEST(FishingQualityBand, ApplyBandClampsThenCapsAtRodQuality)
{
	EXPECT_EQ((uint16)51, applyBandQuality(10, 0, 51, 100, 0));
	EXPECT_EQ((uint16)100, applyBandQuality(200, 10, 51, 100, 0));
	EXPECT_EQ((uint16)60, applyBandQuality(30, 30, 51, 100, 0));
	EXPECT_EQ((uint16)60, applyBandQuality(30, 30, 51, 100, 80));
	EXPECT_EQ((uint16)80, applyBandQuality(90, 0, 51, 100, 80));
	EXPECT_EQ((uint16)51, applyBandQuality(1, 0, 51, 100, 60));
	// Swapped or out-of-range band bounds are normalised and stay in 1..250.
	EXPECT_EQ((uint16)51, applyBandQuality(0, 0, 100, 51, 0));
	EXPECT_EQ((uint16)250, applyBandQuality(999, 0, 1, 999, 0));
}

TEST(FishingCatchQuality, SharedFormulaAppliesSkillChumStrikeAndBand)
{
	SCatchQualityInputs inputs;
	inputs.SkillValue = 30;
	inputs.SkillQuality = 10;
	inputs.ChumBonus = 5;
	inputs.StrikeBonus = 15;
	inputs.MethodBias = 20;
	inputs.BandMin = 51;
	inputs.BandMax = 100;
	inputs.RodQuality = 0;
	EXPECT_EQ((uint16)80, catchQualityForEntry(inputs, 0)); // entry level 0 uses SkillValue
	EXPECT_EQ((uint16)80, catchQualityForEntry(inputs, 30));
	EXPECT_EQ((uint16)100, catchQualityForEntry(inputs, 80)); // band max clamps 130
	inputs.RodQuality = 80;
	EXPECT_EQ((uint16)80, catchQualityForEntry(inputs, 0)); // rod quality cap
}

// FI-134: fishing success modifier (forage-style timed effect): neutral 0, clamped factor,
// applied to the bite chance, the quality roll and the session windows.
TEST(FishingSuccessModifier, FactorIsNeutralAtZeroAndClamped)
{
	EXPECT_FLOAT_EQ(1.0f, fishingSuccessFactor(0.0f));
	EXPECT_FLOAT_EQ(1.25f, fishingSuccessFactor(25.0f));
	EXPECT_FLOAT_EQ(0.75f, fishingSuccessFactor(-25.0f));
	EXPECT_FLOAT_EQ(4.0f, fishingSuccessFactor(1000.0f));
	EXPECT_FLOAT_EQ(MinFishingSuccessFactor, fishingSuccessFactor(-1000.0f));
	// A broken value never reads as the neutral factor: NaN clamps to the minimum, infinity to
	// the maximum.
	EXPECT_FLOAT_EQ(MinFishingSuccessFactor, fishingSuccessFactor(std::numeric_limits<float>::quiet_NaN()));
	EXPECT_FLOAT_EQ(MaxFishingSuccessFactor, fishingSuccessFactor(std::numeric_limits<float>::infinity()));
	EXPECT_FLOAT_EQ(MinFishingSuccessFactor, fishingSuccessFactor(-std::numeric_limits<float>::infinity()));
}

TEST(FishingSuccessModifier, FactorAppliesToBiteQualityAndWindows)
{
	const float bonus = fishingSuccessFactor(25.0f); // +25 -> 1.25
	EXPECT_FLOAT_EQ(0.5f, successAdjustedBiteChance(0.4f, bonus));
	EXPECT_FLOAT_EQ(1.0f, successAdjustedBiteChance(0.9f, MaxFishingSuccessFactor));
	EXPECT_FLOAT_EQ(0.0f, successAdjustedBiteChance(-1.0f, bonus));
	// A factor that is not a usable multiplier gives no bite chance: there is no neutral fallback.
	EXPECT_FLOAT_EQ(0.0f, successAdjustedBiteChance(0.4f, 0.0f));
	EXPECT_FLOAT_EQ(0.0f, successAdjustedBiteChance(0.4f, -1.0f));
	EXPECT_FLOAT_EQ(0.0f, successAdjustedBiteChance(0.4f, std::numeric_limits<float>::quiet_NaN()));
	EXPECT_FLOAT_EQ(0.0f, successAdjustedBiteChance(std::numeric_limits<float>::quiet_NaN(), bonus));

	SCatchQualityInputs inputs;
	inputs.SkillValue = 40;
	inputs.SkillQuality = 10;
	inputs.BandMin = 1;
	inputs.BandMax = 250;
	inputs.RodQuality = 0;
	EXPECT_EQ((uint16)50, catchQualityForEntry(inputs, 0)); // default SuccessFactor 1.0
	inputs.SuccessFactor = bonus;
	EXPECT_EQ((uint16)63, catchQualityForEntry(inputs, 0)); // 50 * 1.25 = 62.5 rounds to 63
	inputs.SuccessFactor = fishingSuccessFactor(-50.0f); // 0.5
	EXPECT_EQ((uint16)25, catchQualityForEntry(inputs, 0));
	// Expired effect: the character modifier is reset to 0, which must stay neutral.
	inputs.SuccessFactor = fishingSuccessFactor(0.0f);
	EXPECT_EQ((uint16)50, catchQualityForEntry(inputs, 0));

	// Fight/strike windows use the same factor through the shared window scaler.
	EXPECT_EQ((TGameCycle)25, scaleByMethodFactor(20, bonus)); // 20 * 1.25
	EXPECT_EQ((TGameCycle)10, scaleByMethodFactor(20, fishingSuccessFactor(-50.0f)));
}

TEST(FishingFocus, DrainAndRefundMath)
{
	EXPECT_EQ(0, focusDrainForTicks(20, 1.0f, 8.0f, 0));
	EXPECT_EQ(0, focusDrainForTicks(0, 1.0f, 8.0f, 80));
	EXPECT_EQ(0, focusDrainForTicks(20, 0.0f, 8.0f, 80));
	EXPECT_EQ(0, focusDrainForTicks(20, 1.0f, 0.0f, 80));
	EXPECT_EQ(10, focusDrainForTicks(20, 1.0f, 8.0f, 40)); // half of 8 s = 10 focus
	EXPECT_EQ(20, focusDrainForTicks(20, 1.0f, 8.0f, 80));
	EXPECT_EQ(20, focusDrainForTicks(20, 1.5f, 8.0f, 80)); // capped at the budget
	EXPECT_EQ(20, focusDrainForTicks(20, 1.0f, 8.0f, 10000));

	EXPECT_EQ(0, focusRefundAmount(0, 0.25f));
	EXPECT_EQ(0, focusRefundAmount(20, 0.0f));
	EXPECT_EQ(0, focusRefundAmount(20, -1.0f));
	EXPECT_EQ(5, focusRefundAmount(20, 0.25f));
	EXPECT_EQ(2, focusRefundAmount(10, 0.25f)); // floored
	EXPECT_EQ(20, focusRefundAmount(20, 2.0f)); // ratio clamped to 1
}

TEST(FishingActionStanzas, FightBudgetCoversTensionDrill)
{
	// FI-73 tension drill worst case: 250 ticks to tire (100 at rate 4) + 2 dart turns + grace + 1.
	SConfig action = makeTensionDrillConfig();
	EXPECT_EQ(296u, fightBudgetTicks(action));

	SConfig huge = action;
	huge.DrillTiredEnough = 1000000000.0f;
	huge.DrillDartTicks = 100000000;
	EXPECT_EQ(2000000000u, fightBudgetTicks(huge)); // saturates instead of wrapping
}

TEST(FishingSession, DeadlinesSaturateAtGameCycleMax)
{
	const TGameCycle maxCycle = std::numeric_limits<TGameCycle>::max();
	EXPECT_EQ((TGameCycle)15, saturatingTickAdd(10, 5));
	EXPECT_EQ(maxCycle, saturatingTickAdd(maxCycle - 5, 10)); // no wrap around the 32-bit cycle

	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(50, 5, 300), maxCycle - 20, 10));
	EXPECT_EQ(maxCycle - 10, session.biteCycle());
	EXPECT_EQ(maxCycle, session.endCycle()); // now + MaxDuration saturates instead of wrapping
	// The bite still opens at its absolute cycle instead of the session expiring via a wrapped end.
	EXPECT_EQ(EventBiteStarted, session.update(maxCycle - 10).Type);
}

TEST(FishingActionStanzas, ActionPhaseMatrixFollowsDesign)
{
	SActionParams params;
	// Waiting: Give/Chum/Hold are ignored; Strike aborts the cast (FI-113/FI-121).
	{
		SConfig config = makeConfig();
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		EXPECT_EQ(EventNone, session.onAction(ActionGive, params, 2).Type);
		EXPECT_EQ(EventNone, session.onAction(ActionChum, params, 3).Type);
		EXPECT_EQ(EventNone, session.onAction(ActionHold, params, 4).Type);
		EXPECT_EQ(PhaseWaiting, session.phase());
		const SEvent abort = session.onAction(ActionStrike, params, 5);
		EXPECT_EQ(EventOutcome, abort.Type);
		EXPECT_EQ(OutcomeAborted, abort.Outcome);
	}
	// Bite: a wrong stanza spooks.
	{
		SConfig config = makeConfig();
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		const SEvent wrong = session.onAction(ActionGive, params, 12);
		EXPECT_EQ(EventStrikeResult, wrong.Type);
		EXPECT_EQ(OutcomeSpooked, wrong.Outcome);
	}
	// Drill: Strike/Chum/Hold are refused without any state change; Reel and Give answer.
	{
		CFishingSession session;
		ASSERT_TRUE(session.begin(makeTensionDrillConfig(), 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		ASSERT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, params, 20).Type);
		const float tensionBefore = session.tension();
		EXPECT_EQ(EventNone, session.onAction(ActionStrike, params, 21).Type);
		EXPECT_EQ(EventNone, session.onAction(ActionChum, params, 21).Type);
		EXPECT_EQ(EventNone, session.onAction(ActionHold, params, 21).Type);
		EXPECT_FLOAT_EQ(tensionBefore, session.tension());
		// Insufficient stamina refuses too.
		SActionParams noSta = params;
		noSta.StaminaAvailable = false;
		noSta.ReelProgress = 10;
		EXPECT_EQ(EventNone, session.onAction(ActionReel, noSta, 22).Type);
		EXPECT_FLOAT_EQ(tensionBefore, session.tension());
	}
}

// FI-58: cast methods from the BFIA root index and their method profiles.
TEST(FishingMethods, RootIndexSelectsMethodOrRefusesInvalidIndex)
{
	EMethod method = MethodLure;
	ASSERT_TRUE(methodFromRootIndex(1, method));
	EXPECT_EQ(MethodFloat, method);
	ASSERT_TRUE(methodFromRootIndex(2, method));
	EXPECT_EQ(MethodBottom, method);
	ASSERT_TRUE(methodFromRootIndex(3, method));
	EXPECT_EQ(MethodLure, method);

	// An invalid BFIA root index is refused and never overwrites the caller's method.
	EXPECT_FALSE(methodFromRootIndex(0, method));
	EXPECT_FALSE(methodFromRootIndex(4, method));
	EXPECT_FALSE(methodFromRootIndex(255, method));
	EXPECT_EQ(MethodLure, method);
}

TEST(FishingMethods, MissingProfileIsRefusedInsteadOfADefault)
{
	SMethodProfile profile;
	// There is no built-in profile: an empty or blank list refuses the method.
	EXPECT_FALSE(lookupMethodProfile("", MethodFloat, profile));
	EXPECT_FALSE(lookupMethodProfile("   ", MethodFloat, profile));
	// A list without an entry for the requested method refuses that method.
	EXPECT_FALSE(lookupMethodProfile("bottom:1.25:1.3:0.85:15", MethodFloat, profile));

	// A valid entry fills the caller's profile.
	ASSERT_TRUE(lookupMethodProfile("float:1:1:1:0;bottom:1.25:1.3:0.85:15;lure:1.5:0.7:0.75:0", MethodBottom, profile));
	EXPECT_FLOAT_EQ(1.25f, profile.FocusDrainFactor);
	EXPECT_FLOAT_EQ(1.3f, profile.BiteDelayFactor);
	EXPECT_FLOAT_EQ(0.85f, profile.WindowFactor);
	EXPECT_EQ(15, profile.QualityBias);
}

TEST(FishingMethods, ProfileListParsesCaseWhitespaceAndNumericKeys)
{
	SMethodProfile profile;
	ASSERT_TRUE(lookupMethodProfile(" 2 : 1.1 : 1.2 : 1.3 : 5 ", MethodBottom, profile));
	EXPECT_FLOAT_EQ(1.1f, profile.FocusDrainFactor);
	EXPECT_FLOAT_EQ(1.2f, profile.BiteDelayFactor);
	EXPECT_FLOAT_EQ(1.3f, profile.WindowFactor);
	EXPECT_EQ(5, profile.QualityBias);

	// Case-insensitive names; entries of other methods are skipped.
	ASSERT_TRUE(lookupMethodProfile("lure:1.5:0.7:0.75:0; BOTTOM : 2.0 : 0.5 : 1.5 : -50", MethodBottom, profile));
	EXPECT_FLOAT_EQ(2.0f, profile.FocusDrainFactor);
	EXPECT_FLOAT_EQ(0.5f, profile.BiteDelayFactor);
	EXPECT_FLOAT_EQ(1.5f, profile.WindowFactor);
	EXPECT_EQ(-50, profile.QualityBias);

	// Unknown method names, missing fields and non-numeric values refuse the whole list: a
	// malformed entry is never skipped in favour of a later one, even a valid entry of the same
	// method that follows it.
	EXPECT_FALSE(lookupMethodProfile("bogus:2:2:2:10", MethodFloat, profile));
	EXPECT_FALSE(lookupMethodProfile("float:2:2", MethodFloat, profile));
	EXPECT_FALSE(lookupMethodProfile("float:abc:1:1:0", MethodFloat, profile));
	EXPECT_FALSE(lookupMethodProfile("bottom:1.25:1.3:0.85:15x", MethodBottom, profile));
	EXPECT_FALSE(lookupMethodProfile("junk; bottom:2:0.5:1.5:-50", MethodBottom, profile));
	// A refused list leaves the caller's profile untouched.
	EXPECT_FLOAT_EQ(1.5f, profile.WindowFactor);
	EXPECT_EQ(-50, profile.QualityBias);
}

TEST(FishingMethods, OutOfRangeProfileValuesAreRefused)
{
	SMethodProfile profile;
	// Out-of-range factors are refused instead of clamped: a typo in the CVar list never silently
	// retunes a method. Bounds: drain and delay 0.1..10, window 0.25..4, bias -250..250.
	EXPECT_FALSE(lookupMethodProfile("float:99:1:1:0", MethodFloat, profile));
	EXPECT_FALSE(lookupMethodProfile("float:-1:1:1:0", MethodFloat, profile));
	EXPECT_FALSE(lookupMethodProfile("float:1:0.0:1:0", MethodFloat, profile));
	EXPECT_FALSE(lookupMethodProfile("float:1:99:1:0", MethodFloat, profile));
	EXPECT_FALSE(lookupMethodProfile("float:1:1:99:0", MethodFloat, profile));
	EXPECT_FALSE(lookupMethodProfile("float:1:1:0.01:0", MethodFloat, profile));
	EXPECT_FALSE(lookupMethodProfile("float:1:1:1:999", MethodFloat, profile));
	EXPECT_FALSE(lookupMethodProfile("float:1:1:1:-999", MethodFloat, profile));

	// The bounds themselves are accepted.
	ASSERT_TRUE(lookupMethodProfile("float:0.1:0.1:0.25:-250", MethodFloat, profile));
	EXPECT_FLOAT_EQ(0.1f, profile.FocusDrainFactor);
	EXPECT_FLOAT_EQ(0.1f, profile.BiteDelayFactor);
	EXPECT_FLOAT_EQ(0.25f, profile.WindowFactor);
	EXPECT_EQ(-250, profile.QualityBias);
	ASSERT_TRUE(lookupMethodProfile("float:10:10:4:250", MethodFloat, profile));
	EXPECT_FLOAT_EQ(10.0f, profile.FocusDrainFactor);
	EXPECT_FLOAT_EQ(10.0f, profile.BiteDelayFactor);
	EXPECT_FLOAT_EQ(4.0f, profile.WindowFactor);
	EXPECT_EQ(250, profile.QualityBias);
}

// The tuned shard list the phrase uses (FI-58): the profiles the timing tests below rely on.
static const char *const MethodProfileList = "float:1:1:1:0;bottom:1.25:1.3:0.85:15;lure:1.5:0.7:0.75:0";

TEST(FishingMethods, FocusDrainFactorScalesWaitingDrain)
{
	SMethodProfile floatProfile;
	SMethodProfile bottom;
	SMethodProfile lure;
	ASSERT_TRUE(lookupMethodProfile(MethodProfileList, MethodFloat, floatProfile));
	ASSERT_TRUE(lookupMethodProfile(MethodProfileList, MethodBottom, bottom));
	ASSERT_TRUE(lookupMethodProfile(MethodProfileList, MethodLure, lure));
	// 40 focus over 8 s: 4 s (40 ticks) drains 20 / 25 / 30 by method factor.
	EXPECT_EQ(20, focusDrainForTicks(40, floatProfile.FocusDrainFactor, 8.0f, 40));
	EXPECT_EQ(25, focusDrainForTicks(40, bottom.FocusDrainFactor, 8.0f, 40));
	EXPECT_EQ(30, focusDrainForTicks(40, lure.FocusDrainFactor, 8.0f, 40));
}

TEST(FishingMethods, DelayAndWindowFactorsScaleSafely)
{
	SMethodProfile floatProfile;
	SMethodProfile bottom;
	SMethodProfile lure;
	ASSERT_TRUE(lookupMethodProfile(MethodProfileList, MethodFloat, floatProfile));
	ASSERT_TRUE(lookupMethodProfile(MethodProfileList, MethodBottom, bottom));
	ASSERT_TRUE(lookupMethodProfile(MethodProfileList, MethodLure, lure));

	EXPECT_EQ((TGameCycle)80, scaleByMethodFactor(80, floatProfile.BiteDelayFactor));
	EXPECT_EQ((TGameCycle)104, scaleByMethodFactor(80, bottom.BiteDelayFactor)); // 80 * 1.3
	EXPECT_EQ((TGameCycle)56, scaleByMethodFactor(80, lure.BiteDelayFactor)); // 80 * 0.7

	EXPECT_EQ((TGameCycle)15, scaleByMethodFactor(15, floatProfile.WindowFactor));
	EXPECT_EQ((TGameCycle)13, scaleByMethodFactor(15, bottom.WindowFactor)); // 12.75 rounds to 13
	EXPECT_EQ((TGameCycle)11, scaleByMethodFactor(15, lure.WindowFactor)); // 11.25 rounds to 11
	EXPECT_EQ((TGameCycle)0, scaleByMethodFactor(0, 2.0f));
	EXPECT_EQ((TGameCycle)1000000, scaleByMethodFactor(1000000, 2.0f));
	// A factor that is not a usable multiplier clamps to one tick instead of keeping the base.
	EXPECT_EQ((TGameCycle)1, scaleByMethodFactor(15, 0.0f));
	EXPECT_EQ((TGameCycle)1, scaleByMethodFactor(15, -2.0f));
	EXPECT_EQ((TGameCycle)1, scaleByMethodFactor(15, std::numeric_limits<float>::quiet_NaN()));
	EXPECT_EQ((TGameCycle)0, scaleByMethodFactor(0, std::numeric_limits<float>::quiet_NaN()));
}

TEST(FishingMethods, TensionDrillBudgetFollowsTiredRateAndStartsMidBar)
{
	// FI-73: the worst case scales with the tiring rate, and the drill opens at the start tension.
	SConfig config = makeTensionDrillConfig();
	config.DrillTiredRate = 8.0f; // 100 tiredness at rate 8 -> 125 ticks + 2 dart turns + grace + 1
	EXPECT_EQ(171u, fightBudgetTicks(config));

	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	SActionParams params;
	ASSERT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, params, 20).Type);
	EXPECT_FLOAT_EQ(50.0f, session.tension());
	EXPECT_FLOAT_EQ(0.0f, session.tiredness());

	// The start tension is the config value, used as given: the session does not clamp a
	// configured fight into the bar (the phrase owns the tuned fight constants).
	SConfig tuned = makeTensionDrillConfig();
	tuned.DrillTensionStart = 20.0f;
	CFishingSession other;
	ASSERT_TRUE(other.begin(tuned, 0, 10));
	ASSERT_EQ(EventBiteStarted, other.update(10).Type);
	ASSERT_EQ(EventDrillDartChanged, other.onAction(ActionStrike, params, 20).Type);
	EXPECT_FLOAT_EQ(20.0f, other.tension());
}

TEST(FishingMethods, QualityBiasIsAdditiveBeforeBandClampAndRodCap)
{
	SMethodProfile bottom;
	SMethodProfile floatProfile;
	ASSERT_TRUE(lookupMethodProfile(MethodProfileList, MethodBottom, bottom));
	ASSERT_TRUE(lookupMethodProfile(MethodProfileList, MethodFloat, floatProfile));
	// Natural 50 + method bias 15 = 65 inside band 51..100.
	EXPECT_EQ((uint16)65, applyBandQuality(50, 0 + bottom.QualityBias, 51, 100, 0));
	// The band still clamps the biased value; the rod cap still caps it.
	EXPECT_EQ((uint16)100, applyBandQuality(95, bottom.QualityBias, 51, 100, 0));
	EXPECT_EQ((uint16)70, applyBandQuality(90, bottom.QualityBias, 51, 100, 70));
	// Float bias 0 reproduces the neutral quality.
	EXPECT_EQ((uint16)50, applyBandQuality(50, 0 + floatProfile.QualityBias, 1, 250, 0));
}

// FI-57: chum power, the captured-power effect math and the pure SChumState apply rules.

TEST(FishingChum, PowerAddsGradeStepAndClampsTo1To250)
{
	EXPECT_EQ((uint16)1, chumPowerFor(0, 1)); // quality 0 clamps up to the range floor
	EXPECT_EQ((uint16)100, chumPowerFor(100, 1));
	EXPECT_EQ((uint16)110, chumPowerFor(100, 2)); // item quality + 10 * (grade - 1)
	EXPECT_EQ((uint16)20, chumPowerFor(0, 3));
	EXPECT_EQ((uint16)240, chumPowerFor(200, 5)); // 200 + 40
	EXPECT_EQ((uint16)1, chumPowerFor(0, 0)); // broken grades count as 1
	EXPECT_EQ((uint16)1, chumPowerFor(0, -4));
	EXPECT_EQ((uint16)250, chumPowerFor(100, 2000000000)); // extreme grade clamps to 25 before scaling
}

TEST(FishingChum, BiteFactorAndQualityBonusFollowCapturedPower)
{
	EXPECT_FLOAT_EQ(1.0f, chumBiteChanceFactor(250, 0.0f)); // bonus 0 is neutral
	EXPECT_FLOAT_EQ(1.0f, chumBiteChanceFactor(0, 0.2f)); // no chum is neutral
	EXPECT_FLOAT_EQ(1.1f, chumBiteChanceFactor(125, 0.2f)); // half power, half bonus
	EXPECT_FLOAT_EQ(1.2f, chumBiteChanceFactor(250, 0.2f)); // full power, full bonus
	EXPECT_EQ(0, chumQualityBonus(250, 0.0f));
	EXPECT_EQ(0, chumQualityBonus(0, 25.0f));
	EXPECT_EQ(13, chumQualityBonus(125, 25.0f)); // 25 * 125 / 250 = 12.5 rounds to 13
	EXPECT_EQ(25, chumQualityBonus(250, 25.0f));
	// The phrase adds the bonus to the natural quality before the band clamp and rod cap.
	EXPECT_EQ((uint16)75, applyBandQuality(50 + chumQualityBonus(250, 25.0f), 0, 51, 100, 0));
	EXPECT_EQ((uint16)70, applyBandQuality(50 + chumQualityBonus(250, 25.0f), 0, 51, 100, 70));
}

// FI-123: the DRILL/LANDED title class comes from the species weight (grams) and the species fight
// window (ticks): 3 size classes x 3 behaviour classes, wire value size * 3 + behaviour (0..8).
TEST(FishingTitleClasses, WeightThresholdsSplitSmallMediumBig)
{
	EXPECT_EQ(TitleSizeSmall, titleSizeForWeightGrams(0)); // no weight known
	EXPECT_EQ(TitleSizeSmall, titleSizeForWeightGrams(199));
	EXPECT_EQ(TitleSizeMedium, titleSizeForWeightGrams(200));
	EXPECT_EQ(TitleSizeMedium, titleSizeForWeightGrams(399));
	EXPECT_EQ(TitleSizeBig, titleSizeForWeightGrams(400));
	EXPECT_EQ(TitleSizeBig, titleSizeForWeightGrams(1800));
}

TEST(FishingTitleClasses, WindowThresholdsSplitSluggishNormalAgile)
{
	EXPECT_EQ(TitleBehaviourAgile, titleBehaviourForWindowTicks(0));
	EXPECT_EQ(TitleBehaviourAgile, titleBehaviourForWindowTicks(8)); // 0.8 s
	EXPECT_EQ(TitleBehaviourNormal, titleBehaviourForWindowTicks(9));
	EXPECT_EQ(TitleBehaviourNormal, titleBehaviourForWindowTicks(14)); // 1.4 s
	EXPECT_EQ(TitleBehaviourSluggish, titleBehaviourForWindowTicks(15)); // the old shipped 1.5 s
	EXPECT_EQ(TitleBehaviourSluggish, titleBehaviourForWindowTicks(100));
}

TEST(FishingTitleClasses, TitleClassCombinesSizeAndBehaviour)
{
	// small sluggish is the class every shipped fish had; big agile needs 400 g and a tight window.
	EXPECT_EQ(0, fishTitleClass(100, 15));
	EXPECT_EQ(1, fishTitleClass(100, 12));
	EXPECT_EQ(2, fishTitleClass(100, 8));
	EXPECT_EQ(3, fishTitleClass(250, 15));
	EXPECT_EQ(4, fishTitleClass(250, 12));
	EXPECT_EQ(5, fishTitleClass(250, 8));
	EXPECT_EQ(6, fishTitleClass(600, 15));
	EXPECT_EQ(7, fishTitleClass(600, 12));
	EXPECT_EQ(8, fishTitleClass(600, 8));
	// A fish with no weight source at all stays small, like before the species profile field.
	EXPECT_EQ(0, fishTitleClass(0, 15));
	// Every combination stays inside the 0..8 range the client title table knows.
	for (uint32 grams = 0; grams <= 1000; grams += 50)
	{
		for (TGameCycle ticks = 0; ticks <= 30; ++ticks)
			EXPECT_LT(fishTitleClass(grams, ticks), 9u);
	}
}

// FI-123: the FishingFightProfiles entry parser requires the 5 fields
// sheet:pulls:windowSeconds:xpFactor:weightGrams.
TEST(FishingFightProfileEntries, EntryParses)
{
	SFightProfileEntry entry;
	ASSERT_TRUE(parseFightProfileEntry("it_fishing_marro.sitem:2:1.2:7.0:520", entry));
	EXPECT_EQ("it_fishing_marro.sitem", entry.Sheet);
	EXPECT_EQ(2, entry.Pulls);
	EXPECT_EQ((TGameCycle)12, entry.Window); // 1.2 s at 10 ticks per second
	EXPECT_EQ(7.0f, entry.XpFactor);
	EXPECT_EQ(520u, entry.WeightGrams);
	EXPECT_EQ(7, fishTitleClass(entry.WeightGrams, entry.Window)); // big x normal
}

TEST(FishingFightProfileEntries, WeightFieldGivesTheTitleSizeSource)
{
	SFightProfileEntry entry;
	ASSERT_TRUE(parseFightProfileEntry(" it_fishing_marro.sitem:2:0.8:7.0:900 ", entry));
	EXPECT_EQ("it_fishing_marro.sitem", entry.Sheet);
	EXPECT_EQ((TGameCycle)8, entry.Window); // 0.8 s: the agile band
	EXPECT_EQ(900u, entry.WeightGrams);
	// The class a DRILL/LANDED title reports for this species: big x agile.
	EXPECT_EQ(8, fishTitleClass(entry.WeightGrams, entry.Window));
}

TEST(FishingFightProfileEntries, OutOfRangeFieldsAreRefused)
{
	SFightProfileEntry entry;
	// Out-of-range fields refuse the entry instead of clamping: a typo in the CVar list never
	// silently retunes a species. Bounds: pulls 0..100, 0 < windowSeconds <= 100000,
	// xp 0..1000, weightGrams 0..100000.
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:900:-3:2000:900000", entry));
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:-1:1.5:7.0:120", entry));
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:2:0:7.0:120", entry)); // no fight window
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:2:-1.5:7.0:120", entry));
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:2:1.5:-7.0:120", entry));
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:2:1.5:1001:120", entry));
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:2:1.5:7.0:-120", entry));

	// A non-numeric field is refused, not read as the lower bound.
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:x:1.5:y:abc", entry));
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:2:1.5:7.0:120x", entry));
	// Nothing above filled the caller's profile.
	EXPECT_TRUE(entry.Sheet.empty());
	EXPECT_EQ(0, entry.Pulls);
	EXPECT_EQ(0u, entry.WeightGrams);

	// The bounds themselves parse.
	ASSERT_TRUE(parseFightProfileEntry("it_fishing_skorvax.sitem:100:0.1:1000.0:100000", entry));
	EXPECT_EQ(100, entry.Pulls);
	EXPECT_EQ((TGameCycle)1, entry.Window); // 0.1 s is one tick
	EXPECT_EQ(1000.0f, entry.XpFactor);
	EXPECT_EQ(100000u, entry.WeightGrams);
}

TEST(FishingFightProfileEntries, MalformedEntriesAreRefused)
{
	SFightProfileEntry entry;
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:2:1.5:1", entry)); // too few fields
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:2:1.5:7.0:120:9", entry)); // too many fields
	EXPECT_FALSE(parseFightProfileEntry(":2:1.5:7.0:120", entry)); // blank sheet
	EXPECT_FALSE(parseFightProfileEntry("   ", entry));
	// A refused entry must not touch the caller's profile.
	EXPECT_EQ(0, entry.Pulls);
	EXPECT_EQ((TGameCycle)0, entry.Window);
	EXPECT_EQ(0u, entry.WeightGrams);
}

TEST(FishingChum, StateAppliesRefreshesReplacesAndExpires)
{
	SChumState state;
	EXPECT_FALSE(state.active(1000));
	EXPECT_EQ((uint16)0, state.power(1000));

	// A zero power never applies.
	EXPECT_FALSE(state.apply(0, 100, 1000));

	// First chum applies with its power and duration.
	ASSERT_TRUE(state.apply(100, 3000, 1000));
	EXPECT_TRUE(state.active(1000));
	EXPECT_EQ((uint16)100, state.power(4000 - 1));
	EXPECT_FALSE(state.active(4000));

	// While active: an equal or weaker chum is refused, the state stays untouched.
	EXPECT_FALSE(state.apply(100, 3000, 2000));
	EXPECT_FALSE(state.apply(50, 3000, 2000));
	EXPECT_EQ((uint16)100, state.power(2000));
	EXPECT_EQ((uint16)100, state.power(3999));

	// A stronger chum replaces the power and refreshes the duration from its own tick.
	ASSERT_TRUE(state.apply(150, 3000, 2000));
	EXPECT_EQ((uint16)150, state.power(2000));
	EXPECT_EQ((uint16)150, state.power(5000 - 1));
	EXPECT_FALSE(state.active(5000));

	// Expired: expire() clears the state, and an expired slot accepts any power.
	state.expire(5000);
	EXPECT_FALSE(state.active(5000));
	EXPECT_EQ((uint16)0, state.power(5000));
	ASSERT_TRUE(state.apply(50, 1000, 5000)); // weaker is fine once the old buff is gone
	EXPECT_EQ((uint16)50, state.power(5000));
	// expire() on an active buff keeps it.
	state.expire(5500);
	EXPECT_EQ((uint16)50, state.power(5500));

	// The end cycle saturates at the game-cycle maximum instead of wrapping into the past.
	const TGameCycle maxCycle = std::numeric_limits<TGameCycle>::max();
	SChumState capped;
	ASSERT_TRUE(capped.apply(100, 1000, maxCycle - 10));
	EXPECT_EQ(maxCycle, capped.EndCycle);
	EXPECT_TRUE(capped.active(maxCycle - 1));
	EXPECT_FALSE(capped.active(maxCycle));
}

// FI-59: the regional tree is appended after SFI without renumbering existing skills.

// FI-76: the two halves of a mid-fight reel stroke need two ticks or the EGS mirror packs them
// into one value and the client plays no stroke.

TEST(FishingReelStroke, FollowUpGoesOutOnALaterTick)
{
	// Default gap: the EXTRACTING half lands two ticks after the EXTRACTING_END write.
	EXPECT_EQ(102u, reelStrokeFollowUpTick(100, 10));
	EXPECT_EQ(102u, reelStrokeFollowUpTick(100, 3));
	EXPECT_EQ(2u, ReelStrokeGapTicks);
}

TEST(FishingReelStroke, FollowUpStaysBeforeTheNextPullCanBeAnswered)
{
	// A pause shorter than the gap: the follow-up moves inside it, never onto the tick the next
	// answer is accepted from (that tick would pack it together with the next stroke).
	EXPECT_EQ(101u, reelStrokeFollowUpTick(100, 2));
	// A 0 or 1 tick pause: one tick is the floor, the halves still never share a tick.
	EXPECT_EQ(101u, reelStrokeFollowUpTick(100, 1));
	EXPECT_EQ(101u, reelStrokeFollowUpTick(100, 0));
	// Saturating: an extreme end cycle never wraps around into the past.
	const NLMISC::TGameCycle maxTick = std::numeric_limits<NLMISC::TGameCycle>::max();
	EXPECT_EQ(maxTick, reelStrokeFollowUpTick(maxTick, 10));

	// The drill pause the phrase reads is the configured one.
	SConfig config = makeConfig();
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	EXPECT_EQ(config.FightRestDelay, session.fightRestDelay());
}

// FI-105/FI-121: the bite delay is rolled per cast over the inclusive range, and a no-bite cast
// closes when the fixed cast bar runs out, not at the rolled delay.

TEST(FishingBiteTiming, RolledDelayCoversTheInclusiveRange)
{
	// CRandom::rand(mod) is inclusive 0..mod, so minBite..maxBite can all occur and consecutive
	// rolls differ (the generator state advances per call).
	NLMISC::CRandom rng;
	const TGameCycle minBite = 80;
	const uint16 range = 120;
	bool sawMin = false;
	bool sawMax = false;
	uint32 changes = 0;
	TGameCycle prev = rollBiteDelayTicks(rng, minBite, range);
	for (uint32 i = 0; i < 200; ++i)
	{
		const TGameCycle rolled = rollBiteDelayTicks(rng, minBite, range);
		EXPECT_GE(rolled, minBite);
		EXPECT_LE(rolled, minBite + range);
		if (rolled == minBite) sawMin = true;
		if (rolled == minBite + range) sawMax = true;
		// Random draws may repeat; the generator must not pin the bite to a constant delay.
		if (rolled != prev) ++changes;
		prev = rolled;
	}
	EXPECT_TRUE(sawMin);
	EXPECT_TRUE(sawMax);
	EXPECT_GT(changes, 100u);
}

TEST(FishingBiteTiming, BiteOpensAtEachRolledDelay)
{
	// update() opens the bite exactly at cast start + the rolled delay, for any delay in the range.
	NLMISC::CRandom rng;
	const TGameCycle minBite = 4;
	const uint16 range = 60;
	for (uint32 i = 0; i < 40; ++i)
	{
		const TGameCycle rolled = rollBiteDelayTicks(rng, minBite, range);
		CFishingSession session;
		ASSERT_TRUE(session.begin(makeConfig(), 50, (sint32)rolled));
		EXPECT_EQ(EventNone, session.update(50 + rolled - 1).Type);
		const SEvent bite = session.update(50 + rolled);
		EXPECT_EQ(EventBiteStarted, bite.Type);
		EXPECT_EQ(50 + rolled, session.biteCycle());
	}
}

TEST(FishingBiteTiming, EveryBiteInsideTheBarRangeOpensBeforeTheBarCloses)
{
	// FI-121: the phrase arms the cast bar with BiteMaxTicks (the method's maximum bite delay) and
	// rolls the delay inside it, so a promised bite always opens while the bar is still running.
	// Owner 2026-12-25: with the old 8 s floor the rolls only filled the back half of the bar.
	const SConfig config = makeConfig(15, 3); // BiteMaxTicks 10, bar budget 29
	for (TGameCycle delay = 0; delay <= config.BiteMaxTicks; ++delay)
	{
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, (sint32)delay));
		EXPECT_EQ(EventBiteStarted, session.update(delay).Type);
		EXPECT_LT(delay, waitClosedTicks(config));
	}
}

TEST(FishingBiteTiming, WaitClosedTicksIsTheFixedBarBudget)
{
	// FI-121: the no-bite close cycle equals the phrase's fixed cast bar budget (FI-71), so the
	// bar always finishes before FISHING_NO_BITE; the rolled delay is never visible in it.
	const SConfig config = makeConfig(15, 3);
	EXPECT_EQ(10u + 15u + 3u + 1u, waitClosedTicks(config));
	EXPECT_EQ(castWaitBudgetTicks(config), waitClosedTicks(config));
	// Saturating at the cycle maximum.
	const TGameCycle maxTick = std::numeric_limits<TGameCycle>::max();
	SConfig saturated = makeConfig(15, 3);
	saturated.BiteMaxTicks = maxTick;
	EXPECT_EQ(maxTick, waitClosedTicks(saturated));
}

TEST(FishingDrillBalance, ShoreDriftMatchesSeaRecovery)
{
	// FI-139 (owner 2026-12-25): the fight was hard to win because the shore-side drift (8/s)
	// outpaced the Give-line sea recovery (6/s). The defaults must stay balanced: a shore dart
	// must never raise tension faster than a sea dart lowers it, so counterplay can hold.
	const SConfig config;
	EXPECT_FLOAT_EQ(6.0f, config.DrillRunRate);
	EXPECT_FLOAT_EQ(6.0f, config.DrillSulkRate);
	EXPECT_LE(config.DrillRunRate, config.DrillSulkRate);
}

TEST(FishingDrillBalance, GreenBandStartsWideAndGrowsWithTiredness)
{
	// FI-140 (owner 2026-12-25): the green band is wider at fight start and grows continuously
	// with tiredness. Owner finding 2026-12-27: it stops at DrillGreenMaxHalfWidth so the red
	// edge plates (the tiredness display) keep a visible width until the fish is landed.
	const SConfig config;
	EXPECT_FLOAT_EQ(22.0f, config.DrillGreenHalfWidth);
	EXPECT_FLOAT_EQ(22.0f, drillGreenHalfWidth(config, 0.0f));
	// Linear growth: at half tiredness the band is halfway to its maximum.
	EXPECT_FLOAT_EQ(22.0f + 0.5f * (DrillGreenMaxHalfWidth - 22.0f), drillGreenHalfWidth(config, 50.0f));
	// Stops short of the bar ends at and above tiredEnough (FI-90 kept).
	EXPECT_FLOAT_EQ(DrillGreenMaxHalfWidth, drillGreenHalfWidth(config, config.DrillTiredEnough));
	EXPECT_FLOAT_EQ(DrillGreenMaxHalfWidth, drillGreenHalfWidth(config, config.DrillTiredEnough + 10.0f));
	EXPECT_LT(drillGreenHalfWidth(config, config.DrillTiredEnough), 50.0f);
	// Negative tiredness clamps to the start band.
	EXPECT_FLOAT_EQ(22.0f, drillGreenHalfWidth(config, -5.0f));

	// Band edges widen around 50 and never leave 0..100; lo <= hi always. The 4..96 band
	// at full tiredness leaves both red edge plates a visible width.
	float lo = 0.0f;
	float hi = 0.0f;
	drillGreenBand(config, 0.0f, lo, hi);
	EXPECT_FLOAT_EQ(28.0f, lo);
	EXPECT_FLOAT_EQ(72.0f, hi);
	drillGreenBand(config, 100.0f, lo, hi);
	EXPECT_FLOAT_EQ(4.0f, lo);
	EXPECT_FLOAT_EQ(96.0f, hi);
}

TEST(FishingRegionSkill, AppendedSkillsStayAfterSFI)
{
	EXPECT_EQ((uint8)225, (uint8)SKILLS::SFI);
	EXPECT_EQ((uint8)226, (uint8)SKILLS::SFIF);
	EXPECT_EQ((uint8)227, (uint8)SKILLS::SFIFF);
	EXPECT_EQ((uint8)230, (uint8)SKILLS::SFIFFAEM);
	EXPECT_EQ((uint8)231, (uint8)SKILLS::SFIFD);
	EXPECT_EQ((uint8)246, (uint8)SKILLS::SFIFPAEM);
	EXPECT_EQ((uint8)247, (uint8)SKILLS::NUM_SKILLS);
	EXPECT_EQ((uint8)248, (uint8)SKILLS::unknown);
	EXPECT_EQ((uint8)249, (uint8)SKILLS::any);
}

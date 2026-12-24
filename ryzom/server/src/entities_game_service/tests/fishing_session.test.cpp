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

#include <limits>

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
	return config;
}

// A config that arms the stage-2 drill: two answered pulls land the fish, one missed pull cracks
// the line once, the line takes one miss before the fish is lost.
SConfig makeDrillConfig(sint32 pulls = 2, sint32 maxMissed = 1, sint32 recovery = 0)
{
	SConfig config = makeConfig();
	config.FightPulls = pulls;
	config.FightMaxMissed = maxMissed;
	config.FightWindow = 10;
	config.FightSlack = 3;
	config.FightRestDelay = 5;
	config.FightRecovery = recovery;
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

TEST(FishingSession, StrikeInsideWindowLands)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	const SEvent result = session.onAction(ActionStrike, 20);
	EXPECT_EQ(EventStrikeResult, result.Type);
	EXPECT_EQ(OutcomeLanded, result.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
	EXPECT_FALSE(session.isActive());
}

TEST(FishingSession, StrikeIsAcceptedAtWindowStartAndEndWithSlack)
{
	{
		CFishingSession session;
		ASSERT_TRUE(session.begin(makeConfig(15, 3), 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		EXPECT_EQ(OutcomeLanded, session.onAction(ActionStrike, 10).Outcome);
	}
	{
		CFishingSession session;
		ASSERT_TRUE(session.begin(makeConfig(15, 3), 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		// Window ends at 25, slack lasts through tick 28 inclusive.
		EXPECT_EQ(OutcomeLanded, session.onAction(ActionStrike, 28).Outcome);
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
		EXPECT_EQ(OutcomeLanded, session.onAction(ActionStrike, 28).Outcome);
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
		config.DrillStanzas = true;
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		EXPECT_EQ(28u, session.strikeDeadlineCycle());
		SActionParams easy;
		easy.StrikeWindowFactor = 1.5f;
		EXPECT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, easy, 32).Type);
	}
}

TEST(FishingSession, StrikeBeforeBiteSpooksTheFish)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10));

	const SEvent result = session.onAction(ActionStrike, 9);
	EXPECT_EQ(EventStrikeResult, result.Type);
	EXPECT_EQ(OutcomeSpooked, result.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
}

TEST(FishingSession, MissingTheWindowSpooksTheFish)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(15, 3), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	EXPECT_EQ(EventNone, session.update(28).Type);
	const SEvent timedOut = session.update(29);
	EXPECT_EQ(EventOutcome, timedOut.Type);
	EXPECT_EQ(OutcomeSpooked, timedOut.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
}

TEST(FishingSession, SecondActionAfterTheEndIsIgnored)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	ASSERT_EQ(OutcomeLanded, session.onAction(ActionStrike, 15).Outcome);

	const SEvent second = session.onAction(ActionStrike, 16);
	EXPECT_EQ(EventNone, second.Type);
	EXPECT_EQ(OutcomeLanded, session.outcome());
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

	// Needed end is max(20, 10 + 15 + 3 + 1) = 29 so the window is not cut short.
	EXPECT_EQ(EventNone, session.update(28).Type);
	EXPECT_EQ(OutcomeSpooked, session.update(29).Outcome);
}

TEST(FishingSession, CastWithoutBiteEndsAtTheRolledBiteCycle)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10, false));
	EXPECT_EQ(PhaseWaiting, session.phase());
	EXPECT_TRUE(session.isActive());

	// The cast takes the full wait: no bite event, no window.
	EXPECT_EQ(EventNone, session.update(9).Type);
	EXPECT_EQ(PhaseWaiting, session.phase());

	const SEvent outcome = session.update(10);
	EXPECT_EQ(EventOutcome, outcome.Type);
	EXPECT_EQ(OutcomeNoBite, outcome.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
	EXPECT_FALSE(session.isActive());
}

TEST(FishingSession, StrikeWhileWaitingWithoutBiteIsIgnored)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10, false));

	// Nothing bit: a click cannot spook a fish that never came, and it does not end the cast.
	const SEvent strike = session.onAction(ActionStrike, 5);
	EXPECT_EQ(EventNone, strike.Type);
	EXPECT_EQ(OutcomeNone, session.outcome());
	EXPECT_TRUE(session.isActive());

	const SEvent outcome = session.update(10);
	EXPECT_EQ(EventOutcome, outcome.Type);
	EXPECT_EQ(OutcomeNoBite, outcome.Outcome);
}

TEST(FishingSession, ActionsAfterANoBiteCastAreIgnored)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10, false));
	ASSERT_EQ(OutcomeNoBite, session.update(10).Outcome);

	const SEvent late = session.onAction(ActionStrike, 11);
	EXPECT_EQ(EventNone, late.Type);
	EXPECT_EQ(OutcomeNoBite, session.outcome());
}

TEST(FishingSession, StageOneIgnoresTheLaterStageActions)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	EXPECT_EQ(EventNone, session.onAction(ActionHold, 12).Type);
	EXPECT_EQ(EventNone, session.onAction(ActionGive, 12).Type);
	EXPECT_EQ(EventNone, session.onAction(ActionReel, 12).Type);
	EXPECT_TRUE(session.isActive());
}

TEST(FishingSession, LandedStrikeWithoutDrillConfigLandsAtOnce)
{
	// FightPulls == 0 is the default: the proven stage-1 path is untouched.
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeConfig(), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	const SEvent result = session.onAction(ActionStrike, 20);
	EXPECT_EQ(EventStrikeResult, result.Type);
	EXPECT_EQ(OutcomeLanded, result.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
}

TEST(FishingSession, LandedStrikeWithDrillStartsTheFight)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeDrillConfig(), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	const SEvent start = session.onAction(ActionStrike, 20);
	EXPECT_EQ(EventDrillPullStarted, start.Type);
	EXPECT_EQ(OutcomeNone, start.Outcome);
	EXPECT_EQ(PhaseDrill, session.phase());
	EXPECT_TRUE(session.isActive());
	EXPECT_EQ(2, session.fishStamina());
	EXPECT_EQ(1, session.lineHealth());
	EXPECT_EQ(0, session.pullsDone());
	// The first pull window opens right at the strike.
	EXPECT_EQ(30u, session.pullWindowEndCycle());
	// The session must outlive the full pull budget (2 * (10 + 3 + 5) + 1 = 37 from the strike).
	EXPECT_GE(session.endCycle(), 57u);
}

TEST(FishingSession, DrillLandsAfterAllPullsAreAnswered)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeDrillConfig(), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	ASSERT_EQ(EventDrillPullStarted, session.onAction(ActionStrike, 20).Type);

	// First pull answered at the very end of the window (slack inclusive).
	const SEvent first = session.onAction(ActionStrike, 33);
	EXPECT_EQ(EventNone, first.Type);
	EXPECT_EQ(PhaseDrill, session.phase());
	EXPECT_EQ(1, session.pullsDone());
	EXPECT_EQ(1, session.fishStamina());
	// The fish rests between the pulls: no window is open.
	EXPECT_EQ(0u, session.pullWindowEndCycle());
	EXPECT_EQ(EventNone, session.update(35).Type);

	// The next pull starts when the rest is over and is answered inside its window.
	const SEvent pull = session.update(38);
	EXPECT_EQ(EventDrillPullStarted, pull.Type);
	EXPECT_EQ(48u, session.pullWindowEndCycle());

	const SEvent result = session.onAction(ActionStrike, 48);
	EXPECT_EQ(EventStrikeResult, result.Type);
	EXPECT_EQ(OutcomeLanded, result.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
	EXPECT_FALSE(session.isActive());
}

TEST(FishingSession, DrillMissedPullCracksTheLineAndLostFollows)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeDrillConfig(), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	ASSERT_EQ(EventDrillPullStarted, session.onAction(ActionStrike, 20).Type);

	// The player does not answer the first pull: the line takes the strain, the fish is still on.
	const SEvent strain = session.update(34);
	EXPECT_EQ(EventDrillLineStrain, strain.Type);
	EXPECT_EQ(PhaseDrill, session.phase());
	EXPECT_EQ(0, session.lineHealth());
	// After the strain the fish rests until 39 and pulls again.
	const SEvent pull = session.update(40);
	EXPECT_EQ(EventDrillPullStarted, pull.Type);
	EXPECT_EQ(50u, session.pullWindowEndCycle());

	// The second missed pull costs the fish.
	const SEvent lost = session.update(54);
	EXPECT_EQ(EventOutcome, lost.Type);
	EXPECT_EQ(OutcomeLost, lost.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
	EXPECT_FALSE(session.isActive());
}

TEST(FishingSession, DrillEarlyClickDuringRestCracksTheLine)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeDrillConfig(), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	ASSERT_EQ(EventDrillPullStarted, session.onAction(ActionStrike, 20).Type);

	// Answer the first pull, then click during the rest (window closed, rest ends 35):
	// yanking on a quiet line strains it.
	ASSERT_EQ(EventNone, session.onAction(ActionStrike, 30).Type);
	const SEvent strain = session.onAction(ActionStrike, 33);
	EXPECT_EQ(EventDrillLineStrain, strain.Type);
	EXPECT_EQ(OutcomeNone, strain.Outcome);
	EXPECT_EQ(0, session.lineHealth());
	EXPECT_EQ(PhaseDrill, session.phase());

	// With no line health left, the next missed window loses the fish.
	const SEvent pull = session.update(45);
	EXPECT_EQ(EventDrillPullStarted, pull.Type);
	const SEvent lost = session.update(59);
	EXPECT_EQ(EventOutcome, lost.Type);
	EXPECT_EQ(OutcomeLost, lost.Outcome);
	EXPECT_EQ(PhaseDone, session.phase());
}

TEST(FishingSession, DrillRecoveryRefillsButNeverPastStartingStamina)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeDrillConfig(3, 1, 2), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	ASSERT_EQ(EventDrillPullStarted, session.onAction(ActionStrike, 20).Type);

	// Answer one pull (3 -> 2, rest ends 35, next pull at 40), then miss that one
	// (2 + 2 recovery, capped at 3).
	ASSERT_EQ(EventNone, session.onAction(ActionStrike, 30).Type);
	ASSERT_EQ(EventDrillPullStarted, session.update(40).Type);
	const SEvent strain = session.update(54);
	EXPECT_EQ(EventDrillLineStrain, strain.Type);
	EXPECT_EQ(3, session.fishStamina());
	EXPECT_EQ(1, session.pullsDone());
}

TEST(FishingSession, DrillExpiryReadsAsLostFish)
{
	// A long enough session that the fight itself never ends.
	CFishingSession session;
	SConfig config = makeDrillConfig(2, 100);
	config.MaxDuration = 40;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	// The drill extends the end cycle (2 * 18 + 1 = 37 from the strike at 20 -> 57 > 40).
	const SEvent start = session.onAction(ActionStrike, 20);
	EXPECT_EQ(EventDrillPullStarted, start.Type);
	EXPECT_EQ(57u, session.endCycle());

	// Answer pulls until the extended session runs out at 57.
	ASSERT_EQ(EventNone, session.onAction(ActionStrike, 30).Type);
	const SEvent pull = session.update(45);
	ASSERT_EQ(EventDrillPullStarted, pull.Type);
	const SEvent expired = session.update(58);
	EXPECT_EQ(EventOutcome, expired.Type);
	EXPECT_EQ(OutcomeExpired, expired.Outcome);
}

TEST(FishingSession, DrillMissedWindowIsNotSpooked)
{
	// The spooked outcome belongs to the bite window only; the drill never reports it.
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeDrillConfig(1, 5), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	ASSERT_EQ(EventDrillPullStarted, session.onAction(ActionStrike, 20).Type);

	const SEvent strain = session.update(34);
	EXPECT_EQ(EventDrillLineStrain, strain.Type);
	EXPECT_NE(OutcomeSpooked, strain.Outcome);
	EXPECT_EQ(4, session.lineHealth());
}

TEST(FishingSession, DrillFightWearDefaultsToZeroAndIsCarriedByConfig)
{
	// Stage-1 default config and a drill config without wear both keep the rod untouched.
	SConfig plain;
	EXPECT_EQ(0.0f, plain.FightWear);

	SConfig config = makeDrillConfig();
	CFishingSession noWear;
	ASSERT_TRUE(noWear.begin(config, 0, 10));
	EXPECT_EQ(0.0f, noWear.fightWear());

	config.FightWear = 0.25f;
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	EXPECT_EQ(0.25f, session.fightWear());
}

TEST(FishingSession, WeakFishFlagMarksOnlyTheLastPull)
{
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeDrillConfig(3), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);

	// First pull of three: not tired yet.
	ASSERT_EQ(EventDrillPullStarted, session.onAction(ActionStrike, 20).Type);
	EXPECT_FALSE(session.weakFish());
	ASSERT_EQ(EventNone, session.onAction(ActionStrike, 30).Type);

	// Second pull: one more is still needed after it, so the prompt stays the plain pull.
	ASSERT_EQ(EventDrillPullStarted, session.update(40).Type);
	EXPECT_FALSE(session.weakFish());
	ASSERT_EQ(EventNone, session.onAction(ActionStrike, 50).Type);

	// Third pull: last stamina step, the flag is up while this window is open.
	const SEvent last = session.update(60);
	ASSERT_EQ(EventDrillPullStarted, last.Type);
	EXPECT_TRUE(session.weakFish());
	EXPECT_EQ(1, session.fishStamina());
	EXPECT_EQ(OutcomeLanded, session.onAction(ActionStrike, 65).Outcome);
}

TEST(FishingBiteModifiers, LookupModifierFactorHandlesKeysFactorsAndJunk)
{
	// Missing key, empty list, entry without a factor, entry without a separator: no modifier.
	EXPECT_EQ(1.0f, lookupModifierFactor("", "winter"));
	EXPECT_EQ(1.0f, lookupModifierFactor("winter:0.5;summer:1.5", "spring"));
	EXPECT_EQ(1.0f, lookupModifierFactor("winter:", "winter"));
	EXPECT_EQ(1.0f, lookupModifierFactor("garbage;winter", "winter"));

	// Hits match case-insensitively and tolerate spaces around key and factor.
	EXPECT_EQ(0.5f, lookupModifierFactor("Winter:0.5", "winter"));
	EXPECT_EQ(0.5f, lookupModifierFactor(" winter : 0.5 ; summer:2 ", "WINTER"));

	// Negative factors clamp to 0; a factor above 1 is a valid multiplier.
	EXPECT_EQ(0.0f, lookupModifierFactor("winter:-2", "winter"));
	EXPECT_EQ(2.0f, lookupModifierFactor("it_fishing_bait:2", "it_fishing_bait"));
}

TEST(FishingBiteModifiers, LookupSheetModifierFactorAcceptsAllThreeKeySpellings)
{
	// The server asks with the registry name including the extension, so a bare name written in
	// the CVar must still hit the bait, and so must the numeric id from the shard's id table.
	const uint32 sheetId = 8932654;
	const char *const sheetName = "it_fishing_bait.sitem";
	EXPECT_EQ(1.2f, lookupSheetModifierFactor("it_fishing_bait:1.2", sheetName, sheetId));
	EXPECT_EQ(1.2f, lookupSheetModifierFactor("it_fishing_bait.sitem:1.2", sheetName, sheetId));
	EXPECT_EQ(1.2f, lookupSheetModifierFactor("8932654:1.2", sheetName, sheetId));
	EXPECT_EQ(1.2f, lookupSheetModifierFactor(" IT_FISHING_BAIT : 1.2 ", sheetName, sheetId));

	// The numeric id wins over a conflicting name entry, and a bait that is not listed is unmodified.
	EXPECT_EQ(3.0f, lookupSheetModifierFactor("it_fishing_bait:1.2;8932654:3", sheetName, sheetId));
	EXPECT_EQ(1.0f, lookupSheetModifierFactor("it_other_bait:1.2", sheetName, sheetId));
	EXPECT_EQ(1.0f, lookupSheetModifierFactor("", sheetName, sheetId));

	// Other stage-4 keys (seasons, day cycles, weathers) are not sheet lookups: plain key match.
	EXPECT_EQ(0.5f, lookupModifierFactor("winter:0.5", "winter"));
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

TEST(FishingBiteModifiers, BaitQualityFactorIsNeutralAtZeroAndScalesToTheBonus)
{
	// No bonus, no bait quality or a negative bonus leaves the bite chance untouched.
	EXPECT_FLOAT_EQ(1.0f, baitQualityFactor(0, 0.2f));
	EXPECT_FLOAT_EQ(1.0f, baitQualityFactor(250, 0.0f));
	EXPECT_FLOAT_EQ(1.0f, baitQualityFactor(250, -1.0f));

	// The factor grows linearly with quality up to the 250 cap: full quality adds the full bonus.
	EXPECT_FLOAT_EQ(1.1f, baitQualityFactor(125, 0.2f));
	EXPECT_FLOAT_EQ(1.2f, baitQualityFactor(250, 0.2f));
	EXPECT_FLOAT_EQ(1.2f, baitQualityFactor(400, 0.2f));
}

// mp family ids of the FishingBaitFamilies default, from the leveldesign type file
// DFN/game_elem/_item/item_mp_family.typ (label -> packed value).
static const char *const DefaultBaitFamilies = "246;247;248;249;259;261;262;263-276";

TEST(FishingBaitAllowlist, DefaultListAcceptsForagedAndHuntedMaterialOnly)
{
	// Mushroom, insect larva (the family of it_fishing_bait), cereal, wild berry, fruit and meat cuts.
	EXPECT_TRUE(mpFamilyAllowed(DefaultBaitFamilies, 246)); // Small Mushroom
	EXPECT_TRUE(mpFamilyAllowed(DefaultBaitFamilies, 247)); // Large Mushroom
	EXPECT_TRUE(mpFamilyAllowed(DefaultBaitFamilies, 248)); // Living Insect Larva
	EXPECT_TRUE(mpFamilyAllowed(DefaultBaitFamilies, 249)); // Fresh Cereal
	EXPECT_TRUE(mpFamilyAllowed(DefaultBaitFamilies, 259)); // Fresh Wild Berry
	EXPECT_TRUE(mpFamilyAllowed(DefaultBaitFamilies, 261)); // Small Fruit
	EXPECT_TRUE(mpFamilyAllowed(DefaultBaitFamilies, 262)); // Large Fruit
	EXPECT_TRUE(mpFamilyAllowed(DefaultBaitFamilies, 263)); // Mektoub Meat
	EXPECT_TRUE(mpFamilyAllowed(DefaultBaitFamilies, 276)); // Timari Meat

	// Craft material is not bait: wood, bark, amber, fiber, and the dried or dead MP variants.
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 1)); // Abhaya Wood
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 14)); // Beckers Bark
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 13)); // Batoo Amber
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 6)); // Anete Fiber
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 250)); // Dried Cereal
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 251)); // Dead Insect Larva
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 260)); // Dried Wild Berry
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 252)); // Small Egg
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 254)); // Fresh Honey

	// Blood stays out (chum base later), and the unknown family 0 can never match.
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 287)); // Mektoub Blood
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 294)); // Cray Blood
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 0)); // RM_FAMILY::Unknown
}

TEST(FishingBaitAllowlist, ParsingStaysFailClosedOnJunkAndEmptyLists)
{
	// An empty allowlist accepts nothing: there is no default that opens every raw material.
	EXPECT_FALSE(mpFamilyAllowed("", 248));
	EXPECT_FALSE(mpFamilyAllowed(";;  ;", 248));

	// Names are not ids, and a partial or inverted range matches nothing.
	EXPECT_FALSE(mpFamilyAllowed("Small Mushroom", 246));
	EXPECT_FALSE(mpFamilyAllowed("246-;248-", 248));
	EXPECT_FALSE(mpFamilyAllowed("248-", 248));
	EXPECT_FALSE(mpFamilyAllowed("-248", 248));
	EXPECT_FALSE(mpFamilyAllowed("263-276-283", 270));
	EXPECT_FALSE(mpFamilyAllowed("276-263", 270));

	// Spaces, an inclusive single id range and a junk entry next to a good one all work.
	EXPECT_TRUE(mpFamilyAllowed(" 248 ; junk; 263-276 ", 270));
	EXPECT_TRUE(mpFamilyAllowed("248-248", 248));

	// A shard can widen the list, for example to the flesh families 277-283.
	EXPECT_FALSE(mpFamilyAllowed(DefaultBaitFamilies, 281)); // Kipee Flesh
	EXPECT_TRUE(mpFamilyAllowed("263-283", 281));

	// Bait quality keeps working on an allowed family: the allowlist does not touch the bonus.
	EXPECT_FLOAT_EQ(1.2f, baitQualityFactor(250, 0.2f));
	EXPECT_TRUE(mpFamilyAllowed(DefaultBaitFamilies, 248));
}

// FI-56: config for the Run/Rest action-stanza drill. Progress starts at FightPulls * 10.
static SConfig makeActionDrillConfig(sint32 pulls = 2, sint32 maxMissed = 1, sint32 recovery = 0)
{
	SConfig config = makeDrillConfig(pulls, maxMissed, recovery);
	config.DrillStanzas = true;
	return config;
}

// FI-73: tension drill config with a fixed dart seed. Seed 0 buckets to DartShore, seed 1664525u to DartSea.
static SConfig makeTensionDrillConfig(uint32 seed = 0u)
{
	SConfig config = makeDrillConfig(3, 8, 0);
	config.DrillStanzas = true;
	config.FightDartSeed = seed;
	return config;
}

TEST(FishingActionStanzas, StrikeGradeScalesWindowAndAddsQuality)
{
	{
		// Hard strike: window x0.65 of 15 ticks = 10 ticks; bite at 10 -> accepted through 23.
		SConfig config = makeConfig();
		config.DrillStanzas = true;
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
		config.DrillStanzas = true;
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		SActionParams hard;
		hard.StrikeWindowFactor = 0.65f;
		hard.StrikeQuality = 30;
		// FI-73: an accepted strike opens the tension drill (DrillStanzas), it does not land at once.
		EXPECT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, hard, 23).Type);
		EXPECT_EQ(PhaseDrill, session.phase());
		EXPECT_EQ(30, session.strikeQualityBonus());
	}
	{
		// Easy strike: window x1.5 of 15 = 23 ticks; the update timeout waits for it.
		SConfig config = makeConfig();
		config.DrillStanzas = true;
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
		config.DrillStanzas = true;
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		ASSERT_EQ(EventBiteStarted, session.update(10).Type);
		const SEvent spooked = session.update(37);
		EXPECT_EQ(EventOutcome, spooked.Type);
		EXPECT_EQ(OutcomeSpooked, spooked.Outcome);
	}
}

// FI-73 / FI-90 tension drill: Reel and Give start a short stroke bar whose tension step applies
// at the bar end; drift is switched off in these tests so only the strokes move the bar.

TEST(FishingActionStanzas, TensionDrillStrokeLockAppliesStepAtBarEnd)
{
	SConfig config = makeActionDrillConfig(1, 2, 0);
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
	EXPECT_TRUE(session.usesActionStanzas());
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

	// Steps clamp to 1..25 before touching the tension (untrusted impulse values).
	reel.ReelProgress = 100;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, reel, 53).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(68).Type);
	EXPECT_FLOAT_EQ(60.0f, session.tension()); // 35 + 25
	give.GiveProgress = -5;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionGive, give, 69).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(84).Type);
	EXPECT_FLOAT_EQ(59.0f, session.tension()); // 60 - 1

	// FI-90 static green band while not tired: 35..65; tension near 90 warns about the snap.
	float lo = 0.0f;
	float hi = 0.0f;
	session.greenBand(lo, hi);
	EXPECT_FLOAT_EQ(35.0f, lo);
	EXPECT_FLOAT_EQ(65.0f, hi);
	EXPECT_FALSE(session.snapWarning());
	reel.ReelProgress = 25;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, reel, 85).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(100).Type); // 59 -> 84
	reel.ReelProgress = 6;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, reel, 101).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(116).Type); // 84 -> 90
	EXPECT_TRUE(session.snapWarning());
	EXPECT_EQ(PhaseDrill, session.phase()); // the snap only fires at the snap tension itself
}

// FI-122: a drill click at exactly the bar-end tick, before update() has run, resolves the due
// stroke first (its step, autocatch or loss applies); the click itself starts nothing and the
// pending stroke is never overwritten.
TEST(FishingActionStanzas, StrokeClickAtExactBarEndResolvesPendingStrokeFirst)
{
	SConfig config = makeActionDrillConfig(1, 2, 0);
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
	SConfig tiredCfg = makeActionDrillConfig(1, 2, 0);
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
	SConfig config = makeActionDrillConfig(1, 2, 0);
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
	SConfig config = makeActionDrillConfig(1, 2, 0);
	config.DrillRunRate = 0.0f;
	config.DrillSulkRate = 0.0f;
	config.DrillDartTicks = 1000;
	config.DrillTiredRate = 10.0f; // 1 tiredness per tick
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	SActionParams params;
	ASSERT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, params, 20).Type);

	// Inside the static band the fish tires; outside it (tension 75) it freezes.
	EXPECT_EQ(EventNone, session.update(70).Type); // 50 ticks: tiredness 50
	EXPECT_FLOAT_EQ(50.0f, session.tiredness());
	SActionParams reel;
	reel.ReelProgress = 25;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionReel, reel, 71).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(86).Type); // tension 75, outside 35..65
	EXPECT_EQ(EventNone, session.update(91).Type);
	EXPECT_FLOAT_EQ(50.0f, session.tiredness());

	// Back inside the band the fish tires to the threshold and reports it once. The FI-90 band
	// is static until tired, then the whole bar.
	SActionParams give;
	give.GiveProgress = 25;
	EXPECT_EQ(EventDrillStrokeStarted, session.onAction(ActionGive, give, 92).Type);
	EXPECT_EQ(EventDrillStrokeCompleted, session.update(107).Type); // tension 50
	const SEvent tired = session.update(157); // 66 more ticks inside the band: tiredness 100
	EXPECT_EQ(EventDrillTiredReached, tired.Type);
	EXPECT_TRUE(session.tiredEnough());
	EXPECT_TRUE(session.weakFish());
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
	SConfig config = makeActionDrillConfig(1, 2, 0);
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
	SConfig config = makeActionDrillConfig(1, 2, 0);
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

	// No limit: the snapshot reports the field maximum 6000; outside the drill it reports 0.
	SConfig unlimited = config;
	unlimited.DrillTimeLimitTicks = 0;
	CFishingSession idle;
	ASSERT_TRUE(idle.begin(unlimited, 0, 10));
	EXPECT_EQ((uint16)0, idle.drillTimeLeftDs(5)); // waiting: no drill yet
	ASSERT_EQ(EventBiteStarted, idle.update(10).Type);
	ASSERT_EQ(EventDrillDartChanged, idle.onAction(ActionStrike, params, 20).Type);
	EXPECT_EQ((uint16)6000, idle.drillTimeLeftDs(25));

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
	SConfig config = makeActionDrillConfig(1, 2, 0);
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
	EXPECT_TRUE(isNominalAction(ActionStrike, PhaseBite, true));
	EXPECT_EQ(15, actionStaminaCost(params, ActionStrike, PhaseBite, true));
	EXPECT_EQ(15, actionStaminaCost(params, ActionGive, PhaseDrill, true));
	EXPECT_EQ(15, actionStaminaCost(params, ActionReel, PhaseDrill, true));
	EXPECT_EQ(0, actionStaminaCost(params, ActionStrike, PhaseDrill, true));
	EXPECT_EQ(0, actionStaminaCost(params, ActionGive, PhaseBite, true));

	EXPECT_TRUE(isNominalAction(ActionReel, PhaseWaiting, true));
	EXPECT_EQ(0, actionStaminaCost(params, ActionReel, PhaseWaiting, true));

	// A negative cost never turns into stamina gain; the phrase clamps it to 0 in build().
	params.StaminaCost = -5;
	EXPECT_EQ(0, actionStaminaCost(params, ActionStrike, PhaseBite, true));

	// Legacy root-only drill expects Strike, not Give/Reel.
	params.StaminaCost = 15;
	EXPECT_TRUE(isNominalAction(ActionStrike, PhaseDrill, false));
	EXPECT_EQ(15, actionStaminaCost(params, ActionStrike, PhaseDrill, false));
	EXPECT_EQ(0, actionStaminaCost(params, ActionGive, PhaseDrill, false));

	// The running phrase receives the clicked cost through a copy of the action params.
	params.StaminaCost = 30;
	const SActionParams carried = params;
	EXPECT_EQ(30, carried.StaminaCost);
}

TEST(FishingActionStanzas, ReelInWaitingCancelsWithoutProgress)
{
	SConfig config = makeConfig();
	config.DrillStanzas = true;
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
	config.DrillStanzas = true;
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
	inputs.BaitBias = 10;
	inputs.BandMin = 51;
	inputs.BandMax = 100;
	inputs.RodQuality = 0;
	EXPECT_EQ((uint16)90, catchQualityForEntry(inputs, 0)); // entry level 0 uses SkillValue
	EXPECT_EQ((uint16)90, catchQualityForEntry(inputs, 30));
	EXPECT_EQ((uint16)100, catchQualityForEntry(inputs, 80)); // band max clamps 140
	inputs.RodQuality = 80;
	EXPECT_EQ((uint16)80, catchQualityForEntry(inputs, 0)); // rod quality cap
}

TEST(FishingBagRoom, StackAcceptsOnlySameQualityWithCapacity)
{
	EXPECT_EQ((uint32)4, catchStackRoom(75, 75, 95, 99)); // exact quality stack has room
	EXPECT_EQ((uint32)0, catchStackRoom(75, 50, 10, 99)); // wrong quality has no room
	EXPECT_EQ((uint32)0, catchStackRoom(75, 75, 99, 99)); // full stack has no room
	EXPECT_EQ((uint32)0, catchStackRoom(-1, 75, 10, 99)); // unknown quality never matches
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

TEST(FishingActionStanzas, FightBudgetCoversLegacyAndTensionDrill)
{
	SConfig legacy = makeDrillConfig(2); // window 10 + slack 3 + rest 5 = 18 per step
	EXPECT_FALSE(legacy.DrillStanzas);
	EXPECT_EQ(36u, fightBudgetTicks(legacy));

	// FI-73 tension drill worst case: 250 ticks to tire (100 at rate 4) + 2 dart turns + grace + 1.
	SConfig action = makeActionDrillConfig(2);
	EXPECT_TRUE(action.DrillStanzas);
	EXPECT_EQ(296u, fightBudgetTicks(action));

	SConfig huge = action;
	huge.DrillTiredEnough = 1000000000.0f;
	huge.DrillDartTicks = 100000000;
	EXPECT_EQ(2000000000u, fightBudgetTicks(huge)); // saturates instead of wrapping
}

TEST(FishingActionStanzas, FightBarEstimatesLegacyPullsOnly)
{
	// FI-71 legacy path unchanged: one click per remaining pull near the window midpoint.
	// FI-90: the tension drill arms a short bar per stroke instead of estimating a fight bar,
	// so it has no estimate anymore (drillFightBarEstimateTicks was retired).
	SConfig legacy = makeDrillConfig(2);
	EXPECT_EQ(20u, fightBarEstimateTicks(legacy, 2));
	EXPECT_EQ(0u, fightBarEstimateTicks(legacy, 0));
	EXPECT_EQ(0u, fightBarEstimateTicks(legacy, -1));

	// A hopeless request clamps to the worst-case budget instead of promising more.
	EXPECT_EQ(36u, fightBarEstimateTicks(legacy, 1000000));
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
	// Waiting: Give/Chum/Hold are ignored; Strike spooks.
	{
		SConfig config = makeConfig();
		config.DrillStanzas = true;
		CFishingSession session;
		ASSERT_TRUE(session.begin(config, 0, 10));
		EXPECT_EQ(EventNone, session.onAction(ActionGive, params, 2).Type);
		EXPECT_EQ(EventNone, session.onAction(ActionChum, params, 3).Type);
		EXPECT_EQ(EventNone, session.onAction(ActionHold, params, 4).Type);
		EXPECT_EQ(PhaseWaiting, session.phase());
		const SEvent spook = session.onAction(ActionStrike, params, 5);
		EXPECT_EQ(EventStrikeResult, spook.Type);
		EXPECT_EQ(OutcomeSpooked, spook.Outcome);
	}
	// Bite: a wrong stanza spooks.
	{
		SConfig config = makeConfig();
		config.DrillStanzas = true;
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
		ASSERT_TRUE(session.begin(makeActionDrillConfig(2, 2, 0), 0, 10));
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

TEST(FishingActionStanzas, LegacyConfigStillUsesReClickPulls)
{
	// Default config (DrillStanzas false): Give/Reel stay ignored and Strike pulls still land.
	CFishingSession session;
	ASSERT_TRUE(session.begin(makeDrillConfig(1, 1, 0), 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	ASSERT_EQ(EventDrillPullStarted, session.onAction(ActionStrike, 20).Type);
	EXPECT_EQ(EventNone, session.onAction(ActionGive, 25).Type);
	EXPECT_EQ(EventNone, session.onAction(ActionReel, 25).Type);
	EXPECT_EQ(1, session.fishStamina());
	EXPECT_EQ(OutcomeLanded, session.onAction(ActionStrike, 30).Outcome);
}

// FI-58: cast methods from the BFIA root index and their method profiles.
TEST(FishingMethods, RootIndexSelectsMethodAndInvalidFallsBackToFloat)
{
	EXPECT_EQ(MethodFloat, methodFromRootIndex(1));
	EXPECT_EQ(MethodBottom, methodFromRootIndex(2));
	EXPECT_EQ(MethodLure, methodFromRootIndex(3));
	EXPECT_EQ(MethodFloat, methodFromRootIndex(0));
	EXPECT_EQ(MethodFloat, methodFromRootIndex(4));
	EXPECT_EQ(MethodFloat, methodFromRootIndex(255));
}

TEST(FishingMethods, DefaultProfilesKeepFloatNeutral)
{
	const SMethodProfile floatProfile = defaultMethodProfile(MethodFloat);
	EXPECT_FLOAT_EQ(1.0f, floatProfile.FocusDrainFactor);
	EXPECT_FLOAT_EQ(1.0f, floatProfile.BiteDelayFactor);
	EXPECT_FLOAT_EQ(1.0f, floatProfile.WindowFactor);
	EXPECT_FLOAT_EQ(1.0f, floatProfile.ProgressFactor);
	EXPECT_EQ(0, floatProfile.QualityBias);

	const SMethodProfile bottom = defaultMethodProfile(MethodBottom);
	EXPECT_FLOAT_EQ(1.25f, bottom.FocusDrainFactor);
	EXPECT_FLOAT_EQ(1.3f, bottom.BiteDelayFactor);
	EXPECT_FLOAT_EQ(0.85f, bottom.WindowFactor);
	EXPECT_FLOAT_EQ(1.25f, bottom.ProgressFactor);
	EXPECT_EQ(15, bottom.QualityBias);

	const SMethodProfile lure = defaultMethodProfile(MethodLure);
	EXPECT_FLOAT_EQ(1.5f, lure.FocusDrainFactor);
	EXPECT_FLOAT_EQ(0.7f, lure.BiteDelayFactor);
	EXPECT_FLOAT_EQ(0.75f, lure.WindowFactor);
	EXPECT_FLOAT_EQ(1.15f, lure.ProgressFactor);
	EXPECT_EQ(0, lure.QualityBias);

	// An empty list keeps the built-in defaults; Float stays neutral.
	const SMethodProfile emptyFloat = lookupMethodProfile("", MethodFloat);
	EXPECT_FLOAT_EQ(1.0f, emptyFloat.FocusDrainFactor);
	EXPECT_FLOAT_EQ(1.0f, emptyFloat.BiteDelayFactor);
	EXPECT_FLOAT_EQ(1.0f, emptyFloat.WindowFactor);
	EXPECT_FLOAT_EQ(1.0f, emptyFloat.ProgressFactor);
	EXPECT_EQ(0, emptyFloat.QualityBias);
	EXPECT_FLOAT_EQ(1.25f, lookupMethodProfile("", MethodBottom).FocusDrainFactor);
}

TEST(FishingMethods, ProfileListParsesCaseWhitespaceNumericKeysAndSkipsMalformed)
{
	const SMethodProfile numeric = lookupMethodProfile(" 2 : 1.1 : 1.2 : 1.3 : 1.4 : 5 ", MethodBottom);
	EXPECT_FLOAT_EQ(1.1f, numeric.FocusDrainFactor);
	EXPECT_FLOAT_EQ(1.2f, numeric.BiteDelayFactor);
	EXPECT_FLOAT_EQ(1.3f, numeric.WindowFactor);
	EXPECT_FLOAT_EQ(1.4f, numeric.ProgressFactor);
	EXPECT_EQ(5, numeric.QualityBias);

	// Case-insensitive names; a malformed entry is skipped and a later valid entry applies.
	const SMethodProfile good = lookupMethodProfile(
	    "bottom:1.25:1.3:0.85:1.25:15x; junk; BOTTOM : 2.0 : 0.5 : 1.5 : 0.5 : -50", MethodBottom);
	EXPECT_FLOAT_EQ(2.0f, good.FocusDrainFactor);
	EXPECT_FLOAT_EQ(0.5f, good.BiteDelayFactor);
	EXPECT_FLOAT_EQ(1.5f, good.WindowFactor);
	EXPECT_FLOAT_EQ(0.5f, good.ProgressFactor);
	EXPECT_EQ(-50, good.QualityBias);

	// Unknown methods, missing fields and non-numeric values leave the default untouched.
	EXPECT_FLOAT_EQ(1.0f, lookupMethodProfile("bogus:2:2:2:2:10", MethodFloat).FocusDrainFactor);
	EXPECT_FLOAT_EQ(1.0f, lookupMethodProfile("float:2:2", MethodFloat).FocusDrainFactor);
	EXPECT_FLOAT_EQ(1.0f, lookupMethodProfile("float:abc:1:1:1:0", MethodFloat).FocusDrainFactor);
	EXPECT_FLOAT_EQ(1.25f, lookupMethodProfile("lure:2:2:2:2:10", MethodBottom).FocusDrainFactor);
	EXPECT_EQ(15, lookupMethodProfile("lure:2:2:2:2:10", MethodBottom).QualityBias);
}

TEST(FishingMethods, ProfileValuesAreClamped)
{
	const SMethodProfile clamped = lookupMethodProfile("float:99:0.0:99:-5:999", MethodFloat);
	EXPECT_FLOAT_EQ(10.0f, clamped.FocusDrainFactor);
	EXPECT_FLOAT_EQ(0.1f, clamped.BiteDelayFactor);
	EXPECT_FLOAT_EQ(4.0f, clamped.WindowFactor);
	EXPECT_FLOAT_EQ(0.25f, clamped.ProgressFactor);
	EXPECT_EQ(250, clamped.QualityBias);

	const SMethodProfile low = lookupMethodProfile("float:-1:99:0.01:99:-999", MethodFloat);
	EXPECT_FLOAT_EQ(0.1f, low.FocusDrainFactor);
	EXPECT_FLOAT_EQ(10.0f, low.BiteDelayFactor);
	EXPECT_FLOAT_EQ(0.25f, low.WindowFactor);
	EXPECT_FLOAT_EQ(4.0f, low.ProgressFactor);
	EXPECT_EQ(-250, low.QualityBias);
}

TEST(FishingMethods, FocusDrainFactorScalesWaitingDrain)
{
	const SMethodProfile floatProfile = defaultMethodProfile(MethodFloat);
	const SMethodProfile bottom = defaultMethodProfile(MethodBottom);
	const SMethodProfile lure = defaultMethodProfile(MethodLure);
	// 40 focus over 8 s: 4 s (40 ticks) drains 20 / 25 / 30 by method factor.
	EXPECT_EQ(20, focusDrainForTicks(40, floatProfile.FocusDrainFactor, 8.0f, 40));
	EXPECT_EQ(25, focusDrainForTicks(40, bottom.FocusDrainFactor, 8.0f, 40));
	EXPECT_EQ(30, focusDrainForTicks(40, lure.FocusDrainFactor, 8.0f, 40));
}

TEST(FishingMethods, DelayWindowAndProgressFactorsScaleSafely)
{
	const SMethodProfile floatProfile = defaultMethodProfile(MethodFloat);
	const SMethodProfile bottom = defaultMethodProfile(MethodBottom);
	const SMethodProfile lure = defaultMethodProfile(MethodLure);

	EXPECT_EQ((TGameCycle)80, scaleByMethodFactor(80, floatProfile.BiteDelayFactor));
	EXPECT_EQ((TGameCycle)104, scaleByMethodFactor(80, bottom.BiteDelayFactor)); // 80 * 1.3
	EXPECT_EQ((TGameCycle)56, scaleByMethodFactor(80, lure.BiteDelayFactor)); // 80 * 0.7

	EXPECT_EQ((TGameCycle)15, scaleByMethodFactor(15, floatProfile.WindowFactor));
	EXPECT_EQ((TGameCycle)13, scaleByMethodFactor(15, bottom.WindowFactor)); // 12.75 rounds to 13
	EXPECT_EQ((TGameCycle)11, scaleByMethodFactor(15, lure.WindowFactor)); // 11.25 rounds to 11
	EXPECT_EQ((TGameCycle)0, scaleByMethodFactor(0, 2.0f));
	EXPECT_EQ((TGameCycle)1000000, scaleByMethodFactor(1000000, 2.0f));
	EXPECT_EQ((TGameCycle)15, scaleByMethodFactor(15, 0.0f)); // neutral fallback
	EXPECT_EQ((TGameCycle)15, scaleByMethodFactor(15, std::numeric_limits<float>::quiet_NaN()));

	// FI-73: the drill step travels in the Reel/Give impulse, so ProgressFactor only has to
	// survive parsing; the CVar profile clamps it to 0.25..4 like the other factors.
	const SMethodProfile parsed = lookupMethodProfile("2:1:1:1:99:0", MethodBottom);
	EXPECT_FLOAT_EQ(4.0f, parsed.ProgressFactor); // clamped to the ceiling
	const SMethodProfile tiny = lookupMethodProfile("2:1:1:1:0.01:0", MethodBottom);
	EXPECT_FLOAT_EQ(0.25f, tiny.ProgressFactor); // clamped to the floor
	const SMethodProfile neutral = lookupMethodProfile("2:1:1:1:0:0", MethodBottom);
	EXPECT_FLOAT_EQ(0.25f, neutral.ProgressFactor); // 0 parses to the floor, not a crash
}

TEST(FishingMethods, TensionDrillBudgetFollowsTiredRateAndStartsMidBar)
{
	// FI-73: the worst case scales with the tiring rate, and the drill opens at the start tension.
	SConfig config = makeActionDrillConfig(2);
	config.DrillTiredRate = 8.0f; // 100 tiredness at rate 8 -> 125 ticks + 2 dart turns + grace + 1
	EXPECT_EQ(171u, fightBudgetTicks(config));

	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	ASSERT_EQ(EventBiteStarted, session.update(10).Type);
	SActionParams params;
	ASSERT_EQ(EventDrillDartChanged, session.onAction(ActionStrike, params, 20).Type);
	EXPECT_FLOAT_EQ(50.0f, session.tension());
	EXPECT_FLOAT_EQ(0.0f, session.tiredness());

	// An out-of-range start tension clamps into the bar instead of leaking into the drill.
	SConfig broken = makeActionDrillConfig(2);
	broken.DrillTensionStart = 100000.0f;
	CFishingSession clamped;
	ASSERT_TRUE(clamped.begin(broken, 0, 10));
	ASSERT_EQ(EventBiteStarted, clamped.update(10).Type);
	ASSERT_EQ(EventDrillDartChanged, clamped.onAction(ActionStrike, params, 20).Type);
	EXPECT_FLOAT_EQ(100.0f, clamped.tension());
}

TEST(FishingMethods, QualityBiasIsAdditiveBeforeBandClampAndRodCap)
{
	const SMethodProfile bottom = defaultMethodProfile(MethodBottom);
	// Natural 50 + method bias 15 = 65 inside band 51..100.
	EXPECT_EQ((uint16)65, applyBandQuality(50, 0 + bottom.QualityBias, 51, 100, 0));
	// The band still clamps the biased value; the rod cap still caps it.
	EXPECT_EQ((uint16)100, applyBandQuality(95, bottom.QualityBias, 51, 100, 0));
	EXPECT_EQ((uint16)70, applyBandQuality(90, bottom.QualityBias, 51, 100, 70));
	// Float bias 0 reproduces the old neutral quality.
	const SMethodProfile floatProfile = defaultMethodProfile(MethodFloat);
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

TEST(FishingBaitQualityBias, ZeroBonusAndEmptyBaitAreNeutral)
{
	// FI-63: bonus 0 (the CVar default) keeps the shipped quality path identical.
	EXPECT_EQ(0, baitQualityBias(250, 0.0f));
	EXPECT_EQ(0, baitQualityBias(250, -1.0f));
	// An empty left hand (quality 0) adds nothing even with a bonus set.
	EXPECT_EQ(0, baitQualityBias(0, 25.0f));
}

TEST(FishingBaitQualityBias, BiasScalesWithBaitQuality)
{
	EXPECT_EQ(13, baitQualityBias(125, 25.0f)); // 25 * 125 / 250 = 12.5 rounds to 13
	EXPECT_EQ(25, baitQualityBias(250, 25.0f));
	// A quality above the game range is capped, like baitQualityFactor caps it.
	EXPECT_EQ(25, baitQualityBias(400, 25.0f));
}

TEST(FishingBaitQualityBias, BiasRaisesTheBandOnTheMethodRoute)
{
	// The phrase adds the bias to the strike grade bonus and the method bias before band and cap.
	EXPECT_EQ((uint16)75, applyBandQuality(50, 0 + baitQualityBias(250, 25.0f), 51, 100, 0));
	EXPECT_EQ((uint16)70, applyBandQuality(50, 0 + baitQualityBias(250, 25.0f), 51, 100, 70));
	// Below the band min the bias cannot lift the fish out of the cast band.
	EXPECT_EQ((uint16)51, applyBandQuality(1, 0 + baitQualityBias(250, 25.0f), 51, 100, 0));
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

// FI-123: the FishingFightProfiles entry parser keeps the shipped 5 fields and gains the optional
// 6th field weightGrams (grams), so an old cfg string still parses.
TEST(FishingFightProfileEntries, ShippedFiveFieldEntryStillParses)
{
	SFightProfileEntry entry;
	ASSERT_TRUE(parseFightProfileEntry("it_fishing_marro.sitem:2:1.5:1:7.0", entry));
	EXPECT_EQ("it_fishing_marro.sitem", entry.Sheet);
	EXPECT_EQ(2, entry.Pulls);
	EXPECT_EQ((TGameCycle)15, entry.Window); // 1.5 s at 10 ticks per second
	EXPECT_EQ(1, entry.MaxMissed);
	EXPECT_EQ(7.0f, entry.XpFactor);
	// No weight field: no size source, the title stays small like before FI-123.
	EXPECT_EQ(0u, entry.WeightGrams);
	EXPECT_EQ(0, fishTitleClass(entry.WeightGrams, entry.Window));
}

TEST(FishingFightProfileEntries, WeightFieldGivesTheTitleSizeSource)
{
	SFightProfileEntry entry;
	ASSERT_TRUE(parseFightProfileEntry(" it_fishing_marro.sitem:2:0.8:1:7.0:900 ", entry));
	EXPECT_EQ("it_fishing_marro.sitem", entry.Sheet);
	EXPECT_EQ((TGameCycle)8, entry.Window); // 0.8 s: the agile band
	EXPECT_EQ(900u, entry.WeightGrams);
	// The class a DRILL/LANDED title reports for this species: big x agile.
	EXPECT_EQ(8, fishTitleClass(entry.WeightGrams, entry.Window));
}

TEST(FishingFightProfileEntries, FieldsClampToTheCVarBounds)
{
	SFightProfileEntry entry;
	ASSERT_TRUE(parseFightProfileEntry("it_fishing_skorvax.sitem:900:-3:1000:2000:900000", entry));
	EXPECT_EQ(100, entry.Pulls);
	EXPECT_EQ((TGameCycle)0, entry.Window); // a non-positive window is 0 ticks
	EXPECT_EQ(100, entry.MaxMissed);
	EXPECT_EQ(1000.0f, entry.XpFactor);
	EXPECT_EQ(100000u, entry.WeightGrams);
	// A non-numeric field reads as the lower bound, like the phrase clamp helpers do.
	ASSERT_TRUE(parseFightProfileEntry("it_fishing_skorvax.sitem:x:1.5:y:5.0:abc", entry));
	EXPECT_EQ(0, entry.Pulls);
	EXPECT_EQ((TGameCycle)15, entry.Window);
	EXPECT_EQ(0, entry.MaxMissed);
	EXPECT_EQ(5.0f, entry.XpFactor);
	EXPECT_EQ(0u, entry.WeightGrams);
}

TEST(FishingFightProfileEntries, MalformedEntriesAreRefused)
{
	SFightProfileEntry entry;
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:2:1.5:1", entry));         // too few fields
	EXPECT_FALSE(parseFightProfileEntry("it_fishing_skorvax.sitem:2:1.5:1:7.0:120:9", entry)); // too many fields
	EXPECT_FALSE(parseFightProfileEntry(":2:1.5:1:7.0", entry));                             // blank sheet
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

// Mirrors the FishingChumFamilies CVar default: the bait families plus the blood families of
// item_mp_family.typ - herbivore blood 287-294 (Mektoub..Cray), predator blood 433-452 (Timari..Yetin).
static const char *const DefaultChumFamilies = "246;247;248;249;259;261;262;263-276;287-294;433-452";

TEST(FishingChumAllowlist, DefaultListAcceptsBaitFamiliesAndBloodOnly)
{
	// The bait families are chum as well.
	EXPECT_TRUE(mpFamilyAllowed(DefaultChumFamilies, 248)); // Living Insect Larva
	EXPECT_TRUE(mpFamilyAllowed(DefaultChumFamilies, 263)); // Mektoub Meat
	EXPECT_TRUE(mpFamilyAllowed(DefaultChumFamilies, 276)); // Timari Meat
	// Blood families of item_mp_family.typ.
	EXPECT_TRUE(mpFamilyAllowed(DefaultChumFamilies, 287)); // Mektoub Blood
	EXPECT_TRUE(mpFamilyAllowed(DefaultChumFamilies, 294)); // Cray Blood
	EXPECT_TRUE(mpFamilyAllowed(DefaultChumFamilies, 433)); // Timari Blood
	EXPECT_TRUE(mpFamilyAllowed(DefaultChumFamilies, 452)); // Yetin Blood
	// Neighbours outside the ranges stay refused (fail closed).
	EXPECT_FALSE(mpFamilyAllowed(DefaultChumFamilies, 285)); // Gibbai Skull
	EXPECT_FALSE(mpFamilyAllowed(DefaultChumFamilies, 295)); // Gibbai Hairs
	EXPECT_FALSE(mpFamilyAllowed(DefaultChumFamilies, 432)); // Yetin Skull
	EXPECT_FALSE(mpFamilyAllowed(DefaultChumFamilies, 453)); // Gnoof Hairs
	EXPECT_FALSE(mpFamilyAllowed(DefaultChumFamilies, 1)); // Abhaya Wood
	EXPECT_FALSE(mpFamilyAllowed(DefaultChumFamilies, 0)); // RM_FAMILY::Unknown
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
	SConfig config = makeDrillConfig(2);
	CFishingSession session;
	ASSERT_TRUE(session.begin(config, 0, 10));
	EXPECT_EQ(config.FightRestDelay, session.fightRestDelay());
}

// FI-73: with action-stanza drill and FightPulls == 0 the fish must still enter PhaseDrill
// (an easy fish lands at once without pulling). FightPulls == 0 alone lands at once
// (legacy path), but DrillStanzas keeps the tension fight open regardless of pulls.
TEST(FishingSession, ActionStanzaTensionDrillOpensWithZeroPulls)
{
	SConfig noPullsConfig = makeDrillConfig(0); // FightPulls == 0, DrillStanzas == false
	noPullsConfig.DrillStanzas = true; // tension drill opens regardless of pulls
	CFishingSession noPulls;
	ASSERT_TRUE(noPulls.begin(noPullsConfig, 0, 10));
	ASSERT_EQ(EventBiteStarted, noPulls.update(10).Type);
	SActionParams params;
	const SEvent start = noPulls.onAction(ActionStrike, params, 20);
	EXPECT_EQ(EventDrillDartChanged, start.Type);
	EXPECT_EQ(PhaseDrill, noPulls.phase());
	EXPECT_FLOAT_EQ(noPullsConfig.DrillTensionStart, noPulls.tension());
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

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

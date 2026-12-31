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

// NPC-65: the KAI needs + action planner core - need growth, action
// scoring, hysteresis, completion relief and the idle fallback.

#include "stdpch.h"
#include "kai_planner.h"

#include <gtest/gtest.h>

using namespace KAI_PLANNER;

TEST(KaiPlanner, NeedsGrowWithGameTime)
{
	CNeedsPlanner planner;
	planner.reset(1000);
	// One game minute is 600 ticks (10 ticks per game second).
	planner.advanceTo(1000 + 600);
	EXPECT_NEAR(NeedTable[NeedRest].GrowthPerMinute, planner.severity(NeedRest), 1e-5f);
	EXPECT_NEAR(NeedTable[NeedThirst].GrowthPerMinute, planner.severity(NeedThirst), 1e-5f);
	// Growth is capped at 1.0.
	planner.advanceTo(1000 + 60000);
	for (uint32 i = 0; i < NeedCount; ++i)
		EXPECT_NEAR(1.0f, planner.severity(ENeed(i)), 1e-4f);
}

TEST(KaiPlanner, IdleFallbackWhenNoSeverity)
{
	CNeedsPlanner planner;
	planner.reset(100);
	EXPECT_EQ(ActionStandIdle, planner.think(100));
	EXPECT_FALSE(planner.isBusy());
	// The idle fallback is untimed: it must not block a later action.
	planner.setSeverity(NeedThirst, 0.5f);
	EXPECT_EQ(ActionDrink, planner.think(110));
	EXPECT_TRUE(planner.isBusy());
}

TEST(KaiPlanner, ScoresBestRelief)
{
	CNeedsPlanner planner;
	planner.reset(0);
	// Rest severity 0.6: sit_and_rest scores 0.6*1.00/20 = 0.030,
	// stretch scores 0.6*0.40/6 = 0.040, so the cheap action wins.
	planner.setSeverity(NeedRest, 0.6f);
	EXPECT_EQ(ActionStretch, planner.think(0));
	EXPECT_NEAR(0.040f, planner.scoreOf(ActionStretch), 1e-5f);
	// The eat action only scores once hunger grows.
	EXPECT_NEAR(0.0f, planner.scoreOf(ActionEat), 1e-6f);
}

TEST(KaiPlanner, RunningActionOnlySwitchesWithMargin)
{
	CNeedsPlanner planner;
	planner.reset(0);
	planner.setSeverity(NeedThirst, 0.5f);
	planner.setSeverity(NeedRest, 0.6f);
	// stretch 0.040 vs drink 0.5*0.80/8 = 0.050: drink wins.
	EXPECT_EQ(ActionDrink, planner.think(0));
	// Raising rest to 0.7 gives stretch 0.0467, which is inside the
	// switch margin (0.050 * 1.25 = 0.0625): no interruption.
	planner.setSeverity(NeedRest, 0.7f);
	EXPECT_EQ(ActionDrink, planner.think(10));
	// 0.9 gives stretch 0.060, still inside the margin; 1.0 gives 0.0667,
	// above it: the planner switches.
	planner.setSeverity(NeedRest, 1.0f);
	EXPECT_EQ(ActionStretch, planner.think(20));
	EXPECT_TRUE(planner.isBusy());
}

TEST(KaiPlanner, CompletionRelievesNeed)
{
	CNeedsPlanner planner;
	planner.reset(0);
	// Full severity so the 0.8 relief stays above the zero clamp.
	planner.setSeverity(NeedThirst, 1.0f);
	EXPECT_EQ(ActionDrink, planner.think(0));
	const uint32 end = planner.actionEndTick();
	EXPECT_EQ(uint32(ActionTable[ActionDrink].CostSeconds * TicksPerSecond), end);
	// Just before the end: still busy.
	planner.advanceTo(end - 1);
	EXPECT_TRUE(planner.isBusy());
	// At the end: relieved by the table value and back to idle.
	planner.advanceTo(end);
	EXPECT_FALSE(planner.isBusy());
	EXPECT_EQ(ActionStandIdle, planner.currentAction());
	EXPECT_NEAR(1.0f - ActionTable[ActionDrink].Relief, planner.severity(NeedThirst), 1e-5f);
}

TEST(KaiPlanner, SwitchInterruptsRunningAction)
{
	CNeedsPlanner planner;
	planner.reset(0);
	planner.setSeverity(NeedBoredom, 0.2f);
	// look_around 0.2*0.50/5 = 0.020 beats wander 0.2*0.70/12 = 0.0117.
	EXPECT_EQ(ActionLookAround, planner.think(0));
	planner.setSeverity(NeedRest, 1.0f);
	// stretch 1.0*0.40/6 = 0.067 > 0.020 * 1.25: interrupts look_around early.
	EXPECT_EQ(ActionStretch, planner.think(10));
	EXPECT_NEAR(10u + ActionTable[ActionStretch].CostSeconds * TicksPerSecond,
		planner.actionEndTick(), 1);
}

TEST(KaiPlanner, ClockRewindEndsActionWithoutRewindingSeverity)
{
	CNeedsPlanner planner;
	planner.reset(10000);
	planner.setSeverity(NeedThirst, 0.5f);
	planner.setSeverity(NeedRest, 0.4f);
	EXPECT_EQ(ActionDrink, planner.think(10000));
	// A rewound clock (service restart) rebases the timer: the running action
	// ends at that tick instead of running backwards. Severities never rewind:
	// the completion relief is applied (drink 0.8 clamps thirst at 0) and the
	// untouched need keeps its value.
	planner.advanceTo(5000);
	EXPECT_FALSE(planner.isBusy());
	EXPECT_NEAR(0.0f, planner.severity(NeedThirst), 1e-5f);
	EXPECT_NEAR(0.4f, planner.severity(NeedRest), 1e-6f);
}

TEST(KaiPlanner, ElapsedTimeCompensatesSkippedUpdates)
{
	CNeedsPlanner planner;
	planner.reset(0);
	// Long gaps between updates (chat early return in the bot update) still
	// grow the needs by the elapsed game time.
	planner.advanceTo(1800); // 3 game minutes
	EXPECT_NEAR(3.0f * NeedTable[NeedSocial].GrowthPerMinute, planner.severity(NeedSocial), 1e-5f);
}

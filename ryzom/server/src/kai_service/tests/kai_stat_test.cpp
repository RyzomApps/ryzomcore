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
#include "kai_stat.h"
#include "ai_variables.h"

#include "nel/misc/time_nl.h"

#include <gtest/gtest.h>

using namespace NLMISC;

// Spin until the performance counter advanced by at least the given ms, so a
// measured tick duration has a known lower bound.
static void spinAtLeastMs(uint32 ms)
{
	const sint64 start = CTime::getPerformanceTime();
	for (;;)
	{
		const double elapsedMs = CTime::ticksToSecond(CTime::getPerformanceTime() - start) * 1000.0;
		if (elapsedMs >= (double)ms)
			return;
	}
}

TEST(KaiStat, ResetClearsCounters)
{
	KAI_STAT::CKaiStat::countersBegin();
	KAI_STAT::CKaiStat::instanceUpdated();
	KAI_STAT::CKaiStat::routineSlotChecked();
	KAI_STAT::CKaiStat::routineTransition();
	KAI_STAT::CKaiStat::plausibilityMiss();
	KAI_STAT::CKaiStat::resetCounters();
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::instanceUpdates());
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::routineSlotChecks());
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::routineTransitions());
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::plausibilityMisses());
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::workUnitsThisTick());
}

TEST(KaiStat, CountersBeginResetsTickCounters)
{
	KAI_STAT::CKaiStat::countersBegin();
	KAI_STAT::CKaiStat::instanceUpdated();
	KAI_STAT::CKaiStat::instanceUpdated();
	KAI_STAT::CKaiStat::routineSlotChecked();
	// A second begin (next tick) must clear the previous tick's counters.
	KAI_STAT::CKaiStat::countersBegin();
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::instanceUpdates());
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::routineSlotChecks());
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::routineTransitions());
}

TEST(KaiStat, WorkUnitsSumCountedPaths)
{
	KAI_STAT::CKaiStat::countersBegin();
	AISStat::GrpTotalUpdCtr = 5; // CAIS::update() resets it via AISStat::countersBegin(); set it here.
	KAI_STAT::CKaiStat::instanceUpdated();
	KAI_STAT::CKaiStat::instanceUpdated();
	KAI_STAT::CKaiStat::instanceUpdated();
	KAI_STAT::CKaiStat::routineTransition();
	KAI_STAT::CKaiStat::countersEnd();
	// 5 group updates + 3 instance updates + 1 transition = 9 work units.
	EXPECT_EQ(9u, KAI_STAT::CKaiStat::workUnitsThisTick());
	EXPECT_FLOAT_EQ(9.0f / 3.0f, KAI_STAT::CKaiStat::workUnitsPerInstance());

	// countersEnd() mirrors into the kai_stat CVars.
	EXPECT_EQ(3u, StatKaiInstanceUpdates.get());
	EXPECT_EQ(9u, StatKaiWorkUnitsPerTick.get());
	EXPECT_EQ(1u, StatKaiRoutineTransitions.get());
	EXPECT_FLOAT_EQ(9.0f / 3.0f, StatKaiWorkUnitsPerInstance.get());
	AISStat::GrpTotalUpdCtr = 0;
}

TEST(KaiStat, PlausibilityMissesCountedAndMirrored)
{
	// NPC-103: plausibility misses are counted separately (like slot checks,
	// not part of the work-unit sum) and mirrored into the kai_stat CVar.
	KAI_STAT::CKaiStat::countersBegin();
	AISStat::GrpTotalUpdCtr = 0;
	KAI_STAT::CKaiStat::instanceUpdated();
	KAI_STAT::CKaiStat::plausibilityMiss();
	KAI_STAT::CKaiStat::plausibilityMiss();
	KAI_STAT::CKaiStat::countersEnd();
	EXPECT_EQ(2u, KAI_STAT::CKaiStat::plausibilityMisses());
	EXPECT_EQ(2u, StatKaiPlausibilityMisses.get());
	EXPECT_EQ(1u, KAI_STAT::CKaiStat::workUnitsThisTick());
}

TEST(KaiStat, SlotChecksAreCountedButNotWorkUnits)
{
	// Routine slot checks are pure heap-top compares: counted separately, not
	// part of the work-unit sum (NPC-50 cost model).
	KAI_STAT::CKaiStat::countersBegin();
	AISStat::GrpTotalUpdCtr = 0;
	KAI_STAT::CKaiStat::instanceUpdated();
	for (uint32 i = 0; i < 100; ++i)
		KAI_STAT::CKaiStat::routineSlotChecked();
	KAI_STAT::CKaiStat::countersEnd();
	EXPECT_EQ(100u, KAI_STAT::CKaiStat::routineSlotChecks());
	EXPECT_EQ(1u, KAI_STAT::CKaiStat::workUnitsThisTick());
	EXPECT_EQ(100u, StatKaiRoutineSlotChecks.get());
}

TEST(KaiStat, TickDurationMeasured)
{
	LogKaiStatsPeriod = 0;
	KAI_STAT::CKaiStat::countersBegin();
	spinAtLeastMs(20);
	KAI_STAT::CKaiStat::countersEnd();
	EXPECT_GE(KAI_STAT::CKaiStat::lastTickDurationTicks(), 1u);
	EXPECT_GE(KAI_STAT::CKaiStat::lastTickDurationMs(), 20u);
	EXPECT_EQ(KAI_STAT::CKaiStat::lastTickDurationMs(), StatKaiTickDurationMs.get());
	EXPECT_EQ(KAI_STAT::CKaiStat::lastTickDurationTicks(), StatKaiTickDurationTicks.get());
}

TEST(KaiStat, ZeroInstanceUpdatesNoDivideByZero)
{
	KAI_STAT::CKaiStat::countersBegin();
	AISStat::GrpTotalUpdCtr = 0;
	KAI_STAT::CKaiStat::countersEnd();
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::workUnitsThisTick());
	EXPECT_FLOAT_EQ(0.0f, KAI_STAT::CKaiStat::workUnitsPerInstance());
	EXPECT_FLOAT_EQ(0.0f, StatKaiWorkUnitsPerInstance.get());
}

TEST(KaiStat, RoadCountersCountedAndMirrored)
{
	// NPC-127: road move decisions are counted per tick (not work units)
	// and mirrored into the kai_stat CVars for the periodic cost log.
	KAI_STAT::CKaiStat::countersBegin();
	AISStat::GrpTotalUpdCtr = 0;
	KAI_STAT::CKaiStat::roadRouted();
	KAI_STAT::CKaiStat::roadRouted();
	KAI_STAT::CKaiStat::roadNoPath();
	KAI_STAT::CKaiStat::roadNoZone();
	KAI_STAT::CKaiStat::countersEnd();
	EXPECT_EQ(2u, KAI_STAT::CKaiStat::roadRoutedCount());
	EXPECT_EQ(1u, KAI_STAT::CKaiStat::roadNoPathCount());
	EXPECT_EQ(1u, KAI_STAT::CKaiStat::roadNoZoneCount());
	EXPECT_EQ(2u, StatKaiRoadRouted.get());
	EXPECT_EQ(1u, StatKaiRoadNoPath.get());
	EXPECT_EQ(1u, StatKaiRoadNoZone.get());
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::workUnitsThisTick());

	KAI_STAT::CKaiStat::countersBegin();
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::roadRoutedCount());
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::roadNoPathCount());
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::roadNoZoneCount());
	KAI_STAT::CKaiStat::resetCounters();
}

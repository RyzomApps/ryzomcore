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

// NPC-93: the read-only routine views behind the KAI script natives. The
// natives of nf_kai.cpp only read the controller, the runner and the clock;
// the tests drive the value helpers of nf_kai.h through the seven routine
// situations a handler can meet (slot, gap, interrupted, resumed, stay
// fallback, no schedule, backstage district).
//
// NPC-94: the day-stable randomness helpers on the same tests: the same NPC
// and day give the same answer twice (the restart case), the next day another
// one, salts separate decisions, and the chance over 30 days follows p.

#include "stdpch.h"
#include "nf_kai.h"
#include "kai_schedule.h"
#include "kai_ambient.h"
#include "kai_roles.h"

#include <gtest/gtest.h>

using namespace KAI_SCHEDULE;
using namespace KAI_AMBIENT;

namespace
{

// One activity per slot plus a gap (00:00-06:00 and 18:00-22:00 have no row),
// the same table shape the runner tests use.
const char *TableNfKai =
	"06:00;12:00;work;wp_post;matis\n"
	"12:00;13:00;eat;wp_fire;matis\n"
	"13:00;18:00;chat;wp_well;matis\n"
	"22:00;24:00;sleep;-;-\n";

// Only a chat slot: an anchored role rejects it, so the routine falls back.
const char *TableChatOnly =
	"12:00;14:00;chat;wp_gamma;z\n";

uint64 tickAt(uint32 day, uint16 minuteOfDay)
{
	return (uint64)day * KAI_DAY_IN_TICKS + (uint64)minuteOfDay * KAI_TICKS_PER_MINUTE;
}

} // namespace

TEST(KaiNfRoutine, SlotGapInterruptedResumed)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableNfKai, "nf_kai.sched", table, error)) << error;

	CKaiRoutineController npc;
	npc.setSchedule(&table, 42);

	// Nothing derived yet: no slot and no interrupt, so the routine reads as
	// a gap.
	EXPECT_EQ(KAI_NF::kaiActivityValue(npc), "");
	EXPECT_EQ(KAI_NF::kaiSlotRemainingValue(npc, tickAt(0, 360)), 0ull);
	EXPECT_TRUE(KAI_NF::kaiIsInGapValue(npc));
	EXPECT_FALSE(KAI_NF::kaiIsInterruptedValue(npc));

	// In a slot: activity of the row, remaining ticks against the slot end.
	EXPECT_EQ(npc.deriveAt(360, KAI_DAY_WORKDAY, tickAt(0, 360)), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_TRUE(npc.hasSlot());
	EXPECT_EQ(KAI_NF::kaiActivityValue(npc), "work");
	EXPECT_EQ(KAI_NF::kaiSlotRemainingValue(npc, tickAt(0, 360)), 10800ull);   // 360 slot minutes
	EXPECT_EQ(KAI_NF::kaiSlotRemainingValue(npc, tickAt(0, 710)), 300ull);     // ten minutes before 12:00
	EXPECT_FALSE(KAI_NF::kaiIsInGapValue(npc));

	// Boundary into the next slot: the answer follows the new row.
	EXPECT_EQ(npc.onBoundary(720, KAI_DAY_WORKDAY, tickAt(0, 720)), CKaiRoutineController::KAI_ROUTINE_SWITCH_SLOT);
	EXPECT_EQ(KAI_NF::kaiActivityValue(npc), "eat");
	EXPECT_EQ(KAI_NF::kaiSlotRemainingValue(npc, tickAt(0, 720)), 1800ull);

	// Boundary into 13:00: eat -> chat, then the 18:00 slot end. The
	// 18:00-22:00 gap leaves the slot, so the 22:00 entry below is an entry
	// and not a switch (the runner wakes on every boundary).
	EXPECT_EQ(npc.onBoundary(780, KAI_DAY_WORKDAY, tickAt(0, 780)), CKaiRoutineController::KAI_ROUTINE_SWITCH_SLOT);
	EXPECT_EQ(KAI_NF::kaiActivityValue(npc), "chat");
	EXPECT_EQ(npc.onBoundary(1080, KAI_DAY_WORKDAY, tickAt(0, 1080)), CKaiRoutineController::KAI_ROUTINE_LEAVE_SLOT);
	EXPECT_FALSE(npc.hasSlot());

	// Slot ending at midnight (24:00): the count runs to the next midnight.
	EXPECT_EQ(npc.onBoundary(1320, KAI_DAY_WORKDAY, tickAt(0, 1320)), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_EQ(KAI_NF::kaiActivityValue(npc), "sleep");
	EXPECT_EQ(KAI_NF::kaiSlotRemainingValue(npc, tickAt(0, 1350)), 2700ull);

	// Midnight boundary: gap, empty activity, no remaining ticks.
	EXPECT_EQ(npc.onBoundary(0, KAI_DAY_WORKDAY, tickAt(1, 0)), CKaiRoutineController::KAI_ROUTINE_LEAVE_SLOT);
	EXPECT_FALSE(npc.hasSlot());
	EXPECT_EQ(KAI_NF::kaiActivityValue(npc), "");
	EXPECT_EQ(KAI_NF::kaiSlotRemainingValue(npc, tickAt(1, 0)), 0ull);
	EXPECT_TRUE(KAI_NF::kaiIsInGapValue(npc));

	// Interrupted: the slot is gone but this is not a gap, so a handler can
	// tell the two apart.
	EXPECT_EQ(npc.onBoundary(360, KAI_DAY_WORKDAY, tickAt(1, 360)), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_EQ(npc.interrupt(tickAt(1, 360)), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	EXPECT_TRUE(KAI_NF::kaiIsInterruptedValue(npc));
	EXPECT_FALSE(KAI_NF::kaiIsInGapValue(npc));
	EXPECT_EQ(KAI_NF::kaiActivityValue(npc), "");
	EXPECT_EQ(KAI_NF::kaiSlotRemainingValue(npc, tickAt(1, 360)), 0ull);

	// Resumed at 13:30: straight into the slot valid now (chat).
	EXPECT_EQ(npc.resume(810, KAI_DAY_WORKDAY, tickAt(1, 810)), CKaiRoutineController::KAI_ROUTINE_RESUMED);
	EXPECT_FALSE(KAI_NF::kaiIsInterruptedValue(npc));
	EXPECT_EQ(KAI_NF::kaiActivityValue(npc), "chat");
	EXPECT_EQ(KAI_NF::kaiSlotRemainingValue(npc, tickAt(1, 810)), 8100ull);

	// A controller without a schedule answers like a gap.
	CKaiRoutineController unbound;
	EXPECT_EQ(KAI_NF::kaiActivityValue(unbound), "");
	EXPECT_EQ(KAI_NF::kaiSlotRemainingValue(unbound, tickAt(1, 810)), 0ull);
	EXPECT_TRUE(KAI_NF::kaiIsInGapValue(unbound));
	EXPECT_FALSE(KAI_NF::kaiIsInterruptedValue(unbound));
}

TEST(KaiNfRoutine, StayFallbackHasNoActivity)
{
	// NPC-103 fallback: the anchored role rejects the only row, so the
	// routine holds a slot with no row to run (off=stay). The activity answer
	// is empty, but it is not a gap and the slot still ends on schedule.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableChatOnly, "nf_kai_chat.sched", table, error)) << error;

	const uint64 tick = tickAt(2, 725); // day 2, 12:05
	CKaiRoutineController giver;
	giver.setSchedule(&table, 55);
	giver.setRole(KAI_ROLES::KAI_ROLE_GIVER, false);
	EXPECT_EQ(giver.deriveFromTick(tick, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_TRUE(giver.hasSlot());
	ASSERT_TRUE(giver.slot().Fallback);
	EXPECT_EQ(giver.slot().Row, (const SKaiSlotRow *)NULL);

	EXPECT_EQ(KAI_NF::kaiActivityValue(giver), "");
	EXPECT_FALSE(KAI_NF::kaiIsInGapValue(giver));
	EXPECT_EQ(KAI_NF::kaiSlotRemainingValue(giver, tick), 3450ull); // 115 minutes to 14:00
}

TEST(KaiNfRoutine, DayTypeSeasonAndRole)
{
	// Day type and season come from the Ryzom day number the controller uses
	// for its daily picks: festival weekday 5 of the 6-day Ryzom week,
	// 90-day seasons from day 0 (kai_ambient.h).
	CKaiRoutineController npc;
	npc.setRyzomDay(5);
	EXPECT_EQ(KAI_NF::kaiDayTypeValue(npc.ryzomDay()), "festival");
	npc.setRyzomDay(4);
	EXPECT_EQ(KAI_NF::kaiDayTypeValue(npc.ryzomDay()), "workday");
	npc.setRyzomDay(11);
	EXPECT_EQ(KAI_NF::kaiDayTypeValue(npc.ryzomDay()), "festival");

	EXPECT_EQ(KAI_NF::kaiSeasonValue(0), (uint8)KAI_AMB_SPRING);
	EXPECT_EQ(KAI_NF::kaiSeasonValue(KAI_AMBIENT_SEASON_LENGTH_DAYS - 1), (uint8)KAI_AMB_SPRING);
	EXPECT_EQ(KAI_NF::kaiSeasonValue(KAI_AMBIENT_SEASON_LENGTH_DAYS), (uint8)KAI_AMB_SUMMER);
	EXPECT_EQ(KAI_NF::kaiSeasonValue(2 * KAI_AMBIENT_SEASON_LENGTH_DAYS), (uint8)KAI_AMB_AUTUMN);
	EXPECT_EQ(KAI_NF::kaiSeasonValue(3 * KAI_AMBIENT_SEASON_LENGTH_DAYS), (uint8)KAI_AMB_WINTER);
	// Four seasons of 90 days: the year wraps back to spring.
	EXPECT_EQ(KAI_NF::kaiSeasonValue(4 * KAI_AMBIENT_SEASON_LENGTH_DAYS), (uint8)KAI_AMB_SPRING);

	EXPECT_EQ(KAI_NF::kaiRoleValue(npc), "npc");
	npc.setRole(KAI_ROLES::KAI_ROLE_MERCHANT);
	EXPECT_EQ(KAI_NF::kaiRoleValue(npc), "merchant");
	npc.setRole(KAI_ROLES::KAI_ROLE_GUARD);
	EXPECT_EQ(KAI_NF::kaiRoleValue(npc), "guard");
	npc.setRole(KAI_ROLES::KAI_ROLE_GIVER);
	EXPECT_EQ(KAI_NF::kaiRoleValue(npc), "giver");
	npc.setRole(KAI_ROLES::KAI_ROLE_TRAINER);
	EXPECT_EQ(KAI_NF::kaiRoleValue(npc), "trainer");
}

TEST(KaiNfPatrol, IsOnPatrolValue)
{
	// NPC-134: the helper mirrors the binding's patrol registration.
	EXPECT_FALSE(KAI_NF::kaiIsOnPatrolValue(false));
	EXPECT_TRUE(KAI_NF::kaiIsOnPatrolValue(true));
}

TEST(KaiNfRoutine, BackstageDistrict)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableNfKai, "nf_kai.sched", table, error)) << error;

	const uint64 tick = tickAt(3, 300); // day 3, 05:00
	CKaiScheduleRunner runner;
	runner.registerNpc(42, &table, tick, 0, 0, 7);
	runner.registerNpc(43, &table, tick);
	EXPECT_EQ(runner.districtOf(42), 7u);
	EXPECT_EQ(runner.districtOf(43), 0u);
	EXPECT_EQ(runner.districtOf(44), 0u); // not registered

	// Foreground district: nobody is backstage.
	EXPECT_FALSE(KAI_NF::kaiIsBackstageValue(runner, 42));
	EXPECT_FALSE(KAI_NF::kaiIsBackstageValue(runner, 43));

	// District 7 goes backstage: its members read it, the district-less NPC
	// and the unregistered alias do not.
	ASSERT_TRUE(runner.setDistrictPresence(7, false, tick));
	EXPECT_TRUE(KAI_NF::kaiIsBackstageValue(runner, 42));
	EXPECT_FALSE(KAI_NF::kaiIsBackstageValue(runner, 43));
	EXPECT_FALSE(KAI_NF::kaiIsBackstageValue(runner, 44));

	// Back to foreground.
	ASSERT_TRUE(runner.setDistrictPresence(7, true, tick));
	EXPECT_FALSE(KAI_NF::kaiIsBackstageValue(runner, 42));
}

TEST(KaiNfRandomness, ChanceRepeatsOnOneDayAndChangesTheNext)
{
	// The native recomputes the roll from (alias, day, salt), nothing is
	// stored, so a restart gives the same answer: calling the helper twice is
	// the restart case.
	const uint32 alias = 42;
	for (uint32 day = 0; day < 30; ++day)
	{
		const bool first = KAI_NF::kaiChanceValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, 0.5f);
		const bool second = KAI_NF::kaiChanceValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, 0.5f);
		EXPECT_EQ(first, second) << "day " << day;
	}

	// The answers are not one constant over 30 days: the coin flip changes
	// with the day, and an NPC with another alias flips differently on at
	// least one of them.
	int hits = 0;
	int differingAliases = 0;
	for (uint32 day = 0; day < 30; ++day)
	{
		const bool own = KAI_NF::kaiChanceValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, 0.5f);
		if (own)
			++hits;
		if (own != KAI_NF::kaiChanceValue(43, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, 0.5f))
			++differingAliases;
	}
	EXPECT_GT(hits, 0);
	EXPECT_LT(hits, 30);
	EXPECT_GT(differingAliases, 0);

	// The chance itself scales: 0 never happens, 1 always happens, 0.9 is
	// rarer than 0.5.
	for (uint32 day = 0; day < 30; ++day)
	{
		EXPECT_FALSE(KAI_NF::kaiChanceValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, 0.0f));
		EXPECT_FALSE(KAI_NF::kaiChanceValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, -1.0f));
		EXPECT_TRUE(KAI_NF::kaiChanceValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, 1.0f));
		EXPECT_TRUE(KAI_NF::kaiChanceValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, 2.0f));
	}

	int hitsHigh = 0;
	for (uint32 day = 0; day < 30; ++day)
		if (KAI_NF::kaiChanceValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, 0.9f))
			++hitsHigh;
	// p=0.9 over 30 days: at least 24 days hit, and fewer than 30 (the roll
	// is uniform, so a 0.9 chance does not become a certainty).
	EXPECT_GE(hitsHigh, 24);
	EXPECT_LT(hitsHigh, 30);
}

TEST(KaiNfRandomness, DistributionMatchesTheTablePath)
{
	// Same hash as the table path (NPC-45): the day roll of the script stream
	// is a 32-bit splitmix mix like the slot variant pick, so the chance of a
	// decision over the Ryzom days of a Ryzom week and beyond follows p.
	const uint32 alias = 42;
	const uint32 days = 30;
	for (float p : {0.25f, 0.5f, 0.75f})
	{
		int hits = 0;
		for (uint32 day = 0; day < days; ++day)
			if (KAI_NF::kaiChanceValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, p))
				++hits;
		const int expected = (int)(p * (float)days);
		// 30 samples of a 32-bit uniform roll: +/- 8 around the expectation.
		EXPECT_GE(hits, expected - 8) << "p=" << p;
		EXPECT_LE(hits, expected + 8) << "p=" << p;
	}

	// The script stream never reuses a reserved table stream, so a script
	// decision cannot shadow a slot pick, an anti-repeat or a jitter roll.
	EXPECT_NE(KAI_SCHEDULE::KAI_HASH_STREAM_SCRIPT, KAI_SCHEDULE::KAI_HASH_STREAM_ANTI_REPEAT);
	EXPECT_NE(KAI_SCHEDULE::KAI_HASH_STREAM_SCRIPT, KAI_SCHEDULE::KAI_HASH_STREAM_JITTER);
	EXPECT_NE(KAI_SCHEDULE::KAI_HASH_STREAM_SCRIPT, KAI_SCHEDULE::KAI_HASH_STREAM_RELIEF);
	EXPECT_NE(KAI_SCHEDULE::KAI_HASH_STREAM_SCRIPT, KAI_ROLES::KAI_HASH_STREAM_ROLE_BREAK);
	EXPECT_NE(KAI_SCHEDULE::KAI_HASH_STREAM_SCRIPT, KAI_ROLES::KAI_HASH_STREAM_ROLE_BREAK_OFFSET);
	EXPECT_NE(KAI_SCHEDULE::KAI_HASH_STREAM_SCRIPT, KAI_ROLES::KAI_HASH_STREAM_TRAIT);
}

TEST(KaiNfRandomness, SaltsSeparateDecisions)
{
	const uint32 alias = 42;

	// Same salt over the days behaves like kaiChance (salt 0 is chance's salt);
	// different salts are independent decisions of the same day.
	for (uint32 day = 0; day < 30; ++day)
	{
		EXPECT_EQ(KAI_NF::kaiChanceValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, 0.5f),
			KAI_NF::kaiChanceValue(alias, day, 0, 0.5f));
	}

	int salt2Hits = 0;
	int salt3Hits = 0;
	for (uint32 day = 0; day < 30; ++day)
	{
		if (KAI_NF::kaiChanceValue(alias, day, 2, 0.5f))
			++salt2Hits;
		if (KAI_NF::kaiChanceValue(alias, day, 3, 0.5f))
			++salt3Hits;
	}
	EXPECT_GT(salt2Hits, 0);
	EXPECT_LT(salt2Hits, 30);
	EXPECT_GT(salt3Hits, 0);
	EXPECT_LT(salt3Hits, 30);

	// On one day, two salts do not answer the same question every time.
	int differingDays = 0;
	for (uint32 day = 0; day < 30; ++day)
		if (KAI_NF::kaiChanceValue(alias, day, 2, 0.5f) != KAI_NF::kaiChanceValue(alias, day, 3, 0.5f))
			++differingDays;
	EXPECT_GT(differingDays, 0);

	// A salt above the range wraps to 0 (the native masks modulo 65536).
	const uint32 wrapped = 65536 % (KAI_NF::KAI_SCRIPT_MAX_SALT + 1);
	EXPECT_EQ(wrapped, 0u);
	for (uint32 day = 0; day < 30; ++day)
	{
		EXPECT_EQ(KAI_NF::kaiChanceValue(alias, day, (uint16)wrapped, 0.5f),
			KAI_NF::kaiChanceValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, 0.5f));
	}
}

TEST(KaiNfRandomness, RandomPickStaysInsideItsBounds)
{
	const uint32 alias = 42;

	// Bounds are respected, the pick repeats on the day and changes the next.
	for (uint32 day = 0; day < 30; ++day)
	{
		const float pick = KAI_NF::kaiRandomValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_RANDOM, 3.0f, 7.0f);
		EXPECT_EQ(pick, KAI_NF::kaiRandomValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_RANDOM, 3.0f, 7.0f));
		EXPECT_GE(pick, 3.0f);
		EXPECT_LE(pick, 7.0f);
	}

	// Swapped bounds behave like ordered ones, equal bounds give that value.
	for (uint32 day = 0; day < 30; ++day)
	{
		EXPECT_EQ(KAI_NF::kaiRandomValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_RANDOM, 7.0f, 3.0f),
			KAI_NF::kaiRandomValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_RANDOM, 3.0f, 7.0f));
		EXPECT_EQ(KAI_NF::kaiRandomValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_RANDOM, 5.0f, 5.0f), 5.0f);
	}

	// Fractional bounds truncate to integers.
	for (uint32 day = 0; day < 30; ++day)
	{
		const float pick = KAI_NF::kaiRandomValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_RANDOM, 2.9f, 4.1f);
		EXPECT_GE(pick, 2.0f);
		EXPECT_LE(pick, 4.0f);
	}

	// Five values of one day over 30 days: not one constant, and the pick of
	// the random native is not the coin flip of kaiChance (different salt).
	int distinct = 0;
	const float first = KAI_NF::kaiRandomValue(alias, 0, KAI_NF::KAI_SCRIPT_SALT_RANDOM, 0.0f, 4.0f);
	for (uint32 day = 1; day < 30; ++day)
		if (KAI_NF::kaiRandomValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_RANDOM, 0.0f, 4.0f) != first)
			++distinct;
	EXPECT_GT(distinct, 0);

	// The pick of the random native is not the coin flip of kaiChance: they
	// roll on different salts, so they disagree on at least one day.
	int randomHits = 0;
	int differingWithChance = 0;
	for (uint32 day = 0; day < 30; ++day)
	{
		const bool pick = KAI_NF::kaiRandomValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_RANDOM, 0.0f, 1.0f) == 1.0f;
		if (pick)
			++randomHits;
		if (pick != KAI_NF::kaiChanceValue(alias, day, KAI_NF::KAI_SCRIPT_SALT_CHANCE, 0.5f))
			++differingWithChance;
	}
	EXPECT_GT(randomHits, 0);
	EXPECT_LT(randomHits, 30);
	EXPECT_GT(differingWithChance, 0);
}

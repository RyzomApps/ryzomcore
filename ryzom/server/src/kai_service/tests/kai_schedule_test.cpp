// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  Jan BOON (Kaetemi) <jan.boon@kaetemi.be>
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

// NPC-40: loader test with four tables (see kai_schedule.h for the format).

#include "stdpch.h"
#include "kai_schedule.h"

#include <gtest/gtest.h>

using namespace KAI_SCHEDULE;

namespace
{

// Table 1: the documented example, variants, an optional one-shot line and a
// gap (07:00-08:00 has no row).
const char *TableGuildDay =
	"# guild hall day\n"
	"06:00;07:00;work;wp_shop;matis\n"
	"08:00;12:00;work;wp_post;matis\n"
	"12:00;13:00;eat;wp_fire;matis\n"
	"13:00;18:00;wander;wp_well;matis;variant=0;weight=5;day=workday\n"
	"13:00;18:00;chat;wp_well;matis;variant=1;weight=3;day=workday\n"
	"13:00;18:00;look;wp_bridge;matis;variant=2;weight=1;day=festival\n"
	"13:00;18:00;look;wp_shrine;matis;variant=3;weight=1;p=0.25\n"
	"18:00;22:00;chat;wp_well;matis;day=any\n"
	"22:00;24:00;sleep;-;-\n";

// Table 2: minimal table, CRLF line ends, inline comment, no waypoint/zone.
const char *TableMinimalCrlf =
	"# lone fisher\r\n"
	"\r\n"
	"  08:00 ; 09:00 ; eat ; - ; -  # breakfast\r\n";

// Table 3: same time range on both day types with the same variant index but
// disjoint day masks, plus a festival-only evening and a 24:00 end.
const char *TableDayTypesGap =
	"05:00;12:00;work;wp_farm;fyros;variant=0;day=workday\n"
	"05:00;12:00;wander;wp_market;fyros;variant=0;day=festival\n"
	"12:00;14:00;eat;wp_table;fyros;day=any\n"
	"19:00;24:00;chat;wp_fire;fyros;day=festival|workday;weight=4\n";

// A table with slot boundaries at 06:00, 12:00, 13:00, 18:00, 22:00 and
// midnight (24:00 rolled to 0).
const char *TableRunner =
	"06:00;12:00;work;wp_post;matis\n"
	"12:00;13:00;eat;wp_fire;matis\n"
	"13:00;18:00;chat;wp_well;matis\n"
	"22:00;24:00;sleep;-;-\n";

const char *TableRunnerEarly =
	"07:00;08:00;eat;wp_fire;matis\n";

struct STransitionLog
{
	struct SEvent
	{
		uint32 Alias;
		uint16 Minute;
		uint64 Tick;
	};
	std::vector<SEvent> Events;
	uint64 NowTick;

	static void callback(void *context, uint32 alias, uint16 minuteOfDay)
	{
		STransitionLog *log = (STransitionLog*)context;
		SEvent event;
		event.Alias = alias;
		event.Minute = minuteOfDay;
		event.Tick = log->NowTick;
		log->Events.push_back(event);
	}
};

} // namespace

TEST(KaiSchedule, TableGuildDay)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableGuildDay, "guild_day.sched", table, error)) << error;
	ASSERT_EQ(table.rowCount(), (size_t)9);
	EXPECT_EQ(table.Rows[0].From, 6 * 60);
	EXPECT_EQ(table.Rows[0].To, 7 * 60);
	EXPECT_EQ(table.Rows[0].Activity, (uint8)KAI_ACT_WORK);
	EXPECT_EQ(table.waypointName(table.Rows[0].Waypoint), "wp_shop");
	EXPECT_EQ(table.zoneName(table.Rows[0].Zone), "matis");
	// Gap between 07:00 and 08:00: row 1 starts at 08:00, no gap-filling row.
	EXPECT_EQ(table.Rows[1].From, 8 * 60);
	EXPECT_EQ(table.waypointName(table.Rows[1].Waypoint), "wp_post");
	// Same waypoint name on several rows is interned once.
	EXPECT_EQ(table.Rows[3].Waypoint, table.Rows[4].Waypoint);
	EXPECT_EQ(table.Rows[4].Waypoint, table.Rows[7].Waypoint);
	EXPECT_EQ(table.waypointName(table.Rows[7].Waypoint), "wp_well");
	// Same (13:00, 18:00) slot: four variants with unique indices.
	EXPECT_EQ(table.Rows[3].From, 13 * 60);
	EXPECT_EQ(table.Rows[6].From, 13 * 60);
	EXPECT_EQ(table.Rows[3].Variant, (uint8)0);
	EXPECT_EQ(table.Rows[4].Variant, (uint8)1);
	EXPECT_EQ(table.Rows[5].Variant, (uint8)2);
	EXPECT_EQ(table.Rows[6].Variant, (uint8)3);
	EXPECT_EQ(table.Rows[3].Weight, (uint8)5);
	EXPECT_EQ(table.Rows[3].DayMask, (uint8)KAI_DAY_WORKDAY);
	EXPECT_EQ(table.Rows[5].DayMask, (uint8)KAI_DAY_FESTIVAL);
	EXPECT_EQ(table.Rows[6].DayMask, (uint8)KAI_DAY_ANY);
	EXPECT_FLOAT_EQ(table.Rows[6].Probability, 0.25f);
	EXPECT_FLOAT_EQ(table.Rows[7].Probability, 1.0f);
	EXPECT_EQ(table.Rows[7].DayMask, (uint8)KAI_DAY_ANY);
	// Sleep row: no waypoint, no zone, end of day 24:00.
	EXPECT_EQ(table.Rows[8].From, 22 * 60);
	EXPECT_EQ(table.Rows[8].To, (uint16)KAI_MINUTES_PER_DAY);
	EXPECT_EQ(table.Rows[8].Activity, (uint8)KAI_ACT_SLEEP);
	EXPECT_EQ(table.Rows[8].Waypoint, (uint16)0);
	EXPECT_EQ(table.Rows[8].Zone, (uint16)0);
	EXPECT_EQ(table.waypointName(0), "");
	// Day mask matching.
	EXPECT_TRUE(dayMaskMatches(table.Rows[7].DayMask, KAI_DAY_WORKDAY));
	EXPECT_TRUE(dayMaskMatches(table.Rows[7].DayMask, KAI_DAY_FESTIVAL));
	EXPECT_FALSE(dayMaskMatches(table.Rows[3].DayMask, KAI_DAY_FESTIVAL));
	EXPECT_TRUE(dayMaskMatches(table.Rows[5].DayMask, KAI_DAY_FESTIVAL));
	EXPECT_FALSE(dayMaskMatches(table.Rows[5].DayMask, KAI_DAY_WORKDAY));
	// Clock parsing.
	uint16 minutes = 0;
	EXPECT_TRUE(parseClock("00:00", minutes, false));
	EXPECT_EQ(minutes, (uint16)0);
	EXPECT_TRUE(parseClock("23:59", minutes, false));
	EXPECT_EQ(minutes, (uint16)1439);
	EXPECT_FALSE(parseClock("24:00", minutes, false));
	EXPECT_TRUE(parseClock("24:00", minutes, true));
	EXPECT_EQ(minutes, (uint16)1440);
	EXPECT_FALSE(parseClock("24:01", minutes, true));
	EXPECT_FALSE(parseClock("12:60", minutes, false));
	EXPECT_FALSE(parseClock("7:00", minutes, false));
	// Activity names round-trip.
	EXPECT_STREQ(activityName(KAI_ACT_WORK), "work");
	EXPECT_STREQ(activityName(KAI_ACT_SLEEP), "sleep");
	uint8 activity = 0;
	EXPECT_TRUE(activityFromName("chat", activity));
	EXPECT_EQ(activity, (uint8)KAI_ACT_CHAT);
	EXPECT_FALSE(activityFromName("fight", activity));
}

TEST(KaiSchedule, TableMinimalCrlf)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableMinimalCrlf, "", table, error)) << error;
	ASSERT_EQ(table.rowCount(), (size_t)1);
	EXPECT_EQ(table.Rows[0].From, 8 * 60);
	EXPECT_EQ(table.Rows[0].To, 9 * 60);
	EXPECT_EQ(table.Rows[0].Activity, (uint8)KAI_ACT_EAT);
	EXPECT_EQ(table.Rows[0].Variant, (uint8)0);
	EXPECT_EQ(table.Rows[0].Weight, (uint8)1);
	EXPECT_EQ(table.Rows[0].DayMask, (uint8)KAI_DAY_ANY);
	EXPECT_FLOAT_EQ(table.Rows[0].Probability, 1.0f);
	EXPECT_EQ(table.Waypoints.size(), (size_t)1);
	EXPECT_EQ(table.Zones.size(), (size_t)1);
	// '//' is not a comment marker: the line must fail on line 4.
	const std::string withSlashComment = std::string(TableMinimalCrlf) + "// not a comment\r\n";
	EXPECT_FALSE(parseTable(withSlashComment, "crlf.sched", table, error));
	EXPECT_NE(error.find("crlf.sched:4:"), std::string::npos) << error;
	// A text with only comments and blank lines is rejected: at least one row.
	EXPECT_FALSE(parseTable("# empty\n\n   \n", "empty.sched", table, error));
	EXPECT_NE(error.find("no slots"), std::string::npos) << error;
}

TEST(KaiSchedule, TableDayTypesGap)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayTypesGap, "fyros.sched", table, error)) << error;
	ASSERT_EQ(table.rowCount(), (size_t)4);
	// Same range, same variant index, disjoint day types: allowed.
	EXPECT_EQ(table.Rows[0].From, table.Rows[1].From);
	EXPECT_EQ(table.Rows[0].To, table.Rows[1].To);
	EXPECT_EQ(table.Rows[0].Variant, table.Rows[1].Variant);
	EXPECT_EQ(table.Rows[0].DayMask, (uint8)KAI_DAY_WORKDAY);
	EXPECT_EQ(table.Rows[1].DayMask, (uint8)KAI_DAY_FESTIVAL);
	EXPECT_EQ(table.Rows[1].Activity, (uint8)KAI_ACT_WANDER);
	// Touching end/start times do not overlap (12:00).
	EXPECT_EQ(table.Rows[1].To, table.Rows[2].From);
	// Gap 14:00-19:00, then evening up to 24:00.
	EXPECT_EQ(table.Rows[2].To, 14 * 60);
	EXPECT_EQ(table.Rows[3].From, 19 * 60);
	EXPECT_EQ(table.Rows[3].To, (uint16)KAI_MINUTES_PER_DAY);
	EXPECT_EQ(table.Rows[3].DayMask, (uint8)(KAI_DAY_WORKDAY | KAI_DAY_FESTIVAL));
	EXPECT_EQ(table.Rows[3].Weight, (uint8)4);
	// effectiveDayMask: any -> both, combined -> both, single stays single.
	EXPECT_EQ(effectiveDayMask(KAI_DAY_ANY), (uint8)(KAI_DAY_WORKDAY | KAI_DAY_FESTIVAL));
	EXPECT_EQ(effectiveDayMask(KAI_DAY_WORKDAY | KAI_DAY_FESTIVAL), (uint8)(KAI_DAY_WORKDAY | KAI_DAY_FESTIVAL));
	EXPECT_EQ(effectiveDayMask(KAI_DAY_WORKDAY), (uint8)KAI_DAY_WORKDAY);
}

TEST(KaiSchedule, TableBadRowsRejected)
{
	struct SBad
	{
		const char *Text;
		const char *ErrorPart;
		uint32 Line;
	};
	const SBad bad[] =
	{
		{ "08:00;09:00;eat;-;-", "expected at least 5 fields", 1 },
		{ "08:00;08:00;eat;-;-", "'from' must be before 'to'", 1 },
		{ "09:00;08:00;eat;-;-", "'from' must be before 'to'", 1 },
		{ "24:00;24:00;eat;-;-", "invalid 'from' time", 1 },
		{ "08:00;24:30;eat;-;-", "invalid 'to' time", 1 },
		{ "25:00;25:30;eat;-;-", "invalid 'from' time", 1 },
		{ "08:00;09:00;fight;-;-", "unknown activity", 1 },
		{ "08:00;09:00;eat;bad name;-", "invalid waypoint name", 1 },
		{ "08:00;09:00;eat;-;-;weight=0", "weight must be an integer in 1..255", 1 },
		{ "08:00;09:00;eat;-;-;weight=256", "weight must be an integer in 1..255", 1 },
		{ "08:00;09:00;eat;-;-;variant=256", "variant must be an integer in 0..255", 1 },
		{ "08:00;09:00;eat;-;-;p=1.5", "probability p must be a number in 0..1", 1 },
		{ "08:00;09:00;eat;-;-;p=-0.5", "probability p must be a number in 0..1", 1 },
		{ "08:00;09:00;eat;-;-;p=1e-1", "probability p must be a number in 0..1", 1 },
		{ "08:00;09:00;eat;-;-;day=any|festival", "invalid day mask", 1 },
		{ "08:00;09:00;eat;-;-;day=holiday", "invalid day mask", 1 },
		{ "08:00;09:00;eat;-;-;colour=red", "unknown option 'colour'", 1 },
		{ "08:00;09:00;eat;-;-;weight=2;weight=3", "duplicate option 'weight'", 1 },
		{ "08:00;09:00;eat;-;-;badoption", "is not key=value", 1 },
		{ "08:00;09:00;eat;-;-;;weight=2", "empty option field", 1 },
		// Overlap on same day type: second line reported.
		{ "08:00;12:00;work;-;-\n11:00;13:00;eat;-;-", "slot overlaps line 1", 2 },
		// Overlap via 'any' vs 'festival'.
		{ "08:00;12:00;work;-;-;day=any\n11:00;13:00;eat;-;-;day=festival", "slot overlaps line 1", 2 },
		// Duplicate variant of the same slot on a shared day type.
		{ "13:00;18:00;wander;-;-;variant=0;day=workday\n13:00;18:00;chat;-;-;variant=0;day=any", "duplicate variant 0 for slot 13:00-18:00 (first on line 1)", 2 },
		// Empty option.
		{ "08:00;09:00;eat;-;-;", "empty option field", 1 },
	};
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
	{
		SKaiSchedule table;
		std::string error;
		EXPECT_FALSE(parseTable(bad[i].Text, "bad.sched", table, error)) << "case " << i << ": " << bad[i].Text;
		EXPECT_NE(error.find(bad[i].ErrorPart), std::string::npos) << "case " << i << ": " << error;
		const std::string lineMarker = "bad.sched:" + std::to_string(bad[i].Line) + ":";
		EXPECT_NE(error.find(lineMarker), std::string::npos) << "case " << i << ": " << error;
	}
}

TEST(KaiScheduleRunner, NextBoundaryTick)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableRunner, "runner.sched", table, error)) << error;
	const uint16 expectedBoundaries[] = { 0, 360, 720, 780, 1080, 1320 };
	ASSERT_EQ(table.Boundaries.size(), (size_t)6);
	for (size_t i = 0; i < 6; ++i)
		EXPECT_EQ(table.Boundaries[i], expectedBoundaries[i]) << "index " << i;

	uint64 wake = 0;
	uint16 minute = 0;
	// From the start of the day the next boundary is 06:00 (360 min = 10800 ticks).
	ASSERT_TRUE(nextBoundaryTick(table, 0, wake, minute));
	EXPECT_EQ(wake, (uint64)10800);
	EXPECT_EQ(minute, (uint16)360);
	// One tick before the boundary: still 06:00.
	ASSERT_TRUE(nextBoundaryTick(table, 10799, wake, minute));
	EXPECT_EQ(wake, (uint64)10800);
	// Exactly on a boundary: strictly the following one (12:00 = 720 min = 21600 ticks).
	ASSERT_TRUE(nextBoundaryTick(table, 10800, wake, minute));
	EXPECT_EQ(wake, (uint64)21600);
	EXPECT_EQ(minute, (uint16)720);
	ASSERT_TRUE(nextBoundaryTick(table, 21600, wake, minute));
	EXPECT_EQ(wake, (uint64)23400);
	EXPECT_EQ(minute, (uint16)780);
	// 23:59 on day 0: next boundary is midnight (minute 0) at tick 43200.
	ASSERT_TRUE(nextBoundaryTick(table, 43170, wake, minute));
	EXPECT_EQ(wake, (uint64)43200);
	EXPECT_EQ(minute, (uint16)0);
	// Midnight on day 1: next boundary is 06:00 on day 1.
	ASSERT_TRUE(nextBoundaryTick(table, 43200, wake, minute));
	EXPECT_EQ(wake, (uint64)54000);
	EXPECT_EQ(minute, (uint16)360);

	// A table with no boundary at midnight ends the day at 08:00 and wraps to
	// 07:00 of the next day.
	SKaiSchedule early;
	ASSERT_TRUE(parseTable(TableRunnerEarly, "early.sched", early, error)) << error;
	ASSERT_EQ(early.Boundaries.size(), (size_t)2);
	ASSERT_TRUE(nextBoundaryTick(early, 25000, wake, minute)); // 08:00 day 0 was 14400
	EXPECT_EQ(wake, (uint64)43200 + 12600);
	EXPECT_EQ(minute, (uint16)420);

	// An empty schedule (only possible on a default-built value) has no boundary.
	SKaiSchedule empty;
	EXPECT_FALSE(nextBoundaryTick(empty, 0, wake, minute));
}

TEST(KaiScheduleRunner, TransitionsFireAtExactTick)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableRunner, "runner.sched", table, error)) << error;

	CKaiScheduleRunner runner;
	STransitionLog log;
	log.NowTick = 0;
	runner.registerNpc(42, &table, 0);
	EXPECT_TRUE(runner.isRegistered(42));
	EXPECT_EQ(runner.registeredCount(), (size_t)1);
	EXPECT_EQ(runner.nextWakeTick(42), (uint64)10800);

	// Walk every tick of one full day plus one tick. A transition fires only
	// at the exact boundary ticks, never in between.
	struct SExpected
	{
		uint64 Tick;
		uint16 Minute;
	};
	const SExpected expected[] =
	{
		{ 10800, 360 },   // 06:00
		{ 21600, 720 },   // 12:00
		{ 23400, 780 },   // 13:00
		{ 32400, 1080 },  // 18:00
		{ 39600, 1320 },  // 22:00
		{ 43200, 0 },     // midnight, next day
		{ 54000, 360 },   // 06:00, day 1
	};
	size_t nextExpected = 0;
	size_t totalEvents = 0;
	for (uint64 tick = 1; tick <= 54001; ++tick)
	{
		log.NowTick = tick;
		const size_t before = log.Events.size();
		const bool fired = runner.update(tick, &STransitionLog::callback, &log);
		const size_t added = log.Events.size() - before;
		if (nextExpected < sizeof(expected) / sizeof(expected[0]) && tick == expected[nextExpected].Tick)
		{
			ASSERT_TRUE(fired) << "tick " << tick;
			ASSERT_EQ(added, (size_t)1) << "tick " << tick;
			const STransitionLog::SEvent &event = log.Events.back();
			EXPECT_EQ(event.Alias, (uint32)42) << "tick " << tick;
			EXPECT_EQ(event.Minute, expected[nextExpected].Minute) << "tick " << tick;
			EXPECT_EQ(event.Tick, tick);
			++nextExpected;
		}
		else
		{
			EXPECT_FALSE(fired) << "unexpected transition at tick " << tick;
			EXPECT_EQ(added, (size_t)0) << "unexpected transition at tick " << tick;
		}
		totalEvents += added;
	}
	EXPECT_EQ(nextExpected, sizeof(expected) / sizeof(expected[0]));
	EXPECT_EQ(totalEvents, (size_t)7);
	EXPECT_EQ(runner.nextWakeTick(42), (uint64)54000 + (uint64)21600 - (uint64)10800); // 06:00 -> 12:00 day 1
}

TEST(KaiScheduleRunner, OrderRemoveResyncWrap)
{
	SKaiSchedule table;
	SKaiSchedule early;
	std::string error;
	ASSERT_TRUE(parseTable(TableRunner, "runner.sched", table, error)) << error;
	ASSERT_TRUE(parseTable(TableRunnerEarly, "early.sched", early, error)) << error;

	CKaiScheduleRunner runner;
	STransitionLog log;
	runner.registerNpc(7, &early, 0);   // first boundary 07:00 = 12600 ticks
	runner.registerNpc(42, &table, 0);  // first boundary 06:00 = 10800 ticks
	EXPECT_EQ(runner.pendingCount(), (size_t)2);

	// Both are due by 07:00: fired in tick order, not registration order.
	log.NowTick = 12600;
	ASSERT_TRUE(runner.update(12600, &STransitionLog::callback, &log));
	ASSERT_EQ(log.Events.size(), (size_t)2);
	EXPECT_EQ(log.Events[0].Alias, (uint32)42);
	EXPECT_EQ(log.Events[0].Minute, (uint16)360);
	EXPECT_EQ(log.Events[1].Alias, (uint32)7);
	EXPECT_EQ(log.Events[1].Minute, (uint16)420);
	EXPECT_EQ(runner.nextWakeTick(42), (uint64)21600); // 12:00 day 0
	EXPECT_EQ(runner.nextWakeTick(7), (uint64)14400);  // 08:00 day 0

	// Remove alias 7: its stale heap entry is skipped, only alias 42 fires.
	runner.unregisterNpc(7);
	EXPECT_FALSE(runner.isRegistered(7));
	EXPECT_EQ(runner.nextWakeTick(7), (uint64)0);
	log.Events.clear();
	log.NowTick = 21600;
	ASSERT_TRUE(runner.update(21600, &STransitionLog::callback, &log));
	ASSERT_EQ(log.Events.size(), (size_t)1);
	EXPECT_EQ(log.Events[0].Alias, (uint32)42);
	EXPECT_EQ(log.Events[0].Minute, (uint16)720);
	log.Events.clear();
	log.NowTick = 55800;
	runner.update(55800, &STransitionLog::callback, &log);
	for (size_t i = 0; i < log.Events.size(); ++i)
		EXPECT_NE(log.Events[i].Alias, (uint32)7);

	// Registering again arms the next boundary strictly after now (07:00 day 2).
	runner.registerNpc(7, &early, 55800);
	EXPECT_EQ(runner.nextWakeTick(7), (uint64)86400 + 12600);

	// Replacing a registration keeps only the new schedule's wake-up.
	runner.registerNpc(7, &table, 55800); // day 1 07:45 -> 12:00 day 1
	EXPECT_EQ(runner.nextWakeTick(7), (uint64)43200 + 21600);

	// Resync (clock jump): everything is re-armed strictly after now.
	runner.resync(20000); // day 0 11:06:40
	EXPECT_EQ(runner.nextWakeTick(42), (uint64)21600); // 12:00
	EXPECT_EQ(runner.nextWakeTick(7), (uint64)21600);
	runner.resync(21600); // exactly 12:00 -> next is 13:00
	EXPECT_EQ(runner.nextWakeTick(42), (uint64)23400);
	EXPECT_EQ(runner.nextWakeTick(7), (uint64)23400);

	// Registered late in the evening: wraps to midnight of the next day.
	CKaiScheduleRunner lateRunner;
	STransitionLog lateLog;
	lateRunner.registerNpc(42, &table, 41400); // 23:00 day 0
	EXPECT_EQ(lateRunner.nextWakeTick(42), (uint64)43200);
	lateLog.NowTick = 43200;
	lateRunner.update(43200, &STransitionLog::callback, &lateLog);
	ASSERT_EQ(lateLog.Events.size(), (size_t)1);
	EXPECT_EQ(lateLog.Events[0].Minute, (uint16)0);
	EXPECT_EQ(lateRunner.nextWakeTick(42), (uint64)54000);
}

TEST(KaiRoutine, InterruptResumeReclaimsSpot)
{
	// Waypoint intern order: wp_post = 1, wp_fire = 2, wp_well = 3.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableRunner, "runner.sched", table, error)) << error;

	KAI_FREEPOINT::CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	ASSERT_TRUE(spots.addSpot(100, 2));
	ASSERT_TRUE(spots.addSpot(100, 3));

	CKaiRoutineController npc;
	EXPECT_EQ(npc.deriveAt(360, KAI_DAY_WORKDAY, 10800), CKaiRoutineController::KAI_ROUTINE_NONE);
	npc.setSchedule(&table, 42);
	npc.setFreepoints(&spots, 100);

	// Spawn at 06:00: enters the work slot and holds wp_post (spot 1).
	EXPECT_EQ(npc.deriveAt(360, KAI_DAY_WORKDAY, 10800), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_TRUE(npc.hasSlot());
	EXPECT_EQ(npc.slot().Row->Activity, (uint8)KAI_ACT_WORK);
	EXPECT_EQ(npc.slot().From, (uint16)360);
	EXPECT_EQ(npc.slot().To, (uint16)720);
	EXPECT_EQ(npc.heldSpot(), (uint32)1);
	EXPECT_EQ(spots.ownerOf(100, 1, 10800), (uint32)42);
	EXPECT_EQ(spots.ownerOf(100, 2, 10800), KAI_FREEPOINT::KAI_FREEPOINT_FREE);

	// Boundary 12:00: switches from work to eat, releases wp_post (retention
	// grace for 42 until 21900), claims wp_fire.
	EXPECT_EQ(npc.onBoundary(720, KAI_DAY_WORKDAY, 21600), CKaiRoutineController::KAI_ROUTINE_SWITCH_SLOT);
	EXPECT_EQ(npc.slot().Row->Activity, (uint8)KAI_ACT_EAT);
	EXPECT_EQ(npc.heldSpot(), (uint32)2);
	EXPECT_EQ(spots.ownerOf(100, 1, 21600), (uint32)42); // grace reservation
	EXPECT_FALSE(spots.isHeldBy(100, 1, 42, 21600));
	EXPECT_EQ(spots.ownerOf(100, 1, 21900), KAI_FREEPOINT::KAI_FREEPOINT_FREE);
	EXPECT_EQ(spots.ownerOf(100, 2, 21600), (uint32)42);
	EXPECT_EQ(npc.renewLease(21600, 300), true);

	// Combat/dialogue interrupts while in the eat slot: slot left, spot
	// released into its retention grace until 21900.
	EXPECT_EQ(npc.interrupt(21600), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	EXPECT_TRUE(npc.isInterrupted());
	EXPECT_FALSE(npc.hasSlot());
	EXPECT_EQ(npc.heldSpot(), (uint32)0);
	EXPECT_FALSE(spots.isHeldBy(100, 2, 42, 21600));
	EXPECT_EQ(spots.ownerOf(100, 2, 21600), (uint32)42);
	EXPECT_EQ(spots.ownerOf(100, 2, 21900), KAI_FREEPOINT::KAI_FREEPOINT_FREE);
	// A second interrupt is a no-op.
	EXPECT_EQ(npc.interrupt(21600), CKaiRoutineController::KAI_ROUTINE_NONE);

	// While interrupted a boundary does not enter a slot.
	EXPECT_EQ(npc.onBoundary(780, KAI_DAY_WORKDAY, 23400), CKaiRoutineController::KAI_ROUTINE_NONE);
	EXPECT_FALSE(npc.hasSlot());
	EXPECT_EQ(npc.heldSpot(), (uint32)0);
	EXPECT_EQ(spots.ownerOf(100, 2, 23400), KAI_FREEPOINT::KAI_FREEPOINT_FREE);

	// Resume at 13:30 (810): not the slot left behind (eat), but the slot
	// valid now (chat, 13:00-18:00, wp_well = spot 3).
	EXPECT_EQ(npc.resume(810, KAI_DAY_WORKDAY, 24300), CKaiRoutineController::KAI_ROUTINE_RESUMED);
	EXPECT_FALSE(npc.isInterrupted());
	ASSERT_TRUE(npc.hasSlot());
	EXPECT_EQ(npc.slot().Row->Activity, (uint8)KAI_ACT_CHAT);
	EXPECT_EQ(npc.slot().From, (uint16)780);
	EXPECT_EQ(npc.slot().To, (uint16)1080);
	EXPECT_EQ(npc.slot().Row->Waypoint, (uint16)3);
	EXPECT_EQ(npc.heldSpot(), (uint32)3);
	EXPECT_EQ(spots.ownerOf(100, 3, 24300), (uint32)42);
	EXPECT_EQ(spots.ownerOf(100, 2, 24300), KAI_FREEPOINT::KAI_FREEPOINT_FREE);

	// Resume from a gap (18:30) is allowed but has no active slot and holds no spot.
	EXPECT_EQ(npc.interrupt(24300), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	EXPECT_FALSE(spots.isHeldBy(100, 3, 42, 24300));
	EXPECT_EQ(spots.ownerOf(100, 3, 24300), (uint32)42); // grace reservation
	EXPECT_EQ(spots.ownerOf(100, 3, 24600), KAI_FREEPOINT::KAI_FREEPOINT_FREE);
	EXPECT_EQ(npc.resume(1110, KAI_DAY_WORKDAY, 33300), CKaiRoutineController::KAI_ROUTINE_RESUMED);
	EXPECT_FALSE(npc.isInterrupted());
	EXPECT_FALSE(npc.hasSlot());
	EXPECT_EQ(npc.heldSpot(), (uint32)0);
	// Calling resume when not interrupted is a no-op.
	EXPECT_EQ(npc.resume(720, KAI_DAY_WORKDAY, 33300), CKaiRoutineController::KAI_ROUTINE_NONE);
	EXPECT_FALSE(npc.hasSlot());

	// Entering details:
	// Boundary into 22:00 sleep (waypoint `-`): enters without a spot.
	EXPECT_EQ(npc.onBoundary(1320, KAI_DAY_WORKDAY, 39600), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_EQ(npc.slot().Row->Activity, (uint8)KAI_ACT_SLEEP);
	EXPECT_EQ(npc.heldSpot(), (uint32)0);
	// Same slot again: no event, no change.
	EXPECT_EQ(npc.onBoundary(1350, KAI_DAY_WORKDAY, 40500), CKaiRoutineController::KAI_ROUTINE_NONE);
	EXPECT_EQ(npc.slot().Row->Activity, (uint8)KAI_ACT_SLEEP);
	// Midnight boundary 00:00: gap (no row 00:00-06:00), leaves the slot.
	EXPECT_EQ(npc.onBoundary(0, KAI_DAY_WORKDAY, 43200), CKaiRoutineController::KAI_ROUTINE_LEAVE_SLOT);
	EXPECT_FALSE(npc.hasSlot());

	// A spot held by another NPC at arrival is not stolen: slot active, no spot.
	EXPECT_EQ(spots.claim(100, 1, 77, 54000, 10000), KAI_FREEPOINT::KAI_CLAIM_OK);
	EXPECT_EQ(npc.onBoundary(360, KAI_DAY_WORKDAY, 54000), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_EQ(npc.slot().Row->Activity, (uint8)KAI_ACT_WORK);
	EXPECT_EQ(npc.heldSpot(), (uint32)0);
	EXPECT_EQ(spots.ownerOf(100, 1, 54000), (uint32)77);

	// Stop/despawn releases the spot into grace and clears slot and interrupt flag.
	EXPECT_EQ(npc.interrupt(54000), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	EXPECT_EQ(npc.resume(780, KAI_DAY_WORKDAY, 55800), CKaiRoutineController::KAI_ROUTINE_RESUMED);
	EXPECT_EQ(npc.heldSpot(), (uint32)3);
	EXPECT_EQ(npc.stop(55800), CKaiRoutineController::KAI_ROUTINE_STOPPED);
	EXPECT_FALSE(npc.hasSlot());
	EXPECT_FALSE(npc.isInterrupted());
	EXPECT_FALSE(spots.isHeldBy(100, 3, 42, 55800));
	EXPECT_EQ(spots.ownerOf(100, 3, 55800), (uint32)42); // grace reservation
	EXPECT_EQ(spots.ownerOf(100, 3, 56100), KAI_FREEPOINT::KAI_FREEPOINT_FREE);
	EXPECT_EQ(npc.stop(56100), CKaiRoutineController::KAI_ROUTINE_NONE);
}

TEST(KaiRoutine, RestartAtClockSlot)
{
	// NPC-44: no routine state is stored; a fresh controller derives its
	// slot from the clock at spawn/restart.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableRunner, "runner.sched", table, error)) << error;

	// Clock decomposition: 30 ticks per minute, 43200 ticks per day.
	EXPECT_EQ(ryzomDayOfTick(0), (uint32)0);
	EXPECT_EQ(ryzomMinuteOfTick(0), (uint16)0);
	EXPECT_EQ(ryzomMinuteOfTick(43199), (uint16)1439);
	EXPECT_EQ(ryzomDayOfTick(43200), (uint32)1);
	EXPECT_EQ(ryzomMinuteOfTick(43200), (uint16)0);
	EXPECT_EQ(ryzomDayOfTick(43200 + 25200), (uint32)1);
	EXPECT_EQ(ryzomMinuteOfTick(43200 + 25200), (uint16)840); // 14:00

	KAI_FREEPOINT::CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 3));

	// Before the restart the NPC was sitting in the 06:00 work slot.
	CKaiRoutineController before;
	before.setSchedule(&table, 42);
	before.setFreepoints(&spots, 100);
	EXPECT_EQ(before.deriveFromTick(10800, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_TRUE(before.hasSlot());
	EXPECT_EQ(before.slot().Row->Activity, (uint8)KAI_ACT_WORK);
	EXPECT_EQ(before.stop(10800), CKaiRoutineController::KAI_ROUTINE_STOPPED);

	// Restart at 14:00 (840 * 30 = 25200 ticks): the fresh controller derives
	// the 13:00-18:00 chat slot from the clock alone and claims the chat spot
	// again, with no stored slot, activity or interrupt flag.
	const uint64 tick14 = (uint64)14 * 60 * KAI_TICKS_PER_MINUTE;
	CKaiRoutineController restarted;
	restarted.setSchedule(&table, 42);
	restarted.setFreepoints(&spots, 100);
	EXPECT_EQ(restarted.deriveFromTick(tick14, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_TRUE(restarted.hasSlot());
	EXPECT_EQ(restarted.slot().From, (uint16)780);
	EXPECT_EQ(restarted.slot().To, (uint16)1080);
	EXPECT_EQ(restarted.slot().Row->Activity, (uint8)KAI_ACT_CHAT);
	EXPECT_EQ(restarted.heldSpot(), (uint32)3);
	EXPECT_EQ(spots.ownerOf(100, 3, tick14), (uint32)42);
	const size_t chatRow = restarted.slot().RowIndex;

	// Same result after a restart on another day at the same clock time:
	// day 5 14:00.
	const uint64 tickDay5 = (uint64)5 * KAI_DAY_IN_TICKS + tick14;
	restarted.stop(tick14);
	CKaiRoutineController day5;
	day5.setSchedule(&table, 42);
	day5.setFreepoints(&spots, 100);
	EXPECT_EQ(day5.deriveFromTick(tickDay5, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_TRUE(day5.hasSlot());
	EXPECT_EQ(day5.slot().RowIndex, chatRow);
	EXPECT_EQ(day5.slot().Row->Activity, (uint8)KAI_ACT_CHAT);
	EXPECT_EQ(day5.heldSpot(), (uint32)3);

	// 14:00 is inside the chat slot on both day types of the table.
	EXPECT_EQ(day5.slot().Row->DayMask, (uint8)KAI_DAY_ANY);
	size_t rowIndex = 999;
	ASSERT_TRUE(findSlotRow(table, 840, KAI_DAY_WORKDAY, rowIndex));
	EXPECT_EQ(rowIndex, day5.slot().RowIndex);
	ASSERT_TRUE(findSlotRow(table, 840, KAI_DAY_FESTIVAL, rowIndex));
	EXPECT_EQ(rowIndex, day5.slot().RowIndex);
	// 06:00 and 12:00 on workday map to the work and eat slots.
	ASSERT_TRUE(findSlotRow(table, 360, KAI_DAY_WORKDAY, rowIndex));
	EXPECT_EQ(table.Rows[rowIndex].Activity, (uint8)KAI_ACT_WORK);
	ASSERT_TRUE(findSlotRow(table, 720, KAI_DAY_WORKDAY, rowIndex));
	EXPECT_EQ(table.Rows[rowIndex].Activity, (uint8)KAI_ACT_EAT);
	// A gap has no slot row.
	EXPECT_FALSE(findSlotRow(table, 1110, KAI_DAY_WORKDAY, rowIndex));

	// Restart into a gap at 18:30: nothing active (and no spot held).
	day5.stop(tickDay5);
	EXPECT_FALSE(spots.isHeldBy(100, 3, 42, tickDay5));
	EXPECT_EQ(spots.ownerOf(100, 3, tickDay5), (uint32)42); // grace reservation
	EXPECT_EQ(spots.ownerOf(100, 3, tickDay5 + KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_GRACE_TICKS), KAI_FREEPOINT::KAI_FREEPOINT_FREE);
	CKaiRoutineController gap;
	gap.setSchedule(&table, 42);
	gap.setFreepoints(&spots, 100);
	EXPECT_EQ(gap.deriveFromTick(tick14 + 270 * KAI_TICKS_PER_MINUTE, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_NONE);
	EXPECT_FALSE(gap.hasSlot());
	EXPECT_EQ(gap.heldSpot(), (uint32)0);
}

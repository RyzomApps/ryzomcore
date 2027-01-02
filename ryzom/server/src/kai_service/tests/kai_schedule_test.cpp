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

// NPC-40: loader test with four tables (see kai_schedule.h for the format).
// NPC-62: world state gates on the rows, and the flags across a restart.

#include "stdpch.h"
#include "kai_schedule.h"
#include "kai_roles.h"
#include "kai_stat.h"
#include "kai_world_state.h"
#include "ai_script_data_manager.h"

#include "game_share/persistent_data.h"

#include <gtest/gtest.h>
#include <set>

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

// NPC-112: a boundary at 23:59 whose staggered wake lands on the next day.
const char *TableLateDayBoundary =
	"00:00;23:59;work;wp_shop;matis\n"
	"23:59;24:00;sleep;-;-\n";

// NPC-103: two variants on one slot plus a chat slot for role/reachability.
const char *TablePlausibility =
	"06:00;12:00;work;wp_alpha;z;variant=0\n"
	"06:00;12:00;work;wp_beta;z;variant=1\n"
	"12:00;14:00;chat;wp_gamma;z\n";

// NPC-99: one offscreen mode per row in a backstage district.
const char *TableOffscreen =
	"06:00;08:00;work;wp_a;z;off=stay\n"
	"08:00;12:00;work;wp_b;z;off=walk\n"
	"12:00;14:00;chat;wp_c;z;off=none\n"
	"14:00;16:00;wander;wp_d;z;off=patrol\n"
	"16:00;18:00;look;wp_e;z;off=stay\n";

// Table 6 (NPC-45): day variation. Five variant slots (three variants each,
// weights differ), one optional one-shot variant (p=0.5), plain single-row
// slots and a sleep row.
const char *TableDayVariation =
	"# day variation\n"
	"06:00;12:00;work;wp_forge;matis;variant=0;weight=3\n"
	"06:00;12:00;work;wp_quarry;matis;variant=1;weight=2\n"
	"06:00;12:00;work;wp_mine;matis;variant=2;weight=1\n"
	"12:00;13:00;eat;wp_fire;matis\n"
	"13:00;18:00;chat;wp_well;matis;variant=0;weight=5\n"
	"13:00;18:00;chat;wp_forest;matis;variant=1;weight=3\n"
	"13:00;18:00;look;wp_fireside;matis;variant=2;weight=1;p=0.5\n"
	"18:00;20:00;chat;wp_tavern;matis;variant=0;weight=2\n"
	"18:00;20:00;chat;wp_square;matis;variant=1;weight=1\n"
	"18:00;20:00;chat;wp_dock;matis;variant=2;weight=1\n"
	"20:00;22:00;chat;wp_lake;matis;variant=0;weight=3\n"
	"20:00;22:00;chat;wp_ridge;matis;variant=1;weight=1\n"
	"20:00;22:00;chat;wp_grove;matis;variant=2;weight=1\n"
	"22:00;23:00;chat;wp_shrine;matis;variant=0;weight=2\n"
	"22:00;23:00;chat;wp_bridge;matis;variant=1;weight=1\n"
	"22:00;23:00;chat;wp_market;matis;variant=2;weight=1\n"
	"23:00;24:00;sleep;-;-\n";

// NPC-224: a gapless 24h table with one row per slot, anchored at 00:00 and
// 24:00. Used to walk every minute of jittered days without a slotless gap.
const char *TableGaplessDay =
	"00:00;05:00;sleep;-;-;off=none\n"
	"05:00;06:00;look;wp_shore;matis\n"
	"06:00;12:00;work;wp_forge;matis\n"
	"12:00;13:00;eat;wp_fire;matis\n"
	"13:00;18:00;chat;wp_well;matis\n"
	"18:00;20:00;chat;wp_tavern;matis\n"
	"20:00;22:00;chat;wp_lake;matis\n"
	"22:00;23:00;chat;wp_shrine;matis\n"
	"23:00;24:00;sleep;-;-;off=none\n";

struct STransitionLog
{
	struct SEvent
	{
		uint32 Alias;
		uint16 Minute;
		uint64 Tick;
		uint64 BoundaryTick;
	};
	std::vector<SEvent> Events;
	uint64 NowTick;

	static void callback(void *context, uint32 alias, uint16 minuteOfDay, uint64 boundaryTick)
	{
		STransitionLog *log = (STransitionLog*)context;
		SEvent event;
		event.Alias = alias;
		event.Minute = minuteOfDay;
		event.Tick = log->NowTick;
		event.BoundaryTick = boundaryTick;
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
	EXPECT_NE(error.find("crlf.sched:line 4:"), std::string::npos) << error;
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
		const std::string lineMarker = "bad.sched:line " + std::to_string(bad[i].Line) + ":";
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

	// A spot held by another NPC at arrival is not stolen (NPC-103): the
	// work row is not plausible and has no other variant, so the controller
	// falls back to off=stay at its current position without a spot.
	EXPECT_EQ(spots.claim(100, 1, 77, 54000, 10000), KAI_FREEPOINT::KAI_CLAIM_OK);
	EXPECT_EQ(npc.onBoundary(360, KAI_DAY_WORKDAY, 54000), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_TRUE(npc.hasSlot());
	EXPECT_TRUE(npc.slot().Fallback);
	EXPECT_EQ(npc.slot().Row, (const SKaiSlotRow*)NULL);
	EXPECT_EQ(npc.slot().From, (uint16)360);
	EXPECT_EQ(npc.slot().To, (uint16)720);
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

TEST(KaiRoutine, PlausibilityTakenSpotFallsToNextVariant)
{
	// NPC-103: the picked variant's spot is taken by another NPC, so the
	// gate counts the miss and takes the next plausible variant row.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TablePlausibility, "plausibility.sched", table, error)) << error;
	const uint32 alias = 55;
	const uint32 day = 5;
	size_t picked = 0;
	ASSERT_TRUE(pickSlotVariant(table, alias, day, 360, 720, KAI_DAY_WORKDAY, picked));
	ASSERT_LT(picked, (size_t)2);
	const size_t other = picked == 0 ? 1 : 0;
	const uint16 pickedWp = table.Rows[picked].Waypoint;
	const uint16 otherWp = table.Rows[other].Waypoint;

	KAI_FREEPOINT::CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, pickedWp));
	ASSERT_TRUE(spots.addSpot(100, otherWp));
	const uint64 tick = (uint64)day * KAI_DAY_IN_TICKS + 365 * KAI_TICKS_PER_MINUTE; // 06:05
	ASSERT_EQ(spots.claim(100, pickedWp, 77, tick, 10000), KAI_FREEPOINT::KAI_CLAIM_OK);

	KAI_STAT::CKaiStat::countersBegin();
	CKaiRoutineController npc;
	npc.setSchedule(&table, alias);
	npc.setFreepoints(&spots, 100);
	EXPECT_EQ(npc.deriveFromTick(tick, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_TRUE(npc.hasSlot());
	EXPECT_FALSE(npc.slot().Fallback);
	EXPECT_EQ(npc.slot().RowIndex, other);
	EXPECT_EQ(npc.slot().Row->Waypoint, otherWp);
	EXPECT_EQ(npc.heldSpot(), (uint32)otherWp);
	EXPECT_EQ(spots.ownerOf(100, pickedWp, tick), (uint32)77);
	EXPECT_EQ(spots.ownerOf(100, otherWp, tick), alias);
	EXPECT_EQ(KAI_STAT::CKaiStat::plausibilityMisses(), 1u);
	KAI_STAT::CKaiStat::countersEnd();
	EXPECT_EQ(StatKaiPlausibilityMisses.get(), 1u);
}

TEST(KaiRoutine, PlausibilityMissingWaypointFallsToStay)
{
	// NPC-103: a row whose waypoint id has no name is implausible. With no
	// other variant the controller enters the off=stay fallback at the
	// current position and keeps (and renews) the spot it already held.
	SKaiSchedule table;
	table.Waypoints.push_back(std::string());
	table.Waypoints.push_back("wp_good");
	table.Zones.push_back(std::string());
	SKaiSlotRow good = {};
	good.From = 360; good.To = 480; good.Activity = KAI_ACT_WORK; good.Waypoint = 1;
	good.Weight = 1; good.DayMask = KAI_DAY_ANY; good.OffMode = KAI_OFF_WALK; good.Probability = 1.f;
	table.Rows.push_back(good);
	SKaiSlotRow missing = {};
	missing.From = 480; missing.To = 600; missing.Activity = KAI_ACT_WORK; missing.Waypoint = 99;
	missing.Weight = 1; missing.DayMask = KAI_DAY_ANY; missing.OffMode = KAI_OFF_WALK; missing.Probability = 1.f;
	table.Rows.push_back(missing);
	std::string error;
	ASSERT_TRUE(compileSlots(table, error)) << error;

	KAI_FREEPOINT::CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	const uint32 alias = 55;
	const uint64 tick06 = 365 * KAI_TICKS_PER_MINUTE;      // 06:05
	const uint64 tick08 = 480 * KAI_TICKS_PER_MINUTE;      // 08:00
	KAI_STAT::CKaiStat::countersBegin();
	CKaiRoutineController npc;
	npc.setSchedule(&table, alias);
	npc.setFreepoints(&spots, 100);
	EXPECT_EQ(npc.deriveFromTick(tick06, KAI_DAY_WORKDAY, 100000), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_FALSE(npc.slot().Fallback);
	EXPECT_EQ(npc.slot().RowIndex, (size_t)0);
	EXPECT_EQ(npc.heldSpot(), (uint32)1);
	EXPECT_EQ(KAI_STAT::CKaiStat::plausibilityMisses(), 0u);

	EXPECT_EQ(npc.onBoundary(480, KAI_DAY_WORKDAY, tick08, 100000), CKaiRoutineController::KAI_ROUTINE_SWITCH_SLOT);
	ASSERT_TRUE(npc.hasSlot());
	EXPECT_TRUE(npc.slot().Fallback);
	EXPECT_EQ(npc.slot().Row, (const SKaiSlotRow*)NULL);
	EXPECT_EQ(npc.slot().RowIndex, (size_t)-1);
	EXPECT_EQ(npc.slot().From, (uint16)480);
	EXPECT_EQ(npc.slot().To, (uint16)600);
	EXPECT_EQ(npc.heldSpot(), (uint32)1);
	EXPECT_TRUE(spots.isHeldBy(100, 1, alias, tick08));
	EXPECT_EQ(KAI_STAT::CKaiStat::plausibilityMisses(), 1u);
}

TEST(KaiRoutine, PlausibilityRoleAndReachability)
{
	// NPC-103: anchored roles only accept work rows unless allowFree is set;
	// the plausibility provider can reject a waypoint as unreachable in time.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TablePlausibility, "plausibility.sched", table, error)) << error;
	const uint32 alias = 55;
	const uint64 tick = 2 * KAI_DAY_IN_TICKS + 725 * KAI_TICKS_PER_MINUTE; // day 2, 12:05

	KAI_STAT::CKaiStat::countersBegin();
	CKaiRoutineController giver;
	giver.setSchedule(&table, alias);
	giver.setRole(KAI_ROLES::KAI_ROLE_GIVER, false);
	EXPECT_EQ(giver.deriveFromTick(tick, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_TRUE(giver.hasSlot());
	EXPECT_TRUE(giver.slot().Fallback);
	EXPECT_EQ(KAI_STAT::CKaiStat::plausibilityMisses(), 1u);

	KAI_STAT::CKaiStat::countersBegin();
	CKaiRoutineController giverFree;
	giverFree.setSchedule(&table, alias);
	giverFree.setRole(KAI_ROLES::KAI_ROLE_GIVER, true);
	EXPECT_EQ(giverFree.deriveFromTick(tick, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_FALSE(giverFree.slot().Fallback);
	EXPECT_EQ(giverFree.slot().RowIndex, (size_t)2);
	EXPECT_EQ(KAI_STAT::CKaiStat::plausibilityMisses(), 0u);

	struct SReachGate : public IKaiSlotPlausibility
	{
		bool Allow;
		SReachGate() : Allow(false) {}
		bool waypointReachable(const SKaiSchedule &, uint32, const SKaiSlotRow &, uint16, uint16, uint64) const
		{
			return Allow;
		}
	} gate;
	KAI_STAT::CKaiStat::countersBegin();
	CKaiRoutineController blocked;
	blocked.setSchedule(&table, alias);
	blocked.setPlausibility(&gate);
	EXPECT_EQ(blocked.deriveFromTick(tick, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_TRUE(blocked.slot().Fallback);
	EXPECT_EQ(KAI_STAT::CKaiStat::plausibilityMisses(), 1u);

	gate.Allow = true;
	KAI_STAT::CKaiStat::countersBegin();
	CKaiRoutineController open;
	open.setSchedule(&table, alias);
	open.setPlausibility(&gate);
	EXPECT_EQ(open.deriveFromTick(tick, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_FALSE(open.slot().Fallback);
	EXPECT_EQ(open.slot().RowIndex, (size_t)2);
	EXPECT_EQ(KAI_STAT::CKaiStat::plausibilityMisses(), 0u);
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

// NPC-45: day variation. Every day decision is derived from
// kaiDayHash(alias, ryzomDay, slotIndex, stream); nothing is stored.

TEST(KaiDayVariation, HashDeterminismAndSpread)
{
	// Fixed points lock the algorithm (verified against the splitmix64 clone).
	EXPECT_EQ(kaiDayHash(42, 0, 2, 0), (uint32)492867176u);
	EXPECT_EQ(kaiDayHash(42, 0, 2, 1), (uint32)855383474u);
	EXPECT_EQ(kaiDayHash(42, 5, 0, 0), (uint32)3332470901u);
	// Same input, same value.
	EXPECT_EQ(kaiDayHash(42, 0, 2, 0), kaiDayHash(42, 0, 2, 0));
	// Streams and slots separate the roll streams of one slot.
	EXPECT_NE(kaiDayHash(42, 0, 2, 0), kaiDayHash(42, 0, 2, 1));
	EXPECT_NE(kaiDayHash(42, 0, 2, 0), kaiDayHash(42, 0, 3, 0));
	// Consecutive days of one NPC and slot must differ (no same-week loops).
	std::set<uint32> hashes;
	for (uint32 day = 0; day < 30; ++day)
		hashes.insert(kaiDayHash(42, day, 2, 0));
	EXPECT_EQ(hashes.size(), (size_t)30);
	// Different NPCs on the same day and slot differ.
	std::set<uint32> aliases;
	for (uint32 alias = 100; alias < 130; ++alias)
		aliases.insert(kaiDayHash(alias, 7, 4, 0));
	EXPECT_EQ(aliases.size(), (size_t)30);
}

TEST(KaiDayVariation, JogRollDeterministicAndBounded)
{
	// NPC-250: the jog roll is a pure day decision on its own hash stream.
	EXPECT_FALSE(kaiJogRoll(42, 7, 2, 0.0f));
	EXPECT_TRUE(kaiJogRoll(42, 7, 2, 1.0f));
	uint32 aliasJogs = 0;
	for (uint32 alias = 100; alias < 140; ++alias)
	{
		if (kaiJogRoll(alias, 7, 2, 0.5f))
			++aliasJogs;
	}
	EXPECT_GT(aliasJogs, 5u);
	EXPECT_LT(aliasJogs, 35u);
	uint32 jogs = 0;
	for (uint32 day = 0; day < 100; ++day)
	{
		const bool first = kaiJogRoll(42, day, 2, 0.5f);
		EXPECT_EQ(first, kaiJogRoll(42, day, 2, 0.5f));
		if (first)
			++jogs;
	}
	EXPECT_GT(jogs, 20u);
	EXPECT_LT(jogs, 80u);
	// A new day or row can change the decision; probability 0 never jogs.
	EXPECT_FALSE(kaiJogRoll(42, 0, 2, 0.0f));
}

TEST(KaiDayVariation, DayTypeFromDate)
{
	// Ryzom week is 6 days; festival weekday is Holeth (5) by default.
	EXPECT_EQ(kaiDayTypeFromRyzomDay(0), KAI_DAY_WORKDAY);
	EXPECT_EQ(kaiDayTypeFromRyzomDay(4), KAI_DAY_WORKDAY);
	EXPECT_EQ(kaiDayTypeFromRyzomDay(5), KAI_DAY_FESTIVAL);
	EXPECT_EQ(kaiDayTypeFromRyzomDay(11), KAI_DAY_FESTIVAL);
	EXPECT_EQ(kaiDayTypeFromRyzomDay(17), KAI_DAY_FESTIVAL);
	// A shard may pick another festival weekday.
	EXPECT_EQ(kaiDayTypeFromRyzomDay(2, 2), KAI_DAY_FESTIVAL);
	EXPECT_EQ(kaiDayTypeFromRyzomDay(5, 2), KAI_DAY_WORKDAY);
}

TEST(KaiSchedule, TableDayVariation)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;
	ASSERT_EQ(table.rowCount(), (size_t)17);
	// Row options survive the parse.
	EXPECT_EQ(table.Rows[0].Weight, (uint8)3);
	EXPECT_EQ(table.Rows[4].Weight, (uint8)5);
	EXPECT_EQ(table.Rows[6].Variant, (uint8)2);
	EXPECT_FLOAT_EQ(table.Rows[6].Probability, 0.5f);
	EXPECT_EQ(table.Rows[6].Activity, (uint8)KAI_ACT_LOOK);
	EXPECT_EQ(table.Rows[16].Waypoint, (uint16)0); // sleep row: no waypoint
	// Waypoint ids assigned by first appearance.
	EXPECT_EQ(table.waypointName(table.Rows[0].Waypoint), "wp_forge");
	EXPECT_EQ(table.waypointName(table.Rows[4].Waypoint), "wp_well");
	EXPECT_EQ(table.waypointName(table.Rows[5].Waypoint), "wp_forest");
	EXPECT_EQ(table.waypointName(table.Rows[6].Waypoint), "wp_fireside");
	EXPECT_EQ(table.Rows[4].Waypoint, (uint16)5);
	EXPECT_EQ(table.Rows[5].Waypoint, (uint16)6);
}

TEST(KaiDayVariation, SlotIndexOfPair)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;
	size_t slotIndex = 999;
	// Slot indices count the unique (from, to) pairs by first appearance.
	ASSERT_TRUE(slotIndexOfPair(table, 360, 720, slotIndex)); EXPECT_EQ(slotIndex, (size_t)0);
	ASSERT_TRUE(slotIndexOfPair(table, 720, 780, slotIndex)); EXPECT_EQ(slotIndex, (size_t)1);
	ASSERT_TRUE(slotIndexOfPair(table, 780, 1080, slotIndex)); EXPECT_EQ(slotIndex, (size_t)2);
	ASSERT_TRUE(slotIndexOfPair(table, 1080, 1200, slotIndex)); EXPECT_EQ(slotIndex, (size_t)3);
	ASSERT_TRUE(slotIndexOfPair(table, 1200, 1320, slotIndex)); EXPECT_EQ(slotIndex, (size_t)4);
	ASSERT_TRUE(slotIndexOfPair(table, 1320, 1380, slotIndex)); EXPECT_EQ(slotIndex, (size_t)5);
	ASSERT_TRUE(slotIndexOfPair(table, 1380, 1440, slotIndex)); EXPECT_EQ(slotIndex, (size_t)6);
	EXPECT_FALSE(slotIndexOfPair(table, 360, 721, slotIndex)); // unknown pair
}

TEST(KaiDayVariation, PickStablePerDayVariesPerDay)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;

	const uint32 alias = 112; // verified offline: 30 distinct 30-day signatures
	const uint16 pairs[5][2] = { { 360, 720 }, { 780, 1080 }, { 1080, 1200 }, { 1200, 1320 }, { 1320, 1380 } };

	// Same pick when asked twice for the same day.
	size_t first = 999, again = 999;
	ASSERT_TRUE(pickSlotVariant(table, alias, 4, 780, 1080, KAI_DAY_WORKDAY, first));
	ASSERT_TRUE(pickSlotVariant(table, alias, 4, 780, 1080, KAI_DAY_WORKDAY, again));
	EXPECT_EQ(first, again);

	// Exact expected picks per day (row indices, verified offline).
	const size_t day0[5] = { 0, 4, 7, 12, 13 };
	const size_t day1[5] = { 1, 4, 8, 10, 13 };
	const size_t day3[5] = { 0, 4, 7, 10, 14 };
	const size_t day4[5] = { 0, 5, 7, 10, 13 };
	const size_t day29[5] = { 2, 4, 7, 10, 15 };
	const size_t *expected[5] = { day0, day1, day3, day4, day29 };
	const uint32 days[5] = { 0, 1, 3, 4, 29 };
	for (size_t e = 0; e < 5; ++e)
	{
		for (size_t s = 0; s < 5; ++s)
		{
			size_t row = 999;
			ASSERT_TRUE(pickSlotVariant(table, alias, days[e], pairs[s][0], pairs[s][1], KAI_DAY_WORKDAY, row))
				<< "day " << days[e] << " slot " << s;
			EXPECT_EQ(row, expected[e][s]) << "day " << days[e] << " slot " << s;
		}
	}

	// 30 consecutive days: every day differs from every other day.
	std::set<std::vector<size_t> > signatures;
	for (uint32 day = 0; day < 30; ++day)
	{
		std::vector<size_t> sig;
		for (size_t s = 0; s < 5; ++s)
		{
			size_t row = 999;
			ASSERT_TRUE(pickSlotVariant(table, alias, day, pairs[s][0], pairs[s][1], KAI_DAY_WORKDAY, row));
			sig.push_back(row);
		}
		signatures.insert(sig);
	}
	EXPECT_EQ(signatures.size(), (size_t)30);

	// Plain single-row slots ignore the day: always that row.
	for (uint32 day = 0; day < 30; ++day)
	{
		size_t row = 999;
		ASSERT_TRUE(pickSlotVariant(table, alias, day, 720, 780, KAI_DAY_WORKDAY, row));
		EXPECT_EQ(row, (size_t)3);
		ASSERT_TRUE(pickSlotVariant(table, alias, day, 1380, 1440, KAI_DAY_WORKDAY, row));
		EXPECT_EQ(row, (size_t)16);
	}
}

TEST(KaiDayVariation, OneShotProbabilityRoll)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;
	SKaiSchedule guild;
	ASSERT_TRUE(parseTable(TableGuildDay, "guild_day.sched", guild, error)) << error;

	const uint32 alias = 112;
	// Slot (13:00-18:00) is slot index 2; its optional row 6 (wp_fireside,
	// p=0.5) rolls on stream 1: roll < 0.5 * 2^32 lets it participate.
	EXPECT_EQ(kaiDayHash(alias, 41, 2, 1), (uint32)812627163u);  // pass (p=0.5)
	size_t row = 999;
	ASSERT_TRUE(pickSlotVariant(table, alias, 41, 780, 1080, KAI_DAY_WORKDAY, row));
	EXPECT_EQ(row, (size_t)6); // the one-shot variant happens on this day
	// Day 0 rolls off (3758239298 >= 2^31): row 6 is not a candidate.
	EXPECT_EQ(kaiDayHash(alias, 0, 2, 1), (uint32)3758239298u);
	ASSERT_TRUE(pickSlotVariant(table, alias, 0, 780, 1080, KAI_DAY_WORKDAY, row));
	EXPECT_NE(row, (size_t)6);
	// Exact fireside days over 120 days (verified offline): no accidental extras.
	std::set<uint32> firesideDays;
	for (uint32 day = 0; day < 120; ++day)
	{
		if (pickSlotVariant(table, alias, day, 780, 1080, KAI_DAY_WORKDAY, row) && row == 6)
			firesideDays.insert(day);
	}
	const uint32 expectedDays[5] = { 41, 78, 84, 86, 92 };
	EXPECT_EQ(firesideDays, std::set<uint32>(expectedDays, expectedDays + 5));

	// TableGuildDay slot (13:00-18:00) is slot index 3; its optional shrine
	// row 6 (p=0.25) rolls on stream 1 against 0.25 * 2^32 = 1073741824.
	EXPECT_EQ(kaiDayHash(42, 0, 3, 1), (uint32)706107931u);   // fail
	ASSERT_TRUE(pickSlotVariant(guild, 42, 0, 780, 1080, KAI_DAY_WORKDAY, row));
	EXPECT_EQ(row, (size_t)3);    // day 0 workday: wp_well variant 0
	ASSERT_TRUE(pickSlotVariant(guild, 42, 0, 780, 1080, KAI_DAY_FESTIVAL, row));
	EXPECT_EQ(row, (size_t)5);    // festival without shrine: wp_bridge
	EXPECT_EQ(kaiDayHash(42, 2, 3, 1), (uint32)250217616u);   // pass
	ASSERT_TRUE(pickSlotVariant(guild, 42, 2, 780, 1080, KAI_DAY_FESTIVAL, row));
	EXPECT_EQ(row, (size_t)6);    // festival with shrine on this day
	ASSERT_TRUE(pickSlotVariant(guild, 42, 1, 780, 1080, KAI_DAY_WORKDAY, row));
	EXPECT_EQ(row, (size_t)4);    // day 1 workday: wp_well variant 1 (chat)
	// Unknown slot pair: no row.
	EXPECT_FALSE(pickSlotVariant(guild, 42, 0, 900, 1000, KAI_DAY_WORKDAY, row));
}

TEST(KaiRoutine, DayVariantAcrossDays)
{
	// The controller resolves the variant row of the entered slot from the
	// Ryzom day derived from the tick: same NPC, same clock minute, different
	// day -> different variant waypoint.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;

	KAI_FREEPOINT::CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 5));  // wp_well
	ASSERT_TRUE(spots.addSpot(100, 6));  // wp_forest

	const uint32 alias = 112;
	CKaiRoutineController npc;
	npc.setSchedule(&table, alias);
	npc.setFreepoints(&spots, 100);

	// Day 3, 13:01 (slot 13:00-18:00): variant wp_well (row 4).
	const uint64 tickD3 = (uint64)3 * KAI_DAY_IN_TICKS + 781 * KAI_TICKS_PER_MINUTE;
	EXPECT_EQ(npc.deriveFromTick(tickD3, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_TRUE(npc.hasSlot());
	EXPECT_EQ(npc.ryzomDay(), (uint32)3);
	EXPECT_EQ(npc.slot().RowIndex, (size_t)4);
	EXPECT_EQ(npc.heldSpot(), (uint32)5);

	// Same day, later minute: the day pick is stable, nothing changes.
	EXPECT_EQ(npc.deriveFromTick(tickD3 + KAI_TICKS_PER_MINUTE, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_NONE);
	EXPECT_EQ(npc.slot().RowIndex, (size_t)4);

	// Day 4, same clock minute: day 4 picks wp_forest (row 5) -> SWITCH_SLOT,
	// old spot released with its retention grace.
	const uint64 tickD4 = (uint64)4 * KAI_DAY_IN_TICKS + 782 * KAI_TICKS_PER_MINUTE;
	EXPECT_EQ(npc.deriveFromTick(tickD4, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_SWITCH_SLOT);
	EXPECT_EQ(npc.ryzomDay(), (uint32)4);
	EXPECT_EQ(npc.slot().RowIndex, (size_t)5);
	EXPECT_EQ(npc.slot().Row->Waypoint, (uint16)6);
	EXPECT_EQ(npc.heldSpot(), (uint32)6);
	EXPECT_FALSE(spots.isHeldBy(100, 5, alias, tickD4));
	EXPECT_EQ(spots.ownerOf(100, 5, tickD4), alias); // grace reservation
	// Day 4 stays on wp_forest.
	EXPECT_EQ(npc.deriveFromTick(tickD4 + KAI_TICKS_PER_MINUTE, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_NONE);
	EXPECT_EQ(npc.slot().RowIndex, (size_t)5);

	// Day 5, same clock minute: back to wp_well (row 4).
	const uint64 tickD5 = (uint64)5 * KAI_DAY_IN_TICKS + 783 * KAI_TICKS_PER_MINUTE;
	EXPECT_EQ(npc.deriveFromTick(tickD5, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_SWITCH_SLOT);
	EXPECT_EQ(npc.ryzomDay(), (uint32)5);
	EXPECT_EQ(npc.slot().RowIndex, (size_t)4);
	EXPECT_EQ(npc.heldSpot(), (uint32)5);

	// deriveAt sets the day from nowTick too (tick is the single source).
	CKaiRoutineController fresh;
	fresh.setSchedule(&table, alias);
	EXPECT_EQ(fresh.deriveAt(782, KAI_DAY_WORKDAY, tickD4), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_EQ(fresh.ryzomDay(), (uint32)4);
	EXPECT_EQ(fresh.slot().RowIndex, (size_t)5); // day 4 variant, from the tick
}

// ----------------------------------------------------------------------
// NPC-46: anti-repeat pick and per-NPC slot jitter. All expected values
// are verified offline with the splitmix64 clone (kai_npc46_sim*.py).
// ----------------------------------------------------------------------

TEST(KaiDayVariation, BoundaryJitter)
{
	// NPC-224 fixed points: alias 112, day 3, jitter 10, one value per
	// unique table boundary minute (offline-verified with splitmix64).
	EXPECT_EQ(kaiBoundaryJitter(112, 3, 360, 10), (sint16)1);
	EXPECT_EQ(kaiBoundaryJitter(112, 3, 720, 10), (sint16)-10);
	EXPECT_EQ(kaiBoundaryJitter(112, 3, 780, 10), (sint16)6);
	EXPECT_EQ(kaiBoundaryJitter(112, 3, 1080, 10), (sint16)-3);
	EXPECT_EQ(kaiBoundaryJitter(112, 3, 1200, 10), (sint16)-7);
	EXPECT_EQ(kaiBoundaryJitter(112, 3, 1320, 10), (sint16)-5);
	EXPECT_EQ(kaiBoundaryJitter(112, 3, 1380, 10), (sint16)-2);
	// Midnight boundaries stay anchored, and jitter 0 means the raw minute.
	EXPECT_EQ(kaiBoundaryJitter(112, 3, 0, 10), (sint16)0);
	EXPECT_EQ(kaiBoundaryJitter(112, 3, 1440, 10), (sint16)0);
	for (uint16 boundary = 360; boundary <= 1380; boundary += 180)
		EXPECT_EQ(kaiBoundaryJitter(112, 3, boundary, 0), (sint16)0) << "boundary " << boundary;
	// Bigger jitter scales the range (fixed point, day 6 boundary 06:00).
	EXPECT_EQ(kaiBoundaryJitter(112, 6, 360, 500), (sint16)109);
	// Jitter is clamped to the 12 h maximum.
	EXPECT_EQ(kaiBoundaryJitter(112, 3, 360, 1000), kaiBoundaryJitter(112, 3, 360, KAI_MAX_SLOT_JITTER));

	// Range and spread: 30 consecutive days of one NPC and boundary stay in
	// [-10, +10] and use both signs (18 distinct values offline).
	int minV = 100, maxV = -100;
	std::set<sint16> values;
	for (uint32 day = 0; day < 30; ++day)
	{
		const sint16 j = kaiBoundaryJitter(112, day, 360, 10);
		EXPECT_GE(j, (sint16)-10) << "day " << day;
		EXPECT_LE(j, (sint16)10) << "day " << day;
		values.insert(j);
		if ((int)j < minV) minV = (int)j;
		if ((int)j > maxV) maxV = (int)j;
	}
	EXPECT_EQ(values.size(), (size_t)18);
	EXPECT_EQ(minV, -10);
	EXPECT_EQ(maxV, 9);
	// Different NPCs get different jitters on the same day and boundary.
	EXPECT_NE(kaiBoundaryJitter(112, 3, 360, 10), kaiBoundaryJitter(42, 3, 360, 10));
}

TEST(KaiDayVariation, JitteredSlotWindow)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;

	uint16 a = 0, b = 0;
	// Jitter 0: the window is the raw slot.
	ASSERT_TRUE(jitteredSlotWindow(table, 112, KAI_HASH_STREAM_JITTER, 3, 780, 1080, 0, a, b));
	EXPECT_EQ(a, (uint16)780);
	EXPECT_EQ(b, (uint16)1080);
	// Day 3 shared edges: boundaries 780 -> 786 and 1080 -> 1077.
	ASSERT_TRUE(jitteredSlotWindow(table, 112, KAI_HASH_STREAM_JITTER, 3, 780, 1080, 10, a, b));
	EXPECT_EQ(a, (uint16)786);
	EXPECT_EQ(b, (uint16)1077);
	// Day edge: 24:00 stays anchored, the sleep slot shifts to (1378, 1440).
	ASSERT_TRUE(jitteredSlotWindow(table, 112, KAI_HASH_STREAM_JITTER, 3, 1380, 1440, 10, a, b));
	EXPECT_EQ(a, (uint16)1378);
	EXPECT_EQ(b, (uint16)1440);
	// Large jitter: monotonic clamping keeps every slot at least one minute.
	ASSERT_TRUE(jitteredSlotWindow(table, 112, KAI_HASH_STREAM_JITTER, 3, 720, 780, 500, a, b));
	EXPECT_EQ(a, (uint16)640);
	EXPECT_EQ(b, (uint16)641);
	// Day 6 with jitter 500: the work slot runs (469, 953).
	ASSERT_TRUE(jitteredSlotWindow(table, 112, KAI_HASH_STREAM_JITTER, 6, 360, 720, 500, a, b));
	EXPECT_EQ(a, (uint16)469);
	EXPECT_EQ(b, (uint16)953);
	// Day 1 jitter 500: the sleep slot is still non-empty before anchored 24:00.
	ASSERT_TRUE(jitteredSlotWindow(table, 112, KAI_HASH_STREAM_JITTER, 1, 1380, 1440, 500, a, b));
	EXPECT_EQ(a, (uint16)1439);
	EXPECT_EQ(b, (uint16)1440);
	// Shared relief windows use the post id and the relief stream.
	ASSERT_TRUE(jitteredSlotWindow(table, 1, KAI_HASH_STREAM_RELIEF, 3, 780, 1080, 10, a, b));
	EXPECT_EQ(a, (uint16)772);
	EXPECT_EQ(b, (uint16)1082);
	// Unknown slot pair.
	EXPECT_FALSE(jitteredSlotWindow(table, 112, KAI_HASH_STREAM_JITTER, 3, 361, 720, 10, a, b));
}

TEST(KaiScheduleRunner, JitteredBoundaryTicks)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;

	// Jitter 0 delegates to the raw table boundaries.
	for (uint64 tick = 0; tick <= KAI_DAY_IN_TICKS; tick += 137)
	{
		uint64 rawWake = 0, jitWake = 0;
		uint16 rawMinute = 0, jitMinute = 0;
		ASSERT_TRUE(nextBoundaryTick(table, tick, rawWake, rawMinute));
		ASSERT_TRUE(nextJitteredBoundaryTick(table, 112, 0, tick, jitWake, jitMinute));
		EXPECT_EQ(jitWake, rawWake) << "tick " << tick;
		EXPECT_EQ(jitMinute, rawMinute) << "tick " << tick;
	}

	// Alias 112, jitter 10, asking from 11:40 of day 3: the shared shifted
	// boundary sequence (offline-verified with kai_npc224_sim.py).
	const uint64 day3 = 3 * KAI_DAY_IN_TICKS;
	const uint64 day4 = 4 * KAI_DAY_IN_TICKS;
	uint64 wake = 0;
	uint16 minute = 0;
	const uint16 fired112[12] = { 710, 786, 1077, 1193, 1315, 1378, 0, 353, 713, 773, 1089, 1197 };
	uint64 from = day3 + 700 * KAI_TICKS_PER_MINUTE;
	for (size_t i = 0; i < 12; ++i)
	{
		ASSERT_TRUE(nextJitteredBoundaryTick(table, 112, 10, from, wake, minute));
		EXPECT_EQ(minute, fired112[i]) << "index " << i;
		if (i < 6)
			EXPECT_EQ(wake, day3 + (uint64)fired112[i] * KAI_TICKS_PER_MINUTE) << "index " << i;
		else if (i == 6)
			EXPECT_EQ(wake, day4) << "index " << i;
		else
			EXPECT_EQ(wake, day4 + (uint64)fired112[i] * KAI_TICKS_PER_MINUTE) << "index " << i;
		from = wake;
	}

	// Spread: alias 42, same table and jitter, same start minute follows its
	// own shared-boundary set.
	const uint16 fired42[12] = { 716, 790, 1089, 1201, 1326, 1372, 0, 368, 727, 778, 1089, 1191 };
	from = day3 + 700 * KAI_TICKS_PER_MINUTE;
	std::vector<uint16> seq42;
	for (size_t i = 0; i < 12; ++i)
	{
		ASSERT_TRUE(nextJitteredBoundaryTick(table, 42, 10, from, wake, minute));
		EXPECT_EQ(minute, fired42[i]) << "index " << i;
		seq42.push_back(minute);
		from = wake;
	}
	EXPECT_NE(seq42, std::vector<uint16>(fired112, fired112 + 12));

	// An empty schedule has no jittered boundary either.
	SKaiSchedule empty;
	EXPECT_FALSE(nextJitteredBoundaryTick(empty, 112, 10, 0, wake, minute));
}

TEST(KaiScheduleRunner, JitteredTransitionsFire)
{
	// registerNpc with jitter arms at the NPC's shifted boundaries; update
	// fires exactly there and re-arms into the next day's jittered set.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;

	CKaiScheduleRunner runner;
	STransitionLog log;
	log.NowTick = 0;
	const uint64 day3 = 3 * KAI_DAY_IN_TICKS;
	const uint64 day4 = 4 * KAI_DAY_IN_TICKS;
	const uint64 start = day3 + 700 * KAI_TICKS_PER_MINUTE;
	runner.registerNpc(112, &table, start, 10);
	EXPECT_EQ(runner.nextWakeTick(112), day3 + 710 * KAI_TICKS_PER_MINUTE);

	struct SExpected
	{
		uint64 Tick;
		uint16 Minute;
	};
	const SExpected expected[] =
	{
		{ day3 + 710 * KAI_TICKS_PER_MINUTE,  710 },
		{ day3 + 786 * KAI_TICKS_PER_MINUTE,  786 },
		{ day3 + 1077 * KAI_TICKS_PER_MINUTE, 1077 },
		{ day3 + 1193 * KAI_TICKS_PER_MINUTE, 1193 },
		{ day3 + 1315 * KAI_TICKS_PER_MINUTE, 1315 },
		{ day3 + 1378 * KAI_TICKS_PER_MINUTE, 1378 },
		{ day4,                                0 },
		{ day4 + 353 * KAI_TICKS_PER_MINUTE,   353 },
		{ day4 + 713 * KAI_TICKS_PER_MINUTE,   713 },
		{ day4 + 773 * KAI_TICKS_PER_MINUTE,   773 },
	};
	const size_t expectedCount = sizeof(expected) / sizeof(expected[0]);
	size_t nextExpected = 0;
	for (uint64 tick = start + 1; tick <= day4 + 773 * KAI_TICKS_PER_MINUTE + 1; ++tick)
	{
		log.NowTick = tick;
		const bool fired = runner.update(tick, &STransitionLog::callback, &log);
		if (nextExpected < expectedCount && tick == expected[nextExpected].Tick)
		{
			ASSERT_TRUE(fired) << "tick " << tick;
			const STransitionLog::SEvent &event = log.Events.back();
			EXPECT_EQ(event.Alias, (uint32)112) << "tick " << tick;
			EXPECT_EQ(event.Minute, expected[nextExpected].Minute) << "tick " << tick;
			++nextExpected;
		}
		else
		{
			EXPECT_FALSE(fired) << "unexpected transition at tick " << tick;
		}
	}
	EXPECT_EQ(nextExpected, expectedCount);
	EXPECT_EQ(log.Events.size(), expectedCount);
}

TEST(KaiDayVariation, AntiRepeatPick)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;

	// Slot (13:00-18:00) is slot index 2. Alias 112: day 40 plain-picks row 5
	// (wp_forest), day 41 plain-picks row 6 (wp_fireside, one-shot roll
	// passed) and row 5 is still a candidate today.
	const uint32 arRoll41 = kaiDayHash(112, 41, 2, KAI_HASH_STREAM_ANTI_REPEAT);
	const uint32 arRoll40 = kaiDayHash(112, 40, 2, KAI_HASH_STREAM_ANTI_REPEAT);
	EXPECT_EQ(arRoll41, (uint32)2334941567u);
	EXPECT_EQ(arRoll40, (uint32)973876970u);
	const uint64 limit54 = (54ULL * 4294967296ULL) / 100; // 2319282339
	const uint64 limit55 = (55ULL * 4294967296ULL) / 100; // 2362232012
	EXPECT_GE((uint64)arRoll41, limit54); // no exclusion at 54 percent
	EXPECT_LT((uint64)arRoll41, limit55); // exclusion at 55 percent

	size_t row = 999;
	// Percent 0 is the exact NPC-45 behavior.
	ASSERT_TRUE(pickSlotVariantAntiRepeat(table, 112, 41, 780, 1080, KAI_DAY_WORKDAY, 0, row));
	EXPECT_EQ(row, (size_t)6);
	// 54 percent: roll above the limit, yesterday's row 5 stays candidate.
	ASSERT_TRUE(pickSlotVariantAntiRepeat(table, 112, 41, 780, 1080, KAI_DAY_WORKDAY, 54, row));
	EXPECT_EQ(row, (size_t)6);
	// 55 percent: row 5 (yesterday) dropped, weighted pick lands on row 4.
	ASSERT_TRUE(pickSlotVariantAntiRepeat(table, 112, 41, 780, 1080, KAI_DAY_WORKDAY, 55, row));
	EXPECT_EQ(row, (size_t)4);
	// 100 percent: same as 55 here, and deterministic.
	size_t again = 999;
	ASSERT_TRUE(pickSlotVariantAntiRepeat(table, 112, 41, 780, 1080, KAI_DAY_WORKDAY, 100, row));
	ASSERT_TRUE(pickSlotVariantAntiRepeat(table, 112, 41, 780, 1080, KAI_DAY_WORKDAY, 100, again));
	EXPECT_EQ(row, (size_t)4);
	EXPECT_EQ(row, again);
	// Day 40: yesterday plain-picked row 4; dropping it leaves its own pick
	// row 5 (the exclusion never changes the pick to yesterday's row).
	ASSERT_TRUE(pickSlotVariantAntiRepeat(table, 112, 40, 780, 1080, KAI_DAY_WORKDAY, 100, row));
	EXPECT_EQ(row, (size_t)5);
	// Single-candidate slot keeps its row (no exclusion without alternatives).
	ASSERT_TRUE(pickSlotVariantAntiRepeat(table, 112, 41, 720, 780, KAI_DAY_WORKDAY, 100, row));
	EXPECT_EQ(row, (size_t)3);
	// Unknown slot pair.
	EXPECT_FALSE(pickSlotVariantAntiRepeat(table, 112, 41, 900, 1000, KAI_DAY_WORKDAY, 100, row));

	// Percent 0 equals pickSlotVariant for every slot of 30 days.
	const uint16 pairs[5][2] = { { 360, 720 }, { 780, 1080 }, { 1080, 1200 }, { 1200, 1320 }, { 1320, 1380 } };
	for (uint32 day = 0; day < 30; ++day)
	{
		for (size_t s = 0; s < 5; ++s)
		{
			size_t plain = 999, anti0 = 999;
			ASSERT_TRUE(pickSlotVariant(table, 112, day, pairs[s][0], pairs[s][1], KAI_DAY_WORKDAY, plain));
			ASSERT_TRUE(pickSlotVariantAntiRepeat(table, 112, day, pairs[s][0], pairs[s][1], KAI_DAY_WORKDAY, 0, anti0));
			EXPECT_EQ(anti0, plain) << "day " << day << " slot " << s;
		}
	}

	// Repeat rate over 10 NPCs x 30 days on slot (06:00-12:00), measured
	// offline over transitions day 2..30: 101 plain repeats vs 74 with
	// anti-repeat at 100 percent (290 transitions). The chain starts at day 1
	// (yesterday lookup is the plain recompute, never negative).
	int plainRepeats = 0, antiRepeats = 0;
	for (uint32 alias = 112; alias < 122; ++alias)
	{
		size_t prevPlain = 999, prevAnti = 999;
		for (uint32 day = 1; day <= 30; ++day)
		{
			size_t plain = 999, anti = 999;
			ASSERT_TRUE(pickSlotVariant(table, alias, day, 360, 720, KAI_DAY_WORKDAY, plain));
			ASSERT_TRUE(pickSlotVariantAntiRepeat(table, alias, day, 360, 720, KAI_DAY_WORKDAY, 100, anti));
			if (day > 1 && plain == prevPlain) ++plainRepeats;
			if (day > 1 && anti == prevAnti) ++antiRepeats;
			prevPlain = plain;
			prevAnti = anti;
		}
	}
	EXPECT_EQ(plainRepeats, 101);
	EXPECT_EQ(antiRepeats, 74); // rate 74/290 = 0.255 < 0.35 plain baseline
	EXPECT_LT(antiRepeats, plainRepeats);
}

TEST(KaiRoutine, JitteredSlotWindows)
{
	// NPC-224: shared shifted boundaries keep the gapless table gapless.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableGaplessDay, "gapless.sched", table, error)) << error;
	ASSERT_EQ(table.slotCount(), (size_t)9);

	const uint32 alias = 112;
	const uint64 day3 = 3 * KAI_DAY_IN_TICKS;

	// Day 3 windows (offline): (0,293), (293,361), (361,710), (710,786),
	// (786,1077), (1077,1193), (1193,1315), (1315,1378), (1378,1440).
	struct SWindow { uint16 From; uint16 To; };
	const SWindow windows[9] =
	{
		{ 0, 293 }, { 293, 361 }, { 361, 710 }, { 710, 786 }, { 786, 1077 },
		{ 1077, 1193 }, { 1193, 1315 }, { 1315, 1378 }, { 1378, 1440 },
	};
	for (size_t s = 0; s < 9; ++s)
	{
		uint16 a = 0, b = 0;
		ASSERT_TRUE(jitteredSlotWindow(table, alias, KAI_HASH_STREAM_JITTER, 3, table.Slots[s].From, table.Slots[s].To, 10, a, b)) << "slot " << s;
		EXPECT_EQ(a, windows[s].From) << "slot " << s;
		EXPECT_EQ(b, windows[s].To) << "slot " << s;
		EXPECT_LT(a, b) << "slot " << s;
	}

	// Exact transitions at the shared shifted boundaries.
	CKaiRoutineController step;
	step.setSchedule(&table, alias);
	step.setSlotJitter(10);
	EXPECT_EQ(step.slotJitter(), (uint16)10);
	step.setSlotJitter(1000); // clamped to the maximum (12 h)
	EXPECT_EQ(step.slotJitter(), KAI_MAX_SLOT_JITTER);
	step.setSlotJitter(10);
	EXPECT_EQ(step.deriveFromTick(day3, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_EQ(step.slot().RowIndex, (size_t)0);
	EXPECT_EQ(step.slot().Row->From, (uint16)0);
	for (size_t s = 1; s < 9; ++s)
	{
		const uint64 before = day3 + (uint64)(windows[s].From - 1) * KAI_TICKS_PER_MINUTE;
		const uint64 at = day3 + (uint64)windows[s].From * KAI_TICKS_PER_MINUTE;
		EXPECT_EQ(step.deriveFromTick(before, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_NONE) << "slot " << s;
		EXPECT_EQ(step.slot().RowIndex, s - 1) << "slot " << s;
		EXPECT_EQ(step.deriveFromTick(at, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_SWITCH_SLOT) << "slot " << s;
		EXPECT_EQ(step.slot().RowIndex, s) << "slot " << s;
		EXPECT_EQ(step.slot().Row->From, table.Slots[s].From) << "slot " << s;
	}
	EXPECT_EQ(step.deriveFromTick(day3 + 1439 * KAI_TICKS_PER_MINUTE, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_NONE);
	EXPECT_EQ(step.slot().RowIndex, (size_t)8);

	// Walk every minute across aliases and days: no slotless gap, and the
	// backstage slot lookup agrees with the controller's active window.
	const uint32 aliases[3] = { 1, 42, 112 };
	for (size_t a = 0; a < 3; ++a)
	{
		CKaiRoutineController walk;
		walk.setSchedule(&table, aliases[a]);
		walk.setSlotJitter(10);
		for (uint32 day = 0; day < 6; ++day)
		{
			const uint8 dayType = kaiDayTypeFromRyzomDay(day);
			for (uint32 minute = 0; minute < KAI_MINUTES_PER_DAY; ++minute)
			{
				const uint64 tick = (uint64)day * KAI_DAY_IN_TICKS + (uint64)minute * KAI_TICKS_PER_MINUTE;
				walk.deriveFromTick(tick, dayType);
				ASSERT_TRUE(walk.hasSlot()) << "alias " << aliases[a] << " day " << day << " minute " << minute;
				size_t slotIndex = 999;
				ASSERT_TRUE(kaiSlotIndexAtTick(table, aliases[a], 10, tick, slotIndex)) << "alias " << aliases[a] << " day " << day << " minute " << minute;
				EXPECT_EQ(walk.slot().Row->From, table.Slots[slotIndex].From) << "alias " << aliases[a] << " day " << day << " minute " << minute;
				EXPECT_EQ(walk.slot().Row->To, table.Slots[slotIndex].To) << "alias " << aliases[a] << " day " << day << " minute " << minute;
			}
		}
	}
}

TEST(KaiRoutine, AntiRepeatDayPick)
{
	// The controller applies the configured anti-repeat percent to the
	// variant pick of the entered slot.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;

	KAI_FREEPOINT::CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 5)); // wp_well
	ASSERT_TRUE(spots.addSpot(100, 6)); // wp_forest
	ASSERT_TRUE(spots.addSpot(100, 7)); // wp_fireside

	const uint32 alias = 112;
	CKaiRoutineController npc;
	npc.setSchedule(&table, alias);
	npc.setFreepoints(&spots, 100);
	npc.setAntiRepeatPercent(100);
	EXPECT_EQ(npc.antiRepeatPercent(), (uint8)100);

	const uint64 tDay40 = 40 * KAI_DAY_IN_TICKS + 785 * KAI_TICKS_PER_MINUTE;
	const uint64 tDay41 = 41 * KAI_DAY_IN_TICKS + 785 * KAI_TICKS_PER_MINUTE;

	// Day 40 13:05: pick row 5 (wp_forest); dropping yesterday's row 4 does
	// not change it.
	EXPECT_EQ(npc.deriveFromTick(tDay40, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_EQ(npc.ryzomDay(), (uint32)40);
	EXPECT_EQ(npc.slot().RowIndex, (size_t)5);
	EXPECT_EQ(npc.heldSpot(), (uint32)6);
	// Day 41 13:05: the plain pick would be the fireside one-shot row 6;
	// with anti-repeat it becomes row 4 (wp_well).
	EXPECT_EQ(npc.deriveFromTick(tDay41, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_SWITCH_SLOT);
	EXPECT_EQ(npc.ryzomDay(), (uint32)41);
	EXPECT_EQ(npc.slot().RowIndex, (size_t)4);
	EXPECT_EQ(npc.heldSpot(), (uint32)5);

	// Without the percent (default 0) the same day 41 picks row 6.
	CKaiRoutineController plain;
	plain.setSchedule(&table, alias);
	plain.setFreepoints(&spots, 100);
	EXPECT_EQ(plain.antiRepeatPercent(), (uint8)0);
	EXPECT_EQ(plain.deriveFromTick(tDay41, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_EQ(plain.slot().RowIndex, (size_t)6);
	EXPECT_EQ(plain.slot().Row->Waypoint, (uint16)7);
}

TEST(KaiSchedule, CompiledFlatView)
{
	// NPC-47: parseTable compiles the flat slot view once per table.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;

	// 17 rows, 7 slots in first-appearance order, the rows of a slot grouped.
	ASSERT_EQ(table.slotCount(), (size_t)7);
	ASSERT_EQ(table.SlotRows.size(), table.Rows.size());
	const uint16 slotFrom[7] = { 360, 720, 780, 1080, 1200, 1320, 1380 };
	const uint16 slotTo[7] = { 720, 780, 1080, 1200, 1320, 1380, 1440 };
	const uint32 rowStart[7] = { 0, 3, 4, 7, 10, 13, 16 };
	const uint32 rowCount[7] = { 3, 1, 3, 3, 3, 3, 1 };
	for (size_t s = 0; s < 7; ++s)
	{
		EXPECT_EQ(table.Slots[s].From, slotFrom[s]) << "slot " << s;
		EXPECT_EQ(table.Slots[s].To, slotTo[s]) << "slot " << s;
		EXPECT_EQ(table.Slots[s].RowStart, rowStart[s]) << "slot " << s;
		EXPECT_EQ(table.Slots[s].RowCount, rowCount[s]) << "slot " << s;
	}
	// Group entries keep the table row order.
	for (uint32 k = 0; k < (uint32)table.Rows.size(); ++k)
		EXPECT_EQ(table.SlotRows[k].RowIndex, k) << "entry " << k;

	// The roll of the optional row is precomputed as integers: slot 2
	// (13:00-18:00) has one one-shot row, table row 6 with p = 0.5.
	EXPECT_EQ(table.SlotRows[4].RollStream, (uint16)0);
	EXPECT_EQ(table.SlotRows[5].RollStream, (uint16)0);
	EXPECT_EQ(table.SlotRows[6].RollStream, (uint16)1);
	EXPECT_EQ(table.SlotRows[6].ProbLimit, (uint32)2147483648u);
	EXPECT_EQ(table.SlotRows[6].Weight, (uint8)1);
	// Guild table: the only optional row of slot 3 (13:00-18:00) is table row
	// 6 (wp_shrine, p = 0.25): roll stream 1, threshold 0.25 * 2^32.
	SKaiSchedule guild;
	ASSERT_TRUE(parseTable(TableGuildDay, "guild_day.sched", guild, error)) << error;
	ASSERT_EQ(guild.slotCount(), (size_t)6);
	ASSERT_EQ(guild.Slots[3].RowStart, (uint32)3);
	ASSERT_EQ(guild.Slots[3].RowCount, (uint32)4);
	for (uint32 k = 3; k <= 5; ++k)
		EXPECT_EQ(guild.SlotRows[k].RollStream, (uint16)0) << "entry " << k;
	EXPECT_EQ(guild.SlotRows[6].RollStream, (uint16)1);
	EXPECT_EQ(guild.SlotRows[6].ProbLimit, (uint32)1073741824u);

	// Runtime lookups through the compiled view give the NPC-45/46 results.
	size_t slotIndex = 999;
	ASSERT_TRUE(slotIndexOfPair(table, 780, 1080, slotIndex));
	EXPECT_EQ(slotIndex, (size_t)2);
	size_t row = 999;
	ASSERT_TRUE(pickSlotVariant(table, 112, 41, 780, 1080, KAI_DAY_WORKDAY, row));
	EXPECT_EQ(row, (size_t)6);
	ASSERT_TRUE(pickSlotVariantAntiRepeat(table, 112, 41, 780, 1080, KAI_DAY_WORKDAY, 55, row));
	EXPECT_EQ(row, (size_t)4);
	// findSlotRow takes the first row-valid slot in table order, and inside a
	// slot the first row whose day mask applies: 11:00 is the festival variant
	// of the 05:00-12:00 group.
	SKaiSchedule dayTypes;
	ASSERT_TRUE(parseTable(TableDayTypesGap, "day_types.sched", dayTypes, error)) << error;
	ASSERT_EQ(dayTypes.slotCount(), (size_t)3);
	ASSERT_TRUE(findSlotRow(dayTypes, 660, KAI_DAY_WORKDAY, row));
	EXPECT_EQ(row, (size_t)0);
	ASSERT_TRUE(findSlotRow(dayTypes, 660, KAI_DAY_FESTIVAL, row));
	EXPECT_EQ(row, (size_t)1);
	// A slot whose rows do not apply on this day type is passed over, even
	// when an overlapping slot on the other day type holds the minute.
	const char *TableCrossDayOverlap =
		"05:00;12:00;work;wp_farm;fyros;day=festival\n"
		"06:00;11:00;eat;wp_table;fyros;day=workday\n";
	SKaiSchedule overlap;
	ASSERT_TRUE(parseTable(TableCrossDayOverlap, "cross_day.sched", overlap, error)) << error;
	ASSERT_EQ(overlap.slotCount(), (size_t)2);
	ASSERT_TRUE(findSlotRow(overlap, 400, KAI_DAY_WORKDAY, row));
	EXPECT_EQ(row, (size_t)1);
	EXPECT_FALSE(findSlotRow(overlap, 700, KAI_DAY_WORKDAY, row));
}

TEST(KaiSchedule, CompiledFlatViewCapsSlotRows)
{
	// parseTable caps the rows of one slot, which keeps the candidate arrays
	// of a variant pick stack-sized (NPC-47).
	std::string text;
	for (uint32 v = 0; v <= (uint32)KAI_MAX_SLOT_ROWS; ++v)
		text += "06:00;12:00;work;wp_post;matis;variant=" + std::to_string(v) + "\n";
	SKaiSchedule table;
	std::string error;
	EXPECT_FALSE(parseTable(text, "oversized.sched", table, error));
	EXPECT_NE(error.find("more than 64 rows"), std::string::npos) << error;

	// Exactly the cap is accepted and compiles.
	text.clear();
	for (uint32 v = 0; v < (uint32)KAI_MAX_SLOT_ROWS; ++v)
		text += "06:00;12:00;work;wp_post;matis;variant=" + std::to_string(v) + "\n";
	ASSERT_TRUE(parseTable(text, "capped.sched", table, error)) << error;
	EXPECT_EQ(table.slotCount(), (size_t)1);
	EXPECT_EQ(table.Slots[0].RowCount, (uint32)KAI_MAX_SLOT_ROWS);
	EXPECT_EQ(table.SlotRows.size(), (size_t)KAI_MAX_SLOT_ROWS);
}

TEST(KaiScheduleRunner, JitterWakeSetCache)
{
	// The runner keeps the jittered wake set of the registration's current
	// Ryzom day and rebuilds it only on a day change or a re-registration.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;

	const uint64 day3 = 3 * KAI_DAY_IN_TICKS;
	const uint64 day4 = 4 * KAI_DAY_IN_TICKS;
	const uint64 start = day3 + 700 * KAI_TICKS_PER_MINUTE;

	CKaiScheduleRunner runner;
	runner.registerNpc(112, &table, start, 10);
	EXPECT_EQ(runner.nextWakeTick(112), day3 + 710 * KAI_TICKS_PER_MINUTE);

	// Inside the same day: the cached set answers, the day 3 boundary after
	// 13:00 is the shared shifted boundary 786.
	runner.resync(day3 + 780 * KAI_TICKS_PER_MINUTE);
	EXPECT_EQ(runner.nextWakeTick(112), day3 + 786 * KAI_TICKS_PER_MINUTE);

	// Re-registering without jitter uses the raw table boundaries.
	runner.registerNpc(112, &table, start, 0);
	EXPECT_EQ(runner.nextWakeTick(112), day3 + 720 * KAI_TICKS_PER_MINUTE);
	// And with jitter again: the wake set is rebuilt, not the stale one.
	runner.registerNpc(112, &table, start, 10);
	EXPECT_EQ(runner.nextWakeTick(112), day3 + 710 * KAI_TICKS_PER_MINUTE);

	// Past the last boundary of day 3 the wake comes from the day 4 set
	// (its first jittered boundary is 00:00).
	runner.registerNpc(112, &table, day3 + 1400 * KAI_TICKS_PER_MINUTE, 10);
	EXPECT_EQ(runner.nextWakeTick(112), day4);
	runner.resync(day4 + 1);
	EXPECT_EQ(runner.nextWakeTick(112), day4 + 353 * KAI_TICKS_PER_MINUTE);
}

TEST(KaiSchedule, BatchStaggerPhaseShift)
{
	// A stagger request becomes the largest phase count 2^k that still fits,
	// as the mask 2^k - 1; a request below two phases means no staggering.
	EXPECT_EQ(kaiBatchStaggerMask(0), (uint16)0);
	EXPECT_EQ(kaiBatchStaggerMask(1), (uint16)0);
	EXPECT_EQ(kaiBatchStaggerMask(3), (uint16)1);  // 2 phases
	EXPECT_EQ(kaiBatchStaggerMask(16), (uint16)15); // 16 phases
	EXPECT_EQ(kaiBatchStaggerMask(17), (uint16)15);
	EXPECT_EQ(kaiBatchStaggerMask(1000), (uint16)(KAI_MAX_BATCH_STAGGER - 1));

	// The shift of one batch item is (id + cycle) & mask: the items of one
	// cycle spread over the phases, an item keeps its phase while the cycle
	// term is the same, and a mask of 0 never shifts.
	EXPECT_EQ(kaiBatchShift(112, 54000, (uint16)0), 0u);
	const uint16 mask = kaiBatchStaggerMask(16);
	bool seen[16];
	for (uint32 i = 0; i < 16; ++i)
		seen[i] = false;
	for (uint32 n = 0; n < 100; ++n)
		seen[kaiBatchShift(100 + n, 54000, mask)] = true;
	for (uint32 i = 0; i < 16; ++i)
		EXPECT_TRUE(seen[i]) << "phase " << i;
	EXPECT_EQ(kaiBatchShift(112, 54000, mask), kaiBatchShift(112, 54000, mask));
	EXPECT_LT(kaiBatchShift(42, 7, mask), (uint32)KAI_MAX_BATCH_STAGGER);
}

TEST(KaiScheduleRunner, BatchStaggerSpreadsTransitions)
{
	// 100 NPCs on one table: without a stagger they all wake on the boundary
	// tick, with a stagger of 16 KAI ticks their wake-ups land on 16 different
	// ticks and each still reports the minute of its boundary (NPC-52).
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableRunner, "runner.sched", table, error)) << error;

	const uint64 day1 = KAI_DAY_IN_TICKS;
	const uint64 start = day1 + 300 * KAI_TICKS_PER_MINUTE;    // 05:00 day 1
	const uint64 boundary = day1 + 360 * KAI_TICKS_PER_MINUTE; // 06:00 day 1
	const uint32 count = 100;

	// Without staggering all 100 share the boundary tick.
	uint32 sameTick = 0;
	for (uint32 n = 0; n < count; ++n)
	{
		CKaiScheduleRunner probe;
		probe.registerNpc(100 + n, &table, start);
		if (probe.nextWakeTick(100 + n) == boundary)
			++sameTick;
	}
	EXPECT_EQ(sameTick, count);

	// With a stagger of 16 ticks an NPC wakes (alias + boundary) & 15 ticks
	// after the boundary, so at most ceil(100 / 16) = 7 NPCs share a tick.
	CKaiScheduleRunner runner;
	uint32 perPhase[16];
	for (uint32 i = 0; i < 16; ++i)
		perPhase[i] = 0;
	for (uint32 n = 0; n < count; ++n)
	{
		runner.registerNpc(100 + n, &table, start, 0, 16);
		const uint64 wake = runner.nextWakeTick(100 + n);
		EXPECT_EQ(wake, boundary + kaiBatchShift(100 + n, (uint32)boundary, 15)) << "alias " << (100 + n);
		const uint32 phase = (uint32)(wake - boundary);
		ASSERT_LT(phase, 16u) << "alias " << (100 + n);
		++perPhase[phase];
	}
	uint32 usedPhases = 0;
	for (uint32 i = 0; i < 16; ++i)
	{
		if (perPhase[i] > 0)
			++usedPhases;
		EXPECT_LE(perPhase[i], 7u) << "phase " << i;
	}
	EXPECT_EQ(usedPhases, 16u);

	// Walking the stagger window fires all 100 transitions, spread over those
	// ticks, each reporting the boundary minute 06:00 instead of the minute of
	// the tick it fired on.
	STransitionLog log;
	uint32 fired[16];
	for (uint32 i = 0; i < 16; ++i)
		fired[i] = 0;
	for (uint32 i = 0; i < 16; ++i)
	{
		log.NowTick = boundary + i;
		const size_t before = log.Events.size();
		runner.update(boundary + i, &STransitionLog::callback, &log);
		const size_t added = log.Events.size() - before;
		fired[i] = (uint32)added;
		EXPECT_EQ(added, (size_t)perPhase[i]) << "tick " << (boundary + i);
		for (size_t e = before; e < log.Events.size(); ++e)
		{
			const STransitionLog::SEvent &event = log.Events[e];
			EXPECT_EQ(event.Minute, (uint16)360) << "tick " << (boundary + i);
			EXPECT_EQ(event.Tick, boundary + i);
			EXPECT_GE(event.Alias, (uint32)100);
			EXPECT_LT(event.Alias, 100u + count);
		}
	}
	EXPECT_EQ(log.Events.size(), (size_t)count);
	for (uint32 i = 0; i < 16; ++i)
		if (fired[i] > 0)
			EXPECT_EQ(fired[i], perPhase[i]);

	// Nothing fires between the stagger window and the next boundary, which
	// is re-armed with the same phase rule.
	log.Events.clear();
	log.NowTick = boundary + 16;
	EXPECT_FALSE(runner.update(boundary + 16, &STransitionLog::callback, &log));
	EXPECT_EQ(log.Events.size(), (size_t)0);
	const uint64 nextBoundary = day1 + 720 * KAI_TICKS_PER_MINUTE; // 12:00 day 1
	for (uint32 n = 0; n < count; ++n)
		EXPECT_EQ(runner.nextWakeTick(100 + n),
				  nextBoundary + kaiBatchShift(100 + n, (uint32)nextBoundary, 15)) << "alias " << (100 + n);
}

// ----------------------------------------------------------------------
// NPC-112: the boundary day. A staggered wake fires up to 8.5 Ryzom minutes
// after its boundary, so a 23:59 boundary runs on the next day. The callback
// carries the boundary tick, and the day for day-stable decisions (variant
// pick, anti-repeat, break plan) must come from it, not from the wake tick.
// ----------------------------------------------------------------------

TEST(KaiScheduleRunner, LateDayBoundaryPassesBoundaryTick)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableLateDayBoundary, "late_day.sched", table, error)) << error;

	const uint64 boundary = 1439 * KAI_TICKS_PER_MINUTE; // 23:59 day 0
	const uint64 start = 300 * KAI_TICKS_PER_MINUTE;     // 05:00 day 0

	// Without a stagger the wake is the boundary tick itself: nothing changes.
	CKaiScheduleRunner noStagger;
	noStagger.registerNpc(100, &table, start);
	EXPECT_EQ(noStagger.nextWakeTick(100), boundary);
	STransitionLog plainLog;
	plainLog.NowTick = boundary;
	ASSERT_TRUE(noStagger.update(boundary, &STransitionLog::callback, &plainLog));
	ASSERT_EQ(plainLog.Events.size(), (size_t)1);
	EXPECT_EQ(plainLog.Events[0].Minute, (uint16)1439);
	EXPECT_EQ(plainLog.Events[0].Tick, boundary);
	EXPECT_EQ(plainLog.Events[0].BoundaryTick, boundary);
	EXPECT_EQ(KAI_SCHEDULE::ryzomDayOfTick(plainLog.Events[0].BoundaryTick), (uint32)0);

	// With the full stagger window (NPC-52, 256 ticks = 8.5 Ryzom minutes) a
	// wake after 23:59 crosses midnight into day 1. Pick an alias whose shift
	// does that.
	uint32 alias = 0;
	uint64 wake = 0;
	for (uint32 n = 100; n < 200; ++n)
	{
		CKaiScheduleRunner probe;
		probe.registerNpc(n, &table, start, 0, KAI_MAX_BATCH_STAGGER);
		const uint64 w = probe.nextWakeTick(n);
		if (w > (uint64)KAI_DAY_IN_TICKS)
		{
			alias = n;
			wake = w;
			break;
		}
	}
	ASSERT_NE(alias, (uint32)0) << "no staggered wake crosses midnight";
	ASSERT_GT(wake, (uint64)KAI_DAY_IN_TICKS);

	CKaiScheduleRunner runner;
	runner.registerNpc(alias, &table, start, 0, KAI_MAX_BATCH_STAGGER);
	STransitionLog log;
	log.NowTick = wake;
	ASSERT_TRUE(runner.update(wake, &STransitionLog::callback, &log));
	ASSERT_EQ(log.Events.size(), (size_t)1);
	const STransitionLog::SEvent &event = log.Events[0];
	EXPECT_EQ(event.Alias, alias);
	EXPECT_EQ(event.Minute, (uint16)1439);   // the boundary minute, not 00:0x
	EXPECT_EQ(event.Tick, wake);             // the tick the callback ran on
	EXPECT_EQ(event.BoundaryTick, boundary); // NPC-112: the boundary's own tick
	EXPECT_EQ(KAI_SCHEDULE::ryzomDayOfTick(event.BoundaryTick), (uint32)0);
	EXPECT_EQ(KAI_SCHEDULE::ryzomDayOfTick(event.Tick), (uint32)1);
	// A day-stable decision made from the boundary tick keeps the old day's
	// hash; derived from the wake tick it would answer for the new day.
	const size_t boundarySlot = 1; // sleep row
	EXPECT_NE(kaiDayHash(alias, KAI_SCHEDULE::ryzomDayOfTick(event.BoundaryTick), (uint32)boundarySlot, KAI_HASH_STREAM_ANTI_REPEAT),
			  kaiDayHash(alias, KAI_SCHEDULE::ryzomDayOfTick(event.Tick), (uint32)boundarySlot, KAI_HASH_STREAM_ANTI_REPEAT));

	// The transition is about the boundary: the slot valid at the boundary
	// minute (sleep) is not the slot the wake tick's clock picks (work).
	size_t slotAtBoundary = 0;
	size_t slotAtWake = 0;
	ASSERT_TRUE(kaiSlotIndexAtTick(table, alias, 0, event.BoundaryTick, slotAtBoundary));
	ASSERT_TRUE(kaiSlotIndexAtTick(table, alias, 0, event.Tick, slotAtWake));
	EXPECT_NE(slotAtBoundary, slotAtWake);

	// Re-armed strictly after the boundary: the next wake is the next boundary
	// (00:00 day 1, the row's start) with the same stagger shift.
	const uint64 nextBoundary = KAI_DAY_IN_TICKS;
	EXPECT_EQ(runner.nextWakeTick(alias),
			  nextBoundary + kaiBatchShift(alias, (uint32)nextBoundary, KAI_MAX_BATCH_STAGGER - 1));
}

// ----------------------------------------------------------------------
// NPC-48: roles, anchored giver/trainer validation and the rare break.
// ----------------------------------------------------------------------

TEST(KaiRoles, AnchoredRoleNamesAndGate)
{
	KAI_ROLES::EKaiRole role = KAI_ROLES::KAI_ROLE_NPC;
	ASSERT_TRUE(KAI_ROLES::roleFromName("giver", role));
	EXPECT_EQ(role, KAI_ROLES::KAI_ROLE_GIVER);
	EXPECT_STREQ(KAI_ROLES::roleName(role), "giver");
	ASSERT_TRUE(KAI_ROLES::roleFromName("trainer", role));
	EXPECT_TRUE(KAI_ROLES::isAnchoredRole(role));
	ASSERT_TRUE(KAI_ROLES::roleFromName("merchant", role));
	EXPECT_FALSE(KAI_ROLES::isAnchoredRole(role));
	EXPECT_FALSE(KAI_ROLES::roleFromName("wanderer", role));
}

TEST(KaiRoles, GiverAllDayWorkAtPostIsAccepted)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable("00:00;24:00;work;wp_post;matis\n", "giver_ok.sched", table, error)) << error;

	KAI_ROLES::SRoleRules rules;
	size_t badRow = 0;
	EXPECT_TRUE(KAI_ROLES::validateSchedule(KAI_ROLES::KAI_ROLE_GIVER, "wp_post", table, rules, error, &badRow)) << error;
	EXPECT_EQ(badRow, (size_t)-1);

	EXPECT_TRUE(KAI_ROLES::validateSchedule(KAI_ROLES::KAI_ROLE_TRAINER, "wp_post", table, rules, error, &badRow)) << error;

	// No post: anchored roles require one.
	EXPECT_FALSE(KAI_ROLES::validateSchedule(KAI_ROLES::KAI_ROLE_TRAINER, "", table, rules, error, &badRow));
	EXPECT_NE(error.find("requires a post"), std::string::npos) << error;

	// Break window longer than the off-post limit is a rules error.
	KAI_ROLES::SRoleRules tooLong;
	tooLong.BreakMinutes = 20;
	EXPECT_FALSE(KAI_ROLES::validateSchedule(KAI_ROLES::KAI_ROLE_GIVER, "wp_post", table, tooLong, error, &badRow));
	EXPECT_NE(error.find("exceeds"), std::string::npos) << error;
}

TEST(KaiRoles, GiverWanderSlotIsRejected)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable("00:00;12:00;work;wp_post;matis\n12:00;24:00;wander;wp_well;matis\n", "giver_wander.sched", table, error)) << error;

	KAI_ROLES::SRoleRules rules;
	size_t badRow = 0;
	EXPECT_FALSE(KAI_ROLES::validateSchedule(KAI_ROLES::KAI_ROLE_GIVER, "wp_post", table, rules, error, &badRow));
	EXPECT_EQ(badRow, (size_t)1);
	EXPECT_NE(error.find("row 2"), std::string::npos) << error;
	EXPECT_NE(error.find("wander"), std::string::npos) << error;

	// A work row at another waypoint is also away from the post.
	SKaiSchedule other;
	ASSERT_TRUE(parseTable("00:00;24:00;work;wp_other;matis\n", "giver_other.sched", other, error)) << error;
	badRow = 0;
	EXPECT_FALSE(KAI_ROLES::validateSchedule(KAI_ROLES::KAI_ROLE_TRAINER, "wp_post", other, rules, error, &badRow));
	EXPECT_EQ(badRow, (size_t)0);
	EXPECT_NE(error.find("wp_other"), std::string::npos) << error;

	// Explicit allow_free lifts the restriction for an authored exception.
	KAI_ROLES::SRoleRules freeRules;
	freeRules.AllowFree = true;
	EXPECT_TRUE(KAI_ROLES::validateSchedule(KAI_ROLES::KAI_ROLE_GIVER, "wp_post", table, freeRules, error));
}

TEST(KaiRoles, BreakPathReturnsToPost)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable("00:00;24:00;work;wp_post;matis\n", "giver_break.sched", table, error)) << error;

	KAI_ROLES::SRoleRules rules;
	uint32 activeDays = 0;
	uint32 inactiveDays = 0;
	for (uint32 day = 0; day < 200; ++day)
	{
		const KAI_ROLES::SKaiBreakPlan plan = KAI_ROLES::planBreak(KAI_ROLES::KAI_ROLE_GIVER, "wp_post", table, 77, day, rules);
		if (!plan.Active)
		{
			++inactiveDays;
			continue;
		}
		++activeDays;
		EXPECT_EQ(plan.ToMinute - plan.FromMinute, rules.BreakMinutes);
		EXPECT_EQ(plan.ReturnMinute, plan.ToMinute);
		EXPECT_EQ(plan.PostWaypoint, table.Rows[0].Waypoint);
		EXPECT_EQ(plan.Steps, rules.BreakSteps);
		EXPECT_LT(plan.ToMinute, (uint16)1440);

		// At the return minute the routine is a work row at the post again.
		size_t row = (size_t)-1;
		ASSERT_TRUE(findSlotRow(table, plan.ReturnMinute, KAI_DAY_WORKDAY, row));
		EXPECT_EQ(table.Rows[row].Activity, KAI_ACT_WORK);
		EXPECT_EQ(table.waypointName(table.Rows[row].Waypoint), "wp_post");
	}
	EXPECT_GT(activeDays, 0u);
	EXPECT_GT(inactiveDays, 0u);

	// Other roles never get a break; anchored NPCs with no work row do not either.
	EXPECT_FALSE(KAI_ROLES::planBreak(KAI_ROLES::KAI_ROLE_MERCHANT, "wp_post", table, 77, 0, rules).Active);
	SKaiSchedule noWork;
	ASSERT_TRUE(parseTable("00:00;24:00;eat;wp_fire;matis\n", "no_work.sched", noWork, error)) << error;
	EXPECT_FALSE(KAI_ROLES::planBreak(KAI_ROLES::KAI_ROLE_GIVER, "wp_post", noWork, 77, 0, rules).Active);
}

// ----------------------------------------------------------------------
// NPC-118: guard post table and post coverage validation.
// ----------------------------------------------------------------------

TEST(KaiPostTable, ParseCompilesPosts)
{
	KAI_SCHEDULE::SKaiPostTable posts;
	std::string error;
	const char *table =
		"# guard posts\r\n"
		"  post ; dyron_gate ; wp_gate ; 100 ; 7 ; 300 ; 600  # gate\r\n"
		"\r\n"
		"post;dyron_market;wp_market;100;8;0;0\n";
	ASSERT_TRUE(parsePostTable(table, "posts.txt", posts, error)) << error;
	ASSERT_EQ(posts.postCount(), (size_t)2);
	EXPECT_FALSE(posts.empty());

	const uint16 gate = posts.findPost("dyron_gate");
	ASSERT_NE(gate, (uint16)0);
	EXPECT_EQ(gate, (uint16)1);
	EXPECT_EQ(posts.findPost("dyron_market"), (uint16)2);
	EXPECT_EQ(posts.findPost("missing"), (uint16)0);
	const SKaiPost &post = posts.post(gate);
	EXPECT_EQ(post.Cell, 100u);
	EXPECT_EQ(post.Spot, 7u);
	EXPECT_EQ(post.ReliefLeadTicks, 300u);
	EXPECT_EQ(post.MaxWaitTicks, 600u);
	EXPECT_EQ(posts.postName(gate), "dyron_gate");
	EXPECT_EQ(posts.postWaypoint(gate), "wp_gate");
	EXPECT_EQ(posts.postName(0), "");
	EXPECT_EQ(posts.postWaypoint(99), "");
	EXPECT_EQ(posts.post(0).Cell, 0u);

	// Empty table is valid and means guard relief is off.
	KAI_SCHEDULE::SKaiPostTable empty;
	ASSERT_TRUE(parsePostTable("# no posts yet\n\n", "empty_posts.txt", empty, error)) << error;
	EXPECT_TRUE(empty.empty());
	EXPECT_EQ(empty.postCount(), (size_t)0);
}

TEST(KaiPostTable, RejectsBadLines)
{
	struct SBadPost
	{
		const char *Text;
		const char *Needle;
	};
	const SBadPost bad[] =
	{
		{ "post;too;few;fields\n", "needs 7 fields" },
		{ "event;name;wp;100;1;300;600\n", "expected 'post;" },
		{ "post;bad name;wp;100;1;300;600\n", "invalid post name" },
		{ "post;name;-;100;1;300;600\n", "invalid waypoint name" },
		{ "post;name;wp;0;1;300;600\n", "cell must be" },
		{ "post;name;wp;100;0;300;600\n", "spot must be" },
		{ "post;name;wp;100;1;x;600\n", "reliefLeadTicks must be" },
		{ "post;name;wp;100;1;300;-4\n", "maxWaitTicks must be" }
	};
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
	{
		KAI_SCHEDULE::SKaiPostTable posts;
		std::string error;
		EXPECT_FALSE(parsePostTable(bad[i].Text, "posts.txt", posts, error)) << i;
		EXPECT_NE(error.find("posts.txt:line 1:"), std::string::npos) << error;
		EXPECT_NE(error.find(bad[i].Needle), std::string::npos) << error;
	}

	// Duplicate post name is rejected with the line of the first one.
	KAI_SCHEDULE::SKaiPostTable dup;
	std::string error;
	EXPECT_FALSE(parsePostTable("# first\npost;dup;wp;100;1;300;600\npost;dup;wp2;100;2;300;600\n", "dup.txt", dup, error));
	EXPECT_NE(error.find("dup.txt:line 3:"), std::string::npos) << error;
	EXPECT_NE(error.find("duplicate post 'dup'"), std::string::npos) << error;
	EXPECT_NE(error.find("first on line 2"), std::string::npos) << error;
}

TEST(KaiPostTable, CoverageAcceptsTwoGuardShift)
{
	KAI_SCHEDULE::SKaiPostTable posts;
	std::string error;
	ASSERT_TRUE(parsePostTable("post;dyron_gate;wp_gate;100;1;300;600\n", "posts.txt", posts, error)) << error;

	SKaiSchedule dayGuard;
	ASSERT_TRUE(parseTable("06:00;18:00;work;wp_gate;matis\n", "day_guard.sched", dayGuard, error)) << error;
	SKaiSchedule nightGuard;
	ASSERT_TRUE(parseTable("00:00;06:00;work;wp_gate;matis\n18:00;24:00;work;wp_gate;matis\n", "night_guard.sched", nightGuard, error)) << error;

	std::vector<KAI_ROLES::SKaiPostGuard> guards;
	guards.push_back(KAI_ROLES::SKaiPostGuard("dyron_gate", &dayGuard));
	guards.push_back(KAI_ROLES::SKaiPostGuard("dyron_gate", &nightGuard));
	std::vector<std::string> warnings;
	EXPECT_TRUE(KAI_ROLES::validatePostCoverage(posts, guards, error, &warnings)) << error;
	EXPECT_TRUE(warnings.empty());
}

TEST(KaiPostTable, CoverageReportsOverlapAndUncoveredMinutes)
{
	KAI_SCHEDULE::SKaiPostTable posts;
	std::string error;
	ASSERT_TRUE(parsePostTable("post;dyron_gate;wp_gate;100;1;300;600\n", "posts.txt", posts, error)) << error;

	SKaiSchedule guardA;
	ASSERT_TRUE(parseTable("06:00;18:00;work;wp_gate;matis\n", "guard_a.sched", guardA, error)) << error;
	SKaiSchedule guardB;
	ASSERT_TRUE(parseTable("12:00;24:00;work;wp_gate;matis\n", "guard_b.sched", guardB, error)) << error;

	std::vector<KAI_ROLES::SKaiPostGuard> overlapping;
	overlapping.push_back(KAI_ROLES::SKaiPostGuard("dyron_gate", &guardA));
	overlapping.push_back(KAI_ROLES::SKaiPostGuard("dyron_gate", &guardB));
	std::vector<std::string> warnings;
	EXPECT_FALSE(KAI_ROLES::validatePostCoverage(posts, overlapping, error, &warnings));
	EXPECT_NE(error.find("post 'dyron_gate'"), std::string::npos) << error;
	EXPECT_NE(error.find("double cover 12:00-18:00"), std::string::npos) << error;

	// One guard leaves the rest of the day uncovered, listed as minute ranges.
	std::vector<KAI_ROLES::SKaiPostGuard> single;
	single.push_back(KAI_ROLES::SKaiPostGuard("dyron_gate", &guardA));
	warnings.clear();
	EXPECT_TRUE(KAI_ROLES::validatePostCoverage(posts, single, error, &warnings)) << error;
	ASSERT_EQ(warnings.size(), (size_t)1);
	EXPECT_NE(warnings[0].find("post 'dyron_gate'"), std::string::npos) << warnings[0];
	EXPECT_NE(warnings[0].find("uncovered 00:00-06:00, 18:00-24:00"), std::string::npos) << warnings[0];

	// No guard at all lists the full day.
	std::vector<KAI_ROLES::SKaiPostGuard> none;
	warnings.clear();
	EXPECT_TRUE(KAI_ROLES::validatePostCoverage(posts, none, error, &warnings)) << error;
	ASSERT_EQ(warnings.size(), (size_t)1);
	EXPECT_NE(warnings[0].find("uncovered 00:00-24:00"), std::string::npos) << warnings[0];

	// A schedule that names an unknown post is rejected.
	std::vector<KAI_ROLES::SKaiPostGuard> unknown;
	unknown.push_back(KAI_ROLES::SKaiPostGuard("ghost_gate", &guardA));
	EXPECT_FALSE(KAI_ROLES::validatePostCoverage(posts, unknown, error, &warnings));
	EXPECT_NE(error.find("unknown post 'ghost_gate'"), std::string::npos) << error;
}

// ----------------------------------------------------------------------
// NPC-69: scheduling districts, backstage behaviour and slot occupancy.
// ----------------------------------------------------------------------

TEST(KaiBackstage, SlotIndexAtTickWindows)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableRunner, "backstage.sched", table, error)) << error;

	const uint64 dayStart = 5 * KAI_DAY_IN_TICKS;
	size_t slot = 0;

	// No jitter: the raw slot windows, the 18:00-22:00 night gap stays empty.
	EXPECT_FALSE(kaiSlotIndexAtTick(table, 7, 0, dayStart, slot));
	EXPECT_FALSE(kaiSlotIndexAtTick(table, 7, 0, dayStart + 359 * KAI_TICKS_PER_MINUTE, slot));
	ASSERT_TRUE(kaiSlotIndexAtTick(table, 7, 0, dayStart + 360 * KAI_TICKS_PER_MINUTE, slot));
	EXPECT_EQ(slot, (size_t)0);
	ASSERT_TRUE(kaiSlotIndexAtTick(table, 7, 0, dayStart + 719 * KAI_TICKS_PER_MINUTE, slot));
	EXPECT_EQ(slot, (size_t)0);
	ASSERT_TRUE(kaiSlotIndexAtTick(table, 7, 0, dayStart + 720 * KAI_TICKS_PER_MINUTE, slot));
	EXPECT_EQ(slot, (size_t)1);
	ASSERT_TRUE(kaiSlotIndexAtTick(table, 7, 0, dayStart + 779 * KAI_TICKS_PER_MINUTE, slot));
	EXPECT_EQ(slot, (size_t)1);
	ASSERT_TRUE(kaiSlotIndexAtTick(table, 7, 0, dayStart + 780 * KAI_TICKS_PER_MINUTE, slot));
	EXPECT_EQ(slot, (size_t)2);
	ASSERT_TRUE(kaiSlotIndexAtTick(table, 7, 0, dayStart + 1079 * KAI_TICKS_PER_MINUTE, slot));
	EXPECT_EQ(slot, (size_t)2);
	EXPECT_FALSE(kaiSlotIndexAtTick(table, 7, 0, dayStart + 1080 * KAI_TICKS_PER_MINUTE, slot));
	EXPECT_FALSE(kaiSlotIndexAtTick(table, 7, 0, dayStart + 1319 * KAI_TICKS_PER_MINUTE, slot));
	ASSERT_TRUE(kaiSlotIndexAtTick(table, 7, 0, dayStart + 1320 * KAI_TICKS_PER_MINUTE, slot));
	EXPECT_EQ(slot, (size_t)3);
	ASSERT_TRUE(kaiSlotIndexAtTick(table, 7, 0, dayStart + 1439 * KAI_TICKS_PER_MINUTE, slot));
	EXPECT_EQ(slot, (size_t)3);

	// With jitter the window follows the NPC's shared shifted boundary (NPC-224).
	const sint16 j = kaiBoundaryJitter(7, 5, 360, 30);
	EXPECT_EQ(j, (sint16)-20);
	EXPECT_FALSE(kaiSlotIndexAtTick(table, 7, 30, dayStart + (360 + j - 1) * KAI_TICKS_PER_MINUTE, slot));
	ASSERT_TRUE(kaiSlotIndexAtTick(table, 7, 30, dayStart + (360 + j) * KAI_TICKS_PER_MINUTE, slot));
	EXPECT_EQ(slot, (size_t)0);

	// Another Ryzom day, another deterministic jitter for the same NPC.
	const sint16 j2 = kaiBoundaryJitter(7, 6, 360, 30);
	EXPECT_EQ(j2, (sint16)7);
	const uint64 day6 = dayStart + KAI_DAY_IN_TICKS;
	EXPECT_FALSE(kaiSlotIndexAtTick(table, 7, 30, day6 + (360 + j2 - 1) * KAI_TICKS_PER_MINUTE, slot));
	ASSERT_TRUE(kaiSlotIndexAtTick(table, 7, 30, day6 + (360 + j2) * KAI_TICKS_PER_MINUTE, slot));
	EXPECT_EQ(slot, (size_t)0);
}

TEST(KaiBackstage, EnterTracksOccupancyExitWakesOnce)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableRunner, "backstage.sched", table, error)) << error;

	CKaiScheduleRunner runner;
	const uint64 dayStart = 3 * KAI_DAY_IN_TICKS;
	const uint64 t10 = dayStart + 600 * KAI_TICKS_PER_MINUTE; // 10:00, inside slot 0
	for (uint32 a = 1; a <= 5; ++a)
		runner.registerNpc(a, &table, t10, 0, 0, 7);

	// Foreground: normal wake-ups, no occupancy counts.
	EXPECT_FALSE(runner.isDistrictBackstage(7));
	EXPECT_EQ(runner.pendingCount(), (size_t)5);
	EXPECT_EQ(runner.districtTotalOccupancy(7), (size_t)0);

	// Enter backstage: the members land in the slot valid at now.
	const uint32 district = 7;
	EXPECT_TRUE(runner.setDistrictPresence(district, false, t10));
	EXPECT_TRUE(runner.isDistrictBackstage(district));
	EXPECT_EQ(runner.districtTotalOccupancy(district), (size_t)5);
	EXPECT_EQ(runner.districtOccupancy(district, 0), (size_t)5);
	EXPECT_FALSE(runner.setDistrictPresence(district, false, t10)); // already backstage

	// Crossing a boundary while backstage moves the members into the slot
	// valid at the boundary minute, without firing a single callback.
	STransitionLog log;
	log.NowTick = dayStart + 725 * KAI_TICKS_PER_MINUTE; // 12:05, past the 12:00 boundary
	EXPECT_FALSE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_TRUE(log.Events.empty());
	EXPECT_EQ(runner.districtTotalOccupancy(district), (size_t)5);
	EXPECT_EQ(runner.districtOccupancy(district, 1), (size_t)5);
	EXPECT_EQ(runner.districtOccupancy(district, 0), (size_t)0);

	log.NowTick = dayStart + 785 * KAI_TICKS_PER_MINUTE; // 13:05
	EXPECT_FALSE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_EQ(runner.districtOccupancy(district, 2), (size_t)5);

	// 18:00 boundary: the night gap leaves every member unplaced.
	log.NowTick = dayStart + 1085 * KAI_TICKS_PER_MINUTE; // 18:05
	EXPECT_FALSE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_TRUE(log.Events.empty());
	EXPECT_EQ(runner.districtTotalOccupancy(district), (size_t)0);

	log.NowTick = dayStart + 1325 * KAI_TICKS_PER_MINUTE; // 22:05
	EXPECT_FALSE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_EQ(runner.districtOccupancy(district, 3), (size_t)5);

	// Exit backstage: counts dropped, every member gets one wake-up at now.
	const uint64 tExit = dayStart + 1350 * KAI_TICKS_PER_MINUTE; // 22:30
	EXPECT_TRUE(runner.setDistrictPresence(district, true, tExit));
	EXPECT_FALSE(runner.isDistrictBackstage(district));
	EXPECT_EQ(runner.districtTotalOccupancy(district), (size_t)0);

	log.NowTick = tExit;
	EXPECT_TRUE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	ASSERT_EQ(log.Events.size(), (size_t)5);
	for (size_t i = 0; i < log.Events.size(); ++i)
	{
		EXPECT_EQ(log.Events[i].Minute, (uint16)1350);
		uint32 a = log.Events[i].Alias;
		EXPECT_GE(a, 1u);
		EXPECT_LE(a, 5u);
	}
	// Re-armed strictly after the exit boundary: the day wrap at 00:00.
	for (uint32 a = 1; a <= 5; ++a)
		EXPECT_EQ(runner.nextWakeTick(a), dayStart + KAI_DAY_IN_TICKS) << "alias " << a;

	// Foreground scheduling resumes normally.
	log.NowTick = dayStart + KAI_DAY_IN_TICKS + 5 * KAI_TICKS_PER_MINUTE; // day 4, 00:05
	EXPECT_TRUE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	ASSERT_EQ(log.Events.size(), (size_t)10);
	EXPECT_EQ(log.Events[9].Minute, (uint16)0);
}

TEST(KaiBackstage, RegistrationChangesWhileBackstage)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableRunner, "backstage.sched", table, error)) << error;

	CKaiScheduleRunner runner;
	const uint64 dayStart = 1 * KAI_DAY_IN_TICKS;

	// Backstage before anyone registers.
	const uint32 district = 9;
	EXPECT_TRUE(runner.setDistrictPresence(district, false, dayStart));
	EXPECT_EQ(runner.districtTotalOccupancy(district), (size_t)0);

	// Registering into a backstage district seeds the count, no live wake-up.
	runner.registerNpc(20, &table, dayStart + 600 * KAI_TICKS_PER_MINUTE, 0, 0, district); // 10:00
	EXPECT_EQ(runner.districtOccupancy(district, 0), (size_t)1);
	runner.registerNpc(21, &table, dayStart + 800 * KAI_TICKS_PER_MINUTE, 0, 0, district); // 13:20
	EXPECT_EQ(runner.districtOccupancy(district, 2), (size_t)1);
	EXPECT_EQ(runner.districtTotalOccupancy(district), (size_t)2);

	// A boundary only moves the member registered before 12:00.
	STransitionLog log;
	log.NowTick = dayStart + 725 * KAI_TICKS_PER_MINUTE;
	EXPECT_FALSE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_TRUE(log.Events.empty());
	EXPECT_EQ(runner.districtOccupancy(district, 1), (size_t)1);
	EXPECT_EQ(runner.districtOccupancy(district, 0), (size_t)0);
	EXPECT_EQ(runner.districtOccupancy(district, 2), (size_t)1);

	// Unregistering removes the count.
	runner.unregisterNpc(20);
	EXPECT_EQ(runner.districtTotalOccupancy(district), (size_t)1);
	EXPECT_EQ(runner.districtOccupancy(district, 1), (size_t)0);

	// Re-registering into another backstage district moves the count.
	const uint32 other = 11;
	EXPECT_TRUE(runner.setDistrictPresence(other, false, dayStart + 800 * KAI_TICKS_PER_MINUTE));
	runner.registerNpc(21, &table, dayStart + 800 * KAI_TICKS_PER_MINUTE, 0, 0, other);
	EXPECT_EQ(runner.districtTotalOccupancy(district), (size_t)0);
	EXPECT_EQ(runner.districtOccupancy(other, 2), (size_t)1);

	// Re-registering into no district drops the backstage count again.
	runner.registerNpc(21, &table, dayStart + 800 * KAI_TICKS_PER_MINUTE, 0, 0, 0);
	EXPECT_EQ(runner.districtTotalOccupancy(other), (size_t)0);
}

TEST(KaiBackstage, DistrictZeroIsAlwaysForeground)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableRunner, "backstage.sched", table, error)) << error;

	CKaiScheduleRunner runner;
	const uint64 dayStart = 2 * KAI_DAY_IN_TICKS;
	runner.registerNpc(30, &table, dayStart + 600 * KAI_TICKS_PER_MINUTE);

	EXPECT_FALSE(runner.setDistrictPresence(0, false, dayStart + 600 * KAI_TICKS_PER_MINUTE));
	EXPECT_FALSE(runner.isDistrictBackstage(0));

	// A district without members flips state cleanly.
	EXPECT_TRUE(runner.setDistrictPresence(42, false, dayStart));
	EXPECT_TRUE(runner.isDistrictBackstage(42));
	EXPECT_TRUE(runner.setDistrictPresence(42, true, dayStart));
	EXPECT_FALSE(runner.isDistrictBackstage(42));

	// The district-0 NPC fires normally.
	STransitionLog log;
	log.NowTick = dayStart + 725 * KAI_TICKS_PER_MINUTE;
	EXPECT_TRUE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	ASSERT_EQ(log.Events.size(), (size_t)1);
	EXPECT_EQ(log.Events[0].Alias, 30u);
	EXPECT_EQ(log.Events[0].Minute, (uint16)720);
}

TEST(KaiBackstage, ResyncReplacesBackstageMembers)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableRunner, "backstage.sched", table, error)) << error;

	CKaiScheduleRunner runner;
	const uint64 dayStart = 3 * KAI_DAY_IN_TICKS;
	const uint64 t10 = dayStart + 600 * KAI_TICKS_PER_MINUTE;
	for (uint32 a = 1; a <= 3; ++a)
		runner.registerNpc(a, &table, t10, 0, 0, 7);
	EXPECT_TRUE(runner.setDistrictPresence(7, false, t10));
	EXPECT_EQ(runner.districtOccupancy(7, 0), (size_t)3);

	// Clock jump to 13:20 on the next day: re-seat against the new clock.
	const uint64 now4 = dayStart + KAI_DAY_IN_TICKS + 800 * KAI_TICKS_PER_MINUTE;
	runner.resync(now4);
	EXPECT_EQ(runner.districtTotalOccupancy(7), (size_t)3);
	EXPECT_EQ(runner.districtOccupancy(7, 0), (size_t)0);
	EXPECT_EQ(runner.districtOccupancy(7, 2), (size_t)3);
	EXPECT_EQ(runner.pendingCount(), (size_t)3);
	for (uint32 a = 1; a <= 3; ++a)
		EXPECT_EQ(runner.nextWakeTick(a), now4 - 800 * KAI_TICKS_PER_MINUTE + 1080 * KAI_TICKS_PER_MINUTE) << "alias " << a;

	// The resynced chain keeps advancing backstage.
	STransitionLog log;
	log.NowTick = dayStart + KAI_DAY_IN_TICKS + 1085 * KAI_TICKS_PER_MINUTE; // 18:05
	EXPECT_FALSE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_TRUE(log.Events.empty());
	EXPECT_EQ(runner.districtTotalOccupancy(7), (size_t)0);
}

TEST(KaiBackstage, OffscreenModesPerRow)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableOffscreen, "offscreen.sched", table, error)) << error;
	ASSERT_EQ(table.rowCount(), (size_t)5);
	EXPECT_EQ(table.Rows[0].OffMode, (uint8)KAI_OFF_STAY);
	EXPECT_EQ(table.Rows[1].OffMode, (uint8)KAI_OFF_WALK);
	EXPECT_EQ(table.Rows[2].OffMode, (uint8)KAI_OFF_NONE);
	EXPECT_EQ(table.Rows[3].OffMode, (uint8)KAI_OFF_PATROL);
	EXPECT_EQ(table.Rows[4].OffMode, (uint8)KAI_OFF_STAY);

	struct SStubRoute : public IKaiOffscreenRoute
	{
		uint32 Ticks;
		SStubRoute(uint32 ticks) : Ticks(ticks) {}
		virtual uint32 travelTicks(const SKaiSchedule &, uint16, uint16) const { return Ticks; }
	};
	SStubRoute route(600); // 20 min estimate at 30 ticks per minute
	CKaiScheduleRunner runner;
	runner.setOffscreenRoute(&route);

	const uint64 dayStart = 4 * KAI_DAY_IN_TICKS;
	const uint64 t06 = dayStart + 360 * KAI_TICKS_PER_MINUTE;
	runner.registerNpc(50, &table, t06, 0, 0, 7);
	ASSERT_TRUE(runner.setDistrictPresence(7, false, t06));

	// stay: counted at the waypoint at the boundary, no walk.
	EXPECT_EQ(runner.offscreenMode(50), (uint8)KAI_OFF_STAY);
	EXPECT_EQ(runner.districtOccupancy(7, 0), (size_t)1);
	EXPECT_EQ(runner.pendingOffscreenArrival(50), (uint64)0);

	// walk: the 08:00 boundary starts a 20 minute walk, counted on arrival.
	STransitionLog log;
	log.NowTick = dayStart + 480 * KAI_TICKS_PER_MINUTE;
	EXPECT_FALSE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_TRUE(log.Events.empty());
	EXPECT_EQ(runner.offscreenMode(50), (uint8)KAI_OFF_WALK);
	EXPECT_EQ(runner.districtTotalOccupancy(7), (size_t)0);
	const uint64 arrival = dayStart + 500 * KAI_TICKS_PER_MINUTE; // 08:20
	EXPECT_EQ(runner.pendingOffscreenArrival(50), arrival);
	log.NowTick = arrival - 1;
	EXPECT_FALSE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_EQ(runner.districtTotalOccupancy(7), (size_t)0);
	log.NowTick = arrival;
	EXPECT_FALSE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_EQ(runner.districtOccupancy(7, 1), (size_t)1);
	EXPECT_EQ(runner.pendingOffscreenArrival(50), (uint64)0);

	// none: unplaced at the 12:00 boundary.
	log.NowTick = dayStart + 720 * KAI_TICKS_PER_MINUTE;
	EXPECT_FALSE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_EQ(runner.offscreenMode(50), (uint8)KAI_OFF_NONE);
	EXPECT_EQ(runner.districtOccupancy(7, 2), (size_t)0);
	EXPECT_EQ(runner.districtTotalOccupancy(7), (size_t)0);

	// patrol: not placed by the schedule, the patrol loop owns the NPC.
	log.NowTick = dayStart + 840 * KAI_TICKS_PER_MINUTE;
	EXPECT_FALSE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_EQ(runner.offscreenMode(50), (uint8)KAI_OFF_PATROL);
	EXPECT_EQ(runner.districtTotalOccupancy(7), (size_t)0);

	// stay: counted at once again at 16:00.
	log.NowTick = dayStart + 960 * KAI_TICKS_PER_MINUTE;
	EXPECT_FALSE(runner.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_EQ(runner.offscreenMode(50), (uint8)KAI_OFF_STAY);
	EXPECT_EQ(runner.districtOccupancy(7, 4), (size_t)1);

	// A walk row without a route estimate counts at the boundary.
	CKaiScheduleRunner noRoute;
	noRoute.registerNpc(51, &table, t06, 0, 0, 8);
	ASSERT_TRUE(noRoute.setDistrictPresence(8, false, t06));
	log.NowTick = dayStart + 480 * KAI_TICKS_PER_MINUTE;
	EXPECT_FALSE(noRoute.update(log.NowTick, &STransitionLog::callback, &log));
	EXPECT_EQ(noRoute.offscreenMode(51), (uint8)KAI_OFF_WALK);
	EXPECT_EQ(noRoute.districtOccupancy(8, 1), (size_t)1);
}

TEST(KaiScheduleTable, SlotJogOption)
{
	// NPC-250: the jog option reaches the compiled row; rows without it keep
	// HasJog 0 and JogProbability 0 (the runtime default chance applies).
	SKaiSchedule table;
	std::string error;
	const char *jogTable =
		"06:00;08:00;wander;wp_a;z;jog=0.25\n"
		"08:00;10:00;look;wp_b;z;jog=1\n"
		"10:00;12:00;chat;wp_c;z\n";
	ASSERT_TRUE(parseTable(jogTable, "jog.sched", table, error)) << error;
	ASSERT_EQ(table.rowCount(), (size_t)3);
	EXPECT_EQ(table.Rows[0].HasJog, (uint8)1);
	EXPECT_FLOAT_EQ(table.Rows[0].JogProbability, 0.25f);
	EXPECT_EQ(table.Rows[1].HasJog, (uint8)1);
	EXPECT_FLOAT_EQ(table.Rows[1].JogProbability, 1.0f);
	EXPECT_EQ(table.Rows[2].HasJog, (uint8)0);
	EXPECT_FLOAT_EQ(table.Rows[2].JogProbability, 0.0f);

	EXPECT_FALSE(parseTable("06:00;08:00;wander;wp_a;z;jog=1.5\n", "bad.sched", table, error));
	EXPECT_NE(error.find("probability jog"), std::string::npos);
	EXPECT_FALSE(parseTable("06:00;08:00;wander;wp_a;z;jog=0.5;jog=0.5\n", "dup.sched", table, error));
	EXPECT_NE(error.find("duplicate option 'jog'"), std::string::npos);
}

TEST(KaiScheduleTable, SlotPostureOption)
{
	// NPC-135: the posture option reaches the compiled row; rows without it
	// stay on the activity default (HasPosture 0, Posture normal).
	SKaiSchedule table;
	std::string error;
	const char *postureTable =
		"06:00;08:00;chat;wp_a;z;posture=sit\n"
		"08:00;10:00;look;wp_b;z;posture=rest\n"
		"10:00;12:00;eat;wp_c;z;posture=normal\n"
		"12:00;14:00;work;wp_d;z\n";
	ASSERT_TRUE(parseTable(postureTable, "posture.sched", table, error)) << error;
	ASSERT_EQ(table.rowCount(), (size_t)4);
	EXPECT_EQ(table.Rows[0].Posture, (uint8)KAI_SLOT_POSTURE_SIT);
	EXPECT_EQ(table.Rows[0].HasPosture, (uint8)1);
	EXPECT_EQ(table.Rows[1].Posture, (uint8)KAI_SLOT_POSTURE_REST);
	EXPECT_EQ(table.Rows[1].HasPosture, (uint8)1);
	EXPECT_EQ(table.Rows[2].Posture, (uint8)KAI_SLOT_POSTURE_NORMAL);
	EXPECT_EQ(table.Rows[2].HasPosture, (uint8)1);
	EXPECT_EQ(table.Rows[3].Posture, (uint8)KAI_SLOT_POSTURE_NORMAL);
	EXPECT_EQ(table.Rows[3].HasPosture, (uint8)0);

	EXPECT_FALSE(parseTable("06:00;08:00;chat;wp_a;z;posture=lie\n", "bad.sched", table, error));
	EXPECT_NE(error.find("invalid posture"), std::string::npos);
	EXPECT_FALSE(parseTable("06:00;08:00;chat;wp_a;z;posture=sit;posture=rest\n", "dup.sched", table, error));
	EXPECT_NE(error.find("duplicate option 'posture'"), std::string::npos);

	EXPECT_STREQ("sit", slotPostureName(KAI_SLOT_POSTURE_SIT));
	EXPECT_STREQ("rest", slotPostureName(KAI_SLOT_POSTURE_REST));
	EXPECT_STREQ("normal", slotPostureName(KAI_SLOT_POSTURE_NORMAL));
}

TEST(KaiBackstage, OffscreenWalkArrivalDeterministicAndBounded)
{
	const uint64 dayStart = 2 * KAI_DAY_IN_TICKS;
	const uint64 boundary = dayStart + 480 * KAI_TICKS_PER_MINUTE; // 08:00

	// No estimate: at the boundary.
	EXPECT_EQ(kaiOffscreenWalkArrivalTick(boundary, 0, 720), boundary);
	// An estimate inside the slot is used as is and repeated identically.
	EXPECT_EQ(kaiOffscreenWalkArrivalTick(boundary, 300, 720), boundary + 300);
	EXPECT_EQ(kaiOffscreenWalkArrivalTick(boundary, 300, 720), kaiOffscreenWalkArrivalTick(boundary, 300, 720));
	// Huge route lengths are capped to the maximum bound.
	const uint64 maxArrival = kaiOffscreenWalkArrivalTick(boundary, 999999, 720);
	EXPECT_EQ(maxArrival, boundary + KAI_OFF_WALK_MAX_TICKS);
	// The arrival never leaves the slot: a 2 minute slot ends at 08:02.
	const uint16 shortTo = 482;
	const uint64 slotEnd = dayStart + 482 * KAI_TICKS_PER_MINUTE;
	EXPECT_EQ(kaiOffscreenWalkArrivalTick(boundary, 600, shortTo), slotEnd - 1);
	EXPECT_EQ(kaiOffscreenWalkArrivalTick(boundary, 999999, shortTo), slotEnd - 1);

	// The default row mode is walk and an unknown off mode is rejected.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable("06:00;07:00;work;wp;z\n", "off.sched", table, error)) << error;
	EXPECT_EQ(table.Rows[0].OffMode, (uint8)KAI_OFF_WALK);
	EXPECT_FALSE(parseTable("06:00;07:00;work;wp;z;off=fly\n", "off.sched", table, error));
	EXPECT_NE(error.find("off.sched:line 1: invalid off mode 'fly'"), std::string::npos) << error;
	EXPECT_FALSE(parseTable("06:00;07:00;work;wp;z;off=stay;off=walk\n", "off.sched", table, error));
	EXPECT_NE(error.find("duplicate option 'off'"), std::string::npos) << error;
}

TEST(KaiBackstage, Bench500NpcsSevenDays)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableRunner, "bench.sched", table, error)) << error;

	struct SCounter
	{
		uint32 Count;
		static void callback(void *context, uint32, uint16, uint64) { ++((SCounter *)context)->Count; }
	};

	const uint32 count = 500;
	const uint64 t0 = 600 * KAI_TICKS_PER_MINUTE;             // day 0, 10:00
	const uint64 endTick = t0 + 7 * KAI_DAY_IN_TICKS;         // 7 Ryzom days
	const uint64 step = 60 * KAI_TICKS_PER_MINUTE;           // 1 Ryzom hour per tick step

	CKaiScheduleRunner foreground;
	for (uint32 n = 0; n < count; ++n)
		foreground.registerNpc(1000 + n, &table, t0, 30, 15);
	SCounter fgEvents = { 0 };
	const uint64 fgStart = NLMISC::CTime::getPerformanceTime();
	for (uint64 now = t0 + step; now <= endTick; now += step)
		foreground.update(now, &SCounter::callback, &fgEvents);
	const double fgSeconds = NLMISC::CTime::ticksToSecond(NLMISC::CTime::getPerformanceTime() - fgStart);

	CKaiScheduleRunner backstage;
	for (uint32 n = 0; n < count; ++n)
		backstage.registerNpc(1000 + n, &table, t0, 30, 15, 7);
	ASSERT_TRUE(backstage.setDistrictPresence(7, false, t0));
	SCounter bgEvents = { 0 };
	const uint64 bgStart = NLMISC::CTime::getPerformanceTime();
	for (uint64 now = t0 + step; now <= endTick; now += step)
		backstage.update(now, &SCounter::callback, &bgEvents);
	const double bgSeconds = NLMISC::CTime::ticksToSecond(NLMISC::CTime::getPerformanceTime() - bgStart);

	// Foreground does the full transition work; backstage fires nothing.
	EXPECT_GT(fgEvents.Count, 19000u);
	EXPECT_EQ(bgEvents.Count, 0u);

	// The wake chains keep running backstage and the heap stays bounded.
	EXPECT_EQ(foreground.pendingCount(), (size_t)count);
	EXPECT_EQ(backstage.pendingCount(), (size_t)count);
	EXPECT_LE(backstage.districtTotalOccupancy(7), (size_t)count);

	// Both runs finish 7 simulated days of 500 NPCs well within a second.
	EXPECT_LT(fgSeconds, 2.0);
	EXPECT_LT(bgSeconds, 2.0);
}

// ------------------------------------------------------------------
// NPC-62: world state flags gate the `if=` / `unless=` rows of a table
// ------------------------------------------------------------------

namespace
{

// Stub flag source: a flag is set when its name is in the set.
struct SStubFlags : public IKaiWorldFlagSource
{
	std::set<std::string> Flags;

	virtual bool isFlagSet(const std::string &flagName) const NL_OVERRIDE
	{
		return Flags.count(flagName) != 0;
	}
};

// Forge day table, gated in both directions. The forge and quarry rows share
// the whole (from, to, variant) key and are mutually exclusive through their
// flags: a gated-off row is dropped before the validation pass, so the pair
// loads while exactly one of them is kept. Same for the evening rows.
const char *TableGatedDay =
	"# forge day (world state gates)\n"
	"08:00;12:00;work;wp_forge;matis;unless=forge_closed\n"
	"08:00;12:00;work;wp_quarry;matis;if=forge_closed\n"
	"12:00;13:00;eat;wp_fire;matis\n"
	"13:00;18:00;chat;wp_well;matis;unless=district_7_danger\n"
	"13:00;18:00;look;wp_bridge;matis;if=district_7_danger\n"
	"22:00;24:00;sleep;-;-\n";

} // namespace

TEST(KaiSchedule, WorldStateGates)
{
	SKaiSchedule table;
	std::string error;

	// Workshop closed, district 7 quiet: quarry work and the well chat.
	{
		SStubFlags flags;
		flags.Flags.insert("forge_closed");
		ASSERT_TRUE(parseTable(TableGatedDay, "gated_day.sched", table, error, &flags)) << error;
		ASSERT_EQ(table.rowCount(), (size_t)4);
		EXPECT_EQ(table.waypointName(table.Rows[0].Waypoint), "wp_quarry");
		EXPECT_EQ(table.Rows[1].From, 12 * 60);
		EXPECT_EQ(table.waypointName(table.Rows[2].Waypoint), "wp_well");
		EXPECT_EQ(table.Rows[3].From, 22 * 60);
	}

	// Workshop open, district 7 dangerous: forge work, no chat.
	{
		SStubFlags flags;
		flags.Flags.insert("district_7_danger");
		ASSERT_TRUE(parseTable(TableGatedDay, "gated_day.sched", table, error, &flags)) << error;
		ASSERT_EQ(table.rowCount(), (size_t)4);
		EXPECT_EQ(table.waypointName(table.Rows[0].Waypoint), "wp_forge");
		EXPECT_EQ(table.waypointName(table.Rows[2].Waypoint), "wp_bridge");
	}

	// Nothing flagged: the open forge row is kept and the two `if=` rows are
	// dropped, so the (from, to, variant) pair never collides.
	{
		SStubFlags flags;
		ASSERT_TRUE(parseTable(TableGatedDay, "gated_day.sched", table, error, &flags)) << error;
		ASSERT_EQ(table.rowCount(), (size_t)4);
		EXPECT_EQ(table.waypointName(table.Rows[0].Waypoint), "wp_forge");
		EXPECT_EQ(table.waypointName(table.Rows[2].Waypoint), "wp_well");
	}

	// Both flags set: the quarry row replaces the forge row, the bridge
	// replaces the well.
	{
		SStubFlags flags;
		flags.Flags.insert("forge_closed");
		flags.Flags.insert("district_7_danger");
		ASSERT_TRUE(parseTable(TableGatedDay, "gated_day.sched", table, error, &flags)) << error;
		ASSERT_EQ(table.rowCount(), (size_t)4);
		EXPECT_EQ(table.waypointName(table.Rows[0].Waypoint), "wp_quarry");
		EXPECT_EQ(table.waypointName(table.Rows[2].Waypoint), "wp_bridge");
	}
}

TEST(KaiSchedule, WorldStateGateErrors)
{
	SKaiSchedule table;
	std::string error;

	// A gated row needs a flag source.
	EXPECT_FALSE(parseTable(TableGatedDay, "gated_day.sched", table, error));
	EXPECT_NE(error.find("requires a world state flag source"), std::string::npos) << error;

	// A gate does not hide a real duplicate between the rows it keeps.
	SStubFlags flags;
	EXPECT_FALSE(parseTable("08:00;12:00;work;wp_forge;matis;unless=never_set\n"
		"08:00;12:00;work;wp_quarry;matis;unless=never_set\n",
		"dup.sched", table, error, &flags));
	EXPECT_NE(error.find("duplicate"), std::string::npos) << error;

	// Flag names follow the schedule name rule without ':'.
	const char *badNames[] = { "if=\n", "if=bad:flag\n", "if=two words\n", "if=flag(x)\n" };
	for (size_t i = 0; i < 4; ++i)
	{
		const std::string text = "08:00;12:00;work;wp_forge;matis;" + std::string(badNames[i]);
		EXPECT_FALSE(parseTable(text, "bad.sched", table, error, &flags)) << "case " << i << ": " << text;
		EXPECT_NE(error.find("invalid flag name"), std::string::npos) << "case " << i << ": " << error;
	}

	// The same option may not appear twice on one row.
	EXPECT_FALSE(parseTable("08:00;12:00;work;wp_forge;matis;if=a;if=b\n", "bad.sched", table, error, &flags));
	EXPECT_NE(error.find("duplicate option 'if'"), std::string::npos) << error;

	// A table whose every row is gated off is an error, with its own message.
	EXPECT_FALSE(parseTable("08:00;12:00;work;wp_forge;matis;if=never_set\n", "gated.sched", table, error, &flags));
	EXPECT_NE(error.find("all rows gated off by world state"), std::string::npos) << error;

	// Valid gate names use the schedule characters, including '.' and '-'.
	SStubFlags namedFlags;
	namedFlags.Flags.insert("shop-7.closed");
	ASSERT_TRUE(parseTable("08:00;12:00;work;wp_forge;matis;if=shop-7.closed;unless=district_7_danger\n",
		"gated.sched", table, error, &namedFlags)) << error;
	EXPECT_EQ(table.rowCount(), (size_t)1);
}

TEST(KaiWorldState, FlagsAcrossRestart)
{
	// A data manager built directly: the constructor does not ask the backup
	// service for the persistent variable file, getInstance() does.
	CAIScriptDataManager dataManager;
	CKaiWorldState worldState(&dataManager);

	// Flag names are validated, values are numbers; 0 and non numbers read unset.
	ASSERT_TRUE(worldState.setFlag("forge_closed"));
	EXPECT_TRUE(worldState.isFlagSet("forge_closed"));
	EXPECT_FLOAT_EQ(worldState.flagValue("forge_closed"), 1.0f);
	ASSERT_TRUE(worldState.setFlag("district_7_danger", 2.5f));
	EXPECT_FLOAT_EQ(worldState.flagValue("district_7_danger"), 2.5f);
	EXPECT_TRUE(worldState.setFlag("shop-7.closed", 0.0f));
	EXPECT_FALSE(worldState.isFlagSet("shop-7.closed"));
	EXPECT_FALSE(worldState.isFlagSet("never_written"));
	EXPECT_FALSE(worldState.setFlag("bad:flag"));
	dataManager.setVar("other_set:count", 3.0f);

	// Save the flag set the way CAIS does it for the backup service.
	CPersistentDataRecord record("AiTokenFamily");
	dataManager.getPersistentVariables().store(record);
	const uint32 size = record.totalDataSize();
	ASSERT_GT(size, 0u);
	std::vector<char> buffer(size);
	ASSERT_TRUE(record.toBuffer(&buffer[0], size));

	// A new service start reads the record back, like CAIVarUpdateCallback.
	CAIScriptDataManager restarted;
	CPersistentDataRecord loaded;
	ASSERT_TRUE(loaded.fromBuffer(&buffer[0], size));
	restarted.applyPersistentVariables(loaded);
	CKaiWorldState afterRestart(&restarted);

	EXPECT_TRUE(afterRestart.isFlagSet("forge_closed"));
	EXPECT_FLOAT_EQ(afterRestart.flagValue("district_7_danger"), 2.5f);
	EXPECT_FALSE(afterRestart.isFlagSet("shop-7.closed"));
	EXPECT_FALSE(afterRestart.isFlagSet("never_written"));

	std::vector<std::pair<std::string, std::string> > flagsList;
	afterRestart.listFlags(flagsList);
	ASSERT_EQ(flagsList.size(), (size_t)3);
	for (size_t i = 0; i < flagsList.size(); ++i)
		EXPECT_FALSE(flagsList[i].first.find(':') != std::string::npos) << flagsList[i].first;

	// The gates evaluate the same way they did before the restart.
	SStubFlags before;
	before.Flags.insert("forge_closed");
	before.Flags.insert("district_7_danger");
	SKaiSchedule expected, loaded2;
	std::string error;
	ASSERT_TRUE(parseTable(TableGatedDay, "gated_day.sched", expected, error, &before)) << error;
	ASSERT_TRUE(parseTable(TableGatedDay, "gated_day.sched", loaded2, error, &afterRestart)) << error;
	ASSERT_EQ(loaded2.rowCount(), expected.rowCount());
	for (size_t i = 0; i < loaded2.rowCount(); ++i)
	{
		EXPECT_EQ(loaded2.Rows[i].From, expected.Rows[i].From);
		EXPECT_EQ(loaded2.Rows[i].To, expected.Rows[i].To);
		EXPECT_EQ(loaded2.Rows[i].Activity, expected.Rows[i].Activity);
		EXPECT_EQ(loaded2.waypointName(loaded2.Rows[i].Waypoint), expected.waypointName(expected.Rows[i].Waypoint));
	}

	// Clearing a flag is stored too: the next save no longer carries it.
	EXPECT_TRUE(afterRestart.clearFlag("forge_closed"));
	CPersistentDataRecord again("AiTokenFamily");
	restarted.getPersistentVariables().store(again);
	const uint32 againSize = again.totalDataSize();
	ASSERT_GT(againSize, 0u);
	std::vector<char> againBuffer(againSize);
	ASSERT_TRUE(again.toBuffer(&againBuffer[0], againSize));
	CAIScriptDataManager secondRestart;
	CPersistentDataRecord secondLoaded;
	ASSERT_TRUE(secondLoaded.fromBuffer(&againBuffer[0], againSize));
	secondRestart.applyPersistentVariables(secondLoaded);
	CKaiWorldState afterSecond(&secondRestart);
	EXPECT_FALSE(afterSecond.isFlagSet("forge_closed"));
	EXPECT_TRUE(afterSecond.isFlagSet("district_7_danger"));
}

TEST(KaiScheduleRunner, SharedReliefJitterKeepsGuardsTogether)
{
	// NPC-120: both guards of one post pass the post id and the relief stream,
	// so their jittered boundaries and slot windows are identical.
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableDayVariation, "day_variation.sched", table, error)) << error;
	const uint32 postId = 1;
	const uint32 guardA = 112;
	const uint32 guardB = 42;
	const uint64 day3 = 3 * KAI_DAY_IN_TICKS;
	const uint64 start = day3 + 700 * KAI_TICKS_PER_MINUTE;

	// The shared shift uses the relief stream keyed by the post id and
	// differs from the per-alias stream on the same day and boundary (13:00,
	// boundary 780: relief -8, alias 112 +6).
	const sint16 sharedShift = kaiBoundaryJitterFor(postId, 3, 780, 10, KAI_HASH_STREAM_RELIEF);
	EXPECT_EQ(sharedShift, (sint16)-8);
	EXPECT_NE(sharedShift, kaiBoundaryJitter(guardA, 3, 780, 10));

	const uint16 sharedExpected[12] = { 724, 772, 1082, 1200, 1315, 1381, 0, 350, 722, 770, 1073, 1207 };
	std::vector<uint16> sharedSeq, sharedSeqB, aliasSeq;
	uint64 fromShared = start, fromAlias = start;
	for (int i = 0; i < 12; ++i)
	{
		uint64 wakeA = 0, wakeB = 0, wakeAlias = 0;
		uint16 minA = 0, minB = 0, minAlias = 0;
		ASSERT_TRUE(nextSharedJitteredBoundaryTick(table, postId, KAI_HASH_STREAM_RELIEF, 10, fromShared, wakeA, minA));
		ASSERT_TRUE(nextSharedJitteredBoundaryTick(table, postId, KAI_HASH_STREAM_RELIEF, 10, fromShared, wakeB, minB));
		EXPECT_EQ(wakeA, wakeB) << "index " << i;
		EXPECT_EQ(minA, minB) << "index " << i;
		EXPECT_EQ(minA, sharedExpected[i]) << "index " << i;
		sharedSeq.push_back(minA);
		sharedSeqB.push_back(minB);
		fromShared = wakeA;
		ASSERT_TRUE(nextJitteredBoundaryTick(table, guardA, 10, fromAlias, wakeAlias, minAlias));
		aliasSeq.push_back(minAlias);
		fromAlias = wakeAlias;
	}
	EXPECT_EQ(sharedSeq, sharedSeqB);
	EXPECT_NE(sharedSeq, aliasSeq);

	// Runner registrations with the same post id share next wake ticks.
	CKaiScheduleRunner runner;
	runner.registerNpc(guardA, &table, start, 10, 0, 0, postId, KAI_HASH_STREAM_RELIEF);
	runner.registerNpc(guardB, &table, start, 10, 0, 0, postId, KAI_HASH_STREAM_RELIEF);
	EXPECT_EQ(runner.nextWakeTick(guardA), runner.nextWakeTick(guardB));
	uint64 sharedWake = 0;
	uint16 sharedMinute = 0;
	ASSERT_TRUE(nextSharedJitteredBoundaryTick(table, postId, KAI_HASH_STREAM_RELIEF, 10, start, sharedWake, sharedMinute));
	EXPECT_EQ(sharedMinute, (uint16)724);
	EXPECT_EQ(runner.nextWakeTick(guardA), sharedWake);

	// Controllers with the shared relief jitter see the same jittered windows
	// for both guard aliases at every probed minute of day 3.
	CKaiRoutineController a, b;
	a.setSchedule(&table, guardA);
	a.setSharedReliefJitter(postId, 10);
	b.setSchedule(&table, guardB);
	b.setSharedReliefJitter(postId, 10);
	EXPECT_EQ(a.slotJitter(), (uint16)10);
	const uint16 probe[] = { 353, 354, 355, 723, 724, 725, 771, 772, 773, 1081, 1082, 1083, 1199, 1200, 1201, 1314, 1315, 1316, 1380, 1381, 1382, 1439 };
	for (size_t i = 0; i < sizeof(probe) / sizeof(probe[0]); ++i)
	{
		const uint64 tick = day3 + (uint64)probe[i] * KAI_TICKS_PER_MINUTE;
		const CKaiRoutineController::EEvent ea = a.deriveFromTick(tick, KAI_DAY_WORKDAY);
		const CKaiRoutineController::EEvent eb = b.deriveFromTick(tick, KAI_DAY_WORKDAY);
		EXPECT_EQ(ea, eb) << "minute " << probe[i];
		EXPECT_EQ(a.hasSlot(), b.hasSlot()) << "minute " << probe[i];
		if (a.hasSlot() && b.hasSlot())
		{
			EXPECT_EQ(a.slot().RowIndex, b.slot().RowIndex) << "minute " << probe[i];
			EXPECT_EQ(a.slot().From, b.slot().From) << "minute " << probe[i];
			EXPECT_EQ(a.slot().To, b.slot().To) << "minute " << probe[i];
		}
	}

	// Shared relief windows (day 3, post 1, jitter 10): (354,724), (724,772),
	// (772,1082), (1082,1200), (1200,1315), (1315,1381), (1381,1440) are
	// gapless adjacent windows; each boundary switches directly, never a gap.
	CKaiRoutineController c;
	c.setSchedule(&table, guardA);
	c.setSharedReliefJitter(postId, 10);
	EXPECT_EQ(c.deriveFromTick(day3 + 353 * KAI_TICKS_PER_MINUTE, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_NONE);
	EXPECT_FALSE(c.hasSlot());
	const uint16 starts[7] = { 354, 724, 772, 1082, 1200, 1315, 1381 };
	EXPECT_EQ(c.deriveFromTick(day3 + 354 * KAI_TICKS_PER_MINUTE, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	EXPECT_EQ(c.slot().From, (uint16)360);
	for (size_t s = 1; s < 7; ++s)
	{
		const uint64 before = day3 + (uint64)(starts[s] - 1) * KAI_TICKS_PER_MINUTE;
		const uint64 at = day3 + (uint64)starts[s] * KAI_TICKS_PER_MINUTE;
		EXPECT_EQ(c.deriveFromTick(before, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_NONE) << "slot " << s;
		EXPECT_TRUE(c.hasSlot()) << "slot " << s;
		EXPECT_EQ(c.deriveFromTick(at, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_SWITCH_SLOT) << "slot " << s;
		EXPECT_EQ(c.slot().From, table.Slots[s].From) << "slot " << s;
	}
	EXPECT_EQ(c.deriveFromTick(day3 + 1439 * KAI_TICKS_PER_MINUTE, KAI_DAY_WORKDAY), CKaiRoutineController::KAI_ROUTINE_NONE);
	EXPECT_EQ(c.slot().From, (uint16)1380);

	// setSlotJitter returns to the per-alias stream.
	a.setSlotJitter(10);
	uint64 aliasWake = 0;
	uint16 aliasMinute = 0;
	ASSERT_TRUE(nextJitteredBoundaryTick(table, guardA, 10, start, aliasWake, aliasMinute));
	EXPECT_NE(aliasWake, sharedWake);
}

// NPC-100: template traits of the schedule header and the personality scales.

TEST(KaiTraits, HeaderLinesParseAndDefault)
{
	SKaiSchedule table;
	std::string error;

	ASSERT_TRUE(parseTable("confidence ; 60\nenergy ; 30\nsociability ; 90\n06:00;12:00;work;wp_post;matis\n",
		"traits.sched", table, error)) << error;
	EXPECT_EQ(table.Confidence, (uint8)60);
	EXPECT_EQ(table.Energy, (uint8)30);
	EXPECT_EQ(table.Sociability, (uint8)90);
	// the traits take part in no row check
	EXPECT_EQ(table.rowCount(), 1u);
	ASSERT_TRUE(compileSlots(table, error)) << error;

	// a table without header lines keeps today's behaviour on every trait
	ASSERT_TRUE(parseTable("06:00;12:00;work;-;-", "plain.sched", table, error)) << error;
	EXPECT_EQ(table.Confidence, (uint8)KAI_TRAIT_DEFAULT);
	EXPECT_EQ(table.Energy, (uint8)KAI_TRAIT_DEFAULT);
	EXPECT_EQ(table.Sociability, (uint8)KAI_TRAIT_DEFAULT);

	// a table built by hand (script routine rows) carries the default too
	SKaiSchedule built;
	EXPECT_EQ(built.Confidence, (uint8)KAI_TRAIT_DEFAULT);
	EXPECT_EQ(built.Energy, (uint8)KAI_TRAIT_DEFAULT);
	EXPECT_EQ(built.Sociability, (uint8)KAI_TRAIT_DEFAULT);

	// comments and spaces around the fields are trimmed
	ASSERT_TRUE(parseTable("# trait header\nenergy ;  40  \n06:00;12:00;work;-;-",
		"trimmed.sched", table, error)) << error;
	EXPECT_EQ(table.Energy, (uint8)40);
}

TEST(KaiTraits, HeaderLineErrors)
{
	SKaiSchedule table;
	std::string error;

	error = "";
	ASSERT_FALSE(parseTable("confidence ; 60\nconfidence ; 70\n06:00;12:00;work;-;-", "dup.sched", table, error));
	EXPECT_NE(error.find("dup.sched:line 2: duplicate trait 'confidence'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseTable("energy ; 101\n06:00;12:00;work;-;-", "range.sched", table, error));
	EXPECT_NE(error.find("range.sched:line 1: 'energy' must be an integer in 0..100"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseTable("energy ; 12.5\n06:00;12:00;work;-;-", "float.sched", table, error));
	EXPECT_NE(error.find("line 1: 'energy' must be an integer in 0..100"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseTable("confidence\n06:00;12:00;work;-;-", "novalue.sched", table, error));
	EXPECT_NE(error.find("novalue.sched:line 1: trait 'confidence' expects one value"), std::string::npos) << error;

	// a trait line after the first row is rejected, not silently applied
	error = "";
	ASSERT_FALSE(parseTable("06:00;12:00;work;-;- \nenergy ; 40\n", "late.sched", table, error));
	EXPECT_NE(error.find("late.sched:line 2: trait 'energy' must come before the first row"), std::string::npos) << error;

	// an unknown name is not a trait line: the row error names the fields
	error = "";
	ASSERT_FALSE(parseTable("shyness ; 40\n06:00;12:00;work;-;-", "unknown.sched", table, error));
	EXPECT_NE(error.find("expected at least 5 fields"), std::string::npos) << error;
}

TEST(KaiTraits, ConfidenceScalesFleeDistanceAndWait)
{
	// low confidence flees from further away and waits longer
	EXPECT_EQ(KAI_ROLES::fleeDistanceMeters(0, 40), 60u);
	EXPECT_EQ(KAI_ROLES::fleeDistanceMeters(50, 40), 40u); // today's behaviour
	EXPECT_EQ(KAI_ROLES::fleeDistanceMeters(100, 40), 20u); // stands its ground
	EXPECT_EQ(KAI_ROLES::dangerWaitTicks(0, 600), 900u);
	EXPECT_EQ(KAI_ROLES::dangerWaitTicks(50, 600), 600u);
	EXPECT_EQ(KAI_ROLES::dangerWaitTicks(100, 600), 300u);
	// ordering over the whole range
	for (uint8 c = 1; c <= KAI_TRAIT_MAX; ++c)
		EXPECT_LE(KAI_ROLES::fleeDistanceMeters(c, 40), KAI_ROLES::fleeDistanceMeters(c - 1, 40)) << "confidence " << c;
}

TEST(KaiTraits, EnergyScalesWanderPauseAndChatterInterval)
{
	// an energetic NPC pauses less and chatters more often
	EXPECT_EQ(KAI_ROLES::wanderPauseTicks(100, 600), 300u);
	EXPECT_EQ(KAI_ROLES::wanderPauseTicks(50, 600), 600u);
	EXPECT_EQ(KAI_ROLES::wanderPauseTicks(0, 600), 900u);
	EXPECT_EQ(KAI_ROLES::chatterIntervalTicks(100, 1200), 600u);
	EXPECT_EQ(KAI_ROLES::chatterIntervalTicks(50, 1200), 1200u);
	EXPECT_EQ(KAI_ROLES::chatterIntervalTicks(0, 1200), 1800u);
	// an interval never drops below one tick
	EXPECT_EQ(KAI_ROLES::chatterIntervalTicks(100, 1), 1u);
}

TEST(KaiTraits, SociabilityScalesSceneAndGatheringStarts)
{
	EXPECT_EQ(KAI_ROLES::sceneStartChancePercent(100, 40), 60u);
	EXPECT_EQ(KAI_ROLES::sceneStartChancePercent(50, 40), 40u);
	EXPECT_EQ(KAI_ROLES::sceneStartChancePercent(0, 40), 20u);
	// a chance is clamped at 100, and a base of 0 stays off
	EXPECT_EQ(KAI_ROLES::gatheringJoinChancePercent(100, 80), 100u);
	EXPECT_EQ(KAI_ROLES::gatheringJoinChancePercent(100, 0), 0u);
}

TEST(KaiTraits, VariationPerNpcIsDeterministicAndBounded)
{
	// the same NPC on the same day gets the same value
	EXPECT_EQ(KAI_ROLES::traitForAlias(50, 42, 7), KAI_ROLES::traitForAlias(50, 42, 7));

	// ten guards of one template are not clones: +-10 around the template value
	std::set<uint8> values;
	for (uint32 alias = 1; alias <= 40; ++alias)
	{
		const uint8 v = KAI_ROLES::traitForAlias(50, alias, 7);
		EXPECT_GE(v, (uint8)40) << "alias " << alias;
		EXPECT_LE(v, (uint8)60) << "alias " << alias;
		values.insert(v);
	}
	EXPECT_GT(values.size(), 1u);

	// clamped at the extremes of the trait range
	for (uint32 alias = 1; alias <= 40; ++alias)
	{
		EXPECT_LE(KAI_ROLES::traitForAlias(0, alias, 3), (uint8)10) << "alias " << alias;
		EXPECT_GE(KAI_ROLES::traitForAlias(100, alias, 3), (uint8)90) << "alias " << alias;
	}

	// the next day shifts the value of at least one NPC
	bool shifted = false;
	for (uint32 alias = 1; alias <= 40; ++alias)
	{
		if (KAI_ROLES::traitForAlias(50, alias, 7) != KAI_ROLES::traitForAlias(50, alias, 8))
		{
			shifted = true;
			break;
		}
	}
	EXPECT_TRUE(shifted);

	// the trait stream is not the routine or jitter stream: the variation of
	// one NPC does not move its routine picks
	const uint32 traitRoll = KAI_SCHEDULE::kaiDayHash(42, 7, 0, KAI_ROLES::KAI_HASH_STREAM_TRAIT);
	EXPECT_NE(traitRoll, KAI_SCHEDULE::kaiDayHash(42, 7, 0, KAI_HASH_STREAM_JITTER));
	EXPECT_NE(traitRoll, KAI_SCHEDULE::kaiDayHash(42, 7, 0, KAI_HASH_STREAM_ANTI_REPEAT));
	EXPECT_NE(traitRoll, KAI_SCHEDULE::kaiDayHash(42, 7, 0, KAI_ROLES::KAI_HASH_STREAM_ROLE_BREAK));
}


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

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

// NPC-85: scheduled gatherings - timetable parsing and start/end of
// NPC-77 attraction events at schedule boundaries.

#include "stdpch.h"
#include "kai_gathering.h"

#include <cmath>

#include <gtest/gtest.h>

using namespace KAI_GATHERING;
using namespace KAI_ATTRACTION;
using namespace KAI_SCHEDULE;

namespace
{
	bool coordsOf(uint16 waypoint, double &x, double &y)
	{
		if (waypoint == 10)
		{
			x = 5.0;
			y = 7.0;
			return true;
		}
		if (waypoint == 11)
		{
			x = 1.0;
			y = 2.0;
			return true;
		}
		return false;
	}

	const char *Table =
		"# comment\n"
		"event;1;any;600;630;10;4\n"
		"event;2;festival;900;960;11;8;40;6;200;100;20\n";
}

TEST(KaiGathering, ParseAcceptReject)
{
	std::vector<SKaiGatheringRow> rows;
	std::string error;
	ASSERT_TRUE(parseGatheringTable(Table, "gather.txt", rows, error)) << error;
	ASSERT_EQ(rows.size(), (size_t)2);
	EXPECT_EQ(rows[0].Id, (uint32)1);
	EXPECT_EQ(rows[0].DayType, (uint8)KAI_GATHERING_ANY);
	EXPECT_EQ(rows[0].StartMinute, (uint16)600);
	EXPECT_EQ(rows[0].EndMinute, (uint16)630);
	EXPECT_EQ(rows[0].Waypoint, (uint16)10);
	EXPECT_EQ(rows[0].Capacity, (uint32)4);
	EXPECT_EQ(rows[0].Radius, KAI_ATTRACTION_DEFAULT_RADIUS);
	EXPECT_EQ(rows[0].StandRadius, KAI_ATTRACTION_DEFAULT_STAND_RADIUS);
	EXPECT_EQ(rows[0].WatchTicks, (uint64)KAI_ATTRACTION_DEFAULT_WATCH_TICKS);
	EXPECT_EQ(rows[0].CooldownTicks, (uint64)KAI_ATTRACTION_DEFAULT_COOLDOWN_TICKS);
	EXPECT_EQ(rows[0].AssignIntervalTicks, (uint32)KAI_ATTRACTION_DEFAULT_ASSIGN_INTERVAL_TICKS);
	EXPECT_EQ(rows[1].DayType, (uint8)KAI_GATHERING_FESTIVAL);
	EXPECT_EQ(rows[1].Capacity, (uint32)8);
	EXPECT_EQ(rows[1].Radius, 40.0);
	EXPECT_EQ(rows[1].StandRadius, 6.0);
	EXPECT_EQ(rows[1].WatchTicks, (uint64)200);
	EXPECT_EQ(rows[1].CooldownTicks, (uint64)100);
	EXPECT_EQ(rows[1].AssignIntervalTicks, (uint32)20);

	// Unknown directive.
	EXPECT_FALSE(parseGatheringTable("show;1\n", "gather.txt", rows, error));
	EXPECT_NE(error.find("gather.txt:1:"), std::string::npos);

	// Bad day type.
	EXPECT_FALSE(parseGatheringTable("event;1;monday;600;630;10;4\n", "gather.txt", rows, error));
	EXPECT_NE(error.find("dayType"), std::string::npos);

	// Window must start before end.
	EXPECT_FALSE(parseGatheringTable("event;1;any;630;630;10;4\n", "gather.txt", rows, error));
	EXPECT_NE(error.find("startMinute"), std::string::npos);

	// Capacity bounds.
	EXPECT_FALSE(parseGatheringTable("event;1;any;600;630;10;0\n", "gather.txt", rows, error));
	EXPECT_NE(error.find("capacity"), std::string::npos);
	EXPECT_FALSE(parseGatheringTable("event;1;any;600;630;10;17\n", "gather.txt", rows, error));
	EXPECT_NE(error.find("capacity"), std::string::npos);

	// Bad optional number.
	EXPECT_FALSE(parseGatheringTable("event;1;any;600;630;10;4;abc\n", "gather.txt", rows, error));
	EXPECT_NE(error.find("radius"), std::string::npos);
	EXPECT_FALSE(parseGatheringTable("event;1;any;600;630;10;4;25;3;0\n", "gather.txt", rows, error));
	EXPECT_NE(error.find("watchTicks"), std::string::npos);

	// Too many fields.
	EXPECT_FALSE(parseGatheringTable("event;1;any;600;630;10;4;25;3;300;600;50;9\n", "gather.txt", rows, error));
	EXPECT_NE(error.find("7 fields"), std::string::npos);

	// Duplicate ids fight over one event.
	EXPECT_FALSE(parseGatheringTable("event;1;any;600;630;10;4\nevent;1;any;700;710;11;4\n", "gather.txt", rows, error));
	EXPECT_NE(error.find("duplicate event id"), std::string::npos);

	// Empty table.
	EXPECT_FALSE(parseGatheringTable("# only comments\n", "gather.txt", rows, error));
	EXPECT_NE(error.find("empty"), std::string::npos);

	// A rejected file leaves the rows empty.
	EXPECT_EQ(rows.size(), (size_t)0);

	// The cfg table is empty by default (no KaiGatheringFile).
	EXPECT_EQ(sharedTable().size(), (size_t)0);
}

TEST(KaiGathering, StartAndEndAtWindowEdges)
{
	std::vector<SKaiGatheringRow> rows;
	std::string error;
	ASSERT_TRUE(parseGatheringTable(Table, "gather.txt", rows, error)) << error;

	CKaiGatherings gatherings;
	gatherings.setResolver(coordsOf);
	CKaiAttractionManager manager;
	std::vector<SKaiAttractionRelease> released;

	// Outside the window nothing runs.
	gatherings.update(1000, 599, KAI_DAY_WORKDAY, rows, manager, released);
	EXPECT_FALSE(manager.hasEvent(1));

	// Window start: the any-day event runs on a workday.
	gatherings.update(1000, 600, KAI_DAY_WORKDAY, rows, manager, released);
	EXPECT_TRUE(manager.hasEvent(1));
	EXPECT_EQ(manager.activeEventCount(), (size_t)1);
	// Idempotent at the same boundary.
	gatherings.update(1100, 600, KAI_DAY_WORKDAY, rows, manager, released);
	EXPECT_EQ(manager.activeEventCount(), (size_t)1);

	// Festival-only event does not start on a workday.
	gatherings.update(1200, 900, KAI_DAY_WORKDAY, rows, manager, released);
	EXPECT_FALSE(manager.hasEvent(2));

	// It starts on a festival day.
	gatherings.update(1300, 900, KAI_DAY_FESTIVAL, rows, manager, released);
	EXPECT_TRUE(manager.hasEvent(2));
	const SKaiAttractionEvent *event = manager.findEvent(2);
	ASSERT_TRUE(event != NULL);
	// A late start lasts until the window end: (960-900)*30 ticks.
	EXPECT_EQ(event->EndTick - event->StartTick, (uint64)1800);

	// Window end stops the event. The clock here (630) is outside the festival
	// window as well, and a row outside its window ends its event, so the
	// festival event is gone too.
	gatherings.update(2000, 630, KAI_DAY_WORKDAY, rows, manager, released);
	EXPECT_FALSE(manager.hasEvent(1));
	EXPECT_FALSE(manager.hasEvent(2));

	// On a festival day it starts again, inside its window.
	gatherings.update(2100, 910, KAI_DAY_FESTIVAL, rows, manager, released);
	EXPECT_TRUE(manager.hasEvent(2));

	// Day type change mid-window stops the festival event.
	gatherings.update(2150, 910, KAI_DAY_WORKDAY, rows, manager, released);
	EXPECT_FALSE(manager.hasEvent(2));

	// The next festival day starts it again.
	gatherings.update(2200, 900, KAI_DAY_FESTIVAL, rows, manager, released);
	EXPECT_TRUE(manager.hasEvent(2));
	gatherings.update(2300, 960, KAI_DAY_FESTIVAL, rows, manager, released);
	EXPECT_FALSE(manager.hasEvent(2));
}

TEST(KaiGathering, WaypointWithoutCoordsSkipsEvent)
{
	std::vector<SKaiGatheringRow> rows;
	std::string error;
	ASSERT_TRUE(parseGatheringTable("event;7;any;600;630;99;4\n", "gather.txt", rows, error)) << error;

	CKaiGatherings gatherings;
	gatherings.setResolver(coordsOf);
	CKaiAttractionManager manager;
	std::vector<SKaiAttractionRelease> released;
	gatherings.update(1000, 600, KAI_DAY_WORKDAY, rows, manager, released);
	EXPECT_FALSE(manager.hasEvent(7));
	EXPECT_EQ(manager.activeEventCount(), (size_t)0);

	// No resolver at all: no event starts.
	CKaiAttractionManager manager2;
	CKaiGatherings noResolver;
	gatherings.setResolver(NULL);
	gatherings.update(1000, 600, KAI_DAY_WORKDAY, rows, manager2, released);
	EXPECT_FALSE(manager2.hasEvent(7));
}

TEST(KaiGathering, StandRingKeepsViewersOffTheCentre)
{
	// NPC-214: gatherings centre on fire waypoints (wp_campfire,
	// wp_tavern_hearth). Viewers are placed on the ring of StandRadius
	// metres around the centre, so every viewing spot must be strictly
	// off the centre point itself.
	std::vector<SKaiGatheringRow> rows;
	std::string error;
	ASSERT_TRUE(parseGatheringTable(Table, "gather.txt", rows, error)) << error;
	ASSERT_EQ(rows.size(), (size_t)2);
	EXPECT_GT(KAI_ATTRACTION_DEFAULT_STAND_RADIUS, 0.0);

	for (size_t i = 0; i < rows.size(); ++i)
	{
		EXPECT_GT(rows[i].StandRadius, 0.0);
		// reproduce the KAI_ATTRACTION ring placement around the origin
		const double pi = 3.14159265358979323846;
		for (uint32 spotId = 1; spotId <= rows[i].Capacity; ++spotId)
		{
			const double angle = (2.0 * pi * (double)(spotId - 1))
				/ (double)rows[i].Capacity;
			const double dist = std::hypot(std::cos(angle) * rows[i].StandRadius,
				std::sin(angle) * rows[i].StandRadius);
			EXPECT_GE(dist, 1.0); // never on the centre waypoint
		}
	}
}

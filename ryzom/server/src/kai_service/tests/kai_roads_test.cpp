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
#include "kai_roads.h"

#include <gtest/gtest.h>

using namespace KAI_ROADS;

TEST(KaiRoads, EmptyGraph)
{
	const SReport report = analyze(SGraph(), std::vector<SWaypoint>());
	EXPECT_EQ(0u, report.ZoneCount);
	EXPECT_EQ(0u, report.RoadCount);
	EXPECT_EQ(0u, report.RoadsMissingStart);
	EXPECT_EQ(0u, report.RoadsMissingEnd);
	EXPECT_EQ(0u, report.ZonesWithoutRoad);
	EXPECT_EQ(0u, report.LargestComponentZones);
	EXPECT_EQ(0.0, report.LargestComponentShare);
	EXPECT_EQ(0u, report.ComponentCount);
	EXPECT_EQ(0u, report.WaypointCount);
	EXPECT_EQ(0u, report.WaypointsInZone);
	EXPECT_EQ(0u, report.WaypointsOutsideZone);
	EXPECT_FALSE(report.FirstWaypointInZone);
	EXPECT_EQ(0u, report.WaypointsUnreachable);
}

TEST(KaiRoads, TwoComponentGraphCounts)
{
	SGraph graph;
	graph.Zones.push_back(SZone(1, "harbour", true));
	graph.Zones.push_back(SZone(2, "square", true));
	graph.Zones.push_back(SZone(3, "gate", true));
	graph.Zones.push_back(SZone(4, "island", true));
	graph.Zones.push_back(SZone(5, "dock", true));
	graph.Zones.push_back(SZone(6, "shrine", false));
	// Component 1: 1-2-3 (3 zones). Component 2: 4-5 (2 zones), zone 6 isolated.
	graph.Roads.push_back(SRoad(10, 1, 2, true, true));
	graph.Roads.push_back(SRoad(11, 2, 3, true, true));
	graph.Roads.push_back(SRoad(12, 4, 5, true, true));
	graph.Roads.push_back(SRoad(13, 5, 0, true, false)); // missing end
	graph.Roads.push_back(SRoad(14, 0, 4, false, true)); // missing start
	const SReport report = analyze(graph, std::vector<SWaypoint>());
	EXPECT_EQ(6u, report.ZoneCount);
	EXPECT_EQ(5u, report.RoadCount);
	EXPECT_EQ(1u, report.RoadsMissingStart);
	EXPECT_EQ(1u, report.RoadsMissingEnd);
	EXPECT_EQ(1u, report.ZonesWithoutRoad);
	EXPECT_EQ(3u, report.LargestComponentZones);
	EXPECT_EQ(0.5, report.LargestComponentShare);
	EXPECT_EQ(3u, report.ComponentCount);
}

TEST(KaiRoads, WaypointOutsideAllZones)
{
	SGraph graph;
	graph.Zones.push_back(SZone(1, "harbour", true));
	graph.Zones.push_back(SZone(2, "square", true));
	graph.Roads.push_back(SRoad(10, 1, 2, true, true));

	std::vector<SWaypoint> waypoints;
	waypoints.push_back(SWaypoint("harbour", 1));
	waypoints.push_back(SWaypoint("field", KAI_ROADS_NO_ZONE));
	waypoints.push_back(SWaypoint("square", 2));
	const SReport report = analyze(graph, waypoints);
	EXPECT_EQ(3u, report.WaypointCount);
	EXPECT_EQ(2u, report.WaypointsInZone);
	EXPECT_EQ(1u, report.WaypointsOutsideZone);
	EXPECT_STREQ("harbour", report.FirstWaypointName.c_str());
	EXPECT_TRUE(report.FirstWaypointInZone);
	EXPECT_EQ(2u, report.ReachableZonesFromFirst);
	EXPECT_EQ(0u, report.WaypointsUnreachable);
}

TEST(KaiRoads, WaypointsInDisconnectedComponentAreUnreachable)
{
	SGraph graph;
	graph.Zones.push_back(SZone(1, "harbour", true));
	graph.Zones.push_back(SZone(2, "square", true));
	graph.Zones.push_back(SZone(3, "island", true));
	graph.Roads.push_back(SRoad(10, 1, 2, true, true));
	// Island has a self road only, so its graph component is separate.
	graph.Roads.push_back(SRoad(11, 3, 3, true, true));

	std::vector<SWaypoint> waypoints;
	waypoints.push_back(SWaypoint("harbour", 1));
	waypoints.push_back(SWaypoint("square", 2));
	waypoints.push_back(SWaypoint("island", 3));
	const SReport report = analyze(graph, waypoints);
	EXPECT_EQ(3u, report.WaypointsInZone);
	EXPECT_EQ(0u, report.WaypointsOutsideZone);
	EXPECT_EQ(2u, report.ReachableZonesFromFirst);
	EXPECT_EQ(1u, report.WaypointsUnreachable);
	EXPECT_EQ(2u, report.ComponentCount);
	EXPECT_EQ(2u, report.LargestComponentZones);
}

TEST(KaiRoads, FirstWaypointOutsideZoneHasNoReachability)
{
	SGraph graph;
	graph.Zones.push_back(SZone(1, "harbour", true));
	std::vector<SWaypoint> waypoints;
	waypoints.push_back(SWaypoint("field", KAI_ROADS_NO_ZONE));
	waypoints.push_back(SWaypoint("harbour", 1));
	const SReport report = analyze(graph, waypoints);
	EXPECT_FALSE(report.FirstWaypointInZone);
	EXPECT_EQ(1u, report.WaypointsOutsideZone);
	EXPECT_EQ(0u, report.WaypointsUnreachable);
	EXPECT_EQ(0u, report.ReachableZonesFromFirst);
}

TEST(KaiRoads, FindPathCostPicksCheapestRoute)
{
	std::vector<SWeightedRoad> roads;
	roads.push_back(SWeightedRoad(1, 5, 100.f)); // direct but expensive
	roads.push_back(SWeightedRoad(1, 2, 10.f));
	roads.push_back(SWeightedRoad(2, 3, 10.f));
	roads.push_back(SWeightedRoad(3, 5, 10.f));
	roads.push_back(SWeightedRoad(3, 4, 5.f));
	roads.push_back(SWeightedRoad(4, 5, 60.f));
	float cost = -1.f;
	ASSERT_TRUE(findPathCost(roads, 1, 5, cost));
	EXPECT_FLOAT_EQ(30.f, cost);

	// Reverse direction uses the same bidirectional roads.
	cost = -1.f;
	ASSERT_TRUE(findPathCost(roads, 5, 1, cost));
	EXPECT_FLOAT_EQ(30.f, cost);

	// Same zone: zero cost, no road needed.
	cost = -1.f;
	EXPECT_TRUE(findPathCost(roads, 2, 2, cost));
	EXPECT_FLOAT_EQ(0.f, cost);

	// Disconnected zone: no path.
	cost = -1.f;
	EXPECT_FALSE(findPathCost(roads, 1, 9, cost));
	EXPECT_FLOAT_EQ(0.f, cost);

	// Empty graph: only the same-zone case succeeds.
	std::vector<SWeightedRoad> none;
	EXPECT_FALSE(findPathCost(none, 1, 2, cost));
	EXPECT_TRUE(findPathCost(none, 7, 7, cost));
}

TEST(KaiRoads, RouteMoveDecision)
{
	// CVar off: present wander, regardless of zones and path.
	EXPECT_EQ(KAI_ROAD_MOVE_WANDER_OFF, chooseRoadMove(false, true, true, false, true));
	EXPECT_EQ(KAI_ROAD_MOVE_WANDER_OFF, chooseRoadMove(false, false, false, true, false));
	// Unknown start or end zone: present wander, counted as no zone.
	EXPECT_EQ(KAI_ROAD_MOVE_WANDER_NO_ZONE, chooseRoadMove(true, false, true, false, true));
	EXPECT_EQ(KAI_ROAD_MOVE_WANDER_NO_ZONE, chooseRoadMove(true, true, false, false, true));
	EXPECT_EQ(KAI_ROAD_MOVE_WANDER_NO_ZONE, chooseRoadMove(true, false, false, false, false));
	// Same zone: present wander.
	EXPECT_EQ(KAI_ROAD_MOVE_WANDER_SAME_ZONE, chooseRoadMove(true, true, true, true, true));
	// Different zones and a non-empty path: follow the road path.
	EXPECT_EQ(KAI_ROAD_MOVE_FOLLOW_PATH, chooseRoadMove(true, true, true, false, true));
	// Different zones but no path: present wander, counted as no path.
	EXPECT_EQ(KAI_ROAD_MOVE_WANDER_NO_PATH, chooseRoadMove(true, true, true, false, false));
}

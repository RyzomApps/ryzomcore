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

#include <functional>
#include <map>
#include <queue>
#include <utility>
#include <vector>

namespace KAI_ROADS
{
	namespace
	{
		void walkComponent(size_t start, const std::vector<std::vector<size_t> > &adjacency,
			std::vector<bool> &visited, std::vector<size_t> *component)
		{
			std::queue<size_t> pending;
			pending.push(start);
			visited[start] = true;
			while (!pending.empty())
			{
				const size_t current = pending.front();
				pending.pop();
				if (component != NULL)
					component->push_back(current);
				const std::vector<size_t> &neighbours = adjacency[current];
				for (size_t i = 0; i < neighbours.size(); ++i)
				{
					const size_t next = neighbours[i];
					if (visited[next])
						continue;
					visited[next] = true;
					pending.push(next);
				}
			}
		}
	}

	EKaiRoadMoveDecision chooseRoadMove(bool enabled, bool haveZoneFrom, bool haveZoneTo,
		bool sameZone, bool pathNonEmpty)
	{
		if (!enabled)
			return KAI_ROAD_MOVE_WANDER_OFF;
		if (!haveZoneFrom || !haveZoneTo)
			return KAI_ROAD_MOVE_WANDER_NO_ZONE;
		if (sameZone)
			return KAI_ROAD_MOVE_WANDER_SAME_ZONE;
		if (!pathNonEmpty)
			return KAI_ROAD_MOVE_WANDER_NO_PATH;
		return KAI_ROAD_MOVE_FOLLOW_PATH;
	}

	bool findPathCost(const std::vector<SWeightedRoad> &roads, uint32 startZone,
		uint32 endZone, float &cost)
	{
		cost = 0.f;
		if (startZone == endZone)
			return true;

		typedef std::pair<uint32, float> TEdge;
		std::map<uint32, std::vector<TEdge> > adjacency;
		for (size_t i = 0; i < roads.size(); ++i)
		{
			const SWeightedRoad &road = roads[i];
			if (road.StartZone == road.EndZone)
				continue;
			adjacency[road.StartZone].push_back(TEdge(road.EndZone, road.Cost));
			adjacency[road.EndZone].push_back(TEdge(road.StartZone, road.Cost));
		}

		typedef std::pair<float, uint32> TQueueItem;
		std::priority_queue<TQueueItem, std::vector<TQueueItem>, std::greater<TQueueItem> > open;
		std::map<uint32, float> distance;
		distance[startZone] = 0.f;
		open.push(TQueueItem(0.f, startZone));
		while (!open.empty())
		{
			const TQueueItem item = open.top();
			open.pop();
			const std::map<uint32, float>::const_iterator known = distance.find(item.second);
			if (known != distance.end() && item.first > known->second)
				continue;
			if (item.second == endZone)
			{
				cost = item.first;
				return true;
			}
			const std::map<uint32, std::vector<TEdge> >::const_iterator edges = adjacency.find(item.second);
			if (edges == adjacency.end())
				continue;
			for (size_t i = 0; i < edges->second.size(); ++i)
			{
				const TEdge &edge = edges->second[i];
				const float next = item.first + edge.second;
				const std::map<uint32, float>::iterator found = distance.find(edge.first);
				if (found == distance.end() || next < found->second)
				{
					distance[edge.first] = next;
					open.push(TQueueItem(next, edge.first));
				}
			}
		}
		return false;
	}

	SReport analyze(const SGraph &graph, const std::vector<SWaypoint> &waypoints)
	{
		SReport report;
		report.ZoneCount = (uint32)graph.Zones.size();
		report.RoadCount = (uint32)graph.Roads.size();
		report.WaypointCount = (uint32)waypoints.size();

		std::map<uint32, size_t> zoneById;
		for (size_t i = 0; i < graph.Zones.size(); ++i)
		{
			const SZone &zone = graph.Zones[i];
			if (!zone.HasRoad)
				++report.ZonesWithoutRoad;
			if (zoneById.find(zone.Id) == zoneById.end())
				zoneById[zone.Id] = i;
		}

		std::vector<std::vector<size_t> > adjacency(graph.Zones.size());
		for (size_t i = 0; i < graph.Roads.size(); ++i)
		{
			const SRoad &road = graph.Roads[i];
			if (!road.StartValid)
				++report.RoadsMissingStart;
			if (!road.EndValid)
				++report.RoadsMissingEnd;
			if (!road.StartValid || !road.EndValid)
				continue;
			std::map<uint32, size_t>::const_iterator start = zoneById.find(road.StartZone);
			std::map<uint32, size_t>::const_iterator end = zoneById.find(road.EndZone);
			if (start == zoneById.end() || end == zoneById.end())
				continue;
			adjacency[start->second].push_back(end->second);
			adjacency[end->second].push_back(start->second);
		}

		std::vector<bool> visited(graph.Zones.size(), false);
		for (size_t i = 0; i < graph.Zones.size(); ++i)
		{
			if (visited[i])
				continue;
			std::vector<size_t> component;
			walkComponent(i, adjacency, visited, &component);
			++report.ComponentCount;
			if (component.size() > report.LargestComponentZones)
				report.LargestComponentZones = (uint32)component.size();
		}
		if (report.ZoneCount > 0)
			report.LargestComponentShare = (double)report.LargestComponentZones / (double)report.ZoneCount;

		for (size_t i = 0; i < waypoints.size(); ++i)
		{
			if (waypoints[i].ZoneId == KAI_ROADS_NO_ZONE)
				++report.WaypointsOutsideZone;
			else
				++report.WaypointsInZone;
		}
		if (waypoints.empty())
			return report;

		report.FirstWaypointName = waypoints[0].Name;
		std::map<uint32, size_t>::const_iterator firstZone = zoneById.find(waypoints[0].ZoneId);
		report.FirstWaypointInZone = (waypoints[0].ZoneId != KAI_ROADS_NO_ZONE
			&& firstZone != zoneById.end());
		if (!report.FirstWaypointInZone)
			return report;

		std::vector<bool> reachable(graph.Zones.size(), false);
		std::vector<size_t> firstZoneComponent;
		walkComponent(firstZone->second, adjacency, reachable, &firstZoneComponent);
		report.ReachableZonesFromFirst = (uint32)firstZoneComponent.size();
		for (size_t i = 0; i < waypoints.size(); ++i)
		{
			if (waypoints[i].ZoneId == KAI_ROADS_NO_ZONE)
				continue;
			std::map<uint32, size_t>::const_iterator zone = zoneById.find(waypoints[i].ZoneId);
			if (zone == zoneById.end() || !reachable[zone->second])
				++report.WaypointsUnreachable;
		}
		return report;
	}
}

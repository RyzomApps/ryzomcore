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

#ifndef KAI_ROADS_H
#define KAI_ROADS_H

#include "nel/misc/types_nl.h"

#include <string>
#include <vector>

/*
 * NPC-124 road network probe: pure counting and reachability over a plain
 * zone/road graph. The live side (kaiRoadsReport in kai_script_runtime.cpp)
 * fills the graph from the instance continents and waypoint table; this layer
 * has no engine dependency and is unit testable.
 */

namespace KAI_ROADS
{
	const uint32 KAI_ROADS_NO_ZONE = 0;

	/// One npc zone graph node. HasRoad mirrors CNpcZone::roads() emptiness.
	struct SZone
	{
		uint32 Id;
		std::string Name;
		bool HasRoad;

		SZone() : Id(0), HasRoad(false) {}
		SZone(uint32 id, const std::string &name, bool hasRoad)
			: Id(id), Name(name), HasRoad(hasRoad) {}
	};

	/// One directed road record; StartValid/EndValid are false for a null zone.
	struct SRoad
	{
		uint32 Id;
		uint32 StartZone;
		uint32 EndZone;
		bool StartValid;
		bool EndValid;

		SRoad() : Id(0), StartZone(0), EndZone(0), StartValid(false), EndValid(false) {}
		SRoad(uint32 id, uint32 startZone, uint32 endZone, bool startValid, bool endValid)
			: Id(id), StartZone(startZone), EndZone(endZone), StartValid(startValid), EndValid(endValid) {}
	};

	struct SGraph
	{
		std::vector<SZone> Zones;
		std::vector<SRoad> Roads;
	};

	/// One waypoint with its resolved zone id (0 = outside every zone).
	struct SWaypoint
	{
		std::string Name;
		uint32 ZoneId;

		SWaypoint() : ZoneId(KAI_ROADS_NO_ZONE) {}
		SWaypoint(const std::string &name, uint32 zoneId) : Name(name), ZoneId(zoneId) {}
	};

	/// One weighted road edge for the pure path search (bench and tests): same
	/// cost input as the engine pathFind (road length x difficulty).
	struct SWeightedRoad
	{
		uint32 StartZone;
		uint32 EndZone;
		float Cost;

		SWeightedRoad() : StartZone(0), EndZone(0), Cost(0.f) {}
		SWeightedRoad(uint32 startZone, uint32 endZone, float cost)
			: StartZone(startZone), EndZone(endZone), Cost(cost) {}
	};

	/// Result of one probe pass (pure counts, no engine types).
	struct SReport
	{
		uint32 ZoneCount;
		uint32 RoadCount;
		uint32 RoadsMissingStart;
		uint32 RoadsMissingEnd;
		uint32 ZonesWithoutRoad;
		uint32 LargestComponentZones;
		double LargestComponentShare;
		uint32 ComponentCount;

		uint32 WaypointCount;
		uint32 WaypointsInZone;
		uint32 WaypointsOutsideZone;
		bool FirstWaypointInZone;
		std::string FirstWaypointName;
		uint32 ReachableZonesFromFirst;
		uint32 WaypointsUnreachable;

		SReport()
			: ZoneCount(0), RoadCount(0), RoadsMissingStart(0), RoadsMissingEnd(0)
			, ZonesWithoutRoad(0), LargestComponentZones(0), LargestComponentShare(0.0)
			, ComponentCount(0), WaypointCount(0), WaypointsInZone(0), WaypointsOutsideZone(0)
			, FirstWaypointInZone(false), ReachableZonesFromFirst(0), WaypointsUnreachable(0)
		{}
	};

	/// Route move decision for NPC-126. WANDER_* falls back to the present
	/// wander profile; FOLLOW_PATH uses CGrpProfileDynFollowPath.
	enum EKaiRoadMoveDecision
	{
		KAI_ROAD_MOVE_WANDER_OFF,
		KAI_ROAD_MOVE_WANDER_NO_ZONE,
		KAI_ROAD_MOVE_WANDER_SAME_ZONE,
		KAI_ROAD_MOVE_WANDER_NO_PATH,
		KAI_ROAD_MOVE_FOLLOW_PATH
	};

	/// Pure route move decision: with roads disabled, a missing start or end
	/// zone, or start zone equal to end zone the move stays on the present
	/// wander; otherwise it follows the road path only when a path exists.
	EKaiRoadMoveDecision chooseRoadMove(bool enabled, bool haveZoneFrom, bool haveZoneTo,
		bool sameZone, bool pathNonEmpty);

	/// Shortest route cost between two zones over the weighted road graph
	/// (Dijkstra, the same zone expansion the engine pathFind runs). Roads are
	/// bidirectional as in analyze(). Returns false when no path exists;
	/// startZone == endZone yields cost 0 and true.
	bool findPathCost(const std::vector<SWeightedRoad> &roads, uint32 startZone,
		uint32 endZone, float &cost);

	/// Count zones, roads, missing zone links, isolated zones, connected
	/// components and waypoint zone coverage/reachability. Waypoint order is
	/// the loaded table order; the first entry is the reference zone.
	SReport analyze(const SGraph &graph, const std::vector<SWaypoint> &waypoints);
}

#endif // KAI_ROADS_H

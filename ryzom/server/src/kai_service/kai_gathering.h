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

#ifndef KAI_GATHERING_H
#define KAI_GATHERING_H

#include "nel/misc/types_nl.h"

#include <string>
#include <vector>

#include "kai_attraction.h"
#include "kai_schedule.h"

/*
 * KAI scheduled gatherings (NPC-85)
 * =================================
 *
 * A timetable of recurring audience events (festival, market, service).
 * The runner starts and ends NPC-77 attraction events at slot boundaries
 * from the table; no new timer per NPC, the runtime calls update() at its
 * schedule boundaries with the boundary minute and day type.
 *
 * Timetable file (cfg key KaiGatheringFile, empty = off). Whole file
 * rejected on any error, `file:line:`:
 *
 *   event;<id>;<dayType>;<startMinute>;<endMinute>;<waypoint>;<capacity>
 *         [<radius>;<standRadius>;<watchTicks>;<cooldownTicks>;<assignTicks>]
 *
 * dayType: any, workday or festival. start < end, minutes 0..1439,
 * capacity 1..16. `<waypoint>` is either a numeric waypoint id (0..65535)
 * or a shared waypoint name from the runtime table (`[A-Za-z0-9_.:-]`, max
 * 64 chars), so gatherings can happen at the POIs every NPC can use.
 * The optional fields default to the NPC-77 constants.
 * The event lasts from startMinute to endMinute; an event started late
 * (spawn mid-window) lasts until the window end. Waypoint coordinates come
 * from the integrator resolver; a waypoint without coordinates skips the
 * event (warning once per call, no crash).
 */

namespace KAI_GATHERING
{

	enum EGatheringDayType
	{
		KAI_GATHERING_ANY = KAI_SCHEDULE::KAI_DAY_ANY,
		KAI_GATHERING_WORKDAY = KAI_SCHEDULE::KAI_DAY_WORKDAY,
		KAI_GATHERING_FESTIVAL = KAI_SCHEDULE::KAI_DAY_FESTIVAL
	};

	struct SKaiGatheringRow
	{
		uint32 Id;
		uint8 DayType; // EGatheringDayType mask
		uint16 StartMinute;
		uint16 EndMinute;
		uint16 Waypoint;      // numeric waypoint id (0 for a named waypoint)
		std::string WaypointName; // shared waypoint name (empty for numeric)
		uint32 Capacity;
		double Radius;
		double StandRadius;
		uint64 WatchTicks;
		uint64 CooldownTicks;
		uint32 AssignIntervalTicks;
	};

	/// Resolve a timetable waypoint to world coordinates. False when the
	/// waypoint has no coordinates.
	typedef bool (*WaypointCoords)(uint16 waypoint, double &x, double &y);

	/// Resolve a named timetable waypoint to world coordinates. False when
	/// the name has no coordinates.
	typedef bool (*WaypointNameCoords)(const std::string &waypoint, double &x, double &y);

	/// Parse a timetable file. Whole-file reject with `file:line:` errors.
	bool parseGatheringTable(const std::string &text, const std::string &file, std::vector<SKaiGatheringRow> &rows, std::string &error);

	/// Load the table from the cfg key KaiGatheringFile once (empty = off,
	/// parse errors log a warning and leave the table empty). Shared by all
	/// instances.
	const std::vector<SKaiGatheringRow> &sharedTable();

	class CKaiGatherings
	{
	public:
		CKaiGatherings() : _Resolver(NULL), _NameResolver(NULL) {}

		void setResolver(WaypointCoords resolver) { _Resolver = resolver; }
		void setNameResolver(WaypointNameCoords resolver) { _NameResolver = resolver; }

		/// Drive the table at a schedule boundary or per tick (idempotent):
		/// start events whose window contains minuteOfDay for dayType, end
		/// active events whose window is over or whose dayType stopped
		/// matching. Appends the attraction releases of ended events.
		void update(uint64 nowTick, uint16 minuteOfDay, uint8 dayType, const std::vector<SKaiGatheringRow> &table, KAI_ATTRACTION::CKaiAttractionManager &manager, std::vector<KAI_ATTRACTION::SKaiAttractionRelease> &released);

	private:
		WaypointCoords _Resolver;
		WaypointNameCoords _NameResolver;
	};

} // namespace KAI_GATHERING

#endif // KAI_GATHERING_H

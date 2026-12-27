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

#ifndef KAI_SCHEDULE_H
#define KAI_SCHEDULE_H

#include "nel/misc/types_nl.h"

#include <string>
#include <vector>

/*
 * KAI schedule table format (NPC-40)
 * ==================================
 *
 * One text file is one day table: 1..n slot rows, gaps between rows are
 * allowed (a gap is a time of day without a routine slot). Lines are read as
 * UTF-8/ASCII text, split on '\n'; a trailing '\r' is ignored.
 *
 *   - blank lines and text from '#' to the end of the line are comments
 *   - every other line is one row, fields separated by ';'
 *   - the five mandatory fields are:
 *
 *         from ; to ; activity ; waypoint ; zone
 *
 *     from, to   HH:MM, 00:00..24:00; 24:00 only as 'to'; from < to.
 *                Stored as minutes since midnight (uint16, 0..1440).
 *     activity   work | eat | chat | wander | look | sleep
 *     waypoint   alias name ([A-Za-z0-9_.:-], max 64 chars) or '-' for none
 *     zone       zone name (same name rule) or '-' for none
 *
 *   - optional fields follow as key=value pairs, separated by ';':
 *
 *         variant=<n>      slot variant index, 0..255, default 0
 *         weight=<n>       pick weight of the variant, 1..255, default 1
 *         day=<mask>       any | workday | festival | workday|festival
 *                          (any cannot be combined), default any
 *         p=<0..1>         one-shot probability, default 1
 *
 *   - fields are trimmed of spaces and tabs around their value
 *
 * Example
 * -------
 *
 *     # trainer at the post, free afternoon with weighted variants
 *     06:00;12:00;work;wp_post;matis
 *     12:00;13:00;eat;wp_fire;matis
 *     13:00;18:00;wander;wp_well;matis;variant=0;weight=5;day=workday
 *     13:00;18:00;chat;wp_well;matis;variant=1;weight=3;day=workday
 *     13:00;18:00;look;wp_bridge;matis;variant=2;weight=1;day=festival
 *     13:00;18:00;look;wp_shrine;matis;variant=3;weight=1;p=0.25
 *     18:00;22:00;chat;wp_well;matis;day=any
 *     22:00;24:00;sleep;-;-
 *
 * Variants of one time slot share the same `from` and `to`; their variant
 * indices must be unique per day type in the slot. A variant with p < 1 is
 * optional and picked at most once on a day (the pick itself is done by
 * NPC-45).
 *
 * Validation (loader rejects the whole table, error names file and line):
 *   - at least one row
 *   - every time, activity, name, number and day mask is valid
 *   - weight in 1..255, p in 0..1, variant in 0..255
 *   - no duplicate (from, to, variant) on day masks that share a day type
 *   - rows whose day masks can apply to the same day type must not overlap
 *     in time unless they are variants of the same (from, to) slot; touching
 *     end/start times do not overlap
 */

namespace KAI_SCHEDULE
{

	/// Routine activity names of the schedule layer (`06 Routine Design.md`).
	enum EKaiActivity : uint8
	{
		KAI_ACT_WORK = 0,
		KAI_ACT_EAT,
		KAI_ACT_CHAT,
		KAI_ACT_WANDER,
		KAI_ACT_LOOK,
		KAI_ACT_SLEEP,
		KAI_ACT_COUNT
	};

	/// Day-type mask bits of a slot row.
	enum EKaiDayMask : uint8
	{
		KAI_DAY_ANY = 0x01,
		KAI_DAY_WORKDAY = 0x02,
		KAI_DAY_FESTIVAL = 0x04
	};

	const uint16 KAI_MINUTES_PER_DAY = 24 * 60;

	/// One compiled slot row, 16 bytes (4 x uint16 + 4 x uint8 + float).
	struct SKaiSlotRow
	{
		uint16 From;        // minutes since midnight, 0..1439
		uint16 To;          // minutes since midnight, 1..1440, To > From
		uint16 Waypoint;    // index into SKaiSchedule::Waypoints, 0 = none
		uint16 Zone;        // index into SKaiSchedule::Zones, 0 = none
		uint8 Activity;     // EKaiActivity
		uint8 Variant;      // variant index inside the (From, To) slot
		uint8 Weight;       // 1..255
		uint8 DayMask;      // EKaiDayMask bits
		float Probability;  // 0..1, 1 = always
	};

	/// A loaded and validated day table.
	struct SKaiSchedule
	{
		std::vector<SKaiSlotRow> Rows;
		std::vector<std::string> Waypoints; // 0 = "", then names in intern order
		std::vector<std::string> Zones;     // 0 = "", then names in intern order

		size_t rowCount() const { return Rows.size(); }
		const std::string &waypointName(uint16 id) const;
		const std::string &zoneName(uint16 id) const;
	};

	/// Name of an activity as used in the table text ("work", ...).
	const char *activityName(uint8 activity);
	/// Parse an activity name; false if unknown.
	bool activityFromName(const std::string &name, uint8 &activity);
	/// Parse HH:MM to minutes; 24:00 gives 1440 only when allowEndOfDay is set.
	bool parseClock(const std::string &text, uint16 &minutes, bool allowEndOfDay);
	/// Effective day types a row mask applies to (workday/festival bits).
	uint8 effectiveDayMask(uint8 mask);
	/// True when a row with mask `mask` applies on a day of type `dayType`
	/// (KAI_DAY_WORKDAY or KAI_DAY_FESTIVAL).
	bool dayMaskMatches(uint8 mask, uint8 dayType);

	/// Parse and validate one table from text. On failure `error` holds
	/// "<source>:<line>: <message>" (or "line <line>: <message>" without source).
	bool parseTable(const char *data, size_t size, const std::string &sourceName, SKaiSchedule &out, std::string &error);
	bool parseTable(const std::string &text, const std::string &sourceName, SKaiSchedule &out, std::string &error);

	/// Load and validate a table file.
	bool loadTableFile(const std::string &path, SKaiSchedule &out, std::string &error);

} // namespace KAI_SCHEDULE

#endif // KAI_SCHEDULE_H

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

#include "kai_gathering.h"

using namespace std;
using namespace NLMISC;

// Timetable file for scheduled gatherings. Empty (default): off.
CVariable<string> KaiGatheringFile("kai", "KaiGatheringFile",
    "Gathering timetable file (event;<id>;<dayType>;<start>;<end>;<waypoint>;<capacity>[;<radius>;<stand>;<watch>;<cooldown>;<assign>]). Empty: no gatherings.",
    "", 0, true);

namespace KAI_GATHERING
{

namespace
{

string trimField(const string &field)
{
	size_t begin = field.find_first_not_of(" \t\r");
	if (begin == string::npos)
		return "";
	size_t end = field.find_last_not_of(" \t\r");
	return field.substr(begin, end - begin + 1);
}

string lineError(const string &sourceName, size_t lineNumber, const string &message)
{
	return sourceName + ":" + toString(lineNumber) + ": " + message;
}

bool validWaypointName(const string &name)
{
	if (name.empty() || name.size() > 64)
		return false;
	for (size_t i = 0; i < name.size(); ++i)
	{
		const char c = name[i];
		const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
			|| (c >= '0' && c <= '9') || c == '_' || c == '.' || c == ':' || c == '-';
		if (!ok)
			return false;
	}
	return true;
}

bool parseUIntField(const string &field, uint64 &out, uint64 max)
{
	if (field.empty())
		return false;
	uint64 value = 0;
	for (size_t i = 0; i < field.size(); ++i)
	{
		if (field[i] < '0' || field[i] > '9')
			return false;
		value = value * 10 + (uint64)(field[i] - '0');
		if (value > max)
			return false;
	}
	out = value;
	return true;
}

// Non-negative decimal with optional fraction (no exponent, no sign).
bool parseDoubleField(const string &field, double &out)
{
	if (field.empty())
		return false;
	bool seenDot = false;
	double value = 0.0;
	double frac = 0.1;
	for (size_t i = 0; i < field.size(); ++i)
	{
		const char c = field[i];
		if (c == '.')
		{
			if (seenDot)
				return false;
			seenDot = true;
			continue;
		}
		if (c < '0' || c > '9')
			return false;
		if (seenDot)
		{
			value += (double)(c - '0') * frac;
			frac *= 0.1;
		}
		else
			value = value * 10.0 + (double)(c - '0');
	}
	out = value;
	return true;
}

bool parseDayType(const string &field, uint8 &out)
{
	if (field == "any")
		out = KAI_GATHERING_ANY;
	else if (field == "workday")
		out = KAI_GATHERING_WORKDAY;
	else if (field == "festival")
		out = KAI_GATHERING_FESTIVAL;
	else
		return false;
	return true;
}

} // anonymous namespace

bool parseGatheringTable(const string &text, const string &file, vector<SKaiGatheringRow> &rows, string &error)
{
	rows.clear();
	vector<SKaiGatheringRow> parsed;
	size_t lineNumber = 0;
	size_t pos = 0;
	bool ok = true;
	while (pos <= text.size() && ok)
	{
		size_t nl = text.find('\n', pos);
		string line = nl == string::npos ? text.substr(pos) : text.substr(pos, nl - pos);
		pos = nl == string::npos ? text.size() + 1 : nl + 1;
		++lineNumber;
		line = trimField(line);
		if (line.empty() || line[0] == '#')
			continue;
		if (line.compare(0, 6, "event;") != 0)
		{
			error = lineError(file, lineNumber, "expected event;<id>;<dayType>;<start>;<end>;<waypoint>;<capacity>");
			ok = false;
			break;
		}
		vector<string> fields;
		size_t fieldStart = 0;
		while (fieldStart <= line.size())
		{
			size_t semi = line.find(';', fieldStart);
			fields.push_back(semi == string::npos ? line.substr(fieldStart) : line.substr(fieldStart, semi - fieldStart));
			if (semi == string::npos)
				break;
			fieldStart = semi + 1;
		}
		if (fields.size() < 7 || fields.size() > 12)
		{
			error = lineError(file, lineNumber, "event row needs 7 fields and up to 5 optional ones");
			ok = false;
			break;
		}
		SKaiGatheringRow row;
		uint64 value = 0;
		if (!parseUIntField(trimField(fields[1]), value, (uint64)0xFFFFFFFF) || value == 0)
		{
			error = lineError(file, lineNumber, "event id must be 1..4294967295");
			ok = false;
			break;
		}
		row.Id = (uint32)value;
		if (!parseDayType(trimField(fields[2]), row.DayType))
		{
			error = lineError(file, lineNumber, "dayType must be any, workday or festival");
			ok = false;
			break;
		}
		if (!parseUIntField(trimField(fields[3]), value, (uint64)KAI_SCHEDULE::KAI_MINUTES_PER_DAY))
		{
			error = lineError(file, lineNumber, "startMinute must be 0..1439");
			ok = false;
			break;
		}
		row.StartMinute = (uint16)value;
		if (!parseUIntField(trimField(fields[4]), value, (uint64)KAI_SCHEDULE::KAI_MINUTES_PER_DAY))
		{
			error = lineError(file, lineNumber, "endMinute must be 0..1439");
			ok = false;
			break;
		}
		row.EndMinute = (uint16)value;
		if (row.StartMinute >= row.EndMinute)
		{
			error = lineError(file, lineNumber, "startMinute must be below endMinute");
			ok = false;
			break;
		}
		const string waypointField = trimField(fields[5]);
		uint64 waypointNumber = 0;
		const bool numericWaypoint = parseUIntField(waypointField, waypointNumber, (uint64)0xFFFFFFFF);
		if (numericWaypoint && waypointNumber <= (uint64)0xFFFF)
		{
			row.Waypoint = (uint16)waypointNumber;
		}
		else if (!numericWaypoint && validWaypointName(waypointField))
		{
			row.Waypoint = 0;
			row.WaypointName = waypointField;
		}
		else
		{
			error = lineError(file, lineNumber, "waypoint must be 0..65535 or a waypoint name ([A-Za-z0-9_.:-], max 64 chars)");
			ok = false;
			break;
		}
		if (!parseUIntField(trimField(fields[6]), value, (uint64)KAI_ATTRACTION::KAI_ATTRACTION_MAX_CAPACITY) || value == 0)
		{
			error = lineError(file, lineNumber, "capacity must be 1..16");
			ok = false;
			break;
		}
		row.Capacity = (uint32)value;
		row.Radius = KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_RADIUS;
		row.StandRadius = KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_STAND_RADIUS;
		row.WatchTicks = KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_WATCH_TICKS;
		row.CooldownTicks = KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_COOLDOWN_TICKS;
		row.AssignIntervalTicks = KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_ASSIGN_INTERVAL_TICKS;
		if (fields.size() > 7 && !parseDoubleField(trimField(fields[7]), row.Radius))
		{
			error = lineError(file, lineNumber, "radius must be a number");
			ok = false;
			break;
		}
		if (fields.size() > 8 && !parseDoubleField(trimField(fields[8]), row.StandRadius))
		{
			error = lineError(file, lineNumber, "standRadius must be a number");
			ok = false;
			break;
		}
		if (fields.size() > 9)
		{
			if (!parseUIntField(trimField(fields[9]), value, (uint64)0xFFFFFFFF) || value == 0)
			{
				error = lineError(file, lineNumber, "watchTicks must be > 0");
				ok = false;
				break;
			}
			row.WatchTicks = value;
		}
		if (fields.size() > 10)
		{
			if (!parseUIntField(trimField(fields[10]), value, (uint64)0xFFFFFFFF))
			{
				error = lineError(file, lineNumber, "cooldownTicks must be a number");
				ok = false;
				break;
			}
			row.CooldownTicks = value;
		}
		if (fields.size() > 11)
		{
			if (!parseUIntField(trimField(fields[11]), value, (uint64)0xFFFFFFFF) || value == 0)
			{
				error = lineError(file, lineNumber, "assignTicks must be > 0");
				ok = false;
				break;
			}
			row.AssignIntervalTicks = (uint32)value;
		}
		parsed.push_back(row);
	}
	if (!ok)
	{
		rows.clear();
		return false;
	}
	if (parsed.empty())
	{
		error = file + ": timetable is empty";
		return false;
	}
	// Duplicate event ids would fight over one attraction event.
	for (size_t i = 0; i < parsed.size(); ++i)
	{
		for (size_t j = i + 1; j < parsed.size(); ++j)
		{
			if (parsed[i].Id == parsed[j].Id)
			{
				error = file + ": duplicate event id " + toString(parsed[i].Id);
				rows.clear();
				return false;
			}
		}
	}
	rows.swap(parsed);
	return true;
}

bool loadGatheringTable(const string &path, vector<SKaiGatheringRow> &out, string &error)
{
	FILE *fp = fopen(path.c_str(), "rb");
	if (fp == NULL)
	{
		error = "cannot open gathering timetable '" + path + "'";
		return false;
	}
	string text;
	char buf[4096];
	size_t read;
	while ((read = fread(buf, 1, sizeof(buf), fp)) > 0)
		text.append(buf, read);
	fclose(fp);
	return parseGatheringTable(text, path, out, error);
}

const vector<SKaiGatheringRow> &sharedTable()
{
	static vector<SKaiGatheringRow> table;
	static bool loaded = false;
	if (!loaded)
	{
		loaded = true;
		const string file = KaiGatheringFile.get();
		if (!file.empty())
		{
			string error;
			if (loadGatheringTable(file, table, error))
				nlinfo("KAI gathering: timetable '%s' loaded, %u events", file.c_str(), (uint32)table.size());
			else
				nlwarning("KAI gathering: timetable not loaded - %s", error.c_str());
		}
	}
	return table;
}

void CKaiGatherings::update(uint64 nowTick, uint16 minuteOfDay, uint8 dayType, const vector<SKaiGatheringRow> &table, KAI_ATTRACTION::CKaiAttractionManager &manager, vector<KAI_ATTRACTION::SKaiAttractionRelease> &released)
{
	for (size_t i = 0; i < table.size(); ++i)
	{
		const SKaiGatheringRow &row = table[i];
		const bool dayMatches = row.DayType == KAI_GATHERING_ANY || (row.DayType & dayType) != 0;
		const bool inWindow = dayMatches && minuteOfDay >= row.StartMinute && minuteOfDay < row.EndMinute;
		if (inWindow)
		{
			if (manager.hasEvent(row.Id))
				continue;
			double x = 0.0;
			double y = 0.0;
			bool resolved = false;
			if (!row.WaypointName.empty())
				resolved = _NameResolver != NULL && _NameResolver(row.WaypointName, x, y);
			else
				resolved = _Resolver != NULL && _Resolver(row.Waypoint, x, y);
			if (!resolved)
			{
				if (!row.WaypointName.empty())
					nlwarning("KAI gathering: event %u waypoint '%s' has no coordinates", row.Id, row.WaypointName.c_str());
				else
					nlwarning("KAI gathering: event %u waypoint %u has no coordinates", row.Id, row.Waypoint);
				continue;
			}
			KAI_ATTRACTION::SKaiAttractionParams params;
			params.Radius = row.Radius;
			params.StandRadius = row.StandRadius;
			params.Capacity = row.Capacity;
			params.DurationTicks = (uint64)(row.EndMinute - minuteOfDay) * KAI_SCHEDULE::KAI_TICKS_PER_MINUTE;
			params.WatchTicks = row.WatchTicks;
			params.CooldownTicks = row.CooldownTicks;
			params.AssignIntervalTicks = row.AssignIntervalTicks;
			if (manager.startEvent(row.Id, x, y, params, nowTick))
			{
				if (!row.WaypointName.empty())
					nlinfo("KAI gathering: event %u starts at %02u:%02u waypoint '%s' (%f,%f) capacity %u",
						row.Id, minuteOfDay / 60, minuteOfDay % 60, row.WaypointName.c_str(), x, y, row.Capacity);
				else
					nlinfo("KAI gathering: event %u starts at %02u:%02u waypoint %u (%f,%f) capacity %u",
						row.Id, minuteOfDay / 60, minuteOfDay % 60, row.Waypoint, x, y, row.Capacity);
			}
			continue;
		}
		if (manager.hasEvent(row.Id))
		{
			if (manager.endEvent(row.Id, nowTick, released))
				nlinfo("KAI gathering: event %u ends at %02u:%02u", row.Id, minuteOfDay / 60, minuteOfDay % 60);
		}
	}
}

} // namespace KAI_GATHERING

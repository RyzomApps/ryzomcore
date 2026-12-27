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

#include "stdpch.h"
#include "kai_schedule.h"

#include <cstdio>

using namespace std;

namespace KAI_SCHEDULE
{

static string trimField(const string &text)
{
	size_t begin = 0;
	size_t end = text.size();
	while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r'))
		++begin;
	while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r'))
		--end;
	return text.substr(begin, end - begin);
}

static string formatError(const string &sourceName, uint32 line, const string &message)
{
	string result;
	if (!sourceName.empty())
	{
		result += sourceName;
		result += ":";
	}
	result += "line ";
	result += to_string(line);
	result += ": ";
	result += message;
	return result;
}

static bool parseUInt(const string &text, uint32 minValue, uint32 maxValue, uint32 &value)
{
	if (text.empty() || text.size() > 10)
		return false;
	uint64 result = 0;
	for (size_t i = 0; i < text.size(); ++i)
	{
		const char c = text[i];
		if (c < '0' || c > '9')
			return false;
		result = result * 10 + (uint64)(c - '0');
		if (result > maxValue)
			return false;
	}
	if (result < minValue)
		return false;
	value = (uint32)result;
	return true;
}

// Manual decimal parser: "0", "1", "0.25", ".5" - no locale, no exponent.
static bool parseProbability(const string &text, float &value)
{
	if (text.empty() || text.size() > 24)
		return false;
	bool seenDigit = false;
	bool seenDot = false;
	double result = 0.0;
	double scale = 0.1;
	for (size_t i = 0; i < text.size(); ++i)
	{
		const char c = text[i];
		if (c >= '0' && c <= '9')
		{
			seenDigit = true;
			if (!seenDot)
				result = result * 10.0 + (double)(c - '0');
			else
			{
				result += (double)(c - '0') * scale;
				scale *= 0.1;
			}
		}
		else if (c == '.' && !seenDot)
			seenDot = true;
		else
			return false;
	}
	if (!seenDigit || !(result >= 0.0 && result <= 1.0))
		return false;
	value = (float)result;
	return true;
}

static string clockText(uint16 minutes)
{
	char buffer[8];
	const uint32 hours = (uint32)minutes / 60;
	const uint32 mins = (uint32)minutes % 60;
	snprintf(buffer, sizeof(buffer), "%02u:%02u", hours, mins);
	return string(buffer);
}

static string clockRangeText(uint16 from, uint16 to)
{
	return clockText(from) + "-" + clockText(to);
}

static bool validScheduleName(const string &name)
{
	if (name.empty() || name.size() > 64)
		return false;
	for (size_t i = 0; i < name.size(); ++i)
	{
		const char c = name[i];
		const bool ok =
			(c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
			(c >= '0' && c <= '9') ||
			c == '_' || c == '.' || c == '-' || c == ':';
		if (!ok)
			return false;
	}
	return true;
}

static bool internName(vector<string> &names, const string &name, uint16 &id)
{
	for (size_t i = 1; i < names.size(); ++i)
	{
		if (names[i] == name)
		{
			id = (uint16)i;
			return true;
		}
	}
	if (names.size() > 0xFFFFu)
		return false;
	names.push_back(name);
	id = (uint16)(names.size() - 1);
	return true;
}

static bool parseDayMask(const string &text, uint8 &mask)
{
	mask = 0;
	if (text.empty())
		return false;
	bool any = false;
	size_t pos = 0;
	for (;;)
	{
		const size_t bar = text.find('|', pos);
		string part = (bar == string::npos) ? text.substr(pos) : text.substr(pos, bar - pos);
		part = trimField(part);
		if (part == "any")
		{
			if (mask != 0)
				return false;
			mask = KAI_DAY_ANY;
			any = true;
		}
		else if (part == "workday")
		{
			if (any)
				return false;
			mask |= KAI_DAY_WORKDAY;
		}
		else if (part == "festival")
		{
			if (any)
				return false;
			mask |= KAI_DAY_FESTIVAL;
		}
		else
		{
			return false;
		}
		if (bar == string::npos)
			break;
		pos = bar + 1;
	}
	return mask != 0;
}

const char *activityName(uint8 activity)
{
	switch (activity)
	{
	case KAI_ACT_WORK: return "work";
	case KAI_ACT_EAT: return "eat";
	case KAI_ACT_CHAT: return "chat";
	case KAI_ACT_WANDER: return "wander";
	case KAI_ACT_LOOK: return "look";
	case KAI_ACT_SLEEP: return "sleep";
	default: return "?";
	}
}

bool activityFromName(const string &name, uint8 &activity)
{
	for (uint8 i = 0; i < KAI_ACT_COUNT; ++i)
	{
		if (name == activityName(i))
		{
			activity = i;
			return true;
		}
	}
	return false;
}

bool parseClock(const string &text, uint16 &minutes, bool allowEndOfDay)
{
	if (text.size() != 5 || text[2] != ':')
		return false;
	for (size_t i = 0; i < 5; ++i)
	{
		if (i == 2)
			continue;
		if (text[i] < '0' || text[i] > '9')
			return false;
	}
	const uint32 hours = (uint32)(text[0] - '0') * 10 + (uint32)(text[1] - '0');
	const uint32 mins = (uint32)(text[3] - '0') * 10 + (uint32)(text[4] - '0');
	if (mins > 59)
		return false;
	if (hours == 24)
	{
		if (mins != 0 || !allowEndOfDay)
			return false;
		minutes = KAI_MINUTES_PER_DAY;
		return true;
	}
	if (hours > 23)
		return false;
	minutes = (uint16)(hours * 60 + mins);
	return true;
}

uint8 effectiveDayMask(uint8 mask)
{
	if (mask & KAI_DAY_ANY)
		return KAI_DAY_WORKDAY | KAI_DAY_FESTIVAL;
	return mask & (KAI_DAY_WORKDAY | KAI_DAY_FESTIVAL);
}

bool dayMaskMatches(uint8 mask, uint8 dayType)
{
	return (mask & KAI_DAY_ANY) != 0 || (mask & dayType) != 0;
}

const string &SKaiSchedule::waypointName(uint16 id) const
{
	static const string empty;
	if (id < Waypoints.size())
		return Waypoints[id];
	return empty;
}

const string &SKaiSchedule::zoneName(uint16 id) const
{
	static const string empty;
	if (id < Zones.size())
		return Zones[id];
	return empty;
}

bool parseTable(const char *data, size_t size, const string &sourceName, SKaiSchedule &out, string &error)
{
	out = SKaiSchedule();
	out.Waypoints.push_back(string());
	out.Zones.push_back(string());
	vector<uint32> rowLines;

	size_t pos = 0;
	uint32 lineNo = 0;
	while (pos <= size)
	{
		size_t end = pos;
		while (end < size && data[end] != '\n')
			++end;
		++lineNo;
		string line(data + pos, end - pos);
		if (end < size)
			pos = end + 1;
		else
			pos = size + 1;

		const size_t hash = line.find('#');
		if (hash != string::npos)
			line.erase(hash);
		line = trimField(line);
		if (line.empty())
			continue;

		vector<string> fields;
		size_t start = 0;
		for (;;)
		{
			const size_t semi = line.find(';', start);
			string field = (semi == string::npos) ? line.substr(start) : line.substr(start, semi - start);
			fields.push_back(trimField(field));
			if (semi == string::npos)
				break;
			start = semi + 1;
		}

		if (fields.size() < 5)
		{
			error = formatError(sourceName, lineNo, "expected at least 5 fields: from;to;activity;waypoint;zone");
			return false;
		}

		uint16 from = 0;
		if (!parseClock(fields[0], from, false))
		{
			error = formatError(sourceName, lineNo, "invalid 'from' time '" + fields[0] + "': expected HH:MM in 00:00..23:59");
			return false;
		}
		uint16 to = 0;
		if (!parseClock(fields[1], to, true))
		{
			error = formatError(sourceName, lineNo, "invalid 'to' time '" + fields[1] + "': expected HH:MM in 00:01..24:00");
			return false;
		}
		if (from >= to)
		{
			error = formatError(sourceName, lineNo, "'from' must be before 'to'");
			return false;
		}

		uint8 activity = 0;
		if (!activityFromName(fields[2], activity))
		{
			error = formatError(sourceName, lineNo, "unknown activity '" + fields[2] + "' (work, eat, chat, wander, look, sleep)");
			return false;
		}

		uint16 waypoint = 0;
		if (fields[3] != "-")
		{
			if (!validScheduleName(fields[3]))
			{
				error = formatError(sourceName, lineNo, "invalid waypoint name '" + fields[3] + "'");
				return false;
			}
			if (!internName(out.Waypoints, fields[3], waypoint))
			{
				error = formatError(sourceName, lineNo, "too many different waypoints in table");
				return false;
			}
		}

		uint16 zone = 0;
		if (fields[4] != "-")
		{
			if (!validScheduleName(fields[4]))
			{
				error = formatError(sourceName, lineNo, "invalid zone name '" + fields[4] + "'");
				return false;
			}
			if (!internName(out.Zones, fields[4], zone))
			{
				error = formatError(sourceName, lineNo, "too many different zones in table");
				return false;
			}
		}

		uint8 variant = 0;
		uint8 weight = 1;
		uint8 dayMask = KAI_DAY_ANY;
		float probability = 1.0f;
		bool seenVariant = false;
		bool seenWeight = false;
		bool seenDay = false;
		bool seenProbability = false;

		for (size_t k = 5; k < fields.size(); ++k)
		{
			const string &opt = fields[k];
			if (opt.empty())
			{
				error = formatError(sourceName, lineNo, "empty option field");
				return false;
			}
			const size_t eq = opt.find('=');
			if (eq == string::npos)
			{
				error = formatError(sourceName, lineNo, "option '" + opt + "' is not key=value");
				return false;
			}
			const string key = trimField(opt.substr(0, eq));
			const string value = trimField(opt.substr(eq + 1));

			if (key == "variant")
			{
				if (seenVariant)
				{
					error = formatError(sourceName, lineNo, "duplicate option 'variant'");
					return false;
				}
				seenVariant = true;
				uint32 parsed = 0;
				if (!parseUInt(value, 0, 255, parsed))
				{
					error = formatError(sourceName, lineNo, "variant must be an integer in 0..255");
					return false;
				}
				variant = (uint8)parsed;
			}
			else if (key == "weight")
			{
				if (seenWeight)
				{
					error = formatError(sourceName, lineNo, "duplicate option 'weight'");
					return false;
				}
				seenWeight = true;
				uint32 parsed = 0;
				if (!parseUInt(value, 1, 255, parsed))
				{
					error = formatError(sourceName, lineNo, "weight must be an integer in 1..255");
					return false;
				}
				weight = (uint8)parsed;
			}
			else if (key == "day")
			{
				if (seenDay)
				{
					error = formatError(sourceName, lineNo, "duplicate option 'day'");
					return false;
				}
				seenDay = true;
				if (!parseDayMask(value, dayMask))
				{
					error = formatError(sourceName, lineNo, "invalid day mask '" + value + "' (any, workday, festival, workday|festival)");
					return false;
				}
			}
			else if (key == "p")
			{
				if (seenProbability)
				{
					error = formatError(sourceName, lineNo, "duplicate option 'p'");
					return false;
				}
				seenProbability = true;
				if (!parseProbability(value, probability))
				{
					error = formatError(sourceName, lineNo, "probability p must be a number in 0..1");
					return false;
				}
			}
			else
			{
				error = formatError(sourceName, lineNo, "unknown option '" + key + "'");
				return false;
			}
		}

		SKaiSlotRow row;
		row.From = from;
		row.To = to;
		row.Waypoint = waypoint;
		row.Zone = zone;
		row.Activity = activity;
		row.Variant = variant;
		row.Weight = weight;
		row.DayMask = dayMask;
		row.Probability = probability;
		out.Rows.push_back(row);
		rowLines.push_back(lineNo);
	}

	if (out.Rows.empty())
	{
		error = sourceName.empty() ? string("no slots: table has no rows") : (sourceName + ": no slots: table has no rows");
		return false;
	}

	for (size_t i = 0; i < out.Rows.size(); ++i)
	{
		const SKaiSlotRow &row = out.Rows[i];
		const uint32 lineNo = rowLines[i];
		if (row.From >= row.To || row.To > KAI_MINUTES_PER_DAY)
		{
			error = formatError(sourceName, lineNo, "invalid time range");
			return false;
		}
		if (row.Activity >= KAI_ACT_COUNT)
		{
			error = formatError(sourceName, lineNo, "invalid activity");
			return false;
		}
		if (row.Weight < 1)
		{
			error = formatError(sourceName, lineNo, "weight must be at least 1");
			return false;
		}
		if (!(row.Probability >= 0.0f && row.Probability <= 1.0f))
		{
			error = formatError(sourceName, lineNo, "probability p must be in 0..1");
			return false;
		}
		if (effectiveDayMask(row.DayMask) == 0)
		{
			error = formatError(sourceName, lineNo, "invalid day mask");
			return false;
		}

		for (size_t j = 0; j < i; ++j)
		{
			const SKaiSlotRow &other = out.Rows[j];
			if (row.From == other.From && row.To == other.To)
			{
				if (row.Variant == other.Variant && (effectiveDayMask(row.DayMask) & effectiveDayMask(other.DayMask)) != 0)
				{
					error = formatError(sourceName, lineNo, "duplicate variant " + to_string((uint32)row.Variant) + " for slot " + clockRangeText(row.From, row.To) + " (first on line " + to_string(rowLines[j]) + ")");
					return false;
				}
				continue;
			}
			const bool timeOverlap = row.From < other.To && other.From < row.To;
			if (!timeOverlap)
				continue;
			if ((effectiveDayMask(row.DayMask) & effectiveDayMask(other.DayMask)) != 0)
			{
				error = formatError(sourceName, lineNo, "slot overlaps line " + to_string(rowLines[j]) + " on the same day type");
				return false;
			}
		}
	}

	// Slot boundaries: every start and end, with 24:00 rolled to 0.
	out.Boundaries.clear();
	out.Boundaries.reserve(out.Rows.size() * 2);
	for (size_t i = 0; i < out.Rows.size(); ++i)
	{
		out.Boundaries.push_back(normalizeDayMinute(out.Rows[i].From));
		out.Boundaries.push_back(normalizeDayMinute(out.Rows[i].To));
	}
	sort(out.Boundaries.begin(), out.Boundaries.end());
	out.Boundaries.erase(unique(out.Boundaries.begin(), out.Boundaries.end()), out.Boundaries.end());

	error.clear();
	return true;
}

bool parseTable(const string &text, const string &sourceName, SKaiSchedule &out, string &error)
{
	return parseTable(text.data(), text.size(), sourceName, out, error);
}

bool loadTableFile(const string &path, SKaiSchedule &out, string &error)
{
	FILE *fp = fopen(path.c_str(), "rb");
	if (fp == NULL)
	{
		error = "cannot open schedule table '" + path + "'";
		return false;
	}
	string data;
	char buffer[4096];
	for (;;)
	{
		const size_t count = fread(buffer, 1, sizeof(buffer), fp);
		if (count > 0)
			data.append(buffer, count);
		if (count < sizeof(buffer))
			break;
	}
	const bool readError = ferror(fp) != 0;
	fclose(fp);
	if (readError)
	{
		error = "read error on schedule table '" + path + "'";
		return false;
	}
	return parseTable(data, path, out, error);
}

// ----------------------------------------------------------------------
// Schedule runner (NPC-41)
// ----------------------------------------------------------------------

bool CKaiScheduleRunner::SWakeLater::operator()(const SKaiWakeEntry &a, const SKaiWakeEntry &b) const
{
	if (a.WakeTick != b.WakeTick)
		return a.WakeTick > b.WakeTick;
	return a.Alias > b.Alias;
}

bool nextBoundaryTick(const SKaiSchedule &schedule, uint64 nowRyzomTick, uint64 &wakeRyzomTick, uint16 &boundaryMinute)
{
	if (schedule.Boundaries.empty())
		return false;

	const uint64 dayStart = (nowRyzomTick / KAI_DAY_IN_TICKS) * KAI_DAY_IN_TICKS;
	const uint32 dayTick = (uint32)(nowRyzomTick - dayStart);
	for (size_t i = 0; i < schedule.Boundaries.size(); ++i)
	{
		const uint32 boundaryTick = (uint32)schedule.Boundaries[i] * KAI_TICKS_PER_MINUTE;
		if (boundaryTick > dayTick)
		{
			boundaryMinute = schedule.Boundaries[i];
			wakeRyzomTick = dayStart + boundaryTick;
			return true;
		}
	}
	// No boundary left today: the first boundary of the next day.
	boundaryMinute = schedule.Boundaries[0];
	wakeRyzomTick = dayStart + KAI_DAY_IN_TICKS + (uint64)boundaryMinute * KAI_TICKS_PER_MINUTE;
	return true;
}

// Wake set of one Ryzom day for one NPC (NPC-46): the starts and ends of
// its jittered slot windows, 24:00 rolled to 0, sorted and unique. Empty
// windows (opposite shift) contribute nothing.
static void collectJitteredBoundaries(const KAI_SCHEDULE::SKaiSchedule &schedule, uint32 alias, uint32 ryzomDay,
                                      uint16 jitterMinutes, std::vector<uint16> &out)
{
	out.clear();
	std::vector<std::pair<uint16, uint16> > pairs;
	for (size_t i = 0; i < schedule.Rows.size(); ++i)
	{
		const std::pair<uint16, uint16> pair(schedule.Rows[i].From, schedule.Rows[i].To);
		bool seen = false;
		for (size_t j = 0; j < pairs.size(); ++j)
		{
			if (pairs[j] == pair)
			{
				seen = true;
				break;
			}
		}
		if (seen)
			continue;
		const uint16 slotIndex = (uint16)pairs.size();
		pairs.push_back(pair);
		const sint16 shift = KAI_SCHEDULE::kaiSlotJitter(alias, ryzomDay, slotIndex, jitterMinutes);
		sint32 a = (sint32)pair.first + shift;
		sint32 b = (sint32)pair.second + shift;
		if (a < 0)
			a = 0;
		if (b > (sint32)KAI_MINUTES_PER_DAY)
			b = (sint32)KAI_MINUTES_PER_DAY;
		if (a >= b)
			continue; // empty window for this NPC on this day
		out.push_back((uint16)(a % KAI_MINUTES_PER_DAY));
		out.push_back((uint16)(b % KAI_MINUTES_PER_DAY));
	}
	sort(out.begin(), out.end());
	out.erase(unique(out.begin(), out.end()), out.end());
}

bool nextJitteredBoundaryTick(const SKaiSchedule &schedule, uint32 alias, uint16 jitterMinutes, uint64 nowRyzomTick, uint64 &wakeRyzomTick, uint16 &boundaryMinute)
{
	if (jitterMinutes == 0)
		return nextBoundaryTick(schedule, nowRyzomTick, wakeRyzomTick, boundaryMinute);

	const uint64 dayStart = (nowRyzomTick / KAI_DAY_IN_TICKS) * KAI_DAY_IN_TICKS;
	const uint32 dayTick = (uint32)(nowRyzomTick - dayStart);
	const uint32 ryzomDay = (uint32)(dayStart / KAI_DAY_IN_TICKS);

	std::vector<uint16> boundaries;
	collectJitteredBoundaries(schedule, alias, ryzomDay, jitterMinutes, boundaries);
	for (size_t i = 0; i < boundaries.size(); ++i)
	{
		const uint32 boundaryTick = (uint32)boundaries[i] * KAI_TICKS_PER_MINUTE;
		if (boundaryTick > dayTick)
		{
			boundaryMinute = boundaries[i];
			wakeRyzomTick = dayStart + boundaryTick;
			return true;
		}
	}
	// No boundary left today: the first jittered boundary of the next day
	// (its jitter value is computed from that day).
	collectJitteredBoundaries(schedule, alias, ryzomDay + 1, jitterMinutes, boundaries);
	if (boundaries.empty())
		return false;
	boundaryMinute = boundaries[0];
	wakeRyzomTick = dayStart + KAI_DAY_IN_TICKS + (uint64)boundaryMinute * KAI_TICKS_PER_MINUTE;
	return true;
}

CKaiScheduleRunner::CKaiScheduleRunner()
: _NextGeneration(0)
{
}

CKaiScheduleRunner::~CKaiScheduleRunner()
{
}

void CKaiScheduleRunner::arm(uint32 alias, SKaiRegistration &reg, uint64 fromTick)
{
	uint64 wake = 0;
	uint16 minute = 0;
	if (reg.Schedule == NULL || !nextJitteredBoundaryTick(*reg.Schedule, alias, reg.Jitter, fromTick, wake, minute))
	{
		reg.WakeTick = 0;
		return;
	}
	reg.WakeTick = wake;
	SKaiWakeEntry entry;
	entry.WakeTick = wake;
	entry.Alias = alias;
	entry.Generation = reg.Generation;
	_Heap.push_back(entry);
	push_heap(_Heap.begin(), _Heap.end(), SWakeLater());
}

void CKaiScheduleRunner::registerNpc(uint32 alias, const SKaiSchedule *schedule, uint64 nowRyzomTick, uint16 jitterMinutes)
{
	if (schedule == NULL)
	{
		unregisterNpc(alias);
		return;
	}
	SKaiRegistration &reg = _Registrations[alias];
	reg.Schedule = schedule;
	reg.WakeTick = 0;
	reg.Jitter = jitterMinutes > KAI_MAX_SLOT_JITTER ? KAI_MAX_SLOT_JITTER : jitterMinutes;
	++_NextGeneration;
	if (_NextGeneration == 0)
		_NextGeneration = 1; // 0 is reserved for "none"
	reg.Generation = _NextGeneration;
	arm(alias, reg, nowRyzomTick);
}

void CKaiScheduleRunner::unregisterNpc(uint32 alias)
{
	_Registrations.erase(alias);
}

bool CKaiScheduleRunner::isRegistered(uint32 alias) const
{
	return _Registrations.find(alias) != _Registrations.end();
}

uint64 CKaiScheduleRunner::nextWakeTick(uint32 alias) const
{
	map<uint32, SKaiRegistration>::const_iterator it = _Registrations.find(alias);
	if (it == _Registrations.end())
		return 0;
	return it->second.WakeTick;
}

void CKaiScheduleRunner::resync(uint64 nowRyzomTick)
{
	_Heap.clear();
	_Heap.reserve(_Registrations.size());
	for (map<uint32, SKaiRegistration>::iterator it = _Registrations.begin(); it != _Registrations.end(); ++it)
	{
		SKaiRegistration &reg = it->second;
		uint64 wake = 0;
		uint16 minute = 0;
		if (reg.Schedule != NULL && nextJitteredBoundaryTick(*reg.Schedule, it->first, reg.Jitter, nowRyzomTick, wake, minute))
		{
			reg.WakeTick = wake;
			SKaiWakeEntry entry;
			entry.WakeTick = wake;
			entry.Alias = it->first;
			entry.Generation = reg.Generation;
			_Heap.push_back(entry);
		}
		else
		{
			reg.WakeTick = 0;
		}
	}
	make_heap(_Heap.begin(), _Heap.end(), SWakeLater());
}

bool CKaiScheduleRunner::update(uint64 nowRyzomTick, TTransitionCallback callback, void *context)
{
	bool fired = false;
	for (;;)
	{
		if (_Heap.empty())
			break;
		if (_Heap.front().WakeTick > nowRyzomTick)
			break;

		const SKaiWakeEntry entry = _Heap.front();
		pop_heap(_Heap.begin(), _Heap.end(), SWakeLater());
		_Heap.pop_back();

		map<uint32, SKaiRegistration>::iterator it = _Registrations.find(entry.Alias);
		if (it == _Registrations.end())
			continue;
		SKaiRegistration &reg = it->second;
		if (reg.Generation != entry.Generation || reg.WakeTick != entry.WakeTick)
			continue; // stale entry of a replaced or removed registration

		const uint16 minute = (uint16)((entry.WakeTick % KAI_DAY_IN_TICKS) / KAI_TICKS_PER_MINUTE);

		// Re-arm strictly after the boundary that just fired.
		uint64 nextWake = 0;
		uint16 nextMinute = 0;
		if (reg.Schedule != NULL && nextJitteredBoundaryTick(*reg.Schedule, entry.Alias, reg.Jitter, entry.WakeTick, nextWake, nextMinute))
		{
			reg.WakeTick = nextWake;
			SKaiWakeEntry nextEntry;
			nextEntry.WakeTick = nextWake;
			nextEntry.Alias = entry.Alias;
			nextEntry.Generation = reg.Generation;
			_Heap.push_back(nextEntry);
			push_heap(_Heap.begin(), _Heap.end(), SWakeLater());
		}
		else
		{
			reg.WakeTick = 0;
		}

		fired = true;
		if (callback != NULL)
			callback(context, entry.Alias, minute);
	}
	return fired;
}

// ----------------------------------------------------------------------
// Routine slot resolution and interruption (NPC-43, NPC-44)
// ----------------------------------------------------------------------

bool findSlotRow(const SKaiSchedule &schedule, uint16 minuteOfDay, uint8 dayType, size_t &rowIndex)
{
	for (size_t i = 0; i < schedule.Rows.size(); ++i)
	{
		const SKaiSlotRow &row = schedule.Rows[i];
		if (!dayMaskMatches(row.DayMask, dayType))
			continue;
		if (minuteOfDay >= row.From && minuteOfDay < row.To)
		{
			rowIndex = i;
			return true;
		}
	}
	return false;
}

uint32 ryzomDayOfTick(uint64 ryzomTick)
{
	return (uint32)(ryzomTick / KAI_DAY_IN_TICKS);
}

uint16 ryzomMinuteOfTick(uint64 ryzomTick)
{
	return (uint16)((ryzomTick % KAI_DAY_IN_TICKS) / KAI_TICKS_PER_MINUTE);
}

uint32 kaiDayHash(uint32 alias, uint32 ryzomDay, uint16 slotIndex, uint16 stream)
{
	// splitmix64: multiply the four inputs with the golden-ratio constants,
	// mix the sum through its finaliser and fold 64 bits to 32.
	uint64 h = (uint64)alias * 0x9E3779B97F4A7C15ULL + (uint64)ryzomDay * 0xC2B2AE3D27D4EB4FULL
		+ (uint64)slotIndex * 0x27D4EB2F165667C5ULL + (uint64)(stream + 1) * 0x165667B19E3779F9ULL;
	h ^= h >> 30; h *= 0xBF58476D1CE4E5B9ULL;
	h ^= h >> 27; h *= 0x94D049BB133111EBULL;
	h ^= h >> 31;
	return (uint32)(h >> 32) ^ (uint32)h;
}

bool slotIndexOfPair(const SKaiSchedule &schedule, uint16 from, uint16 to, size_t &slotIndex)
{
	// Slots counted by first appearance of the (from, to) pair in the table.
	std::vector<std::pair<uint16, uint16> > pairs;
	for (size_t i = 0; i < schedule.Rows.size(); ++i)
	{
		const std::pair<uint16, uint16> pair(schedule.Rows[i].From, schedule.Rows[i].To);
		bool seen = false;
		for (size_t j = 0; j < pairs.size(); ++j)
		{
			if (pairs[j] == pair)
			{
				seen = true;
				break;
			}
		}
		if (seen)
			continue;
		if (pair.first == from && pair.second == to)
		{
			slotIndex = pairs.size();
			return true;
		}
		pairs.push_back(pair);
	}
	return false;
}

sint16 kaiSlotJitter(uint32 alias, uint32 ryzomDay, uint16 slotIndex, uint16 jitterMinutes)
{
	if (jitterMinutes == 0)
		return 0;
	if (jitterMinutes > KAI_MAX_SLOT_JITTER)
		jitterMinutes = KAI_MAX_SLOT_JITTER;
	const uint32 roll = kaiDayHash(alias, ryzomDay, slotIndex, KAI_HASH_STREAM_JITTER);
	const uint32 span = 2u * (uint32)jitterMinutes + 1u; // roll uniform in [0, span)
	return (sint16)((sint32)(roll % span) - (sint32)jitterMinutes);
}

bool slotJitterWindow(const SKaiSchedule &schedule, uint32 alias, uint32 ryzomDay, uint16 from, uint16 to, uint16 jitterMinutes, uint16 &winFrom, uint16 &winTo)
{
	size_t slotIndex = 0;
	if (!slotIndexOfPair(schedule, from, to, slotIndex))
		return false;
	const sint16 j = kaiSlotJitter(alias, ryzomDay, (uint16)slotIndex, jitterMinutes);
	sint32 a = (sint32)from + j;
	sint32 b = (sint32)to + j;
	if (a < 0)
		a = 0;
	if (b > (sint32)KAI_MINUTES_PER_DAY)
		b = (sint32)KAI_MINUTES_PER_DAY;
	if (a >= b)
	{
		// Opposite shift made this slot empty for this NPC on this day.
		winFrom = 0;
		winTo = 0;
		return false;
	}
	winFrom = (uint16)a;
	winTo = (uint16)b;
	return true;
}

// Core of pickSlotVariant with the NPC-46 anti-repeat step. yesterday
// lookup is always the plain pick (antiRepeatPercent 0), so the recompute
// never recurses.
static bool pickSlotVariantEx(const KAI_SCHEDULE::SKaiSchedule &schedule, uint32 alias, uint32 ryzomDay, uint16 from, uint16 to,
                              uint8 dayType, uint8 antiRepeatPercent, size_t &rowIndex, uint32 *hashOut)
{
	size_t slotIndex = 0;
	if (!slotIndexOfPair(schedule, from, to, slotIndex))
	{
		rowIndex = 0;
		return false;
	}

	// One roll per optional (p < 1) row of this slot, in table row order,
	// independent of the day type: a variant does not re-roll when the day
	// type changes inside the slot.
	std::vector<size_t> candidates;
	uint64 totalWeight = 0;
	uint16 rollStream = 1;
	for (size_t i = 0; i < schedule.Rows.size(); ++i)
	{
		const SKaiSlotRow &row = schedule.Rows[i];
		if (row.From != from || row.To != to)
			continue;
		if (row.Probability < 1.0f)
		{
			const uint32 roll = kaiDayHash(alias, ryzomDay, (uint16)slotIndex, rollStream);
			++rollStream;
			const uint64 limit = (uint64)(row.Probability * 4294967296.0);
			if ((uint64)roll >= limit)
				continue; // this one-shot variant does not happen today
		}
		if (!dayMaskMatches(row.DayMask, dayType))
			continue;
		candidates.push_back(i);
		totalWeight += row.Weight;
	}
	if (candidates.empty())
	{
		rowIndex = 0;
		return false;
	}

	// Anti-repeat (NPC-46): drop the candidate equal to yesterday's plain
	// pick when the anti roll passes, only if other candidates remain.
	if (antiRepeatPercent > 0 && candidates.size() > 1)
	{
		size_t yesterday = 0;
		if (pickSlotVariantEx(schedule, alias, ryzomDay - 1, from, to, dayType, 0, yesterday, NULL))
		{
			const uint32 roll = kaiDayHash(alias, ryzomDay, (uint16)slotIndex, KAI_HASH_STREAM_ANTI_REPEAT);
			const uint64 limit = ((uint64)antiRepeatPercent * 4294967296ULL) / 100;
			if ((uint64)roll < limit)
			{
				for (size_t c = 0; c < candidates.size(); ++c)
				{
					if (candidates[c] == yesterday)
					{
						totalWeight -= schedule.Rows[yesterday].Weight;
						candidates.erase(candidates.begin() + c);
						break;
					}
				}
			}
		}
	}

	const uint32 pick = kaiDayHash(alias, ryzomDay, (uint16)slotIndex, 0);
	if (hashOut != NULL)
		*hashOut = pick;
	uint64 r = (uint64)pick % totalWeight;
	for (size_t c = 0; c < candidates.size(); ++c)
	{
		if (r < schedule.Rows[candidates[c]].Weight)
		{
			rowIndex = candidates[c];
			return true;
		}
		r -= schedule.Rows[candidates[c]].Weight;
	}
	// Not reachable: r < totalWeight.
	rowIndex = candidates[candidates.size() - 1];
	return true;
}

bool pickSlotVariant(const SKaiSchedule &schedule, uint32 alias, uint32 ryzomDay, uint16 from, uint16 to, uint8 dayType, size_t &rowIndex, uint32 *hashOut)
{
	return pickSlotVariantEx(schedule, alias, ryzomDay, from, to, dayType, 0, rowIndex, hashOut);
}

bool pickSlotVariantAntiRepeat(const SKaiSchedule &schedule, uint32 alias, uint32 ryzomDay, uint16 from, uint16 to, uint8 dayType, uint8 antiRepeatPercent, size_t &rowIndex, uint32 *hashOut)
{
	return pickSlotVariantEx(schedule, alias, ryzomDay, from, to, dayType, antiRepeatPercent, rowIndex, hashOut);
}

uint8 kaiDayTypeFromRyzomDay(uint32 ryzomDay, uint32 festivalWeekday)
{
	return (ryzomDay % KAI_RYZOM_WEEK_IN_DAYS) == (festivalWeekday % KAI_RYZOM_WEEK_IN_DAYS)
		? KAI_DAY_FESTIVAL : KAI_DAY_WORKDAY;
}

SKaiRoutineSlot::SKaiRoutineSlot()
: Active(false), RowIndex(0), From(0), To(0), Row(NULL)
{
}

CKaiRoutineController::CKaiRoutineController()
: _Schedule(NULL), _Alias(0), _Freepoints(NULL), _CellId(0), _HeldSpot(0), _LastTick(0), _RyzomDay(0), _SlotJitter(0), _AntiRepeatPercent(0), _Interrupted(false), _Active()
{
}

void CKaiRoutineController::releaseSpot()
{
	if (_HeldSpot != 0)
	{
		// The spot stays reserved for this NPC for its retention grace.
		if (_Freepoints != NULL)
			_Freepoints->release(_CellId, _HeldSpot, _Alias, _LastTick);
		_HeldSpot = 0;
	}
}

void CKaiRoutineController::setSchedule(const SKaiSchedule *schedule, uint32 alias)
{
	releaseSpot();
	_Active = SKaiRoutineSlot();
	_Interrupted = false;
	_RyzomDay = 0;
	_Schedule = schedule;
	_Alias = schedule != NULL ? alias : 0;
}

void CKaiRoutineController::setFreepoints(KAI_FREEPOINT::CKaiFreepoints *freepoints, uint32 cellId)
{
	releaseSpot();
	_Freepoints = freepoints;
	_CellId = cellId;
}

void CKaiRoutineController::setSlotJitter(uint16 jitterMinutes)
{
	_SlotJitter = jitterMinutes > KAI_MAX_SLOT_JITTER ? KAI_MAX_SLOT_JITTER : jitterMinutes;
}

void CKaiRoutineController::setAntiRepeatPercent(uint8 antiRepeatPercent)
{
	_AntiRepeatPercent = antiRepeatPercent;
}

bool CKaiRoutineController::resolveSlotRow(uint16 minuteOfDay, uint8 dayType, size_t &rowIndex) const
{
	uint16 baseFrom = 0;
	uint16 baseTo = 0;
	bool foundSlot = false;
	if (_SlotJitter == 0)
	{
		size_t first = 0;
		if (!findSlotRow(*_Schedule, minuteOfDay, dayType, first))
			return false;
		const SKaiSlotRow &base = _Schedule->Rows[first];
		baseFrom = base.From;
		baseTo = base.To;
	}
	else
	{
		// Jitter (NPC-46): the minute must fall in one of this NPC's
		// jittered slot windows; overlapping windows resolve in table
		// order, first match wins. Shifted-away minutes are gaps.
		std::vector<std::pair<uint16, uint16> > pairs;
		for (size_t i = 0; i < _Schedule->Rows.size(); ++i)
		{
			const std::pair<uint16, uint16> pair(_Schedule->Rows[i].From, _Schedule->Rows[i].To);
			bool seen = false;
			for (size_t j = 0; j < pairs.size(); ++j)
			{
				if (pairs[j] == pair)
				{
					seen = true;
					break;
				}
			}
			if (seen)
				continue;
			pairs.push_back(pair);
			const sint16 shift = kaiSlotJitter(_Alias, _RyzomDay, (uint16)(pairs.size() - 1), _SlotJitter);
			sint32 a = (sint32)pair.first + shift;
			sint32 b = (sint32)pair.second + shift;
			if (a < 0)
				a = 0;
			if (b > (sint32)KAI_MINUTES_PER_DAY)
				b = (sint32)KAI_MINUTES_PER_DAY;
			if (a <= (sint32)minuteOfDay && (sint32)minuteOfDay < b)
			{
				baseFrom = pair.first;
				baseTo = pair.second;
				foundSlot = true;
				break;
			}
		}
		if (!foundSlot)
			return false; // minute is in no jittered window of this NPC
	}
	size_t variant = 0;
	if (pickSlotVariantAntiRepeat(*_Schedule, _Alias, _RyzomDay, baseFrom, baseTo, dayType, _AntiRepeatPercent, variant))
	{
		rowIndex = variant;
		return true;
	}
	// Day variation (NPC-45): the variants of this slot all rolled off for
	// this NPC on this day (only one-shot rows apply and their rolls failed),
	// so the slot is a gap for this NPC on this day.
	return false;
}

CKaiRoutineController::EEvent CKaiRoutineController::enterSlotAt(uint16 minuteOfDay, uint8 dayType, uint64 nowTick, uint32 leaseTicks, bool resumed)
{
	_LastTick = nowTick;
	if (_Schedule == NULL)
	{
		_Active = SKaiRoutineSlot();
		return KAI_ROUTINE_NONE;
	}

	size_t rowIndex = 0;
	if (!resolveSlotRow(minuteOfDay, dayType, rowIndex))
	{
		// Gap: leave the old slot and release its spot.
		if (!_Active.Active)
			return KAI_ROUTINE_NONE;
		releaseSpot();
		_Active = SKaiRoutineSlot();
		return KAI_ROUTINE_LEAVE_SLOT;
	}

	const SKaiSlotRow &row = _Schedule->Rows[rowIndex];
	const bool sameSlot = _Active.Active && _Active.RowIndex == rowIndex;
	if (sameSlot)
	{
		// Same slot again: keep holding the spot, refresh the lease.
		renewLease(nowTick, leaseTicks);
		return KAI_ROUTINE_NONE;
	}

	const bool hadSlot = _Active.Active;
	const uint32 oldSpot = _HeldSpot;
	_Active.Active = true;
	_Active.RowIndex = rowIndex;
	_Active.From = row.From;
	_Active.To = row.To;
	_Active.Row = &row;

	if (row.Waypoint == 0)
	{
		releaseSpot();
	}
	else if (oldSpot == row.Waypoint)
	{
		// Keep the same spot: refresh its lease.
		renewLease(nowTick, leaseTicks);
	}
	else
	{
		releaseSpot();
		if (_Freepoints != NULL)
		{
			const KAI_FREEPOINT::EKaiClaimResult claimed = _Freepoints->claim(_CellId, row.Waypoint, _Alias, nowTick, leaseTicks);
			if (claimed == KAI_FREEPOINT::KAI_CLAIM_OK || claimed == KAI_FREEPOINT::KAI_CLAIM_RENEWED)
				_HeldSpot = row.Waypoint;
		}
	}

	if (resumed)
		return KAI_ROUTINE_RESUMED;
	return hadSlot ? KAI_ROUTINE_SWITCH_SLOT : KAI_ROUTINE_ENTER_SLOT;
}

CKaiRoutineController::EEvent CKaiRoutineController::deriveAt(uint16 minuteOfDay, uint8 dayType, uint64 nowTick, uint32 leaseTicks)
{
	_RyzomDay = ryzomDayOfTick(nowTick); // day variation base (NPC-45)
	if (_Interrupted)
		return KAI_ROUTINE_NONE;
	if (minuteOfDay >= KAI_MINUTES_PER_DAY)
		minuteOfDay = normalizeDayMinute(minuteOfDay);
	return enterSlotAt(minuteOfDay, dayType, nowTick, leaseTicks, false);
}

CKaiRoutineController::EEvent CKaiRoutineController::deriveFromTick(uint64 nowRyzomTick, uint8 dayType, uint32 leaseTicks)
{
	return deriveAt(ryzomMinuteOfTick(nowRyzomTick), dayType, nowRyzomTick, leaseTicks);
}

CKaiRoutineController::EEvent CKaiRoutineController::onBoundary(uint16 minuteOfDay, uint8 dayType, uint64 nowTick, uint32 leaseTicks)
{
	_RyzomDay = ryzomDayOfTick(nowTick); // day variation base (NPC-45)
	if (_Interrupted)
		return KAI_ROUTINE_NONE;
	if (minuteOfDay >= KAI_MINUTES_PER_DAY)
		minuteOfDay = normalizeDayMinute(minuteOfDay);
	return enterSlotAt(minuteOfDay, dayType, nowTick, leaseTicks, false);
}

CKaiRoutineController::EEvent CKaiRoutineController::interrupt(uint64 nowTick)
{
	_LastTick = nowTick;
	if (_Schedule == NULL || _Interrupted)
		return KAI_ROUTINE_NONE;
	if (!_Active.Active && _HeldSpot == 0)
	{
		// Routine has no slot right now (gap), but the higher-priority
		// activity still takes over: boundaries must not enter a slot.
		_Interrupted = true;
		return KAI_ROUTINE_INTERRUPTED;
	}
	releaseSpot();
	_Active = SKaiRoutineSlot();
	_Interrupted = true;
	return KAI_ROUTINE_INTERRUPTED;
}

CKaiRoutineController::EEvent CKaiRoutineController::resume(uint16 minuteOfDay, uint8 dayType, uint64 nowTick, uint32 leaseTicks)
{
	_RyzomDay = ryzomDayOfTick(nowTick); // day variation base (NPC-45)
	if (_Schedule == NULL || !_Interrupted)
		return KAI_ROUTINE_NONE;
	if (minuteOfDay >= KAI_MINUTES_PER_DAY)
		minuteOfDay = normalizeDayMinute(minuteOfDay);
	_Interrupted = false;
	_Active = SKaiRoutineSlot();
	const EEvent event = enterSlotAt(minuteOfDay, dayType, nowTick, leaseTicks, true);
	if (event == KAI_ROUTINE_NONE)
		return KAI_ROUTINE_RESUMED; // resumed into a gap: no slot at this time
	return event;
}

CKaiRoutineController::EEvent CKaiRoutineController::stop(uint64 nowTick)
{
	_LastTick = nowTick;
	const bool hadRoutine = _Active.Active || _HeldSpot != 0 || _Interrupted;
	releaseSpot();
	_Active = SKaiRoutineSlot();
	_Interrupted = false;
	if (!hadRoutine)
		return KAI_ROUTINE_NONE;
	return KAI_ROUTINE_STOPPED;
}

bool CKaiRoutineController::renewLease(uint64 nowTick, uint32 leaseTicks)
{
	_LastTick = nowTick;
	if (_Freepoints == NULL || _HeldSpot == 0)
		return false;
	if (!_Freepoints->renew(_CellId, _HeldSpot, _Alias, nowTick, leaseTicks))
	{
		_HeldSpot = 0;
		return false;
	}
	return true;
}

} // namespace KAI_SCHEDULE

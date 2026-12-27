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

} // namespace KAI_SCHEDULE

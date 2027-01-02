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
#include "kai_schedule.h"
#include "kai_data_file.h"
#include "kai_roles.h"
#include "kai_stat.h"

#include <cstdio>

using namespace std;
using namespace NLMISC;

// Guard post table file (NPC-118). Empty (default): off.
CVariable<string> KaiPostFile("kai", "KaiPostFile",
	"Guard post table file (post;<name>;<waypoint>;<cell>;<spot>;<reliefLeadTicks>;<maxWaitTicks>). Empty: no guard relief posts.",
	"", 0, true);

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

// NPC-62: world state gate flag names follow the schedule name rule but must
// not carry ':', the separator of the persistent variable layer (kai:<flag>).
bool validFlagName(const string &name)
{
	return validScheduleName(name) && name.find(':') == string::npos;
}

// NPC-100: trait header line names of a table. Rows start with a HH:MM time,
// so these names never collide with a row's first field.
bool traitFieldFromName(const string &name, uint8 &slot)
{
	if (name == "confidence")
		slot = 0;
	else if (name == "energy")
		slot = 1;
	else if (name == "sociability")
		slot = 2;
	else
		return false;
	return true;
}

// NPC-108: option names of a `template` header line follow the script
// identifier rule (no keywords here; the script compiler checks the name).
static bool validTemplateOptionName(const string &name)
{
	if (name.empty())
		return false;
	for (size_t i = 0; i < name.size(); ++i)
	{
		const char c = name[i];
		const bool first = i == 0;
		const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'
			|| (!first && c >= '0' && c <= '9');
		if (!ok)
			return false;
	}
	return true;
}

// Value of one template option: raw trimmed text, or a double-quoted string
// with the escapes the script compiler emits (escapeText).
static bool parseTemplateOptionValue(const string &text, string &value)
{
	if (text.empty())
		return false;
	if (text[0] != '"')
	{
		value = text;
		return true;
	}
	string result;
	size_t i = 1;
	bool closed = false;
	while (i < text.size())
	{
		const char c = text[i++];
		if (c == '"')
		{
			closed = true;
			break;
		}
		if (c == '\\')
		{
			if (i >= text.size())
				return false;
			const char esc = text[i++];
			if (esc == '\\') result += '\\';
			else if (esc == '"') result += '"';
			else if (esc == 'n') result += '\n';
			else if (esc == 'r') result += '\r';
			else if (esc == 't') result += '\t';
			else return false;
		}
		else
			result += c;
	}
	if (!closed || i != text.size())
		return false;
	value = result;
	return true;
}

// `template ; name=value ; ...` header line (NPC-108). Fields are split on
// ';' outside quotes; '#' outside quotes starts a comment.
static bool parseTemplateLine(const string &line, const string &sourceName, uint32 lineNo,
	bool seenRow, SKaiSchedule &out, string &error)
{
	if (out.TemplateLine != 0)
	{
		error = formatError(sourceName, lineNo, "duplicate template line");
		return false;
	}
	if (seenRow)
	{
		error = formatError(sourceName, lineNo, "template line must come before the first row");
		return false;
	}
	vector<string> fields;
	string current;
	bool inQuotes = false;
	bool escaped = false;
	for (size_t i = 0; i < line.size(); ++i)
	{
		const char c = line[i];
		if (inQuotes)
		{
			current += c;
			if (escaped)
				escaped = false;
			else if (c == '\\')
				escaped = true;
			else if (c == '"')
				inQuotes = false;
			continue;
		}
		if (c == '"')
		{
			inQuotes = true;
			current += c;
		}
		else if (c == '#')
			break;
		else if (c == ';')
		{
			fields.push_back(trimField(current));
			current.clear();
		}
		else
			current += c;
	}
	if (inQuotes)
	{
		error = formatError(sourceName, lineNo, "unterminated string in template line");
		return false;
	}
	fields.push_back(trimField(current));
	if (fields.size() < 2)
	{
		error = formatError(sourceName, lineNo, "template line needs at least one name=value option");
		return false;
	}
	out.TemplateLine = lineNo;
	for (size_t i = 1; i < fields.size(); ++i)
	{
		const string &field = fields[i];
		if (field.empty())
		{
			error = formatError(sourceName, lineNo, "empty template option");
			return false;
		}
		const size_t equal = field.find('=');
		if (equal == string::npos)
		{
			error = formatError(sourceName, lineNo, "template option '" + field + "' must be 'name=value'");
			return false;
		}
		const string name = trimField(field.substr(0, equal));
		if (!validTemplateOptionName(name))
		{
			error = formatError(sourceName, lineNo, "invalid template option name '" + name + "'");
			return false;
		}
		const string rawValue = trimField(field.substr(equal + 1));
		string value;
		if (!parseTemplateOptionValue(rawValue, value))
		{
			error = formatError(sourceName, lineNo, "invalid template value for '" + name + "'");
			return false;
		}
		for (size_t j = 0; j < out.TemplateOptions.size(); ++j)
		{
			if (out.TemplateOptions[j].Name == name)
			{
				error = formatError(sourceName, lineNo, "duplicate template option '" + name + "'");
				return false;
			}
		}
		SKaiTemplateOption option;
		option.Name = name;
		option.Value = value;
		option.TableLine = lineNo;
		out.TemplateOptions.push_back(option);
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

const char *offModeName(uint8 mode)
{
	switch (mode)
	{
	case KAI_OFF_WALK: return "walk";
	case KAI_OFF_STAY: return "stay";
	case KAI_OFF_PATROL: return "patrol";
	case KAI_OFF_NONE: return "none";
	default: return "?";
	}
}

bool offModeFromName(const string &name, uint8 &mode)
{
	for (uint8 i = 0; i < KAI_OFF_COUNT; ++i)
	{
		if (name == offModeName(i))
		{
			mode = i;
			return true;
		}
	}
	return false;
}

const char *slotPostureName(uint8 posture)
{
	switch (posture)
	{
	case KAI_SLOT_POSTURE_NORMAL: return "normal";
	case KAI_SLOT_POSTURE_SIT: return "sit";
	case KAI_SLOT_POSTURE_REST: return "rest";
	default: return "?";
	}
}

bool slotPostureFromName(const string &name, uint8 &posture)
{
	for (uint8 i = 0; i < KAI_SLOT_POSTURE_COUNT; ++i)
	{
		if (name == slotPostureName(i))
		{
			posture = i;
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

// Compile the flat slot view of a validated table (NPC-47). The unique
// (From, To) pairs become slots in first-appearance order; the rows of a
// slot are grouped in SlotRows in table row order, with the roll stream of
// an optional row (NPC-45 counts them 1.. per slot, in row order) and the
// threshold p * 2^32 stored as integers. Every runtime lookup walks these
// arrays.
bool compileSlots(SKaiSchedule &schedule, string &error)
{
	schedule.Slots.clear();
	schedule.SlotRows.clear();
	vector<uint16> rollStreams;
	for (size_t i = 0; i < schedule.Rows.size(); ++i)
	{
		const SKaiSlotRow &row = schedule.Rows[i];
		size_t slotIndex = schedule.Slots.size();
		for (size_t s = 0; s < schedule.Slots.size(); ++s)
		{
			if (schedule.Slots[s].From == row.From && schedule.Slots[s].To == row.To)
			{
				slotIndex = s;
				break;
			}
		}
		if (slotIndex == schedule.Slots.size())
		{
			SKaiCompiledSlot slot;
			slot.From = row.From;
			slot.To = row.To;
			slot.RowStart = (uint32)schedule.SlotRows.size();
			slot.RowCount = 0;
			schedule.Slots.push_back(slot);
			rollStreams.push_back(0);
		}
		SKaiCompiledSlot &slot = schedule.Slots[slotIndex];
		if (slot.RowCount >= KAI_MAX_SLOT_ROWS)
		{
			error = "slot " + clockRangeText(row.From, row.To) + " has more than " + to_string((uint32)KAI_MAX_SLOT_ROWS) + " rows";
			return false;
		}

		SKaiCompiledRow compiled;
		compiled.RowIndex = (uint32)i;
		compiled.DayMask = row.DayMask;
		compiled.Weight = row.Weight;
		if (row.Probability < 1.0f)
		{
			++rollStreams[slotIndex];
			compiled.RollStream = rollStreams[slotIndex];
			compiled.ProbLimit = (uint32)(uint64)(row.Probability * 4294967296.0);
		}
		else
		{
			compiled.RollStream = 0;
			compiled.ProbLimit = 0;
		}
		schedule.SlotRows.push_back(compiled);
		++slot.RowCount;
	}

	error.clear();
	return true;
}

bool parseTable(const char *data, size_t size, const string &sourceName, SKaiSchedule &out, string &error, const IKaiWorldFlagSource *flags)
{
	out = SKaiSchedule();
	out.Waypoints.push_back(string());
	out.Zones.push_back(string());
	vector<uint32> rowLines;
	uint32 gatedOutRows = 0;
	uint8 traitSeen = 0; // bit per trait header line written (NPC-100)
	bool seenRow = false;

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

		// Template parameter header line (NPC-108): parsed with quote-aware
		// field splitting before the generic comment and field handling.
		const string trimmed = trimField(line);
		if (trimmed.compare(0, 8, "template") == 0
			&& (trimmed.size() == 8 || trimmed[8] == ' ' || trimmed[8] == '\t' || trimmed[8] == ';'))
		{
			if (!parseTemplateLine(trimmed, sourceName, lineNo, seenRow, out, error))
				return false;
			continue;
		}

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

		// Template trait header lines of the schedule template (NPC-100):
		// one trait name and one value, before the first row.
		uint8 traitSlot = 0;
		if (traitFieldFromName(fields[0], traitSlot))
		{
			if (!rowLines.empty())
			{
				error = formatError(sourceName, lineNo, "trait '" + fields[0] + "' must come before the first row");
				return false;
			}
			const uint8 traitBit = (uint8)(1u << traitSlot);
			if (traitSeen & traitBit)
			{
				error = formatError(sourceName, lineNo, "duplicate trait '" + fields[0] + "'");
				return false;
			}
			if (fields.size() != 2)
			{
				error = formatError(sourceName, lineNo, "trait '" + fields[0] + "' expects one value: '" + fields[0] + ";<0..100>'");
				return false;
			}
			uint32 parsed = 0;
			if (!parseUInt(fields[1], 0, KAI_TRAIT_MAX, parsed))
			{
				error = formatError(sourceName, lineNo, "'" + fields[0] + "' must be an integer in 0..100");
				return false;
			}
			traitSeen |= traitBit;
			if (traitSlot == 0)
				out.Confidence = (uint8)parsed;
			else if (traitSlot == 1)
				out.Energy = (uint8)parsed;
			else
				out.Sociability = (uint8)parsed;
			continue;
		}
		seenRow = true;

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
		uint8 offMode = KAI_OFF_WALK;
		uint8 posture = KAI_SLOT_POSTURE_NORMAL;
		bool seenPosture = false;
		float probability = 1.0f;
		float jogProbability = 0.0f;
		bool seenVariant = false;
		bool seenWeight = false;
		bool seenDay = false;
		bool seenOff = false;
		bool seenProbability = false;
		bool seenJog = false;
		string ifFlag, unlessFlag;
		bool seenIf = false;
		bool seenUnless = false;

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
			else if (key == "off")
			{
				if (seenOff)
				{
					error = formatError(sourceName, lineNo, "duplicate option 'off'");
					return false;
				}
				seenOff = true;
				if (!offModeFromName(value, offMode))
				{
					error = formatError(sourceName, lineNo, "invalid off mode '" + value + "' (walk, stay, patrol, none)");
					return false;
				}
			}
			else if (key == "posture")
			{
				if (seenPosture)
				{
					error = formatError(sourceName, lineNo, "duplicate option 'posture'");
					return false;
				}
				seenPosture = true;
				if (!slotPostureFromName(value, posture))
				{
					error = formatError(sourceName, lineNo, "invalid posture '" + value + "' (normal, sit, rest)");
					return false;
				}
			}
			else if (key == "jog")
			{
				if (seenJog)
				{
					error = formatError(sourceName, lineNo, "duplicate option 'jog'");
					return false;
				}
				seenJog = true;
				if (!parseProbability(value, jogProbability))
				{
					error = formatError(sourceName, lineNo, "probability jog must be a number in 0..1");
					return false;
				}
			}
			else if (key == "if" || key == "unless")
			{
				bool &seen = (key == "if") ? seenIf : seenUnless;
				string &flag = (key == "if") ? ifFlag : unlessFlag;
				if (seen)
				{
					error = formatError(sourceName, lineNo, "duplicate option '" + key + "'");
					return false;
				}
				seen = true;
				if (!validFlagName(value))
				{
					error = formatError(sourceName, lineNo, "invalid flag name '" + value + "' ([A-Za-z0-9_.-], max 64 chars, no ':')");
					return false;
				}
				flag = value;
			}
			else
			{
				error = formatError(sourceName, lineNo, "unknown option '" + key + "'");
				return false;
			}
		}

		// NPC-62 world state gates: consult the flag source once at load time
		// and drop the row from the compiled table when the gate fails, so a
		// gated-off row takes part in no duplicate, overlap or variant check.
		if (seenIf || seenUnless)
		{
			if (flags == NULL)
			{
				error = formatError(sourceName, lineNo, "option '" + (seenIf ? string("if") : string("unless")) + "' requires a world state flag source");
				return false;
			}
			if ((seenIf && !flags->isFlagSet(ifFlag)) || (seenUnless && flags->isFlagSet(unlessFlag)))
			{
				++gatedOutRows;
				continue;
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
		row.OffMode = offMode;
		row.Posture = posture;
		row.HasPosture = seenPosture ? 1 : 0;
		row.HasJog = seenJog ? 1 : 0;
		row.Probability = probability;
		row.JogProbability = jogProbability;
		out.Rows.push_back(row);
		rowLines.push_back(lineNo);
	}

	if (out.Rows.empty())
	{
		const string prefix = sourceName.empty() ? string() : (sourceName + ": ");
		if (gatedOutRows > 0)
			error = prefix + "no slots: all rows gated off by world state";
		else
			error = prefix + "no slots: table has no rows";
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

	if (!compileSlots(out, error))
		return false;

	error.clear();
	return true;
}

bool parseTable(const string &text, const string &sourceName, SKaiSchedule &out, string &error, const IKaiWorldFlagSource *flags)
{
	return parseTable(text.data(), text.size(), sourceName, out, error, flags);
}

bool loadTableFile(const string &path, SKaiSchedule &out, string &error, const IKaiWorldFlagSource *flags)
{
	string data;
	if (!KAI_DATAFILE::readDataFile(path, "schedule table", data, error))
		return false;
	return parseTable(data, path, out, error, flags);
}

// ----------------------------------------------------------------------
// Guard post table (NPC-118)
// ----------------------------------------------------------------------

uint16 SKaiPostTable::findPost(const string &name) const
{
	for (size_t i = 1; i < Posts.size(); ++i)
	{
		if (Posts[i].Name < Names.size() && Names[Posts[i].Name] == name)
			return (uint16)i;
	}
	return 0;
}

const SKaiPost &SKaiPostTable::post(uint16 postId) const
{
	static const SKaiPost emptyPost = SKaiPost();
	if (postId == 0 || postId >= Posts.size())
		return emptyPost;
	return Posts[postId];
}

const string &SKaiPostTable::postName(uint16 postId) const
{
	static const string empty;
	if (postId == 0 || postId >= Posts.size())
		return empty;
	const SKaiPost &entry = Posts[postId];
	return entry.Name < Names.size() ? Names[entry.Name] : empty;
}

const string &SKaiPostTable::postWaypoint(uint16 postId) const
{
	static const string empty;
	if (postId == 0 || postId >= Posts.size())
		return empty;
	const SKaiPost &entry = Posts[postId];
	return entry.Waypoint < Waypoints.size() ? Waypoints[entry.Waypoint] : empty;
}

bool parsePostTable(const char *data, size_t size, const string &sourceName, SKaiPostTable &out, string &error)
{
	out = SKaiPostTable();
	out.Posts.push_back(SKaiPost());
	out.Names.push_back(string());
	out.Waypoints.push_back(string());
	vector<uint32> postLines;
	postLines.push_back(0);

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

		if (fields.size() != 7)
		{
			error = formatError(sourceName, lineNo, "post row needs 7 fields: post;name;waypoint;cell;spot;reliefLeadTicks;maxWaitTicks");
			return false;
		}
		if (fields[0] != "post")
		{
			error = formatError(sourceName, lineNo, "expected 'post;<name>;<waypoint>;<cell>;<spot>;<reliefLeadTicks>;<maxWaitTicks>'");
			return false;
		}
		if (fields[1].empty() || fields[1] == "-" || !validScheduleName(fields[1]))
		{
			error = formatError(sourceName, lineNo, "invalid post name '" + fields[1] + "'");
			return false;
		}
		if (fields[2].empty() || fields[2] == "-" || !validScheduleName(fields[2]))
		{
			error = formatError(sourceName, lineNo, "invalid waypoint name '" + fields[2] + "'");
			return false;
		}

		uint16 nameId = 0;
		if (!internName(out.Names, fields[1], nameId))
		{
			error = formatError(sourceName, lineNo, "too many different post names in table");
			return false;
		}
		uint16 waypointId = 0;
		if (!internName(out.Waypoints, fields[2], waypointId))
		{
			error = formatError(sourceName, lineNo, "too many different waypoints in post table");
			return false;
		}
		for (size_t i = 1; i < out.Posts.size(); ++i)
		{
			if (out.Posts[i].Name == nameId)
			{
				error = formatError(sourceName, lineNo, "duplicate post '" + fields[1] + "' (first on line " + to_string(postLines[i]) + ")");
				return false;
			}
		}
		if (out.Posts.size() >= 0x10000u)
		{
			error = formatError(sourceName, lineNo, "too many posts in table");
			return false;
		}

		uint32 cell = 0;
		if (!parseUInt(fields[3], 1, 0xFFFFFFFFu, cell))
		{
			error = formatError(sourceName, lineNo, "cell must be an integer in 1..4294967295");
			return false;
		}
		uint32 spot = 0;
		if (!parseUInt(fields[4], 1, 0xFFFFFFFFu, spot))
		{
			error = formatError(sourceName, lineNo, "spot must be an integer in 1..4294967295");
			return false;
		}
		uint32 reliefLeadTicks = 0;
		if (!parseUInt(fields[5], 0, 0xFFFFFFFFu, reliefLeadTicks))
		{
			error = formatError(sourceName, lineNo, "reliefLeadTicks must be an integer in 0..4294967295");
			return false;
		}
		uint32 maxWaitTicks = 0;
		if (!parseUInt(fields[6], 0, 0xFFFFFFFFu, maxWaitTicks))
		{
			error = formatError(sourceName, lineNo, "maxWaitTicks must be an integer in 0..4294967295");
			return false;
		}

		SKaiPost post;
		post.Name = nameId;
		post.Waypoint = waypointId;
		post.Cell = cell;
		post.Spot = spot;
		post.ReliefLeadTicks = reliefLeadTicks;
		post.MaxWaitTicks = maxWaitTicks;
		out.Posts.push_back(post);
		postLines.push_back(lineNo);
	}

	error.clear();
	return true;
}

bool parsePostTable(const string &text, const string &sourceName, SKaiPostTable &out, string &error)
{
	return parsePostTable(text.data(), text.size(), sourceName, out, error);
}

bool loadPostTableFile(const string &path, SKaiPostTable &out, string &error)
{
	string data;
	if (!KAI_DATAFILE::readDataFile(path, "post table", data, error))
		return false;
	return parsePostTable(data, path, out, error);
}

const SKaiPostTable &sharedPostTable()
{
	static SKaiPostTable table;
	static bool loaded = false;
	if (!loaded)
	{
		loaded = true;
		const string file = KaiPostFile.get();
		if (!file.empty())
		{
			string error;
			if (loadPostTableFile(file, table, error))
				nlinfo("KAI post table: '%s' loaded, %u posts", file.c_str(), (uint32)table.postCount());
			else
				nlwarning("KAI post table: not loaded - %s", error.c_str());
		}
	}
	return table;
}

// ----------------------------------------------------------------------
// Schedule runner (NPC-41)
// ----------------------------------------------------------------------

bool CKaiScheduleRunner::SWakeLater::operator()(const SKaiWakeEntry &a, const SKaiWakeEntry &b) const
{
	if (a.WakeTick != b.WakeTick)
		return a.WakeTick > b.WakeTick;
	if (a.Alias != b.Alias)
		return a.Alias > b.Alias;
	return a.OffArrival > b.OffArrival; // boundary before arrival on the same tick
}

uint64 kaiOffscreenWalkArrivalTick(uint64 boundaryTick, uint32 routeTicks, uint16 slotToMinute)
{
	if (routeTicks == 0)
		return boundaryTick; // no estimate: count at the boundary
	if (routeTicks > KAI_OFF_WALK_MAX_TICKS)
		routeTicks = KAI_OFF_WALK_MAX_TICKS;
	const uint64 dayStart = (boundaryTick / KAI_DAY_IN_TICKS) * KAI_DAY_IN_TICKS;
	uint64 slotEnd;
	if (slotToMinute >= KAI_MINUTES_PER_DAY)
		slotEnd = dayStart + KAI_DAY_IN_TICKS;
	else
		slotEnd = dayStart + (uint64)slotToMinute * KAI_TICKS_PER_MINUTE;
	if (slotEnd <= boundaryTick + 1)
		return boundaryTick; // empty slot remainder: no room to walk
	uint64 arrival = boundaryTick + (uint64)routeTicks;
	if (arrival >= slotEnd)
		arrival = slotEnd - 1;
	if (arrival <= boundaryTick)
		return boundaryTick;
	return arrival;
}

uint16 kaiBatchStaggerMask(uint16 requestedTicks)
{
	// Largest phase count 2^k that does not exceed the request (and
	// KAI_MAX_BATCH_STAGGER), returned as the mask 2^k - 1. A request of one
	// phase means no staggering.
	if (requestedTicks == 0)
		return 0;
	if (requestedTicks > KAI_MAX_BATCH_STAGGER)
		requestedTicks = KAI_MAX_BATCH_STAGGER;
	uint32 phases = 1;
	while (phases * 2u <= (uint32)requestedTicks)
		phases *= 2u;
	return (uint16)(phases - 1u);
}

uint32 kaiBatchShift(uint32 alias, uint32 cycle, uint16 staggerMask)
{
	if (staggerMask == 0)
		return 0;
	return (alias + cycle) & (uint32)staggerMask;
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

// First boundary of a sorted wake set strictly after dayTick; false when the
// set is empty or fully spent on that day.
static bool firstBoundaryAfter(const std::vector<uint16> &boundaries, uint32 dayTick, uint16 &boundaryMinute)
{
	for (size_t i = 0; i < boundaries.size(); ++i)
	{
		const uint32 boundaryTick = (uint32)boundaries[i] * KAI_TICKS_PER_MINUTE;
		if (boundaryTick > dayTick)
		{
			boundaryMinute = boundaries[i];
			return true;
		}
	}
	return false;
}

// Unique raw table boundary minutes (0..1440) of the compiled slots.
static void rawTableBoundaries(const KAI_SCHEDULE::SKaiSchedule &schedule, std::vector<uint16> &base)
{
	base.clear();
	base.reserve(schedule.Slots.size() * 2);
	for (size_t s = 0; s < schedule.Slots.size(); ++s)
	{
		base.push_back(schedule.Slots[s].From);
		base.push_back(schedule.Slots[s].To);
	}
	sort(base.begin(), base.end());
	base.erase(unique(base.begin(), base.end()), base.end());
}

// Shared shifted boundary mapping of one Ryzom day (NPC-224). Each unique
// table boundary gets its own deterministic offset; adjacent slots keep
// sharing the shifted edge, so a gapless table stays gapless. An offline
// step (the monotonic clamp and the room for the remaining boundaries,
// including an anchored 24:00) can move a boundary off its raw shift. 00:00
// and 24:00 stay anchored when the table carries them.
static void buildJitteredBoundaries(const KAI_SCHEDULE::SKaiSchedule &schedule, uint32 jitterKey, uint16 jitterStream, uint32 ryzomDay,
                                    uint16 jitterMinutes, std::vector<uint16> &base, std::vector<uint16> &shifted)
{
	rawTableBoundaries(schedule, base);
	shifted.clear();
	if (base.empty())
		return;
	if (jitterMinutes > KAI_SCHEDULE::KAI_MAX_SLOT_JITTER)
		jitterMinutes = KAI_SCHEDULE::KAI_MAX_SLOT_JITTER;
	const uint32 count = (uint32)base.size();
	const uint16 maxMinute = base.back() >= KAI_SCHEDULE::KAI_MINUTES_PER_DAY ? KAI_SCHEDULE::KAI_MINUTES_PER_DAY : (uint16)(KAI_SCHEDULE::KAI_MINUTES_PER_DAY - 1);
	shifted.resize(count);
	sint32 prev = -1;
	for (uint32 i = 0; i < count; ++i)
	{
		const uint16 b = base[i];
		if (jitterMinutes == 0 || b == 0 || b >= KAI_SCHEDULE::KAI_MINUTES_PER_DAY)
		{
			shifted[i] = b;
			prev = b;
			continue;
		}
		const sint32 jitter = KAI_SCHEDULE::kaiBoundaryJitterFor(jitterKey, ryzomDay, b, jitterMinutes, jitterStream);
		sint32 desired = (sint32)b + jitter;
		sint32 lower = (sint32)b - (sint32)jitterMinutes;
		if (lower < 1)
			lower = 1;
		sint32 upper = (sint32)b + (sint32)jitterMinutes;
		if (upper > (sint32)KAI_SCHEDULE::KAI_MINUTES_PER_DAY - 1)
			upper = (sint32)KAI_SCHEDULE::KAI_MINUTES_PER_DAY - 1;
		const sint32 cap = (sint32)maxMinute - (sint32)(count - 1 - i);
		if (upper > cap)
			upper = cap;
		if (prev >= 0 && lower < prev + 1)
			lower = prev + 1;
		if (lower > upper)
			lower = upper;
		if (desired < lower)
			desired = lower;
		if (desired > upper)
			desired = upper;
		shifted[i] = (uint16)desired;
		prev = desired;
	}
}

static size_t boundaryIndexOf(const std::vector<uint16> &base, uint16 minute)
{
	for (size_t i = 0; i < base.size(); ++i)
	{
		if (base[i] == minute)
			return i;
	}
	return (size_t)-1;
}

// Wake set of one Ryzom day (NPC-46/NPC-224): the shifted shared
// boundaries of the table, 24:00 rolled to 0, sorted and unique.
static void collectJitteredBoundaries(const KAI_SCHEDULE::SKaiSchedule &schedule, uint32 jitterKey, uint16 jitterStream, uint32 ryzomDay,
                                      uint16 jitterMinutes, std::vector<uint16> &out)
{
	std::vector<uint16> base, shifted;
	buildJitteredBoundaries(schedule, jitterKey, jitterStream, ryzomDay, jitterMinutes, base, shifted);
	out.clear();
	out.reserve(shifted.size());
	for (size_t i = 0; i < shifted.size(); ++i)
		out.push_back((uint16)(shifted[i] % KAI_SCHEDULE::KAI_MINUTES_PER_DAY));
	sort(out.begin(), out.end());
	out.erase(unique(out.begin(), out.end()), out.end());
}

bool nextJitteredBoundaryTick(const SKaiSchedule &schedule, uint32 alias, uint16 jitterMinutes, uint64 nowRyzomTick, uint64 &wakeRyzomTick, uint16 &boundaryMinute)
{
	return nextSharedJitteredBoundaryTick(schedule, alias, KAI_HASH_STREAM_JITTER, jitterMinutes, nowRyzomTick, wakeRyzomTick, boundaryMinute);
}

bool nextSharedJitteredBoundaryTick(const SKaiSchedule &schedule, uint32 jitterKey, uint16 jitterStream, uint16 jitterMinutes, uint64 nowRyzomTick, uint64 &wakeRyzomTick, uint16 &boundaryMinute)
{
	if (jitterMinutes == 0)
		return nextBoundaryTick(schedule, nowRyzomTick, wakeRyzomTick, boundaryMinute);

	const uint64 dayStart = (nowRyzomTick / KAI_DAY_IN_TICKS) * KAI_DAY_IN_TICKS;
	const uint32 dayTick = (uint32)(nowRyzomTick - dayStart);
	const uint32 ryzomDay = (uint32)(dayStart / KAI_DAY_IN_TICKS);

	std::vector<uint16> boundaries;
	collectJitteredBoundaries(schedule, jitterKey, jitterStream, ryzomDay, jitterMinutes, boundaries);
	if (firstBoundaryAfter(boundaries, dayTick, boundaryMinute))
	{
		wakeRyzomTick = dayStart + (uint64)boundaryMinute * KAI_TICKS_PER_MINUTE;
		return true;
	}
	// No boundary left today: the first jittered boundary of the next day
	// (its jitter value is computed from that day).
	collectJitteredBoundaries(schedule, jitterKey, jitterStream, ryzomDay + 1, jitterMinutes, boundaries);
	if (boundaries.empty())
		return false;
	boundaryMinute = boundaries[0];
	wakeRyzomTick = dayStart + KAI_DAY_IN_TICKS + (uint64)boundaryMinute * KAI_TICKS_PER_MINUTE;
	return true;
}

// NPC-69: the slot whose jittered window holds this tick. Uses the same
// shared shifted boundaries as collectJitteredBoundaries, so the backstage
// occupancy of an NPC matches the wake set it would have live.
bool kaiSlotIndexAtTick(const SKaiSchedule &schedule, uint32 alias, uint16 jitterMinutes, uint64 ryzomTick, size_t &slotIndex)
{
	return kaiSlotIndexAtTickShared(schedule, alias, KAI_HASH_STREAM_JITTER, jitterMinutes, ryzomTick, slotIndex);
}

bool kaiSlotIndexAtTickShared(const SKaiSchedule &schedule, uint32 jitterKey, uint16 jitterStream, uint16 jitterMinutes, uint64 ryzomTick, size_t &slotIndex)
{
	slotIndex = 0;
	const uint64 dayStart = (ryzomTick / KAI_DAY_IN_TICKS) * KAI_DAY_IN_TICKS;
	const uint32 ryzomDay = (uint32)(dayStart / KAI_DAY_IN_TICKS);
	const uint32 minute = (uint32)((ryzomTick - dayStart) / KAI_TICKS_PER_MINUTE);
	std::vector<uint16> base, shifted;
	if (jitterMinutes != 0)
		buildJitteredBoundaries(schedule, jitterKey, jitterStream, ryzomDay, jitterMinutes, base, shifted);
	for (size_t s = 0; s < schedule.Slots.size(); ++s)
	{
		const SKaiCompiledSlot &slot = schedule.Slots[s];
		sint32 a = slot.From;
		sint32 b = slot.To;
		if (jitterMinutes != 0)
		{
			const size_t fromIndex = boundaryIndexOf(base, slot.From);
			const size_t toIndex = boundaryIndexOf(base, slot.To);
			if (fromIndex == (size_t)-1 || toIndex == (size_t)-1 || fromIndex >= toIndex)
				continue;
			a = shifted[fromIndex];
			b = shifted[toIndex];
		}
		if ((sint32)minute >= a && (sint32)minute < b)
		{
			slotIndex = s;
			return true;
		}
	}
	return false; // gap minute: the NPC is not in any slot
}

// ----------------------------------------------------------------------
// Scheduling district backstage bookkeeping (NPC-69)
// ----------------------------------------------------------------------

bool CKaiBackstage::isBackstage(uint32 districtId) const
{
	map<uint32, SDistrict>::const_iterator it = _Districts.find(districtId);
	return it != _Districts.end() && it->second.Backstage;
}

void CKaiBackstage::setBackstage(uint32 districtId, bool backstage)
{
	_Districts[districtId].Backstage = backstage;
}

void CKaiBackstage::incOccupancy(uint32 districtId, size_t slotIndex)
{
	++_Districts[districtId].Occupancy[(uint32)slotIndex];
}

void CKaiBackstage::decOccupancy(uint32 districtId, size_t slotIndex)
{
	map<uint32, SDistrict>::iterator it = _Districts.find(districtId);
	if (it == _Districts.end())
		return;
	map<uint32, uint32>::iterator o = it->second.Occupancy.find((uint32)slotIndex);
	if (o == it->second.Occupancy.end())
		return;
	if (--o->second == 0)
		it->second.Occupancy.erase(o);
}

size_t CKaiBackstage::occupancy(uint32 districtId, size_t slotIndex) const
{
	map<uint32, SDistrict>::const_iterator it = _Districts.find(districtId);
	if (it == _Districts.end())
		return 0;
	map<uint32, uint32>::const_iterator o = it->second.Occupancy.find((uint32)slotIndex);
	return o == it->second.Occupancy.end() ? 0 : (size_t)o->second;
}

size_t CKaiBackstage::totalOccupancy(uint32 districtId) const
{
	map<uint32, SDistrict>::const_iterator it = _Districts.find(districtId);
	if (it == _Districts.end())
		return 0;
	size_t total = 0;
	for (map<uint32, uint32>::const_iterator o = it->second.Occupancy.begin(); o != it->second.Occupancy.end(); ++o)
		total += o->second;
	return total;
}

void CKaiBackstage::clearOccupancy(uint32 districtId)
{
	map<uint32, SDistrict>::iterator it = _Districts.find(districtId);
	if (it != _Districts.end())
		it->second.Occupancy.clear();
}

CKaiScheduleRunner::CKaiScheduleRunner()
: _NextGeneration(0), _OffscreenRoute(NULL)
{
}

CKaiScheduleRunner::~CKaiScheduleRunner()
{
}

// Next wake of one registration (NPC-47): the jittered wake set of the day
// is kept in the registration and rebuilt only when the Ryzom day changes,
// so arming and re-arming inside one day do no slot walk and no allocation.
bool CKaiScheduleRunner::nextWakeFor(uint32 alias, SKaiRegistration &reg, uint64 fromTick, uint64 &wakeRyzomTick, uint16 &boundaryMinute)
{
	if (reg.Schedule == NULL)
		return false;
	if (reg.Jitter == 0)
		return nextBoundaryTick(*reg.Schedule, fromTick, wakeRyzomTick, boundaryMinute);

	const uint64 dayStart = (fromTick / KAI_DAY_IN_TICKS) * KAI_DAY_IN_TICKS;
	const uint32 dayTick = (uint32)(fromTick - dayStart);
	const uint32 ryzomDay = (uint32)(dayStart / KAI_DAY_IN_TICKS);
	const uint32 jitterKey = reg.JitterKey != 0 ? reg.JitterKey : alias;
	if (!reg.BoundariesValid || reg.BoundaryDay != ryzomDay)
	{
		collectJitteredBoundaries(*reg.Schedule, jitterKey, reg.JitterStream, ryzomDay, reg.Jitter, reg.Boundaries);
		reg.BoundaryDay = ryzomDay;
		reg.BoundariesValid = true;
	}
	if (firstBoundaryAfter(reg.Boundaries, dayTick, boundaryMinute))
	{
		wakeRyzomTick = dayStart + (uint64)boundaryMinute * KAI_TICKS_PER_MINUTE;
		return true;
	}
	// No boundary left today: the first jittered boundary of the next day
	// (that day's set becomes the cache). An all-empty next day means no wake
	// at all; invalidate the cache so the next call recomputes.
	collectJitteredBoundaries(*reg.Schedule, jitterKey, reg.JitterStream, ryzomDay + 1, reg.Jitter, reg.Boundaries);
	if (reg.Boundaries.empty())
	{
		reg.BoundariesValid = false;
		return false;
	}
	reg.BoundaryDay = ryzomDay + 1;
	boundaryMinute = reg.Boundaries[0];
	wakeRyzomTick = dayStart + KAI_DAY_IN_TICKS + (uint64)boundaryMinute * KAI_TICKS_PER_MINUTE;
	return true;
}

// Queue one raw slot boundary for firing (NPC-52): the entry fires
// `kaiBatchShift(alias, boundaryTick, StaggerMask)` ticks later, so the
// transitions of many NPCs on the same boundary spread over the stagger
// window. The entry keeps the raw boundary: re-arming and the callback
// minute work on the boundary, never on the shifted tick.
void CKaiScheduleRunner::pushWake(uint32 alias, SKaiRegistration &reg, uint64 boundaryTick)
{
	const uint64 wake = boundaryTick + kaiBatchShift(alias, (uint32)boundaryTick, reg.StaggerMask);
	reg.WakeTick = wake;
	SKaiWakeEntry entry;
	entry.WakeTick = wake;
	entry.BoundaryTick = boundaryTick;
	entry.Alias = alias;
	entry.Generation = reg.Generation;
	entry.OffGeneration = 0;
	entry.OffArrival = false;
	_Heap.push_back(entry);
	push_heap(_Heap.begin(), _Heap.end(), SWakeLater());
}

void CKaiScheduleRunner::arm(uint32 alias, SKaiRegistration &reg, uint64 fromTick)
{
	uint64 wake = 0;
	uint16 minute = 0;
	if (!nextWakeFor(alias, reg, fromTick, wake, minute))
	{
		reg.WakeTick = 0;
		return;
	}
	pushWake(alias, reg, wake);
}

void CKaiScheduleRunner::pushOffArrival(uint64 arrivalTick, uint32 alias, SKaiRegistration &reg)
{
	SKaiWakeEntry entry;
	entry.WakeTick = arrivalTick;
	entry.BoundaryTick = arrivalTick;
	entry.Alias = alias;
	entry.Generation = reg.Generation;
	entry.OffGeneration = reg.OffGeneration;
	entry.OffArrival = true;
	_Heap.push_back(entry);
	push_heap(_Heap.begin(), _Heap.end(), SWakeLater());
}

void CKaiScheduleRunner::registerNpc(uint32 alias, const SKaiSchedule *schedule, uint64 nowRyzomTick, uint16 jitterMinutes, uint16 staggerTicks, uint32 districtId, uint32 jitterKey, uint16 jitterStream)
{
	if (schedule == NULL)
	{
		unregisterNpc(alias);
		return;
	}
	unordered_map<uint32, SKaiRegistration>::iterator oldIt = _Registrations.find(alias);
	if (oldIt != _Registrations.end() && oldIt->second.DistrictId != 0)
		dropBackstage(oldIt->second); // replace: drop the old district count
	SKaiRegistration &reg = _Registrations[alias];
	reg.Schedule = schedule;
	reg.WakeTick = 0;
	reg.Jitter = jitterMinutes > KAI_MAX_SLOT_JITTER ? KAI_MAX_SLOT_JITTER : jitterMinutes;
	reg.JitterKey = jitterKey;
	reg.JitterStream = jitterStream;
	reg.StaggerMask = kaiBatchStaggerMask(staggerTicks);
	reg.Boundaries.clear();
	reg.BoundaryDay = 0;
	reg.BoundariesValid = false;
	reg.DistrictId = districtId;
	reg.CurrentSlot = KAI_NO_SLOT;
	reg.CurrentWaypoint = 0;
	reg.CurrentOffMode = KAI_OFF_WALK;
	reg.OffTargetSlot = KAI_NO_SLOT;
	reg.OffTargetWaypoint = 0;
	reg.OffArrivalTick = 0;
	reg.OffGeneration = 0;
	++_NextGeneration;
	if (_NextGeneration == 0)
		_NextGeneration = 1; // 0 is reserved for "none"
	reg.Generation = _NextGeneration;
	if (districtId != 0 && _Backstage.isBackstage(districtId))
		seedBackstage(alias, reg, nowRyzomTick); // NPC-69: count, no live state
	arm(alias, reg, nowRyzomTick);
}

void CKaiScheduleRunner::unregisterNpc(uint32 alias)
{
	unordered_map<uint32, SKaiRegistration>::iterator it = _Registrations.find(alias);
	if (it == _Registrations.end())
		return;
	if (it->second.DistrictId != 0)
		dropBackstage(it->second); // NPC-69: remove its district count
	_Registrations.erase(it);
}

bool CKaiScheduleRunner::isRegistered(uint32 alias) const
{
	return _Registrations.find(alias) != _Registrations.end();
}

uint64 CKaiScheduleRunner::nextWakeTick(uint32 alias) const
{
	unordered_map<uint32, SKaiRegistration>::const_iterator it = _Registrations.find(alias);
	if (it == _Registrations.end())
		return 0;
	return it->second.WakeTick;
}

void CKaiScheduleRunner::resync(uint64 nowRyzomTick)
{
	_Heap.clear();
	_Heap.reserve(_Registrations.size());
	for (unordered_map<uint32, SKaiRegistration>::iterator it = _Registrations.begin(); it != _Registrations.end(); ++it)
	{
		SKaiRegistration &reg = it->second;
		if (reg.DistrictId != 0 && _Backstage.isBackstage(reg.DistrictId))
		{
			// NPC-69: re-place backstage members against the new clock.
			dropBackstage(reg);
			seedBackstage(it->first, reg, nowRyzomTick);
		}
		uint64 wake = 0;
		uint16 minute = 0;
		if (nextWakeFor(it->first, reg, nowRyzomTick, wake, minute))
			pushWake(it->first, reg, wake);
		else
			reg.WakeTick = 0;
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

		unordered_map<uint32, SKaiRegistration>::iterator it = _Registrations.find(entry.Alias);
		if (it == _Registrations.end())
			continue;
		SKaiRegistration &reg = it->second;
		if (reg.Generation != entry.Generation)
			continue; // stale entry of a replaced or removed registration
		if (entry.OffArrival)
		{
			// NPC-99: an offscreen walk arrived at its waypoint.
			if (reg.OffGeneration != entry.OffGeneration || reg.DistrictId == 0 || !_Backstage.isBackstage(reg.DistrictId))
				continue;
			if (reg.OffTargetSlot != KAI_NO_SLOT)
			{
				if (reg.CurrentSlot != KAI_NO_SLOT)
					_Backstage.decOccupancy(reg.DistrictId, (size_t)reg.CurrentSlot);
				reg.CurrentSlot = reg.OffTargetSlot;
				_Backstage.incOccupancy(reg.DistrictId, (size_t)reg.CurrentSlot);
				reg.CurrentWaypoint = reg.OffTargetWaypoint;
				reg.OffTargetSlot = KAI_NO_SLOT;
				reg.OffTargetWaypoint = 0;
				reg.OffArrivalTick = 0;
			}
			continue;
		}
		if (reg.WakeTick != entry.WakeTick)
			continue; // stale boundary entry

		// A boundary more than a day behind is a clock jump (scripts bound
		// before the Ryzom clock was synced, or the service stalled). Do not
		// replay every missed boundary: re-seat the NPC in the slot valid at
		// now with one transition and re-arm strictly after now.
		if (nowRyzomTick - entry.BoundaryTick > (uint64)KAI_DAY_IN_TICKS)
		{
			uint64 nextWake = 0;
			uint16 nextMinute = 0;
			if (nextWakeFor(entry.Alias, reg, nowRyzomTick, nextWake, nextMinute))
				pushWake(entry.Alias, reg, nextWake);
			else
				reg.WakeTick = 0;
			if (reg.DistrictId != 0 && _Backstage.isBackstage(reg.DistrictId))
			{
				dropBackstage(reg);
				seedBackstage(entry.Alias, reg, nowRyzomTick);
				continue;
			}
			fired = true;
			if (callback != NULL)
				callback(context, entry.Alias, ryzomMinuteOfTick(nowRyzomTick), nowRyzomTick);
			continue;
		}

		// The transition is about the boundary, not about the staggered tick.
		const uint16 minute = (uint16)((entry.BoundaryTick % KAI_DAY_IN_TICKS) / KAI_TICKS_PER_MINUTE);

		// Re-arm strictly after the boundary that just fired.
		uint64 nextWake = 0;
		uint16 nextMinute = 0;
		if (nextWakeFor(entry.Alias, reg, entry.BoundaryTick, nextWake, nextMinute))
			pushWake(entry.Alias, reg, nextWake);
		else
			reg.WakeTick = 0;

		if (reg.DistrictId != 0 && _Backstage.isBackstage(reg.DistrictId))
		{
			// NPC-69 backstage: no transition runs, the boundary only moves
			// the NPC into the slot valid at its boundary minute.
			dropBackstage(reg);
			seedBackstage(entry.Alias, reg, entry.BoundaryTick);
			continue;
		}

		fired = true;
		if (callback != NULL)
			callback(context, entry.Alias, minute, entry.BoundaryTick);
	}
	return fired;
}

// NPC-69: move one registration in its district's occupancy counts.
// seedBackstage counts it in the slot valid at the given tick (in a gap
// minute it stays unplaced), dropBackstage removes the current count.
// NPC-99: the selected row's off mode decides the placement: stay counts at
// once, walk counts on the bounded arrival tick (or at once without a route
// estimate), patrol leaves the patrol loop running and none stays unplaced.
void CKaiScheduleRunner::seedBackstage(uint32 alias, SKaiRegistration &reg, uint64 atTick)
{
	size_t slotIndex = 0;
	if (!kaiSlotIndexAtTickShared(*reg.Schedule, reg.JitterKey != 0 ? reg.JitterKey : alias, reg.JitterStream, reg.Jitter, atTick, slotIndex))
	{
		reg.CurrentOffMode = KAI_OFF_NONE;
		return;
	}
	const SKaiCompiledSlot &slot = reg.Schedule->Slots[slotIndex];
	const uint32 ryzomDay = ryzomDayOfTick(atTick);
	const uint8 dayType = kaiDayTypeFromRyzomDay(ryzomDay);
	size_t rowIndex = 0;
	uint8 offMode = KAI_OFF_WALK;
	uint16 waypoint = 0;
	if (pickSlotVariant(*reg.Schedule, alias, ryzomDay, slot.From, slot.To, dayType, rowIndex))
	{
		const SKaiSlotRow &row = reg.Schedule->Rows[rowIndex];
		offMode = row.OffMode;
		waypoint = row.Waypoint;
	}
	reg.CurrentOffMode = offMode;
	if (offMode == KAI_OFF_NONE || offMode == KAI_OFF_PATROL)
	{
		reg.CurrentSlot = KAI_NO_SLOT;
		reg.OffArrivalTick = 0;
		return;
	}
	uint64 arrivalTick = atTick;
	if (offMode == KAI_OFF_WALK && waypoint != 0 && waypoint != reg.CurrentWaypoint)
	{
		uint32 routeTicks = 0;
		if (_OffscreenRoute != NULL)
			routeTicks = _OffscreenRoute->travelTicks(*reg.Schedule, reg.CurrentWaypoint, waypoint);
		arrivalTick = kaiOffscreenWalkArrivalTick(atTick, routeTicks, slot.To);
	}
	if (arrivalTick <= atTick)
	{
		reg.CurrentSlot = (sint32)slotIndex;
		reg.CurrentWaypoint = waypoint;
		reg.OffArrivalTick = 0;
		_Backstage.incOccupancy(reg.DistrictId, slotIndex);
		return;
	}
	reg.OffTargetSlot = (sint32)slotIndex;
	reg.OffTargetWaypoint = waypoint;
	reg.OffArrivalTick = arrivalTick;
	++reg.OffGeneration;
	pushOffArrival(arrivalTick, alias, reg);
}

void CKaiScheduleRunner::dropBackstage(SKaiRegistration &reg)
{
	++reg.OffGeneration;
	reg.OffTargetSlot = KAI_NO_SLOT;
	reg.OffTargetWaypoint = 0;
	reg.OffArrivalTick = 0;
	if (reg.CurrentSlot == KAI_NO_SLOT)
		return;
	_Backstage.decOccupancy(reg.DistrictId, (size_t)reg.CurrentSlot);
	reg.CurrentSlot = KAI_NO_SLOT;
}

uint8 CKaiScheduleRunner::offscreenMode(uint32 alias) const
{
	unordered_map<uint32, SKaiRegistration>::const_iterator it = _Registrations.find(alias);
	if (it == _Registrations.end())
		return KAI_OFF_WALK;
	return it->second.CurrentOffMode;
}

uint64 CKaiScheduleRunner::pendingOffscreenArrival(uint32 alias) const
{
	unordered_map<uint32, SKaiRegistration>::const_iterator it = _Registrations.find(alias);
	if (it == _Registrations.end())
		return 0;
	return it->second.OffArrivalTick;
}

bool CKaiScheduleRunner::setDistrictPresence(uint32 districtId, bool playersPresent, uint64 nowRyzomTick)
{
	if (districtId == 0)
		return false; // no district: always foreground
	const bool backstage = !playersPresent;
	if (_Backstage.isBackstage(districtId) == backstage)
		return false;
	_Backstage.setBackstage(districtId, backstage);
	for (unordered_map<uint32, SKaiRegistration>::iterator it = _Registrations.begin(); it != _Registrations.end(); ++it)
	{
		if (it->second.DistrictId != districtId)
			continue;
		SKaiRegistration &reg = it->second;
		if (backstage)
		{
			// Enter backstage: its wake chain keeps running, the NPC is
			// counted in the slot valid at now.
			seedBackstage(it->first, reg, nowRyzomTick);
		}
		else
		{
			// Leave backstage: drop the count and queue one wake-up at now,
			// so the next update fires the full transition for this NPC and
			// its controller derives the state valid on the clock.
			dropBackstage(reg);
			pushWake(it->first, reg, nowRyzomTick);
		}
	}
	return true;
}

// ----------------------------------------------------------------------
// Routine slot resolution and interruption (NPC-43, NPC-44)
// ----------------------------------------------------------------------

bool findSlotRow(const SKaiSchedule &schedule, uint16 minuteOfDay, uint8 dayType, size_t &rowIndex)
{
	// Compiled slots in table order (NPC-47). A validated table never has two
	// slots overlapping on the same day type, so at most one slot can hold the
	// minute with a row valid on that day; inside a slot the rows keep their
	// table order, which is what decides between variants.
	for (size_t s = 0; s < schedule.Slots.size(); ++s)
	{
		const SKaiCompiledSlot &slot = schedule.Slots[s];
		if (minuteOfDay < slot.From || minuteOfDay >= slot.To)
			continue;
		const uint32 rowEnd = slot.RowStart + slot.RowCount;
		for (uint32 k = slot.RowStart; k < rowEnd; ++k)
		{
			const SKaiCompiledRow &compiled = schedule.SlotRows[k];
			if (dayMaskMatches(compiled.DayMask, dayType))
			{
				rowIndex = compiled.RowIndex;
				return true;
			}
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
	// The compiled slots are the unique (from, to) pairs in first-appearance
	// order (NPC-47), so their index is the slot index of the hash inputs.
	for (size_t s = 0; s < schedule.Slots.size(); ++s)
	{
		if (schedule.Slots[s].From == from && schedule.Slots[s].To == to)
		{
			slotIndex = s;
			return true;
		}
	}
	return false;
}

sint16 kaiBoundaryJitterFor(uint32 hashKey, uint32 ryzomDay, uint16 boundaryMinute, uint16 jitterMinutes, uint16 stream)
{
	if (jitterMinutes == 0)
		return 0;
	if (boundaryMinute == 0 || boundaryMinute >= KAI_MINUTES_PER_DAY)
		return 0; // anchored midnight boundaries
	if (jitterMinutes > KAI_MAX_SLOT_JITTER)
		jitterMinutes = KAI_MAX_SLOT_JITTER;
	const uint32 roll = kaiDayHash(hashKey, ryzomDay, boundaryMinute, stream);
	const uint32 span = 2u * (uint32)jitterMinutes + 1u; // roll uniform in [0, span)
	return (sint16)((sint32)(roll % span) - (sint32)jitterMinutes);
}

sint16 kaiBoundaryJitter(uint32 alias, uint32 ryzomDay, uint16 boundaryMinute, uint16 jitterMinutes)
{
	return kaiBoundaryJitterFor(alias, ryzomDay, boundaryMinute, jitterMinutes, KAI_HASH_STREAM_JITTER);
}

bool jitteredSlotWindow(const SKaiSchedule &schedule, uint32 jitterKey, uint16 jitterStream, uint32 ryzomDay, uint16 from, uint16 to, uint16 jitterMinutes, uint16 &winFrom, uint16 &winTo)
{
	size_t slotIndex = 0;
	if (!slotIndexOfPair(schedule, from, to, slotIndex))
		return false;
	if (jitterMinutes == 0)
	{
		winFrom = from;
		winTo = to;
		return true;
	}
	std::vector<uint16> base, shifted;
	buildJitteredBoundaries(schedule, jitterKey, jitterStream, ryzomDay, jitterMinutes, base, shifted);
	const size_t fromIndex = boundaryIndexOf(base, from);
	const size_t toIndex = boundaryIndexOf(base, to);
	if (fromIndex == (size_t)-1 || toIndex == (size_t)-1 || fromIndex >= toIndex)
		return false;
	winFrom = shifted[fromIndex];
	winTo = shifted[toIndex];
	return true;
}

// Core of pickSlotVariant with the NPC-46 anti-repeat step. yesterday
// lookup is always the plain pick (antiRepeatPercent 0), so the recompute
// never recurses. The compiled slot view makes this a walk over integers:
// roll streams and thresholds are precomputed per row (NPC-47) and the
// candidates fit in stack arrays because parseTable caps the rows per slot
// at KAI_MAX_SLOT_ROWS.
static bool pickSlotVariantEx(const KAI_SCHEDULE::SKaiSchedule &schedule, uint32 alias, uint32 ryzomDay, uint16 from, uint16 to,
                              uint8 dayType, uint8 antiRepeatPercent, size_t &rowIndex, uint32 *hashOut)
{
	size_t slotIndex = 0;
	if (!slotIndexOfPair(schedule, from, to, slotIndex))
	{
		rowIndex = 0;
		return false;
	}
	const KAI_SCHEDULE::SKaiCompiledSlot &slot = schedule.Slots[slotIndex];

	// Candidates of the slot in table row order. The roll of an optional row
	// is independent of the day type: a variant does not re-roll when the day
	// type changes inside the slot.
	uint32 candidateRows[KAI_MAX_SLOT_ROWS];
	uint8 candidateWeights[KAI_MAX_SLOT_ROWS];
	size_t candidateCount = 0;
	uint64 totalWeight = 0;
	const uint32 rowEnd = slot.RowStart + slot.RowCount;
	for (uint32 k = slot.RowStart; k < rowEnd; ++k)
	{
		const KAI_SCHEDULE::SKaiCompiledRow &compiled = schedule.SlotRows[k];
		if (compiled.RollStream != 0)
		{
			const uint32 roll = kaiDayHash(alias, ryzomDay, (uint16)slotIndex, compiled.RollStream);
			if ((uint64)roll >= (uint64)compiled.ProbLimit)
				continue; // this one-shot variant does not happen today
		}
		if (!dayMaskMatches(compiled.DayMask, dayType))
			continue;
		candidateRows[candidateCount] = compiled.RowIndex;
		candidateWeights[candidateCount] = compiled.Weight;
		++candidateCount;
		totalWeight += compiled.Weight;
	}
	if (candidateCount == 0)
	{
		rowIndex = 0;
		return false;
	}

	// Anti-repeat (NPC-46): drop the candidate equal to yesterday's plain
	// pick when the anti roll passes, only if other candidates remain.
	if (antiRepeatPercent > 0 && candidateCount > 1)
	{
		size_t yesterday = 0;
		if (pickSlotVariantEx(schedule, alias, ryzomDay - 1, from, to, dayType, 0, yesterday, NULL))
		{
			const uint32 roll = kaiDayHash(alias, ryzomDay, (uint16)slotIndex, KAI_HASH_STREAM_ANTI_REPEAT);
			const uint64 limit = ((uint64)antiRepeatPercent * 4294967296ULL) / 100;
			if ((uint64)roll < limit)
			{
				for (size_t c = 0; c < candidateCount; ++c)
				{
					if (candidateRows[c] == (uint32)yesterday)
					{
						totalWeight -= candidateWeights[c];
						--candidateCount;
						for (size_t m = c; m < candidateCount; ++m)
						{
							candidateRows[m] = candidateRows[m + 1];
							candidateWeights[m] = candidateWeights[m + 1];
						}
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
	for (size_t c = 0; c < candidateCount; ++c)
	{
		if (r < candidateWeights[c])
		{
			rowIndex = candidateRows[c];
			return true;
		}
		r -= candidateWeights[c];
	}
	// Not reachable: r < totalWeight.
	rowIndex = candidateRows[candidateCount - 1];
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
: Active(false), Fallback(false), RowIndex(0), From(0), To(0), Row(NULL)
{
}

CKaiRoutineController::CKaiRoutineController()
: _Schedule(NULL), _Alias(0), _Freepoints(NULL), _CellId(0), _HeldSpot(0), _LastTick(0), _RyzomDay(0), _SlotJitter(0), _JitterKey(0), _JitterStream(KAI_HASH_STREAM_JITTER), _AntiRepeatPercent(0), _Role(0), _AllowFree(false), _Interrupted(false), _Active(), _Plausibility(NULL)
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
	_JitterKey = 0;
	_JitterStream = KAI_HASH_STREAM_JITTER;
}

void CKaiRoutineController::setSharedReliefJitter(uint32 postId, uint16 jitterMinutes)
{
	_SlotJitter = jitterMinutes > KAI_MAX_SLOT_JITTER ? KAI_MAX_SLOT_JITTER : jitterMinutes;
	_JitterKey = postId;
	_JitterStream = KAI_HASH_STREAM_RELIEF;
}

void CKaiRoutineController::setAntiRepeatPercent(uint8 antiRepeatPercent)
{
	_AntiRepeatPercent = antiRepeatPercent;
}

void CKaiRoutineController::setRole(KAI_ROLES::EKaiRole role, bool allowFree)
{
	_Role = (uint8)role;
	_AllowFree = allowFree;
}

bool CKaiRoutineController::roleAllows(const SKaiSlotRow &row) const
{
	// Anchored roles (giver/trainer) work at their post unless allowFree
	// lifts the rule; the post itself was validated at script/table load.
	if (!KAI_ROLES::isAnchoredRole((KAI_ROLES::EKaiRole)_Role) || _AllowFree)
		return true;
	return row.Activity == KAI_ACT_WORK;
}

bool CKaiRoutineController::rowPlausible(size_t rowIndex, uint16 slotFrom, uint16 slotTo, uint64 nowTick) const
{
	if (_Schedule == NULL || rowIndex >= _Schedule->Rows.size())
		return false;
	const SKaiSlotRow &row = _Schedule->Rows[rowIndex];
	if (!roleAllows(row))
		return false;
	if (row.Waypoint != 0)
	{
		if (row.Waypoint >= _Schedule->Waypoints.size() || _Schedule->Waypoints[row.Waypoint].empty())
			return false; // waypoint id has no name in this table
		if (_Plausibility != NULL
			&& !_Plausibility->waypointReachable(*_Schedule, _Alias, row, slotFrom, slotTo, nowTick))
			return false; // route does not reach the waypoint in the slot time
		if (_Freepoints != NULL && row.Waypoint != _HeldSpot)
		{
			if (!_Freepoints->hasSpot(_CellId, row.Waypoint))
				return false; // unknown spot is not claimable
			const uint32 owner = _Freepoints->ownerOf(_CellId, row.Waypoint, nowTick);
			if (owner != KAI_FREEPOINT::KAI_FREEPOINT_FREE
				&& !_Freepoints->isReservedBy(_CellId, row.Waypoint, _Alias, nowTick))
				return false; // spot taken by another NPC
		}
	}
	return true;
}

bool CKaiRoutineController::selectPlausibleRow(size_t pickedRow, uint16 slotFrom, uint16 slotTo, uint8 dayType, uint64 nowTick, size_t &rowIndex) const
{
	if (rowPlausible(pickedRow, slotFrom, slotTo, nowTick))
	{
		rowIndex = pickedRow;
		return true;
	}
	KAI_STAT::CKaiStat::plausibilityMiss();
	if (_Schedule == NULL)
		return false;
	size_t slotIndex = 0;
	if (!slotIndexOfPair(*_Schedule, slotFrom, slotTo, slotIndex))
		return false;
	const SKaiCompiledSlot &slot = _Schedule->Slots[slotIndex];
	const uint32 count = slot.RowCount;
	if (count <= 1)
		return false;
	uint32 pickedOffset = 0;
	bool foundPicked = false;
	for (uint32 k = slot.RowStart; k < slot.RowStart + count; ++k)
	{
		if (_Schedule->SlotRows[k].RowIndex == (uint32)pickedRow)
		{
			pickedOffset = k - slot.RowStart;
			foundPicked = true;
			break;
		}
	}
	// Next applicable variant rows of the slot in table order, wrapping.
	const uint32 tries = foundPicked ? count - 1 : count;
	for (uint32 step = 1; step <= tries; ++step)
	{
		const uint32 offset = foundPicked ? (pickedOffset + step) % count : step - 1;
		const SKaiCompiledRow &compiled = _Schedule->SlotRows[slot.RowStart + offset];
		if (compiled.RowIndex == (uint32)pickedRow)
			continue;
		if (!dayMaskMatches(compiled.DayMask, dayType))
			continue;
		if (compiled.RollStream != 0)
		{
			const uint32 roll = kaiDayHash(_Alias, _RyzomDay, (uint16)slotIndex, compiled.RollStream);
			if ((uint64)roll >= (uint64)compiled.ProbLimit)
				continue; // one-shot variant does not happen today
		}
		if (rowPlausible(compiled.RowIndex, slotFrom, slotTo, nowTick))
		{
			rowIndex = compiled.RowIndex;
			return true;
		}
		KAI_STAT::CKaiStat::plausibilityMiss();
	}
	return false;
}

CKaiRoutineController::EEvent CKaiRoutineController::enterFallback(uint16 slotFrom, uint16 slotTo, uint64 nowTick, uint32 leaseTicks, bool resumed)
{
	_LastTick = nowTick;
	if (_Active.Active && _Active.Fallback && _Active.From == slotFrom && _Active.To == slotTo)
	{
		renewLease(nowTick, leaseTicks);
		return KAI_ROUTINE_NONE;
	}
	const bool hadSlot = _Active.Active;
	_Active.Active = true;
	_Active.Fallback = true;
	_Active.RowIndex = (size_t)-1;
	_Active.From = slotFrom;
	_Active.To = slotTo;
	_Active.Row = NULL;
	// Fallback off=stay at the current position: keep a held spot and
	// refresh its lease; no new spot is claimed.
	renewLease(nowTick, leaseTicks);
	if (resumed)
		return KAI_ROUTINE_RESUMED;
	return hadSlot ? KAI_ROUTINE_SWITCH_SLOT : KAI_ROUTINE_ENTER_SLOT;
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
		// Jitter (NPC-46/NPC-224): the minute must fall in one of this
		// NPC's shared-edge windows [shift(From), shift(To)); overlapping
		// windows resolve in table order, first match wins.
		std::vector<uint16> base, shifted;
		buildJitteredBoundaries(*_Schedule, _JitterKey != 0 ? _JitterKey : _Alias, _JitterStream, _RyzomDay, _SlotJitter, base, shifted);
		for (size_t s = 0; s < _Schedule->Slots.size(); ++s)
		{
			const SKaiCompiledSlot &slot = _Schedule->Slots[s];
			const size_t fromIndex = boundaryIndexOf(base, slot.From);
			const size_t toIndex = boundaryIndexOf(base, slot.To);
			if (fromIndex == (size_t)-1 || toIndex == (size_t)-1 || fromIndex >= toIndex)
				continue;
			if ((sint32)minuteOfDay >= (sint32)shifted[fromIndex] && (sint32)minuteOfDay < (sint32)shifted[toIndex])
			{
				baseFrom = slot.From;
				baseTo = slot.To;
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

	const uint16 slotFrom = _Schedule->Rows[rowIndex].From;
	const uint16 slotTo = _Schedule->Rows[rowIndex].To;
	size_t selectedIndex = rowIndex;
	if (!selectPlausibleRow(rowIndex, slotFrom, slotTo, dayType, nowTick, selectedIndex))
		return enterFallback(slotFrom, slotTo, nowTick, leaseTicks, resumed);
	rowIndex = selectedIndex;

	const SKaiSlotRow &row = _Schedule->Rows[rowIndex];
	const bool sameSlot = _Active.Active && !_Active.Fallback && _Active.RowIndex == rowIndex;
	if (sameSlot)
	{
		// Same slot again: keep holding the spot, refresh the lease.
		renewLease(nowTick, leaseTicks);
		return KAI_ROUTINE_NONE;
	}

	const bool hadSlot = _Active.Active;
	const uint32 oldSpot = _HeldSpot;
	_Active.Active = true;
	_Active.Fallback = false;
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

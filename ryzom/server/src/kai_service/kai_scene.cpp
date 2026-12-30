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

#include "kai_scene.h"
#include "kai_emote.h"

using namespace NLMISC;

namespace KAI_SCENE
{

namespace
{

// Unsigned decimal parse, no sign, no spaces, no empty string.
bool validPointName(const std::string &name)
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

bool parseUInt(const std::string &text, uint64 &out)
{
	if (text.empty())
		return false;
	uint64 value = 0;
	for (size_t i = 0; i < text.size(); ++i)
	{
		if (text[i] < '0' || text[i] > '9')
			return false;
		value = value * 10 + (uint64)(text[i] - '0');
		if (value > (uint64)0xFFFFFFFF)
			return false;
	}
	out = value;
	return true;
}

// Clock parse "HH:MM" (00:00..23:59) to minute of day.
bool parseClock(const std::string &text, uint16 &minute)
{
	if (text.size() != 5 || text[2] != ':')
		return false;
	uint64 hour = 0;
	uint64 mins = 0;
	if (!parseUInt(text.substr(0, 2), hour) || !parseUInt(text.substr(3, 2), mins))
		return false;
	if (hour > 23 || mins > 59)
		return false;
	minute = (uint16)(hour * 60 + mins);
	return true;
}

std::string trim(const std::string &line)
{
	size_t begin = 0;
	size_t end = line.size();
	while (begin < end && (line[begin] == ' ' || line[begin] == '\t' || line[begin] == '\r'))
		++begin;
	while (end > begin && (line[end - 1] == ' ' || line[end - 1] == '\t' || line[end - 1] == '\r'))
		--end;
	return line.substr(begin, end - begin);
}

// Split on ';' into at most maxFields parts; the last part keeps the rest.
bool splitFields(const std::string &line, size_t maxFields, std::vector<std::string> &fields)
{
	fields.clear();
	size_t pos = 0;
	for (size_t i = 0; i < maxFields - 1; ++i)
	{
		size_t next = line.find(';', pos);
		if (next == std::string::npos)
			return false;
		fields.push_back(line.substr(pos, next - pos));
		pos = next + 1;
	}
	fields.push_back(line.substr(pos));
	return fields.size() == maxFields;
}

} // anonymous namespace

bool parseScenes(const std::string &text, const std::string &file, std::vector<SKaiSceneDef> &scenes, std::string &error)
{
	scenes.clear();
	std::vector<SKaiSceneDef> defs;
	size_t lineNumber = 0;
	bool ok = true;
	size_t pos = 0;
	std::string pendingEmote;
	size_t pendingEmoteLine = 0;
	while (pos <= text.size() && ok)
	{
		size_t nl = text.find('\n', pos);
		std::string line = nl == std::string::npos ? text.substr(pos) : text.substr(pos, nl - pos);
		pos = nl == std::string::npos ? text.size() + 1 : nl + 1;
		++lineNumber;
		line = trim(line);
		if (line.empty() || line[0] == '#')
			continue;
		if (!pendingEmote.empty() && line.compare(0, 4, "say;") != 0)
		{
			error = file + ":" + toString(pendingEmoteLine) + ": emote '" + pendingEmote + "' without following say";
			ok = false;
			break;
		}
		std::vector<std::string> fields;
		SKaiSceneDef *def = defs.empty() ? NULL : &defs.back();
		if (line.compare(0, 6, "scene;") == 0)
		{
			if (!splitFields(line, 2, fields))
			{
				error = file + ":" + toString(lineNumber) + ": expected scene;<name>[;<cooldownTicks>]";
				ok = false;
				break;
			}
			const size_t sep = fields[1].find(';');
			const std::string name = sep == std::string::npos ? fields[1] : fields[1].substr(0, sep);
			const std::string cooldownField = sep == std::string::npos ? std::string() : fields[1].substr(sep + 1);
			uint64 cooldown = 0;
			if (name.empty())
			{
				error = file + ":" + toString(lineNumber) + ": empty scene name";
				ok = false;
				break;
			}
			if (cooldownField.empty())
				cooldown = KAI_SCENE_DEFAULT_COOLDOWN_TICKS;
			else if (!parseUInt(cooldownField, cooldown) || cooldown > KAI_SCENE_MAX_COOLDOWN_TICKS)
			{
				error = file + ":" + toString(lineNumber) + ": cooldownTicks must be 0.." + toString(KAI_SCENE_MAX_COOLDOWN_TICKS);
				ok = false;
				break;
			}
			SKaiSceneDef newDef;
			newDef.Name = name;
			newDef.CooldownTicks = (uint32)cooldown;
			defs.push_back(newDef);
			continue;
		}
		if (def == NULL)
		{
			error = file + ":" + toString(lineNumber) + ": directive before the first scene";
			ok = false;
			break;
		}
		if (line.compare(0, 6, "point;") == 0)
		{
			if (!splitFields(line, 2, fields))
			{
				error = file + ":" + toString(lineNumber) + ": expected point;<waypointId>|<name>";
				ok = false;
				break;
			}
			const std::string pointField = trim(fields[1]);
			uint64 waypoint = 0;
			const bool numeric = parseUInt(pointField, waypoint);
			if (numeric && waypoint > (uint64)0xFFFF)
			{
				error = file + ":" + toString(lineNumber) + ": waypointId must be 0..65535 or a waypoint name";
				ok = false;
				break;
			}
			if (!numeric && !validPointName(pointField))
			{
				error = file + ":" + toString(lineNumber) + ": invalid waypoint name (expected [A-Za-z0-9_.:-], max 64 chars)";
				ok = false;
				break;
			}
			if (def->Points.size() >= KAI_SCENE_MAX_PARTICIPANTS)
			{
				error = file + ":" + toString(lineNumber) + ": more than " + toString((uint32)KAI_SCENE_MAX_PARTICIPANTS) + " points";
				ok = false;
				break;
			}
			def->Points.push_back(numeric ? (uint16)waypoint : (uint16)0);
			def->PointNames.push_back(numeric ? std::string() : pointField);
			continue;
		}
		if (line.compare(0, 4, "day;") == 0)
		{
			if (!splitFields(line, 2, fields))
			{
				error = file + ":" + toString(lineNumber) + ": expected day;any|workday|festival";
				ok = false;
				break;
			}
			const std::string day = trim(fields[1]);
			if (day == "any")
				def->DayMask = KAI_SCHEDULE::KAI_DAY_ANY;
			else if (day == "workday")
				def->DayMask = KAI_SCHEDULE::KAI_DAY_WORKDAY;
			else if (day == "festival")
				def->DayMask = KAI_SCHEDULE::KAI_DAY_FESTIVAL;
			else
			{
				error = file + ":" + toString(lineNumber) + ": invalid scene day '" + day + "' (expected any, workday or festival)";
				ok = false;
				break;
			}
			continue;
		}
		if (line.compare(0, 7, "window;") == 0)
		{
			if (!splitFields(line, 3, fields))
			{
				error = file + ":" + toString(lineNumber) + ": expected window;HH:MM;HH:MM";
				ok = false;
				break;
			}
			uint16 start = 0;
			uint16 end = 0;
			if (!parseClock(trim(fields[1]), start) || !parseClock(trim(fields[2]), end))
			{
				error = file + ":" + toString(lineNumber) + ": expected window;HH:MM;HH:MM (00:00..23:59)";
				ok = false;
				break;
			}
			if (start >= end)
			{
				error = file + ":" + toString(lineNumber) + ": scene window start must be before its end";
				ok = false;
				break;
			}
			def->WindowStart = start;
			def->WindowEnd = end;
			continue;
		}
		if (line.compare(0, 6, "crowd;") == 0)
		{
			if (!splitFields(line, 3, fields))
			{
				error = file + ":" + toString(lineNumber) + ": expected crowd;<radius>;<capacity>";
				ok = false;
				break;
			}
			uint64 radius = 0;
			uint64 capacity = 0;
			if (!parseUInt(trim(fields[1]), radius) || radius == 0 || radius > (uint64)KAI_SCENE_MAX_CROWD_RADIUS)
			{
				error = file + ":" + toString(lineNumber) + ": crowd radius must be 1.." + toString(KAI_SCENE_MAX_CROWD_RADIUS);
				ok = false;
				break;
			}
			if (!parseUInt(trim(fields[2]), capacity) || capacity == 0 || capacity > (uint64)KAI_SCENE_MAX_CROWD_CAPACITY)
			{
				error = file + ":" + toString(lineNumber) + ": crowd capacity must be 1.." + toString(KAI_SCENE_MAX_CROWD_CAPACITY);
				ok = false;
				break;
			}
			def->CrowdRadius = (uint32)radius;
			def->CrowdCapacity = (uint32)capacity;
			continue;
		}
		if (line.compare(0, 4, "npc;") == 0)
		{
			if (!splitFields(line, 2, fields))
			{
				error = file + ":" + toString(lineNumber) + ": expected npc;<alias>";
				ok = false;
				break;
			}
			uint64 alias = 0;
			if (!parseUInt(fields[1], alias))
			{
				error = file + ":" + toString(lineNumber) + ": alias must be a number";
				ok = false;
				break;
			}
			if (def->Participants.size() >= KAI_SCENE_MAX_PARTICIPANTS)
			{
				error = file + ":" + toString(lineNumber) + ": more than " + toString((uint32)KAI_SCENE_MAX_PARTICIPANTS) + " participants";
				ok = false;
				break;
			}
			def->Participants.push_back((uint32)alias);
			continue;
		}
		if (line.compare(0, 6, "emote;") == 0)
		{
			if (!splitFields(line, 2, fields))
			{
				error = file + ":" + toString(lineNumber) + ": expected emote;<name>";
				ok = false;
				break;
			}
			const std::string emote = trim(fields[1]);
			if (emote.empty())
			{
				error = file + ":" + toString(lineNumber) + ": empty emote name";
				ok = false;
				break;
			}
			if (!KAI_EMOTE::isValidEmote(emote))
			{
				error = file + ":" + toString(lineNumber) + ": unknown animation emote '" + emote + "'";
				ok = false;
				break;
			}
			pendingEmote = emote;
			pendingEmoteLine = lineNumber;
			continue;
		}
		if (line.compare(0, 4, "say;") == 0)
		{
			if (!splitFields(line, 2, fields))
			{
				error = file + ":" + toString(lineNumber) + ": expected say;<text>";
				ok = false;
				break;
			}
			if (fields[1].empty())
			{
				error = file + ":" + toString(lineNumber) + ": empty say text";
				ok = false;
				break;
			}
			if (def->Lines.size() >= KAI_SCENE_MAX_LINES)
			{
				error = file + ":" + toString(lineNumber) + ": more than " + toString((uint32)KAI_SCENE_MAX_LINES) + " lines";
				ok = false;
				break;
			}
			def->Lines.push_back(fields[1]);
			def->Emotes.push_back(pendingEmote);
			pendingEmote.clear();
			continue;
		}
		error = file + ":" + toString(lineNumber) + ": unknown directive";
		ok = false;
		break;
	}
	if (ok && !pendingEmote.empty())
	{
		error = file + ":" + toString(pendingEmoteLine) + ": emote '" + pendingEmote + "' without following say";
		ok = false;
	}
	if (!ok)
	{
		scenes.clear();
		return false;
	}
	for (size_t i = 0; i < defs.size(); ++i)
	{
		if (defs[i].Participants.size() < KAI_SCENE_MIN_PARTICIPANTS)
		{
			error = file + ": scene '" + defs[i].Name + "' needs at least " + toString((uint32)KAI_SCENE_MIN_PARTICIPANTS) + " npc lines";
			scenes.clear();
			return false;
		}
		if (defs[i].Points.size() != defs[i].Participants.size() || defs[i].PointNames.size() != defs[i].Points.size())
		{
			error = file + ": scene '" + defs[i].Name + "' needs one point per npc";
			scenes.clear();
			return false;
		}
		if (defs[i].Lines.size() < KAI_SCENE_MIN_LINES)
		{
			error = file + ": scene '" + defs[i].Name + "' needs at least " + toString((uint32)KAI_SCENE_MIN_LINES) + " say lines";
			scenes.clear();
			return false;
		}
		scenes.push_back(defs[i]);
	}
	return true;
}

bool sceneAllowedAt(const SKaiSceneDef &def, uint64 nowTick)
{
	const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
	const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
	if (!KAI_SCHEDULE::dayMaskMatches(def.DayMask, dayType))
		return false;
	const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
	return minute >= def.WindowStart && minute < def.WindowEnd;
}

uint32 CKaiScenes::addScene(const SKaiSceneDef &def)
{
	_Defs.push_back(def);
	return (uint32)_Defs.size();
}

uint64 CKaiScenes::sceneEndTick(const SActive &active) const
{
	return active.StartTick + (uint64)_Defs[active.SceneId - 1].Lines.size() * KAI_SCENE_BEAT_TICKS;
}

void CKaiScenes::stampPairs(const SKaiSceneDef &def, uint64 nowTick)
{
	for (size_t i = 0; i < def.Participants.size(); ++i)
	{
		for (size_t j = i + 1; j < def.Participants.size(); ++j)
		{
			uint32 a = def.Participants[i];
			uint32 b = def.Participants[j];
			if (a > b)
				std::swap(a, b);
			_PairCooldowns[std::make_pair(a, b)] = nowTick + def.CooldownTicks;
		}
	}
}

bool CKaiScenes::pairsCoolingDown(const SKaiSceneDef &def, uint64 nowTick) const
{
	for (size_t i = 0; i < def.Participants.size(); ++i)
	{
		for (size_t j = i + 1; j < def.Participants.size(); ++j)
		{
			uint32 a = def.Participants[i];
			uint32 b = def.Participants[j];
			if (a > b)
				std::swap(a, b);
			std::map<std::pair<uint32, uint32>, uint64>::const_iterator it = _PairCooldowns.find(std::make_pair(a, b));
			if (it != _PairCooldowns.end() && nowTick < it->second)
				return true;
		}
	}
	return false;
}

bool CKaiScenes::pairCoolingDown(uint32 aliasA, uint32 aliasB, uint64 nowTick) const
{
	uint32 a = aliasA;
	uint32 b = aliasB;
	if (a > b)
		std::swap(a, b);
	std::map<std::pair<uint32, uint32>, uint64>::const_iterator it = _PairCooldowns.find(std::make_pair(a, b));
	return it != _PairCooldowns.end() && nowTick < it->second;
}

bool CKaiScenes::startScene(uint32 sceneId, uint32 cellId, KAI_FREEPOINT::CKaiFreepoints *spots, uint64 nowTick, SceneCallback callback)
{
	if (sceneId == 0 || sceneId > (uint32)_Defs.size() || _Active.find(sceneId) != _Active.end())
		return false;
	const SKaiSceneDef &def = _Defs[sceneId - 1];
	if (pairsCoolingDown(def, nowTick))
		return false;
	if (spots != NULL)
	{
		const uint32 leaseTicks = (uint32)def.Lines.size() * KAI_SCENE_BEAT_TICKS + KAI_SCENE_LEASE_MARGIN_TICKS;
		size_t claimed = 0;
		std::vector<bool> fresh;
		for (size_t i = 0; i < def.Participants.size(); ++i)
		{
			const KAI_FREEPOINT::EKaiClaimResult result = spots->claim(cellId, pointSpotId(def, i), def.Participants[i], nowTick, leaseTicks);
			// A participant already holding its point (routine slot) renews
			// the lease instead of taking it; both count as held for the scene.
			if (result != KAI_FREEPOINT::KAI_CLAIM_OK && result != KAI_FREEPOINT::KAI_CLAIM_RENEWED)
			{
				// Roll back the claims made for this start without grace;
				// leases the participant already held stay untouched.
				for (size_t r = 0; r < claimed; ++r)
				{
					if (fresh[r])
						spots->release(cellId, pointSpotId(def, r), def.Participants[r], nowTick, 0);
				}
				return false;
			}
			fresh.push_back(result == KAI_FREEPOINT::KAI_CLAIM_OK);
			++claimed;
		}
	}
	stampPairs(def, nowTick);
	SActive active;
	active.SceneId = sceneId;
	active.StartTick = nowTick;
	active.BeatIndex = 0;
	active.NextBeatTick = nowTick;
	_Active[sceneId] = active;
	if (callback != NULL)
	{
		for (size_t i = 0; i < def.Participants.size(); ++i)
		{
			SKaiSceneBeat event;
			event.Kind = KAI_SCENE_TRAVEL;
			event.SceneId = sceneId;
			event.Speaker = def.Participants[i];
			event.Facing = 0;
			event.Waypoint = def.Points[i];
			event.PointName = i < def.PointNames.size() ? def.PointNames[i] : std::string();
			event.BeatIndex = 0;
			event.Line.clear();
			event.Emote.clear();
			callback(event);
		}
	}
	return true;
}

bool CKaiScenes::isActive(uint32 sceneId) const
{
	return _Active.find(sceneId) != _Active.end();
}

void CKaiScenes::update(uint64 nowTick, SceneCallback callback)
{
	std::vector<uint32> ended;
	for (std::map<uint32, SActive>::iterator it = _Active.begin(); it != _Active.end(); ++it)
	{
		const SKaiSceneDef &def = _Defs[it->second.SceneId - 1];
		while (it->second.BeatIndex < (uint8)def.Lines.size() && it->second.NextBeatTick <= nowTick)
		{
			if (callback != NULL)
			{
				const size_t pointIndex = it->second.BeatIndex % def.Points.size();
				SKaiSceneBeat event;
				event.Kind = KAI_SCENE_SAY;
				event.SceneId = it->second.SceneId;
				event.Speaker = def.Participants[it->second.BeatIndex % def.Participants.size()];
				event.Facing = def.Participants[(it->second.BeatIndex + 1) % def.Participants.size()];
				event.Waypoint = def.Points[pointIndex];
				event.PointName = pointIndex < def.PointNames.size() ? def.PointNames[pointIndex] : std::string();
				event.BeatIndex = it->second.BeatIndex;
				event.Line = def.Lines[it->second.BeatIndex];
				event.Emote = it->second.BeatIndex < def.Emotes.size() ? def.Emotes[it->second.BeatIndex] : std::string();
				callback(event);
			}
			++it->second.BeatIndex;
			it->second.NextBeatTick += KAI_SCENE_BEAT_TICKS;
		}
		if (it->second.BeatIndex >= (uint8)def.Lines.size() && nowTick >= sceneEndTick(it->second))
		{
			if (callback != NULL)
			{
				SKaiSceneBeat event;
				event.Kind = KAI_SCENE_END;
				event.SceneId = it->second.SceneId;
				event.Speaker = 0;
				event.Facing = 0;
				event.Waypoint = 0;
				event.PointName.clear();
				event.BeatIndex = 0;
				event.Line.clear();
				event.Emote.clear();
				callback(event);
			}
			ended.push_back(it->second.SceneId);
		}
	}
	for (size_t i = 0; i < ended.size(); ++i)
		_Active.erase(ended[i]);
}

void CKaiScenes::abort(uint32 sceneId, uint32 cellId, KAI_FREEPOINT::CKaiFreepoints *spots, uint64 nowTick)
{
	std::map<uint32, SActive>::iterator it = _Active.find(sceneId);
	if (it == _Active.end())
		return;
	if (spots != NULL)
	{
		const SKaiSceneDef &def = _Defs[sceneId - 1];
		for (size_t i = 0; i < def.Participants.size(); ++i)
			spots->release(cellId, pointSpotId(def, i), def.Participants[i], nowTick);
	}
	_Active.erase(it);
}

void CKaiScenes::clear()
{
	_Active.clear();
	_PairCooldowns.clear();
	_Defs.clear();
}

} // namespace KAI_SCENE

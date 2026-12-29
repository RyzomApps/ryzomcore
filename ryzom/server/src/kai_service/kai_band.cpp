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
#include "kai_band.h"

#include <cstdio>

using namespace std;
using namespace NLMISC;

namespace KAI_BAND
{

// cfg channel: read at service init; empty keeps bands off.
CVariable<string> KaiBandFiles("kai_band", "KaiBandFiles",
	"Band files for travelling groups (NPC-104), separated by ';' or ','. Empty: bands off.",
	"", 0, true);

bool enabled()
{
	return !KaiBandFiles.get().empty();
}

namespace
{

string trim(const string &line)
{
	size_t begin = 0;
	size_t end = line.size();
	while (begin < end && (line[begin] == ' ' || line[begin] == '\t' || line[begin] == '\r'))
		++begin;
	while (end > begin && (line[end - 1] == ' ' || line[end - 1] == '\t' || line[end - 1] == '\r'))
		--end;
	return line.substr(begin, end - begin);
}

// Split on ';' into trimmed parts (empty parts kept).
void splitFields(const string &line, vector<string> &fields)
{
	fields.clear();
	size_t pos = 0;
	for (;;)
	{
		const size_t next = line.find(';', pos);
		if (next == string::npos)
		{
			fields.push_back(trim(line.substr(pos)));
			return;
		}
		fields.push_back(trim(line.substr(pos, next - pos)));
		pos = next + 1;
	}
}

// Decimal field, at most `max` (uint32). '-' and empty are not a value.
bool parseUintField(const string &field, uint32 max, uint32 &out)
{
	if (field.empty() || field == "-")
		return false;
	uint32 value = 0;
	for (size_t i = 0; i < field.size(); ++i)
	{
		const char c = field[i];
		if (c < '0' || c > '9')
			return false;
		value = value * 10u + (uint32)(c - '0');
		if (value > max)
			return false;
	}
	out = value;
	return true;
}

// Name rule of the schedule layer: [A-Za-z0-9_.:-], max `maxLen` chars.
bool validBandName(const string &name, size_t maxLen)
{
	if (name.empty() || name.size() > maxLen)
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

string lineError(const string &file, uint32 lineNo, const string &message)
{
	return file + ":line " + to_string(lineNo) + ": " + message;
}

} // namespace

bool parseBand(const string &text, const string &file, SKaiBand &out, string &error)
{
	out = SKaiBand();

	// Composed texts for the existing parsers, one line per band-file line, so
	// a parser error names the line of the band file.
	string planText;
	string slotText;

	uint32 lineNo = 0;
	bool seenBand = false;
	bool seenStop = false;
	bool seenSlot = false;

	size_t pos = 0;
	while (pos < text.size())
	{
		const size_t nl = text.find('\n', pos);
		const size_t end = nl == string::npos ? text.size() : nl;
		string line = trim(text.substr(pos, end - pos));
		const size_t hash = line.find('#');
		if (hash != string::npos)
			line.erase(hash);
		line = trim(line);
		++lineNo;
		pos = end + 1;

		string planLine;
		string slotLine;

		if (!line.empty())
		{
			vector<string> fields;
			splitFields(line, fields);
			const string &kind = fields[0];

			if (kind == "band")
			{
				if (seenBand)
				{
					error = lineError(file, lineNo, "band line repeated");
					return false;
				}
				if (fields.size() != 2 || !validBandName(fields[1], KAI_BAND_MAX_NAME))
				{
					error = lineError(file, lineNo, "invalid band name (expected band ; name, [A-Za-z0-9_.:-], max " + to_string((uint32)KAI_BAND_MAX_NAME) + " chars)");
					return false;
				}
				out.Name = fields[1];
				seenBand = true;
			}
			else if (kind == "stop")
			{
				if (!seenBand)
				{
					error = lineError(file, lineNo, "stop before the band line");
					return false;
				}
				if (fields.size() != 4 && fields.size() != 5)
				{
					error = lineError(file, lineNo, "expected stop ; cell ; spot ; dwellTicks ; phraseId");
					return false;
				}
				uint32 cell = 0;
				uint32 spot = 0;
				uint32 dwell = KAI_PATROL::KAI_PATROL_DEFAULT_DWELL_TICKS;
				if (!parseUintField(fields[1], 0xFFFFFFFFu, cell))
				{
					error = lineError(file, lineNo, "invalid cell id '" + fields[1] + "'");
					return false;
				}
				if (!parseUintField(fields[2], 0xFFFFFFFFu, spot))
					spot = KAI_FREEPOINT::KAI_FREEPOINT_FREE;
				if (fields[3] != "-" && fields[3] != "")
				{
					if (!parseUintField(fields[3], KAI_PATROL::KAI_PATROL_MAX_DWELL_TICKS, dwell))
					{
						error = lineError(file, lineNo, "invalid dwellTicks '" + fields[3] + "': expected 1.." + to_string(KAI_PATROL::KAI_PATROL_MAX_DWELL_TICKS));
						return false;
					}
				}
				string phrase;
				if (fields.size() == 5 && fields[4] != "-" && fields[4] != "")
				{
					if (!validBandName(fields[4], KAI_BAND_MAX_PHRASE))
					{
						error = lineError(file, lineNo, "invalid phrase id '" + fields[4] + "' (expected [A-Za-z0-9_.:-], max " + to_string((uint32)KAI_BAND_MAX_PHRASE) + " chars)");
						return false;
					}
					phrase = fields[4];
				}
				out.StopPhrases.push_back(phrase);
				planLine = to_string(cell) + " ; " + to_string(spot) + " ; " + to_string(dwell);
				seenStop = true;
			}
			else if (kind == "slot")
			{
				if (!seenBand)
				{
					error = lineError(file, lineNo, "slot before the band line");
					return false;
				}
				if (fields.size() != 5 && fields.size() != 6)
				{
					error = lineError(file, lineNo, "expected slot ; from ; to ; activity ; waypoint ; zone");
					return false;
				}
				uint8 activity = KAI_SCHEDULE::KAI_ACT_COUNT;
				if (!KAI_SCHEDULE::activityFromName(fields[3], activity))
				{
					error = lineError(file, lineNo, "unknown activity '" + fields[3] + "'");
					return false;
				}
				if (activity != KAI_SCHEDULE::KAI_ACT_EAT && activity != KAI_SCHEDULE::KAI_ACT_SLEEP)
				{
					error = lineError(file, lineNo, "activity '" + fields[3] + "' does not park a band: only eat and sleep");
					return false;
				}
				const string waypoint = (fields.size() >= 5 && fields[4] != "" && fields[4] != "-") ? fields[4] : "-";
				const string zone = (fields.size() == 6 && fields[5] != "" && fields[5] != "-") ? fields[5] : "-";
				slotLine = fields[1] + ";" + fields[2] + ";" + fields[3] + ";" + waypoint + ";" + zone;
				seenSlot = true;
			}
			else
			{
				error = lineError(file, lineNo, "unknown line '" + kind + "': expected band, stop or slot");
				return false;
			}
		}

		planText += planLine;
		planText += "\n";
		slotText += slotLine;
		slotText += "\n";
	}

	if (!seenBand)
	{
		error = lineError(file, lineNo == 0 ? 1 : lineNo, "band file has no band line");
		return false;
	}
	if (!seenStop)
	{
		error = lineError(file, lineNo == 0 ? 1 : lineNo, "band file has no stop line");
		return false;
	}
	if (!seenSlot)
	{
		error = lineError(file, lineNo == 0 ? 1 : lineNo, "band file has no eat or sleep slot line");
		return false;
	}

	// The route is the NPC-60 patrol plan, the meal and sleep slots the NPC-40
	// routine table: validation and limits of those parsers apply unchanged.
	if (!KAI_PATROL::parsePlan(planText, file, out.Plan, error))
		return false;
	if (!KAI_SCHEDULE::parseTable(slotText, file, out.Schedule, error))
		return false;
	if (out.StopPhrases.size() != out.Plan.Points.size())
	{
		error = lineError(file, 1, "stop phrase count does not match the route stops");
		return false;
	}
	return true;
}

bool loadBandFile(const string &path, SKaiBand &out, string &error)
{
	FILE *fp = fopen(path.c_str(), "rb");
	if (fp == NULL)
	{
		error = "cannot open band file '" + path + "'";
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
		error = "read error on band file '" + path + "'";
		return false;
	}
	return parseBand(data, path, out, error);
}

bool loadBandFiles(vector<SKaiBand> &out, string &error)
{
	out.clear();
	const string list = KaiBandFiles.get();
	size_t loaded = 0;
	size_t pos = 0;
	while (pos < list.size())
	{
		const size_t sep = list.find_first_of(";,", pos);
		const size_t end = sep == string::npos ? list.size() : sep;
		const string file = trim(list.substr(pos, end - pos));
		pos = end + 1;
		if (file.empty())
			continue;
		if (loaded >= KAI_BAND_MAX_FILES)
		{
			error = "more than " + to_string((uint32)KAI_BAND_MAX_FILES) + " band files in KaiBandFiles";
			out.clear();
			return false;
		}
		SKaiBand band;
		if (!loadBandFile(file, band, error))
		{
			nlwarning("KAI bands: %s", error.c_str());
			out.clear();
			return false;
		}
		out.push_back(band);
		++loaded;
	}
	return true;
}

CKaiBands::CKaiBands()
	: _Callback(NULL)
	, _Context(NULL)
	, _Lines(0)
	, _Takeovers(0)
	, _Resumes(0)
	, _CachedMinute(0xFFFF)
	, _CachedDay(0xFFFFFFFF)
	, _CachedDayType(KAI_SCHEDULE::KAI_DAY_ANY)
{
	_Patrol.setCallback(&CKaiBands::patrolEvent, this);
}

uint32 CKaiBands::addBand(const SKaiBand *band)
{
	_Bands.push_back(band);
	_SlotCache.clear();
	return (uint32)_Bands.size();
}

void CKaiBands::clearBands()
{
	for (map<uint32, SNpc>::iterator it = _Npcs.begin(); it != _Npcs.end(); ++it)
		_Patrol.unregisterNpc(it->first);
	_Npcs.clear();
	_Bands.clear();
	_SlotCache.clear();
	_CachedMinute = 0xFFFF;
	_CachedDay = 0xFFFFFFFF;
}

const SKaiBand &CKaiBands::band(uint32 bandId) const
{
	static const SKaiBand EmptyBand = SKaiBand();
	if (bandId == 0 || bandId > (uint32)_Bands.size())
		return EmptyBand;
	return *_Bands[bandId - 1];
}

void CKaiBands::registerNpc(uint32 alias, uint32 bandId, uint64 nowTick)
{
	const SKaiBand *bd = (bandId != 0 && bandId <= (uint32)_Bands.size()) ? _Bands[bandId - 1] : NULL;
	if (bd == NULL)
	{
		nlwarning("KAI bands: unknown band id %u for npc %u", bandId, alias);
		return;
	}
	const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
	const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
	const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);

	SNpc npc;
	npc.BandId = bandId;
	npc.Offset = startStop(alias, *bd, day);
	npc.Parked = false;
	npc.SlotRow = KAI_BAND_NO_SLOT;
	npc.ParkedActivity = KAI_SCHEDULE::KAI_ACT_COUNT;
	npc.ParkedWaypoint = 0;
	npc.Phase = KAI_BAND_TRAVEL;
	npc.Plan.DwellJitterTicks = bd->Plan.DwellJitterTicks;
	npc.Plan.Points.resize(bd->Plan.Points.size());
	for (size_t i = 0; i < bd->Plan.Points.size(); ++i)
		npc.Plan.Points[i] = bd->Plan.Points[(npc.Offset + i) % bd->Plan.Points.size()];
	// Re-registering replaces the node the patrol runner points into, so drop
	// the old registration first (its marker goes into the retention grace).
	_Patrol.unregisterNpc(alias);
	_Npcs.erase(alias);
	_Npcs[alias] = npc;

	// Clock first: a restart at noon lands in the meal slot, at night in sleep.
	const SBandSlot slot = slotNow(*bd, minute, dayType);
	if (slot.HasRow)
		park(alias, _Npcs[alias], slot, nowTick, NULL);
	else
		_Patrol.registerNpc(alias, &(_Npcs[alias].Plan), nowTick);
}

void CKaiBands::unregisterNpc(uint32 alias, uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots, uint32 graceTicks)
{
	_Patrol.unregisterNpc(alias, nowTick, spots, graceTicks);
	_Npcs.erase(alias);
}

bool CKaiBands::isRegistered(uint32 alias) const
{
	return _Npcs.find(alias) != _Npcs.end();
}

uint32 CKaiBands::bandOf(uint32 alias) const
{
	const SNpc *npc = findNpc(alias);
	return npc ? npc->BandId : 0;
}

uint8 CKaiBands::phaseOf(uint32 alias) const
{
	const SNpc *npc = findNpc(alias);
	return npc ? npc->Phase : (uint8)KAI_BAND_PHASE_COUNT;
}

uint32 CKaiBands::pointOf(uint32 alias) const
{
	const SNpc *npc = findNpc(alias);
	if (npc == NULL)
		return 0;
	if (npc->Parked)
		return (uint32)npc->SlotRow;
	return bandStop(*npc, _Patrol.pointOf(alias));
}

bool CKaiBands::parked(uint32 alias) const
{
	const SNpc *npc = findNpc(alias);
	return npc != NULL && npc->Parked;
}

void CKaiBands::arrive(uint32 alias, uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots)
{
	if (parked(alias))
		return;
	_Patrol.arrive(alias, nowTick, spots);
}

void CKaiBands::interrupt(uint32 alias, uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots, uint32 graceTicks)
{
	_Patrol.interrupt(alias, nowTick, spots, graceTicks);
}

void CKaiBands::resume(uint32 alias, uint64 nowTick)
{
	if (parked(alias))
		return;
	_Patrol.resume(alias);
	(void)nowTick;
}

bool CKaiBands::update(uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots)
{
	const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
	const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
	const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);

	if (minute != _CachedMinute || day != _CachedDay || _SlotCache.size() != _Bands.size() + 1)
	{
		_SlotCache.assign(_Bands.size() + 1, SBandSlot());
		for (uint32 bandId = 1; bandId <= (uint32)_Bands.size(); ++bandId)
			_SlotCache[bandId] = slotNow(*_Bands[bandId - 1], minute, dayType);
		_CachedMinute = minute;
		_CachedDay = day;
		_CachedDayType = dayType;
	}

	bool fired = false;
	for (map<uint32, SNpc>::iterator it = _Npcs.begin(); it != _Npcs.end(); ++it)
	{
		SNpc &npc = it->second;
		const SBandSlot &slot = _SlotCache[npc.BandId];
		if (npc.Parked)
		{
			if (!slot.HasRow)
			{
				unpark(it->first, npc, nowTick);
				fired = true;
			}
			else if ((uint32)slot.RowIndex != npc.SlotRow || slot.Activity != npc.ParkedActivity || slot.Waypoint != npc.ParkedWaypoint)
			{
				// Next window of the same park (night sleep across the midnight
				// rule split): stay parked, report the new row, no rewalk.
				npc.SlotRow = (uint32)slot.RowIndex;
				npc.ParkedActivity = slot.Activity;
				npc.ParkedWaypoint = slot.Waypoint;
				++_Takeovers;
				fire(it->first, KAI_BAND_SLOT, npc.SlotRow, NULL);
				fired = true;
			}
		}
		else if (slot.HasRow)
		{
			park(it->first, npc, slot, nowTick, spots);
			fired = true;
		}
	}
	return fired || _Patrol.update(nowTick, spots);
}

void CKaiBands::patrolEvent(void *context, uint32 alias, uint32 pointIndex, uint8 phase)
{
	CKaiBands *self = static_cast<CKaiBands *>(context);
	SNpc *npc = self->findNpc(alias);
	if (npc == NULL)
		return;
	const uint32 stopIndex = self->bandStop(*npc, pointIndex);
	if (npc->Parked)
		return; // the meal or sleep slot owns the NPC; patrol transitions are suppressed
	npc->Phase = phase;
	switch (phase)
	{
	case KAI_PATROL::KAI_PATROL_TRAVEL:
		self->fire(alias, KAI_BAND_TRAVEL, stopIndex, NULL);
		break;
	case KAI_PATROL::KAI_PATROL_WAIT_SPOT:
		self->fire(alias, KAI_BAND_WAIT_SPOT, stopIndex, NULL);
		break;
	case KAI_PATROL::KAI_PATROL_PAUSE:
		self->fire(alias, KAI_BAND_PAUSE, stopIndex, NULL);
		self->sayStopLine(alias, *npc, stopIndex);
		break;
	case KAI_PATROL::KAI_PATROL_INTERRUPTED:
		self->fire(alias, KAI_BAND_INTERRUPTED, stopIndex, NULL);
		break;
	default:
		break;
	}
}

void CKaiBands::fire(uint32 alias, uint8 phase, uint32 index, const char *phraseId)
{
	if (_Callback != NULL)
		_Callback(_Context, alias, phase, index, phraseId);
}

CKaiBands::SNpc *CKaiBands::findNpc(uint32 alias)
{
	map<uint32, SNpc>::iterator it = _Npcs.find(alias);
	return it == _Npcs.end() ? NULL : &it->second;
}

const CKaiBands::SNpc *CKaiBands::findNpc(uint32 alias) const
{
	map<uint32, SNpc>::const_iterator it = _Npcs.find(alias);
	return it == _Npcs.end() ? NULL : &it->second;
}

uint32 CKaiBands::bandStop(const SNpc &npc, uint32 pointIndex) const
{
	const SKaiBand *bd = (npc.BandId != 0 && npc.BandId <= (uint32)_Bands.size()) ? _Bands[npc.BandId - 1] : NULL;
	const size_t n = bd ? bd->Plan.Points.size() : 0;
	if (n == 0)
		return 0;
	return (npc.Offset + pointIndex) % (uint32)n;
}

uint32 CKaiBands::startStop(uint32 alias, const SKaiBand &band, uint32 ryzomDay)
{
	const size_t n = band.Plan.Points.size();
	if (n == 0)
		return 0;
	return KAI_SCHEDULE::kaiDayHash(alias, ryzomDay, 0, KAI_BAND_STREAM_START_STOP) % (uint32)n;
}

CKaiBands::SBandSlot CKaiBands::slotNow(const SKaiBand &band, uint16 minuteOfDay, uint8 dayType)
{
	SBandSlot slot;
	slot.HasRow = false;
	slot.RowIndex = 0;
	slot.Activity = KAI_SCHEDULE::KAI_ACT_COUNT;
	slot.Waypoint = 0;
	size_t rowIndex = 0;
	if (!KAI_SCHEDULE::findSlotRow(band.Schedule, minuteOfDay, dayType, rowIndex))
		return slot;
	const uint8 activity = band.Schedule.Rows[rowIndex].Activity;
	if (activity != KAI_SCHEDULE::KAI_ACT_EAT && activity != KAI_SCHEDULE::KAI_ACT_SLEEP)
		return slot;
	slot.HasRow = true;
	slot.RowIndex = rowIndex;
	slot.Activity = activity;
	slot.Waypoint = band.Schedule.Rows[rowIndex].Waypoint;
	return slot;
}

void CKaiBands::park(uint32 alias, SNpc &npc, const SBandSlot &slot, uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots)
{
	// Mark parked first so the INTERRUPTED transition of the patrol runner is
	// suppressed: the slot owns the NPC, not the route.
	npc.Parked = true;
	npc.SlotRow = (uint32)slot.RowIndex;
	npc.ParkedActivity = slot.Activity;
	npc.ParkedWaypoint = slot.Waypoint;
	npc.Phase = KAI_BAND_SLOT;
	_Patrol.interrupt(alias, nowTick, spots, KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_GRACE_TICKS);
	++_Takeovers;
	fire(alias, KAI_BAND_SLOT, (uint32)slot.RowIndex, NULL);
}

void CKaiBands::unpark(uint32 alias, SNpc &npc, uint64 nowTick)
{
	npc.Parked = false;
	npc.SlotRow = KAI_BAND_NO_SLOT;
	npc.ParkedActivity = KAI_SCHEDULE::KAI_ACT_COUNT;
	npc.ParkedWaypoint = 0;
	if (_Patrol.isRegistered(alias))
	{
		if (_Patrol.phaseOf(alias) == KAI_PATROL::KAI_PATROL_INTERRUPTED)
		{
			// Resume the leg the NPC was on; the movement layer reports arrive()
			// when it is back at the stop, so a finished leg is not rewalked.
			_Patrol.resume(alias);
			++_Resumes;
		}
	}
	else
	{
		// Registered inside a slot: the route was never joined, join it now at
		// the stop the day hash gives (deterministic, same as at registration).
		_Patrol.registerNpc(alias, &(npc.Plan), nowTick);
		++_Resumes;
	}
	(void)nowTick;
}

void CKaiBands::sayStopLine(uint32 alias, SNpc &npc, uint32 bandStopIndex)
{
	const SKaiBand *bd = (npc.BandId != 0 && npc.BandId <= (uint32)_Bands.size()) ? _Bands[npc.BandId - 1] : NULL;
	if (bd == NULL || bandStopIndex >= (uint32)bd->StopPhrases.size())
		return;
	const string &phrase = bd->StopPhrases[bandStopIndex];
	if (phrase.empty() || phrase == npc.LastPhrase)
		return; // no line at this stop, or the same line twice in a row (NPC-53)
	npc.LastPhrase = phrase;
	++_Lines;
	fire(alias, KAI_BAND_LINE, bandStopIndex, phrase.c_str());
}

} // namespace KAI_BAND

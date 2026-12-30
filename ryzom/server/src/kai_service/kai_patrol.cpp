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

#include "kai_patrol.h"

#include "kai_schedule.h"

using namespace std;
using namespace NLMISC;

namespace KAI_PATROL
{

static bool parseNumber(const string &text, uint32 &value, uint32 maxValue)
{
	if (text.empty())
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
	value = (uint32)result;
	return true;
}

static string trimField(string field)
{
	size_t begin = field.find_first_not_of(" \t");
	if (begin == string::npos)
		return "";
	size_t end = field.find_last_not_of(" \t");
	return field.substr(begin, end - begin + 1);
}

static string lineError(const string &sourceName, size_t lineNumber, const string &message)
{
	if (sourceName.empty())
		return "line " + toString(lineNumber) + ": " + message;
	return sourceName + ":" + toString(lineNumber) + ": " + message;
}

bool parsePlan(const string &text, const string &sourceName, SKaiPatrolPlan &out, string &error)
{
	out = SKaiPatrolPlan();
	out.DwellJitterTicks = 0;

	size_t lineNumber = 0;
	size_t pos = 0;
	bool jitterGiven = false;
	while (pos < text.size())
	{
		++lineNumber;
		size_t lineEnd = text.find('\n', pos);
		string line = text.substr(pos, lineEnd == string::npos ? string::npos : lineEnd - pos);
		pos = lineEnd == string::npos ? text.size() : lineEnd + 1;
		if (!line.empty() && line[line.size() - 1] == '\r')
			line.erase(line.size() - 1);

		const size_t comment = line.find('#');
		if (comment != string::npos)
			line.erase(comment);
		if (trimField(line).empty())
			continue;

		vector<string> fields;
		size_t fieldPos = 0;
		while (true)
		{
			size_t sep = line.find(';', fieldPos);
			fields.push_back(trimField(line.substr(fieldPos, sep == string::npos ? string::npos : sep - fieldPos)));
			if (sep == string::npos)
				break;
			fieldPos = sep + 1;
		}

		if (fields[0] == "jitter")
		{
			if (fields.size() != 2 || jitterGiven)
			{
				error = lineError(sourceName, lineNumber, "expected one 'jitter;<ticks>' line");
				return false;
			}
			uint32 jitter;
			if (!parseNumber(fields[1], jitter, KAI_PATROL_MAX_JITTER_TICKS))
			{
				error = lineError(sourceName, lineNumber, "invalid dwell jitter '" + fields[1] + "' (0.." + toString((uint32)KAI_PATROL_MAX_JITTER_TICKS) + ")");
				return false;
			}
			out.DwellJitterTicks = (uint16)jitter;
			jitterGiven = true;
			continue;
		}

		if (fields.size() != 2 && fields.size() != 3)
		{
			error = lineError(sourceName, lineNumber, "expected 'cell;spot' or 'cell;spot;dwellTicks'");
			return false;
		}
		SKaiPatrolPoint point;
		if (!parseNumber(fields[0], point.CellId, UINT32_MAX))
		{
			error = lineError(sourceName, lineNumber, "invalid cell id '" + fields[0] + "'");
			return false;
		}
		if (!parseNumber(fields[1], point.SpotId, UINT32_MAX))
		{
			error = lineError(sourceName, lineNumber, "invalid spot id '" + fields[1] + "'");
			return false;
		}
		point.DwellTicks = KAI_PATROL_DEFAULT_DWELL_TICKS;
		if (fields.size() == 3)
		{
			if (!parseNumber(fields[2], point.DwellTicks, KAI_PATROL_MAX_DWELL_TICKS))
			{
				error = lineError(sourceName, lineNumber, "invalid dwell ticks '" + fields[2] + "' (1.." + toString(KAI_PATROL_MAX_DWELL_TICKS) + ")");
				return false;
			}
			if (point.DwellTicks == 0)
			{
				error = lineError(sourceName, lineNumber, "dwell ticks must be at least 1");
				return false;
			}
		}
		if (out.Points.size() >= KAI_PATROL_MAX_POINTS)
		{
			error = lineError(sourceName, lineNumber, "more than " + toString((uint32)KAI_PATROL_MAX_POINTS) + " points");
			return false;
		}
		out.Points.push_back(point);
	}

	if (out.Points.empty())
	{
		error = lineError(sourceName, lineNumber, "plan has no points");
		return false;
	}
	return true;
}

bool parseAssignments(const string &text, const string &sourceName,
	vector<SKaiPatrolAssignment> &out, string &error)
{
	out.clear();

	size_t lineNumber = 0;
	size_t pos = 0;
	while (pos < text.size())
	{
		++lineNumber;
		size_t lineEnd = text.find('\n', pos);
		string line = text.substr(pos, lineEnd == string::npos ? string::npos : lineEnd - pos);
		pos = lineEnd == string::npos ? text.size() : lineEnd + 1;
		if (!line.empty() && line[line.size() - 1] == '\r')
			line.erase(line.size() - 1);

		const size_t comment = line.find('#');
		if (comment != string::npos)
			line.erase(comment);
		if (trimField(line).empty())
			continue;

		vector<string> fields;
		size_t fieldPos = 0;
		while (true)
		{
			size_t sep = line.find(';', fieldPos);
			fields.push_back(trimField(line.substr(fieldPos, sep == string::npos ? string::npos : sep - fieldPos)));
			if (sep == string::npos)
				break;
			fieldPos = sep + 1;
		}
		if (fields.size() != 3)
		{
			error = lineError(sourceName, lineNumber, "expected 'group;planFile;waypoint1,waypoint2,...'");
			out.clear();
			return false;
		}
		SKaiPatrolAssignment assignment;
		assignment.Target = fields[0];
		assignment.PlanFile = fields[1];
		if (assignment.Target.empty() || assignment.PlanFile.empty())
		{
			error = lineError(sourceName, lineNumber, "group and planFile must not be empty");
			out.clear();
			return false;
		}
		size_t routePos = 0;
		while (routePos <= fields[2].size())
		{
			size_t comma = fields[2].find(',', routePos);
			string waypoint = trimField(fields[2].substr(routePos, comma == string::npos ? string::npos : comma - routePos));
			if (waypoint.empty())
			{
				error = lineError(sourceName, lineNumber, "empty waypoint in route");
				out.clear();
				return false;
			}
			if (assignment.Route.size() >= KAI_PATROL_MAX_POINTS)
			{
				error = lineError(sourceName, lineNumber, "more than " + toString((uint32)KAI_PATROL_MAX_POINTS) + " route waypoints");
				out.clear();
				return false;
			}
			assignment.Route.push_back(waypoint);
			if (comma == string::npos)
				break;
			routePos = comma + 1;
		}
		if (assignment.Route.empty())
		{
			error = lineError(sourceName, lineNumber, "route must not be empty");
			out.clear();
			return false;
		}
		for (size_t i = 0; i < out.size(); ++i)
		{
			if (out[i].Target == assignment.Target)
			{
				error = lineError(sourceName, lineNumber, "duplicate group '" + assignment.Target + "'");
				out.clear();
				return false;
			}
		}
		if (out.size() >= KAI_PATROL_MAX_POINTS * 4)
		{
			error = lineError(sourceName, lineNumber, "too many patrol assignments");
			out.clear();
			return false;
		}
		out.push_back(assignment);
	}

	if (out.empty())
	{
		error = lineError(sourceName, lineNumber, "assignment table is empty");
		return false;
	}
	return true;
}

uint32 dwellTicksFor(const SKaiPatrolPlan &plan, uint32 alias, uint32 ryzomDay, size_t pointIndex)
{
	if (pointIndex >= plan.Points.size())
		return 1;
	uint32 dwell = plan.Points[pointIndex].DwellTicks;
	if (dwell == 0)
		dwell = KAI_PATROL_DEFAULT_DWELL_TICKS;
	if (plan.DwellJitterTicks > 0)
	{
		const uint32 h = KAI_SCHEDULE::kaiDayHash(alias, ryzomDay, (uint16)pointIndex, KAI_SCHEDULE::KAI_HASH_STREAM_JITTER);
		const uint32 span = 2u * (uint32)plan.DwellJitterTicks;
		const sint32 shifted = (sint32)dwell + (sint32)(h % span) - (sint32)plan.DwellJitterTicks;
		dwell = shifted > 0 ? (uint32)shifted : 1u;
	}
	return dwell;
}

bool isPatrolDutySlot(uint8 activity, const string &slotWaypoint, const vector<string> &routeWaypoints)
{
	if (activity != KAI_SCHEDULE::KAI_ACT_WORK)
		return false;
	if (slotWaypoint.empty())
		return false;
	for (size_t i = 0; i < routeWaypoints.size(); ++i)
	{
		if (routeWaypoints[i] == slotWaypoint)
			return true;
	}
	return false;
}

double formationLateralOffset(uint32 index, uint32 count, double spacing)
{
	if (count <= 1 || index >= count)
		return 0.0;
	const double center = ((double)count - 1.0) * 0.5;
	return ((double)index - center) * spacing;
}

// ----------------------------------------------------------------------
// Runner
// ----------------------------------------------------------------------

bool CKaiPatrolRunner::SWakeLater::operator()(const SWakeEntry &a, const SWakeEntry &b) const
{
	if (a.Tick != b.Tick)
		return a.Tick > b.Tick; // earlier tick at the heap top
	return a.Alias > b.Alias;   // deterministic order on equal ticks
}

CKaiPatrolRunner::CKaiPatrolRunner()
: _NextGeneration(0)
, _Callback(NULL)
, _Context(NULL)
{
}

uint32 CKaiPatrolRunner::dayOf(uint64 nowTick) const
{
	return KAI_SCHEDULE::ryzomDayOfTick(nowTick);
}

void CKaiPatrolRunner::fire(uint32 alias, uint32 pointIndex, uint8 phase)
{
	if (_Callback)
		_Callback(_Context, alias, pointIndex, phase);
}

void CKaiPatrolRunner::arm(uint64 tick, uint32 alias, uint32 generation, bool retry)
{
	SWakeEntry entry;
	entry.Tick = tick;
	entry.Alias = alias;
	entry.Generation = generation;
	entry.Retry = retry;
	_Heap.push_back(entry);
	push_heap(_Heap.begin(), _Heap.end(), SWakeLater());
}

CKaiPatrolRunner::SNpc *CKaiPatrolRunner::findNpc(uint32 alias)
{
	std::map<uint32, SNpc>::iterator it = _Npcs.find(alias);
	return it == _Npcs.end() ? NULL : &it->second;
}

void CKaiPatrolRunner::registerNpc(uint32 alias, const SKaiPatrolPlan *plan, uint64 nowTick)
{
	SNpc npc;
	npc.Plan = plan;
	npc.Point = 0;
	npc.Phase = KAI_PATROL_TRAVEL;
	npc.Generation = ++_NextGeneration;
	if (npc.Generation == 0)
	{
		++_NextGeneration;
		npc.Generation = _NextGeneration; // 0 is reserved for "none"
	}
	npc.Holding = false;
	npc.DwellEndTick = 0;
	_Npcs[alias] = npc; // replaces an old registration; its heap entries drop by generation
	fire(alias, 0, KAI_PATROL_TRAVEL);
}

void CKaiPatrolRunner::unregisterNpc(uint32 alias, uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots, uint32 graceTicks)
{
	SNpc *npc = findNpc(alias);
	if (!npc)
		return;
	if (spots && npc->Holding)
	{
		const SKaiPatrolPoint &point = npc->Plan->Points[npc->Point];
		if (point.CellId != 0 && point.SpotId != KAI_FREEPOINT::KAI_FREEPOINT_FREE)
			spots->release(point.CellId, point.SpotId, alias, nowTick, graceTicks);
		npc->Holding = false;
	}
	_Npcs.erase(alias);
}

bool CKaiPatrolRunner::isRegistered(uint32 alias) const
{
	return _Npcs.find(alias) != _Npcs.end();
}

uint8 CKaiPatrolRunner::phaseOf(uint32 alias) const
{
	std::map<uint32, SNpc>::const_iterator it = _Npcs.find(alias);
	return it == _Npcs.end() ? KAI_PATROL_PHASE_COUNT : it->second.Phase;
}

uint32 CKaiPatrolRunner::pointOf(uint32 alias) const
{
	std::map<uint32, SNpc>::const_iterator it = _Npcs.find(alias);
	return it == _Npcs.end() ? 0 : it->second.Point;
}

void CKaiPatrolRunner::arrive(uint32 alias, uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots)
{
	SNpc *npc = findNpc(alias);
	if (!npc || npc->Phase == KAI_PATROL_PAUSE)
		return;
	const SKaiPatrolPoint &point = npc->Plan->Points[npc->Point];
	const uint32 dwell = dwellTicksFor(*npc->Plan, alias, dayOf(nowTick), npc->Point);
	npc->Holding = false;
	if (spots && point.CellId != 0 && point.SpotId != KAI_FREEPOINT::KAI_FREEPOINT_FREE)
	{
		const uint32 lease = dwell + (uint32)npc->Plan->DwellJitterTicks + KAI_PATROL_LEASE_MARGIN_TICKS;
		const KAI_FREEPOINT::EKaiClaimResult result = spots->claim(point.CellId, point.SpotId, alias, nowTick, lease, KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_GRACE_TICKS);
		if (result == KAI_FREEPOINT::KAI_CLAIM_TAKEN)
		{
			// marker held by another NPC: wait here and retry the claim
			npc->Phase = KAI_PATROL_WAIT_SPOT;
			arm(nowTick + KAI_PATROL_RETRY_TICKS, alias, npc->Generation, true);
			fire(alias, npc->Point, KAI_PATROL_WAIT_SPOT);
			return;
		}
		// OK or RENEWED (own retention grace): lease held for the dwell.
		// NO_SPOT / INVALID (spot gone from the table): pause without a lease.
		npc->Holding = result == KAI_FREEPOINT::KAI_CLAIM_OK || result == KAI_FREEPOINT::KAI_CLAIM_RENEWED;
	}
	npc->Phase = KAI_PATROL_PAUSE;
	npc->DwellEndTick = nowTick + dwell;
	arm(npc->DwellEndTick, alias, npc->Generation, false);
	fire(alias, npc->Point, KAI_PATROL_PAUSE);
}

void CKaiPatrolRunner::interrupt(uint32 alias, uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots, uint32 graceTicks)
{
	SNpc *npc = findNpc(alias);
	if (!npc)
		return;
	if (spots && npc->Holding)
	{
		const SKaiPatrolPoint &point = npc->Plan->Points[npc->Point];
		if (point.CellId != 0 && point.SpotId != KAI_FREEPOINT::KAI_FREEPOINT_FREE)
			spots->release(point.CellId, point.SpotId, alias, nowTick, graceTicks);
	}
	npc->Holding = false;
	npc->Phase = KAI_PATROL_INTERRUPTED;
	npc->DwellEndTick = 0; // pending dwell and retry entries drop on the phase check in update()
	fire(alias, npc->Point, KAI_PATROL_INTERRUPTED);
}

void CKaiPatrolRunner::resume(uint32 alias)
{
	SNpc *npc = findNpc(alias);
	if (!npc)
		return;
	npc->Phase = KAI_PATROL_TRAVEL;
	npc->Holding = false;
	fire(alias, npc->Point, KAI_PATROL_TRAVEL);
}

bool CKaiPatrolRunner::update(uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots)
{
	bool fired = false;
	while (!_Heap.empty())
	{
		const SWakeEntry entry = _Heap.front();
		if (entry.Tick > nowTick)
			break; // nothing due this tick
		pop_heap(_Heap.begin(), _Heap.end(), SWakeLater());
		_Heap.pop_back();

		SNpc *npc = findNpc(entry.Alias);
		if (!npc || npc->Generation != entry.Generation)
			continue; // unregistered or replaced: stale entry

		if (entry.Retry)
		{
			if (npc->Phase != KAI_PATROL_WAIT_SPOT)
				continue; // interrupted or resumed: no longer waiting
			const SKaiPatrolPoint &point = npc->Plan->Points[npc->Point];
			const uint32 dwell = dwellTicksFor(*npc->Plan, entry.Alias, dayOf(nowTick), npc->Point);
			const uint32 lease = dwell + (uint32)npc->Plan->DwellJitterTicks + KAI_PATROL_LEASE_MARGIN_TICKS;
			const KAI_FREEPOINT::EKaiClaimResult result = spots
				? spots->claim(point.CellId, point.SpotId, entry.Alias, nowTick, lease, KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_GRACE_TICKS)
				: KAI_FREEPOINT::KAI_CLAIM_NO_SPOT;
			if (result == KAI_FREEPOINT::KAI_CLAIM_TAKEN)
			{
				arm(nowTick + KAI_PATROL_RETRY_TICKS, entry.Alias, npc->Generation, true);
				continue;
			}
			// OK or RENEWED (own grace): lease held; NO_SPOT: pause without lease.
			npc->Holding = result == KAI_FREEPOINT::KAI_CLAIM_OK || result == KAI_FREEPOINT::KAI_CLAIM_RENEWED;
			npc->Phase = KAI_PATROL_PAUSE;
			npc->DwellEndTick = nowTick + dwell;
			arm(npc->DwellEndTick, entry.Alias, npc->Generation, false);
			fire(entry.Alias, npc->Point, KAI_PATROL_PAUSE);
			fired = true;
		}
		else
		{
			if (npc->Phase != KAI_PATROL_PAUSE || npc->DwellEndTick > nowTick)
				continue; // interrupted or replaced: stale dwell entry
			if (spots && npc->Holding)
			{
				const SKaiPatrolPoint &point = npc->Plan->Points[npc->Point];
				if (point.CellId != 0 && point.SpotId != KAI_FREEPOINT::KAI_FREEPOINT_FREE)
					spots->release(point.CellId, point.SpotId, entry.Alias, nowTick, KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_GRACE_TICKS);
			}
			npc->Holding = false;
			npc->Point = (npc->Point + 1u) % (uint32)npc->Plan->Points.size();
			npc->Phase = KAI_PATROL_TRAVEL;
			fire(entry.Alias, npc->Point, KAI_PATROL_TRAVEL);
			fired = true;
		}
	}
	return fired;
}

} // namespace KAI_PATROL

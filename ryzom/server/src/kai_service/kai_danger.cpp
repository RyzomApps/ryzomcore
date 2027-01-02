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

#include "kai_danger.h"

using namespace std;

namespace KAI_DANGER
{

static string trimField(string field)
{
	size_t begin = field.find_first_not_of(" \t\r");
	if (begin == string::npos)
		return "";
	size_t end = field.find_last_not_of(" \t\r");
	return field.substr(begin, end - begin + 1);
}

static string lineError(const string &sourceName, size_t lineNumber, const string &message)
{
	if (sourceName.empty())
		return "line " + NLMISC::toString(lineNumber) + ": " + message;
	return sourceName + ":" + NLMISC::toString(lineNumber) + ": " + message;
}

// ------------------------------------------------------------------
// CKaiRefugeTable
// ------------------------------------------------------------------

bool CKaiRefugeTable::fromMatches(const SRefugeRow &row, const string &fromWaypoint) const
{
	return row.FromAny || row.From == fromWaypoint;
}

bool CKaiRefugeTable::findRefuge(const string &fromWaypoint, const string &zone, string &refuge) const
{
	// exact-zone rows first, then any-zone rows; inside one kind the first
	// matching row in table order wins
	for (uint32 pass = 0; pass < 2; ++pass)
	{
		const bool anyZonePass = (pass == 1);
		for (size_t i = 0; i < _Rows.size(); ++i)
		{
			const SRefugeRow &row = _Rows[i];
			if (row.ZoneAny != anyZonePass)
				continue;
			if (!anyZonePass && row.Zone != zone)
				continue;
			if (!fromMatches(row, fromWaypoint))
				continue;
			refuge = row.Refuge;
			return true;
		}
	}
	return false;
}

void CKaiRefugeTable::collectRefugeNames(vector<string> &out) const
{
	for (size_t i = 0; i < _Rows.size(); ++i)
	{
		const string &name = _Rows[i].Refuge;
		if (name.empty())
			continue;
		bool seen = false;
		for (size_t j = 0; j < out.size(); ++j)
		{
			if (out[j] == name)
			{
				seen = true;
				break;
			}
		}
		if (!seen)
			out.push_back(name);
	}
}

bool parseRefugeTable(const string &text, const string &sourceName, CKaiRefugeTable &out, string &error)
{
	out = CKaiRefugeTable();

	struct SKey
	{
		string From;
		string Zone;
	};
	vector<SKey> keys;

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

		if (out.rowCount() >= KAI_DANGER_MAX_REFUGE_ROWS)
		{
			error = lineError(sourceName, lineNumber,
				"too many refuge rows (max " + NLMISC::toString(KAI_DANGER_MAX_REFUGE_ROWS) + ")");
			out = CKaiRefugeTable();
			return false;
		}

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
			error = lineError(sourceName, lineNumber, "expected 3 fields: from ; refuge ; zone");
			out = CKaiRefugeTable();
			return false;
		}

		SRefugeRow row;
		if (fields[0] == "*")
			row.From = "*";
		else
		{
			row.From = fields[0];
			if (!KAI_SCHEDULE::validFlagName(row.From))
			{
				error = lineError(sourceName, lineNumber, "invalid from waypoint name '" + row.From + "'");
				out = CKaiRefugeTable();
				return false;
			}
		}
		row.FromAny = (fields[0] == "*");

		row.Refuge = fields[1];
		if (row.Refuge == "*")
		{
			error = lineError(sourceName, lineNumber, "'*' is only allowed as the from name");
			out = CKaiRefugeTable();
			return false;
		}
		if (!KAI_SCHEDULE::validFlagName(row.Refuge))
		{
			error = lineError(sourceName, lineNumber, "invalid refuge waypoint name '" + row.Refuge + "'");
			out = CKaiRefugeTable();
			return false;
		}

		if (fields[2] == "-")
		{
			row.ZoneAny = true;
		}
		else
		{
			row.Zone = fields[2];
			if (!KAI_SCHEDULE::validFlagName(row.Zone))
			{
				error = lineError(sourceName, lineNumber, "invalid zone name '" + row.Zone + "'");
				out = CKaiRefugeTable();
				return false;
			}
		}

		for (size_t i = 0; i < keys.size(); ++i)
		{
			if (keys[i].From == row.From && keys[i].Zone == row.Zone)
			{
				error = lineError(sourceName, lineNumber,
					"duplicate refuge mapping (" + row.From + ", " + (row.ZoneAny ? "-" : row.Zone) + ")");
				out = CKaiRefugeTable();
				return false;
			}
		}
		SKey key;
		key.From = row.From;
		key.Zone = row.Zone;
		keys.push_back(key);

		out._Rows.push_back(row);
	}

	return true;
}

// ------------------------------------------------------------------
// clampFleeTarget
// ------------------------------------------------------------------

void clampFleeTarget(double fromX, double fromY, double refugeX, double refugeY,
	double maxMetres, double &targetX, double &targetY)
{
	if (maxMetres <= 0.0)
	{
		targetX = refugeX;
		targetY = refugeY;
		return;
	}
	const double dx = refugeX - fromX;
	const double dy = refugeY - fromY;
	const double dist = sqrt(dx * dx + dy * dy);
	if (dist <= maxMetres || dist < 1e-9)
	{
		targetX = refugeX;
		targetY = refugeY;
		return;
	}
	const double scale = maxMetres / dist;
	targetX = fromX + dx * scale;
	targetY = fromY + dy * scale;
}

// ------------------------------------------------------------------
// chooseNextRefuge (NPC-247)
// ------------------------------------------------------------------

bool chooseNextRefuge(double npcX, double npcY, double threatX, double threatY,
	double maxMetres, double minGainMetres, const string &currentRefuge,
	const vector<SRefugeCandidate> &candidates, string &chosenName, double &targetX, double &targetY)
{
	if (minGainMetres < 0.0)
		minGainMetres = 0.0;
	// The baseline is the current refuge when it is one of the candidates,
	// otherwise the NPC position. This catches a threat that reaches the
	// refuge before the NPC arrives as well as one that follows the NPC.
	double currentDist = sqrt((npcX - threatX) * (npcX - threatX) + (npcY - threatY) * (npcY - threatY));
	for (size_t i = 0; i < candidates.size(); ++i)
	{
		const SRefugeCandidate &candidate = candidates[i];
		if (candidate.Name != currentRefuge)
			continue;
		double ctx = 0.0, cty = 0.0;
		clampFleeTarget(npcX, npcY, candidate.X, candidate.Y, maxMetres, ctx, cty);
		currentDist = sqrt((ctx - threatX) * (ctx - threatX) + (cty - threatY) * (cty - threatY));
		break;
	}
	bool found = false;
	double bestDist = 0.0;
	for (size_t i = 0; i < candidates.size(); ++i)
	{
		const SRefugeCandidate &candidate = candidates[i];
		if (candidate.Name.empty() || candidate.Name == currentRefuge)
			continue;
		double tx = 0.0, ty = 0.0;
		clampFleeTarget(npcX, npcY, candidate.X, candidate.Y, maxMetres, tx, ty);
		const double dist = sqrt((tx - threatX) * (tx - threatX) + (ty - threatY) * (ty - threatY));
		if (dist <= currentDist + minGainMetres)
			continue;
		if (!found || dist > bestDist)
		{
			found = true;
			bestDist = dist;
			chosenName = candidate.Name;
			targetX = tx;
			targetY = ty;
		}
	}
	return found;
}

// ------------------------------------------------------------------
// shouldReactToOngoingFight (NPC-246)
// ------------------------------------------------------------------

bool shouldReactToOngoingFight(bool activeFight, bool inDanger, bool viewer,
	bool busy, double dx, double dy, double radius)
{
	if (!activeFight || inDanger || viewer || busy || radius <= 0.0)
		return false;
	return dx * dx + dy * dy <= radius * radius;
}

// ------------------------------------------------------------------
// CKaiDangerResponses
// ------------------------------------------------------------------

CKaiDangerResponses::CKaiDangerResponses()
	: _Table(NULL)
{
}

bool CKaiDangerResponses::isCivilianRole(KAI_ROLES::EKaiRole role)
{
	// guards, givers and trainers stay where they are (guards have their
	// own fight handling, NPC-64)
	return role == KAI_ROLES::KAI_ROLE_NPC || role == KAI_ROLES::KAI_ROLE_MERCHANT;
}

void CKaiDangerResponses::slotPlace(const KAI_SCHEDULE::CKaiRoutineController &controller,
	string &waypoint, string &zone)
{
	waypoint.clear();
	zone.clear();
	if (!controller.schedule() || !controller.hasSlot() || controller.slot().Row == NULL)
		return;
	const KAI_SCHEDULE::SKaiSchedule &table = *controller.schedule();
	if (controller.slot().Row->Waypoint != 0)
		waypoint = table.waypointName(controller.slot().Row->Waypoint);
	if (controller.slot().Row->Zone != 0)
		zone = table.zoneName(controller.slot().Row->Zone);
}

void CKaiDangerResponses::registerNpc(uint32 alias, KAI_SCHEDULE::CKaiRoutineController *controller, KAI_ROLES::EKaiRole role)
{
	SDangerNpc &npc = _Npcs[alias];
	// re-registering a known alias keeps nothing of the old danger state
	npc.Controller = controller;
	npc.Role = role;
	npc.Viewer = false;
	npc.State = KAI_DANGER_CALM;
	npc.Refuge.clear();
	npc.Hops = 0;
	npc.NextRerouteTick = 0;
}

void CKaiDangerResponses::unregisterNpc(uint32 alias)
{
	_Npcs.erase(alias);
}

bool CKaiDangerResponses::isRegistered(uint32 alias) const
{
	return _Npcs.find(alias) != _Npcs.end();
}

void CKaiDangerResponses::setAttractionViewer(uint32 alias, bool viewing)
{
	map<uint32, SDangerNpc>::iterator it = _Npcs.find(alias);
	if (it == _Npcs.end())
		return;
	it->second.Viewer = viewing;
}

bool CKaiDangerResponses::isAttractionViewer(uint32 alias) const
{
	map<uint32, SDangerNpc>::const_iterator it = _Npcs.find(alias);
	return it != _Npcs.end() && it->second.Viewer;
}

bool CKaiDangerResponses::inDanger(uint32 alias) const
{
	return dangerState(alias) != KAI_DANGER_CALM;
}

EDangerState CKaiDangerResponses::dangerState(uint32 alias) const
{
	map<uint32, SDangerNpc>::const_iterator it = _Npcs.find(alias);
	return it == _Npcs.end() ? KAI_DANGER_CALM : it->second.State;
}

const string &CKaiDangerResponses::refugeOf(uint32 alias) const
{
	map<uint32, SDangerNpc>::const_iterator it = _Npcs.find(alias);
	if (it == _Npcs.end() || it->second.State == KAI_DANGER_CALM)
		return _EmptyRefuge;
	return it->second.Refuge;
}

KAI_SCHEDULE::CKaiRoutineController::EEvent CKaiDangerResponses::fightBegin(uint32 alias, uint64 nowTick)
{
	map<uint32, SDangerNpc>::iterator it = _Npcs.find(alias);
	if (it == _Npcs.end())
		return KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE;
	SDangerNpc &npc = it->second;
	if (!isCivilianRole(npc.Role) || npc.Viewer || npc.State != KAI_DANGER_CALM)
		return KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE;

	// pick the refuge from the place the NPC is standing in, before the
	// interrupt clears the slot
	string fromWaypoint, zone;
	slotPlace(*npc.Controller, fromWaypoint, zone);
	npc.Refuge.clear();
	if (_Table != NULL)
		_Table->findRefuge(fromWaypoint, zone, npc.Refuge); // "" when no row matches

	const KAI_SCHEDULE::CKaiRoutineController::EEvent event = npc.Controller->interrupt(nowTick);
	if (event == KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE)
	{
		npc.Refuge.clear();
		return event;
	}
	npc.State = KAI_DANGER_FLEEING;
	npc.Hops = 0;
	npc.NextRerouteTick = 0;
	return event;
}

void CKaiDangerResponses::arrival(uint32 alias, uint64)
{
	map<uint32, SDangerNpc>::iterator it = _Npcs.find(alias);
	if (it == _Npcs.end() || it->second.State != KAI_DANGER_FLEEING)
		return;
	it->second.State = KAI_DANGER_COWERING;
}

KAI_SCHEDULE::CKaiRoutineController::EEvent CKaiDangerResponses::fightEnd(uint32 alias, uint16 minuteOfDay, uint8 dayType, uint64 nowTick)
{
	map<uint32, SDangerNpc>::iterator it = _Npcs.find(alias);
	if (it == _Npcs.end() || it->second.State == KAI_DANGER_CALM)
		return KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE;
	SDangerNpc &npc = it->second;

	npc.State = KAI_DANGER_CALM;
	npc.Refuge.clear();
	npc.Hops = 0;
	npc.NextRerouteTick = 0;
	// resume the slot valid at the release minute (NPC-43 resume rules);
	// resuming into a gap is nothing for this module (kai_danger.h)
	const KAI_SCHEDULE::CKaiRoutineController::EEvent event =
		npc.Controller->resume(minuteOfDay, dayType, nowTick);
	if (event == KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_RESUMED && !npc.Controller->hasSlot())
		return KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE;
	return event;
}

KAI_SCHEDULE::CKaiRoutineController::EEvent CKaiDangerResponses::onBoundary(uint32 alias, uint16 minuteOfDay, uint8 dayType, uint64 nowTick)
{
	map<uint32, SDangerNpc>::iterator it = _Npcs.find(alias);
	if (it == _Npcs.end())
		return KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE;
	if (it->second.State != KAI_DANGER_CALM)
		return KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE;
	return it->second.Controller->onBoundary(minuteOfDay, dayType, nowTick);
}

KAI_SCHEDULE::CKaiRoutineController::EEvent CKaiDangerResponses::despawn(uint32 alias, uint64 nowTick)
{
	map<uint32, SDangerNpc>::iterator it = _Npcs.find(alias);
	if (it == _Npcs.end())
		return KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE;
	SDangerNpc &npc = it->second;
	npc.State = KAI_DANGER_CALM;
	npc.Refuge.clear();
	npc.Hops = 0;
	npc.NextRerouteTick = 0;
	return npc.Controller->stop(nowTick);
}

bool CKaiDangerResponses::canReroute(uint32 alias, uint32 maxHops, uint64 nowTick) const
{
	map<uint32, SDangerNpc>::const_iterator it = _Npcs.find(alias);
	if (it == _Npcs.end())
		return false;
	const SDangerNpc &npc = it->second;
	if (npc.State != KAI_DANGER_FLEEING && npc.State != KAI_DANGER_COWERING)
		return false;
	if (npc.Hops >= maxHops)
		return false;
	return nowTick >= npc.NextRerouteTick;
}

bool CKaiDangerResponses::reroute(uint32 alias, const string &newRefuge, uint32 maxHops,
	uint64 nowTick, uint64 cooldownTicks)
{
	map<uint32, SDangerNpc>::iterator it = _Npcs.find(alias);
	if (it == _Npcs.end())
		return false;
	SDangerNpc &npc = it->second;
	if (npc.State != KAI_DANGER_FLEEING && npc.State != KAI_DANGER_COWERING)
		return false;
	if (npc.Hops >= maxHops)
		return false;
	if (nowTick < npc.NextRerouteTick)
		return false;
	if (newRefuge.empty() || newRefuge == npc.Refuge)
		return false;
	npc.Refuge = newRefuge;
	npc.State = KAI_DANGER_FLEEING;
	++npc.Hops;
	npc.NextRerouteTick = nowTick + cooldownTicks;
	return true;
}

void CKaiDangerResponses::deferReroute(uint32 alias, uint64 nowTick, uint64 cooldownTicks)
{
	map<uint32, SDangerNpc>::iterator it = _Npcs.find(alias);
	if (it == _Npcs.end())
		return;
	if (it->second.State != KAI_DANGER_FLEEING && it->second.State != KAI_DANGER_COWERING)
		return;
	it->second.NextRerouteTick = nowTick + cooldownTicks;
}

uint32 CKaiDangerResponses::hopCount(uint32 alias) const
{
	map<uint32, SDangerNpc>::const_iterator it = _Npcs.find(alias);
	return it == _Npcs.end() ? 0 : it->second.Hops;
}

} // namespace KAI_DANGER

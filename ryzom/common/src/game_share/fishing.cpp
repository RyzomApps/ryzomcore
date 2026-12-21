// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  Ryzom Core contributors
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
#include "fishing.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace FISHING {
CFishingSession::CFishingSession()
{
	reset();
}

void CFishingSession::reset()
{
	_Phase = PhaseNone;
	_Outcome = OutcomeNone;
	_StartCycle = 0;
	_BiteCycle = 0;
	_WindowEndCycle = 0;
	_EndCycle = 0;
	_BiteWillCome = true;
	_FishStamina = 0;
	_InitialStamina = 0;
	_LineHealth = 0;
	_PullsDone = 0;
	_PullWindowEndCycle = 0;
	_FightRestCycle = 0;
}

bool CFishingSession::begin(const SConfig &config, NLMISC::TGameCycle now, sint32 biteDelay, bool biteWillCome)
{
	if (isActive())
		return false;
	if (biteDelay < 0)
		return false;

	_Config = config;
	_Phase = PhaseWaiting;
	_Outcome = OutcomeNone;
	_StartCycle = now;
	_BiteCycle = now + (NLMISC::TGameCycle)biteDelay;
	_WindowEndCycle = 0;
	_BiteWillCome = biteWillCome;

	// The session must at least outlive the bite window and its slack.
	const NLMISC::TGameCycle needed = (NLMISC::TGameCycle)biteDelay + _Config.StrikeWindow + _Config.StrikeSlack + 1;
	_EndCycle = now + std::max(_Config.MaxDuration, needed);
	return true;
}

bool CFishingSession::isStrikeAccepted(NLMISC::TGameCycle now) const
{
	return _Phase == PhaseBite && now >= _BiteCycle && now <= _WindowEndCycle + _Config.StrikeSlack;
}

SEvent CFishingSession::update(NLMISC::TGameCycle now)
{
	if (_Phase == PhaseWaiting)
	{
		if (now >= _BiteCycle)
		{
			if (!_BiteWillCome)
			{
				// The roll said no fish takes the bait: the cast ends at the rolled bite cycle.
				_Phase = PhaseDone;
				_Outcome = OutcomeNoBite;
				return SEvent(EventOutcome, OutcomeNoBite);
			}
			_Phase = PhaseBite;
			// The window opens at the absolute bite cycle, not at the tick that noticed it.
			_WindowEndCycle = _BiteCycle + _Config.StrikeWindow;
			return SEvent(EventBiteStarted);
		}
	}
	else if (_Phase == PhaseBite)
	{
		if (now > _WindowEndCycle + _Config.StrikeSlack)
		{
			_Phase = PhaseDone;
			_Outcome = OutcomeSpooked;
			return SEvent(EventOutcome, OutcomeSpooked);
		}
	}
	else if (_Phase == PhaseDrill)
	{
		if (_PullWindowEndCycle != 0)
		{
			// The fish is pulling and the player did not answer in time.
			if (now > _PullWindowEndCycle + _Config.FightSlack)
				return crackLine(now, EventOutcome);
		}
		else if (now >= _FightRestCycle)
		{
			// The fish starts the next pull.
			_PullWindowEndCycle = now + _Config.FightWindow;
			return SEvent(EventDrillPullStarted);
		}
	}

	if (isActive() && now > _EndCycle)
	{
		_Phase = PhaseDone;
		_Outcome = OutcomeExpired;
		return SEvent(EventOutcome, OutcomeExpired);
	}

	return SEvent();
}

SEvent CFishingSession::onAction(EAction action, NLMISC::TGameCycle now)
{
	if (action != ActionStrike || !isActive())
		return SEvent();

	if (_Phase == PhaseDrill)
		return onDrillClick(now);

	if (_Phase == PhaseWaiting)
	{
		if (!_BiteWillCome)
		{
			// No fish took the bait: striking early cannot spook anything, and it does not
			// end the cast either. The session closes at the rolled bite cycle.
			return SEvent();
		}
		// Too early, before the bite: the fish is spooked.
		_Phase = PhaseDone;
		_Outcome = OutcomeSpooked;
		return SEvent(EventStrikeResult, OutcomeSpooked);
	}

	if (isStrikeAccepted(now))
	{
		if (_Config.FightPulls > 0)
			return enterDrill(now);

		_Phase = PhaseDone;
		_Outcome = OutcomeLanded;
		return SEvent(EventStrikeResult, OutcomeLanded);
	}

	_Phase = PhaseDone;
	_Outcome = OutcomeSpooked;
	return SEvent(EventStrikeResult, OutcomeSpooked);
}

SEvent CFishingSession::enterDrill(NLMISC::TGameCycle now)
{
	_Phase = PhaseDrill;
	_Outcome = OutcomeNone;
	_FishStamina = _Config.FightPulls;
	_InitialStamina = _Config.FightPulls;
	_LineHealth = _Config.FightMaxMissed;
	_PullsDone = 0;
	_FightRestCycle = 0;
	// The fish is hooked and starts pulling at once.
	_PullWindowEndCycle = now + _Config.FightWindow;

	// The fight must fit into the session: reserve a full pull budget on top of the hard limit.
	const NLMISC::TGameCycle needed = (NLMISC::TGameCycle)_Config.FightPulls * (_Config.FightWindow + _Config.FightSlack + _Config.FightRestDelay) + 1;
	_EndCycle = std::max(_EndCycle, now + needed);
	return SEvent(EventDrillPullStarted);
}

SEvent CFishingSession::onDrillClick(NLMISC::TGameCycle now)
{
	if (_PullWindowEndCycle != 0 && now <= _PullWindowEndCycle + _Config.FightSlack)
	{
		// The pull was answered: the fish tires by one stamina step.
		++_PullsDone;
		--_FishStamina;
		_PullWindowEndCycle = 0;
		if (_FishStamina <= 0)
		{
			_Phase = PhaseDone;
			_Outcome = OutcomeLanded;
			return SEvent(EventStrikeResult, OutcomeLanded);
		}
		_FightRestCycle = now + _Config.FightRestDelay;
		return SEvent();
	}

	// Clicked while the fish was not pulling: that cracks the line.
	return crackLine(now, EventStrikeResult);
}

SEvent CFishingSession::crackLine(NLMISC::TGameCycle now, EEvent eventType)
{
	--_LineHealth;
	_PullWindowEndCycle = 0;
	if (_LineHealth < 0)
	{
		_Phase = PhaseDone;
		_Outcome = OutcomeLost;
		return SEvent(eventType, OutcomeLost);
	}
	// The fish had a moment of quiet and takes back some strength, never past its starting stamina.
	_FishStamina = std::min(_FishStamina + _Config.FightRecovery, _InitialStamina);
	_FightRestCycle = now + _Config.FightRestDelay;
	return SEvent(EventDrillLineStrain);
}

void CFishingSession::abort()
{
	if (!isActive())
		return;

	_Phase = PhaseDone;
	_Outcome = OutcomeAborted;
}

/*
 * Extract the factor of one 'key:factor' entry. Returns false when the list holds no such entry
 * (a bare 'key' without a ':' is not an entry, a 'key:' without a factor is one and means 1.0).
 */
static bool findModifierFactor(const std::string &list, const std::string &key, float &factor)
{
	// The config keys are matched case-insensitively: "Winter" and "winter" behave the same.
	std::string want = key;
	std::transform(want.begin(), want.end(), want.begin(), [](unsigned char c) { return (char)std::tolower(c); });

	std::istringstream entries(list);
	std::string entry;
	while (std::getline(entries, entry, ';'))
	{
		const std::string::size_type sep = entry.find(':');
		if (sep == std::string::npos)
			continue; // not a 'key:factor' entry

		std::string name = entry.substr(0, sep);
		const std::string::size_type first = name.find_first_not_of(" \t");
		const std::string::size_type last = name.find_last_not_of(" \t");
		if (first == std::string::npos)
			continue;
		name = name.substr(first, last - first + 1);
		std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		if (name != want)
			continue;

		const std::string value = entry.substr(sep + 1);
		if (value.find_first_not_of(" \t") == std::string::npos)
		{
			factor = 1.0f; // 'key:' without a factor: no modifier
			return true;
		}
		factor = std::max((float)std::atof(value.c_str()), 0.0f);
		return true;
	}
	return false;
}

float lookupModifierFactor(const std::string &list, const std::string &key)
{
	float factor = 1.0f;
	findModifierFactor(list, key, factor);
	return factor;
}

float lookupSheetModifierFactor(const std::string &list, const std::string &sheetName, uint32 sheetId)
{
	if (list.empty())
		return 1.0f;

	float factor = 1.0f;
	// The numeric id is the unambiguous spelling, so it wins over the two name spellings.
	if (findModifierFactor(list, std::to_string(sheetId), factor))
		return factor;
	if (findModifierFactor(list, sheetName, factor))
		return factor;
	const std::string::size_type dot = sheetName.rfind('.');
	if (dot != std::string::npos && findModifierFactor(list, sheetName.substr(0, dot), factor))
		return factor;
	return 1.0f;
}

uint16 capCatchQuality(sint32 quality, uint16 rodQuality)
{
	sint32 capped = std::min(std::max(quality, (sint32)1), (sint32)250);
	if (rodQuality > 0)
		capped = std::min(capped, (sint32)std::min(rodQuality, (uint16)250));
	return (uint16)capped;
}

float baitQualityFactor(uint16 baitQuality, float bonus)
{
	if (bonus <= 0.0f || baitQuality == 0)
		return 1.0f;
	const float clampedQuality = (float)std::min(baitQuality, (uint16)250);
	return 1.0f + bonus * (clampedQuality / 250.0f);
}

bool mpFamilyAllowed(const std::string &allowlist, uint32 familyId)
{
	// RM_FAMILY::Unknown is 0 and no allowlist entry can name it: fail closed.
	if (familyId == 0)
		return false;

	std::istringstream entries(allowlist);
	std::string entry;
	while (std::getline(entries, entry, ';'))
	{
		const std::string::size_type first = entry.find_first_not_of(" \t");
		if (first == std::string::npos)
			continue;
		const std::string::size_type last = entry.find_last_not_of(" \t");
		const std::string item = entry.substr(first, last - first + 1);

		// 'from' or 'from-to'; anything else (a name, a sign, a one-sided range) is skipped.
		const std::string::size_type dash = item.find('-');
		std::string fromText = item;
		std::string toText = item;
		if (dash != std::string::npos)
		{
			fromText = item.substr(0, dash);
			toText = item.substr(dash + 1);
			if (toText.empty() || toText.find_first_not_of("0123456789") != std::string::npos)
				continue; // a range needs both ends
		}
		if (fromText.empty() || fromText.find_first_not_of("0123456789") != std::string::npos)
			continue;

		const uint32 from = (uint32)std::strtoul(fromText.c_str(), nullptr, 10);
		const uint32 to = (uint32)std::strtoul(toText.c_str(), nullptr, 10);
		if (familyId >= from && familyId <= to)
			return true;
	}
	return false;
}

namespace {
// Strict decimal field readers: a field must hold one number and nothing else.
bool parseSpotDouble(const std::string &text, double &value)
{
	std::istringstream in(text);
	in >> value;
	if (in.fail())
		return false;
	std::string trailing;
	return !(in >> trailing);
}

bool parseSpotSInt64(const std::string &text, sint64 &value)
{
	std::istringstream in(text);
	in >> value;
	if (in.fail())
		return false;
	std::string trailing;
	return !(in >> trailing);
}
}

bool parseSpotDef(const std::string &visualSheet, const std::string &lootTable, double x, double y, const std::string &radiusText, const std::string &stockText, const std::string &respawnText, SSpotDef &spot, std::string &error)
{
	if (visualSheet.empty())
	{
		error = "spot has no visual sheet";
		return false;
	}
	if (lootTable.empty())
	{
		error = "spot has no loot table";
		return false;
	}

	double radius = 0.0;
	sint64 stock = 0, respawnSeconds = 0;
	if (!parseSpotDouble(radiusText, radius) || !parseSpotSInt64(stockText, stock) || !parseSpotSInt64(respawnText, respawnSeconds))
	{
		error = "malformed spot field (radius, stock and respawn_seconds must be numbers)";
		return false;
	}

	// 'nan' and 'inf' parse as numbers; neither can ever be a position or a radius.
	if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(radius))
	{
		error = "spot has a non-finite number";
		return false;
	}
	// The mirror stores positions in millimetres; a coordinate near the map border is a data error.
	if (std::fabs(x) > 100000.0 || std::fabs(y) > 100000.0)
	{
		error = "spot coordinates out of range (max 100000 m)";
		return false;
	}
	if (stock < 0)
	{
		error = "spot stock is negative";
		return false;
	}
	if (respawnSeconds < 0)
	{
		error = "spot respawn_seconds is negative";
		return false;
	}

	// Soft bounds clamp instead of refusing: 604800 s * 10 still fits in a TGameCycle.
	if (radius <= 0.0)
		radius = 2.0;
	else if (radius > 100.0)
		radius = 100.0;
	if (stock > 0xffff)
		stock = 0xffff;
	if (respawnSeconds > 604800)
		respawnSeconds = 604800;

	spot.VisualSheet = visualSheet;
	spot.X = (float)x;
	spot.Y = (float)y;
	spot.Radius = (float)radius;
	spot.Stock = (uint16)stock;
	spot.RespawnSeconds = (uint32)respawnSeconds;
	spot.LootTable = lootTable;
	return true;
}
}

/* End of fishing.cpp */

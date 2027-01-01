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

#include "kai_guard_assist.h"

#include <algorithm>

namespace KAI_GUARD_ASSIST
{

SSelection selectAssistants(const std::map<uint32, SCandidate> &candidates,
	uint32 maxResponders, uint32 minOnPost)
{
	SSelection selection;
	selection.Candidates = (uint32)candidates.size();
	selection.OnPost = selection.Candidates;
	if (candidates.empty() || maxResponders == 0)
		return selection;

	std::vector<SCandidate> ordered;
	ordered.reserve(candidates.size());
	for (std::map<uint32, SCandidate>::const_iterator it = candidates.begin();
		it != candidates.end(); ++it)
		ordered.push_back(it->second);
	std::sort(ordered.begin(), ordered.end(), [](const SCandidate &a, const SCandidate &b)
	{
		if (a.Distance != b.Distance)
			return a.Distance < b.Distance;
		return a.Alias < b.Alias;
	});

	// A fight never pulls more guards than the post row can spare.
	const uint32 spare = selection.Candidates > minOnPost ? selection.Candidates - minOnPost : 0;
	const uint32 count = std::min(maxResponders, spare);
	for (uint32 i = 0; i < count; ++i)
	{
		selection.Responders.push_back(ordered[i]);
		if (ordered[i].PatrolEligible)
			selection.PatrolAssistants.push_back(ordered[i].Alias);
	}
	selection.OnPost = selection.Candidates - (uint32)selection.Responders.size();
	return selection;
}

uint32 resolveAggressor(const SEvidence &evidence, uint64 nowTick,
	uint64 combatMaxAgeTicks, uint64 memoryMaxAgeTicks, EAggressorSource &sourceOut)
{
	sourceOut = KAI_AGGRESSOR_NONE;

	// A group never reads its own rows as its aggressor.
	auto owned = [&evidence](uint32 row)
	{
		return std::find(evidence.OwnPlayerIds.begin(), evidence.OwnPlayerIds.end(), row)
			!= evidence.OwnPlayerIds.end();
	};

	if (evidence.AggroPlayerId != 0 && !owned(evidence.AggroPlayerId))
	{
		sourceOut = KAI_AGGRESSOR_AGGRO_ROW;
		return evidence.AggroPlayerId;
	}
	if (evidence.CombatPlayerId != 0 && !owned(evidence.CombatPlayerId)
		&& evidence.CombatTick <= nowTick && nowTick - evidence.CombatTick <= combatMaxAgeTicks)
	{
		sourceOut = KAI_AGGRESSOR_COMBAT_RECORD;
		return evidence.CombatPlayerId;
	}
	if (evidence.MemoryPlayerId != 0 && !owned(evidence.MemoryPlayerId)
		&& evidence.MemoryTick <= nowTick && nowTick - evidence.MemoryTick <= memoryMaxAgeTicks)
	{
		sourceOut = KAI_AGGRESSOR_TARGET_MEMORY;
		return evidence.MemoryPlayerId;
	}
	return 0;
}

uint32 attackerRowForAssistant(uint32 attackerRow, uint32 assistantOwnRow, uint32 victimOwnRow)
{
	if (attackerRow == 0 || attackerRow == assistantOwnRow || attackerRow == victimOwnRow)
		return 0;
	return attackerRow;
}

bool keepAssistantEntry(bool assistantFighting, bool hasAttackerRow)
{
	return assistantFighting || hasAttackerRow;
}

bool allowAssistantDispatch(bool alreadyDispatched, uint32 dispatchedSourceAlias,
	uint32 newSourceAlias)
{
	return !alreadyDispatched || dispatchedSourceAlias != newSourceAlias;
}

bool isFriendlyTownActivity(uint32 activityType)
{
	switch (activityType)
	{
	case AITYPES::ACTIVITY_NORMAL:
	case AITYPES::ACTIVITY_GUARD:
	case AITYPES::ACTIVITY_ESCORTED:
	case AITYPES::ACTIVITY_GUARD_ESCORTED:
		return true;
	default:
		return false;
	}
}

EGuardTarget guardTargetForPlayerTargeter(const STargeterFacts &facts)
{
	// A player targeter is none of the guard's business, and a guard
	// colleague fights its own fight (the guard assist recruits it).
	if (facts.IsPlayer || facts.GuardColleague)
		return KAI_GUARD_TARGET_NONE;
	// A friendly town NPC that fights a player is defended whatever the
	// sheet factions say, and so is an NPC of the guard's own faction.
	if (facts.TownNpc || (facts.FactionKnown && facts.SameFaction))
		return KAI_GUARD_TARGET_PLAYER;
	// Every other targeter is a threat to the player: the guard defends the
	// player as long as the player's fame allows it.
	if (facts.PlayerWorthHelp)
		return KAI_GUARD_TARGET_TARGETER;
	return KAI_GUARD_TARGET_NONE;
}

bool guardMayArmOnAttacker(const SAttackerFacts &facts)
{
	// Players and creatures are guard targets.
	if (facts.IsPlayer || facts.IsCreature)
		return true;
	// An NPC is a target only when it is no friendly town NPC.
	if (facts.IsNpc)
		return !facts.TownNpc;
	return false;
}

}

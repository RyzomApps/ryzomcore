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

#include "kai_reaction.h"

namespace KAI_REACTION
{

void CKaiReactions::registerNpc(uint32 alias)
{
	SNpc npc;
	npc.LastHelpTick = 0;
	_Npcs[alias] = npc;
}

void CKaiReactions::unregisterNpc(uint32 alias)
{
	_Npcs.erase(alias);
}

bool CKaiReactions::isRegistered(uint32 alias) const
{
	return _Npcs.find(alias) != _Npcs.end();
}

uint8 CKaiReactions::fameBand(sint32 fame, bool factionMatched)
{
	uint8 band = 1;
	if (fame < KAI_FAME_HOSTILE)
		band = 0;
	else if (fame >= KAI_FAME_FRIENDLY)
		band = 2;
	if (factionMatched)
		band += 3;
	return band;
}

SKaiReaction CKaiReactions::gate(uint32 alias, EReactionKind kind, uint64 playerId, uint64 nowTick)
{
	SKaiReaction reaction;
	reaction.Kind = KAI_REACT_NONE;
	reaction.Alias = alias;
	reaction.PlayerId = playerId;
	reaction.LineIndex = 0;
	std::map<uint32, SNpc>::iterator it = _Npcs.find(alias);
	if (it == _Npcs.end())
		return reaction;
	const std::pair<uint8, uint64> key((uint8)kind, playerId);
	std::map<std::pair<uint8, uint64>, uint64>::const_iterator cd = it->second.PlayerCooldowns.find(key);
	if (cd != it->second.PlayerCooldowns.end() && nowTick < cd->second + KAI_REACTION_COOLDOWN_TICKS)
		return reaction;
	it->second.PlayerCooldowns[key] = nowTick;
	// AUDIT-155: a pair entry outlives its cooldown as dead weight until the
	// NPC is unregistered. Above the cap the expired ones are dropped; the
	// live cooldowns of the current window stay, so no gate decision changes.
	if (it->second.PlayerCooldowns.size() > KAI_REACTION_PLAYER_COOLDOWN_MAX)
		pruneExpiredCooldowns(it->second, nowTick);
	reaction.Kind = kind;
	return reaction;
}

void CKaiReactions::pruneExpiredCooldowns(SNpc &npc, uint64 nowTick)
{
	for (std::map<std::pair<uint8, uint64>, uint64>::iterator cd = npc.PlayerCooldowns.begin();
		cd != npc.PlayerCooldowns.end(); )
	{
		if (cd->second + KAI_REACTION_COOLDOWN_TICKS <= nowTick)
			cd = npc.PlayerCooldowns.erase(cd);
		else
			++cd;
	}
}

SKaiReaction CKaiReactions::greet(uint32 alias, uint64 playerId, sint32 fame, bool factionMatched, uint64 nowTick)
{
	SKaiReaction reaction = gate(alias, KAI_REACT_GREET, playerId, nowTick);
	if (reaction.Kind == KAI_REACT_NONE)
		return reaction;
	reaction.LineIndex = fameBand(fame, factionMatched);
	return reaction;
}

SKaiReaction CKaiReactions::playerTarget(uint32 alias, uint64 playerId, uint64 nowTick)
{
	return gate(alias, KAI_REACT_TARGET, playerId, nowTick);
}

SKaiReaction CKaiReactions::playerFollow(uint32 alias, uint64 playerId, uint64 nowTick)
{
	return gate(alias, KAI_REACT_FOLLOW, playerId, nowTick);
}

SKaiReaction CKaiReactions::zoneEnter(uint32 alias, uint64 playerId, uint64 nowTick)
{
	return gate(alias, KAI_REACT_ZONE_ENTER, playerId, nowTick);
}

bool CKaiReactions::callForHelp(uint32 alias, const std::vector<uint32> &neighbours, std::vector<uint32> &out, uint64 nowTick)
{
	std::map<uint32, SNpc>::iterator it = _Npcs.find(alias);
	if (it == _Npcs.end())
		return false;
	if (nowTick < it->second.LastHelpTick + KAI_CALL_FOR_HELP_COOLDOWN_TICKS)
		return false;
	it->second.LastHelpTick = nowTick;
	out.clear();
	for (size_t i = 0; i < neighbours.size(); ++i)
	{
		if (neighbours[i] == alias)
			continue;
		bool dup = false;
		for (size_t j = 0; j < out.size(); ++j)
		{
			if (out[j] == neighbours[i])
			{
				dup = true;
				break;
			}
		}
		if (!dup)
			out.push_back(neighbours[i]);
	}
	return true;
}

} // namespace KAI_REACTION

// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2027  bierdosenhalter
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

#include "kai_gaze_pick.h"

namespace KAI_GAZE_PICK
{

bool chanceHits(uint32 roll, uint32 chancePercent)
{
	if (chancePercent == 0)
		return false;
	if (chancePercent >= 100)
		return true;
	return roll < chancePercent;
}

bool isAnimalCreatureSheet(bool sheetValid, bool forceDisplayCreatureName, bool faunaTypeSet)
{
	return sheetValid && (forceDisplayCreatureName || faunaTypeSet);
}

namespace
{
	/// The nearest pickable candidate, or NULL.
	const SGazeCandidate *nearest(const std::vector<SGazeCandidate> &candidates)
	{
		const SGazeCandidate *best = NULL;
		for (size_t i = 0; i < candidates.size(); ++i)
		{
			if (candidates[i].Entity == NULL)
				continue;
			if (best == NULL || candidates[i].Distance < best->Distance)
				best = &candidates[i];
		}
		return best;
	}
}

CAIEntityPhysical *pickTarget(const std::vector<SGazeCandidate> &players,
	const std::vector<SGazeCandidate> &npcs, const SGazePolicy &policy,
	uint32 playerRoll, uint32 npcRoll)
{
	if (policy.CoolingDown)
		return NULL;
	const SGazeCandidate *player = nearest(players);
	const SGazeCandidate *npc = nearest(npcs);
	if (player != NULL && chanceHits(playerRoll, policy.PlayerChancePercent))
		return player->Entity;
	// The player roll missed (or no player is in range): an NPC may win. The
	// glance ends after its bounded hold, so two NPCs do not lock onto each
	// other continuously (NPC-240).
	if (npc == NULL || !chanceHits(npcRoll, policy.NpcChancePercent))
		return NULL;
	return npc->Entity;
}

} // namespace KAI_GAZE_PICK

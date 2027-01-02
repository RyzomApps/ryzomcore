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

#ifndef KAI_GAZE_PICK_H
#define KAI_GAZE_PICK_H

#include "nel/misc/types_nl.h"

#include <vector>

class CAIEntityPhysical;

/*
 * KAI gaze target pick (NPC-239, NPC-240, NPC-251)
 * ===============================================
 *
 * The pure part of the ambient gaze scan of kai_gaze.cpp: given the reachable
 * players and NPCs of one scan and the chance rolls of one acquire, decide
 * what the NPC looks at. Entity pointers are only carried and returned, never
 * dereferenced, so the unit test passes fake pointers and needs no engine
 * service.
 *
 * Rules:
 *   - While the NPC is cooling down (the reacquire cooldown after the last
 *     glance ended) nothing is acquired at all.
 *   - A player is looked at when the player chance roll hits. The nearest
 *     in-range player wins.
 *   - When the player roll misses (or no player is in range), the NPC roll is
 *     checked: a nearby NPC can win (NPC-240). Rolls are independent.
 *   - Nothing is picked when both rolls miss: walking past a row of standing
 *     NPCs does not turn every head (NPC-239, NPC-240).
 *   - A chance of 0 never hits, 100 always hits. Rolls are 0..99.
 */

namespace KAI_GAZE_PICK
{
	/// One reachable candidate of a gaze scan. Distance is in metres and
	/// already inside the configured radius; Entity may be NULL and is then
	/// not pickable.
	struct SGazeCandidate
	{
		CAIEntityPhysical *Entity;
		double Distance;
	};

	/// Tunables of one acquire.
	struct SGazePolicy
	{
		/// Percent chance that a nearby player is looked at (0..100).
		uint32 PlayerChancePercent;
		/// Percent chance that a nearby NPC is looked at (0..100).
		uint32 NpcChancePercent;
		/// True while the reacquire cooldown of this NPC is still running.
		bool CoolingDown;

		SGazePolicy()
			: PlayerChancePercent(0)
			, NpcChancePercent(0)
			, CoolingDown(false)
		{
		}
	};

	/// True when roll < chancePercent. 0 never hits, 100 always hits.
	bool chanceHits(uint32 roll, uint32 chancePercent);

	/// True when the creature sheet of a bot marks it as an animal: fauna that
	/// stands as an NPC bot (mektoub packers and mounts in the villages) sets
	/// "3d data.ForceDisplayCreatureName" or a fauna Basics.type (Herbivore,
	/// Predator, Plant) in its sheet; homin NPC sheets never do. The sheet is
	/// the classification, not a bot alias list (NPC-251).
	bool isAnimalCreatureSheet(bool sheetValid, bool forceDisplayCreatureName, bool faunaTypeSet);

	/// Pick the gaze target of one acquire, or NULL when the NPC looks at
	/// nothing this time.
	CAIEntityPhysical *pickTarget(const std::vector<SGazeCandidate> &players,
		const std::vector<SGazeCandidate> &npcs, const SGazePolicy &policy,
		uint32 playerRoll, uint32 npcRoll);
}

#endif // KAI_GAZE_PICK_H

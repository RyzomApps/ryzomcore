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

// NPC-239: the player gaze is an occasional glance, not a standing rule. The
// picker must hold the cooldown, roll the chance per acquire and pick the
// nearest candidate; a missed roll must pick nothing at all.
// NPC-240: an NPC glance can win when the player roll misses.
// NPC-251: fauna sheets classify animal bots; homin NPC sheets do not.

#include "stdpch.h"
#include "kai_gaze_pick.h"

#include <gtest/gtest.h>

using namespace KAI_GAZE_PICK;

namespace
{
	// The picker never dereferences an entity, so a fake pointer identifies a
	// candidate without an engine service.
	CAIEntityPhysical *fake(uintptr_t id)
	{
		return (CAIEntityPhysical*)id;
	}

	SGazeCandidate candidate(CAIEntityPhysical *entity, double distance)
	{
		SGazeCandidate c;
		c.Entity = entity;
		c.Distance = distance;
		return c;
	}

	SGazePolicy policy(uint32 playerChance, uint32 npcChance, bool coolingDown)
	{
		SGazePolicy p;
		p.PlayerChancePercent = playerChance;
		p.NpcChancePercent = npcChance;
		p.CoolingDown = coolingDown;
		return p;
	}
}

TEST(KaiGazePick, ChanceRollBounds)
{
	// 0 never hits, 100 always hits, a chance of p hits rolls 0..p-1.
	ASSERT_FALSE(chanceHits(0, 0));
	ASSERT_FALSE(chanceHits(99, 0));
	ASSERT_TRUE(chanceHits(0, 100));
	ASSERT_TRUE(chanceHits(99, 100));
	ASSERT_TRUE(chanceHits(9, 10));
	ASSERT_FALSE(chanceHits(10, 10));
}

TEST(KaiGazePick, CooldownSuppressesAcquire)
{
	std::vector<SGazeCandidate> players;
	players.push_back(candidate(fake(1), 2.0));
	std::vector<SGazeCandidate> npcs;
	npcs.push_back(candidate(fake(2), 3.0));
	// Even a chance of 100 acquires nothing while the NPC cools down.
	ASSERT_EQ(pickTarget(players, npcs, policy(100, 100, true), 0, 0), (CAIEntityPhysical*)NULL);
}

TEST(KaiGazePick, PlayerGlanceHappensOnlyOnTheRoll)
{
	std::vector<SGazeCandidate> players;
	players.push_back(candidate(fake(1), 2.0));
	std::vector<SGazeCandidate> npcs;
	npcs.push_back(candidate(fake(2), 3.0));
	// The roll below the chance looks at the player.
	ASSERT_EQ(pickTarget(players, npcs, policy(10, 100, false), 9, 0), fake(1));
	// A roll at or above the chance does not look at the player. With the NPC
	// roll missed too it looks at nothing at all.
	ASSERT_EQ(pickTarget(players, npcs, policy(10, 0, false), 10, 0), (CAIEntityPhysical*)NULL);
	ASSERT_EQ(pickTarget(players, npcs, policy(0, 0, false), 0, 0), (CAIEntityPhysical*)NULL);
}

TEST(KaiGazePick, NearestPlayerWins)
{
	std::vector<SGazeCandidate> players;
	players.push_back(candidate(fake(1), 5.5));
	players.push_back(candidate(fake(2), 2.5));
	players.push_back(candidate(fake(3), 4.0));
	std::vector<SGazeCandidate> npcs;
	ASSERT_EQ(pickTarget(players, npcs, policy(10, 100, false), 0, 0), fake(2));
}

TEST(KaiGazePick, NpcGlanceWinsWhenPlayerRollMisses)
{
	std::vector<SGazeCandidate> players;
	players.push_back(candidate(fake(1), 2.0));
	std::vector<SGazeCandidate> npcs;
	npcs.push_back(candidate(fake(4), 4.0));
	npcs.push_back(candidate(fake(5), 1.5));
	// A player is in range but the player roll misses: the nearest NPC wins.
	ASSERT_EQ(pickTarget(players, npcs, policy(10, 6, false), 50, 5), fake(5));
	// An NPC chance of 0 keeps the NPC looking at nothing.
	ASSERT_EQ(pickTarget(players, npcs, policy(10, 0, false), 50, 0), (CAIEntityPhysical*)NULL);
	// The NPC roll obeys the chance bounds like the player roll.
	ASSERT_EQ(pickTarget(players, npcs, policy(10, 6, false), 50, 6), (CAIEntityPhysical*)NULL);
	// No player in range: the NPC glance works the same way.
	std::vector<SGazeCandidate> noPlayers;
	ASSERT_EQ(pickTarget(noPlayers, npcs, policy(10, 6, false), 0, 5), fake(5));
	// A candidate without an entity is not pickable.
	std::vector<SGazeCandidate> broken;
	broken.push_back(candidate(NULL, 1.0));
	ASSERT_EQ(pickTarget(noPlayers, broken, policy(10, 100, false), 0, 0), (CAIEntityPhysical*)NULL);
}

TEST(KaiGazePick, AnimalClassificationBySheetMarker)
{
	// Mektoub mount sheet (chilb2): "3d data.ForceDisplayCreatureName" set.
	ASSERT_TRUE(isAnimalCreatureSheet(true, true, false));
	// Fauna sheet with a Basics.type (Herbivore, Predator, Plant) but no
	// display flag: still an animal.
	ASSERT_TRUE(isAnimalCreatureSheet(true, false, true));
	// Homin NPC sheet (fyfa2, fyros_guard_f_f, merchant sheets): no marker.
	ASSERT_FALSE(isAnimalCreatureSheet(true, false, false));
	// A bot without a creature sheet (object bots) is not an animal.
	ASSERT_FALSE(isAnimalCreatureSheet(false, true, true));
}

TEST(KaiGazePick, AnimalGlanceRare)
{
	std::vector<SGazeCandidate> players;
	players.push_back(candidate(fake(1), 2.0));
	std::vector<SGazeCandidate> npcs;
	npcs.push_back(candidate(fake(2), 3.0));
	// The animal chance is very low: only rolls below it glance.
	ASSERT_EQ(pickTarget(players, npcs, policy(2, 2, false), 1, 0), fake(1));
	ASSERT_EQ(pickTarget(players, npcs, policy(2, 2, false), 2, 1), (CAIEntityPhysical*)NULL);
	// Animals cool down much longer than NPCs; the picker itself just holds
	// the cooldown flag (kai_gaze.cpp computes the deadline from
	// KaiGazeAnimalCooldownSeconds).
	ASSERT_EQ(pickTarget(players, npcs, policy(100, 100, true), 0, 0), (CAIEntityPhysical*)NULL);
}

// Covered animal bots (NPC-251 static check): data/kai_dyron.primitive holds
// exactly eight NPC bots with a fauna sheet - four mektoub mounts (sheet
// chilb2: mektoub_a_1..4, aliases 15151302, 19903950, 16809704, 21888447) and
// four mektoub packers (sheet chjfb2: mektoub_b_1..4, aliases 21888446,
// 15151303, 19903951, 19903952). The remaining npc_bot sheets there are homin
// NPC sheets (fyfa*, fyha*, fyfc*, fyhc*, mafa*, maha*, fyros_guard_*,
// cuthroat_*) or object sheets (object_*) and keep the NPC gaze behaviour.

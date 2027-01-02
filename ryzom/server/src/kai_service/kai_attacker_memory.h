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

#ifndef KAI_ATTACKER_MEMORY_H
#define KAI_ATTACKER_MEMORY_H

#include "nel/misc/types_nl.h"

/*
 * KAI attacker memory decisions (NPC-248)
 * =======================================
 *
 * A player who attacks an NPC and then steps into water (or behind a wall the
 * bot has no path around) stopped being an attacker at that moment: the fight
 * helper forgot the aggro, the lost-aggro message reached EGS, and the witness
 * memory of the fight was softened to a neutral mark in the same tick. Both
 * halves are wrong for a broken-off chase: the player is still the attacker, he
 * is just unreachable for a while.
 *
 * The helpers here are the decisions of the feature, plain arithmetic so the unit
 * test links without the KAI runtime:
 *
 *   attackerMemoryAction() and attackerReachableAgain() drive one attacker held in
 *     the aggro owner's retention queue (CBotAggroOwner, ai_aggro.cpp): hold the
 *     memory while he stays unreachable, put the aggro entry back as soon as he can
 *     be fought again, end the memory as a real lost aggro when its deadline passes,
 *     and drop it silently when the attacker left the mirror. The retention time is
 *     AggroAttackerMemorySeconds.
 *
 *   noKillSofteningDue() gates the no-kill witness softening (kai_script_runtime.cpp):
 *     the regret waits KaiWitnessNoKillSofteningSeconds and is postponed while the
 *     same player is fighting that group again, so an attacker who breaks off by
 *     entering the water stays hostile for that long instead of going neutral the
 *     moment the fight ends. noKillSofteningStale() drops a pending regret that is
 *     older than it can still mean anything.
 *
 * 1 Ryzom tick is 0.1 s (CTimeInterface::gameCycle()), so the seconds-to-ticks
 *   conversion lives here too and both halves count the same clock.
 */

namespace KAI_ATTACKER_MEMORY
{
	// Ticks of the Ryzom clock in one second.
	const uint32 KAI_ATTACKER_MEMORY_TICKS_PER_SECOND = 10;

	// A retained attacker the bot has no path to is only tried again after he moved
	// that many meters. Retrying the path search while he stands behind the same
	// obstacle would make the bot run into the wall once per tick.
	const float KAI_ATTACKER_MEMORY_NO_PATH_MOVE_M = 5.f;

	/// Retention or cooldown time in Ryzom ticks; 0 stays 0 (feature off).
	inline uint32 attackerMemoryTicks(uint32 seconds)
	{
		return seconds * KAI_ATTACKER_MEMORY_TICKS_PER_SECOND;
	}

	enum EKaiAttackerMemoryAction : uint8
	{
		HoldAttacker = 0,	// attacker still unreachable: keep the memory
		RestoreAttacker,	// attacker reachable again: put the aggro entry back
		ExpireAttacker,		// memory deadline over: end it as a lost aggro
		DropAttacker,		// attacker gone from the mirror: nothing to remember
	};

	/// Can the bot fight that retained attacker again? He must be out of the water
	/// (the fight helper gives up on targets in water), a valid aggro target at all
	/// (the leash test of CBotAggroOwner::isNewAggroValid and isAggroable), and, when
	/// the bot lost him because no path led to him, far enough from the place where
	/// the bot last saw him to make a new path search worth it.
	inline bool attackerReachableAgain(bool inWater, bool noPath, float movedMeters, bool validAggroTarget)
	{
		if (inWater || !validAggroTarget)
			return false;
		return !noPath || movedMeters >= KAI_ATTACKER_MEMORY_NO_PATH_MOVE_M;
	}

	/// Decision for one retained attacker on one tick. The deadline bounds the memory
	/// even while the attacker stays unreachable: that end is the attacker timeout,
	/// not the instant forget the water edge used to mean.
	inline EKaiAttackerMemoryAction attackerMemoryAction(bool attackerExists, bool reachableAgain, bool memoryExpired)
	{
		if (!attackerExists)
			return DropAttacker;
		if (reachableAgain)
			return RestoreAttacker;
		return memoryExpired ? ExpireAttacker : HoldAttacker;
	}

	/// Gate of the delayed no-kill softening of one witness episode: due when the
	/// apply tick is reached and that player is not fighting that group again.
	inline bool noKillSofteningDue(bool episodeActive, uint64 applyTick, uint64 nowTick)
	{
		if (episodeActive)
			return false;
		return nowTick >= applyTick;
	}

	/// A pending regret must not outlive its usefulness: an episode older than the
	/// memory it belongs to is dropped instead of applied.
	inline bool noKillSofteningStale(uint64 episodeTick, uint64 nowTick, uint64 maxAgeTicks)
	{
		return episodeTick + maxAgeTicks < nowTick;
	}

} // namespace KAI_ATTACKER_MEMORY

#endif // KAI_ATTACKER_MEMORY_H

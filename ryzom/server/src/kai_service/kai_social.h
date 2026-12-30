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

#ifndef KAI_SOCIAL_H
#define KAI_SOCIAL_H

#include "nel/misc/types_nl.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

class CSpawnBot;
class CSpawnBotNpc;

/*
 * KAI passive social greeting (NPC-132)
 * =====================================
 *
 * Free, standing KAI NPCs greet a player who comes into range with one
 * animation from KAI_EMOTE::GREET. The decision is edge-triggered per
 * (instance, group, player): a greeting only fires when the player enters
 * range and the per-pair cooldown has expired. Staying in range never repeats
 * the greeting; leaving and re-entering does after the cooldown.
 *
 * The pure tracker and the selection helpers live in this header so the unit
 * test target links without the AI service. The runtime part (vision scan,
 * emote send, witness hostile gate) is in kai_social.cpp and is updated from
 * CSpawnBotNpc::update next to KAI_GAZE::updateNpc, independently of the gaze
 * CVar.
 *
 * The tracker state is grouped per (instance, group) and the runtime runs its
 * bookkeeping (drain of the pending greets, tracker prune) once per game tick,
 * not once per bot: the cost of the hook is what one NPC sees (NPC-141).
 *
 * CVars (group "kai"):
 *   KaiSocialEmotes             master switch (default off)
 *   KaiSocialRadius             greet radius in metres (default 8, 0 = off)
 *   KaiSocialCooldownSeconds    cooldown per NPC/player pair (default 120)
 *   KaiSocialThinkIntervalTicks ticks between scans (default 10 = 1 s)
 */

namespace KAI_SOCIAL
{
	/// One (instance, group, player) pair.
	struct SPairKey
	{
		uint32 InstanceNumber;
		uint32 GroupAlias;
		uint32 PlayerIndex;

		SPairKey() : InstanceNumber(0), GroupAlias(0), PlayerIndex(0) {}
		SPairKey(uint32 instanceNumber, uint32 groupAlias, uint32 playerIndex)
			: InstanceNumber(instanceNumber)
			, GroupAlias(groupAlias)
			, PlayerIndex(playerIndex)
		{
		}

		bool operator<(const SPairKey &other) const
		{
			if (InstanceNumber != other.InstanceNumber)
				return InstanceNumber < other.InstanceNumber;
			if (GroupAlias != other.GroupAlias)
				return GroupAlias < other.GroupAlias;
			return PlayerIndex < other.PlayerIndex;
		}

		bool operator==(const SPairKey &other) const
		{
			return InstanceNumber == other.InstanceNumber
				&& GroupAlias == other.GroupAlias
				&& PlayerIndex == other.PlayerIndex;
		}
	};

	/// Seconds -> ticks conversion for the cooldown CVar: the AI service ticks
	/// at ~10 Hz (NPC-53/56), the rate CTimeInterface::gameCycle reports.
	const uint32 KAI_SOCIAL_TICKS_PER_SECOND = 10;

	/// Floor of the age an NPC row may reach before prune drops it with
	/// everything it remembers. It covers an NPC that stopped calling the hook
	/// (despawn, group handed back to the AIS). A live NPC refreshes its own
	/// row on every scan and every busy update; the free scans are spaced by
	/// the KaiSocialThinkIntervalTicks CVar, which has no maximum, so the
	/// runtime passes prune a threshold derived from that interval (AUDIT-167)
	/// and this constant is only the floor for short intervals.
	const uint64 KAI_SOCIAL_NPC_STALE_TICKS = 600;

	/// Tracks in-range NPC/player pairs and the per-pair greeting cooldown.
	/// Pure state: no game calls, deterministic and unit-testable.
	///
	/// Pairs are grouped per (instance, group). retainNpcRange is the bookkeeping
	/// call of one NPC's scan, so it costs what that NPC sees instead of what
	/// every NPC of the service has tracked: NPC-132 kept one flat pair map and
	/// swept it once per bot (NPC-141).
	class CKaiSocialTracker
	{
	public:
		/// Observe a player in range of one NPC. Returns true only on an
		/// out-of-range -> in-range edge whose cooldown has expired. The
		/// pair is marked in range on every call, including cooldown-blocked
		/// entries, so staying in range never re-triggers the greeting.
		bool noteInRange(const SPairKey &key, uint64 nowTick, uint64 cooldownTicks)
		{
			SNpcState &npc = mutableNpcState(key.InstanceNumber, key.GroupAlias, nowTick);
			const bool wasInRange = npc.InRange.find(key.PlayerIndex) != npc.InRange.end();
			npc.InRange[key.PlayerIndex] = nowTick;
			if (wasInRange)
				return false;
			return !inCooldown(key, nowTick, cooldownTicks);
		}

		/// Bookkeeping of one NPC scan: keep the players that are still in range
		/// and stamp their tick, drop the ones that left, drop this NPC's expired
		/// greet cooldowns, and drop the whole row when nothing is left to
		/// remember. Only the row of this NPC is touched.
		void retainNpcRange(uint32 instanceNumber, uint32 groupAlias,
			const std::set<uint32> &playersInRange, uint64 cooldownTicks, uint64 nowTick)
		{
			std::map<TNpcKey, SNpcState>::iterator it = _Npcs.find(TNpcKey(instanceNumber, groupAlias));
			if (it == _Npcs.end())
				return;
			SNpcState &npc = it->second;
			npc.LastVisitTick = nowTick;
			for (std::map<uint32, uint64>::iterator rangeIt = npc.InRange.begin(); rangeIt != npc.InRange.end(); )
			{
				if (playersInRange.find(rangeIt->first) == playersInRange.end())
					rangeIt = npc.InRange.erase(rangeIt);
				else
				{
					rangeIt->second = nowTick;
					++rangeIt;
				}
			}
			dropExpiredCooldowns(npc, nowTick, cooldownTicks);
			if (npc.InRange.empty() && npc.LastGreet.empty())
				_Npcs.erase(it);
		}

		void markGreeted(const SPairKey &key, uint64 nowTick)
		{
			mutableNpcState(key.InstanceNumber, key.GroupAlias, nowTick).LastGreet[key.PlayerIndex] = nowTick;
		}

		bool isInRange(const SPairKey &key) const
		{
			const SNpcState *npc = npcState(key.InstanceNumber, key.GroupAlias);
			return npc != NULL && npc->InRange.find(key.PlayerIndex) != npc->InRange.end();
		}

		bool inCooldown(const SPairKey &key, uint64 nowTick, uint64 cooldownTicks) const
		{
			if (cooldownTicks == 0)
				return false;
			const SNpcState *npc = npcState(key.InstanceNumber, key.GroupAlias);
			if (npc == NULL)
				return false;
			std::map<uint32, uint64>::const_iterator greetIt = npc->LastGreet.find(key.PlayerIndex);
			if (greetIt == npc->LastGreet.end())
				return false;
			return nowTick < greetIt->second + cooldownTicks;
		}

		/// Bounded memory: drop the rows of NPCs that stopped being scanned. The
		/// entries of a scanned NPC are kept fresh and pruned by its own
		/// retainNpcRange, so this sweep only walks the NPC rows and needs no
		/// size cap. staleTicks is the row age a live NPC must stay under; the
		/// runtime derives it from KaiSocialThinkIntervalTicks (AUDIT-167) so a
		/// configured long scan interval never voids the greet cooldowns.
		void prune(uint64 nowTick, uint64 staleTicks = KAI_SOCIAL_NPC_STALE_TICKS)
		{
			for (std::map<TNpcKey, SNpcState>::iterator it = _Npcs.begin(); it != _Npcs.end(); )
			{
				if (it->second.LastVisitTick + staleTicks <= nowTick)
					it = _Npcs.erase(it);
				else
					++it;
			}
		}

		void clear()
		{
			_Npcs.clear();
		}

		bool empty() const { return _Npcs.empty(); }
		uint32 trackedNpcs() const { return (uint32)_Npcs.size(); }

	private:
		/// What one NPC remembers: the players it sees and its own greet cooldowns.
		struct SNpcState
		{
			std::map<uint32, uint64> InRange; // playerIndex -> last seen tick
			std::map<uint32, uint64> LastGreet; // playerIndex -> last greet tick
			uint64 LastVisitTick;

			SNpcState() : LastVisitTick(0) {}
		};

		/// Row key: instance number + group alias, ordered like SPairKey.
		struct TNpcKey
		{
			uint32 InstanceNumber;
			uint32 GroupAlias;

			TNpcKey(uint32 instanceNumber, uint32 groupAlias)
				: InstanceNumber(instanceNumber)
				, GroupAlias(groupAlias)
			{
			}

			bool operator<(const TNpcKey &other) const
			{
				if (InstanceNumber != other.InstanceNumber)
					return InstanceNumber < other.InstanceNumber;
				return GroupAlias < other.GroupAlias;
			}
		};

		const SNpcState *npcState(uint32 instanceNumber, uint32 groupAlias) const
		{
			std::map<TNpcKey, SNpcState>::const_iterator it = _Npcs.find(TNpcKey(instanceNumber, groupAlias));
			if (it == _Npcs.end())
				return NULL;
			return &it->second;
		}

		SNpcState &mutableNpcState(uint32 instanceNumber, uint32 groupAlias, uint64 nowTick)
		{
			std::map<TNpcKey, SNpcState>::iterator it = _Npcs.find(TNpcKey(instanceNumber, groupAlias));
			if (it == _Npcs.end())
				it = _Npcs.insert(std::make_pair(TNpcKey(instanceNumber, groupAlias), SNpcState())).first;
			it->second.LastVisitTick = nowTick;
			return it->second;
		}

		static void dropExpiredCooldowns(SNpcState &npc, uint64 nowTick, uint64 cooldownTicks)
		{
			for (std::map<uint32, uint64>::iterator greetIt = npc.LastGreet.begin(); greetIt != npc.LastGreet.end(); )
			{
				if (cooldownTicks == 0 || nowTick >= greetIt->second + cooldownTicks)
					greetIt = npc.LastGreet.erase(greetIt);
				else
					++greetIt;
			}
		}

		std::map<TNpcKey, SNpcState> _Npcs;
	};

	/// One NPC/player pair proposing a greeting in the current scan tick.
	struct SGreetCandidate
	{
		SPairKey Key;
		double DistanceSq;

		SGreetCandidate() : DistanceSq(0.0) {}
		SGreetCandidate(const SPairKey &key, double distanceSq)
			: Key(key)
			, DistanceSq(distanceSq)
		{
		}
	};

	/// Keep at most one candidate per (instance, player): the nearest NPC
	/// wins, so two NPCs in range never greet the same player in one tick.
	inline void chooseNearestPerPlayer(const std::vector<SGreetCandidate> &candidates,
		std::vector<SGreetCandidate> &winners)
	{
		struct SPlayerKey
		{
			uint32 InstanceNumber;
			uint32 PlayerIndex;

			bool operator<(const SPlayerKey &other) const
			{
				if (InstanceNumber != other.InstanceNumber)
					return InstanceNumber < other.InstanceNumber;
				return PlayerIndex < other.PlayerIndex;
			}
		};
		std::map<SPlayerKey, SGreetCandidate> best;
		for (size_t i = 0; i < candidates.size(); ++i)
		{
			SPlayerKey key;
			key.InstanceNumber = candidates[i].Key.InstanceNumber;
			key.PlayerIndex = candidates[i].Key.PlayerIndex;
			std::map<SPlayerKey, SGreetCandidate>::iterator it = best.find(key);
			if (it == best.end() || candidates[i].DistanceSq < it->second.DistanceSq)
				best[key] = candidates[i];
		}
		winners.clear();
		for (std::map<SPlayerKey, SGreetCandidate>::const_iterator it = best.begin(); it != best.end(); ++it)
			winners.push_back(it->second);
	}

	/// Deterministic greeter emote selection hash (alias/player/tick).
	inline uint32 socialHash(uint32 groupAlias, uint32 playerIndex, uint64 nowTick)
	{
		return (uint32)groupAlias * 2654435761u
			^ playerIndex * 2246822519u
			^ (uint32)(nowTick & 0xFFFFFFFFu);
	}

	/// Drop all runtime social state (CVar off or service clear).
	void clearState();

	/// Per-bot runtime hook, called from CSpawnBotNpc::update next to the gaze
	/// hook. Independent of KaiGazeEnabled.
	void updateNpc(CSpawnBotNpc &bot, bool playerControlled);

	/// Drop the think stagger state of a bot that left its group for good,
	/// called from the despawn hook of CSpawnBot (same shape as
	/// KAI_GAZE::forgetNpc, NPC-147). The dataset row of a despawned NPC goes
	/// to the next spawned one, which must not inherit the scan stagger of the
	/// dead one; the entry would otherwise live for the whole run of the
	/// service. The greet cooldowns are not per bot: they live in the tracker,
	/// keyed per (instance, group, player), and expire on their own.
	void forgetNpc(CSpawnBot &bot);
}

#endif // KAI_SOCIAL_H

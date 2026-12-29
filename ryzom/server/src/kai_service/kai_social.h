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

#include "kai_schedule.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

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

	/// True when the routine row allows passive social interaction: a
	/// free-time activity (chat, look, wander) or no slot at all, and the
	/// controller is not interrupted.
	inline bool isSocialActivity(bool hasSlot, bool interrupted, uint8 activity)
	{
		if (interrupted)
			return false;
		if (!hasSlot)
			return true;
		return activity == KAI_SCHEDULE::KAI_ACT_CHAT
			|| activity == KAI_SCHEDULE::KAI_ACT_LOOK
			|| activity == KAI_SCHEDULE::KAI_ACT_WANDER;
	}

	/// Tracks in-range NPC/player pairs and the per-pair greeting cooldown.
	/// Pure state: no game calls, deterministic and unit-testable.
	class CKaiSocialTracker
	{
	public:
		/// Observe a player in range of one NPC. Returns true only on an
		/// out-of-range -> in-range edge whose cooldown has expired. The
		/// pair is marked in range on every call, including cooldown-blocked
		/// entries, so staying in range never re-triggers the greeting.
		bool noteInRange(const SPairKey &key, uint64 nowTick, uint64 cooldownTicks)
		{
			const bool wasInRange = _InRange.find(key) != _InRange.end();
			_InRange[key] = nowTick;
			if (wasInRange)
				return false;
			return !inCooldown(key, nowTick, cooldownTicks);
		}

		void noteOutOfRange(const SPairKey &key)
		{
			_InRange.erase(key);
		}

		/// Remove the pairs of one NPC that are no longer in range and refresh
		/// the last-seen tick of the others in playersInRange.
		void retainNpcRange(uint32 instanceNumber, uint32 groupAlias,
			const std::set<uint32> &playersInRange, uint64 nowTick)
		{
			for (std::map<SPairKey, uint64>::iterator it = _InRange.begin(); it != _InRange.end(); )
			{
				if (it->first.InstanceNumber != instanceNumber || it->first.GroupAlias != groupAlias)
				{
					++it;
					continue;
				}
				if (playersInRange.find(it->first.PlayerIndex) == playersInRange.end())
				{
					it = _InRange.erase(it);
					continue;
				}
				it->second = nowTick;
				++it;
			}
		}

		void markGreeted(const SPairKey &key, uint64 nowTick)
		{
			_LastGreet[key] = nowTick;
		}

		bool isInRange(const SPairKey &key) const
		{
			return _InRange.find(key) != _InRange.end();
		}

		bool inCooldown(const SPairKey &key, uint64 nowTick, uint64 cooldownTicks) const
		{
			if (cooldownTicks == 0)
				return false;
			std::map<SPairKey, uint64>::const_iterator it = _LastGreet.find(key);
			if (it == _LastGreet.end())
				return false;
			return nowTick < it->second + cooldownTicks;
		}

		/// Bounded memory: drop expired cooldowns and stale range entries once
		/// the maps grow beyond the cap.
		void prune(uint64 nowTick, uint64 cooldownTicks)
		{
			if (_LastGreet.size() > 4096)
			{
				for (std::map<SPairKey, uint64>::iterator it = _LastGreet.begin(); it != _LastGreet.end(); )
				{
					if (nowTick >= it->second + cooldownTicks)
						it = _LastGreet.erase(it);
					else
						++it;
				}
			}
			if (_InRange.size() > 4096)
			{
				for (std::map<SPairKey, uint64>::iterator it = _InRange.begin(); it != _InRange.end(); )
				{
					if (nowTick >= it->second + 600)
						it = _InRange.erase(it);
					else
						++it;
				}
			}
		}

		void clear()
		{
			_InRange.clear();
			_LastGreet.clear();
		}

		size_t inRangeCount() const { return _InRange.size(); }
		size_t lastGreetCount() const { return _LastGreet.size(); }

	private:
		std::map<SPairKey, uint64> _InRange; // key -> last seen tick
		std::map<SPairKey, uint64> _LastGreet; // key -> last greet tick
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
}

#endif // KAI_SOCIAL_H

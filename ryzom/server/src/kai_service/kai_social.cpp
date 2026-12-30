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

#include "kai_social.h"

#include "ai.h"
#include "ai_bot_npc.h"
#include "ai_grp_npc.h"
#include "ai_instance.h"
#include "ai_player.h"
#include "ai_vision.h"
#include "kai_emote.h"
#include "kai_emote_runtime.h"
#include "kai_gaze.h"
#include "kai_script_runtime.h"
#include "persistent_spawnable.h"
#include "time_interface.h"
#include "server_share/r2_vision.h"

#include "nel/misc/variable.h"

#include <algorithm>
#include <map>
#include <set>
#include <vector>

using namespace std;
using namespace NLMISC;

CVariable<bool> KaiSocialEmotes("kai", "KaiSocialEmotes",
	"KAI: free standing NPCs greet nearby players with catalog animations (default off, NPC-132).",
	false, 0, true);
CVariable<uint32> KaiSocialRadius("kai", "KaiSocialRadius",
	"KAI: social greeting radius in metres (default 8, 0 = off, NPC-132).",
	8, 0, true);
CVariable<uint32> KaiSocialCooldownSeconds("kai", "KaiSocialCooldownSeconds",
	"KAI: seconds between greetings of one NPC for one player (default 120, NPC-132).",
	120, 0, true);
CVariable<uint32> KaiSocialThinkIntervalTicks("kai", "KaiSocialThinkIntervalTicks",
	"KAI: ticks between social greeting scans (default 10 = 1 s, NPC-132).",
	10, 1, true);

namespace KAI_SOCIAL
{
	namespace
	{
		struct SBotSocialState
		{
			uint32 NextThinkTick;
			bool Initialized;

			SBotSocialState()
				: NextThinkTick(0)
				, Initialized(false)
			{
			}
		};

		struct SPlayerKey
		{
			uint32 InstanceNumber;
			uint32 PlayerIndex;

			SPlayerKey() : InstanceNumber(0), PlayerIndex(0) {}
			SPlayerKey(uint32 instanceNumber, uint32 playerIndex)
				: InstanceNumber(instanceNumber)
				, PlayerIndex(playerIndex)
			{
			}

			bool operator<(const SPlayerKey &other) const
			{
				if (InstanceNumber != other.InstanceNumber)
					return InstanceNumber < other.InstanceNumber;
				return PlayerIndex < other.PlayerIndex;
			}
		};

		struct SPendingGreet
		{
			uint64 Tick;
			SGreetCandidate Candidate;

			SPendingGreet() : Tick(0) {}
		};

		CKaiSocialTracker Tracker;
		std::map<TDataSetRow, SBotSocialState> BotStates;
		// One pending candidate per (instance, player) for the current tick; the
		// nearest NPC wins when two candidates share the key.
		std::map<SPlayerKey, SPendingGreet> PendingGreets;

		// Housekeeping (drain of the pending greets, tracker prune) belongs to the
		// tick, not to the bot: NPC-132 ran it in every bot update, so its cost
		// grew with the number of NPC updates per tick (NPC-141).
		uint32 HousekeepingTick = 0;
		bool HousekeepingDoneForTick = false;

		void collectDuePending(uint64 nowTick, std::vector<SPendingGreet> &due)
		{
			due.clear();
			for (std::map<SPlayerKey, SPendingGreet>::iterator it = PendingGreets.begin(); it != PendingGreets.end(); )
			{
				if (it->second.Tick < nowTick)
				{
					due.push_back(it->second);
					it = PendingGreets.erase(it);
				}
				else
				{
					++it;
				}
			}
		}

		void sendPendingGreets(uint64 nowTick)
		{
			std::vector<SPendingGreet> due;
			collectDuePending(nowTick, due);
			if (due.empty())
				return;
			KAI_RUNTIME::CKaiScriptRuntime &runtime = KAI_RUNTIME::CKaiScriptRuntime::instance();
			for (size_t i = 0; i < due.size(); ++i)
			{
				const SGreetCandidate &candidate = due[i].Candidate;
				CAIInstance *instance = CAIS::instance().getAIInstance(candidate.Key.InstanceNumber);
				CGroupNpc *group = instance != NULL
					? dynamic_cast<CGroupNpc*>(instance->findGroup(candidate.Key.GroupAlias))
					: NULL;
				if (group == NULL || !group->isSpawned())
					continue;
				if (!runtime.isGroupFreeForSocial(candidate.Key.InstanceNumber, candidate.Key.GroupAlias))
					continue;
				if (runtime.isPlayerHostileToGroup(candidate.Key.InstanceNumber, candidate.Key.GroupAlias,
					candidate.Key.PlayerIndex, KAI_RUNTIME::CKaiScriptRuntime::currentRyzomTick()))
					continue;
				const string *emote = KAI_EMOTE::pickEmote(KAI_EMOTE::GREET,
					socialHash(candidate.Key.GroupAlias, candidate.Key.PlayerIndex, due[i].Tick), NULL);
				if (emote == NULL)
					continue;
				if (!KAI_RUNTIME::sendGroupAnimationEmote(group, *emote, "social"))
					continue;
				Tracker.markGreeted(candidate.Key, nowTick);
				nlinfo("KAI emote: group '%s' (%u:%u) social greet '%s' player=%u",
					group->getName().c_str(), candidate.Key.InstanceNumber, candidate.Key.GroupAlias,
					emote->c_str(), candidate.Key.PlayerIndex);
			}
		}

		/// Tick bookkeeping: send the greets decided on an earlier scan and drop
		/// the tracker rows of NPCs that stopped being scanned. Runs once per game
		/// tick, on the first bot update of that tick.
		void runHousekeeping(uint32 now)
		{
			if (HousekeepingDoneForTick && HousekeepingTick == now)
				return;
			HousekeepingDoneForTick = true;
			HousekeepingTick = now;
			sendPendingGreets(now);
			// AUDIT-167: the free scans spaced by KaiSocialThinkIntervalTicks are
			// a live NPC's only row refresh outside busy updates, and the CVar has
			// no maximum, so the prune threshold must outlive three scan
			// intervals; otherwise a configured long interval drops live rows and
			// voids the per-pair greet cooldowns.
			const uint64 staleTicks = std::max<uint64>(KAI_SOCIAL_NPC_STALE_TICKS,
				3ull * std::max<uint32>(1, KaiSocialThinkIntervalTicks.get()));
			Tracker.prune(now, staleTicks);
		}

		bool isValidSocialPlayer(CSpawnBotNpc &bot, CAIEntityPhysical *spawn, double radius)
		{
			if (spawn == NULL)
				return false;
			CBotPlayer *player = dynamic_cast<CBotPlayer*>(spawn);
			if (player == NULL || !player->isAlive())
				return false;
			if (!R2_VISION::isEntityVisibleToPlayers(player->whoSeesMe()))
				return false;
			return CAIVector(bot.pos()).distTo(CAIVector(spawn->pos())) <= radius;
		}
	}

	void clearState()
	{
		BotStates.clear();
		Tracker.clear();
		PendingGreets.clear();
		HousekeepingTick = 0;
		HousekeepingDoneForTick = false;
	}

	void updateNpc(CSpawnBotNpc &bot, bool playerControlled)
	{
		const TDataSetRow row = bot.dataSetRow();
		if (!KaiSocialEmotes.get() || KaiSocialRadius.get() == 0)
		{
			if (!BotStates.empty() || !Tracker.empty() || !PendingGreets.empty())
				clearState();
			return;
		}
		if (!row.isValid())
			return;

		const uint32 now = CTimeInterface::gameCycle();
		runHousekeeping(now);

		SBotSocialState &state = BotStates[row];
		if (!state.Initialized)
		{
			state.Initialized = true;
			const uint32 thinkTicks = std::max<uint32>(1, KaiSocialThinkIntervalTicks.get());
			// Stagger the scans over the think interval so the vision scans of many
			// NPCs do not all land in the same tick.
			state.NextThinkTick = now + (bot.getPersistent().getAlias() % thinkTicks);
		}

		CAIInstance *instance = bot.getAIInstance();
		if (instance == NULL)
			return;
		const uint32 alias = bot.getPersistent().grp().getAlias();
		const uint32 instanceNumber = instance->getInstanceNumber();
		const uint64 cooldownTicks = (uint64)KaiSocialCooldownSeconds.get() * KAI_SOCIAL_TICKS_PER_SECOND;

		const bool free = !playerControlled
			&& KAI_RUNTIME::isLivingBot(&bot)
			&& KAI_GAZE::isFree(bot, playerControlled)
			&& KAI_RUNTIME::CKaiScriptRuntime::instance().isGroupFreeForSocial(instanceNumber, alias);
		if (!free)
		{
			// Forget which players this NPC saw: a group that turns busy and free
			// again must not fire a greet burst over the players standing around
			// it. The row and its unexpired cooldowns stay, so the next free scan
			// still cannot re-greet a player it greeted recently.
			Tracker.retainNpcRange(instanceNumber, alias, std::set<uint32>(), cooldownTicks, now);
			return;
		}

		const uint32 thinkTicks = std::max<uint32>(1, KaiSocialThinkIntervalTicks.get());
		if (now < state.NextThinkTick)
			return;
		state.NextThinkTick = now + thinkTicks;

		const uint32 radiusMetres = KaiSocialRadius.get();
		const double radius = (double)radiusMetres;
		const uint64 ryzomTick = KAI_RUNTIME::CKaiScriptRuntime::currentRyzomTick();
		KAI_RUNTIME::CKaiScriptRuntime &runtime = KAI_RUNTIME::CKaiScriptRuntime::instance();

		CAIVision<CPersistentOfPhysical> vision;
		vision.updateBotsAndPlayers(instance, CAIVector(bot.pos()), radiusMetres, 0);

		std::set<uint32> playersInRange;
		std::vector<SGreetCandidate> candidates;
		for (size_t i = 0; i < vision.players().size(); ++i)
		{
			CPersistentOfPhysical *persistence = vision.players()[i];
			if (persistence == NULL)
				continue;
			CAIEntityPhysical *spawn = persistence->getSpawnObj();
			if (!isValidSocialPlayer(bot, spawn, radius))
				continue;
			const uint32 playerIndex = (uint32)spawn->dataSetRow().getIndex();
			if (playerIndex == 0)
				continue;
			playersInRange.insert(playerIndex);
			const SPairKey key(instanceNumber, alias, playerIndex);
			if (!Tracker.noteInRange(key, now, cooldownTicks))
				continue;
			if (runtime.isPlayerHostileToGroup(instanceNumber, alias, playerIndex, ryzomTick))
				continue;
			const double distance = CAIVector(bot.pos()).distTo(CAIVector(spawn->pos()));
			candidates.push_back(SGreetCandidate(key, distance * distance));
		}
		Tracker.retainNpcRange(instanceNumber, alias, playersInRange, cooldownTicks, now);

		std::vector<SGreetCandidate> winners;
		chooseNearestPerPlayer(candidates, winners);
		for (size_t i = 0; i < winners.size(); ++i)
		{
			const SPlayerKey playerKey(winners[i].Key.InstanceNumber, winners[i].Key.PlayerIndex);
			std::map<SPlayerKey, SPendingGreet>::iterator it = PendingGreets.find(playerKey);
			if (it != PendingGreets.end() && it->second.Tick == now
				&& it->second.Candidate.DistanceSq <= winners[i].DistanceSq)
				continue;
			SPendingGreet pending;
			pending.Tick = now;
			pending.Candidate = winners[i];
			PendingGreets[playerKey] = pending;
		}
	}

	void forgetNpc(CSpawnBot &bot)
	{
		const std::map<TDataSetRow, SBotSocialState>::iterator it = BotStates.find(bot.dataSetRow());
		if (it != BotStates.end())
			BotStates.erase(it);
	}
}

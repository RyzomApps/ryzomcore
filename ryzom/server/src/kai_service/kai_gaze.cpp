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

#include "kai_gaze.h"

#include "ai.h"
#include "ai_bot_npc.h"
#include "ai_grp_npc.h"
#include "ai_instance.h"
#include "ai_player.h"
#include "ai_vision.h"
#include "kai_gaze_pick.h"
#include "kai_script_runtime.h"
#include "persistent_spawnable.h"
#include "time_interface.h"
#include "server_share/r2_vision.h"

#include "nel/misc/variable.h"

#include <algorithm>
#include <cmath>
#include <map>

using namespace std;
using namespace NLMISC;

CVariable<uint32> KaiGazePlayerRadius("kai", "KaiGazePlayerRadius",
	"KAI: look-at radius for players in metres (0 = off).",
	6, 0, true);
CVariable<uint32> KaiGazeNpcRadius("kai", "KaiGazeNpcRadius",
	"KAI: look-at radius for other NPCs in metres (0 = off).",
	4, 0, true);
CVariable<uint32> KaiGazePlayerChance("kai", "KaiGazePlayerChance",
	"KAI: percent chance (0..100) that a free NPC glances at a nearby player per acquire (default 10, 0 = never).",
	10, 0, true);
CVariable<uint32> KaiGazeHoldSeconds("kai", "KaiGazeHoldSeconds",
	"KAI: seconds a player glance is held before the NPC turns back to its base heading (default 5, 0 = hold while the player stays in range).",
	5, 0, true);
CVariable<uint32> KaiGazeNpcChance("kai", "KaiGazeNpcChance",
	"KAI: percent chance (0..100) that a free NPC glances at a nearby NPC per acquire, also when a player is in range but the player roll missed (default 6, 0 = never).",
	6, 0, true);
CVariable<uint32> KaiGazeNpcHoldSeconds("kai", "KaiGazeNpcHoldSeconds",
	"KAI: seconds an NPC-to-NPC glance is held before the NPC turns back to its base heading (default 3, 0 = hold while the NPC stays in range).",
	3, 0, true);
CVariable<uint32> KaiGazeAnimalChance("kai", "KaiGazeAnimalChance",
	"KAI: percent chance (0..100) that an animal bot (fauna sheet, e.g. mektoub packers and mounts) glances at a nearby player or NPC per acquire (default 2, 0 = never).",
	2, 0, true);
CVariable<uint32> KaiGazeAnimalRadius("kai", "KaiGazeAnimalRadius",
	"KAI: look-at radius for animal bots in metres (0 = off).",
	3, 0, true);
CVariable<uint32> KaiGazeAnimalHoldSeconds("kai", "KaiGazeAnimalHoldSeconds",
	"KAI: seconds an animal glance is held before the animal turns back to its base heading (default 2, 0 = hold while the target stays in range).",
	2, 0, true);
CVariable<uint32> KaiGazeAnimalCooldownSeconds("kai", "KaiGazeAnimalCooldownSeconds",
	"KAI: seconds after an animal glance ends before the same animal starts looking again (default 120, 0 = no cooldown).",
	120, 0, true);
CVariable<uint32> KaiGazeThinkIntervalTicks("kai", "KaiGazeThinkIntervalTicks",
	"KAI: ticks between look-at target scans (10 ticks = 1 s).",
	10, 1, true);
CVariable<uint32> KaiGazeTurnDegreesPerSecond("kai", "KaiGazeTurnDegreesPerSecond",
	"KAI: body turn rate toward a look-at target in degrees per second.",
	120, 0, true);
CVariable<uint32> KaiGazeBodyTurnDelayTicks("kai", "KaiGazeBodyTurnDelayTicks",
	"KAI: ticks an NPC stays still before its body turns to a look-at target; while it is pacing or on a wander slot only the visual target follows (default 20 = 2 s, 0 = turn at once).",
	20, 0, true);
CVariable<uint32> KaiGazeReacquireCooldownSeconds("kai", "KaiGazeReacquireCooldownSeconds",
	"KAI: seconds after a gaze ends before the same NPC starts looking again (default 30, 0 = no cooldown).",
	30, 0, true);

namespace
{
	struct SBotGazeState
	{
		TDataSetRow TargetRow;
		CAngle BaseTheta;
		CAngle DesiredTheta;
		uint32 NextThinkTick;
		uint32 LastUpdateTick;
		bool HasTarget;
		bool Returning;
		bool Initialized;
		double LastX;
		double LastY;
		uint32 BodyTurnAllowedTick;
		uint32 NextAcquireTick;
		/// Tick the held glance ends at; 0 = no bounded hold (the glance ends
		/// when the target leaves). NPC-239.
		uint32 HoldUntilTick;
		bool HasLastPos;
		/// True when the bot's creature sheet marks it as fauna (mektoub
		/// packers and mounts): animals glance at players only rarely and
		/// use their own quiet tunables (NPC-251).
		bool IsAnimal;

		SBotGazeState()
			: NextThinkTick(0)
			, LastUpdateTick(0)
			, HasTarget(false)
			, Returning(false)
			, Initialized(false)
			, LastX(0.0)
			, LastY(0.0)
			, BodyTurnAllowedTick(0)
			, NextAcquireTick(0)
			, HoldUntilTick(0)
			, HasLastPos(false)
			, IsAnimal(false)
		{
		}
	};

	std::map<TDataSetRow, SBotGazeState> GazeStates;

	double distanceBetween(CSpawnBotNpc &bot, CAIEntityPhysical *target)
	{
		return CAIVector(bot.pos()).distTo(CAIVector(target->pos()));
	}

	CAngle angleToTarget(CSpawnBotNpc &bot, CAIEntityPhysical *target)
	{
		return CAIVector(bot.pos()).angleTo(CAIVector(target->pos()));
	}

	void clearGazeTarget(CSpawnBotNpc &bot, SBotGazeState &state, bool returnToBase, uint32 now)
	{
		if (state.HasTarget)
		{
			CAIEntityPhysical *current = bot.getVisualTarget();
			if (current != NULL && current->dataSetRow() == state.TargetRow)
				bot.setVisualTarget(NULL);
			state.TargetRow = TDataSetRow();
			// The cooldown is configured in seconds and the state stores an
			// absolute deadline tick: add it to now in 64 bit so a large
			// configured value cannot wrap the uint32 tick and drop the NPC
			// out of its cooldown at once (AUDIT-156: a6b5b33e0 dropped the
			// now, making the deadline absolute; the deadline is clamped to
			// the uint32 tick range). Animals cool down much longer (NPC-251).
			const uint32 cooldownSeconds = state.IsAnimal
				? KaiGazeAnimalCooldownSeconds.get()
				: KaiGazeReacquireCooldownSeconds.get();
			const uint64 cooldownTicks = (uint64)cooldownSeconds * KAI_GAZE::KAI_GAZE_TICKS_PER_SECOND;
			state.NextAcquireTick = (uint32)std::min<uint64>((uint64)now + cooldownTicks, 0xFFFFFFFFu);
		}
		state.HasTarget = false;
		state.Returning = returnToBase;
		state.HoldUntilTick = 0;
	}

	void turnToward(CSpawnBotNpc &bot, double desiredRadians, double maxStepRadians)
	{
		const double current = bot.theta().asRadians();
		const double diff = computeShortestAngle(current, desiredRadians);
		if (fabs(diff) <= maxStepRadians)
			bot.setTheta(CAngle(desiredRadians));
		else
			bot.setTheta(CAngle(current + (diff > 0.0 ? maxStepRadians : -maxStepRadians)));
	}

	bool isValidPlayerTarget(CSpawnBotNpc &bot, CAIEntityPhysical *target, double radius)
	{
		if (radius <= 0.0 || target == NULL)
			return false;
		CBotPlayer *player = dynamic_cast<CBotPlayer*>(target);
		if (player == NULL || !player->isAlive())
			return false;
		if (!R2_VISION::isEntityVisibleToPlayers(player->whoSeesMe()))
			return false;
		return distanceBetween(bot, target) <= radius;
	}

	bool isValidNpcTarget(CSpawnBotNpc &bot, CAIEntityPhysical *target, double radius)
	{
		if (radius <= 0.0 || target == NULL)
			return false;
		CSpawnBotNpc *other = dynamic_cast<CSpawnBotNpc*>(target);
		if (other == NULL || other == &bot || !other->isAlive())
			return false;
		return distanceBetween(bot, target) <= radius;
	}

	void collectPlayers(CSpawnBotNpc &bot, CAIVision<CPersistentOfPhysical> &vision, double radius,
		std::vector<KAI_GAZE_PICK::SGazeCandidate> &out)
	{
		if (radius <= 0.0)
			return;
		for (size_t i = 0; i < vision.players().size(); ++i)
		{
			CPersistentOfPhysical *persistence = vision.players()[i];
			if (persistence == NULL)
				continue;
			CAIEntityPhysical *spawn = persistence->getSpawnObj();
			if (!isValidPlayerTarget(bot, spawn, radius))
				continue;
			KAI_GAZE_PICK::SGazeCandidate candidate;
			candidate.Entity = spawn;
			candidate.Distance = distanceBetween(bot, spawn);
			out.push_back(candidate);
		}
	}

	void collectNpcs(CSpawnBotNpc &bot, CAIVision<CPersistentOfPhysical> &vision, double radius,
		std::vector<KAI_GAZE_PICK::SGazeCandidate> &out)
	{
		if (radius <= 0.0)
			return;
		for (size_t i = 0; i < vision.bots().size(); ++i)
		{
			CPersistentOfPhysical *persistence = vision.bots()[i];
			if (persistence == NULL)
				continue;
			CAIEntityPhysical *spawn = persistence->getSpawnObj();
			if (spawn == NULL || dynamic_cast<CSpawnBotNpc*>(spawn) == NULL)
				continue;
			if (spawn == &bot || !isValidNpcTarget(bot, spawn, radius))
				continue;
			KAI_GAZE_PICK::SGazeCandidate candidate;
			candidate.Entity = spawn;
			candidate.Distance = distanceBetween(bot, spawn);
			out.push_back(candidate);
		}
	}

	/// True while the NPC's current routine slot is free-time wandering. The
	/// head may glance at a target, but the body keeps following the stroll
	/// instead of turning around at every pause.
	bool isWanderingRoutine(CSpawnBotNpc &bot)
	{
		CAIInstance *instance = bot.getAIInstance();
		if (instance == NULL)
			return false;
		const KAI_SCHEDULE::CKaiRoutineController *controller =
			KAI_RUNTIME::CKaiScriptRuntime::instance().routineController(instance->getInstanceNumber(),
				bot.getPersistent().grp().getAlias());
		if (controller == NULL || !controller->hasSlot())
			return false;
		const KAI_SCHEDULE::SKaiSlotRow *row = controller->slot().Row;
		return row != NULL && row->Activity == KAI_SCHEDULE::KAI_ACT_WANDER;
	}

	CAIEntityPhysical *findTarget(CSpawnBotNpc &bot, CAIVision<CPersistentOfPhysical> &vision,
		CAIEntityPhysical *currentTarget, double playerRadius, double npcRadius,
		const KAI_GAZE_PICK::SGazePolicy &policy, uint32 playerRoll, uint32 npcRoll)
	{
		if (currentTarget != NULL)
		{
			// A glance keeps its target while it stays in reach. Re-aiming at
			// the nearest entity every scan made an NPC follow a player who
			// merely walked by for as long as he stayed in radius (NPC-239).
			if (dynamic_cast<CBotPlayer*>(currentTarget) != NULL)
			{
				if (isValidPlayerTarget(bot, currentTarget, playerRadius * 1.15))
					return currentTarget;
			}
			else if (dynamic_cast<CSpawnBotNpc*>(currentTarget) != NULL)
			{
				if (isValidNpcTarget(bot, currentTarget, npcRadius * 1.15))
					return currentTarget;
			}
		}
		std::vector<KAI_GAZE_PICK::SGazeCandidate> players;
		std::vector<KAI_GAZE_PICK::SGazeCandidate> npcs;
		collectPlayers(bot, vision, playerRadius, players);
		collectNpcs(bot, vision, npcRadius, npcs);
		return KAI_GAZE_PICK::pickTarget(players, npcs, policy, playerRoll, npcRoll);
	}
}

namespace KAI_GAZE
{

void updateNpc(CSpawnBotNpc &bot, bool playerControlled)
{
	const TDataSetRow row = bot.dataSetRow();
	if (!row.isValid())
		return;

	SBotGazeState &state = GazeStates[row];
	const uint32 now = CTimeInterface::gameCycle();
	if (!state.Initialized)
	{
		state.Initialized = true;
		state.LastUpdateTick = now;
		const uint32 thinkTicks = std::max<uint32>(1, KaiGazeThinkIntervalTicks.get());
		state.NextThinkTick = now + (bot.getPersistent().getAlias() % thinkTicks);
		// NPC-251: fauna sheets (mektoub packers and mounts, other animal
		// bots standing as NPC bots) classify by the sheet markers, not by
		// bot aliases. Homin NPC sheets set neither marker. The sheet lives
		// on the persistent bot; the spawn object only forwards it weakly.
		const CBot &persistent = bot.getPersistent();
		const AISHEETS::ICreatureCPtr sheet = persistent.getSheet();
		state.IsAnimal = persistent.isSheetValid()
			&& KAI_GAZE_PICK::isAnimalCreatureSheet(true, sheet->ForceDisplayCreatureName(),
				sheet->FaunaType() != AITYPES::FaunaTypeBadType);
	}
	uint32 dt = 1;
	if (now > state.LastUpdateTick)
		dt = now - state.LastUpdateTick;
	state.LastUpdateTick = now;

	// Remember when the NPC last moved so a routine wander pause or short
	// pacing step does not turn the whole body toward the player. The visual
	// target still updates, so the head follows right away.
	const double posX = bot.pos().x().asDouble();
	const double posY = bot.pos().y().asDouble();
	if (state.HasLastPos)
	{
		const double dx = posX - state.LastX;
		const double dy = posY - state.LastY;
		if (dx * dx + dy * dy > 0.0025) // more than 5 cm: the NPC moved
			state.BodyTurnAllowedTick = now + KaiGazeBodyTurnDelayTicks.get();
	}
	else
	{
		state.HasLastPos = true;
	}
	state.LastX = posX;
	state.LastY = posY;

	if (!isFree(bot, playerControlled))
	{
		clearGazeTarget(bot, state, false, now);
		return;
	}

	if (!state.HasTarget && now < state.NextAcquireTick)
	{
		// The wander arrival profile picks a random nearby player as visual
		// target on every stop; drop it while cooling down so the pause does
		// not look like a new stare at the player every few seconds.
		if (!bot.getVisualTarget().isNULL())
			bot.setVisualTarget(NULL);
	}

	// A bounded glance ends at its deadline even while the target is still in
	// range, and the NPC turns back to the heading it had before it started
	// looking (NPC-239). The reacquire cooldown below keeps the next glance
	// rare.
	if (state.HasTarget && state.HoldUntilTick != 0 && now >= state.HoldUntilTick)
		clearGazeTarget(bot, state, true, now);

	const uint32 thinkTicks = std::max<uint32>(1, KaiGazeThinkIntervalTicks.get());
	if (now >= state.NextThinkTick)
	{
		state.NextThinkTick = now + thinkTicks;
		const bool coolingDown = !state.HasTarget && now < state.NextAcquireTick;
		if (!coolingDown)
		{
			// NPC-251: animal bots use their own quiet radius and chance;
			// homin NPCs keep the 239/240 tunables.
			const uint32 playerRadiusCfg = state.IsAnimal ? KaiGazeAnimalRadius.get() : KaiGazePlayerRadius.get();
			const uint32 npcRadiusCfg = state.IsAnimal ? KaiGazeAnimalRadius.get() : KaiGazeNpcRadius.get();
			const double playerRadius = (double)playerRadiusCfg;
			const double npcRadius = (double)npcRadiusCfg;
			CAIVision<CPersistentOfPhysical> vision;
			vision.updateBotsAndPlayers(bot.getAIInstance(), CAIVector(bot.pos()),
				playerRadiusCfg, npcRadiusCfg);

			CAIEntityPhysical *current = NULL;
			if (state.HasTarget)
				current = CAIS::instance().getEntityPhysical(state.TargetRow);
			// NPC-239: the player gaze is a chance event, not a standing rule.
			// NPC-240: an NPC glance can win when the player roll misses.
			KAI_GAZE_PICK::SGazePolicy policy;
			policy.PlayerChancePercent = state.IsAnimal ? KaiGazeAnimalChance.get() : KaiGazePlayerChance.get();
			policy.NpcChancePercent = state.IsAnimal ? KaiGazeAnimalChance.get() : KaiGazeNpcChance.get();
			CAIEntityPhysical *chosen = findTarget(bot, vision, current, playerRadius, npcRadius,
				policy, CAIS::rand32(100), CAIS::rand32(100));
			if (chosen != NULL)
			{
				if (state.TargetRow != chosen->dataSetRow())
				{
					if (!state.HasTarget)
					{
						if (!state.Returning)
							state.BaseTheta = bot.theta();
					}
					state.TargetRow = chosen->dataSetRow();
					state.HasTarget = true;
					state.Returning = false;
					// The glance holds for a bounded time and then turns back,
					// so neither a player stare nor an NPC-to-NPC lock-on
					// lasts (NPC-239, NPC-240). An animal glance holds only
					// briefly (NPC-251).
					const bool targetIsPlayer = dynamic_cast<CBotPlayer*>(chosen) != NULL;
					const uint32 holdSeconds = state.IsAnimal
						? KaiGazeAnimalHoldSeconds.get()
						: (targetIsPlayer ? KaiGazeHoldSeconds.get() : KaiGazeNpcHoldSeconds.get());
					const uint64 holdTicks = (uint64)holdSeconds * KAI_GAZE::KAI_GAZE_TICKS_PER_SECOND;
					state.HoldUntilTick = holdTicks > 0
						? (uint32)std::min<uint64>((uint64)now + holdTicks, 0xFFFFFFFFu)
						: 0;
				}
				state.DesiredTheta = angleToTarget(bot, chosen);
				bot.setVisualTarget(chosen);
			}
			else if (state.HasTarget)
			{
				clearGazeTarget(bot, state, true, now);
			}
		}
	}

	if (state.HasTarget)
	{
		CAIEntityPhysical *target = CAIS::instance().getEntityPhysical(state.TargetRow);
		if (target == NULL || !target->isAlive())
		{
			clearGazeTarget(bot, state, true, now);
		}
		else
		{
			const bool targetIsPlayer = dynamic_cast<CBotPlayer*>(target) != NULL;
			const double keepRadius = state.IsAnimal
				? (double)KaiGazeAnimalRadius.get()
				: (targetIsPlayer ? (double)KaiGazePlayerRadius.get() : (double)KaiGazeNpcRadius.get());
			const double maxRadius = keepRadius * 1.25;
			if (maxRadius <= 0.0 || distanceBetween(bot, target) > maxRadius)
			{
				clearGazeTarget(bot, state, true, now);
			}
			else
			{
				state.DesiredTheta = angleToTarget(bot, target);
				// Keep the visual target if an arrival profile changed it.
				bot.setVisualTarget(target);
			}
		}
	}

	// The step has to cover the real gap between two gaze updates. The caller
	// CSpawnGroupNpc::update() runs the bot update at its update trigger (10
	// ticks while the group has players around, 30 while it has none) and the
	// update-class mask throttles it further. Clamping the gap to 2 ticks,
	// below that cadence, divided the configured rate by the update interval:
	// 120 deg/s turned at 24 deg/s for a group in vision and at 8 deg/s for a
	// far group (AUDIT-163). The bound only cuts gaps the scheduler cannot
	// produce; turnToward already snaps when the step covers the angle.
	const uint32 clampedDt = std::min(dt, KAI_GAZE::KAI_GAZE_MAX_TURN_GAP_TICKS);
	const double maxStep = (double)KaiGazeTurnDegreesPerSecond.get() * (NLMISC::Pi / 180.0)
		* ((double)clampedDt / (double)KAI_GAZE::KAI_GAZE_TICKS_PER_SECOND);
	const bool bodyTurnAllowed = (now >= state.BodyTurnAllowedTick) && !isWanderingRoutine(bot);
	if (state.HasTarget)
	{
		if (bodyTurnAllowed && maxStep > 0.0)
			turnToward(bot, state.DesiredTheta.asRadians(), maxStep);
	}
	else if (state.Returning)
	{
		if (bodyTurnAllowed)
		{
			const double diff = computeShortestAngle(bot.theta().asRadians(), state.BaseTheta.asRadians());
			if (fabs(diff) <= 0.02)
			{
				bot.setTheta(state.BaseTheta);
				state.Returning = false;
			}
			else if (maxStep > 0.0)
			{
				turnToward(bot, state.BaseTheta.asRadians(), maxStep);
			}
		}
		else
		{
			// The NPC is pacing or on a wander slot: its heading comes from the
			// movement and the body never turned toward the gaze target, so drop
			// the pending turn-back. Keeping it would rotate the NPC to a base
			// angle captured at an earlier stop, somewhere else on the route.
			state.BaseTheta = bot.theta();
			state.Returning = false;
		}
	}
}

void forgetNpc(CSpawnBot &bot)
{
	const std::map<TDataSetRow, SBotGazeState>::iterator it = GazeStates.find(bot.dataSetRow());
	if (it != GazeStates.end())
		GazeStates.erase(it);
}

bool isFree(CSpawnBotNpc &bot, bool playerControlled)
{
	if (playerControlled || !bot.isAlive())
		return false;
	if (bot.getMode() != MBEHAV::NORMAL)
		return false;
	if (!bot.getActiveChats().empty() || bot.getNbActiveDynChats() > 0 || bot.isStuned())
		return false;
	CAIEntityPhysical *fightTarget = bot.getTarget();
	if (fightTarget != NULL)
		return false;
	CAIInstance *instance = bot.getAIInstance();
	if (instance == NULL)
		return false;
	if (bot.spawnGrp().activityProfile().getAIProfileType() == AITYPES::FIGHT_NORMAL)
		return false;
	if (KAI_RUNTIME::CKaiScriptRuntime::instance().isGroupWatching(instance->getInstanceNumber(),
		bot.getPersistent().grp().getAlias()))
		return false;
	IAIProfile *profile = bot.getAIProfile();
	if (profile != NULL && profile->getAIProfileType() != AITYPES::BOT_STAND_AT_POS)
		return false;
	return true;
}

} // namespace KAI_GAZE

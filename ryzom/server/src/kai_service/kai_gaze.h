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

#ifndef KAI_GAZE_H
#define KAI_GAZE_H

class CSpawnBot;
class CSpawnBotNpc;

/*
 * KAI ambient gaze
 * ================
 *
 * Idle KAI NPCs occasionally turn to look at a nearby player, or at a nearby
 * NPC when the player roll misses. The body heading is rotated and the visual
 * target is set so the client head tracking follows the same target. A glance
 * is a chance event (NPC-239): per acquire the NPC rolls KaiGazePlayerChance,
 * and most scans look at nothing, so walking past a row of standing NPCs does
 * not turn every head. An NPC-to-NPC glance rolls KaiGazeNpcChance and can win
 * even while a player is in range; its radius is smaller and its hold shorter
 * than the player glance, and the reacquire cooldown below breaks any
 * lock-on chain (NPC-240). The glance is bounded: after KaiGazeHoldSeconds the
 * NPC returns to the heading it had before it started looking, even while the
 * player stays in range. When the target leaves, the NPC turns back too. While
 * an NPC is pacing or on a free-time wander slot, only the visual target
 * follows: the body stays on its path and turns toward a target only after it
 * has stayed still for KaiGazeBodyTurnDelayTicks (so a pause between wander
 * steps is a head glance, not a stop-and-stare every few seconds). After a
 * gaze ends, the same NPC waits KaiGazeReacquireCooldownSeconds before it
 * starts looking again, so short wander pauses do not re-trigger a look every
 * few seconds.
 *
 * Only free, standing NPCs take part: sitting/resting/eating/sleeping, moving,
 * fighting, chatting, stunned, player-controlled and watching-attraction NPCs
 * keep their own orientation. The caller in CSpawnBotNpc::update passes
 * whether a player currently controls the bot.
 *
 * Animal bots (NPC-251): a bot whose creature sheet marks it as fauna (the
 * sheet sets "3d data.ForceDisplayCreatureName" or a fauna Basics.type, e.g.
 * the mektoub packers and mounts standing in the villages) is classified by
 * the sheet, not by a bot alias list, and glances at players or NPCs only
 * rarely: its own chance, radius, hold and cooldown below. Homin NPCs keep the
 * player/NPC tunables.
 *
 * The target pick itself is a pure helper (kai_gaze_pick.h): cooldown, chance
 * rolls and the nearest candidate, testable without an engine service.
 *
 * All tuning lives in CVars in the "kai" group:
 *   KaiGazePlayerRadius            player look-at radius in metres
 *   KaiGazeNpcRadius               NPC look-at radius in metres
 *   KaiGazePlayerChance            percent chance of a player glance per
 *                                  acquire (default 10, 0 = never)
 *   KaiGazeHoldSeconds             seconds a player glance is held before the
 *                                  NPC turns back (default 5, 0 = unbounded)
 *   KaiGazeNpcChance               percent chance of an NPC-to-NPC glance per
 *                                  acquire, checked when the player roll
 *                                  missed (default 6, 0 = never)
 *   KaiGazeNpcHoldSeconds          seconds an NPC-to-NPC glance is held
 *                                  (default 3, 0 = unbounded)
 *   KaiGazeAnimalChance            percent chance of an animal-bot glance per
 *                                  acquire (default 2, 0 = never)
 *   KaiGazeAnimalRadius            animal look-at radius in metres
 *   KaiGazeAnimalHoldSeconds       seconds an animal glance is held
 *                                  (default 2, 0 = unbounded)
 *   KaiGazeAnimalCooldownSeconds   seconds before an animal looks again after
 *                                  a glance ended (default 120, 0 = off)
 *   KaiGazeThinkIntervalTicks      ticks between target scans (10 = 1 s)
 *   KaiGazeTurnDegreesPerSecond    body turn rate toward the target, in
 *                                  degrees per game second over the real gap
 *                                  between two bot updates (1 s for a group
 *                                  with players around)
 *   KaiGazeBodyTurnDelayTicks      still time before the body turns (20 = 2 s,
 *                                  0 = turn immediately; wander slots stay head-only)
 *   KaiGazeReacquireCooldownSeconds seconds before the same NPC looks again
 *                                  after a gaze ends (default 30, 0 = off)
 */

namespace KAI_GAZE
{
	// Ryzom runs one tick per 0.1 s: seconds x 10 = ticks.
	const uint32 KAI_GAZE_TICKS_PER_SECOND = 10;

	/// The slowest gap between two bot updates of the caller: the far update
	/// trigger of CSpawnGroupNpc::update() (30 ticks) on the slowest KAI
	/// update class (mask 31: every 32nd tick). The body turn step is bounded
	/// by it, so a gap the scheduler never produces is not paid back as one
	/// rotation step (AUDIT-163).
	const uint32 KAI_GAZE_MAX_TURN_GAP_TICKS = 32;

	/// Update the ambient look-at state of one NPC. Called every time the bot
	/// update runs. playerControlled is false when a player steers the bot.
	void updateNpc(CSpawnBotNpc &bot, bool playerControlled);

	/// Drop the gaze state of a bot that left its group for good, called from
	/// the despawn hook of CSpawnBot. A bot that is gone is never updated
	/// again, so its entry would stay in the state map for the whole run of
	/// the service.
	void forgetNpc(CSpawnBot &bot);

	/// True when the NPC is free to be driven by KAI ambient code: not dead,
	/// not moving or in a special mode, not fighting, chatting, stunned,
	/// player-controlled or watched by an attraction script, and on a
	/// stand-at-position profile. Shared with the needs planner (kai_planner).
	bool isFree(CSpawnBotNpc &bot, bool playerControlled);
}

#endif // KAI_GAZE_H

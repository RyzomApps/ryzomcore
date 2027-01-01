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

#ifndef KAI_GUARD_ASSIST_H
#define KAI_GUARD_ASSIST_H

#include "nel/misc/types_nl.h"

#include <map>
#include <vector>

/*
 * KAI guard assist selection (NPC-193)
 * =====================================
 *
 * A guard fight recruits the guards near the fight instead of a single
 * helper: the attacked post sends every guard it can reach, bounded by the
 * assist radius and by how many posts must stay manned. The selection is
 * pure: the integrator (script runtime, NPC-185 wiring) gathers the
 * candidates - eligible bindings, their distance to the fight, whether the
 * guard is on a duty patrol slot - and applies the outcome (move plus attacker
 * aggro for each responder, patrol pause for the patrol assistants).
 *
 * Rules:
 *  - candidates are ordered by distance, nearest first, alias as tie breaker;
 *  - at most `MaxResponders` guards respond to one fight;
 *  - at least `MinOnPost` living candidates stay at their posts, so a
 *    recruitment can never empty a post row;
 *  - a candidate on a registered patrol slot is not dropped: it becomes a
 *    patrol assistant and is paused by the integrator through the NPC-187
 *    patrol pause, which resumes it back onto its route when the fight ends.
 */
namespace KAI_GUARD_ASSIST
{
	struct SCandidate
	{
		uint32 Alias;         // group alias of the guard group
		uint32 InstanceNumber; // instance the guard belongs to
		float Distance;       // metres from the guard to the fight
		bool PatrolEligible;  // guard is on its duty patrol slot (NPC-187)

		SCandidate() : Alias(0), InstanceNumber(0), Distance(0.0f), PatrolEligible(false)
		{
		}
	};

	struct SSelection
	{
		std::vector<SCandidate> Responders;     // guards to recruit for this fight
		std::vector<uint32> PatrolAssistants;   // responder aliases holding a patrol slot
		uint32 Candidates;                      // living candidates inside the radius
		uint32 OnPost;                          // candidates left at their posts

		SSelection() : Candidates(0), OnPost(0)
		{
		}
	};

	// Pick the responders for one fight out of the candidates in the assist
	// radius. `MaxResponders` 0 or a radius with fewer candidates than the
	// on-post minimum yields no responders.
	SSelection selectAssistants(const std::map<uint32, SCandidate> &candidates,
		uint32 maxResponders, uint32 minOnPost);

	/*
	 * Victim-side aggressor attribution (NPC-208)
	 * ============================================
	 *
	 * An attacked guard group often has no usable attacker entry of its own:
	 * the engine drops bot aggro rows for attackers it does not see as a valid
	 * physical target, while the group keeps fighting through its return
	 * place. Witness attribution and guard-assist arming must therefore resolve
	 * the attacker from the evidence that is left: first the live player entry
	 * of the group's own aggro list, then the attacker recorded from the last
	 * combat event against the group, then the last player the group targeted.
	 * A group is never its own aggressor.
	 */

	enum EAggressorSource
	{
		KAI_AGGRESSOR_NONE = 0,
		KAI_AGGRESSOR_AGGRO_ROW,     // live entry in the group's own bot aggro list
		KAI_AGGRESSOR_COMBAT_RECORD, // attacker of the last combat event against the group
		KAI_AGGRESSOR_TARGET_MEMORY, // last player the group targeted (witness memory)
	};

	struct SEvidence
	{
		uint32 AggroPlayerId;       // 0 when the group's aggro list has no player entry
		uint32 CombatPlayerId;      // 0 when no combat event recorded an attacker
		uint64 CombatTick;          // tick the combat record was taken
		uint32 MemoryPlayerId;      // 0 when the group has no target memory
		uint64 MemoryTick;          // tick the target memory was taken
		std::vector<uint32> OwnPlayerIds; // rows owned by the group itself

		SEvidence() : AggroPlayerId(0), CombatPlayerId(0), CombatTick(0),
			MemoryPlayerId(0), MemoryTick(0)
		{
		}
	};

	// Resolve the aggressor of the victim group from its evidence, most direct
	// source first. A combat record or a memory entry older than its maximum
	// age no longer counts. `sourceOut` reports where the answer came from;
	// 0 with KAI_AGGRESSOR_NONE means nobody could be attributed.
	uint32 resolveAggressor(const SEvidence &evidence, uint64 nowTick,
		uint64 combatMaxAgeTicks, uint64 memoryMaxAgeTicks, EAggressorSource &sourceOut);

	// Aggro arming guard (NPC-208): the attacker row armed for an assistant
	// must be the aggressor itself. A guard never aggroes itself or the group
	// it comes to help: a candidate row equal to the assistant's own row or to
	// the victim group's own row yields 0.
	uint32 attackerRowForAssistant(uint32 attackerRow, uint32 assistantOwnRow, uint32 victimOwnRow);

	// Assistant entry lifetime (NPC-208): keep the runtime entry of a
	// dispatched assistant while it really fights, even without an attacker
	// row, so a later refresh can arm it once a row shows up; drop it when it
	// neither fights nor has a row.
	bool keepAssistantEntry(bool assistantFighting, bool hasAttackerRow);

	// Duplicate dispatch suppression (NPC-208): an assistant already
	// dispatched for one source's fight is not dispatched again for that same
	// fight; a new fight from another source group may pull it again.
	bool allowAssistantDispatch(bool alreadyDispatched, uint32 dispatchedSourceAlias,
		uint32 newSourceAlias);

	/*
	 * Guard target selection (NPC-209)
	 * ================================
	 *
	 * Guards protect the town and never side against it. A friendly town NPC
	 * - citizen, merchant, trainer, giver, guard, an escorted convoy - is
	 * never a guard target, in both layers:
	 *  - the engine guard profile: a townsperson that fights a player is
	 *    defended, the guard aggros the player;
	 *  - the KAI guard assist: a resolved attacker row of a friendly town NPC
	 *    is never armed on an assistant, so a citizen fighting back is never
	 *    read as the attacker and no guard ever assists the player against a
	 *    townsperson.
	 */

	// True for the activities of friendly town NPCs: everyday town life,
	// guards and escorted convoys. Bandits, tribes, faction and squad
	// profiles are not town. The value is the AITYPES::TProfiles activity
	// type of the NPC's group.
	bool isFriendlyTownActivity(uint32 activityType);

	// The engine guard profile decision for one entity that targets a player.
	enum EGuardTarget
	{
		KAI_GUARD_TARGET_NONE = 0,  // stay out of it
		KAI_GUARD_TARGET_PLAYER,    // defend the townsperson: aggro the player
		KAI_GUARD_TARGET_TARGETER   // defend the player: aggro the targeter
	};

	struct STargeterFacts
	{
		bool IsPlayer;         // the targeter is a player
		bool GuardColleague;   // the targeter is a guard-activity NPC
		bool TownNpc;          // the targeter runs a friendly town activity
		bool SameFaction;      // the targeter NPC shares the guard faction
		bool FactionKnown;     // the guard has a valid faction index
		bool PlayerWorthHelp;  // the player fame allows defending the player

		STargeterFacts() : IsPlayer(false), GuardColleague(false), TownNpc(false),
			SameFaction(false), FactionKnown(false), PlayerWorthHelp(false)
		{
		}
	};

	EGuardTarget guardTargetForPlayerTargeter(const STargeterFacts &facts);

	// The KAI guard assist decision for a resolved attacker row.
	struct SAttackerFacts
	{
		bool IsPlayer;    // the attacker is a player
		bool IsNpc;       // the attacker is an NPC
		bool IsCreature;  // the attacker is a creature
		bool TownNpc;     // the attacker NPC runs a friendly town activity

		SAttackerFacts() : IsPlayer(false), IsNpc(false), IsCreature(false), TownNpc(false)
		{
		}
	};

	// True when an assistant guard may be armed on the attacker. A friendly
	// town NPC is never armable; players, creatures and hostile NPCs are.
	bool guardMayArmOnAttacker(const SAttackerFacts &facts);
}

#endif

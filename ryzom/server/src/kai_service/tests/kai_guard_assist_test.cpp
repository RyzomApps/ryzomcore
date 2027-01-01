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

// NPC-193: an attacked guard recruits its nearest colleagues, bounded by a
// responder cap and a minimum that must stay on post; a guard on its duty
// patrol is recruited through the patrol pause instead of being skipped.
// NPC-208: the attacked group resolves its attacker from the evidence that is
// left (own aggro row, combat record, target memory), never from its own
// rows; an assistant entry survives without an attacker row while the
// assistant fights, and a fight dispatches each assistant only once.
// NPC-209: guards side with the town - a townsperson fighting a player makes
// the guard pick the player, a friendly town NPC is never a guard target, and
// an assistant is never armed on a friendly town NPC row.

#include "stdpch.h"
#include "kai_guard_assist.h"

#include <gtest/gtest.h>

using namespace KAI_GUARD_ASSIST;

namespace
{
	SCandidate candidate(uint32 alias, float distance, bool patrol = false)
	{
		SCandidate entry;
		entry.Alias = alias;
		entry.InstanceNumber = 1;
		entry.Distance = distance;
		entry.PatrolEligible = patrol;
		return entry;
	}

	std::map<uint32, SCandidate> table(const SCandidate *entries, size_t count)
	{
		std::map<uint32, SCandidate> candidates;
		for (size_t i = 0; i < count; ++i)
			candidates[entries[i].Alias] = entries[i];
		return candidates;
	}
}

TEST(KaiGuardAssist, RecruitsNearestUpToCap)
{
	const SCandidate entries[] = {
		candidate(10, 8.0f),
		candidate(11, 4.0f),
		candidate(12, 21.0f),
		candidate(13, 15.0f),
	};
	const std::map<uint32, SCandidate> candidates = table(entries, 4);

	const SSelection selection = selectAssistants(candidates, 2, 1);
	ASSERT_EQ(selection.Candidates, 4u);
	ASSERT_EQ(selection.Responders.size(), 2u);
	// nearest first, then the next nearest: 11 at 4 m, 10 at 8 m
	ASSERT_EQ(selection.Responders[0].Alias, 11u);
	ASSERT_EQ(selection.Responders[1].Alias, 10u);
	ASSERT_EQ(selection.OnPost, 2u);
}

TEST(KaiGuardAssist, KeepsMinimumOnPost)
{
	// Four guards on post, one must stay: at most three may go.
	const SCandidate entries[] = {
		candidate(20, 3.0f),
		candidate(21, 5.0f),
		candidate(22, 9.0f),
		candidate(23, 12.0f),
	};
	const std::map<uint32, SCandidate> candidates = table(entries, 4);

	// The responder cap binds first here.
	const SSelection capped = selectAssistants(candidates, 2, 1);
	ASSERT_EQ(capped.Responders.size(), 2u);
	ASSERT_EQ(capped.OnPost, 2u);

	// With a wider cap the on-post minimum decides: 3 of 4 leave, 1 stays.
	const SSelection spare = selectAssistants(candidates, 4, 1);
	ASSERT_EQ(spare.Responders.size(), 3u);
	ASSERT_EQ(spare.OnPost, 1u);

	// Every guard on post must stay: nobody is recruited.
	const SSelection none = selectAssistants(candidates, 4, 4);
	ASSERT_TRUE(none.Responders.empty());
	ASSERT_EQ(none.OnPost, 4u);
	ASSERT_EQ(none.Candidates, 4u);
}

TEST(KaiGuardAssist, SingleGuardOnPostStays)
{
	// The attacked post is the only guard inside the radius: it fights the
	// attack itself, no colleague walks away.
	const SCandidate entries[] = { candidate(30, 6.0f) };
	const std::map<uint32, SCandidate> candidates = table(entries, 1);

	const SSelection selection = selectAssistants(candidates, 2, 1);
	ASSERT_TRUE(selection.Responders.empty());
	ASSERT_EQ(selection.OnPost, 1u);

	// No on-post minimum configured: the colleague does go.
	const SSelection alone = selectAssistants(candidates, 2, 0);
	ASSERT_EQ(alone.Responders.size(), 1u);
	ASSERT_EQ(alone.Responders[0].Alias, 30u);
}

TEST(KaiGuardAssist, PatrolAssistantsAreReported)
{
	// A patrol-registered guard is a candidate; the integrator must pause its
	// route for it (NPC-187) and put it back afterwards.
	const SCandidate entries[] = {
		candidate(40, 5.0f, true),
		candidate(41, 7.0f, false),
		candidate(42, 11.0f, true),
		candidate(43, 13.0f, true),
	};
	const std::map<uint32, SCandidate> candidates = table(entries, 4);

	const SSelection selection = selectAssistants(candidates, 2, 1);
	ASSERT_EQ(selection.Responders.size(), 2u);
	ASSERT_EQ(selection.Responders[0].Alias, 40u);
	ASSERT_EQ(selection.Responders[1].Alias, 41u);
	// The patrolling assistant is listed, the walking one is not.
	ASSERT_EQ(selection.PatrolAssistants.size(), 1u);
	ASSERT_EQ(selection.PatrolAssistants[0], 40u);
	ASSERT_EQ(selection.OnPost, 2u);
}

TEST(KaiGuardAssist, DistanceTieBreaksOnAlias)
{
	const SCandidate entries[] = {
		candidate(51, 10.0f),
		candidate(50, 10.0f),
		candidate(52, 10.0f),
	};
	const std::map<uint32, SCandidate> candidates = table(entries, 3);

	const SSelection selection = selectAssistants(candidates, 2, 1);
	ASSERT_EQ(selection.Responders.size(), 2u);
	ASSERT_EQ(selection.Responders[0].Alias, 50u);
	ASSERT_EQ(selection.Responders[1].Alias, 51u);
}

TEST(KaiGuardAssist, EmptyOrDisabledYieldsNobody)
{
	const std::map<uint32, SCandidate> empty;
	const SSelection none = selectAssistants(empty, 2, 1);
	ASSERT_TRUE(none.Responders.empty());
	ASSERT_EQ(none.Candidates, 0u);
	ASSERT_EQ(none.OnPost, 0u);

	const SCandidate entries[] = { candidate(60, 4.0f), candidate(61, 6.0f) };
	const std::map<uint32, SCandidate> candidates = table(entries, 2);
	const SSelection off = selectAssistants(candidates, 0, 0);
	ASSERT_TRUE(off.Responders.empty());
	ASSERT_EQ(off.Candidates, 2u);
}

TEST(KaiGuardAssist, ResolvesAggressorMostDirectFirst)
{
	SEvidence evidence;
	evidence.AggroPlayerId = 700;
	evidence.CombatPlayerId = 701;
	evidence.CombatTick = 100;
	evidence.MemoryPlayerId = 702;
	evidence.MemoryTick = 90;

	EAggressorSource source = KAI_AGGRESSOR_NONE;
	// The live aggro row wins over everything else.
	ASSERT_EQ(resolveAggressor(evidence, 110, 50, 50, source), 700u);
	ASSERT_EQ(source, KAI_AGGRESSOR_AGGRO_ROW);

	// No aggro row (the NPC-208 case): the recorded combat attacker is used.
	evidence.AggroPlayerId = 0;
	ASSERT_EQ(resolveAggressor(evidence, 110, 50, 50, source), 701u);
	ASSERT_EQ(source, KAI_AGGRESSOR_COMBAT_RECORD);

	// No combat record either: the witness target memory closes the gap.
	evidence.CombatPlayerId = 0;
	ASSERT_EQ(resolveAggressor(evidence, 110, 50, 50, source), 702u);
	ASSERT_EQ(source, KAI_AGGRESSOR_TARGET_MEMORY);
}

TEST(KaiGuardAssist, StaleRecordsAreNotAggressors)
{
	SEvidence evidence;
	evidence.CombatPlayerId = 701;
	evidence.CombatTick = 10;
	evidence.MemoryPlayerId = 702;
	evidence.MemoryTick = 20;

	EAggressorSource source = KAI_AGGRESSOR_NONE;
	// Both records out of date: nobody is attributed, no bogus attacker.
	ASSERT_EQ(resolveAggressor(evidence, 200, 100, 100, source), 0u);
	ASSERT_EQ(source, KAI_AGGRESSOR_NONE);

	// The memory is back in range while the combat record stays stale.
	ASSERT_EQ(resolveAggressor(evidence, 110, 50, 100, source), 702u);
	ASSERT_EQ(source, KAI_AGGRESSOR_TARGET_MEMORY);
}

TEST(KaiGuardAssist, GroupIsNeverItsOwnAggressor)
{
	// The victim's own rows must not surface as its attacker: that is how a
	// group with an emptied attacker list used to blame itself.
	SEvidence evidence;
	evidence.AggroPlayerId = 500;
	evidence.CombatPlayerId = 500;
	evidence.CombatTick = 100;
	evidence.MemoryPlayerId = 501;
	evidence.MemoryTick = 100;
	evidence.OwnPlayerIds.push_back(500);
	evidence.OwnPlayerIds.push_back(501);

	EAggressorSource source = KAI_AGGRESSOR_NONE;
	ASSERT_EQ(resolveAggressor(evidence, 110, 50, 50, source), 0u);
	ASSERT_EQ(source, KAI_AGGRESSOR_NONE);

	// A foreign row behind the own rows is still found.
	evidence.MemoryPlayerId = 702;
	ASSERT_EQ(resolveAggressor(evidence, 110, 50, 50, source), 702u);
	ASSERT_EQ(source, KAI_AGGRESSOR_TARGET_MEMORY);
}

TEST(KaiGuardAssist, AttackerRowNeverArmsSelfOrVictim)
{
	// The assistant aggroes the attacker only: its own row and the victim
	// group's row are rejected so guards never fight each other.
	ASSERT_EQ(attackerRowForAssistant(700, 800, 900), 700u);
	ASSERT_EQ(attackerRowForAssistant(800, 800, 900), 0u);
	ASSERT_EQ(attackerRowForAssistant(900, 800, 900), 0u);
	ASSERT_EQ(attackerRowForAssistant(0, 800, 900), 0u);
}

TEST(KaiGuardAssist, AssistantEntrySurvivesWithoutRowWhileFighting)
{
	// A dispatched assistant that fights without a resolved attacker row is
	// kept so a later refresh can arm it once the row shows up.
	ASSERT_TRUE(keepAssistantEntry(true, false));
	ASSERT_TRUE(keepAssistantEntry(true, true));
	// An assistant that neither fights nor has a row is dropped.
	ASSERT_FALSE(keepAssistantEntry(false, false));
}

TEST(KaiGuardAssist, DispatchSuppressesDuplicatesOnlyForSameFight)
{
	// Fresh dispatch always passes.
	ASSERT_TRUE(allowAssistantDispatch(false, 0, 30));
	// The same fight reported twice (bot_begin_fight plus group_under_attack
	// from the same source) does not dispatch the assistant a second time.
	ASSERT_FALSE(allowAssistantDispatch(true, 30, 30));
	// A new fight from another source group pulls the assistant again.
	ASSERT_TRUE(allowAssistantDispatch(true, 30, 31));
}

TEST(KaiGuardAssist, FriendlyTownActivities)
{
	// Town life, guards and escorted convoys are the friendly town roles.
	ASSERT_TRUE(isFriendlyTownActivity((uint32)AITYPES::ACTIVITY_NORMAL));
	ASSERT_TRUE(isFriendlyTownActivity((uint32)AITYPES::ACTIVITY_GUARD));
	ASSERT_TRUE(isFriendlyTownActivity((uint32)AITYPES::ACTIVITY_ESCORTED));
	ASSERT_TRUE(isFriendlyTownActivity((uint32)AITYPES::ACTIVITY_GUARD_ESCORTED));
	// Bandits, tribes, factions and squads are not town.
	ASSERT_FALSE(isFriendlyTownActivity((uint32)AITYPES::ACTIVITY_BANDIT));
	ASSERT_FALSE(isFriendlyTownActivity((uint32)AITYPES::ACTIVITY_TRIBU));
	ASSERT_FALSE(isFriendlyTownActivity((uint32)AITYPES::ACTIVITY_FACTION));
	ASSERT_FALSE(isFriendlyTownActivity((uint32)AITYPES::ACTIVITY_SQUAD));
}

TEST(KaiGuardAssist, PlayerAttacksCitizenGuardTargetsPlayer)
{
	// A citizen fights back and so targets the player: the guard profile
	// sides with the townsperson and picks the player, whatever the player
	// fame says and whatever the sheet factions say.
	STargeterFacts facts;
	facts.TownNpc = true;
	facts.PlayerWorthHelp = false;
	ASSERT_EQ(guardTargetForPlayerTargeter(facts), KAI_GUARD_TARGET_PLAYER);

	// Every other town role (merchant, trainer, giver, escorted) behaves the
	// same, and so does an NPC of the guard's own faction.
	facts.TownNpc = false;
	facts.SameFaction = true;
	facts.FactionKnown = true;
	ASSERT_EQ(guardTargetForPlayerTargeter(facts), KAI_GUARD_TARGET_PLAYER);

	// The townsperson is never the guard target, even when the player fame
	// would allow defending the player against a hostile targeter.
	facts.SameFaction = false;
	facts.TownNpc = true;
	facts.PlayerWorthHelp = true;
	ASSERT_NE(guardTargetForPlayerTargeter(facts), KAI_GUARD_TARGET_TARGETER);
}

TEST(KaiGuardAssist, GuardDefendsPlayerAgainstHostileTargeter)
{
	// A non-town NPC (bandit, hostile tribe) targeting the player is
	// attacked when the player fame allows help, ignored otherwise.
	STargeterFacts facts;
	facts.PlayerWorthHelp = true;
	ASSERT_EQ(guardTargetForPlayerTargeter(facts), KAI_GUARD_TARGET_TARGETER);
	facts.PlayerWorthHelp = false;
	ASSERT_EQ(guardTargetForPlayerTargeter(facts), KAI_GUARD_TARGET_NONE);

	// A player targeter (pvp) and a guard colleague are none of the profile's
	// business: the colleague fights its own fight and the guard assist
	// recruits it.
	facts.IsPlayer = true;
	ASSERT_EQ(guardTargetForPlayerTargeter(facts), KAI_GUARD_TARGET_NONE);
	facts.IsPlayer = false;
	facts.GuardColleague = true;
	facts.TownNpc = true;
	ASSERT_EQ(guardTargetForPlayerTargeter(facts), KAI_GUARD_TARGET_NONE);
}

TEST(KaiGuardAssist, PlayerAttacksGuardAssistArmsOnPlayer)
{
	// The attacked guard group resolves the player as its attacker: the
	// assistant is armed on the player and defends the guard.
	SAttackerFacts facts;
	facts.IsPlayer = true;
	ASSERT_TRUE(guardMayArmOnAttacker(facts));

	// A creature attacking a guard or a townsperson is fought too.
	facts.IsPlayer = false;
	facts.IsCreature = true;
	ASSERT_TRUE(guardMayArmOnAttacker(facts));

	// And so is a hostile NPC (a bandit attacking a citizen).
	facts.IsCreature = false;
	facts.IsNpc = true;
	facts.TownNpc = false;
	ASSERT_TRUE(guardMayArmOnAttacker(facts));
}

TEST(KaiGuardAssist, FriendlyTownNpcIsNeverArmed)
{
	// A citizen fighting back must never read as the attacker: the resolved
	// row of a friendly town NPC (citizen, merchant, trainer, giver, guard,
	// escorted) is never armed on an assistant - guards never assist the
	// player against a townsperson and never fight each other.
	SAttackerFacts facts;
	facts.IsNpc = true;
	facts.TownNpc = true;
	ASSERT_FALSE(guardMayArmOnAttacker(facts));

	// A row of an unknown type is rejected as well.
	facts.TownNpc = false;
	facts.IsNpc = false;
	ASSERT_FALSE(guardMayArmOnAttacker(facts));
}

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

// NPC-189: Dyron death notice, mourning ring and guard report.

#include "stdpch.h"
#include "kai_death_notice.h"

#include <gtest/gtest.h>
#include <cmath>
#include <map>

using namespace KAI_DEATH_NOTICE;

namespace
{
	SKaiDeathCandidate makeCandidate(uint32 alias, uint8 role, double x, double y,
		bool freeForMourning, bool canRespondAsGuard)
	{
		SKaiDeathCandidate c;
		c.Alias = alias;
		c.Role = role;
		c.X = x;
		c.Y = y;
		c.FreeForMourning = freeForMourning;
		c.CanRespondAsGuard = canRespondAsGuard;
		return c;
	}

	SKaiDeathPlan makePlan(uint32 victim, uint32 member)
	{
		SKaiDeathParams params;
		params.MaxMourners = 1;
		std::vector<SKaiDeathCandidate> candidates;
		candidates.push_back(makeCandidate(member, KAI_ROLES::KAI_ROLE_NPC, 2.0, 0.0, true, false));
		SKaiDeathPlan plan;
		EXPECT_TRUE(selectDeathPlan(victim, 0.0, 0.0, candidates, params, plan));
		plan.CooldownTicks = 0;
		return plan;
	}
}

TEST(KaiDeathNotice, SelectsNearestUnanchoredAndOneGuard)
{
	std::vector<SKaiDeathCandidate> candidates;
	candidates.push_back(makeCandidate(1, KAI_ROLES::KAI_ROLE_GUARD, 5.0, 0.0, false, true));
	candidates.push_back(makeCandidate(2, KAI_ROLES::KAI_ROLE_NPC, 10.0, 0.0, true, false));
	candidates.push_back(makeCandidate(3, KAI_ROLES::KAI_ROLE_MERCHANT, 30.0, 0.0, true, false));
	candidates.push_back(makeCandidate(4, KAI_ROLES::KAI_ROLE_TRAINER, 2.0, 0.0, true, false));
	candidates.push_back(makeCandidate(5, KAI_ROLES::KAI_ROLE_GIVER, 3.0, 0.0, true, false));
	candidates.push_back(makeCandidate(6, KAI_ROLES::KAI_ROLE_NPC, 4.0, 0.0, false, false));
	candidates.push_back(makeCandidate(7, KAI_ROLES::KAI_ROLE_NPC, 1000.0, 0.0, true, false));
	candidates.push_back(makeCandidate(8, KAI_ROLES::KAI_ROLE_GUARD, 20.0, 0.0, false, false));
	candidates.push_back(makeCandidate(100, KAI_ROLES::KAI_ROLE_NPC, 0.5, 0.0, true, false));

	SKaiDeathParams params;
	params.MaxMourners = 2;
	params.MournRadius = 50.0; // candidate 3 at x = 30 must sit inside the ring
	params.MinDutyGuardsRemaining = 0;
	SKaiDeathPlan plan;
	ASSERT_TRUE(selectDeathPlan(100, 0.0, 0.0, candidates, params, plan));
	EXPECT_TRUE(plan.Valid);
	EXPECT_EQ(plan.VictimAlias, (uint32)100);
	EXPECT_EQ(plan.ReporterAlias, (uint32)2);
	EXPECT_EQ(plan.GuardAlias, (uint32)1);
	ASSERT_EQ(plan.Participants.size(), (size_t)3);
	EXPECT_EQ(plan.Participants[0].Alias, (uint32)2);
	EXPECT_EQ(plan.Participants[0].Role, (uint8)KAI_DEATH_ROLE_REPORTER);
	EXPECT_EQ(plan.Participants[1].Alias, (uint32)3);
	EXPECT_EQ(plan.Participants[1].Role, (uint8)KAI_DEATH_ROLE_MOURNER);
	EXPECT_EQ(plan.Participants[2].Alias, (uint32)1);
	EXPECT_EQ(plan.Participants[2].Role, (uint8)KAI_DEATH_ROLE_GUARD);

	const double radius = params.StandRadius;
	for (size_t i = 0; i < plan.Participants.size(); ++i)
	{
		const SKaiDeathParticipant &p = plan.Participants[i];
		EXPECT_NEAR(std::sqrt(p.TargetX * p.TargetX + p.TargetY * p.TargetY), radius, 1e-9);
		EXPECT_LT(p.TargetX * p.TargetX + p.TargetY * p.TargetY,
			params.MournRadius * params.MournRadius);
		EXPECT_EQ(p.VictimAlias, (uint32)100);
	}

	// With too few remaining off-duty guards the ring still forms without a guard.
	params.MinDutyGuardsRemaining = 1;
	SKaiDeathPlan withoutGuard;
	ASSERT_TRUE(selectDeathPlan(100, 0.0, 0.0, candidates, params, withoutGuard));
	EXPECT_EQ(withoutGuard.GuardAlias, (uint32)0);
	ASSERT_EQ(withoutGuard.Participants.size(), (size_t)2);

	// No eligible participant returns false and an invalid plan.
	std::vector<SKaiDeathCandidate> none;
	none.push_back(makeCandidate(4, KAI_ROLES::KAI_ROLE_TRAINER, 1.0, 0.0, true, false));
	none.push_back(makeCandidate(6, KAI_ROLES::KAI_ROLE_NPC, 1.0, 0.0, false, false));
	SKaiDeathPlan empty;
	EXPECT_FALSE(selectDeathPlan(100, 0.0, 0.0, none, params, empty));
	EXPECT_FALSE(empty.Valid);
	EXPECT_TRUE(empty.Participants.empty());
}

TEST(KaiDeathNotice, ReactionLifecycleActionsAndCooldown)
{
	SKaiDeathPlan plan = makePlan(100, 2);
	plan.DurationTicks = 100;
	plan.CooldownTicks = 50;

	CKaiDeathNotices notices;
	EXPECT_TRUE(notices.canStart(100, 1000));
	ASSERT_TRUE(notices.startReaction(plan, 1000));
	EXPECT_TRUE(notices.hasActiveReaction(100));
	EXPECT_TRUE(notices.isParticipating(2));
	EXPECT_EQ(notices.victimOf(2), (uint32)100);
	EXPECT_FALSE(notices.isParticipating(99));
	EXPECT_EQ(notices.victimOf(99), (uint32)0);
	EXPECT_FALSE(notices.canStart(100, 1000));

	std::vector<SKaiDeathAction> actions;
	EXPECT_EQ(notices.collectActions(1000, 100, 10, actions), (size_t)1);
	ASSERT_EQ(actions.size(), (size_t)1);
	EXPECT_EQ(actions[0].Alias, (uint32)2);
	EXPECT_EQ(actions[0].VictimAlias, (uint32)100);
	EXPECT_EQ(actions[0].ActionIndex, 0u);
	actions.clear();
	EXPECT_EQ(notices.collectActions(1050, 100, 10, actions), (size_t)0);
	EXPECT_EQ(notices.collectActions(1100, 100, 10, actions), (size_t)0);

	std::vector<SKaiDeathRelease> released;
	EXPECT_FALSE(notices.update(1099, released));
	EXPECT_TRUE(notices.hasActiveReaction(100));
	released.clear();
	EXPECT_TRUE(notices.update(1100, released));
	ASSERT_EQ(released.size(), (size_t)1);
	EXPECT_EQ(released[0].Alias, (uint32)2);
	EXPECT_EQ(released[0].VictimAlias, (uint32)100);
	EXPECT_FALSE(notices.hasActiveReaction(100));
	EXPECT_FALSE(notices.isParticipating(2));

	// Handled corpse stays blocked until it is removed or marked alive.
	EXPECT_FALSE(notices.canStart(100, 1100));
	released.clear();
	EXPECT_TRUE(notices.cleanupCorpse(100, 1120, released));
	EXPECT_FALSE(notices.cleanupCorpse(100, 1120, released));
	EXPECT_FALSE(notices.canStart(100, 1149));
	EXPECT_TRUE(notices.inCooldown(100, 1149));
	released.clear();
	EXPECT_TRUE(notices.update(1150, released));
	EXPECT_FALSE(notices.inCooldown(100, 1150));
	EXPECT_TRUE(notices.canStart(100, 1150));
}

TEST(KaiDeathNotice, ActionCapAndMemberReleasePaths)
{
	SKaiDeathPlan plan = makePlan(100, 2);
	CKaiDeathNotices notices;
	ASSERT_TRUE(notices.startReaction(plan, 100));

	std::vector<SKaiDeathAction> actions;
	uint64 tick = 100;
	size_t total = 0;
	for (uint32 i = 0; i < 20; ++i)
	{
		actions.clear();
		total += notices.collectActions(tick, 10, 8, actions);
		tick += 10;
	}
	EXPECT_EQ(total, (size_t)KAI_DEATH_NOTICE_MAX_ACTIONS);

	std::vector<SKaiDeathRelease> released;
	EXPECT_FALSE(notices.removeParticipant(99, tick, released));
	EXPECT_TRUE(notices.removeParticipant(2, tick, released));
	ASSERT_EQ(released.size(), (size_t)1);
	EXPECT_FALSE(notices.hasActiveReaction(100));
	EXPECT_FALSE(notices.canStart(100, tick));

	// A fresh victim for each path.
	SKaiDeathPlan p1 = makePlan(201, 21);
	SKaiDeathPlan p2 = makePlan(202, 22);
	SKaiDeathPlan p3 = makePlan(203, 23);
	ASSERT_TRUE(notices.startReaction(p1, 500));
	ASSERT_TRUE(notices.startReaction(p2, 500));
	ASSERT_TRUE(notices.startReaction(p3, 500));
	released.clear();
	EXPECT_TRUE(notices.markAlive(201, 500, released));
	EXPECT_FALSE(notices.hasActiveReaction(201));
	EXPECT_TRUE(notices.canStart(201, 500));
	released.clear();
	EXPECT_TRUE(notices.removeReaction(202, 500, released));
	ASSERT_EQ(released.size(), (size_t)1);
	EXPECT_FALSE(notices.hasActiveReaction(202));
	EXPECT_FALSE(notices.canStart(202, 500));
	released.clear();
	EXPECT_TRUE(notices.markAlive(203, 500, released));

	notices.clear();
	EXPECT_TRUE(notices.canStart(202, 500));
}

TEST(KaiDeathNotice, ActiveCap)
{
	CKaiDeathNotices notices;
	for (uint32 i = 0; i < KAI_DEATH_NOTICE_MAX_ACTIVE; ++i)
		ASSERT_TRUE(notices.startReaction(makePlan(1000 + i, 2000 + i), 100));
	SKaiDeathPlan extra = makePlan(9999, 9998);
	EXPECT_FALSE(notices.startReaction(extra, 100));
	std::vector<SKaiDeathRelease> released;
	EXPECT_TRUE(notices.removeReaction(1000, 100, released));
	EXPECT_TRUE(notices.startReaction(extra, 100));
}

TEST(KaiDeathNotice, PlanToReleaseCycleDeterministic)
{
	// NPC-218: deterministic plan -> actions -> early leave -> release ->
	// cooldown -> respawn -> next death cycle, as updateDeathNotices() drives it.
	SKaiDeathParams params;
	params.MaxMourners = 2;
	params.MinDutyGuardsRemaining = 1;
	params.StandRadius = 3.0;
	params.DurationTicks = 100;
	params.CooldownTicks = 50;

	std::vector<SKaiDeathCandidate> candidates;
	candidates.push_back(makeCandidate(1, KAI_ROLES::KAI_ROLE_GUARD, 5.0, 0.0, false, true));
	candidates.push_back(makeCandidate(4, KAI_ROLES::KAI_ROLE_GUARD, 6.0, 0.0, false, true));
	candidates.push_back(makeCandidate(2, KAI_ROLES::KAI_ROLE_NPC, 2.0, 0.0, true, false));
	candidates.push_back(makeCandidate(3, KAI_ROLES::KAI_ROLE_NPC, 3.0, 0.0, true, false));

	SKaiDeathPlan plan;
	ASSERT_TRUE(selectDeathPlan(100, 0.0, 0.0, candidates, params, plan));
	ASSERT_TRUE(plan.Valid);
	EXPECT_EQ(plan.VictimAlias, (uint32)100);
	EXPECT_EQ(plan.ReporterAlias, (uint32)2);
	EXPECT_EQ(plan.GuardAlias, (uint32)1);
	ASSERT_EQ(plan.Participants.size(), (size_t)3);

	CKaiDeathNotices notices;
	const uint64 startTick = 1000;
	ASSERT_TRUE(notices.canStart(100, startTick));
	ASSERT_TRUE(notices.startReaction(plan, startTick));
	EXPECT_TRUE(notices.hasActiveReaction(100));
	EXPECT_TRUE(notices.isParticipating(2));
	EXPECT_TRUE(notices.isParticipating(3));
	EXPECT_TRUE(notices.isParticipating(1));
	double corpseX = 0.0, corpseY = 0.0;
	ASSERT_TRUE(notices.reactionPosition(100, corpseX, corpseY));
	EXPECT_DOUBLE_EQ(corpseX, 0.0);
	EXPECT_DOUBLE_EQ(corpseY, 0.0);
	const SKaiDeathParticipant *guard = notices.participantOf(1);
	ASSERT_TRUE(guard != NULL);
	EXPECT_EQ(guard->UntilTick, startTick + 100);
	EXPECT_EQ(guard->Role, (uint8)KAI_DEATH_ROLE_GUARD);

	// Every participant gets one beat per interval up to the action cap.
	std::map<uint32, uint32> actionCounts;
	std::vector<SKaiDeathAction> actions;
	for (uint64 tick = startTick; tick < startTick + 100; tick += 10)
	{
		actions.clear();
		notices.collectActions(tick, 10, 8, actions);
		for (size_t i = 0; i < actions.size(); ++i)
		{
			EXPECT_EQ(actions[i].VictimAlias, (uint32)100);
			EXPECT_EQ(actions[i].ActionIndex, actionCounts[actions[i].Alias]);
			actionCounts[actions[i].Alias] = actions[i].ActionIndex + 1;
		}
	}
	EXPECT_EQ(actionCounts[2], KAI_DEATH_NOTICE_MAX_ACTIONS);
	EXPECT_EQ(actionCounts[3], KAI_DEATH_NOTICE_MAX_ACTIONS);
	EXPECT_EQ(actionCounts[1], KAI_DEATH_NOTICE_MAX_ACTIONS);
	actions.clear();
	EXPECT_EQ(notices.collectActions(startTick + 90, 10, 8, actions), (size_t)0);

	// One mourner leaves early (fight/scene): only that member is released.
	std::vector<SKaiDeathRelease> released;
	ASSERT_TRUE(notices.removeParticipant(3, startTick + 90, released));
	ASSERT_EQ(released.size(), (size_t)1);
	EXPECT_EQ(released[0].Alias, (uint32)3);
	EXPECT_EQ(released[0].VictimAlias, (uint32)100);
	EXPECT_FALSE(notices.isParticipating(3));
	EXPECT_TRUE(notices.hasActiveReaction(100));
	EXPECT_TRUE(notices.isParticipating(2));
	EXPECT_TRUE(notices.isParticipating(1));

	// End tick releases the remaining ring; corpse stays handled and cooled down.
	released.clear();
	EXPECT_TRUE(notices.update(startTick + 100, released));
	ASSERT_EQ(released.size(), (size_t)2);
	EXPECT_FALSE(notices.hasActiveReaction(100));
	EXPECT_FALSE(notices.isParticipating(2));
	EXPECT_FALSE(notices.isParticipating(1));
	EXPECT_FALSE(notices.canStart(100, startTick + 100));
	EXPECT_TRUE(notices.inCooldown(100, startTick + 149));

	// Respawn clears the handled mark, the cooldown keeps blocking until 1150.
	released.clear();
	EXPECT_TRUE(notices.markAlive(100, startTick + 120, released));
	EXPECT_FALSE(notices.canStart(100, startTick + 120));
	EXPECT_FALSE(notices.canStart(100, startTick + 149));
	EXPECT_TRUE(notices.update(startTick + 150, released));
	EXPECT_TRUE(notices.canStart(100, startTick + 150));

	// A second death starts clean with the same living participants.
	ASSERT_TRUE(notices.startReaction(plan, startTick + 150));
	EXPECT_TRUE(notices.isParticipating(2));
	// Corpse despawns mid-reaction: cleanup releases the ring, cooldown stays.
	released.clear();
	EXPECT_TRUE(notices.cleanupCorpse(100, startTick + 200, released));
	ASSERT_EQ(released.size(), (size_t)3);
	EXPECT_FALSE(notices.hasActiveReaction(100));
	EXPECT_FALSE(notices.isParticipating(2));
	EXPECT_FALSE(notices.canStart(100, startTick + 200));
	EXPECT_TRUE(notices.inCooldown(100, startTick + 200));
	EXPECT_TRUE(notices.update(startTick + 300, released));
	EXPECT_TRUE(notices.canStart(100, startTick + 300));
}

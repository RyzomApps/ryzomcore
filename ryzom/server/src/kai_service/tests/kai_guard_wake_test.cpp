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

// NPC-226: alarm wakes of sleeping guards - eligibility, nearest-first
// selection with count/radius limits, duplicate alarm suppression and the
// release/cooldown path back to the quarters.

#include "stdpch.h"
#include "kai_guard_wake.h"

#include <gtest/gtest.h>

using namespace KAI_GUARD_WAKE;

namespace
{
	SKaiWakeCandidate sleepingGuard(uint32 alias, double x, double y)
	{
		SKaiWakeCandidate candidate;
		candidate.Alias = alias;
		candidate.X = x;
		candidate.Y = y;
		candidate.Role = (uint8)KAI_ROLES::KAI_ROLE_GUARD;
		candidate.HasRoutine = true;
		candidate.SleepDespawned = true;
		candidate.HasSleepPos = true;
		return candidate;
	}
}

TEST(KaiGuardWake, EligibilityRequiresSleepingGuard)
{
	const SKaiWakeCandidate valid = sleepingGuard(10, 0.0, 0.0);
	EXPECT_TRUE(isWakeEligible(valid));

	SKaiWakeCandidate candidate = valid;
	candidate.SleepDespawned = false;
	EXPECT_FALSE(isWakeEligible(candidate));

	candidate = valid;
	candidate.HasRoutine = false;
	EXPECT_FALSE(isWakeEligible(candidate));

	candidate = valid;
	candidate.Busy = true;
	EXPECT_FALSE(isWakeEligible(candidate));

	candidate = valid;
	candidate.InFight = true;
	EXPECT_FALSE(isWakeEligible(candidate));

	candidate = valid;
	candidate.HasSleepPos = false;
	EXPECT_FALSE(isWakeEligible(candidate));

	candidate = valid;
	candidate.Alias = 0;
	EXPECT_FALSE(isWakeEligible(candidate));

	// Anchored roles and ordinary sleepers stay asleep even when off duty.
	candidate = valid;
	candidate.Role = (uint8)KAI_ROLES::KAI_ROLE_TRAINER;
	EXPECT_FALSE(isWakeEligible(candidate));
	candidate.Role = (uint8)KAI_ROLES::KAI_ROLE_GIVER;
	EXPECT_FALSE(isWakeEligible(candidate));
	candidate.Role = (uint8)KAI_ROLES::KAI_ROLE_NPC;
	EXPECT_FALSE(isWakeEligible(candidate));
	candidate.Role = (uint8)KAI_ROLES::KAI_ROLE_MERCHANT;
	EXPECT_FALSE(isWakeEligible(candidate));
}

TEST(KaiGuardWake, SelectsNearestEligibleInsideRadius)
{
	std::vector<SKaiWakeCandidate> candidates;
	candidates.push_back(sleepingGuard(21, 20.0, 0.0));  // 20 m
	candidates.push_back(sleepingGuard(20, 10.0, 0.0));  // 10 m
	candidates.push_back(sleepingGuard(22, 30.0, 0.0));  // outside 25 m
	SKaiWakeCandidate busy = sleepingGuard(23, 1.0, 0.0); // nearest but busy
	busy.Busy = true;
	candidates.push_back(busy);
	SKaiWakeCandidate trainer = sleepingGuard(24, 2.0, 0.0);
	trainer.Role = (uint8)KAI_ROLES::KAI_ROLE_TRAINER;
	candidates.push_back(trainer);

	const SKaiWakeSelection selection = selectWakeGuards(0.0, 0.0, candidates, 2, 25.0);
	ASSERT_EQ(selection.Guards.size(), 2u);
	EXPECT_EQ(selection.Guards[0], 20u);
	EXPECT_EQ(selection.Guards[1], 21u);
	EXPECT_EQ(selection.EligibleCount, 2u);
}

TEST(KaiGuardWake, CountLimitNeverWakesAll)
{
	std::vector<SKaiWakeCandidate> candidates;
	for (uint32 i = 0; i < 8; ++i)
		candidates.push_back(sleepingGuard(30 + i, 5.0 + (double)i, 0.0));

	const SKaiWakeSelection capped = selectWakeGuards(0.0, 0.0, candidates, 2, 100.0);
	ASSERT_EQ(capped.Guards.size(), 2u);
	EXPECT_EQ(capped.Guards[0], 30u);
	EXPECT_EQ(capped.Guards[1], 31u);
	EXPECT_EQ(capped.EligibleCount, 8u);

	// A large configured cap is bounded by the module maximum.
	const SKaiWakeSelection bounded = selectWakeGuards(0.0, 0.0, candidates, 99, 100.0);
	EXPECT_EQ(bounded.Guards.size(), KAI_GUARD_WAKE_MAX_GUARDS);

	// Zero guards or zero radius selects none.
	EXPECT_TRUE(selectWakeGuards(0.0, 0.0, candidates, 0, 100.0).Guards.empty());
	EXPECT_TRUE(selectWakeGuards(0.0, 0.0, candidates, 2, 0.0).Guards.empty());
}

TEST(KaiGuardWake, DistanceTieBreaksOnAlias)
{
	std::vector<SKaiWakeCandidate> candidates;
	candidates.push_back(sleepingGuard(52, 10.0, 0.0));
	candidates.push_back(sleepingGuard(50, -10.0, 0.0));
	candidates.push_back(sleepingGuard(51, 0.0, 10.0));

	const SKaiWakeSelection selection = selectWakeGuards(0.0, 0.0, candidates, 2, 50.0);
	ASSERT_EQ(selection.Guards.size(), 2u);
	EXPECT_EQ(selection.Guards[0], 50u);
	EXPECT_EQ(selection.Guards[1], 51u);
}

TEST(KaiGuardWake, DuplicateAlarmSuppressed)
{
	CKaiGuardWakes wakes;
	EXPECT_TRUE(wakes.beginEpisode(100, 0.0, 0.0, KAI_WAKE_COMBAT, 1000, 600, 1800));
	EXPECT_TRUE(wakes.isEpisodeActive(100, 1000));
	// Repeated alarm ticks of the same episode do not start a second episode.
	EXPECT_FALSE(wakes.beginEpisode(100, 0.0, 0.0, KAI_WAKE_COMBAT, 1010, 600, 1800));
	EXPECT_FALSE(wakes.beginEpisode(100, 0.0, 0.0, KAI_WAKE_COMBAT, 1020, 600, 1800));
	EXPECT_EQ(wakes.activeEpisodeCount(), 1u);

	EXPECT_TRUE(wakes.addWoken(100, 201));
	EXPECT_TRUE(wakes.addWoken(100, 202));
	EXPECT_TRUE(wakes.isWoken(201));
	EXPECT_EQ(wakes.wokenCount(), 2u);

	// A second source can start its own episode, but a guard is never
	// assigned to two episodes at once.
	EXPECT_TRUE(wakes.beginEpisode(101, 0.0, 0.0, KAI_WAKE_COMBAT, 1010, 600, 1800));
	EXPECT_FALSE(wakes.addWoken(101, 201));
	EXPECT_TRUE(wakes.addWoken(101, 203));
	EXPECT_EQ(wakes.wokenCount(), 3u);
	uint32 source = 0;
	EXPECT_TRUE(wakes.guardEpisodeSource(201, source));
	EXPECT_EQ(source, 100u);
}

TEST(KaiGuardWake, EndEpisodeReleasesAndCoolsDown)
{
	CKaiGuardWakes wakes;
	EXPECT_TRUE(wakes.beginEpisode(100, 12.0, -4.0, KAI_WAKE_COMBAT, 1000, 600, 1800));
	double x = 0.0, y = 0.0;
	EXPECT_TRUE(wakes.episodePosition(100, x, y));
	EXPECT_DOUBLE_EQ(x, 12.0);
	EXPECT_DOUBLE_EQ(y, -4.0);
	EXPECT_TRUE(wakes.addWoken(100, 201));
	EXPECT_TRUE(wakes.addWoken(100, 202));

	std::vector<uint32> released;
	EXPECT_TRUE(wakes.endEpisode(100, 1100, 600, released));
	ASSERT_EQ(released.size(), 2u);
	EXPECT_EQ(released[0], 201u);
	EXPECT_EQ(released[1], 202u);
	EXPECT_FALSE(wakes.isWoken(201));
	EXPECT_EQ(wakes.activeEpisodeCount(), 0u);

	// Cooldown suppresses immediate re-alarm; after it the next alarm wakes.
	EXPECT_FALSE(wakes.beginEpisode(100, 12.0, -4.0, KAI_WAKE_COMBAT, 1200, 600, 1800));
	EXPECT_FALSE(wakes.beginEpisode(100, 12.0, -4.0, KAI_WAKE_COMBAT, 1699, 600, 1800));
	EXPECT_TRUE(wakes.beginEpisode(100, 12.0, -4.0, KAI_WAKE_COMBAT, 1700, 600, 1800));
	EXPECT_TRUE(wakes.addWoken(100, 201));
}

TEST(KaiGuardWake, ExpiredEpisodeReleasesItsGuards)
{
	CKaiGuardWakes wakes;
	EXPECT_TRUE(wakes.beginEpisode(100, 0.0, 0.0, KAI_WAKE_COMBAT, 1000, 600, 1800));
	EXPECT_TRUE(wakes.addWoken(100, 201));
	EXPECT_TRUE(wakes.addWoken(100, 202));

	std::vector<uint32> released;
	EXPECT_FALSE(wakes.expireEpisodes(2799, released));
	EXPECT_TRUE(released.empty());
	EXPECT_TRUE(wakes.expireEpisodes(2800, released));
	ASSERT_EQ(released.size(), 2u);
	EXPECT_EQ(released[0], 201u);
	EXPECT_EQ(released[1], 202u);
	EXPECT_FALSE(wakes.isEpisodeActive(100, 2800));
	EXPECT_FALSE(wakes.isWoken(201));
}

TEST(KaiGuardWake, EpisodeKeepsAlarmKind)
{
	CKaiGuardWakes wakes;
	ASSERT_TRUE(wakes.beginEpisode(100, 1.0, 2.0, KAI_WAKE_HOLD, 1000, 600, 1800));
	EKaiWakeKind kind = KAI_WAKE_COMBAT;
	EXPECT_TRUE(wakes.episodeKind(100, kind));
	EXPECT_EQ(kind, KAI_WAKE_HOLD);
	EXPECT_FALSE(wakes.episodeKind(999, kind));
}

TEST(KaiGuardWake, ForgetGuardDropsAssignment)
{
	CKaiGuardWakes wakes;
	EXPECT_TRUE(wakes.beginEpisode(100, 0.0, 0.0, KAI_WAKE_COMBAT, 1000, 600, 1800));
	EXPECT_TRUE(wakes.addWoken(100, 201));
	wakes.forgetGuard(201);
	EXPECT_FALSE(wakes.isWoken(201));
	EXPECT_EQ(wakes.wokenCount(), 0u);
	EXPECT_TRUE(wakes.addWoken(100, 201));
}

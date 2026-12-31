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

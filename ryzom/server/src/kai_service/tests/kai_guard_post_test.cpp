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

// NPC-64: guard leaves the post on fight, returns to the nearest valid slot
// after the attack ends.

#include "stdpch.h"
#include "kai_guard_post.h"

#include <gtest/gtest.h>

using namespace KAI_SCHEDULE;
using namespace KAI_FREEPOINT;
using namespace KAI_GUARD_POST;

namespace
{
	// Waypoint intern order: wp_post = 1, wp_fire = 2, wp_well = 3.
	const char *TableGuard =
		"08:00;12:00;work;wp_post;town\n"
		"12:00;13:00;eat;wp_fire;town\n"
		"13:00;18:00;chat;wp_well;town\n";
}

TEST(KaiGuardPost, FightFromPostReturnsToPost)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableGuard, "guard.sched", table, error)) << error;

	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	ASSERT_TRUE(spots.addSpot(100, 2));
	ASSERT_TRUE(spots.addSpot(100, 3));

	CKaiRoutineController guard;
	guard.setSchedule(&table, 42);
	guard.setFreepoints(&spots, 100);

	CKaiGuardPosts posts;
	posts.registerGuard(42, &guard);

	// At the post: 10:30 (18900) lies inside the work slot 08:00-12:00, spot 1.
	ASSERT_EQ(guard.deriveAt(630, KAI_DAY_WORKDAY, 18900), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_EQ(guard.heldSpot(), (uint32)1);

	// Fight starts: leaves the post, spot goes into retention grace.
	ASSERT_EQ(posts.fightBegin(42, 19000), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	ASSERT_TRUE(posts.inFight(42));
	ASSERT_FALSE(guard.hasSlot());
	ASSERT_EQ(guard.heldSpot(), (uint32)0);
	ASSERT_TRUE(spots.isReservedBy(100, 1, 42, 19000));
	// A second fight event is a no-op.
	ASSERT_EQ(posts.fightBegin(42, 19050), CKaiRoutineController::KAI_ROUTINE_NONE);

	// Boundaries do nothing while engaged (12:00 eat slot not entered).
	ASSERT_EQ(posts.onBoundary(42, 720, KAI_DAY_WORKDAY, 21600), CKaiRoutineController::KAI_ROUTINE_NONE);
	ASSERT_FALSE(guard.hasSlot());
	ASSERT_EQ(spots.ownerOf(100, 2, 21600), KAI_FREEPOINT_FREE);

	// Attack ends at 10:30, inside the duty slot: returns to the post.
	ASSERT_EQ(posts.fightEnd(42, 630, KAI_DAY_WORKDAY, 21600), CKaiRoutineController::KAI_ROUTINE_RESUMED);
	ASSERT_FALSE(posts.inFight(42));
	ASSERT_TRUE(guard.hasSlot());
	ASSERT_EQ(guard.slot().Row->Activity, (uint8)KAI_ACT_WORK);
	ASSERT_EQ(guard.slot().Row->Waypoint, (uint16)1);
	ASSERT_EQ(guard.heldSpot(), (uint32)1);
	ASSERT_TRUE(spots.isHeldBy(100, 1, 42, 21600));

	// Fight again, attack ends at 13:30: the nearest valid slot is the chat
	// slot, not the post.
	ASSERT_EQ(posts.fightBegin(42, 21700), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	ASSERT_EQ(posts.fightEnd(42, 810, KAI_DAY_WORKDAY, 24300), CKaiRoutineController::KAI_ROUTINE_RESUMED);
	ASSERT_EQ(guard.slot().Row->Activity, (uint8)KAI_ACT_CHAT);
	ASSERT_EQ(guard.heldSpot(), (uint32)3);
}

TEST(KaiGuardPost, FightInGapReturnsToNothing)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableGuard, "guard.sched", table, error)) << error;

	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	ASSERT_TRUE(spots.addSpot(100, 2));
	ASSERT_TRUE(spots.addSpot(100, 3));

	CKaiRoutineController guard;
	guard.setSchedule(&table, 42);
	guard.setFreepoints(&spots, 100);

	CKaiGuardPosts posts;
	posts.registerGuard(42, &guard);
	ASSERT_EQ(guard.deriveAt(780, KAI_DAY_WORKDAY, 23400), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT); // chat slot

	// Fight from the chat spot; attack ends at 18:30, after the last slot:
	// the guard resumes (RESUMED) but into no slot, so it holds no spot.
	ASSERT_EQ(posts.fightBegin(42, 23450), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);
	ASSERT_TRUE(spots.isReservedBy(100, 3, 42, 23450));
	ASSERT_EQ(posts.fightEnd(42, 1110, KAI_DAY_WORKDAY, 33300), CKaiRoutineController::KAI_ROUTINE_RESUMED);
	ASSERT_FALSE(posts.inFight(42));
	ASSERT_FALSE(guard.hasSlot());
	ASSERT_EQ(guard.heldSpot(), (uint32)0);
	// A further attack_end without a fight is a no-op.
	ASSERT_EQ(posts.fightEnd(42, 1110, KAI_DAY_WORKDAY, 33400), CKaiRoutineController::KAI_ROUTINE_NONE);
}

TEST(KaiGuardPost, DespawnReleasesPostAndClearsFight)
{
	SKaiSchedule table;
	std::string error;
	ASSERT_TRUE(parseTable(TableGuard, "guard.sched", table, error)) << error;

	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));

	CKaiRoutineController guard;
	guard.setSchedule(&table, 42);
	guard.setFreepoints(&spots, 100);

	CKaiGuardPosts posts;
	posts.registerGuard(42, &guard);
	ASSERT_EQ(guard.deriveAt(630, KAI_DAY_WORKDAY, 18900), CKaiRoutineController::KAI_ROUTINE_ENTER_SLOT);
	ASSERT_EQ(posts.fightBegin(42, 19000), CKaiRoutineController::KAI_ROUTINE_INTERRUPTED);

	// Despawn while engaged: routine stopped, engaged flag cleared, the post
	// spot is reserved by grace and frees afterwards.
	ASSERT_EQ(posts.despawn(42, 19200), CKaiRoutineController::KAI_ROUTINE_STOPPED);
	ASSERT_FALSE(posts.inFight(42));
	ASSERT_TRUE(posts.isRegistered(42));
	ASSERT_TRUE(spots.isReservedBy(100, 1, 42, 19200));
	ASSERT_EQ(spots.ownerOf(100, 1, 19501), KAI_FREEPOINT_FREE);

	// Unknown aliases do nothing; unregister drops the guard.
	ASSERT_EQ(posts.fightBegin(7, 19200), CKaiRoutineController::KAI_ROUTINE_NONE);
	ASSERT_EQ(posts.fightEnd(7, 630, KAI_DAY_WORKDAY, 19200), CKaiRoutineController::KAI_ROUTINE_NONE);
	ASSERT_EQ(posts.despawn(7, 19200), CKaiRoutineController::KAI_ROUTINE_NONE);
	posts.unregisterGuard(42);
	ASSERT_FALSE(posts.isRegistered(42));
	ASSERT_EQ(posts.registeredCount(), (size_t)0);
}

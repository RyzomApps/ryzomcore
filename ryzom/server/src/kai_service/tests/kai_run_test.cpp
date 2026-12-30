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

// NPC-185: run parameter ownership for danger flee and guard response.

#include "stdpch.h"
#include "kai_run.h"

#include <gtest/gtest.h>

using namespace KAI_RUN;

TEST(KaiRun, DangerFleeAddsAndRemovesOwnedRun)
{
	CKaiRunState run;
	EXPECT_FALSE(run.active());
	EXPECT_FALSE(run.ownsParameter());

	EXPECT_EQ(run.begin(KAI_RUN_REASON_DANGER_FLEE, false), KAI_RUN_ACTION_ADD);
	EXPECT_TRUE(run.active());
	EXPECT_TRUE(run.ownsParameter());
	EXPECT_EQ(run.reasons(), (uint8)KAI_RUN_REASON_DANGER_FLEE);

	// Repeated begin for the same reason changes nothing.
	EXPECT_EQ(run.begin(KAI_RUN_REASON_DANGER_FLEE, true), KAI_RUN_ACTION_NONE);
	EXPECT_TRUE(run.ownsParameter());

	// Arrival or release outside a fight removes immediately.
	EXPECT_EQ(run.end(KAI_RUN_REASON_DANGER_FLEE, false), KAI_RUN_ACTION_REMOVE);
	EXPECT_FALSE(run.active());
	EXPECT_FALSE(run.ownsParameter());
	EXPECT_FALSE(run.stopPending());
}

TEST(KaiRun, ExistingSourceRunIsKept)
{
	CKaiRunState run;
	EXPECT_EQ(run.begin(KAI_RUN_REASON_GUARD_FIGHT, true), KAI_RUN_ACTION_NONE);
	EXPECT_TRUE(run.active());
	EXPECT_FALSE(run.ownsParameter());

	// KAI never removes a parameter it did not add.
	EXPECT_EQ(run.end(KAI_RUN_REASON_GUARD_FIGHT, false), KAI_RUN_ACTION_NONE);
	EXPECT_FALSE(run.active());
	EXPECT_FALSE(run.ownsParameter());
	EXPECT_EQ(run.flush(), KAI_RUN_ACTION_NONE);
}

TEST(KaiRun, OverlappingReasonsShareOneParameter)
{
	CKaiRunState run;
	EXPECT_EQ(run.begin(KAI_RUN_REASON_DANGER_FLEE, false), KAI_RUN_ACTION_ADD);
	EXPECT_EQ(run.begin(KAI_RUN_REASON_GUARD_RESPONSE, false), KAI_RUN_ACTION_NONE);
	EXPECT_EQ(run.reasons(), (uint8)(KAI_RUN_REASON_DANGER_FLEE | KAI_RUN_REASON_GUARD_RESPONSE));

	// First reason ending keeps the parameter for the second one.
	EXPECT_EQ(run.end(KAI_RUN_REASON_DANGER_FLEE, false), KAI_RUN_ACTION_NONE);
	EXPECT_TRUE(run.active());
	EXPECT_TRUE(run.ownsParameter());
	EXPECT_EQ(run.end(KAI_RUN_REASON_GUARD_RESPONSE, false), KAI_RUN_ACTION_REMOVE);
	EXPECT_FALSE(run.active());
}

TEST(KaiRun, StopWaitsForFightEnd)
{
	CKaiRunState run;
	EXPECT_EQ(run.begin(KAI_RUN_REASON_DANGER_FLEE, false), KAI_RUN_ACTION_ADD);
	EXPECT_EQ(run.end(KAI_RUN_REASON_DANGER_FLEE, true), KAI_RUN_ACTION_DEFER);
	EXPECT_FALSE(run.active());
	EXPECT_TRUE(run.ownsParameter());
	EXPECT_TRUE(run.stopPending());

	// Repeated flush or end does nothing until the deferred remove runs once.
	EXPECT_EQ(run.flush(), KAI_RUN_ACTION_REMOVE);
	EXPECT_FALSE(run.ownsParameter());
	EXPECT_FALSE(run.stopPending());
	EXPECT_EQ(run.flush(), KAI_RUN_ACTION_NONE);
}

TEST(KaiRun, NewReasonCancelsDeferredStop)
{
	CKaiRunState run;
	EXPECT_EQ(run.begin(KAI_RUN_REASON_DANGER_FLEE, false), KAI_RUN_ACTION_ADD);
	EXPECT_EQ(run.end(KAI_RUN_REASON_DANGER_FLEE, true), KAI_RUN_ACTION_DEFER);

	// Another urgent reason starts while the stop is pending: reuse running.
	EXPECT_EQ(run.begin(KAI_RUN_REASON_GUARD_RESPONSE, false), KAI_RUN_ACTION_NONE);
	EXPECT_TRUE(run.active());
	EXPECT_TRUE(run.ownsParameter());
	EXPECT_FALSE(run.stopPending());
	EXPECT_EQ(run.flush(), KAI_RUN_ACTION_NONE);
	EXPECT_EQ(run.end(KAI_RUN_REASON_GUARD_RESPONSE, false), KAI_RUN_ACTION_REMOVE);
}

TEST(KaiRun, ResetRemovesOwnedRunAndClearsPending)
{
	CKaiRunState run;
	EXPECT_EQ(run.reset(), KAI_RUN_ACTION_NONE);
	EXPECT_EQ(run.begin(KAI_RUN_REASON_GUARD_RESPONSE, false), KAI_RUN_ACTION_ADD);
	EXPECT_EQ(run.reset(), KAI_RUN_ACTION_REMOVE);
	EXPECT_FALSE(run.active());
	EXPECT_FALSE(run.ownsParameter());
	EXPECT_FALSE(run.stopPending());
	EXPECT_EQ(run.reset(), KAI_RUN_ACTION_NONE);

	// Reset of a source-owned run removes nothing.
	EXPECT_EQ(run.begin(KAI_RUN_REASON_GUARD_FIGHT, true), KAI_RUN_ACTION_NONE);
	EXPECT_EQ(run.reset(), KAI_RUN_ACTION_NONE);
	EXPECT_FALSE(run.active());
}

TEST(KaiRun, UnknownOrNoneReasonIsIgnored)
{
	CKaiRunState run;
	EXPECT_EQ(run.begin(KAI_RUN_REASON_NONE, false), KAI_RUN_ACTION_NONE);
	EXPECT_EQ(run.end(KAI_RUN_REASON_NONE, false), KAI_RUN_ACTION_NONE);
	EXPECT_EQ(run.end(KAI_RUN_REASON_DANGER_FLEE, false), KAI_RUN_ACTION_NONE);
	EXPECT_FALSE(run.active());
	EXPECT_FALSE(run.ownsParameter());
}

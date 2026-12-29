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

// NPC-133: viewer reaction gating and fight outcome emote decisions.

#include "stdpch.h"
#include "kai_emote_events.h"

#include <gtest/gtest.h>

using namespace KAI_EMOTE_EVENTS;

TEST(KaiEmoteEvents, ViewerArrivalOnlyOnFirstReach)
{
	EXPECT_TRUE(viewerArrivalDue(true, false));
	EXPECT_FALSE(viewerArrivalDue(true, true));
	EXPECT_FALSE(viewerArrivalDue(false, false));
	EXPECT_FALSE(viewerArrivalDue(false, true));
}

TEST(KaiEmoteEvents, ViewerRepeatGate)
{
	// Not watching, not arrived, zero interval or no scheduled tick: no repeat.
	EXPECT_FALSE(viewerRepeatDue(false, true, 100, 200, 15));
	EXPECT_FALSE(viewerRepeatDue(true, false, 100, 200, 15));
	EXPECT_FALSE(viewerRepeatDue(true, true, 100, 200, 0));
	EXPECT_FALSE(viewerRepeatDue(true, true, 0, 200, 15));
	// Before and at the scheduled tick.
	EXPECT_FALSE(viewerRepeatDue(true, true, 150, 149, 15));
	EXPECT_TRUE(viewerRepeatDue(true, true, 150, 150, 15));
	EXPECT_TRUE(viewerRepeatDue(true, true, 150, 151, 15));
}

TEST(KaiEmoteEvents, ViewerReactionAlternatesDeterministically)
{
	for (uint32 alias = 1; alias <= 4; ++alias)
	{
		for (uint32 eventId = 1; eventId <= 4; ++eventId)
		{
			const EKaiViewerReaction first = viewerReaction(alias, eventId, 0);
			const EKaiViewerReaction second = viewerReaction(alias, eventId, 1);
			EXPECT_NE(first, second);
			EXPECT_EQ(first, viewerReaction(alias, eventId, 0));
			EXPECT_EQ(second, viewerReaction(alias, eventId, 1));
			EXPECT_EQ(first, viewerReaction(alias, eventId, 2));
			EXPECT_EQ(viewerStartMood(alias, eventId) != 0 ? VIEWER_FEAR : VIEWER_POINT, first);
		}
	}
	// The hash is deterministic and changes with alias, event and step.
	EXPECT_EQ(viewerHash(7, 3, 1), viewerHash(7, 3, 1));
	EXPECT_NE(viewerHash(7, 3, 1), viewerHash(8, 3, 1));
	EXPECT_NE(viewerHash(7, 3, 1), viewerHash(7, 4, 1));
	EXPECT_NE(viewerHash(7, 3, 1), viewerHash(7, 3, 2));
}

TEST(KaiEmoteEvents, FightEmoteDecisions)
{
	// Kill with a survivor: victory; no loss: no grief.
	SFightEmoteDecision d = decideFightEmotes(true, 3, 3);
	EXPECT_TRUE(d.Victory);
	EXPECT_FALSE(d.Grief);

	// Killed and lost bots with survivors: both victory and grief.
	d = decideFightEmotes(true, 3, 2);
	EXPECT_TRUE(d.Victory);
	EXPECT_TRUE(d.Grief);

	// Only attacked, lost a bot, still alive: grief only.
	d = decideFightEmotes(false, 3, 2);
	EXPECT_FALSE(d.Victory);
	EXPECT_TRUE(d.Grief);

	// Only attacked without loss: nothing.
	d = decideFightEmotes(false, 3, 3);
	EXPECT_FALSE(d.Victory);
	EXPECT_FALSE(d.Grief);

	// Whole group wiped: no bot left to animate.
	d = decideFightEmotes(true, 2, 0);
	EXPECT_FALSE(d.Victory);
	EXPECT_FALSE(d.Grief);

	// Single-bot group that dies leaves no survivor.
	d = decideFightEmotes(true, 1, 0);
	EXPECT_FALSE(d.Victory);
	EXPECT_FALSE(d.Grief);

	// No fight snapshot (startAlive 0): no grief.
	d = decideFightEmotes(false, 0, 1);
	EXPECT_FALSE(d.Victory);
	EXPECT_FALSE(d.Grief);
}

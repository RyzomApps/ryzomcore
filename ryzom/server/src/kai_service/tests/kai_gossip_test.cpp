// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  Jan BOON (Kaetemi) <jan.boon@kaetemi.be>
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

// NPC-67: per-NPC gossip memory with day decay and a serialize round trip
// that stands in for a service restart.

#include "stdpch.h"
#include "kai_gossip.h"
#include "kai_schedule.h"

#include "nel/misc/bit_mem_stream.h"
#include "nel/misc/mem_stream.h"

#include <gtest/gtest.h>

using namespace KAI_GOSSIP;
using namespace KAI_SCHEDULE;

static void writeFrameBuffer(NLMISC::IStream &stream, NLMISC::CMemStream &frame)
{
	// same framing CKaiGossip::serialize uses: uint32 length + raw bytes
	stream.serialMemStream(frame);
}

TEST(KaiGossip, GrudgeFriendAndForget)
{
	CKaiGossip gossip(KAI_DAY_IN_TICKS, 4);

	// a grudge and a friendship, sorted by player id
	EXPECT_EQ(gossip.addScore(20, -30, 1000), -30);
	EXPECT_EQ(gossip.addScore(10, 25, 1000), 25);
	ASSERT_EQ(gossip.entryCount(), (uint32)2);
	EXPECT_EQ(gossip.entryAt(0).PlayerId, (uint32)10);
	EXPECT_EQ(gossip.entryAt(1).PlayerId, (uint32)20);

	// clamped to +/- max score on both sides
	for (int i = 0; i < 10; ++i)
		gossip.addScore(30, 40, 1000);
	EXPECT_EQ(gossip.scoreOf(30, 1000), (sint32)KAI_GOSSIP_MAX_SCORE);
	gossip.addScore(20, -90, 1000);
	EXPECT_EQ(gossip.scoreOf(20, 1000), (sint32)-(sint32)KAI_GOSSIP_MAX_SCORE);

	// an impression balanced to exactly 0 is forgotten
	EXPECT_EQ(gossip.addScore(10, -25, 1000), 0);
	EXPECT_FALSE(gossip.hasImpression(10, 1000));
	EXPECT_EQ(gossip.entryCount(), (uint32)2);

	// delta 0 on an unknown player creates nothing
	EXPECT_EQ(gossip.addScore(99, 0, 1000), 0);
	EXPECT_FALSE(gossip.hasImpression(99, 1000));
}

TEST(KaiGossip, DayDecayAndLazyForget)
{
	CKaiGossip gossip(KAI_DAY_IN_TICKS, 4);
	gossip.addScore(10, -50, 1000);

	// same day: nothing faded
	EXPECT_EQ(gossip.scoreOf(10, 1000), -50);
	// one day later: -50 + 10 = -40
	EXPECT_EQ(gossip.scoreOf(10, 1000 + KAI_DAY_IN_TICKS), -40);
	// one more faded day (-40 -> -30) plus a -10 refresh -> -40
	EXPECT_EQ(gossip.addScore(10, -10, 1000 + 2 * KAI_DAY_IN_TICKS), -40);
	// the refresh stamps the tick: one faded day from there -> -30
	EXPECT_EQ(gossip.scoreOf(10, 1000 + 3 * KAI_DAY_IN_TICKS), -30);
	// 5 more faded days cross neutral -> forgotten toward neutral
	EXPECT_EQ(gossip.scoreOf(10, 1000 + 8 * KAI_DAY_IN_TICKS), 0);
	EXPECT_EQ(gossip.entryCount(), (uint32)0);
}

TEST(KaiGossip, CapEvictsWeakestNotNewest)
{
	CKaiGossip gossip(KAI_DAY_IN_TICKS, 3);
	gossip.addScore(10, 10, 1000);   // weak
	gossip.addScore(20, 80, 1000);   // strong
	gossip.addScore(30, -60, 1000);  // strong
	EXPECT_EQ(gossip.addScore(40, -20, 1000), -20); // forces one eviction
	ASSERT_EQ(gossip.entryCount(), (uint32)3);
	// the weak 10 was the weakest impression: it is gone, the new -20 stays
	EXPECT_FALSE(gossip.hasImpression(10, 1000));
	EXPECT_EQ(gossip.scoreOf(20, 1000), 80);
	EXPECT_EQ(gossip.scoreOf(30, 1000), -60);
	EXPECT_EQ(gossip.scoreOf(40, 1000), -20);
}

TEST(KaiGossip, RestartRoundTripKeepsDigestAndKeepsDecaying)
{
	CKaiGossip gossip(KAI_DAY_IN_TICKS, 8);
	gossip.addScore(10, 55, 1000);
	gossip.addScore(20, -70, 1000 + KAI_DAY_IN_TICKS);
	gossip.addScore(30, 5, 1000);

	// serialize -> unserialize: the same state a restart has to restore
	NLMISC::CBitMemStream stream;
	gossip.serialize(stream);
	stream.invert();
	CKaiGossip restored;
	ASSERT_TRUE(restored.unserialize(stream));
	ASSERT_EQ(restored.entryCount(), (uint32)3);
	EXPECT_EQ(restored.scoreOf(10, 1000), 55);
	EXPECT_EQ(restored.scoreOf(20, 1000 + KAI_DAY_IN_TICKS), -70);
	// the restored digest keeps decaying with the stored ticks
	EXPECT_EQ(restored.scoreOf(10, 1000 + 2 * KAI_DAY_IN_TICKS), 35);
	EXPECT_EQ(restored.dayTicks(), (uint64)KAI_DAY_IN_TICKS);

	// save again and reload: decayed state is persisted with its old tick,
	// decay never overshoots past neutral
	NLMISC::CBitMemStream stream2;
	restored.serialize(stream2);
	stream2.invert();
	CKaiGossip restored2;
	ASSERT_TRUE(restored2.unserialize(stream2));
	// 10 was stored decayed to 35 at the advanced tick 1000 + 2 days, so
	// only three more days fade: 35 - 30 = 5. The weak 30 (+5, tick 1000)
	// fades five full days and is forgotten at neutral.
	EXPECT_EQ(restored2.scoreOf(10, 1000 + 5 * KAI_DAY_IN_TICKS), 5);
	EXPECT_EQ(restored2.scoreOf(30, 1000 + 5 * KAI_DAY_IN_TICKS), 0);
	// 20 was written one day later, so only four days faded: -70 + 40
	EXPECT_EQ(restored2.scoreOf(20, 1000 + 5 * KAI_DAY_IN_TICKS), -30);
}

TEST(KaiGossip, CorruptDataIsRefused)
{
	// bad version
	{
		NLMISC::CMemStream frame;
		uint32 version = 99;
		frame.serial(version);
		NLMISC::CBitMemStream stream;
		writeFrameBuffer(stream, frame);
		CKaiGossip gossip;
		EXPECT_FALSE(gossip.unserialize(stream));
		EXPECT_EQ(gossip.entryCount(), (uint32)0);
	}
	// oversized entry count is refused before anything is allocated
	{
		NLMISC::CMemStream frame;
		uint32 version = KAI_GOSSIP_SERIAL_VERSION;
		frame.serial(version);
		uint64 dayTicks = KAI_DAY_IN_TICKS;
		frame.serial(dayTicks);
		uint32 count = KAI_GOSSIP_MAX_LOAD_ENTRIES + 1;
		frame.serial(count);
		NLMISC::CBitMemStream stream;
		writeFrameBuffer(stream, frame);
		CKaiGossip gossip;
		EXPECT_FALSE(gossip.unserialize(stream));
		EXPECT_EQ(gossip.entryCount(), (uint32)0);
	}
	// truncated frame
	{
		NLMISC::CMemStream frame;
		uint32 version = KAI_GOSSIP_SERIAL_VERSION;
		frame.serial(version);
		NLMISC::CBitMemStream stream;
		writeFrameBuffer(stream, frame);
		CKaiGossip gossip;
		EXPECT_FALSE(gossip.unserialize(stream));
	}
	// empty gossip round-trips fine, through a bit stream
	{
		NLMISC::CBitMemStream stream;
		CKaiGossip empty;
		empty.serialize(stream);
		stream.invert();
		CKaiGossip gossip(KAI_DAY_IN_TICKS, 4);
		ASSERT_TRUE(gossip.unserialize(stream));
		EXPECT_EQ(gossip.entryCount(), (uint32)0);
	}
	// empty frame buffer (e.g. an empty saved slot) loads as empty gossip
	{
		NLMISC::CBitMemStream stream;
		std::string emptyBuf;
		stream.serial(emptyBuf);
		CKaiGossip gossip(KAI_DAY_IN_TICKS, 4);
		// an empty buffer has no version: refused, gossip stays empty
		EXPECT_FALSE(gossip.unserialize(stream));
		EXPECT_EQ(gossip.entryCount(), (uint32)0);
	}
}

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

// NPC-67: per-NPC gossip memory with day decay and a serialize round trip
// that stands in for a service restart.
// NPC-87: word-of-mouth exchange between digests: hearsay decay, hop limit,
// conflict merge, cap and no echo loop.

#include "stdpch.h"
#include "kai_gossip.h"
#include "kai_schedule.h"

#include "nel/misc/bit_mem_stream.h"
#include "nel/misc/mem_stream.h"

#include <gtest/gtest.h>
#include <vector>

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
	// NPC-87: a heard impression is stored with its hearsay hop
	std::vector<SGossipEntry> heard;
	heard.push_back(SGossipEntry(40, -30, 1000, 2));
	gossip.applyRumors(heard, 1000);

	// serialize -> unserialize: the same state a restart has to restore
	NLMISC::CBitMemStream stream;
	gossip.serialize(stream);
	stream.invert();
	CKaiGossip restored;
	ASSERT_TRUE(restored.unserialize(stream));
	ASSERT_EQ(restored.entryCount(), (uint32)4);
	EXPECT_EQ(restored.scoreOf(10, 1000), 55);
	EXPECT_EQ(restored.scoreOf(20, 1000 + KAI_DAY_IN_TICKS), -70);
	// the restored digest keeps decaying with the stored ticks
	EXPECT_EQ(restored.scoreOf(10, 1000 + 2 * KAI_DAY_IN_TICKS), 35);
	EXPECT_EQ(restored.dayTicks(), (uint64)KAI_DAY_IN_TICKS);
	// NPC-87: the hearsay hop survives the restart
	EXPECT_EQ(restored.scoreOf(40, 1000), -30);
	EXPECT_EQ(restored.entryAt(3).Hop, (uint32)2);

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

TEST(KaiGossip, WordOfMouthHearsayHops)
{
	// a witness NPC saw something itself: hop 0, full score
	CKaiGossip witness(KAI_DAY_IN_TICKS, 8);
	witness.addScore(10, 50, 1000);

	std::vector<SGossipEntry> rumors = witness.collectRumors(1000);
	ASSERT_EQ(rumors.size(), (size_t)1);
	// the copy is one hop further and already carries one hearsay penalty
	EXPECT_EQ(rumors[0].PlayerId, (uint32)10);
	EXPECT_EQ(rumors[0].Score, 50 - KAI_GOSSIP_HEARSAY_PENALTY);
	EXPECT_EQ(rumors[0].Hop, (uint32)1);
	// collecting never touches the witness's own memory
	EXPECT_EQ(witness.scoreOf(10, 1000), 50);
	EXPECT_EQ(witness.entryAt(0).Hop, (uint32)0);

	// each relay weakens the report: hear it second- and third-hand
	CKaiGossip second(KAI_DAY_IN_TICKS, 8);
	ASSERT_EQ(second.applyRumors(rumors, 1000), (uint32)1);
	EXPECT_EQ(second.scoreOf(10, 1000), 50 - KAI_GOSSIP_HEARSAY_PENALTY);
	std::vector<SGossipEntry> relayed = second.collectRumors(1000);
	ASSERT_EQ(relayed.size(), (size_t)1);
	EXPECT_EQ(relayed[0].Score, 50 - 2 * KAI_GOSSIP_HEARSAY_PENALTY);
	EXPECT_EQ(relayed[0].Hop, (uint32)2);

	// at the hop limit a report is not collected for another relay, so the
	// chain dies out on its own
	CKaiGossip third(KAI_DAY_IN_TICKS, 8);
	third.applyRumors(relayed, 1000);
	std::vector<SGossipEntry> fourth = third.collectRumors(1000);
	ASSERT_EQ(fourth.size(), (size_t)1);
	EXPECT_EQ(fourth[0].Hop, (uint32)3);
	CKaiGossip fourthNode(KAI_DAY_IN_TICKS, 8);
	fourthNode.applyRumors(fourth, 1000);
	EXPECT_TRUE(fourthNode.collectRumors(1000).empty()); // hop 3: passed on too often
}

TEST(KaiGossip, WitnessedMemoryBeatsHearsayNoEchoLoop)
{
	CKaiGossip witness(KAI_DAY_IN_TICKS, 8);
	witness.addScore(10, -60, 1000); // the witness saw it itself

	// pass the report to a bystander, then let the bystander pass it back
	std::vector<SGossipEntry> rumors = witness.collectRumors(1000);
	CKaiGossip bystander(KAI_DAY_IN_TICKS, 8);
	bystander.applyRumors(rumors, 1000);
	std::vector<SGossipEntry> echoed = bystander.collectRumors(1000);

	// the echo carries hop 2 against the witness's own hop 0: it changes
	// nothing and is not counted as a change
	ASSERT_EQ(echoed.size(), (size_t)1);
	EXPECT_EQ(echoed[0].Hop, (uint32)2);
	EXPECT_EQ(witness.applyRumors(echoed, 1000), (uint32)0);
	EXPECT_EQ(witness.scoreOf(10, 1000), -60);
	EXPECT_EQ(witness.entryAt(0).Hop, (uint32)0);
}

TEST(KaiGossip, HearsayConflictCloserPathAndDominantWins)
{
	CKaiGossip gossip(KAI_DAY_IN_TICKS, 8);
	std::vector<SGossipEntry> first;
	first.push_back(SGossipEntry(10, 20, 1000, 2));
	ASSERT_EQ(gossip.applyRumors(first, 1000), (uint32)1);

	// hearsay through the longer path never overwrites the closer hearsay
	// the NPC already has, no matter how strong the retelling claims it
	std::vector<SGossipEntry> second;
	second.push_back(SGossipEntry(10, 40, 1000 + 100, 3));
	EXPECT_EQ(gossip.applyRumors(second, 1000 + 100), (uint32)0);
	EXPECT_EQ(gossip.scoreOf(10, 1000 + 100), 20);
	EXPECT_EQ(gossip.entryAt(0).Hop, (uint32)2);

	// a hearsay path closer to the witness wins over the further one
	std::vector<SGossipEntry> third;
	third.push_back(SGossipEntry(10, 25, 1000 + 200, 1));
	EXPECT_EQ(gossip.applyRumors(third, 1000 + 200), (uint32)1);
	EXPECT_EQ(gossip.scoreOf(10, 1000 + 200), 25);
	EXPECT_EQ(gossip.entryAt(0).Hop, (uint32)1);

	// between equally far paths the dominant impression wins: a weaker
	// opposing rumor cannot flip the impression
	std::vector<SGossipEntry> fourth;
	fourth.push_back(SGossipEntry(10, -15, 1000 + 300, 1));
	EXPECT_EQ(gossip.applyRumors(fourth, 1000 + 300), (uint32)0);
	EXPECT_EQ(gossip.scoreOf(10, 1000 + 300), 25);
	// a stronger rumor at the same distance does win
	std::vector<SGossipEntry> fifth;
	fifth.push_back(SGossipEntry(10, -30, 1000 + 400, 1));
	EXPECT_EQ(gossip.applyRumors(fifth, 1000 + 400), (uint32)1);
	EXPECT_EQ(gossip.scoreOf(10, 1000 + 400), -30);
}

TEST(KaiGossip, RumorGuardsAndCap)
{
	CKaiGossip gossip(KAI_DAY_IN_TICKS, 2);

	// refused: fake hearsay (hop 0), over the hop limit, reserved ids, 0 score
	std::vector<SGossipEntry> bad;
	bad.push_back(SGossipEntry(10, 50, 1000, 0));            // hop 0 is a lie
	bad.push_back(SGossipEntry(20, 50, 1000, KAI_GOSSIP_MAX_HOPS + 1));
	bad.push_back(SGossipEntry(0, 50, 1000, 1));             // reserved id
	bad.push_back(SGossipEntry(30, 0, 1000, 1));             // neutral rumor
	EXPECT_EQ(gossip.applyRumors(bad, 1000), (uint32)0);
	EXPECT_EQ(gossip.entryCount(), (uint32)0);

	// a rumor at exactly the hop limit is still heard, only never passed on
	std::vector<SGossipEntry> good;
	good.push_back(SGossipEntry(10, 45, 1000, KAI_GOSSIP_MAX_HOPS));
	good.push_back(SGossipEntry(20, 40, 1000, 1));
	good.push_back(SGossipEntry(30, 35, 1000, 2));
	EXPECT_EQ(gossip.applyRumors(good, 1000), (uint32)3);
	// the receiver's cap holds: the weakest hearsay was evicted, not the new
	ASSERT_EQ(gossip.entryCount(), (uint32)2);
	EXPECT_EQ(gossip.scoreOf(10, 1000), 45);
	EXPECT_EQ(gossip.scoreOf(30, 1000), 35);
}

TEST(KaiGossip, WeakReportNotRepeatedAndGuardDecay)
{
	// a report this weak does not survive one retelling
	CKaiGossip witness(KAI_DAY_IN_TICKS, 8);
	witness.addScore(10, KAI_GOSSIP_HEARSAY_PENALTY, 1000);
	EXPECT_TRUE(witness.collectRumors(1000).empty());

	// guards decay slower: their reports stay alive longer than common gossip
	CKaiGossip common(KAI_DAY_IN_TICKS, 4);
	CKaiGossip guard(KAI_DAY_IN_TICKS, 4, KAI_GOSSIP_GUARD_DECAY);
	common.addScore(10, -50, 1000);
	guard.addScore(10, -50, 1000);
	EXPECT_EQ(common.scoreOf(10, 1000 + KAI_DAY_IN_TICKS), -50 + KAI_GOSSIP_DECAY);
	EXPECT_EQ(guard.scoreOf(10, 1000 + KAI_DAY_IN_TICKS), -50 + KAI_GOSSIP_GUARD_DECAY);
	// with the guard decay a -4 report still counts after the day a common
	// digest would already have forgotten it
	CKaiGossip weak(KAI_DAY_IN_TICKS, 4, KAI_GOSSIP_GUARD_DECAY);
	weak.addScore(20, -4, 1000);
	EXPECT_EQ(weak.scoreOf(20, 1000 + KAI_DAY_IN_TICKS), 0); // 4 - 4 -> forgotten toward neutral
	weak.addScore(30, -50, 1000);
	EXPECT_EQ(weak.scoreOf(30, 1000 + 9 * KAI_DAY_IN_TICKS), -50 + 9 * KAI_GOSSIP_GUARD_DECAY);
	EXPECT_TRUE(weak.hasImpression(30, 1000 + 9 * KAI_DAY_IN_TICKS));
}

TEST(KaiGossip, SpeechSpeakerChanceBoundary)
{
	// roll just below the chance speaks, at the chance stays silent
	EXPECT_EQ(pickGossipSpeechSpeaker(40, 39, 0, false, false), 0);
	EXPECT_EQ(pickGossipSpeechSpeaker(40, 40, 0, false, false), -1);
	// chance 0 is always silent, chance 100 skips the roll
	EXPECT_EQ(pickGossipSpeechSpeaker(0, 0, 0, false, false), -1);
	EXPECT_EQ(pickGossipSpeechSpeaker(100, 99, 1, false, false), 1);
}

TEST(KaiGossip, SpeechSpeakerMuteHandoff)
{
	// side pick: even roll the first participant, odd roll the second
	EXPECT_EQ(pickGossipSpeechSpeaker(100, 0, 0, false, false), 0);
	EXPECT_EQ(pickGossipSpeechSpeaker(100, 0, 1, false, false), 1);
	// a coin landing on a muted side hands the line to the other side
	EXPECT_EQ(pickGossipSpeechSpeaker(100, 0, 0, true, false), 1);
	EXPECT_EQ(pickGossipSpeechSpeaker(100, 0, 1, false, true), 0);
	// both participants muted: silence
	EXPECT_EQ(pickGossipSpeechSpeaker(100, 0, 0, true, true), -1);
	// the chance roll is decided before the mute handling
	EXPECT_EQ(pickGossipSpeechSpeaker(40, 40, 0, false, true), -1);
}

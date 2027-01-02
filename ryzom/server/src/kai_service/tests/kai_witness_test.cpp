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

// NPC-101: witnessed violence as a gossip entry - stored once per player,
// decays over Ryzom days, moves the greeting band, is relayed by gossip and
// survives a restart.

#include "stdpch.h"
#include "kai_witness.h"

#include "kai_attacker_memory.h"
#include "kai_gossip.h"
#include "kai_reaction.h"

#include <gtest/gtest.h>

using namespace KAI_WITNESS;
using namespace KAI_GOSSIP;
using namespace KAI_REACTION;

namespace
{
	const uint64 DAY = 43200; // KAI_DAY_IN_TICKS: one Ryzom day
}

TEST(KaiWitness, EntryStoredOnceAndDecays)
{
	CKaiGossip digest;
	EXPECT_EQ(storeWitness(digest, Attack, 7, 1000), (sint32)-45);
	EXPECT_EQ(digest.entryCount(), (uint32)1); // one entry per player
	// AUDIT-145 S4: witness memory caps at -KAI_WITNESS_MEMORY_CAP (-60).
	EXPECT_EQ(storeWitness(digest, Attack, 7, 1000), -KAI_WITNESS_MEMORY_CAP);
	EXPECT_EQ(storeWitness(digest, FightInSight, 7, 1000), -KAI_WITNESS_MEMORY_CAP);
	EXPECT_EQ(digest.entryCount(), (uint32)1);
	EXPECT_TRUE(hostile(witnessScoreOf(digest, 7, 1000)));

	// Day decay pulls the impression back toward neutral, then forgets it.
	EXPECT_EQ(witnessScoreOf(digest, 7, 1000 + 3 * DAY), (sint32)-30);
	EXPECT_EQ(witnessScoreOf(digest, 7, 1000 + 12 * DAY), (sint32)0);
	EXPECT_FALSE(digest.hasImpression(7, 1000 + 12 * DAY));
	EXPECT_EQ(digest.entryCount(), (uint32)0);

	// A player nobody hit is not hostile.
	EXPECT_FALSE(hostile(witnessScoreOf(digest, 9, 1000)));
	EXPECT_EQ(poolKey(0), (const char *)NULL);
}

TEST(KaiWitness, NoKillSoftensTheEpisodeAndLeavesAMildMark)
{
	// AUDIT-145 S4: a fight that ends without a kill softens the Attack and
	// FightInSight entry the episode wrote; one hit-and-run is not hostile.
	CKaiGossip attacker;
	EXPECT_EQ(storeWitness(attacker, Attack, 7, 1000), (sint32)-45);
	EXPECT_TRUE(hostile(witnessScoreOf(attacker, 7, 1000)));
	const sint32 ownAfter = softenNoKill(attacker, 7, Attack, 1000, 1000);
	EXPECT_EQ(ownAfter, -45 + noKillRegret(Attack));
	EXPECT_FALSE(hostile(ownAfter));
	EXPECT_TRUE(ownAfter < 0);

	CKaiGossip witness;
	EXPECT_EQ(storeWitness(witness, FightInSight, 7, 1000), (sint32)-30);
	const sint32 witnessAfter = softenNoKill(witness, 7, FightInSight, 1000, 1000);
	EXPECT_EQ(witnessAfter, -30 + noKillRegret(FightInSight));
	EXPECT_FALSE(hostile(witnessAfter));

	// A repeated hit-and-run is capped and softens every episode, so the score
	// levels off instead of pinning at the digest maximum.
	sint32 repeated = 0;
	for (int i = 0; i < 8; ++i)
	{
		const uint64 tick = 2000 + (uint64)i * 100;
		storeWitness(attacker, Attack, 7, tick);
		repeated = softenNoKill(attacker, 7, Attack, tick, tick);
	}
	EXPECT_EQ(repeated, (sint32)-38);
	EXPECT_GT(repeated, -KAI_WITNESS_MEMORY_CAP);

	// Memory from an older episode is not softened by a new one that wrote
	// nothing for this player.
	CKaiGossip old;
	storeWitness(old, Attack, 7, 1000);
	EXPECT_EQ(softenNoKill(old, 7, Attack, 2000, 2000), (sint32)-45);
}

TEST(KaiWitness, CappedWritesKeepTheEpisodeMarkerFresh)
{
	CKaiGossip digest;
	storeWitness(digest, Attack, 7, 1000);
	storeWitness(digest, Attack, 7, 1010);
	storeWitness(digest, Attack, 7, 1020);
	EXPECT_EQ(digest.entryAt(0).Score, -KAI_WITNESS_MEMORY_CAP);
	EXPECT_EQ(digest.entryAt(0).LastWriteTick, (uint64)1020);
	EXPECT_GT(-KAI_WITNESS_MEMORY_CAP, -(sint32)KAI_GOSSIP_MAX_SCORE);
}

TEST(KaiWitness, ToneOfUsesTheSameBandsAsTheGates)
{
	// NPC-172: the tone the kaiPlayerTone native answers a script with is the
	// band gate of hostile() and friendly() as one signed value.
	EXPECT_EQ(toneOf(KAI_WITNESS_HOSTILE_SCORE), (sint32)-1);
	EXPECT_EQ(toneOf(KAI_WITNESS_HOSTILE_SCORE - 100), (sint32)-1);
	EXPECT_EQ(toneOf(KAI_WITNESS_FRIENDLY_SCORE), (sint32)1);
	EXPECT_EQ(toneOf(KAI_WITNESS_FRIENDLY_SCORE + 100), (sint32)1);
	EXPECT_EQ(toneOf(0), (sint32)0);
	for (sint32 score = KAI_WITNESS_HOSTILE_SCORE + 1; score < KAI_WITNESS_FRIENDLY_SCORE; ++score)
	{
		EXPECT_EQ(toneOf(score), (sint32)0) << score;
		EXPECT_EQ(hostile(score), toneOf(score) < 0) << score;
		EXPECT_EQ(friendly(score), toneOf(score) > 0) << score;
	}

	// A real digest impression goes through the same bounds the native reads.
	CKaiGossip digest;
	storeWitness(digest, Attack, 7, 1000);
	EXPECT_EQ(toneOf(witnessScoreOf(digest, 7, 1000)), (sint32)-1);
	// What the digest forgot is neutral again.
	EXPECT_EQ(toneOf(witnessScoreOf(digest, 7, 1000 + 12 * DAY)), (sint32)0);
}

TEST(KaiWitness, GuardDigestKeepsReportsAlive)
{
	const uint64 now = 1000;
	CKaiGossip common;
	storeWitness(common, Attack, 7, now);
	CKaiGossip guard = witnessDigest();
	storeWitness(guard, Attack, 7, now);

	// Three days later the guard still remembers what a common NPC forgot.
	const sint32 commonScore = witnessScoreOf(common, 7, now + 3 * DAY);
	const sint32 guardScore = witnessScoreOf(guard, 7, now + 3 * DAY);
	EXPECT_EQ(commonScore, (sint32)-15);
	EXPECT_FALSE(hostile(commonScore));
	EXPECT_LT(guardScore, commonScore);
	EXPECT_TRUE(hostile(guardScore));
}

TEST(KaiWitness, HostileMemoryMovesTheGreetingBand)
{
	CKaiReactions reactions;
	reactions.registerNpc(40);

	// Faction fame alone never reaches the hostile band of NPC-61.
	const SKaiReaction neutral = reactions.greet(40, 7, 0, false, 1000);
	EXPECT_EQ(neutral.Kind, KAI_REACT_GREET);
	EXPECT_EQ(neutral.LineIndex, (uint8)1);

	// Three witnessed hits plus a cold faction greet in the hostile band.
	// The memory is capped at -KAI_WITNESS_MEMORY_CAP = -60, so the faction
	// fame must carry the rest: -60 + -60 = -120 crosses KAI_FAME_HOSTILE.
	CKaiGossip digest;
	storeWitness(digest, Attack, 7, 1000);
	storeWitness(digest, Attack, 7, 1100);
	storeWitness(digest, FightInSight, 7, 1200);
	const sint32 combined = combineFame(-60, witnessScoreOf(digest, 7, 1200));
	const SKaiReaction hostileGreet = reactions.greet(40, 7, combined, false, 1200);
	EXPECT_EQ(hostileGreet.Kind, KAI_REACT_GREET);
	EXPECT_EQ(hostileGreet.LineIndex, (uint8)0);

	// After the memory decays the greeting returns to the neutral band.
	const sint32 faded = combineFame(-60, witnessScoreOf(digest, 7, 1200 + 12 * DAY));
	EXPECT_EQ(faded, (sint32)-60);
	EXPECT_EQ(CKaiReactions::fameBand(faded, false), (uint8)1);

	// The combined fame stays inside the clamp of the module.
	EXPECT_EQ(combineFame(-100, -150), KAI_WITNESS_FAME_MIN);
	EXPECT_EQ(combineFame(100, 150), KAI_WITNESS_FAME_MAX);
}

TEST(KaiWitness, NeighbourLearnsItByGossip)
{
	const uint64 now = 1000;
	CKaiGossip witness = witnessDigest();
	storeWitness(witness, Attack, 7, now);

	// A guard passes what it saw on: hearsay lands one hop away, weaker.
	const std::vector<SGossipEntry> rumors = witness.collectRumors(now);
	ASSERT_EQ(rumors.size(), (size_t)1);
	EXPECT_EQ(rumors[0].Hop, (uint32)1);

	CKaiGossip neighbour;
	EXPECT_EQ(neighbour.applyRumors(rumors, now), (uint32)1);
	const sint32 heard = witnessScoreOf(neighbour, 7, now);
	// collectRumors stamps the penalty into the copy by weakening toward zero
	EXPECT_EQ(heard, (sint32)-45 + KAI_GOSSIP_HEARSAY_PENALTY);
	EXPECT_TRUE(hostile(heard));

	// The relay chain fades out: the report is not passed on past the hop limit.
	const std::vector<SGossipEntry> relayed = neighbour.collectRumors(now);
	CKaiGossip second;
	second.applyRumors(relayed, now);
	EXPECT_TRUE(hostile(witnessScoreOf(second, 7, now)));

	const std::vector<SGossipEntry> third = second.collectRumors(now);
	CKaiGossip thirdNode;
	thirdNode.applyRumors(third, now);
	EXPECT_TRUE(thirdNode.collectRumors(now).empty()); // hop 3: passed on too often

	// The witness own memory is untouched by relaying.
	EXPECT_EQ(witnessScoreOf(witness, 7, now), (sint32)-45);
}

TEST(KaiWitness, WhatItSawItselfBeatsARumour)
{
	const uint64 now = 1000;
	CKaiGossip witness;
	// The NPC first heard a report about the player.
	std::vector<SGossipEntry> heard;
	heard.push_back(SGossipEntry(7, 30, now, 2));
	EXPECT_EQ(witness.applyRumors(heard, now), (uint32)1);
	EXPECT_EQ(witness.entryAt(0).Hop, (uint32)2);

	// Then it sees the player hit it: the witnessed entry replaces the hearsay.
	EXPECT_EQ(storeWitness(witness, Attack, 7, now), (sint32)-45);
	ASSERT_EQ(witness.entryCount(), (uint32)1);
	EXPECT_EQ(witness.entryAt(0).Hop, (uint32)0);
	EXPECT_TRUE(hostile(witnessScoreOf(witness, 7, now)));
}

TEST(KaiWitness, RestartKeepsTheWitnessEntry)
{
	const uint64 now = 1000;
	CKaiGossip witness = witnessDigest();
	storeWitness(witness, FightInSight, 7, now);

	NLMISC::CMemStream stream;
	witness.serialize(stream);
	stream.invert();

	CKaiGossip restored = witnessDigest();
	ASSERT_TRUE(restored.unserialize(stream));
	EXPECT_EQ(restored.entryCount(), (uint32)1);
	EXPECT_EQ(witnessScoreOf(restored, 7, now), (sint32)-30);
	EXPECT_TRUE(hostile(witnessScoreOf(restored, 7, now)));

	// Decay continues from the stored tick, so an old grudge has faded.
	EXPECT_EQ(witnessScoreOf(restored, 7, now + 8 * DAY), (sint32)0);
}

TEST(KaiWitness, TauntMarksThePlayerAsTheAggressor)
{
	// NPC-194: a taunt is a hostile act by the player, not by the NPC that
	// answers it. One taunt reaches the hostile bound, so the taunted citizen
	// and the guard that saw it read the player as the aggressor.
	CKaiGossip citizen;
	EXPECT_EQ(storeWitness(citizen, Taunt, 7, 1000), KAI_WITNESS_TAUNT_SCORE);
	EXPECT_TRUE(hostile(witnessScoreOf(citizen, 7, 1000)));
	EXPECT_EQ(toneOf(witnessScoreOf(citizen, 7, 1000)), (sint32)-1);
	EXPECT_EQ(poolKey(witnessScoreOf(citizen, 7, 1000)), (const char *)"hostile");

	// Repeated taunts accumulate and level off at the witness cap.
	storeWitness(citizen, Taunt, 7, 1100);
	EXPECT_EQ(witnessScoreOf(citizen, 7, 1100), -KAI_WITNESS_MEMORY_CAP);
	EXPECT_EQ(citizen.entryCount(), (uint32)1);

	// A guard digest keeps the taunt mark at least as long as common gossip.
	const uint64 now = 1000;
	CKaiGossip common;
	storeWitness(common, Taunt, 7, now);
	CKaiGossip guard = witnessDigest();
	storeWitness(guard, Taunt, 7, now);
	EXPECT_LE(witnessScoreOf(guard, 7, now + 3 * DAY), witnessScoreOf(common, 7, now + 3 * DAY));
}

TEST(KaiWitness, OngoingFightObserverGate)
{
	// NPC-246: only a free observer inside the witness radius that has not
	// stored the episode yet witnesses an ongoing fight.
	EXPECT_TRUE(shouldObserveOngoingFight(true, true, false, 3.0, 4.0, 20.0));
	EXPECT_FALSE(shouldObserveOngoingFight(false, true, false, 0.0, 0.0, 20.0));
	EXPECT_FALSE(shouldObserveOngoingFight(true, false, false, 0.0, 0.0, 20.0));
	EXPECT_FALSE(shouldObserveOngoingFight(true, true, true, 0.0, 0.0, 20.0));
	EXPECT_FALSE(shouldObserveOngoingFight(true, true, false, 12.0, 16.0, 20.0));
	EXPECT_FALSE(shouldObserveOngoingFight(true, true, false, 0.0, 0.0, 0.0));
}

TEST(KaiWitness, TauntSurvivesANoKillFight)
{
	// NPC-194: the fight-end softening only softens the episode that wrote the
	// entry. A taunt before the fight keeps its mark, so a provocation plus a
	// scuffle without a kill stays hostile.
	CKaiGossip citizen;
	storeWitness(citizen, Taunt, 7, 1000);
	storeWitness(citizen, Attack, 7, 1500);
	const sint32 after = softenNoKill(citizen, 7, Attack, 1500, 1500);
	EXPECT_EQ(after, KAI_WITNESS_TAUNT_SCORE + KAI_WITNESS_ATTACK_SCORE + noKillRegret(Attack));
	EXPECT_TRUE(hostile(after));

	// A taunt alone is not softened by a fight end that wrote nothing.
	CKaiGossip solo;
	storeWitness(solo, Taunt, 7, 1000);
	EXPECT_EQ(softenNoKill(solo, 7, Attack, 2000, 2000), KAI_WITNESS_TAUNT_SCORE);
}

TEST(KaiWitness, NoKillSofteningDelayKeepsTheAttackerHostile)
{
	// NPC-248: a fight the attacker broke off by stepping into the water used
	// to soften his mark in the very tick it ended. With the delay the regret
	// waits KaiWitnessNoKillSofteningSeconds: through that time the guards and
	// witnesses still read him as the attacker.
	const uint64 episodeTick = 1000;
	const uint64 applyTick = episodeTick + attackerMemoryTicks(60); // 1600
	CKaiGossip digest;
	EXPECT_EQ(storeWitness(digest, Attack, 7, episodeTick), (sint32)-45);

	// Before the apply tick the sweep must not soften: still hostile.
	EXPECT_FALSE(KAI_ATTACKER_MEMORY::noKillSofteningDue(false, applyTick, 1200));
	EXPECT_TRUE(hostile(witnessScoreOf(digest, 7, 1200)));

	// A new fight episode of the same player holds the regret back.
	EXPECT_FALSE(KAI_ATTACKER_MEMORY::noKillSofteningDue(true, applyTick, applyTick));

	// Applied at or after the apply tick the regret is exactly the late form of
	// the AUDIT-145 SEC-E softening: the attacker drops out of the hostile band
	// only once the cooldown passed, not at the water edge.
	EXPECT_TRUE(KAI_ATTACKER_MEMORY::noKillSofteningDue(false, applyTick, applyTick));
	const sint32 after = softenNoKill(digest, 7, Attack, episodeTick, applyTick);
	EXPECT_EQ(after, -45 + noKillRegret(Attack));
	EXPECT_FALSE(hostile(after));
	EXPECT_TRUE(after < 0); // the softening is a cooldown, not a clean record

	// A pending regret whose episode is too old to mean anything is pruned.
	EXPECT_TRUE(KAI_ATTACKER_MEMORY::noKillSofteningStale(episodeTick, applyTick + 2 * 600, 2 * 600));
}

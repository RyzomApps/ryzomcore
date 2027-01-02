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

#ifndef KAI_WITNESS_H
#define KAI_WITNESS_H

#include "nel/misc/types_nl.h"

#include <string>

#include "kai_gossip.h"

/*
 * KAI witness memory (NPC-101)
 * ============================
 *
 * What an NPC remembers of a player's violence, modelled on RDR2: a player who
 * hits an NPC leaves a grudge on that NPC, and a player who starts a fight in
 * sight of other NPCs leaves a grudge on every witness. The entry is not a new
 * store: it is a signed impression written into the NPC-67 gossip digest of the
 * witness, so decay, the per-NPC cap, the restart serialization and the NPC-87
 * word-of-mouth relay all apply to it unchanged. A guard digest (the smaller
 * KAI_GOSSIP_GUARD_DECAY) keeps such a report alive longer than common gossip.
 *
 * The kind of the event decides the signed delta:
 *
 *   Attack       the player hit this NPC            -KAI_WITNESS_ATTACK_SCORE
 *   FightInSight the player started a fight here    -KAI_WITNESS_FIGHT_SCORE
 *   Taunt        the player taunted this NPC        -KAI_WITNESS_TAUNT_SCORE
 *
 * Repeated events accumulate and clamp at KAI_WITNESS_MEMORY_CAP, below the
 * digest's own score limit, so repeated hit-and-run attacks cannot pin a
 * player at the maximum. A fight that ends without a kill (group_attack_end
 * with no FightKilled/FightKills) softens the episode's Attack and FightInSight
 * entries by half their delta (softenNoKill), so one scuffle leaves a mild
 * impression and a real kill is what makes an NPC hostile. The stamp is hop 0:
 * a witness knows what it saw itself, and only retellings cost the hearsay
 * penalty.
 *
 * Consequences come from the systems that already exist; the helpers below are
 * what the integrator (script runtime, NPC-74) feeds into them:
 *
 *   greeting band (NPC-61) - combineFame() adds the witness impression to the
 *     faction fame, so a hostile player greets in the hostile band
 *   bark pools (NPC-88) and scene topics (NPC-68) - poolKey() names the pool a
 *     hostile or friendly impression should use; NULL keeps the default pool
 *   danger response (NPC-86) and guard post (NPC-64) - hostile() is the yes/no
 *     gate they scale their behaviour on
 *
 * The module is pure state: no events, no positions, no timers. The event
 * sources (bot_begin_fight, group_under_attack, the taunt message,
 * player_target_npc, the perception pass) call storeWitness once per witness.
 */

namespace KAI_WITNESS
{

	// Signed deltas of one witnessed event.
	const sint32 KAI_WITNESS_ATTACK_SCORE = -45;    // the player hit this NPC
	const sint32 KAI_WITNESS_FIGHT_SCORE = -30;     // the player started a fight in sight
	// NPC-194: a taunt or provocation is a hostile act by the player, not by
	// the NPC that answers it. One taunt reaches the hostile bound, so the
	// taunted NPC and the guards that saw it read the player as the aggressor.
	const sint32 KAI_WITNESS_TAUNT_SCORE = -30;     // the player taunted or provoked this NPC

	// Impression thresholds for the consequence gates.
	const sint32 KAI_WITNESS_HOSTILE_SCORE = -30;   // at or below: hostile
	const sint32 KAI_WITNESS_FRIENDLY_SCORE = 30;   // at or above: friendly

	// AUDIT-145 S4: witness memory caps below the digest limit (100), so
	// repeated attacks level off instead of pinning a player at the maximum.
	const sint32 KAI_WITNESS_MEMORY_CAP = 60;

	enum EWitnessKind
	{
		Attack = 0,      // the player attacked this NPC
		FightInSight,    // the player started a fight this NPC could see
		Taunt,           // the player taunted or provoked this NPC (NPC-194)
	};

	/// Signed delta of one kind.
	sint32 scoreForKind(EWitnessKind kind);

	/// Write one witnessed event into the witness's digest. The entry is stamped
	/// hop 0 (seen itself) and decays with the digest. Negative scores clamp at
	/// -KAI_WITNESS_MEMORY_CAP. Returns the new score.
	sint32 storeWitness(KAI_GOSSIP::CKaiGossip &digest, EWitnessKind kind, uint32 playerId, uint64 nowTick);

	/// Softening added back when a fight ends without a kill: half of the
	/// event's magnitude (Attack +22, FightInSight +15), leaving a mild mark
	/// instead of a hostile grudge.
	sint32 noKillRegret(EWitnessKind kind);

	/// AUDIT-145 S4: a fight that ended without a kill softens the entry that
	/// episode wrote (LastWriteTick at or after episodeTick). An entry from an
	/// older or later episode is left alone; the decayed score is returned.
	sint32 softenNoKill(KAI_GOSSIP::CKaiGossip &digest, uint32 playerId, EWitnessKind kind,
		uint64 episodeTick, uint64 nowTick);

	/// The witness impression of a player, decayed to nowTick.
	sint32 witnessScoreOf(KAI_GOSSIP::CKaiGossip &digest, uint32 playerId, uint64 nowTick);

	/// True when the impression counts as hostile. A neutral impression is not.
	bool hostile(sint32 score);

	/// True when the impression counts as friendly.
	bool friendly(sint32 score);

	/// NPC-172: the tone an impression gives a spoken line: -1 hostile,
	/// 0 neutral, 1 friendly, on the same bounds as hostile() and friendly().
	/// The kaiPlayerTone native (nf_kai.cpp) answers it to scripts, so a line
	/// an NPC says and the danger or guard gate judge one player the same way.
	inline sint32 toneOf(sint32 score)
	{
		if (score <= KAI_WITNESS_HOSTILE_SCORE)
			return -1;
		if (score >= KAI_WITNESS_FRIENDLY_SCORE)
			return 1;
		return 0;
	}

	/// Pool key for barks and scene topics: "hostile", "friendly", NULL when the
	/// impression is neutral. The caller uses the pool only if it has one.
	const char *poolKey(sint32 score);

	/// Combined fame for the NPC-61 greet band: faction fame plus the witness
	/// impression. Faction fame alone stays inside [-100, 100], so only witness
	/// memory pushes it past the hostile bound of NPC-61; repeated hits move the
	/// greeting band step by step, and the day decay pulls it back.
	sint32 combineFame(sint32 fame, sint32 witnessScore);

	/// Clamp of the combined fame.
	const sint32 KAI_WITNESS_FAME_MIN = -200;
	const sint32 KAI_WITNESS_FAME_MAX = 200;

	/// Digest for a witness that reports: the guard decay of NPC-87, so a guard
	/// or a watch post keeps what it saw longer than common gossip.
	KAI_GOSSIP::CKaiGossip witnessDigest();

	/// NPC-246: true when a free observer that walks into an ongoing fight has
	/// not been recorded for this episode yet and is inside the witness radius.
	bool shouldObserveOngoingFight(bool activeFight, bool observerFree, bool alreadyWitnessed,
		double dx, double dy, double radius);

} // namespace KAI_WITNESS

#endif // KAI_WITNESS_H

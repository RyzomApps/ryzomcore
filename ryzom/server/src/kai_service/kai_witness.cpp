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

#include "stdpch.h"
#include "kai_witness.h"

using namespace std;
using namespace NLMISC;

namespace KAI_WITNESS
{

sint32 scoreForKind(EWitnessKind kind)
{
	switch (kind)
	{
	case Taunt:
		return KAI_WITNESS_TAUNT_SCORE;
	case FightInSight:
		return KAI_WITNESS_FIGHT_SCORE;
	default:
		return KAI_WITNESS_ATTACK_SCORE;
	}
}

sint32 storeWitness(KAI_GOSSIP::CKaiGossip &digest, EWitnessKind kind, uint32 playerId, uint64 nowTick)
{
	// What the NPC saw itself is the closer hearsay path (NPC-87 merge rule):
	// a report it only heard about this player is replaced by the witnessed
	// entry. A witnessed impression keeps accumulating over repeated events.
	for (uint32 i = 0; i < digest.entryCount(); ++i)
	{
		if (digest.entryAt(i).PlayerId == playerId && digest.entryAt(i).Hop > 0)
		{
			digest.forget(playerId);
			break;
		}
	}
	const sint32 raw = digest.addScore(playerId, scoreForKind(kind), nowTick);
	if (raw < -KAI_WITNESS_MEMORY_CAP)
	{
		// Second addScore with a non-zero delta also refreshes LastWriteTick;
		// a zero delta would leave the episode marker stale on a capped entry.
		return digest.addScore(playerId, -KAI_WITNESS_MEMORY_CAP - raw, nowTick);
	}
	return raw;
}

sint32 noKillRegret(EWitnessKind kind)
{
	return -scoreForKind(kind) / 2;
}

sint32 softenNoKill(KAI_GOSSIP::CKaiGossip &digest, uint32 playerId, EWitnessKind kind,
	uint64 episodeTick, uint64 nowTick)
{
	bool wroteEpisode = false;
	for (uint32 i = 0; i < digest.entryCount(); ++i)
	{
		if (digest.entryAt(i).PlayerId != playerId)
			continue;
		const KAI_GOSSIP::SGossipEntry &entry = digest.entryAt(i);
		wroteEpisode = entry.Hop == 0 && entry.LastWriteTick >= episodeTick;
		break;
	}
	if (!wroteEpisode)
		return digest.scoreOf(playerId, nowTick);
	const sint32 current = digest.scoreOf(playerId, nowTick);
	if (current >= 0)
		return current;
	const sint32 regret = noKillRegret(kind);
	if (regret <= 0)
		return current;
	const sint32 step = -current < regret ? -current : regret;
	return digest.addScore(playerId, step, nowTick);
}

sint32 witnessScoreOf(KAI_GOSSIP::CKaiGossip &digest, uint32 playerId, uint64 nowTick)
{
	// scoreOf decays the digest lazily and forgets entries that reach 0.
	return digest.scoreOf(playerId, nowTick);
}

bool hostile(sint32 score)
{
	return toneOf(score) < 0;
}

bool friendly(sint32 score)
{
	return toneOf(score) > 0;
}

const char *poolKey(sint32 score)
{
	if (hostile(score))
		return "hostile";
	if (friendly(score))
		return "friendly";
	return NULL;
}

sint32 combineFame(sint32 fame, sint32 witnessScore)
{
	sint32 combined = fame + witnessScore;
	if (combined < KAI_WITNESS_FAME_MIN)
		combined = KAI_WITNESS_FAME_MIN;
	if (combined > KAI_WITNESS_FAME_MAX)
		combined = KAI_WITNESS_FAME_MAX;
	return combined;
}

KAI_GOSSIP::CKaiGossip witnessDigest()
{
	return KAI_GOSSIP::CKaiGossip(43200, KAI_GOSSIP::KAI_GOSSIP_DEFAULT_MAX_ENTRIES, KAI_GOSSIP::KAI_GOSSIP_GUARD_DECAY);
}

bool shouldObserveOngoingFight(bool activeFight, bool observerFree, bool alreadyWitnessed,
	double dx, double dy, double radius)
{
	if (!activeFight || !observerFree || alreadyWitnessed || radius <= 0.0)
		return false;
	return dx * dx + dy * dy <= radius * radius;
}

} // namespace KAI_WITNESS

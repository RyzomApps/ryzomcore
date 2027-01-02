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

#ifndef KAI_GOSSIP_H
#define KAI_GOSSIP_H

#include <algorithm>
#include <vector>

#include "nel/misc/types_nl.h"
#include "nel/misc/stream.h"

/**
 * NPC-67: per-NPC gossip memory of players that survives a restart.
 *
 * CKaiGossip is one small capped digest per NPC instance: which players this
 * NPC has a grudge against, which players it is friendly with, and when each
 * impression was last refreshed. It is deliberately NOT a full log of the
 * world; it is only what the NPC needs to greet a player by name and tone
 * (NPC-31 greeting table) and to pass an attitude on through gossip.
 *
 * Rules:
 *   - one entry per player id, sorted by id, binary search; no hash map.
 *   - the score is clamped to [-KAI_GOSSIP_MAX_SCORE, +KAI_GOSSIP_MAX_SCORE].
 *   - day decay: dayTicks is the length of one in-game day in the clock the
 *     caller uses (KAI_DAY_IN_TICKS for absolute Ryzom ticks, NPC-41). The
 *     day difference is taken from lastWriteTick lazily on read and write:
 *     an impression not refreshed for k days loses k * decayPerDay points
 *     toward neutral (default KAI_GOSSIP_DECAY); an entry that reaches 0 is
 *     forgotten. Nothing is swept on a timer.
 *   - the digest is capped: maxEntries per NPC. When a new player would
 *     exceed the cap the weakest current impression is evicted, never the
 *     one just written, so the NPC keeps the impressions it cares about.
 *   - restart: serialize() writes the whole digest to any IStream (the
 *     service persists it through the existing AI script data / backup
 *     path, CAIScriptDataManager). unserialize() reads it back and
 *     validates; corrupt or oversized data is refused, never trusted. After
 *     a restart the day decay simply continues from the stored ticks, so
 *     grudges have faded by however many in-game days passed.
 *
 * The class is pure state: no EGS messages, no sockets, no timers. Event
 * sources (player actions, NPC-62 world state) call addScore; greetings and
 * lines call scoreOf.
 *
 * NPC-87: word-of-mouth. NPCs that share a chat slot (NPC-61 pair reactions,
 * NPC-68 scenes) exchange recent digest entries with collectRumors() and
 * applyRumors(); there is no global gossip store, every NPC keeps its own
 * digest. Rules:
 *   - a heard entry is hearsay: it lands one hop further from the witness
 *     and loses KAI_GOSSIP_HEARSAY_PENALTY points per retelling.
 *   - hop limit: an entry that has already been passed
 *     KAI_GOSSIP_MAX_HOPS times is not collected for another relay, so a
 *     report fades out long before it reaches the whole region.
 *   - conflict merge in applyRumors(): the closer hearsay path always wins
 *     (hop 0 = what the NPC saw itself beats any rumor); between equally
 *     far paths the dominant (larger magnitude) impression wins, so
 *     retellings cannot flip a witnessed or closer impression.
 *   - no echo loop: a heard entry always carries a strictly higher hop than
 *     the one the donor learned directly, so it loses every merge against
 *     the source's own memory and is never passed back into it.
 *   - bounded: copies respect the receiver's per-NPC cap (weakest evicted);
 *     a hearsay penalty that reaches 0 drops the rumor instead of storing
 *     a neutral entry.
 *   - guards keep reports longer: guard digests are built with the smaller
 *     KAI_GOSSIP_GUARD_DECAY per day (witnesses keep impressions alive
 *     longer than common gossip).
 */

namespace KAI_GOSSIP
{

	const uint32 KAI_GOSSIP_MAX_SCORE = 100;    // score clamp, both sides
	const uint32 KAI_GOSSIP_DEFAULT_MAX_ENTRIES = 16;  // per-NPC digest cap
	const uint32 KAI_GOSSIP_MAX_LOAD_ENTRIES = 4096;   // unserialize guard
	const uint32 KAI_GOSSIP_MAX_READ_BYTES = 1u << 20; // unserialize read guard
	const sint32 KAI_GOSSIP_DECAY = 10;         // points lost per faded day
	const uint32 KAI_GOSSIP_SERIAL_VERSION = 2; // stream format version
	const uint32 KAI_GOSSIP_MAX_HOPS = 3;       // NPC-87: relay limit
	const sint32 KAI_GOSSIP_HEARSAY_PENALTY = 5; // NPC-87: points per retelling
	const sint32 KAI_GOSSIP_GUARD_DECAY = 4;    // NPC-87: guards decay slower

	/// One impression of this NPC of one player. Plain data, serializable.
	struct SGossipEntry
	{
		uint32 PlayerId;
		sint32 Score;
		uint64 LastWriteTick; // absolute tick of the last write
		uint32 Hop;           // NPC-87: 0 = NPC saw it itself, n = heard it
		                      // relayed n times from the witness

		SGossipEntry() : PlayerId(0), Score(0), LastWriteTick(0), Hop(0) {}
		SGossipEntry(uint32 playerId, sint32 score, uint64 lastWriteTick, uint32 hop = 0)
			: PlayerId(playerId), Score(score), LastWriteTick(lastWriteTick), Hop(hop) {}
	};

	/// Gossip memory of one NPC instance.
	class CKaiGossip
	{
	public:
		/// dayTicks: length of one in-game day in the caller's clock
		/// (KAI_DAY_IN_TICKS = 43200 for absolute Ryzom ticks).
		/// decayPerDay: points an impression loses per faded day; guards
		/// pass KAI_GOSSIP_GUARD_DECAY so their reports stay alive longer.
		explicit CKaiGossip(uint64 dayTicks = 43200,
		                    uint32 maxEntries = KAI_GOSSIP_DEFAULT_MAX_ENTRIES,
		                    sint32 decayPerDay = KAI_GOSSIP_DECAY);

		/// Add delta to the impression of playerId: decay first, then apply,
		/// clamp, refresh the write tick. An impression that lands on 0 is
		/// forgotten. delta 0 on an unknown player creates nothing.
		/// Returns the new score.
		sint32 addScore(uint32 playerId, sint32 delta, uint64 nowTick);

		/// Current score of playerId after day decay; 0 for players the NPC
		/// has no impression of. Entries that decayed to 0 are forgotten as
		/// a side effect.
		sint32 scoreOf(uint32 playerId, uint64 nowTick);

		/// True when the NPC has a live impression of the player.
		bool hasImpression(uint32 playerId, uint64 nowTick);

		/// Forget one player explicitly.
		void forget(uint32 playerId);

		/// NPC-87: entries this NPC may pass to a chat partner, decayed to
		/// nowTick. An entry is only shared while it is not yet at
		/// KAI_GOSSIP_MAX_HOPS; the copy is stamped Hop+1 and already carries
		/// one hearsay penalty, so each relay weakens the report and every
		/// hop costs. The NPC's own memory is not touched.
		std::vector<SGossipEntry> collectRumors(uint64 nowTick) const;

		/// NPC-87: merge rumors heard from a chat partner into this digest at
		/// nowTick. Refuses entries beyond the hop limit and fake hearsay
		/// (hop 0). Conflict merge: the closer hearsay path wins outright;
		/// between equally far paths the dominant impression wins. Copies
		/// respect the per-NPC cap; a rumor that lands on 0 is not stored.
		/// Returns the number of entries whose score changed.
		uint32 applyRumors(const std::vector<SGossipEntry> &rumors, uint64 nowTick);

		void clear();
		uint32 entryCount() const { return (uint32)_Entries.size(); }
		uint32 maxEntries() const { return _MaxEntries; }
		uint64 dayTicks() const { return _DayTicks; }
		const SGossipEntry &entryAt(uint32 i) const { return _Entries[i]; }

		/// Write the digest (version, dayTicks, entries) as one byte-buffer
		/// frame to the stream, readable from any IStream (mem, bit, file).
		void serialize(NLMISC::IStream &f) const;

		/// Read a digest frame back. Refuses corrupt data (bad version,
		/// oversized entry count); a failed load leaves the gossip empty and
		/// returns false. When the file holds more entries than maxEntries
		/// the weakest are dropped.
		bool unserialize(NLMISC::IStream &f);

	private:
		// decay one entry to nowTick in place; returns its score
		sint32 decayEntry(SGossipEntry &entry, uint64 nowTick) const;
		// position of playerId in the sorted vector, or _Entries.size()
		size_t findIndex(uint32 playerId) const;
		// drop the entry with the smallest |score| (ties: the oldest)
		void evictWeakest();
		// NPC-87: combine one heard rumor with the current entry of that
		// player; returns the merged score, 0 when the rumor is refused
		sint32 mergeRumor(SGossipEntry &current, const SGossipEntry &rumor) const;

		std::vector<SGossipEntry> _Entries; // sorted by PlayerId
		uint64 _DayTicks;
		uint32 _MaxEntries;
		sint32 _DecayPerDay;
	};

	/// Picks the speaker of the single spoken line of one gossip pair exchange
	/// (NPC-241). Returns 0 for the first and 1 for the second participant, -1
	/// for silence. A chance roll that lands on a muted side hands the line to
	/// the other side unless both are muted. chancePercent 0 and a chanceRoll
	/// at or above chancePercent are silent; chancePercent 100 skips the roll.
	sint32 pickGossipSpeechSpeaker(uint32 chancePercent, uint32 chanceRoll, uint32 sideRoll,
	                               bool firstMuted, bool secondMuted);

}

#endif

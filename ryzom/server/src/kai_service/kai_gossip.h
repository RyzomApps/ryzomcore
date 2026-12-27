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
 *     an impression not refreshed for k days loses k * KAI_GOSSIP_DECAY
 *     points toward neutral; an entry that reaches 0 is forgotten. Nothing
 *     is swept on a timer.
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
 */

namespace KAI_GOSSIP
{

	const uint32 KAI_GOSSIP_MAX_SCORE = 100;    // score clamp, both sides
	const uint32 KAI_GOSSIP_DEFAULT_MAX_ENTRIES = 16;  // per-NPC digest cap
	const uint32 KAI_GOSSIP_MAX_LOAD_ENTRIES = 4096;   // unserialize guard
	const uint32 KAI_GOSSIP_MAX_READ_BYTES = 1u << 20; // unserialize read guard
	const sint32 KAI_GOSSIP_DECAY = 10;         // points lost per faded day
	const uint32 KAI_GOSSIP_SERIAL_VERSION = 1; // stream format version

	/// One impression of this NPC of one player. Plain data, serializable.
	struct SGossipEntry
	{
		uint32 PlayerId;
		sint32 Score;
		uint64 LastWriteTick; // absolute tick of the last write

		SGossipEntry() : PlayerId(0), Score(0), LastWriteTick(0) {}
		SGossipEntry(uint32 playerId, sint32 score, uint64 lastWriteTick)
			: PlayerId(playerId), Score(score), LastWriteTick(lastWriteTick) {}
	};

	/// Gossip memory of one NPC instance.
	class CKaiGossip
	{
	public:
		/// dayTicks: length of one in-game day in the caller's clock
		/// (KAI_DAY_IN_TICKS = 43200 for absolute Ryzom ticks).
		explicit CKaiGossip(uint64 dayTicks = 43200,
		                    uint32 maxEntries = KAI_GOSSIP_DEFAULT_MAX_ENTRIES);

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

		std::vector<SGossipEntry> _Entries; // sorted by PlayerId
		uint64 _DayTicks;
		uint32 _MaxEntries;
	};

}

#endif

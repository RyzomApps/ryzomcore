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

#ifndef KAI_REACTION_H
#define KAI_REACTION_H

#include "nel/misc/types_nl.h"

#include <map>
#include <utility>
#include <vector>

/*
 * KAI player reactions (NPC-61)
 * =============================
 *
 * Per-NPC reaction gate for player events: greet by fame/faction, react to
 * player target/follow and to trigger-zone entry, call for help on
 * bot_begin_fight. The manager holds only cooldowns and the fame band
 * choice; the integrator (script runtime, NPC-74) supplies the events:
 *
 *   greet:      fame from `queryEgs` (the query result for the
 *               player-NPC faction pair) is passed at reaction time, the
 *               line index picks a line from the NPC's greet line pool
 *   target /
 *   follow:     player target/follow events on the NPC's group
 *   zone entry: trigger-zone entry (engine zone event on the group)
 *   help:       bot_begin_fight -> the manager returns the neighbour
 *               aliases the integrator should fire the reaction user event
 *               on; user event slot 5 (`user_event_5`) is reserved for
 *               reactions/help (NPC-61b); help is gated by a per-NPC
 *               cooldown
 *
 * All gates return KAI_REACT_NONE while the pair/NPC cooldown is active,
 * so an integrator that re-fires events every tick stays quiet. Remembered
 * pairs are capped per NPC (KAI_REACTION_PLAYER_COOLDOWN_MAX): above the cap
 * the entries whose cooldown has expired are dropped (AUDIT-155).
 */

namespace KAI_REACTION
{

	// Cooldown between player reactions of one kind for one NPC-player pair
	// (10 s at 10 ticks/s).
	const uint32 KAI_REACTION_COOLDOWN_TICKS = 100;

	// Cooldown between call-for-help bursts of one NPC (30 s).
	const uint32 KAI_CALL_FOR_HELP_COOLDOWN_TICKS = 300;

	// AUDIT-155: remembered (kind, player) reaction cooldowns per NPC. A pair
	// entry whose cooldown has expired can only ever answer "not cooling
	// down", so above the cap gate() drops the expired entries instead of
	// carrying every player that ever met the NPC until it is unregistered
	// (same bound as the runtime interaction- and hostile-emote cooldown
	// maps).
	const size_t KAI_REACTION_PLAYER_COOLDOWN_MAX = 4096;

	// User event slot fired on neighbour groups by a help call (NPC-61b).
	const uint8 KAI_USER_EVENT_REACTION = 5;

	// Fame bands for the greet line choice (queryEgs fame of the player's
	// faction towards the NPC's faction).
	const sint32 KAI_FAME_HOSTILE = -100;
	const sint32 KAI_FAME_FRIENDLY = 100;

	enum EReactionKind
	{
		KAI_REACT_NONE = 0,
		KAI_REACT_GREET,        // greet line by fame band, faction override
		KAI_REACT_TARGET,       // player targeted the NPC
		KAI_REACT_FOLLOW,       // player follows the NPC
		KAI_REACT_ZONE_ENTER,   // player entered the NPC's trigger zone
		KAI_REACT_CALL_FOR_HELP // burst sent to neighbours, see callForHelp
	};

	struct SKaiReaction
	{
		EReactionKind Kind;
		uint32 Alias;
		uint64 PlayerId; // the reacting player (0 for help bursts)
		uint8 LineIndex; // pool index for GREET (0..5), 0 otherwise
	};

	class CKaiReactions
	{
	public:
		/// Attach or replace an NPC. Drops its cooldowns.
		void registerNpc(uint32 alias);
		void unregisterNpc(uint32 alias);
		bool isRegistered(uint32 alias) const;
		size_t registeredCount() const { return _Npcs.size(); }

		/// Greet line choice: fame band (0 hostile, 1 neutral, 2 friendly)
		/// plus faction override (+3 when the player's faction matches).
		/// Gated by the GREET pair cooldown. NONE for unknown NPCs.
		SKaiReaction greet(uint32 alias, uint64 playerId, sint32 fame, bool factionMatched, uint64 nowTick);

		/// Player targeted/followed the NPC, gated by the pair cooldown of
		/// the respective kind.
		SKaiReaction playerTarget(uint32 alias, uint64 playerId, uint64 nowTick);
		SKaiReaction playerFollow(uint32 alias, uint64 playerId, uint64 nowTick);

		/// Player entered the NPC's trigger zone, gated by the pair cooldown.
		SKaiReaction zoneEnter(uint32 alias, uint64 playerId, uint64 nowTick);

		/// bot_begin_fight: if the NPC's help cooldown is expired, stamp it
		/// and return the neighbour aliases (deduplicated, self removed) the
		/// integrator should fire `helpEventId` on. Returns false when the
		/// NPC is unknown or still cooling down (out untouched).
		bool callForHelp(uint32 alias, const std::vector<uint32> &neighbours, std::vector<uint32> &out, uint64 nowTick);

		static uint8 fameBand(sint32 fame, bool factionMatched);

	private:
		struct SNpc
		{
			// (kind, playerId) -> last reaction tick
			std::map<std::pair<uint8, uint64>, uint64> PlayerCooldowns;
			uint64 LastHelpTick;
		};

		// Gate: NONE while (kind, playerId) reacted within
		// KAI_REACTION_COOLDOWN_TICKS; otherwise stamp and react.
		SKaiReaction gate(uint32 alias, EReactionKind kind, uint64 playerId, uint64 nowTick);

		// AUDIT-155: erase the pair entries whose cooldown has expired
		// (gate() calls it above KAI_REACTION_PLAYER_COOLDOWN_MAX).
		static void pruneExpiredCooldowns(SNpc &npc, uint64 nowTick);

		std::map<uint32, SNpc> _Npcs;
	};

} // namespace KAI_REACTION

#endif // KAI_REACTION_H

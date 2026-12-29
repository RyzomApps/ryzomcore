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

#ifndef KAI_EMOTE_EVENTS_H
#define KAI_EMOTE_EVENTS_H

#include "nel/misc/types_nl.h"

/*
 * KAI event emote decisions (NPC-133)
 * ===================================
 *
 * Pure decision helpers for the event-driven catalog animations: viewer
 * reactions of attraction watchers (NPC-77) and victory/grief animations of a
 * group at the end of a fight. The runtime in kai_script_runtime.cpp picks
 * the actual catalog name with KAI_EMOTE::pickEmote and sends it through
 * KAI_RUNTIME::sendGroupAnimationEmote; everything here is plain arithmetic
 * so the unit test links without game code.
 *
 * Viewer reactions: on the first destination_reached* while watching the NPC
 * points at the event (KAI_EMOTE::POINT). While it stays at the spot the
 * reaction alternates deterministically between pointing and fear
 * (KAI_EMOTE::POINT / KAI_EMOTE::FEAR), starting from a hash of alias and
 * event id.
 *
 * Fight outcome: a group that killed a target and still has a living bot plays
 * a KAI_EMOTE::WIN animation; a group that lost bots but still has a survivor
 * plays a KAI_EMOTE::GRIEF animation. A wiped group has nobody to animate and
 * a single-bot group that dies leaves no survivor, so both get no grief.
 */

namespace KAI_EMOTE_EVENTS
{
	enum EKaiViewerReaction : uint8
	{
		VIEWER_POINT = 0,
		VIEWER_FEAR = 1
	};

	/// Arrival reaction: first destination_reached* while watching.
	inline bool viewerArrivalDue(bool watching, bool arrived)
	{
		return watching && !arrived;
	}

	/// Repeat gate: only while watching, after arrival, with a positive
	/// interval and a due next tick (nextTick 0 = no repeat scheduled).
	inline bool viewerRepeatDue(bool watching, bool arrived, uint64 nextTick, uint64 nowTick,
		uint32 intervalSeconds)
	{
		if (!watching || !arrived || intervalSeconds == 0 || nextTick == 0)
			return false;
		return nowTick >= nextTick;
	}

	/// Start reaction of an event (0 = point, 1 = fear), stable for the pair
	/// of group alias and event id.
	inline uint32 viewerStartMood(uint32 groupAlias, uint32 eventId)
	{
		const uint32 hash = (uint32)groupAlias * 2654435761u ^ (uint32)eventId * 2246822519u;
		return hash & 1u;
	}

	/// Reaction for a repeat step; alternates between point and fear with
	/// every step, starting from viewerStartMood.
	inline EKaiViewerReaction viewerReaction(uint32 groupAlias, uint32 eventId, uint32 repeatIndex)
	{
		return ((viewerStartMood(groupAlias, eventId) + repeatIndex) & 1u) != 0 ? VIEWER_FEAR : VIEWER_POINT;
	}

	/// Deterministic pick hash for the catalog selection of a viewer emote.
	inline uint32 viewerHash(uint32 groupAlias, uint32 eventId, uint32 repeatIndex)
	{
		return (uint32)groupAlias * 2654435761u
			^ (uint32)eventId * 2246822519u
			^ repeatIndex * 3266489917u;
	}

	struct SFightEmoteDecision
	{
		bool Victory;
		bool Grief;

		SFightEmoteDecision() : Victory(false), Grief(false) {}
	};

	/// Outcome gates at group_attack_end: kill + living bot = victory;
	/// fewer living bots than at fight start with a survivor = grief.
	inline SFightEmoteDecision decideFightEmotes(bool killed, uint32 startAlive, uint32 alive)
	{
		SFightEmoteDecision decision;
		decision.Victory = killed && alive > 0;
		decision.Grief = startAlive > 0 && alive > 0 && alive < startAlive;
		return decision;
	}
}

#endif // KAI_EMOTE_EVENTS_H

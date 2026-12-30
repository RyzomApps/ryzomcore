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

#ifndef KAI_EMOTE_RUNTIME_H
#define KAI_EMOTE_RUNTIME_H

#include "nel/misc/types_nl.h"

#include <string>

class CGroup;
class CSpawnBot;

/*
 * KAI runtime animation emote helper (NPC-130)
 * ============================================
 *
 * One send path shared by the KAI features that play a catalog animation on a
 * whole NPC group (ambient pool `anim=`, scene `emote;`, system reactions).
 * The name is checked against KAI_EMOTE::isValidEmote first; invalid names are
 * logged with their source and never sent. A group with no spawned living bot
 * returns false without sending.
 *
 * The emote number comes from the same list.emot name map that CAIS uses for
 * `emote_s_`; keeping the lookup local lets the pure KAI test targets link the
 * ambient parser without pulling in the AI service singleton.
 */
namespace KAI_RUNTIME
{
	/// NPC-182: a bot counts as living only while spawned, not in DEATH mode
	/// and with positive current HP. Dead or dying bots stay silent and play
	/// no animation.
	bool isLivingBot(CSpawnBot *bot);
	/// First living bot of the group in bot order, NULL when none is alive.
	CSpawnBot *firstLivingBot(CGroup *group);
	/// True when the group has at least one living bot.
	bool isLivingGroup(CGroup *group);
	/// NPC-183: true when the bot stands or moves on a water map flag.
	bool isBotInWater(CSpawnBot *bot);
	/// Send one catalog emote animation to every spawned living bot of group.
	/// Bots in water are skipped (NPC-183).
	/// `source` names the caller for the warning log ("ambient", "scene", ...).
	bool sendGroupAnimationEmote(CGroup *group, const std::string &name, const char *source);
}

#endif // KAI_EMOTE_RUNTIME_H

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

#ifndef KAI_EMOTE_H
#define KAI_EMOTE_H

#include "nel/misc/types_nl.h"

#include <string>
#include <vector>

/*
 * KAI emote animation catalog (NPC-129)
 * ======================================
 *
 * One catalog of the emote animations a KAI NPC can actually play. The names
 * are the animation states of game_element/anim/anim_set/homin/
 * fy_hom_emots_a__.animation_set in leveldesign classic-next-2 (79 names). The
 * list in game_element/emotes/list.emot is bigger: firework_01..firework_30 are
 * item/FX behaviours EGS rejects, FBT is a beta test animation and breakdance
 * has no animation state, so none of them is a KAI emote. doc/kai_emote_catalog.md
 * keeps the full list and the reasons.
 *
 * The script verb `emote "name"` is validated against this catalog at load time
 * (kai_script_semantic.cpp) and again at every runtime point that turns an emote
 * name into a behaviour id: emote_s_, emote_css_ and emote_ss_ in
 * nf_grp_npc.cpp, and the AIActionSet `emot` logic action in
 * generic_logic_action.cpp. A typo in a data script then fails at load instead of
 * silently doing nothing, and no path can send one of the rejected names.
 *
 * Situations are the global layer: a KAI feature that wants "the NPC reacts
 * hostile" asks for KAI_EMOTE::HOSTILE and gets one name out of the default
 * list of that situation. Local scripts do not use situations, they name their
 * animation explicitly, and any name of the catalog is allowed there.
 */

namespace KAI_EMOTE
{
	/// Situations the global layer picks an emote animation for.
	enum EKaiEmoteSituation : uint8
	{
		GREET = 0,
		HOSTILE,
		ALERT,
		FEAR,
		RELIEF,
		POINT,
		CHEER,
		DANCE,
		TRAIN,
		WIN,
		GRIEF,
		DRUNK,
		EAT,
		SLEEP,
		RELAX,
		CHAT,
		INTERACT,
		SITUATION_COUNT
	};

	/// True for an exact name of the catalog (case sensitive). FX names such as
	/// firework_01, unknown spellings such as appreciate and empty names are not
	/// valid emote animations.
	bool isValidEmote(const std::string &name);

	/// All valid names, sorted, no duplicates.
	const std::vector<std::string> &allEmotes();

	/// Name of a situation ("HOSTILE"), NULL for an invalid situation.
	const char *situationName(EKaiEmoteSituation situation);

	/// Situation from its name, exact spelling. False for an unknown name.
	bool situationFromName(const std::string &name, EKaiEmoteSituation &situation);

	/// Default emotes of a situation, in pick order. Every entry passes
	/// isValidEmote. Empty vector for an invalid situation.
	const std::vector<std::string> &situationEmotes(EKaiEmoteSituation situation);

	/// Pick one emote of a situation: index randValue % list size. last (NULL
	/// allowed) is skipped when the list has another entry, so repeated picks do
	/// not repeat the same animation. Returns NULL for an invalid situation.
	const std::string *pickEmote(EKaiEmoteSituation situation, uint32 randValue, const std::string *last);
}

#endif // KAI_EMOTE_H

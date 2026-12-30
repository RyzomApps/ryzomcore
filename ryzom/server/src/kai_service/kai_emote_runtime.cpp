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

#include "kai_emote_runtime.h"

#include "ai_bot.h"
#include "ai_grp.h"
#include "kai_emote.h"
#include "kai_script_runtime.h"
#include "time_interface.h"

#include "game_share/emote_list_parser.h"
#include "game_share/mode_and_behaviour.h"
#include "game_share/tick_event_handler.h"

#include <limits>
#include <map>

using namespace std;
using namespace NLMISC;

namespace KAI_RUNTIME
{
	namespace
	{
		// Same name -> index table CAIS::getEmotNumber resolves from list.emot.
		// Initialised once on first send; an unavailable form leaves the map
		// empty, so no animation is sent and the warning names the reason.
		const map<string, uint32> &emoteNumbers()
		{
			static map<string, uint32> numbers;
			static bool loaded = false;
			if (!loaded)
			{
				loaded = true;
				if (!EMOTE_LIST_PARSER::initEmoteList(numbers))
					numbers.clear();
			}
			return numbers;
		}
	}

	bool isLivingBot(CSpawnBot *bot)
	{
		if (bot == NULL || bot->isDespawned())
			return false;
		return kaiBotAliveForSpeech(true, bot->isAlive(), bot->currentHitPoints());
	}

	CSpawnBot *firstLivingBot(CGroup *group)
	{
		if (group == NULL)
			return NULL;
		FOREACH(itBot, CCont<CBot>, group->bots())
		{
			CBot *bot = *itBot;
			if (bot == NULL || !bot->isSpawned())
				continue;
			CSpawnBot *spawnBot = bot->getSpawnObj();
			if (isLivingBot(spawnBot))
				return spawnBot;
		}
		return NULL;
	}

	bool isLivingGroup(CGroup *group)
	{
		return firstLivingBot(group) != NULL;
	}

	bool isBotInWater(CSpawnBot *bot)
	{
		if (bot == NULL || bot->isDespawned())
			return false;
		const RYAI_MAP_CRUNCH::CWorldPosition &wpos = bot->wpos();
		if (!wpos.isValid())
			return false;
		return kaiBotInWater(true, (wpos.getFlags() & RYAI_MAP_CRUNCH::Water) != 0);
	}

	bool sendGroupAnimationEmote(CGroup *group, const string &name, const char *source)
	{
		const char *caller = source != NULL ? source : "?";
		if (!KAI_EMOTE::isValidEmote(name))
		{
			nlwarning("KAI emote: invalid animation emote '%s' source '%s'", name.c_str(), caller);
			return false;
		}
		if (group == NULL || !group->isSpawned())
			return false;
		if (group->bots().isEmpty())
			return false;

		const map<string, uint32> &numbers = emoteNumbers();
		map<string, uint32>::const_iterator found = numbers.find(name);
		if (found == numbers.end())
		{
			nlwarning("KAI emote: animation emote '%s' has no emote number (list.emot not loaded), group '%s' source '%s'",
				name.c_str(), group->getName().c_str(), caller);
			return false;
		}
		const uint32 emoteId = found->second;
		if (emoteId == numeric_limits<uint32>::max())
		{
			nlwarning("KAI emote: animation emote '%s' has no emote number, group '%s' source '%s'",
				name.c_str(), group->getName().c_str(), caller);
			return false;
		}

		const MBEHAV::EBehaviour behaviourId = (MBEHAV::EBehaviour)(emoteId + MBEHAV::EMOTE_BEGIN);
		bool sent = false;
		FOREACH(itBot, CCont<CBot>, group->bots())
		{
			CBot *bot = *itBot;
			if (bot == NULL || !bot->isSpawned())
				continue;
			CSpawnBot *spawnBot = bot->getSpawnObj();
			if (!kaiBotEmoteAllowed(isLivingBot(spawnBot), isBotInWater(spawnBot)))
				continue;
			NLMISC::CEntityId botId = spawnBot->getEntityId();
			if (botId == NLMISC::CEntityId::Unknown)
				continue;

			NLNET::CMessage msgout("SET_BEHAVIOUR");
			msgout.serial(botId);
			MBEHAV::CBehaviour bh(behaviourId);
			bh.Data = (uint16)(CTimeInterface::gameCycle());
			msgout.serial(bh);
			NLNET::CUnifiedNetwork::getInstance()->send("EGS", msgout);
			sent = true;
		}
		return sent;
	}
}

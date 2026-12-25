// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  Ryzom Core contributors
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
// net
#include "nel/net/message.h"
// misc
#include "nel/misc/bit_mem_stream.h"
//
#include "server_share/msg_ai_service.h"
//
#include "special_power_mod_fishing_success.h"
#include "phrase_manager/phrase_utilities_functions.h"
#include "special_power_phrase.h"
#include "player_manager/player_manager.h"
#include "player_manager/character.h"
#include "player_manager/player.h"
#include "mod_fishing_success_effect.h"


using namespace std;
using namespace NLMISC;
using namespace NLNET;

extern CPlayerManager PlayerManager;



//--------------------------------------------------------------
//					ctor()
//--------------------------------------------------------------
CSpecialPowerModFishingSuccess::CSpecialPowerModFishingSuccess(TDataSetRow actorRowId, CSpecialPowerPhrase *phrase, float durationInSeconds,
	float modifier1, float modifier2 )
{
	if(TheDataset.isAccessible(actorRowId))
		_ActorRowId = actorRowId;
	else
	{
		nlwarning("<CSpecialPowerModFishingSuccess> invalid data set row passed as actor");
	}

	_Phrase = phrase;

	_DisablePowerTime = 0;
	_Duration = NLMISC::TGameCycle(durationInSeconds / CTickEventHandler::getGameTimeStep());

	_PowerType = POWERS::ModFishingSkill;
	_Modifier1 = modifier1;
	_Modifier2 = modifier2;
}



//--------------------------------------------------------------
//					apply()
//--------------------------------------------------------------
void CSpecialPowerModFishingSuccess::apply()
{
	if (!_Phrase)
		return;

	CCharacter *actor = PlayerManager.getChar(_ActorRowId);
	if (!actor)
	{
		nlwarning("<CSpecialPowerModFishingSuccess::apply> Cannot find actor entity or not a player");
		return;
	}

	// disable power
	actor->forbidPower(_PowerType, _Phrase->getConsumableFamilyId(), CTickEventHandler::getGameCycle() + _DisablePowerTime);

	const TGameCycle endDate = _Duration + CTickEventHandler::getGameCycle();

	// create effect and apply it on target
	CModFishingSuccessEffect *effect = new CModFishingSuccessEffect(_ActorRowId,
		endDate,
		EFFECT_FAMILIES::PowerModFishingSkill,
		_Modifier1,
		_Modifier2);
	if (!effect)
	{
		nlwarning("<CSpecialPowerModFishingSuccess::apply> Failed to allocate new CModFishingSuccessEffect");
		return;
	}

	actor->addSabrinaEffect(effect);

	// send messages
	SM_STATIC_PARAMS_1(params, STRING_MANAGER::power_type);
	// for actor
	if (actor->getId().getType() == RYZOMID::player)
	{
		params[0].Enum = _PowerType;
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "POWER_USE", params);
	}
} // apply //

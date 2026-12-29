// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2010  Winch Gate Property Limited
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

#include "nel/net/service.h"
#include "nel/net/module.h"
#include "nel/net/module_builder_parts.h"

#include "game_share/r2_modules_itf.h"

#include "ais_control.h"

using namespace std;
using namespace NLMISC;
using namespace NLNET;
using namespace R2;

class CAisControl : public CEmptyModuleServiceBehav<CEmptyModuleCommBehav<CEmptySocketBehav <CModuleBase> > >,
	public IAisControl,
	public CAisControlItfSkel
{

public:

	CAisControl()
	{
		CAisControlItfSkel::init(this);
	}

	void onModuleUp(IModuleProxy *module) NL_OVERRIDE
	{
		if (module->getModuleClassName() == "ServerAnimationModule")
		{
			WARN_IF(_ServerAnimationProxy != NULL, "CAisControl::onModuleUp : receiving module for class AisSynchronisation as '" << module->getModuleName() << "', but already have one as '" << _ServerAnimationProxy->getModuleName() << "', replacing");
			_ServerAnimationProxy = module;
		}
		else if (module->getModuleClassName() == "CharacterControl")
		{
			WARN_IF(_CharacterControlProxy != NULL, "CAisControl::onModuleUp : receiving module for class AisSynchronisation as '" << module->getModuleName() << "', but already have one as '" << _CharacterControlProxy->getModuleName() << "', replacing");
			_CharacterControlProxy = module;
		}
		
	}

	void onModuleDown(IModuleProxy *module) NL_OVERRIDE
	{
		if (module == _ServerAnimationProxy)
		{
			_ServerAnimationProxy = nullptr;
		}
		else if (module == _CharacterControlProxy)
		{
			_CharacterControlProxy = nullptr;
		}

	}

//	bool onProcessModuleMessage(IModuleProxy *sender, const CMessage &message)
//	{
//		if (CAisControlItfSkel::onDispatchMessage(sender, message))
//			return true;
//		
//		nlwarning("CAisControl : Unknown message '%s' received", message.getName().c_str());
//
//		return false;
//	}

	/*
	 * Sending messages to Server Animation
	 */


	virtual void giveRewardMessage(TDataSetRow characterRowId, TDataSetRow creatureRowId,
								const std::string& rewardText,
								const std::string& rareRewardText,
								const std::string& inventoryFullText,
								const std::string& notEnoughPointsText) NL_OVERRIDE
	{
		DROP_IF( !_CharacterControlProxy, "_CharacterControlProxy module not present", return );
		CCharacterControlItfProxy  module( _CharacterControlProxy );
		module.giveRewardMessage(this, characterRowId, creatureRowId, 
			rewardText, rareRewardText, inventoryFullText, notEnoughPointsText);
	}

	virtual void teleportNearMessage(const NLMISC::CEntityId& entity, float x, float y, float z) NL_OVERRIDE 
	{

		DROP_IF( !_ServerAnimationProxy, "ServerAnimation module not present", return );
		CServerAnimationItfProxy serverAnimation( _ServerAnimationProxy );
		serverAnimation.teleportCharacter(this, entity, x, y, z);
	}

	virtual void reportNpcControl(const NLMISC::CEntityId& playerEntityId, const NLMISC::CEntityId& botEntityId) NL_OVERRIDE
	{
		DROP_IF( !_CharacterControlProxy, "_CharacterControlProxy module not present", return );
		CCharacterControlItfProxy  module( _CharacterControlProxy );
		module.reportNpcControl(this, playerEntityId, botEntityId);
	}

	virtual void reportStopNpcControl(const NLMISC::CEntityId& playerEntityId, const NLMISC::CEntityId& botEntityId) NL_OVERRIDE
	{
		DROP_IF( !_CharacterControlProxy, "_CharacterControlProxy module not present", return );
		CCharacterControlItfProxy  module( _CharacterControlProxy );
		module.reportStopNpcControl(this, playerEntityId, botEntityId);
	}

private:

	// Proxy to the modules used for NPC control and rewards
	TModuleProxyPtr			_ServerAnimationProxy;
	TModuleProxyPtr			_CharacterControlProxy;


};


NLNET_REGISTER_MODULE_FACTORY(CAisControl, "AisControl");


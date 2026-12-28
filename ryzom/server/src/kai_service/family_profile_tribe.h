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



#ifndef FAMILY_PROFILE_TRIBE_H
#define FAMILY_PROFILE_TRIBE_H

class	CFamilyProfileTribe;

class	CFamilyProfileTribe
		:public	NLMISC::CDbgRefCount<CFamilyProfileTribe>
		,public	IFamilyProfile
{
	/// The zone that is used as camp for the tribe.
	NLMISC::CSmartPtr<const CNpcZone>	_CampZone;	//	smart to have a counter on NpcZone. (Bad but no time to do better).

	/// The contact group in the camp
	NLMISC::CstCDbgPtr<CGroupNpc>		_CampContact;
public:
	std::vector<uint32>	_AggroGroupIds;


	CFamilyProfileTribe	(const	CtorParam	&ctorParam);
	
	virtual	~CFamilyProfileTribe	() NL_OVERRIDE
	{
	}

	CFamilyBehavior	*getFamilyBehavior	()
	{
		return	_FamilyBehavior;
	}

		/// The zone that is used as camp for the tribe.
	const	NLMISC::CSmartPtr<const CNpcZone>	&getCampZone()	const
	{
		return	_CampZone;
	}
	void	setCampZone	(const	CNpcZone	*campZone)
	{
		_CampZone=campZone;
	}

	void	setDefaultProfile(const	CNpcZone	*const	zone, CGroupNpc	*grp) NL_OVERRIDE;

	void	spawnGroup() NL_OVERRIDE;

	/// The main update for the profile. Called aprox every 10 s (100 ticks)
	void	update() NL_OVERRIDE;

};
extern	IAiFactory<IFamilyProfile>	*_ProfileTribe;


//---------------------------------------------------------------------------------
// CGrpProfileDynHarvest
//---------------------------------------------------------------------------------


class CGrpProfileDynHarvest: public CGrpProfileNormal
{
public:
		CGrpProfileDynHarvest(CProfileOwner *const	owner,	CFamilyProfileTribe	*const	familyProfile, const	CNpcZone	*const	harvestZone, const	CNpcZone	*const	currentZone)
		:CGrpProfileNormal(owner)
		,_FamilyProfile(familyProfile)
		,_HarvestZone(harvestZone)
	{
		_CurrentZone=currentZone;
	}

	virtual ~CGrpProfileDynHarvest() NL_OVERRIDE
	{
	}
			
	//---------------------------------------------------------------------------------------------------------
	// virtual routines used to mange behaviour of bot
	// note that this code is responsible for setting the 'nextActivity' bot property and may modify 
	// the 'activityTimer' property - may also set the 'nextTarget' property
	
	// routine called when a bot starts to use a given profile
	// note that bots have a data member called 'void *aiProfileData' reserved for the use of the profile code
	// this data member should be setup here if it is to be used by the profile
	virtual void beginProfile() NL_OVERRIDE;
	
	// routine called just before bot starts to use a new profile or when a bot dies
	virtual void endProfile() NL_OVERRIDE;
	// routine called every time the bot is updated (frequency depends on player proximity, etc)
	virtual void updateProfile(uint ticksSinceLastUpdate) NL_OVERRIDE;

	void	checkTargetsAround	();
		
	// routine used to build a debug string for detailed information on a bot's status (with respect to their aiProfile)
	virtual std::string buildDebugString() const;
	
	virtual	AITYPES::TProfiles getAIProfileType () const NL_OVERRIDE
	{
		return	AITYPES::ACTIVITY_HARVEST;
	}
	
private:
	CAITimer	_checkTargetTimer;

	CFamilyProfileTribe	*const		_FamilyProfile;
	NLMISC::CstCDbgPtr<CNpcZone>	_CurrentZone;
	NLMISC::CstCDbgPtr<CNpcZone>	const	_HarvestZone;
};

#endif

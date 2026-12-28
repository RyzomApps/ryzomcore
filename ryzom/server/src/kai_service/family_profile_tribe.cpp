// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2010-2021  Winch Gate Property Limited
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
#include "nel/misc/smart_ptr.h"
#include "family_profile.h"
#include "continent.h"
#include "ai_grp_fauna.h"
#include "ai_grp_npc.h"
#include "ai_mgr_fauna.h"
#include "ai_mgr_npc.h"
#include "group_profile.h"
#include "family_behavior.h"
#include "family_profile_tribe.h"

#include "continent_inline.h"

using namespace std;
using namespace NLMISC;
using namespace AITYPES;
using namespace RYAI_MAP_CRUNCH;

CAiFactory<IFamilyProfile, CFamilyProfileTribe>	_singleProfileTribe;
IAiFactory<IFamilyProfile>	*_ProfileTribe=&_singleProfileTribe;



//CPropertyId	act_fz_spawn("activity_fauna_spawn");
//
//CPropertyId	act_fz_food_herb("activity_fauna_food_herb");
//CPropertyId	act_fz_food_carn("activity_fauna_food_carn");
//CPropertyId	act_fz_rest_herb("activity_fauna_rest_herb");
//CPropertyId	act_fz_rest_carn("activity_fauna_rest_carn");
//
//CPropertyId	act_nz_harvest("activity_npc_harvest");
//CPropertyId	act_nz_ambush("activity_npc_ambush");
//CPropertyId	act_nz_rest("activity_npc_rest");
//CPropertyId	act_nz_spawn("activity_npc_spawn");
//CPropertyId	act_nz_kami_wander("activity_npc_kami_wander");
//CPropertyId	act_nz_escort("activity_npc_escort");		
//CPropertyId	act_nz_convoy("activity_npc_convoy");
//CPropertyId	act_nz_contact("activity_npc_contact");
//CPropertyId	act_nz_fight("activity_npc_fight");
//
//CPropertyId	act_nz_contact_camp("activity_npc_contact_camp");
//CPropertyId	act_nz_contact_city("activity_npc_contact_city");
////	CPropertyId	act_nz_contact_city("activity_npc_fight_boss");	problem ?
//CPropertyId	act_nz_fight_boss("act_nz_fight_boss");
//
//CPropertyId	act_fz_food_kitin("act_fz_food_kitin");
//CPropertyId	act_fz_food_kitin_invasion("act_fz_food_kitin_invasion");
//CPropertyId	act_fz_rest_kitin_invasion("act_fz_rest_kitin_invasion");
//CPropertyId	act_fz_food_degen("act_fz_food_degen");
//CPropertyId	act_fz_plant("act_fz_plant");
//CPropertyId	act_fz_rest_kitin("act_fz_rest_kitin");	
//CPropertyId	act_fz_rest_degen("act_fz_rest_degen");

// Todo:
//
//			+faire gaffe à l'init du CGrpProfileFollowRoute dans le cadre statique .. :\ (adapter?)//
//			(done)+ dynCamping n'a pas une bonne current zone, -> à mettre.
//			(done)+ problème d'ordre des points pour le suivit de chemin.
//			+ vérifier que les comportements statiques fonctionnent toujours avec le nouveau code (régression).
//
//	- Choisir le comportement au spawn des groupes.
//	- Vérifer la logique des comportements (pas de trous).
//	- Vérifier que currentZone est bien géré dans les classes.
//
//	- getGeometry (forced by the unconceptualized finite state machine script implementation legacy in the leveldesign :( ).
//
//	- mettre un coup de boule dans le mur pour se calmer.

CFamilyProfileTribe::CFamilyProfileTribe	(const	CtorParam	&ctorParam)
	:IFamilyProfile(ctorParam)
{
	// choose a camp zone.
	// need to choose a camp zone
	static	CPropertyId	act_nz_rest("activity_rest");
	_CampZone = _FamilyBehavior->getOwner()->lookupNpcZone(_FamilyBehavior->getFamilyTag()+act_nz_rest, _FamilyBehavior->grpFamily()->getSubstitutionId());


	//	get params.
	const	NLMISC::CVirtualRefCount*const	param=ctorParam.familyBehavior()->grpFamily()->getProfileParams("aggro_groups");
	const	CAggroGroupContainer *const	aggroGroupContainer=type_cast<const	CAggroGroupContainer*>(param);
	if	(aggroGroupContainer)
		_AggroGroupIds=aggroGroupContainer->aggroGroupIds;
}



void	CFamilyProfileTribe::setDefaultProfile(const	CNpcZone	*const	zone, CGroupNpc	*grp)
{
#ifdef NL_DEBUG
	nlassert(grp);
#endif
	static	CPropertyId	act_nz_harvest("activity_harvest");
	CSpawnGroupNpc	*const	spawnGrp=grp->getSpawnObj();
	const	CNpcZone	*const	dest = getFamilyBehavior()->getOwner()->lookupNpcZone(act_nz_harvest, getFamilyBehavior()->grpFamily()->getSubstitutionId());
	if	(	!dest
		||	dest==zone)
	{
		spawnGrp->activityProfile().setAIProfile(new CGrpProfileDynWaitInZone(spawnGrp,zone));
		return;
	}
	spawnGrp->activityProfile().setAIProfile(new CGrpProfileDynHarvest(spawnGrp,this,dest,zone));
}

void	CFamilyProfileTribe::spawnGroup()
{
	H_AUTO(FamilySpawnTribe)
	static	CPropertyId	act_nz_spawn("activity_spawn");
		
	if	(getCampZone().isNull())
		return;

	static	CPropertyId	act_nz_rest("activity_rest");
	const	CNpcZone	*const	spawn = _FamilyBehavior->getOwner()->lookupNpcZone(/*_FamilyBehavior->getFamily(),*/ act_nz_spawn+act_nz_rest, _FamilyBehavior->grpFamily()->getSubstitutionId());
	if	(!spawn)
		return;

	
	static	CPropertyId	act_nz_escort("activity_escort");		
	static	CPropertyId	act_nz_contact("activity_contact");
	static	CPropertyId	act_nz_fight_boss("act_nz_fight_boss");
	
//	CCellZone	&cellZone=_FamilyBehavior->getOwner();
	const	CGroupDesc<CGroupFamily>	*const	gd = _FamilyBehavior->grpFamily()->getProportionalGroupDesc(_FamilyBehavior, CPropertySet(), act_nz_contact+act_nz_fight_boss+act_nz_escort);

	if	(!gd)
		return;

	// set the npc of the group attackable
//	gd->setAttackable(true);
	// set the npc of the group vulnerable
//	gd->setVulnerable(true);

	const	CGroupNpc	*const	grp=createNpcGroup(spawn,gd);

	if	(!grp)
		return;

	grp->getSpawnObj()->spawnBotOfGroup();
}


/// The main update for the profile. Called aprox every 10 s (100 ticks)
void	CFamilyProfileTribe::update()
{
}


/************************************************************************/
/* Profiles                                                             */
/************************************************************************/

//---------------------------------------------------------------------------------
// CGrpProfileDynHarvest
//---------------------------------------------------------------------------------


void	CGrpProfileDynHarvest::beginProfile()
{
	static	CPropertyId	act_nz_rest("activity_rest");
	static	CPropertyId	act_nz_harvest("activity_harvest");
	static	CPropertyId	act_nz_outpost("activity_outpost");
	_Grp->movingProfile().setAIProfile(new CGrpProfileDynFollowPath(_Grp, _CurrentZone, _HarvestZone, act_nz_outpost + act_nz_rest));
}

// routine called just before bot starts to use a new profile or when a bot dies
void	CGrpProfileDynHarvest::endProfile()
{
}

// routine called every time the bot is updated (frequency depends on player proximity, etc)


void	CGrpProfileDynHarvest::checkTargetsAround	()
{
	if	(!_checkTargetTimer.test())
		return;

	_checkTargetTimer.set(10+CAIS::rand16(2));	//	every 11 seconds.

	if	(_FamilyProfile->_AggroGroupIds.size()==0)
		return;

	//	check if we have a player property.
	{
		const	std::vector<uint32>	&aggroList=_FamilyProfile->_AggroGroupIds;
		if	(std::find(aggroList.begin(), aggroList.end(), AISHEETS::CSheets::getInstance()->playerGroupIndex())==aggroList.end())
			return;
	}
	
	CAIVision<CPersistentOfPhysical>	Vision;
	
	breakable
	{
		CAIVector	centerPos;
		if	(!_Grp->calcCenterPos(centerPos))	// true if there's some bots in the group.
			break;

		const	uint32	playerRadius=30;	//	_AggroRange);
		const	uint32	botRadius=0;		//	_AggroRange);
		
		const	uint32	minRadius=playerRadius>botRadius?botRadius:playerRadius;
		
		Vision.updateBotsAndPlayers(_Grp->getPersistent().getAIInstance(), centerPos, playerRadius, botRadius);
	}

	{
		const std::vector<NLMISC::CDbgPtr<CPersistentOfPhysical> > &players = Vision.players();
		
		std::vector<NLMISC::CDbgPtr<CPersistentOfPhysical> >::const_iterator	first(players.begin()), last(players.end());
		for (; first != last; ++first)
		{
			const	CPersistentOfPhysical*const	player = (*first);
			const	CAIEntityPhysical*const		ep = player->getSpawnObj();
			if	(	!ep
				||	!ep->isAlive()
				||	ep->currentHitPoints()<=0.f	)
				continue;

			const	CRootCell	*const	rootCell=ep->wpos().getRootCell();
			if	(	rootCell
				&&	rootCell->getFlag()!=0	)	//	Safe Zone ?
				continue;
			
			_Grp->setAggroMinimumFor(ep->dataSetRow(), 0.5f, false);
		}
	}
}

//	there's a coherence problem about the activity.
void	CGrpProfileDynHarvest::updateProfile(uint ticksSinceLastUpdate)
{
	static	CPropertyId	act_nz_harvest("activity_harvest");
	CProfilePtr	&movingProfile=_Grp->movingProfile();

	// this is a contact group, special treatment
	switch	(movingProfile.getAIProfileType())
	{
	//	Camping -> Moving(Wandering(Harvesting))
	case	MOVE_CAMPING:
		{
			// the group is resting in the camp, check activity timeout
			CGrpProfileDynCamping const* const profile = safe_cast<CGrpProfileDynCamping*>(movingProfile.getAIProfile());
			if	(!profile->timeOut())
				break;

			// send the group to a harvest point
			const	CNpcZone	*const	dest = _FamilyProfile->getFamilyBehavior()->getOwner()->lookupNpcZone(/*_FamilyProfile->getFamilyBehavior()->getFamily(),*/ act_nz_harvest, _FamilyProfile->getFamilyBehavior()->grpFamily()->getSubstitutionId());

			if (dest==profile->currentZone())	// are we already at the right place ?
			{
				//	then lets camp again ..
				_Grp->movingProfile().setAIProfile(new CGrpProfileDynCamping(_Grp,dest));
			}
			else
			{
				// send the group to an harvest site.
				movingProfile.setAIProfile(new CGrpProfileDynFollowPath(_Grp, profile->currentZone(), dest, CPropertySet()));
			}
			break;
		}
		break;

	//	Moving -> Wandering(Harvesting)|Camping
	case	MOVE_DYN_FOLLOW_PATH:
		{			
			CGrpProfileDynFollowPath const* const fp = safe_cast<CGrpProfileDynFollowPath*>(movingProfile.getAIProfile());
			
			if	(!fp->destinationReach())
				break;

			if	(fp->currentZone()==_FamilyProfile->getCampZone())
			{
				// the group just enter the camp, do a camping for some time
				_Grp->movingProfile().setAIProfile(new CGrpProfileDynCamping(_Grp,fp->currentZone()));
				break;
			}

			// ok the group has reach a destination that is not the camp ..
			// lets forage ..
			// set the group in wander/forage mode (with zone in param)
			CGrpProfileWander *profile=new	CGrpProfileWander(_Grp,fp->currentZone());
			_Grp->movingProfile().setAIProfile(profile);

			// do some foraging
			profile->setBotStandProfile(BOT_FORAGE, &BotProfileForageFactory);
			profile->setTimer(60*10+CAIS::rand32(30*10));	// between 1 to 1:30 minute long ..
		}
		break;

	//	Harvesting -> Moving(Camping)
	case	MOVE_WANDER:
		{
			// this is a harvest group doing foraging
			const	CGrpProfileWander	* const	profile=safe_cast<CGrpProfileWander*>(movingProfile.getAIProfile());
			if	(!profile->testTimer())
				break;

			// send the group to a harvest point
			const	CNpcZone	*dest=NULL;
			
			while	(	!dest
					||	dest==profile->currentZone())
			{
				if	(CAIS::rand32(9)==0)
					dest=_FamilyProfile->getCampZone();
				else
					dest=_FamilyProfile->getFamilyBehavior()->getOwner()->lookupNpcZone(/*_FamilyProfile->getFamilyBehavior()->getFamily(),*/ act_nz_harvest, _FamilyProfile->getFamilyBehavior()->grpFamily()->getSubstitutionId());
			};

			// send the group to the camp.
			movingProfile.setAIProfile(new CGrpProfileDynFollowPath(_Grp, profile->currentZone(), dest, CPropertySet()));
		}
		break;

	default:	//	don't think we have to be there ..
#ifdef NL_DEBUG
			nlassert(true==false);
#endif
		break;
	}
	checkTargetsAround	();		
	CGrpProfileNormal::updateProfile(ticksSinceLastUpdate);
}

string	CGrpProfileDynHarvest::buildDebugString()	const
{
	return	string();
}

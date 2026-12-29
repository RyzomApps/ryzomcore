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
#include "server_share/r2_vision.h"
#include "ai_mgr.h"
#include "ai_entity_physical.h"
#include "ai_entity_physical_inline.h"
#include "ai_instance.h"
#include "ai_player.h"


//	critical routine, get backward of weak technical design legacy.

const	float	repulsCoef=1.f/6.f;	// arbitrary

int CAIEntityPhysical::_PlayerVisibilityDistance = 64;
bool CAIEntityPhysical::havePlayersAround() const
{
  TYPE_VISION_COUNTER n = 255-currentVisionCounter();
  ++AISStat::VisionCtr[n];
  if (n==255)
    return false;

  return n <= _PlayerVisibilityDistance;
}

template <> CKnapsackSolver::Algorithm CTargetable<CAIEntityPhysical>::_TargeterChoiceAlgorithm = CKnapsackSolver::FastSingleReplace;
template <> float const CTargetable<CAIEntityPhysical>::_DefaultFightTargetersWeightMax = 6.f;
template <> float const CTargetable<CAIEntityPhysical>::_DefaultFightWeight = .98f;
template <> float const CTargetable<CAIEntityPhysical>::_DefaultFightValue = 1.f;

CAIEntityPhysicalLocator* CAIEntityPhysicalLocator::_Instance = NULL;
CAIEntityPhysicalLocator* CAIEntityPhysicalLocator::getInstance()
{
	if (!_Instance)
		_Instance = new CAIEntityPhysicalLocator();
	return _Instance;
}

CAIEntityPhysical* CAIEntityPhysicalLocator::getEntity(TDataSetRow const& row) const
{
	std::map<TDataSetRow, CAIEntityPhysical*>::const_iterator it = _EntitiesByRow.find(row);
	if (it!=_EntitiesByRow.end())
		return it->second;
	else
		return NULL;
}

CAIEntityPhysical* CAIEntityPhysicalLocator::getEntity(NLMISC::CEntityId const& id) const
{
	std::map<NLMISC::CEntityId, CAIEntityPhysical*>::const_iterator it = _EntitiesById.find(id);
	if (it!=_EntitiesById.end())
		return it->second;
	else
		return NULL;
}

void CAIEntityPhysicalLocator::addEntity(TDataSetRow const& row, NLMISC::CEntityId const& id, CAIEntityPhysical* entity)
{
	_EntitiesByRow.insert(std::make_pair(row, entity));
	_EntitiesById.insert(std::make_pair(id, entity));
}

void CAIEntityPhysicalLocator::delEntity(TDataSetRow const& row, NLMISC::CEntityId const& id, CAIEntityPhysical* entity)
{
	_EntitiesById.erase(id);
	_EntitiesByRow.erase(row);
}

sint32 CAIEntityPhysical::getFameIndexed(uint32 factionIndex, bool modulated, bool returnUnknownValue) const
{
	return CFameInterface::getInstance().getFameIndexed(getEntityId(), factionIndex, modulated, returnUnknownValue);
}

sint32 CAIEntityPhysical::getFame(std::string const& faction, bool modulated, bool returnUnknownValue) const
{
	return CFameInterface::getInstance().getFame(getEntityId(), NLMISC::CStringMapper::map(faction), modulated, returnUnknownValue);
}

//////////////////////////////////////////////////////////////////////////////

CModEntityPhysical::CModEntityPhysical(CPersistentOfPhysical& owner, TDataSetRow const& entityIndex, NLMISC::CEntityId const& id, float radius, uint32 level, RYAI_MAP_CRUNCH::TAStarFlag const& AStarFlags)
: CAIEntityPhysical(owner, entityIndex, id, radius, level, AStarFlags)
, _Decalage(0, 0)
{
	setMode			(MBEHAV::NORMAL);
	setBehaviour	(MBEHAV::IDLE);
}

inline
CAIVector	CModEntityPhysical::calcRepulsionFrom(const CAIVector& pos, const std::vector<const CAIEntityPhysical*>& entities) const
{
	H_AUTO(CalcRepulsionFrom)

	const	double	thisDist=radius()+0.5;
	CAIVector	repulse;

	//	collide with entities
	FOREACHC(it, std::vector<const CAIEntityPhysical*>, entities)
	{
		const	CAIEntityPhysical*	entityPhysical = *it;
		nlassert(entityPhysical != NULL);

		CAIVector	deltaPos=pos;
		deltaPos	-=entityPhysical->pos();

		const	double	norm	=	deltaPos.quickNorm();
		const	double	cmpDist	=	thisDist+entityPhysical->radius();
		if	(norm<cmpDist)
		{
			double	coef;
			if	(norm<0.001f)
			{
				coef=1;
				deltaPos	=	CAIVector(0.1f,0);
			}
			else
			{
				coef=(cmpDist-norm)/norm;
			}
			repulse	+=	deltaPos*(coef*coef*repulsCoef);
		}
	}
	return	repulse;
}

CAIVector	CModEntityPhysical::calcRepulsion(const	CAIPos&	pos, bool withPlayers)	const
{
	H_AUTO(CalcRepulsion)

	const	double	thisDist=radius()+0.5;
	const	double	botDist=(double)thisDist+5;		//	worth case scenario FOR BOTS.
	const	double	humanDist=(double)thisDist+2;	//	worth case scenario FOR HUMANS.

	std::vector<const CAIEntityPhysical*> nearbyEntities;
	{
		CAIEntityMatrix<CPersistentOfPhysical>::CEntityIteratorLinear it;

		//	get nearby bots
		for (it=getAIInstance()->botMatrix().beginEntities(CAIS::instance().bestLinearMatrixIteratorTbl((uint32) botDist),pos);!it.end();++it)
		{
			const	CAIEntityPhysical*	entityPhysical=(*it).getSpawnObj();
			if (	entityPhysical
				&&	entityPhysical->isAlive()
				&&	entityPhysical!=this)
			{
				nearbyEntities.push_back(entityPhysical);
			}
		}

		// get nearby players
		for (it=getAIInstance()->playerMatrix().beginEntities(CAIS::instance().bestLinearMatrixIteratorTbl((uint32) humanDist),pos);withPlayers && !it.end();++it)
		{
			const	CAIEntityPhysical*	entityPhysical=(*it).getSpawnObj();
			if (	entityPhysical
				&&	entityPhysical->isAlive()
				&&	entityPhysical!=this)
			{
				// an invisible player (GM) repulses nobody: a bot that steers around it gives its position away
				if (!R2_VISION::isEntityVisibleToPlayers(NLMISC::safe_cast<const CBotPlayer *>(&*it)->whoSeesMe()))
					continue;

				nearbyEntities.push_back(entityPhysical);
			}
		}
	}

	return	calcRepulsionFrom(pos, nearbyEntities);
}

void	CModEntityPhysical::setPos(const CAIPos &pos, const RYAI_MAP_CRUNCH::CWorldPosition &wpos)
{
	//	coherence test.
#ifdef NL_DEBUG
	nlassert(RYAI_MAP_CRUNCH::CMapPosition(pos)==wpos);
#endif
	
	_pos.setXY(pos);
	_wpos	=	wpos;		//		setWPos(wpos); coz no test.
	_pos.setH((sint32)(_wpos.getRootCell()?_wpos.getRootCell()->getMetricHeight(_wpos) : 0));
	
	// if we're not linked to the world map then nothing to do
	CPersistentOfPhysical	&persOfPhys=getPersistent();
	if	(persOfPhys.isLinkedToWorldMap())
	{
		CAIInstance* aii = getAIInstance();
		persOfPhys.linkEntityToMatrix(pos, aii->botMatrix());
	}
}

//////////////////////////////////////////////////////////////////////////////

NLMISC_COMMAND(targeterChoiceAlgorithm,"Set algorithm used to select targeters","[list|<algorithm name>]")
{
	if(args.size()>1)
		return false;
	
	if(args.size()==1)
	{
		if (args[0]=="list")
		{
			log.displayNL("Possible algorithms are:");
			CKnapsackSolver::Algorithm algorithms[] = {
				CKnapsackSolver::Optimal,
					//				CKnapsackSolver::FullAddCheck,
					//				CKnapsackSolver::AddCheck,
					CKnapsackSolver::FastAddCheck,
					//				CKnapsackSolver::FullSingleReplace,
					//				CKnapsackSolver::SingleReplace,
					CKnapsackSolver::FastSingleReplace,
					CKnapsackSolver::VeryFastSingleReplace
			};
			size_t algorithmCount = sizeof(algorithms)/sizeof(algorithms[0]);
			for (size_t i=0; i<algorithmCount; ++i)
				log.displayNL(" - %s", CKnapsackSolver::toString(algorithms[i]).c_str());
		}
		else
		{
			CKnapsackSolver::Algorithm algorithm = CKnapsackSolver::fromString(args[0]);
			if (algorithm!=CKnapsackSolver::UndefinedAlgorithm)
				CTargetable<CAIEntityPhysical>::_TargeterChoiceAlgorithm = algorithm;
		}
	}
	
	log.displayNL("targeterChoiceAlgorithm is %s", CKnapsackSolver::toString(CTargetable<CAIEntityPhysical>::_TargeterChoiceAlgorithm).c_str());
	return true;
}

//////////////////////////////////////////////////////////////////////////////

NLMISC_COMMAND(entityPlayerVisibilityDistance,"Set distance (0 to 255) at which entities consider they see a player","")
{
	if(args.size()>1)
		return false;
	
	if(args.size()==1)
	{
		sint n;
		NLMISC::fromString(args[0], n);
		if (n>=0 && n<=255)
			CAIEntityPhysical::_PlayerVisibilityDistance = n;
	}
	
	log.displayNL("entityPlayerVisibilityDistance is %d",CAIEntityPhysical::_PlayerVisibilityDistance);
	return true;
}

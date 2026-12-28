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



#ifndef RYAI_PLACE_SHAPE_H
#define RYAI_PLACE_SHAPE_H

#include "nel/misc/types_nl.h"
#include "ai_place.h"
#include "states.h"

//#include "ai_place.h"
//#include "ai.h"
//#include "world_container.h"
//#include "nel/misc/variable.h"

// used to allow object to handle places.
/*
class CPlaceOwner
{
public:
	virtual std::string getFullName() const = 0;
	virtual	std::string	getIndexString() const = 0;
};
*/

//////////////////////////////////////////////////////////////////////////////
// CAIPlaceShape                                                            //
//////////////////////////////////////////////////////////////////////////////

///	This class implements places defined by a shape
class CAIPlaceShape
: public CAIPlace
, public CPlaceRandomPos
{
public:
	CAIPlaceShape(CPlaceOwner* owner, CAIAliasDescriptionNode* aliasDescription = NULL, bool warnOnInvalidPosition=false);
	
	/// @name CAIPlace implementation
	//@{
	virtual bool atPlace(CAIVector const& pos) const NL_OVERRIDE;
	virtual bool atPlace(const CAIVectorMirror &pos) const NL_OVERRIDE;
	virtual bool atPlace(CAIEntityPhysical const* entity) const NL_OVERRIDE;
	virtual CAIPos const& midPos() const NL_OVERRIDE;
	virtual RYAI_MAP_CRUNCH::CWorldPosition const& worldValidPos() const NL_OVERRIDE;
	virtual float getRadius() const NL_OVERRIDE;
	virtual void display(CStringWriter& stringWriter) const NL_OVERRIDE { }
	virtual AITYPES::TVerticalPos getVerticalPos() const NL_OVERRIDE;
	virtual void getRandomPos(RYAI_MAP_CRUNCH::CWorldPosition& pos) const NL_OVERRIDE;
	//@}
	
	/// @name CPlaceRandomPos implementation
	//@{
	virtual bool calcRandomPos(CAIPos& pos) const NL_OVERRIDE;
	//@}
	
	/// name, when given, names the place in the shape's warnings where it has no alias of its own
	bool setPatat(AITYPES::TVerticalPos verticalPos, std::vector<CAIVector> const& points, std::string const& name = std::string());

private:
	RYAI_MAP_CRUNCH::CWorldPosition	_WorldValidPos;
	CAIPos	_MidPos;
	
	CShape	_Shape;
};

#endif

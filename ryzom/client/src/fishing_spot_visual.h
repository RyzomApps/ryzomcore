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

#ifndef NL_FISHING_SPOT_VISUAL_H
#define NL_FISHING_SPOT_VISUAL_H

#include "nel/misc/types_nl.h"
#include "nel/misc/vector.h"
#include "nel/misc/sheet_id.h"
#include "nel/3d/u_instance.h"

class CEntityCL;

/**
 * Client-side visuals of a fishing spot (the fishing_spot.forage_source entity).
 *
 * A fishing spot shows its fish just below the water surface, and a permanent ripple
 * ring marks the spot at the surface. The server POSZ cannot place the fish there:
 * CEntityCL::snapToGround() overwrites the Z of a non-user entity standing in water,
 * so the height is decided here instead. The two heights are fixed constants on
 * purpose: they must not be configurable (see projects/fishing/PLAN.md).
 *
 * \author dev
 * \date 2026
 */
class CFishingSpotVisual
{
public:
	/// Sheet id of fishing_spot.forage_source, resolved against the deployed sheet id table.
	static const NLMISC::CSheetId &spotSheetId();

	/// Tell whether an entity is a fishing spot (as opposed to a regular forage source).
	static bool isFishingSpot(const NLMISC::CSheetId &sheetId);

	/// Half size of the selection box of a fishing spot (FI-39): the spot sheet's FX
	/// (fish school) is a wide particle system whose AABB would scale the selection
	/// reticle and the click primitive to the FX spread instead of the spot.
	static const float SelectionHalfSize;

	/// Z at which the fish of a fishing spot are drawn, from the water surface height.
	static float fishZ(float waterHeight);

	/// Display name of a fishing spot (mpFishingSpot phrase).
	static std::string spotName();

	/// Create or move the ripple ring of a visible fishing spot at the water surface.
	/// Does nothing when the entity is not a fishing spot or when it does not stand in water.
	void syncRing(CEntityCL *entity);

	/// Remove the ripple ring of a fishing spot (called from the entity destructor).
	void removeRing(const CEntityCL *entity);

	/// FI-125: hide the ripple ring of the fishing spot nearest to a world position (a strike
	/// must not ripple). Returns false when no ring is near. The ring stays recorded at its
	/// position, so surfaceZNear keeps reporting the water height of the fight spot.
	bool suppressRingNear(float x, float y);

	/// FI-125: let the hidden rings back: the fight at the spot ended, the spot shows its ring
	/// again (the recorded entities get their ring rebuilt at once).
	void releaseSuppressedRings();

	/// Water surface height of the ripple ring of the fishing spot nearest to a world position
	/// in metres, false when no ring is near (FI-55: position of the bite ripple).
	bool surfaceZNear(float x, float y, float &waterHeight);

private:
	/// Nearest ring to a world position (metres). 'includeSuppressed' also searches the rings
	/// hidden by a strike; returns false when no ring is within the search radius.
	bool nearestRing(float x, float y, bool includeSuppressed, const CEntityCL *&entity, NLMISC::CVector &position);

	/// Water surface height at the position of an entity, false when the entity is not on water.
	static bool waterHeightAt(const CEntityCL *entity, float &waterHeight);

	/// One ring instance per fishing spot entity, keyed by the entity pointer.
	typedef std::map<const CEntityCL *, NL3D::UInstance> TRings;

	/// FI-125: rings hidden while their spot is being fished: entity -> last ring position.
	typedef std::map<const CEntityCL *, NLMISC::CVector> TSuppressedRings;

	/// Active ripple rings.
	TRings _Rings;

	/// FI-125: ripple rings hidden by a strike, waiting for the fight to end.
	TSuppressedRings _SuppressedRings;
};

/// Global manager for the ripple rings of fishing spots.
extern CFishingSpotVisual FishingSpotVisual;

#endif // NL_FISHING_SPOT_VISUAL_H

/* End of fishing_spot_visual.h */

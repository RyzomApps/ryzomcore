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

#include "fishing_spot_visual.h"

#include "entity_cl.h"
#include "pacs_client.h"

#include "nel/3d/u_particle_system_instance.h"
#include "nel/3d/u_scene.h"
#include "nel/misc/i18n.h"

using namespace NL3D;
using namespace NLMISC;

extern UScene *Scene;

namespace {

// The fish swim this many metres below the water surface. Fixed constant, not configurable.
const float FishDepthUnderSurface = 0.5f;

// Ripple ring shown at the water surface of a fishing spot. Above-water surface ripple (flat
// ripple plane, texture rippleB.tga), shipped in sfx.bnp. The earlier StepSwimUnderWater.ps is
// the underwater-only swim trail (ground_fx_manager.cpp) and stayed invisible from the shore.
const char *RingFXName = "eauripple.ps";

// Z bias used for FX riding the water surface, same as the ground FX manager uses for water FX.
const float RingZBias = 0.2f;

// FI-55: search radius for the spot of a cast or bite. FishingRange keeps the action within a
// few metres of the character, so a spot further than this is not the one being fished.
const float SplashSpotSearchRadius = 10.0f;

// Track the nearest ring to (x, y): a candidate closer than bestDist replaces the match.
void considerRing(const CEntityCL *entity, const CVector &ringPos, float x, float y, float &bestDist,
    const CEntityCL *&bestEntity, CVector &bestPos, bool &found)
{
	const float dx = ringPos.x - x;
	const float dy = ringPos.y - y;
	const float dist = sqrtf(dx * dx + dy * dy);
	if (dist >= bestDist)
		return;
	bestDist = dist;
	bestEntity = entity;
	bestPos = ringPos;
	found = true;
}

} // namespace //

/// Half size of the selection box of a fishing spot (FI-39).
const float CFishingSpotVisual::SelectionHalfSize = 1.0f;

/*
 * Sheet id of fishing_spot.forage_source.
 * Resolved on first use (the sheet id table is deployed before entities are built).
 */
const CSheetId &CFishingSpotVisual::spotSheetId()
{
	static CSheetId id;
	if (!id || id == CSheetId::Unknown)
		id = CSheetId("fishing_spot.forage_source");
	return id;
}

/*
 * Tell whether an entity is a fishing spot.
 */
bool CFishingSpotVisual::isFishingSpot(const CSheetId &sheetId)
{
	return sheetId == spotSheetId();
}

/*
 * Z at which the fish of a fishing spot are drawn.
 */
float CFishingSpotVisual::fishZ(float waterHeight)
{
	return waterHeight - FishDepthUnderSurface;
}

/*
 * Display name of a fishing spot.
 */
std::string CFishingSpotVisual::spotName()
{
	return CI18N::get("mpFishingSpot");
}

/*
 * Nearest ripple ring to a world position in metres (FI-55/FI-125). Active rings are searched
 * first, then the hidden ones when 'includeSuppressed' is set; a hidden ring keeps its recorded
 * position so the fight spot still reports its water height.
 */
bool CFishingSpotVisual::nearestRing(float x, float y, bool includeSuppressed, const CEntityCL *&entity, CVector &position)
{
	float bestDist = SplashSpotSearchRadius;
	bool found = false;

	for (TRings::iterator it = _Rings.begin(); it != _Rings.end(); ++it)
		considerRing(it->first, it->second.getPos(), x, y, bestDist, entity, position, found);

	if (includeSuppressed)
	{
		for (TSuppressedRings::iterator it = _SuppressedRings.begin(); it != _SuppressedRings.end(); ++it)
			considerRing(it->first, it->second, x, y, bestDist, entity, position, found);
	}

	return found;
}

/*
 * Water surface height at the position of an entity.
 */
bool CFishingSpotVisual::waterHeightAt(const CEntityCL *entity, float &waterHeight)
{
	if (GR == nullptr)
		return false;

	const NLPACS::UMovePrimitive *primitive = entity->getPrimitive();
	if (primitive == nullptr)
		return false;

	NLPACS::UGlobalPosition gPos;
	primitive->getGlobalPosition(gPos, dynamicWI);

	// Interior never has a water surface.
	if (GR->isInterior(gPos))
		return false;

	return GR->isWaterPosition(gPos, waterHeight);
}

/*
 * Create or move the ripple ring of a visible fishing spot at the water surface.
 */
void CFishingSpotVisual::syncRing(CEntityCL *entity)
{
	if (entity == nullptr || Scene == nullptr || !isFishingSpot(entity->sheetId()))
		return;

	// FI-125: a strike hides the ring of the spot being fished; do not build it back up
	if (_SuppressedRings.find(entity) != _SuppressedRings.end())
		return;

	float waterHeight = 0.f;
	if (!waterHeightAt(entity, waterHeight))
		return;

	CVector ringPos((float)entity->pos().x, (float)entity->pos().y, waterHeight);

	TRings::iterator it = _Rings.find(entity);
	if (it == _Rings.end())
	{
		UInstance instance = Scene->createInstance(RingFXName);
		if (instance.empty())
		{
			nlwarning("Fishing spot: ripple FX '%s' not found.", RingFXName);
			return;
		}

		UParticleSystemInstance fxInst;
		fxInst.cast(instance);
		if (fxInst.empty())
		{
			// not a particle system instance
			Scene->deleteInstance(instance);
			nlwarning("Fishing spot: '%s' is not a particle system.", RingFXName);
			return;
		}

		// The ring rides the water surface, so it needs the same z bias as the water FX.
		fxInst.setZBias(RingZBias);
		fxInst.setPos(ringPos);

		it = _Rings.insert(std::make_pair(entity, instance)).first;
	}

	// Follow the spot and the water level; the cluster system must follow the entity too.
	if (it->second.getPos() != ringPos)
		it->second.setPos(ringPos);
	it->second.setClusterSystem(entity->getClusterSystem());
}

/*
 * Remove the ripple ring of a fishing spot.
 */
void CFishingSpotVisual::removeRing(const CEntityCL *entity)
{
	if (entity == nullptr)
		return;

	// FI-125: a spot that leaves the world while its ring is hidden must not stay suppressed
	_SuppressedRings.erase(entity);

	TRings::iterator it = _Rings.find(entity);
	if (it == _Rings.end())
		return;

	if (Scene && !it->second.empty())
		Scene->deleteInstance(it->second);
	_Rings.erase(it);
}

/*
 * FI-125: hide the ripple ring of the spot nearest to a world position (owner finding
 * 2026-12-24: no ripples at the strike). The instance is deleted, so the ripple is gone at once;
 * its position is kept so surfaceZNear still knows the water height of the fight spot, and
 * syncRing will not build the ring back up while it stays suppressed.
 */
bool CFishingSpotVisual::suppressRingNear(float x, float y)
{
	const CEntityCL *entity = nullptr;
	CVector ringPos;
	if (!nearestRing(x, y, false, entity, ringPos))
		return false;
	TRings::iterator best = _Rings.find(entity);
	if (best == _Rings.end())
		return false;

	// read the position before the instance is gone
	_SuppressedRings[entity] = best->second.getPos();
	if (Scene && !best->second.empty())
		Scene->deleteInstance(best->second);
	_Rings.erase(best);

	return true;
}

/*
 * FI-125: the fight at a spot is over: build the hidden rings back at once. The recorded position
 * is only kept while the ring is hidden and the record is erased with the entity (removeRing), so
 * every key here is still a live entity; syncRing re-resolves the water height itself.
 */
void CFishingSpotVisual::releaseSuppressedRings()
{
	if (_SuppressedRings.empty())
		return;

	TSuppressedRings suppressed;
	suppressed.swap(_SuppressedRings);
	for (TSuppressedRings::iterator it = suppressed.begin(); it != suppressed.end(); ++it)
		syncRing(const_cast<CEntityCL *>(it->first));
}

/*
 * Water surface height of the ripple ring of the fishing spot nearest to a world position in
 * metres (FI-55: the bite impulse knows only the spot x/y; its ring is the live water height).
 * FI-125: a ring hidden by a strike still reports its recorded height, the water did not move.
 */
bool CFishingSpotVisual::surfaceZNear(float x, float y, float &waterHeight)
{
	const CEntityCL *entity = nullptr;
	CVector position;
	if (!nearestRing(x, y, true, entity, position))
		return false;
	waterHeight = position.z;
	return true;
}

// Global manager for the ripple rings of fishing spots.
CFishingSpotVisual FishingSpotVisual;

/* End of fishing_spot_visual.cpp */

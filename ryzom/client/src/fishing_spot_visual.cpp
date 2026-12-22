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

#include "debug_client.h"
#include "entity_cl.h"
#include "fx_manager.h"
#include "pacs_client.h"

#include "nel/3d/u_particle_system_instance.h"
#include "nel/3d/u_scene.h"
#include "nel/misc/i18n.h"
#include "nel/misc/variable.h"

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

// Safety limit: one ring per spot entity, spots never reach this in a loaded zone.
const uint32 MaxRingInstances = 64;

// FI-55: search radius for the spot of a cast or bite. FishingRange keeps the action within a
// few metres of the character, so a spot further than this is not the one being fished.
const float SplashSpotSearchRadius = 10.0f;

} // namespace //

// FI-55: the cast ripple. The owner asked to reuse the surface ripple FX for it, so the ring
// particle system is played once for a short time at the spot instead of permanently.
NLMISC::CVariable<std::string> FishingSplashFxName("client", "FishingSplashFxName",
    "Fishing: particle system played once at the spot when a cast lands",
    "eauripple.ps", 0, true);

NLMISC::CVariable<float> FishingSplashFxSeconds("client", "FishingSplashFxSeconds",
    "Fishing: how long the cast ripple lasts (seconds)", 2.5f, 0, true);

// FI-74: the cast splash burst. The flat ripple plane alone reads as a surface wiggle, not as
// something entering the water (owner finding: no splash on a cast). clapclapsplash.ps is the
// vertical burst shipped in the same sfx.bnp (graphics sfx/moving/clapclapsplash.ps); it was
// never referenced by any code. An empty name turns the burst off and keeps the ripple.
NLMISC::CVariable<std::string> FishingCastSplashFxName("client", "FishingCastSplashFxName",
    "Fishing: particle system for the cast splash burst at the spot water surface",
    "clapclapsplash.ps", 0, true);

NLMISC::CVariable<float> FishingCastSplashFxSeconds("client", "FishingCastSplashFxSeconds",
    "Fishing: how long the cast splash burst lasts (seconds)", 2.0f, 0, true);

// Owner finding 2026-12-22: the burst is authored for a big creature splash, far too large for a
// fishing cast, and it must start after the cast swing has thrown the line. Scale the spawned
// instance and delay its start; the FX asset itself stays untouched.
NLMISC::CVariable<float> FishingCastSplashScale("client", "FishingCastSplashScale",
    "Fishing: uniform scale of the cast splash burst (1 = as authored)", 0.35f, 0, true);

NLMISC::CVariable<float> FishingCastSplashDelay("client", "FishingCastSplashDelay",
    "Fishing: delay before the cast splash burst starts, seconds after the cast (0 = with the ripple)",
    0.6f, 0, true);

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
	const std::string &name = CI18N::get("mpFishingSpot");

	// While the mpFishingSpot phrase is not deployed, CI18N::get returns a "<NotExist:...>" marker.
	if (name.empty() || name.compare(0, 10, "<NotExist:") == 0)
		return CI18N::get("mpSource");

	return name;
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

	float waterHeight = 0.f;
	if (!waterHeightAt(entity, waterHeight))
		return;

	CVector ringPos((float)entity->pos().x, (float)entity->pos().y, waterHeight);

	TRings::iterator it = _Rings.find(entity);
	if (it == _Rings.end())
	{
		if (_Rings.size() >= MaxRingInstances)
			return;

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

	TRings::iterator it = _Rings.find(entity);
	if (it == _Rings.end())
		return;

	if (Scene && !it->second.empty())
		Scene->deleteInstance(it->second);
	_Rings.erase(it);
}

/*
 * Play one short FX instance at the water surface of a fishing spot and write its proof line.
 * tag is the log prefix naming the effect, so the cast ripple and the cast splash stay
 * distinguishable in client.log. An empty name turns that one layer off.
 */
void CFishingSpotVisual::playSurfaceFx(const std::string &fxName, float seconds, const char *tag,
    CEntityCL *entity, float waterHeight)
{
	if (fxName.empty())
		return;

	NL3D::UParticleSystemInstance fx = FXMngr.instantFX(fxName, seconds);
	if (fx.empty())
	{
		nlwarning("Fishing spot: %s FX '%s' not found.", tag, fxName.c_str());
		return;
	}

	fx.setZBias(RingZBias);
	fx.setPos(CVector((float)entity->pos().x, (float)entity->pos().y, waterHeight));
	fx.setClusterSystem(entity->getClusterSystem());

	nlinfo("%s at the fishing spot (%.1f, %.1f), water z %.2f, FX '%s'",
	    tag, entity->pos().x, entity->pos().y, waterHeight, fxName.c_str());
}

/*
 * Play one short ripple burst at the water surface of a fishing spot (FI-55: the cast ripple).
 * FXMngr removes the instance after FishingSplashFxSeconds; the spot's permanent ring is not
 * touched. The proof line is the FI-55 log evidence.
 */
void CFishingSpotVisual::playSplash(CEntityCL *entity)
{
	if (entity == nullptr)
		return;
	if (!isFishingSpot(entity->sheetId()))
		return;

	const std::string &fxName = FishingSplashFxName.get();
	const std::string &burstName = FishingCastSplashFxName.get();
	if (fxName.empty() && burstName.empty())
		return;

	float waterHeight = 0.f;
	if (!waterHeightAt(entity, waterHeight))
	{
		if (VerboseAnimUser)
			nlinfo("FI-55: cast ripple skipped, no water surface at the targeted spot");
		return;
	}

	// FI-74: the ring (surface) and the burst (vertical) are two layers, each cfg-switchable.
	playSurfaceFx(FishingSplashFxName.get(), FishingSplashFxSeconds.get(), "FI-55: cast ripple", entity,
	    waterHeight);

	if (burstName.empty())
		return;

	float scale = FishingCastSplashScale.get();
	if (scale < 0.01f)
		scale = 0.01f;
	float delay = FishingCastSplashDelay.get();
	if (delay < 0.f)
		delay = 0.f;

	// RingZBias is lifted into the position because deferFX has no z-bias parameter.
	const CVector burstPos((float)entity->pos().x, (float)entity->pos().y, waterHeight + RingZBias);
	if (delay > 0.f)
	{
		NLMISC::CMatrix matrix;
		matrix.identity();
		matrix.setScale(scale);
		matrix.setPos(burstPos);
		FXMngr.deferFX(burstName, matrix, delay, FishingCastSplashFxSeconds.get());
	}
	else
	{
		NL3D::UParticleSystemInstance fx = FXMngr.instantFX(burstName, FishingCastSplashFxSeconds.get());
		if (fx.empty())
		{
			nlwarning("Fishing spot: FI-74: cast splash FX '%s' not found.", burstName.c_str());
			return;
		}
		fx.setZBias(RingZBias);
		fx.setScale(scale, scale, scale);
		fx.setPos(burstPos);
		fx.setClusterSystem(entity->getClusterSystem());
	}

	nlinfo("FI-74: cast splash at the fishing spot (%.1f, %.1f), water z %.2f, FX '%s', scale %.2f, delay %.2f s",
	    entity->pos().x, entity->pos().y, waterHeight, burstName.c_str(), scale, delay);
}

/*
 * Water surface height of the ripple ring of the fishing spot nearest to a world position in
 * metres (FI-55: the bite impulse knows only the spot x/y; its ring is the live water height).
 */
bool CFishingSpotVisual::surfaceZNear(float x, float y, float &waterHeight)
{
	float bestDist = SplashSpotSearchRadius;
	bool found = false;

	for (TRings::iterator it = _Rings.begin(); it != _Rings.end(); ++it)
	{
		const CVector ringPos = it->second.getPos();
		const float dx = ringPos.x - x;
		const float dy = ringPos.y - y;
		const float dist = sqrtf(dx * dx + dy * dy);
		if (dist < bestDist)
		{
			bestDist = dist;
			waterHeight = ringPos.z;
			found = true;
		}
	}

	return found;
}

// Global manager for the ripple rings of fishing spots.
CFishingSpotVisual FishingSpotVisual;

/* End of fishing_spot_visual.cpp */

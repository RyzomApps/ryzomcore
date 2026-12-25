// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2010  Winch Gate Property Limited
//
// This source file has been modified by the following contributors:
// Copyright (C) 2013  Laszlo KIS-ADAM (dfighter) <dfighter1985@gmail.com>
// Copyright (C) 2020  Jan BOON (Kaetemi) <jan.boon@kaetemi.be>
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
#include "fishing_bite_fx.h"

#include "nel/misc/string_mapper.h"

#include "game_share/fishing.h"
#include "fishing_spot_visual.h"
#include "fishing_presentation.h"
#include "fx_manager.h"
#include "sound_manager.h"
#include "user_entity.h"

/*
 * Bite cue at the spot (FI-55/FI-115): the surface wake around a swimming character
 * (StepSwimIdle.ps, the water FX picked by ground_fx_manager.cpp when an entity is idle in
 * water) at scale 2.0 for the strike window (2.5 s + 0.3 s slack), with the water_fish onset
 * sound (one-shot effects:game sheet). Owner finding 2026-12-25: eauripple.ps blended into the
 * always-on spot ring and the eauwaves.ps trial read as a strike splash instead.
 */
const char *const BiteFxName = "StepSwimIdle.ps";
const float BiteFxSeconds = 2.8f;
const float BiteFxScale = 2.0f;
const char *const BiteSound = "water_fish";

/*
 * msg.xml FISHING:BITE (EGS CFishingPhrase::sendBiteFx): two sint32, the spot position in millimetres.
 * The height is the user's own: the server only sends the impulse to a character fishing in that spot,
 * and RangeMeters keeps the spot within a few metres of it. FXMngr removes the FX after the timeout.
 */
void impulseFishingBiteFx(NLMISC::CBitMemStream &impulse)
{
	try
	{
		sint32 xMm = 0;
		sint32 yMm = 0;
		impulse.serial(xMm);
		impulse.serial(yMm);

		// the body is untrusted: a spot is far inside the wire box, ignore anything else
		float x = 0.f;
		float y = 0.f;
		if (!FISHING::decodeSpotPositionMm(xMm, yMm, x, y))
			return;

		if (UserEntity == nullptr)
			return;

		// FI-117: arm the strike cue on the bite onset, before the FX and sound layers
		FishingPresentation.onBite(x, y);

		// FI-55: the ripple rides the water surface. The ring of the spot at that position is the live
		// water height; without a ring (spot off screen) fall back to the user's own height.
		float waterZ = 0.f;
		const bool onWater = FishingSpotVisual.surfaceZNear(x, y, waterZ);
		if (!onWater)
			waterZ = UserEntity->pos().z;

		NL3D::UParticleSystemInstance fx = FXMngr.instantFX(BiteFxName, BiteFxSeconds);
		if (!fx.empty())
		{
			if (onWater)
				fx.setZBias(0.2f);
			fx.setScale(BiteFxScale, BiteFxScale, BiteFxScale);
			fx.setClusterSystem(UserEntity->getClusterSystem());
			fx.setPos(CVector(x, y, waterZ));
			// FI-125: hand the live ripple to the presentation, the strike ends it
			FishingPresentation.onBiteRipple(fx);
			nlinfo("FI-55: bite ripple at the fishing spot (%.1f, %.1f), z %.2f, FX '%s', scale %.2f",
			    x, y, waterZ, BiteFxName, BiteFxScale);
		}
		else
		{
			nlwarning("<impulseFishingBiteFx> can't create the bite FX '%s'", BiteFxName);
		}

		// FI-115: the onset sound on the same impulse, once per bite, at the spot water surface
		if (SoundMngr != nullptr)
		{
			const NLMISC::TStringId soundId = NLMISC::CStringMapper::map(BiteSound);
			if (SoundMngr->spawnSource(soundId, CVector(x, y, waterZ)))
				nlinfo("FI-115: bite sound '%s' at the fishing spot (%.1f, %.1f), z %.2f",
				    BiteSound, x, y, waterZ);
			else
				nlwarning("<impulseFishingBiteFx> bite sound '%s' not spawned (unknown sheet?)",
				    BiteSound);
		}
	}
	catch (const NLMISC::Exception &e)
	{
		nlwarning("<impulseFishingBiteFx> bad FISHING:BITE body, skipped: %s", e.what());
	}
}

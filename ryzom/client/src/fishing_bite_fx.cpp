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

#include "fishing_spot_visual.h"
#include "fishing_presentation.h"
#include "fx_manager.h"
#include "sound_manager.h"
#include "user_entity.h"

/*
 * Bite cue at the spot (FI-55/FI-115): eauripple.ps at scale 2.5 for the strike window
 * (2.5 s + 0.3 s slack), with the water_fish onset sound (one-shot effects:game sheet).
 */
const char *const BiteFxName = "eauripple.ps";
const float BiteFxSeconds = 2.8f;
const float BiteFxScale = 2.5f;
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
		sint32 x = 0;
		sint32 y = 0;
		impulse.serial(x);
		impulse.serial(y);

		// the body is untrusted: a spot is far inside this box, ignore anything else
		const sint32 maxMM = 100000000;
		if (x < -maxMM || x > maxMM || y < -maxMM || y > maxMM)
			return;

		if (UserEntity == nullptr)
			return;

		// FI-117: arm the strike cue on the bite onset, before the FX and sound layers
		FishingPresentation.onBite((float)x / 1000.0f, (float)y / 1000.0f);

		// FI-55: the ripple rides the water surface. The ring of the spot at that position is the live
		// water height; without a ring (spot off screen) fall back to the user's own height.
		float waterZ = 0.f;
		const bool onWater = FishingSpotVisual.surfaceZNear((float)x / 1000.0f, (float)y / 1000.0f, waterZ);
		if (!onWater)
			waterZ = UserEntity->pos().z;

		NL3D::UParticleSystemInstance fx = FXMngr.instantFX(BiteFxName, BiteFxSeconds);
		if (!fx.empty())
		{
			if (onWater)
				fx.setZBias(0.2f);
			fx.setScale(BiteFxScale, BiteFxScale, BiteFxScale);
			fx.setClusterSystem(UserEntity->getClusterSystem());
			fx.setPos(CVector((float)x / 1000.0f, (float)y / 1000.0f, waterZ));
			// FI-125: hand the live ripple to the presentation, the strike ends it
			FishingPresentation.onBiteRipple(fx);
			nlinfo("FI-55: bite ripple at the fishing spot (%.1f, %.1f), z %.2f, FX '%s', scale %.2f",
			    (float)x / 1000.0f, (float)y / 1000.0f, waterZ, BiteFxName, BiteFxScale);
		}
		else
		{
			nlwarning("<impulseFishingBiteFx> can't create the bite FX '%s'", BiteFxName);
		}

		// FI-115: the onset sound on the same impulse, once per bite, at the spot water surface
		if (SoundMngr != nullptr)
		{
			const NLMISC::TStringId soundId = NLMISC::CStringMapper::map(BiteSound);
			if (SoundMngr->spawnSource(soundId, CVector((float)x / 1000.0f, (float)y / 1000.0f, waterZ)))
				nlinfo("FI-115: bite sound '%s' at the fishing spot (%.1f, %.1f), z %.2f",
				    BiteSound, (float)x / 1000.0f, (float)y / 1000.0f, waterZ);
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

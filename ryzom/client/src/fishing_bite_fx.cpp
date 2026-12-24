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
#include "nel/misc/variable.h"

#include "fishing_spot_visual.h"
#include "fishing_presentation.h"
#include "fx_manager.h"
#include "sound_manager.h"
#include "user_entity.h"

/*
 * The particle system to play at the spot when a fish takes the bite. The default was
 * eauwaves.ps which reads clearly against the spot ring but was otherwise invisible; switched
 * to eauripple.ps (the always-on spot ring, visible at scale 0.60 in spook FX) at a larger
 * scale so the one-shot bite cue is clearly distinct.
 * An empty name turns the FX off client side too.
 */
NLMISC::CVariable<std::string> FishingBiteFxName("client", "FishingBiteFxName",
    "Fishing: particle system to play at the spot when a fish takes the bait",
    "eauripple.ps", 0, true);

// FI-115: the ripple now lasts the strike window (server FishingStrikeWindow 2.5 + slack 0.3,
// FI-114 tuning), not 4 s: outliving the bite action read as "action over" instead of "strike now".
NLMISC::CVariable<float> FishingBiteFxSeconds("client", "FishingBiteFxSeconds",
    "Fishing: how long the client keeps the bite FX (seconds)",
    2.8f, 0, true);

// FI-55 bite FX default: eauripple.ps at scale 2.5, enlarged so the one-shot bite cue
// reads clearly at the spot for a few seconds without being confused with the spot ring.
NLMISC::CVariable<float> FishingBiteFxScale("client", "FishingBiteFxScale",
    "Fishing: uniform scale of the bite ripple (1 = as authored, the spot ring uses 1.0)",
    2.5f, 0, true);

/*
 * FI-115: bite onset sound on the same FISHING:BITE impulse (owner finding 2026-12-23: the
 * reaction gaps came from an onset the player did not read; hearing is the fastest reaction
 * channel). Default water_fish, a one-shot effects:game sheet in the live sounds.packed_sheets
 * next to prospect_splash (its looping counterpart is water_fish_cycle), so the bite is heard
 * as distinct from the cast splash (prospect_splash). An empty name turns the sound off.
 */
NLMISC::CVariable<std::string> FishingBiteSound("client", "FishingBiteSound",
    "Fishing: one-shot sound played at the spot when a fish takes the bait (empty = off)",
    "water_fish", 0, true);

/*
 * msg.xml FISHING:BITE (EGS CFishingPhrase::sendBiteFx): two sint32, the spot position in millimetres.
 * The height is the user's own: the server only sends the impulse to a character fishing in that spot,
 * and FishingRange keeps the spot within a few metres of it. FXMngr removes the FX after the timeout.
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

		// FI-117: arm the strike cue on the bite onset, before the optional FX and sound layers,
		// so the cue shows even with FishingBiteFxName and FishingBiteSound empty.
		FishingPresentation.onBite((float)x / 1000.0f, (float)y / 1000.0f);

		// FI-55: the ripple rides the water surface. The ring of the spot at that position is the live
		// water height; without a ring (spot off screen) fall back to the user's own height. The bite
		// sound (FI-115) uses the same spot position.
		float waterZ = 0.f;
		const bool onWater = FishingSpotVisual.surfaceZNear((float)x / 1000.0f, (float)y / 1000.0f, waterZ);
		if (!onWater)
			waterZ = UserEntity->pos().z;

		const std::string &fxName = FishingBiteFxName.get();
		if (!fxName.empty())
		{
			NL3D::UParticleSystemInstance fx = FXMngr.instantFX(fxName, FishingBiteFxSeconds.get());
			if (!fx.empty())
			{
				if (onWater)
					fx.setZBias(0.2f);
				float scale = FishingBiteFxScale.get();
				if (scale < 0.01f)
					scale = 0.01f;
				fx.setScale(scale, scale, scale);
				fx.setClusterSystem(UserEntity->getClusterSystem());
				fx.setPos(CVector((float)x / 1000.0f, (float)y / 1000.0f, waterZ));
				nlinfo("FI-55: bite ripple at the fishing spot (%.1f, %.1f), z %.2f, FX '%s', scale %.2f",
				    (float)x / 1000.0f, (float)y / 1000.0f, waterZ, fxName.c_str(), scale);
			}
			else
			{
				nlwarning("<impulseFishingBiteFx> can't create the bite FX '%s'", fxName.c_str());
			}
		}

		// FI-115: the onset sound on the same impulse, once per bite, at the spot water surface
		const std::string &soundName = FishingBiteSound.get();
		if (!soundName.empty() && SoundMngr != nullptr)
		{
			const NLMISC::TStringId soundId = NLMISC::CStringMapper::map(soundName);
			if (SoundMngr->spawnSource(soundId, CVector((float)x / 1000.0f, (float)y / 1000.0f, waterZ)))
				nlinfo("FI-115: bite sound '%s' at the fishing spot (%.1f, %.1f), z %.2f",
				    soundName.c_str(), (float)x / 1000.0f, (float)y / 1000.0f, waterZ);
			else
				nlwarning("<impulseFishingBiteFx> bite sound '%s' not spawned (unknown sheet?)",
				    soundName.c_str());
		}
	}
	catch (const NLMISC::Exception &e)
	{
		nlwarning("<impulseFishingBiteFx> bad FISHING:BITE body, skipped: %s", e.what());
	}
}

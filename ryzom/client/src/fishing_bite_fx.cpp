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

#include "nel/misc/variable.h"

#include "fishing_spot_visual.h"
#include "fx_manager.h"
#include "user_entity.h"

/*
 * The particle system to play at the spot. It must be one the client knows: the surface waves
 * shipped in sfx.bnp (FI-55; StepSwimUnderWater.ps is the underwater swim trail and was not
 * visible from the shore). Owner finding 2026-12-23: eauripple.ps is the always-on spot ring FX,
 * so the one-shot bite copy was indistinguishable; eauwaves.ps reads clearly against the ring.
 * An empty name turns the FX off client side too.
 */
NLMISC::CVariable<std::string> FishingBiteFxName("client", "FishingBiteFxName",
    "Fishing: particle system to play at the spot when a fish takes the bait",
    "eauwaves.ps", 0, true);

NLMISC::CVariable<float> FishingBiteFxSeconds("client", "FishingBiteFxSeconds",
    "Fishing: how long the client keeps the bite FX (seconds)",
    4.0f, 0, true);

// FI-87: the spot ring is eauripple.ps at scale 1.0. The bite cue is a different asset (see
// above), and the one-shot pulse is enlarged so it reads clearly at the spot for a few seconds.
NLMISC::CVariable<float> FishingBiteFxScale("client", "FishingBiteFxScale",
    "Fishing: uniform scale of the bite ripple (1 = as authored, the spot ring uses 1.0)",
    2.0f, 0, true);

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

		const std::string &fxName = FishingBiteFxName.get();
		if (fxName.empty() || UserEntity == nullptr)
			return;

		NL3D::UParticleSystemInstance fx = FXMngr.instantFX(fxName, FishingBiteFxSeconds.get());
		if (fx.empty())
		{
			nlwarning("<impulseFishingBiteFx> can't create the bite FX '%s'", fxName.c_str());
			return;
		}

		// FI-55: the ripple rides the water surface. The ring of the spot at that position is the live
		// water height; without a ring (spot off screen) fall back to the user's own height.
		float waterZ = 0.f;
		if (FishingSpotVisual.surfaceZNear((float)x / 1000.0f, (float)y / 1000.0f, waterZ))
			fx.setZBias(0.2f);
		else
			waterZ = UserEntity->pos().z;

		float scale = FishingBiteFxScale.get();
		if (scale < 0.01f)
			scale = 0.01f;
		fx.setScale(scale, scale, scale);
		fx.setClusterSystem(UserEntity->getClusterSystem());
		fx.setPos(CVector((float)x / 1000.0f, (float)y / 1000.0f, waterZ));

		nlinfo("FI-55: bite ripple at the fishing spot (%.1f, %.1f), z %.2f, FX '%s', scale %.2f",
		    (float)x / 1000.0f, (float)y / 1000.0f, waterZ, fxName.c_str(), scale);
	}
	catch (const NLMISC::Exception &e)
	{
		nlwarning("<impulseFishingBiteFx> bad FISHING:BITE body, skipped: %s", e.what());
	}
}

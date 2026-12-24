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
#include "fishing_strike_fx.h"

#include "nel/misc/variable.h"

#include "fishing_spot_visual.h"
#include "fishing_presentation.h"
#include "fx_manager.h"
#include "user_entity.h"

/*
 * FI-80: the two strike FX at the fishing spot. An empty name turns that outcome's layer off
 * client side too. Owner finding 2026-12-23: a hooked strike must not cause a splash, so the
 * hook cue is off by default (the FI-80 hooked line is still logged without an FX); a cfg key
 * can re-enable a burst. The spook cue is the surface ripple, weaker than the bite ripple.
 */
NLMISC::CVariable<std::string> FishingStrikeHookFxName("client", "FishingStrikeHookFxName",
    "Fishing: particle FX played at the spot when a strike hooks a fish (empty = no FX)",
    "", 0, true);

NLMISC::CVariable<float> FishingStrikeHookFxSeconds("client", "FishingStrikeHookFxSeconds",
    "Fishing: how long the hook confirmation FX lasts (seconds)",
    1.2f, 0, true);

NLMISC::CVariable<float> FishingStrikeHookFxScale("client", "FishingStrikeHookFxScale",
    "Fishing: uniform scale of the hook confirmation FX (1 = as authored)",
    0.25f, 0, true);

NLMISC::CVariable<std::string> FishingStrikeSpookFxName("client", "FishingStrikeSpookFxName",
    "Fishing: particle FX played at the spot when the strike spooks the fish",
    "eauripple.ps", 0, true);

NLMISC::CVariable<float> FishingStrikeSpookFxSeconds("client", "FishingStrikeSpookFxSeconds",
    "Fishing: how long the spook FX lasts (seconds)",
    1.5f, 0, true);

NLMISC::CVariable<float> FishingStrikeSpookFxScale("client", "FishingStrikeSpookFxScale",
    "Fishing: uniform scale of the spook FX (1 = as authored)",
    0.6f, 0, true);

/*
 * msg.xml FISHING:STRIKE (EGS CFishingPhrase::sendStrikeFx): two sint32, the spot position in
 * millimetres, and a uint8 outcome (0 hooked, 1 spooked). Only the casting client receives it.
 * The body is untrusted: positions outside the box or an unknown outcome are ignored, a short
 * or malformed impulse is caught and skipped.
 */
void impulseFishingStrikeFx(NLMISC::CBitMemStream &impulse)
{
	try
	{
		sint32 x = 0;
		sint32 y = 0;
		uint8 outcome = 0;
		impulse.serial(x);
		impulse.serial(y);
		impulse.serial(outcome);

		const sint32 maxMM = 100000000;
		if (x < -maxMM || x > maxMM || y < -maxMM || y > maxMM || outcome > 1)
			return;

		const bool hooked = (outcome == 0);

		// FI-117: a spooked strike ends the bite window; the hooked cue hides with the first DRILL
		if (!hooked)
			FishingPresentation.onStrikeSpooked();

		const std::string &fxName = hooked ? FishingStrikeHookFxName.get() : FishingStrikeSpookFxName.get();
		if (fxName.empty())
		{
			// the hook cue is off by default (owner finding: strike must not splash); the
			// outcome is still proven in the log so a hooked strike remains verifiable.
			if (hooked)
				nlinfo("FI-80: strike hooked at the fishing spot (%.1f, %.1f), no hook FX (FishingStrikeHookFxName empty)",
				    (float)x / 1000.0f, (float)y / 1000.0f);
			return;
		}
		if (UserEntity == nullptr)
			return;

		const float seconds = hooked ? FishingStrikeHookFxSeconds.get() : FishingStrikeSpookFxSeconds.get();
		NL3D::UParticleSystemInstance fx = FXMngr.instantFX(fxName, seconds);
		if (fx.empty())
		{
			nlwarning("<impulseFishingStrikeFx> can't create the %s strike FX '%s'",
			    hooked ? "hook" : "spook", fxName.c_str());
			return;
		}

		// FI-55: the spot ring at that position is the live water height; without a ring
		// (spot off screen) fall back to the user's own height.
		float waterZ = 0.f;
		if (FishingSpotVisual.surfaceZNear((float)x / 1000.0f, (float)y / 1000.0f, waterZ))
			fx.setZBias(0.2f);
		else
			waterZ = UserEntity->pos().z;

		float scale = hooked ? FishingStrikeHookFxScale.get() : FishingStrikeSpookFxScale.get();
		if (scale < 0.01f)
			scale = 0.01f;

		fx.setScale(scale, scale, scale);
		fx.setClusterSystem(UserEntity->getClusterSystem());
		fx.setPos(CVector((float)x / 1000.0f, (float)y / 1000.0f, waterZ));

		nlinfo("FI-80: strike %s at the fishing spot (%.1f, %.1f), z %.2f, FX '%s', scale %.2f",
		    hooked ? "hooked" : "spooked", (float)x / 1000.0f, (float)y / 1000.0f, waterZ,
		    fxName.c_str(), scale);
	}
	catch (const NLMISC::Exception &e)
	{
		nlwarning("<impulseFishingStrikeFx> bad FISHING:STRIKE body, skipped: %s", e.what());
	}
}

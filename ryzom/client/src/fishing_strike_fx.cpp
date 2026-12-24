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

#include "fishing_presentation.h"

/*
 * FI-80/FI-125: the strike signal at the fishing spot. Owner findings 2026-12-23 (a hooked strike
 * must not splash) and 2026-12-24 (no ripples at the strike): neither outcome plays a water FX.
 * CFishingPresentation::onStrike ends the spot FX that are still running and hides the ring of the
 * fight spot for the fight.
 */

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

		FishingPresentation.onStrike((float)x / 1000.0f, (float)y / 1000.0f, hooked);

		nlinfo("FI-80: strike %s at the fishing spot (%.1f, %.1f), no strike FX",
		    hooked ? "hooked" : "spooked", (float)x / 1000.0f, (float)y / 1000.0f);
	}
	catch (const NLMISC::Exception &e)
	{
		nlwarning("<impulseFishingStrikeFx> bad FISHING:STRIKE body, skipped: %s", e.what());
	}
}

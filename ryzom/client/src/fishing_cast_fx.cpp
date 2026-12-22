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
#include "fishing_cast_fx.h"

#include "fishing_presentation.h"

/*
 * msg.xml FISHING:CAST (EGS CFishingPhrase::sendCastFx): two sint32, the spot position in
 * millimetres, and a uint8 cast method (0 Float, 1 Bottom, 2 Lure). Only the casting client
 * receives it, once per accepted cast.
 *
 * FI-74 step 1: validate the body as untrusted input and prove the impulse with a log line.
 * The cast travel and the splash/ripple on arrival (design/Fishing Presentation and Catch.md,
 * FI-74 task 4) build on this handler.
 */
void impulseFishingCastFx(NLMISC::CBitMemStream &impulse)
{
	try
	{
		sint32 x = 0;
		sint32 y = 0;
		uint8 method = 0;
		impulse.serial(x);
		impulse.serial(y);
		impulse.serial(method);

		// untrusted body: the spot is far inside this box and the method is 0..2,
		// a short or malformed impulse is ignored
		const sint32 maxMM = 100000000;
		if (x < -maxMM || x > maxMM || y < -maxMM || y > maxMM || method > 2)
			return;

		static const char *const methodNames[] = { "Float", "Bottom", "Lure" };
		nlinfo("FI-74: cast impulse at the fishing spot (%.1f, %.1f), method %s",
		    (float)x / 1000.0f, (float)y / 1000.0f, methodNames[method]);

		// FI-74 task 4: one cast travel FX towards the spot, splash and ripple on arrival
		FishingPresentation.onCast((float)x / 1000.0f, (float)y / 1000.0f, method);
	}
	catch (const NLMISC::Exception &e)
	{
		nlwarning("<impulseFishingCastFx> bad FISHING:CAST body, skipped: %s", e.what());
	}
}

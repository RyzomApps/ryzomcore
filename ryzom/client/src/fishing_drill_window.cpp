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
#include "fishing_drill_window.h"

#include "nel/misc/variable.h"

/*
 * Client-side gate and timing of the drill window (client.cfg). An off switch here mirrors
 * the empty FishingBiteFxName pattern: the impulse bodies are then ignored client side too.
 */
NLMISC::CVariable<bool> FishingDrillWindowEnabled("client", "FishingDrillWindow",
    "Fishing: process FISHING:DRILL snapshots and show the drill window",
    true, 0, true);

NLMISC::CVariable<float> FishingDrillTimeoutSeconds("client", "FishingDrillTimeoutSeconds",
    "Fishing: close the drill window when no FISHING:DRILL snapshot arrives for this long (seconds)",
    5.0f, 0, true);

NLMISC::CVariable<float> FishingDrillInterpSeconds("client", "FishingDrillInterpSeconds",
    "Fishing: time the drill window interpolates between two FISHING:DRILL snapshots (seconds)",
    0.5f, 0, true);

NLMISC::CVariable<float> FishingLandedShowSeconds("client", "FishingLandedShowSeconds",
    "Fishing: keep the landed fish result on screen after FISHING:LANDED (seconds)",
    4.0f, 0, true);

CFishingDrillWindow FishingDrillWindow;

CFishingDrillWindow::CFishingDrillWindow()
{
	_Active = false;
	_Previous = SFishingDrillSnapshot();
	_Current = SFishingDrillSnapshot();
	_PrevStamp = 0;
	_Stamp = 0;
	_ShownTired = false;
	_ShownSnap = false;
	_LandedQuality = 0;
	_LandedTitleClass = 0;
	_LandedStamp = 0;
}

// seconds since the current snapshot arrived
float CFishingDrillWindow::elapsedSeconds() const
{
	return (float)(NLMISC::CTime::getLocalTime() - _Stamp) / 1000.0f;
}

void CFishingDrillWindow::onDrillSnapshot(const SFishingDrillSnapshot &snapshot)
{
	const NLMISC::TTime now = NLMISC::CTime::getLocalTime();

	// first snapshot of a fight, or a stale one after a lost fight: open the state fresh
	if (!_Active || elapsedSeconds() > FishingDrillTimeoutSeconds.get())
	{
		_Active = true;
		_Previous = snapshot;
		_Current = snapshot;
		_PrevStamp = now;
		_Stamp = now;
		_ShownTired = snapshot.TiredEnough;
		_ShownSnap = snapshot.SnapWarning;
		nlinfo("FI-74: drill proof - window opened, fish title class %u",
		    (uint32)snapshot.TitleClass);
		return;
	}

	// chain the interpolation from what the window shows right now
	_Previous = displaySnapshot();
	_Current = snapshot;
	_PrevStamp = _Stamp;
	_Stamp = now;

	// proof lines fire on state transitions, not on every snapshot
	if (snapshot.TiredEnough && !_ShownTired)
	{
		_ShownTired = true;
		nlinfo("FI-74: drill proof - fish tired enough to land (tension %.1f)",
		    snapshot.Tension);
	}
	if (snapshot.SnapWarning && !_ShownSnap)
	{
		_ShownSnap = true;
		nlinfo("FI-74: drill proof - line strain warning (tension %.1f)",
		    snapshot.Tension);
	}
	else if (!snapshot.SnapWarning)
		_ShownSnap = false; // re-arm the strain proof after a Give line stroke
}

void CFishingDrillWindow::onLanded(uint16 quality, uint8 titleClass)
{
	_Active = false;
	_LandedQuality = quality;
	_LandedTitleClass = titleClass;
	_LandedStamp = NLMISC::CTime::getLocalTime();
}

bool CFishingDrillWindow::isActive() const
{
	if (!_Active)
		return false;
	return elapsedSeconds() <= FishingDrillTimeoutSeconds.get();
}

SFishingDrillSnapshot CFishingDrillWindow::displaySnapshot() const
{
	SFishingDrillSnapshot disp = _Current;
	if (!_Active)
		return disp;

	// gauges slide from what was shown when the current snapshot arrived to its values
	const float interp = FishingDrillInterpSeconds.get();
	float k = interp > 0.0f ? elapsedSeconds() / interp : 1.0f;
	if (k > 1.0f)
		k = 1.0f;
	disp.Tension = _Previous.Tension + (_Current.Tension - _Previous.Tension) * k;
	disp.Tiredness = _Previous.Tiredness + (_Current.Tiredness - _Previous.Tiredness) * k;
	disp.GreenLo = _Previous.GreenLo + (_Current.GreenLo - _Previous.GreenLo) * k;
	disp.GreenHi = _Previous.GreenHi + (_Current.GreenHi - _Previous.GreenHi) * k;
	return disp;
}

bool CFishingDrillWindow::landedResult(uint16 &quality, uint8 &titleClass) const
{
	if (_LandedStamp == 0)
		return false;
	const float shown = (float)(NLMISC::CTime::getLocalTime() - _LandedStamp) / 1000.0f;
	if (shown > FishingLandedShowSeconds.get())
		return false;
	quality = _LandedQuality;
	titleClass = _LandedTitleClass;
	return true;
}

/*
 * msg.xml FISHING:DRILL (EGS CFishingPhrase::sendDrillImpulse), only to the casting client:
 * four uint16 gauges as x10 (tension, tiredness, green band left and right, 0..1000), a uint8
 * flags byte (bit0 tired enough, bit1 dart shore side, bit2 dart sea side, bit3 snap warning)
 * and the uint8 fish title class. The body is untrusted: out-of-range fields ignore the
 * snapshot, a short or malformed impulse is caught and skipped.
 */
void impulseFishingDrillFx(NLMISC::CBitMemStream &impulse)
{
	if (!FishingDrillWindowEnabled.get())
		return;
	try
	{
		uint16 tension = 0;
		uint16 tiredness = 0;
		uint16 greenLo = 0;
		uint16 greenHi = 0;
		uint8 flags = 0;
		uint8 titleClass = 0;
		impulse.serial(tension);
		impulse.serial(tiredness);
		impulse.serial(greenLo);
		impulse.serial(greenHi);
		impulse.serial(flags);
		impulse.serial(titleClass);

		if (tension > 1000 || tiredness > 1000 || greenLo > 1000 || greenHi > 1000 || titleClass > 8)
			return;

		SFishingDrillSnapshot snapshot;
		snapshot.Tension = (float)tension / 10.0f;
		snapshot.Tiredness = (float)tiredness / 10.0f;
		snapshot.GreenLo = (float)greenLo / 10.0f;
		snapshot.GreenHi = (float)greenHi / 10.0f;
		if (snapshot.GreenHi < snapshot.GreenLo)
			std::swap(snapshot.GreenLo, snapshot.GreenHi);
		snapshot.TitleClass = titleClass;
		snapshot.TiredEnough = (flags & 1) != 0;
		snapshot.DartShore = (flags & 2) != 0;
		snapshot.DartSea = (flags & 4) != 0;
		snapshot.SnapWarning = (flags & 8) != 0;
		FishingDrillWindow.onDrillSnapshot(snapshot);
	}
	catch (const NLMISC::Exception &e)
	{
		nlwarning("<impulseFishingDrillFx> bad FISHING:DRILL body, skipped: %s", e.what());
	}
}

/*
 * msg.xml FISHING:LANDED (EGS CFishingPhrase::sendLandedFx), only to the casting client:
 * uint16 catch quality (1..250) and uint8 fish title class (0..8). The rod-up and catch FX
 * (FI-74 task 6) build on this handler; the proof line lands here already.
 */
void impulseFishingLandedFx(NLMISC::CBitMemStream &impulse)
{
	try
	{
		uint16 quality = 0;
		uint8 titleClass = 0;
		impulse.serial(quality);
		impulse.serial(titleClass);

		// untrusted body: the server clamps quality to 1..250 and the title class to 0..8
		if (quality < 1 || quality > 250 || titleClass > 8)
			return;

		nlinfo("FI-74: landed proof - catch quality %u, fish title class %u",
		    (uint32)quality, (uint32)titleClass);
		FishingDrillWindow.onLanded(quality, titleClass);
	}
	catch (const NLMISC::Exception &e)
	{
		nlwarning("<impulseFishingLandedFx> bad FISHING:LANDED body, skipped: %s", e.what());
	}
}

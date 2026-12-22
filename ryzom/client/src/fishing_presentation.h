// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2010  Winch Gate Property Limited
//
// This source file has been modified by the following contributors:
// Copyright (C) 2013  Laszlo KIS-ADAM (dfighter) <dfighter1985@gmail.com>
// Copyright (C) 2020  Jan BOON (Kaetemi) <dfighter1985@gmail.com>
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

#ifndef FISHING_PRESENTATION_H
#define FISHING_PRESENTATION_H

#include "nel/misc/types_nl.h"
#include "nel/misc/time_nl.h"
#include "nel/misc/vector.h"
#include "nel/3d/u_particle_system_instance.h"

namespace NLGUI {
class CInterfaceGroup;
class CViewBitmap;
class CViewText;
}

/*
 * FI-74 client presentation of a fishing fight (design/Fishing Presentation and Catch.md):
 * the drill window (fishing_drill.xml), the cast travel and impact FX, the rod-up and the
 * catch splash. It draws from CFishingDrillWindow state and from the accepted cast spot; it
 * simulates nothing itself. Called from the main loop tick (update) and from the cast impulse
 * handler (onCast). All FX names and durations come from client.cfg; an empty name turns the
 * layer off.
 */
class CFishingPresentation
{
public:
	CFishingPresentation();

	/// FISHING:CAST accepted: start the one cast travel FX towards the spot, impact on arrival.
	void onCast(float x, float y, uint8 method);

	/// Main loop tick: redraw the drill window, move the cast travel FX, close and catch.
	void update();

	/// True while this presentation played the cast splash: the EXTRACTING fallback in
	/// CUserEntity::applyBehaviour must not splash again for the same cast (FI-74 de-dup).
	bool castPresentationHandled() const;

private:
	/// Fetch the UI elements of fishing_drill.xml once; false while the window is not loaded.
	bool findWindow();

	/// Draw one interpolated drill snapshot into the window (gauges, band, fish, cue).
	void drawDrill();

	/// Open or close the window according to CFishingDrillWindow state; write the proof lines.
	void updateWindowVisibility();

	/// Move the cast travel FX and play the impact when it reaches the spot.
	void updateCastTravel(float dt);

	/// Rod-up and catch splash on FISHING:LANDED, proof line; once per landed result.
	void updateLanded();

	/// Play one short particle FX at a world position; empty name turns the layer off.
	static void playFx(const std::string &fxName, float seconds, const NLMISC::CVector &pos, const char *tag);

	// UI elements, null until fishing_drill.xml is loaded
	NLGUI::CInterfaceGroup *_Window;
	NLGUI::CViewText *_Title;
	NLGUI::CViewText *_Cue;
	NLGUI::CViewBitmap *_TensionFill;
	NLGUI::CViewBitmap *_TiredFill;
	NLGUI::CViewBitmap *_GreenBand;
	NLGUI::CViewBitmap *_Fish;

	// cast travel
	bool _TravelActive;
	NLMISC::TTime _TravelTickStamp;
	NLMISC::CVector _TravelFrom;
	NLMISC::CVector _TravelTo;
	float _TravelWaterZ;
	bool _TravelWaterZKnown;
	float _TravelElapsed;
	NL3D::UParticleSystemInstance _TravelFx;
	bool _SplashPlayed; // cast impact splash actually played: suppress the EXTRACTING fallback
	bool _CastSpotKnown; // a cast spot was accepted: the landed splash uses it
	NLMISC::TTime _SplashStamp;

	// landed display
	bool _CatchPlayed;
	uint16 _ShownLandedQuality;
	uint8 _ShownLandedTitleClass;

	// window state
	bool _WindowShown;
	float _RedrawDelay;
};

/// Global presentation singleton for one fishing fight at a time.
extern CFishingPresentation FishingPresentation;

#endif // FISHING_PRESENTATION_H

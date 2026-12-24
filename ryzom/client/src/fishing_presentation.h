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

	/// FISHING:BITE (FI-117): arm the strike cue for the bite window; it must appear before the
	/// player clicks Strike, independent of the bite FX and sound layers.
	void onBite(float x, float y);

	/// FISHING:STRIKE spooked (FI-117): hide the strike cue immediately.
	void onStrikeSpooked();

	/// Main loop tick: redraw the drill window, move the cast travel FX, close and catch.
	void update();

private:
	/// Fetch the UI elements of fishing_drill.xml once; false while the window is not loaded.
	bool findWindow();

	/// Draw one interpolated drill snapshot into the window (gauges, band, fish, cue).
	void drawDrill();

	/// Show or hide the drill-only controls; the landed catch display keeps the panel, title and cue.
	void setDrillControlsVisible(bool visible);

	/// Open or close the window according to CFishingDrillWindow state; write the proof lines.
	void updateWindowVisibility();

	/// FI-117: show the strike cue-only window during the bite window; hide it on timeout,
	/// drill snapshot, landed or spook; write the shown/hidden proof lines.
	void updateStrikeCue();

	/// FI-117: end the bite window, close a cue-only panel and write the hidden proof line once;
	/// reason tag in the log.
	void hideStrikeCue(const char *reason);

	/// Move the cast travel FX and play the impact (FX and the FI-84 splash sound) at the spot.
	void updateCastTravel(float dt);

	/// Rod-up and catch splash on FISHING:LANDED, proof line; once per landed result.
	void updateLanded();

	/// Play one short particle FX at a world position; empty name turns the layer off.
	/// scale 1 keeps the authored size.
	static void playFx(const std::string &fxName, float seconds, const NLMISC::CVector &pos,
	    const char *tag, float scale = 1.f);

	// UI elements, null until fishing_drill.xml is loaded
	NLGUI::CInterfaceGroup *_Window;
	NLGUI::CViewText *_Title;
	NLGUI::CViewText *_Time;
	NLGUI::CViewText *_Cue;
	NLGUI::CViewText *_TensionLabel;
	NLGUI::CViewText *_TiredLabel;
	NLGUI::CViewText *_ShoreLabel;
	NLGUI::CViewText *_SeaLabel;
	NLGUI::CViewBitmap *_TensionSlot;
	NLGUI::CViewBitmap *_TiredSlot;
	NLGUI::CViewBitmap *_FightSlot;
	NLGUI::CViewBitmap *_TensionFill;
	NLGUI::CViewBitmap *_TiredFill;
	NLGUI::CViewBitmap *_GreenBand;
	NLGUI::CViewBitmap *_FightLeft;
	NLGUI::CViewBitmap *_FightRight;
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
	bool _CastSpotKnown; // a cast spot was accepted: the landed splash uses it

	// landed display
	bool _CatchPlayed;
	bool _CloseWasCatch; // FI-74: the next window close logs a landed catch, not a fight lost
	uint16 _ShownLandedQuality;
	uint8 _ShownLandedTitleClass;

	// window state
	bool _WindowShown;
	bool _EdgesShown; // FI-91: red edge views are visible (hidden when the fish is tired)
	float _RedrawDelay;

	// FI-117: bite window of the strike cue
	NLMISC::TTime _StrikeCueStamp; // CTime::getLocalTime() of FISHING:BITE, 0 when no bite window
	float _StrikeCueX;
	float _StrikeCueY; // spot of the bite, for the proof line
	bool _StrikeCueShown; // cue-only window display is active
};

/// Global presentation singleton for one fishing fight at a time.
extern CFishingPresentation FishingPresentation;

#endif // FISHING_PRESENTATION_H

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

class CGroupInScene;

namespace NLGUI {
class CFishingFishView;
class CViewBitmap;
class CViewText;
}

/*
 * FI-74 client presentation of a fishing fight (design/Fishing Presentation and Catch.md):
 * the drill window (fishing_drill.xml), the cast impact FX, the rod-up and the
 * catch splash. It draws from CFishingDrillWindow state and from the accepted cast spot; it
 * simulates nothing itself. Called from the main loop tick (update) and from the cast impulse
 * handler (onCast). FX names and durations are constants in the implementation.
 * FI-145 (owner decision 2026-12-25): the drill window is an in-scene panel anchored at the water
 * of the strike spot, and the fish marker carries the fish size and state instead of the
 * classification text.
 */
class CFishingPresentation
{
public:
	CFishingPresentation();

	/// FISHING:CAST accepted: start the cast travel timer, impact on arrival.
	void onCast(float x, float y, uint8 method);

	/// FISHING:BITE (FI-117/FI-130): arm the bite window of the strike cue. The cue is presented
	/// without the fight window: the server FISHING_BITE system chat line, the bite ripple and the
	/// bite sound (fishing_bite_fx.cpp).
	void onBite(float x, float y);

	/// FI-125: register the bite ripple instance so the strike can end it early.
	void onBiteRipple(const NL3D::UParticleSystemInstance &rippleFx);

	/// FISHING:STRIKE (FI-117/FI-125): every outcome ends the bite window, silences the ripples
	/// still running at the spot and hides the ring of the fight spot while the fight runs. No
	/// strike FX is played at the spot. FI-145: the strike spot also becomes the anchor of the
	/// in-scene fight panel.
	void onStrike(float x, float y, bool hooked);

	/// Main loop tick: redraw the drill window, play the cast impact, close and catch.
	void update();

private:
	/// Fetch the UI elements of fishing_drill.xml once; false while the window is not loaded.
	bool findWindow();

	/// Draw one interpolated drill snapshot into the window (bar zones, fish marker position, size
	/// and colour). FI-145: the marker size is the size class, its colour the state of the fight.
	void drawDrill();

	/// Show or hide the fight bar (outline, zones, fish marker); the landed catch display keeps the
	/// plate and the state line but drops the bar.
	void setDrillControlsVisible(bool visible);

	/// Open the window on the first drill snapshot of a fight, close it when the fight state ends;
	/// write the proof lines. FI-130: the bite and a direct-landing catch never open it.
	void updateWindowVisibility();

	/// FI-145: pin the in-scene panel to the water of the fight spot while it is shown. The group
	/// recomputes its own screen position each frame (CGroupInScene::onFrameUpdateWindowPos).
	void updateWindowAnchor();

	/// FI-117/FI-130: track the bite window of the strike cue. The cue itself is the non-window
	/// path (the FISHING_BITE system chat line, the bite ripple and the bite sound); this pass only
	/// ends the armed window on its deadline, a drill snapshot, a landed catch or a spook and writes
	/// the proof lines.
	void updateStrikeCue();

	/// FI-117: end the bite window and write the hidden proof line once; reason tag in the log.
	void hideStrikeCue(const char *reason);

	/// Play the cast impact (FX and the FI-84 splash sound) at the spot when the cast travel ends.
	void updateCastTravel(float dt);

	/// Catch display and catch splash on FISHING:LANDED, proof line; once per landed result. Only a
	/// fought catch (drill window open) plays the splash; a direct catch lands without one.
	void updateLanded();

	/// Play one short particle FX at a world position; scale 1 keeps the authored size. Returns
	/// the instance FXMngr owns, empty when the FX was not created.
	static NL3D::UParticleSystemInstance playFx(const std::string &fxName, float seconds,
	    const NLMISC::CVector &pos, const char *tag, float scale = 1.f);

	/// FI-125: end every one-shot FX the client still runs at the spot (cast splash, cast impact
	/// ripple, bite ripple, catch splash). FXMngr deletes the instances; handles it already expired
	/// on their own timeout match nothing there and are simply dropped.
	void silenceSpotFx();

	/// FI-125: restore the ring of the fight spot once the fight is over.
	void updateSpotRing();

	/// FI-125: restore the ring right away (a new cast starts a new fight at a spot).
	void releaseSpotRing();

	// UI elements, null until fishing_drill.xml is loaded. The window is the in-scene root group of
	// the template (FI-145): its world Position is what places the panel at the spot.
	CGroupInScene *_Window;
	NLGUI::CViewText *_Cue;
	NLGUI::CViewBitmap *_BarBack;
	NLGUI::CViewBitmap *_FightLeft;
	NLGUI::CViewBitmap *_FightMid;
	NLGUI::CViewBitmap *_FightRight;
	NLGUI::CFishingFishView *_Fish;

	// cast travel: _TravelTo is the impact point on the water of the accepted spot (onCast
	// resolves it from the spot ring and only starts the travel when it resolved)
	bool _TravelActive;
	NLMISC::TTime _TravelTickStamp;
	NLMISC::CVector _TravelTo;
	float _TravelElapsed;
	bool _CastSpotKnown; // a cast spot was accepted: the landed splash uses it

	// FI-145: the water of the accepted strike, the anchor of the in-scene fight panel
	NLMISC::CVector _FightSpot;
	bool _FightSpotKnown;
	bool _AnchorLogged; // the anchor proof line is written once per fight

	// FI-125: one-shot spot FX that can still be running when a strike arrives (FXMngr owns them)
	NL3D::UParticleSystemInstance _CastSplashFx; // cast splash burst
	NL3D::UParticleSystemInstance _CastRippleFx; // cast impact ripple
	NL3D::UParticleSystemInstance _BiteRippleFx; // bite ripple
	NL3D::UParticleSystemInstance _CatchSplashFx; // landed catch splash burst
	bool _SpotRingSuppressed; // the ring of the fight spot is hidden
	NLMISC::TTime _StrikeStamp; // CTime::getLocalTime() of FISHING:STRIKE, 0 when no strike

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
};

/// Global presentation singleton for one fishing fight at a time.
extern CFishingPresentation FishingPresentation;

#endif // FISHING_PRESENTATION_H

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

#include "stdpch.h"
#include "fishing_presentation.h"

#include "entities.h"
#include "fishing_drill_window.h"
#include "fishing_fish_view.h"
#include "fishing_spot_visual.h"
#include "fx_manager.h"
#include "interface_v3/group_in_scene.h"
#include "sound_manager.h"

#include "nel/gui/interface_group.h"
#include "nel/gui/view_bitmap.h"
#include "nel/gui/view_text.h"
#include "nel/gui/widget_manager.h"
#include "nel/misc/i18n.h"
#include "nel/misc/string_mapper.h"

using namespace NLMISC;
using namespace NLGUI;
using namespace NL3D;

// World space to camera space matrix of the driven camera (ryzom/client/src/global.cpp), the same
// extern ryzom/client/src/interface_v3/group_in_scene.cpp uses when it projects a group in scene.
extern CMatrix MainSceneViewMatrix;

// Presentation constants of the FI-74 layers.
// Owner finding 2026-12-26 (FI-146): the cast splash and its sound read too early - they landed
// about half a second before the visible rod throw reached its release point. The cast travel is the
// one parameter that times the impact (splash burst, surface ripple and the splash sound all fire on
// its arrival tick), so it gets the 500 ms the owner asked for.
const float CastTravelSeconds = 1.2f;
const std::string SplashFxName = "eauripple.ps";
const float SplashFxSeconds = 2.5f;
const std::string CastSplashFxName = "clapclapsplash.ps";
const float CastSplashFxSeconds = 2.0f;
const float CastSplashScale = 0.12f;
// FI-84: the splash sound at the cast impact, timed on the same tick as the splash FX start.
const std::string CastSplashSound = "water_fish";
const float StrikeCueSeconds = 2.8f;

// FI-125 (owner finding 2026-12-27): a strike plays the flat surface ripple eauripple.ps at the
// spot, not a splash burst and no sound. The spot ring is hidden while the fight runs, so the
// one-shot ripple reads on the open water.
const std::string StrikeRippleFxName = "eauripple.ps";
const float StrikeRippleSeconds = 1.5f;
const float StrikeRippleScale = 1.0f;

// FI-125: a strike always keeps the spot ring hidden for this long, so it cannot blink back
// between the FISHING:STRIKE impulse and the first FISHING:DRILL snapshot of the fight.
const float StrikeRingHoldSeconds = 1.0f;

namespace {

// Geometry of the fight bar in fishing_drill.xml. Keep in sync with the template: the bar outline
// sits at x 9..211, the zones at x 10..210, y 20..26 (UI coords, y grows up). Tension 100 (line
// tight, snap risk) sits at the left end, 0 (slack line) at the right end, the same direction the
// fish marker and the green band are drawn in. FI-141 (owner finding 2026-12-25): the bar is 200 px
// wide instead of 132, which gives the safe band room to grow (FI-140) without crowding the ends;
// the red danger plates keep their look and are still sized from the band ends.
const sint32 BarOriginX = 10;
const sint32 FightBarWidth = 200;
// The fish marker rect of the template and its y there; the size classes grow about this rect. The
// rect is the silhouette, the design shape CFishingFishView stretches over it is 22.5 x 9 px.
const sint32 FishMarkerWidth = 23;
const sint32 FishMarkerHeight = 9;
const sint32 FishMarkerOriginY = 18;

// FI-145 (owner decision 2026-12-25): the fight panel is an in-scene window anchored at the water
// of the spot. The z bias pulls it towards the camera so the waves and the shore do not cut it
// out, the same rule the in-scene window of the selected entity uses (ClientCfg
// ForageInterfaceZBias, -10 by default in client_cfg.cpp).
const float FightWindowZBias = -10.f;

// Depth bias that draws the ripple and splash layers of the impact in front of the water surface
// (same value as the spot ring). It is a draw-order bias only, not a height: the splash FX is
// placed exactly at the spot water height (owner finding 2026-12-26: the cast splash sat about
// 0.2 m above the water because its position added this value on top of the bias).
const float ImpactZBias = 0.2f;

// Redraw period of the drill window while a fight runs.
const float RedrawPeriod = 0.1f;

// Fish size and behaviour classes of FISHING:DRILL / FISHING:LANDED titleClass (size class * 3 +
// behaviour class, validated 0..8 by CFishingDrillWindow). FI-145: the fight panel shows them as the
// size and the colour of the fish marker; the only text left on the panel is the landed quality line,
// localized through the uiFishingLandedQuality key in the seven .uxt files.

// FI-145: the size of the marker carries the size class of the title class (0 small, 1 medium, 2
// big). It scales the design silhouette of fishing_drill.xml; a small fish draws smaller, a big
// fish bigger.
const float FishSizeScale[3] = { 0.8f, 1.f, 1.3f };

// FI-145: the colour of the marker reads the state of the fish - white while it is calm, red while
// it thrashes. The behaviour class of the title class (0 sluggish, 1 normal, 2 agile) is the base
// temper, the tension leaving the safe band pushes towards red and tiredness calms it back down.
const float FishBehaviourThrash[3] = { 0.f, 0.4f, 0.8f };
const float FishBandExitThrash = 25.f; // gauge points outside the safe band that read fully red
const float FishTiredCalm = 0.7f;      // how much a fully tired fish damps the thrash back down

// Marker rect of a size class, rounded from the design rect of the template.
sint32 fishMarkerWidth(uint8 titleClass)
{
	return (sint32)(FishMarkerWidth * FishSizeScale[titleClass / 3] + 0.5f);
}

sint32 fishMarkerHeight(uint8 titleClass)
{
	return (sint32)(FishMarkerHeight * FishSizeScale[titleClass / 3] + 0.5f);
}

// Thrash factor of a drill snapshot, 0 (calm, white marker) to 1 (raging, red marker).
float fishThrashFactor(const SFishingDrillSnapshot &s)
{
	float outsideBand = 0.f;
	if (s.Tension < s.GreenLo)
		outsideBand = s.GreenLo - s.Tension;
	else if (s.Tension > s.GreenHi)
		outsideBand = s.Tension - s.GreenHi;
	clamp(outsideBand, 0.f, FishBandExitThrash);

	float thrash = FishBehaviourThrash[s.TitleClass % 3] + outsideBand / FishBandExitThrash;
	if (s.SnapWarning)
		thrash = 1.f; // the line is about to snap: the fish is at its worst
	thrash *= 1.f - FishTiredCalm * (s.Tiredness / 100.f);
	clamp(thrash, 0.f, 1.f);
	return thrash;
}

// Blend of two design colours at t 0..1.
CRGBA mixColor(const CRGBA &from, const CRGBA &to, float t)
{
	clamp(t, 0.f, 1.f);
	return CRGBA((uint8)(from.R + (sint32)(to.R - from.R) * t),
	    (uint8)(from.G + (sint32)(to.G - from.G) * t),
	    (uint8)(from.B + (sint32)(to.B - from.B) * t), 255);
}

// FI-145: body colour of the fish marker, white (calm) to red (thrashing). The dark edge of the
// design follows it so the marker keeps its outline on the green band.
CRGBA fishBodyColor(float thrash)
{
	static const CRGBA calm(255, 255, 255, 255);
	static const CRGBA raging(255, 64, 64, 255);
	return mixColor(calm, raging, thrash);
}

CRGBA fishEdgeColor(float thrash)
{
	static const CRGBA calm(58, 58, 58, 255);
	static const CRGBA raging(92, 15, 15, 255);
	return mixColor(calm, raging, thrash);
}

// Screen x of a gauge value (0..100) on the fight bar. The design draws the shore side on the
// left, so the map is reversed against the value: tension 100 (line tight, snap risk) sits at the
// shore end, 0 (slack line) at the sea end. The three zones and the fish marker all go through
// this one function, which is what keeps the fish inside the safe band it reports.
sint32 barValueX(float value)
{
	float v = value;
	clamp(v, 0.f, 100.f);
	return BarOriginX + (sint32)((100.f - v) / 100.f * (float)FightBarWidth);
}

} // namespace

CFishingPresentation FishingPresentation;

CFishingPresentation::CFishingPresentation()
{
	_Window = nullptr;
	_Cue = nullptr;
	_BarBack = nullptr;
	_FightLeft = nullptr;
	_FightMid = nullptr;
	_FightRight = nullptr;
	_Fish = nullptr;
	_TravelActive = false;
	_TravelTickStamp = 0;
	_TravelElapsed = 0.f;
	_FightSpot = CVector::Null;
	_FightSpotKnown = false;
	_AnchorLogged = false;
	_CatchPlayed = false;
	_CloseWasCatch = false;
	_ShownLandedQuality = 0;
	_ShownLandedTitleClass = 0;
	_WindowShown = false;
	_EdgesShown = true;
	_RedrawDelay = 0.f;
	_SpotRingSuppressed = false;
	_StrikeStamp = 0;
	_StrikeCueStamp = 0;
}

NL3D::UParticleSystemInstance CFishingPresentation::playFx(const std::string &fxName, float seconds,
    const CVector &pos, const char *tag, float scale)
{
	UParticleSystemInstance fx = FXMngr.instantFX(fxName, seconds);
	if (fx.empty())
	{
		nlwarning("Fishing presentation: %s FX '%s' not found.", tag, fxName.c_str());
		return fx;
	}
	if (UserEntity != nullptr)
		fx.setClusterSystem(UserEntity->getClusterSystem());
	fx.setPos(pos);
	fx.setZBias(ImpactZBias);
	if (scale != 1.f)
		fx.setScale(scale, scale, scale);
	return fx;
}

void CFishingPresentation::onCast(float x, float y, uint8 method)
{
	(void)method;

	// a new cast ends any stale drill state and dismisses a still visible landed catch display
	FishingDrillWindow.onCast();

	// FI-117: a new cast ends the bite window of a previous bite too
	hideStrikeCue("new cast");

	// FI-125: a new cast also ends the previous fight: its spot ring comes back
	releaseSpotRing();

	// a new cast also ends the travel still running from the previous cast
	_TravelActive = false;
	_FightSpot = CVector::Null;
	_FightSpotKnown = false;
	_AnchorLogged = false;

	// travel to the accepted spot; the impact lands on its water surface. The spot ring is the
	// only water height: without a ring the cast FX has no valid impact position and the travel
	// is skipped, the caster height is never substituted.
	float waterZ = 0.f;
	if (!FishingSpotVisual.surfaceZNear(x, y, waterZ))
	{
		nlwarning("Fishing presentation: no spot ring at (%.1f, %.1f): water height unknown, cast travel skipped", x, y);
		return;
	}
	_TravelTo = CVector(x, y, waterZ);

	_TravelElapsed = 0.f;
	_TravelActive = true;
}

bool CFishingPresentation::findWindow()
{
	if (_Window != nullptr)
		return true;

	CInterfaceElement *win = CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill");
	if (win == nullptr)
		return false;
	// FI-145: the root group of the template is an in-scene group, its world Position is what puts
	// the panel at the spot. A group that is not one means the deployed fishing_drill.xml is not
	// the one of this branch.
	_Window = dynamic_cast<CGroupInScene *>(win);
	if (_Window == nullptr)
	{
		nlwarning("Fishing presentation: fishing_drill is not an in-scene group, redeploy "
		    "fishing_drill.xml (root group needs type=\"in_scene\").");
		return false;
	}

	// ids of the template fishing_drill.xml, all under ui:interface:fishing_drill
	_Cue = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:cue"));
	_BarBack = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:bar_back"));
	_FightLeft = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fight_left"));
	_FightMid = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fight_mid"));
	_FightRight = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fight_right"));
	_Fish = dynamic_cast<CFishingFishView *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fish"));

	// the deployed fishing_drill.xml must carry the complete view set: the state line, the plate
	// and the fight layer (three zones and the fish marker). A missing or wrongly typed element is
	// a broken deployment; a partial window must not be drawn.
	if (_Cue == nullptr || _BarBack == nullptr || _FightLeft == nullptr || _FightMid == nullptr
	    || _FightRight == nullptr || _Fish == nullptr)
	{
		nlwarning("Fishing presentation: fishing_drill.xml misses a required view (cue, bar_back, "
		    "fight_left, fight_mid, fight_right, fish), redeploy the template.");
		_Window = nullptr;
		_Cue = nullptr;
		_BarBack = nullptr;
		_FightLeft = nullptr;
		_FightMid = nullptr;
		_FightRight = nullptr;
		_Fish = nullptr;
		return false;
	}
	return true;
}

void CFishingPresentation::setDrillControlsVisible(bool visible)
{
	// the plate stays; only the fight bar comes and goes (findWindow guarantees these views)
	CViewBitmap *const barViews[] = { _BarBack, _FightLeft, _FightMid, _FightRight };
	for (size_t i = 0; i < sizeof(barViews) / sizeof(barViews[0]); ++i)
		barViews[i]->setActive(visible);
	_Fish->setActive(visible);
}

void CFishingPresentation::drawDrill()
{
	if (!findWindow())
		return;

	setDrillControlsVisible(true);
	const SFishingDrillSnapshot s = FishingDrillWindow.displaySnapshot();

	// FI-145 (owner decision 2026-12-25): the fight carries no text. The marker on the bar shows what
	// the classification title used to spell out: its size is the size class, its colour the state.
	// Owner decision 2026-12-25: no fight advice text while the drill runs. The state line
	// carries the landed quality only (FI-74).
	_Cue->setActive(false);

	// FI-91: the countdown is not drawn. The design has no timer and the drill ends on the server
	// side (snap, slack, timeout); s.TimeLeftDs stays in the snapshot for the proof lines only.

	// FI-91: the static red edges are hidden once the fish is tired, the safe band takes the bar
	const bool showEdges = !s.TiredEnough;
	_FightLeft->setActive(showEdges);
	_FightRight->setActive(showEdges);
	if (_EdgesShown != showEdges)
	{
		_EdgesShown = showEdges;
		if (!showEdges)
			nlinfo("FI-91: red edges hidden (fish tired enough)");
		else
			nlinfo("FI-91: red edges shown (fish not tired)");
	}

	// The zones and the marker share one map (barValueX), which is what makes the window readable:
	// the fish sits inside the safe band exactly while the reported tension is inside the reported
	// band. Geometry is written on every draw, tired or not, so a zone cannot come back at a stale
	// size. The server sends the band as lo <= hi; the spans below are the positive difference of
	// two barValueX results, so the widths stay inside the bar.
	sint32 greenLeft = barValueX(s.GreenHi);
	sint32 greenRight = barValueX(s.GreenLo);
	if (greenRight < greenLeft)
		greenRight = greenLeft;
	const sint32 barRight = BarOriginX + FightBarWidth;
	_FightLeft->setWAndInvalidateCoords(greenLeft - BarOriginX);
	// FI-91: a tired enough fish makes the safe band the whole bar
	if (s.TiredEnough)
	{
		_FightMid->setXAndInvalidateCoords(BarOriginX);
		_FightMid->setWAndInvalidateCoords(FightBarWidth);
	}
	else
	{
		_FightMid->setXAndInvalidateCoords(greenLeft);
		_FightMid->setWAndInvalidateCoords(greenRight - greenLeft);
	}
	_FightRight->setXAndInvalidateCoords(greenRight);
	_FightRight->setWAndInvalidateCoords(barRight - greenRight);

	// FI-145: the size of the marker is the size class of the fish, the rect grows about the
	// design rect of the template so the marker stays centred on the bar band
	const sint32 markerW = fishMarkerWidth(s.TitleClass);
	const sint32 markerH = fishMarkerHeight(s.TitleClass);
	_Fish->setWAndInvalidateCoords(markerW);
	_Fish->setHAndInvalidateCoords(markerH);
	_Fish->setYAndInvalidateCoords(FishMarkerOriginY + (FishMarkerHeight - markerH) / 2);

	// the marker centre follows the tension; the marker itself never leaves the bar
	sint32 x = barValueX(s.Tension) - markerW / 2;
	clamp(x, BarOriginX, BarOriginX + FightBarWidth - markerW);
	_Fish->setXAndInvalidateCoords(x);

	// FI-145: white while the fish is calm, red while it thrashes; the dark edge follows
	const float thrash = fishThrashFactor(s);
	_Fish->setFillColor(fishBodyColor(thrash));
	_Fish->setOutlineColor(fishEdgeColor(thrash));
	// head sea side by default, turned rod side when the fish runs for the shore
	_Fish->setMirror(s.DartShore);
}

void CFishingPresentation::updateWindowVisibility()
{
	if (FishingDrillWindow.isActive())
	{
		// FI-130 (owner finding 2026-12-25): the fight window belongs to the drill alone. The first
		// valid FISHING:DRILL snapshot of an accepted strike is what opens it; FISHING:BITE does not.
		if (!_WindowShown)
		{
			if (findWindow())
			{
				// FI-145: the panel is anchored at the fight spot and its draw pass is the world
				// space pass of the widget manager; updateWindowAnchor places it and lets it draw
				// while the anchor is in front of the camera.
				_Window->setZBias(FightWindowZBias);
				updateWindowAnchor();
				_WindowShown = true;
				nlinfo("FI-74: drill window shown");
			}
		}
		return;
	}

	uint16 quality = 0;
	uint8 titleClass = 0;
	if (FishingDrillWindow.landedResult(quality, titleClass))
	{
		// FI-130: a landed catch never opens the window. A fish that lands directly on the accepted
		// strike (FI-128, FightPulls == 0) has no drill state at all, so it gets no fight window;
		// its result reads through updateLanded() (the server FISHING_CAUGHT system chat line). A
		// catch of a fought fish keeps the panel that the drill already opened until the landed
		// result expires, which is when the close pass below reports it.
		return;
	}

	if (_WindowShown)
	{
		_Window->setActive(false);
		_WindowShown = false;
		if (_CloseWasCatch)
			nlinfo("FI-74: drill window closed, landed catch quality %u, title class %u",
			    (uint32)_ShownLandedQuality, (uint32)_ShownLandedTitleClass);
		else
			nlinfo("FI-74: drill window closed, fight lost");
	}
	_CatchPlayed = false;
	_CloseWasCatch = false;
}

void CFishingPresentation::updateWindowAnchor()
{
	// FI-145 (owner decision 2026-12-25): the fight panel is drawn in scene at the fishing spot,
	// the way the forage window is. The only anchor is the decoded strike water position
	// (_FightSpot); without it the panel is kept inactive, no cast spot or player position is
	// substituted. The in-scene offset of fishing_drill.xml lifts the plate above the anchor on
	// screen, and the group recomputes its screen position itself each frame
	// (CGroupInScene::onFrameUpdateWindowPos).
	if (!_FightSpotKnown)
	{
		if (!_AnchorLogged)
		{
			_AnchorLogged = true;
			nlwarning("FI-145: fight panel has no valid strike anchor, kept inactive");
		}
		_Window->setActive(false);
		return;
	}
	const CVector anchor = _FightSpot;

	if (!_AnchorLogged)
	{
		_AnchorLogged = true;
		nlinfo("FI-145: fight panel anchored in scene at (%.1f, %.1f, %.1f), z bias %.1f",
		    anchor.x, anchor.y, anchor.z, FightWindowZBias);
	}
	_Window->Position = anchor;

	// A group in scene is placed and drawn through the camera frustum (CGroupInScene::computeWindowPos,
	// CGroupInScene::draw): the anchor must be in front of the camera to have a screen position at all,
	// and the group is not drawn while its projected depth is nearer than 1 m (NearDrawClip). NeL camera
	// space has the forward axis on y (CGroupInScene::computeWindowPos takes y >= 0.001 as the valid
	// projection, nel/src/3d/ps_ribbon_look_at.cpp uses the same test). The panel goes inactive outright
	// when the anchor leaves the view of the driven camera, so it neither sits at a stale screen position
	// nor reacts to the cursor there.
	const CVector viewPoint = MainSceneViewMatrix * anchor;
	_Window->setActive(viewPoint.y >= 0.001);
}

void CFishingPresentation::onBite(float x, float y)
{
	_StrikeCueStamp = CTime::getLocalTime();
	// FI-130: the cue is presented without the fight window: the server FISHING_BITE system chat
	// line ("A fish is biting! Strike now!") plus the bite ripple and the bite sound of
	// fishing_bite_fx.cpp. The fight window stays closed until a drill snapshot opens it.
	nlinfo("FI-117: strike cue armed at the fishing spot (%.1f, %.1f), window %.1f s (chat line "
	    "FISHING_BITE plus bite FX and sound, no fight window)", x, y, StrikeCueSeconds);
}

void CFishingPresentation::onBiteRipple(const UParticleSystemInstance &rippleFx)
{
	// FI-125: the live bite ripple, so the strike can end it
	_BiteRippleFx = rippleFx;
}

/*
 * FI-125: FISHING:STRIKE ends the water FX still running at the spot - the cast impact ripple
 * (2.5 s) and the bite ripple (2.8 s) both outlive the 2.5 s server strike window - plays the
 * flat eauripple.ps strike ripple at the spot and hides the ring of the fight spot while the
 * fight runs. The ripple (owner finding 2026-12-27) is not the removed splash attempt: no
 * splash burst, no wave system, no sound.
 */
void CFishingPresentation::onStrike(float x, float y, bool hooked)
{
	// FI-117: a spooked strike ends the bite window at once; a hooked cue ends with the first
	// drill snapshot, so the panel does not close and reopen between the two impulses.
	if (!hooked)
		hideStrikeCue("spooked");

	silenceSpotFx();

	// FI-145: the fight panel of this strike belongs to this spot, anchored at the water surface
	// there. The spot ring is the only source; without a ring the anchor stays invalid and the
	// panel is kept hidden (updateWindowAnchor). The strike ripple uses the same water height.
	_FightSpot = CVector(x, y, 0.f);
	_FightSpotKnown = FishingSpotVisual.surfaceZNear(x, y, _FightSpot.z);
	if (!_FightSpotKnown)
		nlwarning("Fishing presentation: no spot ring at (%.1f, %.1f): water height unknown, fight panel anchor invalid", x, y);
	_AnchorLogged = false;

	bool ripplePlayed = false;
	if (_FightSpotKnown)
	{
		UParticleSystemInstance ripple = playFx(StrikeRippleFxName, StrikeRippleSeconds, _FightSpot,
		    "strike ripple", StrikeRippleScale);
		if (!ripple.empty())
		{
			// same above-water setup as the bite ripple and ground_fx_manager: negative z bias pulls
			// the flat ripple in front of the water surface, ordering layer 2 draws it with the
			// above-water FX, forced instanciation makes it emit from the first frame.
			ripple.setZBias(-0.2f);
			ripple.setOrderingLayer(2);
			ripple.forceInstanciate();
			ripplePlayed = true;
		}
	}

	_StrikeStamp = CTime::getLocalTime();
	_SpotRingSuppressed = FishingSpotVisual.suppressRingNear(x, y);
	const char *const rippleState = ripplePlayed ? "played" : (_FightSpotKnown ? "not created" : "skipped (no spot ring)");
	nlinfo("FI-125: strike %s at the fishing spot (%.1f, %.1f): spot FX silenced, ripple '%s' scale %.2f %s, ring %s",
	    hooked ? "hooked" : "spooked", x, y, StrikeRippleFxName.c_str(), StrikeRippleScale,
	    rippleState, _SpotRingSuppressed ? "hidden" : "not near");
}

void CFishingPresentation::silenceSpotFx()
{
	UParticleSystemInstance *const spotFx[] = { &_CastSplashFx, &_CastRippleFx, &_BiteRippleFx };
	for (size_t i = 0; i < sizeof(spotFx) / sizeof(spotFx[0]); ++i)
	{
		if (spotFx[i]->empty())
			continue;
		// FXMngr owns the instance; a handle it already removed on its own timeout matches nothing
		FXMngr.removeFX(*spotFx[i]);
		*spotFx[i] = UParticleSystemInstance();
	}
}

void CFishingPresentation::updateSpotRing()
{
	if (!_SpotRingSuppressed)
		return;

	uint16 quality = 0;
	uint8 titleClass = 0;
	if (FishingDrillWindow.isActive() || FishingDrillWindow.landedResult(quality, titleClass))
		return; // the fight or its catch display is still on screen

	const float elapsed = (float)(CTime::getLocalTime() - _StrikeStamp) / 1000.0f;
	if (elapsed < StrikeRingHoldSeconds)
		return; // keep it hidden until the drill state of the strike can have arrived

	releaseSpotRing();
}

void CFishingPresentation::releaseSpotRing()
{
	if (!_SpotRingSuppressed)
		return;
	_SpotRingSuppressed = false;
	_StrikeStamp = 0;
	FishingSpotVisual.releaseSuppressedRings();
	nlinfo("FI-125: fishing spot ring restored");
}

void CFishingPresentation::hideStrikeCue(const char *reason)
{
	if (_StrikeCueStamp == 0)
		return;
	_StrikeCueStamp = 0;
	nlinfo("FI-117: strike cue hidden (%s)", reason);
}

void CFishingPresentation::updateStrikeCue()
{
	if (_StrikeCueStamp == 0)
		return;

	// FI-117: the armed bite window ends on the drill snapshot of the accepted strike, on a landed
	// catch or on its deadline. FI-130: the cue needs no UI element of its own - the FISHING_BITE
	// system chat line and the bite FX and sound carry it - so this pass presents nothing.
	const float elapsed = (float)(CTime::getLocalTime() - _StrikeCueStamp) / 1000.0f;
	uint16 quality = 0;
	uint8 titleClass = 0;
	if (FishingDrillWindow.isActive())
	{
		hideStrikeCue("drill snapshot");
		return;
	}
	if (FishingDrillWindow.landedResult(quality, titleClass))
	{
		hideStrikeCue("landed");
		return;
	}
	if (elapsed >= StrikeCueSeconds)
		hideStrikeCue("timeout");
}

void CFishingPresentation::updateCastTravel(float dt)
{
	if (!_TravelActive)
		return;

	_TravelElapsed += dt;
	if (_TravelElapsed < CastTravelSeconds)
		return;

	// impact: splash burst and ripple at the spot water surface, once per cast. FI-125: the
	// instances stay recorded, a strike that lands while they still run ends them.
	_TravelActive = false;
	_CastSplashFx = playFx(CastSplashFxName, CastSplashFxSeconds,
	    CVector(_TravelTo.x, _TravelTo.y, _TravelTo.z), "cast impact", CastSplashScale);
	// travel is only active when the spot water height resolved (onCast), so the ripple is certain
	_CastRippleFx = playFx(SplashFxName, SplashFxSeconds,
	    CVector(_TravelTo.x, _TravelTo.y, _TravelTo.z), "cast impact ripple");
	// FI-84: the splash sound on the same impact tick, once per accepted cast
	const NLMISC::TStringId soundId = NLMISC::CStringMapper::map(CastSplashSound);
	if (SoundMngr != nullptr && SoundMngr->spawnSource(soundId, _TravelTo))
		nlinfo("FI-84: cast splash sound '%s' at (%.1f, %.1f)", CastSplashSound.c_str(), _TravelTo.x, _TravelTo.y);
	else
		nlwarning("Fishing presentation: cast splash sound '%s' not played.", CastSplashSound.c_str());
	nlinfo("FI-74: cast FX impact at (%.1f, %.1f), scale %.2f", _TravelTo.x, _TravelTo.y, CastSplashScale);
}

void CFishingPresentation::updateLanded()
{
	uint16 quality = 0;
	uint8 titleClass = 0;
	if (!FishingDrillWindow.landedResult(quality, titleClass))
	{
		_CatchPlayed = false;
		return;
	}
	if (_CatchPlayed)
		return;

	_CatchPlayed = true;
	// FI-74: only a catch that writes into a shown drill window closes it as a landed catch; a
	// direct catch leaves the flag false so the next fight close is not logged as a catch.
	_CloseWasCatch = _WindowShown;
	_ShownLandedQuality = quality;
	_ShownLandedTitleClass = titleClass;

	// FI-130: a catch that fought keeps the panel the drill opened and writes the result into it. A
	// direct catch never opened the window and must not open one: its result is the server
	// FISHING_CAUGHT system chat line.
	if (_WindowShown && findWindow())
	{
		// keep the plate and the state line for the catch result; drop the fight bar. FI-145: the
		// classification is not written as text any more, the size and colour of the marker carried
		// it during the fight, and the fight is over here.
		setDrillControlsVisible(false);
		_Cue->setActive(true);
		_Cue->setText(CI18N::get("uiFishingLandedQuality") + " " + toString((uint32)quality));
	}
	nlinfo("FI-74: catch display, quality %u, title class %u, fight window %s",
	    (uint32)quality, (uint32)titleClass,
	    _WindowShown ? "open" : "kept closed (direct catch)");
}

void CFishingPresentation::update()
{
	const TTime now = CTime::getLocalTime();
	if (_TravelTickStamp == 0)
		_TravelTickStamp = now;
	const float dt = (float)(now - _TravelTickStamp) / 1000.0f;
	_TravelTickStamp = now;

	updateCastTravel(dt);
	updateStrikeCue();
	updateWindowVisibility();
	updateLanded();
	updateSpotRing();

	// FI-145: the panel is pinned to the fight spot every tick, so it follows the camera and the
	// water while the fight or its catch display runs
	if (_WindowShown)
		updateWindowAnchor();

	if (_WindowShown && FishingDrillWindow.isActive())
	{
		_RedrawDelay -= dt;
		if (_RedrawDelay <= 0.f)
		{
			_RedrawDelay = RedrawPeriod;
			drawDrill();
		}
	}
}

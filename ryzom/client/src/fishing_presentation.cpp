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

// Presentation constants of the FI-74 layers.
const float CastTravelSeconds = 0.7f;
const std::string SplashFxName = "eauripple.ps";
const float SplashFxSeconds = 2.5f;
const std::string CastSplashFxName = "clapclapsplash.ps";
const float CastSplashFxSeconds = 2.0f;
const float CastSplashScale = 0.12f;
const std::string CastSplashSound = "___prospect_splash";
const std::string CatchSplashFxName = "clapclapsplash.ps";
const float CatchSplashSeconds = 1.2f;
const float CatchSplashScale = 0.12f;
const float StrikeCueSeconds = 2.8f;

// FI-125: a strike always keeps the spot ring hidden for this long, so it cannot blink back
// between the FISHING:STRIKE impulse and the first FISHING:DRILL snapshot of the fight.
const float StrikeRingHoldSeconds = 1.0f;

namespace {

// Geometry of the fight bar in fishing_drill.xml. Keep in sync with the template: the bar outline
// sits at x 13..167, the zones at x 14..166, y 39..45 (UI coords, y grows up). Tension 100 (line
// tight, snap risk) sits at the left end, 0 (slack line) at the right end, the same direction the
// fish marker and the green band are drawn in.
const sint32 BarOriginX = 14;
const sint32 FightBarWidth = 152;
const sint32 FishMarkerWidth = 23; // the design fish silhouette is 22.5 px wide

// Ripple and splash layers of the cast impact ride the water surface (same z bias as the spot ring).
const float ImpactZBias = 0.2f;

// Redraw period of the drill window while a fight runs.
const float RedrawPeriod = 0.1f;

// Fish size and behaviour classes of FISHING:DRILL / FISHING:LANDED titleClass.
// The drill window texts are localized through CI18N keys in the seven .uxt files.
const char *const FightTitleKeys[] = {
	"uiFishingFightSmallSluggish", "uiFishingFightSmallNormal", "uiFishingFightSmallAgile",
	"uiFishingFightMediumSluggish", "uiFishingFightMediumNormal", "uiFishingFightMediumAgile",
	"uiFishingFightBigSluggish", "uiFishingFightBigNormal", "uiFishingFightBigAgile"
};

std::string drillTitle(uint8 titleClass)
{
	const uint8 size = titleClass / 3;
	const uint8 behaviour = titleClass % 3;
	const uint32 index = size * 3 + behaviour;
	return CI18N::get(FightTitleKeys[index]);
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

// Body colour of the fish marker: the design fill #65ff70 while the fish still has strength,
// dulled towards the colour of the safe band as tiredness runs up. A tired fish reads dark on the
// green bar, the FI-91 "reel in" signal the design gives through colour only.
CRGBA fishFillColor(float tiredness)
{
	const CRGBA fresh(101, 255, 112, 255); // #65ff70, the design fill
	const CRGBA tired(52, 150, 52, 255);   // the safe band green of the bar, darkened
	float t = tiredness;
	clamp(t, 0.f, 100.f);
	t /= 100.f;
	return CRGBA((uint8)(fresh.R + (sint32)(tired.R - fresh.R) * t),
	    (uint8)(fresh.G + (sint32)(tired.G - fresh.G) * t),
	    (uint8)(fresh.B + (sint32)(tired.B - fresh.B) * t), 255);
}

// Fight advice on the state line of the window (FI-91 position logic, design line under the bar).
// FI-117: the strike cue text is not produced here - updateStrikeCue writes it from FISHING:BITE.
std::string drillCue(const SFishingDrillSnapshot &s)
{
	if (s.TiredEnough)
		return CI18N::get("uiFishingCueTired");
	if (s.SnapWarning)
		return CI18N::get("uiFishingCueSnap");
	if (s.Tension > s.GreenHi)
		return CI18N::get("uiFishingCueGive");
	if (s.Tension < s.GreenLo)
		return CI18N::get("uiFishingCueReel");
	return CI18N::get("uiFishingCueHold");
}

} // namespace

CFishingPresentation FishingPresentation;

CFishingPresentation::CFishingPresentation()
{
	_Window = nullptr;
	_Title = nullptr;
	_Cue = nullptr;
	_BarBack = nullptr;
	_FightLeft = nullptr;
	_FightMid = nullptr;
	_FightRight = nullptr;
	_Fish = nullptr;
	_TravelActive = false;
	_TravelTickStamp = 0;
	_TravelWaterZ = 0.f;
	_TravelWaterZKnown = false;
	_TravelElapsed = 0.f;
	_CastSpotKnown = false;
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
	_StrikeCueX = 0.f;
	_StrikeCueY = 0.f;
	_StrikeCueShown = false;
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
	_CastSpotKnown = false;

	// travel from the caster to the accepted spot
	if (UserEntity == nullptr)
		return;

	const CVector from = UserEntity->pos();
	_TravelTo = CVector(x, y, 0.f);
	_TravelWaterZKnown = FishingSpotVisual.surfaceZNear(x, y, _TravelWaterZ);
	_TravelTo.z = _TravelWaterZKnown ? _TravelWaterZ : from.z;

	_TravelElapsed = 0.f;
	_TravelActive = true;
	_CastSpotKnown = true;
}

bool CFishingPresentation::findWindow()
{
	if (_Window != nullptr)
		return true;

	CInterfaceElement *win = CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill");
	if (win == nullptr)
		return false;
	_Window = dynamic_cast<CInterfaceGroup *>(win);
	if (_Window == nullptr)
		return false;

	// ids of the template fishing_drill.xml, all under ui:interface:fishing_drill
	_Title = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:title"));
	_Cue = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:cue"));
	_BarBack = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:bar_back"));
	_FightLeft = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fight_left"));
	_FightMid = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fight_mid"));
	_FightRight = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fight_right"));
	_Fish = dynamic_cast<CFishingFishView *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fish"));

	// the plate, its frame and the bar outline are static drawings of the design: the fight layer
	// moves the three zones and the marker. A null marker means the fishing_fish view type was not
	// registered, in which case the bar reads as a plain band with no fish in it.
	if (_Fish == nullptr)
		nlwarning("Fishing presentation: fish marker view not found in fishing_drill.xml.");
	return true;
}

void CFishingPresentation::setDrillControlsVisible(bool visible)
{
	// the plate, its frame, the title and the state line stay; only the fight bar comes and goes
	CViewBitmap *const barViews[] = { _BarBack, _FightLeft, _FightMid, _FightRight };
	for (size_t i = 0; i < sizeof(barViews) / sizeof(barViews[0]); ++i)
	{
		if (barViews[i] != nullptr)
			barViews[i]->setActive(visible);
	}
	if (_Fish != nullptr)
		_Fish->setActive(visible);
}

void CFishingPresentation::drawDrill()
{
	if (!findWindow())
		return;

	setDrillControlsVisible(true);
	const SFishingDrillSnapshot s = FishingDrillWindow.displaySnapshot();

	if (_Title != nullptr)
	{
		// FI-117: the cue-only bite display deactivated the title; the drill phase shows it again
		_Title->setActive(true);
		_Title->setText(drillTitle(s.TitleClass));
	}
	if (_Cue != nullptr)
	{
		// the state line of the design: fight advice during the drill, the strike cue during the
		// bite window (FI-117), the catch quality when landed (FI-74)
		_Cue->setActive(true);
		_Cue->setText(drillCue(s));
	}

	// FI-91: the countdown is not drawn. The design has no timer and the drill ends on the server
	// side (snap, slack, timeout); s.TimeLeftDs stays in the snapshot for the proof lines only.

	// FI-91: the static red edges are hidden once the fish is tired, the safe band takes the bar
	const bool showEdges = !s.TiredEnough;
	if (_FightLeft != nullptr)
		_FightLeft->setActive(showEdges);
	if (_FightRight != nullptr)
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
	if (_FightLeft != nullptr)
		_FightLeft->setWAndInvalidateCoords(greenLeft - BarOriginX);
	if (_FightMid != nullptr)
	{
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
	}
	if (_FightRight != nullptr)
	{
		_FightRight->setXAndInvalidateCoords(greenRight);
		_FightRight->setWAndInvalidateCoords(barRight - greenRight);
	}

	if (_Fish != nullptr)
	{
		// the marker centre follows the tension; the marker itself never leaves the bar
		sint32 x = barValueX(s.Tension) - FishMarkerWidth / 2;
		clamp(x, BarOriginX, BarOriginX + FightBarWidth - FishMarkerWidth);
		_Fish->setXAndInvalidateCoords(x);
		_Fish->setFillColor(fishFillColor(s.Tiredness));
		// head sea side by default, turned rod side when the fish runs for the shore
		_Fish->setMirror(s.DartShore);
	}
}

void CFishingPresentation::updateWindowVisibility()
{
	if (FishingDrillWindow.isActive())
	{
		if (!_WindowShown)
		{
			if (findWindow())
			{
				_Window->setActive(true);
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
		// a direct-landing strike never had a drill snapshot: open the window for the catch result
		if (!_WindowShown && findWindow())
		{
			_Window->setActive(true);
			_WindowShown = true;
			nlinfo("FI-74: drill window shown");
		}
		return; // keep the window open while the catch result is shown
	}

	// FI-117: the cue-only panel stays open until updateStrikeCue() hides it; it is not a drill
	// fight and must not fall into the 'fight lost' close path below.
	if (_StrikeCueShown)
		return;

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

void CFishingPresentation::onBite(float x, float y)
{
	_StrikeCueStamp = CTime::getLocalTime();
	_StrikeCueX = x;
	_StrikeCueY = y;
}

void CFishingPresentation::onBiteRipple(const UParticleSystemInstance &rippleFx)
{
	// FI-125: the live bite ripple, so the strike can end it
	_BiteRippleFx = rippleFx;
}

/*
 * FI-125: FISHING:STRIKE (owner finding 2026-12-24: no ripples at the strike). The strike plays no
 * FX of its own; it ends the water FX still running at the spot - the cast impact ripple (2.5 s)
 * and the bite ripple (2.8 s) both outlive the 2.5 s server strike window - and hides the ring of
 * the fight spot while the fight runs.
 */
void CFishingPresentation::onStrike(float x, float y, bool hooked)
{
	// FI-117: a spooked strike ends the bite window at once; a hooked cue ends with the first
	// drill snapshot, so the panel does not close and reopen between the two impulses.
	if (!hooked)
		hideStrikeCue("spooked");

	silenceSpotFx();

	_StrikeStamp = CTime::getLocalTime();
	_SpotRingSuppressed = FishingSpotVisual.suppressRingNear(x, y);
	nlinfo("FI-125: strike %s at the fishing spot (%.1f, %.1f): spot FX silenced, ring %s",
	    hooked ? "hooked" : "spooked", x, y, _SpotRingSuppressed ? "hidden" : "not near");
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
	if (_StrikeCueStamp == 0 && !_StrikeCueShown)
		return;
	_StrikeCueStamp = 0;
	const bool cueOnly = _StrikeCueShown;
	_StrikeCueShown = false;
	if (cueOnly)
	{
		// FI-117: the cue-only panel is not a drill fight; close it here so the window-visibility
		// pass cannot report it as 'drill window closed, fight lost'.
		_WindowShown = false;
		if (_Window != nullptr)
			_Window->setActive(false);
	}
	nlinfo("FI-117: strike cue hidden (%s)", reason);
}

void CFishingPresentation::updateStrikeCue()
{
	if (_StrikeCueStamp == 0)
		return;

	const float windowSec = StrikeCueSeconds;

	// FI-117: the cue belongs to the bite only: a drill snapshot, a landed catch or the
	// deadline end it; the cue stays visible while no drill window is open.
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
	if (elapsed >= windowSec)
	{
		hideStrikeCue("timeout");
		return;
	}

	if (_StrikeCueShown || !findWindow())
		return;

	// cue-only display: the plate with the strike text above the action bar, fight bar hidden. No
	// classification exists yet, so the design draws only the state line.
	setDrillControlsVisible(false);
	if (_Title != nullptr)
		_Title->setActive(false);
	if (_Cue != nullptr)
	{
		_Cue->setActive(true);
		_Cue->setText(CI18N::get("uiFishingCueStrike"));
	}
	_Window->setActive(true);
	_WindowShown = true;
	_StrikeCueShown = true;
	nlinfo("FI-117: strike cue shown at the fishing spot (%.1f, %.1f), window %.1f s",
	    _StrikeCueX, _StrikeCueY, windowSec);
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
	    CVector(_TravelTo.x, _TravelTo.y, _TravelTo.z + ImpactZBias), "cast impact", CastSplashScale);
	if (_TravelWaterZKnown)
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
	_CloseWasCatch = true;
	_ShownLandedQuality = quality;
	_ShownLandedTitleClass = titleClass;

	// the landed body carries no coordinates: splash at the spot of the last accepted cast
	if (_CastSpotKnown)
		playFx(CatchSplashFxName, CatchSplashSeconds,
		    CVector(_TravelTo.x, _TravelTo.y, _TravelTo.z + ImpactZBias), "catch splash", CatchSplashScale);

	if (findWindow())
	{
		// keep the plate, the title and the state line for the catch result; drop the fight bar
		setDrillControlsVisible(false);
		if (_Title != nullptr)
		{
			// FI-117: the cue-only bite display deactivated the title; the catch display needs it.
			_Title->setActive(true);
			_Title->setText(drillTitle(titleClass));
		}
		if (_Cue != nullptr)
		{
			_Cue->setActive(true);
			_Cue->setText(CI18N::get("uiFishingLandedQuality") + " " + toString((uint32)quality));
		}
	}
	nlinfo("FI-74: catch display, quality %u, title class %u, splash scale %.2f", (uint32)quality, (uint32)titleClass, CatchSplashScale);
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

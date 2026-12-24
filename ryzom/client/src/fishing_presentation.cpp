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
const float DrillTimeWarnSeconds = 10.0f;
const float StrikeCueSeconds = 2.8f;

// FI-125: a strike always keeps the spot ring hidden for this long, so it cannot blink back
// between the FISHING:STRIKE impulse and the first FISHING:DRILL snapshot of the fight.
const float StrikeRingHoldSeconds = 1.0f;

namespace {

// Geometry of fishing_drill.xml. Keep in sync with the template.
const sint32 GaugeWidth = 228;
const sint32 FightBarWidth = 336;
const sint32 FishMarkerWidth = 12;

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

// Missing keys (data pack not yet updated) fall back to the English window text.
std::string i18nText(const char *key, const char *fallback)
{
	if (CI18N::hasTranslation(key))
		return CI18N::get(key);
	return fallback;
}

std::string drillTitle(uint8 titleClass)
{
	static const char *const FightTitles[] = {
		"Fishing fight: small sluggish fish", "Fishing fight: small normal fish", "Fishing fight: small agile fish",
		"Fishing fight: medium sluggish fish", "Fishing fight: medium normal fish", "Fishing fight: medium agile fish",
		"Fishing fight: big sluggish fish", "Fishing fight: big normal fish", "Fishing fight: big agile fish"
	};
	const uint8 size = titleClass / 3;
	const uint8 behaviour = titleClass % 3;
	const uint32 index = size * 3 + behaviour;
	return i18nText(FightTitleKeys[index], FightTitles[index]);
}

// State cue under the fight bar (FI-91 position logic, design/Fishing Fight Window Sketch.md).
// FI-117: the strike cue is no longer drawn here - it shows from FISHING:BITE before the strike.
std::string drillCue(const SFishingDrillSnapshot &s)
{
	if (s.TiredEnough)
		return i18nText("uiFishingCueTired", "The fish is tired: reel in to land");
	if (s.SnapWarning)
		return i18nText("uiFishingCueSnap", "The line is about to snap - give line!");
	if (s.Tension > s.GreenHi)
		return i18nText("uiFishingCueGive", "The fish pulls left: give line");
	if (s.Tension < s.GreenLo)
		return i18nText("uiFishingCueReel", "Reel in");
	return i18nText("uiFishingCueHold", "Hold the fish in the green");
}

} // namespace

CFishingPresentation FishingPresentation;

CFishingPresentation::CFishingPresentation()
{
	_Window = nullptr;
	_Title = nullptr;
	_Time = nullptr;
	_Cue = nullptr;
	_TensionLabel = nullptr;
	_TiredLabel = nullptr;
	_ShoreLabel = nullptr;
	_SeaLabel = nullptr;
	_TensionSlot = nullptr;
	_TiredSlot = nullptr;
	_FightSlot = nullptr;
	_TensionFill = nullptr;
	_TiredFill = nullptr;
	_GreenBand = nullptr;
	_FightLeft = nullptr;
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
	_Title = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fishing_drill_title"));
	_Time = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fishing_drill_time"));
	_Cue = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fishing_drill_cue"));
	_TensionFill = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fishing_drill_tension_fill"));
	_TiredFill = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fishing_drill_tired_fill"));
	_GreenBand = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fishing_drill_green"));
	_FightLeft = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fight_left"));
	_FightRight = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fight_right"));
	_Fish = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fishing_drill_fish"));

	_TensionSlot = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:tension_slot"));
	_TiredSlot = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:tired_slot"));
	_FightSlot = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fight_slot"));

	// gauge labels, localized through CI18N
	_TensionLabel = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:tension_label"));
	if (_TensionLabel != nullptr)
		_TensionLabel->setText(i18nText("uiFishingLabelTension", "Line tension"));
	_TiredLabel = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:tired_label"));
	if (_TiredLabel != nullptr)
		_TiredLabel->setText(i18nText("uiFishingLabelTiredness", "Fish tiredness"));
	_ShoreLabel = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:shore_label"));
	if (_ShoreLabel != nullptr)
		_ShoreLabel->setText(i18nText("uiFishingLabelShore", "SHORE"));
	_SeaLabel = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:sea_label"));
	if (_SeaLabel != nullptr)
		_SeaLabel->setText(i18nText("uiFishingLabelSea", "SEA"));
	return true;
}

void CFishingPresentation::setDrillControlsVisible(bool visible)
{
	CViewText *const labels[] = { _TensionLabel, _TiredLabel, _ShoreLabel, _SeaLabel };
	for (size_t i = 0; i < sizeof(labels) / sizeof(labels[0]); ++i)
	{
		if (labels[i] != nullptr)
			labels[i]->setActive(visible);
	}
	CViewBitmap *const views[] = { _TensionSlot, _TiredSlot, _FightSlot, _TensionFill, _TiredFill,
		_GreenBand, _FightLeft, _FightRight, _Fish };
	for (size_t i = 0; i < sizeof(views) / sizeof(views[0]); ++i)
	{
		if (views[i] != nullptr)
			views[i]->setActive(visible);
	}
	if (!visible && _Time != nullptr)
		_Time->setActive(false);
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
		_Cue->setText(drillCue(s));

	// FI-91: countdown from server timeLeftDs
	if (_Time != nullptr)
	{
		const uint16 totalSeconds = (uint16)(s.TimeLeftDs / 10);
		_Time->setText(toString("%02d:%02d", (sint)(totalSeconds / 60), (sint)(totalSeconds % 60)));
		_Time->setColor(s.TimeLeftDs <= DrillTimeWarnSeconds * 10.f ? CRGBA(210, 70, 60, 255) : CRGBA(255, 255, 255, 255));
		_Time->setActive(true);
	}

	// FI-91: static red edges are hidden once the fish is tired; green becomes the full bar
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

	if (_TensionFill != nullptr)
	{
		_TensionFill->setWAndInvalidateCoords((sint32)(s.Tension / 100.0f * GaugeWidth));
		_TensionFill->setColor(s.SnapWarning ? CRGBA(210, 70, 60, 255) : CRGBA(255, 255, 255, 255));
	}
	if (_TiredFill != nullptr)
	{
		_TiredFill->setWAndInvalidateCoords((sint32)(s.Tiredness / 100.0f * GaugeWidth));
		_TiredFill->setColor(s.TiredEnough ? CRGBA(214, 170, 40, 255) : CRGBA(255, 255, 255, 255));
	}
	if (_GreenBand != nullptr)
	{
		if (s.TiredEnough)
		{
			_GreenBand->setXAndInvalidateCoords(0);
			_GreenBand->setWAndInvalidateCoords(FightBarWidth);
		}
		else
		{
			const sint32 x = (sint32)(s.GreenLo / 100.0f * FightBarWidth);
			const sint32 w = (sint32)((s.GreenHi - s.GreenLo) / 100.0f * FightBarWidth);
			_GreenBand->setXAndInvalidateCoords(x);
			_GreenBand->setWAndInvalidateCoords(w);
		}
	}
	if (_Fish != nullptr)
	{
		// tension 100 sits shore side (left edge), 0 sits sea side (right edge)
		const sint32 x = (sint32)((1.0f - s.Tension / 100.0f) * (FightBarWidth - FishMarkerWidth));
		_Fish->setXAndInvalidateCoords(x);
		_Fish->setTexture("blank.tga");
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

	// cue-only display: panel with the strike text above the action bar, drill gauges hidden
	setDrillControlsVisible(false);
	if (_Title != nullptr)
		_Title->setActive(false);
	if (_Cue != nullptr)
		_Cue->setText(i18nText("uiFishingCueStrike", "Fish took the bait - strike now!"));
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
		// keep the panel, title and cue for the catch result; hide stale drill gauges, timer and bar
		setDrillControlsVisible(false);
		if (_Title != nullptr)
		{
			// FI-117: the cue-only bite display deactivated the title; the catch display needs it.
			_Title->setActive(true);
			_Title->setText(drillTitle(titleClass));
		}
		if (_Cue != nullptr)
			_Cue->setText(i18nText("uiFishingLandedQuality", "Fish landed - quality") + " " + toString((uint32)quality));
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

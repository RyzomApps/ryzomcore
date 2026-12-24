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
#include "nel/misc/variable.h"

using namespace NLMISC;
using namespace NLGUI;
using namespace NL3D;

// client.cfg keys of the FI-74 presentation layers. An empty name turns the layer off.
CVariable<std::string> FishingCastTravelFxName("client", "FishingCastTravelFxName",
    "Fishing: particle FX played while the line travels to the cast spot",
    "", 0, true);

CVariable<float> FishingCastTravelSeconds("client", "FishingCastTravelSeconds",
    "Fishing: duration of the cast travel FX (seconds), the cast impact plays on arrival",
    0.7f, 0, true);

// FI-55: the cast ripple. The owner asked to reuse the surface ripple FX for it, so the ring
// particle system is played once for a short time at the spot instead of permanently.
CVariable<std::string> FishingSplashFxName("client", "FishingSplashFxName",
    "Fishing: particle system played once at the spot when a cast lands",
    "eauripple.ps", 0, true);

CVariable<float> FishingSplashFxSeconds("client", "FishingSplashFxSeconds",
    "Fishing: how long the cast ripple lasts (seconds)",
    2.5f, 0, true);

// FI-74: the cast splash burst. The flat ripple plane alone reads as a surface wiggle, not as
// something entering the water (owner finding: no splash on a cast). clapclapsplash.ps is the
// vertical burst shipped in the same sfx.bnp (graphics sfx/moving/clapclapsplash.ps); it was
// never referenced by any code. An empty name turns the burst off and keeps the ripple.
CVariable<std::string> FishingCastSplashFxName("client", "FishingCastSplashFxName",
    "Fishing: particle system for the cast splash burst at the spot water surface",
    "clapclapsplash.ps", 0, true);

CVariable<float> FishingCastSplashFxSeconds("client", "FishingCastSplashFxSeconds",
    "Fishing: how long the cast splash burst lasts (seconds)",
    2.0f, 0, true);

// Owner finding 2026-12-23: scale 0.35 still reads far too large for a fishing cast. Scale the
// spawned instance down; the FX asset itself stays untouched. The timing is the cast travel
// duration above (impact on arrival).
CVariable<float> FishingCastSplashScale("client", "FishingCastSplashScale",
    "Fishing: uniform scale of the cast splash burst (1 = as authored)",
    0.12f, 0, true);

// FI-84: the cast splash sound, played once at the spot on the impact tick together with the splash
// burst (clapclapsplash.ps has no sound). Owner finding 2026-12-23: frog_splash is not in the
// sound sheets the client loads ("Sound 'frog_splash' not found !"), so use prospect_splash, the
// shipped forage splash (sound_live sounds.packed_sheets: prospect_splash.sound, sample
// _ps.sample_bank prospect_splash.wav). Empty name turns the sound off; it is
// independent of the particle FX names.
CVariable<std::string> FishingCastSplashSound("client", "FishingCastSplashSound",
    "Fishing: one-shot splash sound played at the spot on the cast impact (empty = off)",
    "___prospect_splash", 0, true);

CVariable<std::string> FishingCatchSplashFxName("client", "FishingCatchSplashFxName",
    "Fishing: particle FX played at the spot when the fish is landed",
    "clapclapsplash.ps", 0, true);

CVariable<float> FishingCatchSplashSeconds("client", "FishingCatchSplashSeconds",
    "Fishing: duration of the landed catch splash (seconds)",
    1.2f, 0, true);

// Owner finding 2026-12-24: the catch splash reuses the cast burst asset at full authored
// scale (about eight times the cast splash). Scale it like FishingCastSplashScale; clamp the
// floor to 0.01 so a misconfigured cfg cannot collapse the burst.
CVariable<float> FishingCatchSplashScale("client", "FishingCatchSplashScale",
    "Fishing: uniform scale of the landed catch splash (1 = as authored)",
    0.12f, 0, true);

// FI-91: the drill timer turns red at or below this many seconds left (clamped >= 0).
CVariable<float> FishingDrillTimeWarnSeconds("client", "FishingDrillTimeWarnSeconds",
    "Fishing: show the drill timer red at or below this many seconds left",
    10.0f, 0, true);

// FI-117: strike cue from the bite onset. FISHING:BITE arms it; the cue-only window shows it
// until the strike deadline so the player reads the onset before clicking Strike (the bite was
// not read as onset: bar hitting zero at the bite read as "action over"). Default matches FI-114:
// server FishingStrikeWindow 2.5 + FishingStrikeSlack 0.3. 0 turns the cue off.
CVariable<float> FishingStrikeCueSeconds("client", "FishingStrikeCueSeconds",
    "Fishing: show the strike cue this many seconds after FISHING:BITE (seconds, 0 = off)",
    2.8f, 0, true);

// Fish marker textures, chosen by the dart direction. Empty keeps the plain marker.
CVariable<std::string> FishingDrillFishIconShore("client", "FishingDrillFishIconShore",
    "Fishing: fish marker texture while the fish runs rod side (shore)",
    "", 0, true);

CVariable<std::string> FishingDrillFishIconSea("client", "FishingDrillFishIconSea",
    "Fishing: fish marker texture while the fish sulks sea side",
    "", 0, true);

namespace {

// Geometry of fishing_drill.xml. Keep in sync with the template.
const sint32 GaugeWidth = 228;
const sint32 FightBarWidth = 336;
const sint32 FishMarkerWidth = 12;

// Drill snapshot fields are validated by the impulse reader; clamp again for interpolation.
float clampDrillPercent(float value)
{
	if (value < 0.0f)
		return 0.0f;
	if (value > 100.0f)
		return 100.0f;
	return value;
}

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
	uint8 size = titleClass / 3;
	uint8 behaviour = titleClass % 3;
	if (size > 2)
		size = 2;
	if (behaviour > 2)
		behaviour = 2;
	uint32 index = size * 3 + behaviour;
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
	_StrikeCueStamp = 0;
	_StrikeCueX = 0.f;
	_StrikeCueY = 0.f;
	_StrikeCueShown = false;
}

void CFishingPresentation::playFx(const std::string &fxName, float seconds, const CVector &pos,
    const char *tag, float scale)
{
	if (fxName.empty())
		return;

	UParticleSystemInstance fx = FXMngr.instantFX(fxName, seconds);
	if (fx.empty())
	{
		nlwarning("Fishing presentation: %s FX '%s' not found.", tag, fxName.c_str());
		return;
	}
	if (UserEntity != nullptr)
		fx.setClusterSystem(UserEntity->getClusterSystem());
	fx.setPos(pos);
	fx.setZBias(ImpactZBias);
	if (scale != 1.f)
		fx.setScale(scale, scale, scale);
}

void CFishingPresentation::onCast(float x, float y, uint8 method)
{
	(void)method;

	// a new cast ends any stale drill state and dismisses a still visible landed catch display
	FishingDrillWindow.onCast();

	// FI-117: a new cast ends the bite window of a previous bite too
	hideStrikeCue("new cast");

	// a new cast also invalidates a travel still running from the previous cast
	_TravelActive = false;
	_TravelFx = UParticleSystemInstance();
	_CastSpotKnown = false;

	// travel from the caster to the accepted spot
	if (UserEntity == nullptr)
		return;

	_TravelFrom = UserEntity->pos();
	_TravelTo = CVector(x, y, 0.f);
	_TravelWaterZKnown = FishingSpotVisual.surfaceZNear(x, y, _TravelWaterZ);
	_TravelTo.z = _TravelWaterZKnown ? _TravelWaterZ : _TravelFrom.z;

	_TravelElapsed = 0.f;

	// the layers are cfg switches: with travel, splash, ripple and sound all empty nothing plays
	const bool splash = !FishingCastSplashFxName.get().empty();
	const bool ripple = _TravelWaterZKnown && !FishingSplashFxName.get().empty();
	const bool sound = !FishingCastSplashSound.get().empty();
	_TravelActive = !FishingCastTravelFxName.get().empty() || splash || ripple || sound;
	_CastSpotKnown = true;
	if (!FishingCastTravelFxName.get().empty())
	{
		_TravelFx = FXMngr.instantFX(FishingCastTravelFxName.get(), FishingCastTravelSeconds.get());
		if (_TravelFx.empty())
			nlwarning("Fishing presentation: cast travel FX '%s' not found.", FishingCastTravelFxName.get().c_str());
		else
			_TravelFx.setClusterSystem(UserEntity->getClusterSystem());
	}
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

	// FI-91: countdown from server timeLeftDs; hidden only for a legacy body without the field
	if (_Time != nullptr)
	{
		if (s.TimeLeftKnown)
		{
			const uint16 totalSeconds = (uint16)(s.TimeLeftDs / 10);
			_Time->setText(toString("%02d:%02d", (sint)(totalSeconds / 60), (sint)(totalSeconds % 60)));
			float warn = FishingDrillTimeWarnSeconds.get();
			if (warn < 0.f)
				warn = 0.f;
			_Time->setColor(s.TimeLeftDs <= warn * 10.f ? CRGBA(210, 70, 60, 255) : CRGBA(255, 255, 255, 255));
			_Time->setActive(true);
		}
		else
		{
			_Time->setText("");
			_Time->setActive(false);
		}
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
		const float tension = clampDrillPercent(s.Tension);
		_TensionFill->setWAndInvalidateCoords((sint32)(tension / 100.0f * GaugeWidth));
		_TensionFill->setColor(s.SnapWarning ? CRGBA(210, 70, 60, 255) : CRGBA(255, 255, 255, 255));
	}
	if (_TiredFill != nullptr)
	{
		_TiredFill->setWAndInvalidateCoords(
		    (sint32)(clampDrillPercent(s.Tiredness) / 100.0f * GaugeWidth));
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
			const float greenLo = clampDrillPercent(s.GreenLo);
			const float greenHi = clampDrillPercent(s.GreenHi);
			sint32 x = (sint32)(greenLo / 100.0f * FightBarWidth);
			sint32 w = (sint32)((greenHi > greenLo ? greenHi - greenLo : 0.0f) / 100.0f * FightBarWidth);
			if (x < 0)
				x = 0;
			if (x > FightBarWidth)
				x = FightBarWidth;
			if (w > FightBarWidth - x)
				w = FightBarWidth - x;
			_GreenBand->setXAndInvalidateCoords(x);
			_GreenBand->setWAndInvalidateCoords(w);
		}
	}
	if (_Fish != nullptr)
	{
		// tension 100 sits shore side (left edge), 0 sits sea side (right edge)
		const float tension = clampDrillPercent(s.Tension);
		sint32 x = (sint32)((1.0f - tension / 100.0f) * (FightBarWidth - FishMarkerWidth));
		if (x < 0)
			x = 0;
		if (x > FightBarWidth - FishMarkerWidth)
			x = FightBarWidth - FishMarkerWidth;
		_Fish->setXAndInvalidateCoords(x);
		const std::string tex = s.DartShore ? FishingDrillFishIconShore.get()
		    : s.DartSea
		    ? FishingDrillFishIconSea.get()
		    : std::string();
		_Fish->setTexture(tex.empty() ? "blank.tga" : tex);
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
	// FI-117: the cue follows the drill-window gate and its own duration; the bite ripple/sound
	// stay on their own client.cfg keys.
	if (!fishingDrillWindowEnabled() || !(FishingStrikeCueSeconds.get() > 0.f))
		return;
	_StrikeCueStamp = CTime::getLocalTime();
	_StrikeCueX = x;
	_StrikeCueY = y;
}

void CFishingPresentation::onStrikeSpooked()
{
	hideStrikeCue("spooked");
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

	if (!fishingDrillWindowEnabled())
	{
		hideStrikeCue("drill window off");
		return;
	}

	const float windowSec = FishingStrikeCueSeconds.get();
	if (!(windowSec > 0.f))
	{
		hideStrikeCue("off");
		return;
	}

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
	const float duration = FishingCastTravelSeconds.get();
	float k = duration > 0.f ? _TravelElapsed / duration : 1.f;
	if (k > 1.f)
		k = 1.f;
	if (!_TravelFx.empty())
		_TravelFx.setPos(_TravelFrom + (_TravelTo - _TravelFrom) * k);
	if (k < 1.f)
		return;

	// impact: splash burst and ripple at the spot water surface, once per cast
	_TravelActive = false;
	_TravelFx = UParticleSystemInstance();
	float scale = FishingCastSplashScale.get();
	if (scale < 0.01f)
		scale = 0.01f;
	if (!FishingCastSplashFxName.get().empty())
		playFx(FishingCastSplashFxName.get(), FishingCastSplashFxSeconds.get(),
		    CVector(_TravelTo.x, _TravelTo.y, _TravelTo.z + ImpactZBias), "cast impact", scale);
	if (_TravelWaterZKnown)
		playFx(FishingSplashFxName.get(), FishingSplashFxSeconds.get(),
		    CVector(_TravelTo.x, _TravelTo.y, _TravelTo.z), "cast impact ripple");
	// FI-84: the splash sound on the same impact tick, once per accepted cast
	const std::string soundName = FishingCastSplashSound.get();
	if (!soundName.empty())
	{
		const NLMISC::TStringId soundId = NLMISC::CStringMapper::map(soundName);
		if (SoundMngr != nullptr && SoundMngr->spawnSource(soundId, _TravelTo))
			nlinfo("FI-84: cast splash sound '%s' at (%.1f, %.1f)", soundName.c_str(), _TravelTo.x, _TravelTo.y);
		else
			nlwarning("Fishing presentation: cast splash sound '%s' not played.", soundName.c_str());
	}
	nlinfo("FI-74: cast FX impact at (%.1f, %.1f), scale %.2f", _TravelTo.x, _TravelTo.y, scale);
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

	float catchSplashScale = FishingCatchSplashScale.get();
	if (catchSplashScale < 0.01f)
		catchSplashScale = 0.01f;

	// the landed body carries no coordinates: splash at the spot of the last accepted cast
	if (_CastSpotKnown)
		playFx(FishingCatchSplashFxName.get(), FishingCatchSplashSeconds.get(),
		    CVector(_TravelTo.x, _TravelTo.y, _TravelTo.z + ImpactZBias), "catch splash", catchSplashScale);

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
	nlinfo("FI-74: catch display, quality %u, title class %u, splash scale %.2f", (uint32)quality, (uint32)titleClass, catchSplashScale);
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

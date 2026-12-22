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

#include "nel/gui/interface_group.h"
#include "nel/gui/view_bitmap.h"
#include "nel/gui/view_text.h"
#include "nel/gui/widget_manager.h"
#include "nel/misc/variable.h"

using namespace NLMISC;
using namespace NLGUI;
using namespace NL3D;

// client.cfg keys of the FI-74 presentation layers. An empty name turns the layer off.
CVariable<std::string> FishingCastTravelFxName("client", "FishingCastTravelFxName",
    "Fishing: particle FX played while the line travels to the cast spot",
    "", 0, true);

CVariable<float> FishingCastTravelSeconds("client", "FishingCastTravelSeconds",
    "Fishing: duration of the cast travel FX (seconds)",
    0.7f, 0, true);

CVariable<std::string> FishingCatchSplashFxName("client", "FishingCatchSplashFxName",
    "Fishing: particle FX played at the spot when the fish is landed",
    "clapclapsplash.ps", 0, true);

CVariable<float> FishingCatchSplashSeconds("client", "FishingCatchSplashSeconds",
    "Fishing: duration of the landed catch splash (seconds)",
    1.2f, 0, true);

// Fish marker textures, chosen by the dart direction. Empty keeps the plain marker.
CVariable<std::string> FishingDrillFishIconShore("client", "FishingDrillFishIconShore",
    "Fishing: fish marker texture while the fish runs rod side (shore)",
    "", 0, true);

CVariable<std::string> FishingDrillFishIconSea("client", "FishingDrillFishIconSea",
    "Fishing: fish marker texture while the fish sulks sea side",
    "", 0, true);

// The cast impact layers reuse the keys of the spot visual (FI-55 ripple, FI-74 part 1 splash).
extern CVariable<std::string> FishingCastSplashFxName;
extern CVariable<float> FishingCastSplashFxSeconds;
extern CVariable<std::string> FishingSplashFxName;
extern CVariable<float> FishingSplashFxSeconds;

namespace {

// Geometry of fishing_drill.xml. Keep in sync with the template.
const sint32 GaugeWidth = 180;
const sint32 FightBarWidth = 320;

// Ripple and splash layers of the cast impact reuse the spot visual keys (FI-55/FI-74 part 1).
const float ImpactZBias = 0.2f;

// Redraw period of the drill window while a fight runs.
const float RedrawPeriod = 0.1f;

// Fish size and behaviour classes of FISHING:DRILL / FISHING:LANDED titleClass.
const char *const SizeNames[] = { "small", "medium", "big" };
const char *const BehaviourNames[] = { "sluggish", "normal", "agile" };

std::string drillTitle(uint8 titleClass)
{
	uint8 size = titleClass / 3;
	uint8 behaviour = titleClass % 3;
	if (size > 2)
		size = 2;
	if (behaviour > 2)
		behaviour = 2;
	return std::string("Fishing fight: ") + SizeNames[size] + " " + BehaviourNames[behaviour] + " fish";
}

// State cue under the fight bar (design/Fishing Fight Window Sketch.md).
const char *drillCue(const SFishingDrillSnapshot &s)
{
	if (s.SnapWarning)
		return "The line snaps!";
	if (s.TiredEnough)
		return "The fish is tired: reel it in";
	if (s.DartShore)
		return "The fish runs: give line";
	if (s.DartSea)
		return "Reel in";
	return "Keep the tension in the green";
}

} // namespace

CFishingPresentation FishingPresentation;

CFishingPresentation::CFishingPresentation()
{
	_Window = nullptr;
	_Title = nullptr;
	_Cue = nullptr;
	_TensionFill = nullptr;
	_TiredFill = nullptr;
	_GreenBand = nullptr;
	_Fish = nullptr;
	_TravelActive = false;
	_TravelTickStamp = 0;
	_TravelWaterZ = 0.f;
	_TravelWaterZKnown = false;
	_TravelElapsed = 0.f;
	_SplashPlayed = false;
	_CastSpotKnown = false;
	_SplashStamp = 0;
	_CatchPlayed = false;
	_ShownLandedQuality = 0;
	_ShownLandedTitleClass = 0;
	_WindowShown = false;
	_RedrawDelay = 0.f;
}

void CFishingPresentation::playFx(const std::string &fxName, float seconds, const CVector &pos, const char *tag)
{
	if (fxName.empty())
		return;

	UParticleSystemInstance fx = FXMngr.instantFX(fxName, seconds);
	if (fx.empty())
	{
		nlwarning("Fishing presentation: %s FX '%s' not found.", tag, fxName.c_str());
		return;
	}
	fx.setPos(pos);
	fx.setZBias(ImpactZBias);
}

void CFishingPresentation::onCast(float x, float y, uint8 method)
{
	(void)method;

	// travel from the caster to the accepted spot
	if (UserEntity == nullptr)
		return;

	_TravelFrom = UserEntity->pos();
	_TravelTo = CVector(x, y, 0.f);
	_TravelWaterZKnown = FishingSpotVisual.surfaceZNear(x, y, _TravelWaterZ);
	_TravelTo.z = _TravelWaterZKnown ? _TravelWaterZ : _TravelFrom.z;

	_TravelElapsed = 0.f;
	_CatchPlayed = false;

	// the layers are cfg switches: with travel, splash and ripple all empty nothing plays and
	// the EXTRACTING fallback keeps splashing as before
	const bool splash = !FishingCastSplashFxName.get().empty();
	const bool ripple = _TravelWaterZKnown && !FishingSplashFxName.get().empty();
	_TravelActive = !FishingCastTravelFxName.get().empty() || splash || ripple;
	_CastSpotKnown = _TravelActive;
	if (!FishingCastTravelFxName.get().empty())
	{
		_TravelFx = FXMngr.instantFX(FishingCastTravelFxName.get(), FishingCastTravelSeconds.get());
		if (_TravelFx.empty())
			nlwarning("Fishing presentation: cast travel FX '%s' not found.", FishingCastTravelFxName.get().c_str());
	}
}

bool CFishingPresentation::castPresentationHandled() const
{
	if (_TravelActive && !FishingCastSplashFxName.get().empty())
		return true; // the impact splash replaces the fallback
	if (!_SplashPlayed)
		return false;
	// keep the EXTRACTING fallback quiet for one splash duration after the impact
	const float since = (float)(CTime::getLocalTime() - _SplashStamp) / 1000.0f;
	return since < FishingCastSplashFxSeconds.get() + 1.0f;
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
	_Cue = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fishing_drill_cue"));
	_TensionFill = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fishing_drill_tension_fill"));
	_TiredFill = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fishing_drill_tired_fill"));
	_GreenBand = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fishing_drill_green"));
	_Fish = dynamic_cast<CViewBitmap *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:fishing_drill_fish"));

	// fixed labels, plain English (no CI18N keys, ADR 018)
	CViewText *tensionLabel = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:tension_label"));
	if (tensionLabel != nullptr)
		tensionLabel->setText("Line tension");
	CViewText *tiredLabel = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:tired_label"));
	if (tiredLabel != nullptr)
		tiredLabel->setText("Fish tiredness");
	CViewText *shoreLabel = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:shore_label"));
	if (shoreLabel != nullptr)
		shoreLabel->setText("SHORE");
	CViewText *seaLabel = dynamic_cast<CViewText *>(CWidgetManager::getInstance()->getElementFromId("ui:interface:fishing_drill:sea_label"));
	if (seaLabel != nullptr)
		seaLabel->setText("SEA");
	return true;
}

void CFishingPresentation::drawDrill()
{
	if (!findWindow())
		return;

	const SFishingDrillSnapshot s = FishingDrillWindow.displaySnapshot();

	if (_Title != nullptr)
		_Title->setText(drillTitle(s.TitleClass));
	if (_Cue != nullptr)
		_Cue->setText(drillCue(s));

	if (_TensionFill != nullptr)
	{
		_TensionFill->setW((sint32)(s.Tension / 100.0f * GaugeWidth));
		_TensionFill->setColor(s.SnapWarning ? CRGBA(210, 70, 60, 255) : CRGBA(255, 255, 255, 255));
	}
	if (_TiredFill != nullptr)
	{
		_TiredFill->setW((sint32)(s.Tiredness / 100.0f * GaugeWidth));
		_TiredFill->setColor(s.TiredEnough ? CRGBA(214, 170, 40, 255) : CRGBA(255, 255, 255, 255));
	}
	if (_GreenBand != nullptr)
	{
		_GreenBand->setX((sint32)(s.GreenLo / 100.0f * FightBarWidth));
		_GreenBand->setW((sint32)((s.GreenHi - s.GreenLo) / 100.0f * FightBarWidth));
	}
	if (_Fish != nullptr)
	{
		// tension 100 sits shore side (left edge), 0 sits sea side (right edge)
		_Fish->setX((sint32)((1.0f - s.Tension / 100.0f) * FightBarWidth));
		const std::string tex = s.DartShore ? FishingDrillFishIconShore.get()
		    : s.DartSea
		    ? FishingDrillFishIconSea.get()
		    : std::string();
		if (!tex.empty())
			_Fish->setTexture(tex);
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
		return; // keep the window open while the catch result is shown

	if (_WindowShown)
	{
		_Window->setActive(false);
		_WindowShown = false;
		if (_CatchPlayed)
			nlinfo("FI-74: drill window closed, landed catch quality %u, title class %u",
			    (uint32)_ShownLandedQuality, (uint32)_ShownLandedTitleClass);
		else
			nlinfo("FI-74: drill window closed, fight lost");
		_CatchPlayed = false;
	}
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
	if (!FishingCastSplashFxName.get().empty())
	{
		playFx(FishingCastSplashFxName.get(), FishingCastSplashFxSeconds.get(),
		    CVector(_TravelTo.x, _TravelTo.y, _TravelTo.z + ImpactZBias), "cast impact");
		_SplashPlayed = true;
		_SplashStamp = CTime::getLocalTime();
	}
	if (_TravelWaterZKnown)
		playFx(FishingSplashFxName.get(), FishingSplashFxSeconds.get(),
		    CVector(_TravelTo.x, _TravelTo.y, _TravelTo.z), "cast impact ripple");
	nlinfo("FI-74: cast FX impact at (%.1f, %.1f)", _TravelTo.x, _TravelTo.y);
}

void CFishingPresentation::updateLanded()
{
	uint16 quality = 0;
	uint8 titleClass = 0;
	if (!FishingDrillWindow.landedResult(quality, titleClass))
		return;
	if (_CatchPlayed)
		return;

	_CatchPlayed = true;
	_ShownLandedQuality = quality;
	_ShownLandedTitleClass = titleClass;

	// the landed body carries no coordinates: splash at the spot of the last accepted cast
	if (_CastSpotKnown)
		playFx(FishingCatchSplashFxName.get(), FishingCatchSplashSeconds.get(),
		    CVector(_TravelTo.x, _TravelTo.y, _TravelTo.z + ImpactZBias), "catch splash");

	if (findWindow())
	{
		if (_Title != nullptr)
			_Title->setText(drillTitle(titleClass));
		if (_Cue != nullptr)
			_Cue->setText("Fish landed - quality " + toString((uint32)quality));
	}
	nlinfo("FI-74: catch display, quality %u, title class %u", (uint32)quality, (uint32)titleClass);
}

void CFishingPresentation::update()
{
	const TTime now = CTime::getLocalTime();
	if (_TravelTickStamp == 0)
		_TravelTickStamp = now;
	const float dt = (float)(now - _TravelTickStamp) / 1000.0f;
	_TravelTickStamp = now;

	updateCastTravel(dt);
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

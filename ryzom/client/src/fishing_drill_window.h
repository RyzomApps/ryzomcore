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

#ifndef FISHING_DRILL_WINDOW_H
#define FISHING_DRILL_WINDOW_H

#include "nel/misc/types_nl.h"
#include "nel/misc/bit_mem_stream.h"
#include "nel/misc/time_nl.h"

/*
 * FI-74/FI-91: one FISHING:DRILL snapshot of the tension drill (design/Fishing Fight Window
 * Sketch.md), validated and clamped: gauges 0..100, title class 0..8, time left 0..6000 ds.
 */
struct SFishingDrillSnapshot
{
	float Tension; // line tension 0..100
	float Tiredness; // fish tiredness 0..100
	float GreenLo; // green band left edge 0..100
	float GreenHi; // green band right edge 0..100
	uint16 TimeLeftDs; // remaining drill time in tenths of a second, 0..6000 (FI-91)
	bool TimeLeftKnown; // true for every accepted body (FI-102: timeLeftDs is mandatory)
	uint8 TitleClass; // size class * 3 + behaviour class, 0..8
	bool TiredEnough; // the fish can be landed now
	bool DartShore; // fish runs rod side: give line
	bool DartSea; // fish sulks sea side: reel in
	bool SnapWarning; // tension near the snap point
};

/*
 * Client-side drill state fed only by the server impulses (the client never simulates the
 * drill). It opens on the first FISHING:DRILL of a fight, interpolates the displayed gauges
 * between the last two snapshots (the server sends one every FishingDrillImpulseTicks server
 * ticks, about 5/s), and closes on FISHING:LANDED or when snapshots stop arriving (lost
 * fight). The drill window UI draws from displaySnapshot(); the controls are the Action
 * stanzas, the window has no buttons.
 */
class CFishingDrillWindow
{
public:
	CFishingDrillWindow();

	// body already validated and clamped by the impulse handler
	void onDrillSnapshot(const SFishingDrillSnapshot &snapshot);

	// FISHING:LANDED: remember the result for a short catch display, then close
	void onLanded(uint16 quality, uint8 titleClass);

	// a new cast starts: end a stale drill state and dismiss a still visible landed catch display
	void onCast();

	// dismiss a still visible landed catch display
	void clearLanded();

	// true while a fight is in progress and snapshots stay fresh
	bool isActive() const;

	// FI-115: true while the fight opened less than this many seconds ago - the bite onset
	// window in which the player must strike; the drill window shows the strike cue then.
	bool fightJustOpened(float seconds) const;

	// what the window draws now (previous snapshot -> current, clamped 0..1)
	SFishingDrillSnapshot displaySnapshot() const;

	// landed catch kept for FishingLandedShowSeconds after the fight, false once expired
	bool landedResult(uint16 &quality, uint8 &titleClass) const;

private:
	float elapsedSeconds() const;

	bool _Active;
	SFishingDrillSnapshot _Previous;
	SFishingDrillSnapshot _Current;
	NLMISC::TTime _PrevStamp; // CTime::getLocalTime() of the previous snapshot
	NLMISC::TTime _Stamp; // CTime::getLocalTime() of the current snapshot
	NLMISC::TTime _OpenedStamp; // FI-115: CTime::getLocalTime() of the first DRILL snapshot of the fight, 0 when none
	bool _ShownTired; // proof lines fire on transitions only
	bool _ShownSnap;
	uint16 _LandedQuality;
	uint8 _LandedTitleClass;
	NLMISC::TTime _LandedStamp; // CTime::getLocalTime() of FISHING:LANDED, 0 when none
};

extern CFishingDrillWindow FishingDrillWindow;

/// msg.xml FISHING:DRILL: tension, tiredness, green band edges (uint16 x10), flags, title class, time left (FI-90 field, tenths).
void impulseFishingDrillFx(NLMISC::CBitMemStream &impulse);

/// msg.xml FISHING:LANDED: catch quality (uint16 1..250) and title class (uint8 0..8).
void impulseFishingLandedFx(NLMISC::CBitMemStream &impulse);

#endif

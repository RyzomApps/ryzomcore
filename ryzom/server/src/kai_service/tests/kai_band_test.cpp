// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  bierdosenhalter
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

// NPC-104: travelling bands - a route between two towns, one line at each
// stop, meal at noon and sleep at night from the routine table, state derived
// from the clock so a restart lands in the slot the clock holds.

#include "stdpch.h"
#include "kai_band.h"

#include <gtest/gtest.h>

#include <set>

using namespace KAI_BAND;
using namespace KAI_SCHEDULE;
using namespace KAI_PATROL;
using namespace KAI_FREEPOINT;

namespace
{
	struct SEvent
	{
		uint32 Alias;
		uint8 Phase;
		uint32 Index;
		std::string Phrase;
	};

	static void record(void *context, uint32 alias, uint8 phase, uint32 index, const char *phraseId)
	{
		std::vector<SEvent> *out = static_cast<std::vector<SEvent> *>(context);
		SEvent e;
		e.Alias = alias;
		e.Phase = phase;
		e.Index = index;
		e.Phrase = phraseId != NULL ? phraseId : "";
		out->push_back(e);
	}

	// Absolute Ryzom tick of a minute of a Ryzom day.
	uint64 minuteTick(uint32 ryzomDay, uint16 minuteOfDay)
	{
		return (uint64)ryzomDay * KAI_DAY_IN_TICKS + (uint64)minuteOfDay * KAI_TICKS_PER_MINUTE;
	}

	const char *BandText =
		"# caravan between two towns\n"
		"band ; caravan\n"
		"stop ; 100 ; 1 ; 300 ; NPC_BAND_DEPART\n"
		"stop ; 101 ; 2 ; 300 ; NPC_BAND_HALT\n"
		"stop ; 102 ; 3 ; 300 ; -\n"
		"slot ; 12:00 ; 13:00 ; eat ; campfire ; -\n"
		"slot ; 21:00 ; 24:00 ; sleep ; camp ; -\n"
		"slot ; 00:00 ; 06:00 ; sleep ; camp ; -\n";

	const uint32 Day = 1; // workday (festival weekday is the last of the week)

	CKaiFreepoints makeSpots()
	{
		CKaiFreepoints spots;
		spots.addSpot(100, 1);
		spots.addSpot(101, 2);
		spots.addSpot(102, 3);
		return spots;
	}

	SKaiBand loadBand(std::string &error)
	{
		SKaiBand band;
		if (!parseBand(BandText, "band_caravan.txt", band, error))
			ADD_FAILURE() << error;
		return band;
	}

	size_t countPhase(const std::vector<SEvent> &events, uint8 phase)
	{
		size_t n = 0;
		for (size_t i = 0; i < events.size(); ++i)
			if (events[i].Phase == phase)
				++n;
		return n;
	}
}

TEST(KaiBandParse, StopsPhrasesAndSlots)
{
	std::string error;
	SKaiBand band = loadBand(error);

	ASSERT_EQ(band.Name, "caravan");
	ASSERT_EQ(band.Plan.Points.size(), 3u);
	ASSERT_EQ(band.Plan.Points[0].CellId, 100u);
	ASSERT_EQ(band.Plan.Points[0].SpotId, 1u);
	ASSERT_EQ(band.Plan.Points[1].DwellTicks, 300u);
	ASSERT_EQ(band.StopPhrases.size(), 3u);
	ASSERT_EQ(band.StopPhrases[0], "NPC_BAND_DEPART");
	ASSERT_EQ(band.StopPhrases[2], ""); // '-' = no line at this stop
	// eat and sleep rows come from the routine-table parser unchanged
	ASSERT_EQ(band.Schedule.Rows.size(), 3u);
	ASSERT_EQ(band.Schedule.Rows[0].Activity, (uint8)KAI_ACT_EAT);
	ASSERT_EQ(band.Schedule.Rows[1].Activity, (uint8)KAI_ACT_SLEEP);
}

TEST(KaiBandParse, RejectsWholeFileWithBandFileLines)
{
	std::string error;
	SKaiBand band;

	error = "";
	ASSERT_FALSE(parseBand("stop ; 100 ; 1 ; 300 ; -\nslot ; 12:00 ; 13:00 ; eat ; campfire ; -\n", "band.txt", band, error));
	ASSERT_NE(error.find("band.txt:line 1: stop before the band line"), std::string::npos) << error;

	// a bad activity reports the line of the band file, not the composed table
	error = "";
	ASSERT_FALSE(parseBand("band ; caravan\nstop ; 100 ; 1 ; 300 ; -\nslot ; 12:00 ; 13:00 ; work ; forge ; -\n", "band.txt", band, error));
	ASSERT_NE(error.find("band.txt:line 3: activity 'work' does not park a band"), std::string::npos) << error;

	// dwell beyond the patrol bound
	error = "";
	ASSERT_FALSE(parseBand("band ; caravan\nstop ; 100 ; 1 ; 9000 ; -\n", "band.txt", band, error));
	ASSERT_NE(error.find("band.txt:line 2: invalid dwellTicks"), std::string::npos) << error;

	// a schedule error keeps the band-file line number
	error = "";
	ASSERT_FALSE(parseBand("band ; caravan\nstop ; 100 ; 1 ; 300 ; -\nslot ; 24:00 ; 25:00 ; eat ; camp ; -\n", "band.txt", band, error));
	ASSERT_NE(error.find("band.txt:line 3:"), std::string::npos) << error;

	// no eat or sleep row: the band would never park
	error = "";
	ASSERT_FALSE(parseBand("band ; caravan\nstop ; 100 ; 1 ; 300 ; -\n", "band.txt", band, error));
	ASSERT_NE(error.find("no eat or sleep slot line"), std::string::npos) << error;
}

TEST(KaiBandRestart, LandsInTheSlotTheClockHolds)
{
	std::string error;
	SKaiBand band = loadBand(error);
	uint32 bandId;
	std::vector<SEvent> fired;

	CKaiBands bands;
	bands.setCallback(record, &fired);
	bandId = bands.addBand(&band);

	// noon: the meal slot parks the member at the campfire row
	bands.registerNpc(7, bandId, minuteTick(Day, 12 * 60 + 30));
	ASSERT_TRUE(bands.parked(7));
	ASSERT_EQ(bands.phaseOf(7), (uint8)KAI_BAND_SLOT);
	ASSERT_EQ(fired.size(), 1u);
	ASSERT_EQ(fired[0].Phase, (uint8)KAI_BAND_SLOT);
	ASSERT_EQ(fired[0].Index, 0u); // the eat row of the band table
	ASSERT_EQ(bands.pointOf(7), 0u);

	// night: the sleep slot parks too
	fired.clear();
	CKaiBands night;
	night.setCallback(record, &fired);
	night.addBand(&band);
	night.registerNpc(8, bandId, minuteTick(Day, 22 * 60));
	ASSERT_TRUE(night.parked(8));
	ASSERT_EQ(fired.size(), 1u);
	ASSERT_EQ(fired[0].Phase, (uint8)KAI_BAND_SLOT);

	// the meal window ends: the member joins the route at its day's start stop
	fired.clear();
	bands.update(minuteTick(Day, 13 * 60), NULL);
	ASSERT_FALSE(bands.parked(7));
	ASSERT_EQ(countPhase(fired, KAI_BAND_TRAVEL), 1u);
	ASSERT_EQ(bands.walkResumes(), 1u);

	// morning: no slot, the member joins the route instead
	fired.clear();
	bands.registerNpc(9, bandId, minuteTick(Day, 6 * 60));
	ASSERT_FALSE(bands.parked(9));
	ASSERT_EQ(bands.phaseOf(9), (uint8)KAI_BAND_TRAVEL);
	ASSERT_EQ(fired.size(), 1u);
	ASSERT_EQ(fired[0].Phase, (uint8)KAI_BAND_TRAVEL);
}

TEST(KaiBandSlot, MealWindowParksAndEndingResumesTheLeg)
{
	std::string error;
	SKaiBand band = loadBand(error);
	std::vector<SEvent> fired;
	CKaiFreepoints spots = makeSpots();

	CKaiBands bands;
	bands.setCallback(record, &fired);
	const uint32 bandId = bands.addBand(&band);
	const uint64 morning = minuteTick(Day, 6 * 60);

	bands.registerNpc(7, bandId, morning);
	bands.arrive(7, morning, &spots);
	ASSERT_EQ(bands.phaseOf(7), (uint8)KAI_BAND_PAUSE);
	ASSERT_TRUE(spots.isHeldBy(100, 1, 7, morning));

	// 12:00: the meal slot takes over, the stop marker goes into grace
	fired.clear();
	bands.update(minuteTick(Day, 12 * 60), &spots);
	ASSERT_TRUE(bands.parked(7));
	ASSERT_EQ(bands.phaseOf(7), (uint8)KAI_BAND_SLOT);
	ASSERT_EQ(countPhase(fired, KAI_BAND_SLOT), 1u);
	ASSERT_EQ(bands.slotTakeovers(), 1u);
	ASSERT_FALSE(spots.isHeldBy(100, 1, 7, minuteTick(Day, 12 * 60)));

	// inside the window nothing moves
	fired.clear();
	ASSERT_FALSE(bands.update(minuteTick(Day, 12 * 60 + 30), &spots));
	ASSERT_TRUE(bands.parked(7));

	// 13:00: the window ends, the leg the member was on resumes (no rewalk)
	fired.clear();
	bands.update(minuteTick(Day, 13 * 60), &spots);
	ASSERT_FALSE(bands.parked(7));
	ASSERT_EQ(bands.phaseOf(7), (uint8)KAI_BAND_TRAVEL);
	ASSERT_EQ(countPhase(fired, KAI_BAND_TRAVEL), 1u);
	ASSERT_EQ(bands.walkResumes(), 1u);
	ASSERT_EQ(bands.pointOf(7), 0u); // still stop 0; movement layer reports arrive()

	// arrival again pauses; the stop line was already said before the meal
	// slot and the NPC-53 memory suppresses the same line twice in a row
	fired.clear();
	bands.arrive(7, minuteTick(Day, 13 * 60 + 50), &spots);
	ASSERT_EQ(countPhase(fired, KAI_BAND_PAUSE), 1u);
	ASSERT_EQ(countPhase(fired, KAI_BAND_LINE), 0u);
}

TEST(KaiBandSlot, NightSleepSurvivesTheMidnightSplit)
{
	std::string error;
	SKaiBand band = loadBand(error);
	std::vector<SEvent> fired;
	CKaiFreepoints spots = makeSpots();

	CKaiBands bands;
	bands.setCallback(record, &fired);
	const uint32 bandId = bands.addBand(&band);

	bands.registerNpc(7, bandId, minuteTick(Day, 20 * 60));
	bands.arrive(7, minuteTick(Day, 20 * 60), &spots);

	// 21:00 sleep begins
	fired.clear();
	bands.update(minuteTick(Day, 21 * 60), &spots);
	ASSERT_TRUE(bands.parked(7));

	// midnight is a table split, not a wake: the member stays asleep
	fired.clear();
	bands.update(minuteTick(Day + 1, 0), &spots);
	ASSERT_TRUE(bands.parked(7));
	ASSERT_EQ(countPhase(fired, KAI_BAND_TRAVEL), 0u);
	ASSERT_EQ(bands.walkResumes(), 0u);

	// 06:00: sleep ends, the route resumes
	fired.clear();
	bands.update(minuteTick(Day + 1, 6 * 60), &spots);
	ASSERT_FALSE(bands.parked(7));
	ASSERT_EQ(countPhase(fired, KAI_BAND_TRAVEL), 1u);

	// next evening sleeps again
	bands.update(minuteTick(Day + 1, 21 * 60), &spots);
	ASSERT_TRUE(bands.parked(7));
}

TEST(KaiBandRoute, OneLinePerStopAcrossADay)
{
	std::string error;
	SKaiBand band = loadBand(error);
	std::vector<SEvent> fired;
	CKaiFreepoints spots = makeSpots();

	CKaiBands bands;
	bands.setCallback(record, &fired);
	const uint32 bandId = bands.addBand(&band);

	uint64 t = minuteTick(Day, 6 * 60);
	bands.registerNpc(7, bandId, t);

	// walk the whole loop before noon; every arrival says one line
	std::vector<std::string> lines;
	for (int leg = 0; leg < 6; ++leg)
	{
		fired.clear();
		bands.arrive(7, t, &spots);
		for (size_t i = 0; i < fired.size(); ++i)
			if (fired[i].Phase == KAI_BAND_LINE)
				lines.push_back(fired[i].Phrase);
		// dwell 300 ticks ends and the next stop is asked for
		t += 300;
		bands.update(t, &spots);
	}

	// stop 2 carries no phrase, so the loop yields DEPART, HALT, DEPART, ...
	ASSERT_EQ(lines.size(), 4u);
	ASSERT_EQ(lines[0], "NPC_BAND_DEPART");
	ASSERT_EQ(lines[1], "NPC_BAND_HALT");
	ASSERT_EQ(lines[2], "NPC_BAND_DEPART");
	ASSERT_EQ(lines[3], "NPC_BAND_HALT");
	ASSERT_EQ(bands.lineCount(), 4u);

	// the same line is never said twice in a row
	ASSERT_NE(lines[0], lines[1]);
}

TEST(KaiBandRestart, StartStopFollowsTheDayAndIsStable)
{
	std::string error;
	SKaiBand band = loadBand(error);
	std::vector<SEvent> fired;

	CKaiBands bands;
	bands.setCallback(record, &fired);
	const uint32 bandId = bands.addBand(&band);

	const uint64 morning = minuteTick(Day, 6 * 60);
	bands.registerNpc(7, bandId, morning);
	const uint32 stopBefore = bands.pointOf(7);

	// a restart of the same member on the same day lands on the same stop
	CKaiBands after;
	after.setCallback(record, &fired);
	after.addBand(&band);
	after.registerNpc(7, bandId, morning);
	ASSERT_EQ(after.pointOf(7), stopBefore);

	// members of one band spread over the stops, so a restart does not put
	// every member back at the first stop
	std::set<uint32> stops;
	for (uint32 alias = 1; alias <= 40; ++alias)
	{
		after.registerNpc(alias, bandId, morning);
		stops.insert(after.pointOf(alias));
	}
	ASSERT_GT(stops.size(), 1u);
	ASSERT_LE(stops.size(), band.Plan.Points.size());
}

TEST(KaiBandInterrupt, FightReleasesTheStopButASleepingMemberKeepsItsSlot)
{
	std::string error;
	SKaiBand band = loadBand(error);
	std::vector<SEvent> fired;
	CKaiFreepoints spots = makeSpots();

	CKaiBands bands;
	bands.setCallback(record, &fired);
	const uint32 bandId = bands.addBand(&band);

	const uint64 morning = minuteTick(Day, 6 * 60);
	bands.registerNpc(7, bandId, morning);
	bands.arrive(7, morning, &spots);
	ASSERT_TRUE(spots.isHeldBy(100, 1, 7, morning));

	// fight: stop marker released into the retention grace (NPC-66)
	fired.clear();
	bands.interrupt(7, morning + 10, &spots, KAI_FREEPOINT_DEFAULT_GRACE_TICKS);
	ASSERT_EQ(bands.phaseOf(7), (uint8)KAI_BAND_INTERRUPTED);
	ASSERT_EQ(countPhase(fired, KAI_BAND_INTERRUPTED), 1u);
	ASSERT_FALSE(spots.isHeldBy(100, 1, 7, morning + 10));

	// the fight ends: the leg resumes
	fired.clear();
	bands.resume(7, morning + 20);
	ASSERT_EQ(countPhase(fired, KAI_BAND_TRAVEL), 1u);

	// asleep: a fight does not wake the member, and resume does not walk it
	bands.update(minuteTick(Day, 22 * 60), &spots);
	ASSERT_TRUE(bands.parked(7));
	fired.clear();
	bands.interrupt(7, minuteTick(Day, 22 * 60 + 5), &spots);
	ASSERT_EQ(countPhase(fired, KAI_BAND_INTERRUPTED), 0u);
	ASSERT_TRUE(bands.parked(7));
	fired.clear();
	bands.resume(7, minuteTick(Day, 22 * 60 + 10));
	ASSERT_EQ(countPhase(fired, KAI_BAND_TRAVEL), 0u);
}

TEST(KaiBandDespawn, ReleasesAHeldStopIntoTheGrace)
{
	std::string error;
	SKaiBand band = loadBand(error);
	std::vector<SEvent> fired;
	CKaiFreepoints spots = makeSpots();

	CKaiBands bands;
	bands.setCallback(record, &fired);
	const uint32 bandId = bands.addBand(&band);

	const uint64 morning = minuteTick(Day, 6 * 60) + 400;
	bands.registerNpc(8, bandId, morning);
	bands.arrive(8, morning, &spots);
	const uint32 stop = bands.pointOf(8);
	const SKaiPatrolPoint &pt = band.Plan.Points[stop];
	ASSERT_TRUE(spots.isHeldBy(pt.CellId, pt.SpotId, 8, morning));

	bands.unregisterNpc(8, morning + 10, &spots, KAI_FREEPOINT_DEFAULT_GRACE_TICKS);
	ASSERT_FALSE(bands.isRegistered(8));
	ASSERT_FALSE(spots.isHeldBy(pt.CellId, pt.SpotId, 8, morning + 10));
}

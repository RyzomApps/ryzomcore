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

#ifndef KAI_STAT_H
#define KAI_STAT_H

#include "nel/misc/types_nl.h"
#include "nel/misc/variable.h"

/*
 * KAI cost counters (NPC-50)
 * ==========================
 *
 * Work-cost counters for the KAI tick: how many hot-path passes the service
 * ran during the last tick and how long that tick took. Counters are reset in
 * countersBegin() and mirrored into the kai_stat CVars in countersEnd().
 * Both hooks run inside AISStat::countersBegin()/countersEnd(), which
 * CAIS::update() calls once per tick (ai.cpp).
 *
 * A work unit is one pass of a counted hot path: one group update (the legacy
 * AISStat::GrpTotalUpdCtr), one CAIInstance update, one schedule slot-boundary
 * check and one routine transition. The unit weights are fixed here; tuning
 * them is a follow-up once measured tick durations (NPC-56) give a baseline.
 */

// kai_stat CVars, mirror values written by CKaiStat::countersEnd() unless
// noted. LogKaiStatsPeriod is the only runtime-settable one.
extern NLMISC::CVariable<uint32> StatKaiTickDurationMs;      // duration of the last AI tick
extern NLMISC::CVariable<uint32> StatKaiTickDurationTicks;   // same, raw CTime ticks
extern NLMISC::CVariable<uint32> StatKaiInstanceUpdates;     // CAIInstance::update() calls this tick
extern NLMISC::CVariable<uint32> StatKaiRoutineSlotChecks;   // schedule runner wake-up compares
extern NLMISC::CVariable<uint32> StatKaiRoutineTransitions;  // routine slot transitions fired
extern NLMISC::CVariable<uint32> StatKaiPlausibilityMisses;   // routine slot plausibility misses (NPC-103)
extern NLMISC::CVariable<uint32> StatKaiScriptBudgetStops;   // script VM budget aborts (NPC-95)
extern NLMISC::CVariable<uint32> StatKaiRoadRouted;          // road route moves this tick (NPC-126/127)
extern NLMISC::CVariable<uint32> StatKaiRoadNoPath;          // road route fallbacks: no path (NPC-126/127)
extern NLMISC::CVariable<uint32> StatKaiRoadNoZone;          // road route fallbacks: unknown zone (NPC-126/127)
extern NLMISC::CVariable<uint32> StatKaiWorkUnitsPerTick;    // total work units this tick
extern NLMISC::CVariable<float> StatKaiWorkUnitsPerInstance; // work units per CAIInstance update
extern NLMISC::CVariable<uint32> LogKaiStatsPeriod;          // log the stats every N ticks, 0: off

namespace KAI_STAT
{
	class CKaiStat
	{
	public:
		// Tick hooks, called through AISStat::countersBegin()/countersEnd().
		static void countersBegin();
		static void countersEnd();

		// Hot-path increments, see the file comment for what each counts.
		static void instanceUpdated() { ++_InstanceUpdateCtr; }
		static void routineSlotChecked() { ++_RoutineSlotCheckCtr; }
		static void routineTransition() { ++_RoutineTransitionCtr; }
		static void plausibilityMiss() { ++_PlausibilityMissCtr; }
		static void scriptBudgetStop() { ++_ScriptBudgetStopCtr; }
		static void roadRouted() { ++_RoadRoutedCtr; }
		static void roadNoPath() { ++_RoadNoPathCtr; }
		static void roadNoZone() { ++_RoadNoZoneCtr; }

		// Current-tick values, valid between countersBegin() and countersEnd();
		// the mirrored tick duration and work units stay readable afterwards.
		static uint32 instanceUpdates() { return _InstanceUpdateCtr; }
		static uint32 routineSlotChecks() { return _RoutineSlotCheckCtr; }
		static uint32 routineTransitions() { return _RoutineTransitionCtr; }
		static uint32 plausibilityMisses() { return _PlausibilityMissCtr; }
		static uint32 scriptBudgetStops() { return _ScriptBudgetStopCtr; }
		static uint32 roadRoutedCount() { return _RoadRoutedCtr; }
		static uint32 roadNoPathCount() { return _RoadNoPathCtr; }
		static uint32 roadNoZoneCount() { return _RoadNoZoneCtr; }
		static uint32 workUnitsThisTick() { return _WorkUnitsThisTick; }
		static float workUnitsPerInstance() { return _WorkUnitsPerInstance; }
		static uint32 lastTickDurationMs() { return _TickDurationMs; }
		static uint32 lastTickDurationTicks() { return _TickDurationTicks; }

		// Reset all counters (service start and tests).
		static void resetCounters();

	private:
		static sint64 _TickStartTicks;
		static uint32 _TickDurationTicks;
		static uint32 _TickDurationMs;
		static uint32 _InstanceUpdateCtr;
		static uint32 _RoutineSlotCheckCtr;
		static uint32 _RoutineTransitionCtr;
		static uint32 _PlausibilityMissCtr;
		static uint32 _ScriptBudgetStopCtr;
		static uint32 _RoadRoutedCtr;
		static uint32 _RoadNoPathCtr;
		static uint32 _RoadNoZoneCtr;
		static uint32 _WorkUnitsThisTick;
		static float _WorkUnitsPerInstance;
		static uint32 _TickCount; // for LogKaiStatsPeriod
	};
}

#endif // KAI_STAT_H

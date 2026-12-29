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

#include "stdpch.h"
#include "kai_stat.h"
#include "ai_variables.h"

#include "nel/misc/time_nl.h"

using namespace std;
using namespace NLMISC;

// kai_stat CVars
CVariable<uint32> StatKaiTickDurationMs("kai_stat", "StatKaiTickDurationMs", "KAI: duration of the last AI tick, in ms", 0, 0, false);
CVariable<uint32> StatKaiTickDurationTicks("kai_stat", "StatKaiTickDurationTicks", "KAI: duration of the last AI tick, raw performance ticks", 0, 0, false);
CVariable<uint32> StatKaiInstanceUpdates("kai_stat", "StatKaiInstanceUpdates", "KAI: CAIInstance updates run in the last tick", 0, 0, false);
CVariable<uint32> StatKaiRoutineSlotChecks("kai_stat", "StatKaiRoutineSlotChecks", "KAI: schedule runner wake-up compares run in the last tick", 0, 0, false);
CVariable<uint32> StatKaiRoutineTransitions("kai_stat", "StatKaiRoutineTransitions", "KAI: routine slot transitions fired in the last tick", 0, 0, false);
CVariable<uint32> StatKaiPlausibilityMisses("kai_stat", "StatKaiPlausibilityMisses", "KAI: routine slot plausibility misses in the last tick (NPC-103)", 0, 0, false);
CVariable<uint32> StatKaiScriptBudgetStops("kai_stat", "StatKaiScriptBudgetStops", "KAI: script VM budget aborts in the last tick (NPC-95)", 0, 0, false);
CVariable<uint32> StatKaiRoadRouted("kai_stat", "StatKaiRoadRouted", "KAI: road route moves started in the last tick (NPC-126/127)", 0, 0, false);
CVariable<uint32> StatKaiRoadNoPath("kai_stat", "StatKaiRoadNoPath", "KAI: road route fallbacks without path in the last tick (NPC-126/127)", 0, 0, false);
CVariable<uint32> StatKaiRoadNoZone("kai_stat", "StatKaiRoadNoZone", "KAI: road route fallbacks without zone in the last tick (NPC-126/127)", 0, 0, false);
CVariable<uint32> StatKaiWorkUnitsPerTick("kai_stat", "StatKaiWorkUnitsPerTick", "KAI: total work units counted in the last tick", 0, 0, false);
CVariable<float> StatKaiWorkUnitsPerInstance("kai_stat", "StatKaiWorkUnitsPerInstance", "KAI: work units per CAIInstance update in the last tick", 0.f, 0, false);
CVariable<uint32> LogKaiStatsPeriod("kai_stat", "LogKaiStatsPeriod", "KAI: log the cost stats every N ticks. 0: off", 0, 0, true);

// CKaiStat members
namespace KAI_STAT
{

sint64 CKaiStat::_TickStartTicks = 0;
uint32 CKaiStat::_TickDurationTicks = 0;
uint32 CKaiStat::_TickDurationMs = 0;
uint32 CKaiStat::_InstanceUpdateCtr = 0;
uint32 CKaiStat::_RoutineSlotCheckCtr = 0;
uint32 CKaiStat::_RoutineTransitionCtr = 0;
uint32 CKaiStat::_PlausibilityMissCtr = 0;
uint32 CKaiStat::_ScriptBudgetStopCtr = 0;
uint32 CKaiStat::_RoadRoutedCtr = 0;
uint32 CKaiStat::_RoadNoPathCtr = 0;
uint32 CKaiStat::_RoadNoZoneCtr = 0;
uint32 CKaiStat::_WorkUnitsThisTick = 0;
float CKaiStat::_WorkUnitsPerInstance = 0.f;
uint32 CKaiStat::_TickCount = 0;

void CKaiStat::resetCounters()
{
	_TickStartTicks = 0;
	_TickDurationTicks = 0;
	_TickDurationMs = 0;
	_InstanceUpdateCtr = 0;
	_RoutineSlotCheckCtr = 0;
	_RoutineTransitionCtr = 0;
	_PlausibilityMissCtr = 0;
	_ScriptBudgetStopCtr = 0;
	_RoadRoutedCtr = 0;
	_RoadNoPathCtr = 0;
	_RoadNoZoneCtr = 0;
	_WorkUnitsThisTick = 0;
	_WorkUnitsPerInstance = 0.f;
	_TickCount = 0;
}

void CKaiStat::countersBegin()
{
	_InstanceUpdateCtr = 0;
	_RoutineSlotCheckCtr = 0;
	_RoutineTransitionCtr = 0;
	_PlausibilityMissCtr = 0;
	_ScriptBudgetStopCtr = 0;
	_RoadRoutedCtr = 0;
	_RoadNoPathCtr = 0;
	_RoadNoZoneCtr = 0;
	_WorkUnitsThisTick = 0;
	_WorkUnitsPerInstance = 0.f;
	_TickStartTicks = CTime::getPerformanceTime();
}

void CKaiStat::countersEnd()
{
	// Work units: counted hot paths of this tick, 1 unit per pass.
	_WorkUnitsThisTick = AISStat::GrpTotalUpdCtr + _InstanceUpdateCtr + _RoutineTransitionCtr;
	_WorkUnitsPerInstance = _InstanceUpdateCtr != 0
		? (float)_WorkUnitsThisTick / (float)_InstanceUpdateCtr
		: 0.f;

	_TickDurationTicks = (uint32)(CTime::getPerformanceTime() - _TickStartTicks);
	_TickDurationMs = (uint32)(CTime::ticksToSecond((sint64)_TickDurationTicks) * 1000.0 + 0.5);

	StatKaiTickDurationMs = _TickDurationMs;
	StatKaiTickDurationTicks = _TickDurationTicks;
	StatKaiInstanceUpdates = _InstanceUpdateCtr;
	StatKaiRoutineSlotChecks = _RoutineSlotCheckCtr;
	StatKaiRoutineTransitions = _RoutineTransitionCtr;
	StatKaiPlausibilityMisses = _PlausibilityMissCtr;
	StatKaiScriptBudgetStops = _ScriptBudgetStopCtr;
	StatKaiRoadRouted = _RoadRoutedCtr;
	StatKaiRoadNoPath = _RoadNoPathCtr;
	StatKaiRoadNoZone = _RoadNoZoneCtr;
	StatKaiWorkUnitsPerTick = _WorkUnitsThisTick;
	StatKaiWorkUnitsPerInstance = _WorkUnitsPerInstance;

	++_TickCount;
	const uint32 period = LogKaiStatsPeriod.get();
	if (period != 0 && _TickCount % period == 0)
	{
		nlinfo("KAI cost stats: tick %u ms, work units %u (%.2f per instance), "
			"instance updates %u, routine slot checks %u, routine transitions %u, "
			"plausibility misses %u, script budget stops %u, group updates %u, "
			"road routed %u, road no path %u, road no zone %u",
			_TickDurationMs, _WorkUnitsThisTick, _WorkUnitsPerInstance,
			_InstanceUpdateCtr, _RoutineSlotCheckCtr, _RoutineTransitionCtr,
			_PlausibilityMissCtr, _ScriptBudgetStopCtr, AISStat::GrpTotalUpdCtr,
			_RoadRoutedCtr, _RoadNoPathCtr, _RoadNoZoneCtr);
	}
}

} // namespace KAI_STAT

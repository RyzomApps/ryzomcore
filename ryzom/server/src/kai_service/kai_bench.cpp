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
#include "kai_budget.h"
#include "kai_freepoint.h"
#include "kai_lod.h"
#include "kai_roads.h"
#include "kai_schedule.h"

#include "nel/misc/time_nl.h"

#include <cstdio>
#include <cstring>
#include <gtest/gtest.h>

using namespace std;
using namespace NLMISC;

/*
 * KAI performance harness (NPC-56)
 * ================================
 *
 * A headless tick loop over a fixed benchmark scene: no network, no sheets, no
 * EGS. It parses 10 schedule tables, registers 1000 group aliases on them (100
 * per table) and steps one full Ryzom day of KAI ticks (43200 update calls),
 * driving on every transition what a real transition drives: slot resolution
 * and variant pick (kai_schedule), freepoint claim (kai_freepoint) and one
 * entry in the tick budget queue (kai_budget).
 *
 * It prints ms/tick, ticks/s, the work counters and memory, so every step of
 * `08 Optimisations.md` can be measured before and after with one command:
 *
 *   cmake --build build/ryzom --config Release --target ryzom_kai_bench
 *   build/ryzom/ryzom/Server/Release/ryzom_kai_bench.exe
 *
 *   ctest --test-dir build/ryzom -C Release -R ryzom_kai_bench --output-on-failure
 *
 * NPC-105 adds the LOD scene: the same 1000 groups split 200 Close / 400
 * Middle / 400 Far (in vision, district occupied but out of vision, district
 * empty). The tier classification pass is timed per tier, and the report
 * prints ms/tick and state bytes per tier. A vision-edge flap run toggles
 * groups between visible and not visible every tick: the hysteresis of
 * `kai_lod` must hold them at their tier (zero tier changes, zero switch
 * entries), and a consistent drop after the flap must switch each exactly
 * once - the switch cost is paid once, not per edge oscillation.
 *
 * The scene is fixed and every input of it is a pure function of (alias, Ryzom
 * day), so the work counters of a run are exactly reproducible and the gtest
 * cases assert them. The timing cases are deliberately loose guards: they fail
 * on a tick that became expensive, not on a slow machine.
 *
 * Timing runs on CTime::getPerformanceTime, the same clock the budget queue measures
 * with. Memory is the process RSS where the platform reports it (Linux, where
 * the shard runs); elsewhere the accounted bytes of the scene containers stand
 * in, and the report says which of the two it printed.
 */

namespace KAI_BENCH
{

	// One KAI tick is 1/30 of a Ryzom minute. The harness steps the KAI clock
	// directly: a headless run has no game cycle and no net cycle.
	const uint32 KAI_BENCH_DAY_IN_TICKS = KAI_SCHEDULE::KAI_DAY_IN_TICKS;

	// Lease and grace of a bench spot, one KAI minute each: short enough that
	// the spot of a group is free again at its next boundary.
	const uint32 KAI_BENCH_LEASE_TICKS = 30;
	const uint32 KAI_BENCH_GRACE_TICKS = 30;

	// Budget task id of the bench: the follow-up work of a slot transition.
	const TKaiBudgetTask KAI_BENCH_TASK_REPLAN = 1;

	// Estimated size of one freepoint spot (id, owner, expiry, grace), for the
	// accounted-bytes fallback.
	const uint64 KAI_BENCH_SPOT_BYTES = 16ull;

	// Estimated size of one `CKaiLod` state entry (alias key, tier, candidate,
	// stamp) plus map node overhead, for the per-tier memory report.
	const uint64 KAI_BENCH_LOD_STATE_BYTES = 52ull;

	// The fixed benchmark scene. Groups are spread evenly over the tables and
	// all tables have the same slot times (only their waypoint and zone names
	// differ): that is the worst case for a stagger window, because every group
	// of every table shares the same boundaries.
	struct SKaiBenchScene
	{
		uint32 Groups;        // group aliases, 1..Groups
		uint32 Tables;        // schedule tables
		uint32 SlotsPerTable; // routine slots per table, equal length, full day
		uint16 JitterMinutes; // NPC-46 boundary jitter, 0 = plain boundaries
		uint16 StaggerTicks;  // NPC-52 stagger span in ticks, 0 = off
		uint32 SpotsPerCell;  // freepoint spots in a table cell

		// NPC-105 LOD split, 0 = LOD off (the legacy scene). Close groups are
		// reported visible every tick, Middle groups out of vision in an
		// occupied district, Far groups out of vision in an empty district.
		// Their sum must be Groups.
		uint32 LodClose;
		uint32 LodMiddle;
		uint32 LodFar;

		SKaiBenchScene()
		: Groups(1000), Tables(10), SlotsPerTable(6), JitterMinutes(0), StaggerTicks(32), SpotsPerCell(100),
			LodClose(0), LodMiddle(0), LodFar(0)
		{
		}
	};

	// The NPC-105 scene: the fixed 1000-group day split 200 Close / 400 Middle
	// / 400 Far.
	SKaiBenchScene lodScene()
	{
		SKaiBenchScene scene;
		scene.LodClose = 200;
		scene.LodMiddle = 400;
		scene.LodFar = 400;
		return scene;
	}

	// Numbers of one measured run: counters exact, timings wall clock.
	struct SKaiBenchReport
	{
		// scene
		uint32 Groups;
		uint32 Tables;
		uint32 SlotsPerTable;
		uint32 RowsPerTable;   // rows of one table, variant rows included
		uint32 ScheduleRows;   // rows of all tables
		uint32 ScheduleSlots;  // compiled slots of all tables
		uint32 Spots;          // freepoint spots of all cells
		uint16 JitterMinutes;
		uint16 StaggerTicks;

		// setup
		double ParseMsPerTable;
		double RegisterMsPer1000;

		// run
		uint32 Ticks;
		uint64 Transitions;
		uint64 ActiveTicks;             // ticks that fired at least one transition
		uint64 PeakTransitionsPerTick;
		uint64 RowPicks;
		uint64 Claims;                  // claims that took a free spot
		uint64 SpotRenewals;            // claims of a spot the group already held
		uint64 ClaimFailures;
		uint64 BudgetEnqueued;
		uint64 BudgetDrained;
		uint64 BudgetProcessed;
		uint64 BudgetDropped;
		uint64 PeakBudgetPending;

		// tick time
		double RunMs;
		double MsPerTick;
		double TicksPerSecond;
		double PeakTickUs;
		double UsPerTransition;

		// LOD (NPC-105): 0 groups = the scene ran without the LOD pass.
		uint32 LodGroups;
		uint32 LodSplit[3];       // scene split: close, middle, far
		uint64 LodUpdates;        // tier classifications this run
		uint64 LodTierChanges;    // tier switches actually done
		uint64 LodSwitchEntries;  // budget entries KAI_LOD_TASK_CHANGE drained
		double LodMsPerTick[3];   // classification pass per tier
		uint32 LodTierCount[3];   // final groups per tier
		uint64 LodStateBytes[3];  // accounted state bytes per tier

		// NPC-127 road routing: path find cost for 100 groups at a slot
		// boundary (Dijkstra over a town-like zone graph; the live graph
		// needs a shard).
		uint32 RoadGroups;
		double RoadMsPerBoundaryAvg;
		double RoadMsPerBoundaryWorst;

		// memory
		uint64 ProcessRssBytes;  // 0 when the platform does not report it
		uint64 ScheduleBytes;
		uint64 BudgetPoolBytes;
		uint64 SceneBytes;       // accounted bytes of the scene containers
	};

	// Process resident memory in bytes, 0 when the platform has no cheap way of
	// reporting it. NeL has no memory-stat helper, so this reads the Linux
	// procfs value directly; the bench then falls back to the accounted bytes.
	uint64 kaiProcessMemoryBytes()
	{
#if defined(NL_OS_LINUX)
		FILE *file = fopen("/proc/self/status", "rb");
		if (!file)
			return 0;
		uint64 kb = 0;
		char line[256];
		while (fgets(line, sizeof(line), file))
		{
			if (strncmp(line, "VmRSS:", 6) == 0)
			{
				if (sscanf(line + 6, " %llu", &kb) != 1)
					kb = 0;
				break;
			}
		}
		fclose(file);
		return kb * 1024ull;
#else
		return 0;
#endif
	}

	// A handler that burns a fixed wall time per entry, so a budget case
	// measures the drain limit instead of an empty handler.
	class CKaiBenchBurnHandler : public IKaiBudgetHandler
	{
	public:
		explicit CKaiBenchBurnHandler(uint32 burnMicroseconds)
		: _BurnMicroseconds(burnMicroseconds)
		{
		}

		virtual bool processEntry(const TKaiBudgetEntry &)
		{
			const sint64 begin = CTime::getPerformanceTime();
			for (;;)
			{
				const double us = CTime::ticksToSecond(CTime::getPerformanceTime() - begin) * 1000000.0;
				if (us >= (double)_BurnMicroseconds)
					break;
			}
			return true;
		}

	private:
		uint32 _BurnMicroseconds;
	};

	// Builds the scene, steps it, and counts what a transition costs.
	class CKaiBench : public IKaiBudgetHandler
	{
	public:
		CKaiBench()
		: _Tick(0), _TickTransitions(0), _LodUpdates(0), _LodSwitchEntries(0)
		{
			for (uint32 i = 0; i < 3; ++i)
				_LodMs[i] = 0.0;
		}

		// Tables, freepoint cells and registrations, all at Ryzom tick 0.
		// False with `error` set when a table does not parse.
		bool buildScene(const SKaiBenchScene &scene, string &error)
		{
			clearScene();
			if (scene.Groups == 0 || scene.Tables == 0 || scene.Tables > scene.Groups || scene.SlotsPerTable == 0 || scene.SpotsPerCell == 0)
			{
				error = "bench scene: Groups, Tables, SlotsPerTable and SpotsPerCell must be > 0, Tables <= Groups";
				return false;
			}
			const uint32 slots = scene.SlotsPerTable;
			const uint32 slotMinutes = KAI_SCHEDULE::KAI_MINUTES_PER_DAY / slots;
			if (slotMinutes * slots != KAI_SCHEDULE::KAI_MINUTES_PER_DAY)
			{
				error = "bench scene: SlotsPerTable must divide a Ryzom day";
				return false;
			}
			const uint32 perTable = scene.Groups / scene.Tables;
			if (perTable == 0)
			{
				error = "bench scene: every table needs at least one group";
				return false;
			}
			if (scene.LodClose + scene.LodMiddle + scene.LodFar != scene.Groups)
			{
				error = "bench scene: LodClose + LodMiddle + LodFar must be Groups";
				return false;
			}

			// tables
			_Tables.resize(scene.Tables);
			double parseMs = 0.0;
			for (uint32 t = 0; t < scene.Tables; ++t)
			{
				const sint64 begin = CTime::getPerformanceTime();
				if (!KAI_SCHEDULE::parseTable(tableText(t, slots, slotMinutes), "kai_bench_table", _Tables[t], error))
					return false;
				parseMs += CTime::ticksToSecond(CTime::getPerformanceTime() - begin) * 1000.0;
			}

			// freepoints: one cell per table, SpotsPerCell spots in it
			for (uint32 t = 0; t < scene.Tables; ++t)
			{
				for (uint32 s = 1; s <= scene.SpotsPerCell; ++s)
					_Spots.addSpot(t + 1, s);
			}

			// budget queue: one pool, sized for the scene
			uint32 pool = scene.Groups;
			if (pool < 1024)
				pool = 1024;
			_Budget.init(pool);

			// LOD (NPC-105): every group is classified once per tick; tier
			// transitions land in the same budget queue as slot transitions.
			_Lod.attachQueue(&_Budget);

			// registrations
			_GroupTable.resize(scene.Groups + 1);
			_GroupSpot.resize(scene.Groups + 1);
			const sint64 begin = CTime::getPerformanceTime();
			for (uint32 alias = 1; alias <= scene.Groups; ++alias)
			{
				uint32 t = (alias - 1) / perTable;
				if (t >= scene.Tables)
					t = scene.Tables - 1; // the last table takes the remainder
				_GroupTable[alias] = t;
				_GroupSpot[alias] = ((alias - 1) % scene.SpotsPerCell) + 1;
				_Runner.registerNpc(alias, &_Tables[t], 0, scene.JitterMinutes, scene.StaggerTicks);
			}
			const double registerMs = CTime::ticksToSecond(CTime::getPerformanceTime() - begin) * 1000.0;

			// scene numbers
			_Scene = scene;
			Report = SKaiBenchReport();
			Report.Groups = scene.Groups;
			Report.Tables = scene.Tables;
			Report.SlotsPerTable = scene.SlotsPerTable;
			Report.RowsPerTable = (uint32)_Tables[0].rowCount();
			Report.ScheduleRows = 0;
			Report.ScheduleSlots = 0;
			for (uint32 t = 0; t < scene.Tables; ++t)
			{
				Report.ScheduleRows += (uint32)_Tables[t].rowCount();
				Report.ScheduleSlots += (uint32)_Tables[t].slotCount();
			}
			Report.JitterMinutes = scene.JitterMinutes;
			Report.StaggerTicks = scene.StaggerTicks;
			Report.Spots = (uint32)scene.Tables * scene.SpotsPerCell;
			Report.ParseMsPerTable = parseMs / (double)scene.Tables;
			Report.RegisterMsPer1000 = registerMs * 1000.0 / (double)scene.Groups;
			Report.ScheduleBytes = scheduleBytes();
			Report.BudgetPoolBytes = (uint64)pool * sizeof(TKaiBudgetEntry);
			Report.SceneBytes = Report.ScheduleBytes + Report.BudgetPoolBytes
				+ (uint64)Report.Spots * KAI_BENCH_SPOT_BYTES;
			Report.LodGroups = scene.LodClose + scene.LodMiddle + scene.LodFar;
			Report.LodSplit[0] = scene.LodClose;
			Report.LodSplit[1] = scene.LodMiddle;
			Report.LodSplit[2] = scene.LodFar;
			return true;
		}

		void clearScene()
		{
			_Runner = KAI_SCHEDULE::CKaiScheduleRunner();
			_Tables.clear();
			_GroupTable.clear();
			_GroupSpot.clear();
			_Spots = KAI_FREEPOINT::CKaiFreepoints();
			_Budget.init(1024);
			_Budget.clearAll();
			_Lod.clearAll();
			_Lod.attachQueue(&_Budget);
			for (uint32 i = 0; i < 3; ++i)
				_LodMs[i] = 0.0;
			_LodUpdates = 0;
			Report = SKaiBenchReport();
			_Scene = SKaiBenchScene();
			_Scene.Groups = 0;
			_Tick = 0;
			_TickTransitions = 0;
		}

		// Step `ticks` KAI ticks from the current clock: one schedule update
		// and one budget drain per tick, as in the tick of the service.
		bool runTicks(uint32 ticks)
		{
			if (_Scene.Groups == 0 || ticks == 0)
				return false;

			const uint64 start = _Tick;
			Report.Ticks = ticks;
			Report.Transitions = 0;
			Report.ActiveTicks = 0;
			Report.PeakTransitionsPerTick = 0;
			Report.RowPicks = 0;
			Report.Claims = 0;
			Report.SpotRenewals = 0;
			Report.ClaimFailures = 0;
			Report.PeakBudgetPending = 0;
			Report.PeakTickUs = 0.0;
			_Lod.clearAll(); // fresh spawn classifications each run
			_LodSwitchEntries = 0;
			_LodUpdates = 0;
			for (uint32 i = 0; i < 3; ++i)
				_LodMs[i] = 0.0;

			const sint64 begin = CTime::getPerformanceTime();
			for (uint32 i = 1; i <= ticks; ++i)
			{
				_Tick = start + i;
				_TickTransitions = 0;
				const sint64 tickBegin = CTime::getPerformanceTime();
				_Runner.update(_Tick, &CKaiBench::onTransition, this);
				_Budget.runBudget(0, *this); // 0 = KaiBudgetMicroseconds
				if (Report.LodGroups != 0)
					updateLod(_Tick);
				const double tickUs = CTime::ticksToSecond(CTime::getPerformanceTime() - tickBegin) * 1000000.0;
				if (_TickTransitions > 0)
					++Report.ActiveTicks;
				if (_TickTransitions > Report.PeakTransitionsPerTick)
					Report.PeakTransitionsPerTick = _TickTransitions;
				if (tickUs > Report.PeakTickUs)
					Report.PeakTickUs = tickUs;
				if (_Budget.pending() > Report.PeakBudgetPending)
					Report.PeakBudgetPending = _Budget.pending();
			}
			const double runMs = CTime::ticksToSecond(CTime::getPerformanceTime() - begin) * 1000.0;

			Report.RunMs = runMs;
			Report.MsPerTick = runMs / (double)ticks;
			Report.TicksPerSecond = (double)ticks * 1000.0 / runMs;
			Report.UsPerTransition = Report.Transitions ? (runMs * 1000.0 / (double)Report.Transitions) : 0.0;
			Report.BudgetEnqueued = _Budget.enqueued();
			Report.BudgetDrained = _Budget.drained();
			Report.BudgetProcessed = _Budget.processed();
			Report.BudgetDropped = _Budget.dropped();
			Report.ProcessRssBytes = kaiProcessMemoryBytes();
			if (Report.LodGroups != 0)
				fillLodReport(ticks);
			return true;
		}

		// IKaiBudgetHandler: the bench tick drains its own entries and does no
		// work in them, so the tick time stays the cost of the mechanics.
		// NPC-105: LOD tier changes are counted, they are the switch cost.
		virtual bool processEntry(const TKaiBudgetEntry &entry)
		{
			if (entry.Task == KAI_LOD::KAI_LOD_TASK_CHANGE)
				++_LodSwitchEntries;
			return true;
		}

		// NPC-105 vision-edge run: the first `edgeGroups` aliases are toggled or
		// held at the vision edge every tick (the rest follow the scene split),
		// no schedule update: the tick time is pure LOD classification plus the
		// switch entries the hysteresis lets through.
		enum EEdgeMode
		{
			EdgeToggle,   // visible on odd ticks, out of vision on even ticks
			EdgeHoldFar,  // consistently out of vision (occupied district)
			EdgeHoldVisible, // consistently visible
		};

		bool runEdgeTicks(uint32 ticks, uint32 edgeGroups, EEdgeMode mode)
		{
			if (Report.LodGroups == 0 || ticks == 0 || edgeGroups > _Scene.LodClose)
				return false;

			_LodSwitchEntries = 0;
			_LodUpdates = 0;
			for (uint32 i = 0; i < 3; ++i)
				_LodMs[i] = 0.0;
			Report.Transitions = 0;
			Report.ActiveTicks = 0;

			const uint32 close = _Scene.LodClose;
			const uint32 middle = _Scene.LodMiddle;
			const uint32 farCount = _Scene.LodFar;
			const uint64 start = _Tick;
			const sint64 begin = CTime::getPerformanceTime();
			for (uint32 i = 1; i <= ticks; ++i)
			{
				_Tick = start + i;

				const sint64 t0 = CTime::getPerformanceTime();
				for (uint32 alias = 1; alias <= edgeGroups; ++alias)
				{
					CKaiUpdateClass::EClass cls = CKaiUpdateClass::Visible;
					if (mode == EdgeHoldFar)
						cls = CKaiUpdateClass::Far;
					else if (mode == EdgeToggle)
						cls = (i % 2 == 1) ? CKaiUpdateClass::Visible : CKaiUpdateClass::Far;
					_Lod.update(alias, cls, true, _Tick);
				}
				for (uint32 alias = edgeGroups + 1; alias <= close; ++alias)
					_Lod.update(alias, CKaiUpdateClass::Visible, true, _Tick);
				const sint64 t1 = CTime::getPerformanceTime();
				for (uint32 alias = close + 1; alias <= close + middle; ++alias)
					_Lod.update(alias, CKaiUpdateClass::Far, true, _Tick);
				const sint64 t2 = CTime::getPerformanceTime();
				for (uint32 alias = close + middle + 1; alias <= close + middle + farCount; ++alias)
					_Lod.update(alias, CKaiUpdateClass::Far, false, _Tick);
				const sint64 t3 = CTime::getPerformanceTime();
				_LodMs[0] += CTime::ticksToSecond(t1 - t0) * 1000.0;
				_LodMs[1] += CTime::ticksToSecond(t2 - t1) * 1000.0;
				_LodMs[2] += CTime::ticksToSecond(t3 - t2) * 1000.0;
				_LodUpdates += close + middle + farCount;

				_Budget.runBudget(0, *this);
			}
			const double runMs = CTime::ticksToSecond(CTime::getPerformanceTime() - begin) * 1000.0;
			Report.RunMs = runMs;
			Report.MsPerTick = runMs / (double)ticks;
			Report.TicksPerSecond = (double)ticks * 1000.0 / runMs;
			Report.Ticks = ticks;
			if (Report.ProcessRssBytes == 0)
				Report.ProcessRssBytes = kaiProcessMemoryBytes();
			fillLodReport(ticks);
			measureRoadPathFind();
			return true;
		}

		void printReport(FILE *out) const
		{
			fprintf(out, "KAI bench scene: groups=%u tables=%u slotsPerTable=%u rowsPerTable=%u "
				"scheduleRows=%u scheduleSlots=%u spots=%u jitter=%u stagger=%u\n",
				Report.Groups, Report.Tables, Report.SlotsPerTable, Report.RowsPerTable,
				Report.ScheduleRows, Report.ScheduleSlots, Report.Spots,
				(unsigned)Report.JitterMinutes, (unsigned)Report.StaggerTicks);
			fprintf(out, "setup: parseMsPerTable=%.3f registerMsPer1000Groups=%.3f\n",
				Report.ParseMsPerTable, Report.RegisterMsPer1000);
			fprintf(out, "run: ticks=%u transitions=%llu activeTicks=%llu peakTransitionsPerTick=%llu\n",
				Report.Ticks, (unsigned long long)Report.Transitions,
				(unsigned long long)Report.ActiveTicks, (unsigned long long)Report.PeakTransitionsPerTick);
			fprintf(out, "tick: msPerTick=%.4f ticksPerSecond=%.0f peakTickUs=%.1f usPerTransition=%.2f\n",
				Report.MsPerTick, Report.TicksPerSecond, Report.PeakTickUs, Report.UsPerTransition);
			fprintf(out, "work: rowPicks=%llu claims=%llu spotRenewals=%llu claimFailures=%llu\n",
				(unsigned long long)Report.RowPicks, (unsigned long long)Report.Claims,
				(unsigned long long)Report.SpotRenewals, (unsigned long long)Report.ClaimFailures);
			fprintf(out, "budget: enqueued=%llu drained=%llu processed=%llu dropped=%llu peakPending=%llu\n",
				(unsigned long long)Report.BudgetEnqueued, (unsigned long long)Report.BudgetDrained,
				(unsigned long long)Report.BudgetProcessed, (unsigned long long)Report.BudgetDropped,
				(unsigned long long)Report.PeakBudgetPending);
			fprintf(out, "roads: groups=%u avgMsPerBoundary=%.6f worstMsPerBoundary=%.6f\n",
				Report.RoadGroups, Report.RoadMsPerBoundaryAvg, Report.RoadMsPerBoundaryWorst);
			if (Report.LodGroups != 0)
			{
				fprintf(out, "lod: groups=%u split close=%u middle=%u far=%u updates=%llu tierChanges=%llu switchEntries=%llu\n",
					Report.LodGroups, Report.LodSplit[0], Report.LodSplit[1], Report.LodSplit[2],
					(unsigned long long)Report.LodUpdates, (unsigned long long)Report.LodTierChanges,
					(unsigned long long)Report.LodSwitchEntries);
				fprintf(out, "lod tick: msPerTick close=%.4f middle=%.4f far=%.4f\n",
					Report.LodMsPerTick[0], Report.LodMsPerTick[1], Report.LodMsPerTick[2]);
				fprintf(out, "lod memory: stateKBPerTier close=%llu middle=%llu far=%llu "
					"(per tier accounted; rss is the process value below)\n",
					(unsigned long long)(Report.LodStateBytes[0] / 1024ull),
					(unsigned long long)(Report.LodStateBytes[1] / 1024ull),
					(unsigned long long)(Report.LodStateBytes[2] / 1024ull));
				fprintf(out, "lod final: close=%u middle=%u far=%u\n",
					Report.LodTierCount[0], Report.LodTierCount[1], Report.LodTierCount[2]);
			}
			if (Report.ProcessRssBytes != 0)
				fprintf(out, "memory: rss=%llu KB accounted=%llu KB (schedule=%llu budgetPool=%llu)\n",
					(unsigned long long)(Report.ProcessRssBytes / 1024ull),
					(unsigned long long)(Report.SceneBytes / 1024ull),
					(unsigned long long)(Report.ScheduleBytes / 1024ull),
					(unsigned long long)(Report.BudgetPoolBytes / 1024ull));
			else
				fprintf(out, "memory: rss not reported on this platform, accounted=%llu KB "
					"(schedule=%llu budgetPool=%llu)\n",
					(unsigned long long)(Report.SceneBytes / 1024ull),
					(unsigned long long)(Report.ScheduleBytes / 1024ull),
					(unsigned long long)(Report.BudgetPoolBytes / 1024ull));
		}

		SKaiBenchReport Report;

	private:
		// One table of the scene: `slots` slots of equal length covering the
		// whole day, day mask any. The second slot carries two weighted
		// variants, so a pick walks a candidate array like a real table does.
		static string tableText(uint32 tableIndex, uint32 slots, uint32 slotMinutes)
		{
			static const char *const activities[] = { "sleep", "work", "eat", "wander", "chat" };
			const uint32 activityCount = (uint32)(sizeof(activities) / sizeof(activities[0]));
			string text = "# kai_bench fixed table\n";
			char line[256];
			for (uint32 s = 0; s < slots; ++s)
			{
				const uint32 from = s * slotMinutes;
				uint32 to = (s + 1) * slotMinutes;
				if (s + 1 == slots)
					to = KAI_SCHEDULE::KAI_MINUTES_PER_DAY; // 24:00 is only valid as 'to'
				const uint32 fromHour = from / 60, fromMinute = from % 60;
				const uint32 toHour = to / 60, toMinute = to % 60;
				if (s == 1)
				{
					snprintf(line, sizeof(line), "%02u:%02u;%02u:%02u;work;wp_post_%u;zone_%u;variant=0;weight=5\n",
						fromHour, fromMinute, toHour, toMinute, tableIndex, tableIndex);
					text += line;
					snprintf(line, sizeof(line), "%02u:%02u;%02u:%02u;chat;wp_well_%u;zone_%u;variant=1;weight=3\n",
						fromHour, fromMinute, toHour, toMinute, tableIndex, tableIndex);
					text += line;
				}
				else
				{
					snprintf(line, sizeof(line), "%02u:%02u;%02u:%02u;%s;wp_%s_%u;zone_%u\n",
						fromHour, fromMinute, toHour, toMinute, activities[s % activityCount],
						(s == 0) ? "bed" : "post", tableIndex, tableIndex);
					text += line;
				}
			}
			return text;
		}

		// The cost of one slot boundary on one KAI group. NPC-112: the runner
		// passes the boundary tick, and the boundary tick is the timing basis,
		// as in CAIInstance::onKaiScheduleTransition.
		static void onTransition(void *context, uint32 alias, uint16 minuteOfDay, uint64 boundaryTick)
		{
			CKaiBench &bench = *static_cast<CKaiBench *>(context);
			++bench.Report.Transitions;
			++bench._TickTransitions;

			const uint32 tableIndex = bench._GroupTable[alias];
			const KAI_SCHEDULE::SKaiSchedule &table = bench._Tables[tableIndex];
			const uint64 tick = boundaryTick;
			const uint32 ryzomDay = KAI_SCHEDULE::ryzomDayOfTick(tick);
			const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(ryzomDay);

			// the routine of the new slot, and the variant this group runs in it
			size_t rowIndex = 0;
			if (KAI_SCHEDULE::findSlotRow(table, minuteOfDay, dayType, rowIndex))
			{
				const KAI_SCHEDULE::SKaiSlotRow &row = table.Rows[rowIndex];
				size_t picked = 0;
				if (KAI_SCHEDULE::pickSlotVariant(table, alias, ryzomDay, row.From, row.To, dayType, picked))
					++bench.Report.RowPicks;
			}

			// its spot for the new routine
			const KAI_FREEPOINT::EKaiClaimResult claim = bench._Spots.claim(tableIndex + 1, bench._GroupSpot[alias],
				alias, tick, KAI_BENCH_LEASE_TICKS, KAI_BENCH_GRACE_TICKS);
			if (claim == KAI_FREEPOINT::KAI_CLAIM_OK)
				++bench.Report.Claims;
			else if (claim == KAI_FREEPOINT::KAI_CLAIM_RENEWED)
				++bench.Report.SpotRenewals;
			else
				++bench.Report.ClaimFailures;

			// and the work that follows the transition, queued instead of done
			bench._Budget.enqueue(alias, KAI_BENCH_TASK_REPLAN, (uint32)minuteOfDay, (uint32)rowIndex);
		}

		// Bytes of the scene tables, read from the container capacities.
		uint64 scheduleBytes() const
		{
			uint64 bytes = 0;
			for (size_t t = 0; t < _Tables.size(); ++t)
			{
				const KAI_SCHEDULE::SKaiSchedule &table = _Tables[t];
				bytes += (uint64)table.Rows.capacity() * sizeof(KAI_SCHEDULE::SKaiSlotRow);
				bytes += (uint64)table.SlotRows.capacity() * sizeof(KAI_SCHEDULE::SKaiCompiledRow);
				bytes += (uint64)table.Slots.capacity() * sizeof(KAI_SCHEDULE::SKaiCompiledSlot);
				bytes += (uint64)table.Boundaries.capacity() * sizeof(uint16);
				for (size_t i = 0; i < table.Waypoints.size(); ++i)
					bytes += sizeof(string) + (uint64)table.Waypoints[i].capacity();
				for (size_t i = 0; i < table.Zones.size(); ++i)
					bytes += sizeof(string) + (uint64)table.Zones[i].capacity();
			}
			return bytes;
		}

		// NPC-105: the tier classification pass of one tick, timed per tier.
		// Close groups report visible, Middle out of vision in an occupied
		// district, Far out of vision in an empty district.
		void updateLod(uint64 tick)
		{
			const uint32 close = _Scene.LodClose;
			const uint32 middle = _Scene.LodMiddle;
			const uint32 farCount = _Scene.LodFar;

			const sint64 t0 = CTime::getPerformanceTime();
			for (uint32 alias = 1; alias <= close; ++alias)
				_Lod.update(alias, CKaiUpdateClass::Visible, true, tick);
			const sint64 t1 = CTime::getPerformanceTime();
			for (uint32 alias = close + 1; alias <= close + middle; ++alias)
				_Lod.update(alias, CKaiUpdateClass::Far, true, tick);
			const sint64 t2 = CTime::getPerformanceTime();
			for (uint32 alias = close + middle + 1; alias <= close + middle + farCount; ++alias)
				_Lod.update(alias, CKaiUpdateClass::Far, false, tick);
			const sint64 t3 = CTime::getPerformanceTime();

			_LodMs[0] += CTime::ticksToSecond(t1 - t0) * 1000.0;
			_LodMs[1] += CTime::ticksToSecond(t2 - t1) * 1000.0;
			_LodMs[2] += CTime::ticksToSecond(t3 - t2) * 1000.0;
			_LodUpdates += close + middle + farCount;
		}

		// NPC-127: path find cost of 100 groups at one slot boundary. The
		// engine path find runs on the live zone graph and is not available in
		// this headless scene; this builds a town-like 8x8 zone graph with
		// length x difficulty road costs and runs one Dijkstra per group per
		// boundary over it (the same zone expansion CContinent::pathFind runs
		// when a routine slot starts). Reported: ms per boundary, worst and
		// average over the measured boundaries.
		void measureRoadPathFind()
		{
			const uint32 side = 8;
			const uint32 zoneCount = side * side;
			vector<KAI_ROADS::SWeightedRoad> roads;
			for (uint32 y = 0; y < side; ++y)
			{
				for (uint32 x = 0; x < side; ++x)
				{
					const uint32 zone = 1 + y * side + x;
					if (x + 1 < side)
						roads.push_back(KAI_ROADS::SWeightedRoad(zone, zone + 1, 20.f + (float)((x * 7 + y * 3) % 5) * 10.f));
					if (y + 1 < side)
						roads.push_back(KAI_ROADS::SWeightedRoad(zone, zone + side, 20.f + (float)((x * 5 + y * 11) % 5) * 10.f));
					if (x + 1 < side && y + 1 < side && ((x + y) % 3) == 0)
						roads.push_back(KAI_ROADS::SWeightedRoad(zone, zone + side + 1, 45.f));
				}
			}

			const uint32 groups = 100;
			const uint32 boundaries = 2000;
			vector<uint32> starts(groups), ends(groups);
			for (uint32 g = 0; g < groups; ++g)
			{
				starts[g] = 1 + (g * 7) % zoneCount;
				ends[g] = 1 + (g * 29 + 13) % zoneCount;
				if (ends[g] == starts[g])
					ends[g] = 1 + (ends[g] % zoneCount);
			}

			double totalMs = 0.0;
			double worstMs = 0.0;
			float sink = 0.f;
			for (uint32 b = 0; b < boundaries; ++b)
			{
				const sint64 begin = CTime::getPerformanceTime();
				for (uint32 g = 0; g < groups; ++g)
				{
					float cost = 0.f;
					if (KAI_ROADS::findPathCost(roads, starts[g], ends[g], cost))
						sink += cost;
				}
				const double ms = CTime::ticksToSecond(CTime::getPerformanceTime() - begin) * 1000.0;
				totalMs += ms;
				if (ms > worstMs)
					worstMs = ms;
			}
			(void)sink;
			Report.RoadGroups = groups;
			Report.RoadMsPerBoundaryAvg = totalMs / (double)boundaries;
			Report.RoadMsPerBoundaryWorst = worstMs;
		}

		// NPC-105: per-tier numbers of the classification pass that just ran.
		void fillLodReport(uint32 ticks)
		{
			Report.LodUpdates = _LodUpdates;
			Report.LodTierChanges = _Lod.tierChanges();
			Report.LodSwitchEntries = _LodSwitchEntries;
			for (uint32 i = 0; i < 3; ++i)
			{
				Report.LodMsPerTick[i] = _LodMs[i] / (double)ticks;
				Report.LodTierCount[i] = _Lod.tierCount((CKaiLod::ETier)i);
				Report.LodStateBytes[i] = (uint64)Report.LodTierCount[i] * KAI_BENCH_LOD_STATE_BYTES;
			}
		}

		SKaiBenchScene _Scene;
		vector<KAI_SCHEDULE::SKaiSchedule> _Tables; // alive while registered
		KAI_SCHEDULE::CKaiScheduleRunner _Runner;
		KAI_FREEPOINT::CKaiFreepoints _Spots;
		CKaiBudgetQueue _Budget;
		vector<uint32> _GroupTable; // alias -> table index
		vector<uint32> _GroupSpot;  // alias -> spot id inside its cell
		uint64 _Tick;
		uint32 _TickTransitions;
		CKaiLod _Lod;
		double _LodMs[3];   // classification time per tier, current run
		uint64 _LodUpdates;
		uint64 _LodSwitchEntries;
	};

} // namespace KAI_BENCH

using namespace KAI_BENCH;

// The fixed scene, jitter off and stagger 32: every group fires at the five
// slot boundaries strictly inside the measured Ryzom day, and at the midnight
// boundary of the next day only when its stagger shift is 0 (1000 aliases give
// 31 of them). 5 * 1000 + 31 = 5031 transitions, spread over 32 stagger phases
// per boundary: 32 transitions on the busiest tick, 161 busy ticks in the day.
TEST(KaiBench, FixedSceneCounters)
{
	CKaiBench bench;
	string error;
	ASSERT_TRUE(bench.buildScene(SKaiBenchScene(), error));
	ASSERT_TRUE(bench.runTicks(KAI_BENCH_DAY_IN_TICKS));
	bench.printReport(stdout);

	const SKaiBenchReport &r = bench.Report;
	EXPECT_EQ(1000u, r.Groups);
	EXPECT_EQ(10u, r.Tables);
	EXPECT_EQ(6u, r.SlotsPerTable);
	EXPECT_EQ(7u, r.RowsPerTable); // six slots, one of them with two variants
	EXPECT_EQ(70u, r.ScheduleRows);
	EXPECT_EQ(60u, r.ScheduleSlots);
	EXPECT_EQ(5031ull, r.Transitions);
	EXPECT_EQ(32ull, r.PeakTransitionsPerTick);
	EXPECT_EQ(161ull, r.ActiveTicks);
	EXPECT_EQ(r.Transitions, r.RowPicks);
	EXPECT_EQ(0ull, r.ClaimFailures);
	EXPECT_EQ(r.Transitions, r.Claims + r.SpotRenewals);
	EXPECT_EQ(r.Transitions, r.BudgetEnqueued);
	EXPECT_EQ(r.Transitions, r.BudgetDrained);
	EXPECT_EQ(r.Transitions, r.BudgetProcessed);
	EXPECT_EQ(0ull, r.BudgetDropped);
	EXPECT_EQ(0ull, r.PeakBudgetPending);
	EXPECT_EQ(100u, r.RoadGroups);
	EXPECT_GE(r.RoadMsPerBoundaryAvg, 0.0);
	EXPECT_GE(r.RoadMsPerBoundaryWorst, r.RoadMsPerBoundaryAvg);
}

// The same scene with the NPC-224 shared-boundary jitter on (20 minutes):
// every group still crosses the same five interior boundaries and the
// anchored midnight, so the transition total stays 5031, but the wake-ups
// spread across more ticks (3394 active, peak 31 from the midnight aliases).
// Still exactly reproducible, because the jitter is a pure function of
// (alias, Ryzom day, boundary minute).
TEST(KaiBench, JitteredSceneCounters)
{
	CKaiBench bench;
	string error;
	SKaiBenchScene scene;
	scene.JitterMinutes = 20;
	ASSERT_TRUE(bench.buildScene(scene, error));
	ASSERT_TRUE(bench.runTicks(KAI_BENCH_DAY_IN_TICKS));
	bench.printReport(stdout);

	const SKaiBenchReport &r = bench.Report;
	EXPECT_EQ(5031ull, r.Transitions);
	EXPECT_EQ(3394ull, r.ActiveTicks);
	EXPECT_EQ(31ull, r.PeakTransitionsPerTick);
	EXPECT_EQ(r.Transitions, r.RowPicks);
	EXPECT_EQ(0ull, r.ClaimFailures);

	// Rebuilding the same scene gives the same counters.
	CKaiBench again;
	ASSERT_TRUE(again.buildScene(scene, error));
	ASSERT_TRUE(again.runTicks(KAI_BENCH_DAY_IN_TICKS));
	EXPECT_EQ(r.Transitions, again.Report.Transitions);
	EXPECT_EQ(r.ActiveTicks, again.Report.ActiveTicks);
	EXPECT_EQ(r.PeakTransitionsPerTick, again.Report.PeakTransitionsPerTick);
}

// Loose guard on the tick cost of the fixed scene: 43200 ticks of an idle
// schedule plus 5031 transitions must stay far away from a millisecond per
// tick. A real regression (allocation or a clock walk per NPC per tick) moves
// this by orders of magnitude.
TEST(KaiBench, TickTimeStaysCheap)
{
	CKaiBench bench;
	string error;
	ASSERT_TRUE(bench.buildScene(SKaiBenchScene(), error));
	ASSERT_TRUE(bench.runTicks(KAI_BENCH_DAY_IN_TICKS));
	bench.printReport(stdout);

	EXPECT_LT(bench.Report.MsPerTick, 1.0);
	EXPECT_GT(bench.Report.TicksPerSecond, 1000.0);
	EXPECT_LT(bench.Report.PeakTickUs, 100000.0);
}

// A burst must stay inside its microsecond budget (NPC-58 acceptance shape):
// 200 instances queue 8 entries each at once, every entry burns 10 us of work,
// and one drain pass gets 500 us. The drain takes a bounded part of the burst
// and the rest stays pending for the following ticks.
TEST(KaiBench, BudgetBurstStaysInsideBudget)
{
	const uint32 instances = 200;
	const uint32 entriesPerInstance = 8;
	const uint32 burnUs = 10;
	const uint32 budgetUs = 500;

	CKaiBudgetQueue queue;
	queue.init(instances * entriesPerInstance);
	for (uint32 i = 1; i <= instances; ++i)
	{
		for (uint32 n = 0; n < entriesPerInstance; ++n)
			ASSERT_TRUE(queue.enqueue(i, KAI_BENCH_TASK_REPLAN, i, n));
	}

	CKaiBenchBurnHandler handler(burnUs);
	const sint64 begin = CTime::getPerformanceTime();
	const uint32 drained = queue.runBudget(budgetUs, handler);
	const double us = CTime::ticksToSecond(CTime::getPerformanceTime() - begin) * 1000000.0;

	printf("budget burst: entries=%u instances=%u burnUs=%u budgetUs=%u drained=%u pending=%u drainUs=%.0f\n",
		instances * entriesPerInstance, instances, burnUs, budgetUs, drained, queue.pending(), us);

	const uint32 total = instances * entriesPerInstance;
	EXPECT_GT(drained, 0u);
	EXPECT_LT(drained, total);            // the budget, not the queue, ends the pass
	EXPECT_GT(queue.pending(), total - drained - 1u);
}

// NPC-105: the LOD scene - 1000 groups split Close/Middle/Far over a full day.
// Stable tiers cost nothing beyond the classification pass: zero tier changes,
// zero switch entries in the budget queue; the schedule counters stay the
// fixed scene's. The per-tier ms/tick lines are the acceptance numbers.
TEST(KaiBench, LodTierSplitScene)
{
	KaiLodEnabled.set(true);
	KaiLodDropSeconds.set(8);
	KaiLodWakeSeconds.set(3);

	CKaiBench bench;
	string error;
	ASSERT_TRUE(bench.buildScene(lodScene(), error));
	ASSERT_TRUE(bench.runTicks(KAI_BENCH_DAY_IN_TICKS));
	bench.printReport(stdout);

	const SKaiBenchReport &r = bench.Report;
	EXPECT_EQ(1000u, r.LodGroups);
	EXPECT_EQ(43200ull * 1000ull, r.LodUpdates);
	EXPECT_EQ(0ull, r.LodTierChanges);   // stable split: no group switches all day
	EXPECT_EQ(0ull, r.LodSwitchEntries);
	EXPECT_EQ(200u, r.LodTierCount[0]);
	EXPECT_EQ(400u, r.LodTierCount[1]);
	EXPECT_EQ(400u, r.LodTierCount[2]);

	// the schedule mechanics are untouched by the LOD pass
	EXPECT_EQ(5031ull, r.Transitions);
	EXPECT_EQ(5031ull, r.BudgetEnqueued); // only the slot transitions queued

	// classification stays cheap; the tick stays far from a millisecond
	for (uint32 i = 0; i < 3; ++i)
		EXPECT_LT(r.LodMsPerTick[i], 1.0) << "tier " << i;
	EXPECT_LT(r.MsPerTick, 1.5);
}

// NPC-105: the vision edge. Toggling groups between visible and not visible
// every tick must never switch (hysteresis holds the switch cost at zero); a
// consistent drop switches every group exactly once after the drop window, and
// a consistent return once after the wake window. Switch entries equal the
// switches, so the budget queue sees no oscillation burst.
TEST(KaiBench, LodVisionEdgeHysteresis)
{
	KaiLodEnabled.set(true);
	KaiLodDropSeconds.set(8); // 80 ticks
	KaiLodWakeSeconds.set(3); // 30 ticks

	CKaiBench bench;
	string error;
	ASSERT_TRUE(bench.buildScene(lodScene(), error));

	// 100 ticks of edge flapping on all 200 Close groups: no switch.
	ASSERT_TRUE(bench.runEdgeTicks(100, 200, CKaiBench::EdgeToggle));
	const double flapMsPerTick = bench.Report.MsPerTick;
	printf("vision edge flap: ticks=100 msPerTick=%.4f tierChanges=%llu switchEntries=%llu\n",
		flapMsPerTick, (unsigned long long)bench.Report.LodTierChanges,
		(unsigned long long)bench.Report.LodSwitchEntries);
	EXPECT_EQ(0ull, bench.Report.LodTierChanges);
	EXPECT_EQ(0ull, bench.Report.LodSwitchEntries);
	EXPECT_EQ(200u, bench.Report.LodTierCount[0]);
	EXPECT_LT(flapMsPerTick, 0.5);

	// Consistent drop out of vision: one switch per group at tick 181 (the
	// window restarts at tick 101, 80 ticks later).
	ASSERT_TRUE(bench.runEdgeTicks(81, 200, CKaiBench::EdgeHoldFar));
	EXPECT_EQ(200ull, bench.Report.LodTierChanges);
	EXPECT_EQ(200ull, bench.Report.LodSwitchEntries);
	EXPECT_EQ(0u, bench.Report.LodTierCount[0]);
	EXPECT_EQ(200u, bench.Report.LodTierCount[1]);

	// Consistent return: one switch back per group at tick 212 (wake window 30).
	ASSERT_TRUE(bench.runEdgeTicks(31, 200, CKaiBench::EdgeHoldVisible));
	EXPECT_EQ(400ull, bench.Report.LodTierChanges);
	EXPECT_EQ(200u, bench.Report.LodTierCount[0]);
	EXPECT_EQ(0u, bench.Report.LodTierCount[1]);
}

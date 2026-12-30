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

#ifndef KAI_PATROL_H
#define KAI_PATROL_H

#include "nel/misc/types_nl.h"

#include "kai_freepoint.h"

#include <map>
#include <string>
#include <vector>

/*
 * KAI patrol with pauses (NPC-60)
 * ===============================
 *
 * A patrol is a loop of points. The NPC walks to a point, pauses there for
 * its dwell time, then walks to the next point (looped). A point can carry a
 * freepoint marker (cell + spot, NPC-42): on arrival the NPC claims the spot
 * for its lease, on dwell end it releases into the retention grace (NPC-66).
 * A marker held by another NPC (or reserved by its grace) makes the patrol
 * wait at the point and retry the claim every KAI_PATROL_RETRY_TICKS; a point
 * without a marker (spot id 0 or cell 0) pauses without any lease.
 *
 * The runner holds no bot positions: the movement layer drives the walk and
 * reports arrival with arrive(). Transitions fire the stored callback with
 * the phase so the integrator can issue the existing movement action
 * (TRAVEL), sit/stop (PAUSE), stop (INTERRUPTED). The integrator wires the
 * callback to user event KAI_USER_EVENT_PATROL on the group.
 *
 * Dwell time per point shifts per NPC and Ryzom day by +- DwellJitterTicks
 * through the day hash (stream KAI_HASH_STREAM_JITTER, slot index = point
 * index), so NPCs on one plan do not pause and leave at the same tick.
 *
 * Pending work is a min-heap (dwell ends and claim retries) like the
 * schedule runner: update() only compares the heap top, NPCs in TRAVEL cost
 * nothing per tick.
 *
 * Plan file format (parsePlan):
 *
 *   - blank lines and text from '#' to the end of the line are comments
 *   - optional first line: `jitter ; dwellJitterTicks` (plan-wide, default 0)
 *   - one line per point, fields separated by ';' with the last optional:
 *
 *         cell ; spot ; dwellTicks
 *
 *     cell       freepoint cell id (waypoint alias/hash), 0 = position only
 *     spot       freepoint spot id, 0 = no marker (pause without lease)
 *     dwellTicks pause ticks, default KAI_PATROL_DEFAULT_DWELL_TICKS,
 *                max KAI_PATROL_MAX_DWELL_TICKS
 *
 * Validation (parser rejects the whole file, error names file and line):
 *   - 1..KAI_PATROL_MAX_POINTS point lines
 *   - numeric fields within bounds
 *
 * Assignment table (KaiPatrolFile, NPC-60b): groups that walk a plan.
 *
 *   - blank lines and text from '#' to the end of the line are comments
 *   - one line per patrolling group:
 *
 *         group ; planFile ; waypoint1,waypoint2,...
 *
 *     group      group alias (number) or group name
 *     planFile   path of a plan file in the format above
 *     route      comma-separated waypoint names (KaiWaypointsFile), one per
 *                plan point in the same order
 *
 *   The file is rejected as a whole when a line is malformed, a group is
 *   listed twice or the route is empty.
 */

namespace KAI_PATROL
{
	/// User event fired on a KAI-owned patrol group (CGroupNpc::setEvent, 0..9).
	const uint8 KAI_USER_EVENT_PATROL = 8;

	const uint32 KAI_PATROL_DEFAULT_DWELL_TICKS = 300; // 30 s at 0.1 s per tick
	const uint32 KAI_PATROL_MAX_DWELL_TICKS = 3000;    // 5 min
	const uint16 KAI_PATROL_MAX_JITTER_TICKS = 120;    // +- 12 s
	const uint32 KAI_PATROL_RETRY_TICKS = 30;          // claim retry while waiting
	const uint32 KAI_PATROL_LEASE_MARGIN_TICKS = 30;   // lease covers dwell + jitter + margin
	const uint16 KAI_PATROL_MAX_POINTS = 64;

	/// Patrol phase of one NPC.
	enum EKaiPatrolPhase : uint8
	{
		KAI_PATROL_TRAVEL = 0,     // walking to the current point
		KAI_PATROL_WAIT_SPOT,      // arrived, marker held by another NPC, retrying
		KAI_PATROL_PAUSE,          // paused at the point (lease held when marked)
		KAI_PATROL_INTERRUPTED,    // combat/dialogue: spot released into grace
		KAI_PATROL_PHASE_COUNT
	};

	/// One patrol point.
	struct SKaiPatrolPoint
	{
		uint32 CellId;    // freepoint cell, 0 = position only (no marker)
		uint32 SpotId;    // freepoint spot, KAI_FREEPOINT_FREE = no marker
		uint32 DwellTicks;
	};

	/// One patrol loop.
	struct SKaiPatrolPlan
	{
		std::vector<SKaiPatrolPoint> Points;
		uint16 DwellJitterTicks; // plan-wide dwell shift bound, 0 = none
	};

	/// One row of the KaiPatrolFile assignment table (NPC-60b).
	struct SKaiPatrolAssignment
	{
		std::string Target;  // group alias or group name
		std::string PlanFile;
		std::vector<std::string> Route; // waypoint names, one per plan point
	};

	/// Parse and validate a plan text. On failure `error` holds
	/// "<source>:<line>: <message>" (or "line <line>: <message>" without source).
	bool parsePlan(const std::string &text, const std::string &sourceName, SKaiPatrolPlan &out, std::string &error);

	/// Parse and validate a KaiPatrolFile assignment table. On failure `error`
	/// holds "<source>:<line>: <message>" (or "line <line>: <message>" without
	/// source).
	bool parseAssignments(const std::string &text, const std::string &sourceName,
		std::vector<SKaiPatrolAssignment> &out, std::string &error);

	/// Dwell ticks of a point for one NPC on one Ryzom day: DwellTicks shifted
	/// by +- DwellJitterTicks from the day hash, at least 1 tick.
	uint32 dwellTicksFor(const SKaiPatrolPlan &plan, uint32 alias, uint32 ryzomDay, size_t pointIndex);

	/// NPC-187 routine gate: true when the slot is work duty on one of the
	/// patrol route waypoints. Eat, sleep, free time and off-route work rows
	/// never run a patrol.
	bool isPatrolDutySlot(uint8 activity, const std::string &slotWaypoint,
		const std::vector<std::string> &routeWaypoints);

	/// NPC-187 formation: lateral offset in metres for one member of a patrol
	/// crew of `count` guards walking the same route. Solo or centered member
	/// 0; pairs get -spacing/2 and +spacing/2; larger crews spread evenly.
	double formationLateralOffset(uint32 index, uint32 count, double spacing);

	/// Per-instance patrol loop manager. Callbacks fire synchronously from
	/// register/arrive/interrupt/resume/update; the callback must not call
	/// back into the runner.
	class CKaiPatrolRunner
	{
	public:
		/// phase is an EKaiPatrolPhase; TRAVEL asks the movement layer to send
		/// the NPC to the point of the plan, PAUSE to stand/sit, INTERRUPTED to stop.
		typedef void (*TPatrolCallback)(void *context, uint32 alias, uint32 pointIndex, uint8 phase);

		CKaiPatrolRunner();

		void setCallback(TPatrolCallback callback, void *context) { _Callback = callback; _Context = context; }

		/// Register or replace an NPC on a plan (the plan must stay alive).
		/// Starts at point 0 and fires the callback with TRAVEL.
		void registerNpc(uint32 alias, const SKaiPatrolPlan *plan, uint64 nowTick);

		/// Remove an NPC; releases a held marker into grace when spots and
		/// nowTick are given (despawn). Heap entries are invalidated lazily.
		void unregisterNpc(uint32 alias, uint64 nowTick = 0, KAI_FREEPOINT::CKaiFreepoints *spots = NULL, uint32 graceTicks = KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_GRACE_TICKS);

		bool isRegistered(uint32 alias) const;
		size_t registeredCount() const { return _Npcs.size(); }

		/// Phase/current point of an alias; phase KAI_PATROL_PHASE_COUNT when
		/// not registered.
		uint8 phaseOf(uint32 alias) const;
		uint32 pointOf(uint32 alias) const;

		/// Movement layer reports the NPC reached its current point: claims
		/// the marker (lease covers the jittered dwell), pauses, or waits and
		/// retries when another NPC holds the marker.
		void arrive(uint32 alias, uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots);

		/// Combat/dialogue interrupts the patrol: releases the held marker
		/// into retention grace, pending dwell and retries are dropped; the
		/// callback fires with INTERRUPTED.
		void interrupt(uint32 alias, uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots, uint32 graceTicks = KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_GRACE_TICKS);

		/// Resume the patrol: walks to the current point again (callback
		/// TRAVEL). The NPC does not rewalk a finished leg; the movement layer
		/// reports arrive() when it is back at the point.
		void resume(uint32 alias);

		/// Advance to nowTick: process due dwell ends (release into grace,
		/// next point, callback TRAVEL) and claim retries (claim again; OK
		/// pauses, taken re-arms). Returns true when anything fired.
		/// No-op per tick while the heap top is in the future.
		bool update(uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots);

	private:
		struct SNpc
		{
			const SKaiPatrolPlan *Plan;
			uint32 Point;
			uint8 Phase;
			uint32 Generation;
			bool Holding;
			uint64 DwellEndTick;
		};
		struct SWakeEntry
		{
			uint64 Tick;
			uint32 Alias;
			uint32 Generation;
			bool Retry; // true: claim retry, false: dwell end
		};
		struct SWakeLater
		{
			bool operator()(const SWakeEntry &a, const SWakeEntry &b) const;
		};

		std::map<uint32, SNpc> _Npcs;
		std::vector<SWakeEntry> _Heap;
		uint32 _NextGeneration;
		TPatrolCallback _Callback;
		void *_Context;

		void fire(uint32 alias, uint32 pointIndex, uint8 phase);
		void arm(uint64 tick, uint32 alias, uint32 generation, bool retry);
		uint32 dayOf(uint64 nowTick) const;
		SNpc *findNpc(uint32 alias);
	};
}

#endif // KAI_PATROL_H

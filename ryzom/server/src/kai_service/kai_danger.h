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

#ifndef KAI_DANGER_H
#define KAI_DANGER_H

#include "nel/misc/types_nl.h"

#include "kai_roles.h"
#include "kai_schedule.h"

#include <map>
#include <string>
#include <vector>

/*
 * KAI civilian danger response (NPC-86)
 * ======================================
 *
 * A nearby fight makes an unanchored civilian (role npc or merchant) leave
 * its routine, move to a refuge and wait there (cower) until the danger
 * ends; on release the routine resumes in the slot valid at that minute.
 * Guards, givers, trainers and NPCs that are active attraction viewers
 * (NPC-77) stay where they are. Guards have their own fight handling
 * (kai_guard_post.h, NPC-64).
 *
 * The refuge table maps the waypoint the NPC stands in to a refuge
 * waypoint. One text file, one row per mapping, fields separated by ';':
 *
 *     from ; refuge ; zone
 *
 *   - comments and blanks follow the schedule table rules ('#' to end of
 *     line, blank lines skipped, fields trimmed)
 *   - from    waypoint name the mapping applies to, or '*' for any
 *             waypoint including "no waypoint" (gap, sleep row)
 *   - refuge  waypoint name the NPC flees to ('*' not allowed)
 *   - zone    zone name, or '-' for any zone
 *   - names follow the schedule flag name rule (validFlagName)
 *   - an exact-zone row wins over an any-zone row for the same from;
 *     inside one kind the first matching row wins; a duplicate
 *     (from, zone) pair is a load error
 *   - 1..KAI_DANGER_MAX_REFUGE_ROWS rows; an empty file parses to an
 *     empty table (no refuge target exists)
 *   - load errors are reported as "<source>:<line>: <message>", the whole
 *     table is rejected
 *
 * CKaiDangerResponses holds only the per-NPC danger state; the integrator
 * (script runtime, NPC-74) wires it:
 *   - registerNpc at spawn with the NPC's routine controller and role
 *   - fightBegin on `bot_begin_fight` / `group_under_attack`, fightEnd on
 *     `group_attack_end`, despawn on `group_despawned`
 *   - onBoundary: routine slot boundaries, suppressed while in danger
 *   - after fightBegin it walks the NPC toward refugeOf(alias), bounded by
 *     clampFleeTarget (NPC-145 S1), and calls arrival() when it gets there
 *   - setAttractionViewer on attraction start/stop (NPC-77)
 *
 * The class is pure state: no EGS messages, no movement, no timers.
 */

namespace KAI_DANGER
{

	/// Upper bound for the rows of one refuge table.
	const uint32 KAI_DANGER_MAX_REFUGE_ROWS = 256;

	/// One refuge mapping row. Plain data.
	struct SRefugeRow
	{
		std::string From;   // waypoint name or "*" (any waypoint)
		std::string Refuge; // refuge waypoint name
		std::string Zone;   // zone name, empty = any zone ('-' in the file)
		bool FromAny;       // From was '*'
		bool ZoneAny;       // Zone was '-'

		SRefugeRow() : FromAny(false), ZoneAny(false) {}
	};

	/// A parsed and validated refuge table.
	class CKaiRefugeTable
	{
	public:
		size_t rowCount() const { return _Rows.size(); }
		bool empty() const { return _Rows.empty(); }
		const SRefugeRow &rowAt(size_t i) const { return _Rows[i]; }

		/// Refuge waypoint name for an NPC standing at fromWaypoint ("" for
		/// no waypoint) in zone ("" for no zone). An exact-zone row wins
		/// over an any-zone row; inside one kind the first match wins.
		/// False when no row matches.
		bool findRefuge(const std::string &fromWaypoint, const std::string &zone, std::string &refuge) const;
		/// NPC-247: append every distinct refuge waypoint name in table order.
		void collectRefugeNames(std::vector<std::string> &out) const;

	private:
		std::vector<SRefugeRow> _Rows; // in table order

		bool fromMatches(const SRefugeRow &row, const std::string &fromWaypoint) const;

		friend bool parseRefugeTable(const std::string &text, const std::string &sourceName, CKaiRefugeTable &out, std::string &error);
	};

	/// Parse and validate one refuge table. On failure `error` holds
	/// "<source>:<line>: <message>" and the table is left empty.
	bool parseRefugeTable(const std::string &text, const std::string &sourceName, CKaiRefugeTable &out, std::string &error);

	/// Bounded flee target (NPC-145 S1): the point on the way from the NPC
	/// position to the refuge that is at most maxMetres away from the NPC.
	/// maxMetres <= 0 or a refuge already within maxMetres returns the refuge
	/// position itself.
	void clampFleeTarget(double fromX, double fromY, double refugeX, double refugeY,
		double maxMetres, double &targetX, double &targetY);

	/// NPC-246: gate for an NPC that only walks into an ongoing fight after
	/// the start event. True when a fight is active, the NPC is calm, not an
	/// active attraction viewer, not busy with another reaction, and inside
	/// radius metres of the fight source.
	bool shouldReactToOngoingFight(bool activeFight, bool inDanger, bool viewer,
		bool busy, double dx, double dy, double radius);

	/// NPC-247: one refuge waypoint candidate for a further flee hop.
	struct SRefugeCandidate
	{
		std::string Name;
		double X;
		double Y;

		SRefugeCandidate() : X(0.0), Y(0.0) {}
		SRefugeCandidate(const std::string &name, double x, double y) : Name(name), X(x), Y(y) {}
	};

	/// NPC-247: choose the next refuge when a threat comes close to a fleeing
	/// or cowering NPC. Only a candidate other than currentRefuge whose flee
	/// target (clamped to maxMetres from the NPC) is farther from the threat
	/// than the NPC by more than minGainMetres is eligible; the farthest
	/// target wins. Returns false when none is farther (stay at the current
	/// safe spot).
	bool chooseNextRefuge(double npcX, double npcY, double threatX, double threatY,
		double maxMetres, double minGainMetres, const std::string &currentRefuge,
		const std::vector<SRefugeCandidate> &candidates,
		std::string &chosenName, double &targetX, double &targetY);

	/// Per-NPC danger state of the response layer.
	enum EDangerState : uint8
	{
		KAI_DANGER_CALM = 0,  // in routine
		KAI_DANGER_FLEEING,   // routine interrupted, on the way to the refuge
		KAI_DANGER_COWERING,  // at the refuge, waiting for the danger to end
		KAI_DANGER_STATE_COUNT
	};

	/// Danger state of the registered NPCs.
	class CKaiDangerResponses
	{
	public:
		CKaiDangerResponses();

		/// Refuge table to pick flee targets from (NULL = no target, the
		/// NPC still interrupts and cowers in place). The table must stay
		/// alive while registered NPCs use it.
		void setRefugeTable(const CKaiRefugeTable *table) { _Table = table; }

		/// Attach or replace an NPC (the controller must stay alive, it is
		/// the runtime binding's controller). Only role npc/merchant ever
		/// react; guard, giver and trainer registrations stay calm.
		void registerNpc(uint32 alias, KAI_SCHEDULE::CKaiRoutineController *controller, KAI_ROLES::EKaiRole role);
		/// Detach an NPC; does not stop its controller (despawn goes
		/// through despawn() before the binding is dropped).
		void unregisterNpc(uint32 alias);
		bool isRegistered(uint32 alias) const;
		size_t registeredCount() const { return _Npcs.size(); }

		/// Attraction viewer gate (NPC-77): while the NPC is an active
		/// viewer it stays at the attraction through a nearby fight.
		void setAttractionViewer(uint32 alias, bool viewing);
		bool isAttractionViewer(uint32 alias) const;

		bool inDanger(uint32 alias) const;
		EDangerState dangerState(uint32 alias) const;
		/// Flee target waypoint name chosen at fightBegin; "" when the NPC
		/// is not in danger or has no refuge mapping.
		const std::string &refugeOf(uint32 alias) const;

		/// bot_begin_fight / group_under_attack at nowTick: a civilian that
		/// is calm interrupts its routine (slot left, spot released into
		/// retention grace) and turns fleeing; the refuge target is picked
		/// from the waypoint the NPC was in. Guards, givers, trainers,
		/// active viewers, NPCs already in danger and unknown aliases do
		/// nothing. Returns the controller event (INTERRUPTED also when the
		/// civilian was in a gap, like the controller's interrupt).
		KAI_SCHEDULE::CKaiRoutineController::EEvent fightBegin(uint32 alias, uint64 nowTick);

		/// Integrator reports the NPC reached its refuge at nowTick:
		/// fleeing becomes cowering. No-op for any other state.
		void arrival(uint32 alias, uint64 nowTick);

		/// group_attack_end at nowTick: a civilian in danger resumes its
		/// routine in the slot valid at (minuteOfDay, dayType) and turns
		/// calm. NONE when it is not in danger; the resume event (RESUMED,
		/// or NONE when the clock is in a gap) is returned.
		KAI_SCHEDULE::CKaiRoutineController::EEvent fightEnd(uint32 alias, uint16 minuteOfDay, uint8 dayType, uint64 nowTick);

		/// Schedule boundary: nothing while the NPC flees or cowers;
		/// otherwise the controller enters the new slot. NONE for an
		/// unknown alias.
		KAI_SCHEDULE::CKaiRoutineController::EEvent onBoundary(uint32 alias, uint16 minuteOfDay, uint8 dayType, uint64 nowTick);

		/// group_despawned at nowTick: stop the routine (spot released into
		/// grace), clear the danger state. The registration stays until the
		/// binding is unregistered.
		KAI_SCHEDULE::CKaiRoutineController::EEvent despawn(uint32 alias, uint64 nowTick);

		/// NPC-247: true when a danger NPC may take a further refuge hop now:
		/// it is fleeing or cowering, below maxHops and past its cooldown.
		bool canReroute(uint32 alias, uint32 maxHops, uint64 nowTick) const;
		/// NPC-247: switch an active danger NPC to a different refuge. Fails
		/// for an unknown alias, a calm NPC, an empty or unchanged refuge,
		/// an exhausted hop cap or an active cooldown.
		bool reroute(uint32 alias, const std::string &newRefuge, uint32 maxHops, uint64 nowTick, uint64 cooldownTicks);
		/// NPC-247: defer the next reroute attempt after no candidate qualified.
		void deferReroute(uint32 alias, uint64 nowTick, uint64 cooldownTicks);
		uint32 hopCount(uint32 alias) const;

	private:
		struct SDangerNpc
		{
			KAI_SCHEDULE::CKaiRoutineController *Controller;
			KAI_ROLES::EKaiRole Role;
			bool Viewer;
			EDangerState State;
			std::string Refuge; // flee target while in danger
			uint32 Hops; // NPC-247: further refuge hops of this danger episode
			uint64 NextRerouteTick; // NPC-247: cooldown before the next hop

			SDangerNpc()
				: Controller(NULL)
				, Role(KAI_ROLES::KAI_ROLE_NPC)
				, Viewer(false)
				, State(KAI_DANGER_CALM)
				, Hops(0)
				, NextRerouteTick(0)
			{
			}
		};

		// True when this role reacts to nearby fights (npc, merchant).
		static bool isCivilianRole(KAI_ROLES::EKaiRole role);
		// Waypoint and zone names of the slot the controller is in right
		// now ("" for none); taken before the interrupt clears the slot.
		static void slotPlace(const KAI_SCHEDULE::CKaiRoutineController &controller,
			std::string &waypoint, std::string &zone);

		std::map<uint32, SDangerNpc> _Npcs;
		const CKaiRefugeTable *_Table;
		const std::string _EmptyRefuge; // refugeOf fallback for calm NPCs
	};

} // namespace KAI_DANGER

#endif // KAI_DANGER_H

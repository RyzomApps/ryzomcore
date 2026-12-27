// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  Jan BOON (Kaetemi) <jan.boon@kaetemi.be>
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

#ifndef KAI_ATTRACTION_H
#define KAI_ATTRACTION_H

#include "nel/misc/types_nl.h"

#include "kai_freepoint.h"
#include "kai_schedule.h"

#include <map>
#include <vector>

/*
 * KAI viewer attraction points (NPC-77)
 * =====================================
 *
 * An attraction event is a short-lived point of interest (a fight, a scene,
 * a public event) with a radius, a lifetime and a small ring of viewing
 * spots. NPCs that are in their free time go there, watch until the event
 * or their own watch time ends, and then return to the routine slot valid
 * at that moment (the routine controller resumes from the clock, NPC-43).
 *
 * Free time means a routine slot with activity wander, chat or look.
 * Anchored roles (giver, trainer) never leave their post, work/eat/sleep
 * slots hold the NPC, and an NPC that is already watching or cooling down
 * is not picked. The caller supplies the candidate snapshot (position and
 * free flag) because positions live in the group layer; this namespace is
 * pure state and can be tested without the AI instance.
 *
 * Viewing spots are leased through the existing freepoint table (NPC-42,
 * NPC-66): each event is one freepoint cell with ids 1..capacity, one spot
 * per viewer, placed on a ring of StandRadius metres around the event
 * point. Spots are released with grace 0 when the watch ends or the event
 * ends: the whole cell belongs to the event and is reused by the next
 * event with the same id.
 *
 * Selection is deterministic: active events are visited by event id, and
 * the candidates of one event are ranked by distance to the event point,
 * then alias, so the same input gives the same viewers after a restart.
 *
 * Ticks are absolute Ryzom ticks, the same clock as the routine schedule
 * (KAI_SCHEDULE::KAI_DAY_IN_TICKS, 10 ticks per real second).
 *
 * Lifecycle of one event:
 *   startEvent()    register the point, capacity, duration and watch time
 *   assignViewers() claim one ring spot per picked candidate, return targets
 *   update()        release ended watches and events, apply per-NPC cooldown
 *   endEvent()      source ended early (fight over), release every viewer
 *   removeNpc()     despawn/unbind: drop that viewer and free its spot
 */

namespace KAI_ATTRACTION
{
	/// Upper bound of simultaneously active attraction events per instance.
	const uint32 KAI_ATTRACTION_MAX_ACTIVE_EVENTS = 16;
	/// Upper bound of viewing spots (and viewers) of one event.
	const uint8 KAI_ATTRACTION_MAX_CAPACITY = 16;

	/// Game-cycle ticks per real second (0.1 s per tick).
	const uint32 KAI_ATTRACTION_TICKS_PER_SECOND = 10;

	/// Defaults; the runtime CVars override them, tests use them directly.
	const double KAI_ATTRACTION_DEFAULT_RADIUS = 25.0;
	const double KAI_ATTRACTION_DEFAULT_STAND_RADIUS = 3.0;
	const uint32 KAI_ATTRACTION_DEFAULT_CAPACITY = 6;
	const uint64 KAI_ATTRACTION_DEFAULT_DURATION_TICKS = 600; // 60 s at 10 ticks/s
	const uint64 KAI_ATTRACTION_DEFAULT_WATCH_TICKS = 300;    // 30 s
	const uint64 KAI_ATTRACTION_DEFAULT_COOLDOWN_TICKS = 600; // 60 s
	const uint32 KAI_ATTRACTION_DEFAULT_ASSIGN_INTERVAL_TICKS = 50; // 5 s
	/// Extra lease ticks on top of the watch time, so a busy tick loop does
	/// not let the spot expire before the viewer is released.
	const uint32 KAI_ATTRACTION_LEASE_MARGIN_TICKS = 30;

	/// True for the routine activities that count as free time (wander, chat,
	/// look). Work, eat and sleep keep the NPC in its slot.
	bool isFreeTimeActivity(uint8 activity);

	/// Parameters of one attraction event. Defaults are the constants above.
	struct SKaiAttractionParams
	{
		double Radius;               // metres; candidates farther away are ignored
		double StandRadius;          // metres; radius of the ring of viewing spots
		uint32 Capacity;             // viewers, 1..KAI_ATTRACTION_MAX_CAPACITY
		uint64 DurationTicks;        // lifetime of the event
		uint64 WatchTicks;           // how long one viewer stays, capped by event end
		uint64 CooldownTicks;        // per-NPC cooldown after the watch ends
		uint32 AssignIntervalTicks;  // retry interval while capacity is free

		SKaiAttractionParams();
	};

	/// Snapshot of one candidate NPC, built by the caller from the routine
	/// controller and the group position. Free is false for a working,
	/// eating, sleeping, interrupted or anchored NPC.
	struct SKaiAttractionCandidate
	{
		uint32 Alias;
		double X;
		double Y;
		bool Free;

		SKaiAttractionCandidate() : Alias(0), X(0.0), Y(0.0), Free(false) {}
	};

	/// One active attraction event.
	struct SKaiAttractionEvent
	{
		uint32 EventId;
		double X;
		double Y;
		double Radius;
		double StandRadius;
		uint32 Capacity;
		uint32 ViewerCount;
		uint64 StartTick;
		uint64 EndTick;
		uint64 WatchTicks;
		uint64 CooldownTicks;
		uint64 NextAssignTick;
		uint32 AssignIntervalTicks;
	};

	/// One viewer currently assigned to an event.
	struct SKaiAttractionViewer
	{
		uint32 Alias;
		uint32 EventId;
		uint32 SpotId;
		uint64 WatchUntilTick;
		uint64 CooldownTicks;
		double TargetX;
		double TargetY;
		double EventX;
		double EventY;
	};

	/// Result of assignViewers for one NPC: the runtime interrupts the
	/// routine, moves the NPC to (TargetX, TargetY) and watches the event.
	struct SKaiAttractionAssignment
	{
		uint32 Alias;
		uint32 EventId;
		uint32 SpotId;
		double TargetX;
		double TargetY;
		double EventX;
		double EventY;
		uint64 WatchUntilTick;
	};

	/// Result of update/endEvent/release: the runtime resumes the routine.
	struct SKaiAttractionRelease
	{
		uint32 Alias;
		uint32 EventId;
		uint32 SpotId;
	};

	/// Per-instance viewer attraction manager. Pure state: no EGS messages,
	/// no timers, no AI headers; the runtime drives it once per tick.
	class CKaiAttractionManager
	{
	public:
		CKaiAttractionManager();

		/// Start an attraction event. False when the arguments are invalid,
		/// the event id is already active, or the active event cap is reached.
		bool startEvent(uint32 eventId, double x, double y, const SKaiAttractionParams &params, uint64 nowTick);

		/// End an event early (source fight over). Releases every viewer and
		/// removes the event. False if the event was not active.
		bool endEvent(uint32 eventId, uint64 nowTick, std::vector<SKaiAttractionRelease> &released);

		bool hasEvent(uint32 eventId) const;
		size_t activeEventCount() const { return _Events.size(); }
		size_t viewerCount() const { return _Viewers.size(); }

		bool isWatching(uint32 alias) const;
		bool isOnCooldown(uint32 alias, uint64 nowTick) const;

		/// Advance to nowTick: release viewers whose watch time or event
		/// ended, drop expired events and clear stale cooldown entries.
		/// Appends releases; returns true if anything changed.
		bool update(uint64 nowTick, std::vector<SKaiAttractionRelease> &released);

		/// True when at least one active event has free capacity and its
		/// assign timer is due at nowTick. The runtime uses this to avoid
		/// building the candidate snapshot every tick.
		bool wantsViewers(uint64 nowTick) const;

		/// Pick eligible candidates for the free viewing spots of every due
		/// event. Candidates are ranked by distance then alias; each picked
		/// candidate claims one viewing spot in the event's freepoint cell.
		/// Appends assignments and returns their count.
		size_t assignViewers(uint64 nowTick, const std::vector<SKaiAttractionCandidate> &candidates,
			std::vector<SKaiAttractionAssignment> &assigned);

		/// Release one viewer now (e.g. a movement target could not be
		/// applied). Applies the NPC cooldown when applyCooldown is set.
		bool releaseViewer(uint32 alias, uint64 nowTick, std::vector<SKaiAttractionRelease> &released, bool applyCooldown = true);

		/// Despawn or unbind: same as releaseViewer for that alias.
		bool removeNpc(uint32 alias, uint64 nowTick, std::vector<SKaiAttractionRelease> &released);

		/// Active event by id, NULL when not active.
		const SKaiAttractionEvent *findEvent(uint32 eventId) const;
		/// Current viewer record of an alias (copy), false when not watching.
		bool viewerOf(uint32 alias, SKaiAttractionViewer &out) const;

		/// The freepoint table holding the viewing spots (one cell per event).
		KAI_FREEPOINT::CKaiFreepoints &spots() { return _Spots; }
		const KAI_FREEPOINT::CKaiFreepoints &spots() const { return _Spots; }

		/// Drop all events, viewers, cooldowns and spots (service reset/tests).
		void clear();

	private:
		std::map<uint32, SKaiAttractionEvent> _Events;
		std::vector<SKaiAttractionViewer> _Viewers;
		std::map<uint32, uint64> _CooldownUntil; // alias -> cooldown end tick
		KAI_FREEPOINT::CKaiFreepoints _Spots;

		size_t viewerIndex(uint32 alias) const;
		bool releaseViewerAt(size_t index, uint64 nowTick, std::vector<SKaiAttractionRelease> &released, bool applyCooldown);
	};
}

#endif // KAI_ATTRACTION_H

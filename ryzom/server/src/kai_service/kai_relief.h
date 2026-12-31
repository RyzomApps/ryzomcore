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

#ifndef KAI_RELIEF_H
#define KAI_RELIEF_H

#include "nel/misc/types_nl.h"

#include "kai_freepoint.h"
#include "kai_schedule.h"

#include <map>
#include <vector>

/*
 * KAI guard relief (NPC-119)
 * ==========================
 *
 * One handover state per guard post, built on the post table (NPC-118) and
 * the freepoint spot transfer (CKaiFreepoints::transfer). A post starts
 * uncovered; beginRelief() records the outgoing guard holding the spot and
 * the incoming guard expected at boundaryTick. The incoming guard reports
 * arrival through arrive() (destination_reached):
 *
 *   - arrival before boundaryTick: state INCOMING_WAITING; the outgoing
 *     guard keeps the spot until the boundary
 *   - arrival at/after boundaryTick inside maxWaitTicks: lateIncoming is
 *     counted and the swap runs at the next update()
 *   - no arrival by boundaryTick + maxWaitTicks: the outgoing guard keeps
 *     the post; lateIncoming and MaxWait counters are incremented
 *
 * update() performs the swap at/after the boundary through transfer(), so
 * the spot is never free and has no grace. The outgoing guard is released
 * only by that successful transfer: its old alias cannot release the spot
 * afterwards. If the transfer is refused, the post becomes UNCOVERED.
 * No timer and no engine call: the runtime calls arrive() and update() from
 * its existing tick/boundary path (NPC-120).
 */

namespace KAI_RELIEF
{

	enum EReliefState : uint8
	{
		KAI_RELIEF_COVERED = 0,       // holder covers the post
		KAI_RELIEF_INCOMING_WAITING,  // incoming arrived early, waiting for boundary
		KAI_RELIEF_SWAPPING,          // boundary reached, swap pending
		KAI_RELIEF_UNCOVERED          // no active holder
	};

	/// Shared relief shift for one post on one Ryzom day and table boundary
	/// minute (NPC-120/NPC-224): both guards of a post pass the same postId,
	/// day and boundaryMinute and get the same offset from
	/// KAI_HASH_STREAM_RELIEF, so per-alias jitter cannot split their swap
	/// minute. Uniform in [-jitterMinutes,+jitterMinutes], clamped to
	/// KAI_MAX_SLOT_JITTER; 0 when jitterMinutes is 0 and at the anchored
	/// midnight boundaries 00:00/24:00. The schedule-aware window is
	/// jitteredSlotWindow(schedule, postId, KAI_HASH_STREAM_RELIEF, ...).
	sint16 kaiReliefShift(uint32 postId, uint32 ryzomDay, uint16 boundaryMinute, uint16 jitterMinutes);

	/// NPC-211: whether the incoming guard of a pending handover may be sent to
	/// the post early. A sleep slot owns the guard until its duty slot starts:
	/// dispatching during a sleep slot pulls an off-duty guard onto the post and
	/// its arrival there is the post, not the apartment sleep point. The swap
	/// then runs when the duty slot moves the guard to the post (a late arrival
	/// inside maxWait). Sleep despawn, watching, scenes and death scenes own the
	/// guard the same way.
	inline bool kaiReliefIncomingDispatchAllowed(bool sleeping, bool sleepDespawned,
		bool watching, bool inScene, bool deathParticipant, bool deathNoticed)
	{
		return !sleeping && !sleepDespawned && !watching && !inScene && !deathParticipant && !deathNoticed;
	}


	enum EReliefEvent : uint8
	{
		KAI_RELIEF_NONE = 0,
		KAI_RELIEF_ARRIVED,           // early or on-time arrival (arrive return)
		KAI_RELIEF_LATE_ARRIVED,      // late arrival inside maxWait (arrive return)
		KAI_RELIEF_SWAPPED,           // transfer succeeded
		KAI_RELIEF_LATE_SWAPPED,      // transfer succeeded for a late arrival
		KAI_RELIEF_MAX_WAIT,          // maxWait expired, outgoing keeps the post
		KAI_RELIEF_TRANSFER_FAILED    // transfer refused, post uncovered
	};

	/// One post's relief state. Counters are per post and cumulative.
	struct SPostRelief
	{
		uint32 Cell;
		uint32 Spot;
		uint32 MaxWaitTicks;
		EReliefState State;
		uint32 Holder;                // current guard covering the post, 0 = none
		uint32 Incoming;              // expected incoming guard, 0 = no handover
		uint64 BoundaryTick;          // swap boundary of the active handover
		uint64 ArrivalTick;           // incoming arrival tick, 0 = not arrived
		uint64 DeadlineTick;          // BoundaryTick + MaxWaitTicks
		bool Late;                    // active handover arrived late
		uint32 LateIncomingCount;     // late or missing incoming reliefs
		uint32 MaxWaitCount;          // maxWait expiries with the outgoing holding
		uint32 SwapCount;             // successful transfers

		SPostRelief()
			: Cell(0)
			, Spot(0)
			, MaxWaitTicks(0)
			, State(KAI_RELIEF_UNCOVERED)
			, Holder(0)
			, Incoming(0)
			, BoundaryTick(0)
			, ArrivalTick(0)
			, DeadlineTick(0)
			, Late(false)
			, LateIncomingCount(0)
			, MaxWaitCount(0)
			, SwapCount(0)
		{
		}
	};

	/// Event emitted by update() for a swap, maxWait expiry or failed transfer.
	struct SReliefEvent
	{
		uint32 PostId;
		EReliefEvent Event;
		uint32 Outgoing;
		uint32 Incoming;
		bool Late;
		uint64 Tick;

		SReliefEvent()
			: PostId(0)
			, Event(KAI_RELIEF_NONE)
			, Outgoing(0)
			, Incoming(0)
			, Late(false)
			, Tick(0)
		{
		}
	};

	class CKaiReliefPosts
	{
	public:
		CKaiReliefPosts();

		/// Register a post (load time). False for id 0, invalid ids or a
		/// duplicate post id.
		bool addPost(uint32 postId, uint32 cell, uint32 spot, uint32 maxWaitTicks);

		/// Register every post of a compiled post table (ids 1..postCount).
		void configure(const KAI_SCHEDULE::SKaiPostTable &posts);

		bool hasPost(uint32 postId) const;
		size_t postCount() const { return _Posts.size(); }
		const SPostRelief *post(uint32 postId) const;
		EReliefState state(uint32 postId) const;
		uint32 holder(uint32 postId) const;
		uint32 incoming(uint32 postId) const;
		uint64 boundaryTick(uint32 postId) const;
		uint32 lateIncoming(uint32 postId) const;
		uint32 maxWaitExpired(uint32 postId) const;
		uint32 swaps(uint32 postId) const;

		uint32 lateIncomingTotal() const;
		uint32 maxWaitExpiredTotal() const;
		uint32 swapsTotal() const;

		/// Start a handover on a post. The outgoing guard must hold the
		/// post spot with an active lease at nowTick. Rejected for unknown
		/// post, zero or equal aliases, or when a handover is already
		/// pending on the post. The post state becomes COVERED.
		bool beginRelief(uint32 postId, uint32 outgoingAlias, uint32 incomingAlias,
			uint64 boundaryTick, uint64 nowTick, const KAI_FREEPOINT::CKaiFreepoints &spots);

		/// Incoming guard reached the post (destination_reached). Returns
		/// ARRIVED for an early/on-time arrival, LATE_ARRIVED for an arrival
		/// after the boundary inside maxWait, MAX_WAIT for an arrival after
		/// the maxWait deadline (outgoing keeps the post, counters set), and
		/// NONE for unknown, duplicate or unrelated aliases.
		EReliefEvent arrive(uint32 alias, uint64 tick);

		/// Advance handovers at nowTick: swap all arrived incoming guards at
		/// or after their boundary with CKaiFreepoints::transfer(), expire
		/// maxWait without arrival. Appends new events to `events` when not
		/// NULL and returns the number appended. leaseTicks is the incoming
		/// guard's new lease. Outgoing aliases are never released before the
		/// transfer succeeded.
		uint32 update(uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints &spots,
			std::vector<SReliefEvent> *events = NULL,
			uint32 leaseTicks = KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_LEASE_TICKS);

	private:
		std::map<uint32, SPostRelief> _Posts;

		SPostRelief *find(uint32 postId);
		const SPostRelief *find(uint32 postId) const;
	};

} // namespace KAI_RELIEF

#endif // KAI_RELIEF_H

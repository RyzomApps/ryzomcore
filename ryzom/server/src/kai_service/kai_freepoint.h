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

#ifndef KAI_FREEPOINT_H
#define KAI_FREEPOINT_H

#include "nel/misc/types_nl.h"

#include <vector>

/*
 * KAI freepoint occupancy (NPC-42)
 * ================================
 *
 * A freepoint is a named spot (seat, bench, bed, work post, meeting point)
 * inside a map cell. A spot can be held by one NPC at a time. Holding is a
 * lease: the owner claims the spot, the lease expires after leaseTicks unless
 * renewed while still held, and release happens on leave, on interruption or
 * lazily when the lease runs out.
 *
 *   - claim on arrival: the caller claims when the NPC reaches the spot (or
 *     right before it takes the seat), renews while it stays, releases on
 *     leave/interruption. A second owner is refused while the first lease is
 *     valid, so two NPCs never hold the same spot.
 *   - lazy expiry: reads (ownerOf, isHeldBy, findFreeSpot) and claim treat a
 *     spot whose lease ended (nowTick >= expiry) as free without a sweep.
 *     expire() and releaseAll() are optional housekeeping.
 *   - ticks are whatever monotonic clock the caller uses (game cycle or
 *     absolute Ryzom tick); only differences matter.
 *
 * Spots are registered once at load with addSpot(cell, spot); cell and spot
 * ids are plain uint32 (cell alias / waypoint alias or hash). Lookups use
 * binary search on sorted vectors, no hash map.
 */

namespace KAI_FREEPOINT
{

	const uint32 KAI_FREEPOINT_DEFAULT_LEASE_TICKS = 300; // 30 s at 0.1 s per tick
	const uint32 KAI_FREEPOINT_FREE = 0;                  // no owner

	enum EKaiClaimResult
	{
		KAI_CLAIM_OK = 0,       // spot was free or its lease had expired; now held
		KAI_CLAIM_RENEWED,      // the same owner held it; lease extended
		KAI_CLAIM_TAKEN,        // another owner holds a valid lease
		KAI_CLAIM_NO_SPOT,      // unknown cell or spot
		KAI_CLAIM_INVALID       // owner 0 or leaseTicks 0
	};

	class CKaiFreepoints
	{
	public:
		CKaiFreepoints();

		/// Register a spot in a cell (load time). False if it already exists
		/// or if the id is KAI_FREEPOINT_FREE.
		bool addSpot(uint32 cellId, uint32 spotId);

		/// Known spots of a cell (0 if the cell is unknown).
		size_t spotCount(uint32 cellId) const;
		/// Number of cells with at least one spot.
		size_t cellCount() const { return _Cells.size(); }

		/// Claim a spot for ownerAlias until nowTick + leaseTicks. A free or
		/// expired spot is taken; the same owner renews its lease; another
		/// owner holding a valid lease is refused.
		EKaiClaimResult claim(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick, uint32 leaseTicks = KAI_FREEPOINT_DEFAULT_LEASE_TICKS);

		/// Release a spot held by ownerAlias (leave, interrupt). Does not
		/// touch another owner's lease. True if the spot is free afterwards
		/// because of this call.
		bool release(uint32 cellId, uint32 spotId, uint32 ownerAlias);

		/// Release every spot held by ownerAlias (interrupt, despawn, expiry).
		/// Returns the number of spots cleared.
		uint32 releaseAll(uint32 ownerAlias);

		/// Renew the lease of ownerAlias if it still holds the spot, extending
		/// it to nowTick + leaseTicks. False if not owned by ownerAlias or the
		/// lease already expired.
		bool renew(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick, uint32 leaseTicks = KAI_FREEPOINT_DEFAULT_LEASE_TICKS);

		/// Owner of the spot at nowTick, or KAI_FREEPOINT_FREE when it is free
		/// or the lease has expired (lazy expiry, const).
		uint32 ownerOf(uint32 cellId, uint32 spotId, uint64 nowTick) const;

		/// True when ownerAlias holds a valid lease on the spot at nowTick.
		bool isHeldBy(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick) const;

		/// First spot of the cell (ascending spot id) that is free or expired
		/// at nowTick, or held by ownerAlias. False if the cell is full.
		bool findFreeSpot(uint32 cellId, uint32 ownerAlias, uint64 nowTick, uint32 &spotIdOut) const;

		/// Sweep expired leases in one cell (lazy expiry stays valid without
		/// this call). Returns the number of leases cleared.
		uint32 expire(uint32 cellId, uint64 nowTick);

	private:
		struct SSpot
		{
			uint32 SpotId;
			uint32 Owner;       // KAI_FREEPOINT_FREE when clear
			uint64 ExpiryTick;  // lease valid while nowTick < ExpiryTick
		};
		struct SCell
		{
			uint32 CellId;
			std::vector<SSpot> Spots; // sorted by SpotId
		};
		std::vector<SCell> _Cells; // sorted by CellId

		SCell *findCell(uint32 cellId);
		const SCell *findCell(uint32 cellId) const;
		static SSpot *findSpot(SCell &cell, uint32 spotId);
		static const SSpot *findSpot(const SCell &cell, uint32 spotId);
		static bool leaseValid(const SSpot &spot, uint64 nowTick)
		{
			return spot.Owner != KAI_FREEPOINT_FREE && nowTick < spot.ExpiryTick;
		}
	};

} // namespace KAI_FREEPOINT

#endif // KAI_FREEPOINT_H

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
 * KAI freepoint occupancy (NPC-42, NPC-66)
 * ========================================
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
 *   - retention grace (NPC-66): when the lease ends, by release (leave,
 *     interrupt) or by running out, the spot stays reserved for its last
 *     owner for graceTicks. During grace no other owner can claim it and the
 *     previous owner can claim it again, so a passer-by does not steal a seat
 *     that was just left. graceTicks 0 frees the spot at once. After the
 *     grace the spot is free lazily.
 *   - lazy expiry: reads (ownerOf, isHeldBy, isReservedBy, findFreeSpot) and
 *     claim treat a spot whose lease and grace ended as free without a
 *     sweep. expire() and releaseAll() are optional housekeeping.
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
	const uint32 KAI_FREEPOINT_DEFAULT_GRACE_TICKS = 300; // 30 s spot retention after leave/expiry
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
		/// True when the cell has a spot with this id (NPC-103 claimability check).
		bool hasSpot(uint32 cellId, uint32 spotId) const;
		/// Number of cells with at least one spot.
		size_t cellCount() const { return _Cells.size(); }

		/// Claim a spot for ownerAlias until nowTick + leaseTicks. A free spot
		/// is taken; the same owner (holding it or inside its retention grace)
		/// gets the lease extended; another owner holding a valid lease or
		/// inside its grace window is refused. graceTicks is the retention
		/// applied when the lease ends, whether it is released or runs out.
		EKaiClaimResult claim(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick, uint32 leaseTicks = KAI_FREEPOINT_DEFAULT_LEASE_TICKS, uint32 graceTicks = KAI_FREEPOINT_DEFAULT_GRACE_TICKS);

		/// Move ownership of a held spot directly from one owner to another
		/// without grace and without an unlocked moment (NPC-119): the spot
		/// never has KAI_FREEPOINT_FREE between the two leases. Refused when
		/// fromAlias does not hold an active lease at nowTick, when either
		/// alias is KAI_FREEPOINT_FREE or both are equal, when leaseTicks is
		/// 0, or when the cell or spot is unknown. The new owner holds until
		/// nowTick + leaseTicks with grace 0.
		bool transfer(uint32 cellId, uint32 spotId, uint32 fromAlias, uint32 toAlias, uint64 nowTick, uint32 leaseTicks);

		/// Leave the spot held by ownerAlias at nowTick (leave, interrupt):
		/// the lease ends and the spot stays reserved for ownerAlias until
		/// nowTick + graceTicks (graceTicks 0 frees it at once). True if
		/// ownerAlias held an active lease and it was released; false if not
		/// the owner, unknown spot, or no active lease (already released or
		/// the lease already ran out into its grace).
		bool release(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick, uint32 graceTicks = KAI_FREEPOINT_DEFAULT_GRACE_TICKS);

		/// Release every spot actively held by ownerAlias at nowTick
		/// (interrupt, despawn); each goes into retention grace for
		/// graceTicks. Spots already in retention stay as they are. Returns
		/// the number of released leases.
		uint32 releaseAll(uint32 ownerAlias, uint64 nowTick, uint32 graceTicks = KAI_FREEPOINT_DEFAULT_GRACE_TICKS);

		/// Renew the lease of ownerAlias if it still holds the spot (active
		/// lease, not grace), extending it to nowTick + leaseTicks. False if
		/// not owned by ownerAlias, in grace, or the lease already expired.
		bool renew(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick, uint32 leaseTicks = KAI_FREEPOINT_DEFAULT_LEASE_TICKS);

		/// Owner of the spot at nowTick (held or reserved in grace), or
		/// KAI_FREEPOINT_FREE when the spot is free (lazy expiry, const).
		uint32 ownerOf(uint32 cellId, uint32 spotId, uint64 nowTick) const;

		/// True when ownerAlias holds an active lease on the spot at nowTick
		/// (false during retention grace).
		bool isHeldBy(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick) const;

		/// True when ownerAlias holds the spot or its retention grace at
		/// nowTick.
		bool isReservedBy(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick) const;

		/// First spot of the cell (ascending spot id) that is free at nowTick
		/// or reserved by ownerAlias (held or in grace). False if the cell is
		/// full.
		bool findFreeSpot(uint32 cellId, uint32 ownerAlias, uint64 nowTick, uint32 &spotIdOut) const;

		/// Sweep spots whose lease and retention grace ended in one cell
		/// (lazy expiry stays valid without this call). Returns the number of
		/// spots cleared.
		uint32 expire(uint32 cellId, uint64 nowTick);

	private:
		struct SSpot
		{
			uint32 SpotId;
			uint32 Owner;       // KAI_FREEPOINT_FREE when clear; last owner while held or in grace
			uint64 ExpiryTick;  // lease valid while nowTick < ExpiryTick
			uint32 GraceTicks;  // retention after ExpiryTick (release or natural lease expiry)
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
		static uint64 reservationEnd(const SSpot &spot)
		{
			return spot.ExpiryTick + (uint64)spot.GraceTicks;
		}
		static bool reserved(const SSpot &spot, uint64 nowTick)
		{
			return spot.Owner != KAI_FREEPOINT_FREE && nowTick < reservationEnd(spot);
		}
	};

} // namespace KAI_FREEPOINT

#endif // KAI_FREEPOINT_H

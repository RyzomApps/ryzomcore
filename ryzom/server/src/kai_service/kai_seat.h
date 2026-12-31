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

#ifndef KAI_SEAT_H
#define KAI_SEAT_H

#include "nel/misc/types_nl.h"

#include "kai_freepoint.h"

#include <map>
#include <string>
#include <vector>

/*
 * KAI fire seat rings (NPC-214)
 * =============================
 *
 * Routine sit slots must never place an NPC on the fire/brazier waypoint
 * itself. Seat waypoints are named `<fire>_seat_<N>` where `<fire>` is an
 * existing waypoint (for example wp_campfire_seat_2). The runtime builds a
 * ring per fire from the waypoint table and routes every sit slot that
 * targets a fire to a free seat of that ring, held through the freepoint
 * lease system: one seat per NPC, released on leave or slot end.
 *
 * When the ring is full at peak time the sitter stands on a deterministic
 * fallback circle around the fire instead, never on the fire spot.
 */

namespace KAI_SEAT
{
	const uint32 KAI_SEAT_MAX_SEAT_NUMBER = 65535;
	// Overflow circle radius when a seat ring is full at peak time.
	const double KAI_SEAT_FALLBACK_RADIUS = 5.5;

	/// Split a seat waypoint name `<fire>_seat_<N>` into the fire name and
	/// the seat number (1..KAI_SEAT_MAX_SEAT_NUMBER). False when the name is
	/// not a seat name.
	bool parseSeatName(const std::string &name, std::string &fireNameOut, uint32 &seatNumOut);

	/// Build the seat rings from a waypoint name list: every fire name that
	/// itself is a waypoint maps to its ascending seat numbers. A seat whose
	/// fire name is not in the list is ignored.
	std::map<std::string, std::vector<uint32> > buildSeatRings(const std::vector<std::string> &names);

	/// Lease ticks for one sit slot: minutes from the current minute to the
	/// slot end, plus the routine jitter window and a 5 minute buffer, times
	/// ticksPerMinute; at least one minute of ticks.
	uint32 seatLeaseTicks(uint16 slotTo, uint16 minuteOfDay, uint16 jitterMinutes, uint32 ticksPerMinute);

	/// Register the ring spots in `spots` (idempotent) and claim a free seat
	/// for ownerAlias until nowTick + leaseTicks with grace 0. A seat already
	/// held by ownerAlias is renewed. False when no seat of the ring is free.
	bool pickSeat(const std::vector<uint32> &ring, uint32 cellId, uint32 ownerAlias, uint64 nowTick,
		uint32 leaseTicks, KAI_FREEPOINT::CKaiFreepoints &spots, uint32 &seatNumOut);

	/// Deterministic overflow spot when the ring is full: a point on the
	/// circle of radius metres around the fire, angle derived from the owner
	/// alias, so two overflow sitters of the same fire get different angles.
	void fallbackSeatPoint(double fireX, double fireY, double radius, uint32 ownerAlias,
		double &xOut, double &yOut);
}

#endif // KAI_SEAT_H

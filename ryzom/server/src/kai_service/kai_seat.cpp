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

#include "kai_seat.h"

#include <algorithm>
#include <cmath>

namespace KAI_SEAT
{

bool parseSeatName(const std::string &name, std::string &fireNameOut, uint32 &seatNumOut)
{
	const std::string suffix = "_seat_";
	const size_t pos = name.rfind(suffix);
	if (pos == std::string::npos)
		return false;
	// digits after the suffix, no leading zero, seat number 1..max
	const std::string numPart = name.substr(pos + suffix.size());
	if (numPart.empty() || numPart.size() > 5)
		return false;
	uint32 value = 0;
	for (size_t i = 0; i < numPart.size(); ++i)
	{
		const char c = numPart[i];
		if (c < '0' || c > '9')
			return false;
		value = value * 10u + (uint32)(c - '0');
		if (value > KAI_SEAT_MAX_SEAT_NUMBER)
			return false;
	}
	if (numPart[0] == '0')
		return false;
	fireNameOut = name.substr(0, pos);
	if (fireNameOut.empty())
		return false;
	seatNumOut = value;
	return true;
}

std::map<std::string, std::vector<uint32> > buildSeatRings(const std::vector<std::string> &names)
{
	std::map<std::string, std::vector<uint32> > rings;
	for (size_t i = 0; i < names.size(); ++i)
	{
		std::string fireName;
		uint32 seatNum = 0;
		if (!parseSeatName(names[i], fireName, seatNum))
			continue;
		// the fire must be a waypoint of the same table
		bool fireKnown = false;
		for (size_t j = 0; j < names.size(); ++j)
		{
			if (names[j] == fireName)
			{
				fireKnown = true;
				break;
			}
		}
		if (!fireKnown)
			continue;
		std::vector<uint32> &ring = rings[fireName];
		bool dup = false;
		for (size_t k = 0; k < ring.size(); ++k)
		{
			if (ring[k] == seatNum)
			{
				dup = true;
				break;
			}
		}
		if (!dup)
			ring.push_back(seatNum);
	}
	for (std::map<std::string, std::vector<uint32> >::iterator it = rings.begin(); it != rings.end(); ++it)
		std::sort(it->second.begin(), it->second.end());
	return rings;
}

uint32 seatLeaseTicks(uint16 slotTo, uint16 minuteOfDay, uint16 jitterMinutes, uint32 ticksPerMinute)
{
	// minutes until the slot ends; a clock past the slot end keeps the floor
	uint32 minutesLeft = slotTo > minuteOfDay ? (uint32)(slotTo - minuteOfDay) : 0;
	const uint32 minutes = minutesLeft + (uint32)jitterMinutes + 5;
	const uint64 ticks = (uint64)minutes * ticksPerMinute;
	const uint64 floor = ticksPerMinute > 0 ? ticksPerMinute : 1;
	uint64 clamped = ticks < floor ? floor : ticks;
	if (clamped > 0xFFFFFFFFu)
		clamped = 0xFFFFFFFFu;
	return (uint32)clamped;
}

bool pickSeat(const std::vector<uint32> &ring, uint32 cellId, uint32 ownerAlias, uint64 nowTick,
	uint32 leaseTicks, KAI_FREEPOINT::CKaiFreepoints &spots, uint32 &seatNumOut)
{
	if (ownerAlias == KAI_FREEPOINT::KAI_FREEPOINT_FREE || leaseTicks == 0)
		return false;
	for (size_t i = 0; i < ring.size(); ++i)
		spots.addSpot(cellId, ring[i]);
	uint32 spotId = KAI_FREEPOINT::KAI_FREEPOINT_FREE;
	if (!spots.findFreeSpot(cellId, ownerAlias, nowTick, spotId))
		return false;
	const KAI_FREEPOINT::EKaiClaimResult claimed = spots.claim(cellId, spotId, ownerAlias, nowTick, leaseTicks, 0);
	if (claimed != KAI_FREEPOINT::KAI_CLAIM_OK && claimed != KAI_FREEPOINT::KAI_CLAIM_RENEWED)
		return false;
	seatNumOut = spotId;
	return true;
}

void fallbackSeatPoint(double fireX, double fireY, double radius, uint32 ownerAlias,
	double &xOut, double &yOut)
{
	// deterministic angle per owner alias (golden-ratio multiplier spreads
	// consecutive aliases over the circle instead of clustering them)
	const double pi = 3.14159265358979323846;
	const uint32 angleDeg = (uint32)(((uint64)ownerAlias * 2654435761u) % 360u);
	const double angleRad = (double)angleDeg * (pi / 180.0);
	xOut = fireX + radius * std::cos(angleRad);
	yOut = fireY + radius * std::sin(angleRad);
}

} // namespace KAI_SEAT

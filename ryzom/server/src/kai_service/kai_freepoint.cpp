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

#include "stdpch.h"
#include "kai_freepoint.h"

using namespace std;

namespace KAI_FREEPOINT
{

CKaiFreepoints::CKaiFreepoints()
{
}

CKaiFreepoints::SCell *CKaiFreepoints::findCell(uint32 cellId)
{
	size_t lo = 0;
	size_t hi = _Cells.size();
	while (lo < hi)
	{
		const size_t mid = lo + (hi - lo) / 2;
		if (_Cells[mid].CellId < cellId)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (lo < _Cells.size() && _Cells[lo].CellId == cellId)
		return &_Cells[lo];
	return NULL;
}

const CKaiFreepoints::SCell *CKaiFreepoints::findCell(uint32 cellId) const
{
	size_t lo = 0;
	size_t hi = _Cells.size();
	while (lo < hi)
	{
		const size_t mid = lo + (hi - lo) / 2;
		if (_Cells[mid].CellId < cellId)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (lo < _Cells.size() && _Cells[lo].CellId == cellId)
		return &_Cells[lo];
	return NULL;
}

CKaiFreepoints::SSpot *CKaiFreepoints::findSpot(SCell &cell, uint32 spotId)
{
	size_t lo = 0;
	size_t hi = cell.Spots.size();
	while (lo < hi)
	{
		const size_t mid = lo + (hi - lo) / 2;
		if (cell.Spots[mid].SpotId < spotId)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (lo < cell.Spots.size() && cell.Spots[lo].SpotId == spotId)
		return &cell.Spots[lo];
	return NULL;
}

const CKaiFreepoints::SSpot *CKaiFreepoints::findSpot(const SCell &cell, uint32 spotId)
{
	size_t lo = 0;
	size_t hi = cell.Spots.size();
	while (lo < hi)
	{
		const size_t mid = lo + (hi - lo) / 2;
		if (cell.Spots[mid].SpotId < spotId)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (lo < cell.Spots.size() && cell.Spots[lo].SpotId == spotId)
		return &cell.Spots[lo];
	return NULL;
}

bool CKaiFreepoints::addSpot(uint32 cellId, uint32 spotId)
{
	if (spotId == KAI_FREEPOINT_FREE)
		return false;

	SCell *cell = findCell(cellId);
	if (cell == NULL)
	{
		SCell newCell;
		newCell.CellId = cellId;
		_Cells.push_back(newCell);
		// Keep the cell list sorted by id (cells are added at load time).
		size_t pos = _Cells.size() - 1;
		while (pos > 0 && _Cells[pos - 1].CellId > _Cells[pos].CellId)
		{
			swap(_Cells[pos - 1], _Cells[pos]);
			--pos;
		}
		cell = &_Cells[pos];
	}

	if (findSpot(*cell, spotId) != NULL)
		return false;

	SSpot spot;
	spot.SpotId = spotId;
	spot.Owner = KAI_FREEPOINT_FREE;
	spot.ExpiryTick = 0;
	spot.GraceTicks = 0;
	cell->Spots.push_back(spot);
	// Keep the spot list sorted by id.
	size_t pos = cell->Spots.size() - 1;
	while (pos > 0 && cell->Spots[pos - 1].SpotId > cell->Spots[pos].SpotId)
	{
		swap(cell->Spots[pos - 1], cell->Spots[pos]);
		--pos;
	}
	return true;
}

size_t CKaiFreepoints::spotCount(uint32 cellId) const
{
	const SCell *cell = findCell(cellId);
	return cell == NULL ? 0 : cell->Spots.size();
}

EKaiClaimResult CKaiFreepoints::claim(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick, uint32 leaseTicks, uint32 graceTicks)
{
	if (ownerAlias == KAI_FREEPOINT_FREE || leaseTicks == 0)
		return KAI_CLAIM_INVALID;

	SCell *cell = findCell(cellId);
	if (cell == NULL)
		return KAI_CLAIM_NO_SPOT;
	SSpot *spot = findSpot(*cell, spotId);
	if (spot == NULL)
		return KAI_CLAIM_NO_SPOT;

	// A valid lease or a running retention grace blocks other owners.
	if (reserved(*spot, nowTick))
	{
		if (spot->Owner != ownerAlias)
			return KAI_CLAIM_TAKEN;
		// Same owner: holding or returning inside the grace window.
		spot->ExpiryTick = nowTick + (uint64)leaseTicks;
		spot->GraceTicks = graceTicks;
		return KAI_CLAIM_RENEWED;
	}

	spot->Owner = ownerAlias;
	spot->ExpiryTick = nowTick + (uint64)leaseTicks;
	spot->GraceTicks = graceTicks;
	return KAI_CLAIM_OK;
}

bool CKaiFreepoints::transfer(uint32 cellId, uint32 spotId, uint32 fromAlias, uint32 toAlias, uint64 nowTick, uint32 leaseTicks)
{
	if (fromAlias == KAI_FREEPOINT_FREE || toAlias == KAI_FREEPOINT_FREE || fromAlias == toAlias || leaseTicks == 0)
		return false;

	SCell *cell = findCell(cellId);
	if (cell == NULL)
		return false;
	SSpot *spot = findSpot(*cell, spotId);
	if (spot == NULL)
		return false;
	// The outgoing owner must hold an active lease, not grace or none.
	if (spot->Owner != fromAlias || !leaseValid(*spot, nowTick))
		return false;

	// One owner assignment, no free in between, no grace for either side.
	spot->Owner = toAlias;
	spot->ExpiryTick = nowTick + (uint64)leaseTicks;
	spot->GraceTicks = 0;
	return true;
}

bool CKaiFreepoints::release(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick, uint32 graceTicks)
{
	if (ownerAlias == KAI_FREEPOINT_FREE)
		return false;

	SCell *cell = findCell(cellId);
	if (cell == NULL)
		return false;
	SSpot *spot = findSpot(*cell, spotId);
	if (spot == NULL || spot->Owner != ownerAlias)
		return false;
	if (!leaseValid(*spot, nowTick))
		return false; // already released, or the lease ran out into its grace

	// End the held lease now; the spot stays reserved for the same owner
	// until nowTick + graceTicks (lazy expiry, no sweep needed).
	spot->ExpiryTick = nowTick;
	spot->GraceTicks = graceTicks;
	if (graceTicks == 0)
	{
		spot->Owner = KAI_FREEPOINT_FREE;
		spot->ExpiryTick = 0;
	}
	return true;
}

uint32 CKaiFreepoints::releaseAll(uint32 ownerAlias, uint64 nowTick, uint32 graceTicks)
{
	if (ownerAlias == KAI_FREEPOINT_FREE)
		return 0;

	uint32 released = 0;
	for (size_t c = 0; c < _Cells.size(); ++c)
	{
		SCell &cell = _Cells[c];
		for (size_t s = 0; s < cell.Spots.size(); ++s)
		{
			SSpot &spot = cell.Spots[s];
			if (spot.Owner != ownerAlias || !leaseValid(spot, nowTick))
				continue;
			++released;
			spot.ExpiryTick = nowTick;
			spot.GraceTicks = graceTicks;
			if (graceTicks == 0)
			{
				spot.Owner = KAI_FREEPOINT_FREE;
				spot.ExpiryTick = 0;
			}
		}
	}
	return released;
}

bool CKaiFreepoints::renew(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick, uint32 leaseTicks)
{
	if (ownerAlias == KAI_FREEPOINT_FREE || leaseTicks == 0)
		return false;

	SCell *cell = findCell(cellId);
	if (cell == NULL)
		return false;
	SSpot *spot = findSpot(*cell, spotId);
	if (spot == NULL)
		return false;

	if (!leaseValid(*spot, nowTick) || spot->Owner != ownerAlias)
		return false;
	spot->ExpiryTick = nowTick + (uint64)leaseTicks;
	return true;
}

bool CKaiFreepoints::hasSpot(uint32 cellId, uint32 spotId) const
{
	const SCell *cell = findCell(cellId);
	return cell != NULL && findSpot(*cell, spotId) != NULL;
}

uint32 CKaiFreepoints::ownerOf(uint32 cellId, uint32 spotId, uint64 nowTick) const
{
	const SCell *cell = findCell(cellId);
	if (cell == NULL)
		return KAI_FREEPOINT_FREE;
	const SSpot *spot = findSpot(*cell, spotId);
	if (spot == NULL || !reserved(*spot, nowTick))
		return KAI_FREEPOINT_FREE;
	return spot->Owner;
}

bool CKaiFreepoints::isHeldBy(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick) const
{
	if (ownerAlias == KAI_FREEPOINT_FREE)
		return false;
	const SCell *cell = findCell(cellId);
	if (cell == NULL)
		return false;
	const SSpot *spot = findSpot(*cell, spotId);
	return spot != NULL && spot->Owner == ownerAlias && leaseValid(*spot, nowTick);
}

bool CKaiFreepoints::isReservedBy(uint32 cellId, uint32 spotId, uint32 ownerAlias, uint64 nowTick) const
{
	if (ownerAlias == KAI_FREEPOINT_FREE)
		return false;
	const SCell *cell = findCell(cellId);
	if (cell == NULL)
		return false;
	const SSpot *spot = findSpot(*cell, spotId);
	return spot != NULL && spot->Owner == ownerAlias && reserved(*spot, nowTick);
}

bool CKaiFreepoints::findFreeSpot(uint32 cellId, uint32 ownerAlias, uint64 nowTick, uint32 &spotIdOut) const
{
	const SCell *cell = findCell(cellId);
	if (cell == NULL)
		return false;
	for (size_t s = 0; s < cell->Spots.size(); ++s)
	{
		const SSpot &spot = cell->Spots[s];
		if (!reserved(spot, nowTick) || (ownerAlias != KAI_FREEPOINT_FREE && spot.Owner == ownerAlias))
		{
			spotIdOut = spot.SpotId;
			return true;
		}
	}
	return false;
}

uint32 CKaiFreepoints::expire(uint32 cellId, uint64 nowTick)
{
	SCell *cell = findCell(cellId);
	if (cell == NULL)
		return 0;

	uint32 cleared = 0;
	for (size_t s = 0; s < cell->Spots.size(); ++s)
	{
		SSpot &spot = cell->Spots[s];
		if (spot.Owner != KAI_FREEPOINT_FREE && nowTick >= reservationEnd(spot))
		{
			spot.Owner = KAI_FREEPOINT_FREE;
			spot.ExpiryTick = 0;
			spot.GraceTicks = 0;
			++cleared;
		}
	}
	return cleared;
}

} // namespace KAI_FREEPOINT

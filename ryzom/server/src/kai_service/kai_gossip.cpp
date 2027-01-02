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
#include "kai_gossip.h"

#include "nel/misc/mem_stream.h"

using namespace std;

namespace KAI_GOSSIP
{

CKaiGossip::CKaiGossip(uint64 dayTicks, uint32 maxEntries, sint32 decayPerDay)
	: _DayTicks(dayTicks ? dayTicks : 43200),
	  _MaxEntries(maxEntries ? maxEntries : KAI_GOSSIP_DEFAULT_MAX_ENTRIES),
	  _DecayPerDay(decayPerDay > 0 ? decayPerDay : KAI_GOSSIP_DECAY)
{
}

size_t CKaiGossip::findIndex(uint32 playerId) const
{
	size_t lo = 0;
	size_t hi = _Entries.size();
	while (lo < hi)
	{
		const size_t mid = lo + (hi - lo) / 2;
		if (_Entries[mid].PlayerId < playerId)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo;
}

sint32 CKaiGossip::decayEntry(SGossipEntry &entry, uint64 nowTick) const
{
	if (nowTick > entry.LastWriteTick && _DayTicks > 0)
	{
		const uint64 daysFaded = (nowTick - entry.LastWriteTick) / _DayTicks;
		if (daysFaded > 0)
		{
			const sint64 loss = (sint64)daysFaded * _DecayPerDay;
			const sint64 score = entry.Score;
			if (score > 0)
				entry.Score = (sint32)std::max(sint64(0), score - loss);
			else if (score < 0)
				entry.Score = (sint32)std::min(sint64(0), score + loss);
			// the stored score is now the score at the advanced tick, so
			// repeated reads never decay the same whole day twice
			entry.LastWriteTick += daysFaded * _DayTicks;
		}
	}
	return entry.Score;
}

void CKaiGossip::evictWeakest()
{
	if (_Entries.empty())
		return;
	size_t weakest = 0;
	for (size_t i = 1; i < _Entries.size(); ++i)
	{
		const sint32 a = std::abs(_Entries[i].Score);
		const sint32 b = std::abs(_Entries[weakest].Score);
		if (a < b || (a == b && _Entries[i].LastWriteTick < _Entries[weakest].LastWriteTick))
			weakest = i;
	}
	_Entries.erase(_Entries.begin() + weakest);
}

sint32 CKaiGossip::addScore(uint32 playerId, sint32 delta, uint64 nowTick)
{
	if (delta == 0)
	{
		// no-op writes must not mint impressions; just read the state
		return scoreOf(playerId, nowTick);
	}

	size_t index = findIndex(playerId);
	if (index < _Entries.size() && _Entries[index].PlayerId == playerId)
	{
		sint32 score = decayEntry(_Entries[index], nowTick);
		score += delta;
		if (score > (sint32)KAI_GOSSIP_MAX_SCORE)
			score = (sint32)KAI_GOSSIP_MAX_SCORE;
		else if (score < -(sint32)KAI_GOSSIP_MAX_SCORE)
			score = -(sint32)KAI_GOSSIP_MAX_SCORE;
		if (score == 0)
		{
			// exactly forgiven or balanced out: the NPC forgets the player
			_Entries.erase(_Entries.begin() + index);
			return 0;
		}
		_Entries[index].Score = score;
		_Entries[index].LastWriteTick = nowTick;
		return score;
	}

	// new impression: a fresh entry with the clamped delta
	const sint32 clamped = std::max(-(sint32)KAI_GOSSIP_MAX_SCORE,
	                                 std::min((sint32)KAI_GOSSIP_MAX_SCORE, delta));
	if (clamped == 0)
		return 0;
	if (_Entries.size() >= _MaxEntries)
		evictWeakest();
	index = findIndex(playerId); // re-find after the erase moved indexes
	_Entries.insert(_Entries.begin() + index, SGossipEntry(playerId, clamped, nowTick));
	return clamped;
}

sint32 CKaiGossip::scoreOf(uint32 playerId, uint64 nowTick)
{
	const size_t index = findIndex(playerId);
	if (index >= _Entries.size() || _Entries[index].PlayerId != playerId)
		return 0;
	const sint32 score = decayEntry(_Entries[index], nowTick);
	if (score == 0)
		_Entries.erase(_Entries.begin() + index); // lazy forget
	return score;
}

bool CKaiGossip::hasImpression(uint32 playerId, uint64 nowTick)
{
	return scoreOf(playerId, nowTick) != 0;
}

void CKaiGossip::forget(uint32 playerId)
{
	const size_t index = findIndex(playerId);
	if (index < _Entries.size() && _Entries[index].PlayerId == playerId)
		_Entries.erase(_Entries.begin() + index);
}

std::vector<SGossipEntry> CKaiGossip::collectRumors(uint64 nowTick) const
{
	std::vector<SGossipEntry> rumors;
	for (size_t i = 0; i < _Entries.size(); ++i)
	{
		// decay on a copy: collecting must not age or change the NPC's own
		// memory (decayEntry only mutates the entry it is handed)
		SGossipEntry entry = _Entries[i];
		const sint32 score = decayEntry(entry, nowTick);
		if (score == 0 || entry.Hop >= KAI_GOSSIP_MAX_HOPS)
			continue; // forgotten, or already relayed too far to pass on
		// each retelling costs: stamp the hearsay penalty into the copy
		sint32 hearsay = score;
		if (hearsay > 0)
			hearsay = std::max(sint32(0), hearsay - KAI_GOSSIP_HEARSAY_PENALTY);
		else
			hearsay = std::min(sint32(0), hearsay + KAI_GOSSIP_HEARSAY_PENALTY);
		if (hearsay == 0)
			continue; // a report this weak is not worth repeating
		rumors.push_back(SGossipEntry(entry.PlayerId, hearsay, nowTick, entry.Hop + 1));
	}
	return rumors;
}

sint32 CKaiGossip::mergeRumor(SGossipEntry &current, const SGossipEntry &rumor) const
{
	// what the NPC saw itself always beats hearsay: a witnessed entry has
	// hop 0 and every heard entry arrives at a strictly higher hop, so a
	// report can never overwrite or echo its way back into a witness
	if (rumor.Hop > current.Hop)
		return current.Score;
	// rumor.Hop <= current.Hop: the hearsay closer to the witness wins
	// outright; between equally far paths the dominant impression wins and
	// the fresher one stamps the time
	if (rumor.Hop < current.Hop || std::abs(rumor.Score) >= std::abs(current.Score))
	{
		current.Score = rumor.Score;
		if (rumor.LastWriteTick > current.LastWriteTick)
			current.LastWriteTick = rumor.LastWriteTick;
		current.Hop = rumor.Hop; // the shorter (or equal) path is the kept one
	}
	return current.Score;
}

uint32 CKaiGossip::applyRumors(const std::vector<SGossipEntry> &rumors, uint64 nowTick)
{
	uint32 changed = 0;
	for (size_t i = 0; i < rumors.size(); ++i)
	{
		const SGossipEntry &rumor = rumors[i];
		if (rumor.Score == 0 || rumor.Hop == 0 || rumor.Hop > KAI_GOSSIP_MAX_HOPS)
			continue; // only genuine hearsay within the hop limit is heard
		if (rumor.PlayerId == 0 || rumor.PlayerId == (uint32)-1)
			continue; // reserved ids are never a player

		size_t index = findIndex(rumor.PlayerId);
		if (index < _Entries.size() && _Entries[index].PlayerId == rumor.PlayerId)
		{
			const sint32 before = decayEntry(_Entries[index], nowTick);
			const sint32 after = mergeRumor(_Entries[index], rumor);
			if (after != before)
				++changed;
			if (after == 0)
				_Entries.erase(_Entries.begin() + index); // lazy forget
			continue;
		}

		// new hearsay impression: only worth storing if it still counts
		sint32 score = rumor.Score;
		if (score > (sint32)KAI_GOSSIP_MAX_SCORE)
			score = (sint32)KAI_GOSSIP_MAX_SCORE;
		else if (score < -(sint32)KAI_GOSSIP_MAX_SCORE)
			score = -(sint32)KAI_GOSSIP_MAX_SCORE;
		if (score == 0)
			continue;
		if (_Entries.size() >= _MaxEntries)
			evictWeakest();
		index = findIndex(rumor.PlayerId); // re-find after the erase moved indexes
		_Entries.insert(_Entries.begin() + index, rumor);
		++changed;
	}
	return changed;
}

void CKaiGossip::clear()
{
	_Entries.clear();
}

void CKaiGossip::serialize(NLMISC::IStream &f) const
{
	// pack the frame into a plain mem stream (fixed-width integers), then
	// hand it over as one framed byte block (uint32 length + raw bytes) so
	// any IStream can carry it
	NLMISC::CMemStream frame;
	uint32 version = KAI_GOSSIP_SERIAL_VERSION;
	frame.serial(version);
	uint64 dayTicks = _DayTicks;
	frame.serial(dayTicks);
	uint32 count = (uint32)_Entries.size();
	frame.serial(count);
	for (size_t i = 0; i < _Entries.size(); ++i)
	{
		uint32 playerId = _Entries[i].PlayerId;
		sint32 score = _Entries[i].Score;
		uint64 lastWriteTick = _Entries[i].LastWriteTick;
		uint32 hop = _Entries[i].Hop;
		frame.serial(playerId);
		frame.serial(score);
		frame.serial(lastWriteTick);
		frame.serial(hop);
	}
	f.serialMemStream(frame);
}

bool CKaiGossip::unserialize(NLMISC::IStream &f)
{
	_Entries.clear();
	try
	{
		// framed byte block written by serialize(): uint32 length + raw bytes
		uint32 len = 0;
		f.serial(len);
		// guard before allocating: refuse implausible frame sizes
		if (len == 0 || len > KAI_GOSSIP_MAX_READ_BYTES)
			return false;
		std::vector<uint8> data(len);
		f.serialBuffer(&data[0], len);

		// parse the frame: a truncated frame makes the mem stream throw
		NLMISC::CMemStream frame(true);
		frame.fill(data.data(), len);
		uint32 version = 0;
		frame.serial(version);
		if (version != KAI_GOSSIP_SERIAL_VERSION)
			return false;
		uint64 dayTicks = 0;
		frame.serial(dayTicks);
		uint32 count = 0;
		frame.serial(count);
		// guard before allocating: refuse implausible entry counts
		if (count > KAI_GOSSIP_MAX_LOAD_ENTRIES)
			return false;
		_Entries.reserve(count);
		for (uint32 i = 0; i < count; ++i)
		{
			SGossipEntry entry;
			frame.serial(entry.PlayerId);
			frame.serial(entry.Score);
			frame.serial(entry.LastWriteTick);
			frame.serial(entry.Hop);
			if (entry.PlayerId == 0 || entry.PlayerId == (uint32)-1)
			{
				_Entries.clear();
				return false; // ids 0 and -1 are reserved, never a player
			}
			// the frame is untrusted data: a hop beyond the relay limit can
			// only ever mean "do not relay", clamp instead of trusting it
			if (entry.Hop > KAI_GOSSIP_MAX_HOPS)
				entry.Hop = KAI_GOSSIP_MAX_HOPS;
			_Entries.push_back(entry);
		}
		// the frame is data: restore the order the binary search needs and
		// let the first entry of an id win over later duplicates
		std::sort(_Entries.begin(), _Entries.end(),
		          [](const SGossipEntry &a, const SGossipEntry &b)
		          {
			          return a.PlayerId < b.PlayerId;
		          });
		_Entries.erase(std::unique(_Entries.begin(), _Entries.end(),
		                           [](const SGossipEntry &a, const SGossipEntry &b)
		                           {
			                           return a.PlayerId == b.PlayerId;
		                           }),
		               _Entries.end());
		if (dayTicks > 0)
			_DayTicks = dayTicks;
		// the saved data may have been written with a larger cap than now
		while (_Entries.size() > _MaxEntries)
			evictWeakest();
		return true;
	}
	catch (const NLMISC::EStream &)
	{
		// EInvalidDataStream (bad stream magic) and EStreamOverflow
		// (truncated frame) both mean: the data is broken, start with no gossip
		_Entries.clear();
		return false;
	}
}

sint32 pickGossipSpeechSpeaker(uint32 chancePercent, uint32 chanceRoll, uint32 sideRoll,
                               bool firstMuted, bool secondMuted)
{
	if (chancePercent == 0)
		return -1;
	// roll at or above the chance stays silent; 100 skips the roll entirely
	if (chancePercent < 100 && chanceRoll >= chancePercent)
		return -1;
	if (firstMuted && secondMuted)
		return -1;
	// coin flip between the pair; a muted side hands the line to the other
	if (sideRoll % 2 == 0)
		return firstMuted ? 1 : 0;
	return secondMuted ? 0 : 1;
}

}

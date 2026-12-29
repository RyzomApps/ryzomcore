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

#include "kai_relief.h"

using namespace std;

namespace KAI_RELIEF
{

sint16 kaiReliefShift(uint32 postId, uint32 ryzomDay, uint16 slotIndex, uint16 jitterMinutes)
{
	return KAI_SCHEDULE::kaiSlotJitterFor(postId, ryzomDay, slotIndex, jitterMinutes, KAI_SCHEDULE::KAI_HASH_STREAM_RELIEF);
}

uint16 kaiReliefBoundaryMinute(uint16 baseMinute, uint32 postId, uint32 ryzomDay, uint16 slotIndex, uint16 jitterMinutes)
{
	sint32 minute = (sint32)baseMinute + (sint32)kaiReliefShift(postId, ryzomDay, slotIndex, jitterMinutes);
	if (minute < 0)
		minute = 0;
	if (minute >= (sint32)KAI_SCHEDULE::KAI_MINUTES_PER_DAY)
		minute = (sint32)KAI_SCHEDULE::KAI_MINUTES_PER_DAY - 1;
	return (uint16)minute;
}

uint64 kaiReliefBoundaryTick(uint32 ryzomDay, uint16 baseMinute, uint32 postId, uint16 slotIndex, uint16 jitterMinutes)
{
	const uint16 minute = kaiReliefBoundaryMinute(baseMinute, postId, ryzomDay, slotIndex, jitterMinutes);
	return (uint64)ryzomDay * (uint64)KAI_SCHEDULE::KAI_DAY_IN_TICKS + (uint64)minute * (uint64)KAI_SCHEDULE::KAI_TICKS_PER_MINUTE;
}

CKaiReliefPosts::CKaiReliefPosts()
{
}

bool CKaiReliefPosts::addPost(uint32 postId, uint32 cell, uint32 spot, uint32 maxWaitTicks)
{
	if (postId == 0 || cell == 0 || spot == 0)
		return false;
	if (_Posts.find(postId) != _Posts.end())
		return false;
	SPostRelief post;
	post.Cell = cell;
	post.Spot = spot;
	post.MaxWaitTicks = maxWaitTicks;
	_Posts[postId] = post;
	return true;
}

void CKaiReliefPosts::configure(const KAI_SCHEDULE::SKaiPostTable &posts)
{
	for (size_t id = 1; id < posts.Posts.size(); ++id)
	{
		const KAI_SCHEDULE::SKaiPost &post = posts.Posts[id];
		addPost((uint32)id, post.Cell, post.Spot, post.MaxWaitTicks);
	}
}

bool CKaiReliefPosts::hasPost(uint32 postId) const
{
	return find(postId) != NULL;
}

const SPostRelief *CKaiReliefPosts::post(uint32 postId) const
{
	return find(postId);
}

EReliefState CKaiReliefPosts::state(uint32 postId) const
{
	const SPostRelief *post = find(postId);
	return post == NULL ? KAI_RELIEF_UNCOVERED : post->State;
}

uint32 CKaiReliefPosts::holder(uint32 postId) const
{
	const SPostRelief *post = find(postId);
	return post == NULL ? 0 : post->Holder;
}

uint32 CKaiReliefPosts::incoming(uint32 postId) const
{
	const SPostRelief *post = find(postId);
	return post == NULL ? 0 : post->Incoming;
}

uint64 CKaiReliefPosts::boundaryTick(uint32 postId) const
{
	const SPostRelief *post = find(postId);
	return post == NULL ? 0 : post->BoundaryTick;
}

uint32 CKaiReliefPosts::lateIncoming(uint32 postId) const
{
	const SPostRelief *post = find(postId);
	return post == NULL ? 0 : post->LateIncomingCount;
}

uint32 CKaiReliefPosts::maxWaitExpired(uint32 postId) const
{
	const SPostRelief *post = find(postId);
	return post == NULL ? 0 : post->MaxWaitCount;
}

uint32 CKaiReliefPosts::swaps(uint32 postId) const
{
	const SPostRelief *post = find(postId);
	return post == NULL ? 0 : post->SwapCount;
}

uint32 CKaiReliefPosts::lateIncomingTotal() const
{
	uint32 total = 0;
	for (map<uint32, SPostRelief>::const_iterator it = _Posts.begin(); it != _Posts.end(); ++it)
		total += it->second.LateIncomingCount;
	return total;
}

uint32 CKaiReliefPosts::maxWaitExpiredTotal() const
{
	uint32 total = 0;
	for (map<uint32, SPostRelief>::const_iterator it = _Posts.begin(); it != _Posts.end(); ++it)
		total += it->second.MaxWaitCount;
	return total;
}

uint32 CKaiReliefPosts::swapsTotal() const
{
	uint32 total = 0;
	for (map<uint32, SPostRelief>::const_iterator it = _Posts.begin(); it != _Posts.end(); ++it)
		total += it->second.SwapCount;
	return total;
}

bool CKaiReliefPosts::beginRelief(uint32 postId, uint32 outgoingAlias, uint32 incomingAlias,
	uint64 boundaryTick, uint64 nowTick, const KAI_FREEPOINT::CKaiFreepoints &spots)
{
	SPostRelief *post = find(postId);
	if (post == NULL)
		return false;
	if (outgoingAlias == 0 || incomingAlias == 0 || outgoingAlias == incomingAlias)
		return false;
	if (post->Incoming != 0)
		return false;
	if (!spots.isHeldBy(post->Cell, post->Spot, outgoingAlias, nowTick))
		return false;

	post->State = KAI_RELIEF_COVERED;
	post->Holder = outgoingAlias;
	post->Incoming = incomingAlias;
	post->BoundaryTick = boundaryTick;
	post->ArrivalTick = 0;
	post->DeadlineTick = boundaryTick + (uint64)post->MaxWaitTicks;
	post->Late = false;
	return true;
}

EReliefEvent CKaiReliefPosts::arrive(uint32 alias, uint64 tick)
{
	if (alias == 0)
		return KAI_RELIEF_NONE;
	for (map<uint32, SPostRelief>::iterator it = _Posts.begin(); it != _Posts.end(); ++it)
	{
		SPostRelief &post = it->second;
		if (post.Incoming == 0 || post.Incoming != alias)
			continue;
		if (post.ArrivalTick != 0)
			return KAI_RELIEF_NONE; // duplicate arrival
		if (tick > post.DeadlineTick)
		{
			// Too late for this relief: the outgoing guard keeps the post.
			++post.LateIncomingCount;
			++post.MaxWaitCount;
			post.State = post.Holder == 0 ? KAI_RELIEF_UNCOVERED : KAI_RELIEF_COVERED;
			post.Incoming = 0;
			post.BoundaryTick = 0;
			post.DeadlineTick = 0;
			post.ArrivalTick = 0;
			post.Late = false;
			return KAI_RELIEF_MAX_WAIT;
		}
		post.ArrivalTick = tick;
		if (tick < post.BoundaryTick)
		{
			post.State = KAI_RELIEF_INCOMING_WAITING;
			return KAI_RELIEF_ARRIVED;
		}
		post.State = KAI_RELIEF_SWAPPING;
		if (tick > post.BoundaryTick)
		{
			post.Late = true;
			++post.LateIncomingCount;
			return KAI_RELIEF_LATE_ARRIVED;
		}
		return KAI_RELIEF_ARRIVED;
	}
	return KAI_RELIEF_NONE;
}

uint32 CKaiReliefPosts::update(uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints &spots,
	vector<SReliefEvent> *events, uint32 leaseTicks)
{
	uint32 appended = 0;
	for (map<uint32, SPostRelief>::iterator it = _Posts.begin(); it != _Posts.end(); ++it)
	{
		SPostRelief &post = it->second;
		if (post.Incoming == 0)
			continue;

		if (post.ArrivalTick != 0)
		{
			if (nowTick < post.BoundaryTick)
			{
				if (post.State != KAI_RELIEF_INCOMING_WAITING)
					post.State = KAI_RELIEF_INCOMING_WAITING;
				continue;
			}
			post.State = KAI_RELIEF_SWAPPING;
			const uint32 outgoing = post.Holder;
			const uint32 incoming = post.Incoming;
			const bool late = post.Late;
			if (spots.transfer(post.Cell, post.Spot, outgoing, incoming, nowTick, leaseTicks))
			{
				post.Holder = incoming;
				post.Incoming = 0;
				post.BoundaryTick = 0;
				post.DeadlineTick = 0;
				post.ArrivalTick = 0;
				post.Late = false;
				post.State = KAI_RELIEF_COVERED;
				++post.SwapCount;
				if (events != NULL)
				{
					SReliefEvent event;
					event.PostId = it->first;
					event.Event = late ? KAI_RELIEF_LATE_SWAPPED : KAI_RELIEF_SWAPPED;
					event.Outgoing = outgoing;
					event.Incoming = incoming;
					event.Late = late;
					event.Tick = nowTick;
					events->push_back(event);
				}
				++appended;
			}
			else
			{
				// The outgoing guard no longer holds an active lease.
				post.Holder = 0;
				post.Incoming = 0;
				post.BoundaryTick = 0;
				post.DeadlineTick = 0;
				post.ArrivalTick = 0;
				post.Late = false;
				post.State = KAI_RELIEF_UNCOVERED;
				if (events != NULL)
				{
					SReliefEvent event;
					event.PostId = it->first;
					event.Event = KAI_RELIEF_TRANSFER_FAILED;
					event.Outgoing = outgoing;
					event.Incoming = incoming;
					event.Late = late;
					event.Tick = nowTick;
					events->push_back(event);
				}
				++appended;
			}
			continue;
		}

		// No arrival yet.
		if (nowTick < post.BoundaryTick)
			continue;
		if (nowTick >= post.DeadlineTick)
		{
			const uint32 outgoing = post.Holder;
			const uint32 incoming = post.Incoming;
			++post.LateIncomingCount;
			++post.MaxWaitCount;
			post.State = post.Holder == 0 ? KAI_RELIEF_UNCOVERED : KAI_RELIEF_COVERED;
			post.Incoming = 0;
			post.BoundaryTick = 0;
			post.DeadlineTick = 0;
			post.ArrivalTick = 0;
			post.Late = false;
			if (events != NULL)
			{
				SReliefEvent event;
				event.PostId = it->first;
				event.Event = KAI_RELIEF_MAX_WAIT;
				event.Outgoing = outgoing;
				event.Incoming = incoming;
				event.Late = false;
				event.Tick = nowTick;
				events->push_back(event);
			}
			++appended;
			continue;
		}
		post.State = KAI_RELIEF_SWAPPING;
	}
	return appended;
}

SPostRelief *CKaiReliefPosts::find(uint32 postId)
{
	map<uint32, SPostRelief>::iterator it = _Posts.find(postId);
	return it == _Posts.end() ? NULL : &it->second;
}

const SPostRelief *CKaiReliefPosts::find(uint32 postId) const
{
	map<uint32, SPostRelief>::const_iterator it = _Posts.find(postId);
	return it == _Posts.end() ? NULL : &it->second;
}

} // namespace KAI_RELIEF

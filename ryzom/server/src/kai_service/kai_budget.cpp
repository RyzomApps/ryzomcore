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
#include "kai_budget.h"

#include "nel/misc/time_nl.h"

using namespace std;
using namespace NLMISC;

// kai_budget CVars
CVariable<uint32> KaiBudgetQueueSize("kai_budget", "KaiBudgetQueueSize", "KAI: entry pool size of the tick budget queue", 4096, 1, false);
CVariable<uint32> KaiBudgetMicroseconds("kai_budget", "KaiBudgetMicroseconds", "KAI: microsecond budget for draining the tick budget queue per tick", 2000, 0, false);

CKaiBudgetQueue::CKaiBudgetQueue()
	: _Seq(0)
	, _Pending(0)
	, _Enqueued(0)
	, _Drained(0)
	, _Dropped(0)
	, _Processed(0)
{
}

void CKaiBudgetQueue::init(uint32 maxEntries)
{
	if (maxEntries == 0)
		maxEntries = KaiBudgetQueueSize.get();
	if (maxEntries > MaxEntries)
		maxEntries = MaxEntries;
	_Pool.resize(maxEntries);
	_FreeList.clear();
	_FreeList.reserve(maxEntries);
	for (uint32 i = maxEntries; i-- > 0;)
		_FreeList.push_back(i);
	_Queues.clear();
	_Seq = 0;
	_Pending = 0;
}

uint32 CKaiBudgetQueue::allocEntry()
{
	if (_FreeList.empty())
		return NilEntry;
	const uint32 index = _FreeList.back();
	_FreeList.pop_back();
	return index;
}

void CKaiBudgetQueue::freeEntry(uint32 index)
{
	_FreeList.push_back(index);
}

bool CKaiBudgetQueue::enqueue(uint32 instance, TKaiBudgetTask task, uint32 paramA, uint32 paramB)
{
	const uint32 index = allocEntry();
	if (index == NilEntry)
	{
		++_Dropped;
		return false;
	}
	TKaiBudgetEntry &entry = _Pool[index];
	entry.Instance = instance;
	entry.Task = task;
	entry.ParamA = paramA;
	entry.ParamB = paramB;
	entry.Seq = ++_Seq;
	entry.Next = NilEntry;

	SInstanceQueue &queue = _Queues[instance];
	if (queue.Tail != NilEntry)
		_Pool[queue.Tail].Next = index;
	else
		queue.Head = index;
	queue.Tail = index;
	++queue.Count;
	++_Pending;
	++_Enqueued;
	return true;
}

uint32 CKaiBudgetQueue::runBudget(uint32 budgetMicroseconds, IKaiBudgetHandler &handler)
{
	if (_Pending == 0)
		return 0;
	if (budgetMicroseconds == 0)
		budgetMicroseconds = KaiBudgetMicroseconds.get();

	const TTicks start = CPerformanceCounter::getPerformanceTime();
	uint32 taken = 0;
	bool progressed = true;
	while (_Pending != 0 && progressed)
	{
		progressed = false;
		// std::map order: instance keys ascending, deterministic round robin.
		for (map<uint32, SInstanceQueue>::iterator it = _Queues.begin(); it != _Queues.end();)
		{
			SInstanceQueue &queue = it->second;
			if (queue.Count == 0)
			{
				it = _Queues.erase(it);
				continue;
			}
			// Pop the oldest entry of this instance queue.
			const uint32 index = queue.Head;
			TKaiBudgetEntry &entry = _Pool[index];
			queue.Head = entry.Next;
			if (queue.Head == NilEntry)
				queue.Tail = NilEntry;
			--queue.Count;
			--_Pending;
			++_Drained;
			++taken;
			progressed = true;
			if (handler.processEntry(entry))
				++_Processed;
			else
				++_Dropped;
			freeEntry(index);

			// Budget check after every entry.
			const TTicks now = CPerformanceCounter::getPerformanceTime();
			const uint64 elapsedUs = (uint64)(CPerformanceCounter::ticksToSecond(now - start) * 1000000.0);
			if (elapsedUs >= budgetMicroseconds)
				return taken;
		}
	}
	return taken;
}

void CKaiBudgetQueue::clearInstance(uint32 instance)
{
	const map<uint32, SInstanceQueue>::iterator it = _Queues.find(instance);
	if (it == _Queues.end())
		return;
	SInstanceQueue &queue = it->second;
	uint32 index = queue.Head;
	while (index != NilEntry)
	{
		const uint32 next = _Pool[index].Next;
		freeEntry(index);
		--_Pending;
		++_Dropped;
		index = next;
	}
	_Queues.erase(it);
}

void CKaiBudgetQueue::clearAll()
{
	_Queues.clear();
	_Pending = 0;
	_FreeList.clear();
	for (uint32 i = (uint32)_Pool.size(); i-- > 0;)
		_FreeList.push_back(i);
}

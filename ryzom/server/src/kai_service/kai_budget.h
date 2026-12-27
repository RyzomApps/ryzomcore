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

#ifndef KAI_BUDGET_H
#define KAI_BUDGET_H

#include "nel/misc/types_nl.h"

#include <map>
#include <vector>

namespace NLMISC
{
	extern CVariable<uint32> KaiBudgetQueueSize;
	extern CVariable<uint32> KaiBudgetMicroseconds;
}

/*
 * KAI tick budget queue (NPC-58)
 *
 * Work that can wait (path requests, claim search, chatter picks) goes
 * into one queue per instance key (instance number or group alias).
 * The service drains the queues with a microsecond budget per tick:
 * oldest entry first inside each instance queue, instances drained in
 * round robin over the instance keys, so the order is deterministic and
 * one busy instance cannot starve the others.
 *
 * Entries live in one fixed pool allocated once in init(), linked by
 * index: enqueue and drain never allocate or copy into containers.
 */

// Task id: the meaning of the entry is defined by the code that enqueues it.
typedef uint16 TKaiBudgetTask;

struct TKaiBudgetEntry
{
	uint32 Instance;		// queue key this entry belongs to
	TKaiBudgetTask Task;	// what to do
	uint32 ParamA;			// task parameters, defined by the task
	uint32 ParamB;
	uint64 Seq;				// enqueue sequence, oldest first
	uint32 Next;			// next entry index in the instance queue, NilEntry if last
};

// Handler called once per drained entry.
// Return true when the entry was processed, false when it was dropped.
struct IKaiBudgetHandler
{
	virtual ~IKaiBudgetHandler() {}
	virtual bool processEntry(const TKaiBudgetEntry &entry) = 0;
};

class CKaiBudgetQueue
{
public:
	static const uint32 NilEntry = 0xFFFFFFFFu;

	// Drain at most one round at a time, oldest entry per instance per round.
	static const uint32 MaxEntries = 1000000u;

	CKaiBudgetQueue();

	// Allocate the entry pool once. Re-init frees the old pool.
	// Size clamped to [1, MaxEntries]; KaiBudgetQueueSize is used when 0.
	void init(uint32 maxEntries = 0);

	// Append to the instance queue, oldest last in enqueue order.
	// Returns false when the pool is full (entry dropped, Dropped counter).
	bool enqueue(uint32 instance, TKaiBudgetTask task, uint32 paramA = 0, uint32 paramB = 0);

	// Drain with a microsecond budget measured with CPerformanceCounter.
	// Round robin over instance keys in ascending order, oldest entry of
	// each queue per round, until the queue is empty or the budget is spent.
	// budgetMicroseconds 0 falls back to KaiBudgetMicroseconds.
	// Returns the number of entries taken from the queues.
	uint32 runBudget(uint32 budgetMicroseconds, IKaiBudgetHandler &handler);

	// Drop all pending entries of one instance (instance removal).
	void clearInstance(uint32 instance);

	// Drop everything (service restart).
	void clearAll();

	uint32 pending() const { return _Pending; }
	uint32 instanceCount() const { return (uint32)_Queues.size(); }
	bool empty() const { return _Pending == 0; }

	// Lifetime counters, read by the bench and the cost log (NPC-50/56).
	uint64 enqueued() const { return _Enqueued; }
	uint64 drained() const { return _Drained; }
	uint64 dropped() const { return _Dropped; }
	uint64 processed() const { return _Processed; }

private:
	struct SInstanceQueue
	{
		uint32 Head;
		uint32 Tail;
		uint32 Count;

		SInstanceQueue() : Head(NilEntry), Tail(NilEntry), Count(0) {}
	};

	std::vector<TKaiBudgetEntry> _Pool;
	std::vector<uint32> _FreeList; // pool indices, used as a stack
	std::map<uint32, SInstanceQueue> _Queues;
	uint64 _Seq;
	uint32 _Pending;

	uint64 _Enqueued;
	uint64 _Drained;
	uint64 _Dropped;
	uint64 _Processed;

	uint32 allocEntry();
	void freeEntry(uint32 index);
};

#endif

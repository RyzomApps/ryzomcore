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

#include <gtest/gtest.h>
#include <vector>

using namespace NLMISC;

// Records every drained entry in handler order.
struct CRecordingHandler : public IKaiBudgetHandler
{
	std::vector<TKaiBudgetEntry> Entries;
	bool Processed;

	explicit CRecordingHandler(bool processed = true) : Processed(processed) {}

	virtual bool processEntry(const TKaiBudgetEntry &entry)
	{
		Entries.push_back(entry);
		return Processed;
	}
};

// Handler that burns a known wall time per entry, so a budget test is stable.
struct CSlowHandler : public IKaiBudgetHandler
{
	uint32 SpinMs;

	explicit CSlowHandler(uint32 spinMs) : SpinMs(spinMs) {}

	virtual bool processEntry(const TKaiBudgetEntry &)
	{
		const sint64 start = CPerformanceCounter::getPerformanceTime();
		for (;;)
		{
			const double elapsedMs = CPerformanceCounter::ticksToSecond(CPerformanceCounter::getPerformanceTime() - start) * 1000.0;
			if (elapsedMs >= (double)SpinMs)
				break;
		}
		return true;
	}
};

TEST(KaiBudget, FifoOrderPerInstance)
{
	CKaiBudgetQueue queue;
	queue.init(16);
	for (uint32 i = 1; i <= 5; ++i)
		EXPECT_TRUE(queue.enqueue(7, 1, i));
	CRecordingHandler handler;
	EXPECT_EQ(5u, queue.runBudget(1000000, handler));
	ASSERT_EQ(5u, handler.Entries.size());
	// Oldest first: enqueue order preserved.
	for (uint32 i = 0; i < 5; ++i)
	{
		EXPECT_EQ(7u, handler.Entries[i].Instance);
		EXPECT_EQ(i + 1, handler.Entries[i].ParamA);
	}
	EXPECT_TRUE(queue.empty());
	EXPECT_EQ(0u, queue.pending());
}

TEST(KaiBudget, RoundRobinDeterministicOrder)
{
	// Interleaved enqueue, two instances. Drain takes one entry per instance
	// per round, instances in ascending key order: fully deterministic.
	CKaiBudgetQueue queue;
	queue.init(16);
	queue.enqueue(5, 1, 51);
	queue.enqueue(2, 1, 21);
	queue.enqueue(5, 1, 52);
	queue.enqueue(2, 1, 22);
	queue.enqueue(5, 1, 53);
	CRecordingHandler handler;
	EXPECT_EQ(5u, queue.runBudget(1000000, handler));
	ASSERT_EQ(5u, handler.Entries.size());
	const uint32 wantInstances[5] = { 2, 5, 2, 5, 5 };
	const uint32 wantParams[5] = { 21, 51, 22, 52, 53 };
	for (uint32 i = 0; i < 5; ++i)
	{
		EXPECT_EQ(wantInstances[i], handler.Entries[i].Instance);
		EXPECT_EQ(wantParams[i], handler.Entries[i].ParamA);
	}
}

TEST(KaiBudget, BudgetSpentStopsDrain)
{
	// Each entry burns ~2 ms, budget 1 ms: the first entry is taken, the
	// budget check stops the drain, the rest stays queued for the next tick.
	CKaiBudgetQueue queue;
	queue.init(16);
	for (uint32 i = 0; i < 4; ++i)
		queue.enqueue(1, 1, i);
	CSlowHandler handler(2);
	const uint32 taken = queue.runBudget(1000, handler);
	EXPECT_EQ(1u, taken);
	EXPECT_EQ(3u, queue.pending());
	const uint32 drainedAfterFirst = queue.drained();
	EXPECT_EQ(1u, drainedAfterFirst);
	// Next tick drains the rest.
	CRecordingHandler fast;
	EXPECT_EQ(3u, queue.runBudget(1000000, fast));
	EXPECT_EQ(4u, queue.drained());
	EXPECT_TRUE(queue.empty());
}

TEST(KaiBudget, PoolFullDropsNewEntries)
{
	CKaiBudgetQueue queue;
	queue.init(4);
	for (uint32 i = 0; i < 4; ++i)
		EXPECT_TRUE(queue.enqueue(3, 1, i));
	EXPECT_FALSE(queue.enqueue(3, 1, 4));
	EXPECT_FALSE(queue.enqueue(9, 2, 5));
	EXPECT_EQ(2u, queue.dropped());
	EXPECT_EQ(4u, queue.pending());
	EXPECT_EQ(4u, queue.enqueued());
	// Space frees up after a drain, enqueue works again.
	CRecordingHandler handler;
	queue.runBudget(1000000, handler);
	EXPECT_TRUE(queue.enqueue(3, 1, 4));
}

TEST(KaiBudget, ClearInstanceDropsOnlyThatInstance)
{
	CKaiBudgetQueue queue;
	queue.init(16);
	queue.enqueue(2, 1, 21);
	queue.enqueue(2, 1, 22);
	queue.enqueue(5, 1, 51);
	queue.clearInstance(2);
	EXPECT_EQ(1u, queue.pending());
	EXPECT_EQ(1u, queue.instanceCount());
	CRecordingHandler handler;
	queue.runBudget(1000000, handler);
	ASSERT_EQ(1u, handler.Entries.size());
	EXPECT_EQ(5u, handler.Entries[0].Instance);
	// Instance key is reusable after a clear.
	EXPECT_TRUE(queue.enqueue(2, 1, 23));
	queue.runBudget(1000000, handler);
}

TEST(KaiBudget, HandlerDropCountsAsDropped)
{
	CKaiBudgetQueue queue;
	queue.init(16);
	queue.enqueue(1, 1, 1);
	CRecordingHandler handler(false); // reports every entry as dropped
	EXPECT_EQ(1u, queue.runBudget(1000000, handler));
	EXPECT_EQ(0u, queue.processed());
	EXPECT_EQ(1u, queue.dropped());
	EXPECT_TRUE(queue.empty());
}

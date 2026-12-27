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

// NPC-63: event chain prototype - region state table, triggers via
// trigger_event_0..9, chain group variables, timers and world state guards.

#include "stdpch.h"
#include "kai_event_chain.h"

#include "ai_script_data_manager.h"

#include <gtest/gtest.h>

#include <set>
#include <string>
#include <vector>

using namespace KAI_EVENT_CHAIN;

namespace
{
	struct STransition
	{
		uint32 ChainId;
		uint8 OldState;
		uint8 NewState;
	};

	static void recordTransition(void *context, uint32 chainId, uint8 oldState, uint8 newState)
	{
		std::vector<STransition> *out = static_cast<std::vector<STransition> *>(context);
		STransition t;
		t.ChainId = chainId;
		t.OldState = oldState;
		t.NewState = newState;
		out->push_back(t);
	}

	// Stub flag source (same role as the NPC-62 one in kai_schedule_test.cpp):
	// a flag is set when its name is in the set.
	struct SStubFlags : public KAI_SCHEDULE::IKaiWorldFlagSource
	{
		std::set<std::string> Flags;

		virtual bool isFlagSet(const std::string &flagName) const NL_OVERRIDE
		{
			return Flags.count(flagName) != 0;
		}
	};

	// Forge district chain: loops hidden -> active -> outcome -> hidden.
	const char *const ForgeChain =
		"# forge district (NPC-63 prototype)\n"
		"chain;forge_district\n"
		"hidden ; event=0 ; active\n"
		"active ; event=1 ; success\n"
		"active ; event=2 ; fail\n"
		"active ; var=forge_captured ; fail\n"
		"success ; timer=1800 ; hidden\n"
		"fail ; timer=3600 ; hidden\n";

	const uint64 T = 1000000; // arbitrary absolute tick
}

TEST(KaiEventChainTable, ParsesRegionChain)
{
	SKaiRegionChain chain;
	std::string error;
	ASSERT_TRUE(parseChain(ForgeChain, "forge.chain", chain, error)) << error;
	EXPECT_EQ(chain.Name, "forge_district");
	ASSERT_EQ(chain.Rules.size(), 6u);
	EXPECT_TRUE(chain.HasGuardedRules == false);

	EXPECT_EQ(chain.Rules[0].From, (uint8)KAI_CHAIN_HIDDEN);
	EXPECT_EQ(chain.Rules[0].Trigger, (uint8)KAI_CHAIN_TRIGGER_EVENT);
	EXPECT_EQ(chain.Rules[0].EventIndex, (uint8)0);
	EXPECT_EQ(chain.Rules[0].To, (uint8)KAI_CHAIN_ACTIVE);

	EXPECT_EQ(chain.Rules[3].Trigger, (uint8)KAI_CHAIN_TRIGGER_VAR);
	EXPECT_EQ(chain.Rules[3].TriggerVar, "forge_captured");
	EXPECT_EQ(chain.Rules[3].To, (uint8)KAI_CHAIN_FAIL);

	EXPECT_EQ(chain.Rules[4].Trigger, (uint8)KAI_CHAIN_TRIGGER_TIMER);
	EXPECT_EQ(chain.Rules[4].TimerTicks, 1800u);
	EXPECT_FALSE(chain.Rules[4].HasGuard);

	EXPECT_EQ(stateName(KAI_CHAIN_HIDDEN), "hidden");
	EXPECT_EQ(stateName(KAI_CHAIN_FAIL), "fail");
	uint8 state;
	ASSERT_TRUE(stateFromName("success", state));
	EXPECT_EQ(state, (uint8)KAI_CHAIN_SUCCESS);
	EXPECT_FALSE(stateFromName("Success", state));
}

TEST(KaiEventChainTable, RejectsWholeFileWithLineErrors)
{
	SKaiRegionChain chain;
	std::string error;

	error = "";
	ASSERT_FALSE(parseChain("hidden;event=0;active\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("forge.chain:1: chain line 'chain;<name>' must come first"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge_district\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("chain has no rules"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge;extra\nhidden;event=0;active\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("forge.chain:1: expected 'chain;<name>'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nchain;other\nhidden;event=0;active\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("duplicate chain line"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge:district\nhidden;event=0;active\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("invalid chain name 'forge:district'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nhidden;event=0;bogus\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("invalid state 'bogus'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nhidden;event=0;hidden\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("self transition in state 'hidden'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nhidden;event=10;active\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("invalid event trigger 'event=10'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nsuccess;timer=0;hidden\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("invalid timer trigger 'timer=0'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nsuccess;timer=43201;hidden\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("invalid timer trigger"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nhidden;var=a:b;active\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("invalid variable name 'a:b'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nhidden;ping;active\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("invalid trigger 'ping'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nhidden;event=0;active;unless=bad flag\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("invalid guard flag name 'bad flag'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nhidden;event=0;active;if=\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("invalid guard flag name"), std::string::npos) << error;

	// One trigger moves one state to at most one other state.
	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nhidden;event=0;active\nhidden;event=0;success\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("duplicate trigger event=0 in state 'hidden'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nhidden;event=0;active\nhidden;event=1;success\nhidden;event=1;fail\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("duplicate trigger event=1 in state 'hidden'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nactive;var=x;success\nactive;var=x;fail\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("duplicate trigger var=x in state 'active'"), std::string::npos) << error;

	// Two timer rules from one state are a duplicate trigger as well.
	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nsuccess;timer=100;hidden\nsuccess;timer=200;fail\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("duplicate trigger timer=200 in state 'success'"), std::string::npos) << error;

	error = "";
	ASSERT_FALSE(parseChain("chain;forge\nhidden;event=0\n", "forge.chain", chain, error));
	ASSERT_NE(error.find("expected 'from;trigger;to'"), std::string::npos) << error;
}

TEST(KaiEventChains, HiddenActiveOutcomeLoops)
{
	SKaiRegionChain chain;
	std::string error;
	ASSERT_TRUE(parseChain(ForgeChain, "forge.chain", chain, error)) << error;

	std::vector<STransition> transitions;
	CKaiEventChains runner;
	runner.setCallback(recordTransition, &transitions);

	const uint32 id = runner.registerChain(&chain, T);
	ASSERT_EQ(id, 1u);
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_HIDDEN);

	// hidden -> active -> success, and the success timer loops back to hidden.
	ASSERT_TRUE(runner.fireEvent(id, 0, T));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_ACTIVE);
	// No event=0 rule from active.
	EXPECT_FALSE(runner.fireEvent(id, 0, T + 1));

	ASSERT_TRUE(runner.fireEvent(id, 1, T + 10));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_SUCCESS);
	// Timer armed on the move at T + 10 + 1800.
	EXPECT_FALSE(runner.update(T + 1809));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_SUCCESS);
	ASSERT_TRUE(runner.update(T + 1810));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_HIDDEN);

	// Second lap, this time through the fail branch and its timer.
	ASSERT_TRUE(runner.fireEvent(id, 0, T + 1811));
	ASSERT_TRUE(runner.fireEvent(id, 2, T + 1820));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_FAIL);
	EXPECT_FALSE(runner.update(T + 1820 + 3599));
	ASSERT_TRUE(runner.update(T + 1820 + 3600));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_HIDDEN);

	// No pending timer in hidden: update does nothing further.
	EXPECT_FALSE(runner.update(T + 100000));

	ASSERT_EQ(transitions.size(), 6u);
	for (size_t i = 0; i < transitions.size(); ++i)
	{
		EXPECT_EQ(transitions[i].ChainId, id);
	}
	EXPECT_EQ(transitions[0].OldState, (uint8)KAI_CHAIN_HIDDEN);
	EXPECT_EQ(transitions[0].NewState, (uint8)KAI_CHAIN_ACTIVE);
	EXPECT_EQ(transitions[1].OldState, (uint8)KAI_CHAIN_ACTIVE);
	EXPECT_EQ(transitions[1].NewState, (uint8)KAI_CHAIN_SUCCESS);
	EXPECT_EQ(transitions[2].OldState, (uint8)KAI_CHAIN_SUCCESS);
	EXPECT_EQ(transitions[2].NewState, (uint8)KAI_CHAIN_HIDDEN);
	EXPECT_EQ(transitions[5].OldState, (uint8)KAI_CHAIN_FAIL);
	EXPECT_EQ(transitions[5].NewState, (uint8)KAI_CHAIN_HIDDEN);
}

TEST(KaiEventChains, VarTriggerWritesPersistentVariable)
{
	SKaiRegionChain chain;
	std::string error;
	ASSERT_TRUE(parseChain(ForgeChain, "forge.chain", chain, error)) << error;

	// Data manager built on the stack: the constructor does not ask the backup
	// service for the persistent variable file, getInstance() does (NPC-62).
	CAIScriptDataManager dataManager;
	CKaiEventChains runner(&dataManager);

	const uint32 id = runner.registerChain(&chain, T);
	ASSERT_NE(id, 0u);
	ASSERT_TRUE(runner.fireEvent(id, 0, T));

	// The capture script writes the variable; the chain moves active -> fail.
	ASSERT_TRUE(runner.setVariable(id, "forge_captured", "1", T + 5));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_FAIL);

	// Stored in the existing persistence under `<chain>:<var>`, the key the
	// dataGetVar / dataSetVar natives use.
	EXPECT_EQ(runner.variableValue(id, "forge_captured"), "1");
	EXPECT_EQ(dataManager.getVar_s("forge_district:forge_captured"), "1");

	// A write for a variable no rule of the current state listens to: stored,
	// but no move.
	EXPECT_FALSE(runner.setVariable(id, "other_var", "7", T + 6));
	EXPECT_EQ(dataManager.getVar_s("forge_district:other_var"), "7");
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_FAIL);

	// variableChanged reports a write done elsewhere (script dataSetVar).
	EXPECT_FALSE(runner.variableChanged(id, "no_rule_var", T + 7));
}

TEST(KaiEventChains, GuardedTimerWaitsForWorldFlag)
{
	const char *const text =
		"chain;forge_district\n"
		"hidden;event=0;active\n"
		"active;event=1;success\n"
		"success;timer=100;hidden;unless=district_frozen\n";
	SKaiRegionChain chain;
	std::string error;
	ASSERT_TRUE(parseChain(text, "gated.chain", chain, error)) << error;
	EXPECT_TRUE(chain.HasGuardedRules);

	SStubFlags flags;
	flags.Flags.insert("district_frozen");

	CKaiEventChains runner;
	const uint32 id = runner.registerChain(&chain, T, &flags);
	ASSERT_NE(id, 0u);
	ASSERT_TRUE(runner.fireEvent(id, 0, T));
	ASSERT_TRUE(runner.fireEvent(id, 1, T + 10));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_SUCCESS);

	// The timer is due but the guard holds the chain in success: re-armed.
	EXPECT_FALSE(runner.update(T + 110));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_SUCCESS);
	EXPECT_FALSE(runner.update(T + 209));

	// Flag cleared: the re-armed timer moves the chain.
	flags.Flags.erase("district_frozen");
	ASSERT_TRUE(runner.update(T + 210));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_HIDDEN);
}

TEST(KaiEventChains, GuardedChainNeedsFlagSource)
{
	SKaiRegionChain chain;
	std::string error;
	ASSERT_TRUE(parseChain("chain;forge\nsuccess;timer=100;hidden;unless=district_frozen\n",
		"gated.chain", chain, error)) << error;

	CKaiEventChains runner;
	EXPECT_EQ(runner.registerChain(&chain, T), 0u);

	SStubFlags flags;
	EXPECT_NE(runner.registerChain(&chain, T, &flags), 0u);
}

TEST(KaiEventChains, UnknownChainsAndReregistration)
{
	SKaiRegionChain chain;
	std::string error;
	ASSERT_TRUE(parseChain(ForgeChain, "forge.chain", chain, error)) << error;

	CKaiEventChains runner;

	// Unknown ids are inert.
	EXPECT_FALSE(runner.fireEvent(0, 0, T));
	EXPECT_FALSE(runner.variableChanged(99, "x", T));
	EXPECT_FALSE(runner.setVariable(99, "x", "1", T));
	EXPECT_EQ(runner.stateOf(0), (uint8)KAI_CHAIN_STATE_COUNT);
	EXPECT_EQ(runner.variableValue(99, "x"), "");
	EXPECT_FALSE(runner.update(T + KAI_CHAIN_MAX_TIMER_TICKS));

	const uint32 id = runner.registerChain(&chain, T);
	ASSERT_NE(id, 0u);
	ASSERT_TRUE(runner.fireEvent(id, 0, T));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_ACTIVE);

	// Re-registering the same table pointer keeps the id and resets the state.
	const uint32 again = runner.registerChain(&chain, T + 100);
	EXPECT_EQ(again, id);
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_HIDDEN);
	EXPECT_EQ(runner.registeredCount(), 1u);

	// Unregistered while its success timer is pending: the timer is dropped
	// and the chain is inert.
	ASSERT_TRUE(runner.fireEvent(id, 0, T + 101));
	ASSERT_TRUE(runner.fireEvent(id, 1, T + 102));
	runner.unregisterChain(id);
	EXPECT_FALSE(runner.isRegistered(id));
	EXPECT_FALSE(runner.update(T + KAI_CHAIN_MAX_TIMER_TICKS));
	EXPECT_FALSE(runner.fireEvent(id, 0, T));
	EXPECT_EQ(runner.registeredCount(), 0u);
}

TEST(KaiEventChains, SuccessWithNoTimerStops)
{
	// A chain whose last state has no rule back stops there: the loop is a
	// property of the rule set, not a mechanism the runner forces.
	const char *const text =
		"chain;one_shot\n"
		"hidden;event=0;active\n"
		"active;event=1;success\n";
	SKaiRegionChain chain;
	std::string error;
	ASSERT_TRUE(parseChain(text, "one_shot.chain", chain, error)) << error;

	CKaiEventChains runner;
	const uint32 id = runner.registerChain(&chain, T);
	ASSERT_NE(id, 0u);
	EXPECT_TRUE(runner.fireEvent(id, 0, T));
	EXPECT_TRUE(runner.fireEvent(id, 1, T + 10));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_SUCCESS);
	EXPECT_FALSE(runner.update(T + KAI_CHAIN_MAX_TIMER_TICKS));
	EXPECT_EQ(runner.stateOf(id), (uint8)KAI_CHAIN_SUCCESS);
}

// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2027  bierdosenhalter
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

// NPC-236: fauna binding validation. compileScript produces the compiled
// group exactly as bindScript gets it; validateFaunaGroup must accept the
// fauna verb subset (spawn/despawn/trigger_event_N/set_timer_tN/wait/
// cancel_wait, user functions, saved variables, group-generic natives) and
// reject everything NPC-only: routine sections, behaviour/go (including a
// behaviour no `go` ever uses), and natives whose bodies need the NPC group
// or its bot profiles. A rejection must name the construct so the load-time
// nlwarning is actionable.

#include "stdpch.h"
#include "kai_fauna_scripts.h"
#include "kai_script_compile.h"

#include <gtest/gtest.h>

using namespace KAI_SCRIPT;
using namespace std;

namespace
{
	string allDiagnostics(const SKaiCompileResult &compiled)
	{
		string all;
		for (size_t i = 0; i < compiled.Diagnostics.size(); ++i)
			all += compiled.Diagnostics[i].format() + "\n";
		return all;
	}

	string allErrors(const vector<string> &errors)
	{
		string all;
		for (size_t i = 0; i < errors.size(); ++i)
			all += errors[i] + "\n";
		return all;
	}

	bool anyErrorContains(const vector<string> &errors, const string &part)
	{
		for (size_t i = 0; i < errors.size(); ++i)
		{
			if (errors[i].find(part) != string::npos)
				return true;
		}
		return false;
	}

	// Compile a test script exactly the way bindScript does (a compile error
	// is a broken test case, so it fails the test) and hand the compiled
	// group to the fauna validation.
	SKaiCompileResult compileFaunaCase(const char *source)
	{
		const SKaiCompileResult compiled = compileScript(source, "fauna_test.kai");
		if (!compiled.ok())
			ADD_FAILURE() << "compile failed: " << allDiagnostics(compiled);
		return compiled;
	}
}

TEST(KaiFaunaScripts, FaunaVerbSubsetIsAccepted)
{
	// The documented fauna subset: verbs, user functions, saved variables,
	// group-generic natives, if/else branching.
	const char *source = R"KAI(npc NAMED_2_carnivore
  role npc

saved sightings = 0

fn announce(msg)
  info(msg)

on start_of_state
  announce("KAI fauna carnivore: group ready")
  set_timer_t0 3600

on timer_t0_triggered
  n = 0
  n = getAggroListSize(0)
  sightings = sightings + n
  if n > 0:
    announce("KAI fauna carnivore: the group has aggro")

on group_spawned
  setCanAggro(1)
  trigger_event_3

on user_event_3
  r = 0
  r = rndm(1, 10)
  if r > 5:
    announce("KAI fauna carnivore: restless")

on bot_begin_fight
  announce("KAI fauna carnivore: a bot fights")

on group_despawned
  announce("KAI fauna carnivore: group despawned")
)KAI";

	const SKaiCompileResult compiled = compileFaunaCase(source);
	vector<string> errors;
	EXPECT_TRUE(KAI_FAUNA::validateFaunaGroup(compiled.Group, errors)) << allErrors(errors);
}

TEST(KaiFaunaScripts, WaitAndCancelWaitAreAccepted)
{
	// wait lowers to setTimer_ff_/timerDisable_f_ and __kai_wait_* variable
	// words only; the validation must not mistake them for behaviour code.
	const char *source = R"KAI(npc NAMED_5_carnivore
  role npc

on group_spawned
  info("KAI fauna carnivore: spawned")
  wait 10m
  info("KAI fauna carnivore: ten minutes passed")

on group_despawned
  cancel_wait
)KAI";

	const SKaiCompileResult compiled = compileFaunaCase(source);
	vector<string> errors;
	EXPECT_TRUE(KAI_FAUNA::validateFaunaGroup(compiled.Group, errors)) << allErrors(errors);
}

TEST(KaiFaunaScripts, SpawnAndDespawnVerbsAreAccepted)
{
	const char *source = R"KAI(npc NAMED_4_kitin
  role npc

on start_of_state
  set_timer_t1 1h

on timer_t1_triggered
  despawn
  wait 5m
  spawn
)KAI";

	const SKaiCompileResult compiled = compileFaunaCase(source);
	vector<string> errors;
	EXPECT_TRUE(KAI_FAUNA::validateFaunaGroup(compiled.Group, errors)) << allErrors(errors);
}

TEST(KaiFaunaScripts, RoutineSectionIsRejected)
{
	// bindScript's fauna branch skips the role/routine validation, so the
	// routine rejection must come out of the validator.
	const char *source = R"KAI(npc NAMED_2_carnivore
  role guard

routine
  08:00-12:00 wander - fyros

on start_of_state
  info("KAI fauna carnivore: group ready")
)KAI";

	const SKaiCompileResult compiled = compileFaunaCase(source);
	vector<string> errors;
	EXPECT_FALSE(KAI_FAUNA::validateFaunaGroup(compiled.Group, errors)) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "routine")) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "not available on fauna groups")) << allErrors(errors);
}

TEST(KaiFaunaScripts, NpcOnlyNativesAreRejected)
{
	// say lowers to npcSay_ss_, emote to emote_s_, getCurrentPlayerEid is an
	// NPC-only native. A rejected native inside a user function must be
	// found too: the function bytecode rides in every handler head.
	const char *source = R"KAI(npc NAMED_2_carnivore
  role npc

fn greet()
  eid = getCurrentPlayerEid()
  say "Fresh kill, homin."

on player_target_npc
  greet()
  emote "alert"
)KAI";

	const SKaiCompileResult compiled = compileFaunaCase(source);
	vector<string> errors;
	EXPECT_FALSE(KAI_FAUNA::validateFaunaGroup(compiled.Group, errors)) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "getCurrentPlayerEid")) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "npcSay")) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "emote")) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "not available on fauna groups")) << allErrors(errors);
}

TEST(KaiFaunaScripts, BehaviourWithGoIsRejected)
{
	const char *source = R"KAI(npc NAMED_2_carnivore
  role npc

behaviour hunt
  on enter
    info("KAI fauna carnivore: hunting")
  every 10m
    info("KAI fauna carnivore: still hunting")

on start_of_state
  go hunt
)KAI";

	const SKaiCompileResult compiled = compileFaunaCase(source);
	vector<string> errors;
	EXPECT_FALSE(KAI_FAUNA::validateFaunaGroup(compiled.Group, errors)) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "behaviours and go are not available on fauna groups")) << allErrors(errors);
}

TEST(KaiFaunaScripts, BehaviourWithoutGoIsRejected)
{
	// The handler heads carry the behaviour enter/leave functions even when
	// no `go` uses them. Rejecting the internal FUNCTION word is what keeps
	// half-working behaviour state out of a fauna binding (NPC-236).
	const char *source = R"KAI(npc NAMED_2_carnivore
  role npc

behaviour hunt
  on enter
    info("KAI fauna carnivore: hunting")

on start_of_state
  info("KAI fauna carnivore: group ready")
)KAI";

	const SKaiCompileResult compiled = compileFaunaCase(source);
	vector<string> errors;
	EXPECT_FALSE(KAI_FAUNA::validateFaunaGroup(compiled.Group, errors)) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "behaviours and go are not available on fauna groups")) << allErrors(errors);
}

TEST(KaiFaunaScripts, KaiContextNativesAreRejected)
{
	// The kai* context natives read the NPC routine controller (NPC-236).
	const char *source = R"KAI(npc NAMED_2_carnivore
  role npc

on start_of_state
  a = 0
  a = kaiSeason()
  info(a)
)KAI";

	const SKaiCompileResult compiled = compileFaunaCase(source);
	vector<string> errors;
	EXPECT_FALSE(KAI_FAUNA::validateFaunaGroup(compiled.Group, errors)) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "kaiSeason")) << allErrors(errors);
}

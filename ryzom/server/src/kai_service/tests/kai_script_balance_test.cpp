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

// NPC-225: stack balance check of the compiled regions. The live VM pops
// values from the value stack; a region whose code does not balance stops
// the running script with a CScriptStack underflow (the CONCAT fall-through
// did exactly that for every player_target_npc handler). compileScript
// checks every region at compile time, so such a script must fail at load.
// The direct checkKaiRegionStackBalance cases hand-build unbalanced regions;
// the compileScript case proves the check does not reject balanced real code
// (function call, if/else, guard, wait dispatch with resume jumps,
// behaviour enter/leave/every).

#include "stdpch.h"
#include "kai_script_compile.h"

#include "nel/misc/string_mapper.h"

#include <gtest/gtest.h>
#include <cstring>

using namespace KAI_SCRIPT;
using namespace std;

namespace
{
	size_t mappedWord(const string &text)
	{
		NLMISC::TStringId id = NLMISC::CStringMapper::map(text);
		size_t word = 0;
		memcpy(&word, &id, sizeof(id));
		return word;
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

	string allErrors(const vector<string> &errors)
	{
		string all;
		for (size_t i = 0; i < errors.size(); ++i)
			all += errors[i] + "\n";
		return all;
	}

	bool checkRegion(vector<size_t> &code, vector<string> &errors)
	{
		return checkKaiRegionStackBalance(code, "test region", errors);
	}
}

TEST(KaiScriptBalance, ConcatUnderflowIsRejected)
{
	// The live CONCAT bug shape: one value on the stack, CONCAT takes two.
	vector<size_t> code;
	code.push_back((size_t)AIVM::CScriptVM::PUSH_ON_STACK);
	code.push_back(0);
	code.push_back((size_t)AIVM::CScriptVM::CONCAT);
	code.push_back((size_t)AIVM::CScriptVM::EOP);

	vector<string> errors;
	EXPECT_FALSE(checkRegion(code, errors)) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "CONCAT")) << allErrors(errors);
}

TEST(KaiScriptBalance, BalancedConcatIsAccepted)
{
	// The shape every player_target_npc handler uses: "<prefix>:" + eid.
	vector<size_t> code;
	code.push_back((size_t)AIVM::CScriptVM::PUSH_STRING);
	code.push_back(mappedWord("dyron_citizen_urfo:"));
	code.push_back((size_t)AIVM::CScriptVM::PUSH_STR_VAR_VAL);
	code.push_back(mappedWord("eid"));
	code.push_back((size_t)AIVM::CScriptVM::CONCAT);
	code.push_back((size_t)AIVM::CScriptVM::EOP);

	vector<string> errors;
	EXPECT_TRUE(checkRegion(code, errors)) << allErrors(errors);
}

TEST(KaiScriptBalance, ValueLeftAtEopIsRejected)
{
	vector<size_t> code;
	code.push_back((size_t)AIVM::CScriptVM::PUSH_ON_STACK);
	code.push_back(0);
	code.push_back((size_t)AIVM::CScriptVM::EOP);

	vector<string> errors;
	EXPECT_FALSE(checkRegion(code, errors)) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "left on the stack")) << allErrors(errors);
}

TEST(KaiScriptBalance, BranchDepthMismatchIsRejected)
{
	// Two branches land on the same EOP: one leaves a value on the stack.
	// 0 PUSH, 2 JE(taken -> 8), 4 PUSH, 6 JUMP(-> 8), 8 EOP.
	vector<size_t> code;
	code.push_back((size_t)AIVM::CScriptVM::PUSH_ON_STACK);
	code.push_back(0);
	code.push_back((size_t)AIVM::CScriptVM::JE);
	code.push_back(8 - 3);
	code.push_back((size_t)AIVM::CScriptVM::PUSH_ON_STACK);
	code.push_back(0);
	code.push_back((size_t)AIVM::CScriptVM::JUMP);
	code.push_back(8 - 7);
	code.push_back((size_t)AIVM::CScriptVM::EOP);

	vector<string> errors;
	EXPECT_FALSE(checkRegion(code, errors)) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "depth")) << allErrors(errors);
}

TEST(KaiScriptBalance, BackwardJumpLoopIsAccepted)
{
	// A backward jump word is the delta wrapped into the size_t word; the
	// walk must decode it back to the negative distance.
	vector<size_t> code;
	code.push_back((size_t)AIVM::CScriptVM::PUSH_ON_STACK);
	code.push_back(0);
	code.push_back((size_t)AIVM::CScriptVM::JE);
	code.push_back((size_t)(sint32)-3); // JE at 2: taken target 2 + 1 - 3 = 0

	vector<string> errors;
	EXPECT_TRUE(checkRegion(code, errors)) << allErrors(errors);
}

TEST(KaiScriptBalance, JumpOutsideRegionIsRejected)
{
	vector<size_t> code;
	code.push_back((size_t)AIVM::CScriptVM::PUSH_ON_STACK);
	code.push_back(0);
	code.push_back((size_t)AIVM::CScriptVM::PUSH_ON_STACK);
	code.push_back(0);
	code.push_back((size_t)AIVM::CScriptVM::ADD);
	code.push_back((size_t)AIVM::CScriptVM::JUMP);
	code.push_back(100);

	vector<string> errors;
	EXPECT_FALSE(checkRegion(code, errors)) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "jumps outside the region")) << allErrors(errors);
}

TEST(KaiScriptBalance, NativeCallMissingArgsIsRejected)
{
	// npcSay takes the call context plus two string parameters.
	vector<size_t> code;
	code.push_back((size_t)AIVM::CScriptVM::PUSH_THIS);
	code.push_back((size_t)AIVM::CScriptVM::NATIVE_CALL);
	code.push_back(mappedWord("npcSay"));
	code.push_back(0);
	code.push_back(mappedWord("ss"));
	code.push_back(mappedWord(""));

	vector<string> errors;
	EXPECT_FALSE(checkRegion(code, errors)) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "NATIVE_CALL")) << allErrors(errors);
}

TEST(KaiScriptBalance, UnknownOpcodeIsRejected)
{
	// The kai compiler never emits RET; a region holding it cannot be
	// balance-walked at all.
	vector<size_t> code;
	code.push_back((size_t)AIVM::CScriptVM::RET);
	code.push_back((size_t)AIVM::CScriptVM::EOP);

	vector<string> errors;
	EXPECT_FALSE(checkRegion(code, errors)) << allErrors(errors);
	EXPECT_TRUE(anyErrorContains(errors, "not an operation")) << allErrors(errors);
}

TEST(KaiScriptBalance, CompiledHandlerRegionsBalance)
{
	// Real code shapes through the compiler: user function with a return
	// value, string concat, if/else, guard, a wait with its dispatch prefix
	// and resume jump, and behaviour enter/leave/every with the synthesized
	// behaviour timer handler. The balance check runs inside compileScript;
	// an imbalance or a false positive on balanced code fails here.
	const char *source = R"KAI(npc balance_test
  role npc

fn twice(n)
  r = 0
  r = n + n
  return r

behaviour patrol
  on enter
    emote "firm"
  every 1m
    say "All is quiet."
  on leave
    stand_up

on start_of_state
  v = 0
  v = twice(2)
  tag = "value:"
  if v == 4:
    tag = tag + "four"
    go patrol
  else:
    tag = tag + "other"
  ready = 1
  guard ready
  wait 10m
  say tag
)KAI";

	const SKaiCompileResult compiled = compileScript(source, "balance.kai");
	string diagnostics;
	for (size_t i = 0; i < compiled.Diagnostics.size(); ++i)
		diagnostics += compiled.Diagnostics[i].format() + "\n";
	ASSERT_TRUE(compiled.ok()) << diagnostics;
}

TEST(KaiScriptBalance, PlayerTargetNpcHandlersDoNotUnderflow)
{
	// NPC-209: the player_target_npc handlers of dyron_merchant_ranged.kai
	// and dyron_guard_eastroad_relief.kai stopped the live VM with "a value
	// is taken from the stack when it does not hold that many" (the NPC-225
	// CONCAT fall-through). The compiler balance-checks every region at
	// load, so compiling the verbatim handler shapes proves these scripts
	// cannot underflow any more.
	const char *merchant = R"KAI(npc dyron_merchant_ranged
  role merchant

on player_target_npc
  info("KAI ranged weapon merchant: player targets the merchant")
  eid = getCurrentPlayerEid()
  met = 0
  met = dataGetVar("dyron_merchant_ranged:" + eid)
  tone = 0
  tone = kaiPlayerTone()
  if met == 0:
    dataSetVar("dyron_merchant_ranged:" + eid, 1)
    say "First bow staff in your hands, homin."
  else:
    line = "Bow staves and sling cords, homin. Good for the hunt."
    if kaiActivity() != "work":
      line = "The bow stall is quiet now, homin. Come in the morning."
    if kaiSeason() == 4:
      line = "Winter hunts need warm gloves and bows, homin."
    if kaiDayType() == "festival":
      line = "Festival archery is at the old tree, homin."
    if tone < 0:
      line = "Bow staves stay on the rack, homin. The watch knows your hands."
    if tone > 0:
      line = "For a friend, a good stave and a fair cord, homin. The hunt is yours."
    say line
  if tone < 0:
    emote "doubtful"
  else:
    emote "smile"
)KAI";

	const SKaiCompileResult compiledMerchant = compileScript(merchant, "dyron_merchant_ranged.kai");
	string diagnostics;
	for (size_t i = 0; i < compiledMerchant.Diagnostics.size(); ++i)
		diagnostics += compiledMerchant.Diagnostics[i].format() + "\n";
	ASSERT_TRUE(compiledMerchant.ok()) << diagnostics;

	const char *relief = R"KAI(npc dyron_guard_eastroad_relief
  role guard

on player_target_npc
  info("KAI guard east road relief: player targets the guard")
  eid = getCurrentPlayerEid()
  hp = getPlayerStat(eid, "Hp")
  met = 0
  met = dataGetVar("dyron_guard_eastroad_relief:" + eid)
  if hp < 30:
    say "You should see a healer, citizen."
  else:
    if met == 0:
      dataSetVar("dyron_guard_eastroad_relief:" + eid, 1)
      say "First time on my half of the road, citizen."
    else:
      line = "Mind the crate piles, citizen. The east road is watched."
      if kaiSeason() == 4:
        line = "Winter wind on the road, citizen. Move brisk, stay warm."
      if kaiDayType() == "festival":
        line = "Festival relief, citizen. My half of the post stays ordered."
      tone = kaiPlayerTone()
      if tone < 0:
        line = "My half of the road remembers you, citizen. Do not repeat it here."
      if tone > 0:
        line = "The town remembers you kindly, citizen. Pass my half in peace."
      say line
)KAI";

	const SKaiCompileResult compiledRelief = compileScript(relief, "dyron_guard_eastroad_relief.kai");
	diagnostics.clear();
	for (size_t i = 0; i < compiledRelief.Diagnostics.size(); ++i)
		diagnostics += compiledRelief.Diagnostics[i].format() + "\n";
	ASSERT_TRUE(compiledRelief.ok()) << diagnostics;
}

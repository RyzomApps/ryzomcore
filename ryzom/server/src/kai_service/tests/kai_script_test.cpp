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

// NPC-71: lexer and line parser tests for the KAI script format v1
// (doc/kai_script_format.md). Good input: the six spec examples and a script
// with every statement and expression form. Bad input: the error cases below
// must report the right line (and the message names the offending thing).

#include "stdpch.h"
#include "kai_script.h"
#include "kai_script_compile.h"
#include "kai_schedule.h"
#include "kai_hot_reload.h"
#include "kai_script_runtime.h"
#include "kai_relief.h"

#include "nel/misc/string_mapper.h"

#include <gtest/gtest.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>

using namespace KAI_SCRIPT;
using namespace KAI_SCHEDULE;
using namespace std;

namespace
{
	const SDiagnostic *firstErrorOnLine(const SParseResult &result, uint32 line)
	{
		for (size_t i = 0; i < result.Diagnostics.size(); ++i)
		{
			if (result.Diagnostics[i].Line == line)
				return &result.Diagnostics[i];
		}
		return 0;
	}

	string firstDiagnosticText(const SParseResult &result)
	{
		if (result.Diagnostics.empty())
			return "(no diagnostics)";
		string all;
		for (size_t i = 0; i < result.Diagnostics.size(); ++i)
			all += result.Diagnostics[i].format() + "\n";
		return all;
	}

	void expectErrorOnLine(const string &source, uint32 line, const string &messagePart)
	{
		const SParseResult result = parseScript(source, "test.kai");
		EXPECT_FALSE(result.ok());
		const SDiagnostic *found = firstErrorOnLine(result, line);
		ASSERT_NE((const SDiagnostic *)0, found) << "no diagnostic on line " << line << ":\n" << firstDiagnosticText(result);
		EXPECT_NE(string::npos, found->Message.find(messagePart))
			<< "line " << line << ": " << found->Message;
	}

	bool writeTextFile(const string &path, const string &text)
	{
		ofstream out(path.c_str(), ios::binary | ios::trunc);
		out.write(text.data(), (streamsize)text.size());
		return out.good();
	}
}

TEST(KaiScript, LexerTokensColumnsAndValues)
{
	vector<SToken> tokens;
	vector<SDiagnostic> diagnostics;
	lexScript("x += 1.5m # comment\nsay \"a\\\"b\\n\\t\" 2h 06:30 12:00\n", "t.kai", tokens, diagnostics);
	ASSERT_TRUE(diagnostics.empty()) << (diagnostics.empty() ? "" : diagnostics[0].format());
	ASSERT_EQ(11u, tokens.size());

	EXPECT_EQ(ETokenKind::Identifier, tokens[0].Kind);
	EXPECT_EQ("x", tokens[0].Text);
	EXPECT_EQ(1u, tokens[0].Line);
	EXPECT_EQ(1u, tokens[0].Column);

	EXPECT_EQ(ETokenKind::PlusAssign, tokens[1].Kind);
	EXPECT_EQ(ETokenKind::Duration, tokens[2].Kind);
	EXPECT_DOUBLE_EQ(900.0, tokens[2].Number); // 1.5m = 900 ticks
	EXPECT_EQ(ETokenKind::Newline, tokens[3].Kind);

	EXPECT_EQ(ETokenKind::KwSay, tokens[4].Kind);
	EXPECT_EQ(ETokenKind::String, tokens[5].Kind);
	EXPECT_EQ("a\"b\n\t", tokens[5].Text);
	EXPECT_EQ(2u, tokens[5].Line);
	EXPECT_EQ(5u, tokens[5].Column);

	EXPECT_EQ(ETokenKind::Duration, tokens[6].Kind);
	EXPECT_DOUBLE_EQ(72000.0, tokens[6].Number); // 2h
	EXPECT_EQ(ETokenKind::Clock, tokens[7].Kind);
	EXPECT_DOUBLE_EQ(390.0, tokens[7].Number); // 06:30
	EXPECT_EQ(ETokenKind::Clock, tokens[8].Kind);
	EXPECT_DOUBLE_EQ(720.0, tokens[8].Number); // 12:00
	EXPECT_EQ(ETokenKind::Newline, tokens[9].Kind);
	EXPECT_EQ(ETokenKind::EndOfFile, tokens[10].Kind);

	// Indentation and keyword classification; a tab counts as one character.
	vector<SToken> tabTokens;
	vector<SDiagnostic> tabDiagnostics;
	lexScript("x  = 1\n\trole npc\n", "t.kai", tabTokens, tabDiagnostics);
	ASSERT_TRUE(tabDiagnostics.empty());
	ASSERT_EQ(8u, tabTokens.size());
	EXPECT_EQ(4u, tabTokens[1].Column);  // '='
	EXPECT_EQ(6u, tabTokens[2].Column);  // '1'
	EXPECT_EQ(ETokenKind::KwRole, tabTokens[4].Kind);
	EXPECT_EQ(2u, tabTokens[4].Column);  // tab is one character
	EXPECT_EQ(ETokenKind::KwNpc, tabTokens[5].Kind);

	// Reserved word patterns are single tokens with their index.
	vector<SToken> patternTokens;
	vector<SDiagnostic> patternDiagnostics;
	lexScript("trigger_event_8 set_timer_t3 set_timer_t4 trigger_event_9\n", "t.kai", patternTokens, patternDiagnostics);
	ASSERT_EQ(6u, patternTokens.size());
	EXPECT_EQ(ETokenKind::TriggerEvent, patternTokens[0].Kind);
	EXPECT_DOUBLE_EQ(8.0, patternTokens[0].Number);
	EXPECT_EQ(ETokenKind::SetTimer, patternTokens[1].Kind);
	EXPECT_DOUBLE_EQ(3.0, patternTokens[1].Number);
	EXPECT_EQ(ETokenKind::Identifier, patternTokens[2].Kind); // set_timer_t4 is not reserved
	EXPECT_EQ(ETokenKind::TriggerEvent, patternTokens[3].Kind); // trigger_event_9 is tokenized but rejected
	EXPECT_EQ(1u, patternDiagnostics.size());
	EXPECT_EQ(1u, patternDiagnostics[0].Line);
	EXPECT_NE(string::npos, patternDiagnostics[0].Message.find("trigger_event_9"));
}

TEST(KaiScript, DiagnosticFormat)
{
	const SDiagnostic diagnostic("sample.kai", 12, 6, "unknown event 'player_target'");
	EXPECT_EQ("sample.kai:12:6: unknown event 'player_target'", diagnostic.format());

	const SParseResult result = parseScript("npc a\n  role wizard\n", "trainer_yubo.kai");
	ASSERT_FALSE(result.ok());
	EXPECT_NE(string::npos, result.Diagnostics[0].format().find("trainer_yubo.kai:2:8: "));
}

TEST(KaiScript, ParsesAllSectionsStatementsAndExpressions)
{
	const char *source = R"KAI(# header comment
npc trainer_yubo
  role    trainer
  post    wp_post
  sheet   yubo_trainer

routine
  06:00-08:00   eat      wp_fire      matis
  08:00-12:00   work     wp_post      matis  weight=5  variant=2  day=workday  p=0.25
  12:00-24:00   sleep    -            -
  13:00-18:00   wander   wp_well

on start_of_state: say "hello"

on player_target_npc
  eid = getCurrentPlayerEid()
  a, b = getMidPos()
  x = 1 + 2 * 3
  y = -(1 + 2)
  if x < 10 and not y == 0:
    say "line " + "two"
    emote "smile"
  else:
    sit_down
  while x > 0:
    x -= 1
    if x == 3: break
  for line in ["a", "b"]:
    say line
  for word in names:
    say word
  names = ["x", -1, 2m, true]
  say names[1]
  boss.heal(5)
  spawn
  despawn
  despawn immediately
  stand_up
  trigger_event_3
  set_timer_t2 10m
  wait 5s
  cancel_wait
  return

fn hp_of(eid, scale)
  hp = getPlayerStat(eid, "Hp")
  return hp * scale
)KAI";
	const SParseResult result = parseScript(source, "sample.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	const SScriptFile &file = result.File;

	ASSERT_TRUE(file.HasNpc);
	EXPECT_EQ("trainer_yubo", file.Npc.Alias);
	ASSERT_EQ(3u, file.Npc.Properties.size());
	EXPECT_EQ("role", file.Npc.Properties[0].Name);
	EXPECT_EQ("trainer", file.Npc.Properties[0].Value);
	EXPECT_EQ("post", file.Npc.Properties[1].Name);
	EXPECT_EQ("wp_post", file.Npc.Properties[1].Value);
	EXPECT_EQ("sheet", file.Npc.Properties[2].Name);
	EXPECT_EQ("yubo_trainer", file.Npc.Properties[2].Value);

	ASSERT_TRUE(file.HasRoutine);
	ASSERT_EQ(4u, file.Routine.Rows.size());
	const SRoutineRow &row0 = file.Routine.Rows[0];
	EXPECT_EQ(360u, row0.FromMinute);
	EXPECT_EQ(480u, row0.ToMinute);
	EXPECT_EQ("eat", row0.Activity);
	EXPECT_EQ("wp_fire", row0.Waypoint);
	EXPECT_EQ("matis", row0.Zone);
	EXPECT_FALSE(row0.HasWeight);
	EXPECT_FALSE(row0.HasVariant);
	EXPECT_TRUE(row0.Day.empty());
	EXPECT_FALSE(row0.HasP);
	const SRoutineRow &row1 = file.Routine.Rows[1];
	EXPECT_EQ("work", row1.Activity);
	EXPECT_TRUE(row1.HasWeight);
	EXPECT_DOUBLE_EQ(5.0, row1.Weight);
	EXPECT_TRUE(row1.HasVariant);
	EXPECT_DOUBLE_EQ(2.0, row1.Variant);
	EXPECT_EQ("workday", row1.Day);
	EXPECT_TRUE(row1.HasP);
	EXPECT_DOUBLE_EQ(0.25, row1.P);
	const SRoutineRow &row2 = file.Routine.Rows[2];
	EXPECT_EQ(1440u, row2.ToMinute);
	EXPECT_EQ("-", row2.Waypoint);
	EXPECT_EQ("-", row2.Zone);
	const SRoutineRow &row3 = file.Routine.Rows[3];
	EXPECT_EQ("wander", row3.Activity);
	EXPECT_EQ("wp_well", row3.Waypoint);
	EXPECT_EQ("-", row3.Zone);

	ASSERT_EQ(2u, file.Handlers.size());
	EXPECT_EQ("start_of_state", file.Handlers[0].Event);
	ASSERT_EQ(1u, file.Handlers[0].Body.size());
	EXPECT_EQ(EStmtKind::Say, file.Handlers[0].Body[0].Kind);

	EXPECT_EQ("player_target_npc", file.Handlers[1].Event);
	const vector<SStmt> &body = file.Handlers[1].Body;
	ASSERT_EQ(20u, body.size());

	// 0: eid = getCurrentPlayerEid()
	EXPECT_EQ(EStmtKind::Assign, body[0].Kind);
	EXPECT_EQ("=", body[0].Op);
	EXPECT_EQ("eid", body[0].Targets[0]);
	EXPECT_EQ(EExprKind::Call, body[0].Value.Kind);
	EXPECT_EQ("getCurrentPlayerEid", body[0].Value.Text);
	EXPECT_TRUE(body[0].Value.Operands.empty());
	// 1: a, b = getMidPos()
	ASSERT_EQ(2u, body[1].Targets.size());
	EXPECT_EQ("a", body[1].Targets[0]);
	EXPECT_EQ("b", body[1].Targets[1]);
	EXPECT_EQ(EExprKind::Call, body[1].Value.Kind);
	// 2: x = 1 + 2 * 3
	const SExpr &sum = body[2].Value;
	ASSERT_EQ(EExprKind::Binary, sum.Kind);
	EXPECT_EQ("+", sum.Text);
	ASSERT_EQ(2u, sum.Operands.size());
	EXPECT_EQ(EExprKind::Number, sum.Operands[0].Kind);
	EXPECT_DOUBLE_EQ(1.0, sum.Operands[0].Number);
	ASSERT_EQ(EExprKind::Binary, sum.Operands[1].Kind);
	EXPECT_EQ("*", sum.Operands[1].Text);
	EXPECT_DOUBLE_EQ(2.0, sum.Operands[1].Operands[0].Number);
	EXPECT_DOUBLE_EQ(3.0, sum.Operands[1].Operands[1].Number);
	// 3: y = -(1 + 2)
	const SExpr &negative = body[3].Value;
	ASSERT_EQ(EExprKind::Unary, negative.Kind);
	EXPECT_EQ("-", negative.Text);
	ASSERT_EQ(1u, negative.Operands.size());
	EXPECT_EQ(EExprKind::Binary, negative.Operands[0].Kind);
	EXPECT_EQ("+", negative.Operands[0].Text);
	// 4: if x < 10 and not y == 0
	const SStmt &ifStmt = body[4];
	ASSERT_EQ(EStmtKind::If, ifStmt.Kind);
	ASSERT_EQ(EExprKind::Binary, ifStmt.Value.Kind);
	EXPECT_EQ("and", ifStmt.Value.Text);
	ASSERT_EQ(2u, ifStmt.Value.Operands.size());
	EXPECT_EQ("<", ifStmt.Value.Operands[0].Text);
	ASSERT_EQ(EExprKind::Unary, ifStmt.Value.Operands[1].Kind);
	EXPECT_EQ("not", ifStmt.Value.Operands[1].Text);
	EXPECT_EQ("==", ifStmt.Value.Operands[1].Operands[0].Text);
	ASSERT_EQ(2u, ifStmt.Body.size());
	EXPECT_EQ(EStmtKind::Say, ifStmt.Body[0].Kind);
	EXPECT_EQ("+", ifStmt.Body[0].Value.Text);
	EXPECT_EQ(EStmtKind::Emote, ifStmt.Body[1].Kind);
	ASSERT_EQ(1u, ifStmt.Else.size());
	EXPECT_EQ(EStmtKind::SitDown, ifStmt.Else[0].Kind);
	// 5: while x > 0: x -= 1; if x == 3: break
	const SStmt &whileStmt = body[5];
	ASSERT_EQ(EStmtKind::While, whileStmt.Kind);
	EXPECT_EQ(">", whileStmt.Value.Text);
	ASSERT_EQ(2u, whileStmt.Body.size());
	EXPECT_EQ(EStmtKind::Assign, whileStmt.Body[0].Kind);
	EXPECT_EQ("-=", whileStmt.Body[0].Op);
	ASSERT_EQ(EStmtKind::If, whileStmt.Body[1].Kind);
	ASSERT_EQ(1u, whileStmt.Body[1].Body.size());
	EXPECT_EQ(EStmtKind::Break, whileStmt.Body[1].Body[0].Kind);
	// 6: for line in ["a", "b"]
	const SStmt &forList = body[6];
	ASSERT_EQ(EStmtKind::For, forList.Kind);
	EXPECT_EQ("line", forList.Targets[0]);
	ASSERT_EQ(EExprKind::List, forList.Value.Kind);
	ASSERT_EQ(2u, forList.Value.Operands.size());
	EXPECT_EQ("a", forList.Value.Operands[0].Text);
	EXPECT_EQ("b", forList.Value.Operands[1].Text);
	ASSERT_EQ(1u, forList.Body.size());
	EXPECT_EQ(EStmtKind::Say, forList.Body[0].Kind);
	EXPECT_EQ("line", forList.Body[0].Value.Text);
	// 7: for word in names
	ASSERT_EQ(EStmtKind::For, body[7].Kind);
	ASSERT_EQ(EExprKind::Identifier, body[7].Value.Kind);
	EXPECT_EQ("names", body[7].Value.Text);
	// 8: names = ["x", -1, 2m, true]
	ASSERT_EQ(EStmtKind::Assign, body[8].Kind);
	ASSERT_EQ(EExprKind::List, body[8].Value.Kind);
	ASSERT_EQ(4u, body[8].Value.Operands.size());
	EXPECT_EQ("x", body[8].Value.Operands[0].Text);
	EXPECT_EQ(EExprKind::Number, body[8].Value.Operands[1].Kind);
	EXPECT_DOUBLE_EQ(-1.0, body[8].Value.Operands[1].Number);
	EXPECT_EQ(EExprKind::Duration, body[8].Value.Operands[2].Kind);
	EXPECT_DOUBLE_EQ(1200.0, body[8].Value.Operands[2].Number);
	EXPECT_EQ(EExprKind::Boolean, body[8].Value.Operands[3].Kind);
	EXPECT_DOUBLE_EQ(1.0, body[8].Value.Operands[3].Number);
	// 9: say names[1]
	ASSERT_EQ(EExprKind::Index, body[9].Value.Kind);
	EXPECT_DOUBLE_EQ(1.0, body[9].Value.Number);
	ASSERT_EQ(1u, body[9].Value.Operands.size());
	EXPECT_EQ("names", body[9].Value.Operands[0].Text);
	// 10: boss.heal(5)
	ASSERT_EQ(EStmtKind::Call, body[10].Kind);
	EXPECT_EQ(EExprKind::Call, body[10].Value.Kind);
	EXPECT_EQ("boss", body[10].Value.Context);
	EXPECT_EQ("heal", body[10].Value.Text);
	ASSERT_EQ(1u, body[10].Value.Operands.size());
	EXPECT_DOUBLE_EQ(5.0, body[10].Value.Operands[0].Number);
	// 11..15: verbs
	EXPECT_EQ(EStmtKind::Spawn, body[11].Kind);
	EXPECT_EQ(EStmtKind::Despawn, body[12].Kind);
	EXPECT_FALSE(body[12].Immediate);
	EXPECT_EQ(EStmtKind::Despawn, body[13].Kind);
	EXPECT_TRUE(body[13].Immediate);
	EXPECT_EQ(EStmtKind::StandUp, body[14].Kind);
	// 15..19: trigger_event_3, set_timer_t2 10m, wait, cancel_wait, return
	EXPECT_EQ(EStmtKind::TriggerEvent, body[15].Kind);
	EXPECT_EQ(3u, body[15].Index);
	EXPECT_EQ(EStmtKind::SetTimer, body[16].Kind);
	EXPECT_EQ(2u, body[16].Index);
	EXPECT_EQ(EExprKind::Duration, body[16].Value.Kind);
	EXPECT_DOUBLE_EQ(6000.0, body[16].Value.Number);
	EXPECT_TRUE(body[16].HasValue);
	EXPECT_EQ(EStmtKind::Wait, body[17].Kind);
	EXPECT_EQ(EExprKind::Duration, body[17].Value.Kind);
	EXPECT_DOUBLE_EQ(50.0, body[17].Value.Number);
	EXPECT_TRUE(body[17].HasValue);
	EXPECT_EQ(EStmtKind::CancelWait, body[18].Kind);
	EXPECT_FALSE(body[18].HasValue);
	EXPECT_EQ(EStmtKind::Return, body[19].Kind);
	EXPECT_FALSE(body[19].HasValue);

	ASSERT_EQ(1u, file.Functions.size());
	const SFunction &function = file.Functions[0];
	EXPECT_EQ("hp_of", function.Name);
	ASSERT_EQ(2u, function.Params.size());
	EXPECT_EQ("eid", function.Params[0].Name);
	EXPECT_EQ("scale", function.Params[1].Name);
	ASSERT_EQ(2u, function.Body.size());
	EXPECT_EQ(EStmtKind::Assign, function.Body[0].Kind);
	EXPECT_EQ(EStmtKind::Return, function.Body[1].Kind);
	EXPECT_TRUE(function.Body[1].HasValue);
	EXPECT_EQ("*", function.Body[1].Value.Text);
}

// NPC-92: behaviour sections with on enter, on leave, every and go.
TEST(KaiScript, ParsesBehavioursAndGo)
{
	const char *source = R"KAI(npc watcher
  sheet s

behaviour patrol
  on enter
    sit_down
  every 10s
    emote "smile"
  on leave
    stand_up

behaviour watch
  on enter: say "watching"

on start_of_state
  go patrol
)KAI";
	const SParseResult result = parseScript(source, "behaviours.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	const SScriptFile &file = result.File;
	ASSERT_EQ(2u, file.Behaviours.size());

	const SBehaviour &patrol = file.Behaviours[0];
	EXPECT_EQ("patrol", patrol.Name);
	EXPECT_TRUE(patrol.HasEnter);
	ASSERT_EQ(1u, patrol.EnterBody.size());
	EXPECT_EQ(EStmtKind::SitDown, patrol.EnterBody[0].Kind);
	EXPECT_TRUE(patrol.HasLeave);
	ASSERT_EQ(1u, patrol.LeaveBody.size());
	EXPECT_EQ(EStmtKind::StandUp, patrol.LeaveBody[0].Kind);
	EXPECT_TRUE(patrol.HasEvery);
	EXPECT_EQ(EExprKind::Duration, patrol.EveryInterval.Kind);
	EXPECT_DOUBLE_EQ(100.0, patrol.EveryInterval.Number);
	ASSERT_EQ(1u, patrol.EveryBody.size());
	EXPECT_EQ(EStmtKind::Emote, patrol.EveryBody[0].Kind);
	EXPECT_EQ("smile", patrol.EveryBody[0].Value.Text);

	const SBehaviour &watch = file.Behaviours[1];
	EXPECT_EQ("watch", watch.Name);
	EXPECT_TRUE(watch.HasEnter);
	EXPECT_FALSE(watch.HasLeave);
	EXPECT_FALSE(watch.HasEvery);
	ASSERT_EQ(1u, watch.EnterBody.size());
	EXPECT_EQ(EStmtKind::Say, watch.EnterBody[0].Kind);

	ASSERT_EQ(1u, file.Handlers.size());
	ASSERT_EQ(1u, file.Handlers[0].Body.size());
	const SStmt &go = file.Handlers[0].Body[0];
	EXPECT_EQ(EStmtKind::Go, go.Kind);
	ASSERT_EQ(1u, go.Targets.size());
	EXPECT_EQ("patrol", go.Targets[0]);
	ASSERT_EQ(1u, go.TargetPositions.size());
}

namespace
{
	struct SExample
	{
		const char *Name;
		const char *Source;
	};

	const SExample SpecExamples[] = {
		{ "7.1 schedule", R"KAI(# townsman_well.kai
# A townsman with a fixed work morning and free afternoons that vary by day.
npc townsman_well
  role    npc
  post    wp_workshop
  sheet   yubo_townsman

routine
  06:00-08:00   eat      wp_fire      matis
  08:00-13:00   work     wp_workshop  matis
  13:00-18:00   wander   wp_well      matis  weight=5  day=workday
  13:00-18:00   chat     wp_well      matis  weight=3  day=workday
  13:00-18:00   look     wp_bridge    matis  weight=1  day=workday
  13:00-18:00   chat     wp_well      matis  weight=1  day=festival
  13:00-18:00   look     wp_shrine    matis  day=festival  p=0.2
  18:00-22:00   chat     wp_well      matis
  22:00-24:00   sleep    wp_mat       -

on user_event_9
  # the KAI schedule runner fires user event 9 at every slot boundary
  emote "smile"
)KAI" },
		{ "7.2 event", R"KAI(# greeter_plaza.kai
# Greets a player who targets the NPC.
npc greeter_plaza
  role   npc
  post   wp_plaza
  sheet  yubo_storyteller

on player_target_npc
  eid = getCurrentPlayerEid()
  hp = getPlayerStat(eid, "Hp")
  if hp < 20:  say "You look hurt, traveller. Rest at the fire."
  else:        emote "smile"
)KAI" },
		{ "7.3 function", R"KAI(# guard_gate.kai
# A helper with a parameter and a return value, used from two handlers.
npc guard_gate
  role   guard
  post   wp_gate
  sheet  guard_gate

fn hp_of(eid)
  local hp = getPlayerStat(eid, "Hp")
  return hp

on player_target_npc
  eid = getCurrentPlayerEid()
  if hp_of(eid) < 25: say "You should see a healer."
  else:               say "Stay sharp."

on bot_begin_fight
  n = getAggroListSize(0)
  if n > 0:
    eid = getAggroListElement(0, 0)
    if hp_of(eid) < 25: emote "smile"
)KAI" },
		{ "7.4 list", R"KAI(# well_lines.kai
# A fixed list of lines, unrolled at load; no list exists at runtime.
npc well_crier
  role   npc
  post   wp_well
  sheet  yubo_crier

on start_of_state
  greetings = ["Good day to you.", "The well is fresh today.", "Rest if you need to."]
  for line in greetings:
    say line
    emote "smile"
)KAI" },
		{ "7.5 break", R"KAI(# fight_target.kai
# Pick the first living player on the aggro list and leave the loop.
npc guard_well
  role   guard
  post   wp_well
  sheet  guard_well

on bot_begin_fight
  n = getAggroListSize(0)
  i = 0
  target = ""
  while i < n:
    eid = getAggroListElement(0, i)
    if isPlayerAlived(eid):
      target = eid
      break
    i += 1
  if target != "": say "Back away from the well!"
)KAI" },
		{ "7.6 event chain", R"KAI(# shrine_chain.kai
# Visitor arrives, the keeper waits on a timer, then a user event
# continues the scene on the same group.
npc shrine_keeper
  role   giver
  post   wp_shrine
  sheet  yubo_keeper

on start_of_state
  step = 0

on player_arrived_trigger_zone
  if step == 0:
    say "Welcome, pilgrim."
    step = 1
    set_timer_t1 10m
  else:
    say "The shrine is busy. Come back later."

on timer_t1_triggered
  if step == 1:
    step = 2
    trigger_event_0

on user_event_0
  if step == 2:
    step = 3
    say "The candles are lit."
    emote "thank"
)KAI" },
		{ "7.8 behaviour", R"KAI(# gate_guard.kai
# A guard with two named behaviours: patrol and watch the gate.
npc gate_guard
  role   guard
  post   wp_gate
  sheet  guard_gate

behaviour patrol
  on enter
    emote "alert"
  every 1m
    say "All is quiet."
  on leave
    stand_up

behaviour watch_gate
  on enter
    sit_down
  on leave
    stand_up

on start_of_state
  go patrol

on user_event_9
  go watch_gate
)KAI" },
		{ "7.9 constants", R"KAI(# shrine_rules.kai
# File-level constants: a message, a threshold, a delay and a boolean.
const GREETING = "The shrine is closed."
const LOW_HP = 25
const HOLD = 10m
const STRICT = true

npc shrine_keeper
  role   giver
  post   wp_shrine
  sheet  yubo_keeper

on player_target_npc
  eid = getCurrentPlayerEid()
  if getPlayerStat(eid, "Hp") < LOW_HP and STRICT:
    say GREETING
    wait HOLD
  else:
    emote "smile"
)KAI" },
		{ "7.10 parameters", R"KAI(# shrine_param.kai
# One script for many tuned NPCs: parameters with defaults, overridden on
# the routine template line.
npc shrine_param
  role   giver
  post   wp_shrine
  sheet  yubo_keeper
  param  GREETING = "The shrine is closed."
  param  HOLD = 5s
  param  LOW_HP = 25

routine
  template GREETING="Welcome to the shrine." LOW_HP=40
  06:00-22:00 work wp_shrine matis

on player_target_npc
  eid = getCurrentPlayerEid()
  if getPlayerStat(eid, "Hp") < LOW_HP:
    say GREETING
    wait HOLD
)KAI" }
	};
}

TEST(KaiScript, ParsesSpecExamples)
{
	for (size_t i = 0; i < sizeof(SpecExamples) / sizeof(SpecExamples[0]); ++i)
	{
		SCOPED_TRACE(SpecExamples[i].Name);
		const SParseResult result = parseScript(SpecExamples[i].Source, "example.kai");
		EXPECT_TRUE(result.ok()) << firstDiagnosticText(result);
		EXPECT_TRUE(result.File.HasNpc);
	}
}

TEST(KaiScript, ParsesParametersAndTemplate)
{
	const char *source = R"KAI(npc tuned
  role   giver
  post   wp_post
  sheet  s
  param  SPEED = 3
  param  HOLD = 10m
  param  GREETING = "hello"
  param  STRICT = true

routine
  template SPEED=7 GREETING="bye" STRICT=false
  06:00-12:00 work wp_post matis
)KAI";
	const SParseResult result = parseScript(source, "params.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	const SNpcSection &npc = result.File.Npc;
	ASSERT_EQ(4u, npc.Params.size());
	EXPECT_EQ("SPEED", npc.Params[0].Name);
	EXPECT_EQ(EExprKind::Number, npc.Params[0].Value.Kind);
	EXPECT_DOUBLE_EQ(3.0, npc.Params[0].Value.Number);
	EXPECT_EQ("HOLD", npc.Params[1].Name);
	EXPECT_EQ(EExprKind::Duration, npc.Params[1].Value.Kind);
	EXPECT_DOUBLE_EQ(6000.0, npc.Params[1].Value.Number);
	EXPECT_EQ("GREETING", npc.Params[2].Name);
	EXPECT_EQ(EExprKind::String, npc.Params[2].Value.Kind);
	EXPECT_EQ("hello", npc.Params[2].Value.Text);
	EXPECT_EQ("STRICT", npc.Params[3].Name);
	EXPECT_EQ(EExprKind::Boolean, npc.Params[3].Value.Kind);
	EXPECT_TRUE(result.File.HasRoutine);
	ASSERT_TRUE(result.File.Routine.HasTemplate);
	EXPECT_EQ(11u, result.File.Routine.TemplatePos.Line);
	ASSERT_EQ(3u, result.File.Routine.TemplateOptions.size());
	EXPECT_EQ("SPEED", result.File.Routine.TemplateOptions[0].Name);
	EXPECT_DOUBLE_EQ(7.0, result.File.Routine.TemplateOptions[0].Value.Number);
	EXPECT_EQ("GREETING", result.File.Routine.TemplateOptions[1].Name);
	EXPECT_EQ("bye", result.File.Routine.TemplateOptions[1].Value.Text);
	EXPECT_EQ("STRICT", result.File.Routine.TemplateOptions[2].Name);
	EXPECT_EQ(EExprKind::Boolean, result.File.Routine.TemplateOptions[2].Value.Kind);
	EXPECT_DOUBLE_EQ(0.0, result.File.Routine.TemplateOptions[2].Value.Number);

	// Parameter and template line syntax errors.
	expectErrorOnLine("npc a\n  param SPEED\n", 2, "expected '=' after param name 'SPEED'");
	expectErrorOnLine("npc a\n  param = 1\n", 2, "expected param name after 'param'");
	expectErrorOnLine("npc a\n  param SPEED = SPEED\n", 2,
		"param value must be a number, duration, string or boolean literal");
	expectErrorOnLine("npc a\n  param SPEED = 1\n  param SPEED = 2\n", 3, "duplicate param name 'SPEED'");
	expectErrorOnLine("npc a\nroutine\n  template SPEED\n  06:00-12:00 work wp_a matis\n", 3,
		"expected '=' after template option 'SPEED'");
	expectErrorOnLine("npc a\nroutine\n  template SPEED=x\n  06:00-12:00 work wp_a matis\n", 3,
		"must be a number, duration, string or boolean literal");
	expectErrorOnLine("npc a\nroutine\n  template SPEED=1 SPEED=2\n  06:00-12:00 work wp_a matis\n", 3,
		"duplicate template option 'SPEED'");
	expectErrorOnLine("npc a\nroutine\n  06:00-12:00 work wp_a matis\n  template SPEED=1\n", 4,
		"template line must come before the first routine row");
	expectErrorOnLine("npc a\nroutine\n  template SPEED=1\n  template SPEED=2\n  06:00-12:00 work wp_a matis\n", 4,
		"duplicate template line");
	expectErrorOnLine("npc a\nroutine\n  template\n  06:00-12:00 work wp_a matis\n", 3,
		"expected template option 'name=value' after 'template'");
}

TEST(KaiScript, ParsesGuardAndParameterDefaults)
{
	const SParseResult result = parseScript("npc a\n  role npc\nfn area(w, h = 2)\n  return w * h\n\nfn rest(t = 30s)\n  say \"x\"\n\non start_of_state\n  guard hp > 1\n  say \"x\"\n",
		"guard.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);

	// Trailing parameter defaults keep the literal on the parameter.
	ASSERT_EQ(2u, result.File.Functions.size());
	const SFunction &area = result.File.Functions[0];
	ASSERT_EQ(2u, area.Params.size());
	EXPECT_FALSE(area.Params[0].HasDefault);
	EXPECT_TRUE(area.Params[1].HasDefault);
	EXPECT_EQ("h", area.Params[1].Name);
	EXPECT_EQ(EExprKind::Number, area.Params[1].DefaultValue.Kind);
	EXPECT_DOUBLE_EQ(2.0, area.Params[1].DefaultValue.Number);
	const SFunction &rest = result.File.Functions[1];
	ASSERT_EQ(1u, rest.Params.size());
	EXPECT_TRUE(rest.Params[0].HasDefault);
	EXPECT_EQ(EExprKind::Duration, rest.Params[0].DefaultValue.Kind);
	EXPECT_DOUBLE_EQ(300.0, rest.Params[0].DefaultValue.Number);

	// A guard keeps its condition on the statement.
	ASSERT_EQ(1u, result.File.Handlers.size());
	ASSERT_EQ(2u, result.File.Handlers[0].Body.size());
	const SStmt &guard = result.File.Handlers[0].Body[0];
	EXPECT_EQ(EStmtKind::Guard, guard.Kind);
	EXPECT_TRUE(guard.HasValue);
	EXPECT_EQ(EExprKind::Binary, guard.Value.Kind);
}

TEST(KaiScript, RejectsMalformedGuardsAndDefaults)
{
	expectErrorOnLine("npc a\non start_of_state\n  guard\n", 3, "expected guard condition after 'guard'");
	expectErrorOnLine("npc a\nfn f(a = 1, b)\n  return a\non start_of_state\n  x = f(2)\n", 2,
		"parameter 'b' needs a default value: it follows a parameter with one");
	expectErrorOnLine("npc a\nfn f(a = x)\n  return a\non start_of_state\n  x = f(2)\n", 2,
		"default value for parameter 'a' must be a number, duration, string or boolean literal");
}

TEST(KaiScript, AcceptsCrlfTabsAndMissingFinalNewline)
{
	const string crlf = "npc a\r\n\trole npc\r\n\tsheet yubo_a\r\n\r\non start_of_state\r\n\tsay \"x\"\r\n";
	const SParseResult result = parseScript(crlf, "crlf.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	ASSERT_TRUE(result.File.HasNpc);
	EXPECT_EQ("a", result.File.Npc.Alias);
	ASSERT_EQ(2u, result.File.Npc.Properties.size());
	ASSERT_EQ(1u, result.File.Handlers.size());

	const SParseResult noNewline = parseScript("npc a\n  role npc", "eof.kai");
	EXPECT_TRUE(noNewline.ok()) << firstDiagnosticText(noNewline);
	EXPECT_EQ("a", noNewline.File.Npc.Alias);
}

TEST(KaiScript, SyntaxErrorsReportTheLine)
{
	expectErrorOnLine("", 1, "expected npc section header");
	expectErrorOnLine("on start_of_state: say \"x\"\n", 1, "the first section must be npc");

	expectErrorOnLine("\nnpc\n  role npc\n", 2, "expected npc alias name");
	expectErrorOnLine("npc a\n  role wizard\n", 2, "unknown role");
	expectErrorOnLine("npc a\n  mood happy\n", 2, "expected npc property");
	expectErrorOnLine("npc a\n  role npc\n    sheet yubo\n", 3, "unexpected indentation");
	expectErrorOnLine("npc a\n  role npc\nnpc b\n  role npc\n", 3, "duplicate npc section");
	expectErrorOnLine("npc a\non start_of_state: say \"x\"\n", 1, "expected an indented block");

	expectErrorOnLine("npc a\nroutine\n  06:00-08:00  dance  wp_a  matis\n", 3, "unknown activity");
	expectErrorOnLine("npc a\nroutine\n  24:00-06:00  work  wp_a\n", 3, "24:00 is only valid as the end");
	expectErrorOnLine("npc a\nroutine\n  12:00-11:00  work  wp_a\n", 3, "slot end must be after its start");
	expectErrorOnLine("npc a\nroutine\n  25:00-26:00  work  wp_a\n", 3, "invalid time '25:00'");
	expectErrorOnLine("npc a\nroutine\n  6:00-08:00  work  wp_a\n", 3, "expected slot start time");
	expectErrorOnLine("npc a\nroutine\n  06:00-08:00  work  wp_a  weight=1.5\n", 3, "expected an integer value for 'weight'");
	expectErrorOnLine("npc a\nroutine\n  06:00-08:00  work  wp_a  foo=1\n", 3, "unknown slot option 'foo'");
	expectErrorOnLine("npc a\nroutine\n  06:00-08:00  work  wp_a  day=weekend\n", 3, "expected day type");
	expectErrorOnLine("npc a\nroutine\n  06:00-08:00  work  wp_a  p=5m\n", 3, "expected a number value for 'p'");

	expectErrorOnLine("npc a\non start_of_state\n  say \"hello\n", 3, "unterminated string literal");
	expectErrorOnLine("npc a\non start_of_state\n  say \"a\\q\"\n", 3, "unknown escape sequence");
	expectErrorOnLine("npc a\non start_of_state\n  say @\n", 3, "unexpected character '@'");
	expectErrorOnLine("npc a\non start_of_state\n  __kai_tmp = 1\n", 3, "reserved identifier");
	expectErrorOnLine("npc a\non start_of_state\n  trigger_event_9\n", 3, "trigger_event_9 is reserved");
	// `wait` and `cancel_wait` are reserved words (section 6.1): they are
	// statements, never names.
	expectErrorOnLine("npc a\non start_of_state\n  x = wait\n", 3, "expected expression, got 'wait'");
	expectErrorOnLine("npc a\non start_of_state\n  cancel_wait = 1\n", 3, "unexpected '=' at end of line");
	expectErrorOnLine("npc a\non start_of_state\n  wait\n", 3, "expected expression, got end of line");
	expectErrorOnLine("npc a\nbehaviour\n", 2, "expected behaviour name");
	expectErrorOnLine("npc a\nbehaviour idle\n  on dance\n    sit_down\n", 3, "expected 'enter' or 'leave'");
	expectErrorOnLine("npc a\nbehaviour idle\n  on enter\n    sit_down\n  on enter\n    stand_up\n", 5, "duplicate 'on enter'");
	expectErrorOnLine("npc a\nbehaviour idle\n  every\n    sit_down\n", 3, "expected a duration after 'every'");
	expectErrorOnLine("npc a\non start_of_state\n  go\n", 3, "expected behaviour name after 'go'");
	expectErrorOnLine("npc a\non start_of_state\n  if 1 < 2 < 3: say \"x\"\n", 3, "comparison does not chain");
	expectErrorOnLine("npc a\non start_of_state\n  if 1: while 0: say \"x\"\n", 3, "compound statement cannot follow ':'");
	expectErrorOnLine("npc a\non start_of_state\n  say \"a\"\n  else: say \"b\"\n", 4, "'else' has no matching 'if' at this indentation");
	expectErrorOnLine("npc a\non start_of_state\n  despawn soon\n", 3, "unexpected 'soon' at end of line");
	expectErrorOnLine("npc a\non start_of_state\n  if 1:\n    say \"a\"\n  else\n", 5, "expected an indented block");
	expectErrorOnLine("npc a\non start_of_state\non timer_t0_triggered: say \"x\"\n", 2, "expected an indented block");
	expectErrorOnLine("npc a\n    role npc\n  post wp_a\n", 3, "unexpected indentation; a section header starts at column 0");
	expectErrorOnLine("npc a\n  role npc\non start_of_state\n  say \"a\"\n    say \"b\"\n", 5, "unexpected indentation");

	// Longer than AIVM::MaxScriptTextSize (65536) bytes.
	string tooLong = "npc a\non start_of_state\n  say \"";
	tooLong.append(65537, 'a');
	tooLong += "\"\n";
	expectErrorOnLine(tooLong, 3, "string literal exceeds");

	// Mixed indentation: spaces and tabs in one line, then tabs and spaces in a file.
	expectErrorOnLine("npc a\n \trole npc\n", 2, "mixed spaces and tabs in indentation");
	expectErrorOnLine("npc a\n\trole npc\n  sheet yubo\n", 3, "mixed spaces and tabs in indentation");
}

TEST(KaiScript, ParsesFileLevelConstants)
{
	const char *source = R"KAI(const LIMIT = 25
const GREETING = "hello"
const DELAY = 10m
const STRICT = true
npc a
  role npc
const RATIO = 0.5
on start_of_state
  say GREETING
)KAI";
	const SParseResult result = parseScript(source, "consts.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	const SScriptFile &file = result.File;
	ASSERT_EQ(5u, file.Consts.size());
	EXPECT_EQ("LIMIT", file.Consts[0].Name);
	EXPECT_EQ(1u, file.Consts[0].Pos.Line);
	EXPECT_EQ(EExprKind::Number, file.Consts[0].Value.Kind);
	EXPECT_EQ(25.0, file.Consts[0].Value.Number);
	EXPECT_EQ(EValueType::Num, file.Consts[0].Value.Type);
	EXPECT_EQ("GREETING", file.Consts[1].Name);
	EXPECT_EQ(EExprKind::String, file.Consts[1].Value.Kind);
	EXPECT_EQ("hello", file.Consts[1].Value.Text);
	EXPECT_EQ(EValueType::Str, file.Consts[1].Value.Type);
	EXPECT_EQ("DELAY", file.Consts[2].Name);
	EXPECT_EQ(EExprKind::Duration, file.Consts[2].Value.Kind);
	EXPECT_EQ(6000.0, file.Consts[2].Value.Number);
	EXPECT_EQ(EExprKind::Boolean, file.Consts[3].Value.Kind);
	EXPECT_EQ(1.0, file.Consts[3].Value.Number);
	EXPECT_EQ(EExprKind::Number, file.Consts[4].Value.Kind);
	EXPECT_EQ(0.5, file.Consts[4].Value.Number);
	ASSERT_TRUE(file.HasNpc);

	expectErrorOnLine("const LIMIT = 25\nconst LIMIT = 1\nnpc a\n  role npc\n", 2, "duplicate const name 'LIMIT'");
	expectErrorOnLine("const LIMIT = name\nnpc a\n  role npc\n", 1,
		"const value must be a number, duration, string or boolean literal");
	expectErrorOnLine("const LIMIT = 1 + 2\nnpc a\n  role npc\n", 1, "unexpected '+' at end of line");
	expectErrorOnLine("const LIMIT 25\nnpc a\n  role npc\n", 1, "expected '=' after const name 'LIMIT'");
	expectErrorOnLine("const = 25\nnpc a\n  role npc\n", 1, "expected const name after 'const'");
	// A const line is not a section: the first section must still be npc.
	expectErrorOnLine("const LIMIT = 25\nfn f()\n  return 1\n", 2, "the first section must be npc");
	expectErrorOnLine("const LIMIT = 25\n", 1, "expected npc section header");
	// `const` is a reserved word, never a variable name.
	expectErrorOnLine("npc a\n  role npc\non start_of_state\n  const = 1\n", 4, "expected statement");
}

namespace
{
	SParseResult parseAnalyzed(const string &source, const string &fileName)
	{
		SParseResult result = parseScript(source, fileName);
		if (result.ok())
			analyzeScript(result.File, result.Diagnostics);
		return result;
	}

	EValueType variableType(const SScriptFile &file, const string &name)
	{
		map<string, EValueType>::const_iterator found = file.VariableTypes.find(name);
		return found == file.VariableTypes.end() ? EValueType::Unknown : found->second;
	}

	void expectSemanticError(const string &source, uint32 line, const string &messagePart)
	{
		const SParseResult result = parseAnalyzed(source, "semantic.kai");
		EXPECT_FALSE(result.ok()) << "expected an error for:\n" << source;
		bool found = false;
		for (size_t i = 0; i < result.Diagnostics.size(); ++i)
		{
			const SDiagnostic &diagnostic = result.Diagnostics[i];
			if ((line == 0 || diagnostic.Line == line)
				&& diagnostic.Message.find(messagePart) != string::npos)
			{
				found = true;
				break;
			}
		}
		EXPECT_TRUE(found) << "missing diagnostic on line " << line << " with '" << messagePart
			<< "':\n" << firstDiagnosticText(result);
	}
}

TEST(KaiScriptSemantic, AnalyzesSpecExamples)
{
	for (size_t i = 0; i < sizeof(SpecExamples) / sizeof(SpecExamples[0]); ++i)
	{
		SCOPED_TRACE(SpecExamples[i].Name);
		const SParseResult result = parseAnalyzed(SpecExamples[i].Source, "example.kai");
		EXPECT_TRUE(result.ok()) << firstDiagnosticText(result);
	}
}

TEST(KaiScriptSemantic, ResolvesSignaturesTypesAndAnnotations)
{
	const char *source = R"KAI(npc trainer_yubo
  role    trainer
  post    wp_post
  sheet   yubo_trainer

on start_of_state
  step = 0

fn hp_of(eid)
  hp = getPlayerStat(eid, "Hp")
  return hp

on player_target_npc
  eid = getCurrentPlayerEid()
  msg = ""
  msg = getEventParam(0)
  x, y = getMidPos()
  b = context()
  boss = b
  boss.despawn(0)
  if hp_of(eid) < 25:
    say msg + "!"
  else:
    emote "smile"
  while x > 0:
    x -= 1
    break
  for line in ["a", "b"]:
    say line
)KAI";
	SParseResult result = parseScript(source, "sample.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	EXPECT_TRUE(analyzeScript(result.File, result.Diagnostics)) << firstDiagnosticText(result);
	const SScriptFile &file = result.File;

	ASSERT_EQ(2u, file.Handlers.size());
	ASSERT_EQ(1u, file.Handlers[0].Body.size());
	EXPECT_EQ(EValueType::Num, file.Handlers[0].Body[0].Value.Type);
	const vector<SStmt> &body = file.Handlers[1].Body;
	ASSERT_EQ(10u, body.size());
	// 0: eid = getCurrentPlayerEid()
	EXPECT_EQ("getCurrentPlayerEid__s", body[0].Value.Signature);
	EXPECT_EQ(EValueType::Str, body[0].Value.Type);
	// 2: msg = getEventParam(0), target msg is str so the str overload wins
	ASSERT_EQ(EStmtKind::Assign, body[2].Kind);
	EXPECT_EQ("getEventParam_f_s", body[2].Value.Signature);
	EXPECT_EQ(EValueType::Str, body[2].Value.Type);
	// 3: x, y = getMidPos()
	ASSERT_EQ(EStmtKind::Assign, body[3].Kind);
	EXPECT_EQ("getMidPos__ff", body[3].Value.Signature);
	ASSERT_EQ(2u, body[3].Value.OutTypes.size());
	EXPECT_EQ(EValueType::Num, body[3].Value.OutTypes[0]);
	EXPECT_EQ(EValueType::Num, body[3].Value.OutTypes[1]);
	// 4: b = context()
	EXPECT_EQ("context__c", body[4].Value.Signature);
	EXPECT_EQ(EValueType::Ctx, body[4].Value.Type);
	// 5: boss = b
	EXPECT_EQ(EValueType::Ctx, body[5].Value.Type);
	// 6: boss.despawn(0)
	ASSERT_EQ(EStmtKind::Call, body[6].Kind);
	EXPECT_EQ("boss", body[6].Value.Context);
	EXPECT_EQ("despawn_f_", body[6].Value.Signature);
	EXPECT_EQ(EValueType::Void, body[6].Value.Type);
	// 7: if hp_of(eid) < 25
	ASSERT_EQ(EStmtKind::If, body[7].Kind);
	EXPECT_EQ(EExprKind::Call, body[7].Value.Operands[0].Kind);
	EXPECT_TRUE(body[7].Value.Operands[0].IsUserFunction);
	EXPECT_EQ(EValueType::Num, body[7].Value.Operands[0].Type);
	// 8: while x > 0
	EXPECT_EQ(EStmtKind::While, body[8].Kind);
	// 9: for line in ["a", "b"]
	ASSERT_EQ(EStmtKind::For, body[9].Kind);
	EXPECT_EQ(EValueType::Str, body[9].Value.Type);

	ASSERT_EQ(1u, file.Functions.size());
	const SFunction &function = file.Functions[0];
	EXPECT_TRUE(function.ReturnsValue);
	EXPECT_EQ(EValueType::Num, function.ReturnType);
	ASSERT_EQ(1u, function.ParamTypes.size());
	EXPECT_EQ(EValueType::Str, function.ParamTypes[0]);

	EXPECT_EQ(EValueType::Num, variableType(file, "step"));
	EXPECT_EQ(EValueType::Str, variableType(file, "eid"));
	EXPECT_EQ(EValueType::Str, variableType(file, "msg"));
	EXPECT_EQ(EValueType::Num, variableType(file, "x"));
	EXPECT_EQ(EValueType::Num, variableType(file, "y"));
	EXPECT_EQ(EValueType::Ctx, variableType(file, "b"));
	EXPECT_EQ(EValueType::Ctx, variableType(file, "boss"));
	EXPECT_EQ(EValueType::Str, variableType(file, "line"));
	EXPECT_EQ(EValueType::Num, variableType(file, "hp"));
}

TEST(KaiScriptSemantic, ResolvesOverloadsByTargetAndCondition)
{
	const char *source = R"KAI(npc a
  role npc
on start_of_state
  s = ""
  s = getEventParam(0)
  n = 0
  n = getEventParam(0)
  if getEventParam(0) > 0: say "x"
  s = dataGetVar("k")
  n = getNelVar("k")
)KAI";
	const SParseResult result = parseAnalyzed(source, "overloads.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	const vector<SStmt> &body = result.File.Handlers[0].Body;
	ASSERT_EQ(7u, body.size());
	EXPECT_EQ("getEventParam_f_s", body[1].Value.Signature);
	EXPECT_EQ("getEventParam_f_f", body[3].Value.Signature);
	ASSERT_EQ(EStmtKind::If, body[4].Kind);
	ASSERT_EQ(EExprKind::Binary, body[4].Value.Kind);
	EXPECT_EQ("getEventParam_f_f", body[4].Value.Operands[0].Signature);
	EXPECT_EQ("dataGetVar_s_s", body[5].Value.Signature);
	EXPECT_EQ("getNelVar_s_f", body[6].Value.Signature);
}

TEST(KaiScriptSemantic, ReportsWrongArityAndOverloadErrors)
{
	expectSemanticError("npc a\n  role npc\non start_of_state\n  x = getAggroListSize(1, 2)\n", 4,
		"call to 'getAggroListSize' matches no native signature");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  getAggroListSize(0)\n", 4,
		"call to 'getAggroListSize' matches no native signature for (num)");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  x = getAggroListSize(\"a\")\n", 4,
		"matches no native signature for (str)");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  x = getEventParam(0)\n", 4,
		"ambiguous call 'getEventParam': give the target a type first");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  a, b = getAggroListSize(0)\n", 4,
		"call to 'getAggroListSize' matches no native signature");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  a, b = 1\n", 4,
		"tuple assignment needs a single call on the right");
}

TEST(KaiScriptSemantic, ReportsUnknownNames)
{
	expectSemanticError("npc a\n  role npc\non start_of_state\n  x = getPlayerHP(1)\n", 4, "unknown native 'getPlayerHP'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  x = helper(1)\n", 4, "unknown function 'helper'");
	expectSemanticError("npc a\n  role npc\non player_target\n  say \"x\"\n", 3, "unknown event 'player_target'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  say \"a\"\non start_of_state\n  say \"b\"\n", 5,
		"duplicate handler for event 'start_of_state'");
	expectSemanticError("npc a\n  role npc\n  role guard\n", 3, "duplicate property 'role'");
	expectSemanticError("npc a\n  role giver\n  sheet s\n", 1, "role 'giver' requires a 'post' property");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  boss.despawn(0)\n", 4, "unknown context 'boss'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  boss = 1\n  boss.despawn(0)\n", 5,
		"context 'boss' has type num, expected ctx");
}

TEST(KaiScriptSemantic, ChecksVariablesAndVerbs)
{
	expectSemanticError("npc a\n  role npc\non start_of_state\n  say x\n", 4,
		"variable 'x' is read before its first assignment");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  eid = getCurrentPlayerEid()\n  eid = 1\n", 5,
		"cannot assign num to variable 'eid' of type str");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  this = context()\n", 4, "cannot assign to 'this'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  s = \"\"\n  s += \"x\"\n", 5,
		"requires a num variable");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  say 1\n", 4, "say expects str, got num");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  emote 1\n", 4, "emote expects str, got num");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  set_timer_t0 \"x\"\n", 4,
		"set_timer expects num, got str");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  wait \"x\"\n", 4, "wait expects num, got str");
	expectSemanticError("npc a\n  role npc\nfn helper()\n  wait 5s\non start_of_state\n  say \"x\"\n", 4,
		"'wait' not allowed inside a function");

	const char *verbs = R"KAI(npc a
  role npc
on start_of_state
  say "ok"
  emote "smile"
  sit_down
  stand_up
  spawn
  despawn
  despawn immediately
  trigger_event_3
  set_timer_t2 10m
  wait 5s
  cancel_wait
)KAI";
	const SParseResult valid = parseAnalyzed(verbs, "verbs.kai");
	EXPECT_TRUE(valid.ok()) << firstDiagnosticText(valid);

	// The existing native signatures the verbs lower to resolve as plain calls.
	const char *lowered = R"KAI(npc a
  role npc
on start_of_state
  npcSay("ok", "say")
  sitDown()
  standUp()
  setEvent(3)
  setTimer(600, 2)
)KAI";
	const SParseResult loweredResult = parseAnalyzed(lowered, "lowered.kai");
	EXPECT_TRUE(loweredResult.ok()) << firstDiagnosticText(loweredResult);
}

TEST(KaiScriptSemantic, ChecksEmoteNames)
{
	// NPC-129: a literal emote name must be a real client emote animation
	// (doc/kai_emote_catalog.md). Dynamic values are checked at runtime in emote_s_.
	expectSemanticError("npc a\n  role npc\non start_of_state\n  emote \"appreciate\"\n", 4,
		"unknown emote 'appreciate' (not a client emote animation, see doc/kai_emote_catalog.md)");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  emote \"firework_01\"\n", 4,
		"unknown emote 'firework_01' (not a client emote animation, see doc/kai_emote_catalog.md)");

	const char *valid = R"KAI(npc a
  role npc
on start_of_state
  emote "smile"
  emote "agree"
  emote "thank"
)KAI";
	const SParseResult ok = parseAnalyzed(valid, "emotes.kai");
	EXPECT_TRUE(ok.ok()) << firstDiagnosticText(ok);

	// A str variable or expression is legal: the runtime gate covers it.
	const char *dynamic = R"KAI(npc a
  role npc
on start_of_state
  name = "smile"
  emote name
)KAI";
	const SParseResult dyn = parseAnalyzed(dynamic, "emote_dynamic.kai");
	EXPECT_TRUE(dyn.ok()) << firstDiagnosticText(dyn);
}

TEST(KaiScriptSemantic, ChecksConstants)
{
	const char *valid = R"KAI(const LIMIT = 25
const GREETING = "hello"
const WAIT = 10m
const STRICT = true
npc a
  role npc

on start_of_state
  if LIMIT > 1: say GREETING
  say GREETING + "!"
  set_timer_t0 WAIT
  if STRICT: say "strict"
)KAI";
	const SParseResult ok = parseAnalyzed(valid, "consts.kai");
	ASSERT_TRUE(ok.ok()) << firstDiagnosticText(ok);
	const vector<SStmt> &body = ok.File.Handlers[0].Body;
	ASSERT_EQ(4u, body.size());
	// LIMIT > 1: the identifier read resolves to num (const LIMIT).
	ASSERT_EQ(EStmtKind::If, body[0].Kind);
	ASSERT_EQ(EExprKind::Binary, body[0].Value.Kind);
	EXPECT_EQ(EExprKind::Identifier, body[0].Value.Operands[0].Kind);
	EXPECT_EQ(EValueType::Num, body[0].Value.Operands[0].Type);
	// say GREETING: const read resolves to str.
	ASSERT_EQ(EStmtKind::Say, body[0].Body[0].Kind);
	EXPECT_EQ(EValueType::Str, body[0].Body[0].Value.Type);
	// set_timer_t0 WAIT: duration const resolves to num.
	ASSERT_EQ(EStmtKind::SetTimer, body[2].Kind);
	EXPECT_EQ(EValueType::Num, body[2].Value.Type);

	// A later assignment to a const name is a load error.
	expectSemanticError("const LIMIT = 25\nnpc a\n  role npc\non start_of_state\n  LIMIT = 3\n", 5,
		"cannot assign to const 'LIMIT'");
	expectSemanticError("const LIMIT = 25\nnpc a\n  role npc\non start_of_state\n  LIMIT += 1\n", 5,
		"cannot assign to const 'LIMIT'");
	expectSemanticError("const LIMIT = 25\nnpc a\n  role npc\non start_of_state\n  for LIMIT in [1, 2]: say \"x\"\n", 5,
		"cannot assign to const 'LIMIT'");
	// Name conflicts with functions, parameters, locals and list bindings.
	expectSemanticError("const LIMIT = 25\nnpc a\n  role npc\nfn LIMIT()\n  return 1\non start_of_state\n  x = LIMIT()\n", 4,
		"function 'LIMIT' conflicts with const 'LIMIT'");
	expectSemanticError("const LIMIT = 25\nnpc a\n  role npc\nfn f(LIMIT)\n  return LIMIT\non start_of_state\n  x = f(1)\n", 4,
		"parameter 'LIMIT' conflicts with const 'LIMIT'");
	expectSemanticError("const LIMIT = 25\nnpc a\n  role npc\non start_of_state\n  local LIMIT = 1\n  say \"x\"\n", 5,
		"local name 'LIMIT' conflicts with const 'LIMIT'");
	expectSemanticError("const LIMIT = 25\nnpc a\n  role npc\non start_of_state\n  LIMIT = [1, 2]\n  say \"x\"\n", 5,
		"list name 'LIMIT' conflicts with const 'LIMIT'");
	// A misspelled const name stays the read-before-assignment load error.
	expectSemanticError("const LIMIT = 25\nnpc a\n  role npc\non start_of_state\n  say LIMITT\n", 5,
		"variable 'LIMITT' is read before its first assignment");
	// The const type is enforced like any other value.
	expectSemanticError("const NAME = \"x\"\nnpc a\n  role npc\non start_of_state\n  wait NAME\n", 5,
		"wait expects num, got str");
	// A const in a constant while condition is still caught as an endless loop.
	expectSemanticError("const FOREVER = 1\nnpc a\n  role npc\non start_of_state\n  while FOREVER: say \"x\"\n", 5,
		"while with a constant non-zero condition has no 'break'");
}

TEST(KaiScriptSemantic, ChecksParameters)
{
	const char *valid = R"KAI(npc tuned
  sheet s
  param LIMIT = 25
  param GREETING = "hello"
  param WAIT = 10m
  param STRICT = true

on start_of_state
  if LIMIT > 1: say GREETING
  say GREETING + "!"
  set_timer_t0 WAIT
  if STRICT: say "strict"
)KAI";
	const SParseResult ok = parseAnalyzed(valid, "params.kai");
	ASSERT_TRUE(ok.ok()) << firstDiagnosticText(ok);
	EXPECT_EQ(EValueType::Num, variableType(ok.File, "LIMIT"));
	EXPECT_EQ(EValueType::Str, variableType(ok.File, "GREETING"));
	EXPECT_EQ(EValueType::Num, variableType(ok.File, "WAIT"));
	EXPECT_EQ(EValueType::Num, variableType(ok.File, "STRICT"));

	// A parameter cannot be assigned; the read-before-assignment error stays
	// for a misspelled name.
	expectSemanticError("npc a\n  param LIMIT = 25\non start_of_state\n  LIMIT = 3\n", 4,
		"cannot assign to param 'LIMIT'");
	expectSemanticError("npc a\n  param LIMIT = 25\non start_of_state\n  LIMIT += 1\n", 4,
		"cannot assign to param 'LIMIT'");
	expectSemanticError("npc a\n  param LIMIT = 25\non start_of_state\n  for LIMIT in [1, 2]: say \"x\"\n", 4,
		"cannot assign to param 'LIMIT'");
	// Name conflicts with constants, natives, predeclared names, functions,
	// function parameters, locals and list bindings.
	expectSemanticError("const LIMIT = 25\nnpc a\n  param LIMIT = 1\n", 3,
		"param name 'LIMIT' conflicts with const 'LIMIT'");
	expectSemanticError("npc a\n  param info = 1\n", 2,
		"param name 'info' conflicts with native 'info'");
	expectSemanticError("npc a\n  param this = 1\n", 2,
		"param name 'this' conflicts with predeclared identifier 'this'");
	expectSemanticError("npc a\n  param LIMIT = 25\nfn LIMIT()\n  return 1\non start_of_state\n  x = LIMIT()\n", 3,
		"function 'LIMIT' conflicts with param 'LIMIT'");
	expectSemanticError("npc a\n  param LIMIT = 25\nfn f(LIMIT)\n  return LIMIT\non start_of_state\n  x = f(1)\n", 3,
		"parameter 'LIMIT' conflicts with param 'LIMIT'");
	expectSemanticError("npc a\n  param LIMIT = 25\non start_of_state\n  local LIMIT = 1\n  say \"x\"\n", 4,
		"local name 'LIMIT' conflicts with param 'LIMIT'");
	expectSemanticError("npc a\n  param LIMIT = 25\non start_of_state\n  LIMIT = [1, 2]\n  say \"x\"\n", 4,
		"list name 'LIMIT' conflicts with param 'LIMIT'");
	expectSemanticError("npc a\n  param LIMIT = 25\non start_of_state\n  say LIMITT\n", 4,
		"variable 'LIMITT' is read before its first assignment");
	// The declared type is enforced like any other value.
	expectSemanticError("npc a\n  param NAME = \"x\"\non start_of_state\n  wait NAME\n", 4,
		"wait expects num, got str");
}

TEST(KaiScriptSemantic, ChecksLocals)
{
	const char *validSource = R"KAI(npc local_scope
  sheet s

fn first_step(seed)
  local i = 0
  i += 1
  return i + seed

fn second_step(seed)
  local i = 100
  local seed = "shadow"
  return i

on start_of_state
  x = 1
  if x > 0:
    local x = "inner"
    say x
  y = x + 1
  local choice = 0
  for choice in [1, 2]:
    local doubled = choice * 2
    if 1:
      local again = doubled + 1
      choice += again
  local group = context()
  group.despawn(0)
  say "done"

on player_target_npc
  a = first_step(1)
  b = second_step(2)
  if a > b:
    say "first"
)KAI";
	const SParseResult valid = parseAnalyzed(validSource, "locals.kai");
	ASSERT_TRUE(valid.ok()) << firstDiagnosticText(valid);
	const SScriptFile &file = valid.File;

	ASSERT_EQ(2u, file.Functions.size());
	const SFunction &first = file.Functions[0];
	ASSERT_EQ(3u, first.Body.size());
	const SStmt &firstI = first.Body[0];
	ASSERT_EQ(EStmtKind::Local, firstI.Kind);
	EXPECT_EQ("i", firstI.Targets[0]);
	EXPECT_EQ(EValueType::Num, firstI.Value.Type);
	ASSERT_EQ(1u, firstI.TargetLocalStorages.size());
	EXPECT_EQ(0u, firstI.TargetLocalStorages[0].find("__kai_l_"));
	const SStmt &firstIncrement = first.Body[1];
	ASSERT_EQ(EStmtKind::Assign, firstIncrement.Kind);
	EXPECT_EQ("+=", firstIncrement.Op);
	ASSERT_EQ(1u, firstIncrement.TargetLocalStorages.size());
	EXPECT_EQ(firstI.TargetLocalStorages[0], firstIncrement.TargetLocalStorages[0]);
	const SStmt &firstReturn = first.Body[2];
	ASSERT_EQ(EStmtKind::Return, firstReturn.Kind);
	ASSERT_EQ(EExprKind::Binary, firstReturn.Value.Kind);
	ASSERT_EQ(2u, firstReturn.Value.Operands.size());
	EXPECT_EQ(firstI.TargetLocalStorages[0], firstReturn.Value.Operands[0].LocalStorage);
	EXPECT_EQ("seed", firstReturn.Value.Operands[1].Text);
	EXPECT_TRUE(firstReturn.Value.Operands[1].LocalStorage.empty());

	const SFunction &second = file.Functions[1];
	ASSERT_EQ(3u, second.Body.size());
	const SStmt &secondI = second.Body[0];
	ASSERT_EQ(EStmtKind::Local, secondI.Kind);
	EXPECT_EQ("i", secondI.Targets[0]);
	ASSERT_EQ(1u, secondI.TargetLocalStorages.size());
	EXPECT_EQ(0u, secondI.TargetLocalStorages[0].find("__kai_l_"));
	EXPECT_NE(firstI.TargetLocalStorages[0], secondI.TargetLocalStorages[0]);
	const SStmt &secondSeed = second.Body[1];
	ASSERT_EQ(EStmtKind::Local, secondSeed.Kind);
	EXPECT_EQ("seed", secondSeed.Targets[0]);
	EXPECT_EQ(EValueType::Str, secondSeed.Value.Type);
	EXPECT_FALSE(secondSeed.TargetLocalStorages[0].empty());
	EXPECT_NE(secondI.TargetLocalStorages[0], secondSeed.TargetLocalStorages[0]);
	const SStmt &secondReturn = second.Body[2];
	ASSERT_EQ(EStmtKind::Return, secondReturn.Kind);
	EXPECT_EQ(EExprKind::Identifier, secondReturn.Value.Kind);
	EXPECT_EQ(secondI.TargetLocalStorages[0], secondReturn.Value.LocalStorage);

	ASSERT_EQ(2u, file.Handlers.size());
	const vector<SStmt> &body = file.Handlers[0].Body;
	ASSERT_EQ(8u, body.size());
	const SStmt &globalX = body[0];
	ASSERT_EQ(EStmtKind::Assign, globalX.Kind);
	EXPECT_TRUE(globalX.TargetLocalStorages[0].empty());
	ASSERT_EQ(EStmtKind::If, body[1].Kind);
	ASSERT_EQ(2u, body[1].Body.size());
	const SStmt &shadowX = body[1].Body[0];
	ASSERT_EQ(EStmtKind::Local, shadowX.Kind);
	EXPECT_EQ("x", shadowX.Targets[0]);
	EXPECT_EQ(EValueType::Str, shadowX.Value.Type);
	ASSERT_EQ(1u, shadowX.TargetLocalStorages.size());
	EXPECT_FALSE(shadowX.TargetLocalStorages[0].empty());
	const SStmt &sayX = body[1].Body[1];
	ASSERT_EQ(EStmtKind::Say, sayX.Kind);
	EXPECT_EQ(EExprKind::Identifier, sayX.Value.Kind);
	EXPECT_EQ(shadowX.TargetLocalStorages[0], sayX.Value.LocalStorage);
	const SStmt &afterShadow = body[2];
	ASSERT_EQ(EStmtKind::Assign, afterShadow.Kind);
	EXPECT_TRUE(afterShadow.TargetLocalStorages[0].empty());
	ASSERT_EQ(EExprKind::Binary, afterShadow.Value.Kind);
	ASSERT_EQ(2u, afterShadow.Value.Operands.size());
	const SExpr &groupX = afterShadow.Value.Operands[0];
	EXPECT_EQ("x", groupX.Text);
	EXPECT_TRUE(groupX.LocalStorage.empty());
	EXPECT_EQ(EValueType::Num, groupX.Type);

	const SStmt &choice = body[3];
	ASSERT_EQ(EStmtKind::Local, choice.Kind);
	const SStmt &loop = body[4];
	ASSERT_EQ(EStmtKind::For, loop.Kind);
	ASSERT_EQ(1u, loop.TargetLocalStorages.size());
	EXPECT_EQ(choice.TargetLocalStorages[0], loop.TargetLocalStorages[0]);
	ASSERT_EQ(EStmtKind::Local, loop.Body[0].Kind);

	const SStmt &group = body[5];
	ASSERT_EQ(EStmtKind::Local, group.Kind);
	EXPECT_EQ(EValueType::Ctx, group.Value.Type);
	const SStmt &despawn = body[6];
	ASSERT_EQ(EStmtKind::Call, despawn.Kind);
	EXPECT_EQ("group", despawn.Value.Context);
	EXPECT_EQ(group.TargetLocalStorages[0], despawn.Value.ContextLocalStorage);

	const vector<SStmt> &targetBody = file.Handlers[1].Body;
	ASSERT_EQ(3u, targetBody.size());
	ASSERT_EQ(EStmtKind::Assign, targetBody[0].Kind);
	EXPECT_TRUE(targetBody[0].TargetLocalStorages[0].empty());
	EXPECT_EQ(EValueType::Num, targetBody[0].Value.Type);
	ASSERT_EQ(EStmtKind::Assign, targetBody[1].Kind);
	EXPECT_TRUE(targetBody[1].TargetLocalStorages[0].empty());
	EXPECT_EQ(EValueType::Num, targetBody[1].Value.Type);

	// Locals and parameters are not group variables; a shadowed group
	// variable keeps its own type.
	EXPECT_EQ(EValueType::Num, variableType(file, "x"));
	EXPECT_EQ(EValueType::Num, variableType(file, "y"));
	EXPECT_EQ(EValueType::Num, variableType(file, "a"));
	EXPECT_EQ(EValueType::Num, variableType(file, "b"));
	EXPECT_EQ(EValueType::Unknown, variableType(file, "i"));
	EXPECT_EQ(EValueType::Unknown, variableType(file, "seed"));
	EXPECT_EQ(EValueType::Unknown, variableType(file, "choice"));

	expectSemanticError("npc a\n  role npc\non start_of_state\n  local = 1\n", 4,
		"expected local variable name after 'local'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  local x\n", 4,
		"expected '=' after local variable name");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  local x =\n", 4,
		"expected expression after '='");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  say x\n  local x = 1\n", 4,
		"variable 'x' is read before its first assignment");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  if 1:\n    local x = 1\n  say x\n", 6,
		"variable 'x' is read before its first assignment");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  local x = 1\n  local x = 2\n", 5,
		"local name 'x' conflicts with another local 'x'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  local x = 1\n  if 1:\n    local x = 2\n", 6,
		"local name 'x' conflicts with another local 'x'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  names = [\"a\"]\n  local names = 1\n", 5,
		"local name 'names' conflicts with list 'names'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  local names = 1\n  names = [\"a\"]\n", 5,
		"list name 'names' conflicts with local variable 'names'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  local info = 1\n", 4,
		"local name 'info' conflicts with native 'info'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  local this = 1\n", 4,
		"local name 'this' conflicts with predeclared identifier 'this'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  local x = 1\n  x = \"s\"\n", 5,
		"cannot assign str to local variable 'x' of type num");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  local s = \"a\"\n  s += \"b\"\n", 5,
		"requires a num variable, 's' is str");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  local n = \"a\"\n  for n in [1, 2]:\n    say \"x\"\n", 5,
		"cannot assign num to local variable 'n' of type str");
}

TEST(KaiScriptSemantic, ChecksGuardStatements)
{
	// A guard in a handler body is fine; its condition must be num.
	const SParseResult ok = parseAnalyzed("npc a\n  role npc\non start_of_state\n  hp = 100\n  guard hp > 1\n  say \"x\"\n", "semantic.kai");
	EXPECT_TRUE(ok.ok()) << firstDiagnosticText(ok);
	expectSemanticError("npc a\n  role npc\non start_of_state\n  guard \"x\"\n", 4, "guard condition must be num, got str");
	// In a function the guard is a bare return: a value function rejects it.
	expectSemanticError("npc a\n  role npc\nfn f(a)\n  guard a > 0\n  return a\non start_of_state\n  x = f(1)\n", 4,
		"'guard' in a value function 'f'");
	// A guard inside a loop body is allowed (it leaves the handler body).
	const SParseResult loop = parseAnalyzed("npc a\n  role npc\non start_of_state\n  for n in [1, 2]:\n    guard n > 1\n    say \"x\"\n",
		"semantic.kai");
	EXPECT_TRUE(loop.ok()) << firstDiagnosticText(loop);
}

TEST(KaiScriptSemantic, ChecksDefaultParameters)
{
	// Omitted trailing parameters take their default value.
	const SParseResult ok = parseAnalyzed("npc a\n  role npc\nfn area(w, h = 2)\n  return w * h\non start_of_state\n  x = area(3)\n  y = area(3, 4)\n",
		"semantic.kai");
	EXPECT_TRUE(ok.ok()) << firstDiagnosticText(ok);
	// The call count range is required..total.
	expectSemanticError("npc a\n  role npc\nfn area(w, h = 2)\n  return w * h\non start_of_state\n  x = area(3, 4, 5)\n", 6,
		"call to 'area' expects 1..2 argument(s), got 3");
	expectSemanticError("npc a\n  role npc\nfn area(w, h = 2)\n  return w * h\non start_of_state\n  x = area()\n", 6,
		"call to 'area' expects 1..2 argument(s), got 0");
	// An argument must have the type of the parameter's default value.
	expectSemanticError("npc a\n  role npc\nfn tag(t = \"a\")\n  return t\non start_of_state\n  x = tag(1)\n", 6,
		"argument 1 has type num, default value of parameter 't' has type str");
	// A parameter type inferred at another call site and the default must agree.
	expectSemanticError("npc a\n  role npc\nfn g(a, b = \"x\")\n  return a\non start_of_state\n  x = g(1, 2)\n  y = g(1)\n", 7,
		"parameter 'b' has type num, its default value has type str");
	// An omitted default parameter counts as a call site.
	const SParseResult used = parseAnalyzed("npc a\n  role npc\nfn tag(t = \"a\")\n  return t\non start_of_state\n  x = tag()\n",
		"semantic.kai");
	EXPECT_TRUE(used.ok()) << firstDiagnosticText(used);
}

TEST(KaiScriptSemantic, ChecksFunctions)
{
	expectSemanticError("npc a\n  role npc\nfn f()\n  return 1\nfn f()\n  return 2\non start_of_state\n  say \"x\"\n", 5,
		"duplicate function 'f'");
	expectSemanticError("npc a\n  role npc\nfn info(a)\n  return a\non start_of_state\n  say \"x\"\n", 3,
		"function 'info' conflicts with native 'info'");
	expectSemanticError("npc a\n  role npc\nfn f(a, a)\n  return a\non start_of_state\n  say \"x\"\n", 3,
		"duplicate parameter 'a'");
	expectSemanticError("npc a\n  role npc\nfn f(eid)\n  return 1\non start_of_state\n  say \"x\"\n", 3,
		"parameter 'eid' of function 'f' has no call site");
	expectSemanticError("npc a\n  role npc\nfn hp_of(eid)\n  return 1\non start_of_state\n  x = hp_of(1, 2)\n", 6,
		"call to 'hp_of' expects 1 argument(s), got 2");
	expectSemanticError("npc a\n  role npc\nfn f(a)\n  return a\non start_of_state\n  x = f(1)\n  y = f(\"s\")\n", 7,
		"argument 1 has type str, parameter 'a' has type num");
	expectSemanticError("npc a\n  role npc\nfn f()\n  return\non start_of_state\n  x = f()\n", 6,
		"call to 'f' is a procedure and returns no value");
	expectSemanticError("npc a\n  role npc\nfn f()\n  if 1:\n    return 1\n  return\non start_of_state\n  x = f()\n", 6,
		"cannot mix 'return <expr>' and 'return' in function 'f'");
	expectSemanticError("npc a\n  role npc\nfn f()\n  if 1:\n    return 1\n  return \"s\"\non start_of_state\n  x = f()\n", 6,
		"return type mismatch in function 'f': expected num, got str");
	expectSemanticError("npc a\n  role npc\nfn f()\n  f()\non start_of_state\n  f()\n", 4,
		"recursive call to 'f'");

	const char *valueStatement = R"KAI(npc a
  role npc
fn f()
  return 1
on start_of_state
  f()
)KAI";
	const SParseResult valid = parseAnalyzed(valueStatement, "fn.kai");
	ASSERT_TRUE(valid.ok()) << firstDiagnosticText(valid);
	ASSERT_EQ(1u, valid.File.Functions.size());
	EXPECT_TRUE(valid.File.Functions[0].ReturnsValue);
	EXPECT_EQ(EValueType::Num, valid.File.Functions[0].ReturnType);
	const SStmt &callStmt = valid.File.Handlers[0].Body[0];
	ASSERT_EQ(EStmtKind::Call, callStmt.Kind);
	EXPECT_TRUE(callStmt.Value.IsUserFunction);
	EXPECT_EQ(EValueType::Void, callStmt.Value.Type);
}

// NPC-92: behaviour names, go targets, every intervals and the part rules.
TEST(KaiScriptSemantic, ChecksBehaviours)
{
	const char *validSource = R"KAI(npc walker
  sheet s
behaviour idle
  on enter
    sit_down
  every 30s
    stand_up
  on leave
    stand_up
behaviour walk
  on enter
    spawn
on start_of_state
  go idle
on user_event_0
  if 1: go walk
)KAI";
	const SParseResult valid = parseAnalyzed(validSource, "behaviours.kai");
	EXPECT_TRUE(valid.ok()) << firstDiagnosticText(valid);

	expectSemanticError("npc a\n  role npc\nbehaviour idle\n  on enter\n    sit_down\non start_of_state\n  go missing\n", 7,
		"unknown behaviour 'missing'");
	expectSemanticError("npc a\n  role npc\nbehaviour idle\n  on leave\n    go idle\n", 5,
		"'go' not allowed inside 'on leave'");
	expectSemanticError("npc a\n  role npc\nbehaviour idle\n  on enter\n    wait 5s\n", 5,
		"'wait' not allowed inside a behaviour");
	expectSemanticError("npc a\n  role npc\nbehaviour idle\n  on enter\n    sit_down\nbehaviour idle\n  on enter\n    sit_down\n", 6,
		"duplicate behaviour 'idle'");
	expectSemanticError("npc a\n  role npc\nbehaviour idle\n  every \"x\"\n    sit_down\n", 4,
		"every expects num, got str");
	expectSemanticError("npc a\n  role npc\nbehaviour idle\n  every 0s\n    sit_down\n", 4,
		"every duration must be positive");
}

namespace
{
	size_t testStringWord(const string &text)
	{
		NLMISC::TStringId id = NLMISC::CStringMapper::map(text);
		size_t word = 0;
		memcpy(&word, &id, sizeof(id));
		return word;
	}

	void testOp(vector<size_t> &code, AIVM::CScriptVM::EOpcode op)
	{
		code.push_back((size_t)op);
	}

	void testFloat(vector<size_t> &code, float value)
	{
		testOp(code, AIVM::CScriptVM::PUSH_ON_STACK);
		code.push_back(AIVM::floatToOpcode(value));
	}

	void testString(vector<size_t> &code, const string &text)
	{
		testOp(code, AIVM::CScriptVM::PUSH_STRING);
		code.push_back(testStringWord(text));
	}

	void testVar(vector<size_t> &code, AIVM::CScriptVM::EOpcode op, const string &name)
	{
		testOp(code, op);
		code.push_back(testStringWord(name));
	}

	size_t testJump(vector<size_t> &code, AIVM::CScriptVM::EOpcode op)
	{
		const size_t index = code.size();
		testOp(code, op);
		code.push_back(0);
		return index;
	}

	void testPatch(vector<size_t> &code, size_t jumpIndex, size_t target)
	{
		code[jumpIndex + 1] = target - (jumpIndex + 1);
	}

	void testNative(vector<size_t> &code, const string &name, const string &inParams, const string &outParams)
	{
		testOp(code, AIVM::CScriptVM::NATIVE_CALL);
		code.push_back(testStringWord(name));
		code.push_back(0);
		code.push_back(testStringWord(inParams));
		code.push_back(testStringWord(outParams));
	}

	// The lowering of one wait cancel (NPC-91): clear the resume flag and
	// disable the timer of the site.
	void testWaitCancel(vector<size_t> &code, const string &flagVar, uint32 slot)
	{
		testFloat(code, 0.f);
		testVar(code, AIVM::CScriptVM::SET_VAR_VAL, flagVar);
		testFloat(code, (float)slot);
		testOp(code, AIVM::CScriptVM::PUSH_THIS);
		testNative(code, "timerDisable", "f", "");
	}

	string compileDiagnosticText(const SKaiCompileResult &result)
	{
		if (result.Diagnostics.empty())
			return "(no diagnostics)";
		string all;
		for (size_t i = 0; i < result.Diagnostics.size(); ++i)
			all += result.Diagnostics[i].format() + "\n";
		return all;
	}

	// NPC-111: the warnings of a compile as "file:line:col: warning: message".
	string warningText(const SKaiCompileResult &result)
	{
		string all;
		for (size_t i = 0; i < result.Diagnostics.size(); ++i)
		{
			if (result.Diagnostics[i].Warning)
				all += result.Diagnostics[i].format() + "\n";
		}
		return all.empty() ? "(no warnings)" : all;
	}

	size_t warningCount(const SKaiCompileResult &result)
	{
		size_t count = 0;
		for (size_t i = 0; i < result.Diagnostics.size(); ++i)
		{
			if (result.Diagnostics[i].Warning)
				++count;
		}
		return count;
	}

	const SDiagnostic *warningOnLine(const SKaiCompileResult &result, uint32 line)
	{
		for (size_t i = 0; i < result.Diagnostics.size(); ++i)
		{
			if (result.Diagnostics[i].Warning && result.Diagnostics[i].Line == line)
				return &result.Diagnostics[i];
		}
		return 0;
	}

	// NPC-92: one verb without arguments (sitDown, standUp, spawn).
	void testNoArgVerb(vector<size_t> &code, const string &name)
	{
		testOp(code, AIVM::CScriptVM::PUSH_THIS);
		testNative(code, name, "", "");
	}

	// The callback preamble entry the compiler emits for a fn or behaviour
	// body: PUSH_THIS FUNCTION name JUMP (size+2) fragment EOP.
	void testPreambleFragment(vector<size_t> &code, const string &name,
		const vector<size_t> &fragment)
	{
		testOp(code, AIVM::CScriptVM::PUSH_THIS);
		testOp(code, AIVM::CScriptVM::FUNCTION);
		code.push_back(testStringWord(name));
		testOp(code, AIVM::CScriptVM::JUMP);
		code.push_back(fragment.size() + 2);
		code.insert(code.end(), fragment.begin(), fragment.end());
		testOp(code, AIVM::CScriptVM::EOP);
	}

	// The leave dispatch of a file with behaviours work and rest, both with
	// an on leave body, as compileGo emits it.
	void testBehaviourLeaveDispatch(vector<size_t> &code)
	{
		testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, "__kai_behaviour_current");
		testFloat(code, 1.f);
		testOp(code, AIVM::CScriptVM::EQ);
		const size_t workSkip = testJump(code, AIVM::CScriptVM::JE);
		testOp(code, AIVM::CScriptVM::PUSH_THIS);
		testVar(code, AIVM::CScriptVM::CALL, "__kai_behaviour_work_leave");
		const size_t workDone = testJump(code, AIVM::CScriptVM::JUMP);
		const size_t restStart = code.size();
		testPatch(code, workSkip, restStart);
		testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, "__kai_behaviour_current");
		testFloat(code, 2.f);
		testOp(code, AIVM::CScriptVM::EQ);
		const size_t restSkip = testJump(code, AIVM::CScriptVM::JE);
		testOp(code, AIVM::CScriptVM::PUSH_THIS);
		testVar(code, AIVM::CScriptVM::CALL, "__kai_behaviour_rest_leave");
		const size_t restDone = testJump(code, AIVM::CScriptVM::JUMP);
		const size_t end = code.size();
		testPatch(code, workDone, end);
		testPatch(code, restSkip, end);
		testPatch(code, restDone, end);
	}
}

TEST(KaiScriptCompile, MatchesHandBuiltGroup)
{
	const char *source = R"KAI(npc anchor
  role giver
  post wp_post
  sheet anchor_sheet
  allow_free true

routine
  06:00-12:00 work wp_post matis weight=2
  12:00-18:00 eat wp_fire matis

on start_of_state
  x = 1
  say "hello"
  emote "smile"
  a, b = getMidPos()
  if x > 0:
    x += 2
  while x > 0:
    x -= 1
    break
  trigger_event_3
  set_timer_t2 10m
)KAI";

	SKaiCompiledGroup expected;
	expected.Alias = "anchor";
	expected.Role = "giver";
	expected.HasPost = true;
	expected.Post = "wp_post";
	expected.HasSheet = true;
	expected.Sheet = "anchor_sheet";
	expected.AllowFree = true;
	expected.HasRoutine = true;
	string routineError;
	ASSERT_TRUE(parseTable("06:00;12:00;work;wp_post;matis;variant=0;weight=2\n"
		"12:00;18:00;eat;wp_fire;matis;variant=0\n", "expected.sched", expected.Schedule, routineError))
		<< routineError;

	vector<size_t> code;
	testFloat(code, 1.f);
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "x");
	testString(code, "hello");
	testString(code, "say");
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testNative(code, "npcSay", "ss", "");
	testString(code, "smile");
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testNative(code, "emote", "s", "");
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testNative(code, "getMidPos", "", "ff");
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "a");
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "b");
	testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, "x");
	testFloat(code, 0.f);
	testOp(code, AIVM::CScriptVM::SUP);
	const size_t ifFalse = testJump(code, AIVM::CScriptVM::JE);
	testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, "x");
	testFloat(code, 2.f);
	testOp(code, AIVM::CScriptVM::ADD);
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "x");
	testPatch(code, ifFalse, code.size());
	const size_t loopStart = code.size();
	testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, "x");
	testFloat(code, 0.f);
	testOp(code, AIVM::CScriptVM::SUP);
	const size_t whileFalse = testJump(code, AIVM::CScriptVM::JE);
	testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, "x");
	testFloat(code, 1.f);
	testOp(code, AIVM::CScriptVM::SUB);
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "x");
	const size_t breakJump = testJump(code, AIVM::CScriptVM::JUMP);
	const size_t backJump = testJump(code, AIVM::CScriptVM::JUMP);
	const size_t afterLoop = code.size();
	testPatch(code, whileFalse, afterLoop);
	testPatch(code, breakJump, afterLoop);
	testPatch(code, backJump, loopStart);
	testFloat(code, 3.f);
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testNative(code, "setEvent", "f", "");
	testFloat(code, 6000.f);
	testFloat(code, 2.f);
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testNative(code, "setTimer", "ff", "");
	testOp(code, AIVM::CScriptVM::EOP);

	SKaiCompiledHandler handler;
	handler.Event = "start_of_state";
	NLMISC::CSmartPtr<AIVM::CByteCode> byteCode = new AIVM::CByteCode("hand.kai:start_of_state");
	byteCode->_opcodes = code;
	handler.Code = &(*byteCode);
	expected.Handlers.push_back(handler);

	const SKaiCompileResult compiled = compileScript(source, "hand.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ(dumpCompiledGroup(expected), dumpCompiledGroup(compiled.Group));
}

TEST(KaiScriptCompile, ConstantsLowerToLiterals)
{
	const char *withConst = R"KAI(const LIMIT = 25
const GREETING = "hello"
const WAIT = 10m
const STRICT = true

npc anchors
  role npc

on start_of_state
  if LIMIT > 1: say GREETING
  if STRICT: say "strict"
  set_timer_t0 WAIT
)KAI";
	const char *withLiterals = R"KAI(npc anchors
  role npc

on start_of_state
  if 25 > 1: say "hello"
  if true: say "strict"
  set_timer_t0 10m
)KAI";
	const SKaiCompileResult constResult = compileScript(withConst, "consts.kai");
	ASSERT_TRUE(constResult.ok()) << compileDiagnosticText(constResult);
	const SKaiCompileResult literalResult = compileScript(withLiterals, "consts.kai");
	ASSERT_TRUE(literalResult.ok()) << compileDiagnosticText(literalResult);
	// The dump covers the bytecode: equality with the literal version proves
	// each const read lowered to the literal and no const variable was created.
	EXPECT_EQ(dumpCompiledGroup(literalResult.Group), dumpCompiledGroup(constResult.Group));
}

TEST(KaiScriptCompile, ParametersLowerToLiteralsAndTemplateOverrides)
{
	const char *withParams = R"KAI(npc tuned
  sheet s
  param LIMIT = 25
  param GREETING = "hello"

on start_of_state
  if LIMIT > 1: say GREETING
  set_timer_t0 LIMIT
)KAI";
	const char *withLiterals = R"KAI(npc tuned
  sheet s

on start_of_state
  if 25 > 1: say "hello"
  set_timer_t0 25
)KAI";
	const SKaiCompileResult defaultResult = compileScript(withParams, "params.kai");
	ASSERT_TRUE(defaultResult.ok()) << compileDiagnosticText(defaultResult);
	const SKaiCompileResult literalResult = compileScript(withLiterals, "params.kai");
	ASSERT_TRUE(literalResult.ok()) << compileDiagnosticText(literalResult);
	EXPECT_EQ(dumpCompiledGroup(literalResult.Group), dumpCompiledGroup(defaultResult.Group));
	EXPECT_EQ(0u, defaultResult.Group.Schedule.TemplateLine);
	EXPECT_TRUE(defaultResult.Group.Schedule.TemplateOptions.empty());

	const char *withOverride = R"KAI(npc tuned
  sheet s
  param LIMIT = 25
  param GREETING = "hello"

routine
  template LIMIT=7 GREETING="bye;now"
  06:00-12:00 work wp_post matis

on start_of_state
  if LIMIT > 1: say GREETING
  set_timer_t0 LIMIT
)KAI";
	const char *literalOverride = R"KAI(npc tuned
  sheet s

routine
  06:00-12:00 work wp_post matis

on start_of_state
  if 7 > 1: say "bye;now"
  set_timer_t0 7
)KAI";
	const SKaiCompileResult overrideResult = compileScript(withOverride, "override.kai");
	ASSERT_TRUE(overrideResult.ok()) << compileDiagnosticText(overrideResult);
	const SKaiCompileResult literalOverrideResult = compileScript(literalOverride, "override.kai");
	ASSERT_TRUE(literalOverrideResult.ok()) << compileDiagnosticText(literalOverrideResult);
	EXPECT_EQ(dumpCompiledGroup(literalOverrideResult.Group), dumpCompiledGroup(overrideResult.Group));
	EXPECT_EQ(1u, overrideResult.Group.Schedule.TemplateLine);
	ASSERT_EQ(2u, overrideResult.Group.Schedule.TemplateOptions.size());
	EXPECT_EQ("LIMIT", overrideResult.Group.Schedule.TemplateOptions[0].Name);
	EXPECT_EQ("7", overrideResult.Group.Schedule.TemplateOptions[0].Value);
	EXPECT_EQ("GREETING", overrideResult.Group.Schedule.TemplateOptions[1].Name);
	EXPECT_EQ("bye;now", overrideResult.Group.Schedule.TemplateOptions[1].Value);

	// A wrong value type fails naming the table line, at the script line.
	{
		const char *source = R"KAI(npc tuned
  sheet s
  param SPEED = 5

routine
  template SPEED="fast"
  06:00-12:00 work wp_post matis

on start_of_state
  set_timer_t0 SPEED
)KAI";
		const SKaiCompileResult bad = compileScript(source, "badtype.kai");
		ASSERT_FALSE(bad.ok());
		ASSERT_EQ(1u, bad.Diagnostics.size()) << compileDiagnosticText(bad);
		EXPECT_EQ(6u, bad.Diagnostics[0].Line);
		EXPECT_NE(string::npos, bad.Diagnostics[0].Message.find("table line 1")) << bad.Diagnostics[0].Message;
		EXPECT_NE(string::npos, bad.Diagnostics[0].Message.find("wrong type")) << bad.Diagnostics[0].Message;
	}
	// An unknown parameter name fails the same way.
	{
		const char *source = R"KAI(npc tuned
  sheet s
  param SPEED = 5

routine
  template SPEED=7 UNKNOWN=1
  06:00-12:00 work wp_post matis

on start_of_state
  set_timer_t0 SPEED
)KAI";
		const SKaiCompileResult bad = compileScript(source, "badname.kai");
		ASSERT_FALSE(bad.ok());
		ASSERT_EQ(1u, bad.Diagnostics.size()) << compileDiagnosticText(bad);
		EXPECT_EQ(6u, bad.Diagnostics[0].Line);
		EXPECT_NE(string::npos, bad.Diagnostics[0].Message.find("table line 1")) << bad.Diagnostics[0].Message;
		EXPECT_NE(string::npos, bad.Diagnostics[0].Message.find("unknown script parameter 'UNKNOWN'"))
			<< bad.Diagnostics[0].Message;
	}
}

TEST(KaiScriptCompile, AllowFreeLiftsAnchoredGiverRule)
{
	const char *source = R"KAI(npc chief
  role giver
  post wp_post
  sheet s
  allow_free true

routine
  08:00-08:30 look wp_muster citizens
  08:30-24:00 work wp_post matis
)KAI";
	const SKaiCompileResult compiled = compileScript(source, "allowfree.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_TRUE(compiled.Group.AllowFree);

	const char *anchored = R"KAI(npc chief
  role giver
  post wp_post
  sheet s

routine
  08:00-08:30 look wp_muster citizens
  08:30-24:00 work wp_post matis
)KAI";
	const SKaiCompileResult rejected = compileScript(anchored, "anchored.kai");
	ASSERT_FALSE(rejected.ok());
	EXPECT_NE(string::npos, compileDiagnosticText(rejected).find("may only work at"));

	const SParseResult bad = parseScript("npc chief\n  role giver\n  post wp_post\n  allow_free maybe\n", "badallowfree.kai");
	EXPECT_FALSE(bad.ok());
	EXPECT_NE(string::npos, firstDiagnosticText(bad).find("expected true or false after 'allow_free'"));
}

TEST(KaiScriptCompile, OffDutyPropertyForGuardsAndGivers)
{
	const char *source = R"KAI(npc offduty_guard
  role guard
  post wp_post
  sheet s
  offduty fyhc2

routine
  08:00-16:00 work wp_post matis
  16:00-17:00 eat wp_market citizens
)KAI";
	const SKaiCompileResult compiled = compileScript(source, "offduty.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_TRUE(compiled.Group.HasOffDuty);
	EXPECT_EQ("fyhc2", compiled.Group.OffDutySheet);
	EXPECT_NE(string::npos, dumpCompiledGroup(compiled.Group).find("offduty fyhc2"));

	// NPC-244: the guard chief is a giver (role giver) and carries it too.
	const char *chief = R"KAI(npc offduty_chief
  role giver
  post wp_post
  allow_free true
  offduty fyhc2

routine
  08:00-16:00 work wp_post matis
  16:00-17:00 eat wp_market citizens
)KAI";
	const SKaiCompileResult giver = compileScript(chief, "offdutygiver.kai");
	ASSERT_TRUE(giver.ok()) << compileDiagnosticText(giver);
	EXPECT_TRUE(giver.Group.HasOffDuty);
	EXPECT_EQ("fyhc2", giver.Group.OffDutySheet);

	// Other roles do not carry the guard outfit property.
	const char *citizen = R"KAI(npc citizen
  sheet s
  offduty fyhc2

routine
  08:00-16:00 work wp_post matis
)KAI";
	const SKaiCompileResult rejected = compileScript(citizen, "offdutycitizen.kai");
	EXPECT_FALSE(rejected.ok());
	EXPECT_NE(string::npos, compileDiagnosticText(rejected).find("'offduty' requires role 'guard' or 'giver'"));

	// A value is required, like the other npc properties.
	const SParseResult bad = parseScript("npc offduty_guard\n  role guard\n  offduty\n", "offdutybad.kai");
	EXPECT_FALSE(bad.ok());
	EXPECT_NE(string::npos, firstDiagnosticText(bad).find("expected offduty look sheet name"));
}

TEST(KaiScriptCompile, SwimPropertyIsCitizenOnly)
{
	// NPC-231: parseNpcProperty accepts the `swim` property the NPC-213 outfit lane consumes.
	const char *source = R"KAI(npc dyron_citizen_ila
   sheet botsheet_civil
   swim fyfu1

routine
  08:00-16:00 work wp_post matis
)KAI";
	const SKaiCompileResult compiled = compileScript(source, "swim.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_TRUE(compiled.Group.HasSwim);
	EXPECT_EQ("fyfu1", compiled.Group.SwimSheet);
	EXPECT_NE(string::npos, dumpCompiledGroup(compiled.Group).find("swim fyfu1"));

	// The property belongs to the citizen role only.
	const char *guard = R"KAI(npc swim_guard
   role guard
   post wp_post
   swim fyfu1

routine
  08:00-16:00 work wp_post matis
)KAI";
	const SKaiCompileResult rejected = compileScript(guard, "swimguard.kai");
	EXPECT_FALSE(rejected.ok());
	EXPECT_NE(string::npos, compileDiagnosticText(rejected).find("'swim' requires role 'npc'"));

	// A value is required, like the other npc properties.
	const SParseResult missing = parseScript("npc swim_citizen\n  role npc\n  swim\n", "swimbad.kai");
	EXPECT_FALSE(missing.ok());
	EXPECT_NE(string::npos, firstDiagnosticText(missing).find("expected swim look sheet name"));
}

TEST(KaiSchedule, ParsesTemplateHeaderLine)
{
	SKaiSchedule schedule;
	string error;
	ASSERT_TRUE(parseTable("template ; speed=3 ; greeting=\"a;b#c\\n\"\n"
		"06:00;12:00;work;wp_a;matis\n", "t.sched", schedule, error)) << error;
	EXPECT_EQ(1u, schedule.TemplateLine);
	ASSERT_EQ(2u, schedule.TemplateOptions.size());
	EXPECT_EQ("speed", schedule.TemplateOptions[0].Name);
	EXPECT_EQ("3", schedule.TemplateOptions[0].Value);
	EXPECT_EQ("greeting", schedule.TemplateOptions[1].Name);
	EXPECT_EQ("a;b#c\n", schedule.TemplateOptions[1].Value);

	EXPECT_FALSE(parseTable("template ; a=1 ; a=2\n06:00;12:00;work;wp_a;matis\n", "t.sched", schedule, error));
	EXPECT_NE(string::npos, error.find("duplicate template option 'a'")) << error;
	EXPECT_FALSE(parseTable("template ; a=1\ntemplate ; b=2\n06:00;12:00;work;wp_a;matis\n", "t.sched", schedule, error));
	EXPECT_NE(string::npos, error.find("duplicate template line")) << error;
	EXPECT_FALSE(parseTable("06:00;12:00;work;wp_a;matis\ntemplate ; a=1\n", "t.sched", schedule, error));
	EXPECT_NE(string::npos, error.find("template line must come before the first row")) << error;
	EXPECT_FALSE(parseTable("template ; a\n06:00;12:00;work;wp_a;matis\n", "t.sched", schedule, error));
	EXPECT_NE(string::npos, error.find("must be 'name=value'")) << error;
	EXPECT_FALSE(parseTable("template\n06:00;12:00;work;wp_a;matis\n", "t.sched", schedule, error));
	EXPECT_NE(string::npos, error.find("at least one name=value option")) << error;
}

TEST(KaiScriptCompile, LocalsUsePrivateStorage)
{
	const char *source = R"KAI(npc scoped
  sheet s

on start_of_state
  local x = 1
  x += 2
  if x > 0:
    local y = "ok"
    say y
)KAI";

	vector<size_t> code;
	testFloat(code, 1.f);
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "__kai_l_0");
	testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, "__kai_l_0");
	testFloat(code, 2.f);
	testOp(code, AIVM::CScriptVM::ADD);
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "__kai_l_0");
	testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, "__kai_l_0");
	testFloat(code, 0.f);
	testOp(code, AIVM::CScriptVM::SUP);
	const size_t falseJump = testJump(code, AIVM::CScriptVM::JE);
	testString(code, "ok");
	testVar(code, AIVM::CScriptVM::SET_STR_VAR_VAL, "__kai_l_1");
	testVar(code, AIVM::CScriptVM::PUSH_STR_VAR_VAL, "__kai_l_1");
	testString(code, "say");
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testNative(code, "npcSay", "ss", "");
	testPatch(code, falseJump, code.size());
	testOp(code, AIVM::CScriptVM::EOP);

	const SKaiCompileResult compiled = compileScript(source, "locals.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	ASSERT_EQ(1u, compiled.Group.Handlers.size());
	EXPECT_EQ("start_of_state", compiled.Group.Handlers[0].Event);
	ASSERT_FALSE(compiled.Group.Handlers[0].Code.isNull());
	EXPECT_EQ(code, compiled.Group.Handlers[0].Code->_opcodes);
}

TEST(KaiScriptCompile, FunctionsListsAndLoops)
{
	const char *source = R"KAI(npc helper
  sheet s

fn twice(v)
  return v * 2

on start_of_state
  names = ["a", "b"]
  n = twice(3)
  for name in names:
    say name
)KAI";

	SKaiCompiledGroup expected;
	expected.Alias = "helper";
	expected.Role = "npc";
	expected.HasSheet = true;
	expected.Sheet = "s";

	vector<size_t> fragment;
	testVar(fragment, AIVM::CScriptVM::PUSH_VAR_VAL, "__kai_fn_twice_v");
	testFloat(fragment, 2.f);
	testOp(fragment, AIVM::CScriptVM::MUL);
	testVar(fragment, AIVM::CScriptVM::SET_VAR_VAL, "__kai_fn_twice_ret");
	const size_t returnJump = testJump(fragment, AIVM::CScriptVM::JUMP);
	testPatch(fragment, returnJump, fragment.size());

	vector<size_t> code;
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testOp(code, AIVM::CScriptVM::FUNCTION);
	code.push_back(testStringWord("twice"));
	testOp(code, AIVM::CScriptVM::JUMP);
	code.push_back(fragment.size() + 2);
	code.insert(code.end(), fragment.begin(), fragment.end());
	testOp(code, AIVM::CScriptVM::EOP);

	testFloat(code, 3.f);
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "__kai_fn_twice_v");
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testVar(code, AIVM::CScriptVM::CALL, "twice");
	testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, "__kai_fn_twice_ret");
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "n");
	const char *names[] = { "a", "b" };
	for (int i = 0; i < 2; ++i)
	{
		testString(code, names[i]);
		testVar(code, AIVM::CScriptVM::SET_STR_VAR_VAL, "name");
		testVar(code, AIVM::CScriptVM::PUSH_STR_VAR_VAL, "name");
		testString(code, "say");
		testOp(code, AIVM::CScriptVM::PUSH_THIS);
		testNative(code, "npcSay", "ss", "");
	}
	testOp(code, AIVM::CScriptVM::EOP);

	SKaiCompiledHandler handler;
	handler.Event = "start_of_state";
	NLMISC::CSmartPtr<AIVM::CByteCode> byteCode = new AIVM::CByteCode("functions.kai:start_of_state");
	byteCode->_opcodes = code;
	handler.Code = &(*byteCode);
	expected.Handlers.push_back(handler);

	const SKaiCompileResult compiled = compileScript(source, "functions.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ(dumpCompiledGroup(expected), dumpCompiledGroup(compiled.Group));
}

TEST(KaiScriptCompile, GuardLeavesTheHandlerBodyEarly)
{
	const char *source = R"KAI(npc helper
  sheet s

fn twice()
  return 2

on start_of_state
  x = 5
  guard x > 3
  say "low"
)KAI";

	SKaiCompiledGroup expected;
	expected.Alias = "helper";
	expected.Role = "npc";
	expected.HasSheet = true;
	expected.Sheet = "s";

	vector<size_t> fragment;
	testFloat(fragment, 2.f);
	testVar(fragment, AIVM::CScriptVM::SET_VAR_VAL, "__kai_fn_twice_ret");
	const size_t returnJump = testJump(fragment, AIVM::CScriptVM::JUMP);
	testPatch(fragment, returnJump, fragment.size());

	vector<size_t> code;
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testOp(code, AIVM::CScriptVM::FUNCTION);
	code.push_back(testStringWord("twice"));
	testOp(code, AIVM::CScriptVM::JUMP);
	code.push_back(fragment.size() + 2);
	code.insert(code.end(), fragment.begin(), fragment.end());
	testOp(code, AIVM::CScriptVM::EOP);

	// `guard x > 3` lowers to `if not x > 3: return`: the condition, NOT, the
	// jump over the exit and the exit jump to the EOP at the end of the body.
	testFloat(code, 5.f);
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "x");
	testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, "x");
	testFloat(code, 3.f);
	testOp(code, AIVM::CScriptVM::SUP);
	testOp(code, AIVM::CScriptVM::NOT);
	const size_t continueJump = testJump(code, AIVM::CScriptVM::JE);
	const size_t exitJump = testJump(code, AIVM::CScriptVM::JUMP);
	testPatch(code, continueJump, code.size());
	testString(code, "low");
	testString(code, "say");
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testNative(code, "npcSay", "ss", "");
	testPatch(code, exitJump, code.size());
	testOp(code, AIVM::CScriptVM::EOP);

	SKaiCompiledHandler handler;
	handler.Event = "start_of_state";
	NLMISC::CSmartPtr<AIVM::CByteCode> byteCode = new AIVM::CByteCode("guard.kai:start_of_state");
	byteCode->_opcodes = code;
	handler.Code = &(*byteCode);
	expected.Handlers.push_back(handler);

	const SKaiCompileResult compiled = compileScript(source, "guard.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ(dumpCompiledGroup(expected), dumpCompiledGroup(compiled.Group));
}

TEST(KaiScriptCompile, DefaultParametersLowerToStorageWrites)
{
	const char *source = R"KAI(npc helper
  sheet s

fn twice(v, factor = 2)
  return v * factor

on start_of_state
  n = twice(3)
  m = twice(3, 4)
)KAI";

	SKaiCompiledGroup expected;
	expected.Alias = "helper";
	expected.Role = "npc";
	expected.HasSheet = true;
	expected.Sheet = "s";

	vector<size_t> fragment;
	testVar(fragment, AIVM::CScriptVM::PUSH_VAR_VAL, "__kai_fn_twice_v");
	testVar(fragment, AIVM::CScriptVM::PUSH_VAR_VAL, "__kai_fn_twice_factor");
	testOp(fragment, AIVM::CScriptVM::MUL);
	testVar(fragment, AIVM::CScriptVM::SET_VAR_VAL, "__kai_fn_twice_ret");
	const size_t returnJump = testJump(fragment, AIVM::CScriptVM::JUMP);
	testPatch(fragment, returnJump, fragment.size());

	vector<size_t> code;
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testOp(code, AIVM::CScriptVM::FUNCTION);
	code.push_back(testStringWord("twice"));
	testOp(code, AIVM::CScriptVM::JUMP);
	code.push_back(fragment.size() + 2);
	code.insert(code.end(), fragment.begin(), fragment.end());
	testOp(code, AIVM::CScriptVM::EOP);

	// The omitted trailing argument takes its default literal as storage write.
	testFloat(code, 3.f);
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "__kai_fn_twice_v");
	testFloat(code, 2.f);
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "__kai_fn_twice_factor");
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testVar(code, AIVM::CScriptVM::CALL, "twice");
	testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, "__kai_fn_twice_ret");
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "n");

	// A call that passes the parameter keeps the normal argument writes.
	testFloat(code, 3.f);
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "__kai_fn_twice_v");
	testFloat(code, 4.f);
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "__kai_fn_twice_factor");
	testOp(code, AIVM::CScriptVM::PUSH_THIS);
	testVar(code, AIVM::CScriptVM::CALL, "twice");
	testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, "__kai_fn_twice_ret");
	testVar(code, AIVM::CScriptVM::SET_VAR_VAL, "m");
	testOp(code, AIVM::CScriptVM::EOP);

	SKaiCompiledHandler handler;
	handler.Event = "start_of_state";
	NLMISC::CSmartPtr<AIVM::CByteCode> byteCode = new AIVM::CByteCode("defaults.kai:start_of_state");
	byteCode->_opcodes = code;
	handler.Code = &(*byteCode);
	expected.Handlers.push_back(handler);

	const SKaiCompileResult compiled = compileScript(source, "defaults.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ(dumpCompiledGroup(expected), dumpCompiledGroup(compiled.Group));
}

TEST(KaiScriptCompile, RoutineAutoVariantAndOptions)
{
	const char *source = R"KAI(npc variants
  role npc
routine
  06:00-12:00 work wp_a matis weight=2 off=stay
  06:00-12:00 chat wp_b matis p=0.5
)KAI";
	const SKaiCompileResult compiled = compileScript(source, "variants.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_TRUE(compiled.Group.HasRoutine);
	ASSERT_EQ(2u, compiled.Group.Schedule.Rows.size());
	EXPECT_EQ(0u, (unsigned)compiled.Group.Schedule.Rows[0].Variant);
	EXPECT_EQ(1u, (unsigned)compiled.Group.Schedule.Rows[1].Variant);
	EXPECT_EQ(2u, (unsigned)compiled.Group.Schedule.Rows[0].Weight);
	EXPECT_EQ((unsigned)KAI_OFF_STAY, (unsigned)compiled.Group.Schedule.Rows[0].OffMode);
	EXPECT_EQ((unsigned)KAI_OFF_WALK, (unsigned)compiled.Group.Schedule.Rows[1].OffMode);
	EXPECT_FLOAT_EQ(0.5f, compiled.Group.Schedule.Rows[1].Probability);
	EXPECT_EQ("wp_a", compiled.Group.Schedule.waypointName(compiled.Group.Schedule.Rows[0].Waypoint));
	EXPECT_EQ("wp_b", compiled.Group.Schedule.waypointName(compiled.Group.Schedule.Rows[1].Waypoint));
}

namespace
{
	struct SStubWorldFlags : public KAI_SCHEDULE::IKaiWorldFlagSource
	{
		std::set<std::string> Flags;
		virtual bool isFlagSet(const std::string &flagName) const NL_OVERRIDE
		{
			return Flags.count(flagName) != 0;
		}
	};
}

TEST(KaiScript, RoutineWorldStateGateOptions)
{
	const char *source = R"KAI(npc gates
  role npc

routine
  08:00-12:00 work wp_forge matis unless=forge_closed
  08:00-12:00 work wp_quarry matis if=forge_closed
  12:00-13:00 eat wp_fire matis if=shop-7.closed
)KAI";
	const SParseResult result = parseScript(source, "gates.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	ASSERT_EQ(result.File.Routine.Rows.size(), (size_t)3);
	EXPECT_EQ(result.File.Routine.Rows[0].UnlessFlag, "forge_closed");
	EXPECT_TRUE(result.File.Routine.Rows[0].IfFlag.empty());
	EXPECT_EQ(result.File.Routine.Rows[1].IfFlag, "forge_closed");
	EXPECT_EQ(result.File.Routine.Rows[2].IfFlag, "shop-7.closed");
}

TEST(KaiScriptCompile, RoutineWorldStateGates)
{
	const char *source = R"KAI(npc gates
  role npc

routine
  08:00-12:00 work wp_forge matis unless=forge_closed
  08:00-12:00 work wp_quarry matis if=forge_closed
  12:00-13:00 eat wp_fire matis
)KAI";
	// Without a flag source the gated rows cannot be evaluated: load error.
	{
		const SKaiCompileResult compiled = compileScript(source, "gates.kai");
		EXPECT_FALSE(compiled.ok());
	}
	// Flag unset: forge row kept, quarry row dropped.
	{
		SStubWorldFlags flags;
		const SKaiCompileResult compiled = compileScript(source, "gates.kai", &flags);
		ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
		ASSERT_EQ(compiled.Group.Schedule.rowCount(), (size_t)2);
		EXPECT_EQ(compiled.Group.Schedule.waypointName(compiled.Group.Schedule.Rows[0].Waypoint), "wp_forge");
	}
	// Flag set (after a restart): quarry row kept, forge row dropped.
	{
		SStubWorldFlags flags;
		flags.Flags.insert("forge_closed");
		const SKaiCompileResult compiled = compileScript(source, "gates.kai", &flags);
		ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
		ASSERT_EQ(compiled.Group.Schedule.rowCount(), (size_t)2);
		EXPECT_EQ(compiled.Group.Schedule.waypointName(compiled.Group.Schedule.Rows[0].Waypoint), "wp_quarry");
	}
}

TEST(KaiScriptCompile, RoutineErrorMapsToScriptRow)
{
	const char *source = R"KAI(npc bad
  role npc
  sheet s
routine
  06:00-08:00 work wp_a matis
  07:00-09:00 work wp_b matis

on start_of_state
  say "x"
)KAI";
	const SKaiCompileResult compiled = compileScript(source, "bad.kai");
	ASSERT_FALSE(compiled.ok());
	const SDiagnostic *found = 0;
	for (size_t i = 0; i < compiled.Diagnostics.size(); ++i)
	{
		if (compiled.Diagnostics[i].Line == 6)
			found = &compiled.Diagnostics[i];
	}
	ASSERT_NE((const SDiagnostic *)0, found) << compileDiagnosticText(compiled);
	EXPECT_EQ("bad.kai", found->File);
	EXPECT_NE(string::npos, found->Message.find("overlaps")) << found->Message;
}

// NPC-91: a handler with `wait` is registered twice, once for its own event
// and once for the `timer_t<slot>_triggered` event of its wait timer. On entry
// the dispatch chain continues at the statement after the armed wait,
// otherwise the body runs from its first statement.
TEST(KaiScriptCompile, WaitResumesThroughItsTimerEntry)
{
	const char *source = R"KAI(npc waiter
  sheet s

on start_of_state
  x = 1
  wait 5s
  x = 2
)KAI";

	SKaiCompiledGroup expected;
	expected.Alias = "waiter";
	expected.Role = "npc";
	expected.HasSheet = true;
	expected.Sheet = "s";

	const string flag = "__kai_wait_0_0"; // the resume flag of the wait site

	vector<size_t> body;
	testFloat(body, 1.f);
	testVar(body, AIVM::CScriptVM::SET_VAR_VAL, "x");
	testFloat(body, 50.f); // 5s in ticks
	testFloat(body, 0.f);  // the wait slot of this handler
	testOp(body, AIVM::CScriptVM::PUSH_THIS);
	testNative(body, "setTimer", "ff", "");
	testFloat(body, 1.f);
	testVar(body, AIVM::CScriptVM::SET_VAR_VAL, flag);
	const size_t suspend = testJump(body, AIVM::CScriptVM::JUMP);
	const size_t resume = body.size();
	testWaitCancel(body, flag, 0);
	testFloat(body, 2.f);
	testVar(body, AIVM::CScriptVM::SET_VAR_VAL, "x");
	const size_t bodyEop = body.size();
	testOp(body, AIVM::CScriptVM::EOP);
	testPatch(body, suspend, bodyEop);

	// No fn in this file, so the entry dispatch is the whole prefix.
	vector<size_t> code;
	testVar(code, AIVM::CScriptVM::PUSH_VAR_VAL, flag);
	const size_t dispatch = testJump(code, AIVM::CScriptVM::JNE);
	testPatch(code, dispatch, code.size() + resume);
	code.insert(code.end(), body.begin(), body.end());

	const char *const events[2] = { "start_of_state", "timer_t0_triggered" };
	for (size_t i = 0; i < 2; ++i)
	{
		SKaiCompiledHandler handler;
		handler.Event = events[i];
		NLMISC::CSmartPtr<AIVM::CByteCode> byteCode = new AIVM::CByteCode(string("wait.kai:") + events[i]);
		byteCode->_opcodes = code;
		handler.Code = &(*byteCode);
		expected.Handlers.push_back(handler);
	}

	// The cancel causes without an authored handler get synthesized
	// cancel-only handlers (NPC-91): clear the waits and end.
	vector<size_t> cancelOnly;
	testWaitCancel(cancelOnly, flag, 0);
	testOp(cancelOnly, AIVM::CScriptVM::EOP);
	const char *const cancelEvents[3] = { "user_event_9", "bot_begin_fight", "group_under_attack" };
	for (size_t i = 0; i < 3; ++i)
	{
		SKaiCompiledHandler handler;
		handler.Event = cancelEvents[i];
		NLMISC::CSmartPtr<AIVM::CByteCode> byteCode = new AIVM::CByteCode(string("wait.kai:") + cancelEvents[i]);
		byteCode->_opcodes = cancelOnly;
		handler.Code = &(*byteCode);
		expected.Handlers.push_back(handler);
	}

	const SKaiCompileResult compiled = compileScript(source, "wait.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ(dumpCompiledGroup(expected), dumpCompiledGroup(compiled.Group));
}

// NPC-91: a cancel cause never resumes a wait. A handler for one of them
// clears the waits of the whole file and runs its body from the first
// statement; a file without a handler for a cause gets a synthesized
// cancel-only handler.
TEST(KaiScriptCompile, CancelCausesClearWaitsAndRunFromTheStart)
{
	const char *source = R"KAI(npc guard_cancel
  sheet s

on start_of_state
  wait 2s

on bot_begin_fight
  say "x"
)KAI";

	SKaiCompiledGroup expected;
	expected.Alias = "guard_cancel";
	expected.Role = "npc";
	expected.HasSheet = true;
	expected.Sheet = "s";

	const string flag = "__kai_wait_0_0";

	vector<size_t> waitBody;
	testFloat(waitBody, 20.f); // 2s in ticks
	testFloat(waitBody, 0.f);
	testOp(waitBody, AIVM::CScriptVM::PUSH_THIS);
	testNative(waitBody, "setTimer", "ff", "");
	testFloat(waitBody, 1.f);
	testVar(waitBody, AIVM::CScriptVM::SET_VAR_VAL, flag);
	const size_t suspend = testJump(waitBody, AIVM::CScriptVM::JUMP);
	const size_t resume = waitBody.size();
	testWaitCancel(waitBody, flag, 0);
	const size_t bodyEop = waitBody.size();
	testOp(waitBody, AIVM::CScriptVM::EOP);
	testPatch(waitBody, suspend, bodyEop);

	vector<size_t> waitCode;
	testVar(waitCode, AIVM::CScriptVM::PUSH_VAR_VAL, flag);
	const size_t dispatch = testJump(waitCode, AIVM::CScriptVM::JNE);
	testPatch(waitCode, dispatch, waitCode.size() + resume);
	waitCode.insert(waitCode.end(), waitBody.begin(), waitBody.end());

	// bot_begin_fight: clear the outstanding waits, then its own body.
	vector<size_t> fightCode;
	testWaitCancel(fightCode, flag, 0);
	testString(fightCode, "x");
	testString(fightCode, "say");
	testOp(fightCode, AIVM::CScriptVM::PUSH_THIS);
	testNative(fightCode, "npcSay", "ss", "");
	testOp(fightCode, AIVM::CScriptVM::EOP);

	// The cancel causes without a handler in the file.
	vector<size_t> cancelOnly;
	testWaitCancel(cancelOnly, flag, 0);
	testOp(cancelOnly, AIVM::CScriptVM::EOP);

	const char *const events[5] = { "start_of_state", "timer_t0_triggered",
		"bot_begin_fight", "user_event_9", "group_under_attack" };
	const vector<size_t> *codes[5] = { &waitCode, &waitCode, &fightCode, &cancelOnly, &cancelOnly };
	for (size_t i = 0; i < 5; ++i)
	{
		SKaiCompiledHandler handler;
		handler.Event = events[i];
		NLMISC::CSmartPtr<AIVM::CByteCode> byteCode = new AIVM::CByteCode(string("cancel.kai:") + events[i]);
		byteCode->_opcodes = *codes[i];
		handler.Code = &(*byteCode);
		expected.Handlers.push_back(handler);
	}

	const SKaiCompileResult compiled = compileScript(source, "cancel.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ(dumpCompiledGroup(expected), dumpCompiledGroup(compiled.Group));
}

TEST(KaiScriptCompile, WaitWithoutAFreeTimerFails)
{
	const char *source = R"KAI(npc busy
  sheet s

on start_of_state
  set_timer_t0 1m
  set_timer_t1 1m
  set_timer_t2 1m
  set_timer_t3 1m
  wait 5s
)KAI";
	const SKaiCompileResult compiled = compileScript(source, "busy.kai");
	ASSERT_FALSE(compiled.ok());
	EXPECT_NE(string::npos, compileDiagnosticText(compiled).find("no timer left for wait"))
		<< compileDiagnosticText(compiled);
}

TEST(KaiScriptCompile, CancelWaitWithoutWaitFails)
{
	const char *source = R"KAI(npc idle
  sheet s

on start_of_state
  cancel_wait
)KAI";
	const SKaiCompileResult compiled = compileScript(source, "idle.kai");
	ASSERT_FALSE(compiled.ok());
	EXPECT_NE(string::npos, compileDiagnosticText(compiled).find("'cancel_wait' without a 'wait' in the file"))
		<< compileDiagnosticText(compiled);
}

// NPC-92: behaviours compile to enter/leave callbacks in the preamble, one
// current-state variable and one shared every timer. Two sequential `go`
// statements (`go rest` then `go work`) exercise the leave dispatch, the
// enter call and the timer arm in order.
TEST(KaiScriptCompile, BehavioursEnterLeaveEveryAndGoChain)
{
	const char *source = R"KAI(npc patrol
  sheet s

behaviour work
  on enter
    sit_down
  on leave
    stand_up
  every 10s
    sit_down

behaviour rest
  on enter
    spawn
  on leave
    stand_up

on start_of_state
  go rest
  go work
)KAI";

	SKaiCompiledGroup expected;
	expected.Alias = "patrol";
	expected.Role = "npc";
	expected.HasSheet = true;
	expected.Sheet = "s";

	const string current = "__kai_behaviour_current";
	vector<size_t> sitDown;
	testNoArgVerb(sitDown, "sitDown");
	vector<size_t> standUp;
	testNoArgVerb(standUp, "standUp");
	vector<size_t> spawn;
	testNoArgVerb(spawn, "spawn");

	// Every handler block registers the four behaviour callbacks in file
	// order: work enter, work leave, rest enter, rest leave.
	vector<size_t> head;
	testPreambleFragment(head, "__kai_behaviour_work_enter", sitDown);
	testPreambleFragment(head, "__kai_behaviour_work_leave", standUp);
	testPreambleFragment(head, "__kai_behaviour_rest_enter", spawn);
	testPreambleFragment(head, "__kai_behaviour_rest_leave", standUp);

	vector<size_t> goBody;
	// go rest: timer disable, leave dispatch, current = 2, rest enter.
	testFloat(goBody, 0.f);
	testOp(goBody, AIVM::CScriptVM::PUSH_THIS);
	testNative(goBody, "timerDisable", "f", "");
	testBehaviourLeaveDispatch(goBody);
	testFloat(goBody, 2.f);
	testVar(goBody, AIVM::CScriptVM::SET_VAR_VAL, current);
	testOp(goBody, AIVM::CScriptVM::PUSH_THIS);
	testVar(goBody, AIVM::CScriptVM::CALL, "__kai_behaviour_rest_enter");
	// go work: timer disable, leave dispatch, current = 1, work enter, then
	// arm the shared timer for work's every 10s (100 ticks) on slot 0.
	testFloat(goBody, 0.f);
	testOp(goBody, AIVM::CScriptVM::PUSH_THIS);
	testNative(goBody, "timerDisable", "f", "");
	testBehaviourLeaveDispatch(goBody);
	testFloat(goBody, 1.f);
	testVar(goBody, AIVM::CScriptVM::SET_VAR_VAL, current);
	testOp(goBody, AIVM::CScriptVM::PUSH_THIS);
	testVar(goBody, AIVM::CScriptVM::CALL, "__kai_behaviour_work_enter");
	testVar(goBody, AIVM::CScriptVM::PUSH_VAR_VAL, current);
	testFloat(goBody, 1.f);
	testOp(goBody, AIVM::CScriptVM::EQ);
	const size_t skipTimer = testJump(goBody, AIVM::CScriptVM::JE);
	testFloat(goBody, 100.f);
	testFloat(goBody, 0.f);
	testOp(goBody, AIVM::CScriptVM::PUSH_THIS);
	testNative(goBody, "setTimer", "ff", "");
	testPatch(goBody, skipTimer, goBody.size());
	testOp(goBody, AIVM::CScriptVM::EOP);

	vector<size_t> startCode = head;
	startCode.insert(startCode.end(), goBody.begin(), goBody.end());
	SKaiCompiledHandler startHandler;
	startHandler.Event = "start_of_state";
	NLMISC::CSmartPtr<AIVM::CByteCode> startByteCode = new AIVM::CByteCode("behaviours.kai:start_of_state");
	startByteCode->_opcodes = startCode;
	startHandler.Code = &(*startByteCode);
	expected.Handlers.push_back(startHandler);

	// The synthesized timer handler runs the every body of the current
	// behaviour and re-arms its interval, unless the body switched away.
	vector<size_t> timerBody;
	testVar(timerBody, AIVM::CScriptVM::PUSH_VAR_VAL, current);
	testFloat(timerBody, 1.f);
	testOp(timerBody, AIVM::CScriptVM::EQ);
	const size_t nextBehaviour = testJump(timerBody, AIVM::CScriptVM::JE);
	testOp(timerBody, AIVM::CScriptVM::PUSH_THIS);
	testNative(timerBody, "sitDown", "", "");
	testVar(timerBody, AIVM::CScriptVM::PUSH_VAR_VAL, current);
	testFloat(timerBody, 1.f);
	testOp(timerBody, AIVM::CScriptVM::EQ);
	const size_t skipArm = testJump(timerBody, AIVM::CScriptVM::JE);
	testFloat(timerBody, 100.f);
	testFloat(timerBody, 0.f);
	testOp(timerBody, AIVM::CScriptVM::PUSH_THIS);
	testNative(timerBody, "setTimer", "ff", "");
	const size_t jumpEnd = testJump(timerBody, AIVM::CScriptVM::JUMP);
	testPatch(timerBody, nextBehaviour, timerBody.size());
	testFloat(timerBody, 0.f);
	testOp(timerBody, AIVM::CScriptVM::PUSH_THIS);
	testNative(timerBody, "timerDisable", "f", "");
	const size_t timerEnd = timerBody.size();
	testPatch(timerBody, skipArm, timerEnd);
	testPatch(timerBody, jumpEnd, timerEnd);
	testOp(timerBody, AIVM::CScriptVM::EOP);

	vector<size_t> timerCode = head;
	timerCode.insert(timerCode.end(), timerBody.begin(), timerBody.end());
	SKaiCompiledHandler timerHandler;
	timerHandler.Event = "timer_t0_triggered";
	NLMISC::CSmartPtr<AIVM::CByteCode> timerByteCode = new AIVM::CByteCode("behaviours.kai:timer_t0_triggered");
	timerByteCode->_opcodes = timerCode;
	timerHandler.Code = &(*timerByteCode);
	expected.Handlers.push_back(timerHandler);

	const SKaiCompileResult compiled = compileScript(source, "behaviours.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ(dumpCompiledGroup(expected), dumpCompiledGroup(compiled.Group));
}

// NPC-92: a file without behaviour sections has no behaviour variable, no
// callback preamble and no synthesized timer handler.
TEST(KaiScriptCompile, FileWithoutBehavioursStaysUnchanged)
{
	const char *source = R"KAI(npc plain
  sheet s

on start_of_state
  sit_down
)KAI";
	const SKaiCompileResult compiled = compileScript(source, "plain.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	ASSERT_EQ(1u, compiled.Group.Handlers.size());
	EXPECT_EQ("start_of_state", compiled.Group.Handlers[0].Event);
	const string dumped = dumpCompiledGroup(compiled.Group);
	EXPECT_EQ(string::npos, dumped.find("__kai_behaviour"));
	EXPECT_EQ(string::npos, dumped.find("timer_t0_triggered"));

	vector<size_t> expected;
	testNoArgVerb(expected, "sitDown");
	testOp(expected, AIVM::CScriptVM::EOP);
	ASSERT_FALSE(compiled.Group.Handlers[0].Code.isNull());
	EXPECT_EQ(expected, compiled.Group.Handlers[0].Code->_opcodes);
}

TEST(KaiScriptCompile, BehaviourEveryWithoutAFreeTimerFails)
{
	const char *source = R"KAI(npc busy
  sheet s

behaviour loop
  every 1s
    sit_down

on start_of_state
  set_timer_t0 1m
  set_timer_t1 1m
  set_timer_t2 1m
  set_timer_t3 1m
)KAI";
	const SKaiCompileResult compiled = compileScript(source, "busy.kai");
	ASSERT_FALSE(compiled.ok());
	EXPECT_NE(string::npos, compileDiagnosticText(compiled).find("no timer left for behaviour every"))
		<< compileDiagnosticText(compiled);
}

// NPC-74 showcase: the shipped doc/showcase/trainer_yubo.kai (byte-identical
// source below) compiles clean, and the anchored giver role rules (NPC-48)
// reject every routine that breaks them.
namespace
{
	const char *const ShowcaseTrainerScript = R"KAI(# trainer_yubo.kai
# NPC-74 showcase: a trainer anchored to its post under the giver role rules
# (NPC-48): the routine holds only `work` rows at the post, the NPC never
# wanders, and the rare short break stays inside one work row (KAI_ROLES).
# Load it after the primitive holding the group has been spawned:
#   kaiLoadScript <aiInstanceNumber> <groupName> trainer_yubo.kai
# The post waypoint comes from the KaiWaypointsFile table (the sample table
# kai_waypoints_sample.txt in this folder must hold the real coords).

npc trainer_yubo
  role    trainer
  post    wp_post
  sheet   yubo_trainer

routine
  06:00-24:00   work  wp_post  -

on player_target_npc
  eid = getCurrentPlayerEid()
  fame = getPlayerStat(eid, "Fame")
  if fame >= 20:  say "Fine work you are doing."
  else:           emote "smile"
  on_task_done(fame)

fn on_task_done(tasks)
  if tasks >= 3:  emote "thank"
)KAI";
}

TEST(KaiScriptShowcase, TrainerAnchorCompilesUnderAnchoredRoleRules)
{
	const SKaiCompileResult compiled = compileScript(ShowcaseTrainerScript, "trainer_yubo.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ("trainer_yubo", compiled.Group.Alias);
	EXPECT_EQ("trainer", compiled.Group.Role);
	ASSERT_TRUE(compiled.Group.HasPost);
	EXPECT_EQ("wp_post", compiled.Group.Post);
	ASSERT_TRUE(compiled.Group.HasSheet);
	EXPECT_EQ("yubo_trainer", compiled.Group.Sheet);

	ASSERT_TRUE(compiled.Group.HasRoutine);
	ASSERT_EQ(1u, compiled.Group.Schedule.Rows.size());
	const SKaiSlotRow &row = compiled.Group.Schedule.Rows[0];
	EXPECT_EQ(360u, (unsigned)row.From);   // 06:00
	EXPECT_EQ(1440u, (unsigned)row.To);    // 24:00
	EXPECT_EQ((int)KAI_ACT_WORK, (int)row.Activity);
	EXPECT_EQ("wp_post", compiled.Group.Schedule.waypointName(row.Waypoint));

	// The `fn` is a registered function, not an event handler.
	ASSERT_EQ(1u, compiled.Group.Handlers.size());
	EXPECT_EQ("player_target_npc", compiled.Group.Handlers[0].Event);

	// Compiling the same file twice yields an identical dump (hot reload
	// rebinds at the state boundary against this equality).
	const SKaiCompileResult again = compileScript(ShowcaseTrainerScript, "trainer_yubo.kai");
	ASSERT_TRUE(again.ok()) << compileDiagnosticText(again);
	EXPECT_EQ(dumpCompiledGroup(compiled.Group), dumpCompiledGroup(again.Group));
}

TEST(KaiScriptShowcase, AnchorRulesRejectWanderRowAtAnotherWaypoint)
{
	string bad(ShowcaseTrainerScript);
	const size_t rowStart = bad.find("  06:00-24:00   work  wp_post  -");
	ASSERT_TRUE(rowStart != string::npos);
	const size_t lineEnd = bad.find('\n', rowStart);
	ASSERT_TRUE(lineEnd != string::npos);
	// Split the slot so the wander row is its own non-overlapping slot.
	bad.replace(rowStart, lineEnd - rowStart,
		"  06:00-12:00   work  wp_post  -\n  12:00-13:00   wander  wp_market  -");

	const SKaiCompileResult compiled = compileScript(bad, "trainer_yubo.kai");
	ASSERT_FALSE(compiled.ok());
	const SDiagnostic *found = 0;
	for (size_t i = 0; i < compiled.Diagnostics.size(); ++i)
	{
		if (compiled.Diagnostics[i].Line == 17)
			found = &compiled.Diagnostics[i];
	}
	ASSERT_NE((const SDiagnostic *)0, found) << compileDiagnosticText(compiled);
	EXPECT_NE(string::npos, found->Message.find("may only work at 'wp_post'")) << found->Message;
	EXPECT_NE(string::npos, found->Message.find("wander")) << found->Message;
}

TEST(KaiScriptShowcase, AnchorRulesRejectWorkAtAnotherWaypoint)
{
	string bad(ShowcaseTrainerScript);
	const size_t rowStart = bad.find("  06:00-24:00   work  wp_post  -");
	ASSERT_TRUE(rowStart != string::npos);
	bad.replace(rowStart + 22, 7, "wp_market");

	const SKaiCompileResult compiled = compileScript(bad, "trainer_yubo.kai");
	ASSERT_FALSE(compiled.ok());
	const SDiagnostic *found = 0;
	for (size_t i = 0; i < compiled.Diagnostics.size(); ++i)
	{
		if (compiled.Diagnostics[i].Line == 16)
			found = &compiled.Diagnostics[i];
	}
	ASSERT_NE((const SDiagnostic *)0, found) << compileDiagnosticText(compiled);
	EXPECT_NE(string::npos, found->Message.find("must work at post 'wp_post'")) << found->Message;
}

TEST(KaiScriptShowcase, AnchorRulesRequireAPost)
{
	string bad(ShowcaseTrainerScript);
	const size_t postStart = bad.find("  post    wp_post");
	ASSERT_TRUE(postStart != string::npos);
	const size_t lineEnd = bad.find('\n', postStart);
	ASSERT_TRUE(lineEnd != string::npos);
	bad.erase(postStart, lineEnd - postStart + 1);

	const SKaiCompileResult compiled = compileScript(bad, "trainer_yubo.kai");
	ASSERT_FALSE(compiled.ok());
	bool found = false;
	for (size_t i = 0; i < compiled.Diagnostics.size(); ++i)
	{
		if (compiled.Diagnostics[i].Message.find("requires a 'post' property") != string::npos)
			found = true;
	}
	EXPECT_TRUE(found) << compileDiagnosticText(compiled);
}

TEST(KaiScriptSemantic, ChecksListsAndControlFlow)
{
	const char *validSource = R"KAI(npc a
  role npc
on start_of_state
  greetings = ["hello", "hi"]
  say greetings[1]
  for line in greetings:
    say line
  for n in [1, 2]:
    if n > 1: break
  while 0:
    say "never"
  while true:
    say "once"
    break
)KAI";
	const SParseResult valid = parseAnalyzed(validSource, "lists.kai");
	ASSERT_TRUE(valid.ok()) << firstDiagnosticText(valid);
	EXPECT_EQ(EValueType::Str, variableType(valid.File, "line"));
	EXPECT_EQ(EValueType::Num, variableType(valid.File, "n"));

	expectSemanticError("npc a\n  role npc\non start_of_state\n  x = [1, \"a\"]\n", 4,
		"list elements must all have the same type");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  names = [\"a\"]\n  say names[1]\n", 5,
		"list index 1 is out of range for 'names' (size 1)");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  names = [\"a\"]\n  say names\n", 5,
		"list 'names' cannot be used as a value");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  info = [1]\n", 4,
		"list name 'info' conflicts with native 'info'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  x = [1]\n  x = 2\n", 5,
		"variable 'x' conflicts with list 'x'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  if 1:\n    names = [\"a\"]\n  say names[0]\n", 6,
		"unknown list 'names'");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  break\n", 4, "'break' outside a loop");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  return\n", 4, "'return' outside a function");
	expectSemanticError("npc a\n  role npc\non start_of_state\n  while 1:\n    say \"x\"\n", 4,
		"while with a constant non-zero condition has no 'break'");
}

TEST(KaiHotReload, EditIsPendingUntilTheNextStateBoundary)
{
	const string path = "kai_hot_reload_edit_test.kai";
	const string first = R"KAI(npc trainer_yubo
  role trainer
  post wp_post
  sheet yubo_trainer

routine
  06:00-24:00 work wp_post

on player_target_npc
  say "Fine work you are doing."
)KAI";
	const string second = R"KAI(npc trainer_yubo
  role trainer
  post wp_post
  sheet yubo_trainer

routine
  06:00-24:00 work wp_post

on player_target_npc
  say "Keep it up."
  emote "smile"
)KAI";
	ASSERT_TRUE(writeTextFile(path, first));

	KAI_HOT_RELOAD::CKaiHotReload reload;
	vector<SDiagnostic> diagnostics;
	ASSERT_TRUE(reload.watchScript(3, 42, "trainer_yubo", path, diagnostics))
		<< (diagnostics.empty() ? "" : diagnostics[0].format());
	const SKaiCompiledGroup *current = reload.currentGroup(3, 42);
	ASSERT_NE((const SKaiCompiledGroup *)0, current);
	EXPECT_EQ("trainer_yubo", current->Alias);
	EXPECT_EQ("trainer", current->Role);
	ASSERT_EQ(1u, current->Handlers.size());
	const string firstDump = dumpCompiledGroup(*current);

	// Off by default: update() does not scan at all.
	ASSERT_TRUE(writeTextFile(path, second));
	reload.update(1000);
	EXPECT_FALSE(reload.hasPending(3, 42));

	reload.scan();
	EXPECT_TRUE(reload.hasPending(3, 42));
	EXPECT_EQ(1u, reload.pendingCount());
	EXPECT_EQ(firstDump, dumpCompiledGroup(*reload.currentGroup(3, 42)));

	const SKaiCompiledGroup *reloaded = reload.onStateBoundary(3, 42, 43200);
	ASSERT_NE((const SKaiCompiledGroup *)0, reloaded);
	EXPECT_FALSE(reload.hasPending(3, 42));
	EXPECT_EQ(1u, reloaded->Handlers.size());
	EXPECT_NE(firstDump, dumpCompiledGroup(*reloaded));
	EXPECT_EQ(reloaded, reload.currentGroup(3, 42));
	EXPECT_EQ((const SKaiCompiledGroup *)0, reload.onStateBoundary(3, 42, 43200));
	remove(path.c_str());
}

TEST(KaiHotReload, RejectedEditKeepsTheLoadedScript)
{
	const string path = "kai_hot_reload_reject_test.kai";
	const string good = "npc keeper\n  sheet keeper\n\non start_of_state\n  say \"ready\"\n";
	const string bad = "npc keeper\n  sheet keeper\n\non start_of_state\n  x = noSuchNative()\n";
	const string fixed = "npc keeper\n  sheet keeper\n\non start_of_state\n  say \"fixed\"\n";
	ASSERT_TRUE(writeTextFile(path, good));

	KAI_HOT_RELOAD::CKaiHotReload reload;
	vector<SDiagnostic> diagnostics;
	ASSERT_TRUE(reload.watchScript(1, 7, "keeper", path, diagnostics));
	const string before = dumpCompiledGroup(*reload.currentGroup(1, 7));

	ASSERT_TRUE(writeTextFile(path, bad));
	EXPECT_EQ(0u, reload.scan());
	EXPECT_FALSE(reload.hasPending(1, 7));
	EXPECT_EQ(before, dumpCompiledGroup(*reload.currentGroup(1, 7)));

	ASSERT_TRUE(writeTextFile(path, fixed));
	EXPECT_EQ(1u, reload.scan());
	EXPECT_TRUE(reload.hasPending(1, 7));
	ASSERT_NE((const SKaiCompiledGroup *)0, reload.onStateBoundary(1, 7, 100));
	EXPECT_NE(before, dumpCompiledGroup(*reload.currentGroup(1, 7)));
	remove(path.c_str());
}

TEST(KaiHotReload, OnlyChangedGroupsBecomePending)
{
	const string pathA = "kai_hot_reload_a_test.kai";
	const string pathB = "kai_hot_reload_b_test.kai";
	const string scriptA = "npc group_a\n  sheet a\n\non start_of_state\n  say \"a1\"\n";
	const string changedA = "npc group_a\n  sheet a\n\non start_of_state\n  say \"a2\"\n";
	const string scriptB = "npc group_b\n  sheet b\n\non start_of_state\n  say \"b1\"\n";
	ASSERT_TRUE(writeTextFile(pathA, scriptA));
	ASSERT_TRUE(writeTextFile(pathB, scriptB));

	KAI_HOT_RELOAD::CKaiHotReload reload;
	vector<SDiagnostic> diagnostics;
	ASSERT_TRUE(reload.watchScript(1, 10, "group_a", pathA, diagnostics));
	ASSERT_TRUE(reload.watchScript(1, 11, "group_b", pathB, diagnostics));
	ASSERT_TRUE(reload.watchScript(2, 10, "group_a", pathA, diagnostics));
	const string dumpB = dumpCompiledGroup(*reload.currentGroup(1, 11));
	const string dumpA2 = dumpCompiledGroup(*reload.currentGroup(2, 10));

	ASSERT_TRUE(writeTextFile(pathA, changedA));
	// Two pending groups from file A (instance 1 and 2), none for B.
	reload.scan();
	EXPECT_EQ(2u, reload.pendingCount());
	EXPECT_TRUE(reload.hasPending(1, 10));
	EXPECT_TRUE(reload.hasPending(2, 10));
	EXPECT_FALSE(reload.hasPending(1, 11));

	EXPECT_EQ((const SKaiCompiledGroup *)0, reload.onStateBoundary(1, 11, 50));
	ASSERT_NE((const SKaiCompiledGroup *)0, reload.onStateBoundary(1, 10, 50));
	EXPECT_EQ(1u, reload.pendingCount());
	EXPECT_EQ(dumpB, dumpCompiledGroup(*reload.currentGroup(1, 11)));
	EXPECT_NE(dumpA2, dumpCompiledGroup(*reload.currentGroup(1, 10)));
	remove(pathA.c_str());
	remove(pathB.c_str());
}

TEST(KaiHotReload, GatedRowsNeedTheWorldFlagSourceOfTheRuntime)
{
	// AUDIT-149: a `if=` row (NPC-62) is a load error without a flag source, so
	// hot reload has to compile with the source the runtime loaded the script
	// with; otherwise a gated script could never be reloaded.
	const string path = "kai_hot_reload_gate_test.kai";
	const string first = R"KAI(npc trainer_yubo
   role trainer
   post wp_post

routine
   08:00-12:00 work wp_post if=forge_closed

on start_of_state
   say "ready"
)KAI";
	const string second = R"KAI(npc trainer_yubo
   role trainer
   post wp_post

routine
   08:00-12:00 work wp_post if=forge_closed

on start_of_state
   say "reloaded"
)KAI";
	ASSERT_TRUE(writeTextFile(path, first));

	{
		// No flag source: the gated row cannot be evaluated, watchScript rejects.
		KAI_HOT_RELOAD::CKaiHotReload plain;
		vector<SDiagnostic> diagnostics;
		EXPECT_FALSE(plain.watchScript(1, 9, "trainer_yubo", path, diagnostics));
		EXPECT_EQ(0u, plain.watchedCount());
	}

	SStubWorldFlags flags;
	flags.Flags.insert("forge_closed");
	KAI_HOT_RELOAD::CKaiHotReload reload;
	reload.setWorldFlagSource(&flags);
	vector<SDiagnostic> diagnostics;
	ASSERT_TRUE(reload.watchScript(1, 9, "trainer_yubo", path, diagnostics))
		<< (diagnostics.empty() ? "" : diagnostics[0].format());
	const SKaiCompiledGroup *current = reload.currentGroup(1, 9);
	ASSERT_NE((const SKaiCompiledGroup *)0, current);
	ASSERT_EQ((size_t)1, current->Schedule.rowCount());

	ASSERT_TRUE(writeTextFile(path, second));
	EXPECT_EQ(1u, reload.scan());
	const SKaiCompiledGroup *reloaded = reload.onStateBoundary(1, 9, 100);
	ASSERT_NE((const SKaiCompiledGroup *)0, reloaded);
	// The gated row survived the reload.
	ASSERT_EQ((size_t)1, reloaded->Schedule.rowCount());
	EXPECT_EQ("wp_post", reloaded->Schedule.waypointName(reloaded->Schedule.Rows[0].Waypoint));
	EXPECT_EQ(1u, reloaded->Handlers.size());
	remove(path.c_str());
}

TEST(KaiSleepPose, SettingAndRoutinePosture)
{
	using namespace KAI_RUNTIME;
	EXPECT_EQ(KAI_POSTURE_REST, kaiSleepPostureFromSetting("rest"));
	EXPECT_EQ(KAI_POSTURE_SIT, kaiSleepPostureFromSetting("sit"));
	EXPECT_EQ(KAI_POSTURE_SIT, kaiSleepPostureFromSetting(""));
	EXPECT_EQ(KAI_POSTURE_REST, kaiRoutinePosture(KAI_SCHEDULE::KAI_ACT_SLEEP, KAI_POSTURE_REST));
	EXPECT_EQ(KAI_POSTURE_SIT, kaiRoutinePosture(KAI_SCHEDULE::KAI_ACT_SLEEP, KAI_POSTURE_SIT));
	EXPECT_EQ(KAI_POSTURE_SIT, kaiRoutinePosture(KAI_SCHEDULE::KAI_ACT_EAT, KAI_POSTURE_REST));
	EXPECT_EQ(KAI_POSTURE_NORMAL, kaiRoutinePosture(KAI_SCHEDULE::KAI_ACT_WORK, KAI_POSTURE_REST));
	// NPC-135: a compiled slot posture option maps onto the runtime postures.
	EXPECT_EQ(KAI_POSTURE_SIT, kaiRoutinePostureFromSlot(KAI_SCHEDULE::KAI_SLOT_POSTURE_SIT));
	EXPECT_EQ(KAI_POSTURE_REST, kaiRoutinePostureFromSlot(KAI_SCHEDULE::KAI_SLOT_POSTURE_REST));
	EXPECT_EQ(KAI_POSTURE_NORMAL, kaiRoutinePostureFromSlot(KAI_SCHEDULE::KAI_SLOT_POSTURE_NORMAL));
	EXPECT_STREQ("sit", kaiPostureName(KAI_POSTURE_SIT));
	EXPECT_STREQ("rest", kaiPostureName(KAI_POSTURE_REST));
}

TEST(KaiSleepPose, WakeupClearsBothPostures)
{
	using namespace KAI_RUNTIME;
	EXPECT_EQ(KAI_POSTURE_NORMAL, kaiPostureAfterWakeup(KAI_POSTURE_SIT));
	EXPECT_EQ(KAI_POSTURE_NORMAL, kaiPostureAfterWakeup(KAI_POSTURE_REST));
	EXPECT_EQ(KAI_POSTURE_NORMAL, kaiPostureAfterWakeup(KAI_POSTURE_NORMAL));
}

TEST(KaiSleepDespawn, GateAndRespawnDue)
{
	using namespace KAI_RUNTIME;
	EXPECT_TRUE(kaiSleepDespawnAllowed(true, KAI_SCHEDULE::KAI_ACT_SLEEP, false, false, false));
	EXPECT_FALSE(kaiSleepDespawnAllowed(false, KAI_SCHEDULE::KAI_ACT_SLEEP, false, false, false));
	EXPECT_FALSE(kaiSleepDespawnAllowed(true, KAI_SCHEDULE::KAI_ACT_WORK, false, false, false));
	EXPECT_FALSE(kaiSleepDespawnAllowed(true, KAI_SCHEDULE::KAI_ACT_SLEEP, true, false, false));
	EXPECT_FALSE(kaiSleepDespawnAllowed(true, KAI_SCHEDULE::KAI_ACT_SLEEP, false, true, false));
	EXPECT_FALSE(kaiSleepDespawnAllowed(true, KAI_SCHEDULE::KAI_ACT_SLEEP, false, false, true));
	EXPECT_FALSE(kaiSleepRespawnDue(false, true, true, KAI_SCHEDULE::KAI_ACT_WORK));
	EXPECT_TRUE(kaiSleepRespawnDue(true, false, false, KAI_SCHEDULE::KAI_ACT_SLEEP));
	EXPECT_TRUE(kaiSleepRespawnDue(true, true, false, KAI_SCHEDULE::KAI_ACT_SLEEP));
	EXPECT_FALSE(kaiSleepRespawnDue(true, true, true, KAI_SCHEDULE::KAI_ACT_SLEEP));
	EXPECT_TRUE(kaiSleepRespawnDue(true, true, true, KAI_SCHEDULE::KAI_ACT_WORK));
}

TEST(KaiSleepDespawn, ArrivalGateAtSleepPoint)
{
	using namespace KAI_RUNTIME;
	// NPC-211: the Dyron apartment portal and the guard chief post, 7 m apart.
	const double portalX = 16572.0, portalY = -24598.0;
	const double chiefX = 16568.83, chiefY = -24604.19;

	// At the sleep point: despawn allowed.
	EXPECT_TRUE(kaiSleepArrivedAtPoint(true, portalX, portalY, portalX, portalY));
	EXPECT_TRUE(kaiSleepArrivedAtPoint(true, portalX + 1.4, portalY + 1.2, portalX, portalY));

	// An arrival at the chief post while a sleep slot runs is not the sleep
	// point: the guard must not vanish beside the chief.
	EXPECT_FALSE(kaiSleepArrivedAtPoint(true, chiefX, chiefY, portalX, portalY));

	// A slot whose waypoint is not in the table never despawns on arrival.
	EXPECT_FALSE(kaiSleepArrivedAtPoint(false, portalX, portalY, 0.0, 0.0));
}

TEST(KaiRelief, IncomingDispatchGate)
{
	using namespace KAI_RELIEF;
	// A free incoming guard may be sent to the post early.
	EXPECT_TRUE(kaiReliefIncomingDispatchAllowed(false, false, false, false, false, false));

	// NPC-211: a sleep slot owns the guard until its duty slot starts, so the
	// handover must not pull it onto the post on the way to the apartment.
	EXPECT_FALSE(kaiReliefIncomingDispatchAllowed(true, false, false, false, false, false));
	EXPECT_FALSE(kaiReliefIncomingDispatchAllowed(false, true, false, false, false, false));
	EXPECT_FALSE(kaiReliefIncomingDispatchAllowed(false, false, true, false, false, false));
	EXPECT_FALSE(kaiReliefIncomingDispatchAllowed(false, false, false, true, false, false));
	EXPECT_FALSE(kaiReliefIncomingDispatchAllowed(false, false, false, false, true, false));
	EXPECT_FALSE(kaiReliefIncomingDispatchAllowed(false, false, false, false, false, true));
}

namespace
{
	// NPC-211: the sleep slots of the shipped Dyron guard-family scripts
	// (data/scripts/dyron_guard*.kai, dyron_captain*.kai, dyron_foreman*.kai),
	// mirrored here so the night-slot invariant can be checked without the data
	// tree. A guard sleep slot that moves back to a post or to the chief fails
	// this test. dyron_guard_chief.kai is on post 24 h and has no sleep row.
	struct SGuardSleepRow
	{
		const char *Script;
		const char *From;
		const char *To;
		const char *Waypoint;
	};

	const SGuardSleepRow GuardSleepRows[] =
	{
		{ "dyron_captain_1", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_captain_1", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_captain_2", "05:00", "08:00", "wp_tavern_teleport" },
		{ "dyron_captain_2", "20:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_foreman_1", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_foreman_1", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_foreman_2", "05:00", "08:00", "wp_tavern_teleport" },
		{ "dyron_foreman_2", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_guard", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard2", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_guard2", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_chief_guard1", "00:00", "05:00", "wp_tavern_teleport" },
		{ "dyron_guard_chief_guard1", "21:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_chief_guard2", "10:00", "17:00", "wp_tavern_teleport" },
		{ "dyron_guard_east_night", "10:00", "17:00", "wp_tavern_teleport" },
		{ "dyron_guard_east_relief", "02:00", "05:00", "wp_tavern_teleport" },
		{ "dyron_guard_eastroad_day", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_guard_eastroad_day", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_eastroad_night", "10:00", "17:00", "wp_tavern_teleport" },
		{ "dyron_guard_eastroad_relief", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_guard_eastroad_relief", "23:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_indoor_afternoon", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_guard_indoor_afternoon", "23:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_indoor_morning", "00:00", "05:00", "wp_tavern_teleport" },
		{ "dyron_guard_indoor_morning", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_indoor_night", "09:00", "14:00", "wp_tavern_teleport" },
		{ "dyron_guard_route1_aofuta", "00:00", "05:00", "wp_tavern_teleport" },
		{ "dyron_guard_route1_aofuta", "21:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_route1_aoto", "09:00", "16:00", "wp_tavern_teleport" },
		{ "dyron_guard_route1_aototi", "01:00", "09:00", "wp_tavern_teleport" },
		{ "dyron_guard_route1_auso", "02:00", "10:00", "wp_tavern_teleport" },
		{ "dyron_guard_route2_asuitufv", "00:00", "05:00", "wp_tavern_teleport" },
		{ "dyron_guard_route2_asuitufv", "20:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_route2_aurui", "00:00", "05:00", "wp_tavern_teleport" },
		{ "dyron_guard_route2_aurui", "21:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_route2_auvisua", "00:00", "07:00", "wp_tavern_teleport" },
		{ "dyron_guard_route2_auvisua", "08:00", "09:30", "wp_tavern_teleport" },
		{ "dyron_guard_route2_auvisua", "12:30", "14:00", "wp_tavern_teleport" },
		{ "dyron_guard_route2_fivai", "00:00", "05:00", "wp_tavern_teleport" },
		{ "dyron_guard_route2_fivai", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_route3_foruso", "00:00", "05:00", "wp_tavern_teleport" },
		{ "dyron_guard_route3_foruso", "21:30", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_route3_ftul", "00:00", "05:00", "wp_tavern_teleport" },
		{ "dyron_guard_route3_ftul", "21:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_route3_iaritfi", "00:00", "07:30", "wp_tavern_teleport" },
		{ "dyron_guard_route3_iaritfi", "13:00", "14:30", "wp_tavern_teleport" },
		{ "dyron_guard_route3_iasloa", "00:00", "05:00", "wp_tavern_teleport" },
		{ "dyron_guard_route3_iasloa", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_route4_ilur", "00:00", "05:00", "wp_tavern_teleport" },
		{ "dyron_guard_route4_ilur", "21:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_route4_ioku", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_guard_route4_ioku", "08:00", "12:00", "wp_tavern_teleport" },
		{ "dyron_guard_route4_ioku", "23:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_route4_iosufoa", "00:00", "08:00", "wp_tavern_teleport" },
		{ "dyron_guard_route4_iosufoa", "15:00", "18:00", "wp_tavern_teleport" },
		{ "dyron_guard_route4_isuallo", "07:00", "15:00", "wp_tavern_teleport" },
		{ "dyron_guard_south_day", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_guard_south_day", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_south_night", "10:00", "17:00", "wp_tavern_teleport" },
		{ "dyron_guard_south_relief", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_guard_south_relief", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_stables_day", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_guard_stables_day", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_stables_night", "10:00", "17:00", "wp_tavern_teleport" },
		{ "dyron_guard_stables_relief", "04:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_guard_stables_relief", "12:00", "14:00", "wp_tavern_teleport" },
		{ "dyron_guard_wentrance_day", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_guard_wentrance_day", "22:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_wentrance_night", "10:00", "17:00", "wp_tavern_teleport" },
		{ "dyron_guard_wentrance_relief", "01:00", "05:00", "wp_tavern_teleport" },
		{ "dyron_guard_wentrance_relief", "23:00", "24:00", "wp_tavern_teleport" },
		{ "dyron_guard_west_night", "10:00", "17:00", "wp_tavern_teleport" },
		{ "dyron_guard_west_relief", "00:00", "06:00", "wp_tavern_teleport" },
		{ "dyron_guard_west_relief", "22:00", "24:00", "wp_tavern_teleport" },
	};
}

TEST(KaiDyronGuardNightSlots, SleepAtTheApartmentPortal)
{
	// NPC-211: every night slot of a Dyron guard-family script sleeps at the
	// apartment portal. A row that sends a guard to a post, to the chief or to
	// a barracks waypoint fails here.
	const size_t count = sizeof(GuardSleepRows) / sizeof(GuardSleepRows[0]);
	EXPECT_NE(0u, count);
	for (size_t i = 0; i < count; ++i)
		EXPECT_EQ(std::string("wp_tavern_teleport"), std::string(GuardSleepRows[i].Waypoint))
			<< GuardSleepRows[i].Script << " sleep " << GuardSleepRows[i].From << "-" << GuardSleepRows[i].To;
}


// NPC-223: async apartment sleep wake state machine.
TEST(KaiSleepDespawn, PendingWakeStateMachine)
{
	using namespace KAI_RUNTIME;
	SKaiSleepWakeState state;
	state.Despawned = true;
	// Spawn requested, then still empty: wait until the retry tick, then retry.
	EXPECT_EQ(KAI_SLEEP_WAKE_REQUEST, kaiSleepWakeStep(state, 100, true, 0, 10));
	EXPECT_TRUE(state.Pending);
	EXPECT_EQ(1u, state.Attempts);
	EXPECT_EQ(110ull, state.NextRetryTick);
	EXPECT_FALSE(kaiSleepWakeWarnDue(state, 2));
	EXPECT_EQ(KAI_SLEEP_WAKE_WAIT, kaiSleepWakeStep(state, 101, true, 0, 10));
	EXPECT_EQ(1u, state.Attempts);
	EXPECT_EQ(KAI_SLEEP_WAKE_RETRY, kaiSleepWakeStep(state, 110, true, 0, 10));
	EXPECT_EQ(2u, state.Attempts);
	EXPECT_EQ(120ull, state.NextRetryTick);
	// The slow-wake warning fires once, not on every retry.
	EXPECT_TRUE(kaiSleepWakeWarnDue(state, 2));
	EXPECT_TRUE(state.Warned);
	EXPECT_FALSE(kaiSleepWakeWarnDue(state, 2));
	EXPECT_EQ(KAI_SLEEP_WAKE_WAIT, kaiSleepWakeStep(state, 119, true, 0, 10));
	// Bots arrived: finish once and reset the state.
	EXPECT_EQ(KAI_SLEEP_WAKE_FINISH, kaiSleepWakeStep(state, 120, true, 3, 10));
	EXPECT_FALSE(state.Despawned);
	EXPECT_FALSE(state.Pending);
	EXPECT_EQ(0u, state.Attempts);
	EXPECT_FALSE(state.Warned);
	EXPECT_EQ(KAI_SLEEP_WAKE_NONE, kaiSleepWakeStep(state, 121, true, 3, 10));
	// Group vanished while pending: drop the wake.
	state.Despawned = true;
	state.Pending = true;
	state.Attempts = 1;
	EXPECT_EQ(KAI_SLEEP_WAKE_DROP, kaiSleepWakeStep(state, 130, false, 0, 10));
	EXPECT_FALSE(state.Despawned);
	EXPECT_FALSE(state.Pending);
}

TEST(KaiSpeechGate, DeadAndSleepingPredicate)
{
	using namespace KAI_RUNTIME;
	EXPECT_TRUE(kaiBotAliveForSpeech(true, true, 2700));
	EXPECT_FALSE(kaiBotAliveForSpeech(false, true, 2700));
	EXPECT_FALSE(kaiBotAliveForSpeech(true, false, 2700));
	EXPECT_FALSE(kaiBotAliveForSpeech(true, true, 0));
	EXPECT_FALSE(kaiBotAliveForSpeech(true, true, -1));
	EXPECT_TRUE(kaiGroupAliveForSpeech(2));
	EXPECT_FALSE(kaiGroupAliveForSpeech(0));
	EXPECT_TRUE(kaiRoutineSleeping(true, KAI_SCHEDULE::KAI_ACT_SLEEP));
	EXPECT_FALSE(kaiRoutineSleeping(false, KAI_SCHEDULE::KAI_ACT_SLEEP));
	EXPECT_FALSE(kaiRoutineSleeping(true, KAI_SCHEDULE::KAI_ACT_WORK));
}

TEST(KaiSpeechGate, WaterEmotePredicate)
{
	using namespace KAI_RUNTIME;
	EXPECT_TRUE(kaiBotInWater(true, true));
	EXPECT_FALSE(kaiBotInWater(true, false));
	EXPECT_FALSE(kaiBotInWater(false, true));
	EXPECT_TRUE(kaiBotEmoteAllowed(true, false));
	EXPECT_FALSE(kaiBotEmoteAllowed(true, true));
	EXPECT_FALSE(kaiBotEmoteAllowed(false, false));
}

TEST(KaiScript, RoutineOffModeOption)
{
	const char *source = "npc off_modes\n  role npc\nroutine\n  06:00-08:00 work wp_a matis off=stay\n  08:00-12:00 work wp_b matis off=walk\n  12:00-14:00 chat wp_c matis off=patrol\n  14:00-16:00 look wp_d matis off=none\n";
	const SParseResult result = parseScript(source, "off.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	ASSERT_EQ(result.File.Routine.Rows.size(), (size_t)4);
	EXPECT_EQ(result.File.Routine.Rows[0].Off, "stay");
	EXPECT_EQ(result.File.Routine.Rows[1].Off, "walk");
	EXPECT_EQ(result.File.Routine.Rows[2].Off, "patrol");
	EXPECT_EQ(result.File.Routine.Rows[3].Off, "none");

	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a matis off=fly\n", 4, "expected off mode");
	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a matis off\n", 4, "expected '=' after slot option 'off'");
}

TEST(KaiScript, RoutineSlotPostureOption)
{
	const char *source = "npc postures\n  role npc\nroutine\n  10:00-12:00 chat wp_t - posture=sit\n  12:00-14:00 look wp_b - posture=rest\n  14:00-16:00 eat wp_c - posture=normal\n  16:00-18:00 work wp_d -\n";
	const SParseResult result = parseScript(source, "posture.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	ASSERT_EQ(result.File.Routine.Rows.size(), (size_t)4);
	EXPECT_TRUE(result.File.Routine.Rows[0].HasPosture);
	EXPECT_EQ(result.File.Routine.Rows[0].Posture, "sit");
	EXPECT_TRUE(result.File.Routine.Rows[1].HasPosture);
	EXPECT_EQ(result.File.Routine.Rows[1].Posture, "rest");
	EXPECT_TRUE(result.File.Routine.Rows[2].HasPosture);
	EXPECT_EQ(result.File.Routine.Rows[2].Posture, "normal");
	EXPECT_FALSE(result.File.Routine.Rows[3].HasPosture);
	EXPECT_TRUE(result.File.Routine.Rows[3].Posture.empty());

	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a - posture=lie\n", 4, "expected posture");
	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a - posture\n", 4, "expected '=' after slot option 'posture'");
}

TEST(KaiScript, RoutineSlotJogOption)
{
	// NPC-250: jog= accepts a probability 0..1 on a routine row.
	const char *source = "npc joggers\n  role npc\nroutine\n  20:00-20:30 wander wp_route1_04 wander jog=1 weight=2\n  20:00-20:30 look wp_plaza citizens_2 jog=0.25 weight=2\n  21:30-22:00 chat wp_tavern_hearth citizens\n";
	const SParseResult result = parseScript(source, "jog.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	ASSERT_EQ(result.File.Routine.Rows.size(), (size_t)3);
	EXPECT_TRUE(result.File.Routine.Rows[0].HasJog);
	EXPECT_EQ(1.0, result.File.Routine.Rows[0].Jog);
	EXPECT_TRUE(result.File.Routine.Rows[1].HasJog);
	EXPECT_EQ(0.25, result.File.Routine.Rows[1].Jog);
	EXPECT_FALSE(result.File.Routine.Rows[2].HasJog);

	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 wander wp_a - jog=1.5\n", 4, "jog must be 0..1");
	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 wander wp_a - jog=0.5 jog=0.5\n", 4, "duplicate option 'jog'");
}

TEST(KaiScriptCompile, RoutineSlotJogReachesCompiledRow)
{
	const char *source = "npc a\n  role npc\nroutine\n  20:00-20:30 wander wp_route1_04 wander jog=1 weight=2\n  20:30-21:00 look wp_plaza citizens_2 jog=0.5 weight=2\n";
	const SKaiCompileResult compiled = compileScript(source, "jog_compile.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	ASSERT_EQ(2u, compiled.Group.Schedule.Rows.size());
	EXPECT_EQ((unsigned)1u, (unsigned)compiled.Group.Schedule.Rows[0].HasJog);
	EXPECT_FLOAT_EQ(1.0f, compiled.Group.Schedule.Rows[0].JogProbability);
	EXPECT_EQ((unsigned)1u, (unsigned)compiled.Group.Schedule.Rows[1].HasJog);
	EXPECT_FLOAT_EQ(0.5f, compiled.Group.Schedule.Rows[1].JogProbability);
	EXPECT_NE(dumpCompiledGroup(compiled.Group).find("jog="), string::npos);
}

// NPC-232: one option per name per row, as in the schedule table parser
// (kai_schedule.cpp:778-868). Before, weight, variant, day, p and off silently
// kept the last value written on the row.
TEST(KaiScript, RoutineSlotOptionDuplicatesRejected)
{
	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a - weight=2 weight=3\n", 4, "duplicate option 'weight'");
	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a - variant=1 variant=2\n", 4, "duplicate option 'variant'");
	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a - day=workday day=festival\n", 4, "duplicate option 'day'");
	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a - p=0.5 p=0.25\n", 4, "duplicate option 'p'");
	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a - off=walk off=stay\n", 4, "duplicate option 'off'");
	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a - posture=sit posture=rest\n", 4, "duplicate option 'posture'");
	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a - jog=0.5 jog=0.5\n", 4, "duplicate option 'jog'");
	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a - if=flag_a if=flag_b\n", 4, "duplicate option 'if'");
	expectErrorOnLine("npc a\n  role npc\nroutine\n  06:00-08:00 work wp_a - unless=flag_a unless=flag_b\n", 4, "duplicate option 'unless'");

	// One option per name, in any order, stays valid and reaches the row.
	const char *source = "npc a\n  role npc\nroutine\n  06:00-12:00 work wp_a matis variant=1 weight=2 day=workday p=0.5 off=stay posture=sit jog=0.5 if=flag_a unless=flag_b\n";
	const SParseResult result = parseScript(source, "options.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	ASSERT_EQ(result.File.Routine.Rows.size(), (size_t)1);
	const SRoutineRow &row = result.File.Routine.Rows[0];
	EXPECT_TRUE(row.HasVariant);
	EXPECT_EQ(1.0, row.Variant);
	EXPECT_TRUE(row.HasWeight);
	EXPECT_EQ(2.0, row.Weight);
	EXPECT_EQ("workday", row.Day);
	EXPECT_TRUE(row.HasP);
	EXPECT_EQ(0.5, row.P);
	EXPECT_EQ("stay", row.Off);
	EXPECT_TRUE(row.HasPosture);
	EXPECT_EQ("sit", row.Posture);
	EXPECT_TRUE(row.HasJog);
	EXPECT_EQ(0.5, row.Jog);
	EXPECT_EQ("flag_a", row.IfFlag);
	EXPECT_EQ("flag_b", row.UnlessFlag);
}

TEST(KaiScriptCompile, RoutineSlotPostureReachesCompiledRow)
{
	const char *source = "npc a\n  role npc\nroutine\n  10:00-12:00 chat wp_t - posture=sit\n  12:00-14:00 look wp_b - posture=rest\n";
	const SKaiCompileResult compiled = compileScript(source, "posture_compile.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	ASSERT_EQ(2u, compiled.Group.Schedule.Rows.size());
	EXPECT_EQ((unsigned)1u, (unsigned)compiled.Group.Schedule.Rows[0].HasPosture);
	EXPECT_EQ((unsigned)KAI_SLOT_POSTURE_SIT, (unsigned)compiled.Group.Schedule.Rows[0].Posture);
	EXPECT_EQ((unsigned)1u, (unsigned)compiled.Group.Schedule.Rows[1].HasPosture);
	EXPECT_EQ((unsigned)KAI_SLOT_POSTURE_REST, (unsigned)compiled.Group.Schedule.Rows[1].Posture);
	EXPECT_NE(dumpCompiledGroup(compiled.Group).find("posture=sit"), string::npos);

	// posture=normal on an eat row compiles too and forces standing.
	const char *standing = "npc b\n  role npc\nroutine\n  12:00-13:00 eat wp_f - posture=normal\n";
	const SKaiCompileResult eatCompiled = compileScript(standing, "posture_eat.kai");
	ASSERT_TRUE(eatCompiled.ok()) << compileDiagnosticText(eatCompiled);
	ASSERT_EQ(1u, eatCompiled.Group.Schedule.Rows.size());
	EXPECT_EQ((unsigned)1u, (unsigned)eatCompiled.Group.Schedule.Rows[0].HasPosture);
	EXPECT_EQ((unsigned)KAI_SLOT_POSTURE_NORMAL, (unsigned)eatCompiled.Group.Schedule.Rows[0].Posture);
}

namespace
{
	class CTestWaypointZoneResolver : public KAI_RUNTIME::IKaiWaypointZoneResolver
	{
	public:
		virtual NLMISC::TStringId zoneIdForName(const string &zoneName) const
		{
			if (zoneName == "dyron_plaza" || zoneName == "dyron_dock")
				return NLMISC::CStringMapper::map(zoneName);
			return NULL;
		}

		virtual bool zoneForPosition(double x, double y, string &zoneName,
			NLMISC::TStringId &zoneId) const
		{
			(void)y;
			if (x >= 16600.0 && x < 16700.0)
			{
				zoneName = "dyron_plaza";
				zoneId = NLMISC::CStringMapper::map(zoneName);
				return true;
			}
			return false;
		}
	};
}

TEST(KaiWaypoints, ExplicitZoneAndZoneResolvedFromPosition)
{
	const string text = "# waypoint table\n"
		"plaza_trainer;16662;-24704\n"
		"dock;16668;-24724;dyron_dock\n"
		"\n"
		"field;5;-3  # outside every zone\n";
	map<string, KAI_RUNTIME::SWaypoint> waypoints;
	vector<string> order;
	const CTestWaypointZoneResolver resolver;
	const KAI_RUNTIME::SWaypointParseResult result =
		KAI_RUNTIME::parseWaypointTable("waypoints.txt", text, resolver, waypoints, order);
	ASSERT_TRUE(result.Ok) << result.Error;
	ASSERT_EQ((size_t)3, waypoints.size());
	ASSERT_EQ((size_t)3, order.size());
	EXPECT_EQ(string("plaza_trainer"), order[0]);
	EXPECT_EQ(string("dock"), order[1]);
	EXPECT_EQ(string("field"), order[2]);

	const KAI_RUNTIME::SWaypoint &resolved = waypoints["plaza_trainer"];
	EXPECT_EQ(16662.0, resolved.X);
	EXPECT_EQ(-24704.0, resolved.Y);
	EXPECT_EQ(string("dyron_plaza"), resolved.ZoneName);
	ASSERT_TRUE(resolved.ZoneId != NULL);
	EXPECT_EQ(string("dyron_plaza"), *resolved.ZoneId);

	const KAI_RUNTIME::SWaypoint &explicitZone = waypoints["dock"];
	EXPECT_EQ(string("dyron_dock"), explicitZone.ZoneName);
	ASSERT_TRUE(explicitZone.ZoneId != NULL);
	EXPECT_EQ(string("dyron_dock"), *explicitZone.ZoneId);

	const KAI_RUNTIME::SWaypoint &outside = waypoints["field"];
	EXPECT_EQ(5.0, outside.X);
	EXPECT_EQ(-3.0, outside.Y);
	EXPECT_TRUE(outside.ZoneName.empty());
	EXPECT_TRUE(outside.ZoneId == NULL);
	ASSERT_EQ((size_t)1, result.OutsideZoneNames.size());
	EXPECT_EQ(string("field"), result.OutsideZoneNames[0]);
}

TEST(KaiWaypoints, UnknownZoneNameRejectsWholeFileWithPathAndLine)
{
	const string text = "a;1;2\ntrainer;16662;-24704;no_such_zone\nb;3;4\n";
	map<string, KAI_RUNTIME::SWaypoint> waypoints;
	vector<string> order;
	const CTestWaypointZoneResolver resolver;
	const KAI_RUNTIME::SWaypointParseResult result =
		KAI_RUNTIME::parseWaypointTable("data/kai_dyron_waypoints.txt", text, resolver, waypoints, order);
	EXPECT_FALSE(result.Ok);
	EXPECT_EQ((size_t)0, waypoints.size());
	EXPECT_EQ((size_t)0, order.size());
	EXPECT_EQ((size_t)0, result.Error.find("data/kai_dyron_waypoints.txt:2:"));
	EXPECT_NE(string::npos, result.Error.find("unknown zone"));
	EXPECT_NE(string::npos, result.Error.find("no_such_zone"));
}

TEST(KaiWaypoints, SwimFlagOnFifthField)
{
	// NPC-243: the trailing `swim` field marks a shore/swim waypoint; an
	// empty 4th field still resolves the zone from the coordinates.
	const string text = "wp_plain;1;2\nwp_beach;16643;-24676;;swim\n";
	map<string, KAI_RUNTIME::SWaypoint> waypoints;
	vector<string> order;
	const CTestWaypointZoneResolver resolver;
	const KAI_RUNTIME::SWaypointParseResult result =
		KAI_RUNTIME::parseWaypointTable("swim.txt", text, resolver, waypoints, order);
	ASSERT_TRUE(result.Ok) << result.Error;
	ASSERT_EQ((size_t)2, waypoints.size());
	EXPECT_FALSE(waypoints["wp_plain"].SwimSite);
	EXPECT_TRUE(waypoints["wp_beach"].SwimSite);
	EXPECT_EQ(string("dyron_plaza"), waypoints["wp_beach"].ZoneName);
	ASSERT_TRUE(waypoints["wp_beach"].ZoneId != NULL);
}

TEST(KaiWaypoints, UnknownFlagRejectsWholeFile)
{
	const string text = "a;1;2\nb;16662;-24704;;dance\n";
	map<string, KAI_RUNTIME::SWaypoint> waypoints;
	vector<string> order;
	const CTestWaypointZoneResolver resolver;
	const KAI_RUNTIME::SWaypointParseResult result =
		KAI_RUNTIME::parseWaypointTable("flags.txt", text, resolver, waypoints, order);
	EXPECT_FALSE(result.Ok);
	EXPECT_EQ((size_t)0, waypoints.size());
	EXPECT_EQ((size_t)0, order.size());
	EXPECT_NE(string::npos, result.Error.find("flags.txt:2:"));
	EXPECT_NE(string::npos, result.Error.find("unknown waypoint flag"));
}

TEST(KaiWaypoints, ExistingThreeFieldTableLoadsAsBefore)
{
	const string text = "wp_a;1;2\nwp_b;3;4\n";
	map<string, KAI_RUNTIME::SWaypoint> waypoints;
	vector<string> order;
	const CTestWaypointZoneResolver resolver;
	const KAI_RUNTIME::SWaypointParseResult result =
		KAI_RUNTIME::parseWaypointTable("old.txt", text, resolver, waypoints, order);
	ASSERT_TRUE(result.Ok) << result.Error;
	ASSERT_EQ((size_t)2, waypoints.size());
	ASSERT_EQ((size_t)2, order.size());
	EXPECT_EQ(string("wp_a"), order[0]);
	EXPECT_EQ(string("wp_b"), order[1]);
	EXPECT_EQ(1.0, waypoints["wp_a"].X);
	EXPECT_EQ(2.0, waypoints["wp_a"].Y);
	EXPECT_EQ(3.0, waypoints["wp_b"].X);
	EXPECT_EQ(4.0, waypoints["wp_b"].Y);
	EXPECT_TRUE(waypoints["wp_a"].ZoneId == NULL);
	EXPECT_TRUE(waypoints["wp_b"].ZoneId == NULL);
	EXPECT_EQ((size_t)2, result.OutsideZoneNames.size());
	EXPECT_EQ(0.0, waypoints["wp_a"].MinRadius);
	EXPECT_EQ(0.0, waypoints["wp_a"].MaxRadius);
}

TEST(KaiWaypoints, ArrivalRadiiColumnsBehindTheZone)
{
	// NPC-237: the min and max arrival radius follow the zone. A row without a
	// zone writes an empty zone column and puts the radii in the 5th/6th field;
	// a swim row keeps the flag in front of them.
	const string text = "wp_plain;1;2\n"
		"wp_fire;16662;-24704;;2;4\n"
		"wp_seat_1;16663;-24704;;0;0\n"
		"wp_beach;16643;-24676;;swim;0;2\n"
		"wp_counter;16665;-24701;dyron_plaza;;0.5;2\n";
	map<string, KAI_RUNTIME::SWaypoint> waypoints;
	vector<string> order;
	const CTestWaypointZoneResolver resolver;
	const KAI_RUNTIME::SWaypointParseResult result =
		KAI_RUNTIME::parseWaypointTable("radii.txt", text, resolver, waypoints, order);
	ASSERT_TRUE(result.Ok) << result.Error;
	ASSERT_EQ((size_t)5, waypoints.size());

	EXPECT_EQ(0.0, waypoints["wp_plain"].MinRadius);
	EXPECT_EQ(0.0, waypoints["wp_plain"].MaxRadius);

	EXPECT_EQ(2.0, waypoints["wp_fire"].MinRadius);
	EXPECT_EQ(4.0, waypoints["wp_fire"].MaxRadius);
	EXPECT_TRUE(waypoints["wp_fire"].ZoneName.empty());
	EXPECT_TRUE(waypoints["wp_fire"].ZoneId == NULL);

	EXPECT_EQ(0.0, waypoints["wp_seat_1"].MinRadius);
	EXPECT_EQ(0.0, waypoints["wp_seat_1"].MaxRadius);

	EXPECT_TRUE(waypoints["wp_beach"].SwimSite);
	EXPECT_EQ(0.0, waypoints["wp_beach"].MinRadius);
	EXPECT_EQ(2.0, waypoints["wp_beach"].MaxRadius);

	EXPECT_EQ(0.5, waypoints["wp_counter"].MinRadius);
	EXPECT_EQ(2.0, waypoints["wp_counter"].MaxRadius);
	EXPECT_EQ(string("dyron_plaza"), waypoints["wp_counter"].ZoneName);
}

TEST(KaiWaypoints, BadArrivalRadiiRejectWholeFileWithPathAndLine)
{
	// NPC-237: a negative or unparsable radius and a min above the max are
	// load errors, like the coordinates: the row is named with path:line.
	const CTestWaypointZoneResolver resolver;
	const char *const badTables[] = {
		"a;1;2\nb;16662;-24704;;-1;4\n",		 // negative min
		"a;1;2\nb;16662;-24704;;4;four\n",	 // unparsable max
		"a;1;2\nb;16662;-24704;;6;4\n",		 // min above max
		"a;1;2\nb;16662;-24704;;;4;6;9\n",	 // eight fields
	};
	const char *const expected[] = {
		"invalid min arrival radius", "invalid max arrival radius",
		"is above max", "expected 'name;x;y[;zone[;swim[;min[;max]]]]'",
	};
	for (uint32 i = 0; i < 4; ++i)
	{
		map<string, KAI_RUNTIME::SWaypoint> waypoints;
		vector<string> order;
		const KAI_RUNTIME::SWaypointParseResult result =
			KAI_RUNTIME::parseWaypointTable("bad.txt", badTables[i], resolver, waypoints, order);
		EXPECT_FALSE(result.Ok) << badTables[i];
		EXPECT_EQ((size_t)0, waypoints.size()) << badTables[i];
		EXPECT_EQ((size_t)0, order.size()) << badTables[i];
		EXPECT_EQ((size_t)0, result.Error.find("bad.txt:2:")) << result.Error;
		EXPECT_NE(string::npos, result.Error.find(expected[i])) << result.Error;
	}
}

TEST(KaiWaypoints, ArrivalSpotFillsTheRingAndIsStablePerGroupAndDay)
{
	// NPC-237: a waypoint with a min radius sends the group to a circle that
	// lies entirely inside the ring [min..max] around the waypoint. The ring
	// spot is stable per (alias, Ryzom day, waypoint) and differs between
	// groups and days, so a re-applied slot re-enters the same spot.
	const CTestWaypointZoneResolver resolver;
	map<string, KAI_RUNTIME::SWaypoint> waypoints;
	vector<string> order;
	const KAI_RUNTIME::SWaypointParseResult result = KAI_RUNTIME::parseWaypointTable(
		"ring.txt", "wp_fire;16662;-24704;;2;4\nwp_plain;16662;-24700\nwp_wide;16666;-24700;;0;5\n",
		resolver, waypoints, order);
	ASSERT_TRUE(result.Ok) << result.Error;

	// min 0, max 0: the move is unchanged (circle of the caller radius on
	// the waypoint itself), which is what posts, sleep spots and seats need
	const KAI_RUNTIME::SWaypoint &plain = waypoints["wp_plain"];
	KAI_RUNTIME::SWaypoint spot;
	double radius = 0.0;
	KAI_RUNTIME::kaiWaypointArrivalSpot(plain, 1.0, 11, 3, spot, radius);
	EXPECT_EQ(plain.X, spot.X);
	EXPECT_EQ(plain.Y, spot.Y);
	EXPECT_EQ(1.0, radius);

	// min 0, max set: the circle keeps the waypoint as its centre
	const KAI_RUNTIME::SWaypoint &wide = waypoints["wp_wide"];
	KAI_RUNTIME::kaiWaypointArrivalSpot(wide, 1.0, 11, 3, spot, radius);
	EXPECT_EQ(wide.X, spot.X);
	EXPECT_EQ(wide.Y, spot.Y);
	EXPECT_EQ(5.0, radius);

	// min above 0: whole destination circle inside the ring, never inside min
	const KAI_RUNTIME::SWaypoint &fire = waypoints["wp_fire"];
	const uint32 aliases[] = {11, 12, 13, 4021, 90000};
	const uint32 days[] = {1, 2, 7};
	double minGap = 1e9, maxSpan = -1e9;
	set<string> seenSpots;
	for (uint32 a = 0; a < 5; ++a)
	{
		for (uint32 d = 0; d < 3; ++d)
		{
			KAI_RUNTIME::kaiWaypointArrivalSpot(fire, 1.0, aliases[a], days[d], spot, radius);
			const double distance = std::hypot(spot.X - fire.X, spot.Y - fire.Y);
			EXPECT_LE(distance - radius, 2.0 + 1e-9) << "arrival inside the min radius";
			EXPECT_GE(distance + radius, 2.0 - 1e-9) << "the ring no longer reaches min";
			EXPECT_LE(distance + radius, 4.0 + 1e-9) << "arrival beyond the max radius";
			EXPECT_GT(radius, 0.0);
			minGap = std::min(minGap, distance - radius);
			maxSpan = std::max(maxSpan, distance + radius);
			seenSpots.insert(NLMISC::toString((sint32)(spot.X * 100.0)) + ","
				+ NLMISC::toString((sint32)(spot.Y * 100.0)));
			// same alias and day, another call: the very same ring spot
			KAI_RUNTIME::SWaypoint again;
			double againRadius = 0.0;
			KAI_RUNTIME::kaiWaypointArrivalSpot(fire, 1.0, aliases[a], days[d], again, againRadius);
			EXPECT_EQ(spot.X, again.X);
			EXPECT_EQ(spot.Y, again.Y);
			EXPECT_EQ(radius, againRadius);
		}
	}
	EXPECT_LE(2.0 - 1e-9, minGap);
	EXPECT_GE(4.0 + 1e-9, maxSpan);
	// groups and days spread over the ring instead of crowding one spot
	EXPECT_GE(seenSpots.size(), (size_t)10);
}

TEST(KaiWaypoints, ArrivalSpotWithoutMaxUsesTheCallerRadiusOutsideTheMin)
{
	// NPC-237: a min radius without a max (a table row that leaves the max
	// open) keeps the activity default radius as the ring width, so the ring
	// is [min .. min + activity radius] and the move still has a circle to
	// pick a spot in.
	const CTestWaypointZoneResolver resolver;
	map<string, KAI_RUNTIME::SWaypoint> waypoints;
	vector<string> order;
	const KAI_RUNTIME::SWaypointParseResult result =
		KAI_RUNTIME::parseWaypointTable("open.txt", "wp_open;16662;-24704;;3\n", resolver, waypoints, order);
	ASSERT_TRUE(result.Ok) << result.Error;

	KAI_RUNTIME::SWaypoint spot;
	double radius = 0.0;
	KAI_RUNTIME::kaiWaypointArrivalSpot(waypoints["wp_open"], 1.0, 21, 4, spot, radius);
	const double distance = std::hypot(spot.X - 16662.0, spot.Y + 24704.0);
	EXPECT_LE(distance - radius, 3.0 + 1e-9);
	EXPECT_LE(distance + radius, 4.0 + 1e-9);
	EXPECT_GT(radius, 0.0);
}

// NPC-96 showcase: the shipped doc/showcase/keeper_day.kai (byte-identical
// source below) compiles clean: the four-phase day table (sleep split over
// midnight, wander and chat as weighted variants of one 13:00-22:00 slot),
// the five behaviours entered by `go` from the slot-change handler, the
// rare kaiChance break branch and the eat `wait` chain. The `npc` role is
// not anchored, so the routine may hold free rows (NPC-48).
namespace
{
	const char *const ShowcaseKeeperDayScript = R"KAI(# keeper_day.kai
# NPC-96 showcase: one full NPC day in pure v1, no C++ help. The routine
# table holds the four phases and each phase is a behaviour entered with
# `go` from the slot-change handler (`on user_event_9`): work 06:00-12:00
# at the post (stand, emote), eat 12:00-13:00 at the fire (sit_down plus a
# `wait` chain in the slot-change handler - `wait` is not allowed inside a
# behaviour, format spec 5.12), wander/chat 13:00-22:00 (`every` chatter),
# sleep 22:00-06:00 on the own mat (crosses midnight as two rows).
# `kaiChance(0.1)` gives the keeper a rare day-stable break (NPC-94): one
# day in ten it sits one quiet hour at the post instead of working, the
# same answer all day, another one the next day. Load it after the
# primitive holding the group has been spawned:
#   kaiLoadScript <aiInstanceNumber> <groupName> keeper_day.kai
# The wp_* waypoints must exist in the KaiWaypointsFile table (the sample
# table kai_waypoints_sample.txt in this folder shows the row shape).

npc keeper_day
  role   npc
  post   wp_keeper
  sheet  yubo_keeper

routine
  00:00-06:00   sleep   wp_mat       -
  06:00-12:00   work    wp_keeper    matis
  12:00-13:00   eat     wp_fire      matis
  13:00-22:00   wander  wp_village   matis  weight=3
  13:00-22:00   chat    wp_well      matis  weight=2
  22:00-24:00   sleep   wp_mat       -

behaviour work_post
  on enter
    stand_up
    say "Morning work at the post."
  every 10m
    emote "smile"
  on leave
    say "Work is done for today."

behaviour eat_fire
  on enter
    sit_down
  on leave
    stand_up

behaviour village_chat
  on enter
    say "Time for a walk through the village."
  every 3m
    say "The well water is good today."
  on leave
    say "Off to the mat now."

behaviour night_sleep
  on enter
    sit_down
  on leave
    stand_up

behaviour rare_break
  on enter
    sit_down
    say "One quiet hour at the post today."
  on leave
    stand_up

fn pick_day_part()
  local act = kaiActivity()
  if act == "work":
    if kaiChance(0.1):  go rare_break
    else:               go work_post
  if act == "eat":   go eat_fire
  if act == "wander" or act == "chat":  go village_chat
  if act == "sleep": go night_sleep
  return act

on start_of_state
  pick_day_part()

on user_event_9
  act = pick_day_part()
  if act == "eat":
    say "The fire is ready for the midday meal."
    wait 30s
    say "Good stew today."
    wait 1m
    say "Back to the day."
)KAI";
}

TEST(KaiScriptShowcase, KeeperDayFullDayCompilesClean)
{
	const SKaiCompileResult compiled = compileScript(ShowcaseKeeperDayScript, "keeper_day.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ("keeper_day", compiled.Group.Alias);
	EXPECT_EQ("npc", compiled.Group.Role);
	ASSERT_TRUE(compiled.Group.HasPost);
	EXPECT_EQ("wp_keeper", compiled.Group.Post);
	ASSERT_TRUE(compiled.Group.HasSheet);
	EXPECT_EQ("yubo_keeper", compiled.Group.Sheet);

	// Rows keep table order: sleep mat / work post / eat fire / the two
	// 13:00-22:00 variants / sleep mat again (NPC-40 row order).
	ASSERT_TRUE(compiled.Group.HasRoutine);
	const std::vector<KAI_SCHEDULE::SKaiSlotRow> &rows = compiled.Group.Schedule.Rows;
	ASSERT_EQ(6u, rows.size());
	EXPECT_EQ(0u, (unsigned)rows[0].From);
	EXPECT_EQ(360u, (unsigned)rows[0].To);
	EXPECT_EQ((int)KAI_ACT_SLEEP, (int)rows[0].Activity);
	EXPECT_EQ("wp_mat", compiled.Group.Schedule.waypointName(rows[0].Waypoint));
	EXPECT_EQ(0, (int)rows[0].Zone);
	EXPECT_EQ(360u, (unsigned)rows[1].From);
	EXPECT_EQ(720u, (unsigned)rows[1].To);
	EXPECT_EQ((int)KAI_ACT_WORK, (int)rows[1].Activity);
	EXPECT_EQ("wp_keeper", compiled.Group.Schedule.waypointName(rows[1].Waypoint));
	EXPECT_EQ(720u, (unsigned)rows[2].From);
	EXPECT_EQ(780u, (unsigned)rows[2].To);
	EXPECT_EQ((int)KAI_ACT_EAT, (int)rows[2].Activity);
	EXPECT_EQ("wp_fire", compiled.Group.Schedule.waypointName(rows[2].Waypoint));
	EXPECT_EQ(780u, (unsigned)rows[3].From);
	EXPECT_EQ(1320u, (unsigned)rows[3].To);
	EXPECT_EQ((int)KAI_ACT_WANDER, (int)rows[3].Activity);
	EXPECT_EQ(0, (int)rows[3].Variant);
	EXPECT_EQ(3, (int)rows[3].Weight);
	EXPECT_EQ(780u, (unsigned)rows[4].From);
	EXPECT_EQ(1320u, (unsigned)rows[4].To);
	EXPECT_EQ((int)KAI_ACT_CHAT, (int)rows[4].Activity);
	EXPECT_EQ(1, (int)rows[4].Variant);
	EXPECT_EQ(2, (int)rows[4].Weight);
	EXPECT_EQ(1320u, (unsigned)rows[5].From);
	EXPECT_EQ(1440u, (unsigned)rows[5].To);
	EXPECT_EQ((int)KAI_ACT_SLEEP, (int)rows[5].Activity);

	// The spawn entry and the slot-change handler are compiled with their
	// bytecode; the behaviour and wait machinery rides inside their blocks
	// (compiler preamble and synthesized timer dispatch, NPC-87/91).
	bool haveSpawn = false;
	bool haveSlot = false;
	for (size_t i = 0; i < compiled.Group.Handlers.size(); ++i)
	{
		if (compiled.Group.Handlers[i].Event == "start_of_state")
		{
			haveSpawn = true;
			ASSERT_FALSE(compiled.Group.Handlers[i].Code.isNull());
		}
		if (compiled.Group.Handlers[i].Event == "user_event_9")
		{
			haveSlot = true;
			ASSERT_FALSE(compiled.Group.Handlers[i].Code.isNull());
		}
	}
	EXPECT_TRUE(haveSpawn);
	EXPECT_TRUE(haveSlot);

	// Compiling the same file twice yields an identical dump (hot reload
	// rebinds at the state boundary against this equality).
	const SKaiCompileResult again = compileScript(ShowcaseKeeperDayScript, "keeper_day.kai");
	ASSERT_TRUE(again.ok()) << compileDiagnosticText(again);
	EXPECT_EQ(dumpCompiledGroup(compiled.Group), dumpCompiledGroup(again.Group));
}

// NPC-111: load warnings. They name script mistakes an author should fix; the
// script still compiles, loads and runs, so every case asserts ok() and checks
// the warning text and position.
TEST(KaiScriptWarnings, UnusedVariableIsAWarningNotAnError)
{
	const char *source = R"KAI(npc keeper
  sheet s

on start_of_state
  mood = "calm"
  say "loaded"
)KAI";

	const SKaiCompileResult compiled = compileScript(source, "warnings.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	ASSERT_EQ((size_t)1, warningCount(compiled)) << warningText(compiled);
	const SDiagnostic *warn = warningOnLine(compiled, 5);
	ASSERT_TRUE(warn) << warningText(compiled);
	EXPECT_NE(string::npos, warn->Message.find("mood")) << warn->Message;
	EXPECT_NE(string::npos, warn->Message.find("never read")) << warn->Message;
	EXPECT_NE(string::npos, compiled.Diagnostics[0].format().find("warnings.kai:5:3: warning: "))
		<< compiled.Diagnostics[0].format();
}

TEST(KaiScriptWarnings, UnusedFunctionAndUnusedParameter)
{
	const char *source = R"KAI(npc keeper
  sheet s

fn spare()
  say "idle"

fn greet(name)
  return "hello"

on start_of_state
  greet(3)
)KAI";

	const SKaiCompileResult compiled = compileScript(source, "warnings.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	ASSERT_EQ((size_t)2, warningCount(compiled)) << warningText(compiled);
	const SDiagnostic *fnWarn = warningOnLine(compiled, 4);
	ASSERT_TRUE(fnWarn) << warningText(compiled);
	EXPECT_NE(string::npos, fnWarn->Message.find("function 'spare'")) << fnWarn->Message;
	EXPECT_NE(string::npos, fnWarn->Message.find("never called")) << fnWarn->Message;
	bool foundParam = false;
	for (size_t i = 0; i < compiled.Diagnostics.size(); ++i)
	{
		if (compiled.Diagnostics[i].Warning
			&& compiled.Diagnostics[i].Message.find("parameter 'name'") != string::npos)
			foundParam = true;
	}
	EXPECT_TRUE(foundParam) << warningText(compiled);
}

TEST(KaiScriptWarnings, StatementAfterReturnIsNeverReached)
{
	const char *source = R"KAI(npc keeper
  sheet s

fn announce()
  say "first"
  return 1
  say "second"

on start_of_state
  announce()
)KAI";

	const SKaiCompileResult compiled = compileScript(source, "warnings.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	ASSERT_EQ((size_t)1, warningCount(compiled)) << warningText(compiled);
	const SDiagnostic *warn = warningOnLine(compiled, 7);
	ASSERT_TRUE(warn) << warningText(compiled);
	EXPECT_NE(string::npos, warn->Message.find("statement after 'return'")) << warn->Message;
}

TEST(KaiScriptWarnings, GuardLeavesOnlyWhenItsConditionHolds)
{
	// A guard jumps out when the condition is true; the statements after it
	// run when it is false, so they are not dead code.
	const char *source = R"KAI(npc keeper
  sheet s

on start_of_state
  hp = 100
  guard hp > 1
  say "reachable"
)KAI";

	const SKaiCompileResult compiled = compileScript(source, "guard.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ((size_t)0, warningCount(compiled)) << warningText(compiled);
}

TEST(KaiScriptWarnings, UnusedConstAndUnusedScriptParam)
{
	const char *source = R"KAI(const LIMIT = 25

npc keeper
  param  GREETING = "hello"
  sheet s

on start_of_state
  say "hi"
)KAI";

	const SKaiCompileResult compiled = compileScript(source, "warnings.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	ASSERT_EQ((size_t)2, warningCount(compiled)) << warningText(compiled);
	const SDiagnostic *paramWarn = warningOnLine(compiled, 4);
	ASSERT_TRUE(paramWarn) << warningText(compiled);
	EXPECT_NE(string::npos, paramWarn->Message.find("param 'GREETING'")) << paramWarn->Message;
	const SDiagnostic *constWarn = warningOnLine(compiled, 1);
	ASSERT_TRUE(constWarn) << warningText(compiled);
	EXPECT_NE(string::npos, constWarn->Message.find("const 'LIMIT'")) << constWarn->Message;
}

TEST(KaiScriptWarnings, UnusedLocalIsReportedWhenItsScopeEnds)
{
	const char *source = R"KAI(npc keeper
  sheet s

fn pick()
  local unused = 3
  return 1

on start_of_state
  pick()
)KAI";

	const SKaiCompileResult compiled = compileScript(source, "warnings.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	ASSERT_EQ((size_t)1, warningCount(compiled)) << warningText(compiled);
	const SDiagnostic *warn = warningOnLine(compiled, 5);
	ASSERT_TRUE(warn) << warningText(compiled);
	EXPECT_NE(string::npos, warn->Message.find("local variable 'unused'")) << warn->Message;
}

TEST(KaiScriptWarnings, ReadNamesSilenceTheWarnings)
{
	// Nothing here is unused: the const and the param are read, the fn is
	// called, the local and the parameter are read, the compound assignment
	// reads its target.
	const char *source = R"KAI(const LIMIT = 25

npc keeper
  param  GREETING = "hello"
  sheet s

fn greet(name)
  local greeting = GREETING
  name += 1
  say greeting
  return name > LIMIT

on start_of_state
  mood = 2
  mood += 1
  if mood > LIMIT:  greet(mood)
  say GREETING
)KAI";

	const SKaiCompileResult compiled = compileScript(source, "clean.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ((size_t)0, warningCount(compiled)) << warningText(compiled);
}

TEST(KaiScriptWarnings, AFileWithErrorsReportsNoWarnings)
{
	// Warnings only describe a file that loads; with an error the author is
	// told the error and nothing else.
	const char *source = R"KAI(const GREETING = "hello"

npc keeper
  sheet s

fn greet()
  return 1

on start_of_state
  guard GREETING
)KAI";

	const SKaiCompileResult compiled = compileScript(source, "bad.kai");
	ASSERT_FALSE(compiled.ok());
	EXPECT_EQ((size_t)0, warningCount(compiled)) << warningText(compiled);
	const SDiagnostic *found = 0;
	for (size_t i = 0; i < compiled.Diagnostics.size(); ++i)
	{
		if (!compiled.Diagnostics[i].Warning)
			found = &compiled.Diagnostics[i];
	}
	ASSERT_TRUE(found) << compileDiagnosticText(compiled);
	EXPECT_EQ(10u, found->Line);
}

TEST(KaiScriptNpc134, KaiIsOnPatrolNativeCompiles)
{
	const char *source = R"KAI(npc patrol_guard
  role guard

behaviour weapon_training
  every 15s
    if kaiIsInterrupted() == 0 and kaiIsOnPatrol() == 0:
      emote "exercise"

on user_event_9
  if kaiIsOnPatrol() == 0:
    go weapon_training
)KAI";

	const SKaiCompileResult compiled = compileScript(source, "patrol_native.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ((size_t)0, warningCount(compiled)) << warningText(compiled);
}

TEST(KaiScriptNpc172, KaiPlayerToneNativeCompiles)
{
	const char *source = R"KAI(# guard_tone.kai
# A guard answers by what it remembers of the player.
npc guard_tone
  role   guard

on player_target_npc
  if kaiPlayerTone() < 0:  say "I remember what you did."
  if kaiPlayerTone() > 0:  say "You are known here."
)KAI";

	const SKaiCompileResult compiled = compileScript(source, "tone_native.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ((size_t)0, warningCount(compiled)) << warningText(compiled);
}

TEST(KaiScriptWarnings, ShowcaseScriptLoadsWithoutWarnings)
{
	const SKaiCompileResult compiled = compileScript(ShowcaseKeeperDayScript, "keeper_day.kai");
	ASSERT_TRUE(compiled.ok()) << compileDiagnosticText(compiled);
	EXPECT_EQ((size_t)0, warningCount(compiled)) << warningText(compiled);
}

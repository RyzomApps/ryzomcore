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

// NPC-71: lexer and line parser tests for the KAI script format v1
// (doc/kai_script_format.md). Good input: the six spec examples and a script
// with every statement and expression form. Bad input: the error cases below
// must report the right line (and the message names the offending thing).

#include "stdpch.h"
#include "kai_script.h"

#include <gtest/gtest.h>

using namespace KAI_SCRIPT;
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
	ASSERT_EQ(18u, body.size());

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
	// 16: trigger_event_3, set_timer_t2 10m, return
	ASSERT_EQ(18u, body.size());
	EXPECT_EQ(EStmtKind::TriggerEvent, body[15].Kind);
	EXPECT_EQ(3u, body[15].Index);
	EXPECT_EQ(EStmtKind::SetTimer, body[16].Kind);
	EXPECT_EQ(2u, body[16].Index);
	EXPECT_EQ(EExprKind::Duration, body[16].Value.Kind);
	EXPECT_DOUBLE_EQ(6000.0, body[16].Value.Number);
	EXPECT_TRUE(body[16].HasValue);
	EXPECT_EQ(EStmtKind::Return, body[17].Kind);
	EXPECT_FALSE(body[17].HasValue);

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

TEST(KaiScript, ParsesSpecExamples)
{
	struct SExample
	{
		const char *Name;
		const char *Source;
	};
	const SExample examples[] = {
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
  hp = getPlayerStat(eid, "Hp")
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
    emote "appreciate"
)KAI" }
	};
	for (size_t i = 0; i < sizeof(examples) / sizeof(examples[0]); ++i)
	{
		SCOPED_TRACE(examples[i].Name);
		const SParseResult result = parseScript(examples[i].Source, "example.kai");
		EXPECT_TRUE(result.ok()) << firstDiagnosticText(result);
		EXPECT_TRUE(result.File.HasNpc);
	}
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

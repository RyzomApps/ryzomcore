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

// NPC-109: `saved name = <constant>` file-level variables. The parse and
// semantic rules, the compiler record, the store key and typed codec, and a
// store round trip through CPersistentDataRecord that stands in for a shard
// restart (the same path the gossip digest of NPC-67b and the world state
// flags of NPC-62 use).

#include "stdpch.h"
#include "kai_script.h"
#include "kai_script_compile.h"
#include "ai_script_data_manager.h"
#include "game_share/persistent_data.h"

#include <gtest/gtest.h>
#include <string>
#include <vector>

using namespace KAI_SCRIPT;
using namespace NLMISC;

static std::string firstDiagnosticText(const SParseResult &result)
{
	std::string out;
	for (size_t i = 0; i < result.Diagnostics.size(); ++i)
		out += result.Diagnostics[i].format() + "\n";
	return out;
}

static std::string firstDiagnosticText(const SKaiCompileResult &result)
{
	std::string out;
	for (size_t i = 0; i < result.Diagnostics.size(); ++i)
		out += result.Diagnostics[i].format() + "\n";
	return out;
}

static bool hasDiagnosticMentioning(const SParseResult &result, const std::string &needle)
{
	for (size_t i = 0; i < result.Diagnostics.size(); ++i)
	{
		if (result.Diagnostics[i].format().find(needle) != std::string::npos)
			return true;
	}
	return false;
}

// Parse plus semantic pass, like the load does: errors and warnings land in
// Diagnostics, so a source used with this helper must stay warning-clean
// unless the case asks for a warning.
static SParseResult analyzeSource(const std::string &source, const std::string &fileName)
{
	SParseResult result = parseScript(source, fileName);
	if (!result.ok())
		return result;
	analyzeScript(result.File, result.Diagnostics);
	return result;
}

static bool sourceHasError(const std::string &source, const std::string &fileName,
	const std::string &needle, std::string &errorText)
{
	const SParseResult result = analyzeSource(source, fileName);
	errorText = firstDiagnosticText(result);
	return hasDiagnosticMentioning(result, needle);
}

TEST(KaiSavedVars, ParsesSavedLinesBesideConstsAndSections)
{
	const char *source = R"KAI(saved greetings = 0
const greeting_text = "hello"
saved last_words = greeting_text
saved mood = -1.5
saved alarm = 30s

npc keeper
  role npc

on player_target_npc
  say last_words
  greetings += 1
  if mood < 0:
    greetings += 1
  if alarm > 0:
    greetings += 1
)KAI";

	const SParseResult result = analyzeSource(source, "saved.kai");
	ASSERT_TRUE(result.ok()) << firstDiagnosticText(result);
	ASSERT_EQ(result.File.Saveds.size(), (size_t)4);

	EXPECT_EQ(result.File.Saveds[0].Name, "greetings");
	EXPECT_EQ(result.File.Saveds[0].Type, EValueType::Num);
	EXPECT_DOUBLE_EQ(result.File.Saveds[0].Number, 0.0);

	// a const name resolves to the const's literal value (NPC-107), and using
	// it as a seed counts as using the const (no "never used" warning)
	EXPECT_EQ(result.File.Saveds[1].Name, "last_words");
	EXPECT_EQ(result.File.Saveds[1].Type, EValueType::Str);
	EXPECT_EQ(result.File.Saveds[1].Text, "hello");

	// a signed literal keeps its sign
	EXPECT_EQ(result.File.Saveds[2].Name, "mood");
	EXPECT_EQ(result.File.Saveds[2].Type, EValueType::Num);
	EXPECT_DOUBLE_EQ(result.File.Saveds[2].Number, -1.5);

	// a duration counts as a number, like everywhere else in the script
	EXPECT_EQ(result.File.Saveds[3].Name, "alarm");
	EXPECT_EQ(result.File.Saveds[3].Type, EValueType::Num);
	EXPECT_DOUBLE_EQ(result.File.Saveds[3].Number, 30.0);

	// the saved name is an ordinary group variable: the type table covers it
	EXPECT_EQ(result.File.VariableTypes.at("greetings"), EValueType::Num);
	EXPECT_EQ(result.File.VariableTypes.at("last_words"), EValueType::Str);
}

TEST(KaiSavedVars, RejectsBadSavedDeclarations)
{
	std::string error;

	// the initializer must be a constant the runtime can write without
	// running code: an expression is rejected
	EXPECT_TRUE(sourceHasError("saved n = 1 + 2\n\nnpc a\n  role npc\n\non start_of_state\n  n += 1\n",
		"bad.kai", "needs a constant initializer", error)) << error;
	EXPECT_TRUE(sourceHasError("saved n = npcName(this)\n\nnpc a\n  role npc\n\non start_of_state\n  n += 1\n",
		"bad.kai", "needs a constant initializer", error)) << error;
	// an unknown name is not a constant either
	EXPECT_TRUE(sourceHasError("saved n = some_var\n\nnpc a\n  role npc\n\non start_of_state\n  n += 1\n",
		"bad.kai", "needs a constant initializer", error)) << error;

	// the name shares the flat namespace: collisions are load errors
	EXPECT_TRUE(sourceHasError("const mood = 1\nsaved mood = 2\n\nnpc a\n  role npc\n\non start_of_state\n  say \"t\"\n",
		"bad.kai", "conflicts with const 'mood'", error)) << error;
	EXPECT_TRUE(sourceHasError("saved npcName = 1\n\nnpc a\n  role npc\n\non start_of_state\n  say \"t\"\n",
		"bad.kai", "conflicts with native 'npcName'", error)) << error;
	EXPECT_TRUE(sourceHasError("npc a\n  role npc\n  param mood = 1\n\nsaved mood = 2\n\non start_of_state\n  say \"t\"\n",
		"bad.kai", "param name 'mood' conflicts with saved variable 'mood'", error)) << error;
	EXPECT_TRUE(sourceHasError("saved mood = 2\n\nfn mood()\n  say \"t\"\n\nnpc a\n  role npc\n\non start_of_state\n  mood += 1\n",
		"bad.kai", "function 'mood' conflicts with saved variable 'mood'", error)) << error;

	// a type rule that holds for a saved variable like for any variable:
	// assigning the other type is an error
	EXPECT_TRUE(sourceHasError("saved mood = 1\n\nnpc a\n  role npc\n\non start_of_state\n  mood = \"text\"\n",
		"bad.kai", "cannot assign str to variable 'mood' of type num", error)) << error;

	// the parser rejects a duplicate saved name in one file
	const SParseResult duplicate = parseScript("saved n = 1\nsaved n = 2\n\nnpc a\n  role npc\n",
		"bad.kai");
	ASSERT_FALSE(duplicate.ok());
	EXPECT_TRUE(hasDiagnosticMentioning(duplicate, "duplicate saved name 'n'"))
		<< firstDiagnosticText(duplicate);

	// a saved line without '=' fails like a const line without '='
	const SParseResult noAssign = parseScript("saved n 1\n\nnpc a\n  role npc\n", "bad.kai");
	ASSERT_FALSE(noAssign.ok());
	EXPECT_TRUE(hasDiagnosticMentioning(noAssign, "expected '=' after saved name 'n'"))
		<< firstDiagnosticText(noAssign);
}

TEST(KaiSavedVars, CapIsAKaiMaxSavedVarsLoadError)
{
	const uint32 savedCap = KaiMaxSavedVars.get();
	KaiMaxSavedVars.set(2);

	std::string error;
	const char *three = "npc a\n  role npc\n\nsaved n1 = 1\nsaved n2 = 2\nsaved n3 = 3\n\n"
		"on start_of_state\n  n1 += 1\n  n2 += 1\n  n3 += 1\n";
	EXPECT_TRUE(sourceHasError(three, "cap.kai", "exceeds the cap of 2 saved variables per NPC (KaiMaxSavedVars)",
		error)) << error;

	// exactly at the cap is fine, without even a warning
	const char *two = "npc a\n  role npc\n\nsaved n1 = 1\nsaved n2 = 2\n\n"
		"on start_of_state\n  n1 += 1\n  n2 += 1\n";
	const SParseResult atCap = analyzeSource(two, "cap.kai");
	ASSERT_TRUE(atCap.ok()) << firstDiagnosticText(atCap);

	// the CVar stays settable at runtime
	KaiMaxSavedVars.set(1);
	const SParseResult limited = analyzeSource("npc a\n  role npc\n\nsaved x = 1\n\non start_of_state\n  x += 1\n",
		"cap.kai");
	ASSERT_TRUE(hasErrors(limited.Diagnostics));
	EXPECT_TRUE(hasDiagnosticMentioning(limited, "exceeds the cap of 1"))
		<< firstDiagnosticText(limited);

	// 0 rejects any declaration (the feature stays fully switchable)
	KaiMaxSavedVars.set(0);
	const SParseResult none = analyzeSource("npc a\n  role npc\n\nsaved x = 1\n\non start_of_state\n  x += 1\n",
		"cap.kai");
	ASSERT_TRUE(hasErrors(none.Diagnostics));
	EXPECT_TRUE(hasDiagnosticMentioning(none, "exceeds the cap of 0"))
		<< firstDiagnosticText(none);

	KaiMaxSavedVars.set(savedCap);
}

TEST(KaiSavedVars, UnusedSavedVariableIsAWarningNotAnError)
{
	const SParseResult result = analyzeSource("saved quiet = 1\n\nnpc a\n  role npc\n\non start_of_state\n  say \"t\"\n",
		"unused.kai");
	ASSERT_TRUE(result.ok()); // a warning is not an error: the file stays loadable
	ASSERT_EQ(result.Diagnostics.size(), (size_t)1);
	EXPECT_TRUE(result.Diagnostics[0].Warning);
	EXPECT_EQ(result.Diagnostics[0].format(), "unused.kai:1:1: warning: saved variable 'quiet' is never used");

	// writing alone does not make the saved variable useful: only a read does,
	// and the dedicated saved warning replaces the generic one, never both
	const SParseResult written = analyzeSource("saved quiet = 1\n\nnpc a\n  role npc\n\non start_of_state\n  quiet = 2\n",
		"written.kai");
	ASSERT_EQ(written.Diagnostics.size(), (size_t)1);
	EXPECT_TRUE(written.Diagnostics[0].Warning);
	EXPECT_EQ(written.Diagnostics[0].format(), "written.kai:1:1: warning: saved variable 'quiet' is never used");

	// a read silences it
	const SParseResult read = analyzeSource("saved quiet = 1\n\nnpc a\n  role npc\n\non start_of_state\n  if quiet > 0:\n    say \"t\"\n",
		"read.kai");
	EXPECT_TRUE(read.ok()) << firstDiagnosticText(read);
}

TEST(KaiSavedVars, CompilerRecordsTheSeedAndTheDumpSeesIt)
{
	const char *source = R"KAI(saved greetings = 0
saved last_words = "first time, traveler"

npc keeper
  role npc

on player_target_npc
  say last_words
  greetings += 1
)KAI";

	const SKaiCompileResult compiled = compileScript(source, "saved.kai");
	ASSERT_TRUE(compiled.ok()) << firstDiagnosticText(compiled);
	ASSERT_EQ(compiled.Group.SavedVars.size(), (size_t)2);

	EXPECT_EQ(compiled.Group.SavedVars[0].Name, "greetings");
	EXPECT_EQ(compiled.Group.SavedVars[0].Type, EValueType::Num);
	EXPECT_DOUBLE_EQ(compiled.Group.SavedVars[0].Num, 0.0);
	EXPECT_EQ(compiled.Group.SavedVars[1].Name, "last_words");
	EXPECT_EQ(compiled.Group.SavedVars[1].Type, EValueType::Str);
	EXPECT_EQ(compiled.Group.SavedVars[1].Str, "first time, traveler");

	// the dump carries the seeds before the handlers, so the hot reload dump
	// comparison notices a changed seed
	const std::string dump = dumpCompiledGroup(compiled.Group);
	const size_t savedLine = dump.find("saved greetings num=0\n");
	const size_t savedStr = dump.find("saved last_words str=\"first time, traveler\"\n");
	const size_t handler = dump.find("handler player_target_npc\n");
	ASSERT_NE(savedLine, std::string::npos) << dump;
	ASSERT_NE(savedStr, std::string::npos) << dump;
	ASSERT_NE(handler, std::string::npos) << dump;
	EXPECT_LT(savedLine, handler);
	EXPECT_LT(savedStr, handler);

	// a script without a saved line keeps an empty record and the old dump
	const SKaiCompileResult plain = compileScript("npc keeper\n  role npc\n\non player_target_npc\n  say \"hi\"\n",
		"plain.kai");
	ASSERT_TRUE(plain.ok()) << firstDiagnosticText(plain);
	EXPECT_EQ(plain.Group.SavedVars.size(), (size_t)0);
	EXPECT_EQ(dumpCompiledGroup(plain.Group).find("saved "), std::string::npos);
}

TEST(KaiSavedVars, StoreKeyStaysScopedToTheGroup)
{
	// the store splits the key at the first colon: set "kai_saved", variable
	// "<instance>:<alias>:<name>" (mirrors the gossip key of NPC-67b)
	EXPECT_EQ(savedVarKey(3, 42, "greetings"), std::string("kai_saved:3:42:greetings"));
	EXPECT_EQ(savedVarScopePrefix(3, 42), std::string("3:42:"));
}

TEST(KaiSavedVars, TypedCodecRoundTripAndTagMismatch)
{
	double number = 0;
	std::string text;

	// num round trip
	const std::string encoded = encodeSavedVarValue(EValueType::Num, -1.5, "");
	EXPECT_EQ(encoded, std::string("n-1.5"));
	EXPECT_TRUE(decodeSavedVarValue(encoded, EValueType::Num, number, text));
	EXPECT_DOUBLE_EQ(number, -1.5);

	// str round trip, text may hold anything after the tag
	const std::string encodedStr = encodeSavedVarValue(EValueType::Str, 0, "n3:42:greetings");
	EXPECT_EQ(encodedStr, std::string("sn3:42:greetings"));
	EXPECT_TRUE(decodeSavedVarValue(encodedStr, EValueType::Str, number, text));
	EXPECT_EQ(text, std::string("n3:42:greetings"));

	// a stored value of the other type counts as unset: the seed runs again
	EXPECT_FALSE(decodeSavedVarValue("n2", EValueType::Str, number, text));
	EXPECT_FALSE(decodeSavedVarValue("shi", EValueType::Num, number, text));

	// a broken number is untrusted input, not a value
	EXPECT_FALSE(decodeSavedVarValue("n", EValueType::Num, number, text));
	EXPECT_FALSE(decodeSavedVarValue("n1x", EValueType::Num, number, text));
	EXPECT_FALSE(decodeSavedVarValue("", EValueType::Num, number, text));

	// an empty text is a stored value, not "unset"
	EXPECT_TRUE(decodeSavedVarValue("s", EValueType::Str, number, text));
	EXPECT_EQ(text, std::string(""));
}

TEST(KaiSavedVars, ValuesAcrossRestart)
{
	// A data manager built directly: the constructor does not ask the backup
	// service for the persistent variable file, getInstance() does (same as
	// the world state restart test).
	CAIScriptDataManager dataManager;

	const std::string key = savedVarKey(3, 42, "greetings");
	const std::string textKey = savedVarKey(3, 42, "last_words");
	const std::string otherGroupKey = savedVarKey(4, 42, "greetings");

	// handlers wrote through syncSavedVars before the restart
	dataManager.setVar(key, encodeSavedVarValue(EValueType::Num, 2, ""));
	dataManager.setVar(textKey, encodeSavedVarValue(EValueType::Str, 0, "first time, traveler"));
	dataManager.setVar(otherGroupKey, encodeSavedVarValue(EValueType::Num, 7, ""));
	// a value an older script version stored with the other type tag
	const std::string staleKey = savedVarKey(3, 42, "mood");
	dataManager.setVar(staleKey, encodeSavedVarValue(EValueType::Num, 1, ""));

	// Save the sets the way CAIS does it for the backup service.
	CPersistentDataRecord record("AiTokenFamily");
	dataManager.getPersistentVariables().store(record);
	const uint32 size = record.totalDataSize();
	ASSERT_GT(size, 0u);
	std::vector<char> buffer(size);
	ASSERT_TRUE(record.toBuffer(&buffer[0], size));

	// A new service start reads the record back, like CAIVarUpdateCallback.
	CAIScriptDataManager restarted;
	CPersistentDataRecord loaded;
	ASSERT_TRUE(loaded.fromBuffer(&buffer[0], size));
	restarted.applyPersistentVariables(loaded);

	// initSavedVars reads exactly these values (getVar_s on the key).
	double number = 0;
	std::string text;
	ASSERT_TRUE(decodeSavedVarValue(restarted.getVar_s(key), EValueType::Num, number, text));
	EXPECT_DOUBLE_EQ(number, 2.0);
	ASSERT_TRUE(decodeSavedVarValue(restarted.getVar_s(textKey), EValueType::Str, number, text));
	EXPECT_EQ(text, std::string("first time, traveler"));
	ASSERT_TRUE(decodeSavedVarValue(restarted.getVar_s(otherGroupKey), EValueType::Num, number, text));
	EXPECT_DOUBLE_EQ(number, 7.0);

	// The value stored under the old (num) tag for a name the new script
	// version declares as str reads as unset: the seed runs again. The stored
	// entry itself is still there for the prune of the bind to drop or keep.
	EXPECT_FALSE(decodeSavedVarValue(restarted.getVar_s(staleKey), EValueType::Str, number, text));

	// dropSavedVars collects by scanning the set under the group prefix;
	// only this group's entries match.
	const TVariableSets &sets = restarted.getPersistentVariables().getVariableSet();
	TVariableSets::const_iterator itSet = sets.find(std::string(KAI_SAVED_VAR_SET));
	ASSERT_NE(itSet, sets.end());
	const std::string prefix = savedVarScopePrefix(3, 42);
	size_t own = 0;
	for (TVariables::const_iterator it = itSet->second.Variables.begin();
		it != itSet->second.Variables.end(); ++it)
	{
		if (it->first.size() > prefix.size() && it->first.compare(0, prefix.size(), prefix) == 0)
			++own;
	}
	EXPECT_EQ(own, (size_t)3);

	// A rebind of a script that dropped a declaration removes the old entry
	// (the runtime prunes the same way, through deleteVar with the full key).
	restarted.deleteVar(std::string(KAI_SAVED_VAR_SET) + ":" + staleKey);
	EXPECT_EQ(restarted.getVar_s(staleKey), std::string(""));
	EXPECT_NE(restarted.getVar_s(key), std::string(""));
}

// NPC-242: the first-meet flag that the dialogue handlers write with
// dataSetVar("<script>:" + playerEid, 1). The flag is not a saved variable:
// its variable set is named after the script file, so the saved-var prune and
// the KaiMaxSavedVars cap never touch it. This proves the key the scripts use
// round-trips through the record CAIS::updatePersistentVariables() stores for
// the backup service, and that getVar_f reads the flag back after a restart.
TEST(KaiMetFlags, FirstMeetFlagSurvivesRestart)
{
	CAIScriptDataManager dataManager;

	// handler key of NPC-167 and its per-NPC follow-up: script name plus the
	// player entity id. The eid itself contains colons; the store splits the
	// key at the first one, so the script name is the set and the eid is the
	// variable name.
	const std::string metKey = std::string("dyron_citizen_ila:(12345:2:1:9)");

	// a player nobody has met yet: getVar_f on a missing key is 0, so the
	// first-meet guard opens
	EXPECT_DOUBLE_EQ(dataManager.getVar_f(metKey), 0.0);

	// the handler wrote the flag through the float overload of dataSetVar
	dataManager.setVar(metKey, 1.f);
	EXPECT_DOUBLE_EQ(dataManager.getVar_f(metKey), 1.0);
	EXPECT_TRUE(dataManager.needsPersistentVarUpdate());

	// save the way CAIS::updatePersistentVariables does
	CPersistentDataRecord record("AiTokenFamily");
	dataManager.getPersistentVariables().store(record);
	const uint32 size = record.totalDataSize();
	ASSERT_GT(size, 0u);
	std::vector<char> buffer(size);
	ASSERT_TRUE(record.toBuffer(&buffer[0], size));
	dataManager.clearDirtyFlag();
	EXPECT_FALSE(dataManager.needsPersistentVarUpdate());

	// a new service start reads the record back, like CAIVarUpdateCallback
	CAIScriptDataManager restarted;
	CPersistentDataRecord loaded;
	ASSERT_TRUE(loaded.fromBuffer(&buffer[0], size));
	restarted.applyPersistentVariables(loaded);

	// after the restart the guard stays closed for this player and NPC
	EXPECT_DOUBLE_EQ(restarted.getVar_f(metKey), 1.0);

	// the flag is per player and per NPC: another player on the same NPC and
	// the same player on another NPC keep their own first-meet line
	const std::string otherPlayerKey = std::string("dyron_citizen_ila:(12346:2:1:9)");
	const std::string otherNpcKey = std::string("dyron_citizen_ikauf:(12345:2:1:9)");
	EXPECT_DOUBLE_EQ(restarted.getVar_f(otherPlayerKey), 0.0);
	EXPECT_DOUBLE_EQ(restarted.getVar_f(otherNpcKey), 0.0);

	// the flag lives in its own set (named after the script), so the
	// saved-var machinery cannot evict it: dropSavedVars scans only
	// KAI_SAVED_VAR_SET, and KaiMaxSavedVars caps saved declarations at load
	// time, not persistent keys
	const TVariableSets &sets = restarted.getPersistentVariables().getVariableSet();
	ASSERT_NE(sets.find(std::string("dyron_citizen_ila")), sets.end());
	EXPECT_EQ(sets.find(std::string(KAI_SAVED_VAR_SET)), sets.end());
}

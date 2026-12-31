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

#include "stdpch.h"
#include "script_vm.h"
#include "script_compiler.h"
#include "kai_stat.h"

#include "nel/misc/log.h"
#include "nel/misc/mem_displayer.h"
#include "nel/misc/string_mapper.h"

#include <gtest/gtest.h>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// NPC-95: the VM copy needs the AIS compiler only for CLibrary::addLib. The
// budget tests never compile old AIS source, so the two referenced compiler
// symbols get minimal definitions here.
namespace AICOMP
{
	CCompiler* CCompiler::_Instance = NULL;

	CCompiler::CCompiler()
	{
	}

	NLMISC::CSmartPtr<AIVM::CByteCode const> CCompiler::compileCode(std::vector<std::string> const&, std::string const&) const
	{
		return NLMISC::CSmartPtr<AIVM::CByteCode const>(NULL);
	}
}

using namespace NLMISC;
using namespace AIVM;

namespace
{
	class CTestContext : public IScriptContext
	{
	public:
		std::map<TStringId, float> Numbers;
		std::map<TStringId, std::string> Strings;
		std::map<TStringId, IScriptContext*> Contexts;

		float number(const char *name)
		{
			std::map<TStringId, float>::const_iterator it = Numbers.find(CStringMapper::map(name));
			return it == Numbers.end() ? 0.f : it->second;
		}

		std::string getContextName() NL_OVERRIDE
		{
			return "dyron_test";
		}

		void interpretCodeOnChildren(CByteCodeEntry const&) NL_OVERRIDE
		{
		}

		float getLogicVar(TStringId varId) NL_OVERRIDE
		{
			std::map<TStringId, float>::const_iterator it = Numbers.find(varId);
			return it == Numbers.end() ? 0.f : it->second;
		}

		void setLogicVar(TStringId varId, float value) NL_OVERRIDE
		{
			Numbers[varId] = value;
		}

		std::string getStrLogicVar(TStringId varId) NL_OVERRIDE
		{
			std::map<TStringId, std::string>::const_iterator it = Strings.find(varId);
			return it == Strings.end() ? std::string() : it->second;
		}

		void setStrLogicVar(TStringId varId, std::string const& value) NL_OVERRIDE
		{
			Strings[varId] = value;
		}

		IScriptContext* getCtxLogicVar(TStringId varId) NL_OVERRIDE
		{
			std::map<TStringId, IScriptContext*>::const_iterator it = Contexts.find(varId);
			return it == Contexts.end() ? NULL : it->second;
		}

		void setCtxLogicVar(TStringId varId, IScriptContext* value) NL_OVERRIDE
		{
			Contexts[varId] = value;
		}

		IScriptContext* findContext(TStringId const) NL_OVERRIDE
		{
			return NULL;
		}

		void setScriptCallBack(TStringId const&, CByteCodeEntry const&) NL_OVERRIDE
		{
		}

		CByteCodeEntry const* getScriptCallBackPtr(TStringId const&) const NL_OVERRIDE
		{
			return NULL;
		}

		void callScriptCallBack(IScriptContext*, TStringId const&, int, std::string const&, std::string const&, CScriptStack*) NL_OVERRIDE
		{
		}

		void callNativeCallBack(IScriptContext*, std::string const& funcName, int, std::string const&,
			std::string const& outParamsSig, CScriptStack* stack) NL_OVERRIDE
		{
			// getMidPos pushes y then x; the two tuple target writes pop x then y.
			if (funcName == "getMidPos" && outParamsSig == "ff" && stack != NULL)
			{
				stack->push(20.f);
				stack->push(10.f);
			}
		}
	};

	class CWarningCapture : public IDisplayer
	{
	public:
		std::vector<std::string> Lines;

		CWarningCapture() : IDisplayer("KAI_VM_BUDGET_TEST")
		{
		}

	protected:
		void doDisplay(const CLog::TDisplayInfo&, const char *message) NL_OVERRIDE
		{
			if (message != NULL)
				Lines.push_back(message);
		}
	};

	size_t stringWord(const std::string &text)
	{
		NLMISC::TStringId id = NLMISC::CStringMapper::map(text);
		size_t word = 0;
		memcpy(&word, &id, sizeof(id));
		return word;
	}

	void emitOp(std::vector<size_t> &code, CScriptVM::EOpcode op)
	{
		code.push_back((size_t)op);
	}

	void emitFloat(std::vector<size_t> &code, float value)
	{
		emitOp(code, CScriptVM::PUSH_ON_STACK);
		code.push_back(AIVM::floatToOpcode(value));
	}

	void emitVarRead(std::vector<size_t> &code, const std::string &name)
	{
		emitOp(code, CScriptVM::PUSH_VAR_VAL);
		code.push_back(stringWord(name));
	}

	void emitVarWrite(std::vector<size_t> &code, const std::string &name)
	{
		emitOp(code, CScriptVM::SET_VAR_VAL);
		code.push_back(stringWord(name));
	}

	void emitNative(std::vector<size_t> &code, const std::string &name, const std::string &inParams, const std::string &outParams)
	{
		emitOp(code, CScriptVM::NATIVE_CALL);
		code.push_back(stringWord(name));
		code.push_back(0);
		code.push_back(stringWord(inParams));
		code.push_back(stringWord(outParams));
	}

	size_t emitJump(std::vector<size_t> &code, CScriptVM::EOpcode op)
	{
		const size_t index = code.size();
		emitOp(code, op);
		code.push_back(0);
		return index;
	}

	void patchJump(std::vector<size_t> &code, size_t jumpIndex, size_t target)
	{
		code[jumpIndex + 1] = target - (jumpIndex + 1);
	}

	void runByteCode(CTestContext &context, const std::vector<size_t> &code, uint32 maxOps)
	{
		KaiScriptMaxOps = maxOps;
		CSmartPtr<CByteCode> byteCode = new CByteCode("budget_test.kai:start_of_state");
		byteCode->_opcodes = code;
		CSmartPtr<CByteCode const> constCode = &(*byteCode);
		CByteCodeEntry entry(constCode, 0);
		CScriptVM::getInstance()->interpretCode(&context, NULL, NULL, entry);
	}

	size_t countBudgetLines(const std::vector<std::string> &lines, std::string &budgetText)
	{
		size_t count = 0;
		for (size_t i = 0; i < lines.size(); ++i)
		{
			if (lines[i].find("KAI script budget") != std::string::npos)
			{
				++count;
				budgetText += lines[i];
			}
		}
		return count;
	}
}

TEST(KaiVmBudget, DefaultBudgetIsNonZero)
{
	// AUDIT-144 OPT-D: a bad handler must not spin the tick unbounded out of
	// the box; the CVar can still be set to 0 for an explicit no-limit run.
	EXPECT_EQ(KaiScriptMaxOps.get(), KaiScriptDefaultMaxOps);
	EXPECT_GT(KaiScriptMaxOps.get(), (uint32)0);
}

TEST(KaiVmBudget, EndlessHandlerStopsAtLimitAndLogsOnce)
{
	KAI_STAT::CKaiStat::resetCounters();
	LogKaiStatsPeriod = 0;

	std::vector<size_t> code;
	const size_t loopStart = code.size();
	emitVarRead(code, "x");
	emitFloat(code, 1.f);
	emitOp(code, CScriptVM::ADD);
	emitVarWrite(code, "x");
	const size_t backJump = emitJump(code, CScriptVM::JUMP);
	patchJump(code, backJump, loopStart);

	CTestContext context;
	NLMISC::createDebug(NULL, false, false);
	CWarningCapture capture;
	NLMISC::WarningLog->addDisplayer(&capture, true);
	KAI_STAT::CKaiStat::countersBegin();
	runByteCode(context, code, 20);
	KAI_STAT::CKaiStat::countersEnd();
	NLMISC::WarningLog->removeDisplayer(&capture);
	KaiScriptMaxOps = KaiScriptDefaultMaxOps;

	EXPECT_FLOAT_EQ(4.f, context.number("x"));
	EXPECT_EQ(1u, KAI_STAT::CKaiStat::scriptBudgetStops());
	EXPECT_EQ(1u, StatKaiScriptBudgetStops.get());

	std::string budgetText;
	EXPECT_EQ(1u, countBudgetLines(capture.Lines, budgetText)) << budgetText;
	EXPECT_NE(std::string::npos, budgetText.find("group 'dyron_test'")) << budgetText;
	EXPECT_NE(std::string::npos, budgetText.find("event 'start_of_state'")) << budgetText;
	EXPECT_NE(std::string::npos, budgetText.find("after 20 ops")) << budgetText;
	EXPECT_NE(std::string::npos, budgetText.find("KaiScriptMaxOps=20")) << budgetText;
}

TEST(KaiVmBudget, LimitZeroRunsAsBefore)
{
	KAI_STAT::CKaiStat::resetCounters();
	LogKaiStatsPeriod = 0;

	std::vector<size_t> code;
	emitFloat(code, 100.f);
	emitVarWrite(code, "x");
	const size_t loopStart = code.size();
	emitVarRead(code, "x");
	emitFloat(code, 0.f);
	emitOp(code, CScriptVM::SUP);
	const size_t exitJump = emitJump(code, CScriptVM::JE);
	emitVarRead(code, "x");
	emitFloat(code, 1.f);
	emitOp(code, CScriptVM::SUB);
	emitVarWrite(code, "x");
	const size_t backJump = emitJump(code, CScriptVM::JUMP);
	patchJump(code, backJump, loopStart);
	const size_t end = code.size();
	patchJump(code, exitJump, end);
	emitOp(code, CScriptVM::EOP);

	CTestContext context;
	NLMISC::createDebug(NULL, false, false);
	CWarningCapture capture;
	NLMISC::WarningLog->addDisplayer(&capture, true);
	KAI_STAT::CKaiStat::countersBegin();
	runByteCode(context, code, 0);
	KAI_STAT::CKaiStat::countersEnd();
	NLMISC::WarningLog->removeDisplayer(&capture);
	KaiScriptMaxOps = KaiScriptDefaultMaxOps;

	EXPECT_FLOAT_EQ(0.f, context.number("x"));
	EXPECT_EQ(0u, KAI_STAT::CKaiStat::scriptBudgetStops());
	EXPECT_EQ(0u, StatKaiScriptBudgetStops.get());
	std::string budgetText;
	EXPECT_EQ(0u, countBudgetLines(capture.Lines, budgetText)) << budgetText;
}

TEST(KaiVmBudget, ConcatAdvancesToNextOpcode)
{
	CTestContext context;
	context.setStrLogicVar(CStringMapper::map("eid"), "1:267");

	// CONCAT used to fall through without advancing index: the same opcode ran
	// again on a one-entry stack and stopped player_target_npc with an underflow.
	std::vector<size_t> code;
	emitOp(code, CScriptVM::PUSH_STRING);
	code.push_back(stringWord("dyron_citizen_urfo:"));
	emitOp(code, CScriptVM::PUSH_STR_VAR_VAL);
	code.push_back(stringWord("eid"));
	emitOp(code, CScriptVM::CONCAT);
	emitOp(code, CScriptVM::SET_STR_VAR_VAL);
	code.push_back(stringWord("key"));
	emitOp(code, CScriptVM::EOP);

	runByteCode(context, code, 0);
	KaiScriptMaxOps = KaiScriptDefaultMaxOps;

	EXPECT_EQ(std::string("dyron_citizen_urfo:1:267"), context.getStrLogicVar(CStringMapper::map("key")));
}

TEST(KaiVmBudget, LimitStopsAfterTupleTargetWrites)
{
	KAI_STAT::CKaiStat::resetCounters();
	LogKaiStatsPeriod = 0;
	CTestContext context;
	context.setLogicVar(CStringMapper::map("a"), -1.f);
	context.setLogicVar(CStringMapper::map("b"), -2.f);

	std::vector<size_t> code;
	emitFloat(code, 1.f);
	emitVarWrite(code, "x");
	emitOp(code, CScriptVM::PUSH_THIS);
	emitNative(code, "getMidPos", "", "ff");
	emitVarWrite(code, "a");
	emitVarWrite(code, "b");
	emitOp(code, CScriptVM::EOP);

	NLMISC::createDebug(NULL, false, false);
	CWarningCapture capture;
	NLMISC::WarningLog->addDisplayer(&capture, true);
	KAI_STAT::CKaiStat::countersBegin();
	// Four instructions cover the code through NATIVE_CALL; the two target
	// writes must still run before the abort takes effect.
	runByteCode(context, code, 4);
	KAI_STAT::CKaiStat::countersEnd();
	NLMISC::WarningLog->removeDisplayer(&capture);
	KaiScriptMaxOps = KaiScriptDefaultMaxOps;

	EXPECT_FLOAT_EQ(1.f, context.number("x"));
	EXPECT_FLOAT_EQ(10.f, context.number("a"));
	EXPECT_FLOAT_EQ(20.f, context.number("b"));
	EXPECT_EQ(1u, KAI_STAT::CKaiStat::scriptBudgetStops());
	EXPECT_EQ(1u, StatKaiScriptBudgetStops.get());
	std::string budgetText;
	EXPECT_EQ(1u, countBudgetLines(capture.Lines, budgetText)) << budgetText;
	EXPECT_NE(std::string::npos, budgetText.find("after 6 ops")) << budgetText;
}

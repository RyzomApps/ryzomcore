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

// NPC-72: semantic pass for the KAI script format v1 (doc/kai_script_format.md
// section 5). Resolves handlers, functions, natives and verbs against the
// existing tables, checks arity, overloads and types, variables, lists,
// return rules, loops and the npc properties; annotations are written into
// the syntax tree in place.
// NPC-111: the pass also collects load warnings (unused variable, unused fn,
// statement after return, unused const or param, local never read). Warnings
// are reported only for files without errors and never fail the load.

#include "stdpch.h"
#include "kai_emote.h"
#include "kai_script.h"
#include "kai_schedule.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <utility>
#include <string>
#include <vector>

using namespace std;
using namespace NLMISC;

namespace
{
	using namespace KAI_SCRIPT;

	// ----------------------------------------------------------------------
	// Native signature table
	// ----------------------------------------------------------------------
	// Copy of the REGISTER_NATIVE_FUNC lines of nf_static.cpp,
	// nf_state_instance.cpp, nf_grp.cpp, nf_grp_npc.cpp and nf_kai.cpp
	// (230 signatures, 184 names, doc section 6.5). Regenerate with the
	// command in doc section 9 when a native is added or removed.
	// Generated from the REGISTER_NATIVE_FUNC lines in nf_static.cpp,
	// nf_state_instance.cpp, nf_grp.cpp, nf_grp_npc.cpp and nf_kai.cpp.
	static const char *const KaiNativeSignatureNames[] = {
		"abs_f_f",
		"acos_f_f",
		"addBotChat_s_",
		"addHP_f_",
		"addHpDownTrigger_ff_",
		"addHpDownTrigger_fs_",
		"addHpUpTrigger_ff_",
		"addHpUpTrigger_fs_",
		"addNamedEntityListener_ssf_",
		"addNamedEntityListener_sss_",
		"addPersistentProfileParameter_s_",
		"addPersistentProfileParameter_sf_",
		"addPersistentProfileParameter_ss_",
		"addProfileParameter_s_",
		"addProfileParameter_sf_",
		"addProfileParameter_ss_",
		"aiActionSelf_s_",
		"aiAction_s_",
		"asin_f_f",
		"atan_f_f",
		"break__",
		"ceil_f_f",
		"clamp_fff_f",
		"clearAggroList__",
		"clearAggroList_f_",
		"clearBotChat__",
		"clearPlayerController_s_",
		"clearUrl__",
		"context__c",
		"copyDynEnergy_sff_",
		"cos_f_f",
		"cosh_f_f",
		"createNamedEntity_s_",
		"dataGetVar_s_f",
		"dataGetVar_s_s",
		"dataSave__",
		"dataSetVar_sf_",
		"dataSetVar_ss_",
		"debug_f_",
		"debug_s_",
		"delHpDownTrigger_ff_",
		"delHpDownTrigger_fs_",
		"delHpUpTrigger_ff_",
		"delHpUpTrigger_fs_",
		"delNamedEntityListener_ssf_",
		"delNamedEntityListener_sss_",
		"delNelVar_sf_",
		"delNelVar_ss_",
		"despawnBotByAlias_s_",
		"despawnManager_s_",
		"despawn_f_",
		"destroyNamedEntity_s_",
		"downScaleHP_f_",
		"emote_css_",
		"emote_s_",
		"emote_ss_",
		"exp_f_f",
		"facing_cscs_",
		"facing_f_",
		"floor_f_f",
		"followPlayer_sf_",
		"getAggroListElement_ff_s",
		"getAggroListSize_f_f",
		"getBotEid_f_s",
		"getBotIndexByName_s_f",
		"getBotIndex_s_f",
		"getCurrentPlayerAggroListTarget_f_s",
		"getCurrentPlayerEid__s",
		"getCurrentSpeakerEid__s",
		"getEventParam_f_f",
		"getEventParam_f_s",
		"getGroupTemplateWithFlags_ss_s",
		"getGroupTemplateWithFlags_sss_s",
		"getMidPos__ff",
		"getName_c_s",
		"getNamedEntityProp_ss_s",
		"getNearestZoneWithFlagsStrict_ffss_s",
		"getNearestZoneWithFlagsStrict_ffsss_s",
		"getNearestZoneWithFlags_ffss_s",
		"getNearestZoneWithFlags_ffsss_s",
		"getNeighbourZoneWithFlags_sss_s",
		"getNeighbourZoneWithFlags_ssss_s",
		"getNelVar_s_f",
		"getNelVar_s_s",
		"getPlayerDistance_fs_f",
		"getPlayerStat_ss_f",
		"getRandomPlayerAggroListTarget_f_s",
		"getRyzomDateStr__s",
		"getRyzomDate__s",
		"getServerTimeStr__s",
		"getServerTime__s",
		"getStateName__s",
		"getZoneWithFlags_sss_s",
		"getZoneWithFlags_ssss_s",
		"giveMissionItems_ssc_",
		"giveReward_ssssc_",
		"ignoreOffensiveActions_f_",
		"import_s_",
		"info_f_",
		"info_s_",
		"isAlived__f",
		"isBotAlived_f_f",
		"isGroupAlived__f",
		"isPlayerAlived_s_f",
		"kaiActivity__s",
		"kaiChance_f_f",
		"kaiDayType__s",
		"kaiIsBackstage__f",
		"kaiIsInGap__f",
		"kaiIsInterrupted__f",
		"kaiIsOnPatrol__f",
		"kaiPlayerTone__f",
		"kaiRandom_ff_f",
		"kaiRole__s",
		"kaiRoll_ff_f",
		"kaiSeason__f",
		"kaiSlotRemaining__f",
		"loadFile_s_",
		"maxHitRange_f_",
		"max_ff_f",
		"md5sum_s_s",
		"min_ff_f",
		"moveToZone_ss_",
		"newNpcChildGroupMl_sssf_",
		"newNpcChildGroupMl_sssf_c",
		"newNpcChildGroupMl_sssff_",
		"newNpcChildGroupMl_sssff_c",
		"newNpcChildGroupPosMl_ssfff_",
		"newNpcChildGroupPosMl_ssfff_c",
		"newNpcChildGroupPosMl_ssffff_",
		"newNpcChildGroupPosMl_ssffff_c",
		"newNpcChildGroupPos_ssff_",
		"newNpcChildGroupPos_ssff_c",
		"newNpcChildGroupPos_ssfff_",
		"newNpcChildGroupPos_ssfff_c",
		"newNpcChildGroup_sss_",
		"newNpcChildGroup_sss_c",
		"newNpcChildGroup_sssf_",
		"newNpcChildGroup_sssf_c",
		"npcSay_css_",
		"npcSay_ss_",
		"phraseBegin__",
		"phraseEndEmoteMsg_fs_",
		"phraseEndNpcMsg_fss_",
		"phraseEndSystemMsg_fss_",
		"phrasePushString_ss_",
		"phrasePushValue_sf_",
		"postNextState_s_",
		"pow_ff_f",
		"queryEgs_sscfs_",
		"queryEgs_ssscfs_",
		"receiveMissionItems_ssc_",
		"removePersistentProfileParameter_s_",
		"removeProfileParameter_s_",
		"rename_s_",
		"rndm_ff_f",
		"round_f_f",
		"scaleHP_f_",
		"setActivity_s_",
		"setAggroListTarget_fs_",
		"setAggro_ff_",
		"setAttackable_f_",
		"setAutoSpawn_f_",
		"setBotAttackable_f_",
		"setBotHPScaleByAlias_fs_",
		"setCanAggro_f_",
		"setClientSheet_s_",
		"setConditionSuccess_f_",
		"setDespawnTime_f_",
		"setDynEnergy_sff_",
		"setEvent_f_",
		"setFactionAttackableAbove_sff_",
		"setFactionAttackableBelow_sff_",
		"setFactionProp_ss_",
		"setGlobalNelVar_sf_",
		"setGlobalNelVar_ss_",
		"setGroupAggroListTarget_s_",
		"setHPLevel_f_",
		"setHPScale_f_",
		"setHealer_f_",
		"setManagerAggroListTarget_ss_",
		"setMaxHP_ff_",
		"setMode_s_",
		"setNamedEntityPropCb_sss_",
		"setNamedEntityProp_sss_",
		"setNelVar_sf_",
		"setNelVar_ss_",
		"setPlayerAttackable_f_",
		"setPlayerController_ss_",
		"setRespawnTime_f_",
		"setSheet_s_",
		"setSimplePhrase_ss_",
		"setSimplePhrase_sss_",
		"setTimer_ff_",
		"setUrl_ss_",
		"setZoneState_sf_",
		"sin_f_f",
		"sinh_f_f",
		"sitDown__",
		"spawnManager_s_",
		"spawn__",
		"sqrt_f_f",
		"standUp__",
		"startMoving_fff_",
		"startWander_f_",
		"stopMoving__",
		"strlen_s_f",
		"strtof_s_f",
		"strtof_s_ff",
		"strtof_s_fff",
		"substr_sff_s",
		"summonPlayer_fs_",
		"talkTo_sc_",
		"tan_f_f",
		"tanh_f_f",
		"teleportNear_fffc_",
		"teleportPlayer_sffff_",
		"timerAdd_ff_",
		"timerDisable_f_",
		"timerIsEnabled_f_f",
		"timerIsSuspended_f_f",
		"timerResume_f_",
		"timerSetRyzomDaytime_fff_",
		"timerSuspend_f_",
		"upScaleHP_f_",
		"vpx_s_",
		"waitInZone_s_",
		"wander__",
		"warning_f_",
		"warning_s_"
	};

	struct SNativeSignature
	{
		string Name;
		string In;
		string Out;
		string Full;
	};

	struct SNativeTable
	{
		vector<SNativeSignature> Sigs;
		map<string, vector<const SNativeSignature *> > ByName;

		SNativeTable()
		{
			Sigs.reserve(sizeof(KaiNativeSignatureNames) / sizeof(KaiNativeSignatureNames[0]));
			for (size_t i = 0; i < sizeof(KaiNativeSignatureNames) / sizeof(KaiNativeSignatureNames[0]); ++i)
			{
				const string full(KaiNativeSignatureNames[i]);
				const size_t pos2 = full.rfind('_');
				if (pos2 == string::npos || pos2 == 0)
					continue;
				const size_t pos1 = full.rfind('_', pos2 - 1);
				if (pos1 == string::npos || pos1 == 0)
					continue;
				SNativeSignature sig;
				sig.Name = full.substr(0, pos1);
				sig.In = full.substr(pos1 + 1, pos2 - pos1 - 1);
				sig.Out = full.substr(pos2 + 1);
				sig.Full = full;
				Sigs.push_back(sig);
			}
			for (size_t i = 0; i < Sigs.size(); ++i)
				ByName[Sigs[i].Name].push_back(&Sigs[i]);
		}
	};

	const SNativeTable &nativeTable()
	{
		static SNativeTable table;
		return table;
	}

	bool isKnownEvent(const string &name)
	{
		static const char *const eventNames[] = {
			"punctual_state_timeout", "start_of_state", "end_of_state", "state_timeout",
			"timer_t0_triggered", "timer_t1_triggered", "timer_t2_triggered", "timer_t3_triggered",
			"user_event_0", "user_event_1", "user_event_2", "user_event_3", "user_event_4",
			"user_event_5", "user_event_6", "user_event_7", "user_event_8", "user_event_9",
			"escort_away", "escort_back",
			"variable_changed", "variable_v0_changed", "variable_v1_changed", "variable_v2_changed",
			"variable_v3_changed",
			"player_target_npc", "player_follow_npc", "bot_begin_fight", "bot_target_killed",
			"group_under_attack", "group_attack_end", "group_despawned", "group_spawned", "egs_up",
			"player_arrived_trigger_zone", "player_left_trigger_zone"
		};
		static const set<string> names(eventNames, eventNames + sizeof(eventNames) / sizeof(eventNames[0]));
		return names.find(name) != names.end();
	}

	EValueType typeFromSignatureChar(char c)
	{
		switch (c)
		{
		case 'f': return EValueType::Num;
		case 's': return EValueType::Str;
		case 'c': return EValueType::Ctx;
		default: return EValueType::Unknown;
		}
	}

	const char *typeName(EValueType type)
	{
		switch (type)
		{
		case EValueType::Num: return "num";
		case EValueType::Str: return "str";
		case EValueType::Ctx: return "ctx";
		case EValueType::Void: return "none";
		default: return "unknown";
		}
	}

	bool hasUpper(const string &text)
	{
		for (size_t i = 0; i < text.size(); ++i)
		{
			if (text[i] >= 'A' && text[i] <= 'Z')
				return true;
		}
		return false;
	}

	string typesText(const vector<EValueType> &types)
	{
		string result;
		for (size_t i = 0; i < types.size(); ++i)
		{
			if (i != 0)
				result += ", ";
			result += typeName(types[i]);
		}
		return result;
	}

	string numberText(size_t value)
	{
		return std::to_string((unsigned long long)value);
	}

	bool isPredeclaredName(const string &name)
	{
		return name == "this" || name == "parent" || name == "caller";
	}

	// ----------------------------------------------------------------------
	// Analyzer
	// ----------------------------------------------------------------------

	struct SListBinding
	{
		string Name;
		EValueType ElementType;
		vector<SExpr> Elements;
		SPosition Pos;
	};

	struct SLocalBinding
	{
		string Name;
		EValueType Type;
		SPosition Pos;
		string Storage; // compiler variable slot, __kai_l_<n>
		bool Read;      // NPC-111: read at least once (value, context, compound)

		SLocalBinding() : Type(EValueType::Unknown), Read(false) {}
	};

	struct SFnInfo
	{
		SFunction *Fn;
		string Name;
		vector<EValueType> ParamTypes;
		vector<bool> ParamHasCallSite;
		vector<bool> ParamRead; // NPC-111: referenced at least once in the body
		EValueType ReturnType;
		bool SawValueReturn;
		bool SawBareReturn;
		bool MixReported;
		vector<SPosition> GuardPositions;
		bool Analyzed;
		bool Analyzing;
		bool IsDuplicate;
		bool Called; // NPC-111: reached by at least one call site

		SFnInfo() : Fn(0), ReturnType(EValueType::Unknown), SawValueReturn(false),
			SawBareReturn(false), MixReported(false), Analyzed(false), Analyzing(false),
			IsDuplicate(false), Called(false) {}
	};

	struct SContext
	{
		SFnInfo *Function;
		vector<map<string, SListBinding> > Scopes;
		vector<map<string, SLocalBinding> > Locals;
		int LoopDepth;
		bool InBehaviour;
		bool InBehaviourLeave;

		SContext() : Function(0), LoopDepth(0), InBehaviour(false), InBehaviourLeave(false) {}
	};

	struct SCallResult
	{
		EValueType Type;
		vector<EValueType> OutTypes;
		string Signature;
		bool Resolved;

		SCallResult() : Type(EValueType::Unknown), Resolved(false) {}
	};

	class CAnalyzer
	{
	public:
		CAnalyzer(SScriptFile &file, vector<SDiagnostic> &diagnostics)
			: _File(file), _Diagnostics(diagnostics), _ErrorCount(0), _LocalCount(0)
		{
		}

		bool run()
		{
			collectConsts();
			collectSaveds();
			collectParams();
			collectFunctions();
			checkNpc();
			checkRoutine();
			checkBehaviours();
			analyzeHandlers();
			analyzeBehaviours();

			for (size_t i = 0; i < _Functions.size(); ++i)
			{
				if (!_Functions[i].Analyzed)
					analyzeFunctionBody(_Functions[i]);
			}
			for (size_t i = 0; i < _Functions.size(); ++i)
			{
				SFnInfo &fn = _Functions[i];
				if (fn.IsDuplicate)
					continue;
				for (size_t p = 0; p < fn.Fn->Params.size(); ++p)
				{
					if (!fn.ParamHasCallSite[p])
						error(fn.Fn->Params[p].Pos, "parameter '" + fn.Fn->Params[p].Name
							+ "' of function '" + fn.Name + "' has no call site");
				}
			}
			_File.VariableTypes = _Variables;
			if (_ErrorCount == 0)
				reportWarnings();
			return _ErrorCount == 0;
		}

	private:
		SScriptFile &_File;
		vector<SDiagnostic> &_Diagnostics;
		int _ErrorCount;
		size_t _LocalCount;
		map<string, EValueType> _Variables;
		map<string, EValueType> _Consts;
		map<string, EValueType> _SavedTypes;
		map<string, EValueType> _ParamTypes;
		map<string, double> _ConstNumbers;
		vector<SFnInfo> _Functions;
		map<string, size_t> _FunctionIndex;
		map<string, size_t> _BehaviourIndex;
		// NPC-111 warning collection: names read in expressions, the first
		// assignment of every global variable, locals never read and the
		// first statement after a return.
		set<string> _ReadNames;
		map<string, SPosition> _VarFirstWrite;
		vector<pair<string, SPosition> > _UnreadLocals;
		vector<SPosition> _DeadCode;

		void error(const SPosition &pos, const string &message)
		{
			_Diagnostics.push_back(SDiagnostic(_File.SourceName, pos.Line, pos.Column, message));
			++_ErrorCount;
		}

		void warning(const SPosition &pos, const string &message)
		{
			_Diagnostics.push_back(SDiagnostic(_File.SourceName, pos.Line, pos.Column, message, true));
		}

		// NPC-111: warnings for a file that passed the error checks. The load
		// keeps running with them; they name the declaration or the first
		// assignment so the author can find the line.
		void reportWarnings()
		{
			for (size_t i = 0; i < _File.Consts.size(); ++i)
			{
				const SConstDecl &decl = _File.Consts[i];
				if (_ReadNames.find(decl.Name) == _ReadNames.end())
					warning(decl.Pos, "const '" + decl.Name + "' is never used");
			}
			// NPC-109: a saved variable no handler reads only occupies a slot of
			// the persistent stream of the group: nothing ever asks for its value
			// back, not even after a restart.
			for (size_t i = 0; i < _File.Saveds.size(); ++i)
			{
				const SSavedDecl &decl = _File.Saveds[i];
				if (_SavedTypes.find(decl.Name) == _SavedTypes.end())
					continue; // rejected by an error above
				if (_ReadNames.find(decl.Name) == _ReadNames.end())
					warning(decl.Pos, "saved variable '" + decl.Name + "' is never used");
			}
			if (_File.HasNpc)
			{
				for (size_t i = 0; i < _File.Npc.Params.size(); ++i)
				{
					const SNpcParam &param = _File.Npc.Params[i];
					if (_ReadNames.find(param.Name) == _ReadNames.end())
						warning(param.NamePos, "param '" + param.Name + "' is never used");
				}
			}
			for (size_t i = 0; i < _Functions.size(); ++i)
			{
				const SFnInfo &fn = _Functions[i];
				if (fn.IsDuplicate)
					continue;
				if (!fn.Called)
					warning(fn.Fn->NamePos, "function '" + fn.Name + "' is never called");
				for (size_t p = 0; p < fn.Fn->Params.size(); ++p)
				{
					if (p >= fn.ParamRead.size() || !fn.ParamRead[p])
						warning(fn.Fn->Params[p].Pos, "parameter '" + fn.Fn->Params[p].Name
							+ "' of function '" + fn.Name + "' is never used");
				}
			}
			for (map<string, SPosition>::const_iterator it = _VarFirstWrite.begin(); it != _VarFirstWrite.end(); ++it)
			{
				// NPC-109: saved variables get the more specific warning above;
				// one name must not warn twice.
				if (_SavedTypes.find(it->first) != _SavedTypes.end())
					continue;
				if (_ReadNames.find(it->first) == _ReadNames.end())
					warning(it->second, "variable '" + it->first + "' is assigned but never read");
			}
			for (size_t i = 0; i < _UnreadLocals.size(); ++i)
				warning(_UnreadLocals[i].second, "local variable '" + _UnreadLocals[i].first + "' is never read");
			for (size_t i = 0; i < _DeadCode.size(); ++i)
				warning(_DeadCode[i], "statement after 'return' is never reached");
		}

		// ------------------------------------------------------------------
		// Declarations
		// ------------------------------------------------------------------

		void collectExprCalls(const SExpr &expr, vector<const SExpr *> &out) const
		{
			if (expr.Kind == EExprKind::Call)
				out.push_back(&expr);
			for (size_t i = 0; i < expr.Operands.size(); ++i)
				collectExprCalls(expr.Operands[i], out);
		}

		void collectStmtCalls(const SStmt &stmt, vector<const SExpr *> &out) const
		{
			collectExprCalls(stmt.Value, out);
			for (size_t i = 0; i < stmt.Body.size(); ++i)
				collectStmtCalls(stmt.Body[i], out);
			for (size_t i = 0; i < stmt.Else.size(); ++i)
				collectStmtCalls(stmt.Else[i], out);
		}

		// File-level constants (NPC-107): the parser guarantees unique names
		// and literal values; register the type and reject reserved names.
		void collectConsts()
		{
			const SNativeTable &table = nativeTable();
			for (size_t i = 0; i < _File.Consts.size(); ++i)
			{
				const SConstDecl &decl = _File.Consts[i];
				if (isPredeclaredName(decl.Name))
					error(decl.Pos, "const name '" + decl.Name + "' conflicts with predeclared identifier '" + decl.Name + "'");
				if (table.ByName.find(decl.Name) != table.ByName.end())
					error(decl.Pos, "const name '" + decl.Name + "' conflicts with native '" + decl.Name + "'");
				_Consts[decl.Name] = decl.Value.Type;
				if (decl.Value.Type == EValueType::Num)
					_ConstNumbers[decl.Name] = decl.Value.Number;
			}
		}

		// File-level saved variables (NPC-109): `saved name = <constant>`. The
		// name becomes an ordinary group variable (the handlers read and write
		// it like any other variable, typed by the declaration); the runtime
		// keeps its value in the persistent stream of the group
		// (KAI_SCRIPT::savedVarKey) and loads it again when the group is bound.
		// KaiMaxSavedVars caps how many one script may declare.
		void collectSaveds()
		{
			const SNativeTable &table = nativeTable();
			const size_t cap = (size_t)KaiMaxSavedVars.get();
			for (size_t i = 0; i < _File.Saveds.size(); ++i)
			{
				SSavedDecl &decl = _File.Saveds[i];
				if (isPredeclaredName(decl.Name))
				{
					error(decl.Pos, "saved name '" + decl.Name + "' conflicts with predeclared identifier '" + decl.Name + "'");
					continue;
				}
				if (table.ByName.find(decl.Name) != table.ByName.end())
				{
					error(decl.Pos, "saved name '" + decl.Name + "' conflicts with native '" + decl.Name + "'");
					continue;
				}
				if (_Consts.find(decl.Name) != _Consts.end())
				{
					error(decl.Pos, "saved name '" + decl.Name + "' conflicts with const '" + decl.Name + "'");
					continue;
				}
				if (_SavedTypes.size() >= cap)
				{
					error(decl.Pos, "saved variable '" + decl.Name + "' exceeds the cap of " + numberText(cap)
						+ " saved variables per NPC (KaiMaxSavedVars)");
					continue;
				}
				EValueType type = EValueType::Unknown;
				double number = 0;
				string text;
				if (!savedSeedValue(decl.Value, type, number, text))
				{
					error(decl.Pos, "saved variable '" + decl.Name + "' needs a constant initializer: a number, "
						"duration, string, boolean or a const name");
					continue;
				}
				decl.Type = type;
				decl.Number = number;
				decl.Text = text;
				_SavedTypes[decl.Name] = type;
				_Variables[decl.Name] = type;
				// A const whose value seeds a saved variable is used (NPC-109):
				// its declaration must not draw the "never used" warning.
				if (decl.Value.Kind == EExprKind::Identifier)
					_ReadNames.insert(decl.Value.Text);
			}
		}

		// Seed value of one saved variable (NPC-109): a constant the runtime can
		// write without running code, so a number, duration, boolean or string
		// literal, a signed literal, or the name of a const (whose value the
		// parser already guarantees to be a literal, NPC-107). Anything else,
		// including a call or a list, is rejected.
		bool savedSeedValue(const SExpr &expr, EValueType &type, double &number, string &text) const
		{
			switch (expr.Kind)
			{
			case EExprKind::Number:
			case EExprKind::Duration:
			case EExprKind::Boolean:
				type = EValueType::Num;
				number = expr.Number;
				return true;
			case EExprKind::String:
				type = EValueType::Str;
				text = expr.Text;
				return true;
			case EExprKind::Unary:
			{
				if (expr.Text != "-" && expr.Text != "+")
					return false;
				double inner = 0;
				string unused;
				EValueType innerType = EValueType::Unknown;
				if (expr.Operands.empty() || !savedSeedValue(expr.Operands[0], innerType, inner, unused)
					|| innerType != EValueType::Num)
					return false;
				type = EValueType::Num;
				number = expr.Text == "-" ? -inner : inner;
				return true;
			}
			case EExprKind::Identifier:
				for (size_t c = 0; c < _File.Consts.size(); ++c)
				{
					const SExpr &value = _File.Consts[c].Value;
					if (_File.Consts[c].Name != expr.Text)
						continue;
					if (value.Kind == EExprKind::String)
					{
						type = EValueType::Str;
						text = value.Text;
					}
					else
					{
						type = EValueType::Num;
						number = value.Number;
					}
					return true;
				}
				return false;
			default:
				return false;
			}
		}

		// Script parameters (NPC-108): `param name = <literal>` in the npc
		// block. They are read like group variables of a fixed type and
		// cannot be assigned; the parser guarantees unique names and literal
		// values.
		void collectParams()
		{
			if (!_File.HasNpc)
				return;
			const SNativeTable &table = nativeTable();
			for (size_t i = 0; i < _File.Npc.Params.size(); ++i)
			{
				const SNpcParam &param = _File.Npc.Params[i];
				if (isPredeclaredName(param.Name))
					error(param.NamePos, "param name '" + param.Name + "' conflicts with predeclared identifier '" + param.Name + "'");
				else if (table.ByName.find(param.Name) != table.ByName.end())
					error(param.NamePos, "param name '" + param.Name + "' conflicts with native '" + param.Name + "'");
				else if (_Consts.find(param.Name) != _Consts.end())
					error(param.NamePos, "param name '" + param.Name + "' conflicts with const '" + param.Name + "'");
				else if (_SavedTypes.find(param.Name) != _SavedTypes.end())
					error(param.NamePos, "param name '" + param.Name + "' conflicts with saved variable '" + param.Name + "'");
				_ParamTypes[param.Name] = param.Value.Type;
				_Variables[param.Name] = param.Value.Type;
			}
		}

		void collectFunctions()
		{
			for (size_t i = 0; i < _File.Functions.size(); ++i)
			{
				SFnInfo info;
				info.Fn = &_File.Functions[i];
				info.Name = info.Fn->Name;
				info.ParamTypes.assign(info.Fn->Params.size(), EValueType::Unknown);
				info.ParamHasCallSite.assign(info.Fn->Params.size(), false);
				info.ParamRead.assign(info.Fn->Params.size(), false);
				_Functions.push_back(info);
			}

			const SNativeTable &table = nativeTable();
			for (size_t i = 0; i < _Functions.size(); ++i)
			{
				SFnInfo &fn = _Functions[i];
				map<string, size_t>::const_iterator found = _FunctionIndex.find(fn.Name);
				if (found == _FunctionIndex.end())
					_FunctionIndex[fn.Name] = i;
				else
				{
					fn.IsDuplicate = true;
					error(fn.Fn->NamePos, "duplicate function '" + fn.Name + "'");
				}
				if (table.ByName.find(fn.Name) != table.ByName.end())
					error(fn.Fn->NamePos, "function '" + fn.Name + "' conflicts with native '" + fn.Name + "'");
				if (isPredeclaredName(fn.Name))
					error(fn.Fn->NamePos, "function '" + fn.Name + "' conflicts with predeclared identifier '" + fn.Name + "'");
				if (_Consts.find(fn.Name) != _Consts.end())
					error(fn.Fn->NamePos, "function '" + fn.Name + "' conflicts with const '" + fn.Name + "'");
				if (_ParamTypes.find(fn.Name) != _ParamTypes.end())
					error(fn.Fn->NamePos, "function '" + fn.Name + "' conflicts with param '" + fn.Name + "'");
				if (_SavedTypes.find(fn.Name) != _SavedTypes.end())
					error(fn.Fn->NamePos, "function '" + fn.Name + "' conflicts with saved variable '" + fn.Name + "'");

				set<string> seenParams;
				for (size_t p = 0; p < fn.Fn->Params.size(); ++p)
				{
					const SParam &param = fn.Fn->Params[p];
					if (seenParams.find(param.Name) != seenParams.end())
						error(param.Pos, "duplicate parameter '" + param.Name + "'");
					seenParams.insert(param.Name);
					if (isPredeclaredName(param.Name))
						error(param.Pos, "parameter '" + param.Name + "' conflicts with predeclared identifier '" + param.Name + "'");
					if (_Consts.find(param.Name) != _Consts.end())
						error(param.Pos, "parameter '" + param.Name + "' conflicts with const '" + param.Name + "'");
					if (_ParamTypes.find(param.Name) != _ParamTypes.end())
						error(param.Pos, "parameter '" + param.Name + "' conflicts with param '" + param.Name + "'");
				}
			}

			vector<int> color(_Functions.size(), 0);
			for (size_t i = 0; i < _Functions.size(); ++i)
			{
				if (color[i] == 0)
					dfsFunction(i, color);
			}
		}

		void dfsFunction(size_t index, vector<int> &color)
		{
			color[index] = 1;
			const SFnInfo &fn = _Functions[index];
			vector<const SExpr *> calls;
			for (size_t i = 0; i < fn.Fn->Body.size(); ++i)
				collectStmtCalls(fn.Fn->Body[i], calls);
			for (size_t i = 0; i < calls.size(); ++i)
			{
				const SExpr &call = *calls[i];
				map<string, size_t>::const_iterator found = _FunctionIndex.find(call.Text);
				if (found == _FunctionIndex.end())
					continue;
				const size_t target = found->second;
				if (color[target] == 1)
					error(call.Pos, "recursive call to '" + call.Text + "'");
				else if (color[target] == 0)
					dfsFunction(target, color);
			}
			color[index] = 2;
		}

		void checkNpc()
		{
			if (!_File.HasNpc)
				return;
			set<string> seen;
			string role = "npc";
			bool hasPost = false;
			bool hasOffDuty = false;
			bool hasSwim = false;
			for (size_t i = 0; i < _File.Npc.Properties.size(); ++i)
			{
				const SNpcProperty &prop = _File.Npc.Properties[i];
				if (seen.find(prop.Name) != seen.end())
					error(prop.Pos, "duplicate property '" + prop.Name + "'");
				seen.insert(prop.Name);
				if (prop.Name == "role")
					role = prop.Value;
				if (prop.Name == "post")
					hasPost = true;
				if (prop.Name == "offduty")
					hasOffDuty = true;
				if (prop.Name == "swim")
					hasSwim = true;
			}
			if ((role == "giver" || role == "trainer") && !hasPost)
				error(_File.Npc.Pos, "role '" + role + "' requires a 'post' property");
			// NPC-186: an off-duty look sheet is a guard outfit property.
			// NPC-244: the guard chief is a giver (role giver) and wears it too.
			if (hasOffDuty && role != "guard" && role != "giver")
				error(_File.Npc.Pos, "'offduty' requires role 'guard' or 'giver'");
			if (hasSwim && role != "npc")
				error(_File.Npc.Pos, "'swim' requires role 'npc'");
		}

		void checkBehaviours()
		{
			for (size_t i = 0; i < _File.Behaviours.size(); ++i)
			{
				const SBehaviour &behaviour = _File.Behaviours[i];
				if (isPredeclaredName(behaviour.Name))
					error(behaviour.NamePos, "behaviour name '" + behaviour.Name + "' conflicts with predeclared identifier '" + behaviour.Name + "'");
				if (_BehaviourIndex.find(behaviour.Name) == _BehaviourIndex.end())
					_BehaviourIndex[behaviour.Name] = i;
				else
					error(behaviour.NamePos, "duplicate behaviour '" + behaviour.Name + "'");
			}
		}

		void checkRoutine()
		{
			if (!_File.HasRoutine)
				return;
			for (size_t i = 0; i < _File.Routine.Rows.size(); ++i)
			{
				const SRoutineRow &row = _File.Routine.Rows[i];
				if (row.HasWeight && (row.Weight < 1.0 || row.Weight > 255.0))
					error(row.WeightPos, "weight must be 1..255");
				if (row.HasVariant && (row.Variant < 0.0 || row.Variant > 255.0))
					error(row.VariantPos, "variant must be 0..255");
				if (row.HasP && (row.P < 0.0 || row.P > 1.0))
					error(row.PPos, "p must be 0..1");
				if (row.HasJog && (row.Jog < 0.0 || row.Jog > 1.0))
					error(row.JogPos, "jog must be 0..1");
				if (row.Waypoint != "-" && row.Waypoint.size() > 64)
					error(row.Pos, "waypoint name exceeds 64 characters");
				if (row.Zone != "-" && row.Zone.size() > 64)
					error(row.Pos, "zone name exceeds 64 characters");
				if (!row.IfFlag.empty() && !KAI_SCHEDULE::validFlagName(row.IfFlag))
					error(row.IfPos, "invalid flag name '" + row.IfFlag + "' ([A-Za-z0-9_.-], max 64 chars, no ':')");
				if (!row.UnlessFlag.empty() && !KAI_SCHEDULE::validFlagName(row.UnlessFlag))
					error(row.UnlessPos, "invalid flag name '" + row.UnlessFlag + "' ([A-Za-z0-9_.-], max 64 chars, no ':')");
			}
		}

		// ------------------------------------------------------------------
		// Scopes and names
		// ------------------------------------------------------------------

		void pushScope(SContext &ctx)
		{
			ctx.Scopes.push_back(map<string, SListBinding>());
			ctx.Locals.push_back(map<string, SLocalBinding>());
		}

		void popScope(SContext &ctx)
		{
			if (!ctx.Scopes.empty())
				ctx.Scopes.pop_back();
			if (!ctx.Locals.empty())
			{
				// NPC-111: a local whose scope ended without a read is never read.
				const map<string, SLocalBinding> &scope = ctx.Locals.back();
				for (map<string, SLocalBinding>::const_iterator it = scope.begin(); it != scope.end(); ++it)
				{
					if (!it->second.Read)
						_UnreadLocals.push_back(make_pair(it->second.Name, it->second.Pos));
				}
				ctx.Locals.pop_back();
			}
		}

		const SListBinding *findList(const SContext &ctx, const string &name) const
		{
			for (size_t i = ctx.Scopes.size(); i > 0; --i)
			{
				const map<string, SListBinding> &scope = ctx.Scopes[i - 1];
				map<string, SListBinding>::const_iterator found = scope.find(name);
				if (found != scope.end())
					return &found->second;
			}
			return 0;
		}

		SLocalBinding *findLocal(SContext &ctx, const string &name) const
		{
			for (size_t i = ctx.Locals.size(); i > 0; --i)
			{
				map<string, SLocalBinding> &scope = ctx.Locals[i - 1];
				map<string, SLocalBinding>::iterator found = scope.find(name);
				if (found != scope.end())
					return &found->second;
			}
			return 0;
		}

		const SLocalBinding *findLocal(const SContext &ctx, const string &name) const
		{
			for (size_t i = ctx.Locals.size(); i > 0; --i)
			{
				const map<string, SLocalBinding> &scope = ctx.Locals[i - 1];
				map<string, SLocalBinding>::const_iterator found = scope.find(name);
				if (found != scope.end())
					return &found->second;
			}
			return 0;
		}

		int findParam(const SFnInfo *fn, const string &name) const
		{
			if (!fn)
				return -1;
			for (size_t i = 0; i < fn->Fn->Params.size(); ++i)
			{
				if (fn->Fn->Params[i].Name == name)
					return (int)i;
			}
			return -1;
		}

		// NPC-111: a param counts as used when the body reads it; assigning
		// to it alone does not.
		void markParamRead(const SContext &ctx, int param)
		{
			if (ctx.Function && param >= 0 && param < (int)ctx.Function->ParamRead.size())
				ctx.Function->ParamRead[param] = true;
		}

		// Non-mutating type guess for overload hints (rule 4).
		EValueType probeType(const SExpr &expr, const SContext &ctx) const
		{
			switch (expr.Kind)
			{
			case EExprKind::Number:
			case EExprKind::Duration:
			case EExprKind::Boolean:
				return EValueType::Num;
			case EExprKind::String:
				return EValueType::Str;
			case EExprKind::Identifier:
			{
				if (isPredeclaredName(expr.Text))
					return EValueType::Ctx;
				const SLocalBinding *local = findLocal(ctx, expr.Text);
				if (local)
					return local->Type;
				const int param = findParam(ctx.Function, expr.Text);
				if (param >= 0)
					return ctx.Function->ParamTypes[param];
				map<string, EValueType>::const_iterator found = _Variables.find(expr.Text);
				if (found != _Variables.end())
					return found->second;
				map<string, EValueType>::const_iterator constant = _Consts.find(expr.Text);
				if (constant != _Consts.end())
					return constant->second;
				return EValueType::Unknown;
			}
			case EExprKind::Index:
			{
				if (!expr.Operands.empty() && expr.Operands[0].Kind == EExprKind::Identifier)
				{
					const SListBinding *list = findList(ctx, expr.Operands[0].Text);
					if (list)
						return list->ElementType;
				}
				return EValueType::Unknown;
			}
			case EExprKind::Unary:
				return EValueType::Num;
			case EExprKind::Binary:
			{
				if (expr.Text == "and" || expr.Text == "or")
					return EValueType::Num;
				if (expr.Text == "+")
				{
					EValueType left = expr.Operands.size() > 0 ? probeType(expr.Operands[0], ctx) : EValueType::Unknown;
					EValueType right = expr.Operands.size() > 1 ? probeType(expr.Operands[1], ctx) : EValueType::Unknown;
					if (left == right && (left == EValueType::Num || left == EValueType::Str))
						return left;
					if (left == EValueType::Str || right == EValueType::Str)
						return EValueType::Str;
					if (left == EValueType::Num || right == EValueType::Num)
						return EValueType::Num;
					return EValueType::Unknown;
				}
				if (expr.Text == "-" || expr.Text == "*" || expr.Text == "/")
					return EValueType::Num;
				return EValueType::Num; // comparisons
			}
			default:
				return EValueType::Unknown;
			}
		}

		// ------------------------------------------------------------------
		// Functions
		// ------------------------------------------------------------------

		void analyzeFunctionBody(SFnInfo &fn)
		{
			if (fn.Analyzed || fn.Analyzing)
				return;
			fn.Analyzing = true;
			SContext ctx;
			ctx.Function = &fn;
			analyzeBlock(fn.Fn->Body, ctx);
			fn.Analyzing = false;
			fn.Analyzed = true;
			if (fn.SawValueReturn)
			{
				for (size_t i = 0; i < fn.GuardPositions.size(); ++i)
					error(fn.GuardPositions[i], "'guard' in a value function '" + fn.Name + "'");
			}
			if (!fn.SawValueReturn)
				fn.ReturnType = EValueType::Void;
			fn.Fn->ReturnsValue = fn.SawValueReturn;
			fn.Fn->ReturnType = fn.ReturnType;
			fn.Fn->ParamTypes = fn.ParamTypes;
		}

		SCallResult analyzeFnCall(SExpr &call, size_t functionIndex, int outCount, SContext &ctx)
		{
			SCallResult result;
			SFnInfo &fn = _Functions[functionIndex];
			call.IsUserFunction = true;
			fn.Called = true; // NPC-111: the fn has at least one call site

			// NPC-110: trailing parameters may carry a default value; a call
			// may omit them. Everything before the first default is required.
			size_t requiredCount = 0;
			while (requiredCount < fn.Fn->Params.size() && !fn.Fn->Params[requiredCount].HasDefault)
				++requiredCount;
			if (call.Operands.size() < requiredCount || call.Operands.size() > fn.Fn->Params.size())
			{
				string expected = numberText(requiredCount);
				if (requiredCount != fn.Fn->Params.size())
					expected += ".." + numberText(fn.Fn->Params.size());
				error(call.Pos, "call to '" + call.Text + "' expects " + expected
					+ " argument(s), got " + numberText(call.Operands.size()));
				for (size_t i = 0; i < call.Operands.size(); ++i)
					analyzeExpr(call.Operands[i], EValueType::Unknown, ctx);
				return result;
			}

			for (size_t i = 0; i < call.Operands.size(); ++i)
			{
				analyzeExpr(call.Operands[i], fn.ParamTypes[i], ctx);
				fn.ParamHasCallSite[i] = true;
				const EValueType argType = call.Operands[i].Type;
				if (argType == EValueType::Unknown)
					continue;
				if (fn.ParamTypes[i] == EValueType::Unknown)
					fn.ParamTypes[i] = argType;
				else if (fn.ParamTypes[i] != argType)
					error(call.Pos, "call to '" + call.Text + "': argument " + numberText(i + 1)
						+ " has type " + typeName(argType) + ", parameter '"
						+ fn.Fn->Params[i].Name + "' has type " + typeName(fn.ParamTypes[i]));
				if (fn.Fn->Params[i].HasDefault && argType != fn.Fn->Params[i].DefaultValue.Type)
					error(call.Pos, "call to '" + call.Text + "': argument " + numberText(i + 1)
						+ " has type " + typeName(argType) + ", default value of parameter '"
						+ fn.Fn->Params[i].Name + "' has type "
						+ typeName(fn.Fn->Params[i].DefaultValue.Type));
			}

			// Omitted trailing parameters take their default value; the
			// default has the same type rules as an argument at a call site.
			for (size_t i = call.Operands.size(); i < fn.Fn->Params.size(); ++i)
			{
				fn.ParamHasCallSite[i] = true;
				const EValueType defaultType = fn.Fn->Params[i].DefaultValue.Type;
				if (fn.ParamTypes[i] == EValueType::Unknown)
					fn.ParamTypes[i] = defaultType;
				else if (fn.ParamTypes[i] != defaultType)
					error(call.Pos, "call to '" + call.Text + "': parameter '"
						+ fn.Fn->Params[i].Name + "' has type " + typeName(fn.ParamTypes[i])
						+ ", its default value has type " + typeName(defaultType));
			}

			if (fn.Analyzing)
				return result; // recursion was reported in collectFunctions

			if (!fn.Analyzed)
				analyzeFunctionBody(fn);

			if (!fn.SawValueReturn)
			{
				if (outCount == 0)
				{
					result.Type = EValueType::Void;
					result.Resolved = true;
					call.Type = EValueType::Void;
				}
				else
				{
					error(call.Pos, "call to '" + call.Text + "' is a procedure and returns no value");
				}
				return result;
			}

			if (outCount == 0)
			{
				// A value function called as a statement discards its value.
				result.Type = EValueType::Void;
				result.Resolved = true;
				call.Type = EValueType::Void;
				return result;
			}

			if (outCount > 1)
			{
				error(call.Pos, "call to '" + call.Text + "' returns one value, not " + numberText((size_t)outCount));
				return result;
			}

			if (fn.ReturnType == EValueType::Unknown)
				return result;

			result.Type = fn.ReturnType;
			result.OutTypes.push_back(fn.ReturnType);
			result.Resolved = true;
			call.Type = fn.ReturnType;
			call.OutTypes = result.OutTypes;
			return result;
		}

		// ------------------------------------------------------------------
		// Native calls
		// ------------------------------------------------------------------

		SCallResult analyzeNativeCall(SExpr &call, const vector<const SNativeSignature *> &sigs,
			int outCount, EValueType expected, SContext &ctx)
		{
			SCallResult result;
			const size_t argCount = call.Operands.size();

			vector<const SNativeSignature *> candidates;
			for (size_t i = 0; i < sigs.size(); ++i)
			{
				const SNativeSignature *sig = sigs[i];
				if (sig->In.size() != argCount)
					continue;
				if ((int)sig->Out.size() != outCount)
					continue;
				if (outCount == 1 && expected != EValueType::Unknown)
				{
					const EValueType outType = typeFromSignatureChar(sig->Out[0]);
					if (outType != EValueType::Unknown && outType != expected)
						continue;
				}
				candidates.push_back(sig);
			}

			// Argument hints: candidates that survive rule 2; if none, any
			// signature with the same arity (so nested calls still see a hint).
			vector<const SNativeSignature *> hintPool = candidates;
			if (hintPool.empty())
			{
				for (size_t i = 0; i < sigs.size(); ++i)
				{
					if (sigs[i]->In.size() == argCount)
						hintPool.push_back(sigs[i]);
				}
			}

			for (size_t argIndex = 0; argIndex < argCount; ++argIndex)
			{
				EValueType hint = EValueType::Unknown;
				if (!hintPool.empty())
				{
					bool same = true;
					const EValueType first = typeFromSignatureChar(hintPool[0]->In[argIndex]);
					for (size_t i = 1; i < hintPool.size(); ++i)
					{
						if (typeFromSignatureChar(hintPool[i]->In[argIndex]) != first)
						{
							same = false;
							break;
						}
					}
					if (same)
						hint = first;
				}
				analyzeExpr(call.Operands[argIndex], hint, ctx);
			}

			vector<EValueType> argTypes;
			for (size_t i = 0; i < call.Operands.size(); ++i)
				argTypes.push_back(call.Operands[i].Type);

			vector<const SNativeSignature *> matched;
			for (size_t i = 0; i < candidates.size(); ++i)
			{
				const SNativeSignature *sig = candidates[i];
				bool ok = true;
				for (size_t argIndex = 0; argIndex < argCount; ++argIndex)
				{
					const EValueType want = typeFromSignatureChar(sig->In[argIndex]);
					const EValueType got = argTypes[argIndex];
					if (got != EValueType::Unknown && want != EValueType::Unknown && got != want)
					{
						ok = false;
						break;
					}
				}
				if (ok)
					matched.push_back(sig);
			}

			if (matched.size() == 1)
			{
				const SNativeSignature *sig = matched[0];
				call.Signature = sig->Full;
				result.Signature = sig->Full;
				result.Resolved = true;
				for (size_t i = 0; i < sig->Out.size(); ++i)
					result.OutTypes.push_back(typeFromSignatureChar(sig->Out[i]));
				if (outCount == 0)
					result.Type = EValueType::Void;
				else if (outCount == 1 && !result.OutTypes.empty())
					result.Type = result.OutTypes[0];
				else
					result.Type = EValueType::Unknown;
				call.Type = result.Type;
				call.OutTypes = result.OutTypes;
				return result;
			}

			if (matched.size() > 1)
			{
				error(call.Pos, "ambiguous call '" + call.Text + "': give the target a type first");
			}
			else
			{
				error(call.Pos, "call to '" + call.Text + "' matches no native signature for ("
					+ typesText(argTypes) + ")");
			}
			result.OutTypes.assign((size_t)(outCount > 0 ? outCount : 0), EValueType::Unknown);
			return result;
		}

		SCallResult analyzeCallExpr(SExpr &call, int outCount, EValueType expected, SContext &ctx)
		{
			SCallResult result;
			call.Type = EValueType::Unknown;
			call.Signature.clear();
			call.ContextLocalStorage.clear();
			call.IsUserFunction = false;
			call.OutTypes.clear();

			if (!call.Context.empty())
			{
				const string &contextName = call.Context;
				if (!isPredeclaredName(contextName))
				{
					SLocalBinding *local = findLocal(ctx, contextName);
					const int param = findParam(ctx.Function, contextName);
					EValueType contextType = EValueType::Unknown;
					bool found = false;
					if (local)
					{
						local->Read = true; // NPC-111: a context call reads the local
						contextType = local->Type;
						found = true;
						call.ContextLocalStorage = local->Storage;
					}
					else if (param >= 0)
					{
						markParamRead(ctx, param); // NPC-111: context call reads the param
						contextType = ctx.Function->ParamTypes[param];
						found = true;
					}
					else
					{
						map<string, EValueType>::const_iterator variable = _Variables.find(contextName);
						if (variable != _Variables.end())
						{
							_ReadNames.insert(contextName);
							contextType = variable->second;
							found = true;
						}
					}
					if (!found)
						error(call.Pos, "unknown context '" + contextName + "'");
					else if (contextType != EValueType::Unknown && contextType != EValueType::Ctx)
						error(call.Pos, "context '" + contextName + "' has type " + typeName(contextType) + ", expected ctx");
				}
			}

			map<string, size_t>::const_iterator function = _FunctionIndex.find(call.Text);
			if (function != _FunctionIndex.end())
				return analyzeFnCall(call, function->second, outCount, ctx);

			const SNativeTable &table = nativeTable();
			map<string, vector<const SNativeSignature *> >::const_iterator native = table.ByName.find(call.Text);
			if (native == table.ByName.end())
			{
				const bool nativeStyle = !call.Context.empty() || hasUpper(call.Text);
				error(call.Pos, string(nativeStyle ? "unknown native '" : "unknown function '") + call.Text + "'");
				for (size_t i = 0; i < call.Operands.size(); ++i)
					analyzeExpr(call.Operands[i], EValueType::Unknown, ctx);
				return result;
			}

			return analyzeNativeCall(call, native->second, outCount, expected, ctx);
		}

		// ------------------------------------------------------------------
		// Expressions
		// ------------------------------------------------------------------

		void checkNumOperand(const SExpr &expr, const string &op)
		{
			if (expr.Type != EValueType::Unknown && expr.Type != EValueType::Num)
				error(expr.Pos, "operator '" + op + "' expects num, got " + typeName(expr.Type));
		}

		EValueType validateListLiteral(SExpr &list)
		{
			EValueType elementType = EValueType::Unknown;
			for (size_t i = 0; i < list.Operands.size(); ++i)
			{
				SExpr &item = list.Operands[i];
				EValueType type = EValueType::Unknown;
				switch (item.Kind)
				{
				case EExprKind::Number:
				case EExprKind::Duration:
				case EExprKind::Boolean:
					type = EValueType::Num;
					break;
				case EExprKind::String:
					type = EValueType::Str;
					break;
				default:
					error(item.Pos, "list elements must be literal numbers, durations, strings or booleans");
					break;
				}
				item.Type = type;
				if (type == EValueType::Unknown)
					continue;
				if (elementType == EValueType::Unknown)
					elementType = type;
				else if (elementType != type)
					error(item.Pos, "list elements must all have the same type (expected "
						+ string(typeName(elementType)) + ", got " + typeName(type) + ")");
			}
			list.Type = elementType;
			return elementType;
		}

		void analyzeIndex(SExpr &expr, SContext &ctx)
		{
			if (expr.Operands.size() != 1 || expr.Operands[0].Kind != EExprKind::Identifier)
			{
				error(expr.Pos, "only a list name can be indexed");
				expr.Type = EValueType::Unknown;
				return;
			}
			const string &name = expr.Operands[0].Text;
			const SListBinding *list = findList(ctx, name);
			if (!list)
			{
				const bool knownOther = isPredeclaredName(name) || findParam(ctx.Function, name) >= 0
					|| findLocal(ctx, name) != 0 || _Variables.find(name) != _Variables.end()
					|| _Consts.find(name) != _Consts.end();
				if (knownOther)
					error(expr.Pos, "'" + name + "' is not a list");
				else
					error(expr.Pos, "unknown list '" + name + "'");
				expr.Type = EValueType::Unknown;
				return;
			}
			expr.Operands[0].Type = list->ElementType;
			expr.Operands[0].IsListReference = true;
			const int index = (int)expr.Number;
			if (index < 0 || (size_t)index >= list->Elements.size())
			{
				error(expr.Pos, "list index " + numberText((size_t)(index < 0 ? 0 : index))
					+ " is out of range for '" + name + "' (size " + numberText(list->Elements.size()) + ")");
				expr.Type = EValueType::Unknown;
				return;
			}
			expr.Type = list->ElementType;
		}

		void analyzeBinary(SExpr &expr, EValueType expected, SContext &ctx)
		{
			if (expr.Operands.size() != 2)
			{
				expr.Type = EValueType::Unknown;
				return;
			}
			SExpr &left = expr.Operands[0];
			SExpr &right = expr.Operands[1];
			const string &op = expr.Text;

			if (op == "and" || op == "or")
			{
				analyzeExpr(left, EValueType::Num, ctx);
				checkNumOperand(left, op);
				analyzeExpr(right, EValueType::Num, ctx);
				checkNumOperand(right, op);
				expr.Type = EValueType::Num;
				return;
			}

			if (op == "+")
			{
				EValueType leftHint = EValueType::Unknown;
				if (expected == EValueType::Num || expected == EValueType::Str)
					leftHint = expected;
				else
				{
					const EValueType rightProbe = probeType(right, ctx);
					if (rightProbe == EValueType::Num || rightProbe == EValueType::Str)
						leftHint = rightProbe;
				}
				analyzeExpr(left, leftHint, ctx);
				const EValueType leftType = left.Type;

				EValueType rightHint = EValueType::Unknown;
				if (leftType == EValueType::Num || leftType == EValueType::Str)
					rightHint = leftType;
				else
				{
					const EValueType leftProbe = probeType(left, ctx);
					if (leftProbe == EValueType::Num || leftProbe == EValueType::Str)
						rightHint = leftProbe;
					else if (expected == EValueType::Num || expected == EValueType::Str)
						rightHint = expected;
				}
				analyzeExpr(right, rightHint, ctx);
				const EValueType rightType = right.Type;

				if (leftType == EValueType::Ctx || rightType == EValueType::Ctx)
				{
					error(expr.Pos, "operator '+' cannot be used with ctx");
					expr.Type = EValueType::Unknown;
				}
				else if (leftType != EValueType::Unknown && rightType != EValueType::Unknown)
				{
					if (leftType != rightType)
					{
						error(expr.Pos, "operator '+' requires both operands of the same type (num or str), got "
							+ string(typeName(leftType)) + " and " + typeName(rightType));
						expr.Type = EValueType::Unknown;
					}
					else
						expr.Type = leftType;
				}
				else if (leftType == EValueType::Num || rightType == EValueType::Num)
					expr.Type = EValueType::Num;
				else if (leftType == EValueType::Str || rightType == EValueType::Str)
					expr.Type = EValueType::Str;
				else if (expected == EValueType::Num || expected == EValueType::Str)
					expr.Type = expected;
				else
					expr.Type = EValueType::Unknown;
				return;
			}

			if (op == "-" || op == "*" || op == "/")
			{
				analyzeExpr(left, EValueType::Num, ctx);
				checkNumOperand(left, op);
				analyzeExpr(right, EValueType::Num, ctx);
				checkNumOperand(right, op);
				expr.Type = EValueType::Num;
				return;
			}

			// Comparison: both operands have the same type num or str.
			const EValueType leftProbe = probeType(left, ctx);
			const EValueType rightProbe = probeType(right, ctx);
			EValueType leftHint = EValueType::Unknown;
			if (rightProbe == EValueType::Num || rightProbe == EValueType::Str)
				leftHint = rightProbe;
			analyzeExpr(left, leftHint, ctx);
			const EValueType leftType = left.Type;

			EValueType rightHint = EValueType::Unknown;
			if (leftType == EValueType::Num || leftType == EValueType::Str || leftType == EValueType::Ctx)
				rightHint = leftType;
			else if (leftProbe == EValueType::Num || leftProbe == EValueType::Str)
				rightHint = leftProbe;
			analyzeExpr(right, rightHint, ctx);
			const EValueType rightType = right.Type;

			if (leftType == EValueType::Ctx || rightType == EValueType::Ctx)
				error(expr.Pos, "context values cannot be compared");
			else if (leftType != EValueType::Unknown && rightType != EValueType::Unknown && leftType != rightType)
				error(expr.Pos, "comparison requires both operands of the same type, got "
					+ string(typeName(leftType)) + " and " + typeName(rightType));
			expr.Type = EValueType::Num;
		}

		void analyzeExpr(SExpr &expr, EValueType expected, SContext &ctx)
		{
			switch (expr.Kind)
			{
			case EExprKind::Number:
			case EExprKind::Duration:
			case EExprKind::Boolean:
				expr.Type = EValueType::Num;
				return;
			case EExprKind::String:
				expr.Type = EValueType::Str;
				return;
			case EExprKind::Identifier:
			{
				if (isPredeclaredName(expr.Text))
				{
					expr.Type = EValueType::Ctx;
					return;
				}
				SLocalBinding *local = findLocal(ctx, expr.Text);
				if (local)
				{
					local->Read = true;
					expr.Type = local->Type;
					expr.LocalStorage = local->Storage;
					return;
				}
				const int param = findParam(ctx.Function, expr.Text);
				if (param >= 0)
				{
					markParamRead(ctx, param); // NPC-111: the body reads the param
					expr.Type = ctx.Function->ParamTypes[param];
					return;
				}
				map<string, EValueType>::const_iterator variable = _Variables.find(expr.Text);
				if (variable != _Variables.end())
				{
					_ReadNames.insert(expr.Text); // script param or group variable (NPC-111)
					expr.Type = variable->second;
					return;
				}
				map<string, EValueType>::const_iterator constant = _Consts.find(expr.Text);
				if (constant != _Consts.end())
				{
					_ReadNames.insert(expr.Text);
					expr.Type = constant->second;
					return;
				}
				const SListBinding *list = findList(ctx, expr.Text);
				if (list)
				{
					error(expr.Pos, "list '" + expr.Text + "' cannot be used as a value");
					expr.IsListReference = true;
				}
				else
					error(expr.Pos, "variable '" + expr.Text + "' is read before its first assignment");
				expr.Type = EValueType::Unknown;
				return;
			}
			case EExprKind::List:
				error(expr.Pos, "list literal is only allowed in a list binding, a 'for' loop or an index");
				validateListLiteral(expr);
				return;
			case EExprKind::Index:
				analyzeIndex(expr, ctx);
				return;
			case EExprKind::Unary:
			{
				expr.Type = EValueType::Num;
				if (expr.Operands.empty())
					return;
				analyzeExpr(expr.Operands[0], EValueType::Num, ctx);
				checkNumOperand(expr.Operands[0], expr.Text);
				return;
			}
			case EExprKind::Binary:
				analyzeBinary(expr, expected, ctx);
				return;
			case EExprKind::Call:
			{
				const SCallResult result = analyzeCallExpr(expr, 1, expected, ctx);
				expr.Type = result.Type;
				return;
			}
			}
		}

		// ------------------------------------------------------------------
		// Statements
		// ------------------------------------------------------------------

		EValueType expectedTargetType(const string &name, SContext &ctx) const
		{
			if (isPredeclaredName(name) || findList(ctx, name))
				return EValueType::Unknown;
			map<string, EValueType>::const_iterator constant = _Consts.find(name);
			if (constant != _Consts.end())
				return constant->second;
			const SLocalBinding *local = findLocal(ctx, name);
			if (local)
				return local->Type;
			const int param = findParam(ctx.Function, name);
			if (param >= 0)
				return ctx.Function->ParamTypes[param];
			map<string, EValueType>::const_iterator variable = _Variables.find(name);
			if (variable != _Variables.end())
				return variable->second;
			return EValueType::Unknown;
		}

		string assignSimpleTarget(const string &name, const SPosition &pos, EValueType valueType, SContext &ctx)
		{
			if (isPredeclaredName(name))
			{
				error(pos, "cannot assign to '" + name + "'");
				return string();
			}
			if (_Consts.find(name) != _Consts.end())
			{
				error(pos, "cannot assign to const '" + name + "'");
				return string();
			}
			if (_ParamTypes.find(name) != _ParamTypes.end())
			{
				error(pos, "cannot assign to param '" + name + "'");
				return string();
			}
			if (findList(ctx, name))
			{
				error(pos, "variable '" + name + "' conflicts with list '" + name + "'");
				return string();
			}
			SLocalBinding *local = findLocal(ctx, name);
			if (local)
			{
				if (valueType != EValueType::Unknown && local->Type != EValueType::Unknown && valueType != local->Type)
					error(pos, "cannot assign " + string(typeName(valueType)) + " to local variable '" + name
						+ "' of type " + typeName(local->Type));
				return local->Storage;
			}
			const int param = findParam(ctx.Function, name);
			if (param >= 0)
			{
				const EValueType paramType = ctx.Function->ParamTypes[param];
				if (valueType != EValueType::Unknown && paramType != EValueType::Unknown && valueType != paramType)
					error(pos, "cannot assign " + string(typeName(valueType)) + " to parameter '" + name
						+ "' of type " + typeName(paramType));
				return string();
			}
			map<string, EValueType>::iterator variable = _Variables.find(name);
			if (variable == _Variables.end())
			{
				_Variables[name] = valueType;
				if (_VarFirstWrite.find(name) == _VarFirstWrite.end())
					_VarFirstWrite[name] = pos; // NPC-111: first assignment of a new variable
				return string();
			}
			if (_VarFirstWrite.find(name) == _VarFirstWrite.end())
				_VarFirstWrite[name] = pos;
			if (variable->second == EValueType::Unknown)
			{
				if (valueType != EValueType::Unknown)
					variable->second = valueType;
				return string();
			}
			if (valueType != EValueType::Unknown && variable->second != valueType)
				error(pos, "cannot assign " + string(typeName(valueType)) + " to variable '" + name
					+ "' of type " + typeName(variable->second));
			return string();
		}

		void analyzeListBinding(SStmt &stmt, SContext &ctx)
		{
			if (stmt.Targets.size() != 1 || stmt.Op != "=")
			{
				error(stmt.Pos, "a list literal needs a single target and '='");
				validateListLiteral(stmt.Value);
				return;
			}
			const string &name = stmt.Targets[0];
			const SPosition &pos = stmt.TargetPositions[0];
			bool conflict = false;
			if (isPredeclaredName(name))
			{
				error(pos, "list name '" + name + "' conflicts with predeclared identifier '" + name + "'");
				conflict = true;
			}
			else if (findLocal(ctx, name))
			{
				error(pos, "list name '" + name + "' conflicts with local variable '" + name + "'");
				conflict = true;
			}
			else if (_ParamTypes.find(name) != _ParamTypes.end())
			{
				error(pos, "list name '" + name + "' conflicts with param '" + name + "'");
				conflict = true;
			}
			else if (findParam(ctx.Function, name) >= 0 || _Variables.find(name) != _Variables.end())
			{
				error(pos, "list name '" + name + "' conflicts with variable '" + name + "'");
				conflict = true;
			}
			else if (_Consts.find(name) != _Consts.end())
			{
				error(pos, "list name '" + name + "' conflicts with const '" + name + "'");
				conflict = true;
			}
			else if (nativeTable().ByName.find(name) != nativeTable().ByName.end())
			{
				error(pos, "list name '" + name + "' conflicts with native '" + name + "'");
				conflict = true;
			}
			else if (_FunctionIndex.find(name) != _FunctionIndex.end())
			{
				error(pos, "list name '" + name + "' conflicts with function '" + name + "'");
				conflict = true;
			}
			if (findList(ctx, name))
			{
				error(pos, "duplicate list '" + name + "'");
				conflict = true;
			}
			const EValueType elementType = validateListLiteral(stmt.Value);
			if (!conflict && !ctx.Scopes.empty())
			{
				SListBinding binding;
				binding.Name = name;
				binding.ElementType = elementType;
				binding.Elements = stmt.Value.Operands;
				binding.Pos = stmt.Pos;
				ctx.Scopes.back()[name] = binding;
			}
		}

		void analyzeLocal(SStmt &stmt, SContext &ctx)
		{
			if (stmt.Targets.size() != 1 || stmt.Op != "=")
			{
				error(stmt.Pos, "a local declaration needs a single target and '='");
				analyzeExpr(stmt.Value, EValueType::Unknown, ctx);
				return;
			}
			const string &name = stmt.Targets[0];
			const SPosition &pos = stmt.TargetPositions[0];
			bool conflict = false;
			if (isPredeclaredName(name))
			{
				error(pos, "local name '" + name + "' conflicts with predeclared identifier '" + name + "'");
				conflict = true;
			}
			else if (findLocal(ctx, name))
			{
				error(pos, "local name '" + name + "' conflicts with another local '" + name + "'");
				conflict = true;
			}
			else if (findList(ctx, name))
			{
				error(pos, "local name '" + name + "' conflicts with list '" + name + "'");
				conflict = true;
			}
			else if (_Consts.find(name) != _Consts.end())
			{
				error(pos, "local name '" + name + "' conflicts with const '" + name + "'");
				conflict = true;
			}
			else if (_ParamTypes.find(name) != _ParamTypes.end())
			{
				error(pos, "local name '" + name + "' conflicts with param '" + name + "'");
				conflict = true;
			}
			else if (nativeTable().ByName.find(name) != nativeTable().ByName.end())
			{
				error(pos, "local name '" + name + "' conflicts with native '" + name + "'");
				conflict = true;
			}
			else if (_FunctionIndex.find(name) != _FunctionIndex.end())
			{
				error(pos, "local name '" + name + "' conflicts with function '" + name + "'");
				conflict = true;
			}
			analyzeExpr(stmt.Value, EValueType::Unknown, ctx);
			if (conflict || ctx.Locals.empty())
				return;
			SLocalBinding local;
			local.Name = name;
			local.Type = stmt.Value.Type;
			local.Pos = stmt.Pos;
			local.Storage = "__kai_l_" + numberText(_LocalCount++);
			ctx.Locals.back()[name] = local;
			stmt.TargetLocalStorages.assign(1, local.Storage);
		}

		void analyzeAssign(SStmt &stmt, SContext &ctx)
		{
			if (stmt.Value.Kind == EExprKind::List)
			{
				analyzeListBinding(stmt, ctx);
				return;
			}
			if (stmt.Targets.size() > 1)
			{
				if (stmt.Op != "=")
					error(stmt.Pos, "tuple assignment only supports '='");
				if (stmt.Value.Kind != EExprKind::Call)
				{
					error(stmt.Pos, "tuple assignment needs a single call on the right");
					analyzeExpr(stmt.Value, EValueType::Unknown, ctx);
					return;
				}
				const SCallResult result = analyzeCallExpr(stmt.Value, (int)stmt.Targets.size(), EValueType::Unknown, ctx);
				stmt.TargetLocalStorages.assign(stmt.Targets.size(), string());
				for (size_t i = 0; i < stmt.Targets.size(); ++i)
				{
					const EValueType type = i < result.OutTypes.size() ? result.OutTypes[i] : EValueType::Unknown;
					stmt.TargetLocalStorages[i] = assignSimpleTarget(stmt.Targets[i], stmt.TargetPositions[i], type, ctx);
				}
				return;
			}
			if (stmt.Targets.empty())
				return;
			const string &name = stmt.Targets[0];
			const SPosition &pos = stmt.TargetPositions[0];
			stmt.TargetLocalStorages.assign(stmt.Targets.size(), string());
			if (stmt.Op == "=")
			{
				analyzeExpr(stmt.Value, expectedTargetType(name, ctx), ctx);
				stmt.TargetLocalStorages[0] = assignSimpleTarget(name, pos, stmt.Value.Type, ctx);
				return;
			}

			// Compound assignment (+=, -=, *=, /=): both sides must be num.
			EValueType targetType = EValueType::Unknown;
			if (isPredeclaredName(name))
				error(pos, "cannot assign to '" + name + "'");
			else if (_Consts.find(name) != _Consts.end())
				error(pos, "cannot assign to const '" + name + "'");
			else if (_ParamTypes.find(name) != _ParamTypes.end())
				error(pos, "cannot assign to param '" + name + "'");
			else if (findList(ctx, name))
				error(pos, "variable '" + name + "' conflicts with list '" + name + "'");
			else
			{
				SLocalBinding *local = findLocal(ctx, name);
				const int param = findParam(ctx.Function, name);
				if (local)
				{
					local->Read = true; // NPC-111: a compound assignment reads the target
					targetType = local->Type;
					stmt.TargetLocalStorages[0] = local->Storage;
				}
				else if (param >= 0)
				{
					markParamRead(ctx, param); // NPC-111: a compound assignment reads the param
					targetType = ctx.Function->ParamTypes[param];
				}
				else
				{
					map<string, EValueType>::const_iterator variable = _Variables.find(name);
					if (variable == _Variables.end())
						error(pos, "variable '" + name + "' is read before its first assignment");
					else
					{
						_ReadNames.insert(name);
						targetType = variable->second;
					}
				}
			}
			analyzeExpr(stmt.Value, EValueType::Num, ctx);
			if (stmt.Value.Type != EValueType::Unknown && stmt.Value.Type != EValueType::Num)
				error(stmt.Value.Pos, "operator '" + stmt.Op + "' expects num, got " + typeName(stmt.Value.Type));
			if (targetType != EValueType::Unknown && targetType != EValueType::Num)
				error(pos, "operator '" + stmt.Op + "' requires a num variable, '" + name + "' is " + typeName(targetType));
		}

		bool stmtHasBreak(const SStmt &stmt) const
		{
			if (stmt.Kind == EStmtKind::Break)
				return true;
			if (stmt.Kind == EStmtKind::If)
			{
				for (size_t i = 0; i < stmt.Body.size(); ++i)
				{
					if (stmtHasBreak(stmt.Body[i]))
						return true;
				}
				for (size_t i = 0; i < stmt.Else.size(); ++i)
				{
					if (stmtHasBreak(stmt.Else[i]))
						return true;
				}
			}
			return false;
		}

		bool blockHasBreak(const vector<SStmt> &body) const
		{
			for (size_t i = 0; i < body.size(); ++i)
			{
				if (stmtHasBreak(body[i]))
					return true;
			}
			return false;
		}

		bool evalConstant(const SExpr &expr, double &value) const
		{
			switch (expr.Kind)
			{
			case EExprKind::Number:
			case EExprKind::Duration:
			case EExprKind::Boolean:
				value = expr.Number;
				return true;
			case EExprKind::Identifier:
			{
				map<string, double>::const_iterator constant = _ConstNumbers.find(expr.Text);
				if (constant == _ConstNumbers.end())
					return false;
				value = constant->second;
				return true;
			}
			case EExprKind::Unary:
			{
				if (expr.Operands.size() != 1)
					return false;
				double operand = 0;
				if (!evalConstant(expr.Operands[0], operand))
					return false;
				if (expr.Text == "-")
					value = -operand;
				else
					value = operand != 0 ? 1 : 0;
				return true;
			}
			case EExprKind::Binary:
			{
				if (expr.Operands.size() != 2)
					return false;
				double left = 0;
				double right = 0;
				if (!evalConstant(expr.Operands[0], left) || !evalConstant(expr.Operands[1], right))
					return false;
				const string &op = expr.Text;
				if (op == "+") value = left + right;
				else if (op == "-") value = left - right;
				else if (op == "*") value = left * right;
				else if (op == "/")
				{
					if (right == 0)
						return false;
					value = left / right;
				}
				else if (op == "==") value = left == right ? 1 : 0;
				else if (op == "!=") value = left != right ? 1 : 0;
				else if (op == "<") value = left < right ? 1 : 0;
				else if (op == "<=") value = left <= right ? 1 : 0;
				else if (op == ">") value = left > right ? 1 : 0;
				else if (op == ">=") value = left >= right ? 1 : 0;
				else if (op == "and") value = (left != 0 && right != 0) ? 1 : 0;
				else if (op == "or") value = (left != 0 || right != 0) ? 1 : 0;
				else return false;
				return true;
			}
			default:
				return false;
			}
		}

		void analyzeFor(SStmt &stmt, SContext &ctx)
		{
			EValueType elementType = EValueType::Unknown;
			if (stmt.Value.Kind == EExprKind::List)
				elementType = validateListLiteral(stmt.Value);
			else if (stmt.Value.Kind == EExprKind::Identifier)
			{
				const SListBinding *list = findList(ctx, stmt.Value.Text);
				if (!list)
				{
					const bool knownOther = isPredeclaredName(stmt.Value.Text)
						|| findParam(ctx.Function, stmt.Value.Text) >= 0
						|| findLocal(ctx, stmt.Value.Text) != 0
						|| _Variables.find(stmt.Value.Text) != _Variables.end()
						|| _Consts.find(stmt.Value.Text) != _Consts.end();
					if (knownOther)
						error(stmt.Value.Pos, "'" + stmt.Value.Text + "' is not a list");
					else
						error(stmt.Value.Pos, "unknown list '" + stmt.Value.Text + "'");
				}
				else
				{
					elementType = list->ElementType;
					stmt.Value.Type = elementType;
					stmt.Value.IsListReference = true;
				}
			}
			else
			{
				error(stmt.Value.Pos, "expected a list literal or list name after 'in'");
				analyzeExpr(stmt.Value, EValueType::Unknown, ctx);
			}

			if (!stmt.Targets.empty())
			{
				const string &name = stmt.Targets[0];
				const SPosition &pos = stmt.TargetPositions[0];
				if (isPredeclaredName(name))
					error(pos, "cannot assign to '" + name + "'");
				else if (_Consts.find(name) != _Consts.end())
					error(pos, "cannot assign to const '" + name + "'");
				else if (_ParamTypes.find(name) != _ParamTypes.end())
					error(pos, "cannot assign to param '" + name + "'");
				else if (findList(ctx, name))
					error(pos, "variable '" + name + "' conflicts with list '" + name + "'");
				else
				{
					SLocalBinding *local = findLocal(ctx, name);
					const int param = findParam(ctx.Function, name);
					if (local)
					{
						if (elementType != EValueType::Unknown && local->Type != EValueType::Unknown && elementType != local->Type)
							error(pos, "cannot assign " + string(typeName(elementType)) + " to local variable '" + name
								+ "' of type " + typeName(local->Type));
						stmt.TargetLocalStorages.assign(1, local->Storage);
					}
					else if (param >= 0)
					{
						const EValueType paramType = ctx.Function->ParamTypes[param];
						if (elementType != EValueType::Unknown && paramType != EValueType::Unknown && elementType != paramType)
							error(pos, "cannot assign " + string(typeName(elementType)) + " to parameter '" + name
								+ "' of type " + typeName(paramType));
					}
					else
					{
						map<string, EValueType>::iterator variable = _Variables.find(name);
						if (variable == _Variables.end())
						{
							_Variables[name] = elementType;
							if (_VarFirstWrite.find(name) == _VarFirstWrite.end())
								_VarFirstWrite[name] = pos; // NPC-111: loop variable, first write
						}
						else if (variable->second == EValueType::Unknown)
						{
							if (_VarFirstWrite.find(name) == _VarFirstWrite.end())
								_VarFirstWrite[name] = pos;
							if (elementType != EValueType::Unknown)
								variable->second = elementType;
						}
						else if (elementType != EValueType::Unknown && variable->second != elementType)
							error(pos, "cannot assign " + string(typeName(elementType)) + " to variable '" + name
								+ "' of type " + typeName(variable->second));
					}
				}
			}

			++ctx.LoopDepth;
			analyzeBlock(stmt.Body, ctx);
			--ctx.LoopDepth;
		}

		void analyzeReturn(SStmt &stmt, SContext &ctx)
		{
			if (!ctx.Function)
			{
				error(stmt.Pos, "'return' outside a function");
				if (stmt.HasValue)
					analyzeExpr(stmt.Value, EValueType::Unknown, ctx);
				return;
			}
			SFnInfo &fn = *ctx.Function;
			if (stmt.HasValue)
			{
				if (fn.SawBareReturn && !fn.MixReported)
				{
					error(stmt.Pos, "cannot mix 'return <expr>' and 'return' in function '" + fn.Name + "'");
					fn.MixReported = true;
				}
				analyzeExpr(stmt.Value, fn.ReturnType, ctx);
				const EValueType type = stmt.Value.Type;
				if (fn.ReturnType == EValueType::Unknown)
				{
					if (type != EValueType::Unknown && type != EValueType::Void)
						fn.ReturnType = type;
				}
				else if (type != EValueType::Unknown && type != EValueType::Void && type != fn.ReturnType)
					error(stmt.Value.Pos, "return type mismatch in function '" + fn.Name + "': expected "
						+ string(typeName(fn.ReturnType)) + ", got " + typeName(type));
				fn.SawValueReturn = true;
			}
			else
			{
				if (fn.SawValueReturn && !fn.MixReported)
				{
					error(stmt.Pos, "cannot mix 'return <expr>' and 'return' in function '" + fn.Name + "'");
					fn.MixReported = true;
				}
				fn.SawBareReturn = true;
			}
		}

		// NPC-110: `guard <expr>` loads to `if not <expr>: return`. In a
		// handler or behaviour body it leaves the body early; in a function
		// it is a bare return, so it follows the bare-return rules: a value
		// function may not contain one.
		void analyzeGuard(SStmt &stmt, SContext &ctx)
		{
			analyzeExpr(stmt.Value, EValueType::Num, ctx);
			if (stmt.Value.Type != EValueType::Unknown && stmt.Value.Type != EValueType::Num)
				error(stmt.Value.Pos, "guard condition must be num, got " + string(typeName(stmt.Value.Type)));
			if (!ctx.Function)
				return;
			SFnInfo &fn = *ctx.Function;
			if (fn.SawValueReturn)
			{
				error(stmt.Pos, "'guard' in a value function '" + fn.Name + "'");
				return;
			}
			fn.GuardPositions.push_back(stmt.Pos);
			fn.SawBareReturn = true;
		}

		void analyzeBehaviours()
		{
			for (size_t i = 0; i < _File.Behaviours.size(); ++i)
			{
				SBehaviour &behaviour = _File.Behaviours[i];
				if (behaviour.HasEnter)
				{
					SContext ctx;
					ctx.InBehaviour = true;
					analyzeBlock(behaviour.EnterBody, ctx);
				}
				if (behaviour.HasLeave)
				{
					SContext ctx;
					ctx.InBehaviour = true;
					ctx.InBehaviourLeave = true;
					analyzeBlock(behaviour.LeaveBody, ctx);
				}
				if (behaviour.HasEvery)
				{
					SContext ctx;
					ctx.InBehaviour = true;
					analyzeExpr(behaviour.EveryInterval, EValueType::Num, ctx);
					if (behaviour.EveryInterval.Type != EValueType::Unknown
						&& behaviour.EveryInterval.Type != EValueType::Num)
						error(behaviour.EveryInterval.Pos, "every expects num, got "
							+ string(typeName(behaviour.EveryInterval.Type)));
					double constantInterval = 0;
					if (evalConstant(behaviour.EveryInterval, constantInterval) && constantInterval <= 0.0)
						error(behaviour.EveryInterval.Pos, "every duration must be positive");
					analyzeBlock(behaviour.EveryBody, ctx);
				}
			}
		}

		void analyzeStmt(SStmt &stmt, SContext &ctx)
		{
			switch (stmt.Kind)
			{
			case EStmtKind::Assign:
				analyzeAssign(stmt, ctx);
				return;
			case EStmtKind::Local:
				analyzeLocal(stmt, ctx);
				return;
			case EStmtKind::Call:
				analyzeCallExpr(stmt.Value, 0, EValueType::Unknown, ctx);
				return;
			case EStmtKind::Say:
				analyzeExpr(stmt.Value, EValueType::Str, ctx);
				if (stmt.Value.Type != EValueType::Unknown && stmt.Value.Type != EValueType::Str)
					error(stmt.Value.Pos, "say expects str, got " + string(typeName(stmt.Value.Type)));
				return;
			case EStmtKind::Emote:
				analyzeExpr(stmt.Value, EValueType::Str, ctx);
				if (stmt.Value.Type != EValueType::Unknown && stmt.Value.Type != EValueType::Str)
					error(stmt.Value.Pos, "emote expects str, got " + string(typeName(stmt.Value.Type)));
				// NPC-129: a literal emote name must be a real client emote
				// animation. Dynamic values are checked at runtime in emote_s_.
				else if (stmt.Value.Kind == EExprKind::String && !KAI_EMOTE::isValidEmote(stmt.Value.Text))
					error(stmt.Value.Pos, "unknown emote '" + stmt.Value.Text +
						"' (not a client emote animation, see doc/kai_emote_catalog.md)");
				return;
			case EStmtKind::SetTimer:
				analyzeExpr(stmt.Value, EValueType::Num, ctx);
				if (stmt.Value.Type != EValueType::Unknown && stmt.Value.Type != EValueType::Num)
					error(stmt.Value.Pos, "set_timer expects num, got " + string(typeName(stmt.Value.Type)));
				return;
			case EStmtKind::Wait:
				if (ctx.Function)
					error(stmt.Pos, "'wait' not allowed inside a function");
				if (ctx.InBehaviour)
					error(stmt.Pos, "'wait' not allowed inside a behaviour");
				analyzeExpr(stmt.Value, EValueType::Num, ctx);
				if (stmt.Value.Type != EValueType::Unknown && stmt.Value.Type != EValueType::Num)
					error(stmt.Value.Pos, "wait expects num, got " + string(typeName(stmt.Value.Type)));
				return;
			case EStmtKind::CancelWait:
				return;
			case EStmtKind::Go:
			{
				if (ctx.InBehaviourLeave)
					error(stmt.Pos, "'go' not allowed inside 'on leave'");
				const SPosition pos = stmt.TargetPositions.empty() ? stmt.Pos : stmt.TargetPositions[0];
				const string name = stmt.Targets.empty() ? string() : stmt.Targets[0];
				if (_BehaviourIndex.find(name) == _BehaviourIndex.end())
					error(pos, "unknown behaviour '" + name + "'");
				return;
			}
			case EStmtKind::Break:
				if (ctx.LoopDepth == 0)
					error(stmt.Pos, "'break' outside a loop");
				return;
			case EStmtKind::Return:
				analyzeReturn(stmt, ctx);
				return;
			case EStmtKind::Guard:
				analyzeGuard(stmt, ctx);
				return;
			case EStmtKind::If:
			{
				analyzeExpr(stmt.Value, EValueType::Num, ctx);
				if (stmt.Value.Type != EValueType::Unknown && stmt.Value.Type != EValueType::Num)
					error(stmt.Value.Pos, "if condition must be num, got " + string(typeName(stmt.Value.Type)));
				analyzeBlock(stmt.Body, ctx);
				if (!stmt.Else.empty())
					analyzeBlock(stmt.Else, ctx);
				return;
			}
			case EStmtKind::While:
			{
				analyzeExpr(stmt.Value, EValueType::Num, ctx);
				if (stmt.Value.Type != EValueType::Unknown && stmt.Value.Type != EValueType::Num)
					error(stmt.Value.Pos, "while condition must be num, got " + string(typeName(stmt.Value.Type)));
				double constantCondition = 0;
				if (evalConstant(stmt.Value, constantCondition) && constantCondition != 0.0 && !blockHasBreak(stmt.Body))
					error(stmt.Pos, "while with a constant non-zero condition has no 'break'");
				++ctx.LoopDepth;
				analyzeBlock(stmt.Body, ctx);
				--ctx.LoopDepth;
				return;
			}
			case EStmtKind::For:
				analyzeFor(stmt, ctx);
				return;
			default:
				return;
			}
		}

		void analyzeBlock(vector<SStmt> &body, SContext &ctx)
		{
			pushScope(ctx);
			bool afterReturn = false;
			for (size_t i = 0; i < body.size(); ++i)
			{
				analyzeStmt(body[i], ctx);
				// NPC-111: an unconditional `return` ends the block, so the
				// first statement after it is never reached. A `guard` only
				// leaves when its condition holds, so statements after a
				// guard stay reachable and are not reported.
				if (body[i].Kind == EStmtKind::Return)
				{
					afterReturn = true;
					continue;
				}
				if (afterReturn)
				{
					_DeadCode.push_back(body[i].Pos);
					afterReturn = false;
				}
			}
			popScope(ctx);
		}

		void analyzeHandlers()
		{
			set<string> seenEvents;
			for (size_t i = 0; i < _File.Handlers.size(); ++i)
			{
				SHandler &handler = _File.Handlers[i];
				if (!isKnownEvent(handler.Event))
					error(handler.EventPos, "unknown event '" + handler.Event + "'");
				if (seenEvents.find(handler.Event) != seenEvents.end())
					error(handler.Pos, "duplicate handler for event '" + handler.Event + "'");
				seenEvents.insert(handler.Event);
				SContext ctx;
				analyzeBlock(handler.Body, ctx);
			}
		}
	};
}

namespace KAI_SCRIPT
{
	bool analyzeScript(SScriptFile &file, vector<SDiagnostic> &diagnostics)
	{
		CAnalyzer analyzer(file, diagnostics);
		return analyzer.run();
	}
}

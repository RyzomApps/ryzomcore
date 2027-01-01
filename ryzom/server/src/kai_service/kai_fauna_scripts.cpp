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

#include "stdpch.h"

#include "kai_fauna_scripts.h"

#include "script_vm.h"

#include "nel/misc/string_mapper.h"

#include <cstring>

using namespace std;
using namespace NLMISC;
using namespace AIVM;

namespace
{
	// Copy of the compiler's TStringId <-> word mapping for bytecode name
	// words (the compiler's own copy lives in an anonymous namespace in
	// kai_script_compile.cpp).
	const string &unmapWord(size_t word)
	{
		TStringId id = NULL;
		memcpy(&id, &word, sizeof(id) < sizeof(word) ? sizeof(id) : sizeof(word));
		return CStringMapper::unmap(id);
	}

	// The fauna native allowlist: full internal signature names, exactly in
	// the `name_in_out` form the NATIVE_CALL opcode words rebuild to and the
	// VM resolves through callNativeCallBack (doc section 6.5). It is the v1
	// whitelist (kai_script_semantic.cpp) restricted to the natives whose
	// bodies work on any CGroup state instance; every entry was checked
	// against its body in nf_grp.cpp, nf_state_instance.cpp and nf_static.cpp.
	// Natives that dynamic_cast the NPC group or its bot profiles, drive NPC
	// movement, faction, profile, phrase, mission, chat, named entity or data
	// state, or reassign bot modes are not here (NPC-236).

	// Group state, spawn and despawn.
	static const char *const FaunaNativeSignatures[] = {
		"spawn__",
		"despawn_f_",
		"setAutoSpawn_f_",
		"isAlived__f",
		"isGroupAlived__f",
		"getMidPos__ff",
		"aiActionSelf_s_",

		// Aggro lists of the group and its bots.
		"setAggro_ff_",
		"setCanAggro_f_",
		"clearAggroList__",
		"clearAggroList_f_",
		"getAggroListSize_f_f",
		"getAggroListElement_ff_s",
		"setAggroListTarget_fs_",
		"setGroupAggroListTarget_s_",
		"setManagerAggroListTarget_ss_",
		"getCurrentPlayerAggroListTarget_f_s",
		"getRandomPlayerAggroListTarget_f_s",

		// Group and bot HP.
		"setMaxHP_ff_",
		"setHPLevel_f_",
		"setHPScale_f_",
		"scaleHP_f_",
		"downScaleHP_f_",
		"upScaleHP_f_",
		"addHP_f_",
		"setBotHPScaleByAlias_fs_",

		// Bots and players.
		"getBotIndexByName_s_f",
		"getBotIndex_s_f",
		"getBotEid_f_s",
		"isBotAlived_f_f",
		"isPlayerAlived_s_f",
		"getPlayerStat_ss_f",
		"getPlayerDistance_fs_f",

		// State instance, user events, timers and persistent variables (the
		// fauna driver drives updateStateInstance every tick).
		"setEvent_f_",
		"getEventParam_f_f",
		"getEventParam_f_s",
		"getStateName__s",
		"import_s_",
		"setTimer_ff_",
		"timerAdd_ff_",
		"timerDisable_f_",
		"timerSuspend_f_",
		"timerResume_f_",
		"timerIsEnabled_f_f",
		"timerIsSuspended_f_f",
		"timerSetRyzomDaytime_fff_",
		"getNelVar_s_f",
		"getNelVar_s_s",
		"setNelVar_sf_",
		"setNelVar_ss_",
		"setGlobalNelVar_sf_",
		"setGlobalNelVar_ss_",
		"delNelVar_sf_",
		"delNelVar_ss_",

		// Server time.
		"getServerTime__s",
		"getServerTimeStr__s",
		"getRyzomDate__s",
		"getRyzomDateStr__s",

		// Zone lookups (read-only).
		"getZoneWithFlags_sss_s",
		"getZoneWithFlags_ssss_s",
		"getNearestZoneWithFlags_ffss_s",
		"getNearestZoneWithFlags_ffsss_s",
		"getNearestZoneWithFlagsStrict_ffss_s",
		"getNearestZoneWithFlagsStrict_ffsss_s",
		"getNeighbourZoneWithFlags_sss_s",
		"getNeighbourZoneWithFlags_ssss_s",

		// Math and random.
		"abs_f_f",
		"acos_f_f",
		"asin_f_f",
		"atan_f_f",
		"ceil_f_f",
		"clamp_fff_f",
		"cos_f_f",
		"cosh_f_f",
		"exp_f_f",
		"floor_f_f",
		"max_ff_f",
		"min_ff_f",
		"pow_ff_f",
		"rndm_ff_f",
		"round_f_f",
		"sin_f_f",
		"sinh_f_f",
		"sqrt_f_f",
		"tan_f_f",
		"tanh_f_f",

		// Strings.
		"strlen_s_f",
		"strtof_s_f",
		"strtof_s_ff",
		"strtof_s_fff",
		"substr_sff_s",
		"md5sum_s_s",

		// Context and logging.
		"context__c",
		"getName_c_s",
		"debug_f_",
		"debug_s_",
		"info_f_",
		"info_s_",
		"warning_f_",
		"warning_s_"
	};
	static const size_t FaunaNativeCount = sizeof(FaunaNativeSignatures) / sizeof(FaunaNativeSignatures[0]);

	bool isFaunaNative(const string &signature)
	{
		for (size_t i = 0; i < FaunaNativeCount; ++i)
			if (signature == FaunaNativeSignatures[i])
				return true;
		return false;
	}

	// Opcode widths mirror stackOpInfo in kai_script_compile.cpp (NPC-225):
	// every opcode the kai compiler can emit; 0 means an opcode the compiler
	// never emits and the walk cannot follow.
	uint32 opWidth(uint32 opcode)
	{
		switch (opcode)
		{
		case CScriptVM::EOP:
			return 1;
		case CScriptVM::EQ:
		case CScriptVM::NEQ:
		case CScriptVM::INF:
		case CScriptVM::INFEQ:
		case CScriptVM::SUP:
		case CScriptVM::SUPEQ:
		case CScriptVM::ADD:
		case CScriptVM::SUB:
		case CScriptVM::MUL:
		case CScriptVM::DIV:
		case CScriptVM::AND:
		case CScriptVM::OR:
		case CScriptVM::CONCAT:
		case CScriptVM::POP:
			return 1;
		case CScriptVM::NOT:
		case CScriptVM::FTOS:
		case CScriptVM::INCR:
		case CScriptVM::DECR:
		case CScriptVM::PUSH_THIS:
		case CScriptVM::ASSIGN_FUNC_FROM:
		case CScriptVM::PRINT_STRING:
		case CScriptVM::LOG_STRING:
			return 1;
		case CScriptVM::PUSH_ON_STACK:
		case CScriptVM::SET_VAR_VAL:
		case CScriptVM::SET_STR_VAR_VAL:
		case CScriptVM::SET_CTX_VAR_VAL:
		case CScriptVM::PUSH_VAR_VAL:
		case CScriptVM::PUSH_STR_VAR_VAL:
		case CScriptVM::PUSH_CTX_VAR_VAL:
		case CScriptVM::SET_CONTEXT_VAR_VAL:
		case CScriptVM::SET_CONTEXT_STR_VAR_VAL:
		case CScriptVM::SET_CONTEXT_CTX_VAR_VAL:
		case CScriptVM::PUSH_CONTEXT_VAR_VAL:
		case CScriptVM::PUSH_CONTEXT_STR_VAR_VAL:
		case CScriptVM::PUSH_CONTEXT_CTX_VAR_VAL:
		case CScriptVM::PUSH_PRINT_STRING:
		case CScriptVM::PUSH_PRINT_VAR:
		case CScriptVM::PUSH_PRINT_STR_VAR:
		case CScriptVM::FUNCTION:
		case CScriptVM::CALL:
		case CScriptVM::PUSH_GROUP:
		case CScriptVM::PUSH_STRING:
		case CScriptVM::JUMP:
		case CScriptVM::JE:
		case CScriptVM::JNE:
			return 2;
		case CScriptVM::NATIVE_CALL:
			return 5;
		default:
			return 0;
		}
	}
}

namespace KAI_FAUNA
{

bool validateFaunaGroup(const KAI_SCRIPT::SKaiCompiledGroup &group, vector<string> &errors)
{
	errors.clear();

	// The routine controller, its schedule rows and the routine verbs are
	// NPC machinery (they move the group through waypoints and posts).
	if (group.HasRoutine)
		errors.push_back("the routine section is not available on fauna groups");

	for (size_t h = 0; h < group.Handlers.size(); ++h)
	{
		const KAI_SCRIPT::SKaiCompiledHandler &handler = group.Handlers[h];
		if (handler.Code.isNull())
			continue;
		const vector<size_t> &code = handler.Code->_opcodes;
		const string where = "handler '" + handler.Event + "'";

		size_t i = 0;
		while (i < code.size())
		{
			const uint32 opcode = (uint32)code[i];
			const uint32 width = opWidth(opcode);
			if (width == 0 || i + width > code.size())
			{
				errors.push_back(where + ": unexpected opcode " + to_string((unsigned long long)code[i])
					+ " at word " + to_string((unsigned long long)i));
				break;
			}
			if (opcode == (uint32)CScriptVM::NATIVE_CALL)
			{
				// words: name, mode, in signature, out signature (emitNativeCall);
				// the internal name the VM resolves is name_in_out.
				const string name = unmapWord(code[i + 1]);
				const string signature = name + "_" + unmapWord(code[i + 3]) + "_" + unmapWord(code[i + 4]);
				if (!isFaunaNative(signature))
					errors.push_back(where + ": native '" + name + "' is not available on fauna groups");
			}
			else if (opcode == (uint32)CScriptVM::FUNCTION || opcode == (uint32)CScriptVM::CALL)
			{
				// The handler heads carry every behaviour section as the
				// internal functions __kai_behaviour_<name>_enter/leave, so a
				// script with a behaviour is rejected even where no `go` uses
				// it. User fn names cannot start with __kai_ (reserved words).
				const string name = unmapWord(code[i + 1]);
				if (name.compare(0, 6, "__kai_") == 0)
				{
					errors.push_back(where + ": behaviours and go are not available on fauna groups");
					break; // one message per handler: the whole file is rejected anyway
				}
			}
			i += width;
		}
	}

	return errors.empty();
}

} // namespace KAI_FAUNA

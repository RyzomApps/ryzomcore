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

#ifndef KAI_SCRIPT_COMPILE_H
#define KAI_SCRIPT_COMPILE_H

#include "kai_script.h"
#include "kai_schedule.h"
#include "script_vm.h"

#include <string>
#include <vector>

/*
 * KAI script format v1: compiler to the existing runtime structures (NPC-73)
 * ========================================================================
 *
 * The compiler takes a parsed and analyzed `.kai` file and fills the same
 * runtime data the old `.ai` loader fills (doc section 8):
 *
 *   - npc properties: role, post and sheet for the KAI group template;
 *   - routine section: one SKaiSchedule, built by the same
 *     KAI_SCHEDULE::parseTable loader/validator as the NPC-40 table;
 *   - every `on <event>` handler: one AIVM::CByteCode block, the bytecode
 *     CAILogicActionCode holds for a CAIEventReaction of that event.
 *
 * The bytecode uses only existing VM opcodes. Function parameters and the
 * return value live in compiler-reserved group variables
 * `__kai_fn_<name>_<param>` and `__kai_fn_<name>_ret`; every handler block
 * starts with the FUNCTION/JUMP declarations of all file functions so that
 * the callbacks are registered before the handler body runs. Lists, `for`
 * loops and list indices are resolved at compile time.
 */

namespace KAI_SCRIPT
{
	/// One compiled event handler. Event is the event name the
	/// CAIEventReaction is linked to; Code is the bytecode of its
	/// CAILogicActionCode (the `code` action).
	struct SKaiCompiledHandler
	{
		std::string Event;
		NLMISC::CSmartPtr<const AIVM::CByteCode> Code;
	};

	/// One compiled script: the NPC template fields, the routine schedule
	/// and the handler bytecode blocks, in source order.
	struct SKaiCompiledGroup
	{
		std::string Alias;
		std::string Role;
		bool HasPost;
		std::string Post;
		bool HasSheet;
		std::string Sheet;
		/// NPC-186: `offduty <look sheet>` (guard role only): the civilian
		/// look the guard swaps to in its free-time routine slots.
		bool HasOffDuty;
		std::string OffDutySheet;
		/// NPC-213: `swim <look sheet>` (citizen role only): the bare swim
		/// look the citizen wears while a free-time slot holds it on water.
		bool HasSwim;
		std::string SwimSheet;
		bool AllowFree;
		bool HasRoutine;
		KAI_SCHEDULE::SKaiSchedule Schedule;
		std::vector<SKaiCompiledHandler> Handlers;

		/// File-level `saved` variables (NPC-109), in declaration order: the
		/// runtime seeds and persists them (see KAI_SCRIPT::savedVarKey).
		std::vector<SKaiSavedVar> SavedVars;

		SKaiCompiledGroup() : HasPost(false), HasSheet(false), HasOffDuty(false), HasSwim(false), AllowFree(false), HasRoutine(false) {}
	};

	struct SKaiCompileResult
	{
		SKaiCompiledGroup Group;
		std::vector<SDiagnostic> Diagnostics;

		/// Only error diagnostics reject the script; NPC-111 warnings load it.
		bool ok() const { return !hasErrors(Diagnostics); }
	};

	/// NPC-225: stack balance check for one compiled region (a handler body,
	/// a function or behaviour fragment). The walk simulates what
	/// script_vm.cpp interpretCode does with the region's opcodes: no path
	/// may pop from a stack that does not hold the values, every offset
	/// reachable from two branches must be reached at the same stack depth,
	/// and every path must end the region (EOP or region end) with an empty
	/// stack. An imbalance means the live interpreter would stop the script
	/// with a CScriptStack underflow; compileScript runs this check on every
	/// region so such a script fails at load instead of in live.
	/// Returns false and fills one message per imbalance.
	bool checkKaiRegionStackBalance(const std::vector<size_t> &code, const std::string &regionName,
	                                std::vector<std::string> &errors);

	/// Parse, analyze and compile one v1 script. Syntax and semantic errors
	/// keep their file:line:col diagnostics; routine errors from the
	/// schedule loader are reported at the script routine row position.
	/// A file with errors is rejected as a whole.
	/// worldFlags evaluates `if=` / `unless=` row gates of the routine table
	/// (NPC-62); NULL keeps the loader's default (gated rows are load errors).
	SKaiCompileResult compileScript(const std::string &source, const std::string &fileName,
		const KAI_SCHEDULE::IKaiWorldFlagSource *worldFlags = NULL);

	/// Deterministic text dump of a compiled group: properties, routine
	/// rows and decoded handler bytecode (opcode names, strings, floats and
	/// relative jump offsets, never raw pointer word values). Two groups
	/// with equal dumps hold the same loaded state.
	std::string dumpCompiledGroup(const SKaiCompiledGroup &group);
}

#endif // KAI_SCRIPT_COMPILE_H

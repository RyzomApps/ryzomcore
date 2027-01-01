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

#ifndef KAI_FAUNA_SCRIPTS_H
#define KAI_FAUNA_SCRIPTS_H

#include "nel/misc/types_nl.h"

#include "kai_script_compile.h"

#include <string>
#include <vector>

/*
 * KAI fauna script validation (NPC-236)
 * =====================================
 *
 * A fauna group (CGrpFauna) has a persistent state instance and the fauna
 * driver drives it every tick (CSpawnGroupFauna::update calls
 * getPersistent().updateStateInstance()), so the existing dispatch path
 * reaches a bound script without any change: the fauna timer, event and
 * handler machinery works. What does NOT work is everything the KAI runtime
 * or the natives build on the NPC group classes: the routine controller,
 * behaviours and go, the say/emote/sit/stand verbs, movement, faction,
 * profile, phrase and mission natives, queryEgs and aiAction. Running such
 * code on a fauna group would at best do nothing and at worst crash on a
 * failed dynamic_cast, so a fauna binding must not contain it at all.
 *
 * validateFaunaGroup is that load-time gate. It runs on the compiled group
 * after compileScript succeeded, before the binding exists:
 *
 *   - a routine section is rejected (the schedule controller is NPC-only);
 *   - every NATIVE_CALL opcode must name one of the group-generic natives
 *     (the allowlist in kai_fauna_scripts.cpp; it is the v1 native whitelist
 *     restricted to the natives whose bodies work on any CGroup);
 *   - every FUNCTION and CALL name word starting with "__kai_" is rejected:
 *     behaviour enter/leave sections are lowered to internal functions
 *     __kai_behaviour_<name>_enter/leave that the handler heads carry even
 *     when no `go` is used, so this rejects behaviour/go scripts as a whole
 *     instead of leaving half-working behaviour sections behind. User `fn`
 *     names can never start with __kai_ (reserved-word scan) and plain user
 *     function calls stay allowed.
 *
 * The scan reads the compiled bytecode linearly with the same opcode widths
 * the stack balance checker uses, so it cannot miss a call hidden inside a
 * function or jump target. Any error rejects the script; there is no
 * partial fauna mode.
 */

namespace KAI_FAUNA
{
	/// Validate a compiled script for a fauna group binding. Returns false
	/// and fills one message per rejected construct.
	bool validateFaunaGroup(const KAI_SCRIPT::SKaiCompiledGroup &group, std::vector<std::string> &errors);
}

#endif // KAI_FAUNA_SCRIPTS_H

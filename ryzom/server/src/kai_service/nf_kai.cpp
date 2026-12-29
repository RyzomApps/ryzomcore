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

// NPC-93: the read-only KAI natives. A handler asks the routine layer what
// it decided for this NPC; no value is stored here, see nf_kai.h and
// doc/kai_script_format.md section 6.5. On a group without KAI binding every
// native answers empty / 0.

#include	"stdpch.h"

#include "nf_kai.h"

#include "script_compiler.h"

#include "ai_grp_npc.h"
#include "ai_instance.h"

#include "kai_script_runtime.h"

using std::string;
using namespace NLMISC;
using namespace AIVM;

namespace
{
	// Routine controller of the KAI binding this state instance's group has,
	// NULL for an unbound group or a foreign context.
	const KAI_SCHEDULE::CKaiRoutineController *kaiRoutineFor(CStateInstance *si)
	{
		if (!si)
			return NULL;
		CGroup *group = si->getGroup();
		if (!group)
			return NULL;
		CAIInstance *instance = group->getAIInstance();
		if (!instance)
			return NULL;
		return KAI_RUNTIME::CKaiScriptRuntime::instance().routineController(instance->getInstanceNumber(), group->getAlias());
	}
}

//////////////////////////////////////////////////////////////////////////////
// KAI routine natives (NPC-93)                                             //
//////////////////////////////////////////////////////////////////////////////

//----------------------------------------------------------------------------
/** @page code

@subsection kaiActivity__s

Name of the routine activity the NPC is scheduled for right now

Arguments: () -> s(activity)
@return one of `work`, `eat`, `chat`, `wander`, `look`, `sleep`; empty in a
gap, while interrupted and on a stay fallback

@code
()kaiActivity(); // "work" during a work slot, "" in the night gap
@endcode

*/
void kaiActivity__s(CStateInstance *si, CScriptStack &stack)
{
	string value;
	const KAI_SCHEDULE::CKaiRoutineController *controller = kaiRoutineFor(si);
	if (controller != NULL)
		value = KAI_NF::kaiActivityValue(*controller);
	stack.push(value);
}

//----------------------------------------------------------------------------
/** @page code

@subsection kaiSlotRemaining__f

Ticks until the end of the current routine slot

Arguments: () -> f(ticks)
@return schedule ticks (30 per Ryzom minute, see kai_schedule.h); 0 outside
a slot. A jittered boundary shifts the real transition, the count stays
against the table's slot end.

@code
if(()kaiSlotRemaining() < 300) { ... } // less than 10 schedule minutes left
@endcode

*/
void kaiSlotRemaining__f(CStateInstance *si, CScriptStack &stack)
{
	float value = 0.0f;
	const KAI_SCHEDULE::CKaiRoutineController *controller = kaiRoutineFor(si);
	if (controller != NULL)
		value = (float)KAI_NF::kaiSlotRemainingValue(*controller, KAI_RUNTIME::CKaiScriptRuntime::currentRyzomTick());
	stack.push(value);
}

//----------------------------------------------------------------------------
/** @page code

@subsection kaiIsInGap__f

True when the routine has no row to run right now

Arguments: () -> f(0|1)
@return 1 when the NPC is neither in a slot nor interrupted

*/
void kaiIsInGap__f(CStateInstance *si, CScriptStack &stack)
{
	const KAI_SCHEDULE::CKaiRoutineController *controller = kaiRoutineFor(si);
	stack.push(controller != NULL && KAI_NF::kaiIsInGapValue(*controller) ? 1.0f : 0.0f);
}

//----------------------------------------------------------------------------
/** @page code

@subsection kaiIsInterrupted__f

True while a higher-priority activity (combat, dialogue) holds the NPC

Arguments: () -> f(0|1)

*/
void kaiIsInterrupted__f(CStateInstance *si, CScriptStack &stack)
{
	const KAI_SCHEDULE::CKaiRoutineController *controller = kaiRoutineFor(si);
	stack.push(controller != NULL && KAI_NF::kaiIsInterruptedValue(*controller) ? 1.0f : 0.0f);
}

//----------------------------------------------------------------------------
/** @page code

@subsection kaiDayType__s

Day type the routine layer applies to the current Ryzom day

Arguments: () -> s(dayType)
@return `festival` on the festival weekday of the Ryzom week, `workday` on
all other days

*/
void kaiDayType__s(CStateInstance *si, CScriptStack &stack)
{
	string value;
	const KAI_SCHEDULE::CKaiRoutineController *controller = kaiRoutineFor(si);
	if (controller != NULL)
		value = KAI_NF::kaiDayTypeValue(controller->ryzomDay());
	stack.push(value);
}

//----------------------------------------------------------------------------
/** @page code

@subsection kaiSeason__f

Season of the current Ryzom day in the KAI convention

Arguments: () -> f(season)
@return 1 spring, 2 summer, 3 autumn, 4 winter (90-day seasons counted from
the Ryzom day number, see kai_ambient.h; the same basis as kaiDayType)

*/
void kaiSeason__f(CStateInstance *si, CScriptStack &stack)
{
	float value = 0.0f;
	const KAI_SCHEDULE::CKaiRoutineController *controller = kaiRoutineFor(si);
	if (controller != NULL)
		value = (float)KAI_NF::kaiSeasonValue(controller->ryzomDay());
	stack.push(value);
}

//----------------------------------------------------------------------------
/** @page code

@subsection kaiRole__s

Routine role of the NPC

Arguments: () -> s(role)
@return `npc`, `merchant`, `guard`, `giver` or `trainer` (the `role`
property of the group)

*/
void kaiRole__s(CStateInstance *si, CScriptStack &stack)
{
	string value;
	const KAI_SCHEDULE::CKaiRoutineController *controller = kaiRoutineFor(si);
	if (controller != NULL)
		value = KAI_NF::kaiRoleValue(*controller);
	stack.push(value);
}

//----------------------------------------------------------------------------
/** @page code

@subsection kaiIsBackstage__f

True while the scheduling district of the NPC is backstage (NPC-69)

Arguments: () -> f(0|1)
@return 1 when the district the NPC is registered in holds no players; an
NPC without a district is never backstage

*/
void kaiIsBackstage__f(CStateInstance *si, CScriptStack &stack)
{
	bool value = false;
	if (si != NULL)
	{
		CGroup *group = si->getGroup();
		if (group != NULL)
		{
			CAIInstance *instance = group->getAIInstance();
			if (instance != NULL)
				value = KAI_NF::kaiIsBackstageValue(instance->kaiScheduleRunner(), group->getAlias());
		}
	}
	stack.push(value ? 1.0f : 0.0f);
}

//////////////////////////////////////////////////////////////////////////////
//	Register List
//////////////////////////////////////////////////////////////////////////////

std::map<std::string, FScrptNativeFunc> nfGetKaiNativeFunctions()
{
	std::map<std::string, FScrptNativeFunc> functions;
	
#define REGISTER_NATIVE_FUNC(cont, func) cont.insert(std::make_pair(std::string(#func), &func))

	REGISTER_NATIVE_FUNC(functions, kaiActivity__s);
	REGISTER_NATIVE_FUNC(functions, kaiSlotRemaining__f);
	REGISTER_NATIVE_FUNC(functions, kaiIsInGap__f);
	REGISTER_NATIVE_FUNC(functions, kaiIsInterrupted__f);
	REGISTER_NATIVE_FUNC(functions, kaiDayType__s);
	REGISTER_NATIVE_FUNC(functions, kaiSeason__f);
	REGISTER_NATIVE_FUNC(functions, kaiRole__s);
	REGISTER_NATIVE_FUNC(functions, kaiIsBackstage__f);

	return functions;
}

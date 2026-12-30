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
#include "ai_player.h"

#include "kai_script_runtime.h"
#include "kai_witness.h"

using std::string;
using namespace NLMISC;
using namespace AIVM;
using namespace AICOMP;

// Player of the player_* event that is running (npc_ai_service, same extern
// the script runtime reads); NULL outside such an event.
extern NLMISC::CRefPtr<CBotPlayer> TempPlayer;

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

//----------------------------------------------------------------------------
/** @page code

@subsection kaiIsOnPatrol__f

True while the group has an active KAI patrol (NPC-134)

Arguments: () -> f(0|1)
@return 1 while the group's KAI binding has an active patrol, 0 otherwise
(no binding, no patrol file, not registered, on break/watch/scene)

*/
void kaiIsOnPatrol__f(CStateInstance *si, CScriptStack &stack)
{
	bool value = false;
	if (si != NULL)
	{
		CGroup *group = si->getGroup();
		if (group != NULL)
		{
			CAIInstance *instance = group->getAIInstance();
			if (instance != NULL)
			{
				value = KAI_NF::kaiIsOnPatrolValue(
					KAI_RUNTIME::CKaiScriptRuntime::instance().isGroupOnPatrol(
						instance->getInstanceNumber(), group->getAlias()));
			}
		}
	}
	stack.push(value ? 1.0f : 0.0f);
}

//----------------------------------------------------------------------------
/** @page code

@subsection kaiPlayerTone__f

Tone of the NPC's memory of the player who is clicking it (NPC-172)

Arguments: () -> f(tone)
@return -1 when this NPC remembers the player as hostile, 1 when it remembers
the player as friendly, 0 between those bounds; 0 outside a player event, for a
group without KAI binding, and while gossip (NPC-67) or witness memory (NPC-101)
is switched off

The value is the tone of the NPC's own gossip digest, decayed to now: what the
NPC saw itself and what its neighbours retold it (NPC-87), so a guard keeps a
disturbance longer than a citizen. The bounds are KAI_WITNESS_HOSTILE_SCORE and
KAI_WITNESS_FRIENDLY_SCORE of kai_witness.h, the same bounds the danger, guard
and greeting gates use. Like `getCurrentPlayerEid` the native is only valid in a
`player_*` event: it reads the player of the running interaction and stores
nothing.

@code
if (()kaiPlayerTone() < 0) { ... }   // this NPC remembers what the player did
if (()kaiPlayerTone() > 0) { ... }   // this NPC knows the player well
@endcode

*/
void kaiPlayerTone__f(CStateInstance *si, CScriptStack &stack)
{
	sint32 tone = 0;
	if (si != NULL && TempPlayer != NULL)
	{
		CGroup *group = si->getGroup();
		CAIInstance *instance = group != NULL ? group->getAIInstance() : NULL;
		if (instance != NULL)
		{
			const uint32 playerIndex = (uint32)TempPlayer->dataSetRow().getIndex();
			tone = KAI_WITNESS::toneOf(KAI_RUNTIME::CKaiScriptRuntime::instance().playerWitnessScore(
				instance->getInstanceNumber(), group->getAlias(), playerIndex,
				KAI_RUNTIME::CKaiScriptRuntime::currentRyzomTick()));
		}
	}
	stack.push((float)tone);
}

//----------------------------------------------------------------------------
/** @page code

@subsection kaiChance_f_f

Day-stable coin flip: the same NPC answers the same way all day (NPC-94)

Arguments: (p) -> f(0|1)
@param[in] p chance of the decision happening, 0..1
@return 1 when the NPC's day roll falls below p

The roll is `kaiDayHash(alias, ryzomDay, salt)` on the script stream, nothing
is stored: after a restart or a respawn the answer of the day is the same, the
next day gives a new one. Salt 0 is fixed for this native, so every
`kaiChance` call of one NPC answers the same question on one day; use
`kaiRoll` for independent decisions.

@code
if (()kaiChance(0.3)) { ... } // 30 % of the days, the same call repeats
@endcode

*/
void kaiChance_f_f(CStateInstance *si, CScriptStack &stack)
{
	const float p = stack.top();
	const KAI_SCHEDULE::CKaiRoutineController *controller = kaiRoutineFor(si);
	const bool hit = controller != NULL
		&& KAI_NF::kaiChanceValue(controller->alias(), controller->ryzomDay(), KAI_NF::KAI_SCRIPT_SALT_CHANCE, p);
	stack.top() = hit ? 1.0f : 0.0f;
}

//----------------------------------------------------------------------------
/** @page code

@subsection kaiRandom_ff_f

Day-stable integer pick between two bounds (NPC-94)

Arguments: (a, b) -> f(value)
@param[in] a lower bound
@param[in] b upper bound
@return an integer in [a, b] for this NPC and Ryzom day; bounds are truncated
to integers and swapped when given the wrong way round

@code
@pos = ()kaiRandom(0, 2); // same pick all day, another one tomorrow
@endcode

*/
void kaiRandom_ff_f(CStateInstance *si, CScriptStack &stack)
{
	const float b = stack.top();
	stack.pop();
	const float a = stack.top();
	const KAI_SCHEDULE::CKaiRoutineController *controller = kaiRoutineFor(si);
	stack.top() = controller != NULL
		? KAI_NF::kaiRandomValue(controller->alias(), controller->ryzomDay(), KAI_NF::KAI_SCRIPT_SALT_RANDOM, a, b)
		: a;
}

//----------------------------------------------------------------------------
/** @page code

@subsection kaiRoll_ff_f

Day-stable decision with its own salt (NPC-94)

Arguments: (salt, p) -> f(0|1)
@param[in] salt 0..65535, one per decision of the script; salts above the
range wrap, salt 0 and 1 are the fixed salts of `kaiChance` and `kaiRandom`
@param[in] p chance of the decision happening, 0..1
@return 1 when the roll of this salt falls below p

Two different salts on one day are independent decisions; the same salt always
repeats. Nothing is stored.

@code
if (()kaiRoll(2, 0.5)) { ... } // coin flip, independent from kaiChance
@endcode

*/
void kaiRoll_ff_f(CStateInstance *si, CScriptStack &stack)
{
	const float p = stack.top();
	stack.pop();
	const uint32 saltValue = (uint32)(float)stack.top();
	const KAI_SCHEDULE::CKaiRoutineController *controller = kaiRoutineFor(si);
	const bool hit = controller != NULL
		&& KAI_NF::kaiChanceValue(controller->alias(), controller->ryzomDay(),
			(uint16)(saltValue % (KAI_NF::KAI_SCRIPT_MAX_SALT + 1)), p);
	stack.top() = hit ? 1.0f : 0.0f;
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
	REGISTER_NATIVE_FUNC(functions, kaiIsOnPatrol__f);
	REGISTER_NATIVE_FUNC(functions, kaiPlayerTone__f);
	REGISTER_NATIVE_FUNC(functions, kaiChance_f_f);
	REGISTER_NATIVE_FUNC(functions, kaiRandom_ff_f);
	REGISTER_NATIVE_FUNC(functions, kaiRoll_ff_f);

	return functions;
}

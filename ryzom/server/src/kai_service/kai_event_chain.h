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

#ifndef KAI_EVENT_CHAIN_H
#define KAI_EVENT_CHAIN_H

#include "nel/misc/types_nl.h"

#include "kai_schedule.h"

#include <map>
#include <string>
#include <vector>

class CAIScriptDataManager;

/*
 * KAI event chain prototype (NPC-63)
 * ==================================
 *
 * One small region table is one looping state machine (a GW2-style event
 * chain): the chain sits in a state (hidden, active, success, fail) and a
 * trigger moves it to the next state. It is a prototype for one region, not
 * a general system: the state set is fixed to the four names of the phase
 * file, a chain is registered by hand and there is no chain language beyond
 * the table below.
 *
 * The four trigger kinds of a rule:
 *   - event=<0..9>  a group user event; the integrator forwards the group's
 *                   `trigger_event_n` (kai script verb) to fireEvent().
 *                   Slot 9 belongs to the schedule runner (KAI_USER_EVENT_SLOT)
 *                   and 8 to the patrol runner, so region chains use 0..7 in
 *                   practice; 9 is accepted for a chain that has no schedule.
 *   - var=<name>    a chain group variable was written; setVariable() writes
 *                   it into the existing persistence (CAIScriptDataManager,
 *                   key `<chain name>:<var name>`, so scripts read and write
 *                   the same value through dataGetVar / dataSetVar) and
 *                   variableChanged() reports a write done elsewhere.
 *   - timer=<ticks> KAI ticks after the chain entered the rule's state
 *                   (update() fires it; a guard that fails re-arms the timer
 *                   with the same delay).
 * A rule may carry `if=<flag>` / `unless=<flag>` guards, the NPC-62 world
 * state flags evaluated through KAI_SCHEDULE::IKaiWorldFlagSource.
 *
 * Looping is a property of the rule set, not a mechanism: the last state has
 * a rule back to an earlier one (usually `timer` to hidden), so the chain
 * runs again.
 *
 * Table file format (parseChain), one chain per file:
 *
 *   - blank lines and text from '#' to the end of the line are comments
 *   - first content line names the chain:
 *
 *         chain ; name
 *
 *     name     chain and variable-set name (KAI_SCHEDULE::validFlagName:
 *              schedule characters without ':')
 *
 *   - then 1..KAI_CHAIN_MAX_RULES rule rows, fields separated by ';':
 *
 *         from ; trigger ; to [ ; guard ]
 *
 *     from, to hidden | active | success | fail, from != to
 *     trigger  event=<0..9> | var=<name> | timer=<1..KAI_CHAIN_MAX_TIMER_TICKS>
 *     guard    if=<flag> | unless=<flag> (flag name rule as chain name)
 *
 *   - fields are trimmed of spaces and tabs around their value
 *
 * Example (forge district, loops through hidden -> active -> outcome ->
 * hidden; a capture script writes forge_district:forge_captured):
 *
 *     chain;forge_district
 *     hidden ; event=0 ; active
 *     active ; event=1 ; success
 *     active ; event=2 ; fail
 *     active ; var=forge_captured ; fail
 *     success ; timer=1800 ; hidden ; unless=district_frozen
 *     fail ; timer=3600 ; hidden
 *
 * Validation (parser rejects the whole file, error names file and line):
 *   - exactly one chain line, 1..KAI_CHAIN_MAX_RULES rule rows
 *   - state, trigger, var and guard names valid, timer ticks in range
 *   - no self transition, no two rules with the same (from, trigger):
 *     one trigger moves a state to at most one other state
 *
 * CKaiEventChains runs the registered chains of one KAI instance. A state is
 * small (one uint8 per chain), pending work is at most one timer per chain,
 * and update() walks the registered chains: with one chain per region the
 * scan is trivial, which is acceptable for a prototype (a general system
 * would need the wake heap of the schedule runner). Transitions fire the
 * stored callback with (chain id, old state, new state); the integrator maps
 * them to group user events, `say` lines or schedule gates. The callback must
 * not call back into the runner.
 */

namespace KAI_EVENT_CHAIN
{
	/// Chain states of the prototype (phase file names, fixed set).
	enum EKaiChainState : uint8
	{
		KAI_CHAIN_HIDDEN = 0,
		KAI_CHAIN_ACTIVE,
		KAI_CHAIN_SUCCESS,
		KAI_CHAIN_FAIL,
		KAI_CHAIN_STATE_COUNT
	};

	/// Rule trigger kinds.
	enum EKaiChainTrigger : uint8
	{
		KAI_CHAIN_TRIGGER_EVENT = 0, // group user event 0..9
		KAI_CHAIN_TRIGGER_VAR,       // chain group variable written
		KAI_CHAIN_TRIGGER_TIMER,     // ticks since entering the rule state
		KAI_CHAIN_TRIGGER_COUNT
	};

	const uint8 KAI_CHAIN_MAX_EVENT_INDEX = 9;         // trigger_event_0..9
	// User event slot fired on the target group when a chain changes state
	// (NPC-63b). Slots 9..5 belong to schedule, patrol, scene, guard post and
	// reactions.
	const uint8 KAI_USER_EVENT_CHAIN = 4;
	const uint16 KAI_CHAIN_MAX_RULES = 64;
	const uint32 KAI_CHAIN_MAX_TIMER_TICKS = 43200;    // one Ryzom day

	/// Name of a chain state as used in the table text ("hidden", ...).
	const char *stateName(uint8 state);
	/// Parse a state name; false if unknown.
	bool stateFromName(const std::string &name, uint8 &state);

	/// One rule row of a chain table.
	struct SKaiChainRule
	{
		uint8 From;            // EKaiChainState
		uint8 To;              // EKaiChainState
		uint8 Trigger;         // EKaiChainTrigger
		uint8 EventIndex;      // TRIGGER_EVENT: 0..KAI_CHAIN_MAX_EVENT_INDEX
		uint32 TimerTicks;     // TRIGGER_TIMER: 1..KAI_CHAIN_MAX_TIMER_TICKS
		std::string TriggerVar;// TRIGGER_VAR: variable name
		std::string GuardName; // guard flag name (NPC-62 world state flag)
		bool HasGuard;         // if= / unless= present
		bool GuardSet;         // true: if=<flag>, false: unless=<flag>
	};

	/// One parsed and validated chain table.
	struct SKaiRegionChain
	{
		std::string Name;              // chain name (validFlagName)
		std::vector<SKaiChainRule> Rules;
		bool HasGuardedRules;         // any rule carries a guard
	};

	/// Parse and validate one chain table from text. On failure `error` holds
	/// "<source>:<line>: <message>" (or "line <line>: <message>" without source).
	bool parseChain(const std::string &text, const std::string &sourceName, SKaiRegionChain &out, std::string &error);

	/// Per-instance chain runner. Callbacks fire synchronously from
	/// registerChain / fireEvent / setVariable / variableChanged / update;
	/// the callback must not call back into the runner.
	class CKaiEventChains
	{
	public:
		/// oldState and newState are EKaiChainState values.
		typedef void (*TChainCallback)(void *context, uint32 chainId, uint8 oldState, uint8 newState);

		/// `vars` stores chain group variables in the existing AI script data
		/// persistence (never owned; NULL: setVariable fails, variableChanged
		/// still evaluates the rules against the caller's write). Used by the
		/// tests with a CAIScriptDataManager built on the stack (its
		/// constructor does not ask the backup service for the variable file,
		/// getInstance() does).
		explicit CKaiEventChains(CAIScriptDataManager *vars = NULL);

		/// Attach the variable store after construction (runtime wiring).
		void setVars(CAIScriptDataManager *vars) { _Vars = vars; }

		void setCallback(TChainCallback callback, void *context) { _Callback = callback; _Context = context; }

		/// Register a parsed chain (it must stay alive); chain ids start at 1,
		/// 0 is invalid. The chain starts in `startState` and its state timer
		/// (if any) is armed at nowTick + ticks. A chain with guarded rules
		/// needs a flag source (NPC-62): without one the registration fails
		/// with 0. Re-registering the same pointer replaces the state.
		uint32 registerChain(const SKaiRegionChain *chain, uint64 nowTick,
			const KAI_SCHEDULE::IKaiWorldFlagSource *flags = NULL, uint8 startState = KAI_CHAIN_HIDDEN);

		/// Remove a chain; its pending timer is dropped.
		void unregisterChain(uint32 chainId);

		bool isRegistered(uint32 chainId) const;
		size_t registeredCount() const { return _Chains.size(); }

		/// Current state; KAI_CHAIN_STATE_COUNT for an unknown chain id.
		uint8 stateOf(uint32 chainId) const;

		/// The group fired `trigger_event_n` (integrator forward from the group
		/// script or another source): evaluate the event rules of the current
		/// state. Returns true when the chain moved.
		bool fireEvent(uint32 chainId, uint8 eventIndex, uint64 nowTick);

		/// Write a chain group variable into the persistence (key
		/// `<chain name>:<var name>`) and evaluate the var rules of the
		/// current state. False without a variable store or on an invalid
		/// variable name; returns true when the chain moved.
		bool setVariable(uint32 chainId, const std::string &varName, const std::string &value, uint64 nowTick);

		/// A chain variable was written elsewhere (script dataSetVar): evaluate
		/// the var rules of the current state.
		bool variableChanged(uint32 chainId, const std::string &varName, uint64 nowTick);

		/// Stored value of a chain variable; "" when unset or without a store.
		std::string variableValue(uint32 chainId, const std::string &varName) const;

		/// Advance to nowTick: fire due chain timers (guard re-arm on a failed
		/// guard). Returns true when at least one chain moved.
		bool update(uint64 nowTick);

	private:
		struct SChain
		{
			const SKaiRegionChain *Chain;
			const KAI_SCHEDULE::IKaiWorldFlagSource *Flags;
			uint8 State;
			uint64 TimerDueTick; // 0 = no pending timer (one timer rule per state)
		};

		CAIScriptDataManager *_Vars;
		std::map<uint32, SChain> _Chains;
		uint32 _NextChainId;
		TChainCallback _Callback;
		void *_Context;

		SChain *findChain(uint32 chainId);
		const SKaiChainRule *timerRuleOf(const SKaiRegionChain &chain, uint8 state) const;
		bool guardPasses(const SChain &chain, const SKaiChainRule &rule) const;
		void armTimer(SChain &chain, uint64 nowTick);
		void transition(SChain &chain, uint32 chainId, uint8 toState, uint64 nowTick);
		bool tryRules(SChain &chain, uint32 chainId, uint8 triggerKind, uint8 eventIndex,
			const std::string &varName, uint64 nowTick);
	};
}

#endif // KAI_EVENT_CHAIN_H

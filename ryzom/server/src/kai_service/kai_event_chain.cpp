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

#include "stdpch.h"

#include "kai_event_chain.h"

#include "ai_script_data_manager.h"

using namespace std;
using namespace NLMISC;

namespace KAI_EVENT_CHAIN
{

static string trimField(string field)
{
	size_t begin = field.find_first_not_of(" \t\r");
	if (begin == string::npos)
		return "";
	size_t end = field.find_last_not_of(" \t\r");
	return field.substr(begin, end - begin + 1);
}

static string lineError(const string &sourceName, size_t lineNumber, const string &message)
{
	if (sourceName.empty())
		return "line " + toString(lineNumber) + ": " + message;
	return sourceName + ":" + toString(lineNumber) + ": " + message;
}

static bool parseNumber(const string &text, uint32 &value, uint32 maxValue)
{
	if (text.empty() || text.size() > 10)
		return false;
	uint64 result = 0;
	for (size_t i = 0; i < text.size(); ++i)
	{
		const char c = text[i];
		if (c < '0' || c > '9')
			return false;
		result = result * 10 + (uint64)(c - '0');
		if (result > maxValue)
			return false;
	}
	value = (uint32)result;
	return true;
}

const char *stateName(uint8 state)
{
	switch (state)
	{
	case KAI_CHAIN_HIDDEN: return "hidden";
	case KAI_CHAIN_ACTIVE: return "active";
	case KAI_CHAIN_SUCCESS: return "success";
	case KAI_CHAIN_FAIL: return "fail";
	default: return "?";
	}
}

bool stateFromName(const string &name, uint8 &state)
{
	if (name == "hidden") state = KAI_CHAIN_HIDDEN;
	else if (name == "active") state = KAI_CHAIN_ACTIVE;
	else if (name == "success") state = KAI_CHAIN_SUCCESS;
	else if (name == "fail") state = KAI_CHAIN_FAIL;
	else return false;
	return true;
}

// A rule trigger as text, for the duplicate-rule error message.
static string triggerText(const SKaiChainRule &rule)
{
	switch (rule.Trigger)
	{
	case KAI_CHAIN_TRIGGER_EVENT: return "event=" + toString((uint32)rule.EventIndex);
	case KAI_CHAIN_TRIGGER_VAR: return "var=" + rule.TriggerVar;
	case KAI_CHAIN_TRIGGER_TIMER: return "timer=" + toString(rule.TimerTicks);
	default: return "?";
	}
}

bool parseChain(const string &text, const string &sourceName, SKaiRegionChain &out, string &error)
{
	out = SKaiRegionChain();
	out.HasGuardedRules = false;

	size_t lineNumber = 0;
	size_t pos = 0;
	bool chainLineGiven = false;
	while (pos < text.size())
	{
		++lineNumber;
		size_t lineEnd = text.find('\n', pos);
		string line = text.substr(pos, lineEnd == string::npos ? string::npos : lineEnd - pos);
		pos = lineEnd == string::npos ? text.size() : lineEnd + 1;
		if (!line.empty() && line[line.size() - 1] == '\r')
			line.erase(line.size() - 1);

		const size_t comment = line.find('#');
		if (comment != string::npos)
			line.erase(comment);
		if (trimField(line).empty())
			continue;

		vector<string> fields;
		size_t fieldPos = 0;
		while (true)
		{
			size_t sep = line.find(';', fieldPos);
			fields.push_back(trimField(line.substr(fieldPos, sep == string::npos ? string::npos : sep - fieldPos)));
			if (sep == string::npos)
				break;
			fieldPos = sep + 1;
		}

		if (fields[0] == "chain")
		{
			if (chainLineGiven)
			{
				error = lineError(sourceName, lineNumber, "duplicate chain line (one chain per file)");
				return false;
			}
			if (fields.size() != 2)
			{
				error = lineError(sourceName, lineNumber, "expected 'chain;<name>'");
				return false;
			}
			if (!KAI_SCHEDULE::validFlagName(fields[1]))
			{
				error = lineError(sourceName, lineNumber, "invalid chain name '" + fields[1] + "'");
				return false;
			}
			out.Name = fields[1];
			chainLineGiven = true;
			continue;
		}

		if (!chainLineGiven)
		{
			error = lineError(sourceName, lineNumber, "chain line 'chain;<name>' must come first");
			return false;
		}
		if (out.Rules.size() >= KAI_CHAIN_MAX_RULES)
		{
			error = lineError(sourceName, lineNumber, "more than " + toString((uint32)KAI_CHAIN_MAX_RULES) + " rules");
			return false;
		}
		if (fields.size() != 3 && fields.size() != 4)
		{
			error = lineError(sourceName, lineNumber, "expected 'from;trigger;to' or 'from;trigger;to;guard'");
			return false;
		}

		SKaiChainRule rule;
		rule.EventIndex = 0;
		rule.TimerTicks = 0;
		rule.HasGuard = false;
		rule.GuardSet = false;
		if (!stateFromName(fields[0], rule.From))
		{
			error = lineError(sourceName, lineNumber, "invalid state '" + fields[0] + "' (hidden|active|success|fail)");
			return false;
		}
		if (!stateFromName(fields[2], rule.To))
		{
			error = lineError(sourceName, lineNumber, "invalid state '" + fields[2] + "' (hidden|active|success|fail)");
			return false;
		}
		if (rule.From == rule.To)
		{
			error = lineError(sourceName, lineNumber, string("self transition in state '") + stateName(rule.From) + "'");
			return false;
		}

		if (fields[1].compare(0, 6, "event=") == 0)
		{
			uint32 index;
			if (!parseNumber(fields[1].substr(6), index, KAI_CHAIN_MAX_EVENT_INDEX))
			{
				error = lineError(sourceName, lineNumber, "invalid event trigger '" + fields[1] + "' (event=0.." + toString((uint32)KAI_CHAIN_MAX_EVENT_INDEX) + ")");
				return false;
			}
			rule.Trigger = KAI_CHAIN_TRIGGER_EVENT;
			rule.EventIndex = (uint8)index;
		}
		else if (fields[1].compare(0, 4, "var=") == 0)
		{
			const string varName = fields[1].substr(4);
			if (!KAI_SCHEDULE::validFlagName(varName))
			{
				error = lineError(sourceName, lineNumber, "invalid variable name '" + varName + "'");
				return false;
			}
			rule.Trigger = KAI_CHAIN_TRIGGER_VAR;
			rule.TriggerVar = varName;
		}
		else if (fields[1].compare(0, 6, "timer=") == 0)
		{
			uint32 ticks;
			if (!parseNumber(fields[1].substr(6), ticks, KAI_CHAIN_MAX_TIMER_TICKS) || ticks == 0)
			{
				error = lineError(sourceName, lineNumber, "invalid timer trigger '" + fields[1] + "' (timer=1.." + toString(KAI_CHAIN_MAX_TIMER_TICKS) + ")");
				return false;
			}
			rule.Trigger = KAI_CHAIN_TRIGGER_TIMER;
			rule.TimerTicks = ticks;
		}
		else
		{
			error = lineError(sourceName, lineNumber, "invalid trigger '" + fields[1] + "' (event=<0..9>|var=<name>|timer=<ticks>)");
			return false;
		}

		if (fields.size() == 4)
		{
			if (fields[3].compare(0, 3, "if=") == 0)
			{
				rule.HasGuard = true;
				rule.GuardSet = true;
				rule.GuardName = fields[3].substr(3);
			}
			else if (fields[3].compare(0, 7, "unless=") == 0)
			{
				rule.HasGuard = true;
				rule.GuardSet = false;
				rule.GuardName = fields[3].substr(7);
			}
			else
			{
				error = lineError(sourceName, lineNumber, "invalid guard '" + fields[3] + "' (if=<flag>|unless=<flag>)");
				return false;
			}
			if (!KAI_SCHEDULE::validFlagName(rule.GuardName))
			{
				error = lineError(sourceName, lineNumber, "invalid guard flag name '" + rule.GuardName + "'");
				return false;
			}
		}

		for (size_t i = 0; i < out.Rules.size(); ++i)
		{
			const SKaiChainRule &other = out.Rules[i];
			if (other.From == rule.From && other.Trigger == rule.Trigger &&
				(rule.Trigger != KAI_CHAIN_TRIGGER_EVENT || other.EventIndex == rule.EventIndex) &&
				(rule.Trigger != KAI_CHAIN_TRIGGER_VAR || other.TriggerVar == rule.TriggerVar))
			{
				error = lineError(sourceName, lineNumber, "duplicate trigger " + triggerText(rule) +
					" in state '" + stateName(rule.From) + "'");
				return false;
			}
		}

		if (rule.HasGuard)
			out.HasGuardedRules = true;
		out.Rules.push_back(rule);
	}

	if (!chainLineGiven)
	{
		error = "chain line 'chain;<name>' missing";
		return false;
	}
	if (out.Rules.empty())
	{
		error = (sourceName.empty() ? "" : sourceName + ":") + "chain has no rules";
		return false;
	}
	return true;
}

CKaiEventChains::CKaiEventChains(CAIScriptDataManager *vars)
	: _Vars(vars), _NextChainId(1), _Callback(NULL), _Context(NULL)
{
}

CKaiEventChains::SChain *CKaiEventChains::findChain(uint32 chainId)
{
	std::map<uint32, SChain>::iterator it = _Chains.find(chainId);
	return it == _Chains.end() ? NULL : &it->second;
}

const SKaiChainRule *CKaiEventChains::timerRuleOf(const SKaiRegionChain &chain, uint8 state) const
{
	for (size_t i = 0; i < chain.Rules.size(); ++i)
	{
		const SKaiChainRule &rule = chain.Rules[i];
		if (rule.From == state && rule.Trigger == KAI_CHAIN_TRIGGER_TIMER)
			return &rule;
	}
	return NULL;
}

bool CKaiEventChains::guardPasses(const SChain &chain, const SKaiChainRule &rule) const
{
	if (!rule.HasGuard)
		return true;
	// registerChain refuses guarded chains without a flag source.
	const bool set = chain.Flags->isFlagSet(rule.GuardName);
	return rule.GuardSet ? set : !set;
}

void CKaiEventChains::armTimer(SChain &chain, uint64 nowTick)
{
	const SKaiChainRule *rule = timerRuleOf(*chain.Chain, chain.State);
	chain.TimerDueTick = rule != NULL ? nowTick + rule->TimerTicks : 0;
}

void CKaiEventChains::transition(SChain &chain, uint32 chainId, uint8 toState, uint64 nowTick)
{
	const uint8 oldState = chain.State;
	chain.State = toState;
	armTimer(chain, nowTick);
	if (_Callback)
		_Callback(_Context, chainId, oldState, toState);
}

bool CKaiEventChains::tryRules(SChain &chain, uint32 chainId, uint8 triggerKind, uint8 eventIndex,
	const string &varName, uint64 nowTick)
{
	for (size_t i = 0; i < chain.Chain->Rules.size(); ++i)
	{
		const SKaiChainRule &rule = chain.Chain->Rules[i];
		if (rule.From != chain.State || rule.Trigger != triggerKind)
			continue;
		if (triggerKind == KAI_CHAIN_TRIGGER_EVENT && rule.EventIndex != eventIndex)
			continue;
		if (triggerKind == KAI_CHAIN_TRIGGER_VAR && rule.TriggerVar != varName)
			continue;
		if (!guardPasses(chain, rule))
			return false;
		transition(chain, chainId, rule.To, nowTick);
		return true;
	}
	return false;
}

uint32 CKaiEventChains::registerChain(const SKaiRegionChain *chain, uint64 nowTick,
	const KAI_SCHEDULE::IKaiWorldFlagSource *flags, uint8 startState)
{
	if (!chain || startState >= KAI_CHAIN_STATE_COUNT)
		return 0;
	if (chain->HasGuardedRules && flags == NULL)
	{
		nlwarning("KAI chain '%s' has if=/unless= guards but no world state flag source", chain->Name.c_str());
		return 0;
	}
	for (std::map<uint32, SChain>::iterator it = _Chains.begin(); it != _Chains.end(); ++it)
	{
		if (it->second.Chain == chain)
		{
			// Replace: reset the state of this id instead of leaking a second entry.
			it->second.State = startState;
			it->second.Flags = flags;
			armTimer(it->second, nowTick);
			return it->first;
		}
	}
	SChain entry;
	entry.Chain = chain;
	entry.Flags = flags;
	entry.State = startState;
	entry.TimerDueTick = 0;
	const uint32 chainId = _NextChainId++;
	_Chains[chainId] = entry;
	armTimer(_Chains[chainId], nowTick);
	return chainId;
}

void CKaiEventChains::unregisterChain(uint32 chainId)
{
	_Chains.erase(chainId);
}

bool CKaiEventChains::isRegistered(uint32 chainId) const
{
	return _Chains.find(chainId) != _Chains.end();
}

uint8 CKaiEventChains::stateOf(uint32 chainId) const
{
	std::map<uint32, SChain>::const_iterator it = _Chains.find(chainId);
	return it == _Chains.end() ? KAI_CHAIN_STATE_COUNT : it->second.State;
}

bool CKaiEventChains::fireEvent(uint32 chainId, uint8 eventIndex, uint64 nowTick)
{
	if (eventIndex > KAI_CHAIN_MAX_EVENT_INDEX)
		return false;
	SChain *chain = findChain(chainId);
	if (!chain)
		return false;
	return tryRules(*chain, chainId, KAI_CHAIN_TRIGGER_EVENT, eventIndex, "", nowTick);
}

bool CKaiEventChains::setVariable(uint32 chainId, const string &varName, const string &value, uint64 nowTick)
{
	SChain *chain = findChain(chainId);
	if (!chain || !_Vars)
		return false;
	if (varName.empty() || varName.size() > 64 || varName.find(':') != string::npos)
		return false;
	_Vars->setVar(chain->Chain->Name + ":" + varName, value);
	return variableChanged(chainId, varName, nowTick);
}

bool CKaiEventChains::variableChanged(uint32 chainId, const string &varName, uint64 nowTick)
{
	SChain *chain = findChain(chainId);
	if (!chain)
		return false;
	return tryRules(*chain, chainId, KAI_CHAIN_TRIGGER_VAR, 0, varName, nowTick);
}

string CKaiEventChains::variableValue(uint32 chainId, const string &varName) const
{
	std::map<uint32, SChain>::const_iterator it = _Chains.find(chainId);
	if (it == _Chains.end() || !_Vars)
		return "";
	return _Vars->getVar_s(it->second.Chain->Name + ":" + varName);
}

bool CKaiEventChains::update(uint64 nowTick)
{
	bool moved = false;
	for (std::map<uint32, SChain>::iterator it = _Chains.begin(); it != _Chains.end(); ++it)
	{
		SChain &chain = it->second;
		if (chain.TimerDueTick == 0 || chain.TimerDueTick > nowTick)
			continue;
		const SKaiChainRule *rule = timerRuleOf(*chain.Chain, chain.State);
		if (!rule)
		{
			chain.TimerDueTick = 0;
			continue;
		}
		if (!guardPasses(chain, *rule))
		{
			// Guard held the state: re-arm with the same delay.
			chain.TimerDueTick = nowTick + rule->TimerTicks;
			continue;
		}
		transition(chain, it->first, rule->To, nowTick);
		moved = true;
	}
	return moved;
}

} // namespace KAI_EVENT_CHAIN

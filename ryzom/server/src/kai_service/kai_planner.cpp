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

#include "kai_planner.h"

#include "kai_gaze.h"

#include "ai.h"
#include "ai_bot_npc.h"
#include "ai_grp_npc.h"
#include "persistent_spawnable.h"
#include "time_interface.h"

#include "nel/misc/variable.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <vector>

using namespace std;
using namespace NLMISC;

CVariable<bool> KaiPlannerEnabled("kai", "KaiPlannerEnabled",
	"KAI: needs + action planner for showcase NPCs (default off).",
	false, 0, true);
CVariable<uint32> KaiPlannerThinkIntervalTicks("kai", "KaiPlannerThinkIntervalTicks",
	"KAI: ticks between planner evaluations (10 ticks = 1 s).",
	50, 10, true);
CVariable<std::string> KaiPlannerGroups("kai", "KaiPlannerGroups",
	"KAI: comma-separated group aliases the planner may drive (empty = all groups).",
	"", 0, true);
CVariable<bool> KaiPlannerLogDecisions("kai", "KaiPlannerLogDecisions",
	"KAI: log planner action decisions with nlwarning.",
	false, 0, true);

namespace
{
	struct SPlannerNpcState
	{
		KAI_PLANNER::CNeedsPlanner Planner;
		uint32 NextThinkTick;
		bool Initialized;

		SPlannerNpcState()
			: NextThinkTick(0)
			, Initialized(false)
		{
		}
	};

	/// One planner per NPC, keyed like the gaze states. Entries go when the
	/// CVar switch is turned off and when the bot despawns (forgetNpc): a
	/// dataset row is handed to the next spawned NPC, so an entry left behind
	/// would give that NPC the needs and think stagger of the one that died.
	std::map<TDataSetRow, SPlannerNpcState> PlannerStates;

	// KaiPlannerGroups allowlist, re-parsed only when the CVar text changed
	// so a live change takes effect without any polling of the list itself.
	struct SGroupFilter
	{
		std::string Raw;
		bool Parsed;
		bool Restrict; // true when the raw list is not empty
		std::vector<uint32> Aliases;

		SGroupFilter()
			: Parsed(false)
			, Restrict(false)
		{
		}
	};

	SGroupFilter GroupFilter;

	std::string trimWhitespace(const std::string &text)
	{
		const size_t first = text.find_first_not_of(" \t\r\n");
		if (first == std::string::npos)
			return std::string();
		const size_t last = text.find_last_not_of(" \t\r\n");
		return text.substr(first, last - first + 1);
	}

	void refreshGroupFilter()
	{
		const std::string raw = KaiPlannerGroups.get();
		if (GroupFilter.Parsed && raw == GroupFilter.Raw)
			return;
		GroupFilter.Raw = raw;
		GroupFilter.Parsed = true;
		GroupFilter.Aliases.clear();
		GroupFilter.Restrict = !trimWhitespace(raw).empty();
		if (!GroupFilter.Restrict)
			return;
		std::vector<std::string> tokens;
		NLMISC::splitString(raw, ",", tokens);
		for (size_t i = 0; i < tokens.size(); ++i)
		{
			const std::string token = trimWhitespace(tokens[i]);
			if (token.empty())
				continue;
			char *end = NULL;
			const unsigned long value = strtoul(token.c_str(), &end, 10);
			if (end == NULL || *end != '\0')
				nlwarning("KAI planner: ignoring invalid group alias '%s' in KaiPlannerGroups",
					token.c_str());
			else
				GroupFilter.Aliases.push_back((uint32)value);
		}
	}

	bool groupAllowed(uint32 groupAlias)
	{
		if (!GroupFilter.Restrict)
			return true;
		return std::find(GroupFilter.Aliases.begin(), GroupFilter.Aliases.end(), groupAlias)
			!= GroupFilter.Aliases.end();
	}
}

namespace KAI_PLANNER
{

void updateNpc(CSpawnBotNpc &bot, bool playerControlled)
{
	const TDataSetRow row = bot.dataSetRow();
	if (!KaiPlannerEnabled.get())
	{
		std::map<TDataSetRow, SPlannerNpcState>::iterator it = PlannerStates.find(row);
		if (it != PlannerStates.end())
			PlannerStates.erase(it);
		return;
	}
	if (!row.isValid())
		return;

	SPlannerNpcState &state = PlannerStates[row];
	const uint32 now = CTimeInterface::gameCycle();
	const uint32 thinkTicks = std::max<uint32>(10, KaiPlannerThinkIntervalTicks.get());
	if (!state.Initialized)
	{
		state.Initialized = true;
		state.Planner.reset(now);
		state.NextThinkTick = now + (bot.getPersistent().getAlias() % thinkTicks);
	}

	// Needs grow with elapsed game time, so advancing the clock on every
	// update also compensates updates the bot skipped (chat early return).
	// Only the free gate and the allowlist are checked on the think tick.
	state.Planner.advanceTo(now);

	if (!KAI_GAZE::isFree(bot, playerControlled))
		return;

	if (now < state.NextThinkTick)
		return;
	state.NextThinkTick = now + thinkTicks;

	refreshGroupFilter();
	const uint32 groupAlias = bot.getPersistent().grp().getAlias();
	if (!groupAllowed(groupAlias))
		return;

	const bool wasBusy = state.Planner.isBusy();
	const EAction previous = state.Planner.currentAction();
	const EAction action = state.Planner.think(now);
	if (KaiPlannerLogDecisions.get() && action != ActionStandIdle && (!wasBusy || action != previous))
		nlwarning("KAI planner: group %u NPC starts action '%s' (score %.4f)",
			groupAlias, ActionTable[action].Name, state.Planner.scoreOf(action));
}

void forgetNpc(CSpawnBot &bot)
{
	const std::map<TDataSetRow, SPlannerNpcState>::iterator it = PlannerStates.find(bot.dataSetRow());
	if (it != PlannerStates.end())
		PlannerStates.erase(it);
}

} // namespace KAI_PLANNER

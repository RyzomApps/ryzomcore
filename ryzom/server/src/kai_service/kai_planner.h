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

#ifndef KAI_PLANNER_H
#define KAI_PLANNER_H

#include "nel/misc/types_nl.h"

#include <algorithm>

class CSpawnBot;
class CSpawnBotNpc;

/*
 * KAI needs + action planner (NPC-65 prototype)
 * =============================================
 *
 * A small utility-based planner for showcase NPCs. Each planner instance
 * tracks a fixed set of needs whose severity grows with elapsed game time and
 * evaluates a fixed action table every few seconds. The score of an action is
 * severity * weight / cost, so cheap relief wins while a need is mild and the
 * strong relief wins when the need is severe. A running action is only
 * interrupted when another action scores SwitchMargin better (relative
 * hysteresis), and finishing an action relieves the need it satisfies.
 *
 * The core (CNeedsPlanner plus the tables) is pure logic without AIS types so
 * it is unit-testable; it lives inline in this header. The AIS glue
 * updateNpc() in kai_planner.cpp runs one planner per bot and only logs its
 * decisions. Wiring the chosen actions into states or .kai events is a
 * follow-up decision documented in doc/kai_planner.md.
 *
 * Only NPCs that pass the ambient gaze free gate (KAI_GAZE::isFree) take
 * decisions (sitting, fighting, chatting, stunned, player-controlled and
 * watching-attraction NPCs are skipped; their needs keep growing).
 *
 * All tuning lives in CVars in the "kai" group:
 *   KaiPlannerEnabled              master switch (default off)
 *   KaiPlannerThinkIntervalTicks   ticks between evaluations (10 = 1 s)
 *   KaiPlannerGroups               comma-separated group alias numbers,
 *                                  empty = every group
 *   KaiPlannerLogDecisions         log action decisions with nlwarning
 */

namespace KAI_PLANNER
{
	/// Needs tracked by the planner. NeedCount marks "satisfies nothing" in
	/// the action table.
	enum ENeed
	{
		NeedRest,
		NeedHunger,
		NeedThirst,
		NeedSocial,
		NeedBoredom,
		NeedCount
	};

	/// Candidate actions. StandIdle is the fallback when no need scores.
	enum EAction
	{
		ActionStandIdle,
		ActionSitAndRest,
		ActionStretch,
		ActionEat,
		ActionDrink,
		ActionWander,
		ActionGreetPlayer,
		ActionLookAround,
		ActionCount
	};

	struct SNeedDef
	{
		ENeed Need;
		const char *Name;
		float GrowthPerMinute; // severity points added per game minute, capped at 1.0
	};

	struct SActionDef
	{
		EAction Action;
		const char *Name;
		uint32 CostSeconds; // game time the action takes when run to completion
		float Weight;       // desirability multiplier in the score
		ENeed Satisfies;    // need relieved on completion, NeedCount for none
		float Relief;       // severity points removed on completion
	};

	/// Showcase profile for the prototype (a FyRNArag-style citizen NPC).
	/// inline constexpr so the inline planner core below shares one table
	/// instance across translation units.
	inline constexpr SNeedDef NeedTable[NeedCount] =
	{
		{ NeedRest,    "Rest",    0.10f },
		{ NeedHunger,  "Hunger",  0.08f },
		{ NeedThirst,  "Thirst",  0.12f },
		{ NeedSocial,  "Social",  0.06f },
		{ NeedBoredom, "Boredom", 0.15f },
	};

	inline constexpr SActionDef ActionTable[ActionCount] =
	{
		{ ActionStandIdle,   "stand_idle",   5, 0.05f, NeedCount,   0.0f },
		{ ActionSitAndRest,  "sit_and_rest", 20, 1.00f, NeedRest,    0.7f },
		{ ActionStretch,     "stretch",       6, 0.40f, NeedRest,    0.3f },
		{ ActionEat,         "eat",          15, 0.90f, NeedHunger,  0.8f },
		{ ActionDrink,       "drink",         8, 0.80f, NeedThirst,  0.8f },
		{ ActionWander,      "wander",       12, 0.70f, NeedBoredom, 0.6f },
		{ ActionGreetPlayer, "greet_player",  4, 0.60f, NeedSocial,  0.5f },
		{ ActionLookAround,  "look_around",   5, 0.50f, NeedBoredom, 0.4f },
	};

	/// CTimeInterface gameCycle runs at 10 ticks per game second.
	constexpr uint32 TicksPerSecond = 10;

	/// A candidate action must score this much better (relative to the running
	/// action's score) to interrupt it.
	constexpr float SwitchMargin = 0.25f;

	/// Testable planner core: needs, action table scoring, hysteresis and
	/// completion. No AIS types, everything inline in this header so a test
	/// can link it without the AIS service objects.
	class CNeedsPlanner
	{
	public:
		CNeedsPlanner()
		{
			reset(0);
		}

		/// Start from zero severity on all needs and no running action.
		void reset(uint32 nowTick)
		{
			for (uint32 i = 0; i < NeedCount; ++i)
				_Severity[i] = 0.0f;
			_Current = ActionStandIdle;
			_EndTick = 0;
			_LastTick = nowTick;
			_Busy = false;
		}

		/// Grow every need with the elapsed ticks (capped at 1.0) and finish
		/// the running action once its cost time has passed; completion
		/// relieves the need the action satisfies. A clock that jumped
		/// backwards (service restart) just rebases and ends the running
		/// action instead of rewinding severities.
		void advanceTo(uint32 nowTick)
		{
			if (nowTick >= _LastTick)
			{
				const float dtMinutes = float(nowTick - _LastTick) / (float(TicksPerSecond) * 60.0f);
				if (dtMinutes > 0.0f)
				{
					for (uint32 i = 0; i < NeedCount; ++i)
						_Severity[i] = std::min(1.0f, _Severity[i] + NeedTable[i].GrowthPerMinute * dtMinutes);
				}
			}
			else if (_Busy && nowTick < _EndTick)
			{
				_EndTick = nowTick;
			}
			_LastTick = nowTick;
			if (_Busy && nowTick >= _EndTick)
				completeCurrentAction();
		}

		/// score = severity * weight / cost; 0 for actions that satisfy nothing.
		float scoreOf(EAction action) const
		{
			const SActionDef &def = ActionTable[action];
			if (def.Satisfies >= NeedCount)
				return 0.0f;
			const float severity = _Severity[def.Satisfies];
			if (severity <= 0.0f)
				return 0.0f;
			return severity * def.Weight / float(def.CostSeconds);
		}

		/// Evaluate the action table. When idle, start the best action (the
		/// idle fallback when nothing scores). When busy, switch only if a
		/// candidate scores SwitchMargin better. Returns the action now run.
		EAction think(uint32 nowTick)
		{
			advanceTo(nowTick);

			EAction best = ActionStandIdle;
			float bestScore = 0.0f;
			for (uint32 i = 0; i < ActionCount; ++i)
			{
				const float score = scoreOf(EAction(i));
				if (score > bestScore)
				{
					bestScore = score;
					best = EAction(i);
				}
			}

			if (!_Busy)
			{
				startAction(best, nowTick);
			}
			else if (best != _Current && bestScore > scoreOf(_Current) * (1.0f + SwitchMargin))
			{
				startAction(best, nowTick);
			}
			return _Current;
		}

		bool isBusy() const { return _Busy; }
		EAction currentAction() const { return _Current; }
		uint32 actionEndTick() const { return _EndTick; }

		float severity(ENeed need) const { return _Severity[need]; }
		void setSeverity(ENeed need, float value)
		{
			_Severity[need] = std::min(1.0f, std::max(0.0f, value));
		}

	private:
		void startAction(EAction action, uint32 nowTick)
		{
			_Current = action;
			if (action == ActionStandIdle)
			{
				// The idle fallback is not a timed action: it ends at once so
				// a scored action can start at the next think without waiting
				// out a cost.
				_Busy = false;
				_EndTick = nowTick;
			}
			else
			{
				_Busy = true;
				_EndTick = nowTick + ActionTable[action].CostSeconds * TicksPerSecond;
			}
		}

		void completeCurrentAction()
		{
			const SActionDef &def = ActionTable[_Current];
			if (def.Satisfies < NeedCount)
				_Severity[def.Satisfies] = std::max(0.0f, _Severity[def.Satisfies] - def.Relief);
			_Busy = false;
			_Current = ActionStandIdle;
		}

		float _Severity[NeedCount];
		EAction _Current;
		uint32 _EndTick;
		uint32 _LastTick;
		bool _Busy;
	};

	/// Update one NPC. Called every time the bot update runs; the planner is
	/// gated internally by KaiPlannerEnabled, the group allowlist and the
	/// gaze free gate. playerControlled is false when no player steers the
	/// bot.
	void updateNpc(CSpawnBotNpc &bot, bool playerControlled);

	/// Drop the planner state of a bot that left its group for good, called
	/// from the despawn hook of CSpawnBot. A dataset row is given to the next
	/// spawned NPC, so its state has to go with the bot that used it.
	void forgetNpc(CSpawnBot &bot);
}

#endif // KAI_PLANNER_H

# KAI needs + action planner (NPC-65 prototype)

Code: `kai_planner.h` (testable core, inline) + `kai_planner.cpp` (AIS glue, CVars).
Hook: `CSpawnBotNpc::update()` calls `KAI_PLANNER::updateNpc` after the gaze hook.
Tests: `tests/kai_planner_test.cpp` (`ryzom_kai_planner_test`, core only, links `NeL::misc`).

## Design

- Per-NPC `CNeedsPlanner`: 5 needs (Rest, Hunger, Thirst, Social, Boredom),
  severity grows per game minute (gameCycle = 10 ticks/s), capped at 1.0.
- Showcase action table of 8 actions (FyRNArag-style citizen): score =
  `severity * weight / cost`, so cheap relief wins while mild, strong relief
  wins when severe. StandIdle is the untimed fallback at zero severity.
- Hysteresis: a running action is only interrupted when a candidate scores
  `SwitchMargin` (25 %, relative) better. Completion relieves the satisfied
  need (`Relief`).
- Needs grow from elapsed game time (`advanceTo` on every bot update), so
  updates the bot skips (chat early return) are compensated. Clock rewind
  (service restart) rebases timers instead of rewinding severities.
- Free gate shared with the gaze module (`KAI_GAZE::isFree`, moved out of the
  gaze-local anonymous namespace): sitting/fighting/chatting/stunned/
  player-controlled/watched NPCs take no decisions, their needs keep growing.

## CVars (kai group)

| CVar | Default | Meaning |
|---|---|---|
| KaiPlannerEnabled | false | master switch (off keeps no planner state) |
| KaiPlannerThinkIntervalTicks | 50 (min 10) | ticks between evaluations, jittered by bot alias |
| KaiPlannerGroups | empty | comma-separated group alias numbers, empty = all |
| KaiPlannerLogDecisions | false | nlwarning on action start/switch (no idle logs) |

## Event-channel decision

The runtime already has the `.kai` `user_event_0..8` channel
(`dispatchUserEvent`), but those events belong to the scripts: a showcase
script defines its own handlers and payload meaning. The prototype therefore
does not dispatch them (a planner firing unowned events into scripts that
expect different semantics would be a hidden contract). It logs its decisions
instead. Action-execution wiring is the follow-up decision: either dedicated
planner states (sit/wander/look) in the service, or a named-event channel for
scripts once the showcase format is extended; both need an owner decision on
the showcase behaviour set.

## Notes

- No new `.kai` keywords (kai_script_format.md unchanged).
- Planner state map keyed by `TDataSetRow` like the gaze states; entries are
  dropped when the master switch is turned off.

# KAI script format v1

Spec for Phase 7 (NPC-70). Final grammar for packages NPC-71 (lexer and line
parser), NPC-72 (semantic pass), NPC-73 (compile to the existing state
machine), NPC-74 (showcase), NPC-75 (hot reload) and NPC-76 (keep `.ai` or v1).

## 1. Scope

KAI gets its own script front end for KAI-owned groups. A `.kai` file compiles
down to the existing state machine structures (states, event lists, action
lists, action code) and runs on the existing script VM (`script_vm.cpp`). The
runtime, the native functions and the protocol are unchanged.

Stays as it is:

- the old `.ai` format and its compiler (`script_parser.lex`,
  `script_parser.yacc`, `script_compiler.cpp`);
- `ryzom/server/data_shard/ais_script_compiler.cfg`;
- all code outside `ryzom/server/src/kai_service/`.

The live grammar of the old `.ai` scripts is the bison parser: `CCompiler::compileCode`
calls `compileCodeYacc` (`script_compiler.cpp:1125-1133`), which runs
`aiCompile()` (`script_compiler.cpp:1222`) in `script_parser.yacc`. The token/rule table in
`ais_script_compiler.cfg` is read by the `CCompiler` constructor
(`script_compiler.cpp:891-940`) and only feeds `compileCodeOld`, the debug
re-parse. Section 6 lists the old tokens for reference; v1 does not use the
cfg table.

Not in v1:

- explicit `state` sections: states are written as named `behaviour`
  sections (section 5.12); there is no separate `state` section. Hooks
  without a behaviour still come from the state machine's own events
  (`start_of_state`, `end_of_state`, `state_timeout`, ...) and from the KAI
  routine layer (`user_event_9`, section 5.5);
- declarations other than file-level `const` (section 5.7) and `param`
  lines in the `npc` block (section 5.2), user types, closures, string
  interpolation, `print`/`log`
  (use the `info`, `warning`, `debug` natives), old sigils (`$`, `@`),
  `&&`/`||` (write `and`/`or`), `++`/`--` (write `+= 1`);
- runtime lists: a list literal is a compile-time constant (section 5.8);
- recursion: a `fn` may not call itself, directly or indirectly.

## 2. Files, lines and indentation

- One file is one NPC group script, UTF-8 or ASCII, extension `.kai`.
- Lines end with `\n`; `\r\n` is read and the trailing `\r` ignored.
- `#` starts a comment to the end of the line, except inside a string.
- Blank lines and comment-only lines are ignored, inside blocks too.
- One statement per line. No `;`, no end marker.
- Indentation is free but not mixed: use spaces or tabs for the whole file.
  A block or section body is the following lines indented deeper than the
  header line. The first deeper line sets the block level; a block ends
  before the first line at the header's indent or less. A line cannot sit
  between two levels.
- A header may take its body after `:` on the same line (an inline body, one
  simple statement), or on the following indented lines (a block). Not both.

## 3. Lexical tokens

- `IDENT`: `[A-Za-z_][A-Za-z0-9_]*`, case sensitive. Names starting with
  `__kai_` are reserved for the compiler and rejected in source.
- `NUMBER`: `[0-9]+(\.[0-9]+)?`, no sign; unary `-` is an operator.
- `DURATION`: `NUMBER` immediately followed by `s`, `m` or `h`; the value is
  a number of game ticks: `1s` = 10 ticks, `1m` = 600 ticks, `1h` = 36000
  ticks (tick = 0.1 s, `CTimeInterface::gameCycle()`; one Ryzom minute is
  `KAI_TICKS_PER_MINUTE` = 30 ticks in `kai_schedule.h`). A duration is a
  `num` value at runtime.
- `CLOCK`: `HH:MM` in routine rows only, `00:00`..`24:00`; `24:00` is valid
  only as the end of a row.
- `STRING`: `"..."` with the escapes `\"`, `\\`, `\n`, `\t`; no raw newline
  inside; the value is UTF-8, at most `AIVM::MaxScriptTextSize` bytes.
  A text joined at runtime (`+` on texts, print parts) is capped at the same
  size; a join past the cap stops the script run (NPC-253).
- Punctuation and operators: `( ) [ ] , : = += -= *= /= == != < <= > >= + - * / .`
- Keywords (reserved words): see section 6.1.
- Contextual words, special only in their grammar slot and usable as
  identifiers elsewhere: activity names, role names, day types, routine
  option keys, `template` and `immediately` (section 6.2).
- Predeclared identifiers: `this`, `parent`, `caller` (section 5.7).

## 4. Grammar

EBNF. `NEWLINE` ends a line; `INDENT` is the deeper indentation of a block
(section 2). `EVENT`, `ACTIVITY`, `TRIGGER_EVENT`, `SET_TIMER_T` and
`list` are explained below the grammar.

```
file            = { const_decl | saved_decl | section } EOF ;

const_decl      = "const" IDENT "=" const_value ;
const_value     = NUMBER | DURATION | STRING | "true" | "false" ;
saved_decl      = "saved" IDENT "=" saved_value ;
saved_value     = const_value | [ "+" | "-" ] NUMBER | IDENT ;

section         = npc_header | routine_section | behaviour_section
                | handler | function ;

npc_header      = "npc" IDENT NEWLINE npc_block ;
npc_block       = INDENT npc_property NEWLINE { npc_property NEWLINE } ;
npc_property    = "role" role_name
                | "post" IDENT
                | "sheet" IDENT
                | "offduty" IDENT
                | "swim" IDENT
                | "allow_free" ( "true" | "false" )
                | "param" IDENT "=" const_value ;

routine_section = "routine" NEWLINE routine_block ;
routine_block   = INDENT [ template_line NEWLINE ] slot_row NEWLINE
                  { slot_row NEWLINE } ;
template_line   = "template" template_option { template_option } ;
template_option = IDENT "=" const_value ;
slot_row        = CLOCK "-" CLOCK ACTIVITY waypoint [ zone ]
                  { slot_option } ;
waypoint        = IDENT | "-" ;
zone            = IDENT | "-" ;
slot_option     = "weight" "=" INT
                | "variant" "=" INT
                | "day" "=" day_type
                | "p" "=" NUMBER
                | "off" "=" off_mode
                | "posture" "=" posture_kind
                | "jog" "=" NUMBER
                | "if" "=" flag_name
                | "unless" "=" flag_name ;
day_type        = "any" | "workday" | "festival" ;
off_mode        = "walk" | "stay" | "patrol" | "none" ;
posture_kind    = "normal" | "sit" | "rest" ;
flag_name       = IDENT ;
role_name       = "giver" | "trainer" | "merchant" | "guard" | "npc" ;

behaviour_section = "behaviour" IDENT NEWLINE behaviour_block ;
behaviour_block = INDENT behaviour_part NEWLINE { behaviour_part NEWLINE } ;
behaviour_part  = "on" "enter" body
                | "on" "leave" body
                | "every" expr body ;

handler         = "on" EVENT body ;
function        = "fn" IDENT "(" [ param { "," param } ] ")" body ;
param           = IDENT [ "=" const_value ] ;

body            = ":" simple_statement NEWLINE
                | NEWLINE block ;
block           = INDENT statement NEWLINE
                  { statement NEWLINE } ;

statement       = simple_statement | compound_statement ;
simple_statement = assignment | local_decl | call | verb_stmt
                 | "wait" expr | "cancel_wait" | "go" IDENT
                 | "break" | return_stmt | guard_stmt ;
compound_statement = if_stmt | while_stmt | for_stmt ;

if_stmt         = "if" expr body [ "else" body ] ;
while_stmt      = "while" expr body ;
for_stmt        = "for" IDENT "in" ( IDENT | list_literal ) body ;
return_stmt     = "return" [ expr ] ;
guard_stmt      = "guard" expr ;
local_decl      = "local" IDENT "=" expr ;

assignment      = target assign_op ( expr | list_literal ) ;
assign_op       = "=" | "+=" | "-=" | "*=" | "/=" ;
target          = IDENT | IDENT "," IDENT { "," IDENT } ;

verb_stmt       = "say" expr
                | "emote" expr
                | "sit_down"
                | "stand_up"
                | "spawn"
                | "despawn" [ "immediately" ]
                | TRIGGER_EVENT
                | SET_TIMER_T expr ;

call            = IDENT "(" [ expr { "," expr } ] ")"
                | IDENT "." IDENT "(" [ expr { "," expr } ] ")" ;

expr            = or_expr ;
or_expr         = and_expr { "or" and_expr } ;
and_expr        = not_expr { "and" not_expr } ;
not_expr        = "not" not_expr | comparison ;
comparison      = sum [ comp_op sum ] ;
comp_op         = "==" | "!=" | "<" | "<=" | ">" | ">=" ;
sum             = product { ( "+" | "-" ) product } ;
product         = unary { ( "*" | "/" ) unary } ;
unary           = "-" unary | postfix ;
postfix         = primary { "[" INT "]" } ;
primary         = NUMBER | DURATION | STRING | "true" | "false"
                | "(" expr ")" | call | IDENT ;

list_literal    = "[" [ const_item { "," const_item } ] "]" ;
const_item      = [ "-" ] ( NUMBER | DURATION )
                | STRING | "true" | "false" ;
```

- `EVENT`: one name from the event table (section 6.4).
- `ACTIVITY`: one name from the activity enum (section 6.2), the same six
  names the NPC-40 table uses (`kai_schedule.h`).
- `TRIGGER_EVENT`: `trigger_event_0` .. `trigger_event_8` (section 5.4;
  `trigger_event_9` is reserved for the schedule runner).
- `SET_TIMER_T`: `set_timer_t0` .. `set_timer_t3`. `wait` (section 5.10)
  uses a user timer reserved by the compiler; it is not a `SET_TIMER_T`
  token and reserves its slot automatically (section 5.4).
- `INT`: a `NUMBER` with no fractional part in the places the grammar says
  `INT` (`variant`, `weight`, `postfix` index).
- A `const_decl` is a file-level line at column 0; it is not a section
  (section 5.1) and may appear before `npc` or between any sections.
- A `param` line is one `npc` block line; a `template_line` is the optional
  first line of the `routine` block (sections 5.2 and 5.3). Both take the
  same literal values as `const_value`.
- A `param` in the `function` production (NPC-110) is a `fn` parameter with
  an optional default value; it also takes `const_value`. The word `param`
  stays contextual: the `npc` block line keeps its meaning (section 6.2).
- A `comparison` does not chain: `a < b < c` is a syntax error, parenthesise.
- `and`, `or`, `not` return and take `num` values (1 true, 0 false) and do
  not short-circuit; both operands are evaluated (VM `AND`/`OR`/`NOT`,
  `script_vm.cpp:323-347`).
- `+` on two `str` values concatenates (VM `CONCAT`, `script_vm.cpp:1132-1137`).
  The other arithmetic operators require `num` operands. Comparisons require
  both operands of the same type: `num` with `num` or `str` with `str`;
  context values cannot be compared.
- Call target with a dot (`ctx.call(...)`) runs the call on another group:
  `ctx` is a context identifier, the call resolves like an unqualified one
  (VM `PUSH_GROUP` + native call).

## 5. Semantics

### 5.1 File and section order

The first section is `npc <alias>`; `<alias>` is the group alias the script
binds to (the `npc_group` alias of the group, `KAI-FINDINGS.md` NPC-08). A
file has exactly one `npc` header. Anything else (comment, blank line, header
of another section) before it is a load error, except a `const` line
(section 5.7) which is not a section.

Each further section starts at column 0 with `routine`, `behaviour`, `on` or
`fn` and may appear in any order. Behaviours, handlers and functions are
visible in the whole file, independent of order.

`const NAME = <literal>` lines (section 5.7) start at column 0 as well and
may appear before `npc` or between any sections. A const line is not a
section: the first section must still be `npc`, and a file without a `npc`
header is a load error.

### 5.2 NPC properties and parameters

`npc` block lines are properties, at most one of each:

- `role <role_name>`: KAI template role (`06 Routine Design.md`, NPC-48
  `kai_roles.*`); default `npc`.
- `post <waypoint>`: the waypoint alias of the post. Required for `giver`
  and `trainer` (the role rules of NPC-48 apply); optional otherwise.
- `sheet <sheet>`: creature sheet name of the group's bots.
- `offduty <look sheet>` (roles `guard` and `giver`): the light-armor look
  sheet (no helmet) the guard - or the guard chief, a `giver` - swaps to in
  its free-time routine slots, back to its heavy armor look in work slots,
  gaps and fights; visual only (NPC-186, NPC-244). The bare look name is
  resolved with the `.creature` sheet type (`fyhc2` -> `fyhc2.creature`).
  Requires `role guard` or `role giver`.
- `swim <look sheet>` (npc role only): the bare swim look sheet a citizen
  wears while a free-time slot holds it in water or on a shore/swim waypoint;
  the spawn look is restored on any other arrival and on fights, danger,
  scenes and gaps; visual only (NPC-213, NPC-243). Requires `role npc`. A
  shore/swim waypoint is a waypoint table row with the trailing `swim` field
  (`name;x;y[;zone[;swim[;min[;max]]]]`), for example
  `wp_beach_trees;16643;-24676;;swim`.
- `allow_free true|false`: lifts the anchored-role rule for this script
  (default `false`), so a `giver` or `trainer` may have free-time rows away
  from the post for an authored exception such as the guard chief's
  occasional muster (NPC-164). The routine still needs valid waypoints and
  its normal post coverage; the runtime applies the same flag.
- `param <name> = <literal>`: a script parameter (NPC-108), one per name.
  The literal is a number, duration, string or `true`/`false`; the type
  (`num` or `str`) is fixed by that literal. A parameter is read like a
  group variable of that type in every expression of every section and is
  resolved at compile time; assigning to it (a plain or compound assignment,
  a `for` target) is a load error (`cannot assign to param '<name>'`). A
  parameter name must not appear twice in the `npc` block and must not
  collide with a `const`, a `fn`, a native, a function parameter, a local, a
  list or a predeclared identifier. A misspelled name stays the
  read-before-assignment load error.

An unknown property name, a duplicate property or an unknown role name is a
load error. Parameters may be overridden per script by the `template` line
of the routine block (section 5.3).

### 5.3 Routine section

One optional `routine` section per file, at least one row if present. A row
is one row of the NPC-40 table (`kai_schedule.h`, section "KAI schedule
table format"), in script syntax:

| script row | table field | values |
|---|---|---|
| `HH:MM-HH:MM` | `from;to` | `00:00`..`24:00`, `24:00` only as end, `from < to` |
| activity name | `activity` | `work`, `eat`, `chat`, `wander`, `look`, `sleep` |
| waypoint | `waypoint` | alias name `[A-Za-z0-9_.:-]`, max 64 chars, or `-` |
| zone | `zone` | same name rule, or `-`; the whole field may be omitted (= `-`) |
| `weight=INT` | `weight` | 1..255, default 1 |
| `variant=INT` | `variant` | 0..255, default auto, see below |
| `day=any\|workday\|festival` | `day` | default `any` |
| `p=NUMBER` | `p` | 0..1, default 1 |
| `off=walk\|stay\|patrol\|none` | `off` | offscreen mode in a backstage district (NPC-99), default `walk` |
| `posture=normal\|sit\|rest` | `posture` | posture override at the slot (NPC-135), default derived from the activity |
| `jog=NUMBER` | `JogProbability` | free-time jog chance 0..1 (NPC-250), default `KaiJogChancePercent` |
| `if=FLAG` | `if` | world state gate (NPC-62): row only when flag is set |
| `unless=FLAG` | `unless` | world state gate (NPC-62): row only when flag is not set |

- Duplicate `(from, to, variant)` on day masks that share a day type is a
  load error, as in the table loader. `variant` without `variant=` is the
  index of the row inside its `(from, to)` slot in file order, counted from
  0 (the first row of the slot is 0, the next 1, and so on). Explicit and
  automatic indices can be mixed if the resulting indices stay unique.
- Rows of the same `(from, to)` slot are variants of that slot (weighted
  pick and day hash by NPC-45); rows whose day masks can apply to the same
  day type must not overlap in time unless they are variants of one slot.
  Touching end/start times do not overlap. Gaps are allowed.
- The routine section compiles to one `SKaiSchedule` and passes through the
  same validation as `KAI_SCHEDULE::parseTable` (`kai_schedule.cpp`); there
  is no second schedule loader and no second validator. A routine error is
  reported with the script position (`file:line:col`), not as a table line.
  Each row option (`weight`, `variant`, `day`, `p`, `off`, `posture`, `jog`,
  `if`, `unless`) may appear at most once per row; a duplicate option is a load
  error at the option's script position (NPC-232).
- A file without a `routine` section has no schedule from the script; the
  group may still be bound to a table file from NPC-40.
- `off=` is the offscreen behaviour of the row while its scheduling district
  is backstage (NPC-69/NPC-99): `stay` counts the NPC at the waypoint at
  once, `none` leaves it unplaced, `patrol` keeps its patrol loop running,
  and `walk` moves it to the waypoint at an estimated arrival tick derived
  from the route length (bounded to the slot). An unknown value is rejected
  at the option's script position.
- `posture=` (NPC-135) overrides the posture the activity implies for the
  row: `sit` sits at the waypoint, `rest` is the AFK-style pose, `normal`
  forces standing (also on an `eat` or `sleep` row). The row option wins over
  the activity default. `sit` and `rest` are modes set on the bots of the group,
  applied by `applyRoutinePosture` (`kai_script_runtime.cpp`) once the group
  has been sent to the waypoint: `sit` sets `MBEHAV::SIT` through
  `CAILogicActionSitDownHelper::sitDown`, `rest` sets `MBEHAV::REST`,
  `normal` keeps the standing mode. KAI does not look for a
  seat spot: the sit pose plays wherever the NPC stands, the client has the
  pose and no furniture concept. The freepoint spot claims of NPC-42/NPC-66
  (`kai_freepoint.h`) reserve named spots for scripts and are a separate
  mechanism, the posture option does not claim one. Example (a tavern table
  slot where the NPC should sit while chatting):

  ```
  19:00-21:00   chat   wp_tavern_table_1   dyron   posture=sit
  ```
- `jog=` (NPC-250) sets the per-day jog chance of a free-time `wander` or
  `look` row in 0..1: the NPC moves between walk and run at
  `KaiJogSpeedPercent` (default 50) for that row on a day its deterministic
  alias/day/row roll passes. `0` never jogs, `1` always jogs; a row without
  the option uses `KaiJogChancePercent` (default 15). Seated rows and work,
  eat, chat and sleep rows walk. A fight, guard response, danger flee, scene,
  patrol, attraction watch or sleep wake clears the jog; every new routine
  decision rolls it again. Example (a free-time camp run lap that jogs on half
  the days):

  ```
  20:00-20:30   wander   wp_route1_04   wander   jog=0.5
  ```
- Hold position (NPC-136): a routine row whose activity is not `wander` parks
  the NPC on a 0.5 m spot at the waypoint instead of pacing the 1 m wander
  zone. The NPC stays put until `KaiHoldPositionWaitSeconds` (default 300)
  elapse; then it takes one new random step inside the destination zone and
  the hold re-arms on arrival. `0` holds until the next routine slot. The
  wander activity keeps the 8 m wander behavior. The hold lives in the
  wander profile (`CGrpProfileWanderNoPrim`), so a road-routed move resumes
  the hold on its exact-spot continuation as well.
- `if=` / `unless=` are evaluated once at load time through the world state
  flag source (the persistent `kai` variable set at service start); a failed
  gate drops the row, and a gated row without a flag source is a load error.
  Flag names follow `[A-Za-z0-9_.-]`, max 64 chars, no `:`.
- An optional `template name=value ...` line as the first line of the
  routine block (NPC-108) overrides script parameters declared in the `npc`
  block of the same file. Each option is `name=value` with a literal value
  (number, duration, string or boolean); the name must be a `param` of the
  file and the value type must match the parameter type. The options are
  whitespace separated on one line, at most one per name. A duplicate
  template line, a template line after the first routine row, a duplicate
  option, an unknown parameter name and a wrong value type are load errors;
  an unknown name or wrong type names the table line
  (`table line <n>: ...`) and is reported at the script template line. A
  parameter without an option keeps its default from the `npc` block.
  The compiler passes the template line as the first line of the table text
  to `KAI_SCHEDULE::parseTable`:
  `template ; name=value ; ...` (strings double-quoted with the usual
  escapes). In a standalone schedule table the same header line is optional,
  one per table and before the first row; values are raw text up to the next
  `;` or `#`, or a double-quoted string with `\"`, `\\`, `\n`, `\r`, `\t`.
  The raw options are stored in `SKaiSchedule::TemplateOptions` and
  `SKaiSchedule::TemplateLine`.
- The waypoint a row names is a row of the waypoint table (`KaiWaypointFile`,
  `data/kai_dyron_waypoints.txt`): `name;x;y[;zone[;swim[;min[;max]]]]` with
  `x`/`y` in world metres, the optional zone name the group must be in on
  arrival, the optional `swim` flag (section 5.2) and the optional min and max
  arrival radius in metres (NPC-237). The radii follow the zone directly: the
  5th field is the `swim` flag or, when it holds a number, the min radius, so a
  zone-less row writes an empty zone column (`wp_campfire;16662;-24704;;2;4`)
  and a swim row carries the radii in the 6th and 7th field
  (`wp_dyron_lake_swim;16620;-24660;;swim;0;3`). Both default to `0`; a
  non-numeric, negative or min above max column rejects the file with the table
  path and line.

  `min`/`max` send every arrival to a spot of the ring between `min` and `max`
  metres of the waypoint (`kaiWaypointArrivalSpot`, `kai_script_runtime.h`):
  the group is moved to a circle centred on a hashed direction of the waypoint
  at the ring middle, with the radius of that ring, so no arrival lands nearer
  than `min` nor farther than `max`. The direction is deterministic per (group
  alias, Ryzom day, waypoint): the same group re-enters the same ring spot when
  a slot is re-applied, another group at the same waypoint takes another spot of
  the ring. `min 0` keeps an arrival able to land on the waypoint, which the
  sleep despawn check (NPC-211) and the exact seat points of NPC-214 need; with
  `min` above 0 and `max 0` the caller's own move radius spans the ring. A
  seated or `look` arrival on a ring faces the waypoint centre; the fire facing
  NPC-214 gives a seat keeps priority. Seat rows (`<fire>_seat_<n>`) carry
  `0;0`: the seat lease reserves the exact point, the ring belongs on the parent
  fire.

### 5.4 Handlers

`on <event>` adds one reaction to the group's `CStateMachine` for that
event. `<event>` must be one of the 36 names of
`CStateMachine::registerEvents()` (section 6.4). An unknown event name and a
second handler for the same event in the same file are load errors. A
handler has no state filter: it applies in every state of the state
machine, and it is compatible with the untyped (single) state an NPC group
has without authored states.

Events that carry data (user events from `queryEgs` answers, triggers,
`variable_changed`, ...) are read in the handler with the existing natives
`getEventParam(index)`: parameter 0 is the first value, parameter 1 the
second; the type is chosen by the signature resolution of section 5.9.

User events and timers:

- `trigger_event_N` fires `user_event_N` on the same group (N = 0..8).
  `trigger_event_9` is not available: user event 9 is `KAI_USER_EVENT_SLOT`
  (`kai_schedule.h`), fired by the routine layer at every schedule slot
  boundary (`CAIInstance::onKaiScheduleTransition`, `ai_instance.cpp:419-432`).
  `on user_event_9` is the hook for "the routine slot changed".
- `set_timer_tN <expr>` sets user timer N (0..3) to the expression value in
  game ticks (use a duration literal for readability); it fires
  `timer_tN_triggered`.
- `every <duration>` in a behaviour (section 5.12) uses one user timer
  shared by all behaviours of the file. The slot is reserved from the four
  user timers first, before the wait slots; a file with no free slot is a
  load error (`no timer left for behaviour every`).
- `wait <duration>` (section 5.10) uses one of the four user timers
  reserved by the compiler. A slot used by a `set_timer_tN` statement, an
  `on timer_tN_triggered` handler, the behaviour timer or the wait of
  another handler is reserved; a file whose waits find no free slot is a
  load error (`no timer left for wait`).
- `timerDisable`, `timerSuspend`, `timerResume`, `timerAdd`,
  `timerIsEnabled`, `timerIsSuspended` (natives) stay available as ordinary
  calls.

### 5.5 Stateless routine

The routine is derived from the clock at spawn, restart, boundary and
resume (`CKaiRoutineController`, NPC-43/44): the script does not store the
slot, the activity or the day. The posture a slot asks for is derived the
same way (`posture=` option, section 5.3, NPC-135) and applied on arrival;
it is never stored either. The script reacts to changes with
`on user_event_9` and stores only consequences (state that outlives a
restart) with the existing persistence natives `dataSetVar`, `dataGetVar`,
`dataSave` (`nf_static.cpp`).

### 5.6 Functions

- `fn name(a, b)` declares a user function at file level. `name` must be
  unique in the file, must not be a keyword, a native name, a predeclared
  identifier, a `const` name or a script `param` name. A parameter name
  must not appear twice or match a `const` or script `param` name. A
  parameter shadows a variable of the same name inside the function body.
- Parameters are passed by value. A parameter has no declared type: its
  type (`num`, `str`, `ctx`) is the type of the argument at every call site
  in the file. All call sites of one parameter must agree; a parameter with
  no call site (or with conflicting call-site types) is a load error.
- A parameter may carry a default value (NPC-110): `fn name(a, b = 5)`. The
  default is a `const_value` literal (number, duration, string, `true`/
  `false`). Defaults must be trailing: a parameter without a default that
  follows one with a default is a load error. A call may omit the trailing
  parameters that have defaults; omitting one counts as a call site for its
  type, and a default of another type than the call-site types is a load
  error. A call with too few (or too many) arguments is a load error,
  reported as the accepted range (`expects 1..3 argument(s), got 0`).
- `return <expr>` returns a value; `return` without an expression returns
  nothing; falling off the end returns nothing. A function is either a value
  function (at least one `return <expr>`, all return expressions of the same
  type) or a procedure (no `return <expr>`, `return` without a value is
  allowed). Mixing is a load error.
- A value function called as a statement discards its value. A procedure
  cannot be called in an expression.
- A call to a `fn` of the same file is a direct call. A `fn` may not call
  itself directly or through another `fn` of the file (recursion is a load
  error).

### 5.7 Values, variables and contexts

Runtime values have one of three types, the types of the existing VM (`f`,
`s`, `c` in the native signatures, `script_compiler.h:46-57`,
`script_compiler.cpp:60-81`):

- `num`: float number (includes durations and booleans, 1 = true, 0 = false);
- `str`: string;
- `ctx`: group context (a `CGroup` reference, e.g. `this`).

A variable is an identifier assigned in a statement. Variables belong to the
group (`CStateInstance` logic variable accessors, `state_instance.h:145-150`),
live as long as the group instance and are not saved across restarts (a
`saved` declaration, section 5.15, is the exception). A
variable gets its type at its first assignment in file order; a read before
that assignment, or an assignment of another type later, is a load error.
A variable name may be used in handlers and functions alike (one group, one
flat namespace of variables).

A file-level constant is declared on its own line at column 0 with
`const NAME = <literal>`: a number, duration, string or `true`/`false`
(booleans are `num` 1/0; a duration counts as `num`). Const names are unique
in the file, visible in every expression of every section and resolved at
compile time: each read is replaced by the literal. A const name must not
collide with a variable, a local, a parameter, a script `param`, a list, a
`fn`, a native or a predeclared identifier. Assigning to a const name (a
plain or compound assignment, a `for` target) is a load error, and a
misspelled name is the existing read-before-assignment load error.

A script parameter (`param` line of the `npc` block, section 5.2) is read
in expressions like a group variable of its declared type, but has no
runtime storage and cannot be assigned. Each read compiles to the effective
literal: the default from the `npc` block, or the value of the `template`
line of the routine block when the parameter is overridden there.

A local variable is declared with `local name = <expr>` in a block (a
handler, function or behaviour body, or any nested indented block). It is
visible only to the statements after the declaration in that block and in
nested blocks; it is not visible before the declaration and not after the
block ends. Its type is the type of the initializer expression, and later
assignments must match that type. The declaration is an ordinary statement:
the local is initialized each time it runs. A local name may shadow a
parameter or a file-level variable of the same name; inside the local's
scope reads and assignments use the local, and the parameter or group
variable is visible again after the block ends. It must not shadow another
local in the same or an enclosing block, a visible list, a keyword, a
native, a `fn`, a `const`, a script `param` or a predeclared identifier. Locals lower to
compiler-reserved slots (`__kai_l_<n>`); reads and assignments inside their scope use
the slot instead of the group variable of that name, and the local is not
saved across restarts.

Predeclared identifiers:

- `this`: the group's own context (the state instance the script runs on);
- `parent`, `caller`: the call-frame contexts the VM exposes (`script_vm.cpp`
  `PUSH_GROUP`); reading them is allowed, assigning them is a load error.

Context values come from `this`, context parameters of `fn`, context
variables and the natives that return a context (`c` in the signature, e.g.
`context()`, `newNpcChildGroup*`). A handler has no implicit `player`
context variable: the player of a `player_target_npc` event is read with
`getCurrentPlayerEid()` (a `str` entity id).

### 5.8 Lists

A list literal is a compile-time constant, not a runtime value:

- A list binding is the statement `name = [ ... ]` with one target name;
  `name` must not collide with a keyword, a native, a `fn`, a variable, a
  `const` or a script `param`.
  The list is visible to the statements after it in the same block and in
  nested blocks.
- Elements are literals: `NUMBER` (with optional unary `-`), `DURATION`,
  `STRING`, `true`, `false`. A list cannot be passed, returned, compared,
  modified or used in an expression other than the two forms here.
- `for x in name` (or `for x in [ ... ]`) unrolls the body once per element
  in order at compile time. `x` is a variable whose type is the element
  type; all elements of one list must have the same type. `break` leaves
  the unrolled loop, `return` leaves the function.
- `name[INT]` with a constant index inside the list yields the element
  literal; an index out of range is a load error.
- Concatenating lists is not possible.

### 5.9 Calls, natives and overload resolution

A call `name(args)` is either a call of a `fn` of the file or a native call.
A name that is both is a load error at the `fn` declaration. Native names and
signatures are the existing table (`CCompiler::getNativeFuncForCall`,
`script_compiler.cpp:1374`; section 6.5). In source the name is written
without the signature suffix (`emote("smile")` for `emote_s_`,
`dataSetVar("k", 1)` for `dataSetVar_sf_`).

The semantic pass resolves every call to exactly one signature. In order:

1. The name must exist: a `fn` of the file or a registered native name.
   Unknown name: load error (`unknown function` / `unknown native`).
2. Candidate signatures: input length = argument count. Output length:
   0 when the call is a statement (a native called as a statement must have
   an empty output part; a value `fn` called as a statement discards its
   value), 1 for a single target or an expression, k for a tuple target of k
   names. The right side of a tuple target must be exactly one call.
3. Argument types: each argument that has a known static type must match the
   `in` character (`f` = num, `s` = str, `c` = ctx); an argument whose type
   is not yet known matches any character.
4. Result type: for an expression, assignment or return, the `out` character
   must match the expected type when there is one. Expected types come from
   the assignment target's type, the other operand of a comparison, the
   argument position of an outer resolved call, or the `num` condition of
   `if`/`while`. A single assignment to a new variable has no expected type.
   A `return <expr>` has the type fixed by the other `return` expressions of
   the same function; the first one has no expected type.
5. Exactly one candidate must remain. None: `no signature of 'name' matches
   (types)`. More than one: `ambiguous call 'name'`, unless rule 3 or 4
   leaves one.

Overloads that need the target type are common and intended to be settled
by it: `dataGetVar` (`s->s`, `s->f`), `getEventParam` (`f->f`, `f->s`),
`getNelVar` (`s->f`, `s->s`). Give the target a type first
(`msg = ""` then `msg = getEventParam(0)` picks `getEventParam_f_s`; a
numeric variable or `if getEventParam(0) > 0` picks `getEventParam_f_f`).
Overloads that differ by argument types are settled by the argument:
`facing(num)` is `facing_f_`, `facing(ctx, str, ctx, str)` is `facing_cscs_`.

Other calls rules:

- Arity of `fn` calls is checked against the declaration, argument types
  against the parameter types from section 5.6.
- A value `fn` called as a statement discards its value; a `fn` procedure
  is a statement call. A native called as a statement must have an empty
  output part.
- The argument count of the `verb_stmt` forms is fixed by the verb table
  (section 6.3) and then checked against the native signature it lowers to.

### 5.10 Statements and control flow

- Statements run in source order.
- `if`/`while` conditions must be `num`; non-zero is true.
- `else` must stand on its own line at the same indentation as its `if`; it
  binds to the nearest preceding `if` at that indentation that has no
  `else` yet.
- `break` leaves the innermost `while` or `for` of the same function/handler
  (outside a loop: load error). `return` leaves the function (outside a
  `fn`: load error).
- A `while` with a constant non-zero condition and no `break` in its body is
  a load error (a script runs on the tick thread and would hang the
  service).
- `a, b = call(...)` assigns the outputs of the call in the signature
  order (`x, y = getMidPos()` for `getMidPos__ff`). All targets on the left
  of a tuple assignment are written; a target may be new or an existing
  variable of the matching type.
- `x += e` (and `-=`, `*=`, `/=`) requires `x` and `e` to be `num`.
- Strings cannot be changed in place; `s += e` with `str` operands is a
  load error (concatenation is `+` on two `str` values).
- `wait <duration>` suspends the handler at that point and continues with
  the next statement when the duration is over. `<duration>` is `num`
  (ticks, or a duration literal). It lowers to a user timer reserved by
  the compiler (section 5.4) plus a continuation inside the same handler
  block: every wait site has its own compiler variable
  `__kai_wait_<slot>_<n>` holding its resume flag, the handler block is
  also dispatched on `timer_t<slot>_triggered`, and the resume closes the
  wait out (`timerDisable`, clearing the flag) before the body continues.
  Inside a `fn`: load error.
- The group has one outstanding wait. Arming a wait disables the timers of
  the waits of the other handlers. Re-entering a handler while its wait is
  outstanding continues at the wait point instead of running the body from
  the start.
- A wait is cancelled by `cancel_wait`, by `user_event_9` (the routine
  slot boundary, section 5.4) and by `bot_begin_fight` or
  `group_under_attack`. A handler for one of these events in the file
  clears the outstanding waits before its body runs; a file without one
  gets a compiler-synthesized cancel-only handler. `cancel_wait` without a
  `wait` in the file is a load error.
- `guard <expr>` (NPC-110) is a one-line early exit: when `<expr>` is false
  (zero) it leaves the current body, when it is true nothing happens. The
  condition must be `num`. A guard is a bare return for the mixing rules of
  section 5.6 (a function with a `guard` and a `return <expr>` is a load
  error) and is not allowed in a value function. Where it leaves: in a `fn`
  the function; in a handler or an `on enter`/`on leave` body the whole body
  (the exit jump lands on the EOP at its end); in an `every` body the rest of
  that body only, the behaviour timer keeps re-arming. A guard does
  not cancel an outstanding wait and is not a control-flow jump out of a
  loop: `guard x` as the first statement of a loop body skips the body but
  keeps the loop running.

### 5.11 Verb statements

Verb statements are one-line forms for the existing logic actions
(`CAIEventReaction::newAILogicAction`, `generic_logic_action.cpp:3000-3051`,
section 6.3) lowered to the existing natives:

| statement | existing action | lowered native call | signature |
|---|---|---|---|
| `say <expr>` | `say` / `npc_say` | `npcSay(<expr>, "say")` | `npcSay_ss_` |
| `emote <expr>` | `emot` | `emote(<expr>)`, literal name from the emote catalog | `emote_s_` |
| `sit_down` | `sit_down` | `sitDown()` | `sitDown__` |
| `stand_up` | `stand_up` | `standUp()` | `standUp__` |
| `spawn` | `spawn` | `spawn()` | `spawn__` |
| `despawn` | `despawn` | `despawn(0)` | `despawn_f_` |
| `despawn immediately` | `despawn` (`immediately`) | `despawn(1)` | `despawn_f_` |
| `trigger_event_N` (0..8) | `trigger_event_N` | `setEvent(N)` | `setEvent_f_` |
| `set_timer_tN <expr>` (0..3) | `set_timer_tN` | `setTimer(<expr>, N)` | `setTimer_ff_` |
| `wait <expr>` | - (timer reserved by the compiler, section 5.10) | `setTimer(<expr>, <slot>)` | `setTimer_ff_` |
| `cancel_wait` | - (clears the resume flags, section 5.10) | `timerDisable(<slot>)` | `timerDisable_f_` |

The verb words are reserved keywords (section 6.1), so a variable cannot be
named `say` or `spawn`.

`<expr>` in `say` and `emote` must be `str`; `<expr>` in `set_timer_tN` must
be `num` (ticks, or a duration literal). A `str` literal in `emote` must name a
client emote animation the group can actually start: the 79 names of
`doc/kai_emote_catalog.md` (`kai_emote.h`). An unknown literal is a load error
(`unknown emote '<name>' ...`); a variable or expression is checked when the
statement runs, where `emote_s_` logs `emote_s_: unknown emote '<name>', in
group '<name>'` and sends nothing. A dynamic name only works if the group's
animation set carries the state, so a script should stay inside the same 79
names.
The action-table names that have
no verb in v1 are listed in section 6.3; their behaviour is written with
`if`/`else`, assignment, function calls and handlers instead. In particular
`code` is the handler body itself, `condition_if`/`if_else` are `if`/`else`,
`modify_variable` is assignment, `multi_actions` is a block,
`switch_actions` is `if`/`else`, `null_action` is an empty body.

### 5.12 Behaviours

A `behaviour <name>` section names a state of the group in the Gothic
`ZS_*` shape. Names are unique per file and must not be a predeclared
identifier or a keyword. A behaviour has at least one part; each part may
appear at most once:

- `on enter`: runs once when `go <name>` enters the behaviour.
- `on leave`: runs once when a `go` leaves the behaviour.
- `every <duration>`: repeats on a user timer while the behaviour is the
  current one. `<duration>` is `num` (ticks, or a duration literal); a
  constant interval must be positive. The timer is armed when the
  behaviour is entered and re-armed after each run unless the body
  switches to another behaviour.
- `go <name>` enters a behaviour; it is allowed in handlers, functions,
  `on enter` and `every`, and is a load error in `on leave` or with an
  unknown target. It clears the current `every` timer, runs the `on leave`
  of the current behaviour, stores the target as current, runs the
  target's `on enter` and arms the target's `every` timer, if any.
  Re-entering the current behaviour runs its `on leave` and `on enter`.
- `wait` is not allowed inside a behaviour (section 5.10).
- Behaviour bodies share the file's variables and functions with the
  handlers. `return` outside a `fn` and `break` outside a loop stay load
  errors.
- A file without `behaviour` sections compiles exactly as before: no
  behaviour variable, no behaviour callback preamble and no behaviour
  timer handler.

Lowering (no VM change): the current behaviour id lives in the compiler
group variable `__kai_behaviour_current` (0 = none). Enter and leave bodies
are compiled as callbacks registered in every handler preamble next to the
`fn` callbacks (`__kai_behaviour_<name>_enter` / `_leave`), and one
compiler-reserved user timer (`timer_t<slot>_triggered`) runs the `every`
body of the current behaviour and re-arms its interval. The check of the
current id after an `every` body keeps a nested `go` from re-arming the
old timer. This is the bytecode equivalent of a `CStateMachine` state with
`begin_state` / `punctual_state` / `set_state_timeout` / `condition_if`.

### 5.13 Diagnostics

Every error is reported at load as

```
<source>:<line>:<col>: <message>
```

with `<source>` the name the loader was given, `<line>` 1-based and `<col>`
1-based counted in characters from the start of the line to the first
character of the offending token. A file with errors is rejected as a whole;
nothing of it is loaded. The semantic pass collects all errors it can find
before rejecting (the parser may continue at the next line after a syntax
error). Messages name the offending name and, where one exists, the expected
kind:

```
trainer_yubo.kai:12:6: unknown event 'player_target'
trainer_yubo.kai:14:22: unknown native 'getPlayerHP'
trainer_yubo.kai:15:3: unknown action 'dance'
trainer_yubo.kai:16:10: call to 'emote' matches no native signature for (num)
trainer_yubo.kai:18:3: ambiguous call 'getEventParam': give the target a type first
trainer_yubo.kai:19:8: cannot assign num to variable 'eid' of type str
trainer_yubo.kai:21:6: unknown function 'helper'
trainer_yubo.kai:24:1: duplicate handler for event 'user_event_9'
trainer_yubo.kai:5:3: duplicate property 'role'
```

### 5.14 Warnings

A warning is a script mistake that does not break the script. It uses the same
position format with a `warning: ` prefix and never rejects the file: a script
with only warnings compiles, loads and runs. Warnings are reported only for a
file without errors, so an author sees the errors first.

```
<source>:<line>:<col>: warning: <message>
```

The load logs every diagnostic (errors reject, warnings are informational), and
hot reload logs the warnings of a file it still accepts. The semantic pass
reports:

| Warning | Position | Rule |
|---|---|---|
| `variable '<name>' is assigned but never read` | first assignment | a group variable written, never read in any expression, context call or compound assignment |
| `local variable '<name>' is never read` | declaration | a `local` whose scope ends without a read |
| `function '<name>' is never called` | `fn` name | no call site anywhere in the file. A `fn` with parameters already needs a call site (error), so this warning covers a parameterless `fn` |
| `parameter '<name>' of function '<name>' is never used` | parameter name | the body never reads the parameter (assigning to it alone does not count) |
| `param '<name>' is never used` | npc parameter name | a script parameter no handler or function reads |
| `const '<name>' is never used` | `const` declaration | a constant no expression reads |
| `saved variable '<name>' is never used` | `saved` declaration | a saved variable no expression reads; its value still occupies an entry of the persistent store |
| `statement after 'return' is never reached` | the first statement after the return | an unconditional `return` ends the block |

A `guard` is not treated as ending the block: it leaves only when its condition
holds, so the statements after it stay reachable.

```
keeper.kai:5:3: warning: variable 'mood' is assigned but never read
keeper.kai:4:4: warning: function 'greet' is never called
keeper.kai:7:3: warning: statement after 'return' is never reached
```

### 5.15 Saved variables

A `saved name = <constant>` line at column 0, anywhere among the `const`
lines and the sections, declares a group variable that the runtime also keeps
in the persistent variable store: its value survives a rebind of the group, a
despawn and a shard restart.

- Handlers read and write it like any other group variable: one flat
  namespace, one type (`num` or `str`), and the later type rules of section
  5.7 apply.
- The initializer must be a constant the runtime can write without running
  code: a number, duration, string or `true`/`false` literal, a signed
  numeric literal, or the name of a `const` (using a `const` as a seed counts
  as using it). A call, a variable read or arithmetic in the initializer is
  a load error.
- The initializer is a seed: it runs only when the store holds no value of
  the declared type for this group yet. Otherwise the stored value is loaded,
  so a reload keeps what the handlers left behind. A stored value of the
  other type (the name was declared the other type in an older script
  version) counts as unset and the seed runs again.
- Storage is one entry per variable in the persistent variable set
  `kai_saved` of the `CAIScriptDataManager` (the same store as the gossip
  digests of NPC-67b and the world state flags of NPC-62), named
  `<instance number>:<group alias>:<name>` with the typed value `n<num>` or
  `s<text>`. The runtime seeds at bind time and at a hot reload swap, writes
  back the values the handlers changed after every handler run
  (`dispatchStateEvent`), and drops store entries the script no longer
  declares. There is no extra timer and no new per-NPC state.
- `KaiMaxSavedVars` (CVar, group `kai`, default 8) caps the saved variables
  one script may declare; the first declaration past the cap is a load error.
  The feature is opt-in per script: a script without a `saved` line stores
  nothing.
- A saved name must not collide with a predeclared identifier, a native, a
  `const`, a script `param` or a `fn`, and a duplicate `saved` name in one
  file is a load error.

```
saved greetings = 0        # num, seed 0
saved last_words = ""      # str

on player_target_npc:
    if greetings < 3:
        say "first time, traveler"
    greetings += 1
```

After the NPC has greeted a player twice, a restart loads `greetings` as 2:
the seed does not run again.

Click speech is throttled by the runtime (NPC-137, quiet defaults restored by
NPC-238): before an
`on player_target_npc` or `on player_follow_npc` handler runs, the runtime
checks `KaiInteractionSpeechCooldownSeconds` (default 300 s per NPC-player
pair), rolls `KaiInteractionSpeechChance` (default 40 %, skipped at 100) and
skips groups that are watching, in a scene, fleeing or interrupted by a
schedule gap. A `say` from such a handler is dropped; the rest of the handler
(saved vars, emotes) still runs. A refused interaction does not record the
cooldown tick.

Script speech of the other handlers is throttled by the episode gate (NPC-196):
the runtime groups the handler runs of
one episode by kind (fight start on `group_under_attack` and `bot_begin_fight`,
fight end on `group_attack_end`, fight while the group fights, danger while a
panic response owns it, general otherwise) and lets one episode speak one clear
call plus follow-ups spaced by `KaiSpeechFollowupSeconds` up to
`KaiSpeechEpisodeMaxLines` lines; a line already spoken inside
`KaiSpeechDuplicateSeconds` never comes back. A dropped `say` costs the rest of
the handler nothing, and groups without a KAI script binding are not gated. One
`say` line speaks through `KaiSpeechGroupSpeakers` bots of the group (default 1,
rotating over its living bots) instead of every spawned bot.

## 6. Keyword and name tables

The lists in this section are copies of the code tables named under each
one. Change the code table, change the list here in the same commit.
Section 6.6 shows the commands that extract the lists.

### 6.1 Keywords (reserved words)

34 words, from the grammar in section 4:

```
npc      role     post     sheet
routine  behaviour
on       fn
return   if       else     while    for      local    in       break
guard    and      or       not      true     false
say      emote    sit_down stand_up spawn    despawn
wait     cancel_wait go     const    saved    param
```

Reserved word patterns, also keywords (13 words): `trigger_event_0` ..
`trigger_event_8` and `set_timer_t0` .. `set_timer_t3`. `trigger_event_9` is
reserved for the schedule runner and rejected in a script (section 5.4).

Keywords cannot be used as identifiers (variables, parameters, function
names, list names, waypoints, zone names in expressions).

### 6.2 Contextual words

Special only in their grammar slot, usable as identifiers elsewhere:

```
activities  work eat chat wander look sleep
roles       giver trainer merchant guard npc
day types   any workday festival
routine keys weight variant day p off
routine line template
behaviour   enter leave every
verb word   immediately
```

Activities are the enum `EKaiActivity` of `kai_schedule.h` (NPC-40); roles
are from `06 Routine Design.md` (NPC-48); day types are the `EKaiDayMask`
names (any, workday, festival).

### 6.3 Action verbs (existing action table)

The existing action table `CAIEventReaction::newAILogicAction`
(`generic_logic_action.cpp:3000-3051`) has 41 names. v1 verb statements
cover 20 of them (19 usable, `trigger_event_9` is reserved for the
schedule runner, section 5.4):

```
say  emot  sit_down  stand_up  spawn  despawn
trigger_event_0 .. trigger_event_9
set_timer_t0 .. set_timer_t3
```

In v1 `emot` is written `emote`, and every verb lowers to the native call of
the table in section 5.11.

The other 21 action-table names are not v1 statements; their work has a v1
form (section 5.11) or is state-machine machinery not exposed
to v1 scripts:

```
begin_state  random_select_state  punctual_state  punctual_state_end
random_select  multi_actions  switch_actions  null_action
set_state_timeout  set_punctual_state_timeout
condition_if  condition_if_else  dynamic_if  modify_variable  code
send_message  facing  npc_say
set_fauna_activity  set_flags_on_dyn_zones  spawn_dyn_group
```

### 6.4 Event names (36, `CStateMachine::registerEvents`)

`event_reaction_container.h:64-104`, in registration order:

```
punctual_state_timeout    start_of_state             end_of_state
state_timeout             timer_t0_triggered         timer_t1_triggered
timer_t2_triggered        timer_t3_triggered         user_event_0 .. user_event_9
escort_away               escort_back                variable_changed
variable_v0_changed       variable_v1_changed        variable_v2_changed
variable_v3_changed       player_target_npc          player_follow_npc
bot_begin_fight           bot_target_killed          group_under_attack
group_attack_end          group_despawned            group_spawned
egs_up                    player_arrived_trigger_zone
player_left_trigger_zone
```

`user_event_9` is fired by the KAI schedule runner at slot boundaries
(section 5.4). Handler names are case sensitive.

### 6.5 Native functions (230 signatures, 184 names)

Registered by `REGISTER_NATIVE_FUNC` in five files (line of the function):

| file | registrations | function |
|---|---|---|
| `nf_static.cpp:1320` | 50 | `nfGetStaticNativeFunctions()` |
| `nf_state_instance.cpp:749` | 21 | `nfGetStateInstanceNativeFunctions()` |
| `nf_grp.cpp:4680` | 98 | `nfGetGroupNativeFunctions()` |
| `nf_grp_npc.cpp:2674` | 48 | `nfGetNpcGroupNativeFunctions()` |
| `nf_kai.cpp:415` | 13 | `nfGetKaiNativeFunctions()` |

Signature names are `name_in_out`: `in` and `out` are one character per
value (`f` = num/float, `s` = str, `c` = ctx); either part may be empty.
`getAggroListSize_f_f` is `getAggroListSize` with one `f` in and one `f`
out, `dataSave__` has no argument and no result, `newNpcChildGroup_sssf_c`
takes `str, str, str, num` and returns a context. The table is consulted by
`CCompiler::getNativeFuncForCall` / `findNativeFunc` (`script_compiler.cpp`).
34 names have more than one signature (e.g. `emote` with `s`, `ss`, `css`;
`facing` with `f`, `cscs`; `dataGetVar` with `s->s`, `s->f`;
`getEventParam` with `f->f`, `f->s`); section 5.9 resolves the overload.

KAI's own table (`nf_kai.cpp`, NPC-93) reads the routine layer of the bound
group; a group without KAI binding gets empty values:

| native | result | meaning |
|---|---|---|
| `kaiActivity` | str | activity of the current routine slot (`work`, `eat`, `chat`, `wander`, `look`, `sleep`); empty in a gap, while interrupted and on a `off=stay` fallback |
| `kaiSlotRemaining` | num | ticks to the end of the slot, schedule ticks (30 per Ryzom minute, section 5.4); 0 outside a slot |
| `kaiIsInGap` | num | 1 when the NPC is neither in a slot nor interrupted |
| `kaiIsInterrupted` | num | 1 while combat or dialogue holds the NPC (section 5.5) |
| `kaiDayType` | str | `workday` / `festival` (festival weekday of the Ryzom week, section 5.3) |
| `kaiSeason` | num | 1 spring, 2 summer, 3 autumn, 4 winter (KAI 90-day seasons counted from the Ryzom day number, same basis as `kaiDayType`) |
| `kaiRole` | str | routine role of the group (`npc`, `merchant`, `guard`, `giver`, `trainer`) |
| `kaiIsBackstage` | num | 1 while the NPC's scheduling district is backstage (NPC-69; 0 while no hotzone district is wired) |
| `kaiIsOnPatrol` | num | 1 while the group's KAI binding has an active patrol (NPC-134); 0 without binding, patrol file or registration |
| `kaiPlayerTone` | num | tone of what this NPC remembers of the player who is clicking it (NPC-172): -1 hostile, 1 friendly, else 0, on the bounds `KAI_WITNESS_HOSTILE_SCORE` / `KAI_WITNESS_FRIENDLY_SCORE` (NPC-101); 0 outside a `player_*` event, without binding, and while gossip or witness memory is off |
| `kaiChance` | num | 1 when the NPC's day roll falls below `p` (0..1), else 0 (NPC-94) |
| `kaiRandom` | num | integer in `[a, b]` from the NPC's day roll (NPC-94); bounds truncated to integers, swapped when given the wrong way round |
| `kaiRoll` | num | 1 when the day roll of `salt` (0..65535) falls below `p` (0..1), else 0 (NPC-94) |

`kaiPlayerTone` (NPC-172) is the one native of this table that does not look at
the routine layer: it answers the signed impression the group's gossip digest
(NPC-67) holds of the player the running `player_*` event is about, decayed to
now, through `KAI_WITNESS::toneOf` - the same bounds `hostile()` and
`friendly()` gate the danger, guard and greeting code on. Like
`getCurrentPlayerEid` it reads `TempPlayer`, so outside a `player_*` event it
answers 0 and it stores nothing.

Day-stable randomness (NPC-94): `kaiChance`, `kaiRandom` and `kaiRoll` are one
`kaiDayHash(alias, ryzomDay, salt)` on stream `KAI_HASH_STREAM_SCRIPT`
(`0xFFF9`), the same mix the schedule table rolls its day decisions on, and
nothing is stored. The same NPC on the same Ryzom day gives the same answer
after a restart or a respawn; the next day gives another one. The salt
separates decisions of one NPC on one day: salt 0 is fixed for `kaiChance`,
salt 1 for `kaiRandom`, so a script's own salts start at 2. A salt above
`65535` wraps. On a group without KAI binding `kaiChance` and `kaiRoll` answer
0 and `kaiRandom` answers `a`. The table path (section 5.3, anti-repeat and
break plan) keeps its own streams and stays bit-identical.

### 6.6 Legacy `.ai` parser tokens (reference only)

Live lexer keywords (`script_parser.lex:104-112`): `if`, `else`, `while`,
`print`, `log`, `switch`, `case`, `rand`, `onchildren`. Operators in the
same lexer: `&&`, `||`, `== >= => <= =< != <> >< > <`, `+= -= *= /=`,
`++ -- + - * /`, `. , ; : ( ) { }`. Sigils: `$name` string variable,
`@name` context variable. End marker `!!` (`ais_script_compiler.cfg` `PE`).
Comments: `#` at line start and `//`. The cfg table adds a `for` token
(`ais_script_compiler.cfg`) that neither the lexer nor the yacc parser has.

v1 replaces the keywords `print`, `log` (call `info`, `warning`, `debug`),
`switch`, `case` (if/else), `rand` (`rndm` native) and `onchildren`
(navigate the group/children with the existing natives and `ctx.call`).
`rndm` stays available and is not stable for a day decision: it draws a new
value on every call, so a "same decision all day" script line uses
`kaiChance`, `kaiRandom` or `kaiRoll` (section 6.5), not `rndm`.

## 7. Examples

Ten complete files. Every name, event, verb and signature in them exists
in the tables of section 6; routine rows follow section 5.3.

### 7.1 Schedule

```kai
# townsman_well.kai
# A townsman with a fixed work morning and free afternoons that vary by day.
npc townsman_well
  role    npc
  post    wp_workshop
  sheet   yubo_townsman

routine
  06:00-08:00   eat      wp_fire      matis
  08:00-13:00   work     wp_workshop  matis
  13:00-18:00   wander   wp_well      matis  weight=5  day=workday
  13:00-18:00   chat     wp_well      matis  weight=3  day=workday
  13:00-18:00   look     wp_bridge    matis  weight=1  day=workday
  13:00-18:00   chat     wp_well      matis  weight=1  day=festival
  13:00-18:00   look     wp_shrine    matis  day=festival  p=0.2
  18:00-22:00   chat     wp_well      matis
  22:00-24:00   sleep    wp_mat       -

on user_event_9
  # the KAI schedule runner fires user event 9 at every slot boundary
  emote "smile"
```

Shows: `npc` block, routine slots with zone, weighted variants per day
type, a one-shot row (`p=0.2`), omitted zone (`-`) and the slot boundary
hook.

### 7.2 Event

```kai
# greeter_plaza.kai
# Greets a player who targets the NPC.
npc greeter_plaza
  role   npc
  post   wp_plaza
  sheet  yubo_storyteller

on player_target_npc
  eid = getCurrentPlayerEid()
  hp = getPlayerStat(eid, "Hp")
  if hp < 20:  say "You look hurt, traveller. Rest at the fire."
  else:        emote "smile"
```

Shows: event handler, inline `if`/`else` with one statement each, natives
`getCurrentPlayerEid__s` (str) and `getPlayerStat_ss_f` (num), a `say` and an
`emote` verb.

### 7.3 Function

```kai
# guard_gate.kai
# A helper with a parameter and a return value, used from two handlers.
npc guard_gate
  role   guard
  post   wp_gate
  sheet  guard_gate

fn hp_of(eid)
  local hp = getPlayerStat(eid, "Hp")
  return hp

on player_target_npc
  eid = getCurrentPlayerEid()
  if hp_of(eid) < 25: say "You should see a healer."
  else:               say "Stay sharp."

on bot_begin_fight
  n = getAggroListSize(0)
  if n > 0:
    eid = getAggroListElement(0, 0)
    if hp_of(eid) < 25: emote "smile"
```

Shows: `fn` with a parameter (`eid` gets type `str` from all call sites), a
block-scoped `local` variable, a return value (`num`), a block-form `if`,
reuse of one variable across handlers.

### 7.4 List

```kai
# well_lines.kai
# A fixed list of lines, unrolled at load; no list exists at runtime.
npc well_crier
  role   npc
  post   wp_well
  sheet  yubo_crier

on start_of_state
  greetings = ["Good day to you.", "The well is fresh today.", "Rest if you need to."]
  for line in greetings:
    say line
    emote "smile"
```

Shows: list literal bound to a name, `for` unrolling the block once per
element (`line` is `str`), verb statements in the loop body.

### 7.5 Break

```kai
# fight_target.kai
# Pick the first living player on the aggro list and leave the loop.
npc guard_well
  role   guard
  post   wp_well
  sheet  guard_well

on bot_begin_fight
  n = getAggroListSize(0)
  i = 0
  target = ""
  while i < n:
    eid = getAggroListElement(0, i)
    if isPlayerAlived(eid):
      target = eid
      break
    i += 1
  if target != "": say "Back away from the well!"
```

Shows: `while` with `break` in a nested block, compounds `i += 1`, string
variable `target`, `str` comparison `!=`, natives `getAggroListSize_f_f`,
`getAggroListElement_ff_s`, `isPlayerAlived_s_f`.

### 7.6 Event chain

```kai
# shrine_chain.kai
# Visitor arrives, the keeper waits on a timer, then a user event
# continues the scene on the same group.
npc shrine_keeper
  role   giver
  post   wp_shrine
  sheet  yubo_keeper

on start_of_state
  step = 0

on player_arrived_trigger_zone
  if step == 0:
    say "Welcome, pilgrim."
    step = 1
    set_timer_t1 10m
  else:
    say "The shrine is busy. Come back later."

on timer_t1_triggered
  if step == 1:
    step = 2
    trigger_event_0

on user_event_0
  if step == 2:
    step = 3
    say "The candles are lit."
    emote "agree"
```

Shows: a small chain over `start_of_state`, `player_arrived_trigger_zone`,
a user timer (`set_timer_t1 10m`, answer `timer_t1_triggered`) and
`trigger_event_0` continuing on `user_event_0`; the group variable `step`
carries the chain state (consequences can be saved with `dataSetVar`).

### 7.7 Wait

```kai
# shrine_wait.kai
# Same scene as 7.6 written with `wait`: the handler suspends at the wait
# and continues when the duration is over. The fight handlers cancel an
# outstanding wait, as does the routine slot boundary (handled by the
# compiler-synthesized cancel handlers, section 5.10).
npc shrine_keeper
  role   giver
  post   wp_shrine
  sheet  yubo_keeper

on start_of_state
  step = 0

on player_arrived_trigger_zone
  if step == 0:
    say "Welcome, pilgrim."
    step = 1
    wait 10m
    step = 2
    trigger_event_0

on user_event_0
  if step == 2:
    step = 3
    say "The candles are lit."
    emote "agree"

on bot_begin_fight
  say "Leave the shrine!"
```

Shows: `wait` inside a conditional block (resume continues with the
statements after it), `cancel_wait` semantics for `bot_begin_fight`.

### 7.8 Behaviour

```kai
# gate_guard.kai
# A guard with two named behaviours: patrol and watch the gate.
npc gate_guard
  role   guard
  post   wp_gate
  sheet  guard_gate

behaviour patrol
  on enter
    emote "firm"
  every 1m
    say "All is quiet."
  on leave
    stand_up

behaviour watch_gate
  on enter
    sit_down
  on leave
    stand_up

on start_of_state
  go patrol

on user_event_9
  go watch_gate
```

Shows: `on enter`, `on leave` and `every` bodies, the slot boundary event
switching behaviour with `go`, and a behaviour without `every`.

### 7.9 Constants

```kai
# shrine_rules.kai
# File-level constants: a message, a threshold, a delay and a boolean.
const GREETING = "The shrine is closed."
const LOW_HP = 25
const HOLD = 10m
const STRICT = true

npc shrine_keeper
  role   giver
  post   wp_shrine
  sheet  yubo_keeper

on player_target_npc
  eid = getCurrentPlayerEid()
  if getPlayerStat(eid, "Hp") < LOW_HP and STRICT:
    say GREETING
    wait HOLD
  else:
    emote "smile"
```

Shows: file-level `const` lines before `npc` (number, string, duration,
boolean), the names used in an `if` comparison, in `say` and as a `wait`
duration; each read is the literal at compile time.

### 7.10 Parameters

```kai
# shrine_param.kai
# One script for many tuned NPCs: parameters with defaults, overridden on
# the routine template line.
npc shrine_param
  role   giver
  post   wp_shrine
  sheet  yubo_keeper
  param  GREETING = "The shrine is closed."
  param  HOLD = 5s
  param  LOW_HP = 25

routine
  template GREETING="Welcome to the shrine." LOW_HP=40
  06:00-22:00 work wp_shrine matis

on player_target_npc
  eid = getCurrentPlayerEid()
  if getPlayerStat(eid, "Hp") < LOW_HP:
    say GREETING
    wait HOLD
```

Shows: `param` lines in the `npc` block (string, duration, number), the
`template` line of the routine block overriding `GREETING` and `LOW_HP`,
and `HOLD` keeping its default; each parameter read compiles to the
effective literal.

## 8. Compile target

What the v1 compiler produces from each section, in the existing structures:

| v1 element | existing structure | evidence |
|---|---|---|
| `on <event>` handler | `CAIEventReaction` linked to the `CAIEvent` of `CStateMachine` | `event_reaction.h:39-112`, `event_reaction.cpp:34-54`, `event_reaction_container.h:64-104` |
| handler body | one `CAILogicActionCode` (the `code` action) holding the compiled bytecode, run via `CStateInstance::interpretCode` | `generic_logic_action.cpp:2680-2704`, `state_instance.cpp:195-201` |
| `fn` | script callback for the name (`FUNCTION` / `CALL` opcodes) | `script_vm.cpp:883-916`, `state_instance.cpp:96-117` |
| expression / statement | bytecode of the existing VM opcodes (`JE`, `JUMP`, `SET_VAR_VAL`, `NATIVE_CALL`, ...) | `script_vm.h:239-304`, `script_vm.cpp` |
| `routine` | `SKaiSchedule` (same rows and validation as the NPC-40 table) | `kai_schedule.h`, `kai_schedule.cpp` (`parseTable`) |
| `param` / `template` | no runtime storage; parameter reads lower to the effective literal, the template line is the first table line of the routine (`SKaiSchedule::TemplateOptions`, `TemplateLine`) | `kai_script_compile.cpp` (`compileRoutine`, `applyTemplateOptions`), `kai_schedule.cpp` (`parseTemplateLine`) |
| `npc` properties | KAI template fields: role/post/sheet (NPC-48 `kai_roles.*`) | `06 Routine Design.md` |
| `behaviour` | group variable `__kai_behaviour_current`, enter/leave callback fragments in the handler preamble, one synthesized `timer_t<slot>_triggered` handler for `every` (section 5.12) | `kai_script_compile.cpp` (`compileBehaviourFragments`, `compileGo`, `compileBehaviourTimerHandler`) |

Lowering notes for NPC-73:

- The existing user-function callbacks take no arguments and return no value:
  `CStateInstance::callScriptCallBack` ignores `inParamsSig`, `outParamsSig`
  and the stack (`state_instance.cpp:109-117`). The v1 compiler lowers `fn`
  parameters and the return value into compiler-reserved group variables
  (`__kai_fn_<name>_<param>`, `__kai_fn_<name>_ret`): caller assigns the
  arguments, emits `CALL <name>`, reads the return variable. Without
  recursion (section 5.6) one static slot per function and parameter is
  enough, and handler re-entry cannot interleave because scripts run to
  completion on the tick thread.
- `return` in the middle of a function compiles to assignment of the result
  and `JUMP` to the end (`EOP`); the VM has no return opcode in a callback.
- `break` compiles to `JUMP` to the loop end; `while` to a `JE`/`JUMP` pair
  as in the old compiler.
- `for` over a list is unrolled before code generation; `name[INT]` is
  replaced by the element literal.
- A handler body is compiled to a fresh bytecode block; the handler's
  bytecode ends with `EOP` like every compiled script.
- `wait` (NPC-91) compiles to the timer statements above plus a resume
  dispatch at the block entry: for every wait site of the handler
  `PUSH_VAR_VAL __kai_wait_<slot>_<n>` / `JNE` to the resume point of that
  site, and a second handler entry for `timer_t<slot>_triggered` over the
  same block, so the existing dispatch (`kai_script_runtime.cpp`
  `dispatchStateEvent`) runs the continuation when the timer fires. Arming
  a wait first clears the flags and timers of the other wait sites (one
  outstanding wait per group). A handler for a cancel cause of section 5.10
  runs the cancel-all prefix instead of the dispatch on its own event (its
  wait timer still runs the dispatch); a file without such a handler gets a
  synthesized cancel-only handler.
- `behaviour` (NPC-92) lowers to callbacks registered after the `fn`
  callbacks in the handler preamble, one group variable for the current
  behaviour id and one reserved user timer for all `every` bodies of the
  file; `go` emits the leave dispatch, the id store, the enter call and
  the timer arm. A file without behaviours emits none of these.
- `local` (NPC-106) uses one compiler-reserved slot `__kai_l_<n>` per
  declaration. Inside the local's scope, reads and assignments emit that
  slot instead of the source name; outside the scope the parameter, group
  variable or enclosing scope is visible again. The slot is rewritten each
  time the declaration statement runs (per loop iteration, handler entry or
  function call); recursion is rejected, so one static slot per declaration
  is enough.
- `const` (NPC-107) has no runtime storage: a read of a const name compiles
  to the literal value at the point of use.
- `param` (NPC-108) has no runtime storage either: the default from the
  `npc` block (or the value of the routine `template` line when overridden)
  is substituted for every read at compile time. The compiler emits the
  template line as `template ; name=value ; ...` as the first line of the
  routine table and checks each option name and type against the `param`
  lines; failures name the table line and are reported at the script
  template line.
- No new opcode, no VM change, no native change.

## 9. Regeneration

The name lists in section 6 are extracted from the code tables:

```sh
# events (36)
grep -o 'addEvent("[a-z0-9_]*"' ryzom/server/src/kai_service/event_reaction_container.h | sed 's/addEvent("//;s/"//'
# action verbs (41)
grep -o 'BUILD([[:space:]]*"[a-z0-9_]*"' ryzom/server/src/kai_service/generic_logic_action.cpp | sed 's/.*"\([a-z0-9_]*\)"/\1/'
# native signatures (230)
grep -h -E '^[[:space:]]*REGISTER_NATIVE_FUNC\(functions, [A-Za-z0-9_]+\)' ryzom/server/src/kai_service/nf_static.cpp ryzom/server/src/kai_service/nf_state_instance.cpp ryzom/server/src/kai_service/nf_grp.cpp ryzom/server/src/kai_service/nf_grp_npc.cpp ryzom/server/src/kai_service/nf_kai.cpp | sed 's/.*functions, //;s/).*//'
```

Native counts measured at NPC-172: 230 signatures under 184 names, 34 names
with more than one signature (the commented-out registrations of
`nf_grp_npc.cpp` are not counted, so the pattern is anchored at the line
start).

## 10. Open points for the next packages

- NPC-71: the parser reports `file:line:col`; `col` counts characters from
  the start of the line to the first character of the token.
- NPC-72: the overload rules of section 5.9 are the whole type system; if a
  common overload stays ambiguous in practice, add a typed helper native
  name in the KAI copy instead of a cast syntax in the format.
- NPC-73: equality test against a hand-built group compares the state
  machine event reactions, the action tree (`code` action with its bytecode
  source or opcodes) and the compiled `SKaiSchedule`.
- NPC-76: decide whether KAI-owned groups keep the old `.ai` loader beside
  v1; this spec assumes yes for existing content.

## 11. Fauna group binding (NPC-236)

A `.kai` script can bind to a fauna group (`CGrpFauna`, the kai_service
fauna clone with its persistent state instance) while the server CVar
`kai.KaiFaunaScripts` is on (default off). With the CVar off a fauna group
keeps the plain rejection `group '<name>' is not an NPC group`. The bind
path is unchanged: `kaiLoadScript` resolves the group by alias and the
script header binds it (see 11.1). The fauna driver already drives the
persistent state instance every tick (`CSpawnGroupFauna::update` calls
`getPersistent().updateStateInstance()`), so the handler, timer, user-event
and saved-variable machinery of sections 5.4, 5.10 and 5.15 works on a fauna
binding without new event plumbing.

What does not work is everything built on the NPC group classes: the routine
controller and its verbs, behaviours and `go`, the `say`/`emote`/`sit_down`/
`stand_up` verbs, NPC movement, faction, profile, phrase, mission and chat
natives, `queryEgs` and `aiAction`. Their native bodies `dynamic_cast` the
`CGroupNpc` group or its bot profiles and would stop the handler or crash;
running such code on a fauna group is refused at load, there is no partial
fauna mode (`KAI_FAUNA::validateFaunaGroup`, `kai_fauna_scripts.cpp`).

### 11.1 Header and properties

The grammar keeps the unchanged `npc <alias>` header: `<alias>` is the group
alias the script binds to (group name or numeric alias, same alias check as
for NPC groups). The NPC template properties of section 5.2 parse but are
ignored on a fauna group - the group keeps its primitive fauna profile (the
`ai_activity`/`ai_movement` profile and its aggro sheets): `role` other than
`npc`, `post`, `sheet`, `offduty` and `swim` each log one `is ignored on a
fauna group` warning at load. A `routine` section is rejected (11.4).

### 11.2 Events a fauna binding can use

The fauna driver feeds the state-instance events its own profile produces:
`start_of_state` and `end_of_state`, `state_timeout` (the positional state
timeout), `timer_t0..t3_triggered` (user timers, including the reserved
`wait` slots), `user_event_0..9` (`trigger_event_N` and `setEvent`),
`bot_begin_fight` and `bot_target_killed` (the fauna fight profile),
`group_spawned` (first bot spawned), `group_despawned` (last bot despawned)
and `egs_up` (EGS up after a reload). NPC-only events (`escort_*`,
`variable_*_changed`, `player_target_npc`, `player_follow_npc`, the
trigger-zone events) never fire for fauna: a handler for one is legal and
simply never runs. `group_under_attack` and `group_attack_end` fire only if
the fauna profile's aggro machinery raises them (sheet-driven
`_ai_predateur` aggression).

### 11.3 Verbs of the fauna subset

The verbs whose lowering needs only the state instance and the group:
`spawn`, `despawn` (incl. `despawn immediately`), `trigger_event_N`,
`set_timer_tN`, `wait`, `cancel_wait` (lowering table: section 5.11).
`say`, `emote`, `sit_down`, `stand_up` are not in the subset. `fn`, `if`,
`for`, lists, `saved`, `param`, `const` and expressions are compile-time
machinery and fully available.

### 11.4 Load-time rejection of NPC-only constructs

`validateFaunaGroup` runs on the compiled group after `compileScript`
succeeded, before the binding exists, and scans the handler bytecode
linearly with the opcode widths of the balance checker
(`checkKaiRegionStackBalance`, `kai_script_compile.cpp`):

- a `routine` section: `the routine section is not available on fauna groups`;
- a `NATIVE_CALL` whose internal name is not in the fauna allowlist:
  `native '<name>' is not available on fauna groups`;
- a `FUNCTION` or `CALL` name word starting with `__kai_`: `behaviours and
  go are not available on fauna groups`. The handler heads carry every
  `behaviour` section as the internal functions `__kai_behaviour_<name>_
  enter/leave` even when no `go` uses them, so a behaviour is rejected as a
  whole instead of half-working. User `fn` names cannot start with `__kai_`
  (reserved words, section 6.1), plain user `fn` calls stay allowed, and the
  compiler's own `__kai_fn_*`/`__kai_wait_*` names are variable words, not
  `FUNCTION`/`CALL` names.

Any error rejects the script (each error is also an `nlwarning` at load).

### 11.5 Fauna native allowlist

100 signatures of the v1 whitelist (section 6.5) whose bodies work on any
`CGroup` state instance; the full list with its category comments is
`kai_fauna_scripts.cpp`. In name groups:

- group state and spawn: `spawn`, `despawn`, `setAutoSpawn`, `isAlived`,
  `isGroupAlived`, `getMidPos`, `aiActionSelf`;
- aggro lists: `setAggro`, `setCanAggro`, `clearAggroList`,
  `getAggroListSize`, `getAggroListElement`, `setAggroListTarget`,
  `setGroupAggroListTarget`, `setManagerAggroListTarget`,
  `getCurrentPlayerAggroListTarget`, `getRandomPlayerAggroListTarget`;
- HP: `setMaxHP`, `setHPLevel`, `setHPScale`, `scaleHP`, `downScaleHP`,
  `upScaleHP`, `addHP`, `setBotHPScaleByAlias`;
- bots and players: `getBotIndex`, `getBotIndexByName`, `getBotEid`,
  `isBotAlived`, `isPlayerAlived`, `getPlayerStat`, `getPlayerDistance`;
- state instance: `setEvent`, `getEventParam`, `getStateName`, `import`,
  `setTimer` and the timer family (`timerAdd`, `timerDisable`,
  `timerSuspend`, `timerResume`, `timerIsEnabled`, `timerIsSuspended`,
  `timerSetRyzomDaytime`), the `getNelVar`/`setNelVar`/`setGlobalNelVar`/
  `delNelVar` family;
- server time: `getServerTime`, `getServerTimeStr`, `getRyzomDate`,
  `getRyzomDateStr`;
- zone lookups (read-only): `getZoneWithFlags`, `getNearestZoneWithFlags`,
  `getNearestZoneWithFlagsStrict`, `getNeighbourZoneWithFlags`;
- math, strings, context and logging: the whole `nf_static` math/string
  group (`abs`..`tanh`, `clamp`, `rndm`, `strlen`, `strtof`, `substr`,
  `md5sum`), `context`, `getName`, `debug`, `info`, `warning`.

Everything else on the whitelist is rejected: the NPC chat/phrase/mission
natives (`npcSay*`, `emote_*`, `setSimplePhrase*`, `talkTo`, `phrase*`,
`mission*`, `giveItem*`), profile and group params (`queryEgs`, `aiAction`,
`setAttackable`, `setHealer`, `maxHitRange`, `setRespawnTime`,
`setDespawnTime`, `despawnManager`, `despawnBotByAlias`, HP triggers), NPC
movement and player handling (`startMoving`, `startWander`, `stopMoving`,
`wander`, `waitInZone`, `followPlayer`, `moveToZone`, `facing*`, `summonPlayer`,
`teleport*`, `setPlayerController`, `clearPlayerController`), modes
(`sitDown`, `standUp`, `setMode`, `postNextState`), faction, named entities,
group templates and child groups (`newNpcChildGroup*`, `getGroupTemplateWithFlags*`,
`spawnManager`, `addFaction`, `removeFaction`), sheets and URLs
(`setSheet`, `setClientSheet`, `setUrl`, `clearUrl`, `rename`, `setZoneState`,
`setVisualProperties` via `vpx`), data state (`dataGetVar*`, `dataSetVar*`,
`dataSave`), the `kai*` context natives (they read the routine controller),
the remaining `kai*`-group helpers, and `break` (stub body).

### 11.6 Runtime behaviour of a fauna binding

- `SBinding::Fauna` marks the binding. The per-tick NPC machinery in
  `updateInstance` (routine controller derive/switch, ambient chatter,
  guard/gossip/scene/attraction machinery) skips fauna bindings;
  `dispatchStateEvent` runs only the handler loop and the saved-variable
  sync for them.
- Fauna bindings are not watched by the hot reloader (`KaiHotReload`,
  `kai_hot_reload.cpp`);
  `kaiLoadScript` rebind is the reload path.
- The `CGrpFauna` destructor drops the binding after the despawn handlers
  ran (the AUDIT-153 reasoning of the NPC destructor), so a later alias or
  instance number never inherits the runtime state of a destroyed group.
- Tests: `tests/kai_fauna_scripts_test.cpp` (`ryzom_kai_fauna_test`) cover
  the accepted subset and each rejection class. Example script:
  `data/scripts/fauna_dunesofexil_carnivore.kai` (not activated in any cfg;
  activation and in-game acceptance are owner decisions).

## 12. Spoken gossip lines (NPC-241)

A pair-chat gossip exchange (`updateGossip` -> `exchangeGossip`) can speak one
short rumor line in game chat so the exchange is audible. No script grammar is
involved; the keys are CVars and the lines come from a data pool:

- `KaiGossipSpeechChance` (default 40): percent chance that one exchange
  speaks; 0 keeps the exchange silent as before.
- `KaiGossipSpeechFile` (default empty): rumor pool file; empty file keeps
  spoken gossip off.
- Pool: the unchanged KAI_AMBIENT pool format (`kai_ambient.h`), activity
  `chat`, `txt=` `say`/`shout` rows only, so the lines go out as plain chat
  sentences and survive an IOS restart without registered phrases. Example
  pool: `projects/kai-service/data/kai_gossip_chat.txt`.
- One line per exchange, one speaker picked by chance and a coin flip; a
  sleeping or fighting side stays silent (the line then goes to the other
  side); the line rides the shared speech throttle (`gateScriptLine`,
  general episode), so it cannot spam a channel or duplicate a scene or
  ambient line of the same group. No line repeats the group's own last
  spoken phrase.

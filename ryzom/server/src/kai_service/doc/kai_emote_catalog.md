# KAI emote animation catalog

Package NPC-129. One list of the emote animations a KAI NPC can actually play,
the situation defaults the global layer picks from, and the names KAI rejects.
Code: `kai_emote.h/.cpp`. Validation: `kai_script_semantic.cpp` (load time),
`emote_s_`, `emote_css_` and `emote_ss_` in `nf_grp_npc.cpp` plus the `emot`
logic action in `generic_logic_action.cpp` (runtime).

## 1. Sources of truth

Leveldesign classic-next-2 (read only):

* `game_element/emotes/list.emot`: 111 names.
* `game_element/anim/anim_set/homin/fy_hom_emots_a__.animation_set`: the
  animation states a homin NPC can play.

A name is a KAI emote when it is in `list.emot` **and** has a character
animation state in the animation set. 79 names qualify.

## 2. Excluded names

| Name | Reason |
|---|---|
| `firework_01` .. `firework_30` | item/FX behaviours. Their state in the animation set only carries a particle effect (`fx` / `PSName`), no character animation, and EGS rejects them in `cbClientSendEmote` (`client_messages.cpp`). |
| `FBT` | beta test animation (`FY_HOM_Emote_BETA_testeur.anim`). |
| `breakdance` | listed in `list.emot`, but it has no state in `fy_hom_emots_a__.animation_set`, so there is nothing to play. |

30 + 1 + 1 excluded out of 111 leaves 79 valid names.

## 3. Valid names (79)

`afk`, `agree`, `alert`, `angry`, `apologize`, `applaud`,
`ashamed_disgusted_desillusioned_loathing_pitying`, `blush`, `bow`,
`brave_great`, `burp`, `bye`, `calm`, `cheer`,
`cold_contemptuous_disdainful_haughty_megalomaniac_obnoxious`, `cry`,
`curious`, `dance`, `disagree`, `discreet_hardsilence`, `doubtful`, `dramatic`,
`drunk`, `exercise`, `fearful_insecure_nervous_panic_scared`, `firm`,
`follow`, `forgive`, `gesture`, `giggle`, `go_away`, `guilty`, `heroic`,
`hungry`, `impatient`, `indifferent_neutral_noclue_resigned`, `interested`,
`kiss`, `kneel`, `laugh`, `lol`, `none`, `over`, `petulant`, `playful`,
`point`, `pointback`, `pointleft`, `pointright`, `pompous`, `praying`,
`puzzled_thoughtful_troubled`, `relaxed`, `relieved_sigh`, `revengeful_spitful`,
`rice`, `righteous`, `roar`, `sad`, `serious`, `shifty`, `shocked`, `silly`,
`sincerely`, `sleepy_yawn_tired`, `smack`, `smile`, `squeamish`, `surprised`,
`suspicious`, `thank`, `thirsty`, `unhappy`, `unwilling`, `victory`, `wait`,
`wave`, `wicked`, `youandme`

Exact lowercase spelling, case sensitive. `appreciate` was never a client
emote animation; the KAI showcase scripts used it before this catalog existed
and now use a valid name.

## 4. Situations (global layer)

A KAI feature that wants a mood rather than one animation asks for a situation
(`KAI_EMOTE::HOSTILE`) and `pickEmote()` returns one name of its default list:
index `randValue % list size`, skipping the previous pick while the list has
another entry, so repeated picks do not repeat the same animation.

| Situation | Default emotes, in pick order |
|---|---|
| `GREET` | smile, wave, bow, agree, thank, bye |
| `HOSTILE` | gesture, wicked, go_away, angry, point, suspicious |
| `ALERT` | alert, point, firm, serious |
| `FEAR` | fearful_insecure_nervous_panic_scared, cry, unhappy, kneel |
| `RELIEF` | relieved_sigh, smile, calm |
| `POINT` | point, pointleft, pointright, pointback, alert |
| `CHEER` | applaud, cheer, laugh, lol, giggle |
| `DANCE` | dance, playful, silly, cheer, giggle |
| `TRAIN` | exercise, firm, serious, alert |
| `WIN` | heroic, victory, brave_great, cheer, applaud |
| `GRIEF` | cry, sad, kneel, praying, unhappy |
| `DRUNK` | drunk, burp, smack, silly, laugh |
| `EAT` | hungry, smack, thank |
| `SLEEP` | sleepy_yawn_tired, afk |
| `RELAX` | relaxed, relieved_sigh, calm, sleepy_yawn_tired |
| `CHAT` | smile, laugh, giggle, playful, curious, puzzled_thoughtful_troubled, surprised, suspicious, shifty, calm, serious, doubtful |
| `INTERACT` | agree, disagree, wait, impatient, point, pointleft, pointright, pointback, thank, apologize, forgive, blush, go_away, follow, youandme |

Every entry of every list is a name of section 3.

## 5. Local scripts

The situation lists are only the default layer for global KAI features. A local
`.kai` script names its animation explicitly with `emote "name"` and may use
**any** name of section 3, not just the situation defaults. Unknown names fail:

* at load, when the verb holds a string literal: `unknown emote '<name>' (not a
  client emote animation, see doc/kai_emote_catalog.md)`;
* at runtime, when the name comes from a variable or a function result: the three
  natives log and play nothing - `emote_s_: unknown emote '<name>', in group
  '<name>'`, `emote_css_: unknown emote '<name>', bot '<name>' in group '<name>'`,
  `emote_ss_: unknown emote '<name>', in group '<name>'`;
* at the `emot` AIActionSet logic action (generic_logic_action.cpp), which logs
  `emot (<node>) emot name '<name>' is not a KAI emote (see
  doc/kai_emote_catalog.md)` and does nothing. AUDIT-148 closed these three
  ungated paths: `CAIS::getEmotNumber` also resolves `firework_01..firework_30`,
  `FBT` and `breakdance`, and a server-side `SET_BEHAVIOUR` bypasses the EGS
  client check, so without the gate a data script or an AIActionSet could ask for
  a behaviour with no emote animation. `emote_ss_` also refuses a target entity id
  outside the AI creature range (`RYZOMID::bot_ai_begin..bot_ai_end`): EGS applies
  `SET_BEHAVIOUR` to whatever id the message carries.

Dynamic expressions (`emote str`, `emote nameOf(...)`) stay loadable: their
value is only known at runtime, where the same catalog check applies.

## 6. Data-file animations (NPC-130)

KAI-only data files can attach a catalog animation to an ambient line or a
scene line. Both forms are validated at load time against the same 79 names,
and they play by default.

Ambient pool (`KaiAmbientFile`):

```
chat;NPC_AMB_TAVERN_LAUGH;say;role=merchant;anim=laugh;prio=15
work;NPC_AMB_FORGE_YAWN;shout;anim=sleepy_yawn_tired
```

Scene file (`KaiSceneFile`):

```
scene;market;1200
point;wp_tavern_table_1
point;wp_tavern_table_2
npc;190166155
npc;190166546
emote;smile
say;The market was busy again today.
emote;laugh
say;It was. The caravans brought fresh tool steel.
```

`anim=` is optional and may appear anywhere among the condition tokens, at
most once per row. `emote;<name>` must be followed by its `say;` line in the
same scene. Invalid or repeated names reject the file with `file:line`.
An ambient `anim=` never plays for a guard in a work slot (watch, post, patrol
duty): the duty line stays speech-only (NPC-184).

## 7. Runtime reactions (NPC-132)

Passive social greeting, CVars: `KaiSocialRadius` (8 m, 0 = off),
`KaiSocialCooldownSeconds` (120) and `KaiSocialThinkIntervalTicks`
(10 ticks = 1 s). Free standing NPCs in a
free-time activity (`chat`, `look`, `wander`) or gap greet a player entering
range once with a `KAI_EMOTE::GREET` name via `sendGroupAnimationEmote(...,
"social")`; staying in range never repeats, leaving and re-entering does after
the cooldown, hostile witness scores are skipped and the nearest NPC wins per
player in one scan tick.

Danger fear and relief, CVar `KaiDangerEmoteIntervalSeconds`
(15, 0 = one emotion per episode). A
cowering civilian (NPC-86b danger response) plays a `KAI_EMOTE::FEAR` name on
trigger/arrival and repeats it at the interval while cowering; when the fight
source ends it plays one `KAI_EMOTE::RELIEF` name before the routine resumes.
Logs `KAI emote: group '...' ... danger fear/relief '...'`.

## 8. Event reactions (NPC-133)

Attraction viewers, CVar `KaiAttractionEmoteIntervalSeconds`
(15, 0 = arrival only). When a watching
NPC reaches its spot (`destination_reached*`) it plays one `KAI_EMOTE::POINT`
name via `sendGroupAnimationEmote(..., "attraction")` and logs `KAI emote:
group '...' ... attraction point '<name>' event=<id>`. While it stays at the
spot it repeats every interval, alternating deterministically between
`KAI_EMOTE::POINT` and `KAI_EMOTE::FEAR` (hash of alias/event id); nothing is
played while walking to the spot or after the event ends.

Fight outcome: on `group_attack_end` a
group that killed a target (`bot_target_killed`) and still has a living bot
plays a `KAI_EMOTE::WIN` name and logs `... victory '<name>' kills=<n>`; a group
that started the fight with living bots and lost at least one but still has a
survivor plays a `KAI_EMOTE::GRIEF` name and logs `... grief '<name>' lost=<n>
alive=<n>`. If both apply, both are sent in the same tick (grief last). A wiped
group and a dead single-bot group have no survivor to animate; player-kill
heroic stays outside KAI because EGS does not report it to KAI.

## 9. Routine showcase snippets (NPC-134)

Copyable script behaviours using only the 79 catalog names. Local scripts may
use any catalog name with `emote "<name>"`; all names below pass
`KAI_EMOTE::isValidEmote`.

```kai
behaviour festival_dance
  every 10s
    if kaiIsInterrupted() == 0:
      emote "dance"

on user_event_9
  if kaiDayType() == "festival" and kaiActivity() == "look" and kaiIsInterrupted() == 0 and kaiRoll(2, 0.5) == 1:
    go festival_dance
  else:
    go idle
```

```kai
behaviour weapon_training
  every 15s
    if kaiIsInterrupted() == 0 and kaiIsOnPatrol() == 0 and kaiActivity() == "wander":
      emote "exercise"
    if kaiIsInterrupted() == 0 and kaiIsOnPatrol() == 0 and kaiActivity() == "look":
      emote "exercise"

on user_event_9
  if kaiRole() == "guard" and kaiIsOnPatrol() == 0 and kaiIsInterrupted() == 0 and kaiActivity() == "wander" and kaiRoll(3, 0.6) == 1:
    go weapon_training
  if kaiRole() == "guard" and kaiIsOnPatrol() == 0 and kaiIsInterrupted() == 0 and kaiActivity() == "look" and kaiRoll(3, 0.6) == 1:
    go weapon_training
  if kaiActivity() != "wander" and kaiActivity() != "look":
    go idle
```

```kai
behaviour tavern_drunk
  on enter
    drinks = 0
  every 20s
    if kaiIsInterrupted() == 0:
      drinks += 1
      if drinks >= 3:
        if kaiRoll(4, 0.25) == 1:
          emote "burp"
        else:
          emote "drunk"

on user_event_9
  if kaiActivity() == "chat" and kaiDayType() == "workday" and kaiIsInterrupted() == 0 and kaiRoll(5, 0.4) == 1:
    go tavern_drunk
  else:
    go idle
```

`idle` is the no-op reset behaviour (`behaviour idle` with `on enter
info(...)`). `kaiIsOnPatrol()` is read-only and returns 1 while the group has
an active KAI patrol; guards on patrol never train.

## 10. Free-time dance scheduling (NPC-245)

`dance` has a client animation state (section 3), so nothing about the
animation blocks it; whether an NPC dances is a scheduling question. Before
NPC-245 every `dance` line sat behind `kaiDayType() == "festival"` or a
`day;festival` scene, so on workdays (six of the seven Ryzom weekdays) no NPC
danced at all and even festival dances needed the rare free-time roll.

| Group | When it dances |
|---|---|
| Citizens (`dyron_citizen*`, except iluo) | free-time `social_life`: festival days dance outright on the look/chat roll; workdays dance with a 1-in-4 `rndm` chance inside the same roll branch (roughly one dance every few minutes per free citizen) |
| iluo (`dyron_citizen_iluo`) | the village dancer: dances while sweeping the festival ground (work slot) and in chat rolls on any day |
| Merchants, suppliers, sage, messenger, welcomer, intendant, foremen, captains | festival days only, inside free-time chat/look rolls; never during a work slot |
| Guards | never dance on duty; free-time rolls stay calm and watchful (weapon training is the guard free-time activity, section 9) |
| Scenes | `festival_fire_dance`, `tavern_festival_band`, `market_festival_contest` stay `day;festival` gates in `data/kai_dyron_scenes.txt` |
| Gatherings | no dance rows; viewers join giver/scene rows only |

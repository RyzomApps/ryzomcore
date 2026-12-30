# Dyron showcase scene (dev-beta scene data)

Dyron, Dunes of Exil (fyros mainland). Data read from the leveldesign
primitives of branch `shard/classic-next-2` (`primitives/fyros/dunesofexil/*`)
with `projects/kai-service/tools/kai_poi_scan.py`; the leveldesign checkout is
a read-only source, the authored data lives here.

## Files

- `kai_waypoints_dyron.txt`: waypoint table for the CVar `kai.KaiWaypointsFile`
  (real coordinates, zone column from the `npc_zone` the point sits in).
- `dyron_citizen.kai`: citizen, road wander between districts, graveyard look.
- `dyron_merchant.kai`: bazaar merchant, stall work plus goods trip.
- `dyron_guard.kai`: town guard, patrol rows over the real districts.
- `dyron_sage.kai`: anchored giver, whole day work at the post (NPC-48 rules).

## Who owns which part of the scene

- KAI owns the groups the scripts are loaded on: the urban merchants, citizens,
  trainers, givers and guards (`urban_fyros_dunesofexil.primitive`) and the task
  NPCs with their own zones (`task_fyros_dunesofexil.primitive`).
- AIS keeps the static `npc_bot` objects of the town: crates, barrels, bags,
  tents, merchant signs, the chariot, the kami altar, the steles and tombs
  (`botobject_fyros_dunesofexil_dyron.primitive`, `botobject_fyros_dunesofexil.primitive`).
  They have no routine and no schedule row; they stay on the AIS unchanged.
- AIS keeps the fauna: the `dyn_fauna_zone` entries of
  `dynfauna_fyros_dunesofexil.primitive` run on the existing fauna system, KAI
  touches none of them.
- The mixed-service case is the NPC-20/30/32/33 evidence (`03 Phase 2 - Side by
  Side.md`, `04 Phase 3 - Own NPC Subset.md`): KAI and AIS run in one instance
  and only the groups KAI bound get a routine.

## Scene gating

`data/kai_dyron_scenes.txt` uses the optional per-scene directives `day;` and
`window;` beside `scene;`, `point;`, `npc;`, `emote;` and `say;`:

- `day;any|workday|festival`: day type the scene may start on (default `any`).
- `window;HH:MM;HH:MM`: daily start window in Ryzom time; start is inclusive,
  end is exclusive (`00:00`..`23:59`, start before end; no overnight windows).

`sceneAllowedAt` in `kai_scene.cpp` checks both before the runtime claims points
or starts a scene. Invalid directives reject the whole file with `file:line:`.
The Dyron scenes use windows and day types to keep shared NPCs and POIs out of
overlapping scenes; align a scene's window with the participants' free-time
routine rows when adding or retiming it. `kai_scene.h` holds the full scene
file format.

## Street event crowds (NPC-178)

An optional `crowd;<radius>;<capacity>` line opens a viewer attraction at the
scene's first point when the scene starts and closes it when the scene ends or
aborts. Radius is 1..100 metres and capacity is 1..16 viewing spots. Viewers
are ordinary free-time NPCs selected by the existing attraction manager
(anchored roles, scene participants, patrols and busy NPCs are skipped); they
return to the routine slot valid when the event ends. Scenes without `crowd;`
stay participant-only.

## Loading

1. Set `kai.KaiWaypointsFile` to `doc/showcase/kai_waypoints_dyron.txt` in the
   KAI service cfg.
2. Enable the road router: `kai.KaiRoadsEnable = 1` (NPC-126), otherwise the
   wander rows fall back to the plain wander profile.
3. After the primitive group is spawned: `kaiLoadScript <aiInstanceNumber>
   <groupName> <script>`, one script per group.
4. In-game acceptance is owner-side (no agent client runs).

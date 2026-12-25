# Map scripting: entity input/output (task 24)

Approved by the user on 2026-12-03 ("Yes, that order"): map scripting first, so c1m1's
elevator works and the level can be finished. Tags as in `docs/PLAN_faithful_port.md`.

## 1. What the elevator needs (c1m1_hotel, from the map's own entity lump)

1. `func_button elevator_button`, an invisible brush `*5`, is used by the player.
   - `OnPressed` triggers `relay_top_button`, kills itself, and enables or disables some
     triggers.
2. `logic_relay relay_top_button`:
   - closes `elevator_1_door1` and `elevator_1_door2` (`func_movelinear`, parented to the
     car);
   - force-spawns `template_elevator_door_button`;
   - asks `logic_director_query ldq_elevator` `HowAngry`.
3. `ldq_elevator` `OutAnger` feeds `logic_case case_elevator`. Its cases 1–3 all trigger
   `relay_stop1`, which sends `elevator_1` `MoveToFloor stop1` after 1 s.
4. `func_elevator elevator_1` (`*41`, a flat 8-unit platform) moves down to
   `info_elevator_floor stop1`.
   - `OnReachedBottom` triggers `relay_elevator_reached_bottom`.
   - That relay unlocks `elevator_door_button1` (spawned by the template) after 4 s, and
     presses it itself after 60 s.
5. `elevator_door_button1` `OnPressed` opens the bottom doors (`SetPosition 0.9`) and
   disables `elevator_clip`.

Today none of these brush entities is drawn or solid. Only the classes merged into the world
(`func_detail`, `func_brush`, `func_breakable`, `func_illusionary`, `func_door`, `func_wall`)
are.

## 2. Facts

- **[SDK] entity I/O.** An output fires `target,input,parameter,delay,times` (times -1 =
  always). The fields are separated by `,` or, in L4D2's compiled lumps, by ESC (0x1b).
  - Targets match by targetname, with a trailing `*` wildcard, or by classname.
  - Special targets: `!activator`, `!caller`, `!self`, `!player`.
  - Every entity accepts `Kill`, `FireUser1`–`4` (giving `OnUser1`–`4`), and `Enable` /
    `Disable` where the class has them.
- **[Bin] `func_elevator`** (server.dll strings): inputs `MoveToFloor <floor name>` and
  `SetMaxSpeed`; outputs `OnReachedFloor`, `OnReachedTop`, `OnReachedBottom`.
  - Keys: `top`, `bottom`, `speed`, `acceleration`, `startsound`, `stopsound`,
    `BlockDamage`.
  - The cvar `elevator_movedelay` is 0.75 s ("Time delay for elevator movement start").
  - Its state includes the destination floor, start z, start speed, start time and
    acceleration.
- **[Bin] use.** The cvars are `player_use_radius`, `player_incap_use_radius` and
  `z_use_tolerance` (0.82). The radius is 96. Since 0.66.0 the whole search is the game's:
  `docs/SPEC_use.md`.
- **[Bin] positions** (1.0.0; `docs/SPEC_entities.md`, section 12). `MoveToFloor` moves the lift's origin to the floor
  entity's height, or to the lift's own `top` or `bottom`. (Until 0.66.6 the car's floor surface went there. That was a
  guess from c1m1's car, wrong for cars with walls and for drawbridges.)
  - 0.75 s after the lift stands, `OnReachedTop`, `OnReachedBottom` or the floor entity's `OnReachedFloor` fires.

## 3. Format: `.vmap` version 10

- `entities`: the compiled entity lump, byte for byte (keys, outputs, templates). The Vita
  parses it at load. This keeps the map's own data and stays moddable.
- `brush_models`: one record per separate brush entity:
  - its entity index (position in the lump; 0 = worldspawn) and BSP model number;
  - spawn origin and world bounds;
  - a range of chunks (drawn geometry) and of collision brushes (every brush of the model,
    with its own contents, planes moved by the origin);
  - flags: trigger (not solid), mover.
- A brush entity is separate when:
  - it has a targetname or a parent;
  - or its class can move or act: `func_button`, `func_movelinear`, `func_door`,
    `func_door_rotating`, `func_elevator`, `func_rotating`, `func_tracktrain`,
    `func_breakable`, `func_breakable_surf`, `func_physbox`, `func_wall_toggle`;
  - or it is a `trigger_*` (volume only).

  Other static brush entities stay merged into the world as now.
- `PropInstance.entity`: the entity index of a placed `prop_dynamic` or `prop_physics`
  (kNone for static props), so inputs such as `Enable`, `Disable` and `Skin` reach it.
- Separate models' chunks have no clusters (always drawn, frustum-culled), since they can
  move.

## 4. Runtime (`source/game/entities.*`)

- **Parsing.** The lump is parsed into entities (keys, outputs). Entities named by any
  `point_template` start unspawned.
- **Event queue.** Outputs post `(time, target, input, parameter, activator, caller)`. The
  queue is processed each tick, in order.
- **Classes, first set:**
  - `logic_auto`, `logic_relay`, `logic_timer`, `logic_case`, `math_counter`;
  - `logic_director_query` (`OutAnger` = `minAngerRange` until the director exists [Ours]);
  - `point_template` (`ForceSpawn` spawns its templates);
  - `func_button` (use, `Press`, `Lock` / `Unlock`, `OnPressed`, `OnUseLocked`);
  - `func_movelinear` (`Open`, `Close`, `SetPosition`, `SetSpeed`, `OnFullyOpen` /
    `OnFullyClosed`);
  - `func_door` (`Open`, `Close`, `Toggle`, use);
  - `func_elevator`;
  - `func_brush`, `func_wall_toggle` and `func_illusionary` (`Enable` / `Disable` /
    `Toggle`);
  - `trigger_once`, `trigger_multiple`, `trigger_push`, `trigger_hurt` (player only for
    now);
  - `prop_dynamic` (`Enable`, `Disable`, `Skin`).
- **Parenting.** A child follows its parent's movement.
  - v0.66.4: also the one made before the map starts. The converter lets physics props come to rest (`settle.h`), and the
    place in the map file is that one. What is attached to such a prop (a car's glass, light bar, sprites, beams) is moved
    by the same transform, `System::set_up_rests`. 29 parts in 6 maps.
- **Other inputs** (sound, shake, fade, glow, director, game events, orator, nav blockers) are
  accepted and counted, not acted on. The log lists them so nothing is silently lost.
- **Movers:**
  - Collision brushes of separate models move with the model: a trace tests them with its
    start and end shifted by the model's offset.
  - The player rides what it stands on: the ground brush's model moves the player with it.
  - Movers push what stands in the way since 0.66.0 (`docs/SPEC_entities.md`, section 3).
- **Use.** Square in walk mode (Circle before 1.0.0). In test builds SELECT+Circle starts the round again.
  - A ray from the eye up to 96 units against usable models' brushes.
  - Failing that, the nearest usable entity within the radius whose direction from the eye is
    within `z_use_tolerance` 0.82 of the view direction.
- **Rendering.** Separate models are drawn with their offset (MVP = view-projection ×
  translation). Hidden or killed ones are skipped.

## 5. Decisions made while implementing (0.25.0)

- **Lump files.** The `entities` section is the lump after the map's `_l_<n>.lmp` files are
  applied, as mapconv already did. c1m1's lump file holds the bottom button's outputs,
  including the relay's `Press` after 60 s.
- **Filters.** `filter_activator_team` is evaluated: the player is team 2 [SDK]. `Negated` is
  stored as its display text in these lumps ("Allow entities that match criteria"), so text
  starting with "Disallow", or "1", means negated. Other filter classes pass [Ours]. This
  matters for c1m1: the 10,000-damage `elevator_kill_trigger` is filtered to infected.
- **L4D2-only trigger outputs.** `OnEntireTeamStartTouch` and `OnEntireTeamEndTouch` fire
  with the player's own touch, since the player is the whole team until there are bots
  [Ours]. c1m1 unlocks the elevator button this way.
- **Timing [SDK].**
  - `logic_auto` fires 0.2 s after spawn: `OnMapSpawn`, `OnNewGame`, and `OnMultiNewMap` /
    `OnMultiNewRound` (L4D2's rules are multiplayer [Ours]).
  - A `logic_relay` without "allow fast retrigger" ignores `Trigger` until its last
    `OnTrigger` delay has passed.
  - `trigger_multiple` with no wait uses 0.2 s.
  - `trigger_hurt` hurts every 0.5 s, by `damage` × 0.5.
- **Kill** hides and removes from collision; `KillHierarchy` also kills the children.
- **Templates.** A second `ForceSpawn` re-spawns the same copy; Source would make a new one
  [Ours] debt.
- **Props.** A placed entity prop with `StartDisabled 1` is now converted (hidden until
  `Enable`) instead of dropped. Its collision stays out. [Ours]
- **Respawn** (a lost round, or SELECT+Circle in a test build) restarts the map's entities, so the scripts start over with
  the player.
- **trigger_push** gives a base velocity since 0.66.0, as in Source. `func_rotating` and
  `func_tracktrain` move since then too. All of that is in `docs/SPEC_entities.md`.

## 6. Task 24b: doors, glows and the game instructor (0.26.0)

Asked for on 2026-12-03, after the user reached the safehouse: "Theres no in game overlay over
the elevator button ... or one to say open the doors at the doors after reaching the ground
floor. Do the doors opening and closing".

- **What c1m1 shows [Data].** The "overlays" are two things in the map and the game files:
  - glows: the elevator's team trigger sends `elevator_panel` `StartGlowing`; the bottom
    relay sends `elevator_1_doors_shadow` (two `rendermode 10` props, never drawn, only
    outlined) `StartGlowing` after 4 s; the buttons send `StopGlowing`;
  - the game instructor: the same relay fires `elevator_open_game_event`
    (`info_game_event_proxy`, event `explain_hotel_elevator_doors`), which opens the lesson
    "Explain hotel elevator doors" in `scripts/instructor_lessons.txt`. Its caption
    alternates between "Pry open the doors to escape..." and "Be ready to fight the horde".
  - Doors: the lesson "Explain Use Door" opens on `entity_visible` for a
    `prop_door_rotating` and shows "Open/close door" while the door is the use target.
- **Files.** `gamefile` copies `scripts/instructor_lessons.txt` and
  `resource/left4dead2_english.txt` (UTF-16LE) byte for byte into the data folder.
- **Rotating doors [SDK].** `prop_door_rotating`: open = closed ± `distance` about the
  model origin (z, or the `axis` key's two points), at `speed` degrees/s; `opendir` 0 both
  ways (away from the user [Ours] rule: the side that takes the door's middle farther from
  them), 1 forward, 2 backward; `spawnpos`; `returndelay`; flags 2048 locked, 8192 use
  closes, 32768 ignore use. `func_door_rotating`: its own axis flags (64 x, 128 y), 2
  reverse, 16 one-way, 1 or `spawnpos` 1 starts open ([SDK] CRotDoor::Spawn; 20 in the maps), 256 use opens, `wait`. Inputs `Open`, `OpenAwayFrom`,
  `Close`, `Toggle`, `Lock`, `Unlock`, `SetSpeed`, `SetRotationDistance`; outputs `OnOpen`,
  `OnClose`, `OnFullyOpen`, `OnFullyClosed`, `OnLockedUse`.
- **Transforms.** Entities, brush models and props now carry a rigid transform (rotation and
  translation) instead of an offset; children follow their parent's rotation too. Collision
  brushes of moved models are re-planed (n' = R n, d' = d + n'·t); the renderer draws with
  `view-projection × M` and culls by the moved box. The player rides a turning platform by
  where the spot under the feet has gone.
- **Door collision.** A door's `.phy` hulls are written as an entity model (`BM_PROP`), so
  they turn with the door. Doors stay out of static collision.
- **Glows.** An outline round each glowing prop, seen through walls: the silhouette is marked
  in the stencil, then drawn shifted 2 pixels in 8 directions where it is not marked. Colour
  0.7 0.7 1.0 is [Ours] until the game's `cl_glow_item_r/g/b` defaults are read from its
  console.
- **Instructor.** `source/game/instructor.*` runs the lessons as written: open, close,
  success and update rules, the variables and the operators the lessons use, instance types
  and `fixed_instances_max`, `success_limit`, `display_limit`, `timeout`, `range`, and a
  lost target closing its lesson. [Ours]: updates every 0.5 s unless the lesson gives
  `update_interval`; `entity_visible` is raised when a watched entity comes within 1,000
  units and 60° of the view (no line-of-sight test); counts are kept for the session only
  (the game saves them); weapon tests fail until there are weapons; the caption is drawn with
  the debug font, and `+use` is shown as `[O]`.
- **Not yet:** saving lesson counts. Since then: door sounds (0.34.1), doors
  held back by the player (0.35.4) and by bots and infected (0.65.0), the game's hint look (0.27.0) and its
  whole hint system (0.63.0), doors that break (`docs/SPEC_breakables.md`).

## 7. What came later

Fire and particles (0.31.0, 0.33.0), sounds (0.34.0), the director (0.40.0), breakable glass (0.29.0) and doors
(0.53.6), and the game's own scripts (0.57.0). With 0.66.0: trains, turning brushes, held buttons, triggers for
bots and infected, the maps' scenes and scripted infected, and what hangs on animated props
(`docs/SPEC_entities.md`). Area portals are not used.

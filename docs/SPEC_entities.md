# What moves, hurts, talks and triggers in a map (0.66.0)

Tags as in `docs/PLAN_faithful_port.md`: [Data] the game's files, [SDK] the public Source SDK 2013, [Bin] facts read
from the game's DLLs, [Obs] observed, [Ours] our own choice (debt).

The input and output system itself is in `docs/DESIGN_entity_io.md`. Buttons and what USE finds are in
`docs/SPEC_use.md`. Things that break are in `docs/SPEC_breakables.md`. The code is `source/game/entities.cpp` and
`source/game/entities_small.cpp`. Counts are over the 58 campaign and survival maps, with the update's changes applied.

## 1. Trains (`func_tracktrain`, `path_track`)

`source/game/track_train.h`. [SDK] `CFuncTrackTrain` and `CPathTrack`, checked against [Bin] server.dll 0x101f3b60 to
0x101f7960.

- A train is put on its first `path_track` 0.1 s after it spawns. `startspeed` 0 counts as 100.
- It looks ahead along the path by half its `wheels` and heads from where it is to that point. Every train in the maps
  keeps its orientation (`orientationtype` 1 or a fixed one).
- A `path_track` it passes fires `OnPass` and can give it a new speed. At the end of the path it stops and fires
  `OnDeadEnd`.
- Two quirks of the game are kept:
  - At the path's end the way left is scaled by the signed old speed. A train that runs backwards stops up to two
    look-aheads short.
  - `SetSpeed 0` also forgets the old speed.
- [Data] ten trains in nine maps. Five maps cannot be finished without theirs: c3m1 (the ferry), c5m4 (the float), c11m2
  (the crane's dumpster), c12m3 (the engine that opens the bridge) and c13m1 (the bunker's door).

## 2. Turning brushes (`func_rotating`)

`source/game/rotating.h`. [SDK] `CFuncRotating`, [Bin] 0x100847b0 to 0x10085200.

- Ten times a second the speed gains a fifth, or loses a tenth, of `maxspeed` × `fanfriction` / 100, if flag 16 is set;
  else it changes at once. To turn the other way it stops first.
- Its sound's volume and pitch follow the speed.
- Flags: 1 starts on, 2 backward, 4 and 8 the other axes, 16 gains and loses speed, 32 hurts, 64 not solid.
- The axis is turned by the entity's own `angles` (c14m2's pump fan).
- [Data] 32 in 19 maps: the carousel, alarm lights, fans, the lift's pulleys. The one in the 3D sky is not drawn.

## 3. Pushing what stands in the way

`System::clear_way`. [SDK] `physics_main.cpp` and the game's own version, [Bin] 0x101441a0.

- Pushed: everything solid that stands on the mover or would be inside it at the end of its step.
- **Straight moves.** The body is moved along with it. If it does not get all the way, it must at least be free where it
  ends. Otherwise the mover is blocked, and nobody moves.
- **Turns.** The push is how a corner of the body's box moves with the mover. A rider therefore drifts outward slowly.
  The view turns along.
- A train with flag 512 goes the whole way even if a player is in it.
- L4D2 adds two more tries before a mover is held up: 16 units towards the middle of what the body stands on, and for a
  player a walk of 18 units away from the mover.
- A blocked train does 500 crush damage to an infected.
- Doors keep their own rule (`docs/SPEC_breakables.md`).
- **[Data]** c2m2's carousel cannot be ridden. Its deck lies under a brush that stops players and infected.

## 4. Triggers

### Who sets one off

[Bin] 0x101fa820. The spawnflags say who counts:

| Flag | Who |
|---|---|
| 1 | survivors and special infected |
| 2 | common infected and the Witch |
| 8 | physics props (ours do not set any off) |
| 64 | anything |

- Then the filter is asked: by team, infected class, model, class name or health. Several can be combined.
- `entireteam` is a team number (2 survivors, 3 infected). Everybody of that team who is alive must be inside. Those who are
  down are left out of the count, unless `allowincap` is 1.
- 102 triggers are meant for infected or for bots, for example the ceiling vents, the skylights and the train car of The
  Sacrifice. Before 0.66.0 only the player set triggers off.

### The kinds

- **`trigger_hurt`.** [SDK] The first one inside is hurt at once, then everybody inside every half second, by half of
  `damage`. Nobody gets through between two of these times unhurt. `damagemodel` 1 (nine of them) doubles the damage each
  time, up to `damagecap`, and starts over when 3 s have passed with nobody hurt.
- **`trigger_push`.** Flag 128: one push, then it is gone. Otherwise a base velocity in every tick; several add up.
  Upwards it works like gravity: 400 lifts nobody against 800. When it ends, the speed stays with the body. Common infected
  and the Witch are never pushed.
- **`trigger_look`.** Fires when the survivor inside has looked at the target for `LookTime` seconds, within `FieldOfView`.
- **`trigger_escape`.** Knows who is on the way to the escape (`docs/SPEC_director.md`).
- **`trigger_playermovement`, `trigger_auto_crouch`.** Whoever is inside crouches (2048), walks (4096) or cannot jump
  (8192). Walking is 85 units a second for every survivor. Common infected are left alone.
- **`trigger_upgrade_laser_sight`.** The weapon in hand gets a laser sight.
- **`script_trigger_once`, `script_trigger_multiple`, `script_trigger_hurt`, `script_func_button`, `script_nav_blocker`.**
  From the update's patches: a box given by `origin`, `extent` (half its size) and `angles` instead of brushes.
- **`trigger_remove`** (one, on c9m2, for items) does nothing yet.
- [Bin] `IgnoreFallDamage` and `IgnoreFallDamageWithoutReset` take the seconds as parameter, 10 without one.

## 5. What stops whom

[Bin] The trace masks are 0x201420b for survivors, 0x202420b for special infected and 0x202400b for common infected.

- `env_player_blocker` and `env_physics_blocker` are invisible boxes. [Bin] 0x100b8a50: `BlockType` 0 stops all players, 1
  survivors, 2 infected that people play, 3 all special infected; from 4 on (4 is for physics too) all players again. Common
  infected and the Witch walk through every one of them. [Data] 56 of them; No Mercy's subway alone has 39.
  - The game's fix scripts (`make_clip` in `anv_functions.nut`) make up to about 40 more per map when the round starts. They
    are entities like the map's own: named, turned by their `angles` (186 of 1,268), and `SetParent` hangs them on something.
    `c8m4_elevatorfix.nut` hangs one under the floor of No Mercy 4's lift, down the whole shaft, so that nobody falls through.
- `func_playerinfected_clip` only stops infected that people play. Since 1.1.0 it is kept apart, in `maps/<name>.vteam` (`docs/SPEC_modes.md`, section 8).
- `func_nav_blocker` and `script_nav_blocker` close nav areas. `teamToBlock` −1 closes them to everybody, 2 to survivors, 3 to infected.
  - [Bin] 0x1048c840, 0x1048c930: they **start open**, whatever the map says, until `BlockNav` (0x1048bd70); `UnblockNav` 0x1048c520. The public SDK's class starts shut. Taking that one closed 283 of them in 43 maps that the game leaves open (up to 0.66.6).
  - `affectsFlow` 1 (76 of them, in 25 maps): the way to the end does not lead through while it is shut (0x102ee100). Three seconds after one of these changes, the flow and the main route are worked out again (0x102e64a0, 0x102e6550).
- `func_nav_connection_blocker` (one, on c5m5) is only used when the nav file is made. There is nothing to do at run time.
- `func_nav_avoidance_obstacle` (15 on five maps) marks areas as costly for bots. See `docs/SPEC_survivor_bots.md`.

## 6. What hangs on an animated prop

- [SDK] `SetParentAttachment` puts an entity onto a point of its parent's model. `SetParentAttachmentMaintainOffset` keeps
  its place. In both cases it then follows that point as the animation moves it. `SetParent` alone follows the prop's origin.
- [Data] 22 maps do this with more than cameras and particles: the rescue boats, helicopters, the van and the plane of Dead
  Air, the APC of Blood Harvest, the bridge's ladder in The Parish.
- What hangs on a removed entity is removed with it. [Bin] 0x10065ece
- Sounds (`ambient_generic`) come from their `SourceEntityName` and follow it. An `info_target` is only followed with
  spawnflag 1 or 2.

## 7. The map's own infected

- **`info_zombie_spawn`** (about 230, not counting Witches). [Bin] 0x1029bd80. `SpawnZombie` picks from the population set
  that `population` names, by weight. The model's name decides the class. A common infected made this way rushes at once.
  The matching output fires (`OnSpawnNormal`, `OnSpawnTank`, …). The Tank in The Sacrifice's train car comes this way.
- **`commentary_zombie_spawner`** (11). [Bin] 0x103820a0. The class or the model is the input's parameter.
- **`env_rock_launcher`** (8). [Bin] 0x1036a300. Throws a Tank's rock at its target, or ahead. The rock is the same as the Tank's own
  (`source/game/rock.h`, 1.0.6): 800 units a second, 0.4 of the world's gravity, 50 health.

## 8. Explosions, fire and one-off damage

- **`env_explosion`** (nine). [SDK] Damage up to `iMagnitude` within `iRadiusOverride`. Flag 1 means no damage. The
  explosion itself counts as the attacker, so survivors take the full damage. `ignoredClass` leaves out survivors and
  special infected (1) or common infected (4).
- **`point_hurt`** (two). [SDK] The one who set it off is the attacker.
- **`func_extinguisher`** (two). Puts out fire (1), Spitter acid (2) and firecrackers (4) inside it once a second.
- How blasts reach somebody, who stumbles and how friendly fire is scaled is in `docs/SPEC_breakables.md`.

## 9. Scenes the maps play (`logic_choreographed_scene`)

`source/game/map_scene.h`. [Bin] `CSceneEntity`, 0x101bfb20 to 0x101cc8d0. [Data] 41 on 13 maps.

- The campaigns' opening conversations start this way: the scene's first trigger event sends `director
  FireConceptToAny <concept>`, and whoever has a line for it speaks.
- The Passing's finale has 23 scenes with lines of their own.
- `OnStart`, `OnTrigger1` to `OnTrigger16`, `OnCompletion` and `OnCanceled` fire at their times.
- An actor can be a `func_orator`, a named entity, or a survivor by name. A scene waits for an actor that is speaking
  when `busyactor` says so.
- **The scene files.** The marks "active" on a scene's actors and channels are written but never read by the game. Our
  converter used to skip lines with that mark off. 241 scenes lost their voices because of it, all of them from the
  pilot, the boatman, the soldiers and the like.
- `[Ours]` A conversion that does not know a scene fires all its outputs at once, so a map cannot get stuck.

## 10. The Sacrifice's finale (c7m3)

- Each generator is started by holding its button for 5 s. The first one starts the finale through the map's own script.
  `c7m3_port_finale` then runs the stages.
- [Bin] 0x1028afb0. From then on the round is lost, two seconds later, when fewer than one human or fewer than two
  survivors are alive. This rule ends with `SacrificeEscapeSucceeded`.
- `SacrificePlayerBeginsRun`, `SacrificeEscapeSucceeded` and `SacrificeEscapeFailed` send the game's own events.

## 11. The director's journal (Hard Rain)

[Bin] 0x10264510 to 0x10271140. `CreateNewJournal`, `WriteToJournal` and `ExecuteJournal` carry inputs from one map to
another. [Data] c4m1 writes what the survivors opened, and c4m4, the same streets in the storm, plays it back once.

## 12. Lifts (`func_elevator`)

- [Bin] 0x100e5310 `MoveToFloor`: `top` and `bottom` are the lift's own keys (heights of its own origin); any other word is an entity's name, whose height counts. The origin of the lift itself goes there, not its floor's surface.
- It starts `after` the input's delay, speeds up and brakes with `acceleration` (0: the same number as `speed`) and is there as soon as it would be without braking (0x100e5f70). 0.75 s after it stands, `OnReachedTop`, `OnReachedBottom` or the floor entity's `OnReachedFloor` fires (0x100e5750).
- [Bin] 0x102fc0b0: a bot counts as "on a platform" only while the lift itself is under its feet. When the team's leader stands on one, the bots come along (docs/SPEC_survivor_bots.md, section 16).
- **Who jumps in a lift** (1.0.6; client 0x10103f50, server 0x100f8f60): is taken along as long as they are over its floor, whether they stand on it or not, and
  is never pushed through its ceiling. Until 1.0.5 a jump in a rising lift could end on its roof.
- Loose things in it go along and fall again when their floor is gone (`source/game/tossed.h`).
- Not done: `blockdamage`.

## 13. Collision that hangs on a bone

- [Bin] 0x101969d0, 0x1013fbf0: a `prop_dynamic` whose model names `bone_followers` (or whose collision has more than one solid) is itself not solid. Each named bone carries a solid that is moved along every 0.1 s and pushes nobody. A name that is no bone of the model has no collision.
- 13 models with one solid are done since 0.67.0 (source/game/bone_follower.h): the cage doors of Hard Rain's lift, the tanker's rear, two awnings, the APC, the forklift, both bridge trains, the rescue helicopter, the race car, the lever and the van.
- Left: models with several solids (the C-130, the tanker's front, a fence, the burger signs) have no collision in converted maps; the props baked into the world (cage doors in c6m2 and c13m2) have theirs where the model's origin puts it.

## 14. Doors that meet somebody

- [Bin] 0x101441a0: every door is a pusher. What it meets is taken along if there is room, else the door is held up.
- A prop door held up fires `OnBlockedClosing` or `OnBlockedOpening` and tries again after `z_door_retry_interval` 1 s. One that was opening shuts; one that was shutting opens away from whoever is in the way; after `sv_prop_door_max_close_attempts` 8 tries it shuts through them.
- A door in the end saferoom that shuts on a common infected takes 25 health from it each time.
- A brush door (0x100a61c0) deals its `dmg` and turns back at once with all doors of its name; one with `wait` −1, or `forceclosed`, stays and goes on when it is free.
- When a player opens a door whose swing is not free on their far side, it opens the other way. Volumes without collision (fog, rain) do not count.

## 15. The gas cans (`weapon_scavenge_item_spawn`, `game_scavenge_progress_display`)

- [Data] c1m4 (35 places, 13 cans; 8 when alone), c6m3 (16) and c14m2. The map's `logic_case` draws the places with `PickRandomShuffle`: [Bin] 0x10112150, no place comes twice before all have come.
- [Bin] A poured can is a point for the team (0x1025dab0) and fires the `info_director`'s `OnTeamScored`. The survivor says `PlayerPourFinished` with `Score` and `ToWin`.
- [Bin] 0x103cda00: a can that is destroyed comes back where it was made after `scavenge_item_respawn_delay` 20 s. A can remembers its place while it is carried, put down or thrown.
- The counter on the screen: shown between `TurnOn` and `TurnOff`; its goal is `max` until `SetTotalItems`. [Data] resource/ui/hud/hudscavengeprogress.res.
- **Pouring** (1.0.6; 0x103cd680): within 65 units of the nozzle, 2 s with the button held, half of that on adrenaline. Without a nozzle the same button
  throws the can.
- Not done: a can that is shot burns for 10 to 15 s first; the Spitter's acid sets cans alight.

**The cola** (c1m2; 0x103cc4e0): handed over within 75 units of the hatch, 1.95 s with the button held. Thrown or dropped, it and the gas cans come to rest on
the floor. Propane, oxygen, fireworks and the gnome become loose props when they are thrown (0x103c87d0).

## 16. Left out

- `phys_convert` and the two mini-games that need it: the strength tester (c2m4) and the shooting gallery (c2m2).
- `env_entity_maker` with props (c1m3's mannequins).
- `env_weaponfire` (gunfire heard far off on c7m1), `env_airstrike_indoors` (c5m4), `func_ragdoll_fader`.
- Seen only: ropes, sparks, steam, `env_fire`, rain volumes, and the fog and colour volumes. `KNOWN_ISSUES.md` lists
  them. (Lamps, their glows and beams, and the exposure are in since 0.66.4: docs/SPEC_light.md.)

# Infected behaviour: clean-room specification (task 14e)

This document specifies the behaviour of the Vita runtime's infected. Every rule carries its
source:

| Tag | Source |
|---|---|
| **[Data]** | The game's own data files in the local install: model activities, sequence flags, movement, events (`.mdl`), navigation meshes (`maps/*.nav`). Read by our converter. |
| **[SDK]** | The public Source SDK 2013 (navigation-mesh file layout, generic Source activity/sequence semantics). |
| **[Obs]** | Behaviour anyone can observe playing the game. Stated qualitatively; no numbers are claimed from it. |
| **[Bin]** | Facts read from the game's own `left4dead2/bin/server.dll` in the local install (user decision, 2026-12-02): tuning-variable default values, and which of them a behaviour compares against what. Recorded here as numbers and rules in our own words. No code from the binary is copied, translated or kept in the repository. |
| **[Ours]** | Our own design choice or tuning value, chosen to look right; not claimed to match the game. |

## 0. How the [Bin] facts were read

- The binary's tuning variables are created with a name, a default value and help text. Their
  defaults were read from those constructor calls.
- A rule is recorded only where the code that reads a variable was located and its comparison
  was clear: what is compared with what, and which behaviour follows.
- The behaviour is split into actions named `InfectedWander`, `InfectedAlert`, `InfectedAttack`
  (with `ChaseVictim`, `PunchVictim` and `LostVictim`), `InfectedSitDown`, `InfectedLieDown`,
  `InfectedLeanOnWall`, `InfectedChangePosture`, `InfectedStaggerAround`, `InfectedShoved`,
  `InfectedFlee` and others. Our states map onto the first ones (section 4).
- Nothing in this document reproduces code. The working notes stay outside the repository.

Scope (user decision, 2026-12-02): infected wander, notice the player, chase along the navigation
mesh and play their real attack animations in reach. **No damage, health, weapons or deaths.**

## 1. Navigation data

- **[Data]** Every campaign map ships its navigation mesh as `left4dead2/maps/<map>.nav`. The
  install has 33 files.
- **[SDK]+[Data]** Layout: version 16, sub-version 14 (campaigns); the tutorials' version 15 /
  sub-version 13 files have the same layout. All 90 files (`maps/` and `update/maps/`) parse
  completely:
  - header: magic `0xFEEDFACE`, version, sub-version, BSP size, analysed flag
  - place directory: count, then a length and a name for each place
  - "has unnamed areas" byte
  - **[Data]** an L4D2 extension: a NUL-terminated map name (e.g. `c1streets`) and 2 bytes
  - area count, then one record per area:
    - id and attribute flags
    - north-west and south-east corners, plus the north-east and south-west heights
    - connections in 4 directions (N, E, S, W)
    - hiding spots, encounter paths, place
    - ladders up and down
    - earliest occupy times and light intensities
    - **[Data]** 6 L4D2 bytes: 4 bytes of per-area flags and 2 zero bytes. Kept raw, not
      interpreted.
    - visible areas, and the area to inherit visibility from
  - ladders, 60 bytes each
  - **[Data]** a 4-byte trailer
- We use the area rectangles, their corner heights, and the connections. Ladders are parsed and
  skipped, because infected ladder climbing is out of scope.
- **[Ours]** The converter crops the mesh to the region a `.vmap` covers. It keeps areas that
  overlap the region box grown by 64 units, and drops connections that leave it. The output is
  `<region>.vnav` next to the `.vmap`.

## 2. Legs and ways (0.66.6) **[Bin]**

`source/game/zombie_loco.*`, `bot_path.*`, `infected_way.*`. Until 0.66.5 the commons had an A\* and side-steps of our
own; the special infected still move by those rules (section 5). Now a common and the Witch take ten steps a second
(`nb_update_frequency`), as the game's do, and are drawn on the way from one step to the next.

- **Measures:** 26 units wide, 68 tall, 32 ducked, 16 lying; they step up 18 units, climb 180, drop 200 at most on
  their own way, and stand on slopes up to 0.6 (the ground's normal, z).
- **Speed:** `z_speed` 250 times 0.9 to 1.1, a number of its own for each; three quarters of it ducked. They speed up
  by 500 units/s², turn by 250° a second (`nb_yaw_rate`), lean into turns by up to 30°, and fall by 1000 units/s².
- **Ways** go over the nav mesh from edge to edge, straightened as the game does it ([SDK] `Path::Compute`,
  `PathFollower`). What an area costs a common (0x103fe500):
  - more, the more of the infected are in it already, so a mob comes by several ways;
  - climbs and jumps cost by how bold this one is (0 to 1, by lot at birth);
  - areas kept for a mob are open only to one that is after somebody.
- **Chasing** (0x103bab10): straight at the victim when nothing is in the way and the nav mesh lies under the whole
  line. Otherwise over the mesh, planned again after 0.5 s if the victim has moved by a third of its distance.
  A way that is not found is tried again after 5 ms for each unit of distance.
- **It runs to where its victim will be** (0x104b1bd0), within 500 units: 0.5 s and the time to get there.
- **Climbing** (0x104bc130, `ClimbUpToLedge`): at an edge that is higher than a step, it walks up to the wall, faces
  it, and plays the clip for that height (`ACT_TERROR_CLIMB_24` to `168_FROM_STAND`), which moves it up. Gaps are
  jumped, ladders climbed.
- **In its way:** it tries both sides with feelers and goes round. A wall of planks or glass and a shut door are
  beaten (section 4).
- **Chasers keep apart** (0x10400930) within 100 units, more the closer, fully below 30 (`z_avoid_*`), unless their
  victim is within 250 units or a ladder or a narrow place is near: there they queue.
- **[Ours]** An infected that is deeper than 2048 units below its map is taken away.

## 3. What they notice (0.66.6) **[Bin]**

- **Looking** (0x103fd5f0): a calm one looks every so often (a time of its own), an alert one every 1 to 2 s. One that
  sits, lies or ducks does not look. It picks the nearest survivor that it can see:
  - within 500 units (`z_vision_range`), 1500 when alert; 500 and 750 in areas the map marks as obscured; 2400 on day
    maps (`worldspawn` "timeofday" 2 to 4);
  - in front of it (half a circle), not behind fog that ends sooner, and with a free line from its eyes to the
    survivor's middle.
- **Noticing** (0x103fd0a0): a calm one ignores much of what it sees. It takes notice of a survivor
  - covered in bile, or faster than 150 units/s, at any of those distances;
  - whose flashlight shines on it (within 20° of its eyes), who moves faster than 30 units/s, and is within 100 units
    (`z_notice_near_range`; 2400 on day maps);
  - so nobody who stands still beyond 100 units.
- **Hearing** (0x1041a8a0): shots within 200 units; steps of somebody who has run for more than 2 s, within 500 units,
  or within 750 if they come straight at it (20°). Sitting ones hear shots at 0.35 of that distance, lying ones at 0.15.
- What it noticed it turns to 0.3 to 1 s later; twice as long sitting, three times lying, half on day maps.
- **What draws them:** a pipe bomb's beep and an oxygen tank's whine (`SeekAndDestroy`), and bile on the ground
  (`ChaseFromAnywhere`). A survivor covered in bile is everybody's victim, except for those after a beep (0x104129c0).

## 4. What they do (0.66.6)

`source/game/common_mind.*`. **[Bin]** The behaviours of the class `Infected`; one contains the next, and one may cover
another, which goes on afterwards. The clips are the model's own **[Data]** activities, picked by their weights.

| Behaviour | What it does | Ends |
|---|---|---|
| **Wander** (0x10419e90) | Contains one of the calm ones below | Notices something → Alert; touched by a survivor → Attack |
| Dazed (0x104194d0) | Stands, `ACT_TERROR_IDLE_NEUTRAL`; half of the time it turns first and stands 3 to 15 s | The clip's end: lies down (5 of 100 outdoors, 15 indoors), sits down (5, 15), or staggers about. On day maps always the last |
| Stagger (0x104186f0) | `ACT_TERROR_WALK_NEUTRAL`: the clip walks it, in a slow curve | A wall: leans on it or turns round; the clip's end |
| Lean (0x10418bf0) | Against a wall, on the side it met it with, 5 to 20 s | Turns away |
| Sit (0x10418280), Lie (0x10418020) | Needs level floor and no water; 10 to 30 s and 15 to 30 s | Lies down or sits up, or stands up |
| **Alert** (0x1040ef30, 0x10407450) | Stands up, turns with the clip for that side (`ACT_TERROR_IDLE_ALERT_*`), looks | Somebody seen for the acquire time → Attack; nothing for 5 to 15 s → Wander |
| **Attack** (0x10411200) | Contains Chase | Nothing left to chase → Alert or Wander |
| Chase (0x104129c0) | Runs (`ACT_TERROR_RUN_INTENSE`) and swipes on the run within 35 units, once a second; changes to a nearer survivor within 100 units; without a way it stands and shows it (`ACT_TERROR_UNABLE_TO_REACH_TARGET`) | Within 10 units of a victim slower than 50 units/s → Punch; the victim is gone → Lost |
| Punch (0x10413530) | `ACT_TERROR_ATTACK_CONTINUOUSLY`, low at somebody who is down; the clip's own marks are the blows | The victim is more than 20 units away; a thing after 3 s |
| Lost (0x10410e30) | Runs out (`ACT_TERROR_RUN_INTENSE_TO_STAND_ALERT`) | The clip's end |
| **Shoved** (0x1040ebd0) | Over any other: the clip for the side; takes those it bumps into with it, and runs into walls | The clip's end |

- **The acquire time:** 0.5 s at 200 units, 5 s at 2500 (`z_acquire_*`), times 0.75 to 1.25.
- **An event of the map** (a horde called by a button, a finale) or a survival round sends every one of them after a
  survivor picked by lot (0x10407450). One of a horde is sent again and again until it runs (0x104059e0): after a survivor
  covered in bile, else, outside such events, after the one who is furthest on the way to the end.
- **Shoves:** a common takes two to five of them, a number of its own (0x104149c0). One more by a survivor kills it
  (0x10414540).
- **Pushing each other** (0x1041a310): one that runs or burns, and a special infected, staggers a calm one it runs
  into. A shoved one passes the shove on.
- **Pushing a survivor aside** (0x10411bf0): one that is after somebody covered in bile pushes another
  survivor in its way aside, and stays after its victim. The push never slows and never makes faster than 220 units/s.
- **A calm one sometimes picks a fight** with another it bumps into (2 of 100, `z_brawl_chance`).
- **Doors and walls of planks** (0x10411bf0): a shut door is beaten, one held open is pushed when it is stuck on it, a
  sliding door is used. A thing that can break is beaten if it faces it squarely, or is stuck.
- **Attack ranges** are from the nearest point of its own box to the survivor's box.
- **[Data]** The swipe on the run (`ACT_TERROR_ATTACK`) is a gesture over the run; the punch is full body.
- **Landing:** faster than 200 units/s (`z_falling_land_hard_speed`) plays the hard landing.
- **[Ours]** Not known, chosen: whether it is outdoors (a brush above it with nothing on top counts as the sky's).

## 5. The hunter

**Since 0.50.0 the Hunter is a special infected of its own,** with the pounce, and so are the Smoker, Boomer,
Spitter, Jockey and Charger; the Tank and the Witch came with 0.51.0 (`game/special_class.h`,
`app/infected_crowd.*`). What follows is the first version, kept for its facts about the animations.

The hunter's own activities are generic (`ACT_IDLE`, `ACT_WALK`, `ACT_RUN`, `ACT_RUN_CROUCH`,
`ACT_TERROR_ATTACK`); see the model data.
- **[Obs]** A hunter stalks crouched and leaps at survivors.
- **[Ours]** Its behaviour here:
  - idle and wander use `ACT_IDLE` and `ACT_WALK`;
  - chase uses `ACT_RUN` (236 units/s). The crouch-walk, `ACT_RUN_CROUCH`, moves at 76 units/s and
    took 19 s to cross the test pen, which is too slow for a chase.
  - in reach, it attacks with `ACT_TERROR_ATTACK`.
  - **[Data]** The hunter's `ACT_TERROR_ATTACK` sequences (`Melee_01`–`04`) are gestures, as
    for commons. Each has a 44-bone upper-body claw layer plus an aim-matrix layer, which leans
    and twists the whole body by up to about 30° during the swing. They play in the gesture slot
    over `ACT_IDLE`, back to back while the player is in reach.
  - Played alone as a full-body sequence (task 14e's first build), they showed the hunter turned
    about 90° from its facing. This is the "hunters weren't looking at me" report.
- **[Bin]** As a special infected, the hunter is a player driven by a bot, not one of the common
  infected actions. Its own values, for the pounce when it comes: within 500 units
  (`hunter_pounce_ready_range`) it crouches and gets ready; `hunter_committed_attack_range` is
  75; `hunter_pounce_max_loft_angle` is 45.
- **[Ours]** Activity lookup is per state, as a list. The first name the model has is used, so
  one state machine drives both commons and the hunter.

## 6. Hits and fire (0.66.0)

`source/game/infected.*`, `source/app/infected_crowd.*`, `source/game/uncommon.h`. [Bin] server.dll, addresses in brackets.

- **A hit to the head always kills** a common infected (0x10414ff0), but not Jimmy Gibbs, and the fallen survivor only
  while he is calm.
- **Heavy rounds end a common with one hit** (0x10405e80; 1.0.6): the Magnum always, the hunting and sniper rifles except in
  Realism and what is based on it, the M60, the mounted guns, the minigun and the chainsaw always. The fallen survivor loses
  exactly half of his health to a heavy round.
- **Elsewhere than the head** the damage is taken times the difficulty's factor and `z_non_head_damage_factor_multiplier`;
  blows are not.
- **Shoves** (1.0.6): the third to sixth kills a common (0x10414540), but not a riot policeman nor Jimmy Gibbs. The fourth or
  fifth within ten seconds kills a special infected (0x1032bc10: 250 damage). A Tank and a Witch cannot be shoved, nor can a Charger
  unless `z_charger_allow_shove` is 1.
- **Buckshot staggers.** A common that survives a shotgun hit from less than 250 units staggers as from a shove
  (0x10414ff0). It does not count as one of the shoves it can take (0.66.6).
- **A burning round** sets the common alight for 30 s before its damage is counted (0x10405e80).
- **A common that burns runs** (0x10414b80, 0x10414c70, 0x10414ed0):
  - it counts as killed at once, but runs for 5 to 8 s more, straight on, and then falls where it is;
  - burnt or hit again, it turns for 0.3 to 0.6 s, at a rate of its own of up to 40° a second either way;
  - it screams every 1 to 3 s and hits nobody;
  - only a hit to the head ends it earlier.
- **The uncommon infected in hazmat suits do not catch fire** (0x103fe070). The others' traits are in section 11.

## 7. What came later, and what is still missing

This spec covers how the infected notice, chase and strike. Described elsewhere:
- **doors, windows and what stands in the way:** `docs/SPEC_breakables.md` (0.65.0);
- **damage, deaths, wounds and ragdolls:** `docs/SPEC_player.md`; the changelog, 0.29.0, 0.30.0, 0.50.1 and
  0.63.5;
- **the director, hordes and wanderers:** the changelog, 0.40.0 to 0.43.2; `docs/SPEC_director.md`;
- **climbing:** section 3; bile: the changelog, 0.46.0;
- **their voices:** `docs/SPEC_sound.md`, section 10.

Still missing: being blinded by fire, the ambient mobs, a clown's calls, and voices and blows as sounds they hear. The
special infected still find their way by the older rules of our own; what they do between their attacks is in section 10.

## 8. The Charger and the survivors it hits (0.66.1)

`source/game/infected.cpp` (the charge), `source/game/held.h` (the pair, the clips), `source/game/player.*` (thrown, slammed,
getting up), `source/game/outside_view.h`. [Bin] server.dll unless said otherwise, addresses in brackets; [Data] the clips.

**When it charges** (0x1043aff0, 0x1043a360). Its ability is ready, and the survivor it is after
- is between 72 and 937.5 units away, and no more than 120 higher or lower;
- is before it, within cosine 0.9;
- can be reached by a box of 40 units, or by one as far as something that gives way.

It then reacts for 0.2 to 0.66 s on Easy, 0.1 to 0.33 s on Normal and 0.1 s above (0x1043bbb0). Meanwhile it turns to the
survivor if that is within cosine 0.6, and rolls out of its run (0x1043bc90).

**The charge** (0x10363880) lasts 2.5 s and is an ordinary player's movement with the stick held forward: at most 500 units a
second, `sv_accelerate` 5, `sv_friction` 4, `sv_stopspeed` 75. It cannot steer, and slides along what it meets at an angle.

**Whom it touches** (0x10362740, 0x10362fe0), each once in a charge:
- the first is grabbed and carried along. That takes them from any other special and ends a stumble (0x1032da40);
- with a wall right behind them they are slammed against it at once;
- whoever else stands in the way while it carries someone is thrown aside (0x10361990): along its way and 0.9 up (made
  one long), with 550 to 800 of force by how far into the charge it is. Damage 5, 10, 15 or 20 by the difficulty.

**How it ends:**
- **with someone in its grip:** a slam (0x10331690), against a wall or on the ground when its time is up. Damage 10, 10, 15
  or 20 by the difficulty, and the survivor goes down whatever health is left if they fell more than 360 units together.
  The pounding begins 0.75 s later at a wall, 1 s on the ground;
- **alone into a wall:** if it hit nobody it staggers (0x10361d70). It has run into one when it moved 8 units or less in 0.1 s;
- a crash or a slam at a wall makes every standing survivor within 120 units that it has not hit stumble, with 2 damage;
- the next charge is 12 s away, or 0.2 s after a pounding.

**The pounding** (0x10342390): 15 damage with each clip's `AE_CHARGER_POUND_IMPACT`. Down first and always at someone who is
down; then also up (a ceiling 148 to 158 units above its feet) or ahead (a wall 50 to 62 units before it). It never turns.

**The pair.** The Charger's clips and the survivors' are made for **one** origin, the survivor turned by 180 degrees:
- carried, the survivor is drawn there within 0.2 s (0x10346a40); pounded, by a fifth of what is left with every step of 1/30 s;
- the survivor's clip is at the cycle of the Charger's in every frame (client.dll 0x10280a00). So is a Jockey's victim's;
- the body faces the holder's yaw + 180 degrees with a Hunter and a Charger, + 0 with a Jockey, whatever way its owner
  looks (client.dll 0x10280d40).

Measured with the game's models, joint to joint: the Charger's hands are 8 to 9 units from the survivor's nearest bone on
average, 17 at most (`infected_test`).

**The survivors' clips** (0x10342930), the first that applies: pounded (`CHARGER_POUNDED_DOWN`, `_UP`, `_NORTH`, `_INCAP`);
let go of by a Charger (`CHARGERHIT_LAND_SLOW`, 2.83 s); thrown by one (`HIT_BY_CHARGER`, `IDLE_FALL_FROM_CHARGERHIT`, then
the same landing); slammed (`SLAMMED_WALL`, `SLAMMED_GROUND`); carried (`CARRIED`); thrown by a Tank; the tongue's; pounced
(`IDLE_POUNCED`), let go of by a Hunter (`POUNCED_TO_STAND`, 2.13 s); a Jockey's.

- While one of these plays the survivor cannot move or use anything, and has nothing in hand.
- After a pounce, a ride, a tongue or a pounding, only a fall hurts for 2 s. Not after a carry.

**Stumbling** (0x1032cf90, 0x103403f0): away from the point it came from, for 1.5 s, or until the ground is gone.
- The clip goes by how the push lies to the way the survivor faces: `SHOVED_FORWARD` within 45 degrees, `_BACKWARD` beyond
  135, else `_LEFTWARD` or `_RIGHTWARD`. Then by what is in hand: a chainsaw's, a melee weapon's own (its script's
  `activity_shove`), `_MELEE` with a pistol, else the plain one.
- The clip's own movement moves the survivor, and the body stays turned as it was.

**The view** (client.dll 0x1026b4d0) stands 240 units back while carried and slammed, 86 while pounced, ridden, pounded and
getting up from a Hunter, 64 while stumbling, for 3 s after being thrown and while getting up from a Charger.

**`func_block_charge`** (1.1.0): no charge begins across one (`docs/SPEC_modes.md`, section 8).

**Not in yet:** a Charger does not back off
while the survivor it has pounded is still safe ("Let the survivor get back up!", 0x1043aff0); a joined player's Vita shows
held survivors without their clips.

## 9. The Spitter's spit, her acid and fire (0.66.2) **[Bin]**

Code: `source/game/spit.h` (the flight), `source/game/inferno.h` (the pool and the flames), `source/app/infected_crowd.cpp`
(who is hurt), `source/game/particles.cpp` and `source/render/particle_renderer.cpp` (how it looks).

### The throw and the flight (0x10366800, 0x103e28b0 to 0x103e2f30)

- The ability plays the spit's animation and `SpitterZombie.Spit`; the lump leaves 0.3 s later (`z_spit_latency`), from her eyes
  and 24 units forward, or from the eyes when something is in those 24.
- She aims at the victim's feet, or 50 units higher when something other than the victim stops that line. It leaves at 900 units a
  second (`z_spit_velocity`) and tumbles by up to 10 degrees a second about two axes. The nearest survivor who sees her says
  `WarnSpitterIncoming`.
- It is the model `models/infected/limbs/exploded_boomer_steak1.mdl` in a box of 2 units to each side, with the effect
  `spitter_projectile` on it. **It flies straight, without gravity.** Every 0.1 s it is looked at: once, a second after it left,
  gravity sets in and its speed falls to 0.3 of it.
- A survivor in the way: it goes to their feet and bursts there. Infected: it flies through. A wall: gravity sets in and it bounces
  (0.75 x the surface's own elasticity). A ceiling: half the speed across, 10 down. A floor (a slope up to 60 degrees): it bursts.
  When it has been slower than 5 units a second for longer than 0.1 s, it bursts where it is.
- **It bursts** on what it touched, or else on the floor below it (traced from 10 units above). On something that moves, or with the
  nearest navigation area in a saferoom once a survivor has left the start (not in survival or scavenge), the pool has 2 pieces.
- **A Spitter who dies** leaves a pool of 2 pieces under her, if there is a floor within 240 units.

### The pool and the flames (`CInferno`; the acid is its child `CInsectSwarm`)

| | Molotov, gas can | Acid |
|---|---|---|
| Pieces at most | 32 | 10 |
| Lasts | 15 s | 7 s |
| Spreads | at every look (0.1 s) | every 0.2 s, first after 0.2 s |
| A new piece's way, from its parent's | up to 45 degrees off | up to 120 |
| Water it still burns in | up to 30 deep | up to 60 |

The rest is the same for both and stands at the top of `inferno.h`: how a piece looks for its place, climbs, falls, slides along walls
and how many children it gets. A molotov's fire is carried on by the throw: its speed as it burst, in the direction it was first thrown,
along the surface. A gas can's is not.

**Whom a piece hurts** (0x10383df0): whoever's box has its nearest point within 60 units of the piece's middle, with a clear line between.
For acid, and for survivors, that point also has to be no more than 20 above the piece's floor.

**The acid's damage:** 0, 5, 10, 20, 30, 30, 20, 7 and 0 health a second at 0, 1, 2 ... 8 s of age, between them in proportion
(0x10383050, the table 0x107b4b04). On Easy, outside the versus modes, the whole second's number counts half. It hurts every 0.2 s. To
stand in it from beginning to end costs 116.

- **Whom:** survivors, and gas cans that burn for a scavenge (0x103830e0).
- **What reaches the survivor** (0x1032a504): 1 at a time if they are down, or under a Hunter or a Charger; half for a bot. For
  a human whom commons hurt by more than half of 2, 6, 10 or 20 a second (by the difficulty) over the last 10 s
  (`common_dps_window`) it falls from all of it to 0.35 of it at the whole of that number, but never under 1.
- **It does not slow them:** only a common's hit and a teammate's do (section 6).

**Sounds:** fire `Inferno.Start` and `Inferno.StartSweeten`, each new flame `Inferno.Fire.Ignite`, at the end `Inferno.FadeOut`. Acid
`SpitterZombie.Acid`, a loop, from the start; at the end it stops with `SpitterZombie.Acid.fadeout`.

### How it looks (client.dll, the particle files, the compiled shaders)

- **One effect for the whole pool** (0x102925d0): `spitter_areaofdenial`, for fire `molotov_groundfire`. Its control point k is piece k;
  its parts scatter their particles over all of them, and it stops making new ones when the pool ends.
- **The goo** (`spitter_areaofdenial_base_refract`): puddles within 40 units of a piece, put on the ground below (none where there is no
  ground within 48). Each is drawn twice, flat and facing you. The material `particle/warp_pool_01` has no picture of its own
  (`refract_ps20b`, the combination with `$spitternoisetexture`): what is behind it is bent by a normal map, multiplied by the green of the
  particle in linear light, and lifted where it is dark, by a noise laid over the world. That is why acid glows in the dark.
- **Bubbles, steam and drops** take their places from the puddles, and come the faster the more puddles there are.
- **The spit in the air** (`spitter_projectile`): water sprites whose alpha is a distance (`$distancealpha`). They are cut hard at a half
  and have a pale outline.
- What the particle engine does for this, and for every other effect, and how bright a sprite is: docs/SPEC_particles.md.

**Ours, or missing:** the pool doesn't burst on a breakable floor by its own rule, and it does on the sky (in the game it vanishes there).
The picture behind the goo is copied once a frame, before the particles, so it holds no other particles. `$softedges` is not drawn.

### In co-op **[Ours]**

The host flies the spit, spreads the acid and hurts the survivors. It sends the others what starts and what ends (`GameMsg::Spit` in
`source/net/game_msgs.h`): a spit with its place, speed, tumble and age, its burst, and a pool with the place of each piece. They move and draw
it by the rules above and hurt nobody. The flames of a molotov are spread by each Vita on its own, from the same place and throw, so they can
lie a little differently; the host's hurt.

## 9a. The Tank's rock (1.0.6) **[Bin]** CTankRock, 0x10367c70 to 0x1036a300; [Ours] in source/game/rock.h

- He tears it out of the ground and lifts it over his head **in his hands** (his clip's `AE_ATTACK_HIT`); it leaves them at `AE_ATTACK_END`, at 800
  units a second the way he looks, plus his own speed. If he dies or stumbles before that, it is gone.
- He aims where the survivor will be: half a second and the flight's time ahead, higher by 0.01 degrees a unit away, 30 at the most. On
  Easy he does not lead and misses by 100 units.
- It falls with 0.4 of the world's gravity. Its box grows from 4 to 16 units to each side in half a second; from then on 50 damage break it.
- It hits a survivor within 100 units of its way (75 on Easy) with nothing between, not in a saferoom. One who is down is hit only when it
  runs into them, and takes nothing. Infected in its way are hit and don't stop it; nor does what breaks, or a door within 40 units.
- On earth and grass he throws a tree trunk, anywhere else a lump of concrete **[Data]**.

## 10. The special infected between their attacks (1.0.6) **[Bin]**

`source/game/lurk.*` (server.dll's addresses are in its header), `source/app/infected_crowd.cpp`. Before 1.0.6 every one of them ran straight
at the survivors from the moment it came.

**Being seen.** One of its middle, feet and head is in the open before a survivor's eyes, nearer than the fog hides. *In view* means that
survivor also looks that way; *in the open* does not ask that.

**Far ahead.** More than 1500 of the way in front of its victim and in nobody's view, a Hunter, Boomer or Smoker stands still and lets the
survivors come.

**At a corner.** A Hunter or a Boomer more than 30 from its victim stays where it is while no survivor can see its nav area but the next one on
its way is one they can see. It strikes from there. Not during a finale or a mob event, nor while its victim is in trouble or
has already got 500 past it.

| Who | What it does |
|---|---|
| **Hunter** | Crouches from 750 on, for a second before he leaps. Hurt by anything but fire, or shoved, he leaps into cover within 750, and comes again from there. Not when a survivor is within 75, or all are more than 1000 away. |
| **Boomer** | Goes for cover when he has been in view for more than a second and is still more than 250 beyond his reach, or when he is empty and nobody is covered. Hides there 4 to 6 seconds. |
| **Smoker** | With his tongue ready he looks for a place at least 18 above his victim, the higher the likelier, and shoots as soon as he can. While it comes back he takes cover within 750, or stands still if he is out of the open. |
| **Charger** | Waits where he came until he is in view or burns, a finale or event is on, the next mob is under 2 seconds away, or his victim has got 500 past him. |
| **Spitter** | Lies in ambush along the way ahead, for 30 seconds at most: until she is seen, hurt or passed, or somebody comes within 720. After a spit she does it again every other time. |
| **Jockey** | Only ever attacks. |

- **Cover** is the area that the fewest survivors can see, and of those the farthest from them, with a clear line to its middle.
- **The moment before a leap or a charge** depends on the difficulty: 0.2 to 0.66 s on Easy, 0.1 to 0.33 s on Normal, 0.1 s above that.
- **The calm after a peak,** on Easy and Normal and not in a finale: they stay in cover.
- **Mode scripts:** `cm_AggressiveSpecials` takes the waiting away; `cm_SpecialsRetreatToCover` keeps them in cover.
- **[Ours]** One special a frame has its being seen looked at. Where the game looks for a place again at once, ours waits a second. On a map
  without a visibility file, or when lured by a pipe bomb or bile, they don't lie in wait.
- **Not done:** `SpecialInfectedAssault`; an area's own number that the Spitter also asks for (its meaning was not found).

## 11. The uncommon infected (1.0.6) **[Bin]**

`source/game/uncommon.h`; server.dll 0x10402a94 to 0x10402c32.

| Who | What is different |
|---|---|
| **Hazmat suit** | Doesn't burn. One in ten carries a bile jar and drops it. |
| **Mud man** | Runs on all fours. (The mud his blows throw in your eyes is not done.) |
| **Road worker** | Doesn't hear pipe bombs. |
| **Riot police** | Armoured against bullets from the front; shoves don't kill him. Fifteen in a hundred drop a tonfa (three in a hundred of the ordinary police). |
| **Fallen survivor** | Twenty times the health. Runs away from the survivors when he notices them. Drops what he carries: a molotov, and by chance a pipe bomb, pills and a first aid kit. One at a time, and none for 300 s after one was killed. |
| **Jimmy Gibbs Jr.** | May come once in the mall's finale, one time in three, 60 to 240 s after it began. Doesn't burn, doesn't hear pipe bombs; twenty times the health from Normal on. |

**Female Boomers** come one time in four (0x1031a7ac), unless the mission forbids it; the four campaigns that have them are Dark Carnival, Swamp
Fever, The Parish and Cold Stream. They are the same but for their looks and voice.

**Not done:** the things on the fallen survivor's and the hazmat suit's bodies are not drawn.

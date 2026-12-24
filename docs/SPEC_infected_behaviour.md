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

## 2. Pathfinding

- **[Ours]** A* over areas.
  - Edge cost: the distance between the shared-edge ("portal") midpoints.
  - Heuristic: straight-line distance.
- **[Ours]** A connection is usable if the step up across its portal is at most 18 units, the
  step height. Drops of any height are allowed, and the agent falls under gravity.
- Climbing (task 15a):
  - **[Ours]** While chasing, connections that step up by more than 18 units can be used if the
    step is at most 168 units. Each costs twice its height extra, and its waypoint is flagged
    as a climb.
  - **[Ours]** When the mesh has no way to a player within 600 units (e.g. the player is on a
    crate the mesh does not cover), the chaser heads straight at them.
  - **[SDK]** NextBot climbs onto ledges along its path. **[Ours]** Our trigger and probe:
    - the trigger: the chaser is blocked (its move went less than a quarter of the way), or
      the next waypoint is above it and close;
    - the probe: an obstacle within 32 units ahead whose top, just past its face, is 18–168
      units above the feet, with room for the hull on top and headroom to rise.
  - **[Data]** The clip is `ACT_TERROR_CLIMB_<h>_FROM_STAND`, for the smallest h at or above the
    ledge (12-unit steps, 24–168). These clips are "InPlace": the climb's motion was taken out of
    the bones and stored as two movement pieces, a rise to h + 4 and then forward onto the
    ledge.
  - **[SDK]** The agent follows that root motion, each piece interpolated with its start and end
    speeds (Studio_AnimPosition). **[Ours]** Scaled to the real ledge height and distance.
  - **[Ours]** The hunter has no climb clips. It plays `ACT_JUMP` along a made-up path: a rise
    over the first 60%, forward over the last 60%.
- Getting round obstacles (task 15a, second build). **[SDK]** NextBot steers around obstacles
  with side feelers (`nb_allow_avoiding`). **[Ours]** Our version, measured on c1m1_rooftop: the
  nav mesh routes through a gap between two AC units that a 13-unit hull clears only at
  x 572–580, while the waypoint is at x 588.
  - When a move goes less than a quarter of the way, the agent sidesteps 4 units square to its
    heading, each frame, until the way ahead is clear. It keeps to one side while that side is
    free, and turns back once after 1.5 s.
  - Failing that, it tries headings 35°, 70° and 100° either side, keeping the first that gets
    60% of the way for 0.25 s.
  - If the hull starts inside the world, it moves to the nearest free spot within 32 units.
  - Progress watchdog: if the agent gets no 16 units closer to its waypoint in 1 s, it tries a
    climb. After 3 s it re-plans, and Lost if that finds nothing.
  - An agent falling more than 2048 units is removed (spawned outside the region's geometry).
  - **[Ours]** Blocked for 3 s with no ledge to climb → Lost. While Lost, any path (climbs
    allowed), or the player within 600 units, sends it back to Chase.
- **[Ours]** Waypoints are each portal's point closest to the straight line to the next one, kept
  1.5 hull radii inside the edge. The agent steers to the next waypoint, and moves on once it
  is within 24 units.
- **[Ours]** Paths are re-planned every 0.5 s while chasing, or when the target leaves the path's
  last area.

## 3. Perception

- **[Obs]** Idle commons do not react to a survivor far away. They notice one who comes close,
  runs nearby or is in plain view. Weapon fire also draws them, but there are no weapons here.
- **[Bin]** Seeing:
  - range 500 units (`z_vision_range`), or 1500 when alert (`z_vision_range_alert`);
  - other values apply in areas the nav mesh marks as obscured (500 / 750), and in one
    condition we have not identified (`z_vision_range_daylight`, 2400). Neither is used here.
- **[Bin]** `z_notice_near_range` is 100. **[Ours]** Within it the player is noticed whatever
  the agent's facing.
- **[Bin]** Hearing a moving survivor (speed over 2 units/s):
  - within 500 units (`z_hear_runner_near_range`): noticed;
  - within 750 units (`z_hear_runner_far_range`): noticed if the survivor's velocity points
    straight at the infected (cosine below -0.9396, about 20°).
  - **[Ours]** Our player has no walk/run distinction, so any movement counts.
- **[Bin]** Attention while sitting and lying: the range is multiplied by 0.35 and 0.15
  (`z_attention_range_*_modifier`). In the game this was found applied to hearing gunfire.
  **[Ours]** We apply it to the sight range.
- **[Ours]** Field of view: within 70° of the facing, checked by an eye-to-eye trace against the
  world. Each agent checks at most 4 times per second, staggered across agents.

## 4. States and activities (commons)

Activities are the model's own **[Data]** names. Sequence choice within an activity is the engine's
weighted random pick, done by the animation runtime (task 14c).

| State | Activity played | Movement | Leaves when |
|---|---|---|---|
| **Idle** | `ACT_TERROR_IDLE_NEUTRAL` (one-shot clips, re-picked) | none | **[Ours]** after 4–12 s → Wander (60%) or Shamble; notices player → React |
| **Wander** | `ACT_TERROR_WALK_NEUTRAL` | **[Data]** the sequence's ground speed, along a nav path to a random area within 600 units | arrives / path fails / 15 s → Idle; notices → React |
| **Shamble** | `ACT_TERROR_SHAMBLE` | in place (its own small movement is not applied) | clip ends → Idle; notices → React |
| **Sit / Lie** (ambient, chosen at spawn) | `ACT_TERROR_SIT_IDLE`, `ACT_TERROR_LIE_IDLE` | none | notices → React |
| **React** (`InfectedAlert`) | standing: `ACT_TERROR_NEUTRAL_TO_ALERT`, else `ACT_TERROR_IDLE_ACQUIRE`; sitting: `ACT_TERROR_SIT_TO_STAND_ALERT`; lying: `ACT_TERROR_LIE_TO_STAND_ALERT`; then `ACT_TERROR_IDLE_ALERT` | **[Bin]** turns to watch the player | **[Bin]** after the alert time → Chase. **[Ours]** A sitting or lying agent finishes getting up first. |
| **Chase** (`ChaseVictim`) | `ACT_TERROR_RUN_INTENSE`; swipes with `ACT_TERROR_ATTACK` as a gesture | **[Bin]** at `z_speed` (250) × a per-agent random 0.9–1.1, along the nav path to the player. **[Ours]** The run cycle's playback rate is matched to that speed. | **[Bin]** within `z_attack_min_range` of a survivor moving slower than 50 units/s → Attack; **[Ours]** no path for 3 s → Lost |
| **Attack** (`PunchVictim`) | `ACT_TERROR_ATTACK_CONTINUOUSLY` (looping) | faces the player; no damage | **[Bin]** survivor beyond `z_attack_max_range` → Chase |
| **Lost** | `ACT_TERROR_UNABLE_TO_REACH_TARGET`, then `ACT_TERROR_IDLE_ALERT` | none | path found again → Chase; 10 s → Idle |

- **[Obs]** Once a common has noticed a survivor it runs at them and keeps attacking. It does not
  calm down while the survivor is reachable.
- **[Bin]** Alert time, from noticing to attacking. It grows with distance d:
  - 0.5 s at 200 units or nearer (`z_acquire_near_time`, `z_acquire_near_range`);
  - 5 s at 2500 units or farther (`z_acquire_far_time`, `z_acquire_far_range`);
  - linear in between;
  - multiplied by a random factor 0.75–1.25 (`z_acquire_time_variance_factor` 0.25).
- **[Bin]** Attack ranges are measured from the infected to the nearest point of the survivor's
  hull. **[SDK]** That is how NextBot measures range to an entity; the player hull is 32 × 32 × 72.
  - 10 units (`z_attack_min_range`): punching starts, if the survivor is nearly still;
  - 20 units (`z_attack_max_range`): punching stops;
  - 35 units (`z_attack_on_the_run_range`): while chasing, a swipe on the run, at most once per
    second (`z_attack_interval`).
- **[Data]** The swipe's activity, `ACT_TERROR_ATTACK`, is a gesture: its sequences
  (`Melee_Moving01`–`06`) have all-zero bone weights, and their motion is in a layer. It plays in
  the animator's gesture slot over the run. The punch, `ACT_TERROR_ATTACK_CONTINUOUSLY`
  (`Melee_01`–`04`), is full body.
- **[Ours]** A chaser within punching range of a moving survivor stops walking into them and
  keeps facing them.
- **[Bin]** Turning at 250°/s (`nb_yaw_rate`) in every state. Commons turn on the spot without a
  turning animation. The data's `FACE_LEFT/RIGHT` and `ABOUT_FACE` clips are not used yet.
- **[Bin]** Falling:
  - gravity is 1000 units/s² (`nb_gravity`);
  - hitting the ground faster than 200 units/s (`z_falling_land_hard_speed`) plays
    `ACT_TERROR_JUMP_LANDING_HARD`, if the model has it, otherwise `ACT_TERROR_JUMP_LANDING`.
- **[Bin]** Agents push apart when closer than 30 units (`z_avoid_min_range`).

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

- **A hit to the head always kills** a common infected (0x10414ff0). [Bin] Jimmy Gibbs is the exception, and a riot
  policeman in some of its movements.
- **Buckshot staggers.** A common that survives a shotgun hit from less than 250 units is shoved by it, as by a blow with
  the weapon's butt (0x10414ff0).
- **A burning round** sets the common alight for 30 s before its damage is counted (0x10405e80).
- **A common that burns runs** (0x10414b80, 0x10414c70, 0x10414ed0):
  - it counts as killed at once, but runs for 5 to 8 s more, straight on, and then falls where it is;
  - burnt or hit again, it turns for 0.3 to 0.6 s, at a rate of its own of up to 40° a second either way;
  - it screams every 1 to 3 s and hits nobody;
  - only a hit to the head ends it earlier.
- **The uncommon infected in hazmat suits do not catch fire** (0x103fe070). Body type 11 of the uncommon ones; the others'
  traits (section 7) are not in yet.

## 7. What came later, and what is still missing

This spec covers how the infected notice, chase and strike. Described elsewhere:
- **doors, windows and what stands in the way:** `docs/SPEC_breakables.md` (0.65.0);
- **damage, deaths, wounds and ragdolls:** `docs/SPEC_player.md`; the changelog, 0.29.0, 0.30.0, 0.50.1 and
  0.63.5;
- **the director, hordes and wanderers:** the changelog, 0.40.0 to 0.43.2; `docs/SPEC_director.md`;
- **climbing:** section 3; bile: the changelog, 0.46.0;
- **their voices:** `docs/SPEC_sound.md`, section 10.

**The uncommon infected** ([Bin] 0x10402520) differ from the others only by the hazmat ones' fireproof suits so far. Not in:
the riot police's armour against bullets from the front, road workers who don't hear pipe bombs, what the mud men, the
fallen survivor, the clown and Jimmy Gibbs do, and the hazmat ones' bile jar.

Still missing: leaning against walls, fleeing, turning on the spot with an animation, and pushing survivors aside
on the way to another one.

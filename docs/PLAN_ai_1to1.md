# Plan: the game's AI, 1:1 clean room (survivor bots, commons, special infected)

Asked for on 2026-12-09: the survivor bots, the common infected and every special infected
must behave as the original does, written as clean-room equivalents and not copied.

## Method (what "clean room" means here)

1. **Read facts, not code.** A scratch tool (kept in the scratchpad, never in the repo) reads
   `server.dll`'s type information. It records only these facts:
   - the behaviour classes;
   - which behaviour starts which, and from which event (on start, on update, when injured,
     when shoved, ...);
   - the tuning values (cvars) and constants each decision reads;
   - the debug reason strings that name each decision.
2. **Write the spec in our own words.** For each behaviour: when it starts, what it does, what
   ends it, and the numbers it uses, tagged [Bin]. The disassembly is read in the scratchpad
   only and is never pasted into the spec or the code.
3. **Write fresh code from the spec.** The structure is our own: a small behaviour-stack
   runner (a behaviour can change to another, suspend for another, or finish), with each
   behaviour as our own class. Everything is host-tested where possible.

## What the binary shows (facts, our words)

Each AI character has an *intention* that runs one behaviour tree. A behaviour can start a
child behaviour, change to another one, or suspend itself for another.

### Survivor bots: two layers

- **Main behaviour.** It starts in Attack and can switch to:
  - checkpoint leaving and reaching;
  - closing doors;
  - entering and riding elevators;
  - escaping flames, spit and ladder ambushes (each started by its own event).

  Its actions are revive friend, heal self, heal friend, take pills, give pills to a friend,
  free a pinned friend, rescue a friend from a closet, collect an object, use an object, and
  ambush a boomer.
- **Legs (movement).** This layer always begins in StayClose. From StayClose a bot moves to:
  - MoveOn: when too far from the closest human;
  - Regroup;
  - Retreat: from a dangerous threat, or from a nearby pipe bomb;
  - Wait;
  - CoverFriendInCombat: a friend is fighting and this bot is not;
  - CoverOrphan: a friend is cut off and this bot is the closest;
  - BattleStations: on entering a battlefield;
  - ApproachElevator: joining the team leader on a platform;
  - MeetRescueVehicleArrival, then EnterRescueVehicle.

  The tuning it reads: `sb_separation_danger_min_range` 200 and `_max_range` 600, plus
  constants (1.5 s, 3, 5, 10, 36, 48 and 500 units).
- The L4D1 survivors (c6m3, The Passing) have their own variant with the minigun.

### Common infected

- **Calm:** Wander, which changes posture to sit, lie down, stand dazed, lean on a wall or
  stagger around.
- **Awake:** Alert, then Attack or Flee.
- **Interruptions, at any time:** Shoved, Blinded (bile), Burn, Dying.
- **Ambient mobs:** a horde member that runs in from off-screen.

### Specials: each has an Attack behaviour and an Assault child

| Special | Its behaviours |
|---|---|
| Hunter | Lunge at victim, Leap to cover |
| Smoker | Move to attack position, Tongue victim, Retreat to cover |
| Boomer | Vomit on victim, Retreat to cover, Self-destruct |
| Spitter | Prepare ambush, Wait in ambush, Assault |
| Jockey | Leap, then a ride steered by its own path costs |
| Charger | Charge at victim, Evade, Return to the nav mesh |
| Tank | Idle, Attack (rock throws and swings) |
| Witch | Idle, Getting angry, Attack, Retreat, Wander (the sunrise witches), Burn, Kill incapacitated victim |

About 270 [Bin] tuning values cover the specials: `tongue_*`, `z_hunter_*`, `z_vomit_*`,
`z_charge_*`, `z_jockey_*`, `z_spit*`, `tank_*`, `z_witch_*` and more. They are listed in the
scratchpad and go into each behaviour's spec as it is written.

## Where it stands (0.66.0)

| Phase | State |
|---|---|
| 1 Legs | done, 0.48.0 and 0.49.0. The path costs are read but not used (`docs/SPEC_survivor_bots.md`, 12) |
| 2 Actions | first version 0.45.0; after the game's own rules 0.65.0 (sections 3 to 11 there, what is missing in 14) |
| 3 Commons | postures, alert, attack, shoved, bile, burning, dying and wandering are in (0.43.2 to 0.51.0), and breaking doors and windows (0.65.0). They still run as states of our own, not as the game's behaviours; no fleeing |
| 4 Specials | all of them: six in 0.50.0, the Tank and the Witch in 0.51.0 |

## Phases (each one is built, host-tested, then tried on the Vita)

1. **Behaviour runner + survivor bot legs.** StayClose, MoveOn, Regroup, Retreat, Wait,
   CoverFriendInCombat, CoverOrphan, BattleStations. These replace today's follow rules. They
   also bring the bots' path costs (SurvivorBotPathCost) and the "too far from a human" rule.
2. **Survivor bot actions.** Attack (with target choice and aim), revive, heal self and
   friend, pills, freeing a pinned friend, doors, checkpoints, elevators, escaping fire and
   spit, and the item rules. Each action's speech uses the SurvivorBot* concepts the response
   rules already have.
3. **Common infected rewrite.** Wander and its postures, Alert, Attack, Flee, Shoved,
   Blinded, Burn, Dying and ambient mobs, with InfectedPathCost.
4. **Specials, one per step,** each with its model, animations, ability and director spawning
   ([Bin] `director_special_*`, `z_*_limit`), and the player's side: pinned, pulled, ridden,
   charged, vomited on, standing in acid. Order: Hunter, Smoker, Boomer, Jockey, Charger,
   Spitter, then the Witch, then the Tank.
   - **Reconvert:** the converter gets a step for the specials' models and animations.
   - Bots learn to free pinned friends in this phase, as each special arrives.

## Honest size

This is the largest piece of the port so far. Each phase is one or more full sessions:
reading every behaviour's decisions takes time, and nothing is guessed where the binary can
answer. Behaviour that can't be read with confidence is marked [Ours] in the spec, as now.

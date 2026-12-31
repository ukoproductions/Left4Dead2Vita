# The AI Director: clean-room specification

How the game decides when infected come, how many, and from where. These are facts read from `server.dll` and
written in our own words; the method is in docs/PLAN_ai_1to1.md. No disassembly or code from the binary is in
this repository.

- **[Bin]** read from the binary: structure, conditions, numbers;
- **[Data]** the game's own scripts and maps;
- **[Ours]** our own choice.

Everything below is [Bin] unless marked. Names in `code` are the game's console variables or the scripts'
`DirectorOptions`; a script's option comes before the console variable of the same meaning.

**Status (0.66.0):** in use. Where it lives:

| Part | File |
|---|---|
| Intensity | `source/game/stress.h` |
| Tempo, mobs, events, finales, specials' timing | `source/game/director.*` |
| What each nav area is to the survivors | `source/game/area_state.*` |
| Where mobs and specials come from | `source/game/mob_areas.*` |
| Wandering infected, threats | `source/game/wanderers.*` |
| The way to the map's end | `source/game/navmesh.*` |
| Putting it to work | `source/app/spawning.*` |

## 1. How hard it is on each survivor

Every survivor has an intensity from 0 to 1. An event has a strength:

| Strength | Adds |
|---|---|
| 1 | 0.05 × `intensity_factor` (0.25) |
| 2 | 0.2 × |
| 3 | 0.5 × |
| 4 | 1 × |
| 5 | goes straight to 1 |

After an event it holds for at least 5 s. Then it falls evenly, from 1 to 0 in 30 s.

| Event | Strength |
|---|---|
| Hurt by less than a fifth of the full health | 2 |
| Hurt by less than half | 3 |
| Hurt by more | 4 |
| Hurt while down | 3 |
| Catching a ledge | 3 |
| Going down: the first time, and once lifted before | 5, 4 |
| Brought back by a defibrillator (Easy and Normal, co-op modes) | 5 |
| A Tank or Witch dies within 150 units | 4 |
| Another special dies within 150, or a common that was faster than 150 units/s | 2 |
| Any other common dies within 150 | 1 |
| A Tank or Witch dies 150 to 500 units away | 3 |
| Any other infected dies 150 to 500 units away | 1 |

- **Hurt** counts when an infected did it, or for fire and electricity. Falls and a map's hurting volumes do not.
- **Going down** does not count when another survivor did it and no enemy was seen for 5 s.
- **Holding without adding:** each second of bleeding while down holds it for 1 s. Twice a second, an infected
  that is not calm, within 750 units and not hidden, holds it for 0.5 s.
- **A quirk kept:** that look also asks whether the survivor faces the infected, but the game hands the test a
  difference where it wants a place. So it counts when the survivor faces the map's origin.

## 2. The tempo

The highest intensity among the living survivors drives four phases:

| Phase | Ends when | Then |
|---|---|---|
| BUILD_UP | its time (15 s) is up and the intensity reaches 0.9 | SUSTAIN_PEAK |
| SUSTAIN_PEAK | 3 to 5 s are over | PEAK_FADE |
| PEAK_FADE | the intensity is below 0.9 and no Tank is awake, or the team went 3,000 units on | RELAX |
| RELAX | 30 to 45 s are over, or the team went 3,000 units on | BUILD_UP |

- **A round's start** is a coin's toss: BUILD_UP at once, or a RELAX of up to 30 s that already runs in the
  saferoom. Nothing else moves until a survivor leaves the starting area.
- **Locked in BUILD_UP** during an event (section 5), a survival round, scavenge and the modes based on versus,
  unless `LockTempo` says otherwise.

## 3. Mobs

- The next mob comes after a random time between `MobSpawnMinTime` and `MobSpawnMaxTime` (by difficulty: 120 to
  240 s on Easy, else 90 to 180 s). The first one's shortest time is a quarter of that.
- A chapter carries its timer into the next one, with at least 30 s left.
- **Size:** it starts at 10 and grows until the mob comes, up to 30. It grows faster the longer the team takes.
- **No mob** starts by the timer:
  - in PEAK_FADE or RELAX;
  - in a survival round;
  - during a panic event (unless a Tank may bring one: `ShouldAllowMobsWithTank`);
  - while every survivor is in an arena whose event has not begun.
- With a Tank awake that the team has not left 1,500 units behind, the timer only starts again.
- **All mobs share one count** of infected still to come: the timer's, a panic's waves, a Boomer's.
- **Bile:** every living infected within 1,500 units of the victim comes for it. If they are fewer than 30, a mob
  makes up the rest, from around the victim. The timer starts again.
- **Direction:** three times in four from behind, else from anywhere. Scripts can ask for others (section 9).

## 4. Panic events

1. **Asked for.** A `PanicEvent` within 90 s of the last one is refused; a forced one is not.
2. **1 to 2 s later** the wave is announced.
3. **2 to 4 s after that** the mega mob (50) comes. The survivors are warned once an event.
4. **When 10 s have gone by** since the last of the wave came, the event is over, or it pauses for 5 to 7 s and
   the next wave follows.

An arena marked on the map ("battlefield") starts one panic event by itself, once a round, when a survivor steps
into it: two waves from the third chapter on (the second in campaigns of fewer than five).

The map output `OnPanicEventFinished` exists in the game's data, but the game never fires it.

## 5. Finales, gauntlets and scripted events

- **Standard finale:** two waves, a Tank, two waves, a Tank, then the rescue comes. 5 s pass between its parts.
  Until the rescue leaves, a Tank follows every 5 s while none is awake.
- **Gauntlet:** mobs keep coming as long as the team moves on. Every 500 units brings the next one in 1 s. Ten
  seconds without progress add 5 s of rest, up to 30 s.
- **Custom finale and `ScriptedPanicEvent`:** the script's stages, one after the other: PANIC, TANK, DELAY and
  SCRIPTED. A finale's first stage comes after 5 s, a scripted panic's after 1 s. `OnCustomPanicStageFinished`
  fires before every stage, the first one too.
- **At most so many commons:** `CommonLimit`. During the escape it is `HordeEscapeCommonLimit`. While a survivor
  is covered in bile, a gauntlet's own limit gives way to 30, and a scripted event's to `BileMobSize`.

## 6. Special infected

- **Each class has its own timer,** started 30 to 60 s after the team leaves the start.
- **At most `MaxSpecials`** at once, by difficulty and chapter. Each has a slot; its death starts the slot's
  countdown (`SpecialRespawnInterval`, 45 s; 10 s during an event).
- **A class may come** when its timer is up, its last one died longer ago than that interval, and its limit
  allows it. No more than `DominatorLimit` (2) of the classes that pin.
- A class that may not come waits 20 s. One without a place waits 5 s.
- **None come at all** (0x10264ba0; 1.0.6) while a peak of the tempo fades and in the calm after it, nor while a Tank is awake and has not been left 1500 behind.
  A script's `ShouldAllowSpecialsWithTank` and a gauntlet's escape lift both. Nor do they come while the whole team stands in the area of a
  finale or an arena that has not begun. In survival they come only during the round. (Until 1.0.5 ours came at those times too.)
- **What they do then** is in `docs/SPEC_infected_behaviour.md`, section 10.

## 7. Tanks and Witches

**In co-op and realism** they wait along the way:

- Up to four areas along the main route are marked when a round starts. The first is twice the spawn range to
  5,000 units from the start; the others are 4,000 to 6,000 units apart.
- When a survivor comes near one, a card is drawn from a shuffled deck of three: a Witch, a Tank, or nothing.
- **A Tank's card** counts three times in four, and only until one has come in this map. It is never the first
  card after a deck that ended with a Tank.
- **The place** is the first area onward from there that is big enough and out of everyone's sight. A Tank
  without one takes a special infected's place.
- **A Witch** clears the wandering infected within 500 units of her.
- **Never** during an event, in survival, with `ProhibitBosses`, or in a finale's area. The mark then stays.

**In the modes based on versus,** the director plans one Tank and one Witch at a point of the way.

`TankLimit` and `WitchLimit` say how many may be about at once. Without them there is no limit.

## 8. Wandering infected

- When a round starts, 0.03 infected per unit of the main route are dealt out. Every area has the same chance,
  whatever its size.
- They appear when their area comes within the spawn range of a survivor and nobody has any sight of it.
- An area that was seen in full, or where a chosen point turned out to be in view, is cleared: its infected are
  gone for good.
- **Not** during an event or in survival. In PEAK_FADE and RELAX only while the intensity is below 0.3 (Hard 0.5,
  Expert 0.8), and with a Tank awake only once it is left behind.

## 9. Where they come from

Sight here means the visibility lists of the game's own nav files (docs/SPEC_maps.md, section 6), and lines
between a survivor's eyes and a point.

**Candidates** are the areas within `ZombieSpawnRange` (1,500) of a survivor along the mesh. In a finale they are
the map's FINALE areas instead. Left out are:

- places too low or marked for something else, the start, closets, NO_MOBS areas, blocked ones;
- saferooms with something beyond them;
- what a survivor sees in full;
- outside a finale its FINALE areas;
- during events, and always for special infected, cleared areas;
- what lies beyond an active `info_zombie_border`.

**Directions** a script can ask for: behind the team, in front, around the one covered in bile, above everyone,
on open ground, far away, or anywhere.

**A mob** comes from two areas at a time (four on open ground), drawn by their size, and changes them every 5 to
15 s. Each gives 0.0064 infected a square unit, then the next one takes its place. A point a survivor would see
is skipped, and brings the change 5 s nearer.

**A special infected** gets five tries at a random point:

- room for its body, and nobody can see it, whichever way they look;
- 550 units away, less for a difference in height;
- Smokers from above, one Charger in ten from behind, the others from in front (during events from anywhere).

## 10. What is taken away again

| Infected | Goes when |
|---|---|
| Common, wandering | it has lived 2 s, its area is out of sight, nobody sees it, and it is 2,500 units away or has been out of the survivors' reach for a while. It comes back to its area's number |
| Common, wandering, while none are allowed | nobody sees it |
| Common, chasing | the same, after 30 s |
| Common, chasing and stuck for 3 s | nobody sees it; if it was after someone covered in bile, it comes again with the mob |
| Special infected | the team has left it behind for half a second: 2,500 units away, or out of sight for 5 s and that far along the way. Never when it is ahead of the team |

One of a mob does not count as wandering, not even in the moment it is placed ([Bin] 0x104059e0: its own update sends it
after a survivor before the rule looks at it; until 1.1.0 ours looked first, and whole mobs were gone at once).

`NumReservedWanderers` keeps that many wandering infected until the whole team has passed them. A Tank or a Witch
is never taken away for its distance.

## 11. The way to the map's end

"How far along the map" is measured back from its goal: an area's number is the whole way's length less what is
left from there. What lies behind the start is below 0; −9999 means the goal cannot be reached.

**The goal**, the first of these that a map has:

1. the area of an entity named `nav_flow_target` ([Data] c5m5, c6m3, c13m4);
2. the largest area of the end saferoom, the one with a level change out of the map;
3. in a finale: the area at its trigger, at a health cabinet, a rescue closet, or the middle of the arena.

**The main route** is the cheapest one from the start to the goal. Climbs, drops, water and dark or dangerous
areas cost extra.

**What the map changes on the mesh:**

- `func_nav_attribute_region` volumes add or take away marks ([Data] 403 of them in 36 maps).
- Rescue closets are the areas around each `info_survivor_rescue`, up to its door.
- A level change is removed as the map starts when it names its own map or none, has no landmark, or says it is
  switched off. ([Data] c1m2's start saferoom has one that names c1m2 itself.)

## 12. Mutations

Some options have a second name for a mutation, which comes before everything else: `cm_CommonLimit`,
`cm_MaxSpecials`, `cm_BaseSpecialLimit`, `cm_TankLimit`, `cm_WitchLimit`, `cm_ProhibitBosses`,
`cm_SpecialRespawnInterval`, `cm_SpecialSlotCountdownTime`, `cm_WanderingZombieDensityModifier`.

The scripts also set `cm_DominatorLimit`, which the game never reads.

## 13. Our own choices **[Ours]**

- **At most 25 commons at once** (the game: 30). A mob still totals its size: the rest wait their turn.
- **Spread over frames,** where the game does it at once:
  - one survivor's surroundings a frame;
  - four areas of a pass over the wandering infected a frame;
  - each common is looked for by the survivors' eyes five times a second.
- **A map converted before 0.66.0** has no visibility file. Lines of sight to the areas' middles stand in.
- Rescue closets with survivors in them came with 1.0.6 (docs/SPEC_spectator.md).
- **Not done:** the rule by which a Tank that finds nobody gives up; a
  Witch placed off the way becoming a common; the special infected's own rules in versus.

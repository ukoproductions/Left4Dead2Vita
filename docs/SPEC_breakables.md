# What breaks and who breaks it: clean-room specification

Doors, glass, boards, crates, shack walls: who smashes them, how hard, and what fire and blasts do.
These are facts about the game, read from `server.dll` and its data files and written in our own
words. The method is in docs/PLAN_ai_1to1.md. Tags:
- **[Bin]** read from the binary: structure, conditions, numbers;
- **[SDK]** the public Source SDK 2013;
- **[Data]** the game's own files (`scripts/propdata.txt`, the models' prop data, the maps);
- **[Ours]** our own choice.

No disassembly or code from the binary is in this repository. Since 0.65.0. Code:
- `game/obstacle.h`: the record of a thing in the way, and the numbers below;
- `game/entities.*`: `obstacle`, `blow`, `run_into`, `burn`, `blast`;
- `game/infected.cpp`: `meet`, `fly_through`, `claw_step`, `State::Smash`;
- `app/survivor_bots.*`: `ran_into`; `game/inferno.*`: the fire's reach.

## 1. What counts as smashable **[Bin]**

One test serves commons, specials, the Tank, the Witch and the survivor bots. A thing is smashable when:
- it takes damage and has 1 to 200 health;
- it is not a door (doors have their own rules below), nor a fuel barrel;
- it is solid to them (collision group 0, 6 or 17), and glass is not broken yet;
- its prop data lets blows hurt it at all (`dmg.club` over 0);
- its model does not reserve it for someone else: `only_breakable_by` "tank" or "mob" (`game_interactions`).

**[Data]** "AIWalkable" 0 in the prop data (`Wooden.Medium.NoStand`) marks what an infected smashes at
once instead of climbing over.

## 2. Thin things: run straight through **[Bin]**

Thin means glass, a `func_breakable` or a breakable prop with at most 10 health.

| Who | What happens |
|---|---|
| A common or the Witch | running into it deals 100 (crush); it goes on through, up to 3 in one move, whatever it is doing |
| A survivor, a survivor bot, a special | above 120 units/s deals 10 (crush); the move is done again, so no speed is lost |
| The Smoker's tongue in flight | 10 (club), then it flies on (not done) |

A glass prop also takes the engine's impact damage by the speed of what runs into it: 10 from 25
units/s, 20 from 50, 50 from 100, 75 from 200, 100 from 500; nothing under 8.

## 3. Commons

### Running into something while chasing **[Bin]**

| Thing | What it does |
|---|---|
| Prop door, closed | beats on it |
| Prop door, open, and the infected is stuck | the door takes 2000 at once |
| `func_door`, locked | beats on it |
| `func_door`, not locked | opens it, at most once a second |
| `prop_wall_breakable` | beats on it when met head-on (cosine over 0.99) |
| Smashable, not to be walked on | beats on it when facing it (cosine over 0.9) |
| Smashable, may be walked on | nothing, until it is stuck; then beats on it |

**[SDK]** Stuck: not 100 units from where it was in the time that takes at a tenth of its speed, about
4 s for a running common.

### Beating **[Bin]**

- It stands at the thing until it is gone, no longer solid, or more than `z_attack_max_range` (20)
  away. Anything but a door it also leaves after 3 s.
- Doors: the clip `ACT_TERROR_ATTACK_DOOR_CONTINUOUSLY`, square to the door; for a saferoom's door
  `ACT_TERROR_REACH_THROUGH_DOOR`.
- Anything else: the standing punch when its feet are below the thing's middle, else the low one, facing
  the middle.
- Each blow is the clip's own hit event. It counts within 20 units and with a clear line from the eye.
- A saferoom's door takes no damage from this unless the infected stands in the saferoom.

## 4. How hard each one strikes **[Bin]**

| Who | Prop doors | `func_door` | Anything else |
|---|---|---|---|
| Common | 60 (`z_door_pound_damage`) | locked 60, else opens it | 4 (`z_breakable_damage`) |
| A special's claw | 300 | locked 300, else opens it | 4 |
| Tank | 1200 | opens it | 999.9 |
| Witch | 1000 | 1000 | 100 |
| Charger, charging | 1000 | | loose props: 20 (`z_charge_prop_damage`) |
| Hunter, pouncing | 500, once a pounce (`z_pounce_door_damage`) | | |

Blows are club damage; the Witch slashes, a pounce crushes.

**[Data]** An ordinary door (`Door.Standard`) has 1000 health and takes 1.25 times a blow. That makes 14
blows of a common, 3 claws, 2 pounces, and one hit of a Tank, a Witch or a charge.

**Specials [Bin]:** one that runs into a door, open or shut, or into something smashable looks at its middle
for a second and claws it once aimed; floors (a face pointing up more than 0.8) do not count. The Tank
punches. The Witch slashes when she is attacking; when she wanders she picks another way (not done).

## 5. Survivor bots **[Bin]**

- **A door that is shut:** looks at its middle for a second ("critical"), then presses use. A locked one: at
  once. One that is open, opening or ajar: nothing.
- **Anything smashable:** looks at its middle and shoves it.
- Held up by something else, it also shoves at what is ahead of it (not done).

Before 0.65.0 a bot stopped at a window pane between it and a downed friend.

**A door that swings [SDK]:** a prop door is held back by whoever stands in its way, and goes on when they
have left. Since 0.65.0 that counts bots and infected too, not only the player. **[Ours]** A `func_door` still
passes through them; the game pushes them along.

## 6. Fire **[Bin]**

The fire of a molotov, a gas can or a fuel barrel:
- Every 0.2 s everything that takes damage and is within 60 units of a flame's middle (40 above its foot)
  takes 8 (`inferno_damage` 40 a second). It grows evenly from 0 over the first 2 s.
- A survivor is only burnt with a clear line from that middle. Survivors' burns scale with the difficulty.
- A common takes a fifth of it, and catches fire, which kills it.

So a door loses 40 health a second. One molotov (flames for about 15 s) takes some 600 of an ordinary
door's 1000: it chars the door but does not bring it down alone. A second one does.

## 7. Blasts **[Bin]**

- **Pipe bomb:** 25 damage, 400 radius. A propane or oxygen tank that goes off is a pipe bomb set off at its
  middle; a gas can is a molotov's fire on the floor below it; fireworks are their own effect.
- **Grenade launcher:** 400 damage, 180 radius, three times that to a Tank.
- **What it does at a distance:** it falls evenly to nothing at the radius, measured from 1 unit above
  the blast to the target's middle, times the share of the target it can see. For a survivor that is the
  middle (0.4), head and feet (0.2 each) and both sides (0.1 each); for anything else one line.
- **Doors:** any such blast that reaches a door breaks it, however little of it arrives; so does any blast
  of 40 or more.
- **Commons:** a blast that deals more than a quarter of its full damage kills. For a pipe bomb that is
  within 300 units in full view. A launcher's grenade kills every common it hurts. The Witch is not
  included.
- **Specials and the Tank** take the plain amount, at most 25 from a pipe bomb.

**[Data]** Gas cans, propane and oxygen tanks and fireworks have 20 health, feel no blows, and set each other
off. An oxygen tank whines for 2 s first. **[Bin]** A gas can is the exception (0x103ce470): pipe bombs, tanks and the
launcher's grenades do nothing to it.

### Blasts and survivors (since 0.66.0, `source/game/blast.h`)

- A blast reaches survivors by the same rule as everything else. Before 0.66.0 ours left them out.
- **Friendly fire [Bin] 0x10301660.** What one survivor does to another counts times 0 on Easy, 0.1 on Normal, 0.3 on
  Advanced and 0.5 on Expert. On top of that:
  - below Expert everything but a blast without the launcher's mark counts 0.35 times;
  - a launcher's grenade counts 0.12 times, for the shooter too;
  - fire goes by `survivor_burn_factor` alone;
  - a bot never hurts a survivor;
  - a bullet that only just passes somebody's body does nothing to them (`z_friendly_fire_forgiveness`).
- What nobody set off counts in full: the barrels and cars a map blows up by itself.
- **Who stumbles [Bin] 0x10331ae0, 0x1032cf90.** Whoever a survivor's blast dealt more than half its full damage and who is still
  standing: survivors, special infected, and the Tank unless it was a launcher's grenade. The launcher makes only its
  own shooter stumble, and no Charger. They let go of whom they hold and stagger away for up to 3 s. Common infected
  have their own way of falling.
- **What the one hurt says [Bin] 0x10379420.** Half a second later they complain, at most every 2 s, by the kind of damage. They
  do not for fire, nor when both were in the middle of a fight.

## 8. How damage counts **[Bin]**

Prop data scales it by kind:
- `dmg.bullets` for bullets, buckshot twice that; `dmg.club` for blows; `dmg.explosive` for blasts;
  `dmg.fire` for burning; a crushing slash counts 10 times.
- A `func_breakable` **[SDK]**: bullets 0.5, blows 1.5, blasts 1.25.
- A door shows its damaged models at equal steps of its health. An unbreakable one takes nothing.

The converter writes these into the maps (the entity keys `_dmg`, `_nowalk`, `_only`, `_burns`, and a shack
wall's health and pieces). A map converted before 0.65.0 has none of them: every scale is 1 there, and
its shack walls are missing altogether.

### Shack walls (`prop_wall_breakable`)

- **[Bin]** A wall is a breakable door that never opens: the same health, stages of damage and blows. A common
  takes 14 blows, a claw 3, the Tank or the Witch one. A Charger's charge and a Hunter's pounce do nothing to
  it, because they look for a door.
- **[Bin]** While it stands, the nav area nearest its middle is marked (0x80000), and the mark goes with the
  wall. Survivor bots do not avoid marked areas; nothing that reads the mark for them was found.
- **[Data]** There are 108: 84 in c3m3, 8 in c6m2, 7 each in c4m2 and c4m3, 2 in c3m2.

### What only the infected can break (1.0.6)

- **[Bin]** Props (0x101a64c0, 0x101a6a30) and brushes (0x100de9c0, 0x100dd1e0) can be left to the infected: `breakabletype` 1 for all of them (a
  common only when it is after somebody), 2 for a Tank's fists and rock. A brush can say the same with the spawnflags 0x2000 and 0x1000. A
  blow that counts takes ten times the thing's health. Survivors, their bullets and their grenades do nothing to it.
- **[Data]** 91 brushes and 99 props in the maps.
- **The green marks** on such walls are materials that ask for the player's team (the proxy `PlayerTeam`): only the infected see them. Survivors don't
  since 1.0.6.
- **Not done [Bin]** (0x100dd36f): before the finale begins, in its area, special infected other than a Tank can't break such a brush.

## 9. Not done

- The Smoker's tongue breaking glass; a wandering Witch choosing another way; commons shoving survivors
  aside on their way to another.
- Pieces and the sound by material for brush breakables, other than glass and wood.
- Flammable props that burn on their own for 10 to 15 s after a fire or blast.
- What survivors say when a door or a tank goes ("DoorBroken", "PropExplosion").
- The pipe bomb's water and dirt versions and its scorch mark.
- A survivor played on another Vita does not stumble on their own screen.
- On Advanced and Expert the others are told about friendly fire too (0x10301460, not read).
- A bot's way can lead into a whole shack wall: in c3m3, 47 of the 84 walls stand across a way in the nav
  mesh. It can stand there until it is brought back to the team, far behind and out of sight.

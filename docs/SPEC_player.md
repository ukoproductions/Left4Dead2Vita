# The player: entity, health, damage, camera (task 17)

Status: **approved 2026-12-03 and implemented** (`source/game/player.*`, `tuning.h`,
`damage.h`). First step of the vertical slice the user set on
2026-12-03:
- 17 player and health;
- 18 weapons;
- 19 common infected combat;
- 20 HUD;
- 21 survivor third person;
- 22 special infected;
- 23 integration on one map, profiled at 333 MHz.

The user chose health, damage and death on 2026-12-03, replacing the earlier "abilities affect
the player, no health" decision.

**Since 0.65.0** falling, hanging from ledges, being lifted, the running speeds and the camera from outside are
specified in `docs/SPEC_ledges.md`. Where the two differ, that one is right. How a survivor's body stands and
turns: `docs/SPEC_survivor_bots.md`, section 11.

Tags as in `docs/PLAN_faithful_port.md`. [Bin] values are the defaults in the install's
`server.dll`, in our own words.

## 1. What the game does

### Health ([Bin] unless marked)

| Rule | Value |
|---|---|
| Maximum health | 100 ([SDK] the player's default; [Pending] confirm where L4D2 sets it) |
| Incapacitated instead of killed, times between health kits | `survivor_max_incapacitated_count` 2; the third time kills ("black and white" on the last life, [Obs]) |
| Health while incapacitated | `survivor_incap_health` 300 |
| It drains per second | `survivor_incap_decay_rate` 3; 12 if every survivor is down (`survivor_incap_hopeless_decay_rate`) or while tongued (`survivor_incap_tongued_decay_rate`) |
| A fall that kills outright instead of incapacitating | more than `survivor_incap_max_fall_damage` 200 |
| Revived with temporary health | `survivor_revive_health` 30, after `survivor_revive_duration` 5 s |
| Hanging from a ledge | `survivor_ledge_grab_health` 300 |
| Limping below | `survivor_limp_health` 40, running at 150; at the last health point 85 |
| Slowed when hit by a common or a teammate | to a quarter (`survivor_damage_speed_factor` 0.25), back at a third a second while on the ground; not with adrenaline, under a Jockey, or a bot in a gauntlet finale (0x10331ae0) |
| Hit by a special, or hurt by anything else | full speed again (0x10331ae0) |
| Fall damage | ((speed − 560) ÷ 160)² × 100 |
| Eye height | hanging 85, on a tongue 40, incapacitated 24, under a Hunter 12 |
| Weapon in hand while incapacitated | the pistol, else the Magnum, asked every frame (0x10348d10). Without either, what is in the sidearm's place is hidden and a new pistol lent (0x1032f049); being lifted removes it and gives the hidden weapon back (0x1031f81c) |
| Shooting while incapacitated | a shot every `survivor_incapacitated_cycle_time` 0.3 s with every gun; reloading `survivor_incapacitated_reload_multiplier` 1.25 times as long; `survivor_incapacitated_accuracy_penalty` 0.4 × 10 degrees of spread more except for the Magnum, and crouching counts for nothing (0x103e73f0, 0x103ef8d0, 0x103e8f30) |
| Hit from behind by a common | `z_hit_from_behind_factor` 0.5, behind meaning a cosine below `z_hit_from_behind_cosine` 0 |
| Hit by a common while a chainsaw cuts in hand | `z_hit_chainsawer_factor` 0.5, on top of that |
| Hit by a common while incapacitated | `z_hit_incap_factor_<difficulty>`: easy 0.1, others 1.0 (alone) |
| Hit by a special | never scaled by these (0x1032a010) |
| Damage screen flash | `z_damage_screen_fade_alpha` 30, `z_damage_screen_fade_duration` 0.5 s |
| View kick on a claw hit | `z_claw_hit_pitch` −20..20, `z_claw_hit_yaw` −20..20 |
| Difficulty | `z_difficulty` Easy / Normal / Hard / Impossible |
| Temporary health drains per second | `pain_pills_decay_rate` 0.27 (found in both DLLs after the proposal) |
| Health kits, pills (later tasks) | `first_aid_heal_percent` 0.8, `first_aid_kit_max_heal` 100, `pain_pills_health_value` 50 |

### Movement values to replace our guesses

`source/game/movement.h` used typical Source defaults before this task. [Bin] gives:
- `survivor_speed` 210; since 0.65.0 the speeds come from the game's own speed function, which has 220 for a
  healthy survivor (`docs/SPEC_ledges.md`, section 7);
- `survivor_crouch_speed` 75;
- `survivor_limp_walk_speed` 85.

They are applied in this task, with two engine values read the same way ([Bin], the default
string pushed with each convar's name):
- `sv_accelerate` 5 (ours 6);
- `sv_stopspeed` 75 (ours 100).

`sv_gravity` 800, `sv_friction` 4, `sv_airaccelerate` 10 and `sv_stepsize` 18 already matched.
Crouching and ladders came with 0.39.0.

**Walking [Bin] 0x102c9e80 (0.66.0).** A survivor who walks goes 85 units a second at most, whoever it is; crouched it stays
75. The Vita has no walk button. Some places in a map make everybody walk, crouch or keep their feet on the ground
(`docs/SPEC_entities.md`, section 4).

**Steps [Bin] 0x102d8300, 0x102d7f30, 0x100f6640 (0.66.3).** One movement tries the straight way first. When something
stops it, it tries again 18 units higher and comes down; of the two it keeps the one that got farther, unless the floor it
comes down on is steeper than one can stand on (a normal under 0.7). After walking it is drawn down to a floor at most 18
units below.

**Ducking by itself [Bin] 0x102d3d10, 0x102c8920 (0.66.3).** When a standing survivor is stopped by something a crouched
one fits under, they crouch, and stand up 0.75 s after the last such place. Bots always do this; people only inside a
`trigger_auto_crouch`.

**Being inside something [Bin] 0x100f8830 (0.66.3).** Whoever is inside a solid thing is moved to the nearest free place of
54 around them, 27 at each look, a look every 0.05 s.

**Ladders [Bin] 0x102d2f00, 0x100fbfbd (0.66.0).**
- A `func_simpleladder` is climbed on the side its `normal` gives, or on every side when that points up. Its `team` says by
  whom.
- Any other brush made to be climbed takes a survivor on every side, except those textured `TOOLS/CLIMB_VERSUS`: they are
  the infected's (`docs/SPEC_maps.md`, section 7).
- Whoever looks at the ladder and does not mainly go sideways is drawn to its middle, however wide it is. A brush of the
  world has no middle to go to.

### [Ours] rules in this task (debt)

- Damage takes temporary health first ([Obs]).
- The claw kick enters the [SDK] view-punch spring at 4× the [Bin] angle range: about 4°
  at most, measured in the host test. The SDK's own ×20 would swing the view about 25°.
- The damage flash is red. The alpha and duration are [Bin].

### Damage ([SDK] `CTakeDamageInfo`, `OnTakeDamage`)

A damage event carries:
- the amount;
- type bits: club or slash for claws, bullet, fall, burn, blast;
- the attacker, the direction and the hit group.

The victim applies its own rules (the factors above), then the result: health falls,
incapacitated, or dead.

## 2. Architecture (the part that needs approval)

The app today keeps the camera and `move::State` as loose variables in `main.cpp`. Proposed:

```
source/game/damage.h      DamageInfo {amount, type bits, attacker, from[3], hitgroup}
source/game/player.h/.cpp Player: movement state + view angles + health state machine
                            (Alive -> Incapacitated -> Dead; hanging since 0.65.0), permanent
                            and temporary health, incap count, limp, slow-down timer,
                            take_damage(DamageInfo) applying the [Bin] rules,
                            eye position for the camera (standing, incapacitated 24).
                          Platform-independent, host-tested like movement and infected.
source/game/tuning.h      the [Bin] values above in one place, with z_difficulty.
source/app/player_view.*  camera from Player: eye, view punch (claw kick), damage flash
                            colour, incapacitated roll (survivor_incapacitated_roll 20),
                            third-person hook for task 21.
```

- `main.cpp` keeps input, map loading and drawing, and hands input to the `Player`.
- Infected attacks (task 19) and weapons (task 18) call `Player::take_damage` and read the
  player's state. Neither exists yet. Until they do, a debug button deals a test hit, so health,
  incapacitation and death can be tried on the Vita.
- On-screen display until the HUD (task 20): health shown large at the bottom left (and the
  full line in the debug overlay). The damage flash is drawn as a full-screen tint.
- Infected attacking a downed survivor use the low punch (`ACT_TERROR_ATTACK_LOW_CONTINUOUSLY`,
  [Data] `AttackIncap_*`). Their damage, `z_attack_incapacitated_damage` 10 [Bin], is task 19.
- Controls: see the table in `README.md`. (L was a test hit until 0.29.0; it is shove now.)

## 3. Tests

- **Host:** damage rules (from behind halves, incapacitated factor, the third incap kills), the
  limp threshold and speed, the incap decay rate, death, and a hard fall over 200 killing
  outright.
- **Vita:** the debug hit reduces health. The view kicks and flashes. Under 40 you limp. At 0
  you are incapacitated: the view drops to 24 units, health drains at 3/s, and you can't move.
  Respawn resets everything.

## 4. What has come since

| Then left out | Where it is now |
|---|---|
| Weapons | 0.29.0 the pistol, 0.44.0 the rest: `game/weapon.*`, `game/items.*` |
| Infected dealing damage | 0.28.0 and 0.29.0: `game/infected.*` |
| HUD | 0.29.0 and 0.32.0: `app/health_panel.*`, from the game's own layout files |
| Survivor bodies | 0.45.0: `app/survivor_bots.*` |
| Kits and pills, being lifted | 0.44.0, 0.45.0 |
| Hanging from ledges | 0.65.0: `game/ledge.*`, `docs/SPEC_ledges.md` |

The screen effects of being down, in bile, on a tongue and on the last life came with 0.66.0
(`source/game/screen_effect.h`). Still open: swimming.

### The scope (1.0.6) **[Bin]** (`source/game/zoom.h`)

- **The rifles:** the hunting rifle and the military sniper narrow the usual 90 degrees to 30, the Scout and the AWP to 40, the SG552 to 55, within 0.3 s and
  back within 0.1 s (server.dll 0x103e9320, 0x103e7990).
- **Not** in the air, held, down or while reloading; any of these ends it, and so do a shove, a stagger and another weapon.
- **While it lasts** nobody walks faster than 85, the view turns as much slower as it is narrower, and there are no hands and no crosshair. The SG552 has no
  glass and keeps its hands.

### Where the shots go (1.0.6) **[Bin]** (server.dll 0x103e8f30; `source/game/weapon.cpp`, `Stance`)

- **At rest** the weapon file's own number counts, by standing, crouching and jumping. Moving adds up to three quarters of what is left to
  `MaxMovementSpread` at 220 units a second, half when crouched, all of it in the air.
- **More:** 4 degrees when down (not with the Magnum), 1.33 when a tongue pulls. **Less:** 0.4 of it with a laser sight, and less by the scope's angle.
- **Every shot** adds `SpreadPerShot` up to `MaxSpread`; it dies down by `SpreadDecay`.

### The eye and the hands (1.0.6) **[Bin]** (`source/game/view_motion.h`)

- The eye is 62 above the feet, 44 when crouched, and 55 is the height of whoever crouches.
- Walking swings the weapon and the eye a little; the weapon lags behind a turn (client.dll 0x10288190, 0x10253a50).

## 5. The marks for hits (1.0.3)

The red marks round the crosshair that say where a hit came from are the game's `HudDamageIndicator`. Code: `source/game/hit_marks.*`, tests: `hit_marks_test`.

- **What is told** [Bin] (server.dll 0x1024a592): the damage as a whole number from 0 to 100, and whose it was. Every kind of damage counts but the bleeding of whoever is down. One hit a tick is told, the first; the others of that tick give no mark.
- **Whose it was:** each infected and each survivor by itself; a fire's or an explosion's is the one who threw or shot it. The world's own (a fall) points to the middle of the map [SDK]. Who hurts through a trigger is not known to the player's game: that mark stands at the top.
- **One mark for each attacker** [Bin] (client.dll 0x102985f0): another hit by the same one starts it anew, as large as the hardest of them.
- **Size** [Data] (`scripts/hudlayout.res`): 40 x 30 for no damage to 80 x 60 for 100, on a screen 480 high.
- **Place** [Bin] (0x10297120): on a circle round the middle of the screen, 120 wide at first and 80 after 0.1 s. Where on it: a point 20 units before the eye is moved 10 units toward the attacker, for one behind also up to 72 down, and the side of the
  screen's middle on which that point is seen is the mark's. The attacker counts from 20 above its eyes, so one in front gives a mark at the top. The direction has a little chance in it (0.1 on each axis).
- **It follows the attacker** while there is one, and stays where it was when the attacker is gone.
- **It lasts 2 s:** full for 70 % of them, then it fades evenly to nothing.
- **The picture** [Data] (`VGUI/damageindicator`: `sprites/640_pain_up`, added to what is behind it) comes from the player's own game: the converter puts it into the app it makes (`appconv`).
- **Together:** the host does the hurting, so it tells each player who hit them (`net::GameMsg::Hurt`). Versions before 1.0.3 pass over it.
- [Ours] An infected's eyes are where our own infected look from (62 above the feet for those of a host, on the Vitas that joined). At most 64 marks at once.

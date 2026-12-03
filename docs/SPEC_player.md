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
| Limping below | `survivor_limp_health` 40, walking at `survivor_limp_walk_speed` 85 |
| Slowed when hit by an infected | `survivor_damage_speed_factor` 0.25 |
| Hit from behind | `z_hit_from_behind_factor` 0.5, behind meaning a cosine below `z_hit_from_behind_cosine` 0 |
| Hit while incapacitated | `z_hit_incap_factor_<difficulty>`: easy 0.1, others 1.0 |
| Damage screen flash | `z_damage_screen_fade_alpha` 30, `z_damage_screen_fade_duration` 0.5 s |
| View kick on a claw hit | `z_claw_hit_pitch` −20..20, `z_claw_hit_yaw` −20..20 |
| Difficulty | `z_difficulty` Easy / Normal / Hard / Impossible |
| Temporary health drains per second | `pain_pills_decay_rate` 0.27 (found in both DLLs after the proposal) |
| Health kits, pills (later tasks) | `first_aid_heal_percent` 0.8, `first_aid_kit_max_heal` 100, `pain_pills_health_value` 50 |
| [Pending] | Common infected claw damage per difficulty (not a convar), the fall-damage curve, the standing and crouching eye heights, how long a hit slows you |

### Movement values to replace our guesses

`source/game/movement.h` still uses typical Source defaults. [Bin] gives:
- `survivor_speed` 210 (ours: 220);
- `survivor_crouch_speed` 75;
- `survivor_limp_walk_speed` 85.

They are applied in this task, with two engine values read the same way ([Bin], the default
string pushed with each convar's name):
- `sv_accelerate` 5 (ours 6);
- `sv_stopspeed` 75 (ours 100).

`sv_gravity` 800, `sv_friction` 4, `sv_airaccelerate` 10 and `sv_stepsize` 18 already matched.
Crouching itself is part of task 18 or later.

### [Ours] rules in this task (debt)

- A hit slows you for 0.5 s. The factor 0.25 is [Bin], but the duration is not known. The
  factor is read as a speed multiplier (speed × 0.25).
- Damage takes temporary health first ([Obs]).
- The claw kick enters the [SDK] view-punch spring at 4× the [Bin] angle range: about 4°
  at most, measured in the host test. The SDK's own ×20 would swing the view about 25°.
- The damage flash is red. The alpha and duration are [Bin].
- The debug test hit (L) does 10 damage.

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
                            (Alive -> Incapacitated -> Dead; ledge hang later), permanent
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
- Controls (walk mode): L is the test hit and SELECT+L toggles player clips (previously L).
  O respawns with full health.

## 3. Tests

- **Host:** damage rules (from behind halves, incapacitated factor, the third incap kills), the
  limp threshold and speed, the incap decay rate, death, and a hard fall over 200 killing
  outright.
- **Vita:** the debug hit reduces health. The view kicks and flashes. Under 40 you limp. At 0
  you are incapacitated: the view drops to 24 units, health drains at 3/s, and you can't move.
  Respawn resets everything.

## 4. Not in this task

- Weapons (18).
- Infected dealing damage (19).
- HUD art (20).
- Survivor body and third person (21).
- Revive, ledge hang, pills and health kits: they need items and teammates. The state machine
  leaves room for them.

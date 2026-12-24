# Falling, hanging from ledges and being lifted: clean-room specification

These are facts about the game, read from `server.dll` and `client.dll` and written in our own words.
The method is in docs/PLAN_ai_1to1.md. Tags:
- **[Bin]** read from the binary: structure, conditions, numbers;
- **[SDK]** the public Source SDK 2013;
- **[Data]** the game's own files;
- **[Ours]** our own choice.

No disassembly or code from the binary is in this repository. Since 0.65.0. Code:
- `game/ledge.*`: when an edge is caught and where;
- `game/player.*`: hanging, letting go, being lifted;
- `game/outside_view.h`: the camera; `app/ledge_map.h`: what the map adds.

All **[Bin]** unless marked.

## 1. What a fall costs

Landing at `v` units/s costs ((v − 560) / 160)² × 100 health (`fall_speed_safe` 560, `fall_speed_fatal` 720).
- Nothing below a drop of about 196 units. About 95 at 320 units.
- 200 or more (`survivor_incap_max_fall_damage`) kills outright. Less than that only puts a survivor down.
- **[SDK]** Landing in water costs nothing.

## 2. When a survivor reaches for an edge

At every step of its movement while it is in the air, standing or held by a tongue, but not down, not already
falling from a ledge, and not climbing.

1. The game carries the fall on to where it would end (from half the present speed, up to 3 s).
   - It would cost less than 1: nothing. The survivor simply lands.
   - Less than 95: only a ladder is looked for.
2. It was on a ladder less than 1 s ago: nothing.
3. It is the last living survivor on its feet: ladders only (`z_grab_ledges_solo` 0).
4. Jump is held: nothing.
5. It looks along the map's four main directions, then ahead, behind and to both sides of its view: first for
   a ladder within 64 units, then for an edge.

Being thrown, staggered or ridden by a Jockey does not forbid it. Those survivors die anyway, because an
edge is only caught while falling slower than 400 units/s and within 64 units of the wall. One that a
Charger carries never catches one.

## 3. What makes an edge

Seen from a survivor just past it, with `d` pointing away from the wall:
- a wall within 64 units behind, and no floor for 40 units below;
- the body fits against that wall, there or up to 80 units lower;
- 64 units up is free, then 32 units in over the edge, and there a floor to stand on at most 65 below;
- no floor within 60 units under the edge;
- a nav area within 120 units that belongs to the map's route.

Characters, doors and `prop_dynamic` props cannot be held on to. Maps switch the whole thing off in places
(**[Data]** `DisableLedgeHang` in c2m1, c3m2, c6m2 and c14m2).

It hangs one body height below where it would stand, facing the wall. Rochelle hangs 8 units higher, Ellis 3.

## 4. Hanging

- It counts as down, with 300 health of its own (`survivor_ledge_grab_health`). Its real health is kept and
  comes back.
- What it was doing ends: a lift it was giving, its weapon, a Jockey on its back, a tongue.
- It cannot move or shoot. The body faces the wall; the view is free.
- **Each second** it loses 3, or 12 when no teammate is left standing. Not while someone lifts it. Infected
  can strike it meanwhile.
- **Every 3 s** a floor within 100 units below lets it step down.
- If what it holds on to moves, it lets go.
- **At 0** it slips and falls. It reaches for nothing on the way down.
- It calls for help every 5 to 10 s.

Clips: catching the edge (1.07 s), then hanging firmly from two thirds of its health up, weakly from one
third, and dangling below that.

## 5. Being pulled up, or lifted

| | |
|---|---|
| Reach | within 96 units of the eye, looked at within cosine 0.85, with a clear line |
| Time | 5 s (`survivor_revive_duration`), half of it with adrenaline |
| Breaks off | the helper is more than 125 from it (`sb_revive_friend_distance`), goes down, is staggered or taken |
| Meanwhile | the helper cannot move, jump or shoot |
| After a ledge | its health is what it was, less the share lost while hanging. It does not count as having been down |
| After being down | 30 temporary health (`survivor_revive_health`), and it counts |
| Then | 2 s in which nothing but a fall hurts it, and teammates do not push it aside |

The event that a lift was broken off (`revive_end`) is sent only when it was. A lift that goes through sends
`revive_success` alone.

The same 2 s follow when a tongue, a pounce, a Charger or a Jockey is taken off a survivor (not done).

## 6. The fall itself

Above 560 units/s a survivor screams, at most every 1.5 s, and not above water within 1000 units.

## 7. How fast a survivor moves

The first line that applies:

| State | Units a second |
|---|---|
| Dragged by a tongue | 175 |
| Ridden by a Jockey | 220 × its share of health, at least the Jockey's minimum; 115 in water |
| Adrenaline | 260 |
| Down to its last health point, without temporary health | 85 |
| Feet in water | 115; in Versus 170, or 150 limping. Not in the L4D1 campaigns, whose script turns it off (**[Data]** `WaterSlowsMovement`) |
| Real and temporary health below 40 | 150 |
| Otherwise | 220 |

- Walking 85, crouching 75.
- A hit by an infected cuts the speed to a quarter, which comes back at a third a second on the ground. Not
  with adrenaline.
- Someone who is down, held, lifting, healing or being lifted stays where they are.

## 8. The camera

It leaves the head and looks at the survivor from behind, out at 58 units/s and back in at 256:

| | Distance |
|---|---|
| Hanging, or lifting someone | 64 |
| Held by a tongue | 100 |
| Under a Hunter, a Charger or a Jockey | 86 |
| Carried by a Charger | 240 |
| Healing or helping another | 128 |
| Healing yourself | 64 |

The camera is a box of 7 units that stops at walls.

## 9. Music **[Bin]**, **[Data]**

- Hanging has its own piece, changing at two thirds and one third of the health, again below 30, and once more
  when it slips. Being down has one, and another below 30.
- They stop over 2 s when the survivor is up again.
- The others hear a short "hit" from it at each change.

## 10. Not done

- **The red light.** The game lights a survivor who hangs from a ledge, is under a Hunter or a Charger, or
  hangs from a tongue with a red spotlight from about 120 units above, and draws everything else at 0.4 of
  its brightness. Healing yourself or being dragged has a weak white one. In `client.dll` a survivor that is
  just down is not on that list; it gets a screen effect (blur and vignette by its health) instead. Whether
  the server adds a light there was not checked yet.
- That screen effect, and the ones for bile, tongues and the last life.
- The blood under a survivor that lies down, and the L4D1 survivors' versions of the music.
- A Jockey or the player's own movement can still walk a bot off an edge; bots do not weigh drops when they
  choose a way (the game's limit is 200 units).
- A map's own light for hanging survivors (`info_hang_lighting`).

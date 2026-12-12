# Survivor bots: clean-room specification

These are facts about the game's survivor bot behaviour, read from `server.dll` and written in
our own words. The method is in docs/PLAN_ai_1to1.md. Tags:
- **[Bin]** read from the binary: structure, conditions, numbers;
- **[Ours]** our own choice, where the binary was not read or our game lacks the feature.

No disassembly or code from the binary is in this repository.

## 1. Structure

Each bot runs two behaviour layers at once: the main behaviour (fighting, helping, items) and
the legs (where to stand). A behaviour can do one of four things:
- **change** to another behaviour, which replaces it;
- **suspend** itself for another, and resume when that one is done;
- **contain** a child behaviour that runs alongside it;
- **finish.**

A suspended behaviour does not run until it resumes.

## 2. Legs (phase 1, v0.48)

### StayClose (the bottom behaviour)

**Contains:** Wait. A Wait with no duration lasts 10 s **[Bin]**. On an all-bot team
(`allow_all_bot_survivor_team`) it contains MoveOn instead. So with a human on the team, a bot
stands still until one of the checks below sets it off.

**Each tick, in this order [Bin]:**
1. Its bot is incapacitated or pinned: do nothing.
2. The end saferoom is near: **change to MoveOn.** "Near" means this bot, or any living human,
   is within 1500 flow of the largest nav area of the end saferoom.
3. A pipe bomb is near: **suspend for Retreat.** **[Ours]** not used yet; bots don't throw.
4. The rescue vehicle is coming or here: move to meet it, then enter it. **[Ours]** waits for
   the finales.
5. The team leader is on an elevator platform: approach it (SurvivorLegsApproachElevator,
   0.51.5). It walks toward the leader and finishes with "No leader", "Leader not on an
   elevator", or "I'm on the elevator with the team leader", which is when the bot stands on
   the same elevator.
6. The primary threat is dangerous, in sight, and within its class's danger range: **suspend
   for Retreat** ("Retreating from dangerous threat!").
7. The closest human is farther than `sb_separation_danger_min_range` (200) + 10 × the bot's
   survivor character number, and can be walked to: **suspend for Regroup** ("I'm too far away
   from the closest human survivor").
   - Character numbers: Gambler 0, Producer 1, Coach 2, Mechanic 3, NamVet 4, TeenGirl 5,
     Biker 6, Manager 7.
   - The effect: the bots set off one after another, not all at once.
8. The closest human is farther than 36, in combat, and reachable, while this bot is not in
   combat: **suspend for CoverFriendInCombat** ("Moving to assist human in combat").

### Regroup

1. **On start:** speaks `SurvivorBotRegroupWithTeam`.
2. **No living teammate to go to:** finish ("No reachable teammates left alive").
3. **Arrival:** within the same 200 + 10 × character range, with a teammate in sight within
   the last 0.5 s. It speaks `SurvivorBotHasRegroupedWithTeam` and finishes ("Near our team
   again").
4. **Otherwise:** walk to the human along a nav path.

### CoverFriendInCombat

It finishes when:
- the friend is gone;
- the friend is dead (speaks `SurvivorBotFriendDiedBeforeSupportArrived`);
- the friend is no longer in combat;
- the friend can't be reached (speaks `SurvivorBotCantSupportUnreachableFriend`);
- the bot is in position: not fighting, within `sb_neighbor_range` (300), with the friend in
  sight.

Otherwise it walks to the friend while farther than 75.

### Retreat

It finishes when:
- the threat is gone;
- the threat is out of sight (speaks `SurvivorBotRetreatedOutOfSight`);
- the threat is more than 1.5 × its danger range away.

A more dangerous threat replaces the one it is retreating from.

**[Ours]** It backs away along the straight line from the threat, `sb_separation_range` (200)
units at a time.

### Wait

It finishes when its duration has elapsed.

### MoveOn

1. **Regroup:** the closest human is farther than `sb_separation_danger_max_range` (600) + 48,
   or no teammate has been in sight for 3 s: **suspend for Regroup**.
2. **Cover:** a friend is in combat and this bot is not: **suspend for CoverFriendInCombat**.
3. **Pace:** with `sb_allow_leading` 0, a bot ahead of the humans in flow stops for a random
   1 to 2 s ("Pace == STOP").
4. **Otherwise:** walk to the end saferoom.

**Not yet [Ours]:**
- BattleStations: every 3 to 5 s, a bot checks for an area marked BATTLEFIELD or FINALE
  within 500 flow ahead, and goes there.
- CoverOrphan: going to a friend who is cut off.

### Danger ranges by threat class [Bin]

| Threat | Danger range |
|---|---|
| Common | 125, only when 5 or more commons are in sight within 500 |
| Smoker, Hunter, Spitter, Jockey, Charger | 125 |
| Boomer | 500, or `z_exploding_outer_radius` × 1.1 |
| Witch | 300 |
| Tank | 450 |
| Pipe bomb | 425 |

A common infected counts as dangerous only when it is within 36 units and rushing.

### In combat [Ours]

The game reads this from each player's state, but that state has not been read yet. For now, a
human is in combat while an infected that is after the survivors is within
`sb_threat_medium_range` (300) of them. A bot is in combat while it has a target.

### Also [Bin]

- `sb_reachability_cache_lifetime` (3 s): a "can I walk there" answer is kept this long.
- `sb_enforce_proximity_range` (1500) and `_lookat_timeout` (10 s): a bot this far away and
  out of the human's sight for this long is brought back. This was already in v0.45.

## 3. Main behaviour (phase 2, not yet)

The bot starts in Attack, and can switch to:
- leaving or reaching a checkpoint;
- closing a door;
- entering or riding an elevator;
- escaping flames, spit or a ladder ambush.

Its actions are revive, heal self or a friend, pills, give pills, free a pinned friend, rescue
a friend from a closet, collect an object, use an object, and ambush a boomer.

## BattleStations and CoverOrphan (0.49)

- [Bin] MoveOn checks every 3 to 5 s whether the bot stands in a FINALE (0x40) or BATTLEFIELD (0x100) area. If so, it suspends for BattleStations, which says SurvivorBotMovingToBattleStation (Where FINALE or BATTLEFIELD).
- [Bin] The station is chosen again every 0.5 to 2 s, but only after the human has held one spot for sb_battlestation_human_hold_time (4 s). It is dropped when the human is past sb_battlestation_give_up_range_from_human (1500). New stations are looked for within sb_max_battlestation_range_from_human (750), and none may be taken by another bot.
- [Bin] With no station, or no path to one, the bot gives up and MoveOn waits 5 to 10 s before checking again.
- [Ours] The battle is over when neither the bot nor the human is in the arena. The game uses finale and director states for this, which we have not built yet. A Tank interrupting it is still to come, with the Tank itself.
- [Bin] A teammate cut off for sb_min_orphan_time_to_cover (1 s) is covered by the closest bot, with its character number breaking ties. That bot ends the cover when the orphan is gone, dead, reunited (seen within sb_neighbor_range), no longer cut off, or unreachable. [Ours] "Cut off" means no other living survivor within sb_neighbor_range.

## Healing (0.49)

[Bin] The bots' item check, in order:
- Health counts temporary health at sb_temp_health_consider_factor (0.5).
- "Safe" means no Tank alive, the bot not fighting, and within 400 of the human.
- When the human is below 50 and below the bot's own health + sb_toughness_buffer (15), within 1000:
  - below 30, safe, with a kit: the bot heals the human;
  - otherwise, with pills: it gives the human its pills.
- The bot is below 30, safe, with a kit: it heals itself.
- The bot's real + temporary health is below 50, with pills: it takes them.

## Attack: which threats are worth firing at (0.49)

[Bin] The bots' attack fires only at a threat that is dangerous to the bot itself or to one of its teammates. Not firing is logged as "NOT FIRING because threat is not dangerous". The test takes one survivor and one threat:
- **Tank:** always dangerous.
- **Witch:** dangerous within sb_threat_very_far_range (1500) of the survivor.
- **Specials (Smoker to Charger):** first a series of checks on the survivor's state, then the same 1500 range. These are read in phase 4, with the specials.
- **Commons,** by the distance from the infected to the survivor:
  - an infected after someone is dangerous whenever that survivor can see it;
  - a calm one within sb_threat_medium_range (300, "too close for comfort, even when neutral") is dangerous when seen;
  - a calm one out to sb_threat_far_range (600, "close enough to be a threat if near several other threats") is dangerous only when 3 or more other known infected are within 250 of it, and then when seen;
  - a calm one farther away is not dangerous.

  "Calm" is our reading of a state check on the infected, confirmed by the two cvar descriptions above. The game has two more checks that we don't do yet: a teammate in trouble with a common within 48, and a common already after a different survivor beyond 48.
- **[Ours]:**
  - The bot's target is the nearest infected it can see within 1500 that passes the test, looking at no more than 8. The game's own way of choosing among threats isn't read yet.
  - "Known infected" means every living infected.

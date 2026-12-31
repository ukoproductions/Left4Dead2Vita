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

**[Bin]** A bot decides ten times a second (`nb_update_frequency` 0.1 s). In between, only its head and legs go
on, and its buttons stay as they were.

**[Bin]** What the main behaviour looks at, in this order: the first saferoom (section 10), the end saferoom, a
platform it stands on (section 16); then, while free to help, friends in trouble (every time), the calmer check
(every 1 to 2 s, section 8) and the door behind it. The calmer check has a fifth part we have not read.

## 2. Legs (phase 1, v0.48)

### StayClose (the bottom behaviour)

**Contains:** Wait. A Wait with no duration lasts 10 s **[Bin]**. On an all-bot team
(`allow_all_bot_survivor_team`) it contains MoveOn instead. So with a human on the team, a bot
stands still until one of the checks below sets it off. Since 1.1.0 a team of nothing but bots, which only the modes with
two teams have, goes on by itself like that, without the 10 s.

**Each tick, in this order [Bin]:**
1. Its bot is incapacitated or pinned: do nothing.
2. The end saferoom is near: **change to MoveOn.** "Near" means this bot, or any living human,
   is within 1500 flow of the largest nav area of the end saferoom.
3. A pipe bomb is near: **suspend for Retreat.** **[Ours]** not used yet; bots don't throw.
4. The rescue vehicle is coming or here: move to meet it, then enter it (section 16, 0.66.3).
5. The team leader is on a platform, a lift or a train, and this bot is not: approach it (section 16).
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
   the last 0.5 s, standing on the ground and not on a ladder (0x103be740). It speaks
   `SurvivorBotHasRegroupedWithTeam` and finishes ("Near our team again"). It is the same
   distance that sent it off, with no margin: at the edge of the range a bot goes to and fro.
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
- the threat is more than 1.5 × its danger range away;
- the threat is out of sight (speaks `SurvivorBotRetreatedOutOfSight`). [Bin] 0x103bda30, 0.66.1: each retreat has a timer
  of its own for this, which starts with it and starts again whenever the threat is seen.

A more dangerous threat replaces the one it is retreating from.

**[Bin]** Where it goes (0.65.0, game/retreat.*): a search over the nav areas, starting from its own.
- Only areas whose middle is within the danger range of the bot count, and none past the threat.
- Each step costs its length, 10 times its rise or fall, and a danger that grows from 0 at 500
  units from the threat to 1000 at the threat itself.
- The goal is the area farthest from the threat. With nowhere to go it backs straight off.
- The way is found again when it runs out, or when the threat has moved more than 50 units.
- "Out of sight" means for 1 s. "Gone" includes no longer being known.

### Wait

It finishes when its duration has elapsed.

### MoveOn

1. **Regroup:** the closest human is farther than `sb_separation_danger_max_range` (600),
   or no teammate has been in sight for 3 s: **suspend for Regroup**.
2. **Cover:** a friend is in combat and this bot is not: **suspend for CoverFriendInCombat**.
3. **Pace:** with `sb_allow_leading` 0, a bot ahead of the humans in flow stops for a random
   1 to 2 s ("Pace == STOP"). **[Bin]** (0x103be070, 0.66.3) Not near the end saferoom, in versus-like modes or
   on an all-bot team. Until 0.66.2 ours paused there too, so the player had to go into the room first.
4. **Otherwise:** walk to the end saferoom.

"Near" the end saferoom: the bot or any living friend is within 1500 flow of the room's largest area. A map
without one never counts as near.

### Danger ranges by threat class [Bin]

| Threat | Danger range |
|---|---|
| Common | 125, only when 5 or more commons are in sight within 500 |
| Smoker, Hunter, Spitter, Jockey, Charger | 125 |
| Boomer | 500, or `z_exploding_outer_radius` × 1.1 |
| Witch | 300 |
| Tank | 450 |
| Pipe bomb | 425 |

A common makes a bot back off within 125 also while the bot reloads. A special that is reeling
from a shove has no danger range. A Boomer has 500 only while its vomit is ready and it is not
reeling. Which threats are dangerous right now: section 5.

### In combat [Bin] (0.65.0)

A survivor, human or bot, is in combat when:
- a Jockey rides it; or
- it fired within 3 s, and had an enemy in view within 6 s; or
- an infected hurt it within 3 s.

A stricter form of the test uses 1.5, 3 and 1.5 s. "An enemy in view" is checked every 0.1 s: a
visible infected within 2000 units, at a cosine over 0.7 to the view.

### Also [Bin]

- `sb_reachability_cache_lifetime` (3 s): a "can I walk there" answer is kept this long.
- `sb_enforce_proximity_range` (1500) and `_lookat_timeout` (10 s): a bot this far away and
  out of the human's sight for this long is brought back. This was already in v0.45.

## BattleStations and CoverOrphan (0.49)

- [Bin] MoveOn checks every 3 to 5 s whether the bot stands in a FINALE (0x40) or BATTLEFIELD (0x100) area. If so, it suspends for BattleStations, which says SurvivorBotMovingToBattleStation (Where FINALE or BATTLEFIELD).
- [Bin] The station is chosen again every 0.5 to 2 s, but only after the human has held one spot for sb_battlestation_human_hold_time (4 s). It is dropped when the human is past sb_battlestation_give_up_range_from_human (1500). New stations are looked for within sb_max_battlestation_range_from_human (750), and none may be taken by another bot.
- [Bin] With no station, or no path to one, the bot gives up and MoveOn waits 5 to 10 s before checking again.
- [Ours] The battle is over when neither the bot nor the human is in the arena. The game uses finale and director states for this, which we have not built yet. A Tank interrupting it is still to come, with the Tank itself.
- [Bin] A teammate cut off for sb_min_orphan_time_to_cover (1 s) is covered by the closest bot, with its character number breaking ties. That bot ends the cover when the orphan is gone, dead, reunited (seen within sb_neighbor_range), no longer cut off, or unreachable. [Ours] "Cut off" means no other living survivor within sb_neighbor_range.

## 3. What a bot knows (0.65.0)

Code: app/survivor_minds.cpp, `notice` and `hear`. **[Bin]** A bot keeps a list of the infected it
knows about, with where each was last. An infected gets on it by:
- **sight:** within 90 degrees (45 to each side) and 1500 units (`survivor_vision_range`), or 750
  from a nav area marked OBSCURED (0x1000). It is recognised 0.2 to 0.3 s after it comes into view.
  An infected in an OBSCURED or unlit area is not seen beyond 400;
- **hearing:** every sound an infected makes is noticed for certain within 500 units, never past
  1500, and with a chance falling evenly between. It counts 0.3 to 1 s later;
- **hurting the bot:** at once;
- **holding a teammate:** at once.

It leaves the list when it dies, or after 30 s without being seen.

**[Ours]** Each bot looks over the infected five times a second, at no more than 10 lines of sight
a time: the one it fights and the specials first, then the angry, then the calm. Unlit areas are not
known (our nav files leave the light out).

## 4. Fit to act, fit to help

**[Bin]**
- **Able to act:** not down, not held, not using something.
- **Free to help:** able to act; the most dangerous known infected is not dangerous right now; and
  not hurt within 1 s, unless it is the designated rescuer.
- **The designated rescuer:** when a survivor goes down or is taken, the nearest free bot within
  1800 units is the rescuer for 20 s. For a bot in trouble nobody is named while a human is in trouble.

## 5. Judging the infected

Code: game/survivor_brain.*. All **[Bin]**.

### Dangerous right now, to one survivor

| Infected | When |
|---|---|
| Common | within 100 (36 with a Tank about, or for the rescuer), raging, facing the survivor (cosine 0.5), and seen |
| Smoker | holding this survivor; or seen within `tongue_range` x 1.25 while its tongue is ready, else 300 |
| Boomer | seen within twice `z_vomit_range` while it can vomit, else `z_exploding_outer_radius` x 1.2 |
| Hunter | holding this survivor; about to pounce and facing it (0.8); or seen within 300 |
| Spitter | seen within `z_spit_range` |
| Jockey | riding this survivor; or seen within `z_jockey_leap_range` |
| Charger | holding this survivor; or seen within 300 |
| Witch | never while calm; always once enraged; in between when she faces the survivor (0.7071) |
| Tank | within 300; with a rock in hand when seen; out to 750 when it faces the survivor (0.7) |

A special holding someone else is not dangerous to this survivor.

### Worth a shot, for one survivor's sake

- A Tank always; any other special or a Witch within 1500.
- A common clawing (within 48) at a helpless survivor while a Tank is about, or for the rescuer.
- A common after someone, when seen, within 1500.
- A calm common when seen within 300; out to 600 only with 3 or more other known infected within
  250 of it.

A bot fires only at what is worth a shot for itself or for any teammate.

### The more dangerous of two

1. The one dangerous right now.
2. If neither is: a Tank before anything else, then the one worth a shot.
3. The nearer one.

## 6. Fighting

**[Bin]** unless marked.
- **On a ladder:** nothing, but it jumps off when hurt within 1 s.
- **Covered in bile:** for `sb_vomit_blind_time` (5 s) it has no target. It shoves every 0.5 to 1 s and
  looks about.
- **Target:** of the known infected with a clear line within `sb_close_threat_range` (200), the one
  nearest its aim across the ground; else the most dangerous with a clear line.
- **Gun:** the primary while it has ammo. A shotgun gives way to the pistol for something past 750,
  until it is within 500. A sniper rifle gives way for something within 300, until it is past 500.
  Neither gives way against a Tank or a Witch.
- **Aim:** at 0.6 of a standing common's height (0.5 sitting, 0.25 lying), 0.25 of a Witch, Hunter or
  Jockey (0.85 when it holds someone), 0.85 of the rest. The look lasts 3 s, and is "important" when
  the target is dangerous right now, else "interesting".
- **Fire** needs, in this order:
  1. The bot is not lifting anyone. A calm Witch is not the target, and none is within 96.
  2. Within 150 and in view: nothing more about the aim. Farther: the head is on the target and has
     been steady for 0.3 s up to 500 units, rising to 1 s at 3000, and the aim passes through the
     target's width.
  3. No car with an alarm ahead within 825 (cosine 0.8; 0.5 for a shotgun).
  4. No Boomer in the way that would burst within `z_exploding_outer_radius` x 1.1 of a survivor.
  5. A clear line. When that is missing it sidesteps 25 units, but for a common only while a
     teammate is down. **[Ours]** the sidestep is not done.

  Teammates in the line do not stop it (`sb_allow_shoot_through_survivors` 1).
- **Trigger:** submachine guns, rifles and the chainsaw are held down for 0.1 to 0.15 s per decision. Any other
  gun is pressed and let go by turns, at most one shot in 0.2 s.
- **Reload:** an empty gun by itself; a shotgun once it has not fired for 1 s; any gun while free to help and
  not fired for 5 s.
- **Shove:** the target in view and within 50 of its hull, standing. A common when the shove timer
  (1 to 2 s) is up or the bot reloads; a Boomer that is not vomiting; a Smoker or Spitter always; a
  Hunter always, but one on a survivor with a 25 % chance; a Jockey with 25 %; never a Charger, Tank
  or Witch. The look at it is "critical" for 0.5 s. Shoving with more than 3 in view while being
  hurt it calls `SurvivorBotHelpOverwhelmed`.
- **Melee weapons and chainsaws** (1.0.6; 0x103b5ac0, 0x103b5ebb): drawn for what is near, in the modes that give them to bots. A bot swings
  at what is within its reach, and with `sb_melee_approach_victim` goes up to it.
- **A Boomer within 160** that is not vomiting or reeling is ambushed: the bot walks up and shoves it.

## 7. The head

**[SDK]** NextBotPlayerBody, with **[Bin]** numbers. A look has a priority and a duration.
- A lesser look is refused while one lasts. An equal one is refused until the head has been steady
  for 0.3 s (`nb_head_aim_settle_duration`).
- The head turns at up to 1000 degrees a second in combat and 350 out of it, eased in over 0.25 s,
  and out as it comes within cosine 0.7 of the point. A moving target is led by 0.15 s.
- Steady means turning slower than 100 degrees a second (`nb_head_aim_steady_max_rate`).
- **Idle looks:** every 3 to 5 s, a third of the time at a random teammate in sight, else at a point
  300 units off: ahead plus 0.5 to 2 times to one side, and up or down by at most 0.5. A blocked one
  is skipped.
- **While walking** it looks along its path at the lowest priority.
- **A human looking at a bot** for `sb_min_attention_notice_time` (0.5 s) is looked back at for 1 s, and
  answered (`SurvivorBotNoteHumanAttention`, or `...NeedHelp` when the bot is down). The human is on their
  feet, within 500, sees it within cosine 0.98 with nothing between. Not in combat, nor within 3 s of a
  teammate's shot.

Not done: "Clearing an area" (looking at places infected may come from) needs tables of which nav
areas see which, and our nav files do not have them.

## 8. Helping

### Friends in immediate trouble, checked at every update while free to help **[Bin]**

In this order. A held friend waits `sb_friend_immobilized_reaction_time_*` first (2 s on Easy and
Normal, 1 s on Advanced, 0.5 s on Expert and in versus; the rescuer at most 1 s). Each needs a way there.
1. Without a Tank: a downed friend with a Witch on it. Shoot her.
2. A pounced friend. Shove the Hunter off.
3. A friend on a tongue. Shove it free, or lift it if it hangs from a ledge.
4. A friend pummelled by a Charger, at once. Shoot the Charger.
5. A friend ridden by a Jockey, at once. Shove the Jockey off.
6. Without a Tank: a downed human. Lift.
7. A downed bot within 150, or not hurt for 1.5 s. Lift.

### The calmer check, every 1 to 2 s **[Bin]**

Healing (below), then a downed friend no one lifts who has not been hurt for 1.5 s (the rescuer goes to
a human anyway), then survivors waiting in a rescue closet, then things lying about.
Since 1.0.6 a bot goes to whoever waits in a closet and opens its door ([Bin] 0x1039bb09).

### Getting there **[Bin]**

Every rescue starts with a walk to the friend.
- Close enough is 50 units, or 24 for a downed friend 12 or more below.
- It ends when the friend dies or cannot be reached, or when the bot is hurt below 50 health.
- Within 300 with a clear line it looks at the most dangerous infected; if it fired within the last
  second and is not the rescuer it stands and shoots. Once nothing is dangerous to either of them
  and the friend has not been hurt for 1.5 s it starts to help.
- At a friend on a tongue it shoves every 1 to 2 s. At a bot hurt within 1.5 s it keeps fighting first.
- The rescuer stands to shoot a Smoker that is more than 60 above or below and within 600.
- It walks, not runs, the last 150 to a friend it will lift.
- A friend hanging from an edge counts as down. The bot goes to the nav area at that edge, to its point nearest
  the friend, within 100 units.
- What stands in its way it opens or shoves: docs/SPEC_breakables.md, section 5.

Using anything (a friend, an item, a door): within 75 units of its eye or feet it looks there
("mandatory", 1 s), and acts once its view is within cosine 0.7. Lifting reaches 125
(`sb_revive_friend_distance`).

- **Lifting** ends when the friend dies or is taken, or someone else lifts it. Hurt before the half of
  it, the bot lets go, unless it lifts a human with less than 50 left.
- **Shooting what is on a friend** goes on for 8 s at most, without waiting for a steady aim.

### Healing, in this order **[Bin]**

- Temporary health counts at `sb_temp_health_consider_factor` (0.5) for "health" here.
- "Safe": no Tank alive, the bot not in combat, and not within 1500 along the map of the end saferoom.
1. A friend not in combat, below 50 and below the bot's own health + `sb_toughness_buffer` (15),
   within 1000:
   - below 30, safe, with a kit, and no other kit carrier nearer: heal the friend;
   - otherwise, with pills or adrenaline and the friend without: give them.
2. Below 30, safe, within 400 of the closest human, with a kit: heal itself.
3. Real and temporary health together below 50: take pills, or adrenaline unless hurt within 2 s.

A heal of a friend ends when the friend is down, held, covered in bile, hurt within 3 s, above 70, or
healed by someone else. The bot stands within 0.8 of `player_use_radius`. Hurt before the half of it, it
stops. A heal of itself ends when it is hurt.

### Things lying about **[Bin]**

Every 0.5 to 1 s, the nearest wanted thing within 420 units.
- **Outside a saferoom,** only when: not hurt for 2 s; nobody is within 1500 along the map of the end
  saferoom; no teammate is down or held; no Tank is alive. The thing lies at most 250 ahead of the bot
  along the map, 750 behind it, and `sb_max_scavenge_separation` (750) from the closest human.
- **In a saferoom,** only what lies in a saferoom, and no kits in the end one.
- **Wanted:**
  - an ammo pile while the reserve is at most 0.8 of its most;
  - a kit without a kit; pills or adrenaline without either;
  - a second pistol; a Magnum for Nick, Rochelle, Bill and Louis only;
  - any gun without one, or with one out of ammo; a second tier gun over a first tier one; within the
    second tier each has a favourite: shotguns for Coach and Francis, sniper rifles for Ellis and
    Zoey, rifles for the others;
  - melee weapons only as many as `sb_max_team_melee_weapons` says (0 but in Flu Season, or where the mode starts with them);
  - no throwables, defibrillators or upgrade packs.
- It gives up when a teammate goes down, a Tank comes or it is hurt, except for ammo below 40 %.

**[Ours]** "out of ammo" is our reading of a flag. A kit is left to a human without one; the game has an
item manager that says who gets it.

## 9. Fire and spit **[Bin]**

A bot that burns or stands in spit goes to the nearest nav area that does not hurt, within 1000 units of
walking, chosen again every second. With none it backs out. There it waits 3 s after fire, 6 s after spit.
Then it goes on with what it did.

## 10. Saferooms and doors **[Bin]**

### Before anyone has left the first one

For the first 2 to 4 s they do nothing. Then they walk about in it, walking, not running. (0x103ab5d0,
0x103b3760.) While this lasts their ordinary leg behaviours are set aside: nobody regroups, whatever the
distance (0.67.0; before that ours ran both, and called back or moved a bot that had strolled 300 units away).
- With the nearest teammate, human or bot, within 50 and in view (cosine 0.5) a bot stands, and waits 1 to 3 s
  more.
- Otherwise every 3 to 20 s it picks a neighbouring nav area of the saferoom at random, without a door
  and at about the same height, looks at a random point in it, and walks there. Within 20 units of it, it
  stands. Stuck on the way, it is put on by the rule of section 12.
- Touching a door makes it drop where it was going and wait 1 to 3 s. While a human plays it does not open it.
- It helps, heals and takes things as usual, at every decision. Below 75 health with a kit, and not on Expert,
  it heals itself. The room's kits it leaves alone until every human has one and is at 75 or more.
- It ends when it is outside, or anyone has left (`SurvivorBotLeavingCheckpoint`).

### In the end saferoom

- Within 150 of the open door it walks to a random point of the room's nav area farthest from the door.
  Otherwise it stands.
- **It does not shut the door on a standing human.** Every 2 s (`sb_close_checkpoint_door_interval`) the
  nearest bot to the open door shuts it only when no human is on their feet (each dead or down), every
  living survivor is inside, and the bot is not lifting anyone.
- On arriving it says `SurvivorBotReachedCheckpoint`, and on its way to shut the door
  `SurvivorBotMovingToCloseCheckpointDoor`. It takes no kits there.
- It goes out again while a human is outside and a Tank is alive, or someone is held or covered in bile.

### Doors behind the team

A bot remembers a door it walked through, and shuts it 0.5 to 0.7 s after the whole team is past it. Not
in combat, and not with the closest human farther than 750. Within 100 of it and facing it (cosine 0.7)
it uses it; it gives up after 5 s.

### Only without a living human

Bots press lift buttons, press other buttons (`sb_use_button_range` 1000) and start finales only when all
of their living friends are bots. Since 1.1.0 a round can have a survivor team of nothing but bots, and they
press buttons there: docs/SPEC_modes.md, section 11.

## 11. How a survivor stands and turns (0.65.0) **[Bin]**

For the player seen from outside, the bots and the other players. Code: `app/survivor_bots.cpp`,
`game/items.cpp` (the tables by weapon).

### Which activity

- Slower than 0.5 units/s: idle. Else walking while the walk button is held, and running otherwise. Ducked: the
  crouched versions.
- In the air: the jump, for at most 1 s. Coming down after more than 0.2 s in the air: the landing.
- On a ladder: climbing up while it rises or hangs still, down while it goes down, at a rate of its vertical
  speed × 0.01.
- **Injured** below 40 health (real and temporary) or in fumes; **calm** below; plain otherwise. Each has its own
  clips by weapon.
- **Calm** means all of: on their feet, not on the last life, not in fumes, the director's intensity below 0.25,
  5 s since shooting, being hurt or having an enemy in view, 2 s since changing weapons. A flashlight that is
  on ends it, for 4 s more.
- **Fidgets** every 10 to 20 s while idle or walking, when nothing was fired for 4 s.

### The legs

Blended by direction and speed. With `a` the angle between the feet and the movement, and `r` the speed over the
top speed of the gait (85 walking, 75 crouching, else the running speed), at least 0.01 and at most 1:
`move_x` = cos a × r, `move_y` = sin a × r. Nothing below 0.5 units/s.

### The feet

They follow the movement or the eye, with a speed of their own:
- moving faster than 0.9 of the top speed: along the movement, turned round when that is more than 100 degrees
  from the eye;
- on a ladder, held, hanging, swinging a melee weapon, at a mounted gun, or with the eye still for 2 s: along
  the eye;
- never more than 90 degrees from the eye, except when down.

A turn takes min(s × 180 × k, 100 × k) degrees a second, where s falls from 1 to 0.01 over the last 45 degrees, and
k is 5 on a ladder or held, 2 while moving, else 1.

### Body and head

- Up and down: both follow the eye at 12 a second.
- Sideways: the difference between eye and feet, folded at 90 degrees. The body takes it at 10 a second moving
  and 6 standing still, the head at 20.

**Not done:** the end of a ladder has a clip of its own; zooming, and a flag of the director's, also end the
calm.

## 12. Finding a way and walking it (0.66.3)

Code: `game/bot_path.*` (the way and the walker), `game/bot_feet.*` (when a way is worked out anew),
`navmesh.cpp` `search`. **[SDK]** is Valve's public NextBot code (Path, PathFollower, ChasePath,
PlayerLocomotion, the stuck monitor of ILocomotion); **[Bin]** is what server.dll does otherwise.

### Its measures **[Bin]**

32 wide, 71 standing, 36 crouched; steps 18, jumps 57, drops 200 at most. It runs at 230 (the survivors' own
speed rules still apply) and walks at 85.

### What a way costs **[Bin]** (0x1038e000)

- **Never:** up more than 75, down more than 200, areas marked for clips or blocked for the team.
- **Up:** 100 times the length above 57 units, twice above 18. Ladders count twice their length.
- **Down** more than 18: times 1 + (drop - 18) / 82.
- **Dearer places,** the largest one counts: where fire or acid lies 100; water deeper than 18 units 10 to 20,
  deeper than 57 100; no living human in sight of it 10; places darker than 0.4 up to 3. To it comes up to 20
  more, different for each bot and area, so that they do not all take the same way.
- The search is A* over the areas, their links, ladders and lifts. With no way there, the bot goes as near as
  it can.

### The points it walks to **[SDK]** (ComputePathDetails, [Bin] 0x104b3250)

- Through the part two areas share, as straight as it goes, half a body away from the ends.
- Up more than a step: a climb. Down more than a step: a point beyond the edge, one body out. A step too wide
  to walk: a gap to jump.
- A way holds 256 points; a longer one is worked out again on the way.

### Following it **[Bin]** (0x104b9180), ten times a second; its keys stay pressed in between

- It walks from one point to the next.
- **Only five behaviours look ahead** (0.67.0): Retreat, MoveOn, Regroup, CoverOrphan and CoverFriendInCombat set
  200 units (`sb_path_lookahead_range`; 0x103bd150, 0x103bdf30, 0x103be6a0, 0x103be9c0, 0x103bef00). A way has none by
  itself (-1, 0x104b6310), and no infected sets one. Who looks ahead leaves out up to three points at a time, ten
  times a second (0x104b65c0): each nearer than that, not a sharp turn from the way it is going, 1.25 times that
  in all, with nothing in between and a floor all the way. (In the game only one bot does so in any one frame;
  ours need not take turns.)
- It presses the four movement keys as a player does, so it goes in one of eight directions from where it looks.
- **Round corners:** two feelers, one on each side, reach 50 units ahead. It turns away from the one that meets
  something nearer. When both meet it at the same distance, it does nothing (and is stuck a little later). On the
  way to the last point it has no feelers. A point counts as reached once it is past it, even with a wall in
  between, so a bot carried past a doorway can end up pushing at the wall beside it, in the game too.
- **Over things:** when something no higher than 57 is in the way and there is room on top, it jumps up. Onto
  things that move or can be broken it climbs at any time.
- **Ladders:** it lines up within 50 units, climbs to the end and steps off toward the next area.
- **Things in the way:** a closed door it can open, and what a blow breaks, do not count when it judges a way.
  Something it can break right before its eyes it looks at and shoves.
- **Fire:** when the next area burns, its own does not and it was burnt within 10 s, it waits 2 to 3 s.

### When a way is worked out anew **[Bin]**

- To somebody (0x103ba280): when they are farther from the way's end than a third of their distance from the
  bot, at most twice a second. With no way there it waits 0.005 s for each unit of the distance.
- To a place (0x103ba930): when the way has ended, or after a time the behaviour gives, unless the point it walks
  to is in the area it stands in.

### Stuck **[SDK]** (StuckMonitor, [Bin] 0x104af7f0) and what follows **[Bin]** (0x1038cdb0)

- Stuck: it wants to walk and stays within 100 units for longer than 100 units take at a tenth of its speed
  (4.3 s when it runs). It is told so again every second while that lasts.
- What it does then depends on the behaviour. Going to help, to fetch or to a place for the team: it is put on
  farther. Healing, using or collecting something: it gives up. Staying close, retreating and waiting: nothing.
- Put on farther: to the first of the next three points of its way that is more than 50 units off and has room;
  with none, behind a teammate whose own place has room (any order). Not within 1 s of being hurt, and not in
  survival or during the escape.

### [Ours]

- A bot "too far away and out of sight" is brought back as before (section 2, `sb_enforce_proximity_range`).
- The pace rule (0x1038ee30: when a bot walks instead of running) is not done. Bots run, unless a behaviour asks
  for a walk.

## 13. What bots say **[Data]**

Only these of their own calls have recorded lines: `NoteHumanAttention` (and `NeedHelp`), `YouAreWelcome`,
`YesReady`, `ReassureNearby`, `ReassureComing`, `MovingToReviveFriend`, `TakeThisItem*`, `ThanksRevive`,
`ThanksForGift`, `ReunitedWithOrphanedFriend`, `Rescued`, `HurrahManyKills` (and `Also`), `HelpOverwhelmed`,
`AwardHurrah`, `WasShoved`, `WarnIncoming`, `YesFlashlightOff`, `MovingToBattleStation`,
`AttractPlayerForThrow`, `PickupLaserSightsSpotted*`. The rest are silent in the game too.

## 14. Not done

- Mounted guns, looking into the places infected may come from, stepping aside for a clear
  shot, throwing, flashlights.
- Backing away from a ladder with infected on it (`EscapeLadderAmbush`).
- Being shoved by a human (`SurvivorBotWasShoved`, 1 to 2 s later) and answering a human's calls.
- The pace rule (section 12), and the finales of type "None" that also count as "vehicle coming".

## 15. The team, as each bot sees it **[Bin]** (0x103a6100, 0.66.3)

- **The leader:** whoever is farthest along the way, by flow plus character number: the leading human if they
  are at least as far as the leading bot, else that bot. With one kind only, that one.
- **Cut off** (0x1034da40): every 0.5 s each survivor looks for friends in sight within `sb_neighbor_range`
  (300). One who has seen nobody for `sb_min_orphan_time_to_cover` (1 s) is an orphan.
- **Who goes to them** (0x103a7060): every 1 to 2 s, the friend whose way there plus character number is the
  shortest.

## 16. Platforms, the end and the rescue (0.66.3) **[Bin]**

**A platform** is a lift or a train a survivor stands on (0x102fc0b0): `func_elevator`, `func_tracktrain`,
`func_tanktrain`. Until 0.66.2 ours were lifts only, so nobody followed the player onto c3m1's ferry.

- **Going there** (0x103bf440): the leader stands on one and this bot does not. It walks to the leader, and is
  done when it stands on the same platform, the leader has left it, or there is no leader.
- **On it** (0x103abf70): while the platform moves the bot stands still, but helps friends in trouble. It goes
  on when it has left the platform or it has stopped.
- **The button** (0x103b7990): a bot presses it only when all living friends are bots.
- **The rescue vehicle is coming** (0x103bad80, 0x103bc6c0): the finale is at its escape stage and the vehicle
  has not come. The bot goes to a waiting place: the first area outside the rescue area within 2000 units.
- **It is here** (0x103bc0c0): the bot goes to the rescue area's middle, then along the areas' escape steps. It
  goes when no human has to be waited for: a human is there already (or within 480 units), or only bots are left.
- **Hurry** (0x1039e370): during the escape, a Tank fight, a panic event, near the end room, or on the way to a
  friend in trouble.

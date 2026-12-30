# Sound: the mixer, the music, the infected's voices

Facts read from the game's engine.dll, client.dll and server.dll ([Bin], addresses in brackets) and its files
([Data]). Written down for a clean-room version; no code of the game is quoted. Runtime:

| What | Where |
|---|---|
| mixing, streaming, distance | `source/game/sound.*`, `source/platform/audio.*` |
| groups, layers, solo | `source/game/soundmix.*` ([Data] `scripts/soundmixers.txt`) |
| the music's rules | `source/game/music.*` (tests: `tests/host/music_test.cpp`), `music_out.h` (through the mixer) |
| what the music looks at | `source/app/game_music.*`, the cues in `source/app/main.cpp` |
| the commons' words | `source/game/infected_voice.h` (tests: `tests/host/infected_test.cpp`) |
| footsteps | `source/game/footsteps.*` |
| soundscapes | `source/game/soundscape.*` |

## 1. Files

`sndconv` writes, all under `sound/`:

| File | What | Size |
|---|---|---|
| `sounds.vsnd` | weapons, props, ambience, the survivors' voices | 3.1 GB |
| `sounds2.vsnd` | the special infected, the Witch, the Tank, the music | 785 MB |
| `footsteps.vsnd` | the footsteps | |
| `extra.vsnd` | v0.66.0: what the first two lack (the pilot, the boatman, the soldiers, the jukeboxes' songs) | 188 MB |
| `music.txt` | v0.66.0: how the pieces of music follow each other (section 3) | 34 KB |
| `atmosphere.vsnd` | v0.66.0, optional: the 34 quiet pieces between the fights | about 1 GB |
| `soundmixers.txt`, `soundscapes.txt` | as in the game | |

Without `music.txt` there is no music; without `atmosphere.vsnd` the quiet between the fights is silent.

## 2. The mixer (engine.dll)

- 64 voices. A new sound cuts off the one on its owner's channel, except on CHAN_STATIC and CHAN_AUTO.
- A sound's volume is its script's × its mix group's × its fall-off with the distance.
- **Groups.** [Data] `MixGroups` lists rules in order; a sound takes the volume of its first group which the
  active mixer (`Default_Mix`) sets. **Solo:** the survivors' voices have 0.35, the player's own 0.1, so that
  everything else plays at 65 % *at all times*; this is what keeps speech above the rest.
- **Layers** (`MixLayers`) move a group's volume towards their own value, by amount² / the sum of the amounts of
  the layers that set the group. Some are raised by a group that sounds (`LayerTriggers`), seven by the music
  (section 4).
- The level column makes a sound carry farther: a teammate's voice 1.35 (75 dB → 101 dB), one's own 1.7.
- **Distance:** compressed near full volume, 4 dB more lost per 1200 units, never under 0.001.

## 3. The music's tracks (client.dll)

[Data] A piece of music is a sound script with a `GameData` block; there are 397. A **track** plays one piece at
a time and has a queue.

| Key | Meaning |
|---|---|
| `MusicTrack` | the track it plays on (none: "main") |
| `MusicPriority` | LOW, MEDIUM, HIGH, CRITICAL: a piece takes the track over from one of its own priority or a lower |
| `MusicAutoQueue` | the piece queued behind it when it starts |
| `MusicMasterTags`, `MusicMasterDivTags` | its beats: seconds from its start, or that many evenly spread |
| `MusicTagTrack` | it starts on a beat of what that track plays |
| `MusicTagIndex`, `MusicTagDelay`, `MusicTagDelayMult` | which beat: a certain one, or so many (times the factor) after the next |
| `MusicDelayTime` | seconds before it starts, random in the range |
| `MusicBlockTrackList` | nothing starts on these tracks while it plays |
| `MusicDuckTrackList` | these are all but silent while it plays |
| `MusicStopTrackList` | these end when it starts |
| `MusicMaster PLAY_TO_END` | it is not cut off: it plays on beside the next |
| `MusicParameters` | also for a dead survivor; also once the game is over |
| `MusicFadeOut` | seconds; without it a stop cuts it off |

A queued piece is made ready ahead of time and let go on the mixer's own clock, so a horde's drums, played as
one 5.65 s piece after another, have no gaps ([Ours]: made ready as soon as it is queued; host test: a minute
of horde music in 39 pieces, 0.00 s without the drums).

## 4. What a survivor's music knows (server.dll, class Music)

Each player has one; it thinks every `music_dynamic_update_interval` 0.1 s. It keeps values between 0 and 1
that go up by what happens and come down on their own:

| Value | Up | Down over |
|---|---|---|
| damage taken | 0.1 a health point | 10 s |
| gunfire | 0.4 × the weapon's `MusicDynamicSpeed` ([Data] pistols 0.8, smgs 0.3, rifles 0.35, pump guns 2.5, automatic shotguns 1.5, sniper rifles 3.5) | 1 s |
| slow gunfire | 0.3 × the same | 3 s |
| damage dealt to commons and Witches | 0.02 a point | 4 s |
| commons in sight | how many are noticed / 2 | 8 s |
| action | 1 in a finale, when held, biled, with a Tank or an attacking Witch about; else 5 × (attackers within 2400) / 30, or gunfire | 10 s |
| threat | 1 with a special, Tank or Witch about; else the calm commons / 30 or 2 × the attackers / 30 | 6 s to fall |
| calm | 1 − action | 15 s to rise |
| ambient | (calm − 0.3) × 1.43 | 7 s |

An attacker is a common whose body is at its most aroused. Attackers within 600 units, and within 94, count by
how near they are ("close", "very close"; a thirtieth each at most, smoothed by 0.2 a think).

**What it does to the mix** (layers, only for one's own ears):

- `mobBeatingLayer`: being beaten makes everything else quieter, by up to 0.37 when both 5 × very close and
  the damage taken go from 0.5 to 1.
- `mobRulesLayer` and the piece `Event.Mobbed`: the same two (4 × very close) from 0.6 on, not while down.
- `zombatMusicLayer`, `zombatMusic2Layer`, `zombatMusic3Layer`: the horde's three tracks (section 5).
- `witchRageLayer`: 1 when the nearest Witch is 360 units of walking away, 0.01 at 1800.
- `adrenalineLayer`: 1 with adrenaline.
- The track "ambient" is as loud as the ambient value goes from 0.5 to 0.8, less the Witch's.

## 5. A horde (0x102b3717, 0x1034cdc0)

There is no "horde starts" event. The survivor looks for commons that are not calm: every 0.1 s until there are
enough, then every second. It is a horde when

- more than `director_music_dynamic_mob_size` 25 commons live ([Data] 8 in seven finales, by the script option
  `MusicDynamicMobSpawnSize`), and
- two of them within 2400 units are in areas this survivor's area sees, *ahead* of the survivor; and there is no
  Tank, no attacking Witch, and one is not down.

Ahead: the game hands the *direction* to the common to a test made for a *place*, so what counts is the way from
the eyes to that point near the map's origin (0x1034caa0). Ours does the same.

It starts three tracks at once: one of eleven drum intros on "zombat" (then one random loop after another),
the campaign's `Event.Zombat2_Intro_<map>` on "zombat2" and `Event.Zombat3_Intro_<map>` on "zombat3". All three
play all the time; only their loudness changes: the second is as loud as the player deals damage (twice the
value above), the third as the attackers are close (full at 0.42). The first game's survivors have their own
(`Event.ZombatIntro_L4D1`, ...).

It ends, over 2 s, when nobody has been in sight or shot at for long enough, when at most 8 attackers are left
of whom at most 3 see somebody (the options `...MobStopSize`, `...ScanStopSize`), or when the survivor goes down,
is dragged off, hangs, or a Tank or an attacking Witch comes.

## 6. Between the fights

- **Atmosphere** (0x102b3e61): `Event.SafeAtmosphere_<map>` when nothing threatens or the director rests,
  `Event.DangerAtmosphere_<map>` when something does; a change has to stand for 3 s, and the next piece comes 45
  or 55 s after the last. Both only outside the start room.
- **The choir** (`Event.ZombieChoir`): while the ambient value is above 0.2, from one of the calm commons within
  2400 units, every 1 to 3 times 16 beats at 90 a minute.
- **The special infected's notes** (`Event.<Kind>AlertClose`, `Alert`, `AlertFar` at up to 1200, 1800 and 2400
  units, played from where it is): every 5 to 7, 5 to 10 or 10 to 12 times 5 beats at 80 a minute, only while
  the ambient track can be heard, never two within 1.5 s. Not in versus.

## 7. Tanks and Witches

- `Event.Tank` when the first one comes, faded over 2 s when the last one is gone. Not in a finale (whose own
  pieces play), unless the map's script says so; none does.
- The Witch: `Event.WitchRage` (`Bride` for hers) from when one is there until none is, as loud as she is near
  by foot; `WitchAttack` while one attacks, `WitchBurning` when that one burns.
- By day she walks about. Then there is no theme; instead (0x10423e70) each one who is left alone is heard
  (`Event.WanderingWitch`) every 3 s with somebody 300 units away, growing with the *square* of the distance to
  20 s at 1414 units, never two within 0.25 to 1 s. Somebody who stands too close hears
  `Event.WanderingAngryWitch`, `2`, `3`, `4` as her patience falls below 1, 0.75, 0.5, 0.25, every 2.5 s.

## 8. What befalls a survivor

One's own piece, and for everybody else its "hit" from where that survivor is:

| | Own | The others |
|---|---|---|
| hanging, by the grip left: over 2/3, 1/3, less, the last 30 points | `LedgeHangTwoHands`, `OneHand`, `Fingers`, `AboutToFall` | the same + `Hit` |
| letting go | `LedgeHangFalling` | |
| down | `Down` | `DownHit` |
| the last 30 points of it | `BleedingOut` | `BleedingOutHit` |
| dead | `SurvivorDeath` (all else stops; `BleedingOutEnd` first if it was bleeding out) | `SurvivorDeathHit` |
| bile | `VomitInTheFace` | `BoomerHit` |
| the tongue, choking | `SmokerDrag`, `SmokerChoke` | `SmokerDragHit`, `SmokerChokeHit` |
| a Hunter, a Jockey | `HunterPounce`, `JockeyRide` | `HunterHit`, `JockeyHit` |
| carried, pounded by a Charger | `ChargerSmash`, `ChargerSlam` | `ChargerHit`, `ChargerSlamHit` |
| spit | `SpitterBurn` | |

All are `Event....`; the first game's survivors have `_L4D1` versions of being down, bleeding out and dying.

## 9. What everybody hears

| When | Piece |
|---|---|
| the round starts | [Data] worldspawn `startmusictype` 0: `MissionStart_<musicpostfix>`; else `CheckPointIntro_<...>`; survival: `MissionStart_Survival` |
| one steps out of the start room | that fades over 5 s; `LeavingSafety_<...>`, `StartAtmosphere_<...>` |
| a mob is asked for (0x1035a9b0), not in a finale | `MobSignal1_<...>`, or `MobSignal2_<...>` when it comes from behind |
| before a mega mob (0x1025cef0) | the sound `MegaMobIncoming` (no music), and the survivors say `PlayerWarnMegaMob` |
| more than 500000 square units of floor come into *this* survivor's sight with one step, once a minute (0x10335840) | `LargeAreaRevealed` |
| a finale's stage begins (0x1028a3b0) | what the finale's script names |
| the escape begins, or the rescue is there; once (0x103084b0) | `FinalBattle` |
| the chapter is over | `SafeRoom` |
| the escape is under way; the finale is won | `ScenarioWin`, until the statistics roll |
| the mission is lost | `ScenarioLose` |

The maps' own songs ([Data] 45 `ambient_music` entities: the jukeboxes, c2m5's concert in two channels, c2m2's
carousel, c14m1's introduction) are pieces of music on tracks of their own, started and stopped by the map.

**Together:** each Vita works out its own survivor's music from what it sees. The host sends what only it knows
(the rows above, what the director is at, and what holds, covers or burns each survivor).

## 10. The common infected's voices

One mouth each: a line that is not urgent waits until 1 to 2 s have passed since the last (0x104004c0); every
line cuts off the one before it. [Data] `scripts/game_sounds_infected_common.txt`.

| The infected | says | how often |
|---|---|---|
| stands, walks about | `Zombie.Wander` | every 4–6 s |
| lies or sits | `Zombie.Sleeping` | every 4–6 s |
| notices something | `Zombie.BecomeAlert`, then `Zombie.Alert` | at once, then every 2–4 s |
| attacks | `Zombie.BecomeEnraged`, then `Zombie.Rage`, or `Zombie.RageAtVictim` if it sees its victim or hits it | at once, then every 1–2 s |
| is one of the three nearest attackers | `Zombie.RageAtVictim`, because the music asks for it | whenever its mouth is free |
| is shoved | `Zombie.Shoved` and the blow, `Weapon.HitInfected` | at once |
| is hit | `Zombie.Shot` | every 0.5 s at most |
| runs on fire | `Zombie.IgniteScream` | every 1–3 s |
| dies | `Zombie.Die`; from a hit to the head `Zombie.HeadlessCough`; one that burned nothing | |

## 11. Names and voices found late (1.0.6)

- **A backslash is an ordinary character** in the game's text files: [SDK] KeyValues reads no escapes unless told to. Our parser swallowed
  it, so 63 of the soundscapes' waves that are written `ambient\...` (rain, storm, streams, birds, metal) were never found.
- **A `rndwave` block plays every value in it,** whatever the key is called ([SDK] CSoundscapeSystem). Eight gusts were lost to that.
- **Special infected's lines may exist per gender only:** `BoomerZombie.*` stands in the scripts as `...@male` and `...@female`, the plain
  name does not exist. A name is tried with its speaker's gender first, then plain.

## 12. Not done

- What starts `info_ambient_mob` (six maps, `Event.AmbientMob`) is not traced; it never plays.
- After death the game lets one hear the music of the survivor one watches; ours does not, though it has the camera since 1.0.5.
- The room effects (dsp), the occlusion of sounds behind walls (about −2.7 dB, engine 0x10010da0, not fully
  read), the special infected's own side of versus.
- The sound of a Blinded common; the Witch's burning cries.

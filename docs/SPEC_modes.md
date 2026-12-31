# The modes' own rules, and what goes on from chapter to chapter (1.0.6, 1.1.0)

Facts from the game's files (**[Data]** `scripts/gamemodes.txt`, `scripts/vscripts/`) and its DLLs (**[Bin]** server.dll, addresses in
brackets), written in our own words. **[Ours]** is our own choice. The code: `source/game/mutation.*`, `items.*`, `item_placement.*`,
`pill_change.*`, `handover.*`; since 1.1.0 `survival_goals.*`, `scavenge_round.*`, `versus_round.*`, `player_zombie.*`, `noise.*` and, in
`source/app/`, `round_play.*` and `play_infected.*`; the director's part is in `docs/SPEC_director.md`.

## 1. What a mode's script changes

The game asks for each option by its name where its rule takes hold. The first of the scripts' tables that has it counts: ChallengeScript,
LocalScript, MapScript, DirectorScript.

| Option | What it does | Where it is used, for example |
|---|---|---|
| `cm_BaseCommonAttackDamage` | A common's blow before the difficulty counts (0x1025e28c) | Lone Gunman |
| `cm_HeadshotOnly` | Only a hit to the head, fire and blasts hurt a common; no shove kills one (0x10404f6f, 0x104006d0) | Headshot! |
| `cm_InfiniteFuel` | A chainsaw burns no fuel (0x103cabec) | Chainsaw Massacre |
| `cm_AutoReviveFromSpecialIncap` | Who goes down in the hands of a special infected stands up at once (0x1032f499) | Last Man on Earth, Nightmare |
| `cm_AggressiveSpecials`, `cm_SpecialsRetreatToCover` | How the special infected wait (`docs/SPEC_infected_behaviour.md`, section 10) | Special Delivery |
| `cm_TempHealthOnly` | All health is temporary (0x10275be0); pills make former falls forgotten | Bleed Out, Healing Gnome |
| `cm_HealingGnome` | The gnome gives 1.5 health a second to who holds it (0x10275d60) | Healing Gnome |
| `cm_VIPTarget` | The infected go for whoever holds the gnome (0x10275cd0) | Last Gnome on Earth |
| `cm_FirstManOut` | The rescue leaves with the first one in it (0x1027ad80) | Room for One |
| `cm_AllowPillConversion` | Off: medicine stays what it is (section 3) | Bleed Out, Last Man on Earth, Nightmare, Death's Door |
| `cm_AllowSurvivorRescue` | Off: nobody waits in a closet (0x102759d0) | Iron Man, Death's Door |
| `cm_ShouldHurry` | The bots always hurry (0x1039e370) | Bleed Out, Chainsaw Massacre, Last Gnome on Earth, Death's Door |
| `cm_NoSurvivorBots` | No bots (0x1025d580) | Last Man on Earth, Lone Gunman |
| `TempHealthDecayRate`, `SurvivorMaxIncapacitatedCount` | Instead of the settings of the same kind (0x10266480, 0x10303aa3) | Bleed Out |
| `GasCansOnBacks` | Every survivor has a can where a first aid kit hangs otherwise (server 0x10311b70; client table 0x106e27e0) | Hard Rain's storm, Survival on c4m3 |
| `cm_TankRun`, `TankRunSpawnDelay`, `SpawnBehindSurvivorsDistance` | Only Tanks, from behind (section 9) | Tank Run |
| `SurvivalSetupTime` | Seconds until the round begins by itself | Versus Survival |
| `NoMobSpawns`, `ZombieTankHealth`, `ShouldAllowSpecialsWithTank` | The director's (`docs/SPEC_director.md`) | |

**With the gnome modes** a gnome lies near the team where the campaign starts. No chapter ends and no rescue leaves unless a survivor there has it in
the hands.

**What the scripts decide about things:** which weapons may lie about, what they become, what the bots leave, and what everybody starts with
(`AllowWeaponSpawn`, `ConvertWeaponSpawn`, `ShouldAvoidItem`, `GetDefaultItem`, `ConvertZombieClass`, `AllowFallenSurvivorItem`).

- **[Data] What survivors start with:** Four Swordsmen a katana; Chainsaw Massacre a chainsaw and a pistol; Gib Fest an M60 and a Magnum; Lone Gunman and
  Special Delivery a Magnum; Death's Door two pistols. Survival and Scavenge: two pistols, a kit and pills.
- **An empty M60** is thrown away (0x103e0640).
- **Gib Fest** has endless reserves (`sv_infinite_primary_ammo`), not an endless clip.
- **Iron Man** (`sv_permawipe`): a lost round ends the campaign (0x10270286).
- **Nightmare** has a fog of its own from 242 to 730 units.

**Named by the scripts but never read by the game:** `cm_DominatorLimit`, `MegaMobMinSize` and `MegaMobMaxSize`, `MobSpawnSizeMin` and
`MobSpawnSizeMax`, `TankHitDamageModifierCoop`, `FallenSurvivorSpawnChance`.

## 2. The last life

- Who has been down twice and gets up is on the last life (0x1031fd06): the next fall kills. The heart can be heard beating. It is kept
  into the next chapter.
- A first aid kit or a defibrillator ends it.
- Temporary health fades to 1, not to 0.

## 3. Medicine becomes what the team needs

**[Bin]** 0x10281559: every 5 seconds, in the modes based on co-op, not on Expert.

- **Needed is** a first aid kit for each living survivor below 50 health who has none, less one for each one above it who has one; and a defibrillator once
  somebody is on the last life and nobody has one.
- **The medicine of the map** is gone through in the order in which it lies on the way, up to 2000 units ahead of the survivor farthest along. What is 500
  behind that one is done with.
- **Pills or a shot of adrenaline** that a survivor sees from less than 1000 away stay what they are. Others become a kit, as long as one is needed, else a
  defibrillator.

## 4. From one chapter to the next

**[Bin]** CChangeLevel. Two maps share a landmark. What goes along stands to it in the new map as it stood in the old one.

- **Things** (0x10255a80): weapons put down, weapon spawns, ammunition, what is in a health cabinet, gas cans, propane and oxygen tanks and the gnome. If anything
  came along, the new map's own things in its first saferoom are taken away: the kits left at a chapter's end are the next one's kits.
- **Survivors** (0x102b6d30, 0x102b8f80): health, temporary health, how often they were down, and all they carry but what is in both hands.
- **Who was down** is helped up. **Who was dead** starts with 50 health and one pistol (0x10258870).
- **After a lost round** all of it is given out again: the team has what it came in with.
- **[Ours]** What lies in the saferoom and up to 150 units around it goes along (the game: all that can be seen from the landmark). Boxes of fireworks stay behind.
  Whoever would stand where there is no floor is put into the saferoom.

## 5. Rounds

**Two teams** play Versus, Scavenge, Versus Survival and what is based on them: one half each on the same map, then the next map or round.

- **[Bin]** 0x10268df0: how long the board stays: 15 s in Versus (10 after the finale), 10 in Scavenge, 15 on a tie, 5 when the match is over.
- **[Bin]** 0x10270210: after the first half the same map again with the sides changed. After the second: in Versus whoever leads plays the survivors first in the next chapter; in Scavenge whoever lost the round does; on a tie the
  sides change.
- **[Bin]** 0x1026d740: the game refuses a round in which nobody plays a survivor, unless a setting allows it. **[Ours]** Here the bots play it: one person can play the infected against four bots.
- **[Ours]** Four Vitas at most, so the teams are filled with bots.

## 6. Survival

- **Medals** at 4, 7 and 10 minutes (client 0x102d7530).
- **What the clock's panel shows** (0x102c5510, 0x102c5980): the next of the players' own best times, the team's, and the medals. In the last 5 s before one, each second flashes and sounds. Before the round it shows the best there is.
- **After the round** the board shows the time, the kills and each player's best; 15 s later the map begins again (server 0x1028eb00).
- **[Ours]** The best times are kept on the Vita (`besttimes.txt`), for each map.

## 7. Scavenge

- **45 s** to get ready, or until a survivor leaves the start. Then the map's scavenge script runs (0x102862d0).
- **The clock** starts at 90 s (or `ScavengeRoundInitialTime`). Each can poured gives 20 more (`ScavengeScoreBonusTime`).
- **At zero** the round goes on while somebody holds a can, and a second after that (overtime).
- **It ends at once** when no can is left, or when the second team has poured more than the first (0x10286c80).
- **The flight over the place** (`info_gamemode` `OnScavengeMatchStart`): once a match, in the first half of its first round, right after `OnGameplayStart` ([Bin] 0x10262c00, 0x10285820). It lasts 9 s of the 45 one has to get ready.
- **The map hears** `OnScavengeRoundStart`, `OnScavengeOvertimeStart`, `OnScavengeOvertimeCancel`, `OnScavengeTimerExpired` and `OnScavengeIntensityChanged`.
- **A single cluster of cans** (Scavenge mutations): the cans are grouped by how near they lie (0x10287320). One group is there at a time, drawn by lot from the nearer half (0x10287070). When it is poured the next one comes, and 15 s with it (0x102871a0).

## 8. Versus

- **Points** (client 0x102dddc0, 0x102dfae0): each survivor counts for a quarter of the chapter's points, times the best part of the way they came. In the saferoom each living survivor adds 25; each use of a defibrillator takes 25 away.
  The points of each chapter are in the missions files. On a tie the damage the infected did decides, for 25 points.
- **At 25, 50 and 75 %** of the way both teams are told.
- **The round begins** when a survivor leaves the start, or after 90 s (`versus_force_start_time`). **[Ours]** After 20 s when only bots play the survivors.
- **Specials:** four at most; one comes back after 20 s (0x10265750). The bots among them follow the director as in the campaign.
- **Tank and Witch** wait at the same place for both teams.
- **Things of the map for Versus only:**
  - `logic_versus_random`: drawn by lot in the first half, the same again in the second (0x10118860, 0x10118940).
  - `info_map_parameters_versus`: how many weapons and items there are, instead of the campaign's (0x102a97e0). 36 maps have it.
  - `func_playerinfected_clip`: walls for the infected that people play (0x1023cc40); 759 in 41 maps. **[Est]** The computer's infected walk through: their way-finding does not know them (0x102f5b10).
  - `func_block_charge`: no computer's Charger begins a charge across it (0x10431510, 0x10431160). A person's may.
  - `trigger_hurt_ghost`: the only thing that hurts a ghost (0x103335cc).

## 9. Playing the infected

- **Waiting:** 20 to 30 s after a death, less while few play the infected (0x10321150).
- **A ghost** is quick (450) and cannot be seen by the survivors, or hurt. It comes to life with the attack button where that is allowed: not in sight, not within 200, not in a saferoom, not before the survivors have left
  the start (0x10334f40).
- **USE** puts a ghost beside the next survivor who can be heard. When none can, 300 ahead of the first of them (0x10321b90).
- **Noise** (0x10314120): a step, a word, a shot, a hurt cry count 135. That holds for half a second and then falls by 40 a second. Who is held or down is never silent (0x10346d00).
- **What the infected see** (client 0x10257da0, 0x10257960): the survivors' outlines through walls, as strong as their noise, however far; green, yellow, orange or red by their health (0x102524d0), and beating while borrowed health runs
  out. Each other they see in blue.
- **Claws** reach 52, once a second (0.5 s after a miss). **[Est]** Their damage by class is not proven.
- **What each class can do** goes by the same code as the computer's: pounce, tongue, vomit, spit, ride, charge, and the Tank's rocks.
- **A Hunter's pounce** hurts more the farther he fell, up to 24 more (0x10333d90).
- **Off a wall** (0x10365620): a Hunter who meets a wall in the air can leap again within 0.5 s when he looks away from it (cosine to its normal at least 0.2).
- **The picture's colours** (client 0x102712d0): who plays the infected sees the world through `materials/correction/infected.raw`; a ghost has a table of its own.
- **Marks on the walls:** faces with `tools/climb_versus` and `tools/wrongway` are drawn for the infected only. The converter's "teams" step writes them.
- **Another player's ghost** has no look of its own in the client: the infected see the body in blue outline like any teammate.
- **The Tank** goes to one of the players: by lot, with more chances for who did more damage (0x1026c670). Who doesn't get at the survivors loses control of it (0x1034c720): then the next player has it, and after that the computer.
- **[Est]** Which class one becomes next: one that is not there yet, and not the same as before. No code was found that reads the limits of each class.
- **Tank Run:** everybody is a Tank, at once, about 2000 behind the survivors and out of their sight, 15 s after a death (0x1032134f, 0x10330100). **[Ours]** With nobody on that side the director's own Tanks come.

## 9b. The score table

Held with BACK (`resource/ui/scoreboard.res`; client 0x102d85b0 and what it calls): the campaign with the difficulty, or the mode's name; the chapters, five at a time, "Now Playing" under this one and "Rescue" under the last; the four
survivors; the infected players, who did most to the survivors first. In Versus and Scavenge the round's score stands where the chapters are. An infected player's score is the damage done to survivors in this chapter.

## 10. Not done

- Bots leading people (`cm_ShouldEscortHumanPlayers`, 0x1038d370). Only two sample scripts of the game's ask for it (`dash.nut`, `holdout.nut`), which `gamemodes.txt` and the menus do not list.
- Nightmare's sky: its fog has settings for the 3D sky (`fog_startskybox`, `fog_endskybox`), and the 3D sky is not drawn here.
- `resource/ui/deathinfected.res` names panels that the game never fills. It is a leftover, and not shown.
- A bots-only team does not fetch or pour gas cans in a finale that asks for them.

## 11. A team of nothing but bots, and the map's buttons

- **[Bin]** The game's bots press a button only when all of their living friends are bots (0x103b7990), within `sb_use_button_range` (1000). It refuses a round in which only bots play the survivors; ours allows one.
- **[Ours]** When: no survivor has come more than 60 further along the way for 8 s, there is no Tank, and nobody is down or held.
- **[Ours]** Which: the one nearest to the furthest place reached, as measured along the way, that a bot can walk to. The same one again after 45 s at the earliest.
- **[Ours]** Where the team waits until then: at the last place of the main route it can reach. Until this was so, the bots of c8m4 stood in a room 5000 units under the map's end, because that was nearest as the crow flies.
- **[SDK] `CBaseDoor::Use`, [Data]:** using a door does nothing unless the map lets it be opened by hand (`func_door` and `func_door_rotating`: spawnflag 256; `prop_door_rotating`: not 32768). 75 doors of the campaign are the map's alone, lifts' among
  them. Until 1.1.0 a bot that ran into one opened it: c8m4's shaft stood open and the lift's own trigger (damage 9999 under the car) killed who stood in it.

# The modes' own rules, and what goes on from chapter to chapter (1.0.6)

Facts from the game's files (**[Data]** `scripts/gamemodes.txt`, `scripts/vscripts/`) and its DLLs (**[Bin]** server.dll, addresses in
brackets), written in our own words. **[Ours]** is our own choice. The code: `source/game/mutation.*`, `items.*`, `item_placement.*`,
`pill_change.*`, `handover.*`; the director's part is in `docs/SPEC_director.md`.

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

## 5. Not done

- **Playing as the infected** and the team swap, in Versus and what is based on it.
- **Scavenge's round rules:** the score, the round's clock, the team swap.
- **Survival's** medals and best times, and `survival_round_restart_delay`.
- Nightmare's sky does not take the fog's colour. Cans on the survivors' backs (`GasCansOnBacks`) are not drawn.

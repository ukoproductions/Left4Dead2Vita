# Plan: a faithful, legal, moddable L4D2 port for PS Vita

Status: **direction approved by the user (2026-12-02)**. Each task still needs approval before
it starts. Decisions:
- Pipeline: **B, convert assets and keep the tree** (section 2).
- Maps: **read the user's own `.bsp`** and remove the decompiled-map submodule.
- Encrypted `.nuc` scripts: **decrypted locally for reading only** (user decision, 2026-12-08,
  replacing "not decrypted"). Nothing from them is shipped or copied: each script the campaigns
  use has a clean-room version in our own code (`source/game/director_scripts.cpp`), its values
  cited [Data].

The user's goals, in their words:
- "make reference of the exact mechanic the game is using for every step of development and
  make clean room equivalents of absolutely everything so its all as accurate and functional
  and faithful to the original game as possible while remaining legal"
- "users to be able to run their files through a program to convert whatever is necessary then
  drag and drop their files into the vita"
- "native mod support as well so all the original structures of the game that mods look for
  need to be intact"

## 1. The reference standard

Every rule in every spec names the game's own mechanism it reproduces: the class, function,
tuning variable or file format. It is tagged with how we know it:

| Tag | Source | Use |
|---|---|---|
| **[Data]** | The user's own install: `.bsp`, `.nav`, `.mdl`, `.vmt`, `scripts/*.txt`, `missions/*.txt`, ... | Read at conversion time or at run time. Never redistributed. |
| **[SDK]** | The public Source SDK 2013 (Valve's published code and file formats: BSP, MDL/VVD/VTX, VTF, VPK, NextBot, PathFollower, CGameMovement, studio animation). | Read to understand the mechanism. **Re-written in our own code, never copied** (its licence covers Source-engine mods, not a standalone port). |
| **[Bin]** | Facts read from the install's `server.dll` / `client.dll`: tuning defaults, class and action names, what is compared with what. | Recorded as numbers and rules in our words. Disassembly stays in a scratch folder, never in the repository. |
| **[Obs]** | Observed gameplay. | Only where nothing above says. |
| **[Ours]** | Our own choice. | **Technical debt**: each one is listed, and the goal is to replace it with one of the above. |

The infected spec had 23 [Ours] rules when this was written (avoidance, alert idle timing, field of view,
climb trigger, ...). Each gets checked against [Bin]/[SDK] and replaced, or kept with a reason
(for example the Vita's 32-agent limit).

### Legal lines (unchanged, made explicit)
- No Valve code, assets or decompiled content in the repository or in what we ship. The user
  supplies their own install; the converter runs on their PC.
- **Fixed in task 16b:** the maps were converted from `third_party/left4dead2_decompiled_maps`,
  third-party decompiled copies of Valve's maps. They now come from the user's own `.bsp`, and
  the submodule is removed (`docs/SPEC_maps.md`).
- Open-source dependencies only with the user's approval. Likely: Squirrel 3 (MIT; the
  scripting language L4D2's VScripts use), an MP3/WAV decoder (e.g. dr_libs, public domain).
- **Encrypted scripts (`.nuc`):** some of Valve's own VScripts and a few add-ons ship encrypted.
  Decided (2026-12-08): decrypted in the scratchpad to read what they do; clean-room versions in
  our code, nothing from them shipped.

## 2. Conversion and mod architecture

What the game itself does ([Data] `left4dead2/gameinfo.txt`, [SDK] filesystem):
- **Search paths**, highest priority first: `update`, `left4dead2_dlc3`, `left4dead2_dlc2`,
  `left4dead2_dlc1`, `left4dead2`, `hl2`. Each holds loose files plus `pak01_dir.vpk` archives.
- **Add-ons:**
  - `left4dead2/addons/*.vpk` and `addons/workshop/*.vpk` are mounted with their
    `addoninfo.txt`;
  - which ones are enabled is in `addonlist.txt`;
  - a file in an add-on overrides the same path in the base game.
- Mods find everything by path: `maps/<map>.bsp` + `.nav`, `missions/*.txt` (campaigns),
  `scripts/vscripts/*.nut`, `scripts/population.txt`, `scripts/weapon_*.txt`, `materials/`,
  `models/`, `sound/` + soundscripts, `particles/*.pcf`, `resource/*.res` (UI).
- The user's 168 workshop add-ons contain, by file count: textures/materials (≈4,200),
  sounds (≈2,150), VScripts (265), scripts `.txt` (132), models (≈200), UI `.res` (124),
  missions (7), particles (7).

Two ways to keep those structures intact on the Vita:

**A. Native formats on the Vita.** The Vita mounts the original VPKs and reads BSP, MDL, VTF,
etc. directly; add-ons are dropped in as `.vpk`.
- Pros: nothing to convert.
- Cons: every load parses PC formats on a 444 MHz CPU, and the base game is about 10 GB of VPKs
  to copy. Some formats still need work at load (lightmap atlases, model strips).

**B. Convert assets, keep the tree (recommended).** One PC program, run on the user's install
and on any add-on VPK or folder:
- Heavy binary assets become Vita-ready files at the **same virtual paths**: geometry, models,
  textures (VTF DXT is kept as is, since the Vita GPU reads DXT natively), sounds.
- Every text and script file is copied **byte for byte**: `scripts/`, `missions/`,
  `resource/`, soundscripts, `.nut`, `addoninfo.txt`.
- Output: one folder to drag to `ux0:data/l4d2vita/`:
  `game/<search path>/...` for the base game and `addons/<addon>/...` for each add-on.

  The runtime then implements the game's own filesystem rules over it:
  - search-path order;
  - add-on mounting and overriding;
  - `addonlist.txt`.

  It reads all text and script data natively.
- A script-only mod (VScripts, population, mission tweaks, weapon scripts) works by copying
  its files. A mod with new models, maps or textures needs one pass through the converter
  (drag the `.vpk` onto it).

## 3. Subsystems, each with the game's mechanism it reproduces

Order is a proposal; each line is one or more tasks, each needs approval as before.

1. **Filesystem** — [Data] gameinfo SearchPaths, VPK v1/v2, addoninfo/addonlist; [SDK]
   `IFileSystem` path-ID semantics. Converter: mirrored tree. Runtime: virtual FS with overrides.
2. **Maps from the user's `.bsp`** — [SDK] BSP v21 (L4D2), lumps:
   - geometry, displacements;
   - lightmaps (HDR/LDR);
   - static props (game lump `sprp`);
   - entities;
   - visibility (PVS), brush models, cubemaps.

   Replaces the decompiled VMFs. Whole maps, not regions, with PVS culling (the Vita cannot
   draw a whole map at once).
3. **Materials** — [SDK] VMT shaders used by L4D2 maps and models: LightmappedGeneric,
   WorldVertexTransition, VertexLitGeneric, UnlitGeneric, Water, Sprite; their parameters as the
   shaders read them.
4. **Player movement** — [SDK] `CGameMovement` (walk, air, step, ladders, crouch) with L4D2's
   values [Bin] (`survivor_speed`, `sv_gravity`, ...). Re-check our current `movement.cpp`.
5. **NextBot core** — [SDK] `INextBot`, `ILocomotion`, `IBody`, `IVision`, `PathFollower`,
   `NavArea`/A* (`NavAreaTravelDistance`, `ShortestPathCost`), with L4D2 values [Bin]:
   - `nb_acceleration` 500, `nb_friction_*`, `nb_gravity` 1000;
   - `nb_goal_look_ahead_range` 50, `nb_speed_look_ahead_range` 150;
   - `nb_allow_avoiding` / `nb_avoid` (the feeler avoidance that replaces our sidestep);
   - `nb_allow_climbing`, `nb_allow_gap_jumping`;
   - `nb_update_frequency` 0.1, `nb_update_framelimit` 15.
6. **Common infected actions** — [Bin] the action classes, with their transitions:
   - `InfectedBehavior`, `InfectedWander`, `InfectedAlert`;
   - `InfectedAttack` (`ChaseVictim`, `PunchVictim`, `LostVictim`);
   - `InfectedSitDown`, `InfectedLieDown`, `InfectedLeanOnWall`, `InfectedChangePosture`;
   - `InfectedStandingActivity`, `InfectedStaggerAround`, `InfectedShoved`, `InfectedFlee`,
     `InfectedAmbientMob`.
7. **Director and population** — [Data] `scripts/population.txt` by nav place;
   [Bin] the director's values:
   - `z_wandering_density` 0.03;
   - mob sizes and intervals (`z_mob_spawn_*`);
   - `director_*` pacing (build-up, sustain peak, relax);
   - panic events.

   [Data] `missions/*.txt` for the campaign map order.
8. **Special infected**, one per task — [Bin] each class's behaviour and tuning
   (`tongue_*`, `hunter_*`, `z_charge_*`, `z_jockey_*`, `z_vomit_*`, `z_spit_*`, `tank_*`,
   `z_witch_*`). Abilities act on the player without health (user decision).
9. **VScript** — Squirrel 3 (dependency approval). [Data] the script API as the game's scripts
   use it (`DirectorOptions`, `Msg`, `Entities`, hooks); [Bin] the bound function names.
10. **Sound** — [Data] soundscripts (`scripts/game_sounds*.txt`), `sound/` WAV/MP3,
    soundscapes; [SDK] the sound-entry rules (channels, volume, pitch, attenuation).
11. **Particles and decals** — [SDK] `.pcf` (DMX) operators used by L4D2 effects.
12. **UI** — [Data] `resource/*.res` VGUI layouts, `scripts/hudlayout.res`; [SDK] VGUI layout
    rules. A Vita-sized HUD that still reads the same files.
13. **Performance (task 14d)** — runs alongside: skeleton LOD, animation update rate, PVS. The
    Vita budget decides how many of the game's entities can be active, which is the main place
    an [Ours] limit stays.

**Where it stands (0.65.0):** 1 (in the converter), 2, 4, 6 to 9, 11 and 12 are built and in use; 3 lacks a few shader options; 5 is
our own path following with the game's numbers; 10 has the game's mix and falloff but no room effects or
occlusion yet; 13 goes on (`docs/AUDIT_perf_baseline.md`). What differs from the game in each is listed in
`KNOWN_ISSUES.md`.

## 4. What changes first (written 2026-12-02; all four are done)

1. Remove the dependence on the decompiled maps: a `.bsp` reader in the converter, the region
   box kept as a debugging option only.
2. The filesystem layer (search paths, VPK mounting on the PC side, mirrored output tree,
   add-on handling) and the one-step converter for the user: *point it at the install folder
   and an output folder*.
3. NextBot core and PathFollower per [SDK]/[Bin], replacing our avoidance, climb trigger and
   waypoint rules.
4. Then the roster work already agreed (14d performance, 15b commons by population, 15c+
   specials), each referencing its mechanism.

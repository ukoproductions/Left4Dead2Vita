# Known issues

## Vita dependencies
- **The taiHEN stubs are generated from a placeholder ELF.** The real taiHEN module no longer
  compiles against current vita-headers with GCC 15. `tools/vita-deps/taihen_stub_dummy.c`
  defines the exported names so that `vita-elf-export` and `vita-libs-gen` can produce
  `libtaihen_stub.a`. **Verified in Vita3K v0.2.1 (2026-11-28):** it resolved the app's
  `taiGetModuleInfo` and `taiHookFunctionOffsetForUser` imports. Not yet verified on real hardware.
- **Dependency C code is built with `-std=gnu17`.** GCC 15 defaults to C23, where `f()` means
  `f(void)`, and that breaks taiHEN's `TAI_CONTINUE` macro.
- **Dependency submodules build in-tree.** Their `.o`/`.a` files make the submodules dirty;
  `.gitmodules` sets `ignore = dirty` for them.
- **Exit through `sceKernelExitProcess(0)`.** In Vita3K v0.2.1, a vitaGL app that returned from
  `main` exited and then crashed the emulator (`EXCEPTION_ACCESS_VIOLATION`). With
  `sceKernelExitProcess(0)` the exit is clean.

## Runtime formats
- Collision brushes have no bevel planes yet. AABB-vs-brush sweeps need axial and edge bevels;
  these will be added in task 9 (at conversion or load time).
- `.vtex` stores DXT blocks linearly. The upload path on the Vita (vitaGL
  `glCompressedTexImage2D` or raw GXM swizzling) is not tested yet.
- Sky faces (`tools/toolsskybox`) are not exported as render geometry. The flag exists for a
  later skybox pass.

## Vita viewer
- **0.62.8, not yet seen on hardware.** What isn't exact yet:
  - Mounted guns: which gun "use" takes (within 96 units, from behind, looking at it) is ours [Est]. The gun turns with your view at once, not at 1000 degrees a second. The minigun's barrels don't turn. Bots don't use the guns. Others' tracers aren't drawn.
  - Car alarms: the lights don't flash (env_sprite ShowSprite/HideSprite and beam_spotlight LightOn/LightOff aren't done). A Tank's hit doesn't disable a car. The survivors don't say their alarm lines.
  - Cars and doors aren't tinted by their rendercolor (it needs the base texture's alpha as a mask, $blendtintbybasealpha).
  - Doors: the handle doesn't turn. A door's areaportal isn't closed when it is shut, so nothing changes when it is damaged. A blow to a locked door sounds the same as to an unlocked one.
  - Grenade launcher: no water effect and no screen shake. Incendiary grenades' fire is an estimate.
  - Laser sight: it isn't hidden when moving fast on a steep slope, and the dot shows on the sky.
  - Bots don't wait in the start saferoom, don't shut the end one, and don't press an elevator's button by themselves.
- **Chapter and campaign ends (0.60.0):** not yet seen on hardware. What isn't exact yet:
  - The blur. The game's fade_blur pixel shader (dev/fade_blur on _rt_SmallFB0) is not decoded, so ours cross-fades the frozen frame into its quarter-size copy at the game's pow(f, 0.7) over 2.0 s [Est]. The frozen frame's orientation (framebuffer textures drawn with v flipped) needs a look on the Vita.
  - The tip panel (TipPanel, CTipPanel) at the bottom of the stats panel is not drawn; its content isn't read yet.
  - The escape: FinaleEscapeForceSurvivorPositions holds the survivors, but where server.dll puts them is not read. The bots are hidden until the menu [Ours]. The camera's interp_time is not used (the cut is hidden by the map's own fade).
  - The stats crawl's order rule is read from the type names (MOST_ highest first, LEAST_ lowest), not from the sort's code. The title block (the escape line or "In Memory of") shows until the scroll starts [Est]. The tagline is placed last [Est].
  - Not counted yet: witch disturbances (0), bots' throws (bots don't throw). Damage taken is what take_damage applied. Special Infected killed leaves out the Tank and the Witch [Est]. A lost round counts as a restart [Est].
  - One player: CROSS returns to the menu after 8 s ("Return to Lobby", the 360's single-player text). The vote with more players comes with in-game multiplayer. The button is drawn as our key cap with "X" [Ours], as the instructor hints do; the game's button font isn't converted.
  - RollCredits (the Credits map's Valve names) rolls the stats crawl [Ours].
- **Multiplayer (0.59.0, in game 0.61.0, 0.62.0):** not yet played on two Vitas. Both need the same build. What is not exact yet:
  - The others' teammate panels on the HUD show their weapon in hand only, not their whole inventory.
  - A thrown item's trail (molotov flame, pipe bomb fuse) shows only on the Vita that threw it when it is the host. On a client, an item thrown by anyone flies without its trail (its beeps and burst still show).
  - A thrown item flies on each Vita with that Vita's frame times. It can land a little apart; the host's place counts.
  - A revive or heal is done by the host when the client finishes it. The host doesn't see the client holding the button (no bar for the one being helped).
  - The host does all the thinking (the director, every infected, the bots), so it runs slower than a client in the same place: about what playing alone costs. A Vita left at stock clocks (333/222/111/111) hosts at about half a client's frame rate. Heavy smoke at the stock GPU clock dropped one to 7 fps.
  - The others are shown about 85 ms behind on a steady link (more on an uneven one, at most 200 ms), the price of moving between real snapshots ([SDK] Source's default is 100 ms). The host doesn't rewind the infected to what a client saw when it fired (Source's lag compensation): a client's shot is checked where the client saw the infected, and the hit is sent as is.
  - The outro vote shows "Vote to Skip" but not the count of votes.
  - A melee swing isn't shown to the others (only gunfire plays the firing gesture).
  - A special's spot is [Ours]: the nearest of a few tries around the survivors that keeps clear of and out of sight of them all. The game's own per-class rules (ZombieManager::CollectSpawnAreas and its area filter for specials) are not read yet.
  - Not yet run on hardware. The ad hoc set-up calls (sceNetAdhocInit, then sceNetAdhocctlInit with our title id) are [Est] until tried on two Vitas.
  - Ad hoc and Wi-Fi may not work at the same time on the Vita: switching the found games list between LAN and Public changes the socket, not the Vita's network mode.
  - Public games over the internet need the host to forward UDP port 27015 on their router. There's no lobby server yet, and Quick Match and the friends' invites stay off.
  - Joining a game already in progress is refused ("Game in progress" [Ours]: the game has no string for it).
  - Some words are ours, not the game's: "Join by address...", the keyboard's title, "Ready", "Friends join with:", "Game in progress", "Joining..." (Public) and the start-game notice.
- **Multiplayer menus (0.59.2):**
  - LAN needs the system's ad hoc dialog to finish on every Vita. Tested on hardware: not yet.
  - The background video needs the menu data from hudconv 0.59.2 with FFmpeg; without it the still picture shows.
  - [Ours] EDIT GAME SETTINGS, INVITE FRIENDS and PERMISSIONS say "Coming soon": a lobby's settings are fixed when it is made, and there's no invite service. The 360's X-button prompt beside Create New Lobby is not drawn (no button-glyph font); the row is picked with Cross instead.
  - [Ours] The found games list still has our "<  LAN Game  >" line to switch networks, which the game doesn't have.
  - The 360 footer (button hints) is not drawn, though the dialogs are placed above where it would be.
  - [SDK] The button fonts and the dialog's search text come from Alien Swarm's copy of the same UI code; the frame's numbers and the selected row were checked in L4D2's gameui.dll, but the fonts were not.
- **Special infected and mobs (0.59.1):**
  - [Est] "Around the survivors": the game takes each survivor's own set of nearby nav areas; we take the areas reachable within the spawn range of the player, at least z_spawn_safety_range away, on the director's side first. Visibility is a line test from each survivor's eyes, where the game reads precomputed area visibility.
  - [Ours] A mob is placed in one go; the game spreads it over frames, a few infected each.
  - [Est] Recognize plays when a special turns alert (server.dll picks it by the mood; its caller isn't traced yet). The Jockey's Recognize isn't played while riding, and the loops (gurgle, tongue, ride) have no owner, so voice lines don't cut them.
  - [Est] Melee damage counts as a club for the pain line; slashing weapons should give Pain.
  - Not played yet: JockeyZombie.Pounce, ChargerZombie.Miss and HitWall, SmokerZombie.TongueStrain and TongueChoke (no server.dll caller found), AE_CHARGER_POUND_SOUND (its sound isn't traced).
  - Physics still partly ours: the Charger's bystander impact (the game uses z_charge_min_force 550 to z_charge_max_force 800 within z_charge_impact_angle 0.7, throwing them down) and the Boomer burst's stagger (z_exploding_inner_radius 130, outer 200, z_exploding_force 5000) are pushes we chose. The Charger's charge range (500), the Smoker's drag damage each second and its choke range (60) are ours too. The bots' aim delays by difficulty before a tongue or vomit aren't done.
  - Not yet heard on hardware.
- **Game modes (0.58.0):** every mode starts, but:
  - Versus, Realism Versus and Versus Survival: you play a survivor and the infected stay AI. Playing as the infected and the team swap are not done.
  - Scavenge: the map's scavenge entities run, but not the round rules (the score, the round timer, the team swap).
  - The survival clock is drawn in the HUD's number font, without the panel's art. The game's SurvivalNumbers font and the timer's background are not converted yet. [Ours]
  - Survival's medals and best times are not kept; survival_round_restart_delay's restart is not done (the round ends as a campaign death does).
  - Mutations get their convars and ChallengeScript. Those that need versus or a scripted mode's HUD work only as far as those parts do.
  - Item glows lerp their colour by distance, not near/far by use target as client.dll does. Realism's use-target-only glow is right.
  - [Ours] (0.57.0) Bots step out of fire by walking away from the flames' centre. The game's bots avoid damaging nav areas; we have no such areas yet.
- **Game scripts (0.57.0):**
  - The scripts' Update() is called once a second. How often server.dll calls it is not known yet.
  - SpawnEntityFromTable makes only weapon spawns at run time (c14m2's gas cans). Other classes are left to the converter (props, decals) or are collision boxes (env_physics_blocker, trigger_auto_crouch).
  - A weapon spawn's item is there from the moment it is spawned; we don't wait for its SpawnItem input.
  - The L4D1 survivors on c6m3 (0.58.0):
    - The infected don't go for them; they are not in the horde's victims.
    - They hold a pistol. Their starting weapon is not known yet. [Est]
    - SetGlowEnabled does nothing (no survivor glows yet). RemoveWeaponUpgrades does nothing.
    - The giver is the first of them standing. How server.dll picks the giver is not known yet. [Est]
    - Their intro idles (dlc1_finaleintro_*) are not in the converted animations.
    - The player walks through them.
    - When the chainsaw and M60 stop being offered is [Est].
  - The maps name some scripts the game doesn't ship: c9m2_nobosses and C1M2_reserved_wanderers. The game skips them, and so do we.
  - Not yet checked on hardware.
- **The full debug overlay costs about 4.2 ms per frame on the PS Vita 1000** (5.71 ms vs
  1.51 ms with the minimal overlay, vsync off). That is a quarter of a 60 fps frame. Before
  geometry rendering competes for the budget, replace the per-pixel quads (about 25k vertices)
  with a font texture and one quad per glyph, or keep the overlay minimal.
- **vitaGL startup takes about 3 s on hardware** (0.4 s in Vita3K). This is most likely
  runtime shader compilation of vitaGL's built-in fixed-function shaders through libshacccg;
  not yet profiled. vitaGL's shader cache option (`HAVE_SHADER_CACHE`) is worth evaluating.
- The memory readout is meaningless in Vita3K (0 or about 4 GB). On hardware it reports real
  values.
- **The task 5 log only measured minimal overlay mode once.** The periodic perf line was skipped
  in that mode. Fixed afterwards (the perf line now also records overlay and vsync state) and
  deployed as `eboot.bin`, but not re-measured yet.

- Uniform "locations" from vitaGL are pointer-sized values (for example 2124386336), not small
  integers. This is expected with vitaGL; only `-1` means missing.
- Draw calls are not yet merged across chunks. At 132 draws per frame this is fine (CPU about
  1.7 ms); revisit for larger regions.

- **Texture loading is file-I/O bound:** 1.37 s for 26 rooftop textures. Pack each map's
  textures into one file, or read asynchronously.
- **Non-power-of-two or RGBA8 textures still use the slow per-level path** (with
  `sceGxmTransferFinish`). None of the prototype maps have any.
- **One unexplained 581 ms CPU stall**, right after turning vsync back on during the second
  task 7 hardware run (the per-level upload build). It did not recur in the next run, which
  toggled vsync four times. Watch for it.
- **Alpha-test and translucent paths are untested:** neither prototype region has such
  materials.
- `TextureLoadStats::bytes` counts the full `.vtex` payload even when the per-level path skips
  levels below 4×4.
- Vita3K ignores `SCE_O_TRUNC`, so a shorter new `log.txt` leaves the tail of the previous one.
  Hardware truncates correctly.
- **Prop render colour and mode (0.55.13):** static props carry their lump's diffuse alpha, but
  not its RGB tint. Entity props (prop_dynamic, prop_physics) ignore their rendermode,
  renderamt and rendercolor keys; only brush entities honour kRenderNone.
- **Infected-only materials (0.55.13):** faces whose material the proxies hide from survivors
  (tools/climb_versus, tools/wrongway) are left out at conversion. Playing as the infected would
  need them back, drawn per team.

### Character flashlight (0.51.2; found 2026-12-16)
- **Characters are never lit by the flashlight on the Vita.** At start-up the character flashlight fragment program fails to compile, with no compiler message: `character flashlight fragment shader compile failed:` then `character flashlight program: unavailable`.
  - Every hardware log since at least 0.54.0 has it.
  - The pass is optional, so the game carries on without it. Survivors and infected get no flashlight light; the world does (its flashlight programs compile).
  - Source: `kFsFlashChar` in `source/render/character_renderer.cpp`, compiled in `CharacterRenderer::init`.
  - Not investigated yet. To be picked up after the optimisation audit. Likely causes to check first:
    - an input layout or construct that the Vita's Cg compiler rejects silently (0.31.0's particle program failed the same way, with a split `float4` input and a branch);
    - too many interpolated inputs.

### Particles (0.31.0, fire in 0.33.0)
- **Converted: the pistol's muzzle flash, the infected's blood, and every effect c1m1's
  info_particle_system entities name** (`pcfconv --map c1m1_hotel`). Other maps need their own
  `--map`; effects the code starts itself (molotov, pipe bomb, the infected's fire) are not
  hooked up yet.
- **Operators not run** (skipped with a warning by pcfconv): Position on Model Random (c1m1's
  `inferno_wall_low`, `_occlusion`, `_embers`, `awning_collapse`: their flames stay at the control
  point instead of spreading over a model), Normal Align to CP, Position Along Path Random and
  Set Control Point Positions (`inferno_wall_curved`, `inferno_door_explosion_screen`), Set
  Control Point to Impact Point (debris, rain), Position Along Ring, Remap Speed to Scalar, emit
  noise, Set child control points (plaster), Velocity Repulse from World, Position From Parent
  Particles, Rotation Speed Random / Rotation Basic, render_rope, Cull when crossing plane,
  Lifespan Minimum Velocity Decay.
- **Operator meanings not checked against the binary** are from memory of the Source SDK's
  particle library and marked so in `game/particles.cpp`: the Oscillate formulas, Alpha Fade In,
  Velocity Random, Position Within Box (keeps earlier initializers' velocity), Remap Distance,
  the `$addself` shader terms, how "minimum rendered frames" holds a system back. Checked in
  client.dll [Bin]: operator strength, the continuous emitter, the sphere's control point choice,
  `render_screen_velocity_rotate`, every new operator's attribute names and defaults.
- **The engine's per-particle random table is replaced by a hash** (the same kind of fixed
  random value per particle and per effect); noise initializers use uniform random values.
- **`render_screen_velocity_rotate` ignores "rotate_rate(dps)"** (client.dll's renderer does not
  read it either) and is applied before drawing, not one frame late as when the file lists it
  after the sprite renderer.
- **A gap in cpointN takes control point 0's position** [Ours]; control points past 15 are dropped.
- **Map effects sleep outside the PVS by control point 0's cluster** (the entity's origin), so a
  fire whose points reach into view while its origin is out of the PVS is not drawn.
- `$dualsequence` draws only the first sequence; the smoke's "tint" and "Visibility" settings
  are ignored; the cheap fallbacks (`..._cheap`) and cull radii are not used.
- **Teammates' panels and carried items are not shown**: there are no teammates or items yet;
  the item slots always show empty.
- **The muzzle flash's sparks rarely show at 30 fps**: they live 0.05 s with a random head
  start, as the file says.
- The fire has not yet been seen on the Vita; its CPU cost there is not measured.

### Sound (0.34.0)
- **Not yet heard on the Vita.** Memory, the loader's speed from the card and the mixer's CPU
  cost there are not measured.
- **Missing sounds:**
  - Footsteps: they need each surface's material (surfaceprop), which the `.vmap` does not keep.
  - Jump footsteps: the survivor's jump gesture fires AE_FOOTSTEP events, which need the
    surface material, as walking does.
  - Survivor dialogue (Nick): the response-rules system (`scripts/talker/*.txt`, with scenes)
    is not implemented.
  - The soundscapes' "dsp" room reverb.
  - `Zombie.AttackMiss`, `ClawScrape`, `IgniteScream`, `HeadlessCough`: there are no misses,
    fire or headless infected to hook them to.
  - env_fire and other entity classes that make sounds.
- **Music:** only the mission start track and its loop play. LeavingSafety, StartAtmosphere,
  the horde (Zombat) and the other dynamic music need the director and saferoom triggers,
  which do not exist yet.
- **Ours, not checked against the game:**
  - Pan and gain: a simple left/right pan from the listener's right axis. There is no DSP, room
    reverb, occlusion or Doppler.
  - Attenuation and the ambient_generic radius-to-level formula are from memory of the Source
    SDK.
  - Which infected state plays which `Zombie.*` script, and how often vocals repeat.
  - When all 32 voices are in use, the quietest is taken. The cache size (8 MB), the stream size
    (over 512 KB) and the ring length (2 s).
- A script's level and pitch override the ambient_generic's own (a bare wave uses the
  entity's); [SDK] may let the entity's values win.
- An ambient_generic `pitch` outside 1–255 plays at 100 (c1m1's `sound_elevator_arrived` has
  −90).
- Other maps need `sndconv --map NAME` for their ambient sounds and music.

### Weapons and combat (0.30.0)
- **Bullets do not go through walls.** The penetration rules found in server.dll (exit-trace
  thickness against PenetrationPower x a material factor, at most 24 units) are not applied;
  bullets go through infected and breakable props (PenetrationNumLayers) only.
- **Only infected posed this frame can be shot** (those in view). Shots go forward from the eye,
  so this matters only for an infected right at the edge of the view.
- **Infected hitboxes and ragdolls need the reconverted `.vchr` files** (0.29.0 hitboxes,
  0.30.0 ragdoll). Older files load without them: shots pass through and the dead freeze at the
  end of their clip.
- **The ragdoll's motion is our own solver** [Ours]: the bodies, masses, damping, joint limits
  and hull points are the game's (`anim_common.phy`), the game's physics engine is not copied.
  Collision is the hull points against the world; ragdolls do not collide with each other (the
  `.phy`'s collision pairs are converted but not used), with props drawn as models, or with
  the player. Inertia is taken from the hull's bounds, not its volume.
- **The death clip plays to its end before the ragdoll takes over.** The clips have
  AE_OPTIONAL_END points where the game may hand over earlier; when it does was not found.
  The hit-location tag for a hit (head front or back, chest, back, shoulders, legs) is chosen
  by the tags' names [Ours]; the game's own mapping was not found.
- **Corpses stay until 2000 units away or their slot is needed** ([Bin]
  `z_ragdoll_discard_range`; the oldest goes first). The game keeps up to 45
  (`sv_ragdoll_maxcount_generic`); here corpses share the 32 infected slots.
- **The shove's cone (45 degrees), the red bar under 25 health, temporary health in white, the
  health number in white, and where the pistol's box sits inside HudWeaponSelection** are
  [Ours]; the game's client code was not read for them.
- **The prop's `dmg.bullets` factor is not applied** (Glass.CSWindow2: 0.5). With health 1 it
  makes no difference for the windows.
- **No gun sounds, shell casings, impact decals**, and broken glass vanishes without shards.
- **Glass in maps other than c1m1 needs reconverting** (0.30.0 gives breakable props their own
  collision hulls; older `.vmap` files keep them in the static world, where bullets stop).
- The `usetitlesafe` inset of the HUD panels is taken as zero on the Vita [Ours].

## Converter
- Region selection uses the average of each brush's plane points, not its true geometric centre.
  Brushes that straddle the box edge can be included or excluded somewhat arbitrarily.
- **Prototype regions have been checked visually** with `vmf2obj --preview`. Correction to the
  audit: region A (c1m1) is the hotel **rooftop** start area, open to the sky, not an enclosed
  interior floor.
- **5 of 171,847 brushes in the repository fail polygonization** and are skipped. None are in
  Dead Center:
  - c2m3 solids 11972, 13209, 14433
  - c2m4 solid 13980
  - c5m5 solid 15289

  These are bad decompiled brushes. For example, c2m4 13980 has a bottom plane facing the wrong
  way, which leaves the brush unbounded.
- **Brush polygons are not T-junction-fixed.** vbsp does this when compiling; we don't. Expect
  small pixel cracks where brush edges meet mid-face once rendered on the GPU.
- **VMT details are simplified:**
  - Platform conditionals (`[$X360]`) are dropped, not evaluated, so the first value of a key wins.
  - Proxies, `$detail` and `$bumpmap` are ignored.
  - The BSP's embedded pakfile (cubemap-patched materials) is not mounted. The VMF references the
    original names, which all resolve from the VPKs.
- **Shading is unlit.** No lightmaps, so previews use a fake directional term.
- **Loose-file lookup is case-sensitive on Linux filesystems.** It works on `/mnt/<drive>`, which
  is case-insensitive.
- **Displacement edges:** a few edges shared by neighbouring displacements don't coincide
  (worst gap 2–7 units; for example c1m2 1 of 187). These are probably genuinely unsewn edges in
  the source maps, but that isn't proven.
- **Blended terrain doubles texture fetches** for those pixels. After task 10 the worst view
  (rooftop's blended roof) is 4.0 ms per frame; it was 11.1 ms.
- **Occasional single-frame hitches** of 9–17 ms with vsync off (seen in the task 10 benchmark
  max column; averages unaffected). Cause unknown.
- **The legacy shader programs are still compiled** at startup (about 0.3 s), so the benchmark
  can A/B against them. They can be removed once that comparison is no longer needed.
- **Displacements are lit by the same fake directional term as brushes** (smooth normals); no
  lightmaps yet.
- **Terrain edges:** the reported grass "seam"/strips were the drawn sides of displacement
  brushes (fixed in task 11c). Where the map's terrain simply ends (for example north of
  y 9088 on c2m1), you can see through to the sky; in the game the 3D skybox and props hide it.
  Per-displacement smooth normals could still show a faint lighting change at shared edges;
  not observed since the fix.
- **Collision is approximate:**
  - Movement values are typical Source defaults, not L4D2's exact cvars.
  - No ladders, water movement, crouching or moving brush entities.
  - Displacement collision is a 4-unit-thick shell per triangle, so a very fast fall could in
    principle pass through it (not seen so far).
  - Regions are cut from whole maps, so walking past the region edge can fall out of the world.
    The player respawns once 1024 units below the region.
- **Player-clip brushes are ignored by default in walk mode** (L toggles them). They are the
  map's own invisible walls, for example `tools/toolsclip` on the c2m1 highway at y 7152 and a
  clip across the c1m4 saferoom at x −1858 that backs a prop. With clips off you can walk out of
  bounds, and props still have no collision.
- **Maps without a matching BSP** fall back to the VMF contents heuristic and have no bevel
  planes. Box corners can then snag slightly on brush edges.
- **Only the 2D skybox is drawn.** The 3D skybox (the `sky_camera` area with distant city and
  hills) is not rendered. Where a region is cut from a larger map, gaps show the sky's
  lower-half colour.
- **The log is overwritten on every launch,** so a benchmark run is lost if the app is
  started again before the log is fetched.
- **Sky brightness is an approximation:** compressed-HDR texels are expanded with scale 16 and
  clamped, with no tone mapping or exposure, so bright clouds near the sun may clip.
- **Prop collision gaps:**
  - Ragdoll-style models such as dead bodies, and the few models without a `.phy`, have no
    collision either.
- **Props use their highest-detail model (LOD0).** The highway region is 376k triangles; lower
  LODs are not used yet.
- **Animated props are shown in their bind pose** (for example the rescue helicopter on the
  rooftop, hovering where the map places it at the start).
- **Baked shadows without a visible caster:** lightmaps are baked with the whole map, so props
  just outside a region (for example cars near the c2m1 region's corner, seen in the lit
  preview) still cast shadows inside it.
- **Prop lighting is partly approximated:**
  - Props without baked lighting (static props without a `.vhv`, and all physics, dynamic and
    door props) get the ambient cube scaled by a per-region factor instead of the game's runtime
    direct lights.
  - Most of the c1m4 saferoom's props are in this group.
  - Baked (`.vhv`) prop brightness is scaled per region to match the nearby lightmaps, because
    the raw values read 2-3x brighter than the ground beside them for a reason not yet found.
- **Fog is fixed per region:** the game switches fog controllers as the player moves between
  `fog_volume`s; the viewer uses the one at the region centre. Fog distance is view depth, not
  Source's radial distance, so fog is slightly lighter towards the screen edges. The 3D
  skybox's own fog (`sky_camera`) is not drawn (no 3D skybox).
- **Exposure is fixed per region,** not adaptive as in the game: rooms much darker or brighter
  than the region's average can look too dark or washed out.
- **Map scripting is partial (task 24, 0.25.0):**
  - `func_rotating` and `func_tracktrain` stay where they spawn (doors turn since 0.26.0).
  - Movers, doors included, do not push or crush the player, and are not stopped by them.
  - Sounds, particles, shakes, fades, lights, the director, game events and the orator
    are accepted but not acted on; the log lists them with counts.
  - There is no director yet: `logic_director_query` answers the low end of its range.
- **Glows and the instructor (0.26.0):**
  - The glow colour (0.7 0.7 1.0) is [Ours]. The game's `cl_glow_item_r/g/b` defaults can be
    read in its console with `cvarlist cl_glow_item`.
  - Instructor [Ours] choices: 0.5 s updates unless a lesson gives `update_interval`;
    `entity_visible` is "within 1,000 units, 60° of view, not hidden by the world"; lesson
    counts last the session only; weapon tests fail until there are weapons.
  - Hint layout [Ours, after Alien Swarm's locator]: icons 0.04 of the screen width, 5 pixels
    apart; fade 0.3 s (`locator_fade_time`'s default is not in the binary's strings). The font
    is rasterised at 20 pixels (clientscheme's 18 scaled by 544/480) without hinting.
  - The use key shows as "O" on the key cap: the game's console button glyphs (the
    `InstructorButtons` / `GameUIButtons` fonts) are not in the PC install's scheme. No pulse
    (`flags`) and no lerp of the player's own hints yet.
  - Engine-lit props are matched to nearby baked props (see 0.27.0 in the changelog): the
    engine-style light alone is about 2.3x darker than baked props indoors in c1m1, for a
    reason not established.

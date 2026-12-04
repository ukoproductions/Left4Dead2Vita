# Roadmap

The detailed plan is in `docs/AUDIT_001_environment.md` section 9.

- [x] 0. Housekeeping: git, .gitignore, submodules, vitaGL built into a project-local prefix
- [x] 1. Host: KeyValues parser, VMF model and `vmfinfo` stats CLI, with tests
- [x] 2. Brush polygonization and untextured OBJ export (checked with the built-in PNG preview; Blender is not installed)
- [x] 3. VPK, VMT and VTF readers, UVs, textured OBJ export (checked with textured previews)
- [x] 4. `.vmap`/`.vtex` writer and round-trip loader test
- [x] 5. Vita skeleton: clear screen, sceCtrl, frame timer, logging (verified in Vita3K and on PS Vita 1000)
- [x] 6. Vita: load `.vmap`, untextured render, free-fly camera (verified in Vita3K and on PS Vita 1000)
- [x] 7. Vita: DXT textures (verified in Vita3K and on PS Vita 1000)
- [x] 8. Displacements and WorldVertexTransition blend (verified in Vita3K and on PS Vita 1000)
- [x] 9. Collision: AABB against brushes, gravity, slide, step-up (verified in Vita3K and on PS Vita 1000)
- [x] 10. Performance pass on hardware (on-device benchmark; worst view 11.1 -> 4.0 ms on PS Vita 1000)
- [ ] 11. Visual completeness, one step at a time:
  - [x] 11a. 2D skybox (verified in Vita3K and on PS Vita 1000)
  - [x] 11b. Props (verified in Vita3K and on PS Vita 1000)
  - [x] 11c. Prop collision, region and terrain fixes (verified in Vita3K and on PS Vita 1000)
  - [-] 11d. Prop LODs: investigated, not done (heavy L4D2 props have one LOD; see TECHNICAL_NOTES)
- [x] 12. Lightmaps
  - [x] 12a. Brush surfaces from the compiled map with HDR lightmaps (verified in Vita3K and on PS Vita 1000)
  - [x] 12b. Displacement (terrain) lightmaps (verified in Vita3K and on PS Vita 1000)
  - [x] 12c. Props lit by baked static prop lighting (sp_hdr_*.vhv) or the ambient cube (verified on PS Vita 1000)
- [ ] 13. Atmosphere
  - [x] 13a. Distance fog and far clip from env_fog_controller (verified on PS Vita 1000)
  - [-] 13b. Brightness of shaded areas: measured, no change needed (ours is as bright or brighter than the PC reference; see CHANGELOG)
- [ ] 14. Infected characters from the local install (brief 2026-12-02; audit in `docs/AUDIT_002_infected_characters.md`)
  - [x] 14a. Host conversion: skeleton, weights, animation decoding, materials, `.vchr`/`.vanm` (host tests and previews; not yet on the Vita)
  - [x] 14b. Vita GPU-skinned rendering of one character in a map, full sequence composition (verified on PS Vita 1000)
  - [x] 14c. Animation runtime: playback, cross-fades, activities, root motion, events, spawn/despawn
  - [x] 14e. Clean-room infected AI (docs/SPEC_infected_behaviour.md): wander, notice, chase on the game's .nav meshes, attack animations, no damage; tuning from server.dll facts (verified on PS Vita 1000)
  - [x] 15a. Infected climbing: ledges and boxes up to 168 units with the models' CLIMB clips, so infected reach a player who jumps up on something; obstacle sidestep and progress watchdog (host-verified; on the Vita as 0.17.1, not yet checked)
  - [x] 14d. Posing and GPU performance on PS Vita 1000: posing on three cores, off-screen infected skipped, infected in vertex-cache order, GPU breakdown (SELECT+R); 32 infected at 60 fps on c1m1 and the c2m1 highway with the user's clocks (500/222/222/166); at default clocks 42-58 fps. Report in CHANGELOG 0.20.0-0.22.0
  - [ ] 15b. Every common and uncommon infected model, mixed per nav place by the game's scripts/population.txt
  - [ ] 15c+. Special infected, one per task, with their abilities acting on the player (pulled, pinned, ridden, knocked back, vomit, acid) but no health or death: smoker, boomer/boomette, jockey, charger, spitter, hunter pounce, tank, witch / witch bride
- [ ] Later: overlays/decals (requested 2026-12-02, deferred behind task 14), larger regions

## Faithful port and mod support (docs/PLAN_faithful_port.md, approved 2026-12-02)

Every rule names the game's own mechanism ([Data] / [SDK] / [Bin]); [Ours] rules are debt.
- [x] 16a. Filesystem: gameinfo search paths, VPK v1/v2 mounting, add-ons (addoninfo.txt, addonlist.txt) on the PC side; one converter command over the user's install that writes a mirrored, Vita-ready tree (`game/<search path>/...`, `addons/<addon>/...`), text and scripts copied byte for byte
- [x] 16b. Maps from the user's own `.bsp` (v21: faces, displacements, lightmaps, collision, static props, entities, lump files); `mapconv` replaces `vmfconv`; decompiled-map submodule removed (docs/SPEC_maps.md)
- [ ] 16b-2. Whole maps on the Vita: PVS (visibility lump) culling, prop fade distances and model LODs, maps through `l4d2vita-convert`; the region box stays for debugging  (docs/DESIGN_whole_maps.md)
  - [x] Phase A: whole maps without props, PVS culling of world chunks (`.vmap` v8)
  - [x] Phase B: prop instancing with PVS and frustum (`.vmap` v9)
  - [ ] Phase C: prop fade per the confirmed [SDK] rule
  - [ ] Phase D: prop LODs; streaming only if phase B shows memory is short
- [ ] 16c. Vita runtime virtual filesystem: search-path order, add-on overrides, addonlist.txt
- [ ] 16d. NextBot core per [SDK]/[Bin]: locomotion (nb_acceleration, friction, gravity), PathFollower (look-ahead, feeler avoidance nb_avoid, climbing, gap jumping), vision; replaces our avoidance and climb trigger
- [ ] 16e. Common infected actions per [Bin] (InfectedWander/Alert/Attack/SitDown/LieDown/LeanOnWall/ChangePosture/...), retiring the remaining [Ours] rules
- then 14d, 15b, 15c+ as above, each citing its mechanism; later: director, VScript (Squirrel, needs approval), sound, particles, UI

## Vertical slice (set by the user 2026-12-03; numbering continues after 16)

Conversion grows with the slice: each step converts the files it needs through the converter.
Health and damage replace the earlier "abilities affect the player, no health" decision.
- [x] 17. Player entity and health: health rules from [Bin] (incap 300, decay 3/s, limp under 40, third time down kills, from-behind and incap factors), damage interface, view punch, damage flash, incapacitated view (docs/SPEC_player.md)
- [x] 18. First-person weapon framework: pistol, shooting, traces, ammunition, reload, weapon rendering (0.29.0: the pistol and shove; no sounds or effects yet)
- [x] 19. Common infected combat: damage, reactions, attacks, death, player interaction (0.28.0 claws and blocking, 0.29.0 hitboxes, headshots, death, shove, breakable glass)
- [ ] 20. HUD: health, ammo, weapon, damage feedback, game state (0.29.0: the health panel; 0.30.0: at the bottom right as in the game, and the pistol's slot with its clip)
- [ ] 21. Survivor third-person rendering: model, animation, camera transitions
- [ ] 22. Special infected: Smoker, Hunter, Jockey, Charger, then the rest
- [ ] 23. Vertical slice integration: one complete encounter on one map, profiled at 333 MHz (needs 16b-2 whole maps)
- [x] 24. Map scripting: the map's entity lump on the Vita, with Source's input/output queue; logic, mover (button, movelinear, door, elevator), toggle and trigger classes; use key; parenting (docs/DESIGN_entity_io.md). Requested 2026-12-03 for c1m1's elevator; then, in the user's order: infected hurt the player and collide, 18 (pistol), 19 with breakable glass, 20, fire
- [ ] 25. Particle systems (the game's `.pcf`): the pistol's muzzle flash and blood (requested 2026-12-03; done in 0.31.0), the game's own blood (0.32.0), fire: c1m1's info_particle_system effects (0.33.0; not yet seen on the Vita). Left: the operators listed in KNOWN_ISSUES, effects started by code (molotov, pipe bomb)
- [ ] 26. Sound (requested 2026-12-03 "sounds done after the fire is"; music requested 2026-12-03): the game's sound scripts and waves in one bank, the mixer and Vita output, the pistol, shove, the infected's voices and hits, c1m1's ambient_generic sounds and the mission start music (0.34.0; not yet heard on the Vita). Left: footsteps (needs surface materials), reload sounds, the director's dynamic music, env_fire
- [x] 19b. Ragdolls for dead infected from the model's `.phy`, death clips by hit location (0.30.0; requested 2026-12-03)
- [x] 24b. Rotating doors with turning collision, prop glows, and the game instructor from the game's own lessons (0.26.0; requested 2026-12-03)

# Audit 002: infected character assets (task 14)

Date: 2026-12-02. Source: the local L4D2 install (read-only), all five VPKs mounted in
gameinfo order (`update`, `left4dead2_dlc3..1`, `left4dead2`, `hl2`). Nothing here is
redistributed; converted output stays under `assets/converted/` (git-ignored).

## 1. What is installed

`models/infected/` holds 2,167 files: 279 `.mdl`, 260 `.vvd`, 260 `.dx90.vtx`, 62 `.phy` and
37 `.ani`. `materials/models/infected/` holds 908 `.vmt` and 361 `.vtf` files.

| Group | Examples | Notes |
|---|---|---|
| Common infected bodies | `common_male_tshirt_cargos`, `common_female_tshirt_skirt`, `common_male_riot`, `common_male_ceda`, `common_male_clown`, `common_male_mud`, ... (~45 across all VPKs, several overridden by `update`) | 33 bones (29 body + 4 `Exp_*` face). Three body parts: UpperBody (e.g. 5 sub-models), Head (e.g. 7), LowerBody. 2 meshes, 3.7-4.5k triangles at LOD0. 16 textures in 8 skin families (normal, wounded, burning, wounded+burning). |
| Shared animation libraries | `anim_common` (+`.ani`, 7.2 MB), `anim_common_female`, `anim_common_vomit`, `anim_common_male_exp` / `_female_exp` | Bodies have no local animation; they `$includemodel` these. `anim_common`: 29 bones, 407 sequences, 648 animations in 250 animation blocks stored in the `.ani`, 116 activities, 1,182 events, 5 pose parameters (`body_yaw`, `body_pitch`, `move_x`, `move_y`, `lean_yaw`), 17 blended sequences (up to 5x4 grids). |
| Special infected | `boomer`(28 bones), `smoker`(32), `charger`(38), `hunter`(53), `jockey`(54), `hulk`(56), `spitter`(69), `witch`(67); L4D1 variants | One body part each (smoker 3). 5-12k triangles. Each includes its own `anim_<name>.mdl` + `.ani` (e.g. hunter: 89 sequences, 45 activities, pose params incl. `move_yaw`, `vert_vel`). |
| Wound / gib parts | `common_infected_w_*`, `limbs/*`, `gibs/gibs.mdl` | Dismemberment pieces and wound caps. Combat-only; not needed for this task. |
| Test models | `common_test`, `common_shadertest*`, `common_morph_test` | Ignored. |

## 2. Formats and what the converter already supports

| Data | Format | Status |
|---|---|---|
| Header, textures, cdtextures, skin families | `.mdl` v49 `studiohdr_t` | **Supported** (`mdl.cpp`, used for props). |
| Body parts | `mstudiobodyparts_t` / `mstudiomodel_t` | **Partly**: only sub-model 0 of each part. Characters need a chosen sub-model per part (head / upper-body variants). |
| Vertices, normals, UVs, LOD fixups | `.vvd` v4 | **Supported.** |
| Skin weights | `.vvd` `mstudioboneweight_t` (3 weights, 3 bones per vertex) | **Not read** (in the same 48-byte vertex the reader already parses). |
| Index data, strips, LODs | `.dx90.vtx` v7 | **Supported.** Hardware bone-state changes in strip groups are not needed if skinning uses the full palette. |
| Skeleton | `mstudiobone_t` (216 bytes: name, parent, bind pos/quat, `poseToBone`, flags, procedural bones) | **New.** |
| Include models (shared skeleton/animation) | `mstudiomodelgroup_t` | **New.** Bones are matched by name, as the engine's virtual model does. |
| Sequences | `mstudioseqdesc_t` (label, activity, weight, flags, blend grid, pose params, fade times, events, auto-layers) | **New.** |
| Animations | `mstudioanimdesc_t` + per-bone `mstudioanim_t` (raw Quaternion48/64, Vector48, RLE-compressed value streams, sections, animation blocks in `.ani`, zero-frame cache) | **New** (largest piece). |
| Events | `mstudioevent_t` (cycle, event id or name such as `AE_FOOTSTEP_LEFT`, options) | **New** (metadata only). |
| Attachments | `mstudioattachment_t` | **New** (later; metadata). |
| Pose parameters | `mstudioposeparamdesc_t` | **New.** |
| Movement (root motion) | `mstudiomovement_t` | **New.** |
| IK chains / rules, flex (face) | | Not planned in the first milestones (commons have no flexes; IK only adjusts feet to slopes). |
| Physics / ragdoll | `.phy` | Reader exists (collision hulls); ragdolls are not planned. |

### Materials

- Specials use `VertexLitGeneric` (e.g. `hunter_01.vmt`: base texture + bump, phong, detail).
  The converter's material path handles these already.
- Common infected use the L4D2-only **`Infected`** shader through `patch` materials that include
  `ci_body_include.vmt` / `ci_head_include.vmt`. Measured on `cim_tshirt_cargos.vtf`
  (2048², DXT5) and `ci_gradient_palette.vtf` (256x16):
  - **Alpha** = greyscale luminance (shirt 170-233, trousers 10-69, skin 64-184).
  - **Blue** = skin mask (255 on skin, 0 on clothes, ~128 on boots).
  - **Red/green** ≈ 128 with wrinkle detail: packed normal X/Y (the material has no
    `$bumpmap`).
  - **Palette** rows 0-7 are skin-tone ramps; rows 8-15 are clothing rows holding two ramps
    (x 0-127 dark garments, x 128-255 light garments).
  - Colour = lerp(palette[clothing row][alpha], palette[skin row][alpha], blue). The game
    picks the two rows per spawned infected at runtime (`$colortintgradient` can force the
    clothing row).
  - Also: blood, burn and wound-cutout layers (`$BLOODCOLOR`, `$BURNDETAILTEXTURE`,
    `$WOUNDCUTOUTTEXTURE`) are combat state and out of scope.
- The converter's material code reads `patch` + `include` already; the `Infected` gradient
  mapping is **new** (offline, see the plan).

## 3. Behaviour and script data

| Data | Where | Can our runtime interpret it? |
|---|---|---|
| Sequences, activities (`ACT_TERROR_IDLE_NEUTRAL`, `ACT_TERROR_RUN_INTENSE`, ...), activity weights, loop flags, fade times | `.mdl` | **Yes** — data present. Activity -> weighted random sequence choice is how the engine picks a sequence; we can do the same. |
| Blend grids and pose parameters (`move_x`, `move_y`, `body_yaw`, ...) | `.mdl` | **Yes** — data present; the runtime evaluates them. |
| Movement (distance/velocity per sequence) | `.mdl` | **Yes** — lets locomotion speed match the animation. |
| Animation events (`AE_FOOTSTEP_LEFT/RIGHT`, `AE_CL_PLAYSOUND`, `AE_ATTACK_HIT`, ...) | `.mdl` | **Metadata yes**; what an event *does* (sound, damage) is engine code. We can log/expose them. |
| Sound scripts | `scripts/game_sounds_infected_common.txt`, `game_sounds_infected_special.txt` | Data present (text); playing sound is not in scope yet. |
| Director / spawn scripts | `scripts/vscripts/*.nuc` (ICE-encrypted Squirrel), e.g. `director_base`, `tank_spawn_manager` | Spawn pacing for the director; needs the game's VScript host. Not used. |
| Infected AI (wander, alert, chase, climb, attack decisions; which activity to play when) | Game executable (`server.dll`) only | **No.** Not data. Our runtime will expose a small documented state set driving the real activities; it is our own logic, not the game's. |

## 4. Plan (milestones, each tested on host and verified on the Vita)

1. **Character conversion (host):** skeleton, weights, body-part variant choice, include
   models, sequences, animation decoding (all compression modes, sections, `.ani` blocks),
   events, pose parameters, movement. Output `.vchr` (skinned mesh + skeleton + materials) and
   `.vanm` (animation library, pre-sampled per frame, shared by all commons). Infected
   gradient colours are baked offline into a few colour variants per texture (rows chosen
   from the real palette). Tests: bind pose reproduces the static mesh; bone lengths stay
   constant over every decoded frame; looping sequences close; preview renders of animated
   frames.
2. **Vita skinned rendering:** load `.vchr`, GPU skinning (bone palette uniforms, 3 weights),
   one character standing in a map in bind pose, then a looping sequence.
3. **Animation runtime:** sequence playback, blend grids via pose parameters, cross-fades
   using the sequences' fade times, activity -> sequence selection, root motion, events
   exposed; spawn/despawn; ground placement with the existing collision.
4. **Benchmark:** configurable count and variants, animation on/off; timing for animation
   update, skinning (GPU, so measured as frame cost), draw calls, triangles, memory; run at
   the default 333 MHz CPU clock (logged); report in TECHNICAL_NOTES.

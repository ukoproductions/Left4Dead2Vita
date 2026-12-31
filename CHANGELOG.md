# Changelog

## 2026-11-28

### Added
- `docs/AUDIT_001_environment.md`: environment audit, prototype region selection, pipeline, architecture and plan.
- Git repository, `.gitignore` (build output and Valve asset formats excluded).
- Submodules:
  - `third_party/left4dead2_decompiled_maps`
  - `vitaGL` @86a0c90
  - `vitaShaRK` @df24065
  - `math-neon` @0faab81
  - `SceShaccCgExt` @d3c83ef
  - `taiHEN` @309b380
- `tools/vita-deps/build_vita_deps.sh`: builds vitaGL and its dependencies into `third_party/vita-prefix`.
- `tools/l4d2conv`, a host C++17 library with:
  - KeyValues parser (`kv`)
  - typed VMF model (`vmf`) covering solids, sides, displacements and entities
  - statistics and region filtering (`vmf_stats`)
  - the `vmfinfo` CLI
- `tests/vita/smoketest`: vitaGL clear-screen app. Verified in Vita3K: it renders, and START exits cleanly.
- Host tests: `kv_test`, `vmf_test` (fixture `tests/data/cube.vmf`), `vmf_realdata_test` (Dead Center regression counts) and a CLI smoke test.

### Added (task 2: brush polygonization)
- `geom`: plane-from-points (Hammer convention), convex clipping, brush polygonization and validation
  (closure, positive volume).
- `mesh`: welded polygon mesh from world and static brush-entity solids, and OBJ + MTL export
  (Y-up metres by default).
- `preview`: dependency-free software rasterizer and PNG writer for debug renders (iso, top and
  perspective camera views).
- `vmf2obj` CLI.
- `geom_test` (11 cases) and Dead Center polygonization regressions in `vmf_realdata_test`.
- `tests/data/cube.vmf` documents its deliberately unbounded `func_detail` brush, used as a
  negative test.

### Added (task 3: game assets and textures)
- `vpk`: VPK v1/v2 reader that handles inline, external-archive and preload data.
- `gamefs`: mounts `gameinfo.txt` search paths (loose files + `pak01_dir.vpk`); the first match wins.
- `vmt`: material resolver with `patch` support (include + insert/replace), `$basetexture`/`2` and
  translucent/alphatest flags.
- `vtf`: VTF 7.0–7.5 reader (mip chain, 7.3+ resource dictionary), DXT1/3/5 and common
  uncompressed formats decoded to RGBA.
- `assets`: resolves a mesh's materials to decoded base textures.
- `mesh::compute_uvs` (Hammer projection), OBJ `vt` export with `map_Kd` textures, and RGBA PNG.
- Textured, perspective-correct software preview with alphatest and translucency.
- `vmf2obj --textures [--game-dir] [--mod] [--tex-max]`. The default game dir is the CMake cache
  variable `L4D2_GAME_DIR`, which `$L4D2_GAME_DIR` overrides.
- `assets_test` (8 cases, synthetic VPK/VTF/VMT) and real-install material regressions.

### Added (task 4: runtime formats)
- `source/shared/vmap_format.h`: `.vmap`/`.vtex` binary formats shared by host and Vita
  (POD, little-endian, 16-byte aligned sections, with layout `static_assert`s).
- `source/shared/vmap_reader.h`: header-only, allocation-free validating reader for the Vita
  and the tests. It checks every bound and cross-reference.
- `vmap_writer`:
  - render chunks on a 512-unit grid, 16-bit indices split at 65,536 vertices
  - draws sorted opaque → alphatest → translucent
  - per-corner vertices (pos, uv, snorm8 normal)
  - collision brushes (planes + AABB, solid/playerclip contents)
  - spawn point from `info_survivor_position`
  - `.vtex` keeps VTF DXT blocks byte-exact, largest mip first
- `vmfconv` CLI (writes `assets/converted/{maps,textures}`) and `vmapinfo` CLI (validates
  using the Vita reader).
- `vmap_test` (9 cases), real-install `.vmap`/`.vtex` round-trip, and the
  `shared_headers_vita_compile` ctest (arm-vita-eabi-g++, `-Werror`).

### Added (task 5: Vita viewer skeleton)
- `source/` Vita app `l4d2vita` (title `LFDV00010`), built by `source/CMakeLists.txt`:
  - `platform/`: crash-safe line logging (`ux0:data/l4d2vita/log.txt` + `sceClibPrintf`),
    `FrameStats`, controller input (edge detection, radial dead-zone sticks), aligned file reads.
  - `render/`: original 3×5 bitmap font and a batched debug overlay (one `glDrawArrays` per frame).
  - `app/main.cpp`: main loop with overlay, stick marker, colour/vsync/overlay toggles,
    START+SELECT exit, periodic perf log, and an on-device probe that reads and validates the
    converted `.vmap` with the shared reader.
- `tools/deploy_vita3k.sh` (assets + install + launch in Vita3K) and `tools/deploy_vita.sh`
  (VitaShell FTP: assets, VPK or eboot, fetch log).
- `platform_test` (font table, stick normalization, button names, FrameStats).

### Verified
- Task 5 build on PS Vita 1000: 59.9 fps locked with vsync, 5.71 ms/frame unlocked, map probe
  OK (see TECHNICAL_NOTES).

### Fixed
- Periodic perf logging was skipped in minimal-overlay mode; it now also records overlay and
  vsync state.
- `vglInit*()` returns `GL_TRUE` only for a resolution fallback, not for success; the app had
  treated `GL_FALSE` as failure.

### Added (task 6: untextured world rendering)
- `source/render/mat4.h`: GL column-major matrices, perspective, Gribb-Hartmann frustum and
  AABB culling.
- `source/render/camera.h`: Source-convention free-fly camera (yaw/pitch, noclip movement).
- `source/render/world_renderer`:
  - static VBO + IBO
  - runtime-compiled CG shaders
  - chunk frustum culling, then one `glDrawElements` per material draw
  - shading modes: material-lit, normals, chunks
- Viewer app 0.2.0:
  - discovers maps in `ux0:data/l4d2vita/maps/` and starts at the `.vmap` spawn
  - free-fly controls, map switching, vsync toggle
  - compact overlay by default, with periodic perf, draw and camera logging
- `render_math_test` (5 cases): camera basis, projection, front-face winding, frustum
  culling, fly controls.

### Added (task 7: DXT textures on Vita)
- `source/render/texture_cache`:
  - Loads the `.vtex` files referenced by a map.
  - Power-of-two DXT1/3/5 textures: the whole GXM mip chain is allocated once
    (`vglAlloc`), each level is CPU-swizzled with vitaGL's own `SwizzleTexData64Bpp`/`128Bpp`,
    and the chain is handed over with `vglSetupTexture`.
  - Other textures use per-level GL uploads with `sceGxmTransferFinish`.
  - Missing textures fall back to white, and trilinear/bilinear/nearest filtering can be
    switched.
- World shader: base texture × light, alpha-test `discard`, and a translucent pass (blend, no
  depth write) after the opaque pass.
- Viewer 0.3.0: textured shading by default, D-pad down filter toggle, texture stats in the log
  and the full overlay.
- `tools/psp2core_info.py`: dependency-free PS Vita crash-dump summary (threads, registers,
  module map, stack return addresses resolved with addr2line).

### Fixed (task 7)
- Crash on PS Vita 1000 while uploading the first texture: `sceClibMspaceRealloc` faulted
  inside vitaGL's per-level `glCompressedTexImage2D` path. The likely cause is vitaGL growing
  the texture buffer with `vgl_realloc` (`gpu_utils.c:710`) while the previous level's
  asynchronous `sceGxmTransferCopy` is still writing into it. Vita3K transfers synchronously
  and never showed it. Fixed by avoiding that path (see above).

### Added (task 8: displacements and blended terrain)
- `tools/l4d2conv/src/disp.{h,cpp}`: displacement tessellation.
  - (2^p+1)² grid from the base face corners, starting at the corner nearest `startposition`.
  - Checkerboard triangle split, wound to match the base face, smooth area-weighted normals.
  - UVs projected from the undisplaced grid.
- **VMF row mapping determined empirically:** VMF `[row r][column c]` feeds grid vertex
  (i = c, j = r). Neighbouring displacement edges coincide for 96–99.7% of shared edges
  (c5m3: 1,614/1,676), against 19% with the transposed mapping.
- Mesh: displacement triangles replace the flat base face, with per-corner UV source position,
  smooth normal and blend factor.
- Assets: WorldVertexTransition `$basetexture2` is resolved and loaded.
- `.vmap` **v2**: `Vertex::normal[3]` carries the blend factor; v1 files are rejected.
- Preview: barycentric UVs and blending for displacement triangles.
- Vita: separate **base** and **blend** shader programs. Blended materials sample `$basetexture2`
  on texture unit 1, mixed by the per-vertex factor.
- Third test map `c2m1_highway_start` (terrain).
- Tests:
  - `displacement_tessellation_fixture` and `displacement_rejects_non_quad` in `geom_test`
  - `displacement_seams_are_continuous` in `vmf_realdata_test` (c1m2, c1m1, c2m1)
  - updated counts elsewhere

### Fixed (task 8)
- A single shader with `if (uBlend > 0.5) t = lerp(t, tex2D(uTex2, …))` made every pixel fetch
  both textures on the Vita GPU: the saferoom, which has no blending, went from 4.4 to 5.2–7.9
  ms/frame. It is now split into two programs; the saferoom is back at 3.4–4.35 ms.

### Removed
- Stray empty directories `git/`, `init/`, `mkdir/`.

## 2026-12-01

### Added (task 9: collision and walking)
- `tools/l4d2conv/src/bsp.{h,cpp}`: reader for L4D2 BSP v21 (planes, brushes, brush sides with
  bevel flags, models, nodes, leaves, leaf brushes, texinfo/texdata, entities). Struct sizes are
  checked against lump lengths and cross-references are validated. World brushes are collected
  from model 0's node tree.
- `.vmap` **v3**: collision contents use Source `CONTENTS_*` values, `MASK_PLAYERSOLID` is
  defined, and collision planes include bevels. v2 files are rejected.
- Collision source: the compiled map's brushes (with vbsp's bevel planes) when the matching
  `maps/<name>.bsp` is found through the game mounts; otherwise the old VMF heuristic.
  `vmfconv --bsp PATH` / `--no-bsp`.
- Displacement collision: each triangle becomes a 4-unit-thick prism (top, bottom, 3 edges,
  6 axial bevels). Displacements flagged "no hull collision" are skipped.
- `geom::build_convex` (plane list -> convex polygons), now shared by `build_brush`.
- `source/game/collision.{h,cpp}`: box sweep against brushes (plane expansion, 1/32-unit
  epsilon) with a uniform-grid broadphase.
- `source/game/movement.{h,cpp}`: Source-style walking (friction, acceleration, air control,
  gravity 800, jump, 18-unit stair step, 0.7 walkable slope, 32x32x71 hull, 64-unit eye).
- Viewer 0.5.0: walk mode (default) and fly mode.
  - Walk/fly: TRIANGLE switches mode, CROSS jumps.
  - Display: SELECT (tap) switches overlays, START (tap) changes filtering, D-pad DOWN changes shading.
  - Falling below the region respawns.
  - The overlay shows the mode, ground/air state and speed.
- Tests: `movement_test` (synthetic stairs, wall, block and playerclip, plus real-map landing and
  walking on c1m1 and the c2m1 terrain); collision counts updated in `vmap_test` and
  `vmf_realdata_test`.

### Verified (task 9)
- Host: all 11 ctest targets pass.
- Vita3K, c1m1_rooftop:
  - Lands on the roof at feet z 2848 (eye 2912) and walks.
  - Is stopped by the wall ahead.
  - Movement update costs about 0.03 ms per frame.
- PS Vita 1000 (0.5.0), log `build/hwlog/log_task9.txt`:
  - Walked on all three maps; landing, slopes, jumping and respawn after falling off the rooftop
    all worked.
  - Movement update: 0.01–0.20 ms per frame.
  - Collision grid build: 0.14–4.1 ms per map.

### Fixed (task 9)
- **Invisible walls on hardware** (highway at y ≈ 7168; across the c1m4 saferoom at x ≈ −1858).
  These are the map's own PLAYERCLIP brushes, which back props or bound the play area. The viewer
  (0.5.1) now ignores player clips by default; L toggles them in walk mode.
  - Regression test: `highway_player_clip_blocks_only_with_clip_mask`.
- **Verified on PS Vita 1000 (0.5.1)**, log `build/hwlog/log_task9b.txt`:
  - The user walked freely over the highway's sloped and dipped terrain.
  - The saferoom's far half was reached (x −1648).
  - L toggled clips on all three maps.
  - Walking stayed at 59.9 FPS with vsync on.
  - Movement update: 0.016–0.157 ms per frame.

### Added (task 10: performance pass)
- On-device benchmark (`source/app/bench.{h,cpp}`):
  - If `ux0:data/l4d2vita/bench.txt` exists, the viewer renders fixed viewpoints under each
    listed renderer config with vsync off. It logs average, minimum and maximum frame time plus
    CPU, world and overlay time, then renames the script and exits.
  - Script: `tools/bench/task10.txt`. Parser test: `bench_script_test`.
- `RenderTweaks` (shader split, front-to-back chunk sort), switchable at runtime for A/B runs.

### Changed (task 10)
- **Opaque surfaces use fragment programs without `discard`.**
  - Alpha-tested materials get their own base and blend programs and are drawn after opaque
    ones (opaque, then alpha-test, then translucent).
  - On PS Vita 1000 this cut frame time by 1.7–2.8x. Worst view (rooftop blended roof): 11.1 → 4.0 ms.
- **Overlay text is drawn from a 64x32 font texture**, one quad per character, instead of one
  quad per run of font pixels.
  - Compact overlay: about 1.0–1.5 → 0.5 ms CPU per frame.
  - Full overlay: about 4 → 2 ms.
- Front-to-back chunk sorting is implemented but **off by default**: it had no measurable
  effect on hardware.
- Viewer 0.6.0.

### Verified (task 10)
- PS Vita 1000, two benchmark runs (logs `build/hwlog/log_task10_bench{1,2}.txt`); results in
  TECHNICAL_NOTES.
- Vita3K: benchmark runs to completion, rendering and overlay text look unchanged.

### Added (task 11a: 2D skybox)
- `.vmap` **v4**: `sky_texture` names six consecutive textures (rt lf bk ft up dn); v3 files are
  rejected.
- vmfconv reads worldspawn `skyname` and converts `materials/skybox/<name>{rt,lf,bk,ft,up,dn}`
  (`--no-sky` to skip).
  - L4D2's skies only have `$hdrcompressedtexture` (BGRA8888 with a brightness factor in alpha).
    It is expanded as rgb × (a/255) × 16, clamped, and stored as RGBA8.
  - About 4.2 MB of VRAM per map.
- Vita `SkyRenderer`: a cube around the eye, drawn first with depth test and writes off, in
  textured mode.
  - Side faces cover the upper half of each side (the materials' `scale 1 2` transform).
  - Face orientation follows Source/Quake 2. Confirmed on the host: across both skies this
    assignment has the smallest colour jumps at face edges of all 24 side assignments.
- Texture cache: power-of-two RGBA8 textures upload through one allocation in linear layout
  (0.2–1.1 ms per sky face in Vita3K, against 0.4–0.55 s on the per-level path).
- Verified on PS Vita 1000 (log `build/hwlog/log_task11a.txt`):
  - The user checked the sky on all three maps.
  - Sky faces upload in 2.3–7.4 ms each.
  - 59.9 FPS with vsync on.
  - Free VRAM after loading the rooftop: 75 MB.
- `tools/convert_test_maps.sh` reconverts the three prototype regions.
- Tests: `sky_faces_are_appended_in_order`, `hdr_compressed_expands_by_alpha_and_clamps`.
- Viewer 0.7.0.

### Added (task 11b: props)
- `mdl` reader (`.mdl`/`.vvd`/`.dx90.vtx`) and `props` placement: props are baked into `.vmap`
  geometry as `FaceKind::Prop` triangles with model UVs and normals.
- vmfconv `--no-props` and `--chunk-verts N`; vmf2obj `--props`.
- The per-model triangle report shows the heaviest models.

### Fixed (task 11b)
- **Garbled rendering once maps exceeded 64 KB of vertices** (vitaGL's 16-bit attribute
  offset; see TECHNICAL_NOTES). Each chunk now has its own VBO.
- `deploy_vita.sh`: URL-encode spaces in asset paths (`checkpoint door.vtex`).

### Verified (task 11b)
- PS Vita 1000, 0.8.1 (log `build/hwlog/log_task11b2.txt`):
  - The user walked all three maps and confirmed the props render correctly.
  - Props also explain the earlier invisible walls (player clips around props).
  - vsync stayed locked at 59.9 FPS, including highway views drawing 212k triangles in 237 draws.
  - Load times: highway 0.7 s to read and validate the 13 MB map, plus 2.1 s for textures.
- Benchmark (0.8.1, vsync off; log pasted by the user). Average frame time, textured /
  untextured:
  - Rooftop: 4.4–8.7 / 3.9–7.1 ms (69k–147k triangles).
  - Saferoom: 3.9 / 3.7 ms (57k).
  - Highway: 11.0–15.2 / 7.9–12.5 ms (167k–300k).
  - The worst view, highway at 300k triangles, is 15.2 ms, close to the 16.7 ms budget. The
    cost is mostly geometry, so lower-detail models (LODs) are the next lever.

### Added (task 11c: prop collision)
- `phy` reader for `.phy` collision models: VPHY/IVPS compact surfaces, convex pieces packed
  back to back with one shared point pool, IVP metres converted to Source inches.
- `phy::hull_planes`: outward face planes, checked convex, plus axial bevels.
- `props::add_props` places each prop's hulls in world space; the writer adds them as
  CONTENTS_SOLID brushes.
  - Skipped: doors (they cannot be opened in the viewer), `solid 0` props and ragdoll
    (multi-solid) models.
  - Totals: rooftop 325 hulls, saferoom 146, highway 800. No hull was rejected.
- Tests:
  - `phy_hulls_match_the_model_and_are_convex`: hull bounds match the render mesh.
  - `highway_concrete_barriers_block_the_player`: 18/18 barriers stop the hull at their face
    (12 + 16 units) and are open without props.
- Viewer 0.9.0.

### Fixed (task 11c, after the first hardware run)
- **Getting stuck and snagging on props:**
  - Prop hulls now get edge bevel planes (hull edge × axis) in addition to their faces and
    axial bevels, so the box sweep matches the true box-vs-hull shape.
  - `prop_hull_traces_stop_at_real_contact`: an exact separating-axis check over 640 sweeps.
    0 sweeps stop without real contact; without the edge bevels, 188 did.
- **Sealed saferoom doorway and blocky vehicles:**
  - The `.phy` reader took IVP's broadphase wrapper ledges (`has_children_flag`, a convex hull
    of the whole object) for collision pieces, so every multi-piece prop collided as one solid
    convex block. They are skipped now.
  - Test: `saferoom_checkpoint_doorway_is_passable`.
- **Missing hallway floor:**
  - Region cuts now also add brushes that overlap the region but are centred outside it,
    clipped to the box. Collision already included them, so the player stood on an invisible
    floor.
  - `mesh::BuildOptions::clip_overlapping`; test `overlapping_brushes_are_clipped_into_the_region`.
- **Floating physics props:**
  - Physics props are dropped (at most 24 units) onto the highest surface below them: world
    brushes, displacements and static prop hulls. Rooftop: 36 of 37 settled, largest drop
    10.7 units.
  - Tests: `physics_props_settle_onto_the_ground`, `vertical_top_of_a_box`.
- Viewer 0.9.1.

### Fixed (task 11c, second hardware run)
- **Missing highway road strips (and their collision):** displacements that overlap the region
  but are centred outside it are now included whole, in the render mesh and in displacement
  collision. They used the centroid rule before, which left holes in the road at the region
  edge.
- **Thin stretched grass strips along terrain edges:** the non-displacement sides of
  displacement brushes were drawn with the terrain material. vbsp discards them, and so do we
  now (`BuildStats::disp_brush_sides_skipped`). This is very likely the "grass seam" reported
  in task 8.
- Viewer 0.9.2.

### Fixed (task 11c, third hardware run)
- **Invisible collision past the drawn region edge (c2m1, west side):** the region is now a hard
  box for brushes. Every overlapping brush is clipped to it when drawn, and compiled collision
  brushes get the box planes added (`clip_to_region`). Displacements and props stay whole in
  both.
- **Stuck on rooftop debris:** physics props under 24 units tall (cans, bags, luggage) get no
  collision. Players push or step over them in the game; the rooftop has 34 such props.
- Viewer 0.9.3.

### Fixed (task 11c, fourth hardware run; screenshots `build/hwlog/shots_11c/`)
- **White specks and streaks in tree branches:**
  - Valve's `*_mip0` foliage textures carry hand-made tiny mips; in
    `urban_trees_branches01_mip0` the 2x2 and 1x1 levels are opaque white.
  - Thin, distant branch triangles sampled them.
  - `.vtex` mip chains now stop once the larger side drops below 4 (one DXT block).
- Viewer 0.9.4.

### Verified (task 11c)
- PS Vita 1000, 0.9.4 (log `build/hwlog/log_task11c5.txt`):
  - The user confirmed the white branch specks are gone and collision behaves.
  - 51 of 52 perf samples at 59.9 FPS; the other was during a map load.
  - Movement update at most 0.12 ms per frame.

## 2026-12-02

### Investigated (task 11d: prop LODs, not implemented)
- `mdl` reader can load any LOD (`mdl::load(..., lod)`, `Model::lod_count`, `lod_switch`).
- The heaviest props in the test regions have one LOD only (trees, shrub walls, guardrails,
  trucks). Lowest LODs cut highway prop triangles by only 8% (331k -> 305k); the map's fade
  distances by 5-16%. Skipped in favour of lightmaps.

### Added (task 12a: lightmaps, stage 1)
- `bsp` reader: vertexes, edges, surfedges, faces (`FACES_HDR`), face IDs, texinfo vectors and
  flags, texdata sizes, HDR lighting, pakfile.
- `GameFS::add_pakfile`: a map's embedded (stored) zip is searched first. Cubemap-patched
  materials (`maps/<map>/...`) resolve through it to their base textures.
- `bspmesh`: brush surfaces from the compiled map's faces.
  - Covers model 0 plus static brush entity models; tools and nodraw/sky/hint/skip faces are
    skipped.
  - Faces are clipped to the region.
  - The texinfo texture vectors become the planar UV projection.
  - Lightmap: style 0, flat page. HDR ColorRGBExp32 samples are converted to linear, then given
    an automatic exposure per region (90th percentile -> 0.6, clamped 1-32x), gamma 2.2, and
    stored at half brightness.
- `.vmap` **v5**:
  - `Vertex` gains `lm[2]` (u16 normalised) and grows to 28 bytes.
  - `Draw` gains `lightmap` (atlas page texture, or none) and grows to 16 bytes.
- Writer:
  - Lightmaps are packed into 512x512 RGBA8 pages, with a copied 1-texel border and a white
    block for fullbright faces.
  - Draws are grouped by (class, material, page). The pages are written as
    `textures/lightmaps/<map>_<n>.vtex`.
- vmfconv uses compiled faces + lightmaps by default (`--no-lightmaps` for the old VMF brush
  polygons). The VMF still provides displacements, props, spawn and the collision fallback.
- vmf2obj `--lightmaps PATH.bsp [--exposure X]`: the preview renderer applies lightmaps.
- Vita: separate lit programs (texture x lightmap x 2, on unit 2) and the previous "fake-lit"
  programs for draws without a lightmap (terrain and props for now). The task 10 legacy A/B
  programs are removed.
- Viewer 0.10.1.

### Fixed (task 12a)
- **Inside-out walls:** the dface `side` flag disagrees with the face winding on 42% of c1m4's
  world faces, and the winding is the reliable one (checked on the saferoom floor and the
  hallway wall). Front faces are now taken from the clockwise winding.
- **Too dark:** retail L4D2 HDR lightmaps are dark (c1m4 saferoom median 0.005 linear); the
  automatic exposure is the fix.
- **Lightmap overhead on unlit draws:** with a single program set, every draw read the
  lightmap attribute and sampled a white page. That cost up to 3.7 ms per frame on the
  300k-triangle highway view, which became 18.8 ms. The split program sets brought it back to
  15.5 ms.

### Verified (task 12a)
- Host: all 13 ctest targets pass.
- PC previews of the saferoom and rooftop match the expected lighting (lantern light and
  shadows in the saferoom, a shaded stairwell housing on the rooftop).
- Vita3K: the saferoom matches the preview.
- PS Vita 1000 (0.10.1, logs `build/hwlog/log_task12{a,b}.txt`). Benchmark averages:
  - rooftop 4.6-8.9 ms
  - saferoom 3.4-4.2 ms
  - highway 11.3-15.5 ms
  - before lightmaps: 4.3-8.7 / 3.9 / 11.0-15.2

### Added (task 12b: terrain lightmaps)
- Displacement surfaces still come from the VMF, which has the same tessellation and blend
  factors as the game. Each VMF displacement side is matched to its compiled displacement face
  by base face centroid (within 2 units) and normal, then gets that face's lightmap.
  - c2m1: 35/35 matched; c1m1 rooftop: 9/9.
- `bsp`: dispinfo start positions (`DISPINFO`, 176-byte records).
- The writer and the preview evaluate displacement lightmap coordinates at the corner's flat grid
  position (`Face::uv_pos`).
- `lightmap_test`:
  - HDR decode and tone curve.
  - Saferoom faces all lit and in range.
  - Highway displacements all matched, every corner inside its lightmap, and seam continuity
    across shared corners.
  - Atlas coordinates land on packed texels.
- Viewer 0.11.0.

### Fixed (task 12b)
- **Displacement lightmap layout** (found by tests, then measured):
  - It is not the face's planar lightmap projection: 39% of corners fell outside their
    lightmap.
  - With c0 the base corner nearest the start position, u along c0->c1 and v along c0->c3:
    luxel s = v * lm_size[0] and t = u * lm_size[1].
  - Mean lighting difference at 250 shared corners: 4.4 of 255, against 11.4-24.9 for the other
    seven grid variants and 12.9-18.9 for planar ones.

### Verified (task 12b)
- PS Vita 1000 (0.11.0, log `build/hwlog/log_task12c.txt`). Benchmark averages:
  - rooftop 4.6-8.9 ms
  - saferoom 3.4-4.2 ms
  - highway 11.6-15.8 ms (stage 1: 11.3-15.5)

### Added (task 12c: prop lighting)
- `bsp`:
  - static prop lump (`sprp` v9: origin, angles, model, skin);
  - node planes and leaf bounds;
  - leaf ambient lighting (HDR light cubes); `find_leaf`, `ambient_cube`.
- `mdl`: each vertex records its source mesh ordinal and its index within the mesh;
  `Model::mesh_vertex_counts`.
- `proplight::Lighting` (per-vertex linear colours for every placed prop):
  - Static props with `sp_hdr_N.vhv` in the pakfile use it. N comes from matching the VMF
    prop to the static prop lump by model and origin (+/- 1 unit). The colours are linear 0..255,
    the same range as the lightmaps (checked on all three regions).
  - All others (static props without a `.vhv`, physics, dynamic and door props) use the leaf
    ambient cube at the prop's centre, weighted by the squared normal components. It is scaled
    by the region's median `.vhv`/ambient ratio (rooftop 2.9x, highway 10.9x, saferoom 3x by
    default), because the game adds direct lights at runtime and those are not in the cube.
  - Per region: rooftop 103 baked + 62 ambient; saferoom 2 + 41 (1 unlit); highway 54 + 72.
- `.vmap` **v6**: `Draw::lightmap == kVertexColor` means `Vertex::lm` holds RGBA8 at half
  brightness. Props are written that way.
- Vita: vertex-lit programs, with the colour read from the same 4 bytes as attribute 4.
- Viewer 0.12.1.

### Fixed (task 12c)
- **Prop lighting over budget:** the first build pushed the highway's 300k-triangle view to
  17.2 ms. The lit and vertex-lit shaders still fetched and normalised the normal, which only
  the debug normals view uses. They no longer read it, and that view falls back to the fake-lit
  programs. Now 15.5 ms.
- **Ambient cube scale:** decoded as c * 2^exp, without the lightmaps' /255. With /255 the
  cubes were about 255x below the baked prop lighting at the same spots.
- **Colour streaks on baked props** (reported on the Vita: highway guardrails, billboard post,
  semi trailer):
  - `.vhv` colours are in Direct3D order B G R A, not RGBA.
  - They are a stream for the VTX hardware vertex order of each mesh, not for the model's
    vertices. `mdl::Mesh` now records the hardware vertex of each triangle corner (`tri_hw`:
    strip-group base + strip-group vertex index), and colours are looked up per corner.
  - Test `baked_prop_lighting_is_aligned_per_corner`: over 55 highway props, corners sharing
    position and normal now get identical colours (mean difference 0.00000; indexed by model
    vertex they differed like random pairs).
- **Hue blotches on dark baked props** (cyan / pink / yellow on the far c2m1 trailer): the
  moonlit colours are coarsely quantised per channel (0, 5, 7, 9 of 255), and exposure
  magnifies one-step channel differences. Below 24/255 a vertex keeps its own brightness with
  the prop's average hue, blending back to its own hue by 40/255.
- **Baked props brighter than the world** (reported on the Vita: c2m1 bus and box truck): in
  open moonlight, up-facing prop corners measured 2.75x the up-facing ground beside them
  (median of 39 props, spread 2.0-2.9). Decoding the bytes as gamma instead makes props 5-15x
  too dark, so they are linear, and the cause of the offset is not known. Baked colours are now
  scaled per region by the median lit-ground / lit-prop-top ratio (clamped 0.25..1, 1 with
  fewer than 5 props): highway 0.36x, rooftop 1x (measured >= 1), saferoom 1x (2 props). The
  ambient-cube scale is calibrated against the scaled colours (highway 10.9x -> 4.0x).
- Viewer 0.12.3.

### Verified (task 12c)
- PS Vita 1000 (0.12.1, log `build/hwlog/log_task12e.txt`). Benchmark averages:
  - rooftop 4.4-8.4 ms
  - saferoom 3.2-4.1 ms
  - highway 11.2-15.5 ms
  - all at or below the pre-prop-lighting build

### Added (task 13a: distance fog and far clip)
- `fog::pick`: the region's fog from the map's `env_fog_controller` entities. The smallest enabled
  `fog_volume` containing the region centre names the controller; else the master controller
  (spawnflags 1); else the first. Rooftop `fog_rooftop` (216 201 169, 1-4500, far 5000),
  saferoom `foginteriorcontroller` (5 11 13, 1-1500, far 5000), highway `fog_master`
  (18 29 33, 300-3000, far 3000).
- `.vmap` **v7**: `VmapHeader::fog` (colour, start, end, max density, far clip, enabled).
  `vmfconv --no-fog`; `vmf2obj --fog` applies it to the software preview.
- Vita:
  - Each world program is linked twice from one source: without fog (the pre-fog shaders) and
    with fog. The fog set puts the fog amount, from clip-space w, in `vColor.a` and darkens
    `vColor.rgb` by it; the fragment adds `uFogColor * amount`.
  - The far plane and chunk culling use the map's far clip.
  - D-pad down cycles TEXTURED, TEXTURED NOFOG, MATERIAL, NORMALS, CHUNKS.
  - Benchmark config keys `fog=0|1` and `farclip=0|1`; script `tools/bench/task13a.txt`.
- Tests: region fog for the three regions, the v7 header round trip, the fog maths.
- Viewer 0.13.3.

### Fixed (task 13a)
- **Fog cost when off, then when on** (PS Vita 1000, frame times in ms):
  - 0.13.0: fog in every program as an extra varying from sqrt(distance): rooftop view 1
    8.4 -> 10.2, highway view 7 11.6 -> 14.7, the same with fog off.
  - 0.13.1: amount in `vColor.a`, depth instead of sqrt: rooftop 10.0, still the same off.
  - 0.13.2: separate no-fog set (fog off now equals 0.12.1); fog colour as an extra float3
    varying: +0.4-1.2 rooftop/saferoom, +2.2-3.9 highway.
  - 0.13.3: amount in `vColor.a`, one multiply-add per pixel: +0.4-0.9, highway view 7 +2.0.

### Verified (task 13a)
- PS Vita 1000 (0.13.3, log `build/hwlog/log_task13d.txt`), fog on / fog off:
  - rooftop 4.8-9.4 / 4.4-8.4 ms
  - saferoom 3.6-4.5 / 3.2-4.0 ms
  - highway 11.8-14.8 / 11.2-14.2 ms; the heaviest view is faster than 0.12 (15.5 ms) because
    the far clip drops 28 of 107 chunks.

### Investigated (task 13b: brightness of shaded areas, closed without changes)
- The c1m1 rooftop preview from the PC reference screenshot's viewpoint (eye 830 5600 2912,
  yaw 175), compared region by region (luminance p10 / p50 / p90 of 255):
  - building wall: PC 33 / 68 / 73, ours 67 / 81 / 88
  - floor: PC 17 / 49 / 84, ours 47 / 73 / 96
  - low wall: PC 42 / 51 / 66, ours 48 / 62 / 74
- Shaded areas are already as bright or brighter than in the game, with less contrast. The PC
  shot looks brighter because of its bright hazy sky and sun glare, not its walls.

### Added (task 14a: infected character conversion, host)
- `docs/AUDIT_002_infected_characters.md`: inventory of the installed infected models, formats,
  materials and behaviour data, and the four-step plan.
- `mdl`: skeleton (`mstudiobone_t`), per-vertex bone weights, a chosen sub-model per body part,
  and `parse_bones` for animation-only models.
- `studio`: sequences, activities, blend grids, pose parameters, events, auto-layers, bone
  weight lists, movement, attachments, `$includemodel`s, and animation decoding:
  - RLE value streams with Quaternion48/64 and Vector48 (the classic encoding)
  - `STUDIO_FRAMEANIM` frame records, which every L4D2 infected animation uses
  - Quaternion48S ("smallest three"), used by the hulk and witch; its bit layout was confirmed
    against the data (loops close, frames continuous, bind-pose sections match)
  - sections, `.ani` animation blocks, and the separately stored last frame
  - forward kinematics and skinning matrices
- `infected_material`: bake of the L4D2 `Infected` shader (luminance in alpha, skin mask in
  blue, `ci_gradient_palette` skin and clothing ramps) into colour variants, with mip chains.
- `chr_writer` and `source/shared/vchr_format.h`, `vchr_reader.h`, `vanm_sample.h`:
  - `.vchr`: skinned mesh, skeleton, materials, attachments and animation library names
  - `.vanm`: animation library with Quaternion48S rotations; constant channels are stored once
  - a DXT1 encoder for baked textures
- `chrconv` CLI: converts models, their animation libraries and textures to
  `assets/converted/characters` and `assets/converted/textures`.
- Tests:
  - `studio_test` (9 cases): codecs, bind pose x poseToBone = identity, `anim_common` counts,
    the body skeleton covers every animated bone, looping animations close, and bone lengths
    stay constant within each animation
  - `chr_test` (5 cases): bake, DXT1, the Quaternion48S encoder, and `.vanm`/`.vchr` round trips
    for every frame of `anim_common` and `anim_hulk`
  - the shared-header Vita compile check now covers the character formats

### Verified (task 14a, host only)
- All 250 distinct infected `.mdl` files in the install decode: 7,121 animations and 323,396
  frames, with no failures and no non-finite values.
- `anim_common`: 648 animations, 407 sequences and 1,182 events in a 6.6 MB `.vanm`. Only 45% of
  rotation channels and 2% of translation channels are animated.
- CPU-skinned previews (software renderer) of `common_male_tshirt_cargos` playing
  `Walk_Neutral_01` with 5 baked colour variants, and the hulk `@Idle`.
- Not yet run on the Vita.
- Data notes:
  - ragdoll-baked death animations and the spitter's `neck_expand` bones change bone length in the
    shipped data
  - `anim_witch` `a_WalkZero` closes its loop to 2.7 degrees, not exactly

### Added (task 14b: GPU-skinned infected on the Vita)
- `source/render/character_renderer`: `.vchr` models on static GPU buffers, `.vanm` libraries in
  RAM, and a CG skinning program (3 bone weights per vertex, up to 80 bones as uniform rows,
  half-Lambert lighting, map fog).
- `source/anim/pose`: binds a body to a library by bone name, samples animations, and composes
  whole sequences the way the engine's bone setup does (`accumulate`):
  - blend grids at the pose parameters, with the model's own grid spacing (pose keys)
  - per-bone weights
  - auto layers, weighted by the cycle or by a pose parameter (ramp, spline, cross-fade)
  - additive (`STUDIO_DELTA`) layers, in the bone's local frame for `STUDIO_POST`
  - `STUDIO_CYCLEPOSE` sequences, whose cycle comes from a pose parameter
  - layers are applied after the sequence's own pose
- `source/app/character_demo`: one converted character stands in front of the spawn on the
  ground, starts on an idle, and in walk mode SQUARE plays the next looping sequence and R
  switches colour variant / model. Pose parameters are neutral, except `move_x = 1`.
- `.vanm` version 2: per-sequence pose keys and cycle-pose parameter. `chrconv` reads both.
- `texture_cache`: `load_vtex_file` for textures outside the map's set.
- `deploy_vita.sh --chars`: uploads only the characters, their textures and the eboot.
- Tests:
  - `chr_test` (8 cases) adds three:
    - the runtime pose matches the converter's skinning
    - every looping hunter sequence composes to a full-size skeleton
    - layers go on top of the base pose (common `Sitting01` breathes)

### Fixed (task 14b)
- Character shaders are created as CG (`GL_CG_VERTEX_SHADER_EXT`); with the GLSL types the
  program failed to link on hardware.
- The hunter's `lunge_nav_idle_01` and `pounce_idle_01` collapsed into a blob at the floor. Their
  own animation is empty, with every bone weight 0, and their pose is entirely in layers. They are
  now composed: two in-flight leap poses, nearly identical in the data.
- Sitting, lying and leaning commons were frozen. Each is one held pose plus an additive
  "Idlenoise" layer, which the base pose was overwriting. They now breathe and sway (about 9–19
  degrees on the spine, neck and clavicles). `Crouch_Idle_Upper_KNIFE` is still in the data
  itself: no animated channel.

### Verified (task 14b, PS Vita 1000)
- 0.14.1: `common_male_tshirt_cargos`, `common_female_tshirt_skirt` and `hunter` render skinned
  and textured in the map.
  - 59.9 fps
  - pose 0.11–0.19 ms per frame, draw about 0.05 ms
  - 1.5 MB of VRAM for the characters
- 0.14.2: the hunter's lunge/pounce idles were confirmed on hardware.
- 0.14.3: sitting, lying and leaning commons breathe and sway on hardware. Of the looping
  sequences, only `Crouch_Idle_Upper_KNIFE` stays still, as in the data.

### Added (task 14c: infected animation runtime and spawner)
- `source/anim/animator`: playback for one instance, platform-independent.
  - From the model data, interpreted as the engine does:
    - activity -> sequence by weighted random choice, weight |activity_weight|
      (SelectWeightedSequence)
    - playback rate from the blended grid (Studio_CPS); looping sequences wrap, one-shots
      clamp and report finished
    - ground speed from the movement data, blended over the grid (Studio_SeqVelocity)
    - animation events fired once when playback crosses their cycle
    - cross-fades: the new sequence fades in over its `fade_in` on top of the previous one
  - Our choices:
    - one previous sequence is kept during a fade (a third change mid-fade drops the oldest)
    - the fade weight ramps linearly
- `source/game/infected`: the viewer's behaviour set. This is our own logic: the game's AI is
  code in `server.dll`, not data. It only chooses which activity to play.
  - Stand: idle for 3–8 s.
  - Wander: walk along a random heading for 4–10 s at the animation's ground speed. It stops at
    walls and drops, using collision with Source's NPC mask, which includes monster clips.
  - Alert: when the player comes within 300 units, plays an alert idle and turns to face them;
    calms down beyond 450.
  - Ambient: a quarter of spawns sit or lie, if the model has those activities.
  - One-shot clips (most common idles and walks) are re-picked when they finish.
  - Activity names are tried per state: the commons' `ACT_TERROR_*` first, then the generic `ACT_*`
    that the hunter uses.
  - Spawn spots: in line of sight at knee height, on a floor no steeper than 45°, with room for the
    hull.
- `source/app/infected_crowd`: loads every converted model and its libraries once. Up to 32
  agents share them; agents more than 3000 units away are despawned.
- Controls (walk mode): SQUARE spawns 4 infected ahead, cycling models with random colour variants;
  R removes them all. Respawn and map change also clear them. This replaces the 14b
  one-character demo.
- The overlay and perf log show the counts per state, AI / pose / draw ms, and events and footsteps
  fired.
- Tests: `infected_test` (8 cases):
  - weighted choice matches the weights
  - ground speeds: common walk 16.4, run 274.8, hunter walk 85.1 units/s
  - one-shot sequences finish on time
  - cross-fades start without a pop and end exactly on the new sequence
  - events fire once per pass
  - spawn spots
  - behaviour stays inside walls and on floors, and alerts and calms down
  - ambient agents stay put

### Verified (task 14c)
- Host: all 17 test suites pass.
- PS Vita 1000 (0.15.0):
  - 32 infected spawned and drawn at 59.9 fps
  - posing costs 9.1 ms per frame for 32 agents; behaviour 0.08 ms; drawing 0.85 ms
  - Problem: none walked. The alert radius (300) was larger than the spawn distance, so 29 of
    32 stayed in an alert idle. Replaced in 14e.

### Added (task 14e: clean-room infected AI on the game's navigation meshes)
- `docs/SPEC_infected_behaviour.md`: the behaviour specification, written without the game's
  code. Every rule is tagged with its source: the install's data, the public Source SDK 2013,
  observed gameplay, or our own choice.
- `nav` (converter): reads Valve `.nav` files, version 16 / 15. The L4D2 additions were measured
  on the install: a header name and 6 bytes per area. All 90 files in `maps/` and `update/maps/`
  parse (383,412 areas).
- `vmfconv` writes `<region>.vnav`: the map's own navigation mesh cropped to the region.
  - c1m1_rooftop: 46 areas
  - c1m4_saferoom: 30 areas
  - c2m1_highway_start: 419 areas
  - `--no-nav` skips it.
- `source/shared/vnav_format.h`, `vnav_reader.h`: the `.vnav` format and its validating reader.
- `source/game/navmesh`: finds the area under a point (via a grid), surface height, A* over area
  connections (no step up of more than 18 units), and waypoints on the shared edges.
- `source/game/infected`: the spec's state machine:
  - calm states: Idle, Wander along the nav mesh, Shamble, Sit, Lie
  - noticing the player:
    - always within 140 units
    - within 600 units if in view (70°) and in line of sight; half that when sitting or lying
  - React with the model's get-up / alert clip
  - Chase on the nav mesh, re-planned every 0.5 s
  - Attack with the real attack animations; no damage
  - Lost, when there is no path for 3 s
  - Falling with gravity, with a hard-landing clip
  - Agents push apart, so crowds do not stack.
  - The hunter chases with `ACT_RUN` and attacks with `ACT_TERROR_ATTACK`.
- The Vita loads `maps/<name>.vnav` with the map. The overlay shows calm / wander / chase /
  attack / lost counts and the nav area count. Spawned infected face random directions.
- `deploy_vita.sh --chars` also uploads `maps/*.vnav`.
- Tests: `infected_test` grows to 12 cases:
  - every installed `.nav` parses
  - the c1m1 crop finds areas and paths
  - a path goes through a gap in a wall
  - a common and the hunter notice, react, chase round a wall and attack
  - calm infected wander on the mesh
  - sitting infected get up when the player comes close

### Verified (task 14e, first build)
- Host: all 17 test suites pass.
- PS Vita 1000, c1m1_rooftop (`build/hwlog/log_task14e_1.txt`): 46 nav areas loaded. 32 infected
  spawned. By the end, 31 of the 32 were attacking the player.
  - behaviour 1.5–3.5 ms per frame, posing 8–13 ms, drawing 0.9 ms
- User report: commons looked at the player and attacked, but hunters did not face the player
  when attacking.

### Changed (task 14e, second build: game tuning from server.dll, gesture slot)
- With the user's permission, tuning facts were read from the install's `server.dll`. They are
  recorded in the spec with the tag [Bin]: default values, and what each behaviour compares
  them against. No code was copied, and the working notes stay out of the repository.
- `anim::Animator`:
  - a gesture slot: a sequence composed over the main one, with its own cycle;
  - a playback-rate multiplier.
- Hunter attack fix: its `ACT_TERROR_ATTACK` sequences are gesture wrappers (all-zero bone
  weights; the claw and an aim-matrix lean are in layers). Played full-body they turned it about
  90° from its facing. It now claws with the gesture over `ACT_IDLE`, facing the player.
- Behaviour, from the game's defaults:
  - seeing: within 500 units; always within 100;
  - hearing a moving player: within 500, or within 750 when coming straight at the infected;
  - sitting ×0.35 and lying ×0.15 attention;
  - alert time grows with distance: 0.5 s near, up to 5 s at 2500, ±25%;
  - punching starts within 10 units of the player's hull if the player is nearly still, and stops
    beyond 20;
  - commons swipe on the run (`ACT_TERROR_ATTACK` gestures) within 35, once per second;
  - commons run at 250 × a random 0.9–1.1, with the run cycle matched to that speed;
  - turning at 250°/s; gravity 1000; a landing clip above 200 units/s; agents push apart under 30.
- Tests: `infected_test` grows to 14 cases:
  - hearing and the alert time follow the game's values (0.65 s at 300 units, 1.48 s at 740);
  - the hunter claws with its gesture: the root twists up to 32° during the swing and returns
    to 0.

### Verified (task 14e, second build)
- Host: all 17 test suites pass.
- PS Vita 1000, c1m1_rooftop (`build/hwlog/log_task14e_2.txt`), version 0.16.1. User: "it looks a
  LOT more accurate to the game now".
  - 4 to 32 infected chased the player; 59.9 fps up to 20 of them.
  - With 32 on screen: 37–41 fps in the worst frames, posing 17.8–19.7 ms. That is for task 14d.
  - Known gap: when the player climbs onto something the nav mesh cannot reach without
    climbing, every infected goes to Lost and stays there (31–32 of 32 in the log). Infected
    climbing is not implemented yet.

## Task 15a: infected climbing

### Added
- `anim::root_motion`: a sequence's movement at a cycle, from its movement pieces (start and end
  speeds, as in the engine's Studio_AnimPosition).
- `navm::NavMesh::find_path` can use climbs: connections stepping up to `max_climb`, at extra
  cost. Their waypoints are flagged in `Path::climb`.
- `infected`: a Climb state.
  - A blocked chaser probes for a ledge ahead (18–168 units, room on top, headroom to rise).
  - It climbs with the model's `ACT_TERROR_CLIMB_<h>_FROM_STAND` clip, its position following
    the clip's root motion scaled to the ledge.
  - The hunter jumps up with `ACT_JUMP` instead.
- Chasers head straight at a player within 600 units when the mesh has no way there. Blocked for
  3 s with no ledge → Lost; while Lost they retry with climbs.
- Tests: `infected_test` grows to 16 cases:
  - the climb clips' root motion rises first, then ends on top: 24, 72 and 168 units;
  - a common and the hunter climb the 64-unit crate the player stands on and attack (3.7 s and
    2.5 s).

### Fixed
- The user's report: "The zombies don't know what to do if I jump up on anything." In
  `log_task14e_2` all 32 went Lost.

### Verified
- Host: all 17 test suites pass.
- Not yet run on the Vita.

## Task 15a, second build: getting round obstacles

### Fixed
- The user's report: "the zombies are getting stuck on the ac units a lot as well as the chair
  in the middle of the level."
  - The cause, measured on the converted c1m1_rooftop: the nav mesh routes through gaps narrower
    than its waypoints assume. A 13-unit hull clears the gap between the two AC units only at
    x 572–580, but the waypoint is at x 588. Agents hit the AC units head-on, and sliding along
    the wall cannot help with a head-on hit.
  - In one case a waypoint lies under an AC unit's body.
- `infected` path following:
  - a sidestep square to the heading that keeps to one side, then angled detours;
  - an unstick when the hull starts inside the world;
  - a progress watchdog that tries a climb after 1 s and re-plans after 3 s.
  - Infected that fall out of the world are removed.
- Rooftop simulation (a scratch harness, not in the repository): chases from 3 points in each of
  the 46 nav areas to 5 player positions.
  - Before: 18 of 138 chases stuck at the AC units and chair, for one player position.
  - After: none stuck at any of the 5 positions. The only non-arrivals are 6 spawns on nav areas
    below the region's geometry, which fall out of the world (now removed).
- Tests: `infected_test` grows to 17 cases. A common squeezes through a 36-unit gap whose
  straight line clips a block's corner (attacking after 2.2 s).

### Verified
- Host: all 17 test suites pass.
- Not yet run on the Vita.

## Task 16a: the game's filesystem and the one-step converter

### Added
- `docs/SPEC_filesystem.md`: the game's search paths, add-on mounting and `addonlist.txt`, the
  converter's output tree and what it does with each file type.
- `gamefs`:
  - add-ons mounted as the engine looks for them ([Bin] `engine.dll`): `addons/*.vpk`,
    `addons/workshop/*.vpk`, and folders with an `addoninfo.txt`;
  - order and enabled state from `addonlist.txt`; unlisted add-ons follow, by name, enabled;
  - add-ons go in front of every base search path, and disabled ones are never searched;
  - each mount records its label, output folder and `addontitle`;
  - `list()` and `read_from()` walk and read one mount, VPK entries and loose files.
- `vpk`: single-file VPKs (how add-ons ship), with all data inline after the tree.
- `l4d2vita-convert --game <install> --out <dir> [--no-addons] [--list]`: writes
  `l4d2vita/` to copy to `ux0:data/`:
  - `gameinfo.txt` and `addonlist.txt`, byte for byte;
  - `game/<search path>/...` and `addons/<add-on>/...`, keeping the game's paths;
  - text, script and data files copied byte for byte; heavy binaries listed as pending for the
    task that converts them; `.nuc`, program code and compiled D3D shaders excluded;
  - `convert_manifest.txt`: the mounts, then every file with its action.
  - Disabled add-ons are converted too, so they can be switched on without converting again.
- Tests:
  - `assets_test` gains `gamefs_addons_order_and_listing` (a synthetic install with base VPK,
    loose files, a VPK add-on, a workshop add-on, a disabled add-on and a folder add-on);
  - `convert_cli_addons` runs the converter end to end on that install.

### Verified
- Host: all 18 tests pass.
- On the user's install with its 168 workshop add-ons: 174 mounts, all add-ons enabled per
  `addonlist.txt`. 43,378 files copied (575.5 MB), 62,261 pending, 706 excluded, 265 unhandled
  (images, editor files, caches), 0 failures; 7 minutes, mostly reading from the G: drive.
  - Spot checks byte for byte: `gameinfo.txt`, `addonlist.txt`, a loose `.vcd`.
  - One VPK/loose conflict: `cfg/moddefaults_mac.txt` in `left4dead2`.
- The game's `path` command on the user's PC confirms the search-path order (spec section 1).
- Still [Pending]: the order between add-ons (`show_addon_load_order` listed none at the main
  menu), and VPK versus loose within one search path (not shown by either command).
- Nothing runs on the Vita yet: the Vita reads this tree in task 16c.

## Task 16b: maps from the user's own compiled maps

### Changed
- `vmfconv` is now `mapconv <map name | path.bsp>`. It reads only the user's `.bsp`:
  - finds `maps/<name>.bsp` through the game's search paths (add-ons with `--addons`, maps
    inside VPKs too);
  - applies the map's lump files `maps/<name>_l_<n>.lmp` (58 in `update/maps/`) as the engine
    does;
  - faces, displacements, lightmaps, collision, entities and static props all come from the map.
- The decompiled-map submodule `third_party/left4dead2_decompiled_maps` is removed. No Valve
  map content is in the repository any more.
- `tools/convert_test_maps.sh` converts the three test regions from the `.bsp`.

### Added
- `docs/SPEC_maps.md`: what is read from the map, each part referenced to the game's format.
- `bsp`:
  - displacements (`DISPINFO`, `DISP_VERTS`, `DISP_TRIS`), with Hammer's flags from `minTess`;
  - all static-prop fields of the version-9 record;
  - lump files (`parse_lump_file`, patches applied in `load`);
  - loading from memory;
  - the entity lump parsed into entities (`parse_entities`, `entity_map`), with static props as
    `prop_static` and brush entities given their compiled model's box.
- `disp::build_bsp`: a displacement from the compiled map, sharing the grid and triangle rules
  with the VMF builder.
- `bspmesh` draws displacements from the map with their lightmaps, replacing the matching
  against VMF sides.
- `vmap_writer` builds displacement collision from the map.
- `bsp_realdata_test` replaces `vmf_realdata_test`. It covers:
  - all 62 retail maps loading with their lump files;
  - c1m1 facts;
  - displacement seams;
  - region A mesh, materials and `.vmap`;
  - region clipping;
  - fog per region.

  `lightmap_test`, `props_test` and `movement_test` read only the `.bsp`.

### Fixed
- Fog volumes on compiled maps: the rooftop and saferoom pick their `fog_volume` controller
  again (with only the `.bsp`, they had fallen back to the master controller).

### Verified
- BSP against BSPSource's decompile, on c1m1, c2m1 and c5m3 (a scratch check, run before the
  submodule was removed):
  - all 1,652 displacements match: positions within 0.04 units, identical alphas and flags;
  - all 5,430 static props match by model, origin, angles and shadow flag.
- All 62 maps load, and all 16,306 displacements build. The sweep takes 179 s, mostly reading
  from the G: drive.
- The three test regions convert with identical vertex, triangle and draw counts. c1m4 is
  identical in size. Collision planes differ (c1m1 +2, c2m1 −52) because prop hulls now use
  the exact float angles.
- A whole map (c1m1) converts: 2.2 million triangles, an 80 MB `.vmap`, 2 min 40 s. That is too
  much for the Vita without PVS culling and prop LOD (task 16b-2).
- Host: all 18 tests pass.
- Not run on the Vita: the converted regions match the previous ones, but this build was not
  deployed.

## Task 17: the player, health and damage (version 0.19.0)

### Added
- `source/game/player.*`: the survivor the player controls. It holds:
  - movement and view angles;
  - permanent and temporary health, incapacitation and death, with the game's own rules ([Bin]
    `server.dll` defaults, `source/game/tuning.h`);
  - the view effects of a hit.
- `source/game/damage.h`: a damage event (amount, Source's damage type bits, attacker,
  direction).
- `source/game/tuning.h`, with all values [Bin] unless noted:
  - incapacitated health 300, draining 3/s; the third time down kills;
  - limping under 40 at 85 speed; survivor speed 210;
  - hits from behind do half; hits while down scale by difficulty;
  - a fall over 200 kills outright;
  - temporary health drains 0.27/s;
  - a hit slows you by 0.25 (duration [Ours] 0.5 s);
  - damage flash alpha 30 for 0.5 s;
  - claw kick ranges ±20.
- Movement uses `sv_accelerate` 5 and `sv_stopspeed` 75 ([Bin]) for the survivor.
- The camera has roll (the incapacitated view leans 20°, `survivor_incapacitated_roll`) and
  follows the survivor's eye (24 units while down).
- App, in walk mode:
  - L deals a test hit from an infected in front;
  - SELECT+L toggles player clips;
  - a health line in the overlay (health, temporary health, state, limp, last life, times
    downed, difficulty);
  - a red damage flash.
- `player_test`, 8 cases:
  - speed;
  - from-behind;
  - temporary health first, and its decay;
  - limp and slow-down;
  - going down, draining and dying, with the incap factor by difficulty;
  - the third time down;
  - hard falls;
  - flash and kick settling (peak 4°).
- `docs/SPEC_player.md` and the vertical-slice section in ROADMAP (tasks 17–23).

### Changed after the first Vita try (version 0.19.1)
- Infected punch a downed survivor low: `ACT_TERROR_ATTACK_LOW_CONTINUOUSLY` ([Data]
  `anim_common` sequences `AttackIncap_01` and `_03`; [Bin] the server registers the activity).
  They switch between the standing and low punch as the survivor goes down or gets up.
  `infected::Context::player_down`, set by the app from the player's state.
- Health is shown large at the bottom left in walk mode (HP, DOWN with incapacitated health,
  DEAD), on a dark box, in either overlay mode. The small overlay line stays.
- The log: test hits while down print incapacitated health, and a life change caused by a hit
  is logged ("player: ALIVE -> INCAPACITATED (hit)"). Before, only changes inside the update
  step were logged.
- `infected_test`: `commons_punch_low_at_a_downed_survivor`.

### Fixed (version 0.19.2)
- The overlay, health readout and damage flash disappeared whenever infected were on screen.
  The infected renderer left its shader program and vertex/index buffers bound. The overlay
  draws fixed-function from client memory, so it read garbage and drew nothing. This has been
  there since characters were added. `CharacterRenderer::end()` now unbinds them, and
  `debug_begin()` resets them too.

### Fixed (version 0.19.3)
- Lag on the Vita: frames of 300–1,600 ms whenever a line was logged. In the 0.19.2 run each
  spawned infected, each test hit and each 5-second perf line stalled the game, and every stall
  lined up with a log line. The log wrote each line synchronously from the game thread. Lines are
  now queued and written by a low-priority background thread every 100 ms. A crash loses at
  most the last ~0.1 s of log.
- The perf report adds "log io" (the slowest debug-console print and memory-card write since the
  last report, and any lines dropped), and every frame over 100 ms is logged as a "hitch".
  The perf line itself only covers its last half second.

### Verified
- On PS Vita 1000 (0.19.3, user's try): no stalls from logging. The slowest memory-card write
  was 9 ms (now off the game thread), debug-console prints 0.4 ms at most, nothing dropped. The
  only hitches were map loads (1.0 s at startup, 3.2 s switching to the 150-chunk map).
  Test hits, going down, hits while down and bleeding out to DEAD all worked. Frame rate:
  60 fps with up to 12 infected, 45–58 with 16–24, 35–45 with 32. Posing takes 15–20 ms with
  32, a little above the 11–17 ms in the 0.18.0 run (more of them chasing at once); pose
  performance is task 14d.
- Vita3K: 0.19.3 runs and the background writer works; the log arrives complete and in order,
  with nothing dropped.
- On PS Vita 1000 (0.19.2, user's try): the overlay, health and flash were back, but the game
  stalled at each infected spawn, hit and perf line.
- On PS Vita 1000 (0.19.1, user's try): the low punch log and hit logging worked. The overlay
  vanished with infected spawned (SQUARE) and came back when they were cleared (O). There was no
  red flash with infected present. Fixed in 0.19.2.
- On PS Vita 1000 (0.19.0, user's try): test hits took health 100 to 0 in steps of 10, then down
  at 0, hits while down, respawns. Two problems were reported: health hard to read while being
  hit, and no downed-attack animations. Both are addressed in 0.19.1.
- Host: all 19 tests pass, including `bsp_realdata_test`.

## Task 14d (first part): posing infected on three cores (version 0.20.0)

Approved by the user on 2026-12-03 ("Use the other cores"), after the start-up benchmark
showed no single slow step.

### Measured on PS Vita 1000 (0.19.4, 333 MHz)
- 32 running commons: pose 8.96 ms and skinning 2.12 ms on one core. Frame decoding alone was
  2.62 ms; the additive layers' `asinf`/`sinf` 0.52 ms. In play, with cross-fades and attack
  gestures, posing took 15–20 ms.
- Flush-to-zero made no difference: it is already on (fpscr `0x83000010`). The test build's
  switch for it was removed.

### Changed
- Posing is thread-safe. Its scratch memory moved from `static` arrays into
  `anim::PoseScratch`, one per thread. Callers that pass none use a shared default
  (`anim::default_scratch()`). The counters it keeps (`PoseCounters`) live there too.
- `plat::Jobs` (`source/platform/jobs.*`): two worker threads pinned to cores 1 and 2. The main
  thread moves to core 0 and joins in. Items are handed out from a shared counter.
- `InfectedCrowd::update` poses the infected in view across the three cores. Infected outside
  the view frustum are neither posed nor drawn ([SDK] the engine sets up bones only for models
  it draws). The visibility sphere, 60 units around mid height, is [Ours].
- The perf line and overlay show how many infected were in view and how many threads posed.
- A start-up `posebench` line times 32 running commons stage by stage, then pose plus skinning
  on one core and on every core.

### Verified
- Host: posing 32 agents on three threads gives skinning matrices bit-identical to posing them
  in turn. ThreadSanitizer reports no races. All 19 host suites pass.
- Vita3K: 0.20.0 starts three posing threads and runs the threaded benchmark. Its timings do
  not reflect hardware.
- PS Vita 1000 (333 MHz, `build/hwlog/log_14d_2.txt`): start-up benchmark, pose + skinning for
  32 is 11.18 ms on one core, 3.89 ms on three threads. In play with 32 chasing on three maps,
  posing took 4.1–5.8 ms with all 30–32 in view (was 15–20 ms), and the frame's CPU time
  10–12.8 ms. Frame rate was 52–60 fps with all 32 in view (was 35–45), and 60 fps when some were
  off-screen. The remaining drops are single missed vsyncs (max 33 ms) while the CPU stays under
  16.7 ms. They line up with about 200,000 infected triangles in view, so the GPU is the likely
  limit now. That is not yet measured. Hitches only at map loads; 8 minutes, clean exit.

## Task 14d (second part): GPU timing (version 0.20.1)

Approved by the user on 2026-12-03 ("Measure GPU, then LODs").

### Changed
- The perf line reports GPU time: `gpu A ms avg, M max (N samples)`. Every 30th frame drains the
  GPU first, then waits for the frame with `glFinish()` after submitting it. The wait is that
  frame's GPU time, assuming GXM starts the scene when it is ended. A sampled frame loses the
  CPU/GPU overlap and may miss a vsync, so expect up to about 2 fps less. [Ours] diagnostic.

### Found: the game's own LODs do not reduce the infected
- [Data] `common_male_tshirt_cargos`, `common_female_tshirt_skirt` and `hunter` have 4, 4 and 2
  LOD levels in `.dx90.vtx` (switch points 0/10/20/40 and 0/30). Every level has the same strip
  groups, with the same vertex and index counts, for every sub-model. The male torso, for
  example, is 2430 triangles at each level. The `.vvd` LOD vertex counts do fall (26332 to
  13895 for the male), but the VTX never references the extra vertices. Drawing a lower LOD
  would draw the same triangles, so it cannot cut GPU cost.

### Verified
- Vita3K: 0.20.1 runs and reports GPU samples. Its timings do not reflect hardware.
- PS Vita 1000 at default clocks (`build/hwlog/log_14d_3.txt`): the GPU is now the limit.
  - c2m1 start view, no infected (107k world triangles): GPU 14.2–14.5 ms, CPU 2.2 ms.
  - Same map, 32 in view: GPU 17.5 ms average (23.5 max), CPU 11 ms, 54 fps.
  - Third map, 21–32 in view (183k–248k world triangles): GPU 22–30 ms, 36–50 fps.
  - CPU time stayed under 11 ms throughout. Most of the GPU time is the world, not the infected.
- Target (user, 2026-12-03): the game shows at most about 30 commons on screen on PC and 25 on
  the Xbox 360. The Vita's CPU and GPU still run at their default clocks.

## Task 14d (third part): GPU breakdown (version 0.20.2)

Approved by the user on 2026-12-03 ("Yes, start there"). They asked for optimisations that
don't lower quality, and want the clocks raised only after those.

### Found
- [Data] The commons and the hunter have no flexes: no flex descriptors, controllers or rules,
  and no mesh flexes. Their faces are skeleton bones (`ValveBiped.Exp_Jaw`, `Exp_Eyebrows`,
  `Exp_Eyelids_Upper`, `Exp_LipsUpper`), which we already pose.

### Changed
- SELECT + R runs a GPU breakdown of the current view: 8 variants × 12 rounds, about 2 s, with
  flicker. Each frame drains the GPU and times one variant. The variants are: full; without
  infected; without props; without alpha-tested; without translucent; without the world; nothing
  (clear and overlay only); and full with only an 8×8 corner shaded (geometry cost). The log
  shows each variant's median and range, and the derived cost of each part. [Ours] diagnostic.
- `RenderTweaks::skip` (`SKIP_WORLD`, `SKIP_PROPS`, `SKIP_ALPHATEST`, `SKIP_TRANSLUCENT`); 0 in
  play.
- In walk mode, R removes the infected only without SELECT held.

### Verified
- Vita and host builds have no warnings. Vita3K: 0.20.2 starts and runs. SELECT + R was not
  pressed there.
- PS Vita 1000 at default clocks (`build/hwlog/log_14d_4.txt`), medians of 12 frames. The
  geometry-only figure is the full frame with only an 8×8 corner shaded.

  | View | Full | Infected | Props | Alpha-tested | Translucent | Whole world | Geometry only |
  |---|---|---|---|---|---|---|---|
  | c1m1 rooftop, 28 infected (176k tris), 133k world tris | 19.9 | 8.6 | 5.7 | 0.4 | 1.5 | 6.9 | 16.1 |
  | c2m1 highway, 24 infected (152k tris), 261k world tris | 29.5 | 9.6 | 15.2 | 7.3 | 0.7 | 16.2 | 20.7 |

  Clearing the screen and drawing the overlay alone takes 2.5 ms. In both views the GPU spends
  most of its time on geometry, not on pixels.
- Correction: the first run, at the c1m1 start with no infected, is invalid. Even "nothing"
  measured 15.3 ms, so `glFinish` was waiting for the display (vsync), not for GPU work. The same
  applies to 0.20.1's "14.5 ms for the map alone": a light frame's sample measures the display
  wait. Heavy frames, like the two in the table, measure GPU work.

## Task 14d (fourth part): 32 MB GXM parameter buffer (version 0.20.3)

Approved by the user on 2026-12-03 ("Yes, that order": the parameter buffer, then prop fading
and LODs, then vertex-cache order, then smaller vertex data).

### Changed
- `vglSetParamBufferSize(32 MB)` before `vglInitExtended` (vitaGL's default is GXM's 16 MB). A
  scene that overflows the parameter buffer is rendered in parts. Whether ours did is not
  known: GXM reports it only through Razor, which needs a devkit. The test is to run the GPU
  breakdown on the same views as 0.20.2. [Ours]

### Verified
- Vita build has no warnings. Vita3K: starts and runs. Its memory figures are not meaningful.
- PS Vita 1000 (`build/hwlog/log_14d_5.txt`): no gain. The c1m1 view with 29 infected (194k
  infected + 114k world triangles) took 19.94 ms. With 16 MB, a c1m1 view with 309k triangles
  took 19.9 ms. Free VRAM at start fell from 85.9 MB to 69.5 MB.
- Reverted in 0.20.4 (16 MB again).
- The new views confirm the infected's GPU cost: 10.0–10.7 ms for 27–29 in view (172k–194k
  triangles, about 0.36 ms each), with world views of 48k–114k triangles. Geometry only (8×8)
  was 12.6–15.9 ms of 18.1–19.9 ms.

## Task 14d (fifth part): infected GPU variants for the breakdown (version 0.20.5)

Approved by the user on 2026-12-03 ("Infected first"). At 25–30 infected in view the
infected are the largest GPU cost (about 10 ms). This version measures which lossless change is
worth making before making it.

### Found (host, from the converted models)
- Vertices per triangle (the floor for vertex shading): 0.59–0.67. The file's order (Valve's VTX
  strips) misses a 16-entry FIFO 0.89–0.93 times per triangle and a 32-entry FIFO 0.72–0.79
  times. Vertex-cache reordering brings that to 0.71–0.79 and 0.67–0.74.
- Bone influences: 1 bone for 1325 of 2404 vertices (male), 1341 of 2870 (female) and 4273 of
  6896 (hunter). By the most influences of any of its vertices, 35–53% of triangles need only
  one bone.

### Changed
- `source/shared/vertex_cache.h`: triangle reordering after Forsyth's published linear-speed
  method (our own implementation), plus a FIFO miss measure. Same triangles, same winding. The
  Vita builds a reordered index buffer per model at load (14–47 ms).
- The character renderer has two vertex-program variants for the breakdown only: one bone per
  vertex; and full skinning without normal, lighting or fog. It can also draw the reordered
  indices. In play: the file's order and the full program, as before.
- The GPU breakdown (SELECT + R) adds three variants with every infected drawn: vertex-cache
  order, one bone, unlit. It logs the time each one saves. 11 variants × 12 rounds, about 2.5 s.

### Verified
- Host: test `vertex_cache_reorder_keeps_every_triangle_and_its_winding` (the male common's two
  meshes: same triangle set and winding, FIFO-16 0.888 to 0.735 and 0.928 to 0.790). All 19
  suites pass.
- Vita3K: all three programs compile and link. The reordered buffers build (FIFO-16 0.896 to 0.739,
  0.901 to 0.754, 0.886 to 0.711).
- PS Vita 1000 (`build/hwlog/log_14d_6.txt`): four views with 31–32 infected in view
  (203k–215k infected triangles). Medians, in ms:

  | View | Infected cost | Saved by vertex-cache order | One bone (upper bound) | No lighting/fog |
  |---|---|---|---|---|
  | c1m1, 130k world tris | 9.0 | 1.54 | 2.63 | 1.84 |
  | c1m1, 113k world tris | 12.0 | 2.79 | 3.91 | 2.43 |
  | c2m1, 215k world tris | 12.6 | 2.51 | 3.52 | 2.08 |
  | c2m1, 48k world tris | 11.9 | 2.63 | 3.76 | 2.44 |

  The first view's samples were spread widely (full 13.0–23.7 ms), so it is the least reliable.
  Vertex-cache order saves about 2.5–2.8 ms (about 22% of the infected's cost) and changes
  nothing on screen. Building the order on the Vita took 128–435 ms per model at start-up, so it
  belongs in the converter.

## Task 14d (sixth part): infected in vertex-cache order, 1–3 bone programs (version 0.21.0)

Approved by the user on 2026-12-03 ("Yes, both").

### Changed
- The converter (`build_vchr`) splits each model mesh by the most bone weights any vertex of a
  triangle uses (1, 2 or 3). It writes up to three `VchrMesh` entries per mesh, with
  `VchrMesh::bones` (previously `reserved`; 0 = up to 3, so older files still load). Each entry's
  triangles are in vertex-cache order (`source/shared/vertex_cache.h`). Same triangles, same
  winding. The reader rejects a mesh with a vertex weight past its `bones`.
- The character renderer compiles three skinning programs (reading 1, 2 or 3 bones) and draws
  each mesh with the one its `bones` names. The skipped terms are weights of 0, so the picture
  is the same. Per-frame uniforms are set on all three; the bone palette is uploaded once per
  program per character. The load-time reorder and the breakdown's one-bone and unlit variants
  are gone.
- Temporary, for one comparison: each model also builds a merged copy at load (one draw per
  material, 3 bones, vertex-cache order). The GPU breakdown times it as "infected unsplit, 3
  bones" against the split meshes, because splitting costs vertex reuse at the seams. On host,
  FIFO-16 misses for the male common were 3313 unsplit in the file's order, 3220 split and about
  2770 unsplit reordered. The hunter's were 10369 and 9061, split.
- Converted models must be regenerated (`chrconv`). The three were reconverted here and deployed.

### Verified
- Host: `vchr_meshes_split_by_bone_count_keep_every_triangle` (male common and hunter: same
  triangle set and winding, every split non-empty, fewer FIFO misses) and the reader's weight
  check. All 19 suites pass.
- Vita3K: the three programs link; the reconverted models load (6, 6 and 3 meshes). The infected
  were not looked at there.
- PS Vita 1000 (`build/hwlog/log_14d_7.txt`), four views with 28–32 infected in view:

  | View | Infected, split by bone count | Unsplit, 3 bones |
  |---|---|---|
  | c1m1, 32 in view | 7.94 ms | 7.90 ms |
  | c1m1, 31 in view | 9.72 ms | 9.41 ms |
  | c2m1, 28 in view | 8.94 ms | 8.82 ms |
  | c2m1, 32 in view | 9.63 ms | 9.84 ms |

  The split saves nothing: the cheaper programs are cancelled by vertices shaded twice at the
  seams and by the extra draws. Both versions are in vertex-cache order. The infected now cost
  7.9–9.7 ms for 28–32 in view, against 9.0–12.6 ms in 0.20.5.

## Task 14d (seventh part): infected in vertex-cache order only (version 0.21.1)

### Changed
- The converter writes one mesh per model mesh again, in vertex-cache order, with
  `VchrMesh::bones` = 3. The renderer has one skinning program again. The split, the three
  programs and the merged comparison are removed.
- The models were reconverted and deployed.

### Verified
- Host: `vchr_meshes_in_vertex_cache_order_keep_every_triangle` (same triangles and winding, one
  mesh per model mesh; FIFO-16 misses 3313 to 2770 for the male common, 10369 to 8318 for the
  hunter). All 19 suites pass.
- Vita3K: starts; the program links and the three models load (2, 2 and 1 meshes).
- PS Vita 1000 (`build/hwlog/log_14d_8.txt`), play with 32 infected:
  - c1m1 with all 32 in view: 54–58 fps; GPU 18–19.5 ms average; CPU 10.8–12.4 ms.
  - c2m1 highway with 32 in view: 42–48 fps; GPU 24–27 ms; 130k–230k world triangles.
  - A breakdown on the highway (196k world triangles): props 12.5 ms, alpha-tested 6.5 ms,
    whole world 14 ms. The long open views are now limited by the map's props.
  - No crash; hitches only at map loads, plus one of 115 ms.

## Task 14d (eighth part): clock readout (version 0.22.0)

The user chose to try higher clocks first (2026-12-03). They raise the clocks themselves with
their own tool (up to 500 MHz CPU), so the game only reads them.

### Changed
- At start, the log records `clocks at start: cpu / bus / gpu / xbar` MHz. Each perf line has
  `clocks c/b/g/x`. The overlay's top line shows CPU/GPU MHz, refreshed twice a second.
  `ScePower_stub` is linked (VitaSDK).
- An in-game clock switch was built first and dropped before anyone tried it: setting clocks
  from the game could fight the user's own tool.

### Verified
- Vita3K reports 444/222/222/166 (its own values, not the Vita's). The Vita build has no
  warnings.
- PS Vita 1000 (`build/hwlog/log_14d_9.txt`): the game starts at 333/222/111/111. The user
  raised the clocks during play to CPU 500, bus 222, GPU 222, crossbar 166.
  - c1m1 with 24–32 infected in view: 59.9 fps; GPU 10–12 ms; CPU 6–8 ms.
  - c2m1 highway with 24–32 in view (137k–265k world triangles): 59.9 fps on every perf line;
    GPU 12–14 ms average, 15 ms max; CPU 6–8 ms. At default clocks: 42–48 fps, GPU 24–27 ms.
  - Breakdown on the highway (238k world and 215k infected triangles): full 14.2 ms, was 29.5 ms
    at default clocks in a similar view. Infected 4.9 ms; props 5.4 ms.
  - With vsync off and no infected: 188–271 fps.
  - One dip to 57.9 fps (one 47 ms frame) while spawning; hitches only at map loads.

## Fourth-core test (version 0.22.1)

Asked for by the user on 2026-12-03 ("try utilizing all 4 cores of the vita if possible and
beneficial").

### Changed
- `plat::Jobs` can start a third worker on core 3 (`SCE_KERNEL_CPU_MASK_SYSTEM`, which the SDK
  calls system-reserved), and `set_active(n)` limits how many workers a loop uses.
- The start-up posebench times 32 poses on 2, 3 and (if started) 4 threads: average and worst of
  60 runs each. Play uses the core-3 worker only if it is at least 5% faster on average and no
  more than 10% slower at its worst. [Ours]
- Commit 83819a4 holds task 14d.
- `docs/DESIGN_whole_maps.md`: the design for task 16b-2, for approval.

### Verified
- Vita3K: no thread starts on core 3; posing uses 3 threads. Hardware not yet tried.

## Task 16b-2 phase A: whole maps and PVS culling (version 0.23.0)

The design in `docs/DESIGN_whole_maps.md` was approved on 2026-12-03 ("Approve, start phase A").
This build also carries the fourth-core test above.

### Added
- `.vmap` version 8 carries visibility, each item from the compiled map [SDK]:
  - the BSP nodes (`VisNode`: plane and two children), for finding the camera's leaf;
  - one cluster per leaf;
  - the `LUMP_VISIBILITY` bytes, unchanged;
  - each chunk's cluster list (`Chunk::first_cluster`, `cluster_count`; 0 = always drawn).

  Version 7 files are rejected: reconvert.
- `vmap_reader.h` validates the visibility data (tree children, leaf clusters, PVS row
  offsets, chunk lists). It also has the queries `vis_find_leaf`, `vis_cluster`,
  `vis_pvs_row` (zero-run decoding) and `vis_chunk_visible`.
- Converter: `bsp` parses `LUMP_VISIBILITY`, `LUMP_LEAFFACES`, the leaves' clusters and face
  lists, and the static props' leaf lists. New functions: `pvs_row`, `face_clusters`,
  `leaves_in_box`, `leaf_clusters`.
- Each drawn face gets a cluster set. A chunk's list is the union of its faces' sets.
  - World faces: the clusters of the leaves listing them [SDK].
  - Brush entities: the leaves their model's bounds touch, as the engine links entities [SDK].
  - Static props: their compiled leaf list [SDK]. Other props: the leaves their bounds touch.
  - Displacement triangles: the leaves their bounds touch, grown by 1 unit. A displacement's
    base face is in no leaf, so this rule is ours and conservative. [Ours]
- `mapconv` prints the clusters, the faces left without one, and the chunks drawn always.
- `WorldRenderer` skips chunks outside the camera cluster's PVS. The row is decoded only when
  the cluster changes. A camera in no cluster sees everything, as in the engine.
  - SELECT+DOWN turns PVS culling off and on, for comparison.
  - The perf line and overlay show the chunks culled, the camera's cluster, and `NOPVS`.
- Whole-map conversions (`mapconv c1m1_hotel --no-props`, `mapconv c2m1_highway --no-props`).
  Props come in phase B.
- Tests:
  - `vmap_test`: `pvs_rows_decode_zero_runs` and `no_bsp_means_no_visibility`.
  - `bsp_realdata_test`: `c1m1_visibility`, plus visibility checks in the c1m1 region round
    trip (tree and row identical to the map's; every chunk has clusters).

### Measured on the host
| | c1m1_hotel whole | c2m1_highway whole |
|---|---|---|
| `.vmap` | 3.0 MB | 5.5 MB |
| Textures | 22.3 MB | 17.0 MB |
| World triangles | 28.5 k | 30.8 k |
| Chunks | 175 (1 always drawn: 2 faces of an entity outside the world) | 596 |
| In the PVS, averaged over every cluster with geometry | 27.7% of chunks, 32.5% of triangles | 23.2% of chunks, 32.5% of triangles |

For the existing regions, the PVS keeps 82% (c1m1 rooftop), 90% (c1m4 saferoom) and 94%
(c2m1 highway start) of triangles, averaged the same way.

### Verified
- Host: all 19 suites pass (ctest).
- Vita3K (version 0.23.0):
  - the rooftop loads with its visibility (1,812 clusters, PVS 508 KB);
  - whole c1m1 loads (175 chunks, 1,993 draws, 96 textures, 22.9 MB) and runs. At the spawn,
    4 of 175 chunks are drawn and the camera is in cluster 1295.
  - Map switching and the PVS toggle were not exercised in Vita3K.
- Hardware: deployed, not yet tried.

## Fourth core removed (version 0.23.1)

### Observed on PS Vita 1000 (0.23.0, `build/hwlog/log_16b2_1.txt`)
- The core-3 worker started. Posing 32 took:

  | Threads | Average | Worst |
  |---|---|---|
  | 3 | 3.89 ms | 4.02 ms |
  | 4 (incl. core 3) | 3.15 ms | 5.05 ms |

  The rule kept 3 threads for play.
- About 2 s after that test, still during texture loading and before any frame was drawn,
  the whole system slowed:
  - texture loading took 21.9 s (2.5 s in 0.22.0);
  - frames took 400–1,000 ms of main-thread time;
  - log writes took up to 1.5 s.
- This lasted about 4 minutes, at 333/222/111/111 MHz. It ended when the user's
  500/222/222/166 MHz overclock took effect.
- From then on: 59.9 fps on the saferoom and across whole c2m1 (PVS on and off), with CPU at
  1.3–3.7 ms.

### Changed
- `plat::Jobs` no longer starts a worker on core 3; workers run on cores 1 and 2 as in 0.22.0.
  Nothing has shown the core-3 worker caused the slowdown. It is the only runtime change
  that runs before textures load, so it goes first. [Obs]

### Verified on PS Vita 1000 (0.23.1, `build/hwlog/log_16b2_2.txt`)
- Posing used 3 threads.
- No slowdown in 400 s, at 500/222/222/166 MHz and at 333/222/111/111 MHz (from 77 s to
  330 s). At the default clocks:
  - whole c1m1 held 59.9 fps, with CPU at 5–9 ms and PVS culling up to 84 chunks;
  - the c2m1 highway start (with props) ran at 50–60 fps with 32 infected.
- Overclocked, whole c2m1 with 32 infected held 59.9 fps, with CPU at 5.5–9.3 ms.
- Texture loads took 1.6–3.4 s, except one. Loading whole c2m1 at 359–385 s took 25.9 s, and
  log writes reached 507 ms during it. The log is written by its own thread, so the memory
  card itself was slow then. The cause is unknown.

## Texture read timing (version 0.23.2)

### Changed
- The texture summary line also gives the time spent reading files and the slowest single
  read, so a slow load shows whether the memory card is the cause.

### Verified
- Builds (Vita and host). Hardware: deployed, not yet tried.

## Task 16b-2 phase B: instanced props (version 0.24.0)

The user asked for this on 2026-12-03 ("Commit, then phase B").

### Added
- `.vmap` version 9 stores props once per model and skin, as `PropModel`, `PropVertex`
  (model-space position and UV, 20 bytes), prop indices and prop draws. Each placement is a
  `PropInstance` holding:
  - a 3×4 transform and world bounds;
  - its own baked colours (`prop_colors`, one RGBA8 per model vertex);
  - its clusters;
  - its fade keys unchanged ([SDK] `fademindist`, `fademaxdist`, `fadescale`; used in
    phase C);
  - a translucency flag.
- The reader validates every prop range and index, and `vis_clusters_visible` serves both
  chunks and instances.
- Converter:
  - `props::Options::instances` collects models and instances in place of baked faces.
    Models over 65,536 vertices would still be baked; none were found.
  - Each model's triangles are merged per material and put in vertex-cache order (same
    triangles and winding).
  - Instances are the default in `mapconv`; `--baked-props` keeps the old path for
    comparison.
- `WorldRenderer` draws instances in the opaque, alpha-tested and translucent passes.
  - Instances are culled by frustum, far clip and PVS, then sorted by model.
  - Translucent ones are drawn far to near.
  - Each model has one vertex buffer and each instance one colour buffer. Each instance sets
    `uMVP` = view-projection × its model matrix.
  - Props draw in the textured and material views only (they have no normals).
- The perf line shows props drawn, props culled by PVS, prop draws and prop triangles. Free
  memory is logged after every map load.
- Tests:
  - `vmap_test`: `instanced_props_roundtrip` (merged parts, transform, colours, fade, bounds,
    and two kinds of corruption rejected).
  - `bsp_realdata_test`: `instanced_props_match_baked`. Of the c1m1 rooftop's 148,227
    instanced triangles in world space, 148,077 match a baked triangle exactly and 62 more
    within 0.25 units. Baking drops the rest when welded vertices collapse them.

### Measured on the host
| | c1m1 rooftop | c1m4 saferoom | c2m1 highway start | c1m1 whole | c2m1 whole |
|---|---|---|---|---|---|
| `.vmap` baked | 6.4 MB | 2.4 MB | 15.7 MB | about 78 MB (est.) | about 150 MB (est.) |
| `.vmap` instanced | 3.8 MB | 1.2 MB | 6.8 MB | 23.6 MB | 42.8 MB |
| Placed props (models) | 165 (61) | 44 (26) | 126 (44) | 2,115 (238) | 2,393 (262) |
| Prop colours | 0.6 MB | 0.3 MB | 1.6 MB | 8.6 MB | 16.5 MB |

### Verified
- Host: all 19 suites pass.
- Vita3K (0.24.0):
  - the rooftop runs, drawing 31 of 165 props at the spawn (35.6 k triangles; the baked
    file drew 107 k there);
  - whole c2m1 loads: 2,393 instances, 259 textures totalling 49.8 MB.
  - The picture could not be looked at in Vita3K this time.
- PS Vita 1000 at 500/222/222/166 MHz (`build/hwlog/log_16b2_3.txt`):
  - all five maps load and hold 59.9 fps;
  - on whole c1m1 and c2m1, CPU is 2–12 ms; PVS culls up to 976 props at a time;
  - the user: "works great".
  - Load times: whole c1m1 about 10 s and whole c2m1 about 13 s, two-thirds of it texture
    reads.
  - Memory is nearly full:

    | | Textures | Video memory left |
    |---|---|---|
    | Whole c1m1 | 260 (50.9 MB) | 818 KB |
    | Whole c2m1 | 259 (49.8 MB) | 72 KB; it spilled into system RAM (43.6 MB left) |

## Task 24: map scripting (version 0.25.0)

The user asked for this on 2026-12-03: c1m1's elevator had no script, so the lower floors
could not be reached. Design: `docs/DESIGN_entity_io.md` (section 5 lists the decisions made
while implementing).

### Added
- `.vmap` version 10:
  - `entities`: the map's entity lump, byte for byte, after its `_l_<n>.lmp` lump files.
  - `brush_models`: each brush entity that can move, toggle or be used, kept apart from the
    static world (movers, triggers, and named or parented static brush classes). Each has its
    own chunks (always drawn, frustum-culled) and every brush of its BSP model, with its own
    contents, placed at the entity's spawn origin.
  - `PropInstance.entity` (the prop's lump index) and `PROP_START_DISABLED`. Entity props
    with `StartDisabled 1` are now converted, hidden, instead of dropped.
- Converter: `bsp::Map::model_brushes`, `bspmesh::brush_entities`, the `entities (v10)` line
  in `mapconv`. Whole c1m1: 331 brush models (121 triggers), 416 entity props. Whole c2m1: 81
  brush models, 350 entity props.
- `source/game/entities.*` runs the lump on the Vita with Source's input/output model
  ([SDK]):
  - outputs (ESC- or comma-separated), a timed event queue, `!activator` / `!caller` /
    `!self` / `!player`, `*` wildcards, classname targets;
  - `Kill`, `KillHierarchy`, `FireUser1`–`4`, `AddOutput`;
  - classes: `logic_auto`, `logic_relay`, `logic_timer`, `logic_case`, `math_counter`,
    `logic_director_query` (no director yet: the low end of its range [Ours]),
    `point_template`, `func_button`, `func_movelinear`, `func_door`, `func_elevator`
    ([Bin] `elevator_movedelay` 0.75 s), `func_brush`, `func_wall_toggle`,
    `func_illusionary`, `func_breakable` (`Break`), `trigger_once`, `trigger_multiple`,
    `trigger_hurt`, `trigger_push`, `prop_dynamic` (`Enable` / `Disable`),
    `filter_activator_team`;
  - parenting (translation), so the elevator's doors, buttons, clips and props ride with it;
  - every other input is counted and listed in the log ("not acted on") on map change,
    respawn and exit.
- Collision: brush models are traced at their current offset and only while solid; ones that
  never move stay in the grid. `Trace.model` and `move::State::ground_model`. The player
  rides the model it stands on.
- Rendering: hidden brush models are skipped, moved ones drawn with their own `uMVP`; entity
  props move and hide with their entity.
- Controls: CIRCLE uses (view ray up to 96 units [Ours], or the nearest usable within the
  [Bin] `z_use_tolerance` 0.82 cone); SELECT+CIRCLE respawns and restarts the map's scripts.
  CIRCLE still respawns when dead or flying.
- `entities_test`: three I/O cases on hand-written lumps, and c1m1's elevator on the converted
  map. The player stands in the car, the button unlocks, use presses it. The car takes the
  player down 1,280 units to `stop1`. The bottom button unlocks and is pressed by the relay
  after 60 s, the bottom doors open to 0.9, and the player walks out onto the lobby floor.

### Fixed
- The Vita link failed in `vita-elf-create` ("segment 1 overlaps") once the code grew: the SDK
  script starts data at the next 64 KB boundary, leaving 2,208 bytes where the tool needs
  about 3.3 KB. `source/CMakeLists.txt` now links with the SDK's own default script (read from
  the linker at configure time) plus an 8 KB gap.

### Changed
- `bsp_realdata_test` `instanced_props_match_baked`: the rooftop's 3 start-disabled props are
  set aside before comparing with baking.
- Maps converted before this version are rejected ("unsupported version"); reconvert with
  `mapconv` or `tools/convert_test_maps.sh`.

### Verified
- Host: all 20 suites pass (`entities_test` new).
- Vita3K (0.25.0), whole c1m1:
  - the map loads; 1,894 entities, 331 brush models and 416 entity props start in 58 ms;
  - the player spawns on the ground, and it ran 30 s without faults.
  - The elevator was not played in Vita3K (its window cannot be driven from here).
- PS Vita 1000 (`build/hwlog/log_24_1.txt`): the user played c1m1 from the start to the
  safehouse, through the elevator, at 59.9 fps. Entities start in about 180 ms.

## Task 24b: doors, glows and the game instructor (version 0.26.0)

The user asked for this on 2026-12-03, after reaching c1m1's safehouse on the Vita: no hint
showed at the elevator button or at the bottom doors, and doors did not open. Design:
`docs/DESIGN_entity_io.md` section 6.

### Added
- Rotating doors ([SDK] rules): `prop_door_rotating` (and `_checkpoint`) and
  `func_door_rotating` open on use or input, turn at their speed about their hinge, away from
  the player when both ways are allowed [Ours], close on use where the flags say so, return
  after `returndelay` / `wait`, and fire their outputs. Locked doors fire `OnLockedUse`.
- Door collision: each door's `.phy` hulls are an entity model (`BM_PROP`) that turns with the
  door. Whole c1m1: 30 door hull sets.
- Entity transforms: brush models, props and their children now turn as well as move
  (rows {R|t}). Collision re-planes moved brushes; the renderer draws and culls them with
  their transform; the player rides where the spot under the feet has gone.
- Glows: `StartGlowing` / `StopGlowing` and `glowstate` on `prop_dynamic`, drawn as an
  outline seen through walls (stencil). `rendermode 10` props are not drawn but can glow, as
  c1m1's bottom elevator doors do. Colour [Ours] (see Known issues).
- The game instructor (`source/game/instructor.*`), from the game's own
  `scripts/instructor_lessons.txt` and `resource/left4dead2_english.txt` (250 lessons, 299
  captions): open, close, success and update rules with the lessons' variables and
  operators, instance types, limits, timeouts and ranges. Game events come from
  `info_game_event_proxy`, use (`player_use`) and `entity_visible`. Hints are drawn at their
  target on screen, or at the screen edge, with `+use` shown as `[O]`.
- `gamefile` (converter): copies game files byte for byte; `tools/convert_test_maps.sh`
  copies the two instructor files.
- Tests: `entities_test` checks the elevator panel and bottom-door glows and the "Pry open
  the doors..." / "Be ready to fight the horde" hint; a new case turns a real c1m1 door on use
  (hull and hint "Open/close door" included) and closes it again.

### Changed
- `ModelState` / `PropState` hold a transform instead of an offset.
- Doors are no longer left out of collision when the map has an entity runtime; without one
  (baked builds, tests) they still are.

### Verified
- Host: all 20 suites pass. `entities_test` covers the elevator glows and hints and a real
  c1m1 door (entity 146: hint shown while looking at it, opened 90° away from the player,
  doorway clear, closed again on use).
- Vita3K (0.26.0), whole c1m1: loads, glow program links, instructor loads in 68 ms,
  entities start in 93 ms; ran without faults. A hotel-room door was seen drawn opened.
  The elevator hints and glows were not checked in Vita3K.
- PS Vita 1000: the eboot, c1m1_hotel.vmap and the two instructor files are uploaded; not yet
  played.

## Task 24b, continued: upright doors, prop light and the game's hint look (version 0.27.0)

The user's report on 0.26.0 (hardware, 2026-12-03): doors open and close, but they were drawn
lying on the floor and too bright, and the hints did not look like the game's.

### Fixed
- Doors lying on the floor: animated models (no `STUDIO_STATIC_PROP` flag) have their `.vvd`
  vertices in bind space; metal_door_112's root bone turns x->y->z->x in its reference
  animation. The converter now poses such models with sequence 0, frame 0 (`props.cpp`
  `apply_default_pose`). c1m1's doors: 111 tall, 54 wide, 8 thick.
- Doors too bright: props without baked `.vhv` colours were lit by the ambient cube times a
  calibration of up to 30x. They are now lit as the engine lights models [SDK]: the leaf's
  ambient samples (blended by inverse squared distance [Ours]) plus the world lights
  (`LUMP_WORLDLIGHTS(_HDR)`, versions 0 and 1) the prop's cluster can see and has a line of
  sight to (16 units of slack for lights inside fittings [Ours]); skylights only where a ray
  towards the sun reaches a sky brush. Falloff 1/(c + l d + q d^2), spot cones, surface lights.
  Measured against baked static props: rooftop 0.95 and c2m1 highway ~0.85 (baked / engine as
  drawn), whole c1m1 2.3 (indoors darker). So each engine-lit prop is scaled by the median of
  the baked/engine ratio of baked static props within 400 units (at least 3), else the map's when measured on 20 or more (else 1),
  clamped 0.5..4 [Ours]: a door matches the furniture around it.

### Added
- Hints in the game's look [Data]: the lesson's `onscreen_icon` / `offscreen_icon` from
  `scripts/mod_textures.txt` (sheet `vgui/hud/iconsheet`), the key cap `icon_key_generic` for
  the binding, the caption in clientscheme's `InstructorTitle` font (Trade Gothic Bold, the
  face it names for screens that are not high definition) with its drop shadow, no background
  (`Locator.res` gives `LocatorBG` no image), `caption_color`. Off screen: the offscreen icon
  at the edge with `icon_arrow_plain` turned towards the target. Hints fade in and out.
- `hudconv` (converter): copies `mod_textures.txt`, converts the icon sheet, and rasterises the
  font from the game's own `.vfont` (Valve's wrapper decoded [Obs]; a TrueType reader and
  anti-aliased rasteriser in `ttf.cpp`) into `fonts/instructortitle.vfnt` plus an atlas.
  `tools/convert_test_maps.sh` runs it.
- `source/render/hud_draw.*`: icon sheets, fonts and batched screen-space quads.

### Verified
- Host: all 20 suites pass. Converter: c1m1's doors come out upright (bounds 8 x 54 x 111);
  baked / engine ratio rooftop 0.95, c2m1 highway region 0.84, whole c2m1 1.37, whole c1m1
  2.34 (before the neighbour match). `hudconv`: 211 icons, Trade Gothic Bold from TGB.vfont at
  20 px, 104 glyphs.
- Vita3K (0.27.0), whole c1m1: the icon table and font load; it ran without faults. No hint
  was looked at (the emulator's window cannot be driven from here).
- PS Vita 1000: the eboot, all converted maps, the font, the icon sheet and
  `mod_textures.txt` are uploaded; not yet played.

## Task 19a: infected hurt the player and block them; body piles (version 0.28.0)

The user's report on 0.27.0 (hardware, 2026-12-03): it looks good; the piles of dead bodies
had the wrong texture. They asked for the rest: infected hurting the player plus collision,
pistol and shove, zombie damage and breakable glass, the health bar, and fire.

### Added
- Claw hits [Bin]: the attack animations' `AE_ATTACK_HIT` events (Melee_01: 21 over 20.9 s)
  are the hits; each reaches the player within `z_attack_max_range` (20) of the hull, the range
  server.dll's hit handler reads. Damage, from server.dll's claw damage routine: 1 times 1 / 2
  / 5 / 20 (Easy / Normal / Advanced / Expert), at least 1; `z_attack_incapacitated_damage`
  (10) on an incapacitated survivor. The player's own rules (from behind x0.5, incapacitated
  factor, slow-down, view kick, flash) were already in place (task 17). The log sums the hits
  on each perf line ("claws: ..."). The L button's debug hit stays.
- Infected block the player [Ours]: after moving, the player is pushed out of each infected's
  upright hull, only as far as a hull trace against the world allows.
- `infected_test`: a punching common lands 16 hits in 20 s; none once the player is out of
  reach; the damage table.

### Fixed
- Dead body piles (`models/deadbodies/*`) drawn in flat purple and yellow: their materials use
  the Infected shader (luminance + skin mask coloured from `$gradienttexture`). The map
  converter now bakes them like the character converter, with each material's own rows
  `$skintintgradient` (skin, 0-7) and `$colortintgradient` (clothes, 8-15) [Data].

### Verified
- Host: `infected_test` passes (16 claw hits in 20 s). Baked body textures checked by eye
  (decoded to PNG). Vita build links.
- PS Vita 1000: eboot, c1m1 and the 72 baked body textures uploaded; not yet played.

## Task 18 and 19: the pistol, shove, infected damage and death, breakable glass, the health panel (version 0.29.0)

The user's report on 0.28.0 is still to come; this continues their list (pistol and shove,
zombie damage and breakable glass, the health bar, fire).

### Added
- The pistol (`game/weapon`, host-tested): rules from the game's `scripts/weapon_pistol.txt`
  [Data], read on the Vita at start-up: damage 36, range 2500, damage x 0.75 per 500 units,
  0.175 s between shots, 15 rounds, 0.5 s deploy, 2 degrees of kick per shot, spread 1.5 at
  rest + 1 per shot (max 30, decays 5 per second), more when moving or in the air. One shot
  per press. Reloads last as long as the viewmodel's reload sequences (1.70 s, 2.03 s empty)
  [SDK]; an empty pistol reloads by itself [Ours].
- Shove [Bin]: `z_gun_swing_interval` 0.7 s apart, `z_gun_swing_duration` 0.2 s, reach
  `z_gun_range` 75; infected within 45 degrees of the aim [Ours] are staggered with the clip for
  the push direction (ACT_TERROR_SHOVED_BACKWARD / FORWARD / LEFTWARD / RIGHTWARD) for
  `z_gun_stun_duration` 1.25 s, moved away along the push, then back to the chase. A swing in
  progress is cut off.
- The first-person view (`app/viewmodel`): `v_pistolA` with the Gambler's arms
  (`v_arms_gambler_new`, the c1 survivor's), the arms' bones following the pistol's by name
  [SDK bone merge]. Deploy, idle, fire, the last shot (`fire_last`), reload, empty reload and
  shove animations. Field of view `cl_viewmodelfovsurvivor` 51 against `cl_fov` 90 [Bin
  client defaults], drawn over the world. `chrconv --dir weapons` writes them to `weapons/`.
- Shots: from the eye along the view (with the kick), spread as a uniform cone [Ours], against
  the world (`MASK_SHOT`), the infected's hitboxes and breakable props. Hitboxes [SDK]: the
  model's hitbox set 0 (now in `.vchr`, 23 boxes on a common), tested against this frame's
  posed bones. A bullet stops at the first infected [Ours; the script's penetration fields are
  not used yet].
- Infected damage and death [Bin]: `z_health` 50; a head hit (hit group 1) kills a common;
  other hits are multiplied by `z_non_head_damage_factor_<difficulty>` (Easy 2, Normal 1,
  Advanced 0.75, Expert 0.5). The dead play ACT_TERROR_DIE_FROM_STAND or
  ACT_TERROR_DIE_WHILE_RUNNING, stop blocking, and are removed 20 s after the clip [Ours]. A
  wounded calm infected turns on the shooter [Ours].
- Breakable glass: props take their health from the model's `prop_data` and
  `scripts/propdata.txt` [Data] (the hotel windows: base Glass.CSWindow2, health 1), stored in
  the `.vmap` prop flags; `func_breakable` from its `health` key. A shot breaks them (OnBreak
  fires, the pane disappears) and goes on through.
- The health panel (`app/health_panel`), from `resource/ui/hud/localplayerpanel.res` and
  `localplayerpanel_incap.res` placed by `scripts/hudlayout.res` (CHudTeamDisplay, x 5, y r73)
  [Data], in the game's own images (`healthbar_bg_player`, `healthbar_withglow_*`,
  `s_panel_gambler`, `s_panel_gambler_incap`, `overlay_dead`) and fonts (HUDHealth: Trade
  Gothic Bold 18; the cross from L4D_Icons: ToolBox). The bar turns orange under 40
  (`survivor_limp_health` [Bin]) and red under 25 [Ours]; temporary health follows in white
  [Ours]. Incapacitated: the incap layout and bar (out of 300).
- Controls (walk mode): R fire, L shove, SQUARE reload. Spawning infected moved to
  SELECT + SQUARE, clearing them to SELECT + CROSS. The L debug hit is gone (the infected hit
  for real now).
- Tests: `weapon_test` (3 cases: tapping fires 5 shots a second, reload, shove interval);
  `infected_test` (hitboxes find the head at 60 units and the body below; two body shots or one
  headshot kill; the corpse goes after 21 s; a shove staggers for 1.27 s, 89 units away, then
  the chase); `entities_test` (a c1m1 hotel window pane breaks from one bullet).

### Fixed
- `mapconv`: the prop-lighting summary's second line read the prop lighting even when it was
  off (missing braces).

### Not done
- Fire: c1m1's fire is 83 particle systems (`inferno_grow`, `inferno_wall`, `env_fire_medium`,
  `fire_window_hotel`, ...) from the game's `.pcf` files. That needs a particle system (a
  binary DMX reader, the emitters and operators, and a sprite renderer); it is proposed as its
  own task rather than started here.

### Verified
- Host: all 21 suites pass. The reconverted c1m1 has 128 breakable entity props; a hotel window
  pane breaks from one 36-damage bullet and the trace then passes. `mapconv` first found no
  glass health: `scripts/propdata.txt`'s root block is `"PropData.txt"`, now looked up by
  that name.
- Vita build: no warnings. Uploaded to the PS Vita 1000: eboot, c1m1_hotel.vmap, the infected
  `.vchr` with hitboxes, `weapons/` (pistol and arms), `scripts/weapon_pistol.txt`, the HUD
  fonts and images. Not yet played: the viewmodel's placement, the arms binding and the panel
  have not been seen on screen.

## Task 19b and the user's list: ragdolls, glass, penetration, the ammo display (version 0.30.0)

From the user's report on 0.29.0 (2026-12-03): the old health overlay covered the new panel;
glass did not break by shoving, walking or shooting; use the script's penetration values; add
the muzzle flash, blood and an ammo display; stay with the game's own values; the dead froze in
the air instead of ragdolling.

### Added
- **Ragdolls** (`game/ragdoll`, task 19b). The bodies are the model's own [Data]: the `.phy`'s
  solids (one per physics bone, their convex hull points in bone space), masses, `damping` /
  `rotdamping` / `inertia`, `ragdollconstraint` x/y/z limits and `collisionrules`. The common
  infected have no `.phy` of their own; `chrconv` takes the model's, else its first include's
  (`anim_common.phy`: 16 bodies; the hunter's own: 18), into a new `.vchr` section
  (`VchrRagdollBody`, in the header's reserved slot). The motion is our own solver [Ours]:
  rigid bodies with position-based dynamics, 8 substeps, ball joints at each child bone's
  origin, angle limits about the child's axes from the model's "ragdoll" pose [SDK], the hull
  points kept out of the world (a swept box per body, then a ray per point where it touches)
  with friction, and sleep once still for 0.6 s. Gravity 386 ([Bin] client.dll
  `cl_ragdoll_gravity`). Bones without a body follow their parent.
- **Death clips by hit location** [Data]: the clips' `AE_HIT_*` tags (HeadshotFront for
  `AE_HIT_HEAD_FRONT`, ...). The hit group and the side the shot came from choose the tag
  [Ours], then any clip of the activity. When the clip ends the ragdoll takes over with the
  bones' last motion.
- **Corpses** stay until 2000 units away ([Bin] `z_ragdoll_discard_range`) or until a new
  infected needs the slot (the oldest corpse first, as the game's ragdoll manager retires the
  oldest past `sv_ragdoll_maxcount_generic` 45). The 20-second corpse time [Ours] is gone.
- **Penetration** [Data]/[Bin]: `PenetrationNumLayers` (pistol 2), `PenetrationPower`,
  `PenetrationMaxDistance`, `CharacterPenetrationMaxDistance` and `GainRange` from the script.
  A bullet goes through everything along its line, nearest first: each infected or breakable
  takes the full damage at its distance and uses a layer (an infected within
  CharacterPenetrationMaxDistance does not); it stops when the layers run out or at the
  world. Damage falls off as server.dll does: `Damage x RangeModifier^(d / 500)`, and past
  GainRange towards 0 at Range.
- **Spread** [Bin] (CTerrorGun::FireBullet): pitch and yaw each get a uniform random offset
  within +-spread degrees (it was a cone [Ours]).
- **Glass breaks from shoves and walking** [Bin]. The shove damages what it reaches
  (`z_gun_damage` 10, DMG_CLUB). Walking into glass uses server.dll's "glass" impact table
  (speed squared 625 -> 10 damage, 2500 -> 20, 10000 -> 50, 40000 -> 75, 250000 -> 100; under
  64 nothing): props whose `prop_data` names `damage_table "glass"` [Data] are flagged in the
  `.vmap` (`PROP_DAMAGE_GLASS`).
- **The ammo display** [Data] (`scripts/hudlayout.res` HudWeaponSelection, r98 c-90): the
  pistol's 53 x 24 box (`SelectionSelectedBoxBg` 0 0 0 190), its icon (`weapon_pistol.txt`
  TextureData: `vgui/hud/icon_pistol`, the right half, IconSize 24 at IconXPos -55 / IconYPos
  -5) and the clip count in HudAmmo (Trade Gothic Bold 18) at PrimaryAmmoXPos 22, in
  SelectedItemColor 142 214 57. `hudconv` converts the icon and the font.
- `render::hud_rect` (flat rectangles).
- Tests: `infected_test` 22 -> 24 cases (death clips follow the hit location; a common's
  ragdoll falls from the end of its clip, rests on the floor, keeps its joints together and
  inside their limits, and sleeps); `entities_test` (every c1m1 pane is reachable by bullets;
  walking into a pane at 220 u/s breaks it, creeping does not; a shove breaks one, facing away
  does not).

### Changed
- **The health panel is at the bottom right**, where the game puts the local player's
  (`CHudLocalPlayerDisplay`, xpos r160, ypos r91 [Data]); 0.29.0 put it at the teammates' place.
- The large debug health readout at the bottom left is gone.

### Fixed
- **Glass could not be reached**: breakable props were static world solids, so 101 of 142
  bullets through c1m1's pane centres stopped on the pane's own collision hull, walking
  bumped into it, and a broken pane stayed solid. Breakable props now get entity hulls (like
  doors) that go when they break; all 142 reach the glass.
- The prop health lookup's root block (`"PropData.txt"`) is also used for `damage_table`.

### Not done
- **Muzzle flash and blood.** They are the game's particle systems: the pistol's
  `weapon_muzzle_flash_pistol_FP` (`weapon_fx.pcf`) is three child systems (sparks with
  trails, sprite-sheet smoke, a flash) using about 15 operator types; blood is
  `blood_impact_red_01` (`blood_fx.pcf`). A binary DMX reader works in the scratchpad; the
  converter, the simulation and the sprite renderer are task 25, next.
- Wall penetration (the exit-trace rules found in server.dll are documented, not applied).

### Verified
- Host: all 21 suites pass. The common's ragdoll lands from its death clip and sleeps after
  4.0 s, with no hull point under the floor (lowest -0.06), joints within 0.77 units and inside
  their limits; 0.13 ms a step on the PC (not yet measured on the Vita: the log now prints
  `ragdolls:` with the slowest frame). All 142 c1m1 pane centres are reachable by bullets.
- Vita build: no warnings. Uploaded to the PS Vita 1000 before the ragdoll work: an eboot with
  the glass, penetration, spread, panel position and ammo display, the reconverted
  c1m1_hotel.vmap, `icon_pistol` and the HudAmmo font. The 0.30.0 eboot and the reconverted
  infected `.vchr` files (ragdoll section) followed once the Vita's FTP server was back.
  Nothing in this version has been seen on screen yet.

## Task 25: particles, the muzzle flash and blood (version 0.31.0)

From the user's list after 0.29.0: the muzzle flash and blood, both the game's own particle
systems.

### Added
- **`pcfconv`** and `pcf_convert`: the game's `.pcf` files (binary DMX versions 2-5, `dmx`
  reader), in `particles/particles_manifest.txt` order (the first definition of a name wins
  [SDK]), to one `particles/effects.vpcf` (`shared/vpcf_format.h`) with the named systems and
  all their children: every operator's parameters are the file's value, else the operator's
  declared default [SDK]. The SpriteCard materials keep `$additive`, `$addself`,
  `$overbrightfactor`, `$maxsize`, `$startfadesize`/`$endfadesize` and `$blendframes`; their
  textures' sprite sheets (the VTF sheet resource) become sequences of frames. The textures go
  to `textures/` (512 at most). By default it converts the pistol's
  `weapon_muzzle_flash_pistol_FP` ([Data] `weapon_pistol.txt` MuzzleFlashEffect_1stPerson:
  sparks with trails, smoke, the flash and its core) and `blood_impact_red_01` ([Bin]
  client.dll; mist, goop and chunks): 9 systems, 112 operators, 8 materials.
- **The simulation** (`game/particles`): emitters (instantaneous, continuous), 19
  initializers and 10 operators, as the Source SDK's particle library defines them [SDK];
  children start with their parent after their delay. Each system steps no longer than its
  "maximum sim tick rate", and a system with "minimum rendered frames" advances at most one
  step a frame until drawn that often, so the 25 ms flash is seen at 30 fps [SDK intent; the
  exact rule is Ours]. Noise-driven initializers draw uniform random values in the same ranges
  [Ours].
- **The renderer** (`render/particle_renderer`): camera-facing sprites turned by their roll,
  trails along the velocity (`render_sprite_trail`), the sheet frame for the particle's age
  blended with the next when `$blendframes`, texture x colour x overbright, alpha / additive /
  `$addself` blending, `$maxsize` and the size fade, depth tested without writing depth, fog as
  the world's, back to front when the system sorts ("Sort particles").
- **The muzzle flash** on each shot at the viewmodel's `muzzle_flash` attachment ([Data]
  v_pistolA; [Bin] client.dll uses the name), following the weapon, drawn with the weapon's
  field of view ("view model effect"). The effect's name comes from the weapon script.
- **Blood** where a bullet hits an infected, facing back along the shot [Ours].
- `ViewModel::attachment`; the weapon script's `MuzzleFlashEffect_1stPerson`.
- `particles_test` (5 cases): the converted systems load; the flash has particles in its first
  30 fps frame and ends within 2 s; blood sprays towards the shooter and ends by 1.3 s; every
  sprite frame lies inside its texture; 40 effects at once end cleanly.
- The perf log prints `particles:` (most alive, slowest update).

### Verified
- Host: all 22 suites pass (`particles_test` new). On the game's own systems the flash has 6
  flash and 5 core particles in its first 30 fps frame and ends after 1.0 s; blood starts with
  35 particles in 4 systems and ends after 1.13 s; 610 sprite frames all lie inside their
  textures.
- Vita build: no warnings. Uploaded to the PS Vita 1000: the eboot, `particles/effects.vpcf`
  and the 8 particle textures (sizes match on the Vita). Nothing in this version has been seen
  on screen yet.

## 0.31.1: the particle shader

### Fixed
- **No particles were drawn on the Vita** (user report on 0.31.0). The log showed `particle
  fragment shader compile failed` with no message, so the particle system turned itself off.
  The single program (a float4 varying split into two texture coordinates, a branch on the
  blend mode) is replaced by three programs in the world shaders' plain style (float2
  coordinates, one program per blend mode, no branch).

### Verified
- Vita build: no warnings; the eboot is uploaded (size matches). Whether the new shaders
  compile on the Vita is not yet known: the log's `particle programs ready` line will say.

## 0.32.0: the game's own infected blood; the HUD's weapon column

From the user's report on 0.31.1: the flash showed but only a little blood; use the game's
own blood and flash; lay the HUD out as in the game's screenshot (`build/left-4-dead-2-hud.jpg`).

### Changed
- **Blood is the infected's own effect** [Bin]: server.dll's bullet hit on a common infected
  dispatches `blood_impact_infected_01` (`_shotgun` for buckshot) at the trace's end, angles
  VectorAngles(-shot direction), control point 1 at the infected's origin. 0.31 drew the
  generic `blood_impact_red_01`: 35 particles a hit against 150 now (backspray, two goop
  sprays, chunks, drops).
- **Killing headshots** may add `blood_impact_headshot_01` [Bin]: at the damage position,
  pointing straight down, when the damage reaches the health, a damage flag is set and a 0..10
  roll is at most 4 (reading that flag as the headshot is ours).
- **The HUD's weapon column** ([Data] hudlayout.res HudWeaponSelection, clientscheme.res;
  checked against the screenshot, every row within 2 units [Obs]): rows from the top at
  PrimaryWeaponsYPos 10 (the primary's 53 x 28 row, empty here), BoxGap 1, the pistol's
  53 x 24 box, then the throwable, medkit and pills slots (24 square), all RightSideIndent 10
  from the panel's right edge. The pistol's icon sits against the box's right edge, the clip
  count ends at PrimaryAmmoXPos 22, and the weapon in hand has a green outline [Obs]. Empty
  item slots show their dimmed icons (`icon_equip_molotov`, `_medkit`, `_pills`, [Data]
  mod_textures.txt) in SelectionEmptyBoxBg. The local player's panel already matched.
- `render_animated_sprites` "animation_fit_lifetime" (one pass of the sheet per lifetime).
- "Velocity Set from Control Point" adds the control point's motion, none for these effects
  (0.31 could set the velocity from control point 0's position).

### Fixed
- **The blood's axes were mirrored**: its left axis pointed right, which put its up axis
  downwards, so the goop meant to arc up and out was thrown down.

### Verified
- Host: all 22 suites pass (`particles_test` 6 cases: the infected's blood starts with 150
  particles, its goop goes towards the shooter and up, the headshot effect runs and ends).
- Vita build: no warnings. Uploaded: the eboot, `particles/effects.vpcf` (18 systems) and the
  two new textures (`particle/headshot/headshot`, `particle/blood_drop`); sizes match. Not yet
  seen on screen.

## 0.32.1: the HUD to the new screenshot

From the user's report on 0.32.0: still not exact, the plus sign misplaced
(`build/` screenshot of the game's HUD, 1200 x 750).

### Fixed
- **Fonts were too tall**: vgui sizes a Windows font by its cell, OS/2 usWinAscent +
  usWinDescent, with the baseline at usWinAscent; we used the hhea metrics. `ttf` reads the
  OS/2 table and hudconv regenerated the four HUD fonts (InstructorTitle, HUDHealth and
  HudAmmo 20 px, L4D_Icons 18 px at 544 lines). The plus sign is an L4D_Icons glyph placed by
  its baseline, so its height and position change with this; the instructor's text is smaller too.
- **The weapon column, re-measured** [Obs] at k = height / 480: panel at W - 98k, H/2 - 90k;
  the pistol's box at 40.1 (53 x 24), item slots 24 square every 26.24; every box with a
  1-pixel white outline at 16 %; the weapon in hand outlined green 1.5 units wide across the
  edge; carried weapons on black at 190, empty slots at 80; empty item icons white at 0x4A.

### Verified
- An overlay of the measured weapon column on both screenshots matched.
- Uploaded to the Vita (eboot, four fonts and their atlases). Not yet seen on screen.

## 0.33.0: fire (task 25): the map's info_particle_system effects

The user asked for fire next, then sounds.

### Added
- **info_particle_system** ([SDK] CParticleSystem): `start_active` starts the effect with the
  map, `Start` starts it once, `Stop` ends emission and lets the particles live out,
  `DestroyImmediately` and `Kill` end it at once. `cpointN` names an entity whose position is
  control point N; c1m1's fires spread between up to 9 such points.
- **Several control points per effect**; `particles::System::stop`, `kill`, `set_dormant`.
- **Operator strength** [Bin] client.dll: every operator runs only while its strength over the
  system's time is above 0: rising over "operator start/end fadein", falling over "start/end
  fadeout", the time taken modulo "operator fade oscillate" when set; the random time offset,
  time scale and strength apply only when their seed is set. Emitters scale their rate by it,
  oscillators their rate. This makes the emergency lights strobe (emission at 0.8..1.0 of each
  second), the debris bursts and the molotov fire's 2 s rise and 11..15 s fall.
- **Continuous emission scaled by control points** [Bin]: x ("scale emission to used control
  points" x the highest control point) when that is not 0.
- **Position Within Sphere Random** can pick a random control point up to the highest supplied,
  growing over "randomly distribution growth time" [Bin].
- Operators: Alpha Fade In Random, Velocity Random, Position Within Box Random, Remap Distance
  to Control Point to Scalar, Oscillate Vector, `render_screen_velocity_rotate` (the sprite's
  roll from its motion in view space plus `forward_angle`, [Bin]); fade out "ease in and out"
  and "fade bias"; Radius Scale "ease_in_and_out"; remap "output is scalar of initial random
  range" and "only active within specified input range". Field names and defaults are from
  client.dll's tables [Bin].
- `pcfconv --map NAME`: also converts every effect the map's info_particle_system entities
  name (c1m1: 121 systems, 28 textures).
- **Sleeping effects** [SDK]: a map effect whose entity is outside the camera cluster's PVS is
  neither simulated nor drawn, as a dormant client entity's effects; this keeps c1m1's
  permanent fires and lights off the CPU while out of sight.

### Fixed
- Operator names are matched without case (the files spell "Lifetime From Sequence" and
  "Remap Initial Scalar" both ways), so those operators now run.
- Oscillate Scalar read the wrong attribute names for its start and end times and ignored
  "proportional"; it now reads the file's values ([Bin] the field table).
- Alpha Fade Out Random wrote the initial alpha outside its fade, which undid a fade-in.
- The renderer took the last renderer op as the one that draws; it is now the sprite or trail
  renderer.

### Format
- `.vpcf` version 2 (each operator's strength fields); reconvert with pcfconv.

### Verified
- Host: all 22 suites pass. `particles_test` 9 cases: the strobe has no particles at 0.7 s and
  some after 0.85 s; inferno_grow with six control points 100 units apart reaches x 28 after
  0.2 s and 543 by 6 s (peak 214 particles) and ends 3.3 s after Stop; three c1m1 fires
  together peak at 355 particles. `entities_test`: start_active, Start once, cpointN control
  points (a gap takes point 0), Stop and DestroyImmediately.
- Vita build: no warnings. Uploaded: the eboot, `particles/effects.vpcf` (121 systems) and its
  28 textures. Not yet seen on screen; the fire's cost on the Vita is not measured.

## 0.33.1: particle level of detail

The fire cost too much on the Vita (about 9,000 particles at once in c1m1).

### Added
- **The systems' own level-of-detail settings** [Data]: "maximum draw distance", "time to sleep
  when not drawn" and "minimum simulation time step" from each system in the `.pcf`. A system
  outside the view frustum or past its draw distance is not drawn, and after its sleep time
  unseen it is not simulated either. A minimum step makes a system simulate in larger steps
  instead of every frame.
- Materials that use the same texture now share one GL texture.

## 0.34.0: sound and music (task 26)

The user asked for the sounds after the fire, and then for the music too.

### Added
- **`sndconv`** (tools/l4d2conv) writes one bank, `sound/sounds.vsnd` (`source/shared/vsnd_format.h`):
  - It reads the sound scripts from `scripts/game_sounds_manifest.txt` [Data]. The first
    definition of a name wins, and scripts from a `preload_file` are marked to stay in memory.
  - It decodes wave files to 16-bit PCM: PCM 8/16-bit and Microsoft ADPCM. A cue point or
    sampler loop gives the loop start [SDK].
  - It keeps each script's channel, volume, pitch and sound level ranges.
  - `$gender` waves become two scripts, `name@male` and `name@female`.
  - It follows `MusicAutoQueue` and `MusicFadeOut` from GameData [Data].
  - By default it converts the pistol, the shove and 16 `Zombie.*` scripts.
  - `--map NAME` adds every ambient_generic message in the map. It also adds the music named by
    the worldspawn's `musicpostfix` (MissionStart, LeavingSafety, StartAtmosphere,
    CheckPointIntro).
  - With `--map c1m1_hotel` it converts 47 scripts and 418 waves (86.5 MB).
- **Mixer** (`source/game/sound.{h,cpp}`):
  - 32 voices mixed to 48 kHz stereo, with linear interpolation for the wave's rate and pitch.
  - A script plays one of its waves at random, with volume, pitch and level in its ranges [SDK].
  - A new sound on an owner's channel replaces the old one, except on CHAN_AUTO [SDK].
  - Distance gain for the sound level, from memory of Source:
    1 / (distance × 10^((60 − level) / 20) / 36), at most 1; level 0 is heard everywhere [SDK].
  - The stereo pan from the listener's right axis is ours.
  - Waves loop from their cue point. Stops can fade out.
  - Music fades the old track by its `MusicFadeOut`, and the next `MusicAutoQueue` track follows
    when one ends.
- **Memory:**
  - Preloaded waves stay in memory (3.2 MB for c1m1).
  - Other waves load on demand into an 8 MB cache that drops the least recently used ones
    [Ours]. A voice waits silently until its wave arrives.
  - Waves over 512 KB (the music) stream from the card through a 2-second ring.
- **Vita output** (`source/platform/audio.{h,cpp}`):
  - A BGM SceAudio port, 512-frame grain, fed by its own thread.
  - A loader thread reads waves from the card, so the game thread never waits on it.
  - Links `SceAudio_stub`, which is part of the SDK.
- **ambient_generic** [SDK] CAmbientGeneric:
  - A looped sound without "start silent" plays from the start.
  - Inputs: `PlaySound`, `StopSound`, `ToggleSound`, `Volume` (0–10), `FadeIn`, `FadeOut`, `Kill`.
  - `health` / 10 is the volume.
  - Spawnflag 1 means "everywhere"; `SourceEntityName` places the sound at that entity.
  - For bare waves, the radius gives the level 40 + 20·log10(radius / 36) (from memory) and
    `pitch` gives the pitch. Scripts keep their own level and pitch.
  - In c1m1 this covers the fire loops, the elevator's squeaks and stops, the debris falls, the
    explosions and the helicopter leaving.
- **Music:** at map start the worldspawn's `musicpostfix` [Data] picks `Event.MissionStart_<postfix>`
  ([Bin] client.dll reads `m_iszMusicPostFix` and plays "Event.MissionStart" with it). In c1m1
  that is the two-minute Mall intro, then its base loop.
- **Game sounds:**
  - `Pistol.Fire` on each shot ([Data] the weapon script's single_shot) and `Weapon.Swing` on a
    shove ([Bin] client.dll).
  - `Zombie.BulletImpact` where a bullet hits an infected, and `Zombie.Shot` if the infected
    survives.
  - `Zombie.Punch` when a claw hits the player.
  - Infected voices with the gender of their model:
    - Die, Shoved, BecomeAlert and BecomeEnraged when the state changes;
    - while a state lasts, Wander or Sleeping (calm), Alert, Rage (chasing) or RageAtVictim
      (attacking), repeated after a pause.
    - Which state plays which script, and the pauses, are ours.
- The perf log has a `sound:` line: voices, voices waiting on a load, streams, cache, loads,
  underruns and missing names.
- Tests:
  - `sound_test` (7 cases): attenuation; the bank and its gender scripts; a shot heard and
    ended; pan and distance; channel replacement; a looped fire; the Mall intro streamed to its
    end without underruns, then its loop queued.
  - `entities_test`: an ambient_generic case.

### Verified
- Host: the Vita build has no warnings. The full host suite (23 tests) passes.
- Not yet heard on the Vita.

## 0.34.1: soundscapes, reload, door and landing sounds; particle draw cost

The user heard 0.34.0 on the Vita. They reported that it sounded tinny, that there was no
reload sound, no dialogue from Nick, no sound when the elevator opened, and no jump sounds.
They also asked for the fire to cost less.

### Added
- **Soundscapes** (`game/soundscape.{h,cpp}`) [Data]: `sndconv --map` writes
  `sound/soundscapes.txt` from the manifest's files, with the definitions the map's
  env_soundscape entities name and the ones those include. c1m1 uses 21. Their waves go into
  the bank.
  - **Choosing the soundscape:** the nearest env_soundscape that is in range and can see the
    listener wins, and the current one stays when none qualifies. This rule is from memory of
    the Source SDK.
  - **Looping beds** fade in and out over the definition's `fadetime`. A loop that the new
    soundscape also plays carries over at its new volume.
  - **Random one-shots** use the definition's time, volume and pitch ranges.
  - **`playsoundscape`** includes another definition, with its volume scaled.
  - `origin` and `positionN` place a sound in the world.
  - Ours: `position random` plays without distance attenuation. A loop is centred; a one-shot
    is panned to a random side.
  - Not applied: the "dsp" room reverb.
  - Without soundscapes the map had no ambient bed at all. That emptiness is likely much of
    what sounded "tinny".
- **Reload sounds** [Data]: the sounds are events of the survivor's own reload gesture, not of
  the viewmodel.
  - `anim_gambler.mdl` `Reload_Standing_Pistol` (66 frames at 30 fps) plays Pistol.ClipOut,
    ClipIn, ClipLocked, Slideback and SlideForward at cycles 0.092, 0.446, 0.477, 0.631 and
    0.692.
  - They play at the gesture's own rate from the start of the reload.
  - `Unholster_Standing_Pistol` plays `Survivor.Unholster_Pistol` when the pistol is drawn.
- **Movers' and buttons' sounds** [SDK]: `startsound` / `stopsound` (func_movelinear;
  func_elevator [Data]), `noise1` / `noise2` (func_door, func_door_rotating), and a button's
  `sounds` / `locked_sound` as `Buttons.snd<N>`.
  - c1m1's elevator doors play `Doors.Elevator.Open` and `Elevator.Stop`.
  - The elevator plays `Doors.Move11` while it moves and `Doors.FullOpen4` when it stops.
  - These sounds move with their entity.
- **Landing:** `Player.JumpLand` [Data] plays when landing from a fall of at least 200 units/s
  (PLAYER_MIN_BOUNCE_SPEED, from memory of the Source SDK).
- `sndconv`: 127 scripts, 500 waves, 99.6 MB for c1m1. A bare wave's script name drops its
  prefix characters.
- The perf log's `particles:` line now also gives the most particles drawn in one frame, their
  draw calls, and the slowest particle draw (CPU).

### Changed
- **Particles are drawn as indexed quads:** four corners per particle instead of six, written
  straight into the buffer. That is a third less vertex data for the same image.

### Notes from the 0.34.0 log
- **Particle update cost:** at most 3.9 ms for up to 8,500 particles.
- **2nd floor, 128–143 s:** 42–47 fps. The CPU frame was 20–34 ms, with 1,300–1,850 world and
  prop draws; the GPU took about 8 ms.
- **At 93 s:** the GPU took 18 ms, which may be the smoke's fill rate.
- The particles' own draw cost was not logged, so the new line will show how much of this is
  the fire.

### Verified
- Host: the Vita build has no warnings. The full host suite passes (23 tests); `sound_test` has a new soundscape case,
  and `entities_test` passes.
- Not yet heard on the Vita.

## 0.34.2: sound streaming fix

### Fixed
- **The elevator doors made no sound.** `doors/urb_4b_elevator_open.wav` (597 KB) was over the
  old 512 KB streaming limit. The four door entities starting together found no free stream
  slot, because the music and two soundscape loops already used them. The log wrongly said "not in
  sounds.vsnd". Changes:
  - Only waves over 2 MB stream: the music and the longest one-shots.
  - The on-demand cache is now 12 MB, up from 8 MB.
  - 6 streams instead of 4, with 4 s rings instead of 2 s.
  - Preloaded waves for c1m1 now take 6.7 MB, up from 3.7 MB.
  - The log now says when a sound exists but found no free voice or stream.
- **Underruns while loading:** 0.34.1's 411 underruns all came during the second map load,
  while 12 s of texture reads held the card. The 4 s ring should cover most of that; this is
  not measured yet.

### Notes from the 0.34.1 log (the fire's cost)
- **The heaviest fire view** (220 s, 34.8 fps): 8,490 particles alive and 3,024 drawn.
  - The particle update took 5.3 ms and drawing them took 9.5 ms of CPU; the GPU took
    19.8 ms.
  - The fire costs CPU and GPU about equally.
- **No cheaper versions in the data:** none of c1m1's fire systems has a "fallback replacement
  definition" or "fallback max count" in the `.pcf`.
- **Where the particles come from:** a host profile of 60 s of every c1m1 effect peaks at
  11,260 particles. `inferno_grow_low` (25 copies) accounts for 2,900 of them, and the update
  time is spread through the per-particle step loop.

## 0.34.3: the app's name, icon, LiveArea and loading screen

### Changed
- **The app is now "Left 4 Dead 2 Vita"** (`VITA_APP_NAME`; it was "L4D2 Vita Viewer"). The
  log's first line uses the new name.
- **The user's three images:**
  - the icon becomes `sce_sys/icon0.png` (128×128);
  - the LiveArea art becomes `bg.png` (840×500) and the gate `startup.png` (280×158);
  - the loading screen becomes the boot image `pic0.png` and the in-game loading screen.

  `tools/app_images/make_app_images.py` makes all of them (needs Pillow). The Vita wants
  8-bit palette PNGs; each image is scaled to cover its size and centre-cropped.
- **The loading screen** (`app0:loading.rgb565`, 960×544) shows while the game starts and
  while each map loads. Its texture is freed after each load, because VRAM is full in c1m1.
- `sound_test` writes its temporary bank to the system temp folder, not the current folder.

The new name, icon and LiveArea appear only after the VPK is installed. Uploading the eboot
alone does not change them.

## 0.35.0: automatic infected spawning and faster particles

### Added
- **Infected spawn on their own** while you walk. This is [Ours]: a stand-in until the
  director exists.
  - Every 2 s, if fewer than 20 infected are alive, a group of 2–5 appears.
  - The group is placed on a nav area 800–2000 units from the player, reached by walking the nav
    mesh from the player's area.
  - The spot must be out of sight: the world blocks both the head and the knee of a standing
    infected as seen from the player's eye.
  - Infected more than 3000 units away and out of view are removed, unless they are chasing.
    This lets the population follow the player through the map.
  - SELECT+SQUARE still spawns a group in front of you, and SELECT+CROSS still clears them.
  - The log reports each group (`infected: group of N at nav area A, D units away`) and each
    removal.

### Changed
- **The particle step is faster.** It produces the same image.
  - Each particle caches its oscillator's start and end times when it is created.
  - The screen-velocity rotation uses no trigonometry; it is built from the velocity's
    direction.
  - When every frame of a sprite sequence has the same length, the frame is computed directly
    instead of searched.

### Verified
- Host: the Vita build has no warnings, and the full host suite passes (23 tests).
- The spawning and the particle speedups are not yet tested on the Vita.

## 0.35.1: the converter for Windows (tools only; the Vita app is unchanged)

### Added
- **`L4D2VitaConverter.exe`, a converter window for Windows** (`tools/converter_gui/`, Win32
  only).
  - Pick the Left 4 Dead 2 folder and the output folder with Browse, by dragging a folder onto
    the window, or by dragging it onto the program's icon. A dropped folder that holds the game
    becomes the game folder; any other becomes the output folder.
  - The game folder is found through Steam (`SteamPath` in the registry, then each library in
    `libraryfolders.vdf`).
  - A list of the install's maps with tick boxes; `c1m1_hotel` is ticked by default.
  - **Convert** runs, for the ticked maps: `mapconv` for each map, then `sndconv` and `pcfconv`
    with every map, `chrconv` for the infected and for the pistol and arms, `hudconv`, and
    `gamefile` for the instructor lessons, the English text and the pistol script. These are
    the same steps the Vita build's own files were made with.
  - The output goes to `<output>/l4d2vita`, the folder to copy to `ux0:data/`. A live log, a
    progress bar, Cancel, and "Open output folder" are provided.
- **`tools/package_converter.sh`** cross-builds the converter tools and the window with
  mingw-w64 (`tools/l4d2conv/mingw-w64.cmake`, linked statically: no DLLs). It writes
  `dist/L4D2VitaConverter.zip` with a `README.txt` for users. The zip is 4.3 MB and holds no
  game files.
- **`mapconv --list-maps`** prints the map names of the install (`maps/*.bsp`, loose or in the
  VPKs). It reads each search path's `maps/` folder and VPK directory; a walk of the whole
  game tree took 93 s.
- On Windows the converters do not buffer their output, so the window shows each line as it
  comes.

### Verified
- **The Windows build ran on the real install,** from a Windows folder, converting c1m1_hotel
  and its sounds, particles, characters, HUD and text.
  - It took 18–21 s and wrote 404 files.
  - 403 of them are byte-identical to the Linux tools' output. In `c1m1_hotel.vmap`, 8 of the
    12 rotation values of some prop instances differ by at most 6×10⁻²¹. The two C maths
    libraries round sin/cos differently.
- **The window, driven on the desktop:**
  - it found the game through Steam and listed 62 maps;
  - Convert ran all 7 steps with a live log and wrote the same 404 files;
  - the status line reported the finish.
- Folder dragging was not tried by hand. It uses the same code path as a folder given on the
  command line, and that path was tried.
- No warnings in the Windows build or the host build. The host suite passes (23 tests).
- Not tried: folder names with non-ASCII letters. The converters take ANSI paths;
  `README.txt` says so.

## 0.35.2: crosshair, aim, and the sound mix

### Fixed
- **The shots went 2° above the aim.**
  - Each shot's view kick ([Data] `VerticalPunch` 2.0) was added before the bullet was traced,
    so the bullet left along the already-kicked view.
  - The bullets now leave along the aim as it was when the trigger was pulled. That is the
    eye angles plus any punch still there [SDK]. The kick comes after.
  - At 10 m the old error was about 14 units, enough to miss a head.
- **Music and ambience were too loud and distorted.** Every sound played at its script volume
  with nothing on top, and the mix was hard-clipped at 16 bits.
  - The game sets a volume for each sound through its mix groups ([Data]
    `scripts/soundmixers.txt`, `Default_Mix`), for example:

    | Group | Volume |
    |---|---|
    | `stMusic` (c1's opening music) | 0.4 |
    | `Music` | 0.7 |
    | `Ambient` | 0.55 |
    | `localSurvivorGunFire` | 0.6 |
    | `Infected` | 0.78 |
    | `All` | 0.7 |

  - c1's opening track peaks at full scale (32768) on its own. Mixed at 1.0, it clipped as soon
    as anything else played; at its group's 0.4 it peaks at 13107.
  - The engine's own levels (`volume`, `snd_musicvolume`, `snd_mixer_master_level`,
    `snd_gain`) default to 1.0 [Bin], so the groups were the missing part.

### Added
- **The crosshair** [Bin] client.dll `CHudTerrorCrosshair` and the `cl_crosshair_*` defaults.
  - Colour 138 182 220, alpha 255, thickness 2, dynamic.
  - The gap from the centre is 0.4 × the spread in pixels, at least 2.
  - Each line is the larger of 1/128 of the screen width and 0.2 × the spread in pixels, at
    least twice the gap, and at most 1.25 % of the width.
  - [Ours] the spread in pixels is the current spread ÷ the horizontal FOV (90°) × the screen
    width. That reading of the rule's inputs is ours.
  - At rest (1.5°) the gap is 6 px and the lines are 12 px. The gap widens as the spread grows
    with each shot and while moving.
- **Mix groups** (`source/game/soundmix.{h,cpp}`).
  - `sndconv` copies `scripts/soundmixers.txt` to `sound/soundmixers.txt`.
  - The runtime reads the group rules (wave path, source class, channel and sound-level
    range) and `Default_Mix`'s volumes.
  - Each sound takes the volume of the first group that includes it.
  - The survivor's sounds count as the local player's, the infected's as class "infected".
  - Ducking and mix layers are not used [Ours].
- The c1m1 sound bank now also holds c2m1_highway's sounds, including its Fairgrounds music:
  169 scripts, 539 waves, 126.4 MB.

### Notes from the 0.35.0 log
- **The fire is much cheaper.** In the heaviest fire view, at most 3,986 particles were alive
  and 811 were drawn. The update took 1.6 ms and the draw 2.6 ms, against 5.3 ms and 9.5 ms in
  0.34.1. The GPU stayed at 6–13 ms there, against 19.8 ms. The view was not identical to
  0.34.1's.
- **The slow frames are now the infected's behaviour.** With 23–32 infected the behaviour step
  took up to 20–32 ms in single frames (for example 32 infected: behaviour 32.0 ms, posing
  1.2 ms). Then fps fell to 20–35. With 29 infected it was 1–2 ms in other frames, so the cost
  comes in spikes. Not yet investigated.

## 0.35.3: crash fix

### Fixed
- **0.35.2 crashed at start-up, before the map loaded.** The new log line for the sound mixers
  used `%zu`. The Vita's C library does not know it, so the following `%s` read a bad pointer
  and `printf` crashed in `strlen`.
  - Found from two crash dumps (`ux0:data/psp2core-*.psp2dmp.tmp`, written only in part). In
    both, the main thread stopped in `strlen`, called from `_svfprintf_r`, right after the
    "soundscapes: 36 definitions" line.
  - The size is now printed as `%u`. That was the only `%z` in the Vita code.
  - `log.h` says not to use `%z`.

## 0.35.4: fire sprites cropped, doors no longer trap the player

### Fixed
- **Fire up close showed hard-edged, diamond-shaped sprites.** The fire materials
  (`fire_molotov_crop`, `fire_molotov_crop_low`) set `$CROPFACTOR "[0.5 1]"`, which we ignored.
  - [SDK] spritecard (Alien Swarm era): the sprite's corners are scaled by the crop factor
    before the sprite is turned, and it shows the frame's centred share. So each flame is half
    as wide and shows only the middle of its frame. We drew the whole frame, so its hard side
    edges showed.
  - The size limits now follow the same shader: `$minsize`, `$startfadesize`, `$endfadesize`
    and `$maxsize` are shares of the distance to the eye. We used to use the depth times
    tan(fov/2).
  - The particle file format is now version 4 (crop and minsize per material). Run `pcfconv`
    again.
- **Opening or closing a door into the player trapped them inside it.** Doors moved without
  checking the player.
  - A `prop_door_rotating` is now held back by the player: it waits and goes on once the
    player steps out ([SDK] CBasePropDoor blocked).
  - `func_door` and `func_door_rotating` push the player along. If there is no room, the door
    turns back when it has a wait ([SDK] CBaseDoor::Blocked).
  - Either way the door fires OnBlockedOpening / OnBlockedClosing, then OnUnblocked... when
    it is clear. `forceclosed` doors keep going.
  - New test: close a c1m1 door onto a player in the doorway.

## 0.36.0: glass shatters, doors face the right way, start points from the nav, all particles convert

### Added
- **Glass shatters into pieces.** A breakable prop now breaks into its model's pieces ([Data] the
  `.phy` "break" blocks; [SDK] CBreakParser defaults and PropBreakableCreateAll placement). The
  hotel window gives 10 shards and a fixed frame.
  - The shards fall with gravity, bounce and slide by their surface's elasticity and friction
    ([Data] surfaceproperties: glass 0.2 / 0.5), and come to rest.
  - After their `fadetime` they fade out at 256 alpha a second ([SDK] SUB_StartFadeOut).
  - The surface's break sound plays (`Glass.Break`). `sndconv` now includes the break sound of
    every breakable map prop's surface.
  - The map format is now version 11 (a prop break table). Convert the maps again.
  - The c1m1 glass test checks that pieces fall, land on something, fade and disappear.
- **Start points from the nav mesh.** `mapconv` now picks where the player starts:
  - On a campaign's first map: the nav's PLAYER_START areas, standing on an
    `info_survivor_position` there if one exists.
  - On later maps: the nav's CHECKPOINT areas nearest the landmark the previous map's
    `info_changelevel` arrives at. The previous map comes from the `missions/` campaign order.
  - Otherwise, `info_survivor_position`, then `info_player_start`.
  - 60 of the 62 maps now start from nav marks; `credits` and `c5m1_waterfront_sndscape` use
    `info_survivor_position`. Before, most maps started at
    the first `info_survivor_position`, which was often out of bounds.

### Fixed
- **Doors looked open when closed, and closed when open, on most campaigns.** The studio
  parser rejected any model holding an animation with an empty bone list (bone 255). Without
  the model's default pose, the visible door lay 90° from its hull. This hit
  `props_doors/doormain01.mdl` among others. Bone 255 now ends the list ([SDK]). All 40 door
  models used in the campaigns now line up with their hulls. Convert the maps again.
- **Doors that start open stood on the wrong side, and ajar doors started closed.** Doors now
  follow [SDK] CPropDoorRotating:
  - The hinge axis is always z.
  - Open forward is closed yaw − distance, and back is + distance. The two swap when the
    hinge is on the door's left.
  - `spawnpos` 3 uses `ajarangles`.
  - With no forced direction, a door opens away from whoever uses it. The side is judged from
    the line between the hinge and the door's centre.
- **"Particle effects failed (exit code 3)"** on c3 (Swamp Fever). The maps name
  `Fireflies_Cornfield`; the `.pcf` defines `Fireflies_cornfield`. System names now match
  regardless of case. A system a map names that no file defines is only a warning. All maps now
  convert (548 systems).

## 0.37.0: main menu, crash fix (per-map sounds)

### Added
- **Main menu, game settings and pause menu**, after the game's 360 UI ([Data]
  `resource/ui/l4d360ui/mainmenu.res`, `gamesettings.res`, `ingamemainmenu.res`,
  `dropdowndifficulty.res`, `dropdowncharacters.res`). The game no longer drops straight into a map.
  - Strings come from `resource/l4d360ui_english.txt` and the update's
    `l4d360ui_tu_english.txt`. Conditions follow the 360 build: `$X360` and `$ENGLISH` hold.
  - The game-mode carousel lists the game's nine modes. **Only Single Player works.** The other
    modes and the Achievements, Options, Add-ons and Extras buttons say "Coming soon" [Ours, by
    request].
  - Single Player opens the game settings: Campaign, Chapter, Difficulty, Character and Start
    Game. The campaigns and chapters come from `missions/campaign*.txt` (14 campaigns, 57
    chapters). A chapter whose map is not on the memory card cannot start.
  - **Difficulty and Character are placeholders.** They can be picked and are kept, but nothing
    uses them yet.
  - START in a map opens the pause menu, and the game freezes. Return to Game resumes. Exit to
    Main Menu unloads the map.
  - Controls: d-pad, CROSS confirms, CIRCLE goes back. LEFT/RIGHT no longer change maps, and
    START no longer toggles the texture filter.
  - `hudconv` now also writes the menu strings, `resource/menu_missions.txt`, the menu images
    (91: background, mode pictures, campaign and chapter pictures, portraits) and five more
    Trade Gothic fonts. **Run the converter's HUD step again.**
  - Host test `menu_test`: string conditions, every menu token present in the game's strings, and
    the menu navigation.

### Fixed
- **The game crashed while loading a map.** All sounds (101 MB) were loaded at start-up, which
  left too little of the 128 MB heap for a map. Now a map loads only the sounds it names plus the
  game's own (6.5 MB on c1m1), and frees them when it unloads.
- Reads that fail for lack of memory now say "(out of memory)" in the log and on screen. The
  "map loaded" log line shows the heap in use.

## 0.38.0: saferoom chapter transitions

### Added
- **Chapters end in the end saferoom and the next one loads**, so a campaign can be played
  through to its finale.
  - [Data] each chapter's `info_changelevel` is a volume over the end saferoom that names the next
    `map` (c1m1: `c1m2_streets`).
  - The chapter ends when the player stands inside it and the saferoom door
    (`prop_door_rotating_checkpoint`) is shut ([Obs]). [Ours] its doors are the checkpoint doors
    within 64 units of the volume; with none, standing inside is enough. Its `OnChangeLevel`
    output fires.
  - The screen fades to black over 1.5 s ([Ours]; no scoreboard yet). Then the map unloads and the
    next one loads, starting at the nav checkpoint by its landmark (0.36.0). If the next map is not
    on the memory card, the game goes back to the main menu.
  - `mapconv` now keeps `info_changelevel` volumes as triggers ([SDK] CChangeLevel is a
    CBaseTrigger). **Convert the maps again.**
  - Entity test: in c1m1's end saferoom, the chapter goes on while the door is open and ends with
    `c1m2_streets` once it is shut.
- Many chapters still can't be finished, because the scripted events that open the
  way (Director scripts, VScripts and finale events) are not implemented yet.

## 0.38.1: every map is listed

### Fixed
- **Some chapters showed as missing from the memory card although their maps were there** (No
  Mercy among them). The game listed only the first 32 `.vmap` files it found, and a full
  conversion makes 62. It now lists up to 128.

## 0.39.0: crouching, ladders, infected hidden behind walls

### Added
- **Crouching: hold d-pad down.** [SDK] timing: ducking takes 0.4 s on the ground and standing
  up 0.2 s, and both are instant in the air (the feet lift so the head stays put). The ducked
  hull is 36 tall with the eyes at 28 ([SDK]; [Pending] L4D2's own values). Crouched speed is
  75 ([Bin] survivor_crouch_speed). You can't stand up without room, and crouching tightens the
  weapon's spread (MinDuckingSpread). The shading debug cycle moved to SELECT+RIGHT.
- **Ladders.** [Data] each map's `func_simpleladder` volumes and their normals. [SDK] climbing
  (CGameMovement::LadderMove): walk into a ladder to get on, then climb up to 200 units/s,
  up or down by where you look. Jump pushes off at 270, and backing away on the floor steps off.
  - Survivors climb team 0 ladders only. Team 2 ladders are the infected's: every map has many,
    standing behind player clips [Obs].
  - `mapconv` now keeps ladder volumes. **Convert the maps again.**
  - Tests: crouching under a low ceiling; 12 of 14 tall c2m1 ladders climbed (the test turns
    player clips off).

### Changed
- **Infected outside the camera's PVS are no longer posed or drawn**, the same visibility the
  world uses ([SDK]: an entity is drawn when a leaf its bounds touch is visible). Before, every
  infected in the view direction was posed and drawn, walls or not. On c1m1, about half of the
  infected-sized boxes in open space are hidden from a typical spot. The perf log shows "pvs
  culled".

## 0.40.0: the AI Director, and chapters no longer restart themselves

### Fixed
- **Maps faded out and reloaded over and over at the start, and some went back a chapter.**
  [Data] many maps also have an `info_changelevel` in the start saferoom. c1m2's names
  `c1m2_streets` itself, c2m3's names `c2m3_coaster`, and c2m2's names no map. Starting inside it
  with the door shut ended the chapter at once.
  - [Ours] a changelevel the player is inside on the first tick is the start saferoom's and never
    ends the chapter.
  - [Ours] a chapter only moves forward: a changelevel naming the current map or an earlier
    chapter of the campaign is ignored.
  - Test: c1m2's start never fires; its end saferoom leads to `c1m3_mall`.

### Added
- **The AI Director paces the common infected** (`game/director.h`). Every number is the game's
  own cvar default ([Bin] server.dll); the shape is the documented L4D director ([Obs]).
  - **Survivor intensity** rises with damage, going down, and infected dying within 150–500 units.
    It decays over 30 s once no threat has been within 750 units for 5 s. [Ours] the exact
    increments.
  - **Pacing:** RELAX (30–45 s, or until 3000 units of progress) → BUILD_UP → SUSTAIN_PEAK (3–5 s
    once intensity reaches 0.9, after at least 15 s of build-up) → PEAK_FADE (until the fighting
    stops and intensity drops below 0.9) → RELAX. A chapter opens relaxed.
  - **Mobs** come on the `z_mob_spawn_*_interval` timer (normal: 90–180 s) during build-up. Their
    size is 10–30, growing with the time since the last mob (`z_mob_recharge_rate`). They spawn
    out of sight 550–1500 units away, 75% from behind along the nav flow, and rush in.
  - **Wanderers** (up to 20, `z_background_limit`) during build-up and peak, and while relaxing
    once intensity is under 0.3 (0.5 hard, 0.8 expert). Never more than 30 commons
    (`z_common_limit`).
  - Out-of-sight infected beyond 2500 units are removed (`z_discard_range`).
  - The menu's Difficulty now picks the mob timer (easy 120–240 s).
  - **Nav flow:** the walking distance along the nav mesh from the chapter's start; on c1m1 it
    reaches 1209 of 1252 areas, 16196 units at the farthest.
  - **Fallback:** the basic spawner (about 20 around you, groups of 2–5) is kept. SELECT+LEFT
    switches between them, and the game switches to it by itself if it stays under 25 fps for
    10 s. The log shows the phases, intensity and mobs.
  - Not yet: specials, Tanks and Witches, panic events, finales, and the population by place
    (`scripts/population.txt`).
  - Host test `director_test`: relax and build-up timing, early relax end on progress, intensity
    gain and decay, the peak cycle, mob timing, sizes and the behind chance over 200 seeds, and
    c1m1's flow.

## 0.41.0: panic events, crescendos and finales; spawning and despawning like the game

### Fixed
- Infected now despawn soon after they fall far behind. [Bin] `z_discard_range` (2500, "Discard
  Zombies farther away than this") now applies to chasing infected too: before, anything chasing
  the player was never removed. The check runs every 0.5 s instead of every 2 s, in both spawning
  modes. Only infected that are not drawn (outside the view or the PVS) are removed.

### Changed: spawning
- Each nav area carries L4D2's spawn attributes ([Data] the 4 extra bytes per area; the bits were
  checked on c1m1, where PLAYER_START covers the start room and CHECKPOINT both saferooms).
  Wanderers skip EMPTY, PLAYER_START and CHECKPOINT areas. Mobs skip NO_MOBS, PLAYER_START and
  CHECKPOINT areas.
- Wanderers populate each nav area once per map, and never areas behind the survivor's progress.
  [Bin] `cleared_wanderer_respawn_chance` is 0, so cleared areas stay clear. They now appear ahead
  in unexplored areas instead of refilling around the player.
- [Bin] A mob or panic wave first sends living wanderers at the player (server.dll: "wanderers
  grabbed for an IT mob"), nearest first within `z_spawn_range`. Only the remainder spawns.

### Added: map scripting for the director
- `info_director` inputs: PanicEvent, ForcePanicEvent, ScriptedPanicEvent, BeginScript and
  EndScript go to the director. RunScriptCode and RunScriptFile are logged as not run.
- Outputs back to the map: OnPanicEventFinished, OnCustomPanicStageFinished, and OnGameplayStart
  (fired with the map; 25 maps hang events off it, and before this nothing fired it).
- Panic events follow [Bin] server.dll's stage machine: MEGA_MOB, then WAIT_FOR_COMBAT_TO_END,
  then PAUSE (`director_panic_wave_pause_min/max`, 5–7 s). A wave is `z_mega_mob_size` (50)
  infected, arriving in batches within `z_common_limit`.
- Director scripts: all 347 of the game's VScripts ship encrypted (`.nuc`), and this port does not
  decrypt them. A script's effect is therefore read from its name ([Ours], `director::script_kind`):
  - onslaught, crescendo, panic, ambush, minifinale, alarm, wave or mob: waves until EndScript;
  - quiet or cooldown: no mobs or wanderers until EndScript;
  - any other name (reserved_wanderers, no_bosses, ...): logged, with no change yet.
- `trigger_finale`: using it fires FirstUseStart or UseStart. FirstUseStart needs a second use
  after FirstUseDelay; UseStart starts the finale after UseDelay. ForceFinaleStart and
  GauntletStopPanic are handled, and FinaleEscapeFinished ends the campaign. Its outputs
  (FinaleStart, FinalePause, FinaleEscapeStarted, EscapeVehicleLeaving, FinaleWon) now fire; they
  were dropped before because they are not named On*.
- Finales follow [Bin] server.dll's stage names: HORDE_ATTACK_1, HALFTIME_BOSS, HORDE_ATTACK_2,
  FINAL_BOSS, then HORDE_ESCAPE. Each horde stage has `director_finale_panic_waves` (2) waves, with
  `director_finale_stage_delay` (5 s) between stages. A gauntlet (type 1) is a horde until
  GauntletStopPanic; a scavenge finale (type 4) is a horde until the map ends it. Boss stages pass
  at once, because there are no Tanks yet. 10 s after the rescue leaves, the game fades back to
  the menu.
- The map's events run in both spawning modes, so the basic fallback no longer stalls a map waiting
  on OnPanicEventFinished.
- Converter: `trigger_finale` models (radios, switches) are placed as props. Reconvert the maps to
  see them.

### Not yet
- Special infected, Tanks and Witches. Scavenge finales (c1m4, c6m3, c14m2) cannot be finished
  until gas cans can be carried and poured. VScript code (minigames, scripted counters) does not
  run.

## 0.42.0: clean-room director scripts (2026-12-08)

### Changed
- The game's VScripts (`scripts/vscripts/*.nuc`) are now decrypted locally to read what they do
  (user decision, replacing "not decrypted"). Nothing from them is shipped or copied. Every script
  the campaigns use has a clean-room version in `source/game/director_scripts.cpp` (all those the coop campaigns load;
  c14m2_survival runs only in survival mode),
  their values cited [Data]. The old guess from script names (`script_kind`) is gone.
- DirectorOptions come in layers: the BeginScript script over the finale's script over the finale
  stage's options over director_base over the cvars. [Data] c4m5's finale deletes a key from
  LocalScript so that its own value shows through.
- The director reads these options:
  - spawn limits and range: CommonLimit, MegaMobSize, ZombieSpawnRange, HordeEscapeCommonLimit
  - mob timing and size: MobSpawnMinTime/MaxTime, MobMinSize/MaxSize, MobSpawnSize,
    MobMaxPending, MobRechargeRate, PreferredMobDirection
  - tempo: SustainPeakMin/MaxTime, IntensityRelaxThreshold, RelaxMin/MaxInterval,
    RelaxMaxFlowTravel
  - wanderers: AlwaysAllowWanderers, NumReservedWanderers (wanderers a mob may not take)
  - panic and stages: PanicForever, PausePanicWhenRelaxing, MinimumStageTime
  - kept for later: special infected and boss limits
- Crescendos now behave as the game's scripts make them. An onslaught is mobs on a 1–2 s timer
  of the script's size and direction, not panic waves. Director.ResetMobTimer() brings a mob as
  soon as the tempo builds up. A "quiet" script sets CommonLimit 0. [Ours]: when a script loads,
  a running mob timer longer than its MobSpawnMaxTime is cut to it.
- A mob the common limit can't fit waits as pending up to MobMaxPending. [Ours]: none waits when
  no script sets it.

### Added
- Custom finales: each finale script's A_CustomFinale stages run in order, then the escape.
  - PANIC: waves of MegaMobSize.
  - TANK: ends at once; there are no Tanks yet.
  - DELAY: seconds, and fires FinalePause.
  - SCRIPTED: loads the stage's script and ends on EndCustomScriptedStage.
  - Every stage that ends fires OnCustomPanicStageFinished; c2m5's concert counters count these.
  - Stage names follow [Data] director_base: FINALE_CUSTOM_PANIC/TANK/DELAY/SCRIPTED.
- Finale scripts covered:
  - The five radio finales (c8m5, c9m2, c10m5, c11m5, c12m5), plus c2m5, c3m4 and c4m5.
  - c14m2: its difficulty-dependent stage list and the lighthouse EntFires.
  - c7m3: random panic/tank order, and generator buttons through RunScriptCode
    GeneratorButtonPressed() and AdvanceFinaleState. Its Update() logic and the "start the
    generator" line through OnUserDefinedScriptEvent1.
  - Scavenge finales (c1m4, c6m3): their per-stage options, the c1m4_delay stages driven by the
    map's own timers through EndDelay(), and MinimumStageTime.
- Gauntlet finales (c5m5, c13m4) run director_gauntlet. Its RecalculateLimits() is reimplemented:
  the mob size and limit follow progress over the bridge and the survivor's speed.
- ScriptedPanicEvent runs the script's stages (c3m1 and c9m1: two waves, then 1 s), then fires
  OnPanicEventFinished.
- RunScriptCode calls with a clean-room version: EndDelay, AbortDelay, GeneratorButtonPressed,
  EnableEscapeTanks. Other calls are logged as having no version yet (c2m4's carnival games).
- EntFire calls made by scripts reach the map's entities. Examples: c10m3's church panic, the
  scavenge delay timers, c7m3's generator start, and c14m2's lighthouse.
- `info_director` EndCustomScriptedStage; `trigger_finale` AdvanceFinaleState, which only works
  while the trigger is enabled.
- Script names that have no script (c1m2's "C1M2_reserved_wanderers", c9m2's "c9m2_nobosses")
  load nothing, as in the game.
- Where a script branches on game mode or platform, the PC coop branch is used. The single-player
  branch is used for gas-can counts, because the Vita has one player.

### Not yet
- Special infected, Tanks and Witches. Their options are kept, and tank stages pass at once.
- Scavenge finales can't be finished: carrying and pouring gas cans doesn't exist yet. c1m4 and
  c6m3 wait in their first onslaught stage until gas cans are touched, as in the game. c14m2
  waits in its gauntlet stage.
- ZombieSpawnInFog. The mega mob warning sound (the call is only logged). c2m4's carnival
  minigames.

## 0.43.0: scripted props, the response system, population, hearing, collision (2026-12-09)

From the 2026-12-09 hardware report: c1m1's helicopter sat still; commons were missing or came as
a constant horde, and one pistol shot alerted all of them; c1m2's intercom said nothing, the gun
shop door stayed shut and an invisible wall blocked the store doors; and there were collision
problems on most maps. Every fix below is in the engine, not per map.

### Added
- **Animated props** (`source/app/prop_anims.*`): a `prop_dynamic` that has a `DefaultAnim`, or
  that a `SetAnimation` / `SetDefaultAnimation` output names, is drawn skinned and posed by the
  runtime animator, and its baked static copy is hidden. [SDK] behaviour:
  - SetAnimation plays a sequence once and fires OnAnimationDone at its end. Then the default
    animation plays again if the map gave one; otherwise the last frame holds.
  - SetAnimationNoReset, SetDefaultAnimation and SetPlaybackRate are supported.
  - c1m1's rescue helicopter flies its 13 s `c1m1_intro_chopper` path. c1m2's gun shop door
    opens, and the tanker debris, awning and cables play their `debris` sequences.
- `chrconv --map NAME` (use with `--dir props`): converts every animated prop model the map uses,
  with its lump patches applied. The converter window has a new "Animated props" step.
- The skinning limit goes from 80 to 128 bones (the helicopter has 81, tanker debris up to 121).
- **Response system** (`source/game/talker.*`, a clean-room version of [SDK] the AI_ResponseSystem):
  - Reads the game's own `scripts/talker` files: criteria, rules, response groups (norepeat,
    sequential, speakonce, odds, weights), ApplyContext with durations, world contexts, and
    matchonce.
  - Responses play their scene's voice line ([SDK] `scenes/scenes.image`, VSIF v3) and run their
    `fire` and `then` follow-ups.
  - `SpeakResponseConcept` reaches every entity and the player.
  - c1m2's intercom: Whitaker answers ("C1M2GunRoomDoor" picks his rule), and his response's
    `fire relay_gunshop_door Trigger 6` opens the door. The map's 45 s fallback is still there.
  - The survivor is the one chosen in the menu (Gambler, Producer, Coach or Mechanic).
- `sndconv` exports the talker files (following their #includes) and `scenes/scenes.txt`, and
  converts every scene's voice sound. That is 15,870 lines; the sound bank grows to about 2.2 GB.
  The Vita reads waves with 64-bit offsets, because newlib's fseek stops at 2 GB.
- **Per-campaign commons** (`source/game/population.*`): [Data] `scripts/population.txt` picks the
  common models.
  - Each map loads the sets its nav mesh names: the region ("c1streets" on c1m1/c1m2, with 5 %
    CEDA; "gatorpark"; "defaultmilltown"; "crescentcity"; …), then area places, then "default".
  - Models with the most weight load first, up to 10 per map.
  - Mobs use a set's `_mob` variant where the file has one.
  - `.vnav` now carries area places and the region name. The layout is unchanged; older files
    read as having none.
  - `chrconv --population` converts all 57 models the file names. Two of them, common_male02 and
    common_male_suit, have 420 skin families; the skin-table limit is raised from 256 to 4096.
- **Gunfire hearing** ([Bin] z_hear_gunfire_range 200, z_force_attack_from_sound_range 750):
  - A calm common hears a shot within 750 units only with a clear line from its head; within 200
    units it hears the shot regardless.
  - Hearing a moving survivor also needs line of sight or the 200-unit range.
  - Commons no longer hear through walls across the map.

### Fixed
- **Invisible walls at scripted doors.** Props that are named or parented now own their collision
  hulls, which move or vanish with the entity. Before, only doors and breakables did, and the rest
  were baked into the static world: c1m2's store doors kept blocking after they opened. c1m2 now
  has 67 entity hull sets instead of 19.
- **Brush entities solid to survivors** get collision. Covered:
  - func_brush by its Solidity and StartDisabled
  - func_wall, func_lod, func_detail and the toggled func_wall_toggle
  - func_movelinear, func_rotating and func_tracktrain by their non-solid flags
  - func_physbox(_multiplayer), func_monitor and func_reflective_glass
- `prop_dynamic` `solid 0` is passable. DisableCollision and EnableCollision work.
- Player clips are on by default.
- The hunter model is no longer used as a common: the crowd takes `common_*` models only.

### Not yet
- Uncommon infected behaviours: CEDA fire immunity, the clown's squeaker, riot armour, mud
  crawling, Jimmy Gibbs. They have their models only.
- Body-group variety per common, such as common_male02's 3 heads.
- Scenes with several sounds (21 of them) play only their first sound. `then any` needs AI
  survivors.
- Carryables, the remaining weapons, and dismemberment/gibs. These are next.

### Converter
- The converter window skips steps it has already finished. Each finished step is recorded in
  `<output>\converter_steps\` with its tool version and arguments, and a step whose record
  matches is skipped. Maps converted on or after 2026-12-09, before records existed, count as
  done.
  - A new "Convert finished steps again" box forces every step to run.
  - When a tool's output changes in a later version, its steps run again by themselves.
- sndconv no longer holds the sound bank twice. Peak memory for the full voice bank drops from
  about 4.5 GB to 2.6 GB. It prints progress every 500 waves.

### Reconvert
- Run every map again (collision, places and props), then the "Sounds, music and voices",
  "Animated props", "Infected" and "Game text and scripts" steps.

## 0.43.1: startup crash and animated-prop helpers (2026-12-09)

### Fixed
- The game crashed on startup right after loading the sound mixers. The talker's startup log
  line used `%zu`, which the Vita's C library does not support. That shifted the later
  arguments, so `%s` read a bad pointer and crashed in `strlen`. Both crash dumps from the
  Vita showed this. The talker line and the ladder count now cast to `unsigned` and use `%u`,
  as `platform/log.h` says to.
- Animated props: five helper models have materials with no base texture: the camera rigs
  (`ghostanim` and similar) and one joint that uses the `black` shader. chrconv counted each
  of these as a failure, so the step ended with exit code 1. They now get `VCHRM_NODRAW`,
  and the character renderer skips them instead of drawing white quads.

## 0.43.2: the wandering population and director fixes (2026-12-09)

Reported on the Vita (c1m1): too few wanderers, a horde at the first door, and being overrun
the moment the elevator doors opened. The log showed why.

### Fixed
- **Starting over kept the director running.** Respawning (dying, or SELECT+CIRCLE) restarted
  the map's scripts but not the director. A panic wave that was still running carried on, and
  its last 7 infected came at the survivor in the start room. Intensity also stayed at 1.0,
  which held off wanderers for 100 s. A respawn now starts a new round: the director, the
  talker's contexts, the wandering population and the survivor's progress all reset before
  the map's scripts start.
- **The director now waits for the survivor to leave the starting safe area** ([Bin] "survivors
  have left the starting safe area", player_left_start_area). The pacing and the mob timer do
  not run while the survivor is on a PLAYER_START or CHECKPOINT nav area. Before, the first
  mob's timer was already counting down in the start room.
- **Mobs and panic waves spawn from the farthest valid area found** ([Ours]), still out of sight
  and within z_spawn_range. Before, they used the first valid area, often 550–700 units away,
  so they arrived within 2–3 s.

### Changed
- **Wanderers are a map population** (new `game/wanderers.h`; [Bin]
  `TerrorNavMesh::MaintainWanderingPopulation`, `z_wandering_density` 0.03). When a round
  starts, every nav area that is not EMPTY, PLAYER_START or CHECKPOINT gets its share
  ([Ours] reading: 0.03 per 25 x 25 cell). c1m1 holds 241. Each second, the nearest
  populated areas out of sight, 550 units (z_spawn_safety_range) to the spawn range away and
  not behind the survivor's progress, spawn their wanderers, up to z_background_limit (20).
  A wanderer removed far away before it noticed the survivor goes back to its area. Before,
  2–5 appeared every 2 s in one random reachable area.

### Not yet
- The elevator's panic event (c1m1 `relay_stop1_hard1`: ForcePanicEvent 1.5 s after the door
  button) is the map's own timing. The regular mob that came just before it in that run
  (17 infected, 193 s) was the mob timer. Not yet checked on the Vita: how both feel after
  these changes.

## 0.44.0: weapons, items, carried props, calmer infected (2026-12-09)

### Added
- Weapons and items lying in the map, taken with CIRCLE when aimed at within reach ([Bin]
  player_use_radius 96, z_use_tolerance 0.82). Sources:
  - weapon_<name>_spawn and weapons placed as themselves.
  - weapon_spawn ("weapon_selection" groups) and weapon_item_spawn ("itemN" = [Bin] weapon ID N).
  - weapon_melee_spawn ("any" or a name), weapon_ammo_spawn piles and gas can spawns.
  - Carried prop_physics, matched by the world model in their script (the c1m2 cola, gas cans,
    propane, oxygen, fireworks, the gnome).
- `game/items`, a catalog built from the game's own weapon and melee scripts (slot, viewmodel,
  world model, ammo type, the gun rules and sounds). It holds the inventory: primary, secondary,
  throwable, kit, pills and carried slots.
  - Reserve ammo uses the [Bin] ammo maximums, and ammo piles refill it.
  - A second pistol makes dual pistols.
  - Taking a weapon puts the old one down where the new one lay.
  - Host test: `items_test`.
- Every gun fires with its own script (damage, spread, cycle, pellets, clip, penetration, sound,
  muzzle flash), and reloads draw from the reserve.
- Melee weapons and the chainsaw kill commons in the shove's cone ([Bin] melee_range 70).
- First aid kit: hold R for 5 s to heal 80% of missing health and clear black-and-white.
- Pills (+50) and adrenaline (+25) give temporary health.
- Carried props: hold R at a point_prop_use_target for 2 s. This fires OnUseStarted, then
  OnUseFinished; letting go fires OnUseCancelled. The c1m2 cola can now be delivered to the gun
  shop door. Pressing R elsewhere puts the prop down.
- D-pad left/right switch between carried weapons and items.
- HUD: reserve ammo beside the clip, and filled kit, pills and throwable slots.
- chrconv `--weapons view|world` converts every viewmodel, the arms (per survivor) and the
  weapon scripts with an index, or the world models and the maps' ammo piles. It replaces the
  converter window's "Pistol and arms" step with "Weapons and arms" and "Weapons and items in
  the world".

### Changed
- The arms match the chosen survivor ([Data] CharacterViewmodelAddon). Before, they were always
  Nick's.
- Infected perception:
  - Walking and crouching are no longer heard; only running (over 150 units/s) is.
  - An infected that was alerted from afar calms down (ACT_TERROR_ALERT_TO_NEUTRAL) once it
    loses sight of the survivor, unless it was alerted close by ([Data] acquire range) or by
    gunfire. Vision while alert uses [Bin] z_vision_range_alert 1500.
- Character textures: when GPU memory runs low, a model's later skin variants share the first
  one instead of failing to load, and a failed texture falls back to a loaded variant instead of
  white. This targets the white infected on No Mercy; it is not yet confirmed on that map.

### Added (second pass)
- Molotovs, pipe bombs and bile jars:
  - Hold R to pull the pin, release to throw. The throw is the game's grenade throw: speed
    (90 − pitch) × 6, up to 750, plus your own velocity.
  - A molotov bursts into a spreading fire (`game/inferno`, host-tested). [Bin] inferno cvars:
    up to 32 flames, 50 apart, lasting about 15 s each, spreading at most four steps from the
    first. Commons that walk into it catch fire and burn to death ([Bin] inferno_damage 40 a
    second), and standing in it burns you.
  - A pipe bomb beeps faster and faster ([Bin] 0.5 s down to 0.1 s), draws commons within 1500
    to claw at it, and blows up after [Bin] 6 s. It kills within 180 and knocks down within 250
    ([Bin] grenade launcher radii, [Ours] used for every blast).
  - A bile jar covers the commons within [Bin] 110 for 20 s. The others come for them and tear
    them apart.
- Carried props (gas cans, propane, oxygen, fireworks, the cola, the gnome) are thrown with R
  instead of put down. Shooting a gas can or fireworks crate starts a fire; shooting a propane or
  oxygen tank sets off a blast.
- Upgrade packs: hold R for [Bin] 1.9 s to set the box down. Use it to load the primary with a
  clip's worth of incendiary rounds (they set the hit common alight) or explosive rounds (they
  knock down the commons near the hit).
- Chainsaw: [Bin] 100 damage every 0.1 s within 50 units and a 30° cone. Its noise draws the
  commons. It burns a unit of its 30 fuel each second of revving ([Ours] rate). When empty it is
  dropped and the pistol comes back.
- Item thinning by the director, [Bin] rules:
  - Item spawns within director_item_cluster_range 50 of each other form a cluster. Each cluster
    holds one item, or three on a finale map.
  - Each kind of item gets director_*_density 6.48 per 100 yards square (the pistol's 4), from
    the map's walkable nav area.
- Reload, pump and deploy sounds for every gun come from its viewmodel's own sound events. The
  pistol keeps its survivor-gesture sounds.
- HUD: each weapon and item slot shows its own icon from the weapon scripts' TextureData. The
  chainsaw shows its fuel.
- Converter:
  - hudconv converts every weapon icon the scripts name.
  - sndconv converts every sound in scripts/game_sounds_weapons.txt, plus pickup, pill, melee
    and explosion sounds.
  - pcfconv adds every gun's muzzle flash and the fire, blast, fuse and bile effects.
  - chrconv `--weapons world` adds the upgrade boxes.

### Not done yet
- The defibrillator can be carried, but there are no other survivors to revive.
- Burning and biled commons have no fire or bile effect on their bodies yet. The ground fire,
  bursts and blasts do have effects.
- Oxygen tanks go off at once, without the game's hiss first.

## 0.51.4

### Added (host-tested; not yet on the Vita, FTP was off)
The rest of the loading screen ([Data] loadingprogress.res; [Bin] gameui.dll's LoadingProgress, poster type):
- The CampaignFooter band: black at alpha 175 from r60 to the bottom, across the screen. It is drawn over the poster and under the bar.
- The WorkingAnim spinner (common/l4d_spinner -> engine/l4d_spinner, 10 frames): 45 units square in the top right, its corner at W - 85 - 22, 70 - 22. It steps one frame per progress update at most every 0.1 s, the first 0.2 s after the screen opens. hudconv writes each frame as textures/vgui/l4d_spinner_<n>.vtex.
- "Joining a Campaign game." (#L4D360UI_Loading_GameMode_coop, DefaultLarge) at 22, r55, and "Starring: " (DefaultMedium) at 22, r39, in Label.TextColor.
- No names follow "Starring: ", as on the PC: the game puts the names in a dialog variable, but the PlayerNames label has no text token to show it.
- The campaign title and tagline only appear in languages other than English, so they are not drawn.
- My own choices: the game mode is always coop (our menu only starts campaigns), and the spinner wraps around its 10 frames.

## 0.51.3

### Added (host-tested; uploaded, not yet verified on the Vita)
- Each campaign's own loading screen ([Data] resource/ui/l4d360ui/loadingprogress.res; [Bin] gameui.dll's LoadingProgress):
  - The poster is the mission's "poster" key. A 16:9 screen with "fullscreen" set shows posterImage_widescreen stretched over the whole screen (the game switches to it at 1.5999:1 or wider). A map in no mission uses loadingposterdefault.res.
  - The base game's bar sits in the bottom-right corner (r158 r45, 135 x 33 in the res file's 480-tall units). vgui/loadingbar is drawn up to the progress, with vgui/loadingbar_bg over the whole bar.
  - "Loading" (#L4D360UI_Loading, DefaultBold, OffWhite) is right-aligned above the bar.
  - hudconv converts all 14 campaigns' posters, the default poster, both bar textures and the DefaultBold font, and lists the posters in resource/menu_missions.txt. The Windows converter is rebuilt.
  - The bar's steps are my own (0, 0.6 after the map, 0.7 after sounds, then 0.8, 0.9, 1). The game's come from its engine's load stages.
- Map-placed Witches ([Data] c6m1's bride): info_gamemode fires OnCoop and OnCoopPostIO as the map starts. info_zombie_spawn's SpawnZombie places a Witch of population "witch" or "witch_bride" at its origin and angles ([Bin]). StartleZombie startles her, and the spawner's OnStartled fires once she is startled (c6m1: the panic event and the storm relay).
- The wandering Witch ([Bin] WitchWander). Witches wander when the map's worldspawn "timeofday" is 2-4 (morning to dusk, e.g. c1m1 3, c4m1 4) or witch_force_wander is set:
  - She walks at 35 on ACT_TERROR_WITCH_WANDER_WALK to a random point in the middle half of a nav area. The area is within 960 units, at least 36 x 36, within 120 units of her height, and not NOTHREAT.
  - Between walks she plays ACT_TERROR_WITCH_WANDER_IDLE. A failed path waits 3-6 s; being stuck drops the path and waits 1-2 s. Alone, she says WanderWitchZombie.Despair every 4-6 s.
  - A survivor within z_witch_wander_personal_space (240) starts z_witch_wander_personal_time (10 s). Meanwhile she growls every 1-2 s by the time left: GrowlLow, GrowlMedium under half, GrowlHigh under a quarter.
  - When it runs out: ACT_TERROR_WITCH_WANDER_ACQUIRE and WitchZombie.Scream, then the attack.
- The Tanks' victory ([Bin] mission_lost): once no survivor is left standing, every living Tank on the ground plays ACT_TERROR_HULK_VICTORY. A second Tank plays ACT_TERROR_HULK_VICTORY_B.

### Changed to the game's rules ([Bin] server.dll)
- The Witch's attack: she keeps running at her victim (ACT_TERROR_RUN_INTENSE, or ACT_TERROR_RUN_ON_FIRE_INTENSE when burning). Within 1.5 x z_witch_attack_range of a victim she can see, she swings ACT_TERROR_ATTACK as a gesture over the run. Before, she stopped for a full-body ACT_TERROR_ATTACK_CONTINUOUSLY, which was my own choice.
- Looked at: the aim within cos 0.98 of her eye, her hull's centre or her feet (CTerrorPlayer's IsLookingAt). Before, one point 40 units up.
- Set on fire, a Witch goes straight for the survivor who lit her (WitchBurn).
- A burning Tank says HulkZombie.PainFire every 3-5 s instead of its mood lines. (0.51.2 wrongly said agents did not burn; molotov fire has burned them since 0.44.)

### Host tests
- witch_swings_over_her_run: gesture, never leaves the run, hits land.
- wandering_witch_walks_then_attacks_who_stays_close: GrowlLow at once, GrowlHigh at 8.9 s, Scream at 10 s, then the attack. The walking itself is not covered: the test world has no nav mesh.
- tanks_celebrate_a_lost_mission.
- info_gamemode_spawns_the_zombie_and_startle_reaches_it.
- menu_test now checks every campaign's poster, the default poster and the bar textures.

### Still my own choices / not done
- Wandering: "within 960" is a straight line (the game measures along the mesh), and the path cost is ours (the game uses WanderingWitchPathCost). Her proximity music (z_witch_wander_music_*) and head turning are not done. Only the player counts for her personal space.
- A crouched Witch's ACT_TERROR_CROUCH_RUN_INTENSE: our infected never crouch.
- Tank: what sets its "engaged" mood; escape Tanks; the downed survivor's pound; rock-throw details; ledge climbing.
- Flashlight: shadows; traces that stop at characters; phong on models.

## 0.51.2

### Fixed (uploaded, not yet verified on the Vita)
- Characters, pickups and the viewmodel vanished in 0.51.1: the per-vertex flashlight edits broke the character shader. Reverted; the flashlight on characters is now its own pass (below).
- Commons missing ("no usable animation library ... skipped"): the animation library table had room for 16 and was full. It holds 32 now, and libraries no loaded model uses are released when a map loads and when the special variants are set.
- Shooting made no sound, fired no bullets and broke no glass on a map whose commons all failed to load: the whole block hung on "the crowd has models". It now hangs on the crowd's renderer being ready.

### Changed: the flashlight, 1:1 with the game (replaces 0.51.1's own choices)
- Where it sits ([Bin] client.dll's flashlight update): from the viewmodel's "flashlight" attachment when holding a primary or secondary weapon (r_flashlight_attach_to_viewmodel 1), otherwise 5 right and 5 down from the eye, and always the offset on a ladder. A 2-unit box swept from the eye to that point stops it at walls. The beam is swept 1.5 units wide along the view (out to 32 units, 80 through water). Near a wall the light pulls back by the hit distance, eased 0.2 a frame, and the near plane moves to 4 + 0.3 of that distance.
- Brightness ([Bin] stdshader_dx9.dll): r_flashlightbrightness 0.25 with HDR, 2.0 without. We draw LDR, so 2.0.
- The cookie is projected with the game's texture coordinates ([SDK] 0.5, -0.5 plus 0.5). The falloff is saturate(constant + linear/d + quadratic/d²) faded from 0.6 of the far distance, times N·L.
- Characters: a skinned additive pass with the same cookie, falloff and N·L, culled against the light's frustum.
- Props: lit with their own normals. vmap version 12 stores a normal per prop vertex. Version 11 maps still load, with props unlit by the flashlight until reconverted.

### Witches ([Bin] server.dll's Witch behaviours)
- Firing a weapon within half a second makes the player hostile to her, at any range (the game's weapon-fired timer). Before, only the flashlight and personal space did.
- Her victim incapacitated, she says WitchZombie.RageBeforeKillingFrenzy and plays ACT_TERROR_WITCH_KILL_DISPLAY through where she stands. Then ACT_TERROR_WITCH_KILL_LOOP with WitchZombie.Scream, and WitchZombie.KillingFrenzy after 1 s, then every 0.5-1 s. The victim moving more than 60 units from where they lay ends the kill.
- Retreat: ACT_TERROR_WITCH_IDLE_PRE_RETREAT first, then ACT_TERROR_WITCH_RETREAT. WitchZombie.RetreatHorror plays at once and every 1.5-2.5 s. She is removed only after z_witch_retreat_min_duration (10 s) with no survivor within z_witch_retreat_exit_range (1000), unseen for z_witch_retreat_exit_hidden_duration (10 s).

### Tanks ([Bin] server.dll's special-infected voice and mood)
- Mood is checked every 0.25 s. Normal turns alert on sight within the last 1 s, or when the survivor is more than 45 degrees below it. Alert goes back to normal after 5 s unseen. Engaged goes back to normal after 25 s.
- Voice: HulkZombie.Yell on turning alert (next line 3-5 s later), then Yell every 4-6 s. While normal: HulkZombie.Growl one time in four, otherwise HulkZombie.Breathe, every 1-2 s. HulkZombie.Die on death. This replaces 0.51.0's own Yell/Growl choice.

### Host tests
- the_flashlight_sits_beside_the_eye_in_the_open and the_flashlight_pulls_back_from_a_near_wall: the pull-back lands at 13.5.
- witch_kills_her_downed_victim_in_order: display and rage together; loop and scream at 3.4 s; frenzy 0.97 s later.
- tank_yells_on_sight_then_every_few_seconds.

### Not done yet
- Flashlight shadows (r_flashlightdepthtexture 1, 1024²): not drawn. Flashlight traces do not stop at characters. No phong on models under the flashlight.
- The Tank: HulkZombie.PainFire (agents do not burn yet); what sets "engaged"; escape Tanks; the incapacitated punch's pound; rock-throw details; the victory clip; ledge climbing.
- The Witch: wandering Witches, WitchBurn, the bride from the spawnflag, attack range x1.5, and the point she checks for being looked at (pos + 40, my own).
- The Windows converter needs rebuilding for vmap 12.

## 0.51.1

### Added (host-tested; uploaded, not yet verified on the Vita)
- Third person while held by a Hunter, Smoker, Jockey or Charger. The camera sits [Bin] cam_idealdist 150 units behind the view (client.dll's cvars; cam_collision 1, stopped by the world with a 14-unit box, [SDK, from memory] CAM_HULL_OFFSET). Your own survivor is drawn, playing [Data] the held clip:
  - Hunter: ACT_IDLE_POUNCED.
  - Smoker: ACT_TERROR_DRAGGING_FROM_TONGUE while pulled, ACT_TERROR_STANDING_CHOKE_FROM_TONGUE once choked, ACT_TERROR_HANGING_FROM_TONGUE off the ground.
  - Jockey: ACT_TERROR_JOCKEY_RIDDEN. Charger: ACT_TERROR_CARRIED, then ACT_TERROR_CHARGER_POUNDED.
  - The bots play the same clips when held (before, they only slid along).
  - The Boomer does not hold anyone, so its vomit stays first person.
- The Tank's punch throws a standing survivor ([Bin] server.dll's punch handler): away from the Tank along the ground with 0.2 up (normalised), at z_tank_throw_force (800), first lifted 18 units. You have no control in the air, then get up for the length of [Data] ACT_TERROR_TANKPUNCH_LAND. Bots are thrown the same way, playing ACT_TERROR_IDLE_FALL_FROM_TANKPUNCH and then the landing clip. A survivor already down is not thrown (HulkZombie.PunchIncap).
- The Witch's voice and pose follow the game's rules ([Bin] her behaviour's growl function, replacing my own guesses):
  - Calm: WitchZombie.Despair every 4-6 s.
  - Angry: WitchZombie.GrowlLow below anger 0.3, GrowlMedium below 0.6, GrowlHigh above. The next growl comes 0.75-1.5 s later (1.5-2 s from 0.6 up), or at once when the anger crosses up into a higher band.
  - Her pose is ACT_TERROR_WITCH_ANGRY below anger 0.54 and ACT_TERROR_WITCH_ANGRY_HIGH from 0.54 (before: my own switch at 0.5).
  - Someone stepping into her personal space (100) in sight: WitchZombie.Surprised, then her first growl a second later.
  - Attacking: WitchZombie.Rage every 1-2 s. Her victim down: RageBeforeKillingFrenzy once, then the kill loop. Running off: RetreatHorror.
- The other Witches and Tanks: [Data] each chapter's missions keys TankVariant, WitchVariant, HunterVariant, SmokerVariant and BoomerVariant pick the models:
  - hulk_l4d1 and the L4D1 Hunter, Smoker and Boomer on the L4D1 campaigns.
  - hulk_dlc3 on c7m1, and witch_bride on c6m1.
  - hudconv writes the keys into resource/menu_missions.txt; the runtime swaps the special's model when a map loads (if the model was converted). The converter script and the Windows converter now also convert these six models.
- The flashlight (D-pad up; SELECT + up now switches vsync). Values from [Bin] client.dll's cvars: r_flashlightfov 53, near 4, far 750, constant 0, linear 100, quadratic 0, offset 5 right and 5 down from the eye. Sounds are [Data] Player.FlashlightOn and Player.FlashlightOff.
  - The world and static props get an extra additive pass: the base texture times the [Data] effects/flashlight001 cookie projected from the light, times the falloff ([SDK, from memory] saturate(constant + linear/d + quadratic/d²), fading out from 0.6 of the far distance), times N·L, faded by the fog.
  - Characters get it per vertex.
  - The Witch counts a flashlight aimed at her (within cos 0.98) from within 400 units, in sight, as hostile ([Bin]).
  - hudconv converts the cookie into textures/effects/flashlight001.vtex.
- The converter keeps the survivors' held, thrown and getting-up clips (ACT_IDLE_POUNCED, ACT_TERROR_*TONGUE*, ACT_TERROR_JOCKEY_RIDDEN, ACT_TERROR_CARRIED, ACT_TERROR_CHARGER_*, ACT_TERROR_HIT_BY_*, ACT_TERROR_IDLE_FALL_FROM_*, ACT_TERROR_TANKPUNCH_LAND, ACT_TERROR_TANKROCK_TO_STAND).
- Host tests: a_tank_punch_throws_the_survivor (784 across and 157 up; lands about 390 units away) and witch_growls_and_poses_by_her_anger (GrowlLow at once, GrowlMedium at 1.5 s, the high pose at 2.7 s, GrowlHigh at 3 s, Rage at 5 s, standing 200 units off).

### Still my own choices
- Which held clip plays when (above), and the camera in third person going straight back along the view.
- The flashlight on characters has no cookie: per vertex, a cone the size of its frustum. It does not swing behind the view (r_swingflashlight) and comes from the eye even in third person.
- The flashlight on props takes them as facing the light (props have no normals here).
- KillingFrenzy plays as her kill loop starts.
- Thrown by a punch, the view stays first person.

### Not done yet
- The Witch's Agitated_Idlenoise layers, wandering Witches (witch_force_wander), escape Tanks, and the bride from a witch entity's spawnflag (0x1000) rather than the missions file.
- The Tank's first-person arms variants (TankArmsVariant), only needed when playing as a Tank.
- Bots do not use flashlights.

## 0.51.0

### Added (host-tested; uploaded, not yet verified on the Vita)
- The Tank ([Data] models/infected/hulk.mdl, anim_hulk; [Bin] server.dll):
  - Health: z_tank_health 4000, times 0.75 on Easy, 1 on Normal and 2 on Advanced and Expert (ZombieTankHealth). Speed z_tank_speed 210.
  - Punches a survivor within tank_attack_range (50), on its own clip's hit event. The punch reaches tank_swing_range (56) within tank_swing_arc (180 degrees). Next punch after tank_swing_interval (1.5 s), or tank_swing_miss_interval (1 s) after a miss. A survivor on the ground gets the low punch.
  - Damage per hit in co-op: 24 on Easy and Normal, 33 on Advanced, 100 on Expert.
  - Throws a rock (models/props_debris/concrete_chunk01a) at a survivor farther than tank_throw_allow_range (250) and in sight, every z_tank_throw_interval (5 s). The rock leaves at z_tank_throw_force (800), aimed tank_throw_lead_time_factor (0.5) of its flight ahead and lofted at most 30 degrees. It bursts on a survivor within z_tank_rock_radius (100), with the same damage, or on the world (tank_rock_throw_impact).
  - Cannot be shoved, ignores pipe bombs, and burns to death in tank_burn_duration (75/75/80/85 s).
  - Its music (Event.Tank) plays while it lives; voices are HulkZombie.*.
- The Witch ([Data] models/infected/witch.mdl, anim_witch; [Bin] server.dll):
  - Sits crying (WitchZombie.Despair). Health z_witch_health 1000.
  - Anger rises at z_witch_anger_rate (0.2/s) while a survivor is within z_witch_threat_normal_range (300), falling off linearly to z_witch_threat_hostile_range (600).
  - A survivor within z_witch_personal_space (100) is hostile and counts to 650. A hostile survivor looking at her (aim within cos 0.98) counts z_witch_hostile_at_me_anger (x2); one not looking counts x1.
  - The anger rate is halved on Easy. With no threat, anger falls at z_witch_relax_rate (0.05/s).
  - At full anger, or when hurt or shoved, she runs at the survivor (z_witch_speed 300) and slashes within z_witch_attack_range (60) on her clip's hit events. Each slash does z_witch_damage (100), or z_witch_damage_per_kill_hit (30) to a downed survivor.
  - Once her victim is dead she runs off (ACT_TERROR_WITCH_RETREAT, at least z_witch_min_retreat_range 750) and is gone past z_witch_retreat_exit_range (1000).
  - Burns to death in z_witch_burn_time (15 s).
- The director's bosses, from server.dll (co-op uses the versus boss plan):
  - At map start it rolls a Witch, then a Tank: 75% on a middle map, 30% on the first map, 10% on the finale. On the first map or the finale, a Witch means no Tank.
  - Each is placed at a flow fraction in versus_boss_flow_min..max: 0.25..0.9, intro 0.5..0.75, finale 0.25..0.6. When both come they are at least 0.1..0.3 of the flow apart.
  - When the survivors' flow + versus_boss_buffer (2200) reaches that point, the boss goes in on the nav area at that flow + 2200, in the first spot within 120 units that no survivor sees, facing a random way.
  - With no hidden spot, the boss moves to 0.1 past the survivors. None before leaving the start area, during a finale, with ProhibitBosses, or while a Tank lives.
- Finale Tanks: the classic finale's halftime and final boss stages each place a Tank near the survivors and wait for it to die. A custom finale's TANK stage places its value's count of Tanks and ends when they are dead. A stopped gauntlet now goes through the final Tank before the escape.
- Converter: chrconv's infected step also converts hulk.mdl, witch.mdl and the rock; pcfconv adds tank_rock_throw_impact.

### Fixed (host-tested; uploaded, not yet verified on the Vita)
- The L4D1 commons were drawn white. Their material ([Data] common_infected_shared.vmt) sets $disablevariation 1: the texture is already coloured and must not be tinted. chrconv now keeps it as it is.

### Still my own choices ([Ours])
- The Witch needs a line of sight to count a survivor as a threat. Her clips are picked by anger (the high agitated clip past half anger). She is gone at the exit range without the game's 10 s out of sight.
- The rock is released above the Tank's head and falls at sv_gravity; it is drawn tumbling, without its dust trail.
- A boss with no hidden spot retries every 0.5 s.

### Not done yet
- The Tank's punch does not send a survivor flying.
- No flashlight exists, so it cannot startle the Witch.
- No wandering Witches on daytime maps, no Witch bride (c6m1), no L4D1 Tank model on L4D1 maps, and no escape Tanks.
- The Tank does not knock props or cars.

## 0.50.1

### Fixed (host-tested; uploaded, not yet verified on the Vita)
- Special infected pacing, from server.dll: the director holds at least 3 special "slots"; a special only spawns from a free slot whose countdown is over, and a death restarts its slot's countdown (SpecialRespawnInterval, 45 s). Before, only the class waited, so another class came straight away.
- The desert rifle (SCAR) fires 3-round bursts, from server.dll: a pull fires 3 shots one CycleTime (0.07 s) apart even if let go; the next burst no sooner than 0.35 s after the first shot.
- The end saferoom: trigger_changelevel (c4m4) ends a chapter like info_changelevel; the chapter ends only with the door shut, every living survivor wholly inside and no infected inside.
- Bots walk all the way into the end saferoom once the player is in, each to its own spot.
- Bots ride moving brushes (elevators, lifts) as the player does (Coach sank through c1m1's elevator).
- The chapter's end: static instead of a fade to black, Event.SafeRoom, then a report of each survivor's kills, special infected kills and headshots (5 s, or X).

### Added (host-tested; not yet on the Vita)
- Dismemberment and wounds on the common infected ([Data] scripts/damagecutout*.txt; [Bin] server.dll's rules, game/cutouts.h): a hit with wound ammo (magnum, rifles, shotguns, snipers, M60, minigun; not the pistol or SMGs) picks a gunshot wound listed for the hitbox hit (fatal ones only on a killing hit; the hunting and sniper rifles take the whole head); at most two, with each wound's exclusions; an explosion kill picks one of the explosion wounds. The body inside the wound's ellipsoids is cut away in the shader and the wound's model fills the hole; one of its limb gibs flies off (300-500 units/s, cl_ragdoll_gravity 386, at most 30) and its gore particle plays. Lists by model: female, L4D1, L4D1 female, CEDA and riot have their own; Jimmy Gibbs and the patient none. [Ours] the L4D1 models are told by their expression animations; no ragged edge texture; gibs stop where they land.
- Every common now wears one of its model's heads and upper bodies, picked at spawn ([Bin] z_randombodygroups 1); chrconv keeps all of a common's sub-models (about 5x the file size).

### Fixed (host-tested; not yet on the Vita)
- Decals no longer hang into the air past a surface's edge: each is clipped to the face of the brush it hit.

### Added (host-tested; uploaded, not yet verified on the Vita)
- Decals: bullet holes on the world by the surface's game material, and blood behind shot infected ([SDK] TraceBleed: up to 172 units along the shot, 1, 2 or 4 traces by damage). [Data] scripts/decals_subrect.txt (pcfconv writes particles/decals.txt and the decal sheets), maps/<name>.vsurf (mapconv: each collision plane's VMT $surfaceprop "gamematerial"; `--surf-only` writes just it). DecalModulate decals multiply the surface (x2); the others are alpha blended and lit by the model lighting. [Ours] squares not clipped to the surface's edges, at most 512 (the oldest goes first), none on moving brushes.

## 0.50.0

### Fixed (host-tested; Vita build only, not yet verified on the Vita)
- Viewmodels: an additive "_layer" sequence now plays over the idle, not over the bare motion (every move was played twice: v_smg's reload took the left hand 36 units off the gun, the real motion 17). Melee swings and draws, additive themselves, also go over the idle (the right swing put the bat ~100 units off).
- Dual pistols fire right, left, right (fire_right / fire_left, and the matching dry fire), with the flash on the gun that fired.
- Muzzle flashes for every gun: pcfconv listed only the last game folder's weapon scripts, so only the pistol's flash was converted (reconvert particles).
- Melee damage by victim, from server.dll: common 175; Smoker, Boomer, Hunter, Spitter, Jockey their remaining health (one hit, as in the game); Charger 0.65 of max (two hits).
- Fall damage, from server.dll: (landing speed - 580) x 100/520 x 1.25 for the player and the bots everywhere; above 200 it kills.
- No attacking or using items while pinned; the player stands still while a bot heals them ("BEING HEALED" bar).
- Survivors are staggered: within 130 of a bursting Boomer, and knocked aside within 120 of a Charger's impact (push speeds and times [Ours]).
- Pickup glow outline: 2 draws per mesh with its own small shader (the 9-draw version ran the GPU's frame memory out at c1m2's gun rack).


### Added (host-tested; Vita build only, not yet verified on the Vita)
- Model lighting: maps write maps/<name>.vlgt (light cubes per leaf from the map's own light); characters, pickups, props and the viewmodel are lit by it. `mapconv --light-only` writes just that file.
- Special infected: Smoker, Boomer, Hunter, Spitter, Jockey and Charger, paced by the director to the game's limits (initial delay 30-60 s, 45 s respawn, one of each class, at most two pinning), with their abilities, pins and damage at the game's rates. Bots shoot and shove pinning specials. Effects come from the game's particle files; the Smoker's tongue is a plain line [Ours].
- The converter's Infected step converts all six specials.
- First aid kit: a "HEALING YOURSELF" / "HEALING TEAMMATE" bar, the bandaging sound, standing still while healing, and L trigger heals a hurt teammate you are looking at.
- Item glow on pickups, using client.dll's cl_glow_item settings (near/far colour, 100-1500 range, 0.5 s fade with line of sight).


Your reports of 10 December (screenshots, the PC references and the director brief). Built for the Vita and uploaded with the survivors' converted models. Host suite 32/32. **Nothing below has been checked on the physical Vita yet**; the numbers are from host tests.

- **Names over the teammates' heads.** [Obs] As in the PC game, each bot's name floats over its head in light blue ([Data] clientscheme "Blue" 138 182 219; PlayerDisplayName is Trade Gothic Bold 14, the converted "uidefault"). It shows while the bot is in sight; walls hide it. (app/game_feed.*, app/main.cpp)
- **Event notices, top left.** [Data] HudDeathNotice holds at most 6 notices in the "Default" font. The texts are the game's own strings (left4dead2_english.txt, now copied by hudconv and read at run time, never built in).
  - **Layout.** [Obs] From the reference screenshots: white text from about 38% of the screen height, near the left edge. A special infected's kill is red on a dark red box, ready for when specials exist. [Ours] A notice stays 6 s, fading over its last second.
  - **What raises one now:**
    - "X protected Y" (L4D_OnAwardProtector): an infected killed while attacking a different survivor. The crowd now records each infected's attacker and victim (InfectedCrowd::set_attacker / take_protects).
    - "X healed Y" (L4D_OnAwardMedic), when a bot heals you.
    - "X gave health to Y" (L4D_OnAwardSharing), when a bot gives you pills.
  - **Test:** the_feed_notices_read_the_game_strings ("Coach protected Nick").
- **Bots circling one that jumps.** A bot fetching a pickup it could not reach (high on the gun-shop rack, behind a counter) gave up after 10 s, then chose the same item again the next frame. The bots circled under it for good, and the stuck one jumped every second.
  - **Pickup reach.** [Bin] A pickup is taken within player_use_radius 96 of the bot's eye, as the player's use works, not of its feet.
  - **[Ours]** An item given up on is not tried again for 30 s. One bot fetches a given item at a time, and bots look for items twice a second instead of every frame.
  - (app/survivor_bots.*)
- **Director population for the Vita** (your brief).
  - **Audit.**
    - **Already true:** the common cap was global. Mobs, panic batches and wanderers each fill only up to the limit minus the living commons. A panic wave (z_mega_mob_size 50) came in batches of up to 10 a second while room was free. Mobs take wanderers first, so nothing was counted twice. The normal mob minimum was z_mob_spawn_min_size 10.
    - **Changed:** the game's numbers allowed 30 living (z_common_limit) and mobs up to 30 (z_mob_spawn_max_size). Some maps' scripts also ask for CommonLimit 30 (c3m1_barge, c6m3_port).
  - **Change.** [Ours, Vita] A hard cap of 25 living commons over every layer (cvar, map scripts, finale stages, the escape's limit). Lower limits from scripts still stand (c1m4's 15, quiet scripts' 0), and mobs are no bigger than 25. The cvars keep the game's own values; the cap sits on top (Tuning::vita_common_cap).
  - **Test:** the_vita_cap_holds_over_every_layer. A panic wave placed all 50, never more than 25 living.
  - **Special infected:** not changed. They do not exist yet (no Smoker, Boomer, Hunter, Spitter, Jockey or Charger AI or spawning), so the 3-special and 2-dominator targets are not implemented.
  - **Not done:** none of the brief's Vita measurements (peaks, spawn timing, frame times) have been taken on the hardware yet.
- **Tanker debris "white".** Not a missing texture: the debris loads concrete/concrete_ext_02, a near-white world texture (0 failures in log57). The world darkens it with lightmaps, but models get a fixed 0.45-1.0 light, so the concrete glows at dusk. The fix is to light models from the map's own stored lighting at their position; not done yet.

## 0.49.0

- Guns: the view model finds each gun's draw, fire, reload and shove animations under the game's own names (family suffixes such as _SNIPER and _PAINPILLS, fire layers, and the DEPLOY/DRAW, RELOAD_EMPTY/RELOAD aliases).
- Bots' guns: bones a world gun has that the survivor does not (clips, bolts, extra roots) now follow their parent instead of sitting at the feet.
- HUD: teammate panels for up to four bots (portrait, health bar, name, and throwable, kit and pills icons), laid out from teammatepanel.res. Rerun hudconv to get the teammate background (vgui/hud/healthbar_bg_1); until then they use the player's.
- Bot legs: BattleStations (finale and crescendo arenas) and CoverOrphan (going back for a teammate who is cut off), with new nav flags FINALE, BATTLEFIELD, BATTLESTATION and RESCUE_VEHICLE. On a finale map with no end saferoom, the bots head for the rescue area.
- Bots no longer copy where the player looks. When idle they glance at the player's face or around them, every 2 to 4 s ([Ours]).
- Fix: running out of memory between chapters (the menu bounce) and in play (the shotgun crash). The whole .vmap stayed in the heap all map long, but 29 of c1m2's 35 MB was prop and world geometry already copied to the GPU. Maps are now read without those five sections, which the world renderer streams from the file into GPU buffers through a 1 MB window. What stays in memory: c1m1 3.9 MB instead of 26 MB, c1m2 4.8 MB instead of 34.6 MB (measured on the PC; vmap_compact_test). The streamed indices are checked the way the parser checked them. No reconversion is needed. (An earlier attempt in this version reserved a block the size of the largest map at startup: 54 MB on the card. That took most of the heap, and the shotgun's view model then failed to load and the game crashed. It is gone.) Files: source/shared/vmap_compact.h, vmap_reader.h (gpu_streamed), platform/file.* (FileWindow), render/world_renderer.*, app/main.cpp. Not yet verified on the Vita.
- Memory: character models share textures by name, with reference counts (render::acquire_vtex/release_vtex in texture_cache.*, character_renderer.*). The 0.49 log showed 39 duplicate uploads (6.6 MB), e.g. the bald head uploaded once per model that uses it. Saving not yet measured on the Vita.
- Bots fire at what the game's bots fire at [Bin]: a threat dangerous to the bot or to a teammate who can see it. An infected after the survivors counts at any range. A calm one counts within 300, or out to 600 when 3 or more other infected are within 250 of it. Before, the rule was a guess using only the bot's own distance: 600 alerted, 300 calm. Files: source/game/survivor_bot.*, app/survivor_bots.cpp, docs/SPEC_survivor_bots.md; survivor_bot_test (host). Not yet tried on the Vita.
- Hitch log lines now say where the slow frame's CPU time went (update, world, infected, bots, character drawing, viewmodel, effects, HUD) and its GPU time, and texture loads note when a texture didn't fit in VRAM. This is to find the c1m3 corpse-pile slowdown. Files: source/app/main.cpp, render/texture_cache.cpp.
- Fix: white survivors, weapons and props on the second chapter. vitaGL frees deleted textures and buffers only some frames later. The next map loaded with no frame in between, so leaving c1m1 got back only 53 of 83 MB of VRAM and 34 of 58 MB of vitaGL's RAM pool. c1m2 then ran out of both (13 KB and 38 KB left), and every texture after that failed and drew white [Vita log]. Leaving a map now waits for the GPU and empties vitaGL's purge lists at once (`drain_garbage_collector`). Files: source/app/main.cpp. Verified on the Vita (log51): c1m1 to c1m4 in one run, no failed textures, 72 MB of VRAM free after each map was left.
- Infected skins are coloured by the GPU, as the game's Infected shader does. The converter writes each outfit's skin once, as a DXT5 "tint base" (skin mask in colour, luminance in alpha), plus its gradient palette. The character and prop shaders look up the palette rows. This replaces one baked DXT1 texture per colour pair: on c1m1, 72 baked corpse-pile textures (12.3 MB) and 48 commons variants (8.2 MB) become 18 bases (about 6 MB). Quality goes up: against the exact colours, 44.2 dB PSNR versus 38.6 dB for the old baked textures (measured on the PC over six commons materials, 24 variants). The DXT5 colour block skips the 1/16 endpoint inset, so skin and clothing don't bleed. Old converted files still load. **Rerun chrconv (commons, population) and mapconv to get it.** Files: source/shared/infected_tint.h, vchr_format.h (VCHRM_TINTED), vmap_format.h (MAT_TINTED), tools/l4d2conv/src/infected_material.*, chr_writer.* (DXT5), chrconv_main.cpp, assets.*, mapconv_main.cpp, vmap_writer.cpp, render/character_renderer.*, world_renderer.*, texture_cache.* (palette size from the registry); tests/host/tint_test.cpp. Not yet seen on the Vita.
- docs/AUDIT_vram.md: the memory audit from the 0.49 Vita log, with ranked next steps.
- **Reflections** (cube maps), as the original draws them on glass, tiles and metal. [Data] VBSP stores each map's `env_cubemap` faces in the map's pakfile (32×32 on c1m3) and points every reflecting brush material at its nearest cube. mapconv writes these to a new `maps/<map>.venv` beside the `.vmap`, which stays as it was: the faces decoded to RGB, and per material its cube, `$envmaptint`, mask, `$fresnelreflection`, `$envmapcontrast` and `$envmapsaturation`. It also converts the mask textures (`$envmapmask`, or the `$bumpmap` alpha with `$normalmapalphaenvmapmask`).
  - **How it's drawn.** Lightmapped faces whose material reflects draw with a new pair of programs, following [SDK] LightmappedGeneric. The lit base gets the cube colour added, times tint, mask and fresnel. `$basealphaenvmapmask` masks by 1 minus the base alpha. Contrast and saturation are applied as the SDK does.
  - **c1m3 [PC]:** 172 reflecting materials, 21 cubes, 17 mask textures (all found), 395 KB file.
  - **Known limits:**
    - no reflections on blended (two-texture) faces or props;
    - a moving brush reflects as if it were at its spawn position;
    - no cube mips.
  - **Rerun mapconv to get it**; maps without a `.venv` draw as before.
  - Files: source/shared/venv_format.h, tools/l4d2conv/src/envmap.*, vtf.* (decode_face), mapconv_main.cpp, render/world_renderer.*, app/main.cpp; tests/host/envmap_test.cpp.
  - Not yet seen on the Vita.
- **VRAM, phases 2–9** of the optimisation brief (docs/AUDIT_vram.md section 10). All host-tested only. **Not verified on the Vita**, and the savings below are measured on the PC from the converted files.
  - **A map's textures load before its geometry.** Prop vertex, index and colour buffers were filling VRAM before the textures loaded, so c1m1 put 8 MB of textures in the RAM pool. Now the textures get VRAM first, and the geometry (still `GL_STATIC_DRAW`) goes into VRAM while it fits and the RAM pool after that. The log has a new "geometry memory" line.
    - First tried: all prop geometry in the RAM pool (`GL_DYNAMIC_DRAW`). [Vita log] All of c1m1's textures then fit in VRAM (55.9 MB, 0 in RAM), but the GPU took about 18 ms on views that had taken about 10 ms. So it was replaced.
  - **Identical prop colour buffers are shared.** On c1m3, 573 KB of colours are not uploaded.
  - **[Vita log] Measured:**
    - c1m1 left 15.5 MB of VRAM free after loading (largest block 15.5 MB);
    - 643 KB of prop colours weren't uploaded;
    - 2.3 MB of lightmaps saved as RGB;
    - 3 textures shared by identical contents;
    - after leaving c1m2, 58 MB of the RAM pool was free but the largest block was only 28 MB (fragmentation).
  - **Every texture goes through one registry.** World, model, particle, HUD, health panel and menu textures are shared by name, filter and wrap mode, and also by identical file contents (64-bit hash). Each is reference-counted, so a texture both a model and the map use is uploaded once.
  - **Lightmaps and RGBA8 textures with no used alpha are stored as 3-byte RGB**, which is lossless. That saves 25% of them: 1.25 MB of c1m1's lightmaps.
  - **New memory log lines:**
    - system memory before vitaGL starts;
    - every vitaGL pool's total and free space after init (the framebuffer accounting);
    - the largest block still allocatable in VRAM and in the RAM pool, at every load point;
    - the lowest free VRAM during play.
  - **Atlasing was assessed and not done:** world textures tile, and texture binds were not a measured cost.
  - **Per-map particle sheets were measured (4 MB) and not done yet.**
  - Files: render/texture_cache.*, world_renderer.*, particle_renderer.cpp, hud_draw.cpp, app/health_panel.cpp, menu_draw.cpp, main.cpp.
- **Fixes from the first Vita log of these changes** (c1m1 to c1m3). That run averaged 15–20 fps where log51 averaged 40–60.
  - **Bots spent about 45 ms a frame choosing a target.** Line-of-sight traces to infected they couldn't see didn't count against the cap of 8: on c1m1 that meant about 230 calm wanderers behind walls, traced by three bots, every frame.
    - Fix: a budget of 12 traces per bot per frame.
    - A calm infected farther than 600 from every survivor can never count (the game's rule), so it is skipped before any trace.
  - **A 55–230 ms stall every 5 s.** The new "memory in play" line called `mallinfo()`, which walks the whole heap. It is gone, and the line now reports how long the diagnostics took. Free VRAM is sampled every 30 frames instead of every frame.
  - **c1m3's `concrete/concrete_floor_10` failed to load** (GL error 0x0501). vitaGL refuses a mipmapped 3-byte linear texture, so RGB storage is now used only for single-level textures (the lightmaps).
  - **Reflections had no fog variant.** Its vertex shader declared a variable with the same name as the fog code's. With fog on, reflecting faces drew without reflections.
  - **Texture loading was about 2 s slower on c1m1.** The content hash now works 4 bytes at a time with 32-bit arithmetic.
  - **The posing benchmark never ran when the population file was present** (the normal case), so a validated CPU3 worker was used without being measured. It now runs once at the first map, when a CPU3 worker exists.
  - Extra hitch sections: entities, talk, prop animations, player, pickups.
  - [Vita log] The CPU3 worker started on CPU 3 under CapUnlocker, with mask 0x80000 confirmed. The main thread sat at 91–97% of core 0, while the posing workers did about 30 ms of work every 5 s. The game is held back by the main thread, not by posing.
  - Files: app/survivor_bots.cpp, main.cpp, infected_crowd.*, render/texture_cache.cpp, world_renderer.cpp.
  - Not yet run on the Vita.
- **Infected AI runs on every core** (phase 10). [Vita log] The main thread held 91–97% of core 0, and each awake common cost about 1.15 ms of AI: about 30 ms of a frame at 25–30.
  - **How the update is split.** It is now three passes:
    1. Main thread: removals, burning, and each infected's target, with the target's position copied.
    2. All cores, through the job system: each infected's behaviour or ragdoll step.
    3. Main thread, in the old order: hits, deaths and counts.
  - **Scratch space per thread.** The collision world's trace stamps and the nav mesh's A* arrays (including two function-level statics in `find_path`) are now kept per thread slot (`source/game/thread_slot.h`). The job system tells them which worker is running; anything else is slot 0.
  - **Same behaviour as before,** except that a common chasing a biled one aims at where it stood at the start of the frame.
  - Files: game/thread_slot.h, collision.*, navmesh.*, platform/jobs.*, app/infected_crowd.*.
  - Test: `paths_and_traces_from_four_threads_match_one` (infected_test), with four real threads doing 3,000 path searches and traces each, all matching the single-thread result. The host suite passes (32/32).
  - Not yet run on the Vita.
- **Fixes from the Vita logs of 10 December (log56) and your reports.** None of these has run on the Vita yet; the host suite passes (32/32).
  - **PVS turned off by accident.** SELECT + d-pad down (next to crouch) toggles PVS culling, and the setting carried over to every later map. In log56 it went off at 228 s, so c1m2 and c1m3 drew about 1,000 draw calls and 360,000 triangles where PVS would have drawn a fraction. Every map now starts with PVS on. (app/main.cpp)
  - **Infected AI split only when worth it.** Handing a few calm infected to the worker cores cost 3–4 ms of waiting against 0.6 ms on one core (the workers share cores 1 and 2 with audio). The pass now goes to the workers only when last frame's work came to 2 ms or more. [Ours] (app/infected_crowd.*)
  - **Audio mixer.** Positions in fixed point, and the stream ring index carried along, instead of doubles and 64-bit modulo per sample (the Vita has no hardware divide). The thread report had the mixer at 41–56% of a core. A looping wave now blends its last frame into the loop start. Clean under ASan and UBSan. (game/sound.cpp)
  - **Bots spinning on the spot.** [Bin] One test decides both entering CoverFriendInCombat (from StayClose or MoveOn) and leaving it as "in position": the friend within sb_neighbor_range, the bot seeing a threat while the friend fights, and the friend in sight. Ours used 36 units to enter and 300 to leave, so bots flipped every frame (530 times in log56). (game/survivor_legs.cpp; test updated)
  - **Bots placed inside furniture.** A bot is only placed at an info_survivor_position where its standing hull is clear. Otherwise it goes to the first clear spot within reach in rings around the player. (app/main.cpp)
  - **First-person reload, deploy and pump sounds.** [Data] Each viewmodel sequence comes twice: the bare motion, and a "_layer" copy with the look-pose layer and the sound events (AK47.ClipOut ..., Shotgun.LoadShell, Shotgun.Pump, SMG.Deploy). The viewmodel now plays the "_layer" sequence. (app/viewmodel.*)
  - **Bot gesture sounds.** The bots' reload, pump and holster gestures play their AE_CL_PLAYSOUND / 5004 events at the bot. (app/survivor_bots.*)
  - **Map sound scripts keep their position.** An ambient_generic naming a sound script plays from the entity with the script's level, even when flagged "play everywhere". The c1m3 alarm (Objects.emergency_alarm_loop, SNDLVL_150dB) is meant to stay nearly as loud everywhere, but it now has a direction. [SDK, from memory]
- **Auto shotgun reload, guns on tables, flies, mixer levels** (your reports of 10 December). Uploaded to the Vita; not yet played there. The host suite passes (32/32).
  - **Auto shotgun reload vanishing.** [Data] v_autoshotgun's bare reload, reload_loop and reload_end hold only the reference pose, which is off-screen. The motion is in the "_layer" copies. Its deploy, fire and melee "_layer" copies are instead additive (STUDIO_DELTA) and need the bare motion under them. The viewmodel now plays a full "_layer" in place of the bare sequence, and puts a delta one on top of it as a gesture. (app/viewmodel.*)
  - **Guns standing up on tables and pointing every way on the gun-shop rack.** [Data] A w_ weapon's idle (sequence 0) turns its root bone a quarter turn, so the barrel lies along +X. The maps' angles (e.g. roll -90 to lie a gun on its side) assume that pose. Pickups were drawn in the bind pose, with the barrel along -Y. Each pickup model is now drawn in its own sequence 0, which is the engine's default. This is computed once per model. (app/pickups.*)
  - **Flies everywhere.** [Bin client.dll] A playsoundscape's "positionoverride" sets both the position override and the ambient override. A sound with no position of its own takes the ambient override. c1m2's store places "urban.flies" (a 50 dB loop) at position 0 this way; ours ignored the override for position-less sounds, so the loop played at full volume everywhere. Also: a playsoundscape's "position" offsets its sounds' positions, "ambientpositionoverride" sets only the ambient override, an outer override wins, and "attenuation" a gives the level 50 + 20/a dB. Test: position_override_places_the_ambient_sounds. (game/soundscape.*)
  - **The mixer's "level" column.** [Bin engine.dll] soundmixers.txt rows are volume, level, dsp, solo, mute. "level" multiplies the sound's whole-dB level for distance fall-off. Default_Mix gives teammates' voices (globalSurvivorVO) 1.35 and the player's own (localSurvivorVO) 1.7, so the survivors' lines carry much farther than before (75 dB becomes 101). Every other group is 1.0. Test added to mix_groups_set_the_volumes. (game/soundmix.*, game/sound.cpp)
- **Survivors' eyes** (your report: empty eyes you could see through). Needs the survivors converted again (chrconv --survivors, or the converter window); dist/L4D2VitaConverter.zip is rebuilt. The host suite passes (32/32); not yet seen on the Vita.
  - **Cause.** The eyes use the EyeRefract shader, which has no $basetexture, so the converter left them undrawn.
  - **The projection.** [SDK] The eye shaders ignore the eye mesh's own texture coordinates and project the iris texture flat along the eye's forward axis. That axis is turned outward by the eyeball's zoffset and centred on the eye. The converter now reads each sub-model's mstudioeyeball_t records (bone, origin, up, forward, zoffset, iris_scale) and the meshes marked as eyeballs (materialtype 1). It bakes the projected coordinates into those vertices and draws them with $Iris, a texture that holds the whole eye: the white and the iris.
  - **[Ours]** The texture spans 2 / iris_scale units, fitted so the irises come out at about 45% of the eye's width. Coordinates are held within the texture: six of Zoey's left-eye vertices sit at her right eye, and our textures repeat. The cornea, reflection and ambient occlusion are not drawn.
  - **Test:** survivor_eyes_get_projected_iris_coordinates (all eight survivors). (tools/l4d2conv: mdl.*, chrconv_main.cpp)
- **Bot threat scan every 0.2 s, diagnostics every 30 s.** [Vita logs 54/55]
  - **CPU3 comparison.** On c1m1 with 15+ infected, CPU3 on averaged 29.6 fps (40.0 ms of CPU per frame); CPU3 off averaged 28.6 fps (39.0 ms). That is no gain from CPU3. In play the CPU3 worker took 2–4 times longer per item than core 0, so it is off by default (no `cpu3.txt`).
  - **Bot targeting.** The bots' threat scan cost 16–41 ms in hitch frames. Each bot now scans every 0.2 s, the three bots staggered, and keeps its target in between, followed by its stable id (`InfectedCrowd::uid`). It scans again at once if the target dies. [Ours]
  - **Diagnostics.** The thread and memory report took 10–19 ms every 5 s, showing as "pre-ents" hitches. It now runs every 30 s, and the hitch line has a separate "report" lap.
  - Files: app/survivor_bots.*, app/infected_crowd.h, app/main.cpp. The host suite passes; not yet run on the Vita.
- **CPU3, the fourth core** (phase 10). A `cpu3.txt` file in ux0:data/l4d2vita asks for a fourth posing worker on CPU3 (affinity mask 0x80000). CPU3 is free to games only with a plugin such as CapUnlocker.
  - **The worker is validated before use.** It is kept only if the kernel accepts the mask, reports it back (`sceKernelGetThreadCpuAffinityMask`), and the thread is then seen running on CPU 3 (`sceKernelGetCpuId`). Otherwise it is removed and the work stays on cores 0–2.
  - **The benchmark still has the last word.** The posing benchmark (run once at the first map) keeps the worker in play only if it is measured faster on average and no worse at its worst.
  - **Off by default.** Without the file, nothing changes. 0.23.0 saw the whole system slow down for minutes after core 3 was used [Obs].
  - **New diagnostics,** logged with the periodic stats:
    - run time, affinity, last CPU and priority for the main, job and audio threads;
    - per-core load of the game's pinned threads;
    - job-system calls, queue depth, items and busy time per worker;
    - how long the main thread waited for the workers.
  - **Audio stays where it was.**
  - Files: platform/jobs.*, platform/audio.h, app/infected_crowd.*, main.cpp.
  - Not yet run on the Vita.
- Bot healing follows the game's thresholds. Temporary health counts half. A bot heals the player below 30 when it is safe (no Tank, no fight, within 400), gives the player its pills below 50, heals itself below 30, and takes pills below 50.

## 0.48.0

The first step of the 1:1 clean-room AI (docs/PLAN_ai_1to1.md): the survivor bots' movement.
Code only: **no reconvert needed**. Not yet tried on the Vita.

- **The bots move the way the game's bots do.** Their old follow rule is gone. Each bot now
  runs the game's movement behaviours, rebuilt from facts read in server.dll and written as our
  own code (docs/SPEC_survivor_bots.md):
  - **StayClose:** a bot stands still while you're near. It sets off to **regroup** once you
    are more than 200 units away, plus 10 for each survivor character number, so the bots
    leave one after another. It walks back until it is in range and can see you.
  - **CoverFriendInCombat:** while you fight and a bot doesn't, it comes to within 300 of you.
  - **Retreat:** a bot backs away from a rushing common within 36 units when five or more are
    about.
  - **MoveOn:** once you or a bot are within 1500 flow of the end saferoom, the bots head for
    it. They never walk ahead of you: a bot in front stops for 1 to 2 s.
- **Legs log.** The log names each change and its reason, e.g. "Coach legs StayClose ->
  Regroup (I'm too far away from the closest human survivor)".
- New host tests: survivor_legs_test (6 cases).

## 0.47.0

Fixes from play on the Vita. Code only: **no reconvert needed**. Not yet tried on the Vita.

- **Finishing a chapter loads the next one.** Leaving a map now also unloads the bots'
  models and animations, so the next map's file has its memory back. They stayed loaded, the
  second chapter's map could not be read, and the game fell back to the main menu. The map
  name match ignores case, and a load that fails logs why.
- **The team keeps its gear into the next chapter** ([Obs]): weapons, ammo, items and health,
  for you and the bots. [Ours] a carried prop (gas can and so on) stays behind; temporary
  health is not kept; a survivor down or dead at the end starts the chapter fresh.
- **Shotguns reload shell by shell**, as their scripts say ([Data] `ReloadDuration`: pump
  and chrome 0.473 s a shell, auto and SPAS 0.396 s). They play the start, the shell loop
  (one cycle per shell) and the end. Fire while loading stops after the shell going in. Before,
  only the start played. Guns no longer force their idle the moment the ammo is in, so a
  reload always plays to its end.
- **Melee swings come from the weapon's script** ([Data] `primaryattacks`). Each weapon's
  own swings play in turn (the bat: HITCENTER, HITLEFT, HITRIGHT, 0.9 s each), back to the
  first after [Bin] `melee_combo_reset_time` 1.2 s. The hit lands at the swing's `starttime`.
  Every swing used to be the slow strong attack. Holding fire keeps swinging ([Ours]).
- **Bots follow properly.**
  - Long nav paths are no longer cut off. Past 48 waypoints the path used to end in a straight
    line to you through the walls, and past 256 areas it started part way along.
  - Bots path over rises a jump clears ([Ours] up to 48 units) and jump at them. Before, any
    step over 18 units cut them off from you.
  - A bot that makes no headway for 2 s counts as stuck, and a stuck bot more than [Bin]
    `sb_max_battlestation_range_from_human` 750 away and out of your sight for [Bin]
    `sb_enforce_proximity_lookat_timeout` 10 s is brought back. Its jump used to reset that
    timer, so only bots beyond 1500 units ever came back.
- **Survivors talk** through the game's own response rules ([Data] scripts/talker), you and
  the bots:
  - `PlayerIncapacitated` when downed, `PlayerReviveFriend` starting a revive, and
    `RevivedByFriend` when helped up.
  - `PlayerFriendlyFire` when shot by you.
  - `PlayerReloading`, in a fight ([Bin] `z_reload_chatter_intensity` 0.25) with a friend within
    [Bin] `z_reload_chatter_nearby_friend_range` 600.
  - `EatPills`, `SurvivorDied` from one of the others, and `PlayerThanks` after a bot heals you.
  - Bots can answer each other's follow-ups.
  - Fixed: the facts said `Team` "2" where the rules test "Survivor", so no survivor-only rule
    could ever match.
- **The c1m1 intro**, from the map's own entities ([Data] `relay_intro_*`):
  - Your view goes through your survivor's `point_viewcontrol_survivor`, riding
    `ghostanim_intro`'s `Attachment_1` through its `c1m1_intro` animation beside the
    helicopter, at the camera's fov 35.
  - At `StartMovement` it eases into your eyes ([Ours] 1.5 s) and the fov returns to 90.
  - You and the bots are held in place from `ForceSurvivorPositions` to
    `ReleaseSurvivorPositions`. The HUD and gun are hidden while the camera is out.
  - [Ours] the ghostanim camera rigs are not drawn.
  - Not done: the opening fade (`env_fade`), and the survivors' own intro animations
    (`SurvivorIntroSequence`).

## 0.46.0

The rest of 0.45's list. **Reconvert** (the Survivors step and the menu step changed).

- **Effects on bodies.** A burning common carries [Data] `burning_character` and a biled one
  `boomer_vomit_infected` (particles/*.pcf), following it until the fire or bile wears off or
  it dies.
- **Survivors are solid.** Bots step out of each other's hulls and yours, and you step out of
  theirs ([SDK] player hulls block each other), as far as the world allows.
- **Friendly fire.** Your bullets stop at a bot like any other body and use up a penetration
  layer. They do [Bin] survivor_friendly_fire_factor_easy 0 / normal 0.1 / hard 0.3 /
  expert 0.5 of the damage at that range. [Bin] sb_friendlyfire 0: the bots' own shots never
  hurt the team.
- **The L4D1 survivors.** A campaign whose missions file has "survivor_set" "1" (c7 The
  Sacrifice, c8–c12 and c14) is played by Bill (NamVet), Zoey (TeenGirl),
  Louis (Manager) and Francis (Biker). The menu's character choice maps onto the same places.
  hudconv writes the set into resource/menu_missions.txt.
- **The menu's character list follows the campaign.** On a "survivor_set" 1 campaign it shows
  [Data] L4D360UI_NamVet/TeenGirl/Manager/Biker (Bill, Zoey, Louis, Francis) and their
  s_panel_* portraits; hudconv now converts those four portraits.
- **The health panel shows your survivor.** Its portrait is materials/vgui/s_panel_<name>
  (and _incap when down) of the survivor you play, not always Nick's; hudconv converts all eight.
- **Francis's and Louis's models now convert.** One sequence each (InjuredIdlenoise,
  Idlenoise) has an empty 0x0 blend grid; it is kept as a sequence that adds nothing.
- **Bots use items** ([Bin] values):
  - They take a gun of a higher "Tier" than theirs, a first aid kit, pills or adrenaline into
    an empty slot, and ammo when their primary is below half its reserve. They only go for items
    they can see within sb_neighbor_range 300 and within sb_max_battlestation_range_from_human
    750 of you, and only while no infected threatens. sb_max_team_melee_weapons 0: no melee.
  - With their health below survivor_limp_health 40 they use a kit on themselves
    (first_aid_kit_use_duration 5 s, first_aid_heal_percent 0.8 of what is missing) when no
    threat is near. Failing a kit, they take pills (pain_pills_health_value 50 temporary) or
    adrenaline (adrenaline_health_buffer 25).
  - When you are below 40 and they have a kit, they come and heal you (within
    player_use_radius 96). Any threat interrupts it.
  - Each gun fires with its own [Data] script (damage, rate, pellets, spread, range) and sound,
    and reloads from its own reserve; the pistol never runs out. A primary out of ammo falls
    back to the pistol. Incapacitated, they use the pistol.
  - Animation follows the gun's PlayerAnimationExtension: the RIFLE, SMG, SHOTGUN,
    PUMPSHOTGUN, SNIPER and PISTOL/ELITES activity sets. Shotguns reload shell by shell
    (_START, _LOOP per shell, _END), and a gun's world model is bone-merged into the hand.
- The converter now keeps the sniper sets for the survivors (not the zoomed ones).

### Still my own choices ([Ours])
- A bot gives up on an item after 10 s (the proximity timeout's value).
- A bot's reload lasts its third-person reload gesture.
- The flames and bile sit 36 units above the feet.

## 0.45.0: survivor bots, the game's own item numbers (2026-12-09)

### Changed: values I had picked myself now come from the game
- **Pipe bomb lure.** Before: commons within 1500 [Ours]. Now: each beep is a sound whose
  GameData says Reaction "SeekAndDestroy" ([Data] PipeBomb.TimerBeep). [Bin] the infected
  hear such a sound within z_force_attack_from_sound_range 750 and go for its source. Commons
  that hear a beep run to the bomb until it goes off.
- **Bile jar.** Before: commons within 1500 [Ours] came. Now: [Bin] the splash places an
  info_goal_infected_chase. Its InfectedChaseGoal.Attract sound has Reaction
  "ChaseFromAnywhere" ([Data]), so every common comes, however far away. Their hits on a biled
  common deal [Bin] z_attack_infected_it_damage 10 (it was 25 [Ours]).
- **Chainsaw.** [Bin] it burns one unit of fuel per second of revving and none while idling,
  which matches what we had. Idling or revving, it draws the commons within
  chainsaw_attract_distance 500 once a second. Before, it used the gunshot hearing rule, and
  only while revving.
- **Thrown carried props** (gas cans, propane, oxygen, fireworks, the cola, the gnome).
  Before: 400 units/s [Ours]. Now: [Bin] the drop aims at a point gascan_throw_force 32 units
  ahead of the eye. [SDK] Weapon_Drop starts the prop 10 units ahead of the shoot position and
  lobs it there with VecCheckToss (apex at most 0.2 of the distance, sv_gravity 800). That is
  a short lob, as in the game. Host-tested (`survivor_bot_test`).
- **Exploding props**, per [Data] scripts/propdata.txt "explosion_type":
  - the gas can is "molotov" (a fire);
  - the fireworks crate is "fireworks";
  - the propane and oxygen tanks are "grenade": the grenade launcher's blast, [Bin] kill
    radius 180 and stumble radius 250.
- **Oxygen tank hiss.** A shot oxygen tank now hisses before it blows up: [Data]
  Metal.OxygenTank "explosion_delay" 2 with "explosion_buildup" OxygenTank.Whine. The hiss
  also has Reaction "SeekAndDestroy", so commons within 750 run to the tank.
- **Burning commons.** They burn for [Bin] z_burning_lifetime 30 s (it was "until dead").

### Added: survivor bots
- The other three survivors play alongside you as bots. Each is a full survivor with the same
  hull, movement, health, incapacitation and death rules as the player
  (`app/survivor_bots`, `game/survivor_bot`). Their rules come from server.dll's own sb_*
  defaults:
  - **Following.** A bot sets off once you are farther than sb_neighbor_range 300 ("How
    close a friend needs to be to feel safe"). It stops inside sb_separation_range 200
    ("Desired distance between Survivors"). It walks the nav mesh and steers to the farthest
    waypoint within sb_path_lookahead_range 200 that it can see.
  - **Shooting.** A bot shoots an infected that is after the survivors within
    sb_threat_far_range 600, or any infected within sb_threat_medium_range 300 ("Too close
    for comfort, even when neutral"). It turns its aim at sb_combat_saccade_speed 1000 degrees
    a second (sb_normal_saccade_speed 350 otherwise). It fires after
    sb_min_attention_notice_time 0.5 s, once the aim is on the target. Bots use the pistol's
    own script: damage, cycle time, clip, spread, range. Hits deal the difficulty's non-head
    factor. Their gunfire is heard by the infected like yours.
  - **Shoving.** A bot shoves an attacking common within z_gun_range 75, every
    z_gun_swing_interval 0.7 s.
  - **Reviving.** A bot goes to an incapacitated survivor (you first) and revives them within
    sb_revive_friend_distance 125 over survivor_revive_duration 5 s. The revived survivor
    gets 1 health plus survivor_revive_health 30 temporary.
  - **Down.** A downed bot keeps shooting, at the incapacitated rate (at least
    survivor_incapacitated_cycle_time 0.3), with accuracy penalty 0.4 and reload multiplier
    1.25.
  - **Falling behind.** A bot farther than sb_enforce_proximity_range 1500, out of your sight
    for sb_enforce_proximity_lookat_timeout 10 s, is brought back to you.
- **Infected target the bots.** Each common goes for whichever survivor is nearest ([Obs]),
  you or a bot. Their claws do the same damage to bots as to you.
- **You can help the bots.**
  - Hold CIRCLE on a downed bot within player_use_radius 96 for 5 s to revive them.
  - A defibrillator held on a dead bot for defibrillator_use_duration 3 s brings them back
    with z_survivor_respawn_health 50.
- **Models and animation.** The bots use the game's survivor models and animations, with
  move_x/move_y blending from their velocity ([SDK] multiplayer anim state). They play the
  shoot, reload, incap, revive and death activities, and their pistol is bone-merged into the
  hand.
- **Where they start.** Bots spawn at the map's info_survivor_position spots nearest your own,
  or beside you if there are none.
- **Converter.** `chrconv --survivors` converts the eight survivors. The converter window has
  a new "Survivors" step. Each survivor's animation library holds about 800 sequences
  (10 MB); the converter keeps only the gun, incap, revive, heal, shove, ladder and death
  sequences, plus whatever their layers use (about 4.5 MB each). The data kept is unchanged.

### Still my own choices ([Ours]), for lack of a game value
- Up to 4 fires burn at once. This is a Vita memory budget.
- A bot repaths every 0.5 s (the infected's period), counts a waypoint reached within 24
  units, and jumps after 1 s without progress.
- A shot hits the head when it lands in the top 8 units of the common's hull.
- Without info_survivor_position spots, bots stand 40 units apart beside you.
- Commons pick the nearest survivor; I haven't found the game's exact choice yet.

### Not done yet
- Bots don't throw molotovs, pipe bombs or bile, carry props, use upgrade packs or defibs.
- None of this has been run on the Vita yet.

## 0.51.5

### Added
- Loading screen: "Starring:" is followed by the cast. The player's slot shows the Vita's user name with the character played ("<name> as Coach", #L4D360UI_Loading_As_*). The bots show "<Name> as Himself" or "as Herself" ([Bin] client.dll's outro cast lines). The order comes from the poster's character_order ([Data] the mission file; hudconv writes it as field 8 of the campaign line). It wraps onto a second line at ", ".
- C1M4 gas cans ([Data] c1m4_atrium_finale.nut, clean-room):
  - Pouring a gas can into the car fires info_director's OnTeamScored ([Bin]). This runs GasCanPoured() and the gascan branch.
  - Picking a can up from its spawn fires OnItemPickedUp, which runs GasCanTouched().
  - The 4th can touched or poured ends the first stage. A pour, or two of either, during a delay aborts the delay.
  - The 8th pour (single player) triggers relay_car_ready: the escape trigger, the car's glow and the "escape ready" line. c6m3 uses the same rules with 10 cans.
- Survivor bots:
  - Elevators ([Bin] SurvivorLegsApproachElevator): when you stand on a func_elevator's platform, each bot walks to you until it stands on the same elevator.
  - Helping a pinned teammate ([Bin] SurvivorDislodgeVictim): a bot walks to the nearest survivor a special is holding (you or another bot) until it is within shove range. Its existing shove and shots then go for the special.

### Changed
- trigger_multiple's OnEntireTeamStartTouch / EndTouch ([Data] entireteam): these fire only once the player and every living bot are inside. C1M1's elevator button unlocks this way. Before, the player alone counted.
- Bot paths ([SDK] NextBot PathFollower): a bot now skips ahead only to a path point its own hull can reach in a straight line, not one it can merely see. This stops bots cutting corners into door frames and railings. A bot stuck for a second now plans a fresh path as well as jumping.

### Fixed
- mapconv kept no collision for props that start disabled ([SDK] Disable only hides a prop_dynamic). C1M3's escalators (prop_dynamic "-lift", StartDisabled 1, enabled on the escalator relays) had no floor, so you fell through them. Maps converted before this keep the hole until reconverted.

### Not done yet
- Title and tagline: the game draws them only in languages other than English. In English they are painted into each poster's art, so nothing more is drawn.
- Bots do not yet open or close doors, and do not walk all the way into a room unless it is the end saferoom or an elevator.
- Which bot revives: all free bots still go to a downed survivor. In the game, one revives and the others cover.

## 0.51.6

### Added
- Main menu music ([Bin] engine.dll): the track "music/l4d2/l4d2_c<N>", where N (1-5) is the menu background number. The engine picks N once per launch from the clock. The PC plays the _pc.mp3; we play the same track's .wav that sits beside it, because the sound bank holds no MP3. It plays once and fades out when a map starts.
- Menu sounds ([SDK] PlayUISound; [Bin] gameui.dll's wave names): UI/menu_focus when the selection moves, menu_accept on confirm, menu_back on back, menu_invalid on a "Coming soon" row.
- The carried-prop use bar ([Data]): "POURING FUEL" (#L4D_progress_using_gas_can), or the cola bottles' line, filled over the 2 s hold.
- Pour sounds and lines: Player.UsingGasCan when the pour starts and Player.UsingGasCanStop when it is cancelled ([Data] game_sounds_player.txt). The survivor speaks PlayerPourStarted / PlayerPourFinished / PlayerPourCancelled ([Bin] server.dll's concepts). The cola uses Player.UsingColaBottles.
- sndconv adds those sounds and the five menu tracks to the bank. The sound bank needs reconverting.

### Changed
- A pour under way keeps going while fire is held and the target is in range. Only starting one needs the aim [Ours]. The device log showed a pour restarting a dozen times as the aim drifted.
- Bots on elevators: "on the elevator" is now the point under the centre of a survivor's feet (the game decides by nav area), not the edge of its hull. Bots used to stop in the doorway as soon as their edge touched the platform.

### Fixed
- func_door's "spawnpos" ([SDK] CBaseDoor m_eSpawnPosition): 1 now spawns the door open. C1M4's elevator doors (door_elevator_top, door_elevator_inside) start open this way. They stayed shut before, so the elevator could not be entered or started. Checked with a host probe on c1m4: a player hull now passes into the elevator, where the door blocked it before.
- Gas cans glow orange-gold ([Bin] server.dll's CGasCan sets its glow colour override to 0x0080FF, red 255 green 128 blue 0). Before, they used the white-blue item colour.
- The frame-rate collapse (about 2 fps after a few minutes in C1M4): every memory card access took 0.4-1 s. The 3 GB sound bank had been uploaded in two pieces after the first upload ran out of card space; reading the far end of a split file that size stalls the card. It is re-uploaded in one piece. No game code caused it.

### Changed (app)
- The LiveArea uses the new background (bg0.png) and the logo (frame1.png); tapping the logo starts the game, so there is no gate image.
- The boot image (pic0.png) and the loading screen before the menu are the game's own start-up screen: [Data] materials/console/background01_widescreen.vtf filling the screen, with materials/console/startup_loading.vtf ("Loading...") at half size in the bottom-right corner [Obs]. tools/make_boot_images_from_game.py makes them (assets/app/pic0.png and assets/app/loading.rgba, full colour); they are Valve art, so not committed. Without them the VPK uses the project's own images.
- vitaGL is built without its 3D splash screen (NO_SPLASHSCREEN=1 in tools/vita-deps/build_vita_deps.sh). It played inside vglInit, before the loading screen; now the loading screen is the first thing drawn and stays up until the menu.

### Changed (bots)
- The elevator approach now comes before item collecting and the legs [Ours]. A bot that was off collecting items kept the elevator waiting. The log says when a bot starts approaching the leader's elevator and when it is on.

### Found
- C1M4's elevator: the trigger that unlocks the button covers the inside of the elevator ([Data] trigger *1, entireteam 2, allowincap 0). With the doors now open, step in; the bots follow you on, and the button unlocks.
- In C1M4 a can was poured before the finale had started (the elevator had not gone down). GasCanPoured does nothing until the finale starts, as in the game script.

### Not done
- There is no first-person pour animation to play: the game has no ACT_VM_ pour activity. The third-person ACT_TERROR_USE_GAS_CAN is for other players' view of you.

## 0.52.0

### Added
- env_fade ([SDK] CEnvFade and the client's screen fade): the "Fade" input fades the screen, under the HUD. Spawnflag 1 fades in from the colour to clear over the duration; otherwise it fades out to the colour, holds for the hold time, then clears (8: stays). C1M1's intro now opens from black (fade_intro), and its elevator dims (elevator_fade). Host test: fade_test.
- Your own survivor is drawn during a map's opening, while the intro camera is outside your body. It is hidden for the last part of the move into your eyes ([Ours] the last 0.5 s of 1.5 s).
- Bots open doors ([Bin] CBotDoorEnumerator, "Look at door to open it"). When the bot's hull, swept toward its next waypoint within 96 units, hits a closed, unlocked rotating door, the bot opens it away from itself, as your use does. Checked with a host probe on c1m2: 5 of 5 doors opened.

### Changed
- Bots: only one goes to revive ([Bin] SurvivorReviveFriend ends with SurvivorBotSomeoneElseReviveFriend). Once a teammate is being revived, the other bots leave it to them and go back to covering the team.

### Found
- Two items on the to-do list were already done: a shot oxygen tank whines for 2 s before it goes off (0.44), and the Tank's punch throws bots as well as you (0.51.1).

### Not done yet
- Bots do not close doors behind the team (SurvivorCloseDoor).
- Bullets still do not go through walls.

## 0.52.1

### Fixed
- The Windows converter stopped on some maps (your c13m3) with "filesystem error: Cannot convert character sequence: Illegal byte sequence". Listing the loose files of a game folder that holds a file whose name has a character outside the Windows code page threw. Names are now kept as UTF-8 and opened with fs::u8path (gamefs.cpp, vpk.cpp).

### Changed
- Survivors are not solid to each other ([Bin] CTerrorPlayer's collision filter with z_avoidteammates 1). Overlapping teammates are eased apart instead, scaled by [Bin] z_avoidforce 2500 ([Ours] the curve), so you can push a bot aside and walk partly into it, as in the game.

### Added (groundwork for running the game's own scripts)
- third_party/squirrel3: Squirrel 3.0.5 (MIT). The game runs Squirrel 3.0.4 (its vscript.dll); 3.0.5 is that line's bug-fix release. All 314 of the game's scripts compile with it, and it compiles for the Vita.
- The converter decrypts the game's .nuc scripts (the public ICE cipher, tools/l4d2conv/src/ice.*) and writes them as .nut beside the other scripts, ready for the script VM. The VM itself is not hooked into the game yet.
- The script VM runs in the game (game/vscript.*): a fresh VM per map; entities' "vscripts" files and OnPostSpawn; RunScriptCode / RunScriptFile / CallScriptFunction on any entity; info_director's RunScriptCode and BeginScript run the game's own scripts. Bindings so far: print/printl/Msg, Time, FrameTime, RandomInt/Float, IncludeScript, EntFire/DoEntFire, Entities.Find*, entity handles, Vector. Calls to anything not yet bound fail with a "script:" line in log.txt.
- Our hand-written director scripts (director_scripts.cpp) are kept; kUseGameScripts in main.cpp switches back to them. The director still takes its numbers (DirectorOptions) from them until it reads them from the VM — the next step.

## 0.53.1
- The director reads its options (CommonLimit, MobSpawnMinTime/MaxTime, MobMaxPending, MegaMobSize, special and boss limits, PreferredMobDirection, the relax and sustain-peak times, ...) by name from the game's own scripts' DirectorOptions: the map's script (MapScript, run when the round starts) and the event script BeginScript loads (LocalScript), in the game's order LocalScript > MapScript > director_base. They are read again every second, since scripts change them as they run. With no converted scripts, our versions are used as before.
- [Bin] the game's script constants with server.dll's values (SPAWN_*, ZOMBIE_*, FINALE_*, STAGE_*, DMG_*, IN_*, TRACE_MASK_*, ...), the DirectorScript / g_MapScript / g_RoundState tables, g_MapName, GetDifficulty(), and the single-player answers (Director.IsSinglePlayerGame() true: c1m4 needs 8 cans, as in the game).
- 179 of the game's 208 scripts in scripts/vscripts run without error when loaded alone; 103 set director options. Most of the rest are mutation and survival scripts (NavMesh, EntityGroup, the response rules), not used in campaign play yet.
- Converter: mapconv no longer stops on c13m3 ("Cannot convert character sequence: Illegal byte sequence", after the fog line). A material name in the map that is not valid UTF-8 (the game passes such names to Windows' ANSI file functions) is now read as Latin-1 when its file is looked up, and a name no file can have is skipped instead of ending the program (gamefs.cpp). The maps folder listing and the input name no longer use path::string() either.
- Converter app: the "Game text and scripts" step now writes all of the game's scripts/vscripts (314; .nuc decrypted to .nut) for the script VM (gamefile --vscripts). The decryption matches the earlier reference byte for byte on all 208 top-level scripts.

## 0.53.2
- The game scripts' Director calls reach the director: ResetMobTimer, PlayMegaMobWarningSounds, ForceNextStage, GetCommonInfectedCount, GetPendingMobCount, IsTankInPlay, IsAnySurvivorInCombat, GetFurthestSurvivorFlow and GetAveragedSurvivorSpeed ([Ours] the player's flow and speed: the bots' are not counted yet), plus GetMapName, GetGameModeBase ("coop") and IsSessionStartMap. These are the Director calls the campaign scripts make, by count; the others still log "not bound yet".

## 0.53.3
- Finales run from the game's own finale scripts: when a finale starts, <map>_finale.nut runs as the local script and its DirectorOptions give the stages (A_CustomFinale<N>: panic, tank, delay or scripted; A_CustomFinaleValue<N>: waves, tanks, seconds, or the script a scripted stage loads; up to A_CustomFinale_StageCount), including the scripts' own random choices (c7m3's RandomFinaleStage). All 12 finale scripts run without error and give their stages (c2m5: panic 1, panic 1, delay 15, tank 1, delay 15, panic 2, delay 10, tank 1, delay 9). Our versions still supply only their special code (c7m3's generators, c1m4/c6m3's gas cans, the gauntlet), and are used whole when the scripts are missing or kUseGameScripts is off.
- The finale script's OnBeginCustomFinaleStage(num, type) is called as each stage begins (c10m5's boat radio line on delay stages, ...), and the options are read again right after it.
- MapScript.Update() and LocalScript.Update() run once a second ([Ours] the interval), before the options are re-read.
- Convars.GetFloat / GetStr / SetValue ([Bin] survivor_max_incapacitated_count 2, the one the campaign scripts read); developer() is 0; MapScript (with an empty DirectorOptions) exists on maps with no map script, as in the game.
- 183 of the game's 208 top-level scripts now run without error when loaded alone.

## 0.53.4
- Game events reach the scripts: __CollectEventCallbacks / RegisterScriptGameEventListener gather each scope's OnGameEvent_<name> handlers, as in the game. Fired so far: round_start, round_start_post_nav, player_connect_full, player_left_safe_area, finale_start and gauntlet_finale_start. A failing handler is logged and the others still run.
- [Data] mapspawn.nut runs at every map load in worldspawn's scope, which loads the Last Stand update's map fixes (anv_mapfixes.nut) as in the game. Their env_physics_blocker clips are now made in the collision world (collision.h add_box): BlockType 0 everyone, 1 survivors (player clip), 3 the infected (monster clip), 4 everything; 2 (player infected only) is skipped. Checked on the PC with the real scripts: c2m1 41 clips, c13m3 22, c5m2 15, c1m1 1. Not made yet: their props, ladders, trigger_hurt/duck volumes and filters (logged as "not made at run time yet").
- Finale stages play their music: the finale script's A_CustomFinaleMusic<N>.
- Entities.FindByModel, FindByTarget, FindInSphere, FindByClassnameWithin, FindByNameWithin; Director.GetGameMode ("coop").

## 0.53.5
- The map fixes' trigger_auto_crouch volumes (13, the low gaps they mark "duck QoL") are made: a survivor inside one ducks ([SDK]), the player and the bots alike, so bots can get through low gaps. They are trigger volumes in the collision world (collision.h add_trigger / in_trigger), never solid.
- Still not made at run time (logged "not made at run time yet"): the fixes' props (43), trigger_hurt anti-exploit volumes (13), infected ladders (7), func_brush (4), a nav blocker, a movement trigger, decals and filters; and the game events that hand the script a player (player_death, tank_spawn, revive_success, ...), which only the mutation modes listen to. Props need the map converter to place them (the engine has no props made at run time).

## 0.53.6
- Map-fix props and decals: mapconv runs the game's mapspawn.nut / anv_mapfixes.nut (the same script VM) and writes the props (prop_dynamic / prop_physics and their _override forms) and infodecals they spawn into the map's entities, so they are drawn and solid like the map's own (c6m1: 8 props). On the Vita, SpawnEntityFromTable leaves those classes alone. Maps must be reconverted (the converter app's map step reruns: mapconv 0.53.6).
- Player game events: the survivors are script players (GetPlayerFromUserID; userid 1 the player, 2.. the bots; CTerrorPlayer GetPlayerName, GetHealth, IsDead, IsIncapacitated, IsFakeClient, GetOrigin, ...). Fired: revive_success, heal_success, defibrillator_used, player_incapacitated, player_death, item_pickup (bots), tank_spawn, tank_killed.
- Breakable doors: prop_door_rotating gets its model's prop_data health in the converter ([Data] Door.Standard 1000; checkpoint doors never break). A common blocked by a closed door beats on it once per attack interval for [Bin] z_door_pound_damage 60 a blow; at 0 it breaks into its pieces and no longer blocks. [Obs] a Tank's blow breaks a door at once. Not yet: survivors' damage to doors, the door's hit sounds, a Hunter's pounce damage (z_pounce_door_damage 500).

## 0.54.0
- Optimisation baseline (measurement only; nothing the game draws or does changes). The baseline is tagged `opt-baseline-0.53.6` (commit ac955d4), and its VPK is kept as `dist/l4d2vita-baseline-0.53.6.vpk`.
- `vitagl layout` at boot: for each of vitaGL's own buffers, its size and the pool it landed in. These are the display colour surfaces, depth and stencil, the circular pool, the immediate-mode reservation, the GXM parameter buffer, the VDM/vertex/fragment rings and the shader patcher. They come from the globals that vitaGL's release build exports; vitaGL itself is unchanged.
- `vitagl: circular pool` with every perf line: the highest per-frame use of vitaGL's circular pool in that window and overall, against its per-frame share (32 MB / 3 display buffers), and how many frames outgrew it. Such frames fall back to separate allocations.
- `map <name>: ready to play N ms after the load began`: the whole map load, from leaving the old map to the round starting.
- Found while reading vitaGL [vitaGL source, gxm.c, ffp.c]: `vglInitExtended(0x800000, ...)` reserves 8 MB of the circular pool for glBegin/glEnd vertices at every scene start. The game never calls glBegin, so each frame keeps only about 2.7 MB of its 10.7 MB share for real per-frame data. This is not changed yet; the new circular pool line measures it first.

## 0.54.1
- `cpu sections over N frames (avg/max ms)` with every perf line: each section of the main thread's frame, as an average over every frame of the window and as its worst frame. Until now only frames over 100 ms (the hitch line) were broken down.
- The old "misc" section is now split into events (the step's game events, awards and the bots' push-out), voices, claws (the mission-lost check and the infected's claw hits) and shots.
- Logging only.

## 0.54.2
- World renderer: a per-draw uniform is set only when the program doesn't already hold that value.
  - Covers the world draws' colour and reflection tint and parameters, and the props' colour, fade and tint.
  - Why: vitaGL re-uploads a program's whole uniform buffer at the next draw after any glUniform call, even one that sets the value it already holds [vitaGL source: custom_shaders.c]. Every world draw set its colour, nearly always to the same white.
  - The values reaching the GPU are the same, so the image cannot change. The cache is cleared every frame.
  - To be measured by the `world` CPU section against 0.54.1: c1m1 5.34 ms, c1m2 6.47 ms (medians).
- The CPU sections split the old mixed "viewmodel" section into prop draws (animated props and pickups), sound (sound and soundscape update), decals, particles and viewmodel.
- `bots by phase` with each perf line: the survivor bots' update by phase, as an average in ms per frame:
  - pre: the team checks
  - react: claws, pins, staggers
  - targets: the threat scan
  - goals: revives, items, the legs
  - steer: paths and moving to the goal
  - act: aim, fire, shove, reload, the move
  - push: easing survivors apart
  - animate

## 0.54.3
- Survivor bots: the gun's bone-merge map is built once per gun and body, not every frame.
  - The map gives the survivor bone that has each gun bone's name. Before, each bot matched names with `strcasecmp` against every survivor bone (about 80), for every gun bone, every frame, and twice more for unmatched roots and their descendants.
  - The map is the same first match by name, so the drawn guns are identical. It is rebuilt when the gun or the body changes, and cleared with the bots.
- Pickups are not drawn when outside the view frustum or outside the camera's PVS.
  - The test uses a sphere about the model origin that holds the whole mesh at any angle: the bind-pose bounds' corners through every bone's rest transform, plus [Ours] a 4-unit margin.
  - The PVS test is the world renderer's `box_in_pvs` on the sphere's box, the same as the infected's. Before, every item within the 2000-unit draw range was lit and drawn, behind the camera or behind walls.
  - The glow outlines, which draw through walls, are unchanged.
- New log lines:
  - `bots by phase` splits animate into animate (activity and advance), pose, skin and merge.
  - `pickups: N drawn of M in draw range`, on each perf report's last frame.

## 0.54.4
- Survivor bots are posed on the job workers (cores 0–2, the infected's pool), as the infected already are.
  - `animate()` is now two parts. On the main thread, each bot's activity, pose parameters, animation clock and sound events, model matrix and gun model (which may load). Then every bot's pose, skin and gun bone merge at once in `parallel_for`.
  - Each pose touches only its own bot and its worker's own pose, scratch and gun buffers. The shared set and the static gun buffer are gone.
  - The results are the same as posing one bot after another. On the first 120 frames with more than one bot, each bot is posed again on the main thread and compared byte for byte, and the log says how many matched.
- `bots by phase`:
  - pose is now the main thread's time for posing all the bots, its own share plus waiting for the workers.
  - posework is the posing work summed over every worker.
  - The skin and merge phases are folded into pose.

## 0.54.5
- Heap diagnostics (`source/platform/heap_trace.cpp`; logging only, nothing is allocated differently).
  - The newlib heap is VitaSDK's default 128 MB block (`_newlib_heap_size_user` unset: `0x8000000`, read from libc's `_init_vita_heap`). The logs showed it grown to 119–127 MB with only 66–79 MB in use.
  - The link wraps malloc, calloc, realloc, memalign, operator new and new[] (`-Wl,--wrap`). Each wrapper notes its caller's address and the size.
  - newlib's heap growth (`_sbrk_r`) is wrapped too. Every growth is recorded with the request that caused it, and so is every request of 256 KB or more.
  - `plat::read_file` tags its buffer with the file's path.
- With each perf report:
  - `heap: in use, grown to (+this window), free chunks, requests of 256 KB+`;
  - `heap grew N KB for 0x<caller> [reading <file>]`;
  - `heap big requests ...`.
  - At boot, `heap trace: heap_trace_init at 0x...` gives the reference for mapping caller addresses to functions with the build's ELF.

## 0.54.6
- Heap use by load step: `heap: +N KB for <step> (in use, grown to, largest free chunk at the top)` between each step of a map load (sounds released, the map, precached sounds, collision and nav, the infected, specials, director, entities/scripts/decals, viewmodel and weapons, inventory, pickups, survivor placement, the survivor bots, the player's own survivor).
- Heap trace fix: libstdc++'s operator new calls malloc, and the inner call replaced the caller of `new` with operator new's own address (0.54.5 credited 2.9 MB of growth to "operator new"). The malloc wrapper now leaves the caller alone while operator new runs.

## 0.54.7
- Animation use (diagnostics): every animation library records which of its animations are ever sampled (`VanmView::used`, one byte per animation, set in `sample_frame`).
  - With each perf report: `animations used: N of M in K libraries, X of Y KB of animation data`.
  - On leaving a map: the same for each library.
  - This measures how much of the ~36 MB of animation libraries the game needs. The original engine reads survivor animations from `.ani` files in blocks, on demand [SDK: studiohdr_t animblocks, the model cache], instead of keeping them all loaded.

## 0.55.0
- Animation data is read when first used.
  - Libraries of 128 KB or more [Ours] load without their animation data. Each animation is read from the file, which stays open, the first time it's sampled, on whichever thread samples it. Once read it stays until the library unloads.
  - This follows the engine, which reads animation blocks from a model's `.ani` when an animation needs them [SDK: `studiohdr_t` animblocks, the model cache's `GetAnimBlock`]. 0.54.7 measured that about 9 % of the loaded animation data is ever sampled: 3.4–3.8 MB of 37–39 MB.
- No change to the files: the converter already writes every animation's data as one block of the blob.
  - `vchrfmt::vanm_split` finds that block and checks that nothing else lies in it.
  - `parse_vanm` takes the file without it.
  - `VanmView::anim_base` returns an animation's data, fetching it if needed.
  - Sequence grids, pose keys and bone weights stay in memory (`VanmView::at`).
- A read that fails or doesn't match the animation's frame stride is logged. That animation then plays the library's bind pose, and isn't retried.
- Logged:
  - `animations used: ... in memory X KB of Y KB of files` and `animations read when first used: N (KB) in ms, slowest`, with each perf report;
  - per library, `in memory`, on leaving a map.
- Host test `vanm_split_samples_like_the_whole_file` (anim_common, anim_gambler): every frame of every animation samples bit for bit as from the whole file, the sequence data is identical, and each animation is read once. Kept: 0.19 of 6.6 MB and 0.55 of 9.6 MB.

## 0.55.1
- Fix: 0.55.0 crashed as a campaign loaded.
  - Crash dump: an alignment fault in `anim::axis`, reading a survivor sequence's pose keys while the bots first advanced their animations.
  - Cause: frame strides are only multiples of 2. The cut-out animation data ended 2 bytes short of a 4-byte boundary, so every float after it (pose keys, bone weights) sat 2 bytes off, and the Vita's word loads fault on that. x86 doesn't, so the host test passed.
  - Fix: the cut now covers whole 4-byte units, including the zero padding the converter writes after each animation. The parser refuses a cut that isn't on 4-byte boundaries.
  - The host test checks the cut's alignment and every kept pointer's alignment. It fails on the 0.55.0 code (hole length 2 mod 4) and passes now.

## 0.55.2
- Particles: one texture read per pixel for SpriteCard materials without `$blendframes`.
  - The fragment program read the sprite's frame and the next one, then blended them by the frame blend. Without `$blendframes` that blend is always 0 (`particles::frame_uv`), and `lerp(t, t2, 0)` is `t`. So the second read changed nothing, and it cost a texture fetch for every pixel of every sprite.
  - There are now six programs, by blend mode and by `$blendframes`. A material without it reads its frame once. The image is the same [Ours: exact rewrite].
  - Why now: at the c1m1 spawn, `c1m1_fire_particles_2` (`particle/smoke1/smoke1`, `$blendframes 0`) fills much of the view. It emits 4 particles a second, each lives 15–30 s and grows to 750 units across. GPU time climbed from 6 to 28.6 ms as it filled in (0.54.4 log).
- Checked, and not a cause: the renderer's visibility inputs.
  - That system sets "Visibility input distance minimum/maximum" (5500/5400) and a visibility control point.
  - In the game, distance only fades it beyond 5,400 units, and with input minimum = maximum no occlusion query is made [Bin: client.dll sprite renderer, 0x103c1200]. So the original draws it at full strength from the spawn too.

## 0.55.3
- Reverted 0.55.2's particle change. It made no measurable difference.
  - Measured at the c1m1 spawn with 90–96 particles drawn, mean GPU per 5 s window: 0.55.2 28.31 ms (29 windows), 0.55.1 28.28 ms (278), 0.54.4 28.53 ms (99).
  - Its cost: compiling six particle programs instead of three took the particle programs from 0.97 s to 1.82 s at start-up.
  - On this GPU the second texture read was effectively free for these sprites. The fill cost is elsewhere in the per-pixel work (see `docs/AUDIT_perf_baseline.md` 1h).
- Per-pixel fill test (diagnostic, `render/fill_test.cpp`).
  - It runs once at start-up when `ux0:data/l4d2vita/filltest.txt` exists, then deletes the file. It takes about 10 s and shows as flicker before the menu.
  - Each frame clears the screen and draws 8 full-screen quads, alpha blended and depth tested like particles, with the c1m1 smoke texture. 13 variants take turns over 15 counted rounds. The GPU is drained before each frame and waited for after it. Each variant's median is logged less the clear-only frame, as ms a layer, ns a pixel and GPU clocks a pixel, and as a multiple of the particle program now.
  - Variants:
    - the particle program as drawn (its own source, via `particle_vs_source` / `particle_fs_source`), at 8 and at 4 layers;
    - one texture read; without the second coordinate input;
    - half-precision arithmetic; half inputs, arithmetic and output; fixed-point arithmetic;
    - no fog; texture × colour; texture only; a constant colour with float and with half output.
  - Variants that don't compile or link are logged and skipped.

## 0.55.4
- Fill test fix: 0.55.3's results were void, because the test timed waits for the display.
  - It swapped after every test frame. At about a frame a millisecond, two swaps were always queued (vitaGL keeps three display buffers, vsync on), so each scene waited for a vblank to free its buffer, and that wait was inside the timer.
  - The symptoms: clear only measured 12.94 ms (it was first in every round), and some 8-layer variants measured less than that, down to 8.58 ms.
  - Now the timed frames all draw into the same back buffer and none is shown. One swap follows the test.
- The in-game GPU samples aren't affected: a frame there draws into the buffer shown two frames earlier, long free, after a CPU build of about 15 ms.
- Fill test results (0.55.4 run; `docs/AUDIT_perf_baseline.md` 1i):
  - The particle program costs 1.85 ms a full-screen layer at 222 MHz, linear in layers.
  - Reading once instead of twice: −24%. Half-precision colour and fog inputs: −20% more. Half-precision arithmetic or output: no change. Fixed point: +74%.
- Correction to 0.55.3: the 0.55.2 change did save GPU time. The "no change" reading compared 0.55.2 at yaw 197–200 with earlier runs at yaw 184. At yaw 184 and the same point in the fill-up, 0.55.2 measured 3.6–4.3 ms less than 0.54.4, 0.54.5 and 0.55.1.

## 0.55.5
- Reinstated 0.55.2: particle materials without `$blendframes` read their texture once per pixel. The image is the same (`lerp(t, t2, 0)` is `t`).
  - The fill test measured the second read and the frame blend at 24% of an alpha particle pixel.
  - At the c1m1 spawn's own view (yaw 184), 0.55.2 measured 3.6–4.3 ms less GPU time than earlier builds at the same point in the smoke's fill-up.
- One particle vertex program, attached to all six programs. 0.55.2 compiled it once per program, and start-up took 1.82 s for the particle programs against 0.97 s for three. vitaGL counts a shader's programs, so one shader can serve several. The start-up time is logged: `particle programs ready in N ms`.
- The fill test times the particle programs themselves, with and without `$blendframes` (`particle_fs_source(blend, blendframes)`).
- Measured at the c1m1 spawn, standing still at yaw 184, with 84–102 particles drawn: GPU 22.26 ms against 28.27 ms in 0.55.1 (−21%); 47.0 fps against 36.9; frame 21.32 ms against 27.24. The particle programs were ready in 957 ms at start-up.

## 0.55.6 (trial)
- Particles: the colour and the fog amount are passed to the fragment programs at half precision, with half-precision arithmetic and output. Texture coordinates stay float.
  - The fill test measured −20% per alpha particle pixel (1.40 → 1.12 ms a full-screen layer). The saving comes from the inputs: half-precision arithmetic or output alone saved nothing.
  - Not bit-exact, so it's a trial: on by default in this build, to be kept or reverted on the GPU measurement and the before/after capture.
  - The float programs stay, and particles fall back to them if any half program fails to compile or link (`half-precision inputs UNAVAILABLE` in the log).
- KNOWN_ISSUES: the character flashlight fragment program fails to compile on the Vita (every log since at least 0.54.0), so characters aren't lit by the flashlight.
- Before/after capture, SELECT+TRIANGLE in a map (diagnostic). TRIANGLE alone still switches walk/fly.
  - It freezes the game for four frames, as the pause menu does. One frame settles, then the same frame is read three times after the 3D scene (before the fade, HUD and overlay): float inputs, half inputs, float again.
  - Writes `ux0:data/l4d2vita/captures/particles_N_{float,half,float2}.ppm`.
  - Logs, for half against float and for float again against float (which must be 0): pixels that differ, the largest step, and counts of values off by 1, 2, 3 and 4+.
  - Frozen frames aren't counted as GPU samples.
- `tools/compare_captures.py BEFORE.ppm AFTER.ppm --out DIR` (Pillow): the same statistics, plus `before.png`, `after.png`, `diff_x32.png` and `zoom_2x.png` (the region with the most differing pixels, side by side at 2×).
- Result:
  - GPU at the c1m1 spawn, standing still at yaw 184: 18.83 ms against 22.26 in 0.55.5; 53.1 fps against 47.0.
  - The capture of the same frozen frame: float again against float, 0 pixels differ. Half against float: 16,873 pixels (3.23%), all in the smoke, all off by exactly 1 step of 255.

## 0.55.7
- Kept 0.55.6's half-precision particle inputs, on the user's judgement of the before/after images.
- Start-up builds only the half-precision particle programs. The float set is built if the half set fails, or when a capture starts (logged with its time). 0.55.6 built both: 1,872 ms.
- The capture writes its images 64 rows a write; 0.55.6 wrote a row at a time, which took 3.2–4.5 s a frame.

## 0.55.8
- A per-draw CPU cost test (`source/render/draw_test.cpp`), run once at start-up when `ux0:data/l4d2vita/drawtest.txt` exists; the file is then deleted. It times 512 one-triangle draws through vitaGL for twelve variants: 1, 2 or 4 textures with nothing changing, then one kind of state change before every draw (uniforms, the matrix, texture, program, attribute pointers, vertex buffer, blend function). It logs the median CPU time per draw. Diagnostic only; nothing else changes. Design and what vitaGL does per draw: docs/AUDIT_perf_baseline.md 1k.
- Result: vitaGL's CPU cost per draw is 2.0–2.4 µs (1–4 textures). State changes add 0.3 µs (attribute pointers) to 2.1 µs (program switch). That's far below the world's ~14 µs a draw, so most of that is elsewhere (audit 1k).
- Fault: the test leaked memory. It ended 204 scenes without a swap, and each scene start then allocated vitaGL's 8 MB immediate-mode pool anew. RAM and VRAM ran out, and the menu, HUD and particle textures loaded at start-up after it failed for the session.

## 0.55.9
- The draw test and the fill test swap after every scene, with vsync off while they run, so vitaGL's circular pool is reset between scenes. Both log free VRAM and RAM before and after, and warn if the memory didn't come back. The 0.55.4 fill test had the same flaw; it took the free RAM but not the VRAM, so nothing visibly failed.
- The draw test no longer logs a GPU figure (the swap would be in it).
- Result: memory came back exactly (free VRAM 83,856 KB and RAM 57,804 KB before and after). No texture load failed, and memory at the first character load and the map load matches 0.55.6. The draw costs repeat 0.55.8's to within 0.2 µs.
- Found from 80 play windows: the world section takes 2.75 ms plus 4.2 µs a draw. So the "14 µs a draw" was mostly a fixed cost a frame, not the draws (audit 1k).

## 0.55.10
- The world section is timed by part (chunk visibility, prop culling, prop sorting, set-up, opaque, alpha-tested, flashlight, translucent, glows, clean-up). Submission time per draw is kept apart for frames that start with the GPU busy and with it idle. Two report lines every 5 s; measurement only (audit 1k).

## 0.55.11
- The particle renderers' visibility inputs (render_animated_sprites and render_sprite_trail), as the game does them. Each renderer can fade and scale its particles by how visible a control point is, from three inputs:
  - distance from the camera;
  - the camera's direction against the control point's forward axis (the dot input);
  - pixel visibility, the share of a small camera-facing square at the point that the scene doesn't hide (an occlusion test).

  The result moves the alpha and radius between the renderer's minimum and maximum scales. The rule, its defaults and the order it's applied in are from client.dll (0x103c1200, its attribute table, and the list fill at 0x103cf6d0). 280 renderers in the game's files have an input on: fire and window glows that fade with distance, steam and fog that fade up close, the witch's eye glow, and occlusion-faded glows (headlights, flares, fire glows, muzzle-flash glows).
- Pixel visibility (`source/render/pixel_vis.cpp`, `pixel_vis_math.h`) follows client.dll's PixelVisibility code, which matches the public 2013 SDK:
  - two occlusion queries a point: a counting pass at depth range 0–0.01, then a visible pass, issued after the main view's particles and before the view model;
  - visible ÷ possible, with 0.95 and over counting as all of it;
  - read a frame later and never waited for: a result that isn't back keeps the last value, and the next test is skipped;
  - faded at 1 / 0.0625 s, starting from 0 for a new effect;
  - scaled by the share of the square that's on screen;
  - the square at least 5 pixels across (materialsystem.dll's ComputePixelDiameterOfSphere), pulled toward the camera by its size.
- vitaGL has 128 query records (64 points). Beyond that, a point gets the engine's own answer without hardware queries: a sight trace from the camera (1 if clear, else 0). The perf report logs how often that happens, the sets in use, and the time spent.
- Particle file version 5. Re-convert the particles (pcfconv, or the converter's particles step) to get the inputs. A version 4 file still loads and draws as before.
- The converter no longer lists the visibility attributes as ignored. "Visibility Camera Depth Bias" and the two bounding-box attributes stay ignored: L4D2's client.dll has no such attributes.
- Tests: the proxy's shape, size floor and on-screen share; the read, fade and skip rules; steam_doorway's distance fade and burning_character_glow's pixel input, converted from the game's files.

## 0.55.12
- Props fade as they do in the game. The rule is from the game's binaries:
  - engine.dll: CStaticProp::Init sets each static prop's fade.
  - client.dll: the leaf system applies the fades each frame (0x100bbe40 distance, 0x100bc8e0 screen size, 0x100bee51 alpha).
  - server.dll: the world's key defaults.

  There are three parts:
  - **A prop's own distance range** (its fademindist and fademaxdist, through SetFade).
    - Static props only use it when the map compiler marked them as fading; otherwise they have none.
    - The fade is linear in squared distance, measured to the closest point of the prop's bounds.
    - Zoom changes the distance by current FOV ÷ default FOV.
  - **The view's far fade.** Every prop fades out between 95% and 100% of the far clip: the fog's farz, or 16384 × 1.732 without one. Props used to vanish at the far clip.
  - **The level's screen-size fade** (the worldspawn's minpropscreenwidth and maxpropscreenwidth). Only c8m4_interior (16) and c10m3_ranchhouse (10 to 30 pixels) set it. The view's own screen-size range is 0 at the default CPU level, which turns it off.
- A faded prop draws blended in the translucent pass, the way break pieces fading out already do. At alpha 0 it isn't drawn. Break pieces multiply their own fade-out by it.
- The converter writes static props' fade keys the way the engine reads them:
  - 0 and 0 unless the lump has STATIC_PROP_FLAG_FADES without the obsolete screen-space flag;
  - fade scale 0 for models flagged NO_FORCED_FADE.

  Re-convert the maps to get the static props' own ranges. Older maps still get the far fade, and their static props use the unflagged lump distances.
- The perf report counts props fading and props faded out.
- Tests: SetFade's ordering, negative start and 16-bit storage; the distance fade (own range, far fade, FOV factor, an end past zFar); the screen-size fade, including both maps' values; the alpha byte.

## 0.55.13
- Fading props keep their texture's alpha out when it's a mask, as the SDK's VertexLitGeneric does:
  - unbumped: with $basealphaenvmapmask, $selfillum or $blendtintbybasealpha;
  - bumped: with $selfillum or $blendtintbybasealpha (the bump shader has no base-alpha envmap mask);
  - phong (the skin shader): $basemapalphaphongmask decides.

  The converter marks those materials (material flag 0x40), and the blended prop shader then takes its alpha from the fade alone. Older maps have no mark and draw as in 0.55.12.
- Static props carry their lump's diffuse alpha, as CStaticProp::Init's SetAlphaModulation does. The converter writes it as the prop's "renderamt", and prop flags bits 8..15 hold 255 minus it (0 in older files reads as opaque). A prop below 255 draws blended; it multiplies with the fade.
- Faces with tools materials are drawn when the game draws them. The converter used to drop every tools/ face. It now drops a face only when its material is never seen by a survivor:
  - $no_draw, or $alpha 0;
  - or proxies that make $alpha 0 for team 2. The converter evaluates PlayerTeam (client.dll: 1 when the local player's team matches), Add, Subtract, Multiply and Equals. tools/climb_versus and tools/wrongway are infected-only this way.

  tools/toolsblack (about 5,300 faces in 57 of the 62 official maps), tools/toolswhite (272 in 21) and tools/toolswarmlight now draw. fog_volume's tools/fogvolume faces stay out: fog_volume is a server-only entity, client.dll has no class for it.
- What the converter still skips, all as the game does:
  - faces flagged nodraw, sky, hint, skip or trigger (the game draws the sky box, not sky faces);
  - faces with no area, or that collapse when vertices 1/256 unit apart are welded.

  The face line now names these: "flags (nodraw, sky, hint, skip, trigger)", "never seen by a survivor", "degenerate or outside --bbox". The old "outside" count was the last one; without --bbox it is only degenerate faces.
- Re-convert the maps to get all three.
- Tests: the mask rule per shader and flag; the infected-only tools materials (hidden for team 2, shown for team 3), $no_draw and $alpha; the render alpha in the prop flags.

## 0.56.0
- Game modes. The engine reads the game's mode table (scripts/gamemodes.txt; hudconv now copies it). Starting a game sets the mode (mp_gamemode). As server.dll does, it resets the convars and applies the mode's base mode's "convar" block, then the mode's own; "360_" keys are left out.
  - Mode questions follow server.dll: co-op is base coop or realism; versus, survival and scavenge go by base; single player is maxplayers 1; player-controlled infected is playercontrolledzombies above 0; single chapter comes from the mode, or its base.
  - Scripts: Director.GetGameMode(), GetGameModeBase(), g_BaseMode and HasPlayerControlledZombies() answer for the mode. Convars.GetFloat/GetStr read the engine's convar store and SetValue writes it, so a script's change reaches the engine.
  - info_gamemode fires the mode's own output pair (OnSurvival, OnVersus, OnCoop for coop and realism, OnScavenge, each then its PostIO), in server.dll's order.
- Menu: Campaign and Realism now start games. Their settings screens are titled "CAMPAIGN SETTINGS" and "REALISM SETTINGS" (the game's strings). Realism needs the mode table: without it, it stays "Coming soon". The other modes are still "Coming soon".
- Realism's convars now change the game:
  - z_use_next_difficulty_damage_factor and z_non_head_damage_factor_multiplier 0.5: away from the head, survivors' shots on commons use the next difficulty's factor (Expert stays Expert) times 0.5. This applies to the player and the bots.
  - z_head_damage_causes_wounds: a head hit wounds a common with any ammo.
  - z_witch_always_kills: every hit by the Witch kills, except on Easy. The flag makes the lethal choice happen on any hit, as the Witch's hit does in server.dll.
  - sv_disable_glow_faritems: only the item the survivor could pick up right now glows. The instructor's "item_glows" lessons are turned off.
  - sv_disable_glow_survivors: the instructor's "survivor_glows" lessons are turned off. We draw no survivor glows anyway.
  - sv_rescue_disabled: we have no rescue closets, so it changes nothing yet.
- Difficulty is now one setting for everything:
  - The menu's difficulty now reaches the player's damage rules. Before, only the director, the scripts and the bosses used it, and the player stayed on Normal. That affected common claws, friendly fire, damage while incapacitated, the non-head factor, and the bots, which copy the player's difficulty.
  - On Expert, a Witch hit that would put a survivor down kills instead (server.dll).
  - z_throttle_hit_interval_<difficulty> (0.5 / 0.33 / 0.5 / 1 s): a survivor takes at most one common's hit per interval, for the player and the bots. Before, every claw landed.
  - survivor_burn_factor_<difficulty> (0.2 / 0.2 / 0.4 / 1): fire on a survivor is scaled. Before, molotov fire did its full 40 a second.
  - Scripts can read z_difficulty (Easy / Normal / Hard / Impossible).
- Tests:
  - the mode table (questions, the order of convars, "360_" keys, single chapter);
  - the Witch rule on Normal, Expert, realism and Easy;
  - mob hit spacing and the fire factor;
  - the realism non-head factor;
  - the Campaign and Realism menu entries;
  - the mode and convars as scripts see them.

## 0.57.0
- The game's own scripts now run the director, as server.dll does. Our hand-written copies of the scripts (director_scripts.cpp) are no longer used while the game's scripts are on.
  - The director's script scopes follow server.dll. DirectorScript holds director_base. MapScript holds the map's script and then the finale's. LocalScript holds a BeginScript's or a scripted stage's script, and ChallengeScript a mode's. Each scope falls back to the one above it. LocalScript is emptied, not removed, when a script begins or ends.
  - So I/O calls such as `DirectorScript.MapScript.LocalScript.GasCanPoured()` reach the finale's functions, and the counters they change are MapScript's.
  - At map start, as server.dll does: scriptedmode.nut and ScriptMode_Init(mode, map), which includes sm_utilities and sm_spawn into MapScript; then director_base; then mapspawn; then the entities' scripts.
  - Before this, the map's script and round_start ran in a VM that start_entities() then replaced. No map script ran in the live VM, and the map fixes' round_start never reached it. Fixed.
  - Options come from ChallengeScript, LocalScript, MapScript and DirectorScript, in that order (director_base's GetDirectorOptions), then the defaults.
- Finales:
  - `<map>_finale` now runs into MapScript, beside the map's script. Before, it ran into LocalScript.
  - Its A_CustomFinale<N> / A_CustomFinaleValue<N> options give the stages.
  - A scripted stage runs its script (A_CustomFinaleValue<N>) into LocalScript before OnBeginCustomFinaleStage, as server.dll does. Before, our copy ran instead and the stage script never ran. So c1m4_delay's EndDelay() and AbortDelay() stayed the finale's empty placeholders, and the C1 finale stalled at its first delay.
  - OnBeginCustomFinaleStage is looked up from LocalScript through to MapScript.
  - A scripted stage's MinimumStageTime defaults to 1 s (server.dll).
  - Gauntlet finales run director_gauntlet into LocalScript. ScriptedPanicEvent runs its script into LocalScript, and the panic's stages come from that script.
- Finale music, by server.dll's rule: on each finale state, a custom stage with an A_CustomFinaleMusic<N> option plays that ("" plays nothing). Otherwise OnChangeFinaleStage(from, to) from director_base picks the music: Event.FinaleStart, TankMidpoint, FinaleWave4 or TankBrothers. Before, the standard finale states had no music, and only non-empty A_CustomFinaleMusic<N> played.
- Script bindings:
  - Constants: HUD_*, HUD_FLAG_*, HUD_SPECIAL_*, TIMER_*, SPAWN_FINALE and SPAWN_SURVIVORS (scriptedmode needs it). ZOMBIE_JOCKEY is now 5, not 1 (server.dll).
  - ClearGameEventCallbacks().
  - A logic_script's EntityGroup, MyEntityGroup and MyEntityGroupArray, from its Group00..Group15. This fixes the c2m2 shooting gallery and the jukebox scripts on c3m1, c5m1, c6m2, c6m3 and c7m3.
  - SpawnEntityFromTable makes weapon spawns at run time, with their connections, and the pickups take them. This makes c14m2's finale gas cans.
  - DoEntFire's caller ("!self"), and an entity's GetAngles() and Kill().
  - Director.UserDefinedEvent1..4 fire the info_director's OnUserDefinedScriptEvent<N> (c7m3's "wave over" line).
  - NavMesh.UnblockRescueVehicleNav() (our nav never blocks the rescue vehicle).
- The shotgun bonus, from server.dll. Buckshot within z_shotgun_bonus_damage_range (100) of the target does more damage: dmg × (1 + (z_shotgun_bonus_damage_multiplier (5) − 1) × (1 − d/100)²). It applies before the head/body factor, to commons always. On the Witch it applies except in realism, mutation8 and mutation12. This covers the player and the bots.
- Bots take fire damage (the difficulty's burn factor), and step out of fire.
- The main menu keeps the mode you last chose.
- Tools: script_audit (not a test) runs every converted map's scripts in the runtime's order. It lists script errors and calls to unbound APIs. Run it as `script_audit <converted data dir> [map ...]`. Across the 62 maps it now reports only: calls the game makes too (functions no script defines, scripts the game doesn't ship); scavenge-only outputs; and L4D1SurvivorGiveItem.
- Tests: the director scopes (fall-back, write-through, LocalScript reset); a scripted stage's load before its begin call with script-only options; the shotgun bonus falloff.

## 0.58.0
- Every game mode starts from the main menu: Campaign, Mutation, Realism, Versus, Realism Versus, Survival, Versus Survival and Scavenge. Each starts with the game's mode table (scripts/gamemodes.txt): its convars and its ChallengeScript.
  - Mutation's settings have a Mutation row. It lists the table's mutations and community modes that are not "hidden", in the file's order, with their names, titles and tips from the game's strings.
  - Each mode plays its own maps: the missions files' "modes" lists (versus, survival, scavenge, mutation10). A mode with no list of its own plays its base mode's (Realism Versus plays versus's), and Realism plays the co-op list.
  - hudconv writes the other modes' chapters to menu_missions.txt as `modechapter` lines. **Run hudconv (or the converter package) again**: data converted before 0.58.0 has only the co-op lists, so the other modes stay greyed out.
  - One-chapter modes (singlechapter) go back to the menu at the end of the chapter.
  - Modes for one player (maxplayers 1, Last Man on Earth) have no bots.
- Survival, from server.dll:
  - In a survival mode the info_director's PanicEvent (the radio) starts the round. So does Director.ForceSurvivalStart(). The round loads `<map>_survival`, fires survival_round_start and plays Event.SurvivalStart.
  - The round's schedule follows server.dll. A mega mob at once, then every survival_horde_stage_interval (60 s, 2 s less each time, at least 10). The first Tank at half survival_tank_stage_interval (40 s). Each stage's Tanks from the game's table, the second of a stage 10 s after the first. A lull after each set of Tank stages, growing by 15 s up to 60 s for the first 10 minutes and shrinking after. Every second wave one more Tank stage per lull and 20 s off the tank interval.
  - The specials' limits start at 1 each (3 in all) and rise every 60 s by the game's survival increases up to its survival maximums. Their spawn interval starts at 20 s and drops 1 s each time.
  - No mob timer, wanderers or flow Tanks and Witches in survival.
  - The team starts at the info_survivor_positions kept for the mode (GameMode survival, or scavenge).
  - The round clock is drawn where the game's HudSurvivalTimer puts its digits (mm:ss.cc).
- The L4D1 survivors on c6m3 (Zoey, Francis and Louis):
  - info_l4d1_survivor_spawn's SpawnSurvivor brings them in. The map's "!zoey"-style targets reach them: TeleportToSurvivorPosition, ReleaseFromSurvivorPosition, SpeakResponseConcept and Kill.
  - Director.L4D1SurvivorGiveItem() runs server.dll's give: an item by its rule (a kit for a hurt survivor, else rarely the chainsaw or M60, else a throwable, pills or adrenaline). The giver calls you over, gives it when you are close and looking at them, or throws it after 12 s. The throw aims at the map's throw_item_target, with their lines (SurvivorBotAttractPlayerForThrow, SurvivorBotTakeThisItem).
  - They shoot from where they stand, as the map's positions hold them.
- Tests: every mode's map list and the Mutation row (menu_test); the survival schedule (director_test); the mode table's "hidden".

## 0.59.0
- Multiplayer, first step: two to four Vitas can find each other and meet in a lobby. Playing the game together comes in the next step: START THE GAME says so for now. The plan is in docs/PLAN_multiplayer.md.
- All the networking is our own code (source/net). Source's networking was read only to see how it is laid out. Nothing of its code or wire format is used, because of the exploit found in Source's joining of games and parties.
  - No code, scripts or files cross the network. A host sends only a map name, which a Vita takes only if that map is in its own converted data.
  - Every incoming packet is checked against fixed limits, and anything malformed is dropped whole. Nothing is sized from the network, and messages are never split across packets.
  - Joining needs the answer to a challenge tied to the joiner's own address, so faked addresses can't take a slot. Each address's join requests are rate-limited, and requests are padded so a host never sends back more than it got.
  - The handshake checks the protocol version and the game's build: both Vitas must run the same version.
  - Reliable messages (the lobby) arrive once and in order over a lossy link. Idle connections time out after 10 s.
- Transports: UDP over Wi-Fi (Public games, Direct IP), and the Vitas' own ad hoc link with no access point (LAN games), using the PSP-style ad hoc sockets as vitaQuake does. The network stack takes a 1 MB pool only while a multiplayer screen is open.
- The menu follows the game's 360 layout:
  - X on a mode opens its flyout (CampaignFlyout.res): Quick Match (needs a matchmaking service; disabled), Single Player, Play Online (the PC's name for the custom match) and Play With Friends. Single Player in the mode carousel still goes straight to its settings.
  - Play Online opens the create screen (gamesettings_coopcreate.res): Mission, Chapter, Difficulty, PERMISSIONS (Game Access: "LAN Game", ad hoc, or "Public Game", Direct IP), then CREATE LOBBY.
  - Play With Friends lists the games found (FoundGames.res): on the LAN, the ad hoc link; on Public, the Wi-Fi network, plus Join by address with the Vita's keyboard (IP or IP:port, port 27015 by default). Left/right switches between the two.
  - The lobby (gamelobby.res): the players, the mode, campaign, chapter and difficulty, CHOOSE CHARACTER, START THE GAME (host) or VOTE TO START (the others), and LEAVE THIS LOBBY.
  - The LAN wording is the PC build's ("LAN Game", "LAN GAMES FOUND", "Joining a LAN Game..."), by your choice. The strings loader now keeps the PC variants too.
  - Players are shown by their PSN names (the Vita's account name), never by address. The one exception: a Public game's host sees their own address, to give to friends.
  - Failures use the game's own messages ("Game is Full", "Incompatible Version", "Failed to Join Game", "Lost Connection to Server", "Disconnected").
- Tests: net_test, built with AddressSanitizer and UBSan, covers:
  - the codec and string checks, and the SipHash test vectors;
  - joining, the fifth player turned away, a different build refused, and spoofed join attempts and request floods;
  - the lobby kept in step over 30% loss with reordering, and 2,000 reliable messages in order over 40% loss;
  - timeouts and quitting, and finding games on the network;
  - 200,000 fuzzed packets.
- Also tests for the menu's flyout, create screen, found games and lobby, and the PC strings.

## 0.59.2
- LAN (ad hoc) now joins the Vitas' own link first. Choosing LAN opens the system's ad hoc connection dialog (PSP ad hoc mode, as vitaQuake does); the socket opens only once it is joined. Before, no link was ever formed, so nothing reached the other Vita.
- LAN games no longer show under Public. Each game's advert now says which network it was made on, and the list keeps only games from the network you're looking on (protocol version 2, so older builds are refused).
- The log now has a line every 5 s while multiplayer is active, with packet counts only (sent, failed, received, last error) and no addresses.
- The main menu's background is now the game's video. [Bin] engine.dll plays media/l4d2_background%02d.bik, one of five chosen per session from the start time. The menu music already uses the same number, and now shares it.
  - hudconv converts the five Bink files to H.264 (960 x 544, Main profile) through the user's own FFmpeg (on PATH, or --ffmpeg). Measured against the source at the same size: luma PSNR 49.7 dB on average, 48.3 dB at worst. Without FFmpeg the step says so and the menu keeps its still picture.
  - The Vita plays it on its hardware decoder (sceAvPlayer), following vitaGL's video sample. Frames are shown as textures without a copy, from vitaGL's contiguous memory pool. The player stops when a map loads.
- The Play With Friends and lobby screens follow the game's 360 layout:
  - Dialog frame. [SDK] Alien Swarm's shared 360 UI code, checked against L4D2's gameui.dll: centred above the footer, a title band of 21 + title + subtitle + 21 units, title at 0.10 of the width in ScreenTitle, text in 200 grey, smeared with the frame's border images.
  - Play With Friends: title "<MODE> GAMES FOUND" over "Select an active game to begin playing with a friend."; the games list box with 30-tall rows (name, "Campaign - Normal", players); the game's red selected row from gameui.dll; "Searching for Games..." and the 10 Hz spinner; "Create New <Mode> Lobby", which opens the mode's settings on that network; and the selected game's details.
  - Lobby: "<MODE> LOBBY"; "Lobby Leader: <name>"; the map picture; the summary lines (access, campaign, chapter, difficulty, server type); EDIT GAME SETTINGS, CHOOSE CHARACTER (with the flyout's portrait), INVITE FRIENDS, PERMISSIONS and START THE GAME, with their icons; four player rows with ready marks and "Player Slot Available". Circle leaves, as on the 360.
  - hudconv adds the ScreenTitle font and the band, icon, ready and Random portrait images.
- The Difficulty and Character rows no longer say "Coming soon"; both have been used by the game since 0.56.0 and 0.51.
- Tests: menu rows (create lobby, the 360 lobby rows) and a browser that keeps to its own network.

## 0.59.1
- Survival now sends common infected. Mobs come from the nav areas the game uses (game/mob_areas, from server.dll's ZombieManager):
  - In a finale, a gauntlet and a survival round, mobs come from the map's FINALE areas, wherever they are; otherwise from the areas around the survivors. Survival falls back to the areas around the survivors when a map has no usable FINALE area.
  - Never from NO_MOBS, start, checkpoint, rescue, crouch or jump areas, nor from an area a survivor (the player or a bot) can see. Outside events, FINALE areas are not used unless EnforceFinaleNavSpawnRules is 0.
  - Two areas are chosen at random by floor area and filled at z_mob_population_density (0.0064 a square unit); a full area hands over to the nearest one not used lately (the last 10), and the areas are chosen again every 5-15 s.
  - c1m4's atrium was the case: its floor is FINALE and NO_MOBS, so our old random walk from the survivors never left it and every horde placed 0.
- Special infected timing follows server.dll's special spawn update:
  - Each class has its own first timer, 30-60 s at random, so the first specials come one by one instead of three a second apart.
  - A class comes back the respawn interval after its death: 45 s, 10 s during a finale or scripted panic (director_special_battlefield_respawn_interval), and survival_special_spawn_interval 20 s in survival.
  - A class that can't spawn waits 20 s; a failed placement 5 s. DominatorLimit (2): a pinning class waits while more than that many are alive.
  - Specials come in Relax too (the game has no tempo gate for them).
  - MaxSpecials when no script sets it: the game's table by difficulty and the chapter's place in its campaign. In VM script mode, options fall back to the game's defaults, not this port's copy of director_base.
- Special infected sounds, from server.dll and the game's sound scripts. They used the common infected's voices before.
  - Voices: the spawn's Alert; Recognize (the Boomer's Rage) on turning alert; the idle lines by class and mood (Smoker Breathe, or Attack while its tongue holds someone; Boomer Groan or Voice; Spitter and Charger Voice; Hunter Growl, or Warn when looked at while crouched; Jockey Recognize); the voice lock and timers as the game sets them.
  - Pain at most every 0.7 s (PainShort for bullets and clubs, Pain for fire and blasts), and each class's Death; the Smoker's Explode and the Boomer's Detonate.
  - Abilities: the Smoker's Warn, TongueAttack, TongueHit, TongueRetract and the TongueFly loop; the Boomer's Warn, Vomit.Use and gurgle loop; the Hunter's Pounce (Lunge within 1.5 s), Pounce.Hit, Pounce.Miss with LungeLand, the shred while pinning and Pounce.Cancel; the Spitter's Spit; the Charger's Charge, HitPerson, ImpactHard, Pummel and VocalizePummel; the Jockey's Ride loop.
  - Animation sound events (AE_CL_PLAYSOUND) now play for every infected, as the survivors' already did.
  - A special's sounds use the "player" mixer class, as specials are players in the game.
- Tests: mob_areas_test (the area rules on a made-up nav mesh); director_test (the first specials one by one, the MaxSpecials table); infected_test (the specials' lines, pain throttle and death line).

## 0.60.0
- The end of a chapter now follows the game, replacing the placeholder static and report:
  - [Bin] the saferoom check runs as server.dll's changelevel think, once a second, so the end comes up to a second after the door shuts.
  - The players stop, and the frame freezes and blurs in over cl_transition_blur_fade_time (2.0 s, pow(f, 0.7)). The frozen frame is copied on the GPU (glBlitFramebuffer) at full and quarter size.
  - The stats panel from TransitionStatsSurvivor.res ($X360):
    - black header and footer with their grey borders;
    - the clock, "We're safe... for now.", and "Loading: "<campaign>" - <next chapter>";
    - Loading and the spinner;
    - the highlight panel (TransitionStatsSurvivorHighlight.res): GENERAL DEFENSE / "Killed the most Infected" with its icon, the red-outlined panel, the splatters and four survivor rows, the best in gold.
  - The next chapter loads 0.5 + 8 s later (ChangeLevelNow, changelevel_pause_interval). Event.SafeRoom plays as before.
- The finale's escape (c1m4 and the others' outros):
  - point_viewcontrol_multiplayer Enable / Disable cut every view to the outro cameras, riding their SetParentAttachment with the camera's fov.
  - func_timescale Start / Stop / Reset slow the game as server.dll does (game/time_scale.h).
  - FinaleEscapeForceSurvivorPositions holds the survivors and takes them out of sight.
  - The view model and HUD are hidden while a camera has the view.
- The stats crawl (env_outtro_stats RollStatsCrawl; client.dll CStatsCrawl with scripts/stats_crawl.txt):
  - "The Survivors have escaped!" or "In Memory of:" and the dead;
  - the survivors "as Nick" / "as Himself", with "(Deceased)";
  - Gameplay Stats: mission time, difficulty, restarts, and every statblock in the file, with your rows in the file's local colour;
  - the "zombies were harmed" tagline.
  - It scrolls up over the fade to black, with the campaign's OuttroImage title. It is skippable after 8 s with CROSS ("Return to Lobby"), fades after its 5 s hold, then returns to the main menu.
- Campaign statistics (game/campaign_stats), kept by survivor across chapters:
  - kills by class, melee kills, accuracy and headshots;
  - damage to Tanks and Witches, damage taken;
  - items used (kits, pills, adrenaline, defibrillators, pipe bombs, molotovs, bile);
  - revives, heals of others, protects, friendly fire, incaps, deaths;
  - time and restarts.
- hudconv adds:
  - the panel's images (checkpointclock, tipgraphic, the scalable panel, the six splatters);
  - each campaign's OuttroImage (a ninth field in menu_missions.txt);
  - scripts/stats_crawl.txt;
  - the client scheme's 12-unit DefaultMedium. The crawl's other fonts are the same face and size as ones already converted.
- Tests: campaign_stats_test (the crawl from a stats_crawl.txt layout, ranks and formats, mission time, and the time scale blend).

## 0.61.0 — playing together: co-op in the game

- START THE GAME in a lobby starts the lobby's game on every Vita. Each player gets their lobby survivor; a survivor two players chose goes to the earlier slot, and the other player gets one left over [Ours].
- The host runs the game: the director, the scripts, the map's entities, the infected, and every survivor's health and life. A player on another Vita takes the place of their survivor's bot:
  - that body follows their movement and look (clamped to 1000 units/s plus 64 and swept through the world);
  - it still takes the infected's claws, pins, spit and charges as the bot would;
  - their hits, shoves, +use and pills, adrenaline and kits on themselves are done by the host.
- A client loads the same map from its own files:
  - its entities follow the host's: no outputs, timers or chapter ends of its own; the host's inputs, door, button and breakable changes are applied in order;
  - no director and no scripts;
  - the infected are shown as the host has them (position, sequence, cycle, rate, gesture; deaths go to a ragdoll here);
  - the other survivors are shown from the host's snapshots;
  - its own survivor's health and life are the host's, and it can't move while the host has it held (a pin, a Tank's throw).
- Chapters: the host's next map goes to everyone. The host waits (game time stopped) until every player has it loaded, or 60 s. A restart on the host (SELECT+CIRCLE, CIRCLE when dead, falling out of the map) restarts everyone's map. A client can't restart on its own.
- The campaign statistics come from the host every 2 s, so a client's saferoom panel and stats crawl show the team's numbers.
- The network (source/net/game_msgs): 12 new messages, all ours. Every decoder is strict (exact length, ranges, finite numbers, unit directions, printable names). Map entities are named by their index in the receiver's own map and inputs by name. Nothing is run as code or opened as a file outside this Vita's own lists. In a game, a link times out after 60 s (a map load blocks).
- Entities: a host records what it delivers; a client follows (ent::System set_record / set_follower / apply_net / use_entity).
- InfectedCrowd puppet mode; SurvivorBots Remote and Puppet control; Animator cycle setters.
- Menu background video: it never played on the Vita. The player's handle is an address above 0x80000000, and we took it for an error. Only 0 or an SCE error code (0x80xxxxxx) counts as a failure now.
- Tests: game_msgs_test (round trips, every cut-short and one-byte-long body refused, 20,000 random bodies).

## 0.62.0 — playing together: shared items, help, lines, the outro vote

- One item list for everyone. The host's round picks the items with a seed it sends with the map, so every Vita lays out the same weapons and items. Every change to the list afterwards goes to the clients in order: items put down, thrown, deployed boxes, run-time weapon spawns, taken, used up.
  - A client asks the host for a take. The host gives it, or doesn't if someone took it first, and puts the client's old item down in its place.
  - A client's drops, throws (molotov, pipe bomb, bile, carried props), upgrade boxes and shots at gas cans, propane, oxygen and fireworks go to the host, which does them as its own. An oxygen tank still whines first.
  - A thrown item still flies and bursts on every screen, but only the host's blast and fire touch the infected and the map.
- A client's heal of a teammate, revive and defibrillator go to the host, as do its damage to doors and breakables and its pours (OnUseStarted, OnUseFinished, OnUseCancelled, OnTeamScored).
- Entities the host's scripts make at run time are sent whole (class and keys) and made at the same index on each client.
- Everyone hears everyone's gunfire: each survivor's shots are counted in the snapshots, with up to 3 sounds per snapshot.
- A client's hits count for its survivor on the host: the kills, the kill feed line and the statistics. The host's kill feed lines go to every Vita.
- Survivors' lines: the host's survivors' lines play on every Vita at the speaker. A client's bots don't speak for themselves.
- The pause menu no longer stops the game when playing together (as online in the game).
- Smoothing: the others' survivors carry on with their velocity for up to 0.1 s after a snapshot, then ease to it. The infected ease to the host's place and turn the shorter way. A jump of more than 96 units is taken at once [Ours].
- The outro: with more players, CROSS is a vote ("Vote to Skip", #L4D_vote_skip_outtro). [Bin] server.dll's COuttroStats counts the players and the skips and ends the outro when the skips reach the players. The host counts and tells everyone. The end of the campaign ends the game together.
- Network: 11 new messages, all strict and fuzzed, protocol 4. A client's request names an item or an entity by index, and the host checks the request is near the survivor (256 units; a shot 4096). Outputs a client may ask for come from a fixed list. Entity keys with quotes are refused. Sound names can't contain "..".
- Tests: game_msgs_test (the new messages and 20,000 more random bodies) and entities_test (a host's records bring a follower to the same state; a run-time spawn lands at the same index; a follower's outputs wait for the host).

## 0.62.1 — playing together: fixes from the first two-Vita test

- Every snapshot gets through. A flush sent one packet (1,200 bytes), and anything left over was thrown away. A frame's infected snapshot (~965 bytes) and survivors snapshot (~370) don't fit in one packet together, so the survivors' snapshot was lost every time, and queued map events and item changes pushed out the infected's. A flush now writes as many packets as it takes (at most 16), on both ends.
- The client's survivor starts where the host has it. Both Vitas placed it on their own before: the client at the map's start, the host's copy at a survivor start spot. When the two are more than 256 units apart, the host's place counts.
- On the host, a remote player's survivor goes where the client says whenever its hull fits there. A straight hull sweep stopped at every stair step and ledge, so the host's copy fell behind.
- A client uses the host's game mode for every map the host sends.
- A traffic line every 5 s in the log: messages by type, the round trip, the reliable queue. A client also logs whether it is loaded and placed, the infected shown, and inputs not applied.
- Tests: net_test a_flush_sends_every_snapshot_of_the_frame.

## 0.62.2 — playing together: in step from the first frame

- From the host's log of the first two-Vita test (0.61.0): the host spent 32 s loading c1m1 without pumping the network. A client that finished loading first ran its own game the whole time, so its clock and its survivor were ahead of the host's from the start.
  - A client now waits after loading until the host's first snapshot. The host sends none while it waits for its players.
- A client used to drop the host's reliable messages that came while it was loading: the map's inputs, the infected's looks and item changes. An infected whose look was lost never showed. They now wait, in order (at most 2,048), and are applied once the map is loaded. A new map clears them.
- The log line "the host's game is on; this Vita starts too" marks the start on a client.
- From the client's log: the host's moves of func_movelinear (c1m1 entity 53) were refused on the client, which took that move only for doors. Both now move.

## 0.62.3 — playing together: the client draws the world

- From both Vitas' logs (0.62.2): the client was in step (the infected's snapshots came 15 a second, 20 infected known), but it drew nothing. The frame's whole character step (the bots, the events, the shots, and drawing the infected, survivors, animated props and items) sat inside a block that ran only on the host. The client's log had no "draw chars" section and "pickups: 0 drawn of 0".
  - The block now runs on a client too. Only the host's parts are skipped: the director, the spawns, the infected's own step (a client poses them where the host has them), the mission-lost check and the infected's claw hits.
- The traffic lines used %zu, which the Vita's printf doesn't know, so every number after it was wrong. They use %u now, and the client's line also says "in step" and how many messages are held.

## 0.62.4 — playing together: the director watches every survivor

- From the logs and the test (0.62.3): the network was in step (no messages held or lost, 20 infected on both Vitas), but two things were not the game's.
- Shots: a survivor played on another Vita now plays its gun's firing gesture (ACT_PRIMARYATTACK_<gun>, the bots' own) each time its shot counter goes up. This shows the client's survivor on the host and the host's survivor on the client.
- The director measured everything from the host's own survivor. Player 2 couldn't affect the spawns: a Smoker could appear right in front of player 2, out of the host's sight. Now the whole survivor team counts, as in the game (the bots too, as the game's bots are survivors):
  - [Bin] Intensity is each survivor's own (CTerrorPlayer's m_flIntensity; the bots have one too: sb_force_max_intensity). The director goes by the highest ("tempo: PEAK_FADE (%3.2f max intensity)"). A peak relaxes, and relax allows wanderers, only when all survivors are below the threshold, as the cvars' help says ("All survivors must be below this intensity...").
    - Damage, going down, nearby kills and threats count for each survivor. Combat (IsAnySurvivorInCombat) is any survivor's.
  - [Bin] The flow is the furthest survivor's (GetFurthestSurvivorFlow), and the speed is the lead survivor's ("the rate at which the lead survivor is moving along the flow").
  - Specials: tried from around each survivor in turn. A spot must be no nearer than z_spawn_safety_range to any survivor, within the spawn range of one, and out of every survivor's sight.
  - Mobs: [Est] each survivor's own nearby areas (the union), none within the safety range of any survivor; they already kept out of every survivor's sight.
  - Wanderers: the nearest areas to any survivor, out of every survivor's sight.
  - Recruiting wanderers for a mob: the nearest to any survivor.
  - [Bin] z_discard_range ("Discard Zombies farther away than this") is from every survivor: infected near player 2 are no longer removed for being far from the host.
  - Leaving the start area: any player's survivor (this Vita's or another's; [Est] the bots never lead the way out).
  - The director keeps spawning while any player's survivor is standing, not only while the host's is.
- Tests: director_test each_survivor_has_an_intensity_and_the_highest_counts; mob_areas_test mob_areas_come_from_every_survivor_and_keep_clear_of_each.

## 0.62.5 — playing together: smooth movement

- The others' survivors and the infected are now shown the way Source shows other players ([SDK, from memory] cl_interp): a moment in the past, between two snapshots already in hand, instead of easing toward the newest one (net/interp.h, our own code).
  - Snapshots and commands carry the sender's clock (protocol 5). Each Vita follows the other's clock from the packets that arrive soonest, so a late packet counts as late, not as the clock moving.
  - The delay behind is one send interval, plus twice the usual lateness, plus 8 ms ([Ours]), between 40 and 200 ms. The time shown runs on with the frames and is eased by at most 10%, so it never jumps or goes back.
  - On a client, the host's survivors (its own and the bots) are placed between the two snapshots around the time shown, and turn the shorter way. Past the newest they carry on with their velocity for 0.1 s at most.
  - On a client, the infected's snapshots are kept (a third of a second). Each one is applied when its time comes (who is there, their animation, death), and the infected glide between it and the next. An infected's animation cycle is only corrected when it has drifted more than 0.05 from the host's: setting it every snapshot made limbs step back and forth.
  - On the host, a player's survivor is shown between two of that player's commands on that player's clock. Before, it jumped to each new command.
- [SDK, from memory] 30 snapshots and 30 commands a second, as Source's cl_updaterate and cl_cmdrate defaults (snapshots were 20). Both now keep a steady beat: the next one is due a fixed step after the last, not after the frame that sent it. At 30-40 frames a second that had sent only about one frame in two, unevenly.
- Tests: interp_test.
  - Over a 15-75 ms link with 3% lost: frame steps within 8.4 ms of walking, 139 ms behind on average, 1 late snapshot in 2,700 frames.
  - Over an 8-20 ms link (as the two Vitas' logs): within 1.3 ms, 84 ms behind, none late.
  - game_msgs_test also round-trips the new clock stamps.

## 0.62.6 — steadier frames; the other player drawn once, not twice

From the 0.62.5 two-Vita logs (the second Vita hosting).
- **The log's writer thread never started.** It asked for the default priority plus 40. [SDK, from memory] user threads run from 64 (highest) to 191 (lowest), and [Obs] the thread report shows the default as 160, so plus 40 is 200: refused. With no writer, every log line was written to the memory card on the spot, 4-6 ms each on both Vitas (the lines were almost never under 4 ms apart). That stalled the game for 80-130 ms at every 5-second report, and cost each line logged in play (a spawn, a bot's state, a pickup).
  - Now: the default plus 20, then plus 10, then the default, on cores 1 and 2. The log's first lines say which priority started, and whether plus 40 was refused (a thread is made at that priority to see, then deleted unstarted).
  - The log io line now includes the game thread's own cost of a log call (average and worst). The thread report lists the writer.
  - The ring copies in at most two pieces instead of a byte at a time, so the lock is held as briefly as possible.
- **Sound off the game thread's core** ([Ours]). The mixer (above the game thread's priority) and the loader (equal to it) could run on any core. The thread report found them on core 0 at times, where the mixer took the game thread's time outright and the loader shared it. Both now run on cores 1 and 2. The game thread already had core 0 pinned to itself.
- **More frame steps timed**, to place the host's remaining spikes (35-40 ms in "player" every 2 s or so, and 20 ms in "pre-ents"): menus, net (the multiplayer's messages), instructor, weapon. They appear in the cpu sections and hitch lines.
- **The other player's survivor seen twice (host).** Since 0.62.5 the host showed a client's body at a point between two of the client's places, and checked that point against the world every frame. On stairs, slopes and corners the point between two good places can cut a step's edge or a wall. The check then failed and the body was swept from where it was instead, so it stalled one frame and jumped the next, at two heights: a doubled body.
  - Now each of the client's places is checked once, as it comes, from the last one checked, with the same rules: no faster than 1000 units/s plus 64; where the hull fits, there; else as far as a sweep goes (net/interp.h check_place). The body is then placed exactly between two checked places. Carried on past the newest, it is swept from that place, so it never goes through the world.
  - interp_test climbs a client up stairs (8 high, 12 deep) shown on the host at an uneven 25-40 frames a second. The 0.62.5 way gives 29 of 279 frames uneven, the new way 0.
- **The other player's survivor, counted (both Vitas):** every 5 s the log has a line on how the others' survivors moved on screen. It counts frames with an uneven step (more than 4 units off what its velocity gives), steps back against its own motion, and changes of its animation's activity. The client shows the host's survivor without such a check, so if a doubled body shows there too, this line says whether it is the body's place or its animation.
- **Clocks:** the 0.62.5 logs read the second Vita at stock clocks (333/222/111/111) for a whole session, against 500/222/222/166 on the first. The host does every AI's thinking at that CPU clock, and with a big smoke effect in view (about 1,000 particles drawn) its GPU took 45-87 ms a frame (7 fps for 10 seconds), where the first Vita's took 17 ms. In the next session the overclock was on a few minutes in, and the host held 50-60 fps in c1m4_atrium.

## 0.62.7 — playing together: the other player's survivor measured

From the 0.62.6 two-Vita logs.
- The log writer starts (first line: priority 0x10000114; the default plus 40 refused with 0x80028023, illegal priority, as 0.62.6 expected).
- The host no longer sees the client's survivor doubled. The client still sees the host's survivor doubled. In the client's counters, the host's survivor and its bots had 0 steps back across thousands of frames, so their places across the ground don't jump back and forth. But 0.62.6's uneven-step test couldn't see a stall at 60 frames a second: a whole frame's walk there is under its 4-unit threshold. The activity changes were up to 26 in 5 seconds, which is high for walking.
- The 5-second line on the others' survivors now counts, at any frame rate:
  - uneven steps: moving, with the step across the ground under half or over 1.5 times what its velocity gives;
  - up-then-down flips (over 0.25 units) and one-way-then-the-other turns (over 0.5 degrees), with the worst of each;
  - the main sequence's cycle stepping back with no new sequence;
  - shot gestures started.
- A second line names the last six activity changes: whose, when, and from which to which.

## 0.62.8 — mounted guns, car alarms, doors that splinter, pickups and ladders like the game

Not run on hardware yet. Protocol 6: both Vitas need this version.

Playing together
- A melee weapon is held with its own script's third-person activities (it was drawn with the pistol's). Weapons have wire names, so each Vita shows the right one.
- Healing yourself, pouring gas and delivering the cola show your survivor in third person, and the others see it. Healing a friend and reviving play on the others' Vitas too.
- The players' PSN names show over their survivors and on the HUD.
- A survivor someone chose in the lobby is locked for the others.
- The other player's laser sight, launcher grenades and mounted guns are shown.

Weapons and items
- Picking up a weapon only switches to it when its script's weight says so. A gun you already have with full ammo is left where it is. The start weapons don't run out. Random spawns pick among what the map allows. Items settle onto what is under them.
- Laser sight: the box, the beam and its dot, and 0.4 of the spread.
- Grenade launcher: [Bin] a grenade at 0.4 gravity that bursts on touch, 400 damage falling to 180 units out.
- Mounted guns ([Bin] CPropMountedGun, CPropMinigun; game/mounted_gun.h). The 50-calibre: 8 shots a second, 50 damage, too hot after 15 s, cold after 60 s. The minigun: spins up for a second, then 25 shots a second at 32 damage, 7 degrees of spread, hot after 20 s, cold after 3 s. Use takes one and lets go; moving or shoving lets go too after half a second. OnFireStart and OnFireStop fire (c5m5's finale needs them).

Maps
- Alarm cars ([Bin] CCarProp): a shot within 350 units chirps them, a hit on the car or its glass or standing on it sets the alarm off, once, for 15 s, with the director's panic.
- Doors break the way the game's do ([Bin] CPropDoorRotatingBreakable). With n damaged models ([Data] door_options' "damageN"), the next one shows each time the health falls by 1/(n+1). Its pieces come off, and you can see and shoot through its holes. A blast of 40 or more breaks a door at once. Spawnflag 524288 and SetUnbreakable make one unbreakable, and SetBreakable undoes that.
- Doors have their sounds ([SDK] CalcDoorSounds, [Data] door_options): the lock, moving, opened, closed, and the pounding.
- A melee swing finds an open door where it has turned to, not where it was shut.
- Windows and doorways: func_areaportalwindow fades ([SDK]), so doorways aren't black and windows aren't white.
- Props that start without collision no longer block the way (c1m3's invisible walls). Nav blockers work.
- logic_compare, logic_branch, logic_branch_listener, math_remap, damage filters, func_breakable health.
- Ladders like the game's: climbed at 100 units a second, solid, and the survivor bots use them.
- The bots go all the way into elevators and saferooms.
- The saferoom's end screen: blurred, all the highlights, up through the load; the other player gets the statistics.
- Sounds for the Witch, the Tank and the rest that were missing, and the boss music: a second bank, sound/sounds2.vsnd.

Particles: ropes, paths, noise, and remaps by distance (the laser and the launcher use them).

Converters: needed for all of the above.
- mapconv: damaged doors and their sounds, alarm cars, mounted guns, windows, nav blockers. c5m2_park's .vmap is 3% bigger.
- chrconv: `--survivors` (melee and mounted gun poses), `--dir props --map` (the guns), `--weapons world` (laser box, grenade).
- pcfconv (laser, launcher, 50-calibre and minigun effects), hudconv (melee lists).

Tests: 41 of 41 suites pass on the host. New ones: the guns' rates, heat and arc; a car's alarm; a real door of c5m2_park taken through its 7 damaged models (holes open in it) to breaking on the 17th blow of 60.
- Windows converter: rebuilt with all of this. Its steps count as not done for this version, so it redoes them without the "Convert finished steps again" tick. Before, a map whose .vmap was newer than 2026-12-09 was skipped whatever had changed.

## 0.62.9 — bots leave the saferoom, infected keep up, shots go through walls, props lie down

Not run on hardware yet. Protocol 7: both Vitas need this version.

Survivors and infected
- The bots leave the opening saferoom. The files mark both saferooms the same way, so 0.62.8's "stay inside the end saferoom" rule also held them in the first. The opening room is now told apart (NavMesh::mark_start_room).
- Infected catch a running survivor. They run at the game's speeds (250 against 210), but lost ground by turning before moving, aiming at where you were, and giving up after 3 s. They now head for where you will be ([SDK] DirectChasePath), also for the other players. In the test: the first hit on a survivor running with a 250-unit start comes after 4.9 s; before, none in 30 s.
- Tank and Witch: a head hit did 4 times the damage on every special, the Tank and the Witch included [Ours, wrong]. [Bin] the Witch takes the plain damage in the head, a Tank takes the same everywhere; the other specials take 4 times in the head (1.25 with a shotgun), 1.25 in the stomach, 0.75 in the legs.

Shooting
- Bullets go through walls, doors and props ([Bin]; game/penetration.h): as many layers as the weapon's script says, through what is thinner than its power times the material's factor. The bots' shots too. A Tank stops a bullet.

Dead Center 2
- The tanker: the rocket starts at the gun store's window, and the fireball, fire and smoke show. They come from its models' animation events, which were not played, and whose effects pcfconv did not convert.
- The shockwave follows the tanker's parts (SetParent on a particle system and its control points), not the ground.
- The store's slot: lit from its "lightingorigin" (its own origin is in the wall). trigger_active_weapon_detect takes the cola from whoever carries it in.
- Any survivor sets off a trigger, not only the host.

Loading screen
- The other players' names show with their survivor ("<name> as Ellis").

Maps
- Physics props fall, tip over and lie down in the converter (settle.h); before, they were only dropped, still tilted. No Mercy 1's cinder blocks come down 11 to 42 units and lie flat.
- Props with SF_PHYSPROP_DEBRIS never block anyone ([SDK] COLLISION_GROUP_DEBRIS): 180 in No Mercy 1. Props asleep, or held by a damage or force threshold, stay put.
- Nav meshes: every area and connection of all 60 maps was compared with the game's file: no difference. Added what was missing: the files' own ladders, and the lifts ([SDK] CNavArea::ConnectElevators). The way from the start now reaches the end saferoom on every campaign map that has one.

Converters to run again: mapconv (every map) and pcfconv.

Tests: 41 of 41 suites pass on the host. New: a running survivor is caught, damage by hit group, shots through walls by material and thickness, props lying down.

## 0.63.0 — the game's hints, survivors take turns to talk, faces move with the lines

Not run on hardware yet. Protocol 8: both Vitas need this version.

Hints ([Data] scripts/instructor_lessons.txt, [SDK] C_GameInstructor; game/instructor.*, game/locator.*)
- The game's own lessons, with their priorities, limits and counts, opened and closed by the game's events. They are drawn over what they point at, or at the edge of the screen with an arrow. How often each has been shown is kept between runs.

Dialogue ([SDK] CAI_Expresser and the response system, [Bin] server.dll; game/expresser.*, app/talk_feed.*)
- A survivor says one line at a time. Less important lines are refused while they talk; a more important one cuts the old line off, sound included. Replies wait for the line they answer, and the best-matching survivor answers, not everyone.
- The lines come from the game's events with the facts its rules ask for: special infected seen, "also" seen, killed and grabbing; pain by how bad the blow was; downs and deaths; healing, reviving, giving; pickups, throws, car alarms; leaving and nearing a saferoom; the finale; remarks on places (info_remarkable) and idle talk every 8 to 12 s, one survivor at a time.
- Scenes play each of their sounds at its own time and from its own speaker. A voice follows its speaker.
- Multiplayer: the host picks every survivor's lines; both Vitas hear the same.

Faces ([SDK] C_BaseFlex; game/face.*, shared/vface_format.h)
- Survivors' mouths move with the words (the phonemes stored in each voice file), their faces take each scene's expressions, and they blink every 1.5 to 4 s ([Bin]). The models' own flex controllers, rules and vertex moves.
- The scenes' head and hand gestures play over the body animation.
- Moved on the bots' job workers; only the face's vertices are sent again, and only while it moves.

Converters: sndconv writes scenes/lines.txt and scenes/faces.vfsc (`--talk-only` makes just these), chrconv writes faces/<survivor>.vface and keeps the gestures the scenes use. Without the new files survivors speak with still faces.

Tests: 43 of 43 suites pass on the host. New: the hints on the real lessons, turn taking, and Coach's face on one of his real lines.

## 0.63.1 — crash when the first hint appears

- The game crashed at the first hint after the intro (three dumps from a Vita, all the same). The hint panel keeps the frame's view to place new hints on the next update, and that view pointed at a matrix on the stack of the drawing code. It now has its own copy.

## 0.63.2 — cola and gas cans can be delivered, the flashlight lights characters

- Delivering the cola (c1m2) and pouring gas (c1m4) no longer start over. Since 0.62.8 both show your survivor from behind, and the range to the target was measured from that camera, 150 units back: too far, so it cancelled, went back to first person and began again. The frame now starts from the survivor's eye, so uses, pickups and hints are right there too. In Vita3K, c1m2's cola: 48 restarts before, delivered at the first try now. Gas uses the same code; not tried on c1m4.
- The flashlight lights survivors and infected. Its shader for them had never compiled on the Vita ("ambiguous call to 'lerp'"; the log had no message). Seen in Vita3K; its cost on hardware is not measured.
- The others see you revive again (broken in 0.63.0).

## 0.63.3 — towards 60 fps: sight lines, dialogue, prop culling, entities and posing cost less

None of this is measured on a Vita yet. The numbers are from the PC (host tests and benchmarks on the converted maps) and from Vita3K, which shows that it runs but not how fast. The log now has what is needed to measure it on hardware.

- **Line traces** (sight lines: pickup glows, hint "look at" and "use" checks, occlusion, bots, infected, bullets) visit only the grid cells the line passes through, not every cell of the box around it. They come out the same: 3.72 million traces on all 62 maps, bit for bit. On the PC a long trace is 4.5 times faster (13.7 to 3.1 µs) and a mid-length one twice as fast. Box traces (movement) are unchanged.
- **Dialogue rules.** Choosing a line looked at all 8,922 rules for every question (up to four survivors per turn). Rules are now filed by their concept, so a question only looks at those that can match. The same lines are chosen (20,000 questions compared). About 35 times faster on the PC (270 to 7.7 µs).
- **Prop culling.** Before the full per-prop test, a quick NEON test drops props wholly outside the view, four at a time; props that move or break always go to the full test. A host test of 320,000 boxes dropped none that the full test keeps. In game the first 12 checks (one every 30 frames) compare it with the full test, and a single difference turns it off for the map. The log says which.
- **Entities.** Each tick, every entity's position and every brush model's and prop's state was worked out again: 1,894 entities on c1m1_hotel, about 860 KB walked three times. Now, as the engine does it (it marks a moved entity "dirty"), only entities that changed are redone: moved, given an input, killed, damaged, glowing, spawned, or children of those. On the PC the entity update on c1m1_hotel goes from 51 to 9 µs, and the other maps the same way. Breaking a prop or a door, which redid every entity at once, now redoes only that one. Checks:
  - A host test runs two copies of each map, one doing every entity each tick (as before), under random inputs, damage, kills and a moving player. It compared every value every tick: c5m2_park for 3,000 ticks and all 62 converted maps for 1,500 ticks each, the same bits throughout.
  - In game, 32 entities a tick are checked against the full sums. One that changed without being marked turns this off for the map and logs the entity.
  - The logic_timers are also kept in their own list instead of being looked for among all the entities.
- **Posing.** Blending bone rotations and positions, and the bone matrix products, use NEON: one bone (or one column) per lane, the same sums in the same order. Square roots and divisions stay scalar. At start-up the log reports that the NEON and scalar results match bit for bit; if they don't, the scalar code is used. The Vita runs with flush-to-zero, which the check covers. At the first map, 32 running commons are posed both ways: the log gives both times and checks every skinning matrix is the same. In Vita3K all matched.
- **Fixed:** an areaportal window's tables from one map could be used on the next if both had the same number of brush models (since 0.62.8).
- **Log:**
  - "frames:" adds the median, p95, p99 and worst frame time over the 5 seconds between reports (the perf line covers only the last half second), and how many frames took over 16.7 ms and 33.3 ms.
  - New timers in "cpu sections": the hint system (events, watch, use, look, lessons), the map's particles and sounds, and the parts of the entity update. They continue on "cpu sections (more):" lines when they don't fit on one.
  - "anim:" lines report the NEON check and the posing comparison.

## 0.63.4 — survivors keep their textures on the second map, the menu video's memory, cheaper ragdolls and prop culling

Not run on a Vita yet. The checks below are host tests and PC benchmarks.

- **White survivors on c1m2 (fixed).** Since 0.61.0 the menu's background video player kept about 15 MB of the Vita's contiguous ("phycont") memory after it closed: it took 19,185 KB at the first map and gave back 3,825 KB. Every older log has 26,623 KB of it free at the first map. On the second map, video memory and main memory were both full, and textures were only ever put in those two, so the survivors' textures failed while 11 MB of contiguous memory sat unused. Three changes:
  - Textures now go to video memory, then main memory, then contiguous memory, then the system dialog memory. If all are full, the game waits for the GPU to finish, frees what vitaGL has queued for freeing, and tries once more. The log line for each texture says where it went, or "FAILED".
  - vitaGL's contiguous-memory pool is made when the first map loads (the log says "vitagl: phycont pool of N KB made for the game"), after the menu video has closed, instead of at start-up.
  - Two start-up benchmarks' buffers (589 KB) now come from the heap and are freed after use, instead of being static. Static memory comes straight out of vitaGL's main pool.
- **Menu video.** The player was given memory from vitaGL's contiguous pool. It took that memory but never showed a frame. It now gets its own 1 MB-aligned contiguous blocks, mapped for the GPU, as vitaGL's own video sample does. Every block is freed when the player closes. The log reports the player's events, when it starts and stops, the first frame's size and time, "no frame 5 s after it opened" if none comes, and any blocks it kept. The video can play only before the first map (KNOWN_ISSUES). Vita3K's video player is emulated at a high level, so it can't confirm this; it needs hardware.
- **Ragdolls.** A ragdoll's maths was spread across small functions that passed every number through memory: about 4,000 quaternion rotations and 2,300 products per ragdoll per frame. These functions are now always inlined. It is the same arithmetic in the same order, and neither the Vita (VFPv3) nor the host build fuses multiplies and adds, so nothing rounds differently. A PC benchmark drops a dead common's ragdoll at 24 places on c1m1_hotel and runs each until it sleeps (2,951 frames). A fingerprint of every body's position, rotation, velocities and contacts after every frame is the same before and after. It runs 11% faster on the PC (0.148 to 0.132 ms a ragdoll frame); the Vita's gain is not measured. The 0.63.3 log puts an awake ragdoll at about 5 ms a frame on the Vita: 10 awake made the horde's slowest frame 46.6 ms of work. In the benchmark, joints are 67% of a ragdoll's time, collision traces 16% and contacts 15%.
- **Prop culling.** c1m1 has 3,381 prop instances. 1,633 of them belong to entities or are break pieces (1,217 of those are hidden pieces), and all 1,633 went through the full test every frame. The entities now keep two bits for each prop instance, shown and moved, updated wherever a prop's state changes. A hidden one is no longer looked at. One that hasn't moved stands where it spawned, so the quick NEON test now applies to it as it does to a static prop. Moved ones still take the full test. The glow pass used to look at all 3,381 states every frame to find out whether anything glows; the entities now count the glowing props, so it doesn't look when there are none. Checks:
  - Host tests compare the bits with the states after a window breaks, while its pieces fall and after they fade, at every blow to a door, and every tick of the random-input test (c5m2_park for 3,000 ticks, and all 63 converted maps for 1,500 ticks each). No difference.
  - In game, the bits are compared with every state on a map's first frame and every 300th frame after. A difference stops their use for that map and is logged.
  - The quick test's own check (its first 12 frames) now accepts a dropped prop if the full loop would drop it too: hidden, or outside the view where it stands.
- **GPU breakdown (SELECT+R).** New variants: no flashlight (the world's extra pass and the characters' flashlight term), no survivors, no particles, and the 3D scene plus the view model, or plus the HUD. The other variants leave out the view model and HUD, so "full" is the 3D scene alone. A new log line gives each one's cost. In 0.63.3 the flashlight's extra pass redrew 200 to 350 of the world's draws every frame. Its GPU cost is not known yet.
- **Log:** the world-parts line now gives how many prop instances took the full test each frame. Before, it gave the map's total every time.


## 0.63.5 — ragdolls drop as in the game, walking stays on the ground

Not run on a Vita yet. The numbers are from PC benchmarks on the converted maps and from host tests.

- **Ragdolls no longer fly.** A dead common's ragdoll was thrown up and across. A benchmark drops one at 24 places on each of 8 maps: in its first second the pelvis rose by up to 179 units (10 to 18 on average per map), and bodies reached 1,500 units/s. Four causes:
  - The start motion was the bones' over the last frame. [SDK] C_BaseAnimating::BecomeRagdollOnClient takes it over the last 0.1 s, the entity's own movement included. That is used now: the animation 0.1 s back, where the infected stood and faced then (each infected keeps where it was over its last 8 frames).
  - The death clips end outside the ragdoll's joint limits (a knee bent 134 degrees against a 120 limit, a foot 72 degrees out). The solver put that right within one substep, and the move became speed: a 70 degree error is about 300 rad/s. The first step now moves the bodies into their limits and out of the world without giving them speed [Ours: 32 passes]. A hull point found over half a unit inside the world at the start of a frame is taken out the same way [Ours: 4 passes].
  - At a step's edge, a hull point standing over the tread was pushed off the riser: its contact surface was looked for along the line from its body's centre. Each point now looks along its own motion this frame, from 1 unit inside it [Ours].
  - A hull point pushed out of the world kept the speed of the push. The method's velocity pass now takes it away (Müller et al. 2020, sec. 3.6, with no bounce).
- **Ragdolls settle** as [SDK] CRagdoll::CheckSettleStationaryRagdoll does: when the root body moves no more than RAGDOLL_SLEEP_TOLERANCE (1 unit) on any axis per update for [Bin] ragdoll_sleepaftertime (5 s), it sleeps.
- The joint limits are measured from the bind pose, as [SDK] RagdollAddConstraint does. The commons' "ragdoll" sequence, used before, is the same pose (0.04 degrees apart at most).
- Benchmark, 24 places on each of c1m1, c2m1, c3m1, c4m2, c5m1, c8m1, c10m1 and c11m1, before and after:
  - worst pelvis rise per map: 40 to 179 units before, 5 to 15 after; average 9.6 to 17.9 before, 0.8 to 1.8 after;
  - worst body speed: 771 to 1,523 units/s before, 300 to 428 after;
  - frames awake: 7 to 31% fewer;
  - cost: an awake ragdoll frame costs 8 to 15% more on the PC (c1m1: 0.131 to 0.141 ms), and with fewer frames awake a ragdoll's whole life costs 7 to 23% less. Not measured on the Vita.
- **Walking stays on the ground.** Walking downhill or down stairs dropped more in a frame than the 2 units the ground check pulled the player down, so the player left the ground, fell and landed again every few frames, and the view jumped. The ground walk now follows the SDK ([SDK] CGameMovement::WalkMove, StepMove, StayOnGround):
  - the straight move when nothing is in the way, the step only when blocked (a tie keeps the step);
  - after either, the feet put on ground found up to 18 units below (from 2 units above);
  - the ground check (CategorizePosition) no longer moves the player. It also tries the hull's four quarter boxes (TryTouchGroundInQuadrants), and standing on ground means no vertical speed (SetGroundEntity).
  A walking benchmark makes 96 walks of 3 s on each of 6 maps. Short hops while walking freely went from 3 to 33 per map to 1 to 12; on c1m2, c5m1 and c8m1 from 19, 14 and 8 to 1 each. The hops left are where the player walks into or along a slope too steep to stand on, which the SDK's code does too (KNOWN_ISSUES).
- **The view eases over steps.** [SDK] SmoothViewOnStairs (smoothstairs 1): standing on the world with the eye height unchanged, the eye follows a change of the feet's height at 150 units a second, never more than 18 units behind.
- Tests: 43 of 43 suites pass on the host. The ragdoll test now starts it with the 0.1 s motion and checks that it drops: the pelvis rises 4.0 units at most, and no body is faster than 300 units/s after the first frame.

## 0.64.0 — the flashlight in the surfaces' own pass

- The world's flashlight was a second, added pass over every lit surface in its frustum (13.5-15.8 ms of GPU time on PS Vita 1000 in the 0.63.4 GPU breakdown). Lightmapped, two-layer blend, reflecting and vertex-lit surfaces (world draws and props) now add the same term in their own pass (`kFlLit`, `kFlLitBlend`, `kFlLitEnv`, `kFlVcol`); anything else (alpha-tested, unlit, faded, tinted, Black) still takes the added pass. Same numbers as the added pass; the cookie becomes a projected read. A channel can differ by 1 of 255 (no 8-bit rounding before the add). Four more programs to link at start-up.
- GPU breakdown (SELECT+R): new row "flashlight as two passes" and a line with the saving. SELECT+TRIANGLE with the flashlight on: before/after capture (two passes, same pass, two passes again) to ux0:data/l4d2vita/captures/flashlight_*.ppm, with the differences logged.
- Not run on hardware yet: the shaders compile only on the Vita (a failed one falls back to the added pass and says so in the log).

## 0.64.1 — characters lit by the flashlight in their own pass, character shaders linked once

Not run on a Vita yet.

- **Characters lit by the flashlight in their own pass.** Since 0.51.2 every character in the flashlight's frustum was drawn a second time, added on top (in the 0.63.4 GPU breakdown about 0.29 ms of GPU time per lit infected). Each character program (plain, tinted infected, and the two that cut wounds) now has a twin that adds the flashlight's light to the model's own light in the same draw, as the world's surfaces do since 0.64.0. The flashlight terms are unchanged: the cookie, N·L, the 0/100/0 attenuation, the fade from 0.6 × far, the ×2 scale, fogged to black. The added pass stays for the comparisons: the GPU breakdown's "flashlight as two passes" row and the SELECT+TRIANGLE capture now switch both the world and the characters. If a twin fails to compile, the added pass is used and the log says so. The perf report adds a line with how many character draws were lit this way.
- **Character shaders are linked once.** Each of the six character renderers (infected, survivor bots, item pickups, animated props, the first-person arms, …) linked its own copy of the same five programs. On the PS Vita 1000 that took about 3.4 s each: 17.6 s at launch in the 0.64.0 log, and 3.4 s more while the first map loaded. They are now linked once and shared, and programs that use the same vertex shader share its compile.
- **The flashlight on two-layer blends** (WorldVertexTransition): its albedo is now both layers blended by the vertex's blend weight, as the surface's own pass blends them ([SDK] flashlight_ps2x.fxc WORLDVERTEXTRANSITION; it was the first layer only). This applies to both the same pass and the added pass.
- **Prop culling without compare stalls.** The 0.64.0 log has the props' cull at 2.2-3.5 ms of CPU every frame on c1m1 (3,381 instances), even in calm areas. The disassembly shows why: the quick NEON look compared each plane's three coefficients again for every block of four boxes, and GCC 15 (without fast-math) turned the NEON "below zero" compare into four VFP compares. Each of those moves its flags to the ARM side, and on the Cortex-A9 that waits until all NEON work in flight is done: about 42 such waits a block, 846 blocks a frame. Now the planes' signs are worked out once a frame, "below zero" is tested on the bits in NEON (the same answer for every number), and a word of 32 boxes reaches the ARM side once. The exact test that follows (props and world chunks) picks the box corner from the same signs: the same sums, one compare a plane instead of four. The quick look's answers are unchanged, and the game still checks them against the exact test on a map's first frames. Host tests cover both forms.
- **Bone blending without compare stalls.** The NEON blend of bone rotations (0.63.3) had the same compare, plus a zero test per lane before each square root: 8 waits per 4 bones. Both are now bit tests in NEON. The results are bit-identical to the scalar code (the start-up check that compares them runs on hardware and logs the result).
- **The previous launch's log is kept** as `ux0:data/l4d2vita/log_prev.txt`, so starting the game again no longer loses the last run's log.
- **No flashlight on UnlitGeneric surfaces.** [SDK] vertexlitgeneric_dx9_helper.cpp: bReceiveFlashlight = bVertexLitGeneric, so the PC never lights an UnlitGeneric material with the flashlight. mapconv marks those materials now (MAT_UNLIT); maps need converting again to have the mark.
- KNOWN_ISSUES.md: removed entries the code has since fixed (bevel planes, texture upload, alpha-test and translucent paths, teammate panels, survivor dialogue, glass and hitbox reconversion notes, ladders and crouching, region-cut maps, player clips off by default, animated props in bind pose, the director). Entries that were only partly fixed (music, gun sounds and decals, fog and exposure per map, map scripting) now say what is still missing.
- Not run on a Vita yet: none of 0.64.1 has been measured on hardware. Tests: 43 of 43 suites pass on the host (the NEON forms build for the Vita only; the host runs the plain-float forms).

## 0.65.0 — ledges, doors and windows that break, how the bots think, the sound mix, footsteps, water and fog

Not run on a Vita yet. Checked with the 44 host test suites and in Vita3K; "Checks" at the end says what was seen where.

**To use it:** put the same build on every Vita that plays together (the multiplayer protocol is 9 now), and convert again: open the new converter, keep the same output folder and maps, and press Convert. It redoes every map, the survivors and the footstep sounds, and skips the rest (about 15 minutes for all 62 maps).

### Falling and ledges (docs/SPEC_ledges.md)

- **Survivors catch the edge** ([Bin]). The player, the bots and the other players hang from a ledge when the fall would cost 95 health or more (a drop of about 320 units). The exceptions are the game's: the last survivor on their feet, jump held, thrown too far from the wall or too fast, a Charger's grip, and the places where a map switches it off. Before, everyone fell.
- **Hanging:** 300 health of its own that drains 3 a second (12 when nobody is left standing), calls for help, the grip weakening at two thirds and one third, and a fall at 0. A floor close below lets a survivor step down.
- **Being pulled up** takes 5 seconds, half with adrenaline, by the player, a bot or another player. The health from before comes back less the share lost, it does not count as having been down, and for 2 seconds nothing but a fall hurts.
- **Fall damage is the game's:** ((speed − 560) / 160)² × 100. 200 or more kills outright.
- With it come the game's clips, the camera 64 units behind, the progress bar for the helper and the one helped, the hints "Notify Ledge" and "Help Ledge", the survivors' lines, the music by how much health is left, and the scream of a long fall.
- **Speeds are the game's** ([Bin]): 220 running, 150 below 40 health, 85 at the last health point, 260 with adrenaline, 115 in water. An infected's hit cuts the speed to a quarter, and it comes back over about 2 seconds (it was a fixed half second).

### Doors, windows, fire and blasts (docs/SPEC_breakables.md)

- **The infected break what is in their way** ([Bin]). Commons beat on closed doors, run straight through glass, and smash boards, crates and huts' walls; specials claw at them; the Tank and the Witch take one blow; a Charger's charge goes through a door and a Hunter's pounce damages one. An ordinary door takes 14 blows of a common, 3 claws, 2 pounces, or one hit of a Tank, a Witch or a charge. Before, only some doors could be broken and nothing broke a window.
- **Fire burns doors and props** ([Bin]): 40 health a second, so a door lasts 25 seconds in it. One molotov (about 15 seconds of flames) chars a fresh door and does not bring it down alone; two do.
- **Blasts are the game's** ([Bin]). A pipe bomb does 25 damage within 400 units, falling off with distance and with what is in between. It kills every common that takes more than a quarter of that (within 300 units in the open), and any door it reaches breaks. It was 100 within 180, killing everything there, a Tank too. A grenade does 400 within 180.
- **Gas cans, propane and oxygen tanks** have 20 health, go off as the game's do (a tank is a pipe bomb, a can a molotov's fire) and set each other off.
- **The huts' walls are there.** The converter left out `prop_wall_breakable`: 108 walls in five maps, 84 of them in c3m3. They are placed now, with their four stages of damage and their pieces.
- **Doors stop for everyone.** A prop door swung through the bots and the infected, and could shut a bot into its own frame for good.

### Survivor bots (docs/SPEC_survivor_bots.md)

- **A new mind, after the game's** ([Bin]): what a bot sees, hears and remembers; which infected is dangerous now and to whom; when it shoots, shoves, reloads and changes weapons; whom it saves first; when it heals, gives pills and picks things up; how it gets out of fire and spit; what it does in the saferooms.
- **They reach a survivor who is down.** A bot stopped just out of reach: a window pane stood between them. It now looks at what it runs into and shoves it, opens doors by hand, and reaches a hanging friend from the edge.
- **They stand and move like the game's:** the stance by weapon, health and calm, feet that follow the body, steps sideways and back, reload times by weapon, flinching. The jitter while walking is gone.
- A shove cuts a Smoker's tongue. Bots shut the door behind the team.

### Sound, footsteps, water and fog

- **The sound mix is the game's** ([Bin] engine.dll, read from its code). Dialogue was drowned out by the horde and the music because two parts of `soundmixers.txt` were ignored:
  - *Solo.* The survivors' voices have a solo of 0.35 (the player's own 0.1): every other sound plays at 1 − 0.35 = 65% of its volume, the voices at theirs.
  - *Mix layers and their triggers.* While the safe room's, a special's or the finale's music plays, its layer comes in over its attack time and leaves over its release time, and only the soloed groups (the music and the voices) stay at full volume. The mob and horde-music layers are driven by the game's dynamic music, which is not done yet; they can be set.
  - A missing solo or mute column counts as 0 (an earlier note here said 1).
  - *Distance.* The engine's curve: compressed near full volume, 4 dB more lost for every 1,200 units, never below −60 dB. It was 1 / distance alone.
  - *Limits.* At most 4 voices play the same wave (3 on the weapon channel); one more takes the quietest one's place. 64 voices, as the engine's dynamic channels (it was 32).
- **Footsteps** for the player, the survivor bots, other players and every infected ([Bin] client.dll's step function, read from its code): from the animations' own footstep events, at most one in 0.22 s, the run sounds from 110 units/s, "water" and "wade" in water, one more on landing, and each class's own sounds (`Survivor.concrete.RunLeft`, `Tank.…`, the Charger's …). A map's surfaces now carry their walk and run sounds (`.vsurf` version 2; version 1 files still give the bullet holes), props included, and the sounds are a third bank, `sound/footsteps.vsnd`.
- **Water** is drawn as water ([Bin] the game's compiled water shader, read from its bytecode; [Data] the maps' materials): the normal map carried along the flow map in two phases, the Fresnel, the reflection of the sky, the refraction tint and the water's own fog colour, lit by the lightmap where the material asks for it. It was a flat placeholder colour. The depth of the water is baked from the map's collision, so shallow shores are clear and deep water is not. `[Ours]` characters are not reflected; what is under water is not shifted by the waves, and things standing in it look as deep as the ground below them.
- **Fog is the game's** ([Bin] its compiled lightmapped and water shaders): the distance is horizontal, from the eye, and the colour goes to the fog's by the *square* of the ramp, which stops at the map's max density. It was the view depth, not squared, so everything was hazier: halfway through the fog 50% where the game has 25%. In every renderer: world, props, characters, decals, particles, the flashlight's added pass.

### Fixed

- **No flashlight in 0.64.1.** Its change to two-layer blends made the added pass's programs fail to compile on the Vita, and the same-pass programs need them. Found running it in Vita3K.
- A finished heal or lift also counted as interrupted. After a rescue the hint to help the survivor came up again and stayed.
- A shove made gas cans and tanks vanish.

### Converter

- The survivors keep all their animations (they were cut down to what the bots used). The eight take more room on the memory card; the game reads each one when it is first used.
- Maps carry how each prop takes bullets, blows, blasts and fire ("_dmg"), and what the infected may not climb over ("_nowalk").
- Reading the game's files over a Windows drive is faster.
- Only what changed is converted again: the infected, weapons, particles, voices and HUD stay as they are.

### Diagnostics

- The benchmark (`bench.txt`) can save each view as a picture (`shot=1`).
- The help on the SELECT overlay lists the present controls. It still described the first map viewer.
- `bench.txt` can also play a round by itself (`play <map> <seconds>`): the player walks the map's way, survivors can be put at an edge, and the log follows the bots.

### Checks

- **Host:** 44 of 44 suites. New: ledges and falls, speeds, being lifted, doors, windows, walls and gates against each kind of infected, fire and blasts on doors, doors held by bots and infected. Also footsteps, the sound mix's solo, layers and triggers, the distance curve, the same-wave limit, the fog's amount and its distance from the clip position.
- **On converted maps:** all 43 ordinary doors of c1m1 and c3m3 and the 101 hut walls of four maps take the game's number of blows from a common, a claw, a Tank and a Witch.
- **Seen in Vita3K** (c1m1, three rounds of 75 seconds): the player and a bot caught the edge, hung and were pulled up in 5 seconds; a bot smashed the window pane that used to stop it; infected ran through several panes; the hint to help closed with the rescue.
- **Not seen in play yet:** infected beating down doors, fire and blasts on doors, chains of cans, slipping off a ledge, the music and cries (the test data has no sound), the bars and cameras, and any of it in co-op.
- **Not measured:** the frame rate on a Vita. Nothing since 0.64.0 has been run on hardware.

## 0.66.0 — the game's own music, map scenes, trains and timed buttons, the director's exact rules

Not run on a Vita yet. Checked with the 56 host test suites and in Vita3K; "Checks" at the end says what was seen where.

**To use it:** put the same build on every Vita that plays together (the multiplayer protocol is 10 now), and convert again: open the new converter, keep the same output folder and maps, and press Convert. It redoes every map, the HUD, the particles and the animated props, and adds the step "Dialogue and music". The big sound file, the survivors, the infected and the weapons stay as they are. "Quiet background music" is a step of its own (about 1 GB); untick it to save the space.

### Music and voices (docs/SPEC_sound.md)

- **The music is the game's** ([Bin], [Data]): its own tracks with their priorities, fades and silences. That is the horde's music in layers that grow with the horde and with how close it is, each Special's warning, the Tank and the Witch, being held, down, hanging, on the last life or dead, the chapter's start, leaving the saferoom, new areas, the danger and the calm between, and the end. Every Vita plays what its own survivor hears.
- **The maps' own songs** (`ambient_music`) play, and the mega mob is announced as in the game.
- **The commons' voices** follow the game's rules by what each one is doing. Before, all of them could scream at once, over the survivors.
- **The map's scenes play:** the conversations at a chapter's start, the 241 radio lines, the pilot, the boatman and the soldiers. Voices the big sound file lacks are in a small extra one.
- A sound of something that moves goes along with it.

### Maps

- **Trains, lifts on tracks and turning brushes move** and carry whoever stands on them: the ferry of c3m1, the crane of c11m2, the train car of c7m1.
- **Timed buttons** (`func_button_timed`) work: hold USE, with the bar and the hint. The Sacrifice's finale and four other maps need them. Ordinary buttons follow the game's rules.
- **Things that ride an animated vehicle** (22 maps) move with it, and what a map removes takes its children along.
- **Turned brush entities** (488) stand as the map has them; the converter had put them straight.
- **Triggers** hurt, push and count bots and infected as well as the player. The pushing ones (143) follow the public rule and no longer an invented one. Areas where a map makes you walk or crouch, or keeps you from jumping, work, and so do the barriers for the Special Infected alone.
- **Falls** cost nothing where the map says so.
- **Ladders made of plain brushes** can be climbed by those the map allows, and a wide ladder is climbed where you stand.
- **Bodies, health cabinets, fuel barrels and radios** are in their places. A cabinet opens with USE; a barrel blows up from a shot, a blast or fire.
- **Fades:** the opening of c7m1 no longer stays black, and thirteen escapes no longer stop after their first cut.

### The director and the infected (docs/SPEC_director.md, docs/SPEC_infected_behaviour.md)

- **The director's pacing is the game's** ([Bin]): what wears a survivor down, the build-up, peak and rest, the size of a mob, where infected appear and which nav area sees which (new `.vvis` files), Tanks and Witches by the map's threat areas, panic events and finale stages. The limits that mutations set for the director are read (which of their other options are not: `KNOWN_ISSUES.md`).
- **Infected and Tanks a map calls for** (`info_zombie_spawn`) appear.
- **Burning commons** run on for 5 to 8 seconds. Shotguns shove, incendiary rounds set alight, and hazmat infected don't burn.

### Survivors

- **Blasts** hurt survivors, make them stumble when close, and are complained about. **Friendly fire** has the game's numbers on every difficulty.
- **USE picks what the game would pick,** and only that thing is outlined.
- **The red spotlight** shines on you when you are held, hang or heal yourself, and the picture changes with being down, bile, a tongue and the last life ([Bin]).

### Speed

- **Shaders are compiled once** and kept on the card. The first start after an update takes as long as before; the next ones load them.

### Checks

- **Host:** 56 of 56 suites. On converted maps: the ferry's way there and back, the bunker's door, the train car, all 240 panes of the mall, the ways over ladders and round obstacles.
- **Seen in Vita3K:** the ferry arriving and a player put on its deck, timed buttons held down, the red light, bile, the last life, a cabinet opening, a barrel, a body, and a 75-second round of c1m2 with the music running and no gap in the sound.
- **Not seen in play yet:** horde and mega mob music, blasts and friendly fire on survivors, the maps' scenes, the barriers and movement areas, plain-brush ladders, the crane, and any of it in co-op.
- **Not measured:** the frame rate on a Vita. Nothing since 0.64.0 has been run on hardware.

## 0.66.1 — the Charger and the survivor it holds, bots that back off properly

Not run on a Vita yet.

**To use it:** put the same build on every Vita that plays together. There is nothing to convert again if you have converted with the 0.66.0 converter.

### The Charger ([Bin], [Data]; docs/SPEC_infected_behaviour.md, section 8)

- **It and the survivor it holds are in one place.** Reported: "the charger model is nowhere near the survivor slamming them up and down". Both now stand on one spot, face to face, with their clips in step, as in the game. Before, the survivor was held 40 units in front of the Charger and faced wherever they looked, each played its clip in its own time, the Charger went on turning, and what keeps infected out of the player pushed the two apart in every frame.
- **The whole charge follows the game's rules:** from how far it charges and how soon, how it speeds up, that it cannot steer, and what ends it. It takes a survivor from another special, slams at a wall or when its time is up, and pounds on the ground, against a ceiling or against a wall. Its next charge comes 12 s later, or almost at once after a pounding.
- **Others in its way are thrown aside,** and a crash makes those near it stumble. Before, everybody within 120 units of a grab was pushed.
- **A slam after a fall** of more than 360 units puts the survivor down.

### Survivors

- **Getting up:** once a Hunter or a Charger lets go, a survivor gets up with the game's clip (2.1 or 2.8 s), and for 2 s only a fall hurts them.
- **Stumbling** plays the game's clip for the direction and for what is in hand, and that clip moves the survivor.
- **Thrown, slammed or getting up,** nobody can shoot, shove, heal or change weapons, and the hands are empty. The view stands outside as in the game.
- A Jockey and its survivor, and a Hunter's, face as in the game too.
- **Hits in the back:** only a common's do half. Until now a Tank's punch, a Witch's slash and a Charger's slam did too, and on Easy the specials took a tenth from a downed survivor. A common's hit also does half while a chainsaw cuts in your hands ([Bin] 0x1032a010).
- **Being slowed:** only a common's hit and a teammate's shot leave you a quarter of your speed. Until now every special's hit did too, and whoever stood in acid could hardly leave it ([Bin] 0x10331ae0).
- **The Spitter's acid** takes what the game's does: nothing at first, then up to 30 health a second when the pool is 4 to 5 seconds old. It was 8 at most. Bots take half, the downed and pinned 1 at a time, and commons hurting you at the same time take the edge off it ([Bin] 0x10383050, 0x1032a504). The pool itself is still one round spot.

### Bots

- **Backing off:** a bot no longer flips between retreating and staying close several times a second. Each retreat has its own second out of sight.
- Their shotguns shove a common they leave standing at close range, as the player's do.
- **Catching up** with a human ends only with both feet on the ground, not on a ladder or in the air.

### Checks

- **Host:** 56 of 56 suites. With the game's own models and clips, carried and pounded, the Charger and its survivor are 0.000 units apart, and its hand is 8 to 9 units from the survivor's nearest bone on average. Each blow takes 15 health. The acid by its pool's age, by the difficulty, and for bots, the downed and the pinned.
- **Seen in Vita3K** (c13m1, four rounds with a Charger placed in front of the player, one with a Spitter):
  - it carried the player into a wall, slammed them and pounded them for 4 seconds. Carried and pounded, both stood on the same spot to a tenth of a unit, and in the picture the survivor hangs in its grip;
  - it threw the player and two bots aside, and pounded a bot;
  - a bot that was thrown got up again, and the game's Charger music and hints came at the right moments;
  - a player who stood still in acid went from 100 health to the ground in 6 seconds, slowly at first. A bot in it began to walk out.
- **Not seen in play yet:** getting up after a pounding, stumbling, a slam after a long fall, and any of it in co-op.
- **Not measured:** the frame rate on a Vita. Nothing since 0.64.0 has been run on hardware.

## 0.66.2 — the Spitter's spit and acid, fire that spreads, sprites by the game's rules

Not run on a Vita yet.

**To use it:**
1. Install the package on every Vita that plays together: 0.66.2 only connects to 0.66.2.
2. Run the new converter once more. It runs two short steps, "Particle effects" and "The Spitter's spit", and skips the rest. Copy the folder to the Vita again.
   Without that everything runs, but the spit and the acid look wrong.

The first start takes longer than usual, as it prepares the new drawing programs.

### The Spitter ([Bin], [Data]; docs/SPEC_infected_behaviour.md, section 9)

Reported: "the spitter almost completely stops you and thats not how the game actually has the spit behave and the animations arent correct either for the spit both projectile and on the ground".

- **Acid doesn't slow you.** Fixed in 0.66.1, now measured: from a standing start, running through a pool takes the same time as running beside it.
- **The spit in the air** flies as in the game: 0.3 s after she starts, at 900 units a second, straight, falling only after a second. It bounces off walls, bursts on
  the ground or at the feet of whoever it meets, and passes through infected. It has the game's lump of flesh, its splashing sprites and its trail, which is even
  now instead of one clump a frame.
- **The pool spreads piece by piece.** Ten pieces come one after another within about a second. They follow the ground, climb steps and stop at walls. Before, it was one
  round spot. Each piece hurts what is within 60 units of it with a clear line between, so acid no longer reaches through walls.
- **It looks like the game's:** green goo that lies on the ground and bends what is behind it, glows a little in the dark, bubbles and steams, more so the more of it there is.
- **A Spitter who dies** leaves a small pool under her. In a saferoom, once somebody has left the start, a pool stays small.
- **Players who join** see the spit and the pools too. Until now they saw neither.

### Fire ([Bin])

- **A molotov's fire spreads by the same rules:** up to 32 flames over about 4 s, carried on in the direction of the throw, around corners but not through walls.
- Acid and fire have their sounds: bursting, burning, every new flame, and dying out.

### Every effect ([Bin], [Data]; docs/SPEC_particles.md)

- **Colours and brightness follow the game's rule.** Flames were drawn about twice as bright as they should be, muzzle flashes six times; blood was too dark.
- **Sprite sheets run at the game's speed.** 65 effects (fire, smoke, explosions, muzzle flashes) ran at the wrong one.
- **The glow of fire brightens** what is around it, instead of laying a haze over it.
- Blood pools and water rings lie flat on the ground, flames that should stand upright do, and splashing water has the game's sharp edge and pale outline.
- Particles are set up in the game's order, so that offsets and sizes come out as in its files; more of the game's particle functions are in (forces, planes, places
  taken from a parent effect, up to 64 control points).

### Checks

- **On the PC:** 57 of 57 test programs. New: the spit's flight, how a pool and a fire spread, whom they hurt, the effects from the game's own files, and the co-op message, also with
  damaged data.
- **The Windows converter:** its two steps ran on the real game, for 3 maps with the same result as the Linux tools. "Particle effects" takes 35 s for 58 campaign maps.
- **Seen in Vita3K** (c13m1, c7m1):
  - the spit in the air, the full pool over rocks and planks, and its end;
  - from a standing start the player ran at 98, 158, 203 and 220 units a second in and out of the acid, and the same after the pool had gone;
  - standing still in the middle of it, the player went from 100 health to the ground in about 6 seconds;
  - a molotov's fire spreading along a wall, and a fuel barrel's explosion with the fire after it.
- **One garbled picture:** in the first round after a new build, one frame at the first shots showed a missing wall and stray triangles. The same round again, with seven pictures, did not. The emulator
  was compiling new shaders at about that moment; the map's own data isn't written after loading. Seen once, not explained for certain.
- **Not seen in play yet:** a dying Spitter's small pool, a spit against a wall, and any of it in co-op on two Vitas.
- **Not measured:** the frame rate on a Vita. A full pool needs a copy of the picture in every frame. Nothing since 0.64.0 has been run on hardware.

## 0.66.3 — chapters go on again, bots that walk like the game's

Not run on a Vita yet.

**To use it:** install the package on every Vita that plays together: 0.66.3 only connects to 0.66.3. The converter does not have to run again.
The VPK's name now carries its version (`l4d2vita-0.66.3.vpk`), so an upload can no longer be added on to the end of an older one.

### Chapters ([Bin], [Data])

Reported: "The levels didn't seem to transition from one to the next I got kicked back to the main menu after doing M1 of No Mercy."

- **15 maps could not be loaded** with 0.66.0 to 0.66.2, c8m2 among them: c12m3, c14m1, c14m2, c1m3, c1m4, c2m3, c3m2, c5m1 to c5m4, c6m2, c7m1, c7m3 and c8m2.
  The log said "INVALID ladder sides out of range". The maps were fine; the game left out one table (the ladders' sides) when it packed a map into memory.
- A check at build time now makes sure that no table can be left out again. All 62 maps of a full conversion load.

### Ground and walls ([Bin] engine.dll, server.dll; docs/SPEC_maps.md, docs/SPEC_player.md)

- **Terrain no longer catches those who walk over it.** Each triangle of it was a thin wedge, and everybody stuck on the wedges' edges now and then: players, bots and infected. A body is
  now moved against the triangles themselves, as in the game.
- **Steps** follow the game's own rule: up to 18 units, never onto something too steep to stand on, and no more stopping at windows with low sills.
- **Bots duck by themselves** under what a crouched survivor fits under. People do so only where the map asks for it, as in the game.
- **Whoever ends up inside something** is moved to the nearest free place.

### Bots ([Bin], [SDK]; docs/SPEC_survivor_bots.md, sections 12, 15 and 16)

Reported: "the survivors still dont go onto a platform or into a room properly and it stops the flow of the game having to coax them onto a platform or elevator etc."

- **Platforms:** a train the player stands on counts as a platform now, not only a lift. So the bots follow onto c3m1's ferry, ride it, and help each other on the way.
- **The room at the end:** near it the bots no longer pause for being ahead of the player. They walk in by themselves.
- **The rescue vehicle:** the bots go to a place close by while it comes, and get in when it is there.
- **Finding a way:** what a way costs, how it is laid, and how it is walked are the game's: climbing over cars and fences, jumping gaps, stepping round corners, ladders, waiting before a fire, shoving
  what is in the way.
- **Stuck bots** are put on a little farther along their way after about 5 s, or behind a teammate, as the game does.
- **A bot brought back to the player** keeps its health. It was healed to full by mistake.

### Checks

- **On the PC:** 58 of 58 test programs. New: 11 cases for finding and walking a way, a map's table left out, and the entities' platforms.
- **Random walks** over 18 maps, 1080 ways, with the bots' own code:

| | Arrive | Without a stop |
|---|---|---|
| 0.66.2 | 913 | 890 |
| 0.66.2's bots on the new ground | 927 | 922 |
| 0.66.3 | 1055 | 903 |

  The new bots stop more often, as they climb over what stood in the old ones' way for good. What stops them follows the game's own rules (see KNOWN_ISSUES.md).
- **c8m2 loads and plays in Vita3K**, converted as before. 0.66.0 to 0.66.2 refused that map.
- **Seen in Vita3K** (c3m1): the player called the ferry, stood on it once it had docked, and set it off.
  - Both living bots ran round to the gate and were aboard after 1 and 6 seconds ("the entire team is inside"). In the hardware log of 0.66.0 that took nearly two minutes.
  - They rode it beside the player, standing still, until the round ended half a minute later.
  - The third bot had slipped onto the bank in front of the dock. The ferry's own hurt zone killed it as it came in: the map does that to whoever stands there.
- **Vita3K closed itself** in two of five rounds. For one of them Windows recorded damage to its own memory, the same as in a round with 0.66.2.
- **Not seen in play yet:** the rescue vehicle, lifts, and any of it in co-op.
- **Not measured:** the frame rate on a Vita.

## 1.1.0 — play the infected, and the rounds and scores of every mode

**To use it:** run the new converter with the same output folder. **It makes the maps, the characters, the weapons and the effects again** (about 15 minutes for everything); the sounds stay. Copy the `l4d2vita` folder to the Vita again (overwrite, not resume) and install
`l4d2vita-1.1.0.vpk`.

**1.1.0 plays only with 1.1.0.** What the Vitas tell each other had to grow.

### Physics

- **Things move.** Crates, barrels, chairs, bins, bottles, tyres and cars are solid bodies with the game's own hulls, weights and materials. Bullets, blows, shoves, explosions and people push them, they fall, roll, slide, knock and break, and what breaks leaves pieces
  that fall. The Tank hits cars at people, a charging Charger knocks lighter things aside, and what a car hits is hurt by the game's rules. Hinges, ropes' lamps and signs hang and swing. Everybody in a game sees a thing in the same place.
- **Power lines, cables and ropes:** 4,880 in the maps, none of which could be seen until now. They hang by the game's rules, sway in the wind and fall when they are cut.
- **Hair, bellies, ties and straps swing:** the Witch's hair, the Boomer's belly, Zoey's pony tail, the straps of the first aid kit, the rag in the molotov (52 models).
- **A shot at somebody who has fallen makes them twitch,** and at No Mercy 4's windows the dead fall out of the building.
- **Cars and other things no longer float.** They come to rest on what is under them, on all 59 maps (The Passing's cars came down by 2 to 39 units).

### Weapons

- **Melee weapons draw blood:** the spray, the blood on walls and on the screen's edge of the fight, and wounds where the blade or the club went, cut off heads, arms and legs with blades.
- **Incendiary and explosive ammo** work: set the box up, each survivor takes one magazine of it, four in all. The rounds burn or burst with their own look.
- **Mounted guns can be aimed:** you stand behind them, they turn with you at the game's speed and within its limits, fire at its rate with one sound, get hot, and the picture is no longer full of flashes.
- **First aid cabinets open,** and what is in them can be taken.
- **The pipe bomb's light** is a small sharp one that blinks with the beep, and it goes when the bomb does.
- **Casings, tracers and the flashes of other people's guns** are there.
- **The picture is as wide as the original's:** 106 degrees across on the Vita's screen. It was a third too narrow, as if through a zoom, and that is also why the mounted gun was out of the picture. More of the world is in view now, which can cost some speed.

### Versus, with you on either side

- **Play the infected:** choose "Infected" in the lobby of Versus, Realism Versus, Versus Survival, Scavenge or a mutation with two teams. You wait, look for a place as a ghost, come to life with R and do what the class can do: pounce, tongue,
  vomit, spit, ride, charge, and as the Tank throw rocks and lose control when you stay away too long. L is the claws. SQUARE puts a ghost beside the next survivor who can be heard.
- **You see what the infected see:** the survivors through walls, as strong as the noise they make and in the colour of their health.
- **Rounds, sides and points** by the game's rules: how far each survivor came, who is alive in the saferoom, the tie-break, the board after each half, and who begins the next chapter.
- **What the maps have for Versus alone** works: their own number of weapons and items, their chance ways (the same for both teams), walls for the infected, barriers for Chargers, and the same Tank and Witch for both teams.
- **The infected's own look of things:** the picture in their colours, others again as a ghost, the vines and pipes one can climb and the places one can't get through marked on the walls, and the other infected players' ghosts.
- **A Hunter leaps off walls:** look away from the wall you hit and pounce again.
- **While you are dead** the game's bar at the top says so, counts down to your return, or says what you wait for.
- **Alone it works too:** bots fill both teams, and a team of nothing but bots now goes on by itself. At a lift or an alarm one of them presses the button when the way ends there.

### The score table

- **Hold SELECT** in any mode, as BACK on the 360: the campaign with its difficulty and chapters and where you are in it, the four survivors with their health, and who plays the infected with what they did. In Versus and Scavenge the round's score stands where the chapters are.

### Scavenge

- Each map's flight over the place at the beginning of a match, the time to get ready, the clock with 20 more seconds for each can, overtime while somebody holds one, two halves a round, the best of the rounds, the boards, the announcer's lines.
- The mutations with a single cluster of cans show one group at a time.

### Survival

- **Bronze, silver and gold** at 4, 7 and 10 minutes, the panel with the next goal, the best times of each map (kept on the Vita), the board with the kills, and a new try after it.
- **Versus Survival:** both teams in turn, against the other's time.
- **The hordes come.** In every version until now they were gone the moment they appeared: a survival round had special infected and Tanks, and no crowd. See "Repaired".

### Mutations

- **Tank Run:** Tanks only, one after another from behind, for people and for the computer.
- **Hard Rain's storm:** everybody has a can on the back.

### Repaired

- **Hordes that vanished as they appeared.** While the director wants no infected standing around (always in Survival, in the calm after a fight in every mode) it takes away those who do. A horde was looked at in the very step that placed it, before
  its first thought, so all of it went: every horde of a survival round, and one that an alarm or a finale called in such a calm. The game never takes one that was sent after the survivors.

- **Survivor bots pulled open doors that only the map opens:** 75 lift doors, gates and barriers. At No Mercy 4's lift they stood in the open shaft when the lift came down, and died. They now open what a player can open.

### Less work a frame, and fewer hitches

Two logs of a Vita with 1.0.7 showed what costs the most (docs/AUDIT_perf_baseline.md). Nothing of the picture was given up for any of this.

- **The world, the particles, their corners and the sight lines to the lamps' glows** are now worked out on all three cores instead of one.
- **Moving props that stand still** (the bridge of The Parish 3 until it is hit) are no longer posed anew in every frame.
- **Short jobs no longer wait behind long ones** on the second and third core.
- **Hitches:** 17 and 19 times a session the picture stood still for more than a tenth of a second, mostly to read something from the memory card. The survivors' animations, spoken lines' faces, the flashlight's picture, a Boomer's pieces, the Tank's
  rocks, the weapon you may take in hand next and the guns the bots walk to are now read beside the game before they are needed, and what the game keeps is written beside it.

### Checks

- **On the PC:** 93 of 93 test programs, the physics and the ropes among them, with new ones for the rounds and scores of each mode, the infected that people play, the new messages (damaged copies of them too), and the horde that must stay.
- **Two players in Vita3K** (c1m1, Versus): the joined player picked "Infected" in the lobby, was a ghost with the panel and the outlines, moved beside the survivors with SQUARE, was alive as Hunter, Charger and Boomer, leapt, charged, was
  shot, waited, and was a ghost again. The half began by itself after 90 seconds, was lost, and both Vitas showed the same points. In an earlier round the sides changed and the map began again on both.
- **One player in Vita3K:** as the infected (c8m1), the Boomer's vomit with the crowd going for who was hit, the Hunter's claws, the Tank's rock, his control running out and the computer taking him over; Survival with its horde, clock, next goal, board and
  best time (c2m5); Versus Survival with its 90 seconds; Scavenge with the flight over the place, two cans poured, 20 seconds more for each, overtime, both halves and the board (c1m4); Tank Run (c8m1); a single cluster (c1m4); the cans on the backs (c4m3).
- **The later additions in Vita3K:** the score table on both Vitas, the infected's colours and wall marks, another player's ghost. A team of nothing but bots at No Mercy 4's lift (kept healthy by a test word): one called it, they waited before its
  doors, went in together, one pressed the button inside, and all four rode up. Without the test word the horde that the lift calls killed them in an earlier round.
- **Less work, same picture:** what the cores now work out together was compared with the old way inside the running game: 0 differences in what of the world is drawn and in 25,000 sight lines to lamps. All 199 moving props of the game keep the
  pose they had. In the last rounds on c1m2, c8m1, c8m2 and c11m2 only a map's first frame, and the one in which a lost round begins again, took longer than a tenth of a second. The emulator reads files faster than a memory card, so this is no proof for a Vita.
- **Only in the PC tests:** a Hunter, Smoker, Jockey or Charger that a player plays taking hold of somebody. In the emulator rounds the bots shot them first.
- **Not seen:** a joined player's ghost coming to life with the R button (in the tests a test word did it, because every place in reach was in view), the points after a whole chapter, a whole match of Scavenge to its end, the medals of Survival (4 minutes and
  more), more than two players, and the walls that only stop the infected.
- **Physics and weapons in Vita3K:** power lines over Crash Course 1, a car that stays where it is when somebody runs into it, the katana's blood and cut bodies, the minigun fired and turned, the explosive ammo box set up, the pipe bomb thrown.
- **Every button of every map pressed on the PC:** the doors, lifts and gates it opens move, unless the map keeps them locked until something else has happened. The generator room's door in No Mercy 2 opens in 56 seconds: the map gives it that speed.
- **Not seen:** magazines of incendiary and explosive ammo taken from a box by hand, a Tank hitting a car at somebody, physics with two players, hair and bellies from near.
- **Not tried on a Vita.**

## 1.0.7 — heard in the game, and held by an infected on every Vita

**To use it:** run the new converter with the same output folder (it only makes the app anew) and install `l4d2vita-1.0.7.vpk`. The `l4d2vita` folder on the Vita stays as it is when it is from 1.0.6.

**1.0.7 and 1.0.6 play together.** For the second repair below both the host and who joined need 1.0.7.

Reported on 2026-12-30: "I can hear people in the lobby but not in the game settings showed enabled once in game. the animation for being attacked by special infected is messed up for the player getting attacked. no 3rd person and no spotlight of any sort over the player."

### Voices

- **The microphone opened with START VOICE CHAT stays open in the game.** It closed when the map began, and nothing said so: the log of a Vita that joined shows it opened twice in the lobby and never in the game. Who held the lower left corner of
  the screen was heard, but nobody was told to.
- **Options has a row "Microphone":** always open, or while you hold the corner. It works in the pause menu too, for whoever came into a running game and never saw the lobby. It is not kept: every session begins with the microphone closed.
- **An open microphone does not send the game's own sound.** The Vita's microphone sits beside its speakers. How much of what they play comes back is learnt while it plays, and only what is well above that counts as speech. In a very loud fight,
  holding the corner is the surer way.

### Held by a special infected

- **Who joined sees it as the host does:** your survivor from outside, in the game's own pose, with the light on you, while a Hunter, Smoker, Jockey or Charger has you, and while you get up again. Until now only the host knew who held whom; a joined
  player stayed in first person and their survivor just stood there.
- **The same for being thrown** by a Tank or a Charger, knocked flat by a rock, and stumbling.
- **You can look around and open the menu** while held. A joined player's buttons and sticks were dead until they were free.
- **The other survivors** lie, hang and are carried in the right poses on the Vitas that joined, and their infected with them, without jumps between two messages of the host.

### Checks

- **On the PC:** 81 of 81 test programs, among them the new message with 200,000 damaged copies, an open microphone beside loud speakers, and 90 seconds of talk almost without a pause.
- **Two players in Vita3K** (c1m1): who joined was held by a Hunter, a Jockey and a Smoker, saw their survivor from outside in the right pose, with the light, and saw it get up after the Hunter. The microphone opened in the lobby stayed open in the game, the host's
  panel showed who spoke, and the pause menu closed it. A melody stood in for the voice.
- **One player in Vita3K:** held by all four, as before.
- **Seen after the release**, with the same code: a Charger carrying and pounding somebody who joined, and open microphones over a change of chapter (c1m1 to c1m2).
- **Not seen:** being thrown or stumbling as a joined player, and the last change to what tells speech from the speakers, which only ran in the PC tests.
- **Not tried on a Vita** before the release.

## 1.0.6 — voices, joining a running game, the modes' rules, and a lot less work a frame

**To use it:** run the new converter with the same output folder; it does only what is new (the particle effects, the HUD's pictures and fonts, one small sound file, the game's texts, a few models). Copy the `l4d2vita` folder to
the Vita again and install `l4d2vita-1.0.6.vpk`.

**1.0.6 plays only with 1.0.6.** What the Vitas tell each other had to change, so everybody who plays together needs it.

### Playing together

- **Voice chat**, in the lobby and in the game: hold the lower left corner of the screen and speak. The lobby also has START VOICE CHAT, which keeps the microphone open. Whoever speaks has the game's symbol in their panel. Each player can be
  muted in the lobby, and all voices in the options. The microphone is open only while you speak; nothing is recorded or kept.
- **Join a game that is already running**, from the lists, by Quick Match or by an invite, and invite friends from the pause menu. You take over a bot with its place, health and things. If you leave, a bot goes on with your survivor; if you come back, you
  get them back. Once its finale has started a game can't be joined, as in the original.
- **Joining a friend whose router got in the way** (a log of 2026-12-27: the friend could join, but not be joined). Some routers take a knock that comes too early for a connection of its own. Both sides now open their own router first without reaching
  the other one, and a second way is tried when the first stays shut.
- **Special infected that looked like common infected** to players who joined: what each one looks like was lost when it was told while the player was still loading, or when they had been in another game before.
- Last Man on Earth and Lone Gunman are for one player, as in the original.

### The survivors

- **They are outlined through walls**, trucks and whatever else is in between: blue, orange when hurt, held or down.
- **The dead come back in rescue closets.** Whoever has been dead for a minute waits behind a door ahead and calls; open it and they are back with 50 health. Before, only a defibrillator or the next chapter brought them back.
- **They talk more in single player**: the lines the maps ask for by a survivor's name, answers to each other, what they say about things, places and infected. In one test round 28 lines were said where it had been 13.
- **The rifles with a scope zoom** (lower right corner of the screen), and every weapon's shots spread by the game's own numbers.
- **The weapon moves** as you walk, run, turn and stand (issue 5).
- **The next chapter begins with what you left**: health, temporary health, how often you were down, weapons with their rounds, and the things that lay in the saferoom. After a lost round the team has again what it came in with.
- **On the last life** you hear your heart, and it is kept into the next chapter.
- Pills ahead may become a first aid kit or a defibrillator when the team needs one, as in the game.

### The infected

- **The special infected lie in wait.** Until now each of them ran straight at you. Now they stand still out of sight and let you come, Hunters crouch before they leap and leap away when they are hurt or shoved, Boomers hide until you are near, Smokers look for a
  high place and hide while the tongue comes back, Chargers wait until you find them, and Spitters lie in ambush along the way.
- **They no longer come** in the calm after a big fight or while a Tank is after you.
- **The Tank's rock** stays in his hands until he throws it. Before, it was gone at the start of the movement. It can be shot to pieces, and in the green he throws a tree trunk.
- **The Boomer has his voice.** His groans, his warning and his cries were never heard. **Female Boomers** come in Dark Carnival, Swamp Fever, The Parish and Cold Stream.
- **The uncommon infected have their ways**: hazmat suits may drop a bile jar and police a tonfa; road workers don't hear pipe bombs; the fallen survivor runs away and drops what he carries; Jimmy Gibbs Jr. may come in the mall's finale.
- **Four or five shoves** within ten seconds kill a Boomer, Hunter, Smoker, Spitter or Jockey.
- **The Magnum, the hunting and sniper rifles, the M60, the mounted guns and the chainsaw** end a common infected with one hit on every difficulty (the rifles not in Realism).
- **Walls that only the infected can break** can't be broken by survivors any more, and survivors don't see the green marks on them.

### The modes

- The rules of the mutations: headshots only, health that drains, the healing gnome, the gnome to be carried, first man out, no bots, endless fuel, getting up by yourself, and what everybody starts with. Bots fight with melee weapons and chainsaws where the mode gives them some.
- Survival and Scavenge start with two pistols, a first aid kit and pills. Iron Man ends for good when it is lost. Nightmare has its fog.
- docs/SPEC_modes.md has them all, and what is still missing: playing as the infected, and Scavenge's score.

### Repaired

- **Jumping in a lift** no longer takes you through its ceiling.
- **The cola** no longer falls through the floor, and can be handed over at its hatch. Gas cans, propane and all else that is thrown or put down stay on the floor too.
- **The mist over the water** in The Sacrifice 1 is white, not orange.
- **Rain, storm, streams, birds and creaking metal** were silent in many places (above all Hard Rain): 63 sounds whose names are written with backslashes were not found, and eight were never converted.

### Speed

All of this is the same picture. It was measured on a PC; how much it gives on a Vita has to be measured there.

- **The flashlight**: its lit surfaces cost much less of the graphics chip, and nothing is worked out for what the beam can't reach.
- **Bile on the screen, the Spitter's goo and fire**: only the pixels that change something are drawn. The empty border of every smoke, fire and goo picture is cut away.
- **The infected think on the second and third core** while the first draws the world; so do the bots' movements. This is what kept the game at 60 frames a second in Last Man on Earth, where neither of them exists.
- **Collisions, sight and sounds**: boxes and lines are tested four at a time with NEON (the same answers in 60,000 tests on each of six maps), and starting a sound looks its rules up once instead of searching all of them (22.6 to 0.07 millionths of a second).

### The converter

- **One program.** `L4D2VitaConverter.exe` now does everything itself; until 1.0.5 it started seven hidden programs, unsigned and without a name, out of a ZIP in a ZIP. That is what virus scanners don't like (issue 6). It says its name and version now. It is still not signed: that needs a
  certificate the project doesn't have.

### Checks

- All 81 groups of PC tests pass, 11 of them new: what goes along into the next chapter, how the special infected wait, pills that change, rescue closets, the Tank's rock, the sprites' shapes, the outlines, the hull they are drawn with, the weapon's movement,
  things that are carried, and the voices. Voices and joining a running game are also in the tests that feed broken messages to the network code.
- Vita3K, one player: the special infected's new ways on two maps, a chapter change from inside the saferoom, five mutations, scopes, a rescue closet, bile, goo, the flashlight.
- Vita3K, two players: voices in the lobby and in the game (with a made-up melody, not a microphone), joining a running game, leaving and joining again, the looks of the special infected, the Tank's rock, and a dead player who waits in a closet and is let out by the host.
- The simulated internet: a player behind a router that remembers early knocks gets into a friend's lobby, through the second socket too.
- **Not checked:** anything on a Vita, above all the speed, the microphone, and whether a friend's lobby that could not be joined can be joined now. Which virus scanner complained about 1.0.5 is not known, and the new converter was not shown to one.

## 1.0.5 — who is dead watches the others

- **Spectating.** Whoever dies sees their own body for 6 seconds and then watches a teammate, as in the original: R next, L previous, Cross changes between the view from behind and the view through their eyes, the right stick looks around. "YOU ARE DEAD" stands at the top. It works alone with the bots, for the host and for players who joined; nobody else needs 1.0.5 for it. The rules: docs/SPEC_spectator.md.
- Until now a dead player looked at the ground until the next chapter.

### Checks
- All 70 groups of PC tests pass; the new one covers the 6 seconds, the order of the teammates, the swing behind them, walls and the view through the eyes.
- Vita3K with two players: the joined one died and saw their own body, then the host from behind, the next teammate, the host again, and through the host's eyes with the host's weapon while the host shot. Then the host died too and watched, the round was lost, and both started it again.
- **Not checked:** spectating on a Vita, a defibrillator used on a player who is watching.

## 1.0.4 — the game starts again after going online, and nobody falls out of the next chapter

**To use it:** run the new converter with the same output folder. From 1.0.1 or later it only makes the new app, `l4d2vita-1.0.4.vpk`: install that, the `l4d2vita` folder on the Vita can stay as it is. 1.0.1 to 1.0.4 play together.

### Reported

- **1.0.3 froze on the loading screen from the second start on**, once you had said yes to going online. That answer is kept since 1.0.3, so that friends can invite you as soon as the game runs. The next start then looked up the message servers before
  the Vita's network was up. The log of a Vita ends at exactly that point.
  - The network comes up first now, and the invites wait until the menu has been on the screen for three seconds.
  - The game can't lock itself out like that again: if a start ever stops while the invites begin, the next one goes without them.
  - For the same reason invites never arrived in the menus or while playing alone, only in a lobby. They need 1.0.4 on the Vita that is invited.
- **Joined players fell through the map in the next chapter**, and players who had died in the last one came back dead. The host kept every joined player's last place in the old map and put them there in the new one, outside of it. Now everything the
  network has said about a survivor is forgotten when it is placed anew. The fix is on the host's side, so the host needs 1.0.4; the others are helped with 1.0.1 too.
- **When the host was dead at the end of a chapter, everybody lost their weapons, items and health.** Now only whoever is dead or down starts afresh. A joined player who was dead no longer keeps the old weapons.

### Seen for the first time

- The log of a Vita with 1.0.3 (2026-12-26) shows an open lobby on three message servers, three players who came to it, and a game over two chapters of No Mercy with one of them, about 100 ms away. So players in different homes do meet.

### Checks

- All 69 groups of PC tests pass.
- Vita3K with two players and servers on the same PC:
  - Both started with the kept answer, as from the second start on, and could be invited. A start marked as stopped goes without the invites.
  - A joined player walked on while the next chapter loaded. With 1.0.3 the host put them at their old map's place, outside the new map, and they fell and died; now they stand at the chapter's own start.
  - The same for a joined player who was dead at the end of the chapter, and for everybody after a lost round.
- **On a Vita:** the one that 1.0.3 had locked out starts again with 1.0.4, with its settings as they were. An emulator can't show that freeze: its network is always there, so 1.0.3 starts in it too.
- **Not checked on a Vita:** the next chapter with a player who joined, and an invite that arrives in the menu.

## 1.0.3 — invite friends by PSN name, every open lobby in a list, marks for hits

Not run on a Vita yet: seen on a PC, in the Vita3K emulator, with two players.

**To use it:** run the new converter with the same output folder. From 1.0.1 or 1.0.2 it only makes the new app, `l4d2vita-1.0.3.vpk`: install that, the `l4d2vita` folder on the Vita can stay as it is. 1.0.1, 1.0.2 and 1.0.3 play together. Some of
the new things need 1.0.3 on both Vitas, as said below.

### Playing together

- **Invite a friend by their PSN name.** In the lobby: Invite Friends, Enter a PSN name. The name stays on that list. The screen says whether the friend's game is running and has the invite, and when they are in the lobby.
  - The friend's game asks them, in the menu or during a game: who invites, the campaign, how many players. One press joins. Sony's own messages are not involved, so the friend's game has to be running; if it isn't, the invite waits as long as the
    lobby is open.
  - Both need 1.0.3, and the friend must have said yes to going online once. A no switches invites off as well.
  - A private lobby is on no list. Only who is invited can join it.
  - Who knows a name can find out whether that player's game is on. The names can't be checked: somebody could call themselves like a friend.
- **Play Online shows every open lobby** ("All joinable games found"), of every campaign and mode, and you pick one. Until now that list was only behind Play With Friends. Six lines are shown at a time, with a mark at the side when there are more.
- **Joined players saw special infected as common ones** (reported; in every version since 1.0.0). The host sent the looks of the wrong body as soon as a corpse lay about. The fix is on the host's side, so the host needs 1.0.3 and the others see it with
  1.0.1 too. In a round with two emulated players and all six kinds, both saw the same body in 38 of 38 cases.

### Controls

- **Crouching:** LB and RB are on the rear touchpad now, LB on its upper left half and RB on its upper right half (by request). Touch the upper left to crouch and again to stand up, the upper right to turn around. The lower half does nothing.
  Until now they were on the upper corners of the screen, which is where nobody looked for them. On a PlayStation TV they still are, as it has no rear touchpad.

### In the game

- **Red marks round the crosshair say where a hit came from** (reported as missing): the game's own `HudDamageIndicator`, by its numbers. In front is at the top, behind at the bottom. One mark for each attacker, larger for harder hits, for two seconds.
  - The picture comes from your own game, so the converter has to make the app (1.0.3's does).
  - A joined player's marks come from the host, who needs 1.0.3 as well.

### Checks

- All 69 groups of PC tests pass. New ones: the rear touchpad, the marks, the message that says who hit a player, the invites (also with 300 strangers who invite in half a minute, and with servers that keep nothing).
- Vita3K with two players and servers on the same PC: the invite by name into a private lobby, a public lobby picked from the list, the game together, crouching with LB, the host's marks.
- **Not checked:** any of it on a Vita, the touch on the rear pad itself, invites through the real servers, and the marks of a player who joined (the message that brings them is tested on the PC).

## 1.0.2 — Quick Match finds whoever looks at the same moment

Tried on a Vita before the release; the details below were seen on a PC, in the Vita3K emulator and in the simulated internet of the tests.

**To use it:** run the new converter with the same output folder. From 1.0.1 it only makes the new app, `l4d2vita-1.0.2.vpk`: install that, the `l4d2vita` folder on the Vita can stay as it is. 1.0.2 and 1.0.1 play together.

The online mode was tried on the real internet for the first time (2026-12-26; from one PC, in a room of its own on the servers, and without BitTorrent's table).

- **It works there.** Two copies of the Vita program in Vita3K found each other through HiveMQ, EMQX and Mosquitto and played Dead Center 1 together. The game was on the list after 0.6 s. Eclipse's server did not answer that day.
- **EMQX's server says that it keeps messages, and doesn't** ([Obs]). A game that stood only there came onto the list of others up to 30 s late (26.8 s measured), too late for Quick Match. Now the host notices, players who look for a game ask who is open, and it takes 0.8 s.
- **Two who pressed Quick Match together could miss each other** (seen in that test): both gave up looking within the same second, and each waited alone in a lobby of their own. In the simulated internet that was one pair in four of those
  who press it within three seconds. Now a new lobby is open to others at once, but its owner goes on looking for about three seconds more. If there is another one by then, one of the two goes over. No pair of 12,000 was left apart. It works on the home
  Wi-Fi without the internet too.
- **This version plays together with 1.0.1.** Until now only the very same version did. The number that both ends must share is now raised only when the game itself changes (`kPlaysWith` in `source/app/main.cpp`).

## 1.0.1 — the crash after a while, online play that finds people, and what was reported on the first day

Not run on a Vita yet: seen on a PC, in the Vita3K emulator.

**To use it:** run the converter once more with the same output folder. It only does what changed (the effects, the Boomer's pieces, a small sound file) and makes the new app, `l4d2vita-1.0.1.vpk`. Copy the `l4d2vita` folder to the Vita
again and install the app on every Vita that plays together: 1.0.1 only connects to 1.0.1.

### The crash (the log and the crash file of a Vita)

Reported: "No mercy crashes", "The Parish Mission 2 also crashed too apparently on another users vita".

- **Nothing in the program kept its threads apart.** The sound is read by one thread, mixed by a second and asked for by a third. The locks between them (`std::mutex`) are empty in a Vita program unless one certain function happens to
  be linked, and it wasn't. Sooner or later two threads changed the same list at once. The crash file from No Mercy 1, after 39 minutes, shows just that. The game now has locks of its own (`source/platform/mutex.h`), for the bots' ways
  and the animations too, and its log says that they work. The Parish 2 is probably the same crash; we have no crash file from there.

### Playing together over the internet ([Ours]; docs/PLAN_multiplayer.md)

Reported: "The online mode doesn't seem to work at all".

- **Players now find each other through free public message servers** (MQTT, the way Halo CE for the Vita does it), all of them at once: HiveMQ, EMQX, Mosquitto and Eclipse. A game is on everybody's list within seconds. The game itself
  still goes straight from Vita to Vita. There is no server of ours and nothing to run on a PC. What the players tell each other there to connect is encrypted for the one it is meant for.
- **BitTorrent's table, the only way 1.0.0 had, is now the second one:** it is used when no message server answers for 7 seconds. A search in it that came back too thin was not repeated, so some games stayed invisible for good.
- The question before going online says who sees your internet address.
- Routers that show a different port to everybody still can't meet each other. The lobby says so.
- **A joined player saw the wrong special infected:** the first Smoker stood there as a Boomer, and so on. That was one place off in a list.
- The protocol is version 14.

### Weapons

Reported: "If you use a molitov or healthpack you cant swap back to your pistol", "I can't equip melee weapons when I have a medkit and a weapon", "Large weapons can be used while downed".

- **Triangle takes the pistol, or the melee weapon you carry in its place,** after a first aid kit, a throwable or pills (issue 4 too) ([Bin] `lastinv` only knows the first two places). When something is used up, the main weapon comes back if it has ammunition,
  else the pistol.
- **Down on the ground only the pistol works,** or the Magnum (issue 3; [Bin] server.dll 0x10348d10). A melee weapon or the chainsaw is put away, a full pistol is lent, and the weapon comes back when somebody helps you up. As in the game you
  also shoot slower there (every 0.3 s), reload 1.25 times as long and hit 4 degrees wider, the Magnum excepted. The bots had this rule already, but a smaller spread than the game's.
- **The M60 and the golf club have their sounds.** Both were silent: their sounds stand in a file of the game that the converter did not read ([Data] `game_sounds_weapons_dlc1.txt`). So did the thud of a falling body.
- **The others' hands stayed empty** from the 17th kind of weapon or item on that was seen in one session.
- **The laser sight's beam is back**, and the trail of the Spitter's spit. All effects drawn as ropes were invisible since 0.55.7.

### Special infected ([Bin], [Data])

Reported: "The tank music doesnt initialize and theres a frame where the tank is horizontal", "The boomer doesnt pop and have just his legs there", "The smoker doesnt have his tounge texture either".

- **The Tank's music plays in finales.** There the theme comes from the campaign's own script, not from the Tank, and nobody passed it on. (The Dark Carnival's finale has none on purpose.)
- **The Tank no longer lies flat for a moment** when he strikes or lands. Those two movements are made to be laid over others; played alone they show him the way he was modelled, lying.
- **The Boomer bursts:** the cloud, his head, an arm and three pieces fly, and what is left are his legs.
- **The Smoker's tongue is the game's own**, with its texture; when it is let go it falls.

### Music and the end of a campaign ([Bin], [Data])

Reported: "music from the main menu doesnt stop when loading a map", "the end showing the survivors have escaped doesnt play during the credit roll and I can hear the zombies and sounds from the level in the background still".

- **The menu's music stops when a map loads,** before the loading screen. It is also quieter now, as in the game (0.15).
- **The win's music plays through the credits** and silences the level, as the game's mixer says ("unaliveLayer"). Only the survivors' voices are still heard, softly.
- **"The Survivors have escaped!" scrolls with the credits.** It used to vanish when they began to move. The last line counts the infected of the whole campaign.

### Speed (from the logs of 1.0.0 that players sent)

- **A mounted gun left thousands of particles behind.** Its flash and its shells never end by themselves, and we started a new pair with every shot. 28 shots left about 3,700 particles for the rest of the map, and single frames
  took up to 298 ms. The game has one pair as long as the gun fires; now we do, too.
- **Taking another weapon in hand** cost 70 to 312 ms each time, because its files were read at that moment. The weapons near the start, the ones in your bag and the bots' guns are now ready before the map begins. In the emulator a
  change takes 0.2 to 3.5 ms.
- **The first horde stuttered** while its movements were read from the card. They are read ahead by a thread of their own while the map starts: 1,666 of them, 14 MB.
- The survivors' pictures and the survivors' faces are read with the map as well. They used to cost 195 to 250 ms when the intro ended.
- The memory for that comes from models that kept a second copy of their shape (15 MB).
- The regular stutter every 1.5 seconds was our own measuring. It is only in test builds now.
- Not measured on a Vita yet.

### Found while testing

- **The HUD could turn into green areas over half the picture** for seconds after a survivor was hit, in 1.0.0 too. The blood on the walls was to blame: an odd number of its triangles moved everything drawn after it two bytes out of line
  (vitaGL puts one thing right behind the other). The number is always even now. Seen in Vita3K: 13 to 37 broken pictures of 69 before, none of 138 since. Whether a real Vita shows the fault is not known.
- **Bodies could gain speed by themselves** until they flew apart or vanished, the Boomer's legs above all. The second pass over a body's joints now goes the other way round, which keeps it steady ([Ours] `source/game/ragdoll.cpp`).

### A round that is lost

- **A round is lost when no person is alive any more,** even with bots still standing, as in the game ([Bin] server.dll 0x1026d7ee: its setting `allow_all_bot_survivor_team` is 0). In 1.0.0 somebody who died while playing alone lay there
  until the bots were down too, or pressed Square, which nothing on the screen said. The picture goes black over 7 s, and the round starts again. Down is not dead: the bots still help you up.
- **A dead host can no longer start the round again for everybody** by pressing Square. Only a lost round starts again.
- Players who have joined see the lost round's fade when the host's game says that it is lost. They worked it out for themselves.
- A campaign that is won can't be lost any more while the rescue flies off.

### The converter

- **It no longer runs out of memory** at "Sounds, music and voices" (issue 1). It built the whole 2.3 GB sound file in memory and needed up to 4.3 GB. Now it writes as it goes and needs 0.2 GB. The files are the same to the byte.
- A sound file appears under its name only when it is whole. When the drive is full, it says how much is free.

## 1.0.0 — the first public release: online lobbies, working elevators, much less stutter, 30 fps lock

Not run on a Vita yet. It was worked on as 0.67.0, so that number stands in the code's comments.

**To use it:** run the converter with the same output folder as before. It makes the new app (`l4d2vita-1.0.0.vpk`, beside the `l4d2vita` folder), adds the gas can's picture and puts the fog of 17 maps right. That takes a few
seconds; maps converted for 0.66.4 or later are not converted again. Copy the `l4d2vita` folder to the Vita again: what changed are the 17 `.vmap` files and the pictures. Install the app on every Vita that plays together: 1.0.0 only connects to 1.0.0.

### The download holds none of the game's pictures

- **The converter makes the app's package.** Its icon, start screen, loading screen and LiveArea come from your own copy of the game. Until now they were part of the download.
- The pictures are gone from the source code as well.

### Elevators ([Bin] server.dll, [Data])

Reported: "The survivors wont go into any elevator now apparently. C1M1 is broken now because of this", "C1M4 is broken [...] the survivors dont go into the elevator".

- **Walk blockers start open, as in the game.** The maps hold invisible boxes that close a piece of floor to the bots until something happens. We took their first state from the public SDK, where they start shut. This game's
  own code starts them open. So 283 of them in 43 maps kept bots out of places they must enter: C1M1's and C1M4's elevators among them.
- **Lifts stop where the map says.** They went by the marks on the floors; the game goes by the lift's own "top" and "bottom" and its own middle. The lifts in No Mercy 3 and 4 never moved, and bridges stopped at the wrong height.
- **No Mercy 4's lift can be entered.** The game's own fix script hangs an invisible box under that lift's floor, down the whole shaft. We left the box where it was made, so once the lift had come down, the box filled it: nobody
  could walk in, neither the bots nor the player. What the fix scripts put in people's way is now an entity like the map's own: it goes along with what it hangs on, and the scripts can switch it off or remove it. A sixth of
  these boxes are turned; they are now met where they are, not by the bounds round them. Players who joined a game have them too.
- **Doors and gates that hang on an animated part** have their collision where they are seen. It used to stay where the prop was placed. In Hard Rain 2 and 3 the lift's gates lay across its floor. It is the same for 13 models: the
  tanker and awning in C1M2, the bridge trains, the rescue helicopter, the forklift and others.
- After a blocker opens or shuts, the way to the end is worked out again three seconds later.

### Speed

Reported: "there is a tremendous amount of lag now", "The zombies count [...] stays at 32 [...] it never goes down even after killing a horde".

- **Searches for a way that does not exist cost next to nothing now.** An infected or a bot that could not reach its goal looked through the whole map, again and again: 1 to 1.5 ms each time on a fast PC, several whole
  frames on a Vita. Which parts of a map hang together is now known beforehand. In C3M1, on the PC: 1.44 ms before, 0.09 ms now for a common infected; other searches are 10 to 20% faster. 9,600 answers were compared with
  the old search: 13 differ, all of them ways of equal cost.
- **Sorting out which props are in view** looks at groups of 32 neighbours first. Looking at each one took 0.8 to 1.3 ms of every frame on a Vita (from the logs of 0.66.0); most of that should be gone. Not measured on a Vita yet.
- **Falling bodies take much less time.** On the PC one takes 100 µs a frame at 30 frames a second (160 before) and 53 µs at 60 (145 before). What stands round a body is looked up once, not up to 200 times, and a second of
  falling is worked out in the same number of steps at 30 and at 60. They fall as before. The logs of 0.66.0 have frames in which this alone took up to 85 ms on a Vita. Not measured on a Vita yet.
- **Choosing what the survivors say takes a fraction of the time.** Every remark is picked from thousands of rules. In the logs of 0.66.0 that alone made single frames 28 to 266 ms long on a Vita. A fact is now looked up once per
  question instead of once per rule. On the PC the dearest question takes 21 µs (300 before). 5,000 questions were compared with the old way: every answer is the same. Not measured on a Vita yet.
- **At most 8 dead bodies stay**, as on the Xbox 360 ([Data] `cl_ragdoll_maxcount` 8), and they fade out one after the other. There used to be up to 32, and they were still being worked on.
- **The number on the test display counts the living** (25 commons at most, and the specials). It used to count the dead as well, so it never went down. The bodies have their own number.
- **Options switches between "up to 60" and "locked at 30"** frames a second, in the main menu and the pause menu. The game remembers it. Sixty stays the goal.
- The host of a game no longer asks the system for its own address in every frame.

### The gas cans ([Bin], [Data])

Reported: "the gas cans are missing too and the hud menu showing how many cans are in the car arent showing either".

- **All 13 cans are there** in C1M4's finale (8 alone). The random draw could pick the same place twice, so some cans never came. It now goes through all places before one comes again, and is different every time the game starts.
- **The counter is on the screen**: how many cans are in the car and how many it takes. It is also there in the finales of The Passing and The Last Stand, and for players who joined.
- **A can that burned or was shot comes back** where it was made, after 20 seconds.
- **The survivors say how many are left** ("Ten to go", "One more").

### Fog ([Bin] client.dll, [Data] `HDRColorScale`)

- **No Mercy, Crash Course, Death Toll and Dead Air had fog that was far too bright.** Their maps give the fog a strength of 0.4 to 0.6, and the converter did not read it. In Death Toll's night the distance glowed bright blue.

### Rules of other modes that Campaign used by mistake ([Data])

- In about 30 maps the bots took marks of Scavenge and Survival for their own: they left the player for "battle stations" in the middle of a chapter. Survival's starting places could be picked in Campaign as well.
- The place where the map ends was wrong in six finales.

### Doors ([Bin])

- A door that meets somebody takes them along or stops, tries again after a second, and after eight tries shuts all the same.
- **A door you held up yourself turned back at once**, because "nobody" and "the player" had the same number inside the program.
- A door that opens no longer counts fog or rain as an obstacle.

### Playing together over the internet ([Ours]; docs/PLAN_multiplayer.md)

Asked for: "get online multiplayer added in [...] with p2p servers so you can start an online lobby and have people see it and join".

- **Play Online** opens a lobby that everybody who looks for a game can see. The player's own Vita is the server.
- **Play With Friends** lists the public games found, with name, campaign, difficulty, players and ping. Left and right switch to the games in the same room.
- **Quick Match** takes the best game of the mode it finds, or opens one for others to find.
- **No server of ours is needed.** The Vitas find each other in BitTorrent's public address table, then talk to each other directly. Most home routers need no setting.
- **The game asks first.** Whoever plays online shows their internet address to that table (up to about an hour) and to the players they meet. "No, only this Wi-Fi" keeps it at home.
- **The leader can change the game in the lobby.** Edit Game Settings: campaign, chapter and difficulty. Permissions: Public Game or Private Game. A private lobby is on nobody's list; friends join it by the address it shows. As in
  the game, only the leader can do this, and a LAN game's access stays as it is ([Data] gamelobby.res, gamesettings_coopedit.res, dropdownlobbygameaccess.res).
- **Everybody plays at the leader's difficulty.** Whoever joined kept the one last chosen on their own Vita: on Expert they could be hurt as on Normal.
- **When a joined game ends, the screen says why:** the connection was lost, the leader left, or the campaign isn't on this Vita. It used to end in the main menu without a word. A lobby is left as soon as its leader picks a campaign this Vita
  doesn't have ([Data] "You were removed from the lobby because the host has selected a campaign that is not installed."), and Quick Match passes over such games.
- Each row in the lobby now has the game's own tip.
- **A line in the lobby and the list** says how it goes: going online, online, a strict router, or no internet.
- **The host can send a player away** in the lobby: right, choose, Cross twice. Whoever was sent away can't come back to that lobby.
- Leaving a test build with START + SELECT tells the other players at once.
- While a map loads, each Vita says once a second that it is still there, so slow memory cards no longer end the game.
- After a chapter change a player who had joined could stand outside the new map. That is repaired.
- The Vita does not dim or go to standby in lobbies and cutscenes.
- The protocol is version 13.

### The start, for new players ([Ours])

- **When something is missing, the game says so** in the system's own window: the converted files, or `libshacccg.suprx`. It used to stay on an empty screen.
- **The test display and the test keys are only in test builds** (`-DL4D2VITA_TEST_DISPLAY=ON`). In a release nothing of them is left.
- **The controls are the Xbox 360's** ([Data] `cfg/360controller.cfg`). Circle reloads, Square uses, Triangle goes back to the last weapon, and the D-pad takes the throwable, the first aid and the pills in hand.
  Crouching is switched on and off (`toggle_duck`). New is the quick turn: half a turn in 0.35 s, the way you turned last ([Bin] client.dll 0x101364a4). The Vita has no LB, RB or pressed sticks, so the corners of its screen
  stand in for them [Ours]. The hints show the new buttons.
- **The project's own code is free software under the GNU GPL, version 3 or later** (`LICENSE`, and a notice in every source file). `THIRD_PARTY.md` lists the libraries; their licence texts are in `licenses/`.
- **After throwing or using something, what was in hand before comes back.** It used to be the pistol, even with a rifle on the back.
- **A lost round starts again by itself:** when nobody is standing, the picture goes black over 7 s and the round starts anew ([Bin] server.dll 0x102690e5). It used to wait for a button that only the test display named.

### Bots

- **In the opening room bots no longer jump from place to place** while nobody has left yet ([Bin] SurvivorCheckpointLeaving). Two rules pulled at them there: one lets them stroll, the other called them back to the player. After four
  seconds of going to and fro they counted as stuck and were moved. In the game the second rule is off until somebody leaves.
- **A bot that slips off an edge while it helps somebody up** catches hold of it, like anybody else. It used to fall to its death.
- Bots cut corners at doorways less: only five of their behaviours look far ahead.

### Checks

- **On the PC:** all 65 test suites pass, with new ones for the lobby's settings, private games and the packing of the app. The converter writes the same VPK, byte for byte, on Windows and on Linux.
- **In Vita3K**, on a PC:
  - The whole team rode the elevators in C1M1, C1M4, both Sugar Mills, The Port and No Mercy 4. In No Mercy 3 the bots had already gone past the lift, so their ride is not shown.
  - C1M4's counter went up as cans were poured, to 2 of 8.
  - Two copies of the emulator played together: the leader changed chapter, difficulty and access, the other player saw it, and both then played the chosen chapter. Quick Match, sending a player away and a chapter change worked too.
  - All 61 maps were loaded and played for at least ten seconds each, with the builds just before this one.
- **Not done:** no Vita has run this version yet, and no lobby has been opened in the real public table.

## 0.66.6 — the common infected think like the game's, rotors and glass can be seen through, steadier memory

Not run on a Vita yet.

**To use it:** install the package on every Vita that plays together: 0.66.6 only connects to 0.66.6. Maps converted for 0.66.4 or 0.66.5 stay as they are. The converter in this
package is new as well, for those who convert for the first time; whoever has converted already does not have to run it again.

### The common infected ([Bin] server.dll; docs/SPEC_infected_behaviour.md, sections 2 to 4)

Reported: "I notice the zombies cant climb over all the stuff they should be able to", "Get all the AI behavior perfect survivors and infected".

- **Their mind is the game's own set of behaviours now**, no longer rules of ours: wandering, sitting, lying, leaning on walls, turning towards what they noticed, chasing, punching, being shoved. The same goes
  for their legs: they climb ledges and cars, jump gaps, use ladders, slide along what they meet and lean into turns.
- **Who they notice:** a calm one ignores somebody who stands still more than 100 units away. It hears shots within 200 units (they used to come running from 750) and steps of somebody who runs. An alert one that
  finds nobody calms down again.
- **Whom a horde goes for:** whoever is covered in bile, else the survivor who is furthest on the way.
- **They come by several ways:** a way that is full of them already costs more. Chasers keep apart, and queue at ladders and narrow places.
- **Shoves:** a common dies from the third to sixth shove. A shoved one takes along those it bumps into. One that runs or burns knocks calm ones aside.
- **One that is after somebody covered in bile** pushes other survivors out of its way.
- They beat shut doors, planks and glass that are in their way.
- Buckshot from close by makes them stagger; it no longer counts as a shove.
- **Uncommon ones:** road crews ignore pipe bombs, mudmen run on all fours, riot police take any number of shoves.

### Things you can see through ([Data] $translucent, $additive)

Reported: the helicopters' propellers look wrong.

- **Helicopter rotors, windscreens, bottles, visors and hair** were drawn as solid plates: the part of the renderer for characters and moving props never read the mark "see-through". The rotor's picture is a blurred disc,
  nearly half of it invisible. No new conversion is needed.
- **Four materials that only darken what lies behind them** were drawn as solid pictures: the shadow over The Port 1's harbour was a white sheet over the water, and the blood stains in The Last Stand 1 had white squares
  around them ([Data] DecalModulate).

### Rescue vehicles that were missing ([Data])

- **The C-130 in Dead Air 1, the fishing boat in Death Toll 5, the tug in Hard Rain 1 and 5, and the rescue pilot in Cold Stream 4** were never drawn: a check when their files are loaded was too strict. No new conversion is needed.

### Memory ([Est] for a Vita; measured in Vita3K)

- **20 MB of graphics memory** that was reserved and never used is free now. The largest maps (The Last Stand 1) may have been short of it on a Vita, which shows as white textures.
- **The place for a map's data** (16 MB) is reserved at the start, so it no longer depends on how the memory was cut up by earlier maps. The old map is left before the next one is read.
- **When memory runs out**, sounds that are not playing are given back, and loaded again when needed, instead of a crash.
- Whole campaigns in a row stay under the heap's 128 MB: 121 MB at most.

### Broken pieces ([SDK] CBreakableProp::Break)

- **Hard Rain 3** breaks 27 windows on purpose as a round begins: 231 pieces that nobody ever sees in the game, 10 ms a frame here. Pieces nobody could notice, and those of the first second, are no longer made.
- Pieces that are made cost about half as much.

### Checks

- **On the PC:** 62 of 62 test programs. New: the infected's mind and legs, the memory given back, the pieces' lines.
- **All 61 maps were loaded and played** for at least 10 s each in Vita3K, 23 of them in rounds of up to 7 maps without a restart. No crash and no file that could not be read.
- **Pictures of 59 maps** were looked at. The harbour's white sheet was found that way.
- **The commons' part of the frame** went from 2.64 to 1.95 ms in the same round of Dead Center 2 (Vita3K).
- **Vita3K:** the crashes and frames full of stray triangles come from its OpenGL renderer; 0.66.5 has them too. With Vulkan (Configuration > Settings > GPU) none were seen. See KNOWN_ISSUES.md.
- **Not seen in play yet:** pipe bombs and bile jars as lures with the new mind (tested on the PC only), and all of it in co-op.
- **Not measured:** the frame rate on a Vita.

## 0.66.5 — quicker look-ups on the navigation mesh

No map has to be converted again if that was done for 0.66.4. Vitas that play together need the same version.
Not tried on a Vita yet.

- Bots and infected find the piece of the navigation mesh they stand on, or are nearest to, by a grid; before,
  the whole mesh was gone through each time somebody stood on a box, was in the air or planned a way. The
  answers are the same, only quicker.

## 0.66.4 — the game's own light: props, lamps, sky, fog, exposure

Not run on a Vita yet.

**To use it:** convert every map once more with the new converter (about 20 minutes on a fast PC; the other steps are skipped), copy the `l4d2vita` folder to the Vita, and install the VPK
with it. 0.66.3 cannot read the new light files, so do both. A map that is not converted again still plays, with its old look. Every Vita that plays together needs 0.66.4.

### Reddish props ([Bin] the game's shaders; docs/SPEC_light.md, sections 2 and 3)

Reported: "theres some textures that are redish for example in No Mercy theres a bedroom and the bed and tv and door are a slight reddish and thats not supposed to be like that."

- **The baked light of props was read wrongly**, in every map. The file holds display values at half brightness; we took them for linear light. Dark props came out up to 20 times too bright, and a faint
  warm light turned red.
- Props without baked light and characters are lit as in the engine: the light around them, and the lamps they can see.
- Boats, planes and some doors are lit from the place the map names for them (102 props), not from their own middle.

### Lamps that switch, blink and glow ([Bin], [SDK], [Data]; sections 4, 5 and 9)

Reported: "the light on the cars w/alarms isnt flashing either".

- **Alarm cars:** their four lights and two headlight beams flash with the alarm, and a chirp shows the lights for half a second. The glass of the lights pulses by itself every 0.8 s.
- **Lamps with a pattern or a switch** were missing on walls and floors, or always on. They now blink, fade and switch as the map says, on walls, props and characters.
- **Glows and beams** over lamps and spotlights are drawn: 1,833 glows in 56 maps, 1,119 spotlights.
- **Where the graphics chip cannot count pixels**, glows are now tested with a trace, as the game does on such machines. Vita3K is one: no glow was ever visible in it. The log says which way is used.
- **Signs, windows and lamps with light of their own** keep it in the dark.

### How bright the picture is ([Bin] client.dll; section 1)

- **The exposure follows what you look at**, by the game's own rule and each map's own limits. It was fixed for a whole map: rooms of bright maps were too dark (c1m1), night maps too bright (c11m2 was shown at 32, the
  game goes to 9 there).

### Sky and fog ([Bin]; sections 6 and 7)

- **The sky** has the game's brightness and colour. It was too bright, with false cyan in it.
- **Fog** brightens and darkens with the exposure. It was too dark on night maps.

### Colours and materials ([Bin], [SDK], [Data]; sections 8 to 12)

- **Props' own colours:** 2,572 props in 58 maps (cars, doors, shutters, tents). Parked cars get the paint the map draws by lot at the start.
- **Materials' own colours**, among them No Mercy's plaster and wallpaper (0.75) and dark brick in The Sacrifice, which was more than twice too bright.
- **Fences and railings** are cut out, not blended. Light shafts add to what is behind them.
- **Unlit pictures** (the moon, burning cities, clouds) no longer take a nearby prop's light.
- **Moving pictures:** clouds and smoke drift, police cars' lights run, TVs show their static.
- **32 props the game never draws** are gone.
- **What is attached to a car goes with it** when the car has come to rest a little off its place in the map: 29 parts in 6 maps, among them the glass and light bar of c11m2's police car, which hung over
  its doors.

### Doors ([SDK] CRotDoor::Spawn, [Data])

- **20 doors and gates stand open at the start as they should**: The Swamp 3's drawbridge (it lay down from the beginning, so its lever did nothing), gates in Dead Center 3 and 4, a refrigerator in No Mercy 1.

### Checks

- **On the PC:** 61 of 61 test programs. New: lamps (9 cases), materials' looks (15) and the exposure (6).
- **Six maps converted** (c1m1, c2m5, c7m1, c8m1, c11m2, c14m2) and photographed from 31 places in Vita3K, among them the reddish bedroom of No Mercy 1. Its bed, TV and door are grey in the TV's light now.
- **The colours are the game's formula:** the test card on that TV shows (246, 246, 147) where the formula gives (249, 247, 144).
- **The alarm car of c8m1 flashes in Vita3K:** shot at, its headlights and beams are lit for half a second of every 0.75, and its glass pulses.
- **The refrigerator of c8m1** stands open and lit.
- **Vita3K closed itself or froze** in some rounds, as with earlier versions (0xc0000374, damage to its own memory). One trigger is found: the smallest levels of long, narrow textures. In Vita3K, and only there, the app leaves
  those levels out now. At least one more trigger is left (The Last Stand 2).
- **Not seen yet:** The Swamp 3's drawbridge standing up, the lamps in co-op, and the other maps after their new conversion.
- **Not measured:** the frame rate on a Vita, what reading the exposure costs there (0.03 ms a frame on the PC), and whether the Vita counts pixels for glows. The log's line "pixel visibility" says so.

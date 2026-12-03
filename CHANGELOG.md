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

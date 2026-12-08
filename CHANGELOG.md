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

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

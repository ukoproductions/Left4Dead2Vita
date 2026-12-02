# Technical notes

## VMF (as decompiled by BSPSource 1.4.0)
- Top-level blocks: `world`, `entity`, `visgroups`, `cameras`. There is no `versioninfo`, `viewsettings` or `cordon`.
- Brush side = a plane given by three points, plus a material, `uaxis`/`vaxis` written as `[x y z offset] scale`,
  and an optional `dispinfo`. Vertices are not stored.
- `dispinfo` holds `normals`, `distances`, `alphas`, `triangle_tags` and `allowed_verts` rows. There is **no `offsets`
  block**.
- Coordinates can be fractional (for example `-3513.8799`), so use double precision when rebuilding polygons.
- The parser stores values verbatim. VMTs use raw backslashes in paths (`metal\drtrimc`), so escapes are not processed.

## Brush polygonization (`geom`)
- Outward normal of a side = `normalize(cross(p2 - p0, p1 - p0))` for its plane points
  `(p0) (p1) (p2)`. Verified on the fixture cube and on a decompiled c1m4 brush.
- Each face starts as a 65,536-unit square on its plane and is clipped by every other plane.
  Clip epsilon is 0.001 units (0.01 broke 25 brushes in the repository), weld epsilon 0.01.
- A brush is valid when it has at least 4 faces, positive divergence-theorem volume, and every
  edge is matched by a reversed edge on another face.
- Results with tool faces included, 2026-11-28:

  | Map | Brushes | Faces | Polygonize time |
  |---|---|---|---|
  | c1m1 | 3,661 | 22,314 | 19 ms |
  | c1m2 | 2,012 | 12,019 | 11 ms |
  | c1m3 | 4,114 | 24,605 | 24 ms |
  | c1m4 | 1,689 | 10,086 | 9 ms |

  All Dead Center brushes are valid. Repository-wide, 5 of 171,847 fail; see KNOWN_ISSUES.
- Region A mesh: 172 brushes, 760 faces, 867 welded vertices, 1,532 triangles (fan
  triangulation), 27 materials.
- OBJ export defaults to metres (×0.0254) and Y-up via `(x, z, -y)`, which is a rotation, so
  winding is preserved.

## Game assets (`vpk`, `gamefs`, `vmt`, `vtf`, `assets`)
- Search order comes from `left4dead2/gameinfo.txt`: `update`, `left4dead2_dlc3`, `dlc2`, `dlc1`,
  `left4dead2`, `hl2`. Each is mounted as a loose folder plus `pak01_dir.vpk`, and the first
  match wins.
- Mounting all VPK directories and resolving region A (27 materials, 26 textures at 256 px)
  takes about 1 s over `/mnt/g`.
- Resolving everything in Dead Center takes 2–3.5 s per map. All 350 materials and 334 base
  textures resolve and decode; only `dev/black_cheap` (`Black` shader) has no `$basetexture`.
- UVs: `u = (dot(P, uaxis.xyz) / uaxis.scale + uaxis.offset) / tex_w`, and likewise for v with
  `vaxis` and `tex_h`. `tex_w`/`tex_h` are the VTF mip-0 size. v runs downward (row 0 = top);
  the OBJ export writes `1 - v`.
- Visual verification (2026-11-28):
  - c1m1's "ELEVATORS" sign (`signs/hotel_sign001`) reads correctly: not mirrored, not flipped,
    and fitted to its brush.
  - Rust streaks on the rooftop parapet run downward.
  - Saferoom plywood and floors look right.
- Region A textures are only DXT1 (fmt 13) and DXT5 (fmt 15). The Vita path will keep the DXT
  blocks; PNG decoding is for previews and OBJ only.

## Runtime formats (`source/shared/vmap_format.h`)
- `.vmap` v1 is a 144-byte header followed by 16-byte-aligned sections:
  - vertices (24 B: pos f32×3, uv f32×2, normal snorm8×4)
  - uint16 indices
  - draws (material, first index, count)
  - chunks (AABB, vertex base, draw range)
  - materials, texture refs, collision brushes and planes, string table
- Coordinates are Source units, Z-up. Triangles are CCW from the front.
- UVs are in texture repeats, with v pointing down. The renderer can sample DXT data directly
  with these UVs; no flip is needed, since row 0 is the top.
- Indices are relative to `Chunk::first_vertex`. On the Vita, bind the vertex pointer at the
  chunk base, then issue one `glDrawElements` per draw.
- `.vtex` v1 is a 48-byte header followed by mips, largest first, tightly packed in **linear**
  block order (exactly as the VTF stores them). Whether GXM or vitaGL needs swizzling is decided
  in task 7.
- Converted sizes (2026-11-28, textures ≤ 512 px):

  | Region | `.vmap` | Vertices | Triangles | Draws | Chunks | Collision | `.vtex` |
  |---|---|---|---|---|---|---|---|
  | c1m1 rooftop | 101,616 B | 2,753 | 1,532 | 132 | 14 | 169 brushes / 1,033 planes | 26 files, 3.50 MB |
  | c1m4 saferoom | 21,136 B | 555 | 294 | 22 | 4 | 37 brushes / 223 planes | 10 files, 1.83 MB |

  Converting the rooftop takes about 1.2 s.

## Vita viewer skeleton (task 5)
- vitaGL init: `vglInitExtended(8 MB legacy pool, 960, 544, 16 MB RAM threshold,
  MSAA none)`.
  - The return value is *not* success: it is `GL_TRUE` only when the resolution fell back.
  - Plain `vglInit()` turns on 4× MSAA.
  - A 128 MB `_newlib_heap_size_user` override was removed while chasing this. Heap sizing is
    revisited in task 6.
- Overlay: quads are queued with horizontal runs of font pixels merged, then drawn with one
  `glDrawArrays(GL_TRIANGLES)` through vitaGL's fixed-function client arrays. The full overlay is
  about 25k vertices. The first version (`glBegin`/`glVertex` per pixel) is gone.
- On-device asset probe (Vita3K): `ux0:data/l4d2vita/maps/c1m1_rooftop.vmap` (101,616 B) read
  and validated in about 4–5 ms. Counts match the host: 2,753 verts, 1,532 tris, 14 chunks, 27
  materials, 26 textures, 169 brushes.
- Vita3K v0.2.1 measurements on this PC (2026-11-28; 4800×2720 internal resolution, with another
  game running):
  - Viewer: 21–30 fps, unaffected by overlay size or vsync.
  - The bare vitaGL clear-screen smoke test, measured in the same session: 23 fps.
  - So **Vita3K frame rate is emulator-bound here and says nothing about hardware
    performance**. (The smoke test ran at 41 fps earlier the same day.)
- Vita3K quirks:
  - Sticks centre at raw 127.
  - `vglMemFree()` returns 0 or garbage (`sceClibMspaceMallocStats` is probably not emulated).
  - The app's `log.txt` reaches the host file only when the app closes; the live log is the
    `sceClibPrintf` lines in Vita3K's log.
  - Vita3K's `config.yml` uses CRLF line endings, which the deploy script strips.

## PS Vita 1000 hardware results (task 5, 2026-11-28)
Measured on a PS Vita 1000 (HENkaku/Enso), deployed with `tools/deploy_vita.sh`. The raw log
is kept locally in `build/hwlog/log_task5.txt`.

| Measurement | PS Vita 1000 | Vita3K on this PC |
|---|---|---|
| App start to vitaGL ready | 2.96 s | 0.38 s |
| Free after init (`vglMemFree`) | VRAM 85,896 KB, RAM 61,570 KB | 0 / garbage |
| Read + validate `c1m1_rooftop.vmap` (101,616 B) | 13.2 ms | 4.7 ms |
| Vsync on, full overlay | 59.9 fps, 16.68 ms (min 16.63, max 16.73) | 21–30 fps |
| Vsync off, full overlay (~25k overlay vertices) | 175 fps, 5.71 ms | — |
| Vsync off, minimal overlay | ~662 fps, 1.51 ms (one 5 s window) | — |
| START+SELECT exit | clean after 43,403 frames | clean |

Notes:
- Frame pacing with vsync is extremely stable: ±0.05 ms over minutes.
- The empty-frame cost is about 1.5 ms; the full overlay adds about 4.2 ms.
- The map loads with every count identical to the host: 2,753 verts, 1,532 tris, 14 chunks,
  27 materials, 26 textures, 169 brushes. So the converter → `.vmap` → Vita reader path is
  verified on hardware.
- 61.6 MB is what vitaGL's RAM pool reports as free. The newlib heap is separate and still at the
  vitasdk default; size it in task 6 once textures are uploaded.

## PS Vita 1000 hardware results (task 6, 2026-11-28)
Untextured world, 960×544, no MSAA, compact overlay. Raw log in `build/hwlog/log_task6.txt`.

| Measurement | c1m1 rooftop | c1m4 saferoom |
|---|---|---|
| Vsync on | 59.9 fps, 16.68 ms (±0.1) throughout | 59.9 fps |
| Vsync off, GPU-bound frame | 2.29–2.39 ms (418–436 fps) | 1.95–2.01 ms (497–514 fps) |
| CPU per frame (cull + submit + overlay) | 1.35–1.84 ms | 1.27–1.40 ms |
| Visible | 1–14 of 14 chunks, up to 132 draws / 1,532 tris | 2–4 of 4 chunks, up to 22 draws / 294 tris |
| Read + validate / GPU upload | 10.8 ms / 0.96 ms | 18.2 ms / 8.5 ms |

- Startup: vitaGL ready in 2.83 s. World CG shaders compile at runtime in 0.42 s (Vita3K:
  1.36 s).
- Free VRAM: 83,720 KB after init, 83,135 KB after loading the rooftop (geometry is 72 KB).
- All shading modes, map switching (D-pad), spawn reset, vsync toggle and exit worked.
  18,134 frames in 164 s with no errors in the log.
- Conclusion: brush geometry at this scale is nowhere near the budget. The next costs will
  come from textures (task 7), the overlay (about 4 ms in full mode) and, later, props and
  larger regions.

## PS Vita 1000 hardware results (task 7, 2026-11-28)
DXT-textured world, 960×544, no MSAA. Raw logs are in `build/hwlog/log_task7*.txt`.

| Measurement | c1m1 rooftop | c1m4 saferoom |
|---|---|---|
| Texture load: per-level GL path + `sceGxmTransferFinish` per level | 19.6 s | 11.7 s |
| Texture load: **swizzled full-chain path** (read + swizzle + setup) | **1.37 s** | **0.36 s** |
| Swizzle + `vglSetupTexture` per 512² texture | 0.1–1.0 ms | |
| Texture VRAM | 3,585 KB (26 textures) | 1,877 KB (10) |
| Vsync on | 59.9 fps locked | 59.9 fps locked |
| Vsync off, textured (untextured: 2.3 / 2.0 ms) | 3.6–6.9 ms (view-dependent) | 3.8 (nearest) – 4.4 ms (trilinear) |
| CPU per frame, compact / full overlay | 2.0–2.4 ms | 1.6 / 4.6 ms |

- With the fast path, texture loading is dominated by reading 26 separate files from the memory
  card (about 50 ms each). Packing a map's textures into one file is the obvious next step.
- Textures cost about 1.5–4.5 ms of GPU time per frame in these scenes. It depends heavily on
  view, which points to fill rate and texture fetch.

### vitaGL texture uploads: what we learned
- `glCompressedTexImage2D` accepts **linear** BC blocks and swizzles them itself, so `.vtex`
  stays linear.
- For power-of-two BC levels, vitaGL copies with an **asynchronous** `sceGxmTransferCopy`
  (block width `w/4`, so levels under 4 px copy nothing). Uploading level n ≥ 1 then calls
  `vgl_realloc` on the texture buffer.
- On hardware this crashed in `sceClibMspaceRealloc` on the first texture. The dump showed
  `0xaaaaaaba` in r1/r3 and the call chain `TextureCache::load` → `glCompressedTexImage2D` →
  `gpu_alloc_compressed_texture` (line 710, the realloc). Our reading: a pending GPU copy writes
  into the block the realloc just freed. This is not proven, but consistent with every
  observation: it never happens in Vita3K (synchronous transfers), and calling
  `sceGxmTransferFinish` after each level made it stop.
- Fast path: the swizzled BC mip chain has exactly the `.vtex` layout (levels back to back,
  `ceil(w/4)·ceil(h/4)·8` or `·16` bytes each). Allocate once, CPU-swizzle every level with
  vitaGL's own `SwizzleTexData64Bpp` (DXT1) / `SwizzleTexData128Bpp` (DXT3/5), with sizes in
  blocks and tile = min(po2 width, po2 height) in blocks. Then call `vglSetupTexture(...,
  SCE_GXM_TEXTURE_SWIZZLED, w, h, mips)` after setting the sampler state (the mip count is only
  applied if the min filter uses mipmaps). This keeps all levels down to 1×1, and the images
  were identical to the per-level path in Vita3K and on hardware.

## PS Vita 1000 hardware results (task 8, 2026-12-01)
Raw logs are in `build/hwlog/log_task8*.txt`. Vsync on: 59.9 fps locked throughout.

| Vsync off, trilinear | Frame time | Notes |
|---|---|---|
| c1m4 saferoom (no blending, 1 program) | 3.4–4.35 ms | Task 7: 4.4–4.6 ms |
| c1m1 rooftop, spawn view | 6.0 ms | 1,362 tris, 13 program switches |
| c1m1 rooftop, looking down at the blended roof | 8.5–11.4 ms | Two texture fetches over most of the screen |
| c2m1 highway start (terrain, 5 blended + 1 alphatest material) | 3.5–8.5 ms | 18–28 of 65 chunks, ~700–950 tris |

- Shader compilation at startup: 0.91 s for both programs (0.49 s for one).
- Texture load: 0.89–0.94 s for the rooftop (27 textures), 0.34–0.35 s for the saferoom and the
  highway.

## Displacements (task 8)
- The base face corner nearest `startposition` is c0, in winding order.
  - Row i interpolates c0→c1 (left edge) and c3→c2 (right edge); column j interpolates between
    them.
  - VMF `[row r][column c]` feeds vertex (i = c, j = r).
- Verification:
  - **Seam continuity:** c1m2 186/187, c1m1 40/41, c2m1 369/370, c5m3 1,614/1,676 shared edges
    coincide (transposed mapping: c5m3 73/386).
  - **Against compiled data:** VMF distances and alphas are stored in the same order as BSP
    `LUMP_DISP_VERTS` (c1m4 19/19, c2m1 299/326; see the research report), so the VMF is a
    faithful source.
- Texture coordinates come from the undisplaced grid. Blend factor: 0 = `$basetexture`,
  1 = `$basetexture2`.
- **CG compiler quirk (libshacccg):** `lerp(tex2D(a, uv), tex2D(b, uv), f)` as one nested
  expression fails to compile with an empty log. The same code with each sample in a temporary
  compiles. A `float3` TEXCOORD0 packing uv+blend also failed, so the blend uses a separate
  `float` TEXCOORD1.

## Prototype regions (see `docs/AUDIT_001_environment.md` section 3)
- A: `c1m1_hotel_d.vmf`, box `0,5000,2780 → 1300,6400,3050`. 172 solids, 760 visible sides, 27 materials.
  This is the hotel **rooftop** start area (survivor spawn ~`540 5560 2848`, facing yaw ~172).
- B: `c1m4_atrium_d.vmf`, box `-2400,-5000,450 → -1700,-4300,800`. 37 solids, 146 visible sides, 10 materials.

## Performance baseline (host, WSL)
- `vmfinfo` on `c1m3_mall_d.vmf` (10 MB, 357k nodes): parse ~35 ms, model load ~41 ms.
- All 62 repository VMFs parse with 0 warnings in about 5 s total.

## Vita build
- Link order for vitaGL apps:
  ```
  -lvitaGL -lvitashark -lSceShaccCgExt -lmathneon -ltaihen_stub -lSceShaccCg_stub -lSceKernelDmacMgr_stub
  -lSceGxm_stub -lSceDisplay_stub -lSceCtrl_stub -lSceAppMgr_stub -lSceCommonDialog_stub -lSceLibKernel_stub
  -lSceSysmodule_stub -lSceIofilemgr_stub -lstdc++ -lm -lc
  ```
- `libSceKernelModuleMgr_stub` is not in this VitaSDK and is not needed.

## Vita3K testing
- Vita3K is at `K:\Emulators\vita 3k`. Its data (pref-path) is `K:/Roms/Sony PS Vita`, which already
  contains firmware and `ur0/data/libshacccg.suprx`.
- Install and run a VPK from WSL:
  ```
  cd "/mnt/k/Emulators/vita 3k" && ./Vita3K.exe "$(wslpath -w build/smoketest/vitagl_smoketest.vpk)"
  ```
  `-r LFDV00001` runs an already-installed title.
- The log is `K:\Emulators\vita 3k\vita3k.log` (log-level 0 = trace). The on-disk file lags behind
  the in-app log panel.
- Default keyboard mapping: START is Enter.

## Collision and movement (task 9)

- **Data source:** the compiled BSP, not the VMF. vbsp adds bevel planes, which keep the box
  sweep from snagging on brush edges, and the BSP stores the final contents (playerclip etc.).
  - Our local BSPs match Tsuey's manifest (MD5).
  - Every world brush has its 6 axial planes, so brush AABBs come from those. Polygonizing BSP
    brushes is not needed and fails on some near-duplicate float planes.
- **Contents kept:**
  - SOLID, WINDOW, GRATE, WATER, MOVEABLE, PLAYERCLIP, MONSTERCLIP and LADDER.
  - The player uses `MASK_PLAYERSOLID` = SOLID|WINDOW|GRATE|PLAYERCLIP|MOVEABLE.
- **Trace:**
  - Each plane is pushed out by the box support (corner furthest against the normal), and the
    origin segment is then clipped. This is the classic Quake/Source method.
  - The epsilon is 1/32 unit.
  - The broadphase is a 256-unit uniform grid (CSR arrays) with per-brush stamps, so no brush is
    tested twice per trace.
- **Movement:** Source-like.
  - Ground and air acceleration, then a slide move (4 bumps, crease handling).
  - Stair stepping: compare a plain move against up 18 / move / down, and keep whichever goes
    further.
  - Gravity is applied half before and half after the air move.
- **Cost:** movement takes 0.016–0.157 ms per frame on PS Vita 1000 (logged as `move` in the perf
  line). The collision grid builds in 0.15–4.4 ms per map.
- **Player clips** (`CONTENTS_PLAYERCLIP`) are left out of the walk mask by default (L toggles them). They
  bound the play area and back props, and we draw no props, so they look like invisible walls.

## Performance pass (task 10, PS Vita 1000, 2026-12-01)

Method: `tools/bench/task10.txt` copied to `ux0:data/l4d2vita/bench.txt`.
- Each run uses 9 fixed views and, per config, 45 warm-up + 180 measured frames.
- vsync is off, and frame time is the time between frame starts.
- Run 1: compact overlay with the old text renderer.
- Run 2: the new text renderer.

Average frame time in ms ("old" = pre-task-10 shaders, "new" = shader split, both with the
compact overlay; run 2):

| View | old | new | new, no overlay | new, untextured, no overlay |
|---|---|---|---|---|
| rooftop spawn | 4.61 | 2.10 | 1.95 | 1.78 |
| rooftop, blended roof looking down | 11.01 | 3.99 | 3.90 | 2.02 |
| rooftop, roof edge | 8.44 | 3.37 | 3.29 | 1.93 |
| rooftop, north side | 5.11 | 2.30 | 2.12 | 1.64 |
| saferoom spawn | 4.33 | 1.85 | 1.74 | 1.67 |
| saferoom, across | 3.72 | 1.82 | 1.67 | 1.61 |
| highway spawn | 5.25 | 3.03 | 2.94 | 1.68 |
| highway, high over terrain | 7.67 | 4.13 | 4.03 | 1.74 |
| highway, low across terrain | 7.02 | 3.86 | 3.77 | 1.89 |

Findings:
- **`discard` anywhere in a fragment program is expensive on this GPU**, even when it sits behind
  a uniform that is false. The PowerVR GPU treats every draw using such a program as
  punch-through, which loses hidden-surface removal. Keep `discard` in separate programs, used
  only by alpha-tested materials, and draw them after opaque geometry.
- **Front-to-back sorting: no effect** (run 1, all views within noise). The tile-based GPU
  already removes hidden surfaces for opaque draws.
- **CPU per frame** after the changes, without the overlay: 0.25–0.9 ms. World submission is
  0.16–0.85 ms for 20–127 draws, so about 6–7 µs per draw.
  - Overlay: compact 0.5 ms, full 2.0 ms (was about 1–1.5 and 4 ms).
- **Remaining cost is texture sampling** (textured vs untextured: up to +2 ms on blended terrain)
  plus a fixed floor of about 1.6 ms (clear, fill, swap).
  - Every view is now under 4.2 ms against the 16.7 ms budget at 60 Hz, which leaves room for
    props and larger regions.
- **Isolated hitches:** single frames up to 9–17 ms appear occasionally (max column), with
  averages unaffected. Cause not investigated.

## Props and the vitaGL 16-bit attribute offset (task 11b)

- **Props** come from VMF `prop_*` entities (static, dynamic, physics, doors).
  - They are read from `.mdl` v49, `.vvd` v4 and `.dx90.vtx` v7 (LOD0, body part sub-model 0)
    and baked into the map at their placed origin and angles.
  - Props with `StartDisabled 1` are skipped.
  - VTX strip and strip-group sizes (25/27 or 33/35 bytes) are detected per file by validating
    every offset.
  - Across all 553 prop models of c1m1, c1m4 and c2m1: 0 load failures, and 97.7% of
    triangles agree with their vertex normals after flipping Source's clockwise winding.
- **vitaGL limit: one VBO shared by all chunks broke rendering.** For an indexed draw whose
  attributes come from one VBO in one interleaved block, vitaGL writes the attribute's full
  byte offset into `SceGxmVertexAttribute::offset`, which is 16 bits
  (`custom_shaders.c`, `handle_packed_vbo_attrib`).
  - Chunks starting past 64 KB in the shared VBO read the wrong vertices: "exploding"
    triangles in Vita3K and on hardware.
  - It never showed before props because the largest world VBO was 72 KB.
  - Fix: one VBO per chunk, so attribute offsets are 0/12/20.
  - Rule: never rely on vertex attribute offsets of 64 KB or more with vitaGL.

## Fog (task 13a)

- **Source data:** `env_fog_controller` (fogcolor, fogstart, fogend, fogmaxdensity, farz,
  spawnflags 1 = master); `fog_volume` brush entities name a controller (`FogName`) for their
  volume, `StartDisabled 1` until triggered. Linear fog: clamp((d - start) / (end - start)) *
  max density, blended toward the gamma-space colour.
- **Vita cost:** every fragment instruction costs about 0.3-0.5 ms at 960x544 with overdraw,
  and every extra varying costs about 1-2 ms on the 200-300k-triangle highway views. Fog
  therefore has its own program set (fog off pays nothing) and rides in `vColor.a`, which is
  free in the textured view. See CHANGELOG 13a for the four measured variants.

## Lightmaps (task 12)

- **Data:** retail L4D2 maps ship HDR lighting only: `LIGHTING` (8) is empty, while
  `LIGHTING_HDR` (53) and `FACES_HDR` (58) are present.
  - Samples are ColorRGBExp32: linear = c * 2^exp / 255.
  - Bumped faces (`SURF_BUMPLIGHT`) store 4 pages per style; page 0 (flat) is used.
- **Mapping:** luxel s = dot(P, lightmapVecs[0].xyz) + lightmapVecs[0].w - LightmapTextureMinsInLuxels[0].
  Samples are (size + 1) per axis. Both the texture and the lightmap mappings are planar, so they
  stay valid on polygons clipped to the region.
- **Winding:** vbsp writes face windings clockwise seen from the front. The `side` byte of dface
  is not reliable for this (42% of c1m4 world faces disagree with their winding; the winding is
  right).
- **Brightness:** the lightmaps are dark (c1m4 saferoom: median 0.005, 90th percentile 0.026),
  and the game relies on auto exposure. The converter picks a fixed exposure per region:
  90th percentile -> 0.6 linear, clamped 1-32x (rooftop 1.5x, saferoom 23x, highway 14x).
- **Pakfile:** stored zip (method 0) with about 1,700 entries per map:
  - cubemap-patched VMTs (`patch` + `include`) and their cubemap VTFs;
  - `sp_hdr_N.vhv` static prop vertex lighting, for stage 3.
- **Displacement lightmaps** are laid out over the displacement grid, not by the face's lightmap
  vectors:
  - c0 is the base corner nearest the dispinfo start position; u runs along c0->c1 and v along
    c0->c3.
  - luxel s = v * lm_size[0], t = u * lm_size[1].
  - Verified by lighting continuity between neighbouring displacements (see CHANGELOG 12b).
- **Prop lighting:**
  - `sp_hdr_N.vhv` (pakfile): a 40-byte header (version 2, checksum, flags, vertexSize 4,
    vertexCount, numMeshes, 4 unused), then numMeshes x {lod, vertexCount, offset, 4 unused},
    then 4-byte colours in **B G R A** order (linear, 0..255 ~ lightmap linear).
  - The colours are indexed by **hardware vertex** (VTX strip-group order: strip-group base +
    index in the strip group's vertex list), one stream per LOD 0 mesh, so they must be looked
    up per triangle corner. The LOD 0 count is smaller than the model's vertex count (c2m1
    semi trailer: 3685 vs 4589); reading by model vertex gives streaks.
  - Baked colours read brighter than the lightmaps around them (c2m1 open moonlight: 2.75x at
    equal orientation; cause unknown). The converter scales them per region against nearby lit
    ground (`Lighting::calibrate_baked`).
  - Dark colours are quantised coarsely per channel; below ~24/255 the converter keeps only the
    brightness and uses the prop's average hue.
  - Static props without one, and all non-static props, are lit by the leaf ambient cube
    (c * 2^exp, no /255), scaled per region (see CHANGELOG 12c).
- **Vita cost:** see CHANGELOG 12a and 12c. Lit shaders must not fetch attributes they do not use. Never make unlit draws pay for the lightmap (attribute,
  varying, sample); keep separate programs.

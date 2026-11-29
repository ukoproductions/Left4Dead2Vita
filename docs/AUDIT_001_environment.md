# Audit 001: Environment, data and architecture

Date: 2026-11-28. Scope: a read-only audit. No dependencies were installed and no project code was written.

Legend: **[tested]** means I ran it in this session. **[inspected]** means I read the files or data directly. **[proposal]** and **[unverified]** are as labeled.

---

## 1. Environment audit

### 1.1 Project tree [inspected]

```
~/projects/L4D2-Vita/
  ARCHITECTURE.md CHANGELOG.md KNOWN_ISSUES.md README.md ROADMAP.md TECHNICAL_NOTES.md   (all 0 bytes)
  assets/ build/ docs/ maps/ source/ tests/ tools/                                      (all empty)
  git/ init/ mkdir/                                                                     (empty; probably left over from a mistyped shell command)
  third_party/left4dead2_decompiled_maps/                                               (426 MB, git clone)
```

- The project root is **not a git repository**.
- `git/`, `init/` and `mkdir/` look like accidents, maybe from something like `mkdir ... git init`. I suggest deleting them once you confirm.
- `third_party/left4dead2_decompiled_maps` is a clone of `https://github.com/spumer/left_4_dead_2__decompiled_maps.git` at HEAD `1287304 "The Last Stand Update (2.2.0.3)"`. It holds 62 VMFs, all decompiled by **BSPSource v1.4.0**.

### 1.2 VitaSDK [tested]

| Item | Result |
|---|---|
| Install path | `~/vitasdk` (`/usr/local/vitasdk` also exists but is **empty**, a harmless leftover) |
| Version | `vitasdk-core-2026.08.1-1`, built 2026-08-25, channel `2026.08` |
| Compiler | `arm-vita-eabi-gcc` / `g++` **15.2.0** |
| Tools | `vita-elf-create`, `vita-make-fself`, `vita-mksfoex`, `vita-pack-vpk`, `vita-elf-export`, `vita-libs-gen(-2)`, `vita-nid-check`, `psp2rela`, `vdpm`, `vita-makepkg` |
| CMake support | `~/vitasdk/share/vita.cmake`, `~/vitasdk/share/vita.toolchain.cmake` present |
| Installed packages | `vitasdk-core`, `vdpm-0.1.3`, **`sdl2-2.32.8`** and nothing else (no vitaGL, zlib, libpng, etc.) |
| `$VITASDK` | Set in `~/.bashrc:118` but **empty in non-interactive shells**. Build scripts must not rely on it. Move the export to `~/.profile`, or pass the toolchain path explicitly. |

**Build test [tested]:** I built a minimal C program that includes `psp2/gxm.h` and links `SceGxm_stub` and `SceDisplay_stub`. It used CMake and `vita.cmake` and produced `vitatest.self` (22 KB) and `vitatest.vpk` (18 KB). This was in the session scratchpad, not the project. The toolchain, SELF signing and VPK packing all work. **It has not been run on a Vita or in Vita3K.**

### 1.3 Host tooling [tested]

`gcc`/`g++` 15.2.0 (Ubuntu), `cmake` 4.2.3, `make`, `git`, `python3` 3.14.4. That is enough for a native C++ host converter, with nothing extra to install.

### 1.4 Local Left 4 Dead 2 install [inspected]

- Steam library: `G:\SteamLibrary`, i.e. `/mnt/g/SteamLibrary/steamapps/common/Left 4 Dead 2` (app 550, buildid 23990068, ~14.9 GB).
- Search order from `left4dead2/gameinfo.txt`: `update` → `left4dead2_dlc3` → `left4dead2_dlc2` → `left4dead2_dlc1` → `left4dead2` → `hl2`.
- VPK directory files (all VPK **v1**) read with my own parser:

| Dir | Entries | Notes |
|---|---|---|
| `left4dead2/pak01_dir.vpk` | 22,273 | 4,645 vmt / 3,932 vtf / 3,333 mdl |
| `update/pak01_dir.vpk` | 3,634 | overrides; must be searched first |
| `left4dead2_dlc1..3` | 1,302 / 6,036 / 6,918 | |

- **Loose compiled maps exist:** `left4dead2/maps/c1m1_hotel.bsp` (32.8 MB), `c1m2_streets.bsp`, `c1m3_mall.bsp`, `c1m4_atrium.bsp`, plus `.nav` files.
- `update/maps/` holds lump patch files such as `c1m1_hotel_l_0.lmp` and `c1m4_atrium_{h,l,s}_0.lmp`. These override BSP lumps (usually entities) at load time.
- `c1m1_hotel.bsp` header: `VBSP` version **21**. The LDR lighting lump (8) is **0 bytes**; only **HDR lightmaps** exist (lump 53, 8.7 MB). The PAKFILE lump (40, 15.6 MB zip) holds 1,331 `.vhv` static-prop vertex-lighting files, 217 vmt and 170 vtf (cubemap-patched materials).

---

## 2. VMF format and geometry [inspected]

KeyValues text: `name { "key" "value" ... child { } }`. Keys and child names repeat (many `side` and `solid` blocks), so a parser must keep **ordered multimaps**. Top-level blocks in these files are only `world`, `entity`, `visgroups` and `cameras`. BSPSource leaves out `versioninfo`, `viewsettings` and `cordon`.

**Brush (`solid`)** = a convex volume defined by N `side` blocks:

```
side {
  "plane"    "(x0 y0 z0) (x1 y1 z1) (x2 y2 z2)"   three points on the face plane
  "material" "concrete/concrete_floor_10"           path under materials/, no extension
  "uaxis"    "[ux uy uz uoffset] uscale"
  "vaxis"    "[vx vy vz voffset] vscale"
  "lightmapscale" "16"   "smoothing_groups" "0"
  dispinfo { ... }   optional, makes this face a displacement
}
```

- **Vertices are not stored.** Each face polygon must be rebuilt by intersecting the side planes: start from a large quad on each plane and clip it by every other plane of the brush. Decompiled coordinates are fractional (for example `-3513.8799`), so use double precision, an epsilon around 0.01 and vertex welding.
- **Plane normal:** taken from the cross product of the three points. The winding convention has to be confirmed by a unit test on a known axis-aligned brush. I have not tested it yet.
- **Texture coordinates:** `u = (dot(P, uaxis.xyz) / uscale + uoffset) / texWidth`, and the same for v. This needs each texture's pixel size, which comes from the VTF, so UV generation depends on the game install.
- **Displacements (`dispinfo`):** `power` 2, 3 or 4 gives a (2^p+1)² vertex grid built over the 4-sided base face from `startposition`. Each vertex is moved by `normals[row][col] * distances[row][col]` (plus `elevation`). `alphas` (0–255) drive the two-texture blend for `WorldVertexTransition` materials. The BSPSource output in this repo has **no `offsets` block**.
- **Units and axes:** 1 unit = 1 inch, Z-up, right-handed. The player hull is 32×32×72.
- **Brush entities that matter for static geometry:** `func_detail` (merge into the world), `func_brush`, `func_breakable`, `func_door` (show static for now), `func_illusionary`.
- **Tool materials:**
  - `tools/toolsnodraw`: not rendered, but solid for collision.
  - `tools/toolsclip`, `toolsplayerclip`: collision only.
  - `tools/toolsskybox`: sky.
  - `toolstrigger`, `toolsareaportal`, `toolshint`, `toolsskip`, `toolsinvisibleladder`: ignore.
- **Not in the VMF:** lightmaps, vis/PVS, static prop geometry (only `prop_static` entities with `model`, `origin` and `angles`), and texture data.

### 2.1 Dead Center statistics [tested with my Python analyzer]

| Map | World solids | World sides | Disp. | Entity-brush solids | Entities | prop_static | Unique materials |
|---|---|---|---|---|---|---|---|
| c1m1_hotel | 2,728 | 16,578 | 43 | 1,161 | 4,074 | 1,748 | 100 |
| c1m2_streets | 1,208 | 7,198 | 169 | 1,148 | 3,957 | 2,193 | 114 |
| c1m3_mall | 1,609 | 9,710 | 38 | 2,632 | 6,514 | 4,089 | 87 |
| c1m4_atrium | 791 | 4,753 | 19 | 966 | 2,347 | 1,166 | 69 |

World bounds include the 3D skybox area near `sky_camera` (c1m1: `8053 12657 -1008`), so they are much larger than the playable space.

---

## 3. Prototype map section

Regions were chosen by brush centroid inside an axis-aligned box. I measured these numbers but have **not looked at the regions visually**. The boxes are approximate and may cut through rooms.

| Candidate | Box (min → max) | Solids | Visible sides | Disp. | Materials | Props |
|---|---|---|---|---|---|---|
| **A. c1m1 intro floor** (survivor start, ~z 2848) | `0,5000,2780 → 1300,6400,3050` | 172 (137 world + 35 func_detail) | 760 | 6 | 27 | 148 (57 models) |
| A-wide: c1m1 intro floor, wider | `-400,4800,2780 → 1900,6800,3050` | 290 | 1,266 | 12 | 31 | 193 |
| **B. c1m4 starting saferoom** | `-2400,-5000,450 → -1700,-4300,800` | 37 | 146 | 0 | 10 | 37 |
| c1m4 atrium core | `-6500,-5600,-400 → -1500,-1500,1200` | 1,626 | 5,373 | 3 | 53 | 1,288 |

**Recommendation:**
- Use **B (c1m4 saferoom)** as the regression fixture: it is tiny and has no displacements.
- Use **A (c1m1 intro floor)** as the first real prototype target. It is where Dead Center starts and it includes a few displacements.
  - *Correction (2026-11-28, from `vmf2obj` previews):* this region is the hotel **rooftop**, open to the sky, not an interior bounded by floors and ceilings.
- **Caveat:** about 20% of what you see there is props (148 of them). Brush-only rendering will look bare until MDL support arrives.

### 3.1 Materials for region A [tested: resolved through the real VPKs]

All 27 non-tool materials resolved, with none missing. Every one came from `left4dead2/pak01_*.vpk`:

- Shaders: 26 × `LightmappedGeneric`, 1 × `WorldVertexTransition` (`buildings/blend_roof_01`).
- 35 unique VTF textures, at most 512×512. Formats are only **13 (DXT1)** and **15 (DXT5)**, used for base maps and bump/ssbump.
- Base-texture memory estimate: 35 × ~170 KB (DXT1 512² with mips) ≈ **6 MB**. Dropping the top mip gives ≈ 1.5 MB.
- The Vita GPU supports BC1–BC3 (UBC1–3) natively, so the DXT blocks can be **passed through without recompression**. Required layout or swizzle is **[unverified]**.

---

## 4. Additional data needed from the L4D2 install

| Data | Source | Needed for |
|---|---|---|
| `.vmt` material scripts | VPKs (search order in §1.4), and the BSP PAKFILE for cubemap-patched variants | texture name, shader, `$translucent`/`$alphatest`, `$basetexture2` |
| `.vtf` textures | same | texture size for UVs, DXT pixel data |
| Skybox `materials/skybox/sky_l4d_c1_1_hdr{up,dn,lf,rt,ft,bk}.vmt` | VPK | 2D skybox (later) |
| `.mdl` / `.vvd` / `.vtx` (+`.phy`) | VPK | static props (later milestone) |
| `maps/*.bsp` lumps 53, 58, 26/33, 35, 40 | `left4dead2/maps/` (+ `update/maps/*.lmp`) | baked HDR lightmaps, compiled displacements, static prop list and lighting, packed materials (later milestone) |

Legal note: these are Valve's copyrighted assets. The pipeline should read them from your own install at build time. Converted output (`assets/`, `build/`) must stay out of git and must never be redistributed.

---

## 5. Missing dependencies

### Required now
- **None** for the first coding task, which is host-only C++.

### Required for the Vita viewer (needs approval before installing)
1. **vitaGL**: `vdpm vitaGL`. I expect this to pull vitaShaRK, SceShaccCgExt and mathneon; I have not checked the actual dependency list. GameBrew lists vitaGL and vitaShaRK as LGPL-3.0, but that listing dates from 2020, so check the current LICENSE files.
2. **On the device: `libshacccg.suprx`** in `ur0:data/`, extracted from the PSM runtime (for example with ShaRKF00D). vitaGL needs it to compile shaders at runtime. It is a Sony binary and must not be redistributed.
3. **On the device: a HENkaku/Enso-capable Vita with VitaShell.** vitacompanion is optional, for FTP and command-based fast deploy. I don't yet know your device situation.

### Optional
- **Vita3K** emulator on Windows, for quick iteration. It does not replace testing on hardware.
- **Blender** on Windows, to inspect the OBJ files the converter can export for debugging.
- **sourcepp** (MIT, C++20; vpkpp/vtfpp/bsppp/mdlpp). Worth adding when we reach MDL and BSP; not needed for VPK/VTF, which are simple and already proven readable.
- **bcdec** (single-header BC1/BC3 decoder), only for writing PNG previews into OBJ debug exports.

### Housekeeping
- `git init` at the project root, plus a `.gitignore` covering `build/`, `assets/converted/`, `*.vpk`, `*.self`, `eboot.bin`.
- Delete the stray `git/`, `init/`, `mkdir/` folders. Delete the empty `/usr/local/vitasdk` if you like.
- Make `VITASDK` available in non-interactive shells.

---

## 6. Libraries considered

| Need | Choice | Rationale |
|---|---|---|
| KeyValues / VMF / VMT parsing | **Own tokenizer** (~200 LOC C++) | VMF needs ordered multimaps and must handle a 12 MB file quickly. My Python prototype already parses every Dead Center map. ValveFileVDF (header-only) is the fallback. |
| Brush → polygon | **Own** (plane clipping, double precision) | The algorithm is small and well known. Don't copy Source SDK or GPL q3map code. |
| VPK v1 read | **Own** (~150 LOC), sourcepp `vpkpp` later | The format is trivial; I already read every L4D2 `pak01_dir.vpk` with a Python version. |
| VTF read | **Own** for 7.x header + DXT mips, sourcepp `vtfpp` as fallback | We only need DXT1/DXT5 pass-through and the dimensions. |
| MDL/VVD/VTX | sourcepp `mdlpp` (later) | Complex format; worth a library. |
| BSP lumps | sourcepp `bsppp` or own reader (later) | Needed for lightmaps. |
| Math (host and Vita) | Own minimal vec3/mat4 header, or HandmadeMath / cglm | Keeps the dependency surface small. |
| Vita graphics | **vitaGL** (§7) | |
| Vita input | `sceCtrl` / `sceTouch` directly | SDL2 is installed but not needed. |

---

## 7. Proposed architecture [proposal]

There are two halves:
1. A **host converter** does all the heavy work on the PC.
2. A **thin Vita runtime** only loads GPU-ready blobs.

```
 PC (WSL, g++ 15, CMake)                                  Vita (arm-vita-eabi-g++ 15, vita.cmake)
 ─────────────────────────                                ─────────────────────────────────────
 tools/l4d2conv                                          source/
  kv/       KeyValues tokenizer + tree                    platform/   sceCtrl input, timing, file I/O, logging
  vmf/      VMF model: solids, sides, dispinfo, ents      render/     IRenderer (vitaGL backend first;
  geom/     brush clipping, displacement tessellation                 raw GXM backend possible later)
  assets/   VPK reader, VMT resolver, VTF reader            map/        .vmap loader, chunks, frustum culling
  export/   .vmap / .vtex writer, OBJ debug export         camera/     free-fly first-person camera
                                                           collision/  AABB vs convex brushes, slide + step
 shared/format/vmap.h  ← one header, used by both sides (fixed-size little-endian structs, versioned)
```

**Runtime asset formats (custom, little-endian, versioned):**
- `.vmap`: header, then:
  - material table (index into a texture list, plus flags: opaque, alphatest, translucent, blend2, sky)
  - vertex buffer: `float3 pos`, `float2 uv0`, `int8x4 normal`; later `float2 uvLightmap` and `uint8 blendAlpha`
  - `uint16` index buffers per chunk
  - chunk list: AABB + draw ranges grouped by material
  - collision brush list: planes + AABB, inside a uniform grid or BVH
  - spawn point
- `.vtex`: width, height, format (DXT1/DXT5), mip count, then the raw block data for each mip. It is written in whatever layout the GPU path needs, so the Vita does no transcoding.

**Rendering (milestone scope):**
- 960×544, aim for a stable 30 fps first.
- Static VBOs/IBOs uploaded once. Draws are sorted opaque → alphatest → translucent, batched per material per chunk.
- Chunks are about 512-unit cells, culled with the camera frustum.
- Shading starts unlit with a fake directional term from face normals. Baked lightmaps come later and require moving geometry onto BSP faces (§8, decision point).
- Linear distance fog hides the far plane.

**Why vitaGL first:**
- Raw GXM needs precompiled `.gxp` shaders. VitaSDK has no free offline shader compiler; Sony's `psp2cgc` is not legally available. In practice, both paths end up relying on SceShaccCg on the device.
- vitaGL also handles GXM memory, display queues and the GL state model, which saves a lot of work.
- To keep the option of moving to raw GXM later (for performance), the renderer sits behind a small interface.

**Memory budget (Vita: 512 MB RAM, 128 MB CDRAM):** region A should come to under 10 MB of geometry and textures together, which leaves plenty of headroom.

**Language:** C++17 compiled with `-fno-exceptions -fno-rtti` on Vita, so the format header and math code can be shared with the host tool.

---

## 8. Map conversion pipeline [proposal]

```
VMF (third_party/…/c1m1_hotel_d.vmf)
 │ 1  parse KeyValues → tree
 │ 2  collect solids: world + func_detail (+ func_brush/breakable/door as static)
 │ 3  region filter: bbox or visgroup (CLI: --bbox x0,y0,z0,x1,y1,z1)
 │ 4  classify each side → render | sky | collision-only | ignore (tool material table)
 │ 5  polygonize brushes (plane clipping), weld vertices, drop degenerate polygons
 │ 6  displacements: tessellate grid, hide base face, keep alpha for WorldVertexTransition
 │ 7  resolve materials: gameinfo search order → VMT (follow `patch`/include) → VTF dimensions
 │ 8  generate UVs from uaxis/vaxis with the VTF size
 │ 9  triangulate (polygons are convex, so fan triangulation), split into chunks, batch by material
 │10  collision: all solid-contents brushes (incl. nodraw/clip/playerclip) → planes + AABB
 │11  textures: take VTF mips at or below the size cap (default 256), write DXT blocks to .vtex
 │12  write build/maps/c1m1_intro.vmap + build/textures/*.vtex; optional --obj debug export
 ▼
Vita: ux0:data/l4d2vita/maps/…  (VPK only bundles code; assets are copied separately so iterating is faster)
```

Known quality gaps in VMF-sourced geometry:
- T-junctions (vbsp fixes these, our converter won't), so expect occasional pixel cracks.
- No lightmaps.
- No props or overlays.

**Decision point at the lighting milestone:** either keep VMF geometry and do our own simple bake, or switch the geometry source to the BSP. The BSP has the same brushes already compiled, T-junction-fixed and lightmapped (HDR → tonemap). The intermediate format stays the same either way.

---

## 9. Prioritized implementation plan

| # | Task | Done when |
|---|---|---|
| 0 | Housekeeping: git init, .gitignore, remove stray dirs, `CMakePresets.json` (host + vita) | clean `git status`; both presets configure |
| 1 | **Host: KeyValues parser + VMF model + `vmfinfo` stats CLI** | numbers match §2.1/§3 exactly; unit tests pass |
| 2 | Brush polygonization + untextured OBJ export | c1m4 saferoom and c1m1 region A look closed and correct in Blender |
| 3 | VPK + VMT + VTF readers, UVs, textured OBJ export (bcdec → PNG) | textures line up correctly in Blender |
| 4 | `.vmap`/`.vtex` writer and host-side round-trip loader test | loader reproduces the same triangle and material counts |
| 5 | (needs approval: install vitaGL) Vita skeleton: clear screen, sceCtrl, frame timer, file logging | runs on device (and/or Vita3K) |
| 6 | Vita: load `.vmap`, untextured render, free-fly camera | region A visible and navigable |
| 7 | Vita: DXT textures | correct textures, frame time measured |
| 8 | Displacements + WorldVertexTransition blend | roof blend correct |
| 9 | Collision: AABB vs brushes, gravity, slide, step-up 18 units | walk the region without falling through or sticking |
| 10 | Perf pass: chunk size, mip cap, culling stats on device | documented fps at 960×544 |
| 11 | Later: 2D skybox → static props (MDL) → BSP lightmaps → overlays → larger regions or full maps | (separate approvals) |

---

## 10. Recommended first coding task

**Build the host-side `vmfinfo` tool: a KeyValues parser, a VMF data model and a statistics CLI.** It is host-only C++17, needs no new dependencies and makes no changes to the Vita side.

- Files:
  - `tools/l4d2conv/CMakeLists.txt`
  - `tools/l4d2conv/src/kv.{h,cpp}`: tokenizer + ordered tree; handles quoted strings, bare tokens, `//` comments; reports line numbers on errors.
  - `tools/l4d2conv/src/vmf.{h,cpp}`: typed `Solid`/`Side`/`DispInfo`/`Entity`; parses `plane`, `uaxis`, `vaxis`.
  - `tools/l4d2conv/src/vmfinfo_main.cpp`
  - `tests/kv_test.cpp`, `tests/vmf_test.cpp`, plus a tiny hand-written fixture `tests/data/cube.vmf`.
- CLI: `vmfinfo <file.vmf> [--bbox x0,y0,z0,x1,y1,z1] [--materials]`
- Build:
  ```bash
  cmake -S tools/l4d2conv -B build/host && cmake --build build/host && ctest --test-dir build/host
  ```
- Acceptance: on `c1m4_atrium_d.vmf` it reports 791 world solids, 4,753 world sides, 19 displacements and 2,347 entities. With region-A bbox on `c1m1_hotel_d.vmf` it reports 172 solids, 760 visible sides and 27 materials. These match my Python analyzer. It parses all of `c1m3_mall_d.vmf` (432k lines) in under a second.
- Out of scope: geometry generation, game asset access, anything on the Vita.

The prototype analysis scripts (`vmfstat.py`, `vmfregion.py`, `vpkls.py`, `matres.py`, `bsphdr.py`) are in the session scratchpad. If you want them kept as reference tools, I can copy them into `tools/scripts/`.

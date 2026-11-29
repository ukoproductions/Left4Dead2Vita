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

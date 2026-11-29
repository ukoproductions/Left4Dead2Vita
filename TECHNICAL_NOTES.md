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

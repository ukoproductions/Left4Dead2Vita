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

### Removed
- Stray empty directories `git/`, `init/`, `mkdir/`.

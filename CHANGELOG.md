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

### Removed
- Stray empty directories `git/`, `init/`, `mkdir/`.

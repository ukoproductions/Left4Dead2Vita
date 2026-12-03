# L4D2-Vita

A native PlayStation Vita environment viewer for Left 4 Dead 2 maps, built with VitaSDK.
Current scope: static environment geometry, textures, a first-person camera and basic
collision. Combat, weapons and AI are out of scope.

Game assets are **not** included and must never be committed. The converter reads them from
your own L4D2 install at build time.

## Layout

| Path | Contents |
|---|---|
| `tools/l4d2conv/` | Host-side (PC/WSL) converter tools, C++17 |
| `tools/vita-deps/` | Script that builds vitaGL and its dependencies into a project-local prefix |
| `tests/host/`, `tests/data/` | Host unit tests and hand-written fixtures |
| `source/` | Vita runtime (not started yet) |
| `third_party/` | Git submodules: decompiled VMFs, vitaGL, vitaShaRK, math-neon, SceShaccCgExt, taiHEN |
| `third_party/vita-prefix/` | Built Vita libraries and headers (generated, git-ignored) |
| `docs/` | Audits and design notes |

## Setup

```bash
git submodule update --init
```

VitaSDK is expected at `~/vitasdk`. The scripts default `VITASDK` to that path, because the
variable is not set in non-interactive shells.

### Vita dependencies (vitaGL)

```bash
tools/vita-deps/build_vita_deps.sh
```

This writes to `third_party/vita-prefix/{include,lib}` and never touches `$VITASDK`. To build a
Vita3K-friendly vitaGL, run `VITAGL_FLAGS="HAVE_VITA3K_SUPPORT=1" tools/vita-deps/build_vita_deps.sh`.

To check that vitaGL works, build the smoke test (it produces `build/smoketest/vitagl_smoketest.vpk`):

```bash
cmake -S tests/vita/smoketest -B build/smoketest && cmake --build build/smoketest
```

Running vitaGL apps requires `libshacccg.suprx` on the device in `ur0:data/`. It is Sony's
runtime shader compiler, extracted from the PSM runtime. Never redistribute it.

### Host tools

```bash
cmake -S tools/l4d2conv -B build/host -DCMAKE_BUILD_TYPE=Release
cmake --build build/host -j
ctest --test-dir build/host --output-on-failure
```

`vmfinfo` prints statistics for a VMF, optionally restricted to a bounding box:

```bash
build/host/vmfinfo third_party/left4dead2_decompiled_maps/c1m1_hotel_d.vmf --bbox 0,5000,2780,1300,6400,3050 --materials
```

`vmf2obj` polygonizes the brushes into an OBJ and can render a PNG preview. For example, the
c1m1 rooftop start region from a camera at the survivor spawn:

```bash
build/host/vmf2obj third_party/left4dead2_decompiled_maps/c1m1_hotel_d.vmf --bbox 0,5000,2780,1300,6400,3050 -o build/preview/regionA.obj --preview build/preview/regionA_cam.png --camera 540,5560,2912,172,5,90
```

Add `--textures` to resolve materials in the game install. This exports texture PNGs next to
the OBJ (`textures/...`) and renders a textured preview. The game dir defaults to the CMake
variable `L4D2_GAME_DIR`; override it with `--game-dir` or `$L4D2_GAME_DIR`.

`vmfconv` writes the Vita runtime files (`assets/converted/maps/<name>.vmap` and
`assets/converted/textures/*.vtex`, which are git-ignored). `vmapinfo` validates them with the
Vita reader:

```bash
build/host/vmfconv third_party/left4dead2_decompiled_maps/c1m1_hotel_d.vmf --bbox 0,5000,2780,1300,6400,3050 --name c1m1_rooftop
build/host/vmapinfo assets/converted/maps/c1m1_rooftop.vmap --materials
```

### Vita viewer

```bash
cmake -S source -B build/vita && cmake --build build/vita -j
tools/deploy_vita3k.sh
```

`deploy_vita3k.sh` copies `assets/converted/` into Vita3K's `ux0:data/l4d2vita/`, then installs
and launches `build/vita/l4d2vita.vpk`.

For a real Vita, start FTP in VitaShell (SELECT), then run:

```bash
VITA_IP=<ip> tools/deploy_vita.sh
```

This uploads the assets and puts the VPK in `ux0:downloads/` for you to install in VitaShell.
After that:

- `VITA_IP=<ip> tools/deploy_vita.sh --eboot` replaces only the installed `eboot.bin`.
- `VITA_IP=<ip> tools/deploy_vita.sh --log` fetches the app log.

Controls (task 7 viewer):

| Input | Action |
|---|---|
| Left stick | Move (along the view) / strafe |
| Right stick | Look |
| R / L | Up / down |
| Square (hold) | 3× speed |
| Cross | Shading mode (textured / material / normals / chunks) |
| Circle | Back to the map spawn |
| D-pad left / right | Previous / next map |
| D-pad up | Vsync on/off |
| D-pad down | Texture filtering (trilinear / bilinear / nearest) |
| Triangle | Full / compact overlay |
| Square (walk mode) | Next character sequence (task 14b) |
| R (walk mode) | Next character colour variant / model |
| START + SELECT | Exit |

Vita3K keyboard defaults on this PC: Enter = START, Right Shift = SELECT, X/C/V = Cross/Circle/
Triangle, WASD = left stick.

## Paths on the development machine

- L4D2 install: `/mnt/g/SteamLibrary/steamapps/common/Left 4 Dead 2`
- Vita3K: `K:\Emulators\vita 3k` (`/mnt/k/Emulators/vita 3k`)
- Hardware: PS Vita 1000 with HENkaku/Enso

See `docs/AUDIT_001_environment.md` for the full audit and plan.

# Left 4 Dead 2 Vita

A native PlayStation Vita port for Left 4 Dead 2.

It is built with VitaSDK and vitaGL. It plays the game's maps with the pistol, shoving, the
common infected and the Hunter, sound, music and particle effects. `CHANGELOG.md` and
`KNOWN_ISSUES.md` give the current state.

Game assets are **not** included and must never be committed. The converter reads them from
your own L4D2 install.

## Converting your game (Windows)

`dist/L4D2VitaConverter.zip`, made by `tools/package_converter.sh`, holds
`L4D2VitaConverter.exe` and the converter tools it runs. Unzip it and run the program:

1. The **Left 4 Dead 2 folder** is found through Steam when it can be. Otherwise click Browse,
   or drag the folder that holds `left4dead2.exe` onto the window or onto the program's icon.
2. Choose an **output folder** the same way.
3. Tick the maps. `c1m1_hotel` is the one the Vita build is tested with.
4. Click **Convert**, then copy the `l4d2vita` folder it writes to `ux0:data/` on the Vita.

The same steps from WSL or Linux are the tools in `build/host` (see Host tools below).

## Layout

| Path | Contents |
|---|---|
| `tools/l4d2conv/` | Host-side (PC/WSL) converter tools, C++17 |
| `tools/converter_gui/` | The Windows converter window (Win32) and its readme |
| `tools/vita-deps/` | Script that builds vitaGL and its dependencies into a project-local prefix |
| `tests/host/`, `tests/data/` | Host unit tests and hand-written fixtures |
| `source/` | Vita runtime |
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

`mapconv` converts one of the game's maps from your own install into the Vita runtime files
(`assets/converted/maps/<name>.vmap`, `.vnav` and `assets/converted/textures/*.vtex`, which are
git-ignored). It finds `maps/<name>.bsp` through the game's search paths and applies the map's
lump files (`docs/SPEC_maps.md`). `--bbox` limits it to a region. `vmapinfo` validates the
output with the Vita reader:

```bash
build/host/mapconv c1m1_hotel --bbox 0,5000,2780,1300,6400,3050 --name c1m1_rooftop
build/host/vmapinfo assets/converted/maps/c1m1_rooftop.vmap --materials
```

`tools/convert_test_maps.sh` converts the three test regions. The game dir defaults to the
CMake variable `L4D2_GAME_DIR`; override it with `--game-dir` or `$L4D2_GAME_DIR`.

To build the Windows converter, install `g++-mingw-w64-x86-64-posix` and run
`tools/package_converter.sh`. It cross-builds into `build/win` and writes
`dist/L4D2VitaConverter.zip`.

`vmfinfo` and `vmf2obj` still read Hammer `.vmf` sources (for example a mod's own), and
`vmf2obj` renders PNG previews.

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
| Square (walk mode) | Spawn 4 infected ahead (task 14c) |
| R (walk mode) | Remove all infected |
| START + SELECT | Exit |

Vita3K keyboard defaults on this PC: Enter = START, Right Shift = SELECT, X/C/V = Cross/Circle/
Triangle, WASD = left stick.

## Paths on the development machine

- L4D2 install: `/mnt/g/SteamLibrary/steamapps/common/Left 4 Dead 2`
- Vita3K: `K:\Emulators\vita 3k` (`/mnt/k/Emulators/vita 3k`)
- Hardware: PS Vita 1000 with HENkaku/Enso

See `docs/AUDIT_001_environment.md` for the full audit and plan.

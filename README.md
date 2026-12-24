# Left 4 Dead 2 Vita

A native PlayStation Vita port for Left 4 Dead 2.

It is built with VitaSDK and vitaGL, in its own code, and reads the data of your own copy of the game:
- the campaigns from the main menu, chapter by chapter, with the game's director, scripts and finales;
- the survivors, played alone with bots or together over the network (made for 2 to 4 Vitas, played with two);
- the common infected and all eight special infected, weapons, items, hints, speech, sound and music;
- the other modes start as well; in Versus and Scavenge the infected stay computer-controlled.

`CHANGELOG.md` and `KNOWN_ISSUES.md` give the current state. Version 0.66.0 has not been run on a Vita yet.

Game assets are **not** included and must never be committed. The converter reads them from
your own L4D2 install.

## Converting your game (Windows)

`dist/L4D2VitaConverter.zip`, made by `tools/package_converter.sh`, holds
`L4D2VitaConverter.exe` and the converter tools it runs. Unzip it and run the program:

1. The **Left 4 Dead 2 folder** is found through Steam when it can be. Otherwise click Browse,
   or drag the folder that holds `left4dead2.exe` onto the window or onto the program's icon.
2. Choose an **output folder** the same way.
3. Tick the maps you want.
4. Click **Convert** (about 15 minutes for all 62 maps on the development PC), then copy the `l4d2vita`
   folder it writes to `ux0:data/` on the Vita.
5. Install `l4d2vita.vpk` with VitaShell. The Vita needs `libshacccg.suprx` in `ur0:data/` (see below).

**After an update,** use the same output folder and press Convert again. Only what the new version changed is
converted; copy the folder to the Vita again. Every Vita that plays together needs the same version.

The same steps from WSL or Linux are the tools in `build/host` (see Host tools below).

## Layout

| Path | Contents |
|---|---|
| `tools/l4d2conv/` | Host-side (PC/WSL) converter tools, C++17 |
| `tools/converter_gui/` | The Windows converter window (Win32) and its readme |
| `tools/vita-deps/` | Script that builds vitaGL and its dependencies into a project-local prefix |
| `tests/host/`, `tests/data/` | Host unit tests and hand-written fixtures |
| `source/` | Vita runtime |
| `third_party/` | Git submodules: vitaGL, vitaShaRK, math-neon, SceShaccCgExt, taiHEN; the Squirrel script language |
| `third_party/vita-prefix/` | Built Vita libraries and headers (generated, git-ignored) |
| `docs/` | `SPEC_*`: how the game works, in our own words; `PLAN_*`, `DESIGN_*` and `AUDIT_*`: plans, designs, measurements |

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

### The Vita app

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

## Controls

| Input | Action |
|---|---|
| Left stick / right stick | Move / look |
| R | Fire |
| L | Shove; with a first aid kit in hand, heal the survivor in front of you |
| Cross | Jump; hold it while falling to not catch a ledge |
| D-pad down (hold) | Crouch |
| Square | Reload |
| Circle | Use, pick up, open; hold to help a survivor up. When dead: start again |
| D-pad left / right | Previous / next weapon or item |
| D-pad up | Flashlight |
| START | Pause menu |
| START + SELECT | Exit |

For testing:

| Input | Action |
|---|---|
| SELECT | Full / compact overlay |
| Triangle | Walk or fly (flying: R / L up and down, Square 3× speed) |
| SELECT + Circle | Start the round again |
| SELECT + Square / Cross | Four infected ahead / remove all infected |
| SELECT + D-pad left | The director, or a basic spawner |
| SELECT + D-pad right / up / down | Shading and fog / vsync / visibility culling |
| SELECT + L | Player clips on or off |
| SELECT + R | Measure where the GPU time goes |
| SELECT + Triangle | Before/after picture (particles, or the flashlight when it is on) |

Vita3K keyboard defaults on this PC: Enter = START, Right Shift = SELECT, X/C/V = Cross/Circle/
Triangle, WASD = left stick.

## Paths on the development machine

- L4D2 install: `/mnt/g/SteamLibrary/steamapps/common/Left 4 Dead 2`
- Vita3K: `K:\Emulators\vita 3k` (`/mnt/k/Emulators/vita 3k`)
- Hardware: PS Vita 1000 with HENkaku/Enso

See `docs/AUDIT_001_environment.md` for the first audit of the machine, and `docs/PLAN_faithful_port.md` for the plan.

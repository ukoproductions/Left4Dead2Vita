# Left 4 Dead 2 Vita

A native PlayStation Vita port for Left 4 Dead 2. **You need your own copy of the game** (Steam, PC) and a Vita that runs homebrew.

It is built with VitaSDK and vitaGL, in its own code, and reads the data of your own copy of the game:
- the campaigns from the main menu, chapter by chapter, with the game's director, scripts and finales;
- the survivors, played alone with bots or together with up to three others, over the internet or in the same room;
- the common infected and all eight special infected, weapons, items, hints, speech, sound and music;
- the other modes with their own rules: Survival with its medals, Scavenge with its rounds, Versus with both teams (you can play the infected), and the mutations.

`CHANGELOG.md` and `KNOWN_ISSUES.md` give the current state. 1.0.0 to 1.0.5 have run on real Vitas; much of the game was only looked at closely on a PC, in the Vita3K emulator.
In Vita3K, choose the Vulkan renderer: with OpenGL it crashes and draws stray triangles.

Nothing of the game's is included, and nothing of it must ever be committed: no maps, models, sounds or pictures. The converter reads them from
your own copy, and makes the app's icon and start screen from it too.

This is a fan project. It is not made, supported or endorsed by Valve. Left 4 Dead 2 and its characters are Valve's.

## Installing

1. Download `Left4Dead2Vita-1.1.0.zip` from the [releases](https://github.com/ukoproductions/Left4Dead2Vita/releases) and unzip it.
2. Run `L4D2VitaConverter.exe` on the PC that has the game, as described below. It writes a folder `l4d2vita` and the app, `l4d2vita-1.1.0.vpk`.
3. Copy the folder to `ux0:data/` on the Vita. Copy the `.vpk` over too and install it with VitaShell (press Cross on it).
4. The Vita needs `libshacccg.suprx` in `ur0:data/`, Sony's shader compiler (see below). Many homebrew games need it, so it may be there already.

## Converting your game (Windows)

`L4D2VitaConverter.exe` is one program that needs no installation. It is not signed, so Windows may ask before it runs it; how to build it yourself is below. Run it:

1. The **Left 4 Dead 2 folder** is found through Steam when it can be. Otherwise click Browse,
   or drag the folder that holds `left4dead2.exe` onto the window or onto the program's icon.
2. Choose an **output folder** the same way.
3. All maps are ticked. Untick the campaigns you don't want.
4. Click **Convert** (about 15 minutes for all 62 maps on a fast PC). The log ends with what to copy where.

All 62 maps with everything else take about 8.5 GB, on the PC and on the Vita's memory card. A single campaign takes about 4.5 GB, because the voices and most of
the music are the same for all of them.

**After an update,** use the same output folder and press Convert again. Only what the new version changed is
converted. Copy the folder to the Vita again and install the new `.vpk`. Every Vita that plays together needs the same version.

The same steps from WSL or Linux are the tools in `build/host` (see Host tools below).

## Playing together

Every player needs 1.1.0 (older versions can't play along), and the campaign that is played, converted from their own copy of the game. The Vitas must be on Wi-Fi.

- **Find a lobby:** Campaign (or another mode) > **Play Online** lists every open lobby, whatever its mode, with its campaign, its players and the ping. Pick one and press Cross to join. **Play With Friends** lists the ones of that
  mode only. Left and right switch between public and LAN games. **Join by address** takes a host's address.
- **Open a lobby:** the row below that list. Everyone who looks for a public game can see it. **LAN Game** under Permissions keeps it to Vitas in the same room.
- **Invite a friend by PSN name:** in the lobby, **Invite Friends** > Enter a PSN name. The game keeps the name for the next time. If your friend's game is running, in the menu or in a game, it asks them, and Cross brings them into your lobby.
  If it isn't, the invite waits as long as your lobby is open. This works for private lobbies too: only those you invite get in. Your friend must have said yes to going online once; after that they can be invited each time they start the game,
  until they answer "No, only this Wi-Fi" there.
- **Quick Match** joins the best game of that mode it finds, or opens one for others to find.
- **In the lobby** the leader starts the game. **Edit Game Settings** changes the campaign, chapter and difficulty. **Permissions** makes the lobby private (on nobody's list; for those you invite) or public again. To send a
  player away, the leader presses right, chooses them and presses Cross twice.

- **Play the infected:** in the lobby of a mode with two teams (Versus, Realism Versus, Versus Survival, Scavenge and some mutations), Choose Character has a row "Infected". Bots fill both teams. As a ghost, R brings you to life where that is
  allowed, and SQUARE puts you beside the next survivor. Alive, R is what your class can do (pounce, tongue, vomit, spit, ride, charge, throw) and L the claws; the upper left corner of the rear touchpad crouches. After each half the teams change sides.
- **Join a running game** the same ways: the lists show running games too ("In Game"). You take over a bot, with its health and things. Once the finale has started nobody can join any more. To invite somebody into your running game, press START and choose Invite Friends.
- **Talk to each other:** hold the lower left corner of the screen and speak, in the lobby and in the game. START VOICE CHAT in the lobby keeps the microphone open, in the game too, until you stop it there or under Options > Microphone (also in the pause menu). Whoever speaks has a symbol in their panel. To mute somebody, press right in the
  lobby's list and choose Mute Player; Options turns all voices off. The microphone is closed unless you hold the corner or opened it yourself, and nothing is recorded or kept. An open one sends only while somebody speaks. The voices are not encrypted on their way.

There is no server of ours behind this. The Vitas find each other through free public message servers (HiveMQ, EMQX, Mosquitto, Eclipse), then talk to each other directly. **Those servers and the players you meet
can see your internet address.** When none of the servers answers, BitTorrent's public address table is used instead: there anyone can see the address, for up to about an hour. The game asks before the first use; "No,
only this Wi-Fi" keeps it at home.
No files or scripts go from one Vita to another. How it works: `docs/PLAN_multiplayer.md`.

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
| `licenses/` | The licence texts of the libraries |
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

To build the Windows converter, build the Vita app first (below), install `g++-mingw-w64-x86-64-posix` and run
`tools/package_converter.sh`. It cross-builds into `build/win` and writes `dist/L4D2VitaConverter.zip`: one program with all the
tools in it, and the app (without pictures) beside it.

`vmfinfo` and `vmf2obj` still read Hammer `.vmf` sources (for example a mod's own), and
`vmf2obj` renders PNG previews.

### The Vita app

```bash
cmake -S source -B build/vita && cmake --build build/vita -j
build/host/appconv --app build/vita/l4d2vita.vpk -o build/vita/l4d2vita-full.vpk
tools/deploy_vita3k.sh
```

`build/vita/l4d2vita.vpk` is the app without its pictures. `appconv` adds them from your own copy of the game (icon, start
screen, LiveArea); the result is the one to install. `deploy_vita3k.sh` copies `assets/converted/` into Vita3K's
`ux0:data/l4d2vita/`, then installs and launches it.

For a real Vita, start FTP in VitaShell (SELECT), then run:

```bash
VITA_IP=<ip> tools/deploy_vita.sh
```

This uploads the assets and puts the VPK in `ux0:downloads/` for you to install in VitaShell.
After that:

- `VITA_IP=<ip> tools/deploy_vita.sh --eboot` replaces only the installed `eboot.bin`.
- `VITA_IP=<ip> tools/deploy_vita.sh --log` fetches the app log.

## Controls

The layout is the game's own for the Xbox 360 controller (`cfg/360controller.cfg`):

| Vita | Xbox 360 | Action |
|---|---|---|
| Left stick / right stick | the same | Move / look |
| R | RT | Fire |
| L | LT | Shove; with a first aid kit in hand, heal the survivor in front of you |
| Cross | A | Jump; hold it while falling to not catch a ledge |
| Circle | B | Reload |
| Square | X | Use, pick up, open; hold to help a survivor up |
| Triangle | Y | Back to the last weapon |
| D-pad up | the same | Flashlight |
| D-pad left / right / down | the same | Throwable / first aid / pills |
| Rear touchpad, upper left | LB | Crouch; touch it again to stand up |
| Rear touchpad, upper right | RB | Turn around |
| Screen, lower left corner | Left stick pressed | Touch: speak about what you look at. Hold: talk to the other players |
| Screen, lower right corner | Right stick pressed | Zoom of the scoped rifles |
| START | START | Pause menu |
| SELECT (held) | BACK | Score table |

The Vita has no LB and RB, and its sticks can't be pressed, so its touchpads stand in for those four. The lower half of the rear touchpad does nothing: the fingers that hold the Vita can rest there. A PS TV has no rear touchpad; there the
screen's upper corners are LB and RB.

**Test builds** (`cmake -S source -B build/vita_test -DL4D2VITA_TEST_DISPLAY=ON`) also have a test display and test keys. Releases don't.
SELECT goes through the display: off, compact, full. While it is on, and you have not joined somebody's game, SELECT works together with:

| With SELECT | Action |
|---|---|
| Triangle | Walk or fly (flying: R / L up and down, Square 3x speed) |
| Circle | Start the round again |
| Square / Cross | Four infected ahead / remove all infected |
| D-pad left | The director, or a basic spawner |
| D-pad right / up / down | Shading and fog / vsync / visibility culling |
| L | Player clips on or off |
| R | Measure where the GPU time goes |
| Lower left corner of the screen | Before/after picture (particles, or the flashlight when it is on) |
| START | Leave the game |

Vita3K's keyboard: Enter = START, Right Shift = SELECT, X/C/V = Cross/Circle/
Triangle, WASD = left stick.

## Licence


This program is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, either version 3
of the License, or (at your option) any later version (`GPL-3.0-or-later`). It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. The text is in `LICENSE`.

This covers the project's own code. It does not cover Left 4 Dead 2: the game, its characters, names and files are Valve's, and none of them are here. The app contains libraries under
the LGPL and other licences: `THIRD_PARTY.md` names them, and their texts are in `licenses/`.

## Other people's code

vitaGL and vitaShaRK by Rinnegatamante, SceShaccCgExt by bythos14, math-neon by Lachlan Tychsen-Smith, taiHEN by Yifan Lu and Squirrel by Alberto Demichelis. `THIRD_PARTY.md` has the details.

## More to read

`docs/PLAN_faithful_port.md` is the plan, `docs/AUDIT_001_environment.md` the first look at the tools and the game's files, and the `docs/SPEC_*` files say how the game works, with a source for every rule.

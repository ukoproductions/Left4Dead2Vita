# Optimisation baseline (0.54.0, Vita)

Phase 1 of the hardware optimisation brief. These are measurements only; nothing was changed to get them.

**Since then:** the numbers below are 0.54.0's to 0.55.7's. Later steps are in the changelog (0.62.6, 0.63.3 to
0.64.1). The last log from a Vita is 0.64.0's: about 60 fps in calm places, 26 to 40 ms a frame in hordes with
the flashlight on. 0.64.1, 0.65.0 and 0.66.0 have not been measured on hardware.

- **Restore point:** git tag `opt-baseline-0.53.6` (commit ac955d4). The VPK built from it is `dist/l4d2vita-baseline-0.53.6.vpk`.
- **Source log:** `build/hwlog/log-0.54.0-baseline-c1m1-c1m3.txt`. It covers 2026-12-15, PS Vita 1000, clocks 500/222/222/166 MHz, c1m1_hotel, then c1m2_streets, then the start of c1m3_mall, about 24 minutes.
- **Labels:** [Vita log] marks a measured value. [Est] marks an estimate. [vitaGL source] marks something read from third_party/vitaGL.

## 1. Frame time [Vita log]

The perf windows are about 5 s each.

| Map | Windows | Frame ms (median / p90) | FPS (median / p10) | CPU ms (median / p90) | GPU ms (median / p90) | CPU slower than GPU |
|---|---|---|---|---|---|---|
| c1m1_hotel | 107 | 25.1 / 46.1 | 39.8 / 21.7 | 22.2 / 49.3 | 10.7 / 16.0 | 106 of 107 windows |
| c1m2_streets | 148 | 24.7 / 32.4 | 40.5 / 30.9 | 22.1 / 30.5 | 17.3 / 26.0 | 138 of 148 windows |
| c1m3_mall (start) | 2 | 21.8 | 46.0 | 20.5 | 16.0 | 2 of 2 |

How to read the columns:
- **CPU** is the main thread's time to build and submit a frame.
- **GPU** is sampled with glFinish every few frames.

**The game is CPU-bound, on one core.** The thread report over 30 s windows [Vita log]:

| Thread | Core | Share |
|---|---|---|
| main | 0 | 84–93% |
| jobs1 | 1 | 1–8% |
| jobs2 | 2 | 1–8% |
| (none) | 3 | 0% |
| audio_out | floating | 15% |
| audio_load | floating | 16% |

A GPU-side optimisation can't raise the frame rate until the main thread's CPU time comes down.

**Not yet broken down:** which sections make up the 22 ms. Until 0.54.0, per-section times were logged only for frames over 100 ms. 0.54.1 logs every section's average and worst frame with each perf line. Its log is needed to rank the CPU work.

### Load per window [Vita log]

| Map | Draws, world and props (median / p90) | Texture binds (median / p90) | Program switches (median / p90) | World and prop triangles (median / p90) | Infected triangles (median) |
|---|---|---|---|---|---|
| c1m1 | 268 / 882 | 368 / 1076 | 31 / 84 | 27k / 180k | 196k |
| c1m2 | 445 / 750 | 482 / 1005 | 50 / 111 | 248k / 430k | 175k |

Characters, particles, the viewmodel, the sky and the HUD aren't in the draw, bind or program counts.

## 1b. The main thread's frame, by section [Vita log, 0.54.1]

Source: `build/hwlog/log-0.54.1-sections-c1m1-c1m3.txt`. Same route as the 0.54.0 log; the second run is within a couple of ms of the first:

| Map | Windows | Frame median | CPU median | GPU median |
|---|---|---|---|---|
| c1m1 | 43 | 32.2 ms | 28.5 ms | 13.1 ms |
| c1m2 | 70 | 26.3 ms | 23.0 ms | 18.2 ms |

Each window's average per section, then the median of those across windows. Load frames are excluded.

| Section | What it covers | c1m1 (median / p90) | c1m2 (median / p90) |
|---|---|---|---|
| world | `world.draw()` only: submitting the world and the props | 5.34 / 6.97 | 6.47 / 8.40 |
| bots | `bots.update()` for the three survivor bots, and the kill feed | 4.87 / 6.60 | 4.09 / 9.18 |
| "viewmodel" (mixed) | Drawing animated props and pickups, sound and soundscape update, decals, particle update and draw (under 1.2 ms per the particle lines), then the viewmodel's update and draw | 4.20 / 9.22 | 4.79 / 6.18 |
| infected | Director, spawning, the infected's update (AI and posing) | 4.51 / 13.20 | 3.00 / 6.22 |
| ents | Entity I/O and script entity commands | 3.68 / 5.79 | 1.71 / 1.87 |
| pickups | | 1.47 / 2.23 | 0.23 / 0.71 |
| hud | | 1.36 / 1.61 | 1.42 / 1.67 |
| draw chars | Submitting the infected's draws | 0.62 / 1.21 | 1.18 / 1.63 |
| player | | 0.71 / 2.82 | 0.38 / 0.56 |
| the other ten | | under 0.3 each | under 0.3 each |

- **World draw submission costs about 13 µs per draw on the CPU** (5.3–6.5 ms for 270–445 draws).
- **Redundant uniform uploads on every world draw [vitaGL source, custom_shaders.c].** Every `glUniform*` call marks the program's uniforms dirty, even when the value is unchanged. The next draw then reserves a fresh uniform buffer in the circular pool, copies the whole buffer, and binds it.
  - `WorldRenderer` caches the MVP but sets `color` on every draw, nearly always to the same white.
  - It also sets `env_tint` and `env_params` on every reflecting draw.
  - So every world draw pays for a full uniform upload even when nothing changed.
- **Two sections still need splitting before their costs can be ranked.** The mixed "viewmodel" section needs its parts timed separately, and `bots.update()` needs its internals timed: targeting traces, legs and pathing, movement, posing.

## 1c. 0.54.2: finer sections and the first change [Vita log]

Source: `build/hwlog/log-0.54.2-uniforms-c1m1-c1m2.txt`. Same route; the medians are per 5 s window.

### Change record: world uniforms set only when changed

| | |
|---|---|
| What | `WorldRenderer` skips a `glUniform4fv`/`glUniform1f` whose value the program already holds: colour, reflection tint and parameters, prop fade and tint. The cache is cleared every frame. |
| Why | vitaGL re-uploads a program's whole uniform buffer at the next draw after any glUniform call [vitaGL source]. |
| Hardware feature | Less CPU work per draw: one circular-pool reservation, copy and GXM default-uniform-buffer call fewer. |
| Expected | Part of the world section's roughly 14 µs per draw. |
| Visual | None by construction: the same values reach the GPU. |
| Decision | **Kept, but no measurable gain.** It's harmless and correct, but redundant uniform uploads were not where the world's draw cost goes. |

Measured on the Vita:

| Map | World section (median ms) | World and prop draws (median) | Per draw (median µs) |
|---|---|---|---|
| c1m1 | 5.42 → 5.75 | 366 → 416 | 15.1 → 13.4 |
| c1m2 | 6.49 → 6.70 | 456 → 522 | 14.1 → 14.1 |

The world took longer in total because this run drew more. The c1m1 per-draw drop is within the run-to-run spread.

**Method note:** whole CPU times differ between play sessions (c1m1 CPU median 28.4 → 34.0 ms) because the play differs: bots, infected, where the player looks. Comparing whole sessions can't settle a change of a few percent. Rendering changes need the fixed-view benchmark (bench.txt) for a fair A/B.

### The mixed section, split (median ms)

| Part | c1m1 | c1m2 |
|---|---|---|
| prop draws (animated props and pickups) | 2.22 | 1.89 |
| particles (update and draw) | 1.44 | under 0.3 |
| viewmodel (the weapon in hand) | 0.64 | 0.60 |
| decals | 0.34 | 0.33 |
| sound | under 0.3 | under 0.3 |

### The bots by phase (median / p90 ms per frame)

| Phase | c1m1 | c1m2 |
|---|---|---|
| animate | **3.53 / 4.01** | **3.75 / 4.30** |
| goals | 1.00 / 3.45 | 1.72 / **8.29** |
| targets | 0.62 / 3.25 | 0.06 / 0.20 |
| act | 0.51 / 0.98 | 0.32 / 0.51 |
| steer | 0.09 / 0.28 | 0.15 / 1.84 |
| pre, react, push | 0.01 each | 0.01 each |

- **Animation is most of the bots' cost.** Each bot's `animate()` poses its survivor (about 80 bones) on the main thread. Then it bone-merges the gun by **matching bone names with `strcasecmp` against every survivor bone, every frame**, and twice more for unmatched roots. That mapping depends only on the two models, so it can be computed once.
  - By comparison, the infected's posing runs on the job workers: 0.54 ms for about 25 of them.
- **Pickups are culled by distance only.** There's no frustum or PVS test, so items behind the camera or behind walls within range are still lit, skinned and drawn.

## 1d. 0.54.3: bot gun bone map, pickup culling [Vita log]

Source: `build/hwlog/log-0.54.3-bonemap-pickups.txt`. The c1m1 play matched 0.54.2: median 24 infected against 25. The c1m2 session didn't: median 1 infected, 49 pickups drawn, so it was mostly at the start, and it isn't used for comparisons.

### Change record: the bots' gun bone-merge map

| | |
|---|---|
| What | The map of each gun bone to the survivor bone of the same name is built once per (gun, body), not matched with `strcasecmp` every frame. |
| Why | 2–3 name scans of about 80 bones per gun bone, per bot, per frame. |
| Hardware feature | CPU, main thread. |
| Visual | None: the same first match by name. |
| Decision | **Kept.** |

Measured on c1m1, median per frame:
- **Bones merge now:** 0.04 ms.
- **Bots' animation:** 3.53 → 2.62 ms (animate 0.09, pose 2.06, skin 0.43, merge 0.04).
- **Bots' section:** 6.16 → 4.27 ms. That figure also includes the other phases, which vary with the play.

### Change record: pickup frustum and PVS culling

| | |
|---|---|
| What | A pickup outside the view frustum, or whose bounding box touches no leaf in the camera's PVS (the world renderer's `box_in_pvs`, as for the infected), is not drawn. |
| Bound | A sphere about the model origin through every bone's rest transform of the bind-pose bounds, plus a 4-unit margin. It holds the whole mesh at any angle. |
| Unchanged | Glow outlines, which draw through walls. |
| Hardware feature | CPU (draw submission) and GPU (vertices). |
| Visual | None expected: only items that can't be on screen are skipped. To be confirmed by eye: no item should pop in at a doorway or the screen edge. |
| Decision | **Kept**, pending that check. |

Measured:
- **c1m1:** a median of **2 drawn of 50** in range (95 of 1,446 over the session). The prop draws section went from 2.22 to 0.98 ms (median).
- **c1m2 at the start:** 49 of 70 drawn, and the section took 2.8 ms. That's about 57 µs per item: a few draw calls each at the world's ~14 µs per draw.

### What the CPU frame is made of now

- **vitaGL's cost per draw (about 14 µs) is everywhere:** the world (5.4–7.7 ms), the pickups, the characters, the HUD. Lowering it would help every renderer. It needs an on-device microbenchmark to find which state change costs: program, textures, vertex attribute pointers, uniforms, or the draw itself.
- **Bot posing is 2 ms on the main thread** while the job workers idle. The infected's posing already runs on them.

## 1e. 0.54.4: bots posed on the job workers [Vita log]

Source: `build/hwlog/log-0.54.4-bots-parallel.txt`.

### Change record: bot posing on the job workers

| | |
|---|---|
| What | Each bot's activity, clock, events, model matrix and gun model stay on the main thread (`advance_anim`). Every bot's pose, skin and gun bone merge then run at once on the infected's job workers (`pose_bot`), each worker with its own buffers. |
| Why | 2.4–2.5 ms of bot posing ran on the main thread while cores 1 and 2 idled. |
| Hardware feature | The Vita's cores 1 and 2 (the job workers); core 0 is the main thread. |
| Verified | The first 120 frames re-posed every bot on the main thread and compared byte for byte: **360 of 360 poses identical** [Vita log]. |
| Visual | None: identical poses. |
| Decision | **Kept.** |

The bots' posing on the main thread, median ms per frame:

| | c1m1 | c1m2 |
|---|---|---|
| 0.54.3 (pose, skin, merge) | 2.53 | 2.37 (at the start) |
| 0.54.4 (main thread's share, plus waiting for the workers) | **0.80** | **1.45** (32 infected) |
| 0.54.4 posing work summed over workers | 1.62 | 3.02 |

**Whole bots section, c1m2:** 6.09 ms (0.54.2, 13.5 infected) → 3.52 ms (0.54.4, 32 infected).

### Found while reading this log: particle fill rate

You stood at the c1m1 spawn (509 5551 2912) for about 9 minutes. The view didn't change (24,863 world triangles every window), but GPU time climbed:
- particles drawn went from 8 → 94, all in one draw;
- GPU time went from 6 → **28.6 ms** and stayed there.

That's alpha-blended overdraw from one particle system, most likely the spawn's smoke. Nothing else on screen changed. It's a GPU fill-rate cost, and at 28.6 ms it is the frame's limit while it lasts.

Next step: find which system it is, and whether the game's definition has operators we don't implement yet that bound its fill. Examples: fading or culling near the camera, or clamping screen size. Implementing what the game does is faithful; dropping particles is not.

### Also found: the heap

After leaving c1m2, the newlib heap had **grown to 126,904 KB of its 131,072 KB limit**, with 68.5 MB in use. Earlier runs: 119–123 MB. The gap is fragmentation. A heap at its limit fails allocations, which is how the old shotgun crash happened. This is a stability item ahead of speed.

## 1f. The heap: what fills it [Vita log]

Sources:
- `build/hwlog/log-0.54.5-heap-trace.txt`, for growth by caller;
- `build/hwlog/log-0.54.6-heap-steps.txt`, for use per load step.

The heap is VitaSDK's default block, 128 MB (`0x8000000` in libc's `_init_vita_heap`).

**It isn't mainly fragmentation: it's full of live data.**
- During c1m1 play it holds 108–115 MB.
- The "66 MB in use" in earlier sections was measured after the map had been unloaded.
- Fragmentation adds 4–15 MB on top of that. On c1m2 it was 112 MB in use against 127 MB reserved.

Heap use by load step, fresh boot into c1m1 (KB):

| Step | c1m1 | c1m2 |
|---|---|---|
| Before the load: boot, menu, specials, weapons, particles, sound index; on c1m2 also what's kept from c1m1 | 30,283 | 66,269 |
| The map: file, world, props, textures | +5,836 | +6,390 |
| The map's precached sounds | +12,493 | +7,601 |
| Sky, collision, nav flow | −3,226 | −782 |
| Common infected: models, animation libraries (6.8 MB `anim_common`), wounds | +13,054 | 0 (kept) |
| Entities, animated props, scripts, decals | +7,737 | +8,253 |
| Viewmodel and weapons | +797 | +143 |
| Pickups | +2,126 | +3,472 |
| Survivor bots: models, animation libraries | +18,928 | +18,928 |
| The player's own survivor (third person) | +5,770 | 0 |
| **Ready to play** | **93,801** | **110,276** |

During play, about 12 MB more goes to the on-demand sound cache. Its 12 MB budget is our own choice [Ours]. It fills in the first 15 s. Particle lists also grow, for example one 812 KB reallocation.

**Animation libraries are the largest share: about 36 MB.**
- Specials at boot: 6.4 MB.
- Common infected: 7.0 MB.
- The four survivors: 22.7 MB, each 5.2–6.3 MB with about 1,100 animations.

Every library is read whole and kept. The original engine doesn't do that. A survivor's animations live in `models/survivors/anim_<name>.ani`, which is 7.9–10.4 MB on disk [Data]. The model cache reads it in animation blocks when an animation needs them [SDK: `studiohdr_t` animblocks, the model cache's `GetAnimBlock`]. The .mdl also keeps a few frames of each animation to use until its block arrives [SDK: `mstudioanimdesc_t` zeroframe].

0.54.7 measures how many of the loaded animations the game ever samples, to know what on-demand loading would save before anything is changed.

### Animations used of those loaded (0.54.7) [Vita log]

Source: `build/hwlog/log-0.54.7-anims-used.txt`. This was a normal session with fighting: 174 s of c1m1, then 190 s of c1m2.

| | Animations used | Animation data used | Animation data loaded |
|---|---|---|---|
| End of c1m1 | 276 of 6,095 | **3,395 KB** | 37,353 KB (files 39,055 KB) |
| c1m2, after 190 s | 390 of 6,101 | **3,824 KB** | 39,171 KB (files 40,902 KB) |

By library, at the end of c1m1:

| Library | Animations used | Data used | Data loaded |
|---|---|---|---|
| anim_common | 82 of 648 | 1,771 KB | 6,603 KB |
| anim_producer (bot) | 70 of 1,127 | 281 KB | 5,533 KB |
| anim_coach (bot) | 63 of 1,032 | 329 KB | 6,066 KB |
| anim_mechanic (bot) | 74 of 1,127 | 245 KB | 5,058 KB |
| anim_gambler (the player's own survivor) | 5 of 1,126 | 24 KB | 4,927 KB |
| The eight specials (none spawned yet) | 0 of 936 | 0 KB | 6,120 KB |

About 9 % of the animation data is ever sampled. Loading animations when first needed, as the engine does, would keep about 4 MB plus the libraries' metadata (about 1.7 MB) in place of about 39 MB.

That would free an estimated **30–33 MB** of the heap [Est]. The used set grows over a long session, so the saving shrinks slowly.

## 1g. 0.55: animations read when first used [Vita log]

Source: `build/hwlog/log-0.55.1-ondemand.txt`. One session of 38 minutes: c1m1 from boot, then c1m2. There was fighting on both maps. 0.55.0 crashed on the first c1m2 frame. The cause was a misaligned float read after a cut that wasn't a multiple of 4 bytes. 0.55.1 fixed it, and this log is from 0.55.1.

### Change record: animation data read when first used

| | |
|---|---|
| What | A library over 128 KB [Ours] is loaded without its animations' frame data. It keeps the header, bones, sequences, grids, pose keys and bone weights. The file stays open. Each animation's data is read from the file the first time it is sampled, then kept until the library is unloaded. |
| Why | The heap had grown to 126.9 of 128 MB. About 36 MB of it was animation data, and about 9 % of that is ever sampled (1f). |
| Hardware feature | The Vita's 128 MB newlib heap; file reads with `sceIoPread`. |
| Engine behaviour | The engine also reads animations from the .ani file only when they are needed [SDK: `studiohdr_t` animblocks, the model cache's `GetAnimBlock`]. |
| Verified | A host test samples every frame of `anim_common` and `anim_gambler` both ways: **every frame is bit-identical**, each animation is read once, and every value kept after the cut stays 4-byte aligned. On the Vita: **0 failed reads**, no library fell back to a whole load, no crash in 38 minutes. |
| Visual | None. The same frames are sampled. |
| Decision | **Kept.** |

Heap in use (KB):

| Point | 0.54.6 / 0.54.7 | 0.55.1 |
|---|---|---|
| c1m1 ready to play | 93,801 | **56,813** |
| c1m1 in play | 108,000–115,000 | **about 72,000** |
| c1m2 ready to play | 110,123 (grown to 125,180) | **71,665** (grown to 87,648) |
| c1m2 in play | about 111,500 | **about 81,000** |

**About 38 MB less, and the heap's reserved size on c1m2 fell from 125 to 88 MB of 128.**

At the end, 5,586 KB of the 40,902 KB of animation files were in memory.

Library loads got faster:

| Library | 0.54.7 | 0.55.1 |
|---|---|---|
| anim_common | 448 ms | 31 ms |
| anim_coach | 446 ms | 31 ms |
| anim_gambler | 361 ms | 44 ms |

Ready to play went from 34.1 to 33.6 s on c1m1 and from 25.5 to 24.5 s on c1m2. The sessions differ, so this is only indicative.

**The cost: the reads stall the frame that needs them.**
- 680 reads in the session: 7.5 MB, 2.6 s in all. Libraries are reloaded at each map change, so c1m2 re-reads what it uses.
- Most reads take 2–10 ms.
- The slowest read in each 5 s window was over 16.7 ms in 7 windows, and over 33.3 ms in 3:
  - 62 ms (`@idle`, the first frame of c1m1);
  - 46 ms (`a_run`, the first frame of c1m2);
  - **210 ms** (`@fall_128c`, a c1m1 animated prop). It showed as a 211.6 ms "prop draws" frame. The read was small, so the time was the memory card, most likely busy with the sound loader's reads.
- The first frames after a load read the most. On the first c1m2 frame, "infected" took 284.7 ms; it took 156.9 ms in 0.54.7.

**The PC game stalls the same way.** Checked after this run:
- L4D2's `datacache.dll` registers `mod_load_anims_async` with default `"0"` and flags 0 [Bin: the ConVar constructor call at 0x10028030 pushes the string "0"]. No config in the install or its VPKs sets it.
- So the PC game reads an animation block synchronously the first time it's needed, and the frame waits, as 0.55.1 does.
- The engine's asynchronous mode is an option the PC game leaves off. Using it would be our own deviation, so it isn't proposed. What the mode does, for the record:
  - Until the block arrives, the pose uses the zero-frame data in the .mdl, faded out over 0.2 s with `SimpleSpline` [SDK: studio.cpp `mstudioanimdesc_t::pAnim`; bone_setup.cpp `CalcAnimation`, `CalcZeroframeData`].
  - Every streamed animation in the survivor and infected libraries has zero-frame data [Data]. Most libraries flag about 21 bones `0x800000`, a version-49 flag that SDK 2013 (version 48) doesn't define. Only the hunter uses SDK 2013's `0x400000`.

## 1h. 0.55.2 (reverted in 0.55.3 on a wrong reading, reinstated in 0.55.5): the particle fill at the c1m1 spawn

**Which system.** At the spawn (516 5552 2913), facing yaw 184, two active `info_particle_system` entities are in view [Data: c1m1_hotel.bsp entities]. One is `c1m1_fire_particles_2` (`particles/fire_01L4D.pcf`): the burning building, 2,085 units away and 1,341 units below. It's a smoke column [Data]:
- material `particle/smoke1/smoke1`, `$blendframes 0`;
- 4 particles a second, each living 15–30 s, so up to about 120 alive (`max_particles` 200);
- radius 10, scaled from 10× to 75×, so up to 750 units;
- alpha 100–150, not sorted.

That matches the 0.54.4 log: drawn particles went from 8 to 94 over about 30 s in one draw, while GPU time went from 6 to 28.6 ms.

**What the game does with it.** Its renderer sets "Visibility input distance minimum/maximum" to 5500/5400 and a visibility control point of 0. Our converter drops these attributes. The game's rule [Bin: client.dll, the sprite renderer's visibility function at 0x103c1200]:
- v starts at 1.
- Pixel-visibility query: made only when input min ≠ input max. v ×= the clamped remap of the proxy radius over [input min, input max], times the query result.
- Dot input: only when dot min ≠ dot max.
- Distance input: only when distance min ≠ distance max. It remaps the camera-to-control-point distance over [min, max], clamped.
- Alpha and radius scale are lerped from their minimum to maximum by v.

For this system, input min = max = 1, so no query is made. The distance input is 1 below 5,400 units. **The original draws this smoke at full strength from the spawn**, so the fill is the game's own, and the particles stay.

**Not done here:** the visibility inputs themselves. They are faithful behaviour that we didn't implement then: distance and dot fades, and occlusion-faded glows. They needed a converter and format change. They're a fidelity item; they don't fix this case. **Done in 0.55.11 (1l).**

### Change record: one texture read for materials without `$blendframes`

| | |
|---|---|
| What | The particle fragment program read the sprite's frame and the next one, then blended them. Without `$blendframes` the blend is always 0, so the second read changed nothing. Six programs now (blend mode × `$blendframes`); a material without it reads once. |
| Why | `smoke1` (`$blendframes 0`) is the sprite filling the spawn view. Its cost is per pixel: two texture fetches for every pixel of up to about 120 overlapping sprites. |
| Hardware feature | SGX543MP4 texture units. A fragment program's texture fetches are part of the per-pixel cost of alpha-blended overdraw. |
| Expected | Less GPU time where `$blendframes 0` sprites fill the screen. The size of the gain isn't known; the bilinear fetch is one part of the per-pixel cost. |
| Visual | None: `lerp(t, t2, 0)` is `t`. |
| Measured | **First reading, wrong:** "no change". The mean GPU ms with 90–96 particles drawn was 28.31 for 0.55.2, 28.28 for 0.55.1 and 28.53 for 0.54.4. But the 0.55.2 windows were at yaw 197–200 and the others at the spawn's yaw 184, so the views differed: more of the smoke column is on screen at 197–200.<br>**At the same view** (yaw 184, the same point in the fill-up), 0.55.2 was faster than all three earlier runs:<br>• 47 particles: 10.15 ms against 11.84–13.60<br>• 67: 19.13 against 23.00–23.78<br>• 81: 24.48 against 27.22–28.12<br>That is 3.6–4.3 ms less. Less the view's cost without smoke (about 6 ms), it's 15–22% of the smoke's cost. The fill test (1i) predicts 24%.<br>The cost of keeping it: the particle programs took 1.82 s to compile at start-up instead of 0.97 s, because each of the six programs compiled its own copy of the same vertex program. [Vita logs 0.54.4, 0.54.5, 0.55.1, 0.55.2] |
| Decision | Reverted in 0.55.3 on the first reading. **That was a mistake: the change saves about 4 ms at the spawn.** Reinstated in 0.55.5 (below). |

### Change record: 0.55.5, one read reinstated, one vertex program

| | |
|---|---|
| What | The six particle programs from 0.55.2: by blend mode and by `$blendframes`. One vertex program is compiled once and attached to all six; vitaGL reference-counts shaders, and linking keeps per-program state on the program. |
| Why | 1i: the second read and the frame blend are 24% of an alpha particle pixel. 0.55.2 at the spawn's view: 3.6–4.3 ms less. |
| Hardware feature | SGX543MP4 fragment work per pixel: interpolated inputs, texture reads, instructions. |
| Expected | At the c1m1 spawn, standing still (yaw 184): about 4 ms less GPU time than 0.55.1 at the same particle count. Start-up: 0.55.1 compiled 3 vertex and 3 fragment programs in 0.97 s; 0.55.5 compiles 1 vertex and 6 fragment programs, so roughly the same. |
| Visual | None: `lerp(t, t2, 0)` is `t`. |
| Measured | At the c1m1 spawn, standing still at yaw 184, with 84–102 particles drawn in one draw (5 s windows):<br>• 0.54.4: GPU 28.50 ms (sd 0.48, 107 windows), 36.4 fps, frame 27.58 ms<br>• 0.55.1: GPU 28.27 ms (sd 0.78, 339 windows), 36.9 fps, frame 27.24 ms<br>• **0.55.5: GPU 22.26 ms (sd 0.31, 17 windows), 47.0 fps, frame 21.32 ms**<br>So **−6.0 ms GPU (−21%) and +10 fps.** Less the view's cost without smoke (about 6 ms), it's 27% of the smoke's cost. The fill test predicts 24% for one alpha material; other materials in view without `$blendframes` (`fire_particle_4`) also gain.<br>Start-up: the particle programs were ready in 957 ms (0.55.1: about 970 ms for three programs).<br>Nothing new in the log: no crash, no failed link. [Vita log 0.55.5] |
| Decision | **Kept.** |

**Lesson.** Compare GPU time only at the same view. The perf report's position and yaw are there for this. At the c1m1 spawn, a 15° turn changes the smoke's share of the screen by more than this change saves.

## 1i. 0.55.3–0.55.4: the per-pixel fill test

A measurement only; nothing in the game draws differently. Run once at start-up by `ux0:data/l4d2vita/filltest.txt` (`render/fill_test.cpp`).

- **Setup:**
  - 960×544 with no MSAA, as the game.
  - 8 full-screen quads a frame, alpha blended, depth tested and not written, as particles.
  - The c1m1 smoke texture (`particle/smoke1/smoke1`, bilinear, magnified).
  - GPU time per frame: glFinish before and after, as the perf report's samples.
  - 15 rounds after 2 warm-up rounds; the variants take turns frame by frame. Medians less the clear-only frame.
- **What each variant isolates:**

| Variant | Against | Isolates |
|---|---|---|
| particle program now, 8 and 4 layers | each other | that cost per layer is linear, so per-pixel numbers mean something |
| 1 read, float (0.55.2) | particle program | the second read, in isolation |
| 1 read, no 2nd uv input | 1 read | the cost of one unused interpolated input |
| 1 read, half maths | 1 read, no 2nd uv | 16-bit arithmetic |
| half inputs + maths + output | half maths | 16-bit interpolation and output |
| fixed maths, half in/out | half all | fixed-point arithmetic |
| no fog | 1 read, no 2nd uv | the fog blend |
| texture × colour; texture only | no fog | the remaining arithmetic |
| constant colour, float / half out | texture only | the floor: rasterising, blending and writing, with no texture or inputs |

- **Results:**
  - **0.55.3 run: void.** The test swapped after every frame. At about a frame a millisecond, two swaps were always queued (vitaGL keeps three display buffers, vsync on), so each scene waited for a vblank to free its buffer, inside the timer. Clear only measured 12.94 ms, first in every round; 8 layers with no fog measured 8.58 ms. [Vita log 0.55.3]
    - The in-game GPU samples don't have this problem. A frame there draws into the buffer shown two frames earlier, which is long free, and the sampled frame's CPU build (about 15 ms after the drain) comes before the timed wait.
  - **0.55.4: valid.** Clear only 1.12 ms. The particle program cost 1.85 ms a layer at 8 layers and 1.86 at 4, so cost is linear in pixels. Every variant's spread over 15 rounds is under 0.1 ms. GPU at 222 MHz. [Vita log 0.55.4]

| Variant | ms a full-screen layer | Per pixel | vs the particle program |
|---|---|---|---|
| particle program now (2 reads, float) | 1.85 | 3.54 ns | 1.00 |
| 1 read, float (0.55.2) | 1.40 | 2.69 ns | 0.76 |
| 1 read, no 2nd uv input | 1.40 | 2.69 ns | 0.76 |
| 1 read, half maths (float in and out) | 1.39 | 2.66 ns | 0.75 |
| 1 read, half inputs + maths + output | 1.12 | 2.14 ns | 0.60 |
| 1 read, fixed maths, half in/out | 2.43 | 4.65 ns | 1.31 |
| 1 read, float, no fog | 0.93 | 1.79 ns | 0.50 |
| texture × colour | 0.77 | 1.48 ns | 0.42 |
| texture only | 0.32 | 0.62 ns | 0.17 |
| constant colour, float out | 0.47 | 0.91 ns | 0.26 |
| constant colour, half out | 0.47 | 0.90 ns | 0.26 |

- **What a pixel costs**, building up the particle program (ms per full-screen layer):
  - texture read, blend and write: 0.32;
  - the colour input, times the texture: +0.45;
  - times the overbright factor: +0.16;
  - the fog input and the fog blend: +0.47;
  - the next frame's read and the frame blend: +0.45;
  - total 1.85.
- **Findings:**
  - **Inputs cost; arithmetic precision doesn't.** Half-precision arithmetic alone saves nothing (1.39 vs 1.40), and neither does half output (0.47 vs 0.47). Passing the colour and fog amount in at half precision saves 20% (1.12 vs 1.40).
  - **Fixed point is slower,** by 74% (2.43 vs 1.40). Avoid it.
  - **An unused input costs nothing.** The compiler drops it (1.40 with or without it).
  - **The second read is worth removing.** It and the frame blend are 24% of the particle program for materials without `$blendframes`. In game at the same view, 0.55.2 measured 15–22% of the smoke's cost (1h).
  - **The floor is low.** Blending and writing a pixel costs 0.32 ms a full screen, a sixth of the particle program, so shader work dominates.
- **Candidates, by measured per-pixel gain:**
  1. Reinstate one read for materials without `$blendframes`: −24%, exact. Compile the vertex program once, so start-up isn't slower.
  2. Half-precision colour and fog inputs for particles: −20% more. Not bit-exact: the colour is about 8-bit data and fp16 carries 11 bits, so at most rare 1-step differences in 8-bit output [Est]. It needs before/after captures under the visual rules.
  3. The same check for the world and character programs: what their inputs cost.

## 1j. 0.55.6 (trial, kept in 0.55.7): half-precision particle inputs

### Change record

| | |
|---|---|
| What | The particle programs take the colour (`COLOR`) and the fog amount and frame blend (`TEXCOORD2`) at half precision, with half arithmetic and output. Texture coordinates stay float. Six more programs; the float six stay as a fallback and for the A/B capture. |
| Why | 1i: half-precision inputs (with half arithmetic and output) take an alpha particle pixel from 1.40 to 1.12 ms a full-screen layer, −20%. Arithmetic or output precision alone saves nothing, so it's the inputs. |
| Hardware feature | SGX543MP4: interpolating inputs at 16 bits instead of 32 per component. |
| Expected | At the c1m1 spawn, standing still at yaw 184: about 20% of the smoke's remaining per-pixel cost, roughly 3 ms of 0.55.5's 22.26 ms [Est]. |
| Visual | **Not bit-exact.** fp16 carries 11 significant bits. The colour is 8-bit data scaled by fades, so after rounding to the 8-bit screen, at most rare 1-step differences per layer are expected [Est]. Measured by the A/B capture: the same frozen frame with float and with half inputs, and float again as a control. |
| Measured | **GPU**, at the c1m1 spawn standing still at yaw 184, with 84–102 particles drawn (5 s windows):<br>• 0.55.1: 28.27 ms, 36.9 fps<br>• 0.55.5: 22.26 ms, 47.0 fps<br>• **0.55.6: 18.83 ms (sd 0.38, 44 windows), 53.1 fps, frame 18.84 ms**<br>So −3.43 ms against 0.55.5, and −9.44 ms (−33%) against 0.55.1. Less the view's cost without smoke (about 6 ms), it's 21% of the smoke's remaining cost; the fill test predicted 20%.<br>**Image**, capture 1 of the same frozen frame (the smoke over the fence at the spawn):<br>• float again against float: 0 pixels differ, so the frame is exactly repeatable and the comparison is valid<br>• half against float: 16,873 of 522,240 pixels differ (3.23%), **largest step 1 of 255**; all 17,672 differing channel values are off by exactly 1. They're scattered over the smoke only (`diff_where.png`); the zoomed side-by-side shows no visible difference.<br>The Vita's numbers and `tools/compare_captures.py`'s agree exactly.<br>**Start-up:** the particle programs took 1,872 ms with both sets (12 programs), against 957 ms for the float set alone. [Vita log 0.55.6; captures in build/hwlog/captures/1, not committed: game content] |
| Decision | **Kept** (0.55.7), on the user's judgement of the images. Start-up builds only the half set; the float set is built when a capture starts or if the half set fails. |

## 1k. 0.55.8: the per-draw CPU cost test

The world takes about 14 µs of CPU per draw (1b, 1c), and every renderer pays the same per-draw cost. Our own per-draw code is a few array lookups and comparisons; the 0.54.2 uniform cache removed the redundant `glUniform*` calls and gained nothing measurable (1c).

**What vitaGL does on every `glDrawElements`** with a program bound [vitaGL source: draw.c, custom_shaders.c `_glDrawElements_CustomShadersIMPL`, shared.h, utils/gxm_utils.c; vitaGL 86a0c90, built with `NO_SPLASHSCREEN=1` only]:
- Sets the fragment program (`sceGxmSetFragmentProgram`). If the blend state changed since this program was last used, it patches a new fragment program first.
- For each texture unit the program samples: applies the sampler settings and calls `sceGxmSetFragmentTexture`, whether the texture changed or not.
- Works out the vertex layout: whether the attributes share one buffer, and their offsets.
- Looks up the patched vertex program for that layout: a compare against the last one used, else an XXH3 hash and a 64×4 table; the shader patcher only on a miss. Then `sceGxmSetVertexProgram`.
- If any `glUniform*` or `glUseProgram` came since the last draw: reserves a new default uniform buffer in a 2 MB ring and copies the program's whole vertex (and fragment) uniform buffer into it.
- `sceGxmSetVertexStream` for each attribute, then `sceGxmDraw`.

vitaGL has build options that skip parts of this (`HAVE_VERTEX_LAYOUT_CACHE`, `SAMPLERS_SPEEDHACK`, `DRAW_SPEEDHACK`). Changing vitaGL's build is a dependency change and needs the user's approval; the test says first whether those parts are what costs.

**The test** (`source/render/draw_test.cpp`, run at start-up when `ux0:data/l4d2vita/drawtest.txt` exists):
- 512 one-triangle draws a round from a vertex and an index buffer in the map's own vertex layout, with the lit world program's three attributes and vertex uniforms.
- Twelve variants. Three change nothing between draws, with programs sampling 1, 2 and 4 textures (as plain, lit, and lit with an env map). Nine change one thing before every draw: a fragment uniform, a vertex uniform, the view-projection matrix, the texture, the program (two 1-texture ones, or the 2- and 4-texture ones), the attribute pointers, the vertex buffer, the blend function.
- Only the CPU time of the 512 calls is timed. The scene starts, and one draw primes the program, before the clock starts; the GPU is drained after it stops. 2 warm-up and 15 counted rounds, variants in turn; medians logged.
- Generated textures only; nothing from the game's data.

### 0.55.8's run broke the session: the test leaked memory

After the test the menu was broken, and in c1m1 the HUD and particles were missing (seen by the user). The log shows why:
- Free memory went from VRAM 85,896 KB and RAM 57,804 KB before the test to VRAM 1,298 KB and RAM 460 KB at the first character load (18.6 s). 0.55.6 had VRAM 83,346 KB and RAM 57,804 KB at the same point.
- So 102 texture loads after the test failed with "out of GPU memory", 70 of them particle materials, and the menu and HUD textures with them. They aren't retried. By the map load (126.7 s) RAM was back (57,356 KB free), but the textures already lost stayed lost for the session.

**Cause [vitaGL source: gxm.c `scene_reset`, vgl.c `vgl_reserve_data_pool`, utils/gpu_utils.c, shared.h]:**
- At every scene start vitaGL reserves its immediate-mode pool (8 MB in our set-up) from the circular pool. The circular pool's slice for the current frame (10.9 MB) is reset only by a swap.
- The test ended a scene with `glFinish` 204 times without a swap, so every scene after the first overflowed the slice. Each overflow is a real 8 MB allocation (RAM first, then physically contiguous memory, then VRAM), queued to be freed four swaps later.
- Start-up swaps only a few times before the menu, HUD and particle textures load, so those loads found no memory.
- The 0.55.4 fill test had the same flaw: 444 KB of RAM free at the same point. VRAM wasn't touched that time, and textures load into VRAM first, so nothing visibly failed.

**Fix (0.55.9):**
- Both tests swap after every scene, with vsync off while they run (so a swap doesn't wait for a vblank, which was 0.55.3's fault).
- They log free VRAM and RAM before and after, and say so if the memory didn't come back.
- In the draw test the swap comes after the timed region, so the CPU figures aren't affected.
- The fill test's GPU timing may now include a wait for its display buffer. It must reproduce 0.55.4's clear-only 1.12 ms before any new fill figures are trusted.

**For the game itself:** any extra scene in a frame (a `glReadPixels`, a render to texture, a `glFinish` mid-frame) costs an 8 MB allocation through this path. With memory short, that allocation fails. The capture (0.55.6) adds one scene, four frames apart. The circular pool can't shrink below 8 MB plus a frame's use per display buffer (5, item 8).

### Results (0.55.8; the leak doesn't touch them)

The leak's allocations happen at the scene start, before the clock starts, and the draws use no immediate-mode memory. So the CPU figures stand. The 0.55.9 run repeats them with the fix in place.

CPU 500 MHz, bus 222, GPU 222, crossbar 166 MHz. Median of 15 rounds of 512 draws:

| Variant | µs a draw | Over the first |
|---|---|---|
| 1 texture, nothing changes | 2.03 (1.99–2.14) | |
| 2 textures, nothing changes | 2.15 | +0.12 |
| 4 textures, nothing changes | 2.36 | +0.33 |
| + fragment uniform | 2.95 | +0.92 |
| + vertex uniform (colour) | 2.64 | +0.61 |
| + view-projection matrix | 2.95 | +0.92 |
| + texture bind | 2.64 | +0.61 |
| + program switch (1 texture each) | 3.83 | +1.80 |
| + program switch (2 / 4 textures) | 4.10 | +2.07 |
| + attribute pointers, same values | 2.32 | +0.29 |
| + vertex buffer switch | 2.69 | +0.66 |
| + blend function | 3.75 | +1.72 |

Findings:
- **vitaGL's own per-draw cost is 2–4 µs, not 14.** Even a draw that switches program, texture and matrix, all at once, would cost about 5–6 µs here, if the costs add.
- **Texture units are nearly free:** 0.1 µs each. Uniform uploads cost 0.6–0.9 µs, a program switch about 2 µs, a blend change 1.7 µs.
- **So most of the world's ~14 µs a draw is somewhere else.** The candidates:
  - (a) waiting for the GPU inside GXM calls, when its command rings are full. In play the GPU is busy with the previous frame; in the test it was idle.
  - (b) the section's own culling and sorting, which the per-draw figure divides among the draws.
  - (c) cache misses on per-draw state. The test's state stays in cache.
- **Next:** time the world's culling and draw submission separately in play. Also compare the submission time in the frames that start with an idle GPU (the GPU sample frames) against the others. Only then change a draw path.

### 0.55.9: the fix verified, the figures repeated [Vita log 0.55.9]

- **Memory:** free VRAM 83,856 KB and RAM 57,804 KB before the test and after it ("returned"). No texture load ran out of memory. The only two MISSING particle materials are the two 0.55.6 also had. Free memory at the first character load (VRAM 83,346 KB, RAM 57,804 KB) and at the map load matches 0.55.6. No new crash dump.
- **Draw costs** repeat 0.55.8's to within 0.2 µs: 1.98 / 2.09 / 2.30 µs for 1 / 2 / 4 textures. Program switch +1.63 and +1.97, matrix +0.85, fragment uniform +0.95, blend +1.75, texture +0.59, vertex buffer +0.65, attribute pointers +0.32.

### The world's per-draw figure was mostly a fixed cost [Vita logs 0.55.5, 0.55.6, 0.55.9]

The world section's time fits a straight line in its draw count. That's 80 five-second windows in play, 168–819 draws a frame:
- **world ms = 2.75 + 0.00416 × draws** (r = 0.70)
- Mean: 212 draws and 3.63 ms, which is the "17 µs a draw" an average gives.

So a draw adds about 4 µs: vitaGL's 2–4 µs, plus our loop and the cache misses the test doesn't have. **About 2.75 ms a frame doesn't depend on the draw count at all.** That's work done once a frame, or per object rather than per draw. The likeliest candidate is the prop loop: every frame it visits all 3,003 static prop instances in c1m1 (transform, frustum, distance, PVS) to draw 24–185 of them. Others are the chunk loop, the per-frame set-up of about 30 programs, the sorts, and the translucent and flashlight passes.

Fitting draws, binds and programs together is unstable (they rise together), so the split must be timed, not fitted.

Next: time the world section's parts in play: chunk visibility, prop culling and sorting, per-frame program set-up, opaque submission, translucent, flashlight. Measurement only; then reduce the largest without changing what's drawn.

### 0.55.10: the world section timed by part

`WorldRenderer::draw` now times ten parts: chunks, prop-cull, prop-sort, setup, opaque, alphatest, flashlight, translucent, glows, end. Every 5 s the perf report logs two lines:
- `world parts over N frames, GPU busy at the start (avg/max ms)`. It also gives the parts' total, which should match the `world` section, and the prop instances the cull loop looks at each frame.
- `world us a draw, GPU busy/idle at the start`, for the opaque, alpha-tested, flashlight and translucent passes. The idle figures come from the GPU sample frames, every 30th, which start with `glFinish`. If submission waits for the GPU, the busy figure will be the higher one.

Measurement only; nothing drawn changes. Results: pending a play log.

## 1l. 0.55.11: the particle visibility inputs (a fidelity item, not an optimisation)

The user asked for the faithful items found during the audit. This is the one from 1h. It changes what's drawn, toward the game.

**The rule** [Bin: client.dll 0x103c1200; defaults from its DMX unpack table at 0x103beb98–0x103bee7c]:
- It runs only for renderers whose visibility control point is ≥ 0 (default −1).
- v = 1. Each input runs only when its two ends differ:
  - **Pixel:** v = remap(proxy radius, input min, input max) × the pixel visibility (defaults 0, 1 and 1, so the visibility itself).
  - **Dot:** v ×= remap(dot(normalize(CP − camera), CP forward), dot min, dot max).
  - **Distance:** v ×= remap(|CP − camera|, distance min, distance max).
- Alpha scale = lerp(alpha min, alpha max, v), defaults 0 and 1. Radius scale = lerp(radius min, radius max, v), defaults 1 and 1.
- Both renderers apply them in the render list fill (0x103cf6d0, shared by C_OP_RenderSprites and C_OP_RenderSpritesTrail): alpha × alpha2 × alpha scale, clamped to 0..1; radius × radius scale. Both come before the SpriteCard size rules.
- The camera for the dot input is the query's CurrentViewOrigin (vtable slot 0x40). For the distance input it's the render context's camera position.

**Pixel visibility** [Bin: client.dll 0x100882a0, 0x10087840, 0x10086ea0, 0x10088a20, 0x1015e3b0; materialsystem.dll 0x1002ac90. All match the SDK 2013 `c_pixel_visibility.cpp`, read for the mechanism]:
- **Queries.** Two per point. The counting pass uses depth range 0–0.01. The visible pass uses the scene's depth.
- **The proxy.** A camera-facing square:
  - its corners are the size × √2/2 along right and up;
  - it's at least 5 pixels across, using ComputePixelDiameterOfSphere's pixels per unit;
  - it's pulled toward the camera by the size asked for.
- **The value.** visible ÷ possible, with ≥ 0.95 counting as 1. It moves toward that at 16 a second (fade time 0.0625 s) from 0, and is scaled by the square's on-screen share.
- **Timing.** The queries are read the next frame without waiting. A result that isn't back keeps the old value and skips the next issue.
- **Lifetime.** Sets unused for 2 frames are freed.
- **Where in the frame.** The main view issues them after the world, models, glows and particles, and before the view model (SDK `viewrender.cpp`: after CGlowOverlay::DrawOverlays, before DrawPrecipitation).

**How the game's files use it** [Data: the 47 PCFs, with the binary's defaults]:

| Inputs | Renderers |
|---|---|
| distance only | 166 |
| pixel only | 74 |
| pixel + distance | 19 |
| dot only | 12 |
| dot + distance | 5 |
| pixel + dot | 4 |

That's 280 with an input on, of 281 with a control point set. Pixel users are in environmental_fx (22), vehicle_fx (22), weapon_fx (14), impact_fx (9) and fire_01/fire_01L4D (8).

### Change record

| | |
|---|---|
| What | The converter carries the 12 visibility attributes into the renderer ops (file version 5). The particle renderer applies the alpha and radius scales. `PixelVis` does the occlusion queries. |
| Why | Fidelity: the game fades these effects by distance, facing and occlusion. We drew them at full strength everywhere, including glows through walls. |
| Hardware feature | GXM visibility test (vitaGL's `GL_SAMPLES_PASSED` queries), read without stalling (`GL_QUERY_RESULT_AVAILABLE` first). vitaGL's `glGetQueryObject*(GL_QUERY_RESULT)` on a result that isn't back ends the scene and waits. We never call it that way: per 1k, an extra scene start costs 8 MB. |
| Expected | CPU: two small draws a point, about 2–4 µs each plus one colour-mask change (1k), so well under 0.1 ms for a few dozen points [Est]. GPU: two 5-pixel-plus squares a point, negligible fill [Est]. Visual: glows hidden behind walls fade out over 1/16 s; distant fire glows and up-close steam fade as in the game. |
| Measured | Pending a play log. New perf line: `pixel visibility: N sets now (peak P); a frame: proxies drawn, traced (no query free), reads not back; end of view avg/max ms`. |
| Visual | Changes toward the game, by design. Not an optimisation trade. |
| Limits | vitaGL has 128 query records, so 64 points. Beyond that, a point gets the engine's own no-query answer: a sight trace (MASK_OPAQUE + debris), 1 if clear. [Ours] Two differences: a freed query pair is reused only once the GPU has finished with it; and a point whose last test is still running isn't re-tested that frame. Both exist because vitaGL clears a query's count on the CPU when it begins. Version 4 particle files still load, without the inputs. |
| Decision | Pending the user's look in game. |

## 1m. 0.55.12: prop fades (a fidelity item, not an optimisation)

The vmap has always carried each prop's fade keys, but nothing used them. Props drew at full strength out to the far clip and then vanished there. The game's rule [Bin]:

- **engine.dll, CStaticProp::Init:** each static prop gets an alpha property and `SetFade(scale, 0, 0)`.
  - It gets the lump's distances only when STATIC_PROP_FLAG_FADES is set without the obsolete screen-space flag.
  - The scale is the lump's forced fade scale, or 0 for models with NO_FORCED_FADE.
- **client.dll, SetFade (0x100b8990):** ends in order; a negative start counts back from the end; stored as 16-bit integers.
- **client.dll, the leaf system (0x100bebf0):** runs in views other than the 3D sky and the shadow depth view.
  - **Distance (0x100bbe40):** measured to the closest point of the bounds, squared, × (FOV factor)².
    - The view's far fade runs from 0.9025·zFar² to zFar². zFar is the fog farz, or 16384 × 1.73205.
    - A prop's own range is clipped to it.
    - The fade is linear in squared distance.
  - **Screen size (0x100bc8e0):** run with the level's range (worldspawn minpropscreenwidth/maxpropscreenwidth), then the view's. The view's is 0/0 at the default cpu_level 2. Only c8m4_interior and c10m3_ranchhouse set the level keys.
  - **Alpha:** `(int)(alpha × fade)`. 0 is not drawn; under 255 is drawn blended.

### Change record

| | |
|---|---|
| What | `render/prop_fade.h` holds the rule. The prop cull loop computes each prop's alpha. Faded props go through the existing blended path (the one break pieces use). The converter writes static props' fade keys as the engine reads them. |
| Why | Fidelity: props should fade out where the game fades them, not pop out at the far clip. |
| Hardware feature | None new. The blended prop path already exists. |
| Expected | CPU: a few multiplies per prop that survives culling [Est]. On the two maps with a level range, one 2-point projection per prop. GPU: props in their fade band draw blended instead of opaque, usually few at once [Est]. |
| Measured | Pending a play log. The perf line now has `N fading, N faded out` in its props section. |
| Visual | Changes toward the game, by design: far props fade instead of popping, and props with fade distances fade out. Not an optimisation trade. |
| Limits | 0.55.13 closed the two gaps: materials whose base alpha is a mask (by the SDK's VertexLitGeneric rule) blend by the fade alone, and static props carry their lump diffuse alpha. Maps converted before 0.55.13 have neither; maps converted before 0.55.12 give static props their raw lump distances whether or not they were marked to fade. Entity props' rendermode, renderamt and rendercolor and static props' diffuse RGB are still not applied. |
| Decision | Pending the user's look in game. |

## 2. Hitches [Vita log]

102 frames took over 100 ms. Three of them are the map loads. The rest, by cause:

| Cause | What the log shows | Notes |
|---|---|---|
| Weapon switches reload the viewmodel | 54 loads of 5 ms or more during play, 3.1 s in all. Each switch takes 94–198 ms: the model, its animation library and the arms. The same weapons are reloaded each time: sniper 3×, pistol 3×, autoshotgun 2×, fire axe 2×. | Textures are already shared (0 KB new). Only the meshes and animations reload. |
| Our own diagnostics | The 30 s "memory in play" report takes 18 ms (median of 43) and up to 548 ms. Its largest-block probe makes trial allocations. | This is instrumentation, not the game. It distorts the frame-time numbers and the player feels it. |
| Gameplay step ("misc" in 0.54.0) | In 32 hitches it's the largest section: shots, wounds, blood and decals, claws, voices. | Split into four sections in 0.54.1. |
| Bots, infected, viewmodel draw | Occasional 45–75 ms spikes. | |

## 3. Map loads [Vita log]

| Map | Ready to play | Textures (all / file reads) | GPU upload (textures and geometry) | Other long gaps |
|---|---|---|---|---|
| c1m1 | 34.9 s | 13.0 s / 8.6 s, 265 textures, 51.8 MB | 15.5 s | 3.4 s before "decals: surface materials"; 2.2 s after visibility |
| c1m2 | 26.7 s | 14.0 s / 8.2 s, 303 textures, 56.4 MB | 17.3 s | 3.1 s after visibility |
| c1m3 | 21.4 s | 9.4 s / 5.9 s, 229 textures, 36.2 MB | 12.9 s | 3.2 s after visibility |

File reads are about 60% of the texture time. They run on the main thread, one after another with the uploads.

## 4. Memory

### At boot [Vita log; vitaGL source for what each buffer is]

| Pool | Total | Free after init | Used by |
|---|---|---|---|
| CDRAM before vitaGL | 114,688 KB free | | All of it goes to the VRAM pool and the GXM parameter buffer |
| GXM parameter buffer | 16,384 KB | | Allocated by GXM, outside vitaGL's pools. 32 MB was measured in 0.20.3 and changed nothing. |
| VRAM pool | 98,304 KB | 85,896 KB | 12,408 KB. See the breakdown below. |
| vitaGL RAM pool | 96,256 KB | 58,828 KB | Circular pool 32,768 KB (3 × 10,922 KB), plus about 4.6 MB of vitaGL index and attribute buffers [Est] |
| phycont pool | 26,624 KB | 26,623 KB | **Unused all session** |
| cdlg (budget) pool | 0 | 0 | |
| newlib heap | 128 MB limit | | 45–79 MB in use. It grew to **119 MB** and stayed there. |

The VRAM used at init adds up to 12,406 KB:

| Buffer | Size |
|---|---|
| Display colour surfaces | 3 × 2,048 KB |
| Depth | 2,040 KB |
| Stencil | 510 KB |
| VDM ring | 128 KB |
| Vertex ring | 2,048 KB |
| Fragment ring | 512 KB |
| Shader patcher buffer | 1,024 KB |

### The circular pool [Vita log]

Highest per-frame use over 56,355 frames: **9,242 KB of 10,922 KB. Zero frames overflowed.**

8,192 KB of every frame's use is the immediate-mode (glBegin) vertex pool that `vglInitExtended(0x800000, ...)` reserves at each scene start [vitaGL source, gxm.c]. The game never calls glBegin, so the game's own per-frame data peaks at about **1.05 MB** [Est, from the above].

### After a map load and in play [Vita log]

| Map | Free VRAM | Textures in VRAM | Geometry (VRAM + RAM pool) | Lowest free RAM pool in play | RAM pool largest block |
|---|---|---|---|---|---|
| c1m1 | 0 KB | 50.5 MB | 18.6 + 7.8 MB | about 28.8 MB | 47.6 MB at load |
| c1m2 | 0 KB | 55.1 MB | 10.5 + **26.4 MB** | **about 6.1 MB** | 21.7 MB at load |
| c1m3 | 0 KB | 34.9 MB | 30.4 + 4.8 MB | about 29.8 MB | **13.1 MB** at load (40.9 MB free) |

- **VRAM is full on every map.** Geometry is loaded after textures, so the geometry is what spills to the RAM pool.
- **Correlation, not yet a cause:** c1m2 has the most spilled geometry and the highest GPU time. The 0.49 audit measured prop geometry in the RAM pool at about 18 ms of GPU time against about 10 ms in VRAM. But c1m2 also draws far more triangles, so the cause isn't established yet.
- **The RAM pool fragments across maps.** After c1m2 it had 49.9 MB free, but the largest block was only 13.1 MB.

## 5. Ranked candidates

None of these lowers image quality. Each is to be done as its own small, reversible step with a before-and-after log.

**Done:**
- the world uniform cache (kept, no measurable gain);
- the bot gun bone-merge map;
- pickup culling;
- bot posing on the job workers;
- animation data read when first used: about 38 MB less heap;
- one particle texture read for materials without `$blendframes`: GPU −6.0 ms (−21%) and +10 fps at the c1m1 spawn, with the same image;
- half-precision particle colour and fog inputs: GPU −3.4 ms and +6 fps more there. At most 1 step of 255 on 3.2% of pixels, judged by the user from the same-frame capture.

See 1c to 1j.

1. ~~Animation read stalls.~~ The PC game reads synchronously too (`mod_load_anims_async` 0), so 0.55.1 matches it. See 1g.
2. **Particle fill rate.** One system at the c1m1 spawn took GPU time from 6 to 28.6 ms.
   - Identified: `c1m1_fire_particles_2`. The game draws it in full too (1h).
   - 0.55.2 halved its texture reads. It was reverted on a wrong reading that compared different views; at the same view it saved 3.6–4.3 ms (1h).
   - The fill test (0.55.4, 1i) measured what a particle pixel costs. The second read is 24% of it, and half-precision inputs would save 20% more.
   - 0.55.5 reinstated the one-read programs, with the vertex program compiled once: at the spawn, GPU 28.27 → 22.26 ms and 36.9 → 47.0 fps, with no start-up cost (1h).
   - 0.55.6–0.55.7: half-precision inputs, kept on the user's judgement. GPU 22.26 → 18.83 ms at the spawn (53.1 fps). Off by at most 1 step of 255 on 3.2% of pixels, all in the smoke (1j).
   - At the spawn, 0.55.1 → 0.55.7: GPU 28.27 → 18.83 ms, 36.9 → 53.1 fps.
3. **World section fixed cost**, about 2.75 ms a frame. The "14 µs a draw" was mostly a fixed cost spread over the draws: a draw adds about 4 µs, and vitaGL's share is 2–4 µs (1k). Suspect: the loop over all 3,003 c1m1 prop instances every frame. Next: time the world section's parts in play.
4. **Bot goal spikes,** p90 1.2–3.0 ms.
5. **Weapon-switch hitches.** Cache viewmodels, their animation libraries and arms.
6. **Diagnostics hitch.** Run the largest-block probe only at load points.
7. **Map load time.** Read texture files on a loader thread.
8. **RAM-pool headroom.** Shrink the circular pool to the measured use plus a margin.

Not proposed:
- Lower resolution, fewer mipmaps or a lower-quality texture format on faces, text or UI.
- Two display buffers instead of three. That saves 2 MB of VRAM but costs CPU/GPU overlap.
- A smaller GXM parameter buffer. Partial renders can't be measured with the current tools.

## 1.0.6: what costs so much where Last Man on Earth doesn't

**The question** (from the user): Last Man on Earth holds 60 fps on every map. What is off there? No bots and no common infected. The log of a Vita with 1.0.5 (500/222/222/166 MHz, milliseconds a frame on the main thread):

| Situation | Frames a second | Main thread | The largest parts |
|---|---|---|---|
| Calm | 36.9 | 24.6 | |
| Horde, 5 to 14 awake | 31.9 | 32.5 | world 6.1, infected 6.0, bots 3.8, particles 2.1, characters 1.6, talk 1.3, voices 1.2, events 1.2 |
| Horde, 15 and more | 29.2 | 35.1 | |
| Dark windows, flashlight off | 38.2 | | |
| The same, flashlight on | 29.0 | | |

**What was done.** Every step was compared with the old way; the differences are named.

| What | How it was checked | Result |
|---|---|---|
| The infected think on the second and third core while the first draws | the same rounds | off the main thread |
| Bots' and characters' poses in the background | the same rounds | off the main thread |
| Boxes against the world four at a time (`game/four.h`) | 60,000 sweeps on each of 6 maps | 0 differ |
| A sound's rules looked up once | 97,220 matches | 0 differ; 22.56 to 0.065 microseconds on the PC |
| What the flashlight's beam can't reach is left out | the same pictures | 13 times faster on the PC |
| The flashlight's pixel programs | instruction counts, pictures | fewer instructions, the same picture |
| Bile: a short pass for the pixels it does not touch | pictures | 0.76 % of the pixels differ by 1 of 255 |
| The Spitter's goo: its shape instead of its square | pictures | 0.02 to 0.05 % of the pixels differ |
| Smoke and fire: the pictures' empty borders cut away | pictures | 0.12 to 0.17 % of the pixels differ |

**Estimates [Est], not measured on a Vita:** a pixel program costs about 0.147 ms for each instruction over the whole screen at 222 MHz. Standing in acid took about 60 ms a frame by that, and should take 10 to 14 now.

**The transfer unit** (PTLA, `sceGxmTransfer*`): it copies about one pixel a clock, so a whole picture takes about 2.3 ms, where the 3D cores take about 0.6 [Est]. It can't blend, which bile, fades and the HUD need. Our textures are already in the
Vita's order and compressed when they are read. So it would gain nothing here, and was left alone.

## 1.1.0: the averages, and the hitches

**The logs.** Two sessions of version 1.0.7 on a Vita at 500/222/222/166 MHz: c6m1 and c6m2, c5m3 and c5m4. Everything in the table below is from them. 1.1.0 itself has not run on a Vita.

- **An average frame takes 22.1 ms**, and the main thread is what it waits for, not the 3D cores.
- **The largest parts of the main thread** (ms a frame): world 4.99, drawing characters 2.45, infected 2.42, particles 1.70, bots 1.22, talk 1.00, HUD 0.93, props 0.91, voices 0.60, the weapon in hand 0.59.
- **In windows over 30 ms:** world 5.73, particles 5.35, infected 3.83, the picture's last pass 3.31.
- **Hitches over 100 ms:** 19 in one session, 17 in the other.

### The averages

| What | How it was checked | Result |
|---|---|---|
| Jobs in two lanes, so that short ones don't wait behind long ones (`platform/job_slots.h`) | `job_slots_test`, thread checker | passed |
| What the world draws is chosen in parts on all three cores (`world_renderer`) | in the running game, every tenth frame against one serial look | c8m1: 420 looks, c1m1: 600 looks, 0 differ |
| A particle effect's step on all cores; each has its own random numbers | host tests, thread checker | passed |
| Particle corners are made on all cores and drawn in the old order (`particle_renderer`) | old against new on the PC: 18 effects of the game, 1500 frames, 2,219,342 GL calls, 42.5 million corners | 0 differ |
| Animated props that stand still keep their pose (c5m3's bridge until it is hit: 1.0 to 1.7 ms a frame) | 199 prop models (the whole game), 33,480 steps: where the rule says "the same pose" | the largest difference is 0.0000001 |
| Whether a lamp's glow is in sight, for all lamps on all cores at the beginning of the frame (The Passing: up to 20 lines a frame, 0.6 ms on average, 1.9 at most) | in the running game, each answer against one worked out on the spot | 25,000 looks on c8m1 and c11m2, 0 differ |
| The HUD's letters are found by their code instead of searching the font, and only what is turned needs a sine | all 32 font files, 1,400 codes each | every answer the same. No gain to be seen in the emulator (0.2 to 0.3 ms before and after: its graphics calls); not measured on a Vita |
| The face's rules run only when one of its inputs changed | `face_test` | the same weights |

**Estimate [Est], not measured on a Vita:** about 1 ms less for the world, 1 ms less for particles on average and 3 ms in the worst fights. On c5m3 about 1 ms less for the bridge.

### The hitches

| In the log | Cause | Now |
|---|---|---|
| up to 200 ms in 5 s, 3.5 s in both sessions together | 864 animations of the survivors read in the middle of a frame | read ahead on a thread by what can happen next: both weapons, being hurt, down, hanging, held by each special infected, a scene's gestures |
| 139 and 88 ms | the flashlight's and the spotlight's pictures, read when first lit | read with the first map |
| 123 and 235 ms | the hints' counts written to the card | written on a thread |
| 83 to 120 ms | a spoken line's scene file read and parsed | on a thread; the face takes it up at the right moment |
| 92 ms | the pieces of the first Boomer that bursts | read one by one while he lives |
| 241 ms | the Tank's rocks | the same |
| 8 to 9 ms every 30 s | the test build's own look at threads and memory | only in test builds |
| 278 ms, once | the bridge of c5m3 is hit: 2.2 MB of its pieces' movements | what a map's own events can have its props play is read with the map |
| 424 ms, once | one pool of the Spitter's acid | **not found.** The next log names how long storing and drawing it took |
| 60 to 270 ms | a weapon first in hand: its model and movements read from the card (the pills, a model of 585 corners, took 72 ms), and what lies on the ground after a swap | the files of what is carried, of the pistol for who goes down and of the nearest item are read on a thread; what is carried is then loaded, one a quarter of a second. The same for a bot: what it carries, and the gun it walks to |
| 0.57 to 0.71 s | the pictures and fonts of the panel at a chapter's end, once a session | loaded with the first map |

**What it does in the emulator** (c1m1, 80 s, with a Boomer, a Jockey and a Tank): 1952 animations read ahead and 181 in a frame. Two frames over 100 ms: the first of the map, and the one that starts the round again. The emulator's card is
the PC's disk, so its times say little about a Vita's.

**Reading ahead needs memory.** On c6m1 up to 120 of the heap's 128 MB are in use. Survivors' animations are read ahead while 12 MB are free, the infected's while 16 are. Below that they are read when needed, as before.

### The transfer unit, again

Looked at once more at the user's request. The numbers above are unchanged: it copies about one pixel a clock and cannot blend. vitaGL already uses it where it helps (`sceGxmTransferCopy` for textures and for reading the picture back). What holds a frame up is the
main thread's work, which it can't do. psdevwiki.com refuses automated reading, so its page was not used.

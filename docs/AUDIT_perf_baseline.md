# Optimisation baseline (0.54.0, Vita)

Phase 1 of the hardware optimisation brief. These are measurements only; nothing was changed to get them.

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

The engine can avoid this stall [SDK, to be checked before use]:
- Its model cache can read animation blocks asynchronously.
- Until the block arrives, the pose uses the zero-frame data kept in the .mdl (`mstudioanimdesc_t` zeroframe).
- Our converter doesn't carry zero-frame data yet.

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
- animation data read when first used: about 38 MB less heap.

See 1c to 1g.

1. **Animation read stalls.** Reads are usually 2–10 ms, but up to 210 ms (1g).
   - Read in the background, the engine's way: verify the SDK's asynchronous path and its zero-frame fallback first.
   - The converter would need to carry each animation's zero-frame data.
2. **Particle fill rate.** One system at the c1m1 spawn took GPU time from 6 to 28.6 ms.
   - Identify it.
   - Implement the game's own operators that bound its fill: near-camera fade or cull, screen-size clamp, if it has them.
3. **vitaGL per-draw cost** (about 14 µs). An on-device microbenchmark that changes one piece of state at a time, then reduce whichever is expensive.
4. **Bot goal spikes,** p90 1.2–3.0 ms.
5. **Weapon-switch hitches.** Cache viewmodels, their animation libraries and arms.
6. **Diagnostics hitch.** Run the largest-block probe only at load points.
7. **Map load time.** Read texture files on a loader thread.
8. **RAM-pool headroom.** Shrink the circular pool to the measured use plus a margin.

Not proposed:
- Lower resolution, fewer mipmaps or a lower-quality texture format on faces, text or UI.
- Two display buffers instead of three. That saves 2 MB of VRAM but costs CPU/GPU overlap.
- A smaller GXM parameter buffer. Partial renders can't be measured with the current tools.

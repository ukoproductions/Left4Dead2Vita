# GPU memory audit (0.49.0)

This audit measures memory, using the 0.49.0 log from the physical Vita (Vita 1000; c1m1_hotel, then the c1m2 transition) and the converted files on the PC. It does not make broad changes. Each number below says where it came from:
- **[Vita log]**: measured on hardware.
- **[Host]**: measured from the converted files.
- **[Est]**: estimated.

**Since then:** 0.63.4 added a third place for textures, the contiguous memory the menu video used to keep. A
texture goes to video memory, then main memory, then there.

## 1. Memory pools

vitaGL has two GPU-usable pools, and the game has a third, separate heap:

| Pool | Size | Notes |
|---|---|---|
| VRAM (CDRAM) | 83,208 KB free after `vglInitExtended` [Vita log] | Framebuffers and vitaGL's own buffers are taken before this point. They have not been itemised yet; see 8. |
| vitaGL RAM | 58,482 KB free at start [Vita log] | Textures fall back here when VRAM is full (`texture_cache.cpp`, `vglAlloc(..., VGL_MEM_RAM)`). The GPU reads it from main memory: slower to sample, but **not a failure**. |
| newlib heap | 128 MB (VitaSDK default) | Holds map files, models, sounds and game state. It is separate from both GPU pools. |

The "3 KB free VRAM" reported after a map loads means VRAM is full and the rest spilled into vitaGL RAM: 8,192 KB of c1m1's world textures, then every character after them [Vita log]. Today's crash was not in either GPU pool; see 2.

## 2. The menu bounce and the shotgun crash: the heap, not the GPU (fixed)

`c1m2_streets: READ FAILED 0xFFFFFFFF (OUT OF MEMORY)` [Vita log]. The 54 MB reserve plus c1m4 left too little heap, and `v_shotgun_spas` failed to load. (A later log shows the heap growing to 96 MB, so the limit is between 96 and 128 MB, not the 80 MB first guessed.)

The whole `.vmap` stayed in the heap all map long. On c1m2, 29 of its 35 MB is GPU-only data, already copied into GPU buffers [Host]:

| Section | Size |
|---|---|
| prop vertices | 12.1 MB |
| prop colours | 13.2 MB |
| prop indices | 3.6 MB |
| world vertices and indices | 0.9 MB |

**First attempt, withdrawn:** reserve a block the size of the largest map at startup. That was 54 MB on the card, which filled the heap and caused the shotgun crash.

**Fix:** the map is read without its five GPU-only sections (`vmap_compact.h`). The world renderer streams them from the file into GPU buffers through a 1 MB window, checking indices as the parser did. Resident map data [Host, vmap_compact_test]:
- c1m1: 26 MB → 3.9 MB
- c1m2: 34.6 MB → 4.8 MB

No reconversion is needed. **Not verified on the Vita yet.**

## 3. Where the memory goes, c1m1_hotel [Vita log unless marked]

| Category | Allocations | Bytes | Where it lives | Needed? | Could it be shared or moved? |
|---|---|---|---|---|---|
| Framebuffers, depth, vitaGL internals | ? | ~45 MB of CDRAM is already gone at init ([Est]: 128 MB CDRAM − 83 MB free) | VRAM | yes | needs vitaGL's own accounting (8) |
| HUD, menu, particles, startup models | 85 textures | 11,798 KB of textures; 10,129 KB of VRAM gone between init and "after load" | VRAM | yes | particle sheets 5.8 MB (splashsprites 1.3 MB, flares 1.3 MB); see 6 |
| World textures | 328 | 58,520 KB of file data: 50,030 KB in VRAM, 8,192 KB spilled to RAM | VRAM, then RAM | every one is used by a draw [Host] | 4 and 5 |
| — of which baked infected tints (corpse piles) | 72 | 12,287 KB | | yes, 10 prop models | **4: biggest single win** |
| — of which lightmaps (RGBA8) | 8? | 5,120 KB | | yes | none without quality loss |
| — of which skybox (RGBA8) | 6? | 4,096 KB | | yes | DXT1 would band; left alone |
| Common infected | 6 models × 8 = 48 uploads | 8,190 KB | RAM (VRAM was full) | yes | duplicates (5) and tints (4) |
| Weapons and items (world and view models) | ~22 models | ~4.8 MB | RAM | yes | duplicates (5) |
| Survivors | 3 models | 2,046 KB | RAM | yes | |
| Map vertex and index buffers | 702 chunks + props | not yet measured on hardware; c1m2's file holds 811 KB of vertices and 116 KB of indices, while prop data looks much larger (see 7) | vitaGL (glBufferData) | yes | 7 |
| Map file kept in the heap | 1 | 26 MB (c1m1), 35 MB (c1m2), 43 MB (c2m1) | heap | partly (see 7) | 7 |

The texture side is already compressed. c1m1's world textures are 270 DXT1 (37.5 MB), 46 DXT5 (11.8 MB) and 12 RGBA8 (9.2 MB: lightmaps and sky) [Host]. None of the DXT5 textures has a fully opaque alpha, so none can drop to DXT1. Mipmaps are full chains, kept on purpose.

## 4. Tint infected skins on the GPU, not in the files (done, needs reconversion)

**Measured:** the converter bakes each (outfit, skin row, clothing row) as its own 512×512 DXT1 texture (`assets.cpp` `infected_texture`).
- On c1m1 that is 72 world textures (12.3 MB) for 10 corpse-pile prop models [Host].
- The commons add 48 more variant textures (8.2 MB).
- The game itself keeps one base texture per outfit, plus a small gradient palette, and tints in the shader [Data].

**Done:** each outfit's base is kept once, and the character and world prop shaders tint it.
- **Format:** DXT1 with the mask and luminance packed together scored 30.9 dB against the exact colours, worse than the old baked DXT1's 38.6 dB, so it was rejected. DXT5, with the luminance in alpha and the mask in colour (no endpoint inset), scores **44.2 dB** [Host, six commons materials, 24 variants].
- **Memory [Est]:** 18 bases × 341 KB ≈ 6.1 MB, against 20.5 MB of baked textures on c1m1, so about 14 MB saved.
- **Tests:** `tint_test` checks that the shader's lookup matches the bake to within rounding.

## 5. Opportunity: the same texture uploaded more than once (fixed in this build)

**Measured:** 39 duplicate uploads, 6,655 KB in all, up to leaving c1m1 [Vita log].
- Each character model loaded its own copy of shared textures. For example, `cim_head_bald_v0..v3` was uploaded 4 times (4 models share that head), and `cif_head_longhair_*` twice.
- `w_pistol_a`, `plaster14_burning` (×3) and `seagull_group` (×2) were also uploaded more than once.

**Fix:** a shared texture registry keyed by `.vtex` name with reference counts (`render::acquire_vtex` / `release_vtex`), used by every character model. It is freed when the last user lets go. Material settings stay per model, since only the GL texture is shared.
- **Expected:** about 5–6.6 MB back. **Not measured on hardware yet.** The next log's character lines say "N shared".

A content-hash check of all 328 c1m1 world textures found **no** identical files under different names [Host]. The world texture cache already loads each name once.

## 6. Smaller items, not acted on

- **Particle sheets (5.8 MB):** kept resident at all times. They could load per map, from the systems the map actually uses. Saving: a few MB, depending on the map.
- **Menu background (682 KB, RGBA or DXT):** only needed while the menu is open. Low value.
- **Atlasing HUD icons:** HUD textures total 776 KB, so allocator overhead on them is small. Not worth the complexity.

## 7. Map file and buffers (heap, not VRAM)

The whole `.vmap` stays in the heap for the whole map. Collision, PVS, entities and props read it directly.
- The render sections (vertices, indices, prop vertices, prop colours: 3.6 MB on c1m2) are copied into vitaGL by `glBufferData`, so they exist twice.
- On c1m2, the collision planes take 3.2 MB [Host].
- My section walk of the rest of the c1m2 header went wrong after the prop sections, so those sizes are not reliable yet. `vmapinfo` should print every section's size before any work here.

A later step could keep only the CPU sections, freeing the render copies after upload. That saves heap, not VRAM.

## 8. Not measured yet

These need vitaGL-side accounting:
- per-category VRAM for framebuffers and depth;
- the size of vitaGL's vertex streaming pool (`vglInitExtended(0x800000, ...)`);
- the largest free block, versus total free (`vglMemFree` reports the total);
- allocator overhead.

The next step is to log the CDRAM layout at init: color surfaces, depth and stencil, and pools.

The 9 MB of VRAM and 29 MB of vitaGL RAM still in use after leaving c1m1 is the common infected, view models and arms. These stay loaded across maps on purpose. Whether they get reloaded (a leak) or reused depends on the second map, which never loaded; the next log will show it.

## Ranked plan

| # | Change | Saving | Complexity | Risk | Status |
|---|---|---|---|---|---|
| 1 | Stream map GPU data, keep only CPU sections | ~22–30 MB of heap per map | medium | low | **done, not verified on hardware** |
| 2 | Shared model textures | 5–6.6 MB of GPU memory | low | low | **done, not verified on hardware** |
| 3 | Tint infected skins in the shader | ~14 MB on c1m1 | medium | low–medium | **done, needs reconversion, not verified on hardware** |
| 4 | Log vitaGL's CDRAM layout and largest block | measurement | low | none | **done (section 10), not yet run on hardware** |
| 5 | Particle sheets per map | 2–5 MB | low–medium | low | measured, not acted on (section 10) |
| 6 | Prop geometry in vitaGL's RAM pool | 12–28 MB of VRAM per map [Host] | low | low | **done, not verified on hardware** |
| 7 | Lightmaps and opaque RGBA8 as RGB | 25% of those textures (c1m1 lightmaps: 1.25 MB) | low | low | **done, not verified on hardware** |
| 8 | Shared identical prop colour buffers | 0.1–0.6 MB of RAM per map [Host] | low | low | **done, not verified on hardware** |

Items 2 and 3 together reach the 8–16 MB target on c1m1, on paper. The next Vita log will confirm it or not.

## 9. GPU memory not freed between maps (fixed, verified on the Vita)

vitaGL frees deleted textures and buffers from its purge lists only some frames later. We build it without `HAVE_GC_ON_FINISH`, so `glFinish` doesn't free them either. [Vita log, 0.49 test]:

| Point | Free VRAM | Free vitaGL RAM pool |
|---|---|---|
| Boot | 83 MB | 58 MB |
| Just after leaving c1m1 | 53 MB | 34 MB |
| c1m2 loaded | 0.1 MB | 0.3 MB |

On c1m2, 9 world textures and every model texture loaded after that point failed and drew white.

**Fix:** `leave_map` calls `glFinish()` and then vitaGL's `drain_garbage_collector()`. **Verified on the Vita** (log51): c1m1 to c1m4 in one run, 0 failed textures, 72 MB of VRAM free after each map was left.

## 10. Phases 2–9 of the optimisation brief (0.49, this build)

Every item below is built and host-tested only. None is verified on the Vita yet. The next Vita log has lines for each one: `memory after vitaGL init`, `memory map loaded`, `memory in play`, `memory left the map`, `props: ... share another's colours`, `textures: ... shared`, and `reflections:`.

### Phase 2: deduplication

- **One registry for every texture.** World, model, particle, HUD, health panel and menu textures all go through `acquire_vtex` (`source/render/texture_cache.cpp`), which keys each texture on name, filter and edge clamp.
- **Identical contents share one upload.** On a name miss, the file is read and hashed (FNV-1a 64 over the `.vtex` bytes). Identical contents under another name reuse the existing upload, and the log says which name was matched.
- **Release by reference count.** Each upload is reference-counted, so a map's world textures that a model also uses are uploaded once and survive the map's unload.
- **Prop colour buffers.** Props whose per-instance baked colours are byte-identical share one buffer, found through a hash map at load. [Host] duplicates: c1m3 573 KB, c1m1 643 KB, c1m2 89 KB.

### Phase 3: formats and mipmaps

| Category [Host, converted files] | Format | Size |
|---|---|---|
| Infected models | DXT1 | 16.9 MB |
| Lightmaps | RGBA8 | 16.4 MB (all maps) |
| Skybox | RGBA8 | 8.2 MB |
| Urban props | DXT1 + DXT5 | 15.9 MB |
| Particles | DXT5 | 4.0 MB |

- **Formats were already right.** Every other category is DXT1 or DXT5.
- **Lightmaps lose an alpha that nothing reads.** Lightmap alpha is only 0 or 255, and the world shaders read only `.rgb`. Single-level RGBA8 textures with no used alpha (the lightmaps) are now stored as `U8U8U8_BGR`: 3 bytes per texel, lossless.
  - [Vita log] Mipmapped ones are left alone: vitaGL refused a mipmapped 3-byte linear texture (GL error 0x0501).
  - [Vita log] c1m1 saved 2.3 MB this way.
- **Saving.** A quarter of those textures, which is 1.25 MB of c1m1's 5 MB of lightmaps.
- **Mipmaps were left alone.** Their share is the usual third, and dropping them would cost aliasing and texture-cache misses.

### Phase 4: atlasing (not done, by decision)

- **Why not:** world materials tile (repeat addressing), and an atlas breaks repeat unless every shader wraps UVs itself. That costs fragment instructions, which were measured at 0.3–0.5 ms each on full-screen passes (task 13a).
- **No measured case for it:** texture binds are not where frame time goes in any measured scene.
- **Lightmaps are already atlased** into 512×512 pages.

### Phase 5: residency

- **Particle sheets** (4 MB of DXT5) stay resident for every map.
- **Why they stay for now:** a per-map subset needs the list of particle systems each map can spawn. That list comes from the map's entities and the weapons, and it isn't collected yet.
- **Biggest win so far:** the residency step that mattered was freeing a map's GPU data on leave (section 9), which is now verified.

### Phase 6: geometry and buffers

- **Prop buffers in the RAM pool were tried and replaced.** First all prop geometry went to the RAM pool (`GL_DYNAMIC_DRAW`). [Vita log] c1m1's textures then fit entirely in VRAM, but the GPU took about 18 ms on views that had taken about 10 ms. Now a map's textures load first and its geometry after, `GL_STATIC_DRAW`, so the geometry spills to the RAM pool only once VRAM is full.
- **[Host] prop GPU data:**

  | Map | Prop data | Without shared colours |
  |---|---|---|
  | c1m3 | 28.4 MB | 27.8 MB |
  | c1m1 | 20.7 MB | — |
  | c1m2 | 28.8 MB | — |

- **Why the order matters.** On the Vita this data used to fill VRAM before the textures loaded (c1m3 loaded with 7 KB of VRAM free). With textures first, it's the geometry that goes to the RAM pool.
- **Not yet confirmed.** The next log's "geometry memory" lines and GPU samples will show whether this order holds up.

### Phases 7–8: framebuffers and allocator

At boot, the log records:
- the system's free user memory, CDRAM and phycont memory before vitaGL;
- every vitaGL pool's total and free space after its init. VRAM total minus free there is the display colour surfaces, depth and stencil, and vitaGL's own buffers.

At each load point, it records the largest block that can still be allocated in VRAM and in the RAM pool. vitaGL keeps its free lists private, so the largest block is found by trial allocations, halving to 64 KB. It is called only while loading, never per frame.

### Phase 9: memory log points

| Point | Log line |
|---|---|
| Boot | `memory after vitaGL init` |
| Each map loaded | `memory map loaded` |
| Lowest free VRAM in play | `memory in play` (lowest) |
| Leaving a map | `memory left the map` |

The scenarios to run are c1m1 to c1m4 in one sitting, a horde on c1m3, and the pause menu.

### Reflections (cube maps)

- **New file per map.** Each map gets a `maps/<name>.venv` file (`source/shared/venv_format.h`).
- **Size in VRAM.** Cube faces are stored decoded as RGB, without mips, 32×32. A cube is 18 KB in VRAM; c1m3's 78 cubes are about 1.4 MB.
- **Only reflecting materials pay.** Only LightmappedGeneric materials with `$envmap` use the reflection programs. Every other surface draws as before.

### First Vita log of these changes (0.49, c1m1 to c1m3)

| Point | Free VRAM (largest block) | Free RAM pool (largest block) |
|---|---|---|
| After vitaGL init | 83.2 MB (83.2) | 58.5 MB (58.4) |
| c1m1 loaded | 15.5 MB (15.5) | 38.7 MB (38.7) |
| Left c1m1 | 66.8 MB (57.5) | 58.8 MB (58.5) |
| c1m2 loaded | 2.9 MB (2.9) | 30.1 MB (30.0) |
| Left c1m2 | 67.2 MB (54.6) | 58.1 MB (**28.4**) |
| c1m3 loaded | 13.4 MB (13.3) | 30.3 MB (18.7) |

- **The pools fragment across maps.** After c1m2, half of the free RAM pool is outside its largest block.
- **What stays loaded between maps:**
  - about 16 MB of VRAM: models loaded during play, such as weapons and survivors, which stay resident on purpose;
  - the cube maps and their masks: 4.3 MB on c1m3, mostly the 17 mask textures.
- **A possible next step:** load the per-map common infected before the map's own data, so the long-lived uploads sit at one end of the pool.

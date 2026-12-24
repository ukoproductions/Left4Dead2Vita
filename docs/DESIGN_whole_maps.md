# Whole maps on the Vita (task 16b-2): design

**Status: built.** Phase A 0.23.0, phase B 0.24.0, phase C 0.55.12. Phase D was left out: most props have one
level of detail only, and nothing is streamed.

Tags as in `docs/PLAN_faithful_port.md`. The measurements are in `docs/SPEC_maps.md` §4
(host, 2026-12-03) and below.

## 1. What a whole map costs

| | c1m1_hotel | c2m1_highway |
|---|---|---|
| World only (brush faces, displacements, lightmaps, collision): `.vmap` | 2.3 MB | 5.2 MB |
| World textures (max 512 px, DXT) | 22.3 MB (96) | 17.0 MB (83) |
| Props baked into the mesh (today's method) | ~78 MB | ~150 MB (estimated) |
| Props as one copy per model (LOD0) | 335 k tris, about 12 MB | 609 k tris, about 22 MB |
| Baked prop lighting (one colour per vertex per placed prop) | about 8.5 MB | about 17 MB |

- The world fits whole.
- Props only fit if each model is stored once and drawn once per placement (instancing).
- Prop textures are not counted yet. VRAM free after start-up is about 84 MB.

## 2. What the game does ([SDK], to follow)

1. **PVS.** The engine:
   - finds the camera's leaf by walking the BSP nodes;
   - takes the leaf's cluster;
   - decompresses that cluster's row of `LUMP_VISIBILITY` (run-length zeros);
   - draws only leaves whose cluster is set.

   World faces belong to leaves (`LUMP_LEAFFACES`). Static props list their leaves in the
   sprp leaf lump.
2. **Prop fade.** A prop fades out between `fademindist` and `fademaxdist`, times
   `fadescale`. It never fades when `fademaxdist` ≤ 0. Things to confirm before implementing:
   - the exact formula;
   - any engine-wide scale (for example `r_propsmaxdist`);
   - the screen-width rule (`maxpropscreenwidth` = -1 on these maps).

   They are confirmed from the SDK text and, if needed, [Bin] facts from the install's
   engine/client binaries.
3. **Model LOD.** The VTX switch points against the engine's screen-size metric. This saves
   4–7% here, so it comes last.

## 3. Proposed format and runtime

### `.vmap` version 7 (the converter writes it; version 6 files still load)

- **World:** as now (chunks of 512 units). Each chunk also lists the clusters its faces'
  leaves are in.
- **Visibility:**
  - BSP nodes (plane, children) and leaves (cluster), for finding the camera's leaf;
  - the compressed PVS rows, byte for byte from the map.
- **Prop models:**
  - each model used by the map, once;
  - vertices: position, normal, UV;
  - indices in vertex-cache order;
  - materials and skins;
  - LOD switch points, and each LOD's index range.
- **Prop instances:**
  - 3×4 transform, model, skin;
  - fade min/max/scale, flags;
  - cluster list;
  - an offset into the colour stream (baked `sp_hdr_N.vhv` lighting) or, for props without
    it, the leaf ambient cube.
- **Colour stream:** RGBA8 per vertex per placed prop.

### Runtime, each frame

1. Find the camera's cluster and decompress its PVS row (about 140–230 bytes).
2. World chunks: draw if any of the chunk's clusters is visible, then frustum-test as now.
3. Props: cluster test, frustum test, fade distance.
   - Draw each visible prop with its transform as a uniform and its colour stream at its
     offset.
   - Sort by model and material to cut state changes.
   - Fading props go in the blended pass.

### Risk: draw calls

- Each placed prop is one or more draw calls.
- A view of a few hundred props could cost several milliseconds of CPU in vitaGL.
- The CPU has room at the user's clocks: 6–8 ms of 16.7.
- This is measured first. If it is too high, props of the same model are batched within a
  cluster.

### Streaming ([Ours], only if memory requires)

- The PC game loads the whole map.
- If prop colours plus textures do not fit, they load by area from the memory card on a
  background thread, as the player moves. The Vita read 19 MB/s in task 14d.
- Built only if the measurements in phase B say it is needed.

## 4. Phases (each measured on the Vita before the next)

| Phase | What | Shows |
|---|---|---|
| A | Whole maps without props: PVS for world chunks, maps converted whole | world memory and GPU, PVS working, load time |
| B | Prop instancing with PVS and frustum (no fade yet) | memory, draw-call cost, GPU |
| C | Prop fade per the confirmed [SDK] rule | identical behaviour to PC |
| D | Prop LODs; streaming only if B showed memory is short | |

- The `--bbox` region stays as a debugging option.
- Conversion through `l4d2vita-convert` follows once a phase converts the whole map.

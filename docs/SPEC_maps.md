# Maps from the user's own compiled maps (task 16b)

Tags as in `docs/PLAN_faithful_port.md`: [Data] the user's install, [SDK] the public Source SDK
2013 (read, not copied), [Bin] facts from the install's binaries, [Obs] observed, [Ours] our
choice (debt), [Pending] to be confirmed.

`mapconv` reads only the user's own files. Until task 16b, the converter read third-party
decompiled VMFs. Those copies of Valve's maps are now removed from the repository, along with
the `third_party/left4dead2_decompiled_maps` submodule.

## 1. Finding a map

- **[SDK]** The engine opens a map as `maps/<name>.bsp` through the `GAME` search paths
  (`docs/SPEC_filesystem.md`). `mapconv <name>` does the same, add-ons included with
  `--addons`, and reads maps inside VPKs. A path to a `.bsp` file also works.
- **[Data]** The 62 retail maps are loose files in `left4dead2/maps/` (version 21).
- **[SDK]** Lump files `maps/<name>_l_<n>.lmp` replace single lumps of the map when it loads,
  later indices last. Each has a 20-byte header: lump offset, lump id, lump version, length, map
  revision. Then come the lump's bytes.
- **[Data]** `update/maps/` holds 58 of them:
  - 57 replace the entity lump;
  - one (`c11m3_garage_l_1.lmp`) replaces the brush lump (18).
- **[Data]** The revision in a lump file's header does not match the map's own (c1m1: map 12,
  lump file 1234), and the game uses these files anyway.
- **[Pending]** `update/maps/` also holds 44 `<name>_h_0.lmp` and 20 `<name>_s_0.lmp`, all of
  them entity lumps. When the engine uses them instead of `_l_` is not known yet (they are not
  the `_l_<n>` names in the SDK). Not applied.

## 2. What is read, and where it goes

| BSP data ([SDK] `bspfile.h`, L4D2 lump order) | Used for |
|---|---|
| Faces of model 0 and of static brush entities, texinfo, texdata | Drawn surfaces, materials, planar UVs (`bspmesh`) |
| `LIGHTING_HDR` with `FACES_HDR` | Lightmaps, tone-mapped (`bspmesh`) |
| `DISPINFO` (26), `DISP_VERTS` (33), `DISP_TRIS` (48) | Displacement surfaces and collision (`disp::build_bsp`) |
| `BRUSHES`, `BRUSHSIDES`, `PLANES`, `LEAFBRUSHES`, nodes, leaves | Collision brushes with vbsp's bevel planes |
| Leaf ambient lighting | Lighting for props without baked vertex light |
| Game lump `sprp` (version 9, 72-byte records) | Static props (`prop_static`) |
| `ENTITIES` (0), or its lump file | Every other entity: spawn, fog, sky, dynamic and physics props, brush entities |
| `PAKFILE` | Materials the map patches (cubemaps), baked prop lighting `sp_hdr_N.vhv` |

### Displacements

- **[SDK]** `ddispinfo_t` (176 bytes) gives:
  - the start position, the corner of the base face where the grid starts;
  - the first vertex and the first triangle;
  - the power (2–4);
  - `minTess`, contents, and the base face.
- **[SDK]** `dDispVert` (20 bytes) holds a direction, a distance and an alpha.
- **Grid rule:**
  - The base face's corners are taken in winding order from the one nearest the start
    position.
  - Row `i` runs along c0→c1 and column `j` along c0→c3. The vertex is at `vert_start + j·n + i`.
  - Each displaced point is the flat grid point plus `vec × dist`.
  - Two triangles per cell, with the diagonal alternating in a checkerboard.
- **[Data]** The Hammer flags are stored in `minTess` when its top bit is set: 0x2 no physics,
  0x4 no hull collision, 0x8 no ray. All 16,306 displacements in the 62 maps use only these
  bits.
- **Checked:** on c1m1, c2m1 and c5m3, the BSP displacements match BSPSource's decompile:
  - 1,652 surfaces;
  - positions within 0.04 units;
  - identical alphas and flags.
- **[Obs]** The lightmap is laid out over the grid, not by the face's lightmap vectors. Luxel
  s = v·size[0] and t = u·size[1], with u and v in the file's own winding. This was measured in
  task 12 by lighting continuity on c2m1, and is unchanged.

### Static props

- **[SDK]** Fields of the version-9 record:
  - origin, angles;
  - model (dictionary index);
  - first leaf, leaf count;
  - solid, flags, skin;
  - fade min/max distance, lighting origin;
  - forced fade scale;
  - min/max CPU and GPU level;
  - diffuse modulation.
- They become `prop_static` entities with Hammer's key names (`fademindist`, `disableshadows`,
  ...). Values keep full float precision. The decompiled VMFs had angles rounded to 4 decimals,
  which shifted prop collision hulls slightly.

### Brush entities

- **[SDK]** A brush entity names its compiled model `"model" "*N"`. The model's box is stored
  relative to the entity's origin. `bsp::entity_map` gives the entity that box, so `fog_volume`
  regions work as they did with VMF solids.
- **[SDK]** vbsp consumes some entities and they are not in the compiled map:
  - `func_detail` (merged into the world);
  - `env_cubemap`, `info_lighting`;
  - `info_overlay` (moved to the overlay lump; not drawn yet);
  - `func_ladder` (becomes `func_simpleladder`).

## 3. Checks against the old (VMF) conversion

On the three test regions the output from the `.bsp` alone matches the earlier VMF-assisted
output:
- vertices, triangles and draw calls are identical;
- c1m4 is the same size to the byte.

The differences:
- **Collision planes:** c1m1 +2, c2m1 −52. They come from prop collision hulls built with the
  exact float angles.
- **Displacement collision:** three more prisms at the edge of the c2m1 region. A displacement
  is now included when its surface reaches into the region, which is the same rule the render
  mesh uses.

## 4. Not done yet (task 16b-2)

- A whole map converts:
  - c1m1: 2.2 million triangles (2.17 million of them props), 80 MB `.vmap`, 2 min 40 s;
  - too much for the Vita to hold or draw at once.
- **[SDK]** The game draws only what the visibility data (PVS, `LUMP_VISIBILITY`) says can be
  seen from the camera's cluster. Props fade out between `fademindist` and `fademaxdist`, and
  models switch LOD.
- These are needed before whole maps run on the Vita. The `--bbox` region stays as a debugging
  option.

### Measured for task 16b-2 (host, 2026-12-03)

| | c1m1_hotel | c2m1_highway |
|---|---|---|
| Leaves / visibility clusters ([Data] `LUMP_VISIBILITY`) | 7,053 / 1,812 | 3,760 / 1,108 |
| Static props (sprp v9) / unique models | 1,748 / 185 | 2,043 / 221 |
| Props that never fade (`fademaxdist` ≤ 0) | 547 | 666 |
| `fademaxdist` of the rest | 500–3,000 | 500–4,500 |
| Prop triangles, every instance at LOD0 | 1.94 M | 3.93 M |
| The same at each model's last LOD | 1.81 M | 3.76 M |
| Unique models' LOD0 triangles (stored once) | 335 k | 609 k |
| Models with 1 / 2 / 3 LOD levels | 160 / 18 / 7 | 194 / 16 / 11 |

- [Data] worldspawn `maxpropscreenwidth` is -1 on both maps.
- [Data] Fade scale is 1.0 on every prop but three.
- Prop LODs remove only 4–7% of the triangles, because most models have one level.
- Storing each model once instead of every placed copy is 6 times smaller.
- From the c2m1 test region's start (the highway views measured on the Vita):
  - The PVS holds 72–78 of 1,108 clusters.
  - Of the region's 112 props (331 k triangles), 321 k–330 k triangles are within fade distance
    and in the PVS (by the prop's origin leaf).
  - The props there are close and visible, as on PC, so fading and PVS cut almost nothing
    there.
- From the c1m1 test region's spawn, 301 k of 496 k triangles remain (39% culled, nearly all of
  it by PVS).
- Converted prop vertices: 1.07–1.18 per triangle, all distinct (foliage cards and hard edges;
  0.81 by position alone). Vertex-cache order lowers FIFO-16 misses only from 1.21 to 1.18 per
  triangle.
- Five models make up about half of the region's prop triangles: shrub walls, giant trees, a
  bus, guardrails, a race car.

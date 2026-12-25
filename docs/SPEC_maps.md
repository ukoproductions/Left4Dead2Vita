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
| `LIGHTING_HDR` with `FACES_HDR` | Lightmaps (`bspmesh`); light of lamps with a style apart, in `.vlamp` (docs/SPEC_light.md) |
| `DISPINFO` (26), `DISP_VERTS` (33), `DISP_TRIS` (48) | Displacement surfaces and collision (`disp::build_bsp`) |
| `BRUSHES`, `BRUSHSIDES`, `PLANES`, `LEAFBRUSHES`, nodes, leaves | Collision brushes with vbsp's bevel planes |
| Leaf ambient lighting, `WORLDLIGHTS` | Light on props without baked light and on what moves (`.vlgt`) |
| Game lump `sprp` (version 9, 72-byte records) | Static props (`prop_static`) |
| `ENTITIES` (0), or its lump file | Every other entity: spawn, fog, sky, dynamic and physics props, brush entities |
| `PAKFILE` | Materials the map patches (cubemaps), baked prop lighting `sp_hdr_N.vhv` |
| The materials' own keys (colours, light of their own, moving pictures) | `.vlamp` (`look`) |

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

- **Collision (0.66.3, [Bin] engine.dll 0x10163060, the same as the SDK's `SweepAABBTriIntersect`):** a moving
  box is swept against the triangles themselves. Until 0.66.2 each triangle was a wedge 4 units thick; walkers
  caught on the wedges' edges, most of all where two displacements meet. A box that does not move is "inside"
  when it overlaps a triangle.

### Sweeping a box (0.66.3)

- **[Bin]** engine.dll 0x1014d640: a brush is passed when the box starts and ends in front of one of its planes, or
  leaves it before it enters another. A box stops 1/32 unit short of what it meets.
- **[Bin]** A trace meets the world first. An entity's hit replaces the world's only when it is nearer, so with a
  lift level with the floor it is the floor that is stood on.
- Physics props without a name that nothing can break are part of the world here. They still count as things that
  move when somebody climbs over them (`loose_prop`).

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
  - `func_ladder` (its brushes become part of the world; see section 7).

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

## 4. What a whole map costs (measured for task 16b-2)

Done since: whole maps with visibility (0.23.0), each prop model stored once (0.24.0), props fading with
distance (0.55.12). Lower-detail prop models are not used: they would save 4 to 8 % of the triangles. What the
maps carry since 0.65.0 for breaking things is in `docs/SPEC_breakables.md`, section 8.

What was measured then:

- A whole map converts:
  - c1m1: 2.2 million triangles (2.17 million of them props), 80 MB `.vmap`, 2 min 40 s;
  - too much for the Vita to hold or draw at once.
- **[SDK]** The game draws only what the visibility data (PVS, `LUMP_VISIBILITY`) says can be
  seen from the camera's cluster. Props fade out between `fademindist` and `fademaxdist`, and
  models switch LOD.
- The `--bbox` region stays as a debugging option.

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

## 5. Level changes and the players' start (0.66.0)

- **[Bin]** The game removes a level change (`info_changelevel`, `trigger_changelevel`) as the map starts when:
  - its `map` is empty or names this very map;
  - its `landmark` is empty;
  - or its spawnflags have the 2 set.
- **[Data]** Some maps keep one of these in their start saferoom. c1m2's names c1m2 itself.
- The converter leaves them out when it looks for the start: the saferoom with a level change in it is the end
  one. Before 0.66.0, c3m3_shantytown opened in its end saferoom because of this.
- The game's runtime removes them too, so a way out of the map is always the true one.

## 6. What the nav files carry for the director (0.66.0)

- **[Data]** Each area in a `.nav` file lists the areas that can be seen from it: "potentially" (some of it) or
  "completely" (all of it). The file also says how bright each corner of an area is.
- **[Data]** In version 16 (all campaign maps) an entry is the area's place in the file. In version 15 (the
  tutorials) it is the area's id. An area can also take over the list of another one, which it names by id.
- `mapconv` writes these lists to `<map>.vvis`, beside `<map>.vnav`. Both number the areas the same way.
- **Size:** 0.1 to 3 MB a map. The game keeps the file in memory while the map is loaded.
- The layout is in `source/shared/vvis_format.h`. What the lists are for is in `docs/SPEC_director.md`,
  sections 8 to 10.
- **Kept since 0.66.0 too:** the brushes of `func_nav_attribute_region` entities, which mark areas of the mesh.

## 7. Ladders (0.66.0)

- **[SDK]** A brush can be climbed when its contents have `CONTENTS_LADDER`.
- **[Data]** 3,308 of them belong to a `func_simpleladder`. That entity gives the climbing side and the team: 0 for
  everybody, 2 for the infected of versus.
- **[Data]** 52 more are brushes of the world (29) or of another entity (23), in 26 maps.
  - **[Bin]** 0x102d2f00: the infected climb them on every side. A survivor does so on every side except one whose texture
    is `TOOLS/CLIMB_VERSUS` or `noclimb`.
  - Survivors can therefore use 18 of them. No Mercy's subway has two. Others are a drainpipe on c2m2, the
    scissor lift on c8m3, and the back of the dumpster that c11m2's crane lowers.
- The converter writes the numbers of the sides that are the infected's into the map (`ladder_sides`,
  `source/shared/vmap_format.h`). A map converted before 0.66.0 has no such list, and these ladders are missing there.
- The bots' ways are linked anew when such a ladder appears, goes or has moved.

## 8. Brush entities stored turned (0.66.0)

- **[SDK]** A piece of a map can be placed turned (`func_instance`). vbsp then keeps the brushes of its entities as they were
  drawn and gives the entity `angles`. The game turns the model by them.
- **[Data]** 488 brush entities are stored that way. 240 of them are the panes in c1m3's mall, at 45° to the walls.
- Until 0.66.0 the converter ignored the angles, so doors, panes, signs and triggers stood askew in their frames.
- The axis of a `func_door_rotating` and of a `func_rotating` is turned by the angles too.
- Checked: c1m3's 240 panes, 33 of which were stuck in the world before and none now.

## 9. The entity lump

- What counts is the lump after the update's patches (`<name>_l_0.lmp`, section 1). The .bsp alone gives the state of
  2009: other triggers, no scripts, no ladders of later fixes. `mapconv` applies the patches, and tools that look at a map's
  entities have to do the same.
- The patches also bring classes the .bsp does not know, such as `script_trigger_once` and `script_nav_blocker`
  (`docs/SPEC_entities.md`, section 4).
- Every brush entity class the game acts on keeps its brushes in the `.vmap` since 0.66.0. Before that,
  `func_button_timed`, `func_platrot`, `func_extinguisher`, `trigger_look`, `trigger_escape` and the fog, colour and rain
  volumes were dropped.

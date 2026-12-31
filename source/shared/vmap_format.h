// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Runtime asset formats shared by the host converter (tools/l4d2conv) and the Vita viewer.
//
// Both files are little-endian (x86 host and ARM Vita are both LE), made of fixed-size POD
// structs laid out exactly as below, and designed to be loaded with a single read and used
// in place. All section offsets are absolute file offsets, aligned to 16 bytes.
//
// Coordinates are Source units (1 unit = 1 inch), Z-up, right-handed, as in the VMF.
// Triangles are counter-clockwise when seen from their front side.
//
// No STL, no exceptions: this header must compile with arm-vita-eabi-g++ as well.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace vmapfmt {

// ---------------------------------------------------------------------------------------
// .vmap : one converted map region
// ---------------------------------------------------------------------------------------
constexpr char     kVmapMagic[4] = {'V', 'M', 'A', 'P'};
// v2 (task 8): Vertex::normal[3] carries the WorldVertexTransition blend factor; displacement
// vertices have smooth normals.
// v3 (milestone 9): CollisionBrush::contents holds Source CONTENTS_* bits (exact, from the
// compiled BSP when available) and brushes include vbsp's bevel planes.
// v4: sky_texture names the map's 2D skybox (six consecutive TextureRefs).
// v5: baked lighting. Vertex gains lightmap coordinates, Draw a lightmap texture (atlas page).
// v6: Draw::lightmap may be kVertexColor (props: Vertex::lm holds an RGBA8 colour).
// v7 (task 13a): VmapHeader::fog, the region's env_fog_controller settings.
// v8 (task 16b-2): visibility. The compiled map's BSP tree (VisNode[], one int16 cluster per
// leaf), its compressed PVS lump unchanged, and each chunk's list of clusters.
// v9 (task 16b-2 phase B): props stored once per model and skin (PropModel, PropVertex, prop
// indices and draws) and placed by PropInstance, each with its own baked colours.
// v10 (task 24): the compiled entity lump (text, unchanged) and separate brush entity models
// (BrushModel: own chunks and collision brushes, moved at runtime); PropInstance::entity.
// v11 (glass shatter): prop_breaks, the pieces a breakable prop breaks into ([Data] the "break"
// blocks of its .phy), each an extra PropInstance hidden until the break (PROP_BREAK_PIECE).
// Older files are rejected (reconvert with mapconv).
constexpr uint32_t kVmapVersion  = 12;  // v12 (0.51.2): prop vertices carry normals
constexpr uint32_t kVmapOldestVersion = 11;  // v11 still read (its props without normals)
constexpr uint32_t kSectionAlign = 16;
constexpr uint32_t kNone         = 0xFFFFFFFFu;
// Draw::lightmap value: per-vertex baked colour. The 4 bytes of Vertex::lm are R G B A (half
// brightness, like lightmap pages: multiply by 2).
constexpr uint32_t kVertexColor  = 0xFFFFFFFEu;

struct Section {
    uint32_t offset;  // absolute file offset (0 when count == 0)
    uint32_t count;   // number of elements
};

// Distance fog (Source env_fog_controller). Fog amount at distance d from the eye:
// clamp((d - start) / (end - start), 0, 1) * max_density, blended toward `color` (0..1, as
// the map's gamma-space colour bytes / 255). far_z > 0: the map's far clip distance.
struct Fog {
    float    color[3];
    float    start, end;
    float    max_density;
    float    far_z;
    uint32_t enabled;  // 0: no fog (colour and distances unused; far_z still applies)
};

// The converter writes the map's start this far above the feet (VmapHeader::spawn_origin).
constexpr float kStartAboveFeet = 64.f;

struct VmapHeader {
    char     magic[4];        // "VMAP"
    uint32_t version;         // kVmapVersion
    uint32_t file_size;       // total bytes, for validation
    uint32_t flags;           // VmapFlags (0 before v0.66.0)
    float    bounds_min[3];   // render geometry bounds
    float    bounds_max[3];
    float    spawn_origin[3]; // suggested camera start: the feet + kStartAboveFeet
    float    spawn_yaw_deg;   // Source yaw: 0 = +X, 90 = +Y
    Section  vertices;        // Vertex[]
    Section  indices;         // uint16_t[] (chunk-relative, see Chunk::first_vertex)
    Section  draws;           // Draw[]
    Section  chunks;          // Chunk[]
    Section  materials;       // Material[]
    Section  textures;        // TextureRef[]
    Section  coll_brushes;    // CollisionBrush[]
    Section  coll_planes;     // Plane[]
    Section  strings;         // char[] (count = bytes), NUL-terminated names
    uint32_t source_name;     // string offset of the source map name (e.g. "c1m1_hotel")
    // First of six consecutive TextureRefs for the 2D skybox, in the order rt lf bk ft up dn
    // (Source/Quake 2: rt faces +X, lf -X, bk +Y, ft -Y), or kNone. Side faces cover the upper
    // half of the cube side ($basetexturetransform scale 1 2); the lower half repeats their
    // bottom row.
    uint32_t sky_texture;
    // v0.66.0 (with VMAP_LADDER_SIDES; the place was reserved before): the sides of climbable brushes that
    // only the infected climb ([Data] textured TOOLS/CLIMB_VERSUS or noclimb), as numbers into coll_planes.
    // The func_simpleladders, which say themselves who may climb them, are not in it.
    Section  ladder_sides;    // uint32_t[]
    Fog      fog;  // v7
    // v8: visibility, all empty when the map has none (every chunk is then drawn). [SDK]
    // public/bspfile.h: the engine finds the camera's leaf by walking the nodes, takes its
    // cluster, decompresses that cluster's row of the PVS, and draws only what is in a set
    // cluster. A camera in no cluster (outside the world, or in solid) sees everything.
    Section  vis_nodes;       // VisNode[]
    Section  vis_leaves;      // int16_t[]: each leaf's cluster, -1 = none (solid)
    Section  pvs;             // uint8_t[]: the LUMP_VISIBILITY bytes, unchanged: int32
                              // numclusters, then {pvs, pas} int32 byte offsets (from the start
                              // of this section) per cluster, then rows of bits where a zero
                              // byte is followed by a count of zero bytes
    Section  chunk_clusters;  // uint16_t[] (Chunk and PropInstance first_cluster, cluster_count)
    int32_t  vis_root;        // root node (model 0's head node); negative = -(leaf + 1)
    uint32_t cluster_count;   // = the PVS's numclusters
    // v9: instanced props. Each model's draws index its own vertices (prop_indices are relative
    // to PropModel::first_vertex); every draw's lightmap is kVertexColor and its colours come
    // from the instance (prop_colors[first_color + vertex]).
    Section  prop_vertices;   // PropVertex[]
    Section  prop_indices;    // uint16_t[]
    Section  prop_draws;      // Draw[] (first_index into prop_indices)
    Section  prop_models;     // PropModel[]
    Section  prop_instances;  // PropInstance[]
    Section  prop_colors;     // uint8_t[4][]: R G B A at half brightness (x2), as Vertex::lm
    // v10: map scripting. `entities` is the BSP entity lump text (count = bytes, NUL-terminated
    // by the writer), entity index = position of its { } block (0 = worldspawn).
    Section  entities;        // char[]
    Section  brush_models;    // BrushModel[]
    Section  prop_breaks;     // v11: PropBreak[]
};

enum VmapFlags : uint32_t {
    VMAP_LADDER_SIDES = 1u << 0,  // v0.66.0 `ladder_sides` was written (it may be empty)
    VMAP_LAMPS_APART = 1u << 1,   // v0.66.4 the baked light is without the lamps that change (<name>.vlamp has them, if any)
};

enum BrushModelFlags : uint32_t {
    BM_TRIGGER = 1u << 0,  // a trigger volume: never solid, never drawn
    BM_MOVER   = 1u << 1,  // a class that moves (button, door, movelinear, elevator, ...)
    BM_STAGE_SHIFT = 8,   // v0.62.8 bits 8..11, with BM_PROP: the damaged door model (PROP_STAGE_SHIFT) it belongs to
    BM_PROP    = 1u << 2,  // v10 (task 24b): the .phy hulls of an entity prop; no chunks, bsp_model = kNone
};

// A brush entity kept apart from the static world so it can move, hide or be used. Its chunks
// and collision brushes are in world space at the entity's spawn position; at runtime they are
// drawn and traced with the entity's offset from `origin`.
struct BrushModel {
    uint32_t entity;      // entity index in the lump
    uint32_t bsp_model;   // N of "*N"
    float    origin[3];   // spawn origin
    float    bounds_min[3];
    float    bounds_max[3];
    uint32_t first_chunk, chunk_count;
    uint32_t first_brush, brush_count;  // into coll_brushes (any contents, incl. non-solid)
    uint32_t flags;       // BrushModelFlags
};

struct PropVertex {
    float pos[3];  // model space
    float uv[2];
    float normal[3];  // v12: model space, unit ([Data] the model's vertex normal)
};
// A file's prop vertex size: v11 has no normal (pos, uv only).
inline uint32_t prop_vertex_size(uint32_t version) { return version >= 12 ? 32u : 20u; }

struct PropModel {
    float    bounds_min[3];  // model space
    float    bounds_max[3];
    uint32_t first_vertex;
    uint32_t vertex_count;  // <= 65536
    uint32_t first_draw;    // into prop_draws
    uint32_t draw_count;
};

enum PropFlags : uint32_t {
    PROP_TRANSLUCENT = 1u << 0,  // the model has a translucent draw (drawn back to front)
    PROP_START_DISABLED = 1u << 1,  // v10: an entity prop with StartDisabled 1 (hidden until Enable)
    // Task 19: the prop's prop_data "damage_table" is "glass" [Data]: it takes impact damage from
    // server.dll's glass table when something runs into it.
    PROP_DAMAGE_GLASS = 1u << 2,
    // v11: a piece of a breakable prop (a PropBreak's `piece`): not drawn until its prop breaks.
    PROP_BREAK_PIECE = 1u << 3,
    // v0.62.8: bits 4..7, with PROP_BREAK_PIECE: a door's damaged model ([Data] the "damageN" of
    // its model's door_options), N. The door is drawn as it and has its hulls (the BM_PROP model
    // with the same stage) once damaged that far. Its bits 16..31 hold its own prop_data:
    // dmg.bullets, dmg.club and dmg.explosive x 8 in 5 bits each, then blocklos.
    PROP_STAGE_SHIFT = 4,
    // Task 19: bits 16..31 hold an entity prop's health from its model's prop_data [Data]
    // (scripts/propdata.txt, following "base"); 0 = not breakable by damage.
    PROP_HEALTH_SHIFT = 16,
    // 0.55.13: bits 8..15 hold 255 minus the prop's render alpha ([Bin] a static prop's alpha
    // modulation, the lump's diffuse alpha; client 0x100b89e0 uses it for render mode 2). 0 reads
    // as opaque, so files written before 0.55.13 draw as they did.
    PROP_ALPHA_SHIFT = 8,
};
inline uint32_t prop_health(uint32_t flags) { return flags >> PROP_HEALTH_SHIFT; }
inline uint32_t prop_stage(uint32_t flags) { return (flags >> PROP_STAGE_SHIFT) & 0xFu; }
inline uint32_t prop_render_alpha(uint32_t flags) { return 255u - ((flags >> PROP_ALPHA_SHIFT) & 0xFFu); }

// A placed prop. World position = R * p + t with xform rows {R[0][0..2], t.x}, {R[1].., t.y},
// {R[2].., t.z}.
struct PropInstance {
    float    xform[12];
    float    bounds_min[3];  // world space
    float    bounds_max[3];
    uint32_t model;
    uint32_t first_color;    // into prop_colors; the model's vertex_count entries
    uint32_t first_cluster;  // into chunk_clusters; cluster_count 0 = always drawn
    uint32_t cluster_count;
    // The arguments of the prop's alpha property SetFade(scale, min, max) ([Bin] client
    // 0x100b8990): the entity's fademindist, fademaxdist, fadescale keys. For prop_static the
    // converter resolves the engine's CStaticProp::Init: min = max = 0 unless the lump's
    // STATIC_PROP_FLAG_FADES is set without SCREEN_SPACE_FADE (converted with 0.55.12 or later),
    // and scale 0 for models with STUDIOHDR_FLAGS_NO_FORCED_FADE. Applied by
    // source/render/prop_fade.h.
    float    fade_min, fade_max, fade_scale;
    uint32_t flags;          // PropFlags
    uint32_t entity;         // v10: entity index in the lump (prop_dynamic, ...), kNone = static
};

// v11: one piece a breakable prop breaks into. [Data] the model's .phy "break" block; defaults
// and meaning from [SDK] props_shared.cpp (CBreakParser, PropBreakableCreateAll): the piece
// starts at the prop's place, is pushed out from the prop's origin through its own centre at
// `burst` units/s, and fades out (over about a second) `fade_time` seconds after the break.
enum PropBreakFlags : uint32_t {
    BREAK_MOTION_DISABLED = 1u << 0,  // "motiondisabled": stays where it is (the window frame)
    // v0.66.0 prop_fuel_barrel's own ([Bin] server.dll 0x102c0a40): its base, thrown against its axis; and
    // one of the four pieces that fly up and are gone where they come down.
    BREAK_FUEL_BASE = 1u << 1,
    BREAK_FUEL_PIECE = 1u << 2,
};
struct PropBreak {
    uint32_t parent;      // PropInstance that breaks
    uint32_t piece;       // PropInstance of the piece (PROP_BREAK_PIECE)
    float    fade_time;   // "fadetime" (20); 0 = stays
    float    burst;       // "burst" (100: CBreakableProp::Break's defBurstScale)
    float    elasticity;  // [Data] the piece's surfaceprop (surfaceproperties_*.txt)
    float    friction;
    uint32_t flags;       // PropBreakFlags
    char     break_sound[36];  // the parent's surfaceprop "break" sound ("" = none), NUL-terminated
};

// A BSP node: point p is in front when dot(n, p) - d >= 0 (child[0]), else behind (child[1]).
// A negative child is a leaf: -(leaf + 1).
struct VisNode {
    float   n[3];
    float   d;
    int32_t child[2];
};

constexpr uint32_t kSkyFaces = 6;

struct Vertex {
    float    pos[3];
    float    uv[2];      // texture repeats; (0,0) = top-left texel, v grows downward
    uint16_t lm[2];      // lightmap page coordinates, 0..65535 = 0..1 (unused when the draw has none)
    int8_t   normal[4];  // xyz * 127; [3] = blend * 127 (0 = $basetexture, 127 = $basetexture2)
};

struct Draw {
    uint32_t material;     // index into materials
    uint32_t lightmap;     // texture index of the lightmap page (RGBA8, stored at half
                           // brightness: multiply by 2), or kNone = no baked lighting
    uint32_t first_index;  // into indices (absolute index into the uint16 array)
    uint32_t index_count;  // multiple of 3 (triangle list)
};

struct Chunk {
    float    bounds_min[3];
    float    bounds_max[3];
    uint32_t first_vertex;  // indices of this chunk's draws are relative to this vertex
    uint32_t vertex_count;  // <= 65536
    uint32_t first_draw;
    uint32_t draw_count;
    // v8: the clusters this chunk's faces are in (chunk_clusters[first_cluster ..]); drawn
    // when any is visible. cluster_count 0: always drawn.
    uint32_t first_cluster;
    uint32_t cluster_count;
};

enum MaterialFlags : uint32_t {
    MAT_ALPHATEST   = 1u << 0,
    MAT_TRANSLUCENT = 1u << 1,
    MAT_SKY         = 1u << 2,  // tools/toolsskybox (not exported as geometry in v1)
    MAT_BLEND2      = 1u << 3,  // WorldVertexTransition: texture2 is the second layer
    MAT_NO_TEXTURE  = 1u << 4,  // no $basetexture (e.g. Black shader): draw flat colour
    // v0.49: an Infected-shader material coloured by the GPU (source/shared/infected_tint.h):
    // texture is the tint base, texture2 the palette, color[0] the skin row and color[1] the
    // clothing row (0-based within the palette's lower half). Older maps bake these instead.
    MAT_TINTED      = 1u << 5,
    // 0.55.13: [SDK] the base texture's alpha is a mask, not opacity: VertexLitGeneric/UnlitGeneric
    // leave it out of the output alpha ($selfillum, $blendtintbybasealpha, $basealphaenvmapmask
    // without a bump map, or phong's $basemapalphaphongmask). A faded prop is then the fade alone.
    MAT_ALPHA_MASK  = 1u << 6,
    // v0.64.1 an UnlitGeneric material: [SDK] vertexlitgeneric_dx9_helper.cpp takes
    // bReceiveFlashlight = bVertexLitGeneric, so on the PC an unlit surface is never lit by the
    // flashlight. Maps converted before 0.64.1 don't set it.
    MAT_UNLIT       = 1u << 7,
    // v0.66.6 a DecalModulate material: [SDK] decalmodulate_dx9.cpp blends with DST_COLOR, SRC_COLOR, so what is
    // behind it becomes twice itself times the picture (grey changes nothing), without light and with the fog going
    // to that grey. Maps converted before 0.66.6 don't set it (render/world_renderer.cpp knows theirs).
    MAT_MOD2X       = 1u << 8,
};

struct Material {
    uint32_t name;      // string offset, e.g. "concrete/concrete_floor_10"
    uint32_t texture;   // index into textures, or kNone
    uint32_t texture2;  // second layer (MAT_BLEND2), or kNone
    uint32_t flags;     // MaterialFlags
    uint8_t  color[4];  // flat fallback colour RGBA
};

struct TextureRef {
    uint32_t name;         // string offset; file is "textures/<name>.vtex"
    uint16_t full_width;   // original (VTF mip 0) size, the space UVs are defined in
    uint16_t full_height;
};

// Source engine CONTENTS_* values (public/bspflags.h), stored unchanged.
enum ContentsFlags : uint32_t {
    CONTENTS_SOLID       = 0x1,
    CONTENTS_WINDOW      = 0x2,
    CONTENTS_GRATE       = 0x8,
    CONTENTS_WATER       = 0x20,
    CONTENTS_TEAM1       = 0x800,   // v1.1.0 no brush of a map either: the walls that stop the infected that people play (vteam_format.h)
    CONTENTS_TEAM2       = 0x1000,  // v0.66.0 no brush of a map: a box that stops the special infected alone
    CONTENTS_MOVEABLE    = 0x4000,
    CONTENTS_PLAYERCLIP  = 0x10000,
    CONTENTS_MONSTERCLIP = 0x20000,
    CONTENTS_DETAIL      = 0x8000000,
    CONTENTS_LADDER      = 0x20000000,
};
// What blocks a player (Source MASK_PLAYERSOLID without the runtime-only MONSTER bit).
constexpr uint32_t MASK_PLAYERSOLID = CONTENTS_SOLID | CONTENTS_WINDOW | CONTENTS_GRATE | CONTENTS_PLAYERCLIP | CONTENTS_MOVEABLE;
// What blocks an infected (Source MASK_NPCSOLID without the runtime-only MONSTER bit).
constexpr uint32_t MASK_NPCSOLID = CONTENTS_SOLID | CONTENTS_WINDOW | CONTENTS_GRATE | CONTENTS_MONSTERCLIP | CONTENTS_MOVEABLE;
// What a ragdoll collides with (Source MASK_SOLID without the runtime-only MONSTER bit).
constexpr uint32_t MASK_SOLID = CONTENTS_SOLID | CONTENTS_WINDOW | CONTENTS_GRATE | CONTENTS_MOVEABLE;
// What stops a bullet (Source MASK_SHOT without the runtime-only MONSTER / HITBOX bits;
// 0x4000000 = CONTENTS_DEBRIS).
constexpr uint32_t MASK_SHOT = CONTENTS_SOLID | CONTENTS_WINDOW | CONTENTS_MOVEABLE | 0x4000000u;

struct CollisionBrush {
    float    bounds_min[3];
    float    bounds_max[3];
    uint32_t first_plane;
    uint32_t plane_count;
    uint32_t contents;  // ContentsFlags
};

struct Plane {
    float n[3];  // unit outward normal
    float d;     // dot(n, p) == d on the plane; inside the brush: dot(n, p) - d <= 0
    // Collision brushes include bevel planes (axial and edge planes added by vbsp so that
    // box-shaped traces stop at the right place); they never form visible faces.
};

// ---------------------------------------------------------------------------------------
// .vtex : one texture, GPU-ready block data, largest mip first
// ---------------------------------------------------------------------------------------
constexpr char     kVtexMagic[4] = {'V', 'T', 'E', 'X'};
constexpr uint32_t kVtexVersion  = 1;

enum TexFormat : uint32_t {
    TEX_DXT1  = 1,  // BC1, 8 bytes per 4x4 block
    TEX_DXT3  = 2,  // BC2, 16 bytes per block
    TEX_DXT5  = 3,  // BC3, 16 bytes per block
    TEX_RGBA8 = 4,  // 4 bytes per texel, R G B A
};

enum TexFlags : uint32_t {
    TEXF_HAS_ALPHA = 1u << 0,  // alpha channel carries information (DXT1 1-bit, DXT3/5, RGBA8)
};

struct VtexHeader {
    char     magic[4];     // "VTEX"
    uint32_t version;      // kVtexVersion
    uint32_t file_size;
    uint32_t format;       // TexFormat
    uint16_t width;        // mip 0 of THIS file (may be smaller than the original)
    uint16_t height;
    uint16_t full_width;   // original VTF size
    uint16_t full_height;
    uint32_t mip_count;    // >= 1, down to 1x1 or fewer if truncated
    uint32_t flags;        // TexFlags
    uint32_t data_offset;  // mip 0 starts here; mips follow tightly packed, linear layout
    uint32_t data_size;
    uint32_t reserved[2];
};

inline uint32_t tex_mip_size(uint32_t format, uint32_t w, uint32_t h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    const uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4;
    switch (format) {
        case TEX_DXT1: return bw * bh * 8;
        case TEX_DXT3:
        case TEX_DXT5: return bw * bh * 16;
        case TEX_RGBA8: return w * h * 4;
        default: return 0;
    }
}

static_assert(sizeof(Section) == 8, "layout");
static_assert(sizeof(Fog) == 32, "layout");
static_assert(sizeof(VmapHeader) == 288, "layout");
static_assert(sizeof(PropVertex) == 32, "layout");
static_assert(sizeof(PropModel) == 40, "layout");
static_assert(sizeof(PropInstance) == 108, "layout");
static_assert(sizeof(BrushModel) == 64, "layout");
static_assert(sizeof(VisNode) == 24, "layout");
static_assert(sizeof(Vertex) == 28, "layout");
static_assert(sizeof(Draw) == 16, "layout");
static_assert(sizeof(Chunk) == 48, "layout");
static_assert(sizeof(Material) == 20, "layout");
static_assert(sizeof(TextureRef) == 8, "layout");
static_assert(sizeof(CollisionBrush) == 36, "layout");
static_assert(sizeof(Plane) == 16, "layout");
static_assert(sizeof(PropBreak) == 64, "layout");
static_assert(sizeof(VtexHeader) == 48, "layout");

}  // namespace vmapfmt

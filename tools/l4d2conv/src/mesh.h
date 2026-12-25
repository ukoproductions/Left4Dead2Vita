// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Polygon mesh built from a VMF's brushes, plus OBJ export. Coordinates stay in Source
// space (inches, Z-up) inside the Mesh; axis/scale conversion happens only on export.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <map>
#include <unordered_map>
#include <vector>

#include "geom.h"
#include "vmf_stats.h"

namespace mesh {

using vmf::Vec3;

// Displacement = one triangle of a tessellated displacement surface (the flat base face of a
// displacement brush is not emitted). Prop = one triangle of a placed studio model (props.h):
// its UVs come from the model (Face::uv is filled at build time, compute_uvs leaves it).
enum class FaceKind : uint8_t { Brush, Displacement, Tool, Prop };

struct Face {
    uint32_t material = 0;          // index into Mesh::materials
    FaceKind kind = FaceKind::Brush;
    int64_t solid_id = 0;
    int64_t side_id = 0;
    Vec3 normal;
    std::vector<uint32_t> idx;      // CCW seen from the front (outside the brush)
    vmf::TexAxis uaxis, vaxis;      // copied from the VMF side
    // Texture coordinates per corner (parallel to idx), in texture repeats: (0,0) is the
    // top-left texel, v grows downward as in the VTF image. Empty until compute_uvs().
    std::vector<std::array<float, 2>> uv;
    // Displacement triangles only (parallel to idx, empty for brush faces):
    std::vector<Vec3> uv_pos;          // undisplaced grid position; UVs are projected from it
    std::vector<Vec3> corner_normals;  // smooth vertex normals
    std::vector<float> blend;          // 0..1 WorldVertexTransition factor (0 = $basetexture)
    // Lighting (task 12). lightmap >= 0: index into Mesh::lightmaps; the luxel coordinates of a
    // point P are s = dot(P, lm_s.axis) + lm_s.offset, t likewise (both planar, so they stay valid
    // on clipped polygons; scale is 1). kFakeLit: no baked lighting yet (viewer's directional
    // term). kFullbright: the map marks the surface unlit (drawn at full brightness).
    // kVertexLit: per-corner baked colours in corner_rgba (props, task 12c).
    static constexpr int kFakeLit = -1, kFullbright = -2, kVertexLit = -3;
    int lightmap = kFakeLit;
    vmf::TexAxis lm_s, lm_t;
    std::vector<std::array<uint8_t, 4>> corner_rgba;  // kVertexLit: tone-mapped colour per corner (half brightness)
    // Visibility (task 16b-2): index into Mesh::cluster_sets, the BSP clusters this face is in;
    // -1 = unknown (always drawn).
    int32_t cluster_set = -1;
    // Task 24: the BSP model of a separate brush entity this face belongs to (0 = the static
    // world, including merged brush entities). Separate models become .vmap BrushModels.
    int32_t brush_model = 0;
};

// One face's lightmap from the compiled map: (w x h) samples, tone-mapped to 8-bit RGBA and
// stored at half brightness (the shader doubles it, keeping Source's overbright range).
struct Lightmap {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    // v0.66.4 what lamps with a style add (RGB, encoded like rgba), one entry a style.
    struct StyleLight { int style = 0; std::vector<uint8_t> rgb; };
    std::vector<StyleLight> styles;
};

struct Mesh {
    std::vector<Vec3> verts;
    std::vector<std::string> materials;  // lower-cased material paths
    std::vector<Face> faces;
    std::vector<Lightmap> lightmaps;
    std::vector<std::vector<uint16_t>> cluster_sets;  // distinct sorted cluster lists (Face::cluster_set)

    uint32_t add_vertex(const Vec3& v);          // welds within 1/256 unit
    uint32_t material_index(const std::string& m);
    // Index of `clusters` (sorted, unique) in cluster_sets, added if new; -1 if empty.
    int32_t cluster_set_index(const std::vector<uint16_t>& clusters);

private:
    struct WeldKey {
        long long x, y, z;  // position * 256, rounded
        bool operator==(const WeldKey& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct WeldHash {
        size_t operator()(const WeldKey& k) const {
            uint64_t h = static_cast<uint64_t>(k.x) * 0x9E3779B97F4A7C15ull;
            h ^= static_cast<uint64_t>(k.y) + 0x7F4A7C159E3779B9ull + (h << 6) + (h >> 2);
            h ^= static_cast<uint64_t>(k.z) + 0x94D049BB133111EBull + (h << 6) + (h >> 2);
            return static_cast<size_t>(h);
        }
    };
    std::unordered_map<WeldKey, uint32_t, WeldHash> weld_;
    std::unordered_map<std::string, uint32_t> mat_index_;
    std::map<std::vector<uint16_t>, int32_t> cluster_index_;
};

struct BuildOptions {
    // Region. clip_overlapping (task 11c): the region is a hard box. Every brush that overlaps
    // it is included and clipped to it, the same as collision (a long hallway floor centred
    // outside the c1m4 saferoom region was missing; collision past the drawn edge of c2m1 was
    // invisible). Displacement surfaces are kept whole. Without it: the old centroid rule.
    std::optional<vmf::Bounds> bbox;
    bool clip_overlapping = true;
    // false: skip ordinary brush faces and keep only displacements (task 12: brush surfaces
    // then come from the compiled map, see bspmesh.h).
    bool brush_faces = true;
    bool include_tools = false;       // tools/* faces (nodraw, clip, ...)
    bool include_entities = true;     // static brush entities (func_detail, ...)
    geom::BuildOptions geom;
};

struct BuildStats {
    size_t brushes = 0;
    size_t brushes_clipped = 0;  // centroid outside the region, added clipped to it
    size_t disp_brush_sides_skipped = 0;  // non-displacement sides of displacement brushes (not drawn)
    size_t brushes_failed = 0;
    size_t faces = 0;
    size_t tool_faces_skipped = 0;
    size_t displacement_faces = 0;      // displacement surfaces (one per dispinfo side)
    size_t displacement_tris = 0;
    size_t displacement_failed = 0;
    size_t redundant_sides = 0;
    std::vector<std::string> failures;  // "solid <id> (<owner>): <reason>", capped
};

Mesh build(const vmf::Map& map, const BuildOptions& opt, BuildStats& stats);

// Hammer texture projection:  u = (dot(P, uaxis.xyz) / uaxis.scale + uaxis.offset) / width
//                             v = (dot(P, vaxis.xyz) / vaxis.scale + vaxis.offset) / height
// P is the vertex position, or Face::uv_pos for displacement triangles.
// `sizes[material]` = base texture pixel size; {0,0} falls back to 512x512.
struct TexSize { int w = 0, h = 0; };
void compute_uvs(Mesh& m, const std::vector<TexSize>& sizes);

struct ObjOptions {
    double scale = 0.0254;  // Source inches -> metres
    bool y_up = true;       // write (x, z, -y): OBJ/Blender default convention
    bool recenter = false;  // subtract the mesh bounds centre before export
};

// Writes `path` (.obj) and a sibling .mtl with one flat colour per material.
// Faces are grouped by kind (g brushes / g displacements / g tools).
// If faces have UVs they are written as vt (OBJ convention: v flipped, origin bottom-left).
// `map_kd` (optional, parallel to materials) gives a texture path relative to the .mtl.
bool write_obj(const Mesh& m, const std::string& path, const ObjOptions& opt, std::string* error,
               const std::vector<std::string>* map_kd = nullptr);

// Stable pseudo-random colour for a material name (r,g,b in 0..1).
void material_color(const std::string& name, double rgb[3]);

}  // namespace mesh

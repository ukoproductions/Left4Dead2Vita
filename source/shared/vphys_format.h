// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// .vphys (v1.1.0): the bodies of a map. maps/<name>.vphys beside maps/<name>.vmap: what the physics of the props needs that
// a map file has not got ([Data] each model's .phy, scripts/surfaceproperties*.txt):
// - the materials the map uses, by the numbers the .vsurf gives its planes: how they slide, bounce and sound;
// - the shapes of the models that move: convex pieces with their corners, edges and sides, their weight, its middle and
//   how it resists being turned;
// - which prop instance of the .vmap (or which brush entity) is a body, and of what shape.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace vphysfmt {

constexpr char kMagic[4] = {'V', 'P', 'H', 'S'};
constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxMaterials = 256, kMaxShapes = 4096, kMaxPieces = 65536, kMaxPoints = 1u << 20, kMaxBodies = 16384, kMaxStrings = 1u << 18;
constexpr uint32_t kMaxPiecePoints = 255;  // of one convex piece; its edges and planes are at most 3 and 2 times that
constexpr uint32_t kNone = 0xFFFFFFFFu;

struct Header {
    char magic[4];
    uint32_t version;
    uint32_t material_count, shape_count, piece_count, point_count, plane_count, edge_count, body_count, string_size;
};

// [Data] a surface's "friction", "elasticity", "density", "audiohardnessfactor", "impacthardthreshold",
// "audiohardminvelocity"; its sounds' names ("impactsoft", "impacthard", "scraperough") as offsets into the strings.
struct Material {
    float friction, elasticity, density, hardness, hard_threshold, hard_speed;
    uint32_t soft, hard, scrape;
};

// [Data] the .phy's "solid": "mass", "damping", "rotdamping", "drag", "inertia" (a factor, already in `inertia`).
struct Shape {
    float mass;
    float com[3];      // the middle of its weight, model space
    float inertia[6];  // about it: xx yy zz xy xz yz, for the whole weight
    float damping, rotdamping, drag;
    float radius;      // no point is farther from com
    uint32_t material, first_piece, piece_count;
};

struct Piece {
    float mn[3], mx[3];
    uint32_t first_point, point_count, first_plane, plane_count, first_edge, edge_count;
};
struct Plane {
    float n[3], d;  // dot(n, p) <= d inside
};
struct Edge {
    uint8_t a, b;  // points of the same piece
};

enum BodyFlags : uint32_t {
    kPiece = 1,  // what a breakable prop breaks into: no body until then
    kBrush = 2,  // a brush entity (func_physbox): its shape stands where the entity does when the map begins
};
struct Body {
    int32_t entity;
    uint32_t instance;  // VmapView::prop_instances; kNone for a brush entity
    uint32_t shape, flags;
};
static_assert(sizeof(Header) == 40 && sizeof(Material) == 36 && sizeof(Shape) == 68 && sizeof(Piece) == 48 && sizeof(Plane) == 16 &&
                  sizeof(Edge) == 2 && sizeof(Body) == 16,
              "vphys layout");

// Header, materials, shapes, pieces, points (3 floats each), planes, bodies, edges, strings.
struct View {
    const Material* materials = nullptr;
    const Shape* shapes = nullptr;
    const Piece* pieces = nullptr;
    const float* points = nullptr;
    const Plane* planes = nullptr;
    const Body* bodies = nullptr;
    const Edge* edges = nullptr;
    const char* strings = nullptr;
    uint32_t material_count = 0, shape_count = 0, piece_count = 0, point_count = 0, plane_count = 0, body_count = 0, edge_count = 0, string_size = 0;
    const char* text(uint32_t at) const { return at < string_size ? strings + at : ""; }
};

inline bool parse(const uint8_t* data, size_t size, View* v) {
    *v = View();
    if (!data || size < sizeof(Header)) return false;
    Header h;
    std::memcpy(&h, data, sizeof h);
    if (std::memcmp(h.magic, kMagic, 4) != 0 || h.version != kVersion) return false;
    if (h.material_count > kMaxMaterials || h.shape_count > kMaxShapes || h.piece_count > kMaxPieces || h.point_count > kMaxPoints ||
        h.plane_count > 2 * kMaxPoints || h.edge_count > 3 * kMaxPoints || h.body_count > kMaxBodies || h.string_size > kMaxStrings || !h.string_size)
        return false;
    const size_t part[8] = {size_t(h.material_count) * sizeof(Material), size_t(h.shape_count) * sizeof(Shape), size_t(h.piece_count) * sizeof(Piece),
                            size_t(h.point_count) * 12,                  size_t(h.plane_count) * sizeof(Plane), size_t(h.body_count) * sizeof(Body),
                            size_t(h.edge_count) * sizeof(Edge),         h.string_size};
    const uint8_t* at[8];
    size_t o = sizeof(Header);
    for (int i = 0; i < 8; ++i) at[i] = data + o, o += part[i];
    if (o != size || data[size - 1] != 0) return false;
    View r;
    r.materials = reinterpret_cast<const Material*>(at[0]), r.material_count = h.material_count;
    r.shapes = reinterpret_cast<const Shape*>(at[1]), r.shape_count = h.shape_count;
    r.pieces = reinterpret_cast<const Piece*>(at[2]), r.piece_count = h.piece_count;
    r.points = reinterpret_cast<const float*>(at[3]), r.point_count = h.point_count;
    r.planes = reinterpret_cast<const Plane*>(at[4]), r.plane_count = h.plane_count;
    r.bodies = reinterpret_cast<const Body*>(at[5]), r.body_count = h.body_count;
    r.edges = reinterpret_cast<const Edge*>(at[6]), r.edge_count = h.edge_count;
    r.strings = reinterpret_cast<const char*>(at[7]), r.string_size = h.string_size;
    auto in = [](uint32_t first, uint32_t n, uint32_t all) { return first <= all && n <= all - first; };
    for (uint32_t i = 0; i < r.material_count; ++i)
        if (r.materials[i].soft >= r.string_size || r.materials[i].hard >= r.string_size || r.materials[i].scrape >= r.string_size) return false;
    for (uint32_t i = 0; i < r.shape_count; ++i) {
        const Shape& s = r.shapes[i];
        if (s.material >= r.material_count || !s.piece_count || !in(s.first_piece, s.piece_count, r.piece_count)) return false;
        if (!(s.mass > 0) || !(s.radius > 0) || !std::isfinite(s.mass) || !std::isfinite(s.radius)) return false;
    }
    for (uint32_t i = 0; i < r.piece_count; ++i) {
        const Piece& p = r.pieces[i];
        if (p.point_count < 4 || p.point_count > kMaxPiecePoints || p.plane_count < 4 || p.plane_count > 2 * kMaxPiecePoints || p.edge_count > 3 * kMaxPiecePoints)
            return false;
        if (!in(p.first_point, p.point_count, r.point_count) || !in(p.first_plane, p.plane_count, r.plane_count) || !in(p.first_edge, p.edge_count, r.edge_count))
            return false;
        for (uint32_t k = 0; k < p.edge_count; ++k)
            if (r.edges[p.first_edge + k].a >= p.point_count || r.edges[p.first_edge + k].b >= p.point_count) return false;
    }
    for (uint32_t i = 0; i < r.body_count; ++i)
        if (r.bodies[i].shape >= r.shape_count) return false;
    *v = r;
    return true;
}

}  // namespace vphysfmt

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Typed model of a Hammer VMF (as written by Hammer or BSPSource).
//
// Geometry is stored exactly as in the file: each brush side is a plane given by three
// points; no polygons are built here (that is the job of the later geom/ stage).
// Units are Source units (1 unit = 1 inch), Z-up.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kv.h"

namespace vmf {

struct Vec3 {
    double x = 0, y = 0, z = 0;
};

// "[ax ay az offset] scale"
struct TexAxis {
    Vec3 axis;
    double offset = 0;
    double scale = 1;
};

struct DispInfo {
    int power = 0;          // 2, 3 or 4 -> grid of (2^power + 1)^2 vertices
    Vec3 start_position;    // which base-face corner is vertex (0,0)
    int flags = 0;
    double elevation = 0;
    bool subdiv = false;
    // Row-major, grid_size() * grid_size() entries each (zero-filled if missing in file).
    std::vector<Vec3> normals;
    std::vector<float> distances;
    std::vector<float> alphas;  // 0..255, blend factor for WorldVertexTransition

    int grid_size() const { return (1 << power) + 1; }
};

struct Side {
    int64_t id = 0;
    std::array<Vec3, 3> plane{};  // three points on the plane, in file order
    std::string material;         // as written in the file, e.g. "TOOLS/TOOLSNODRAW"
    TexAxis uaxis, vaxis;
    double lightmap_scale = 16;
    int smoothing_groups = 0;
    std::optional<DispInfo> disp;
};

struct Solid {
    int64_t id = 0;
    std::vector<Side> sides;
};

struct KeyValue {
    std::string key, value;
};

struct Entity {
    int64_t id = 0;
    std::string classname;
    std::vector<KeyValue> keys;  // all key/values, in file order (classname included)
    std::vector<Solid> solids;   // brush entities only
    std::optional<Vec3> origin;
    // From a compiled map instead of solids ("model" "*N"): the brush model's world-space box,
    // {lo, hi} (bsp::entity_map).
    std::optional<std::array<Vec3, 2>> model_bounds;

    // Value of the first key matching case-insensitively, or empty.
    std::string_view get(std::string_view key) const;
};

struct Map {
    std::vector<KeyValue> world_keys;
    std::vector<Solid> world_solids;
    std::vector<Entity> entities;
    std::vector<std::string> warnings;  // non-fatal problems (bad numbers, missing rows, ...)

    std::string_view world_get(std::string_view key) const;
};

// Builds the typed model from a parsed KeyValues document. Never throws for
// malformed numbers; those are reported in Map::warnings instead.
Map load(const kv::Document& doc);
// Parses and loads a .vmf file. Throws kv::ParseError / std::runtime_error.
Map load_file(const std::string& path);

// --- helpers (exposed for tests) ---
// Parses whitespace-separated numbers, ignoring the characters ( ) [ ].
// Returns false if any token is not a number.
bool parse_numbers(std::string_view s, std::vector<double>& out);
bool parse_vec3(std::string_view s, Vec3& out);
bool parse_plane(std::string_view s, std::array<Vec3, 3>& out);
bool parse_tex_axis(std::string_view s, TexAxis& out);

std::string to_lower(std::string_view s);
// True for materials under tools/ (nodraw, clip, trigger, skybox, ...), case-insensitive.
bool is_tool_material(std::string_view material);
// Average of all plane points of all sides; a cheap, deterministic brush "position".
Vec3 solid_centroid(const Solid& s);

}  // namespace vmf

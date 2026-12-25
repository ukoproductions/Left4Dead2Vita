// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Reader for Source .phy collision models (VPHY header + IVP compact surface, as compiled by
// studiomdl for L4D2), plus conversion of a convex piece into box-trace planes.
//
// A .phy holds one or more "solids" (one per physics bone); each solid is a set of convex
// pieces ("ledges"), each a closed triangle hull. Points are stored in IVP space (metres,
// Y down) and converted to Source inches: (x, z, -y) * 39.3701.
// Layout per the public IVP/Source SDK structures; every offset is bounds-checked.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "gamefs.h"
#include "vmf.h"

namespace phy {

using vmf::Vec3;

struct Hull {
    int solid = 0;                           // which solid (physics bone) it belongs to
    std::vector<Vec3> points;                // model space, inches (only points this hull uses)
    std::vector<std::array<int, 3>> tris;    // indices into points
};

struct Collision {
    int solid_count = 0;
    std::vector<Hull> hulls;  // all convex pieces of all solids
    std::string text;         // the key-value section after the solids (solid, ragdollconstraint, ...)
};

bool parse(const std::vector<uint8_t>& bytes, Collision* out, std::string* err);

// Loads the .phy next to "models/....mdl". Returns false (with *err) if missing or invalid.
bool load(const gamefs::GameFS& fs, const std::string& mdl_path, Collision* out, std::string* err);

struct Plane {
    Vec3 n;
    double d = 0;  // dot(n, p) <= d inside
};

// Outward planes of the convex hull of `pts` from the given triangles (deduplicated), plus the
// six axial bevel planes of its bounds. Returns false for degenerate input (fewer than 4 unique
// planes or zero volume).
bool hull_planes(const std::vector<Vec3>& pts, const std::vector<std::array<int, 3>>& tris, std::vector<Plane>& out);

}  // namespace phy

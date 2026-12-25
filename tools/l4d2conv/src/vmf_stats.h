// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Statistics over a loaded VMF, used by the vmfinfo tool and by tests.
#pragma once

#include <map>
#include <set>
#include <string>

#include "vmf.h"

namespace vmf {

struct Bounds {
    Vec3 lo{1e30, 1e30, 1e30};
    Vec3 hi{-1e30, -1e30, -1e30};
    bool contains(const Vec3& p) const {
        return p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y && p.z >= lo.z && p.z <= hi.z;
    }
    void add(const Vec3& p);
    bool valid() const { return lo.x <= hi.x; }
};

struct MapStats {
    size_t world_solids = 0;
    size_t world_sides = 0;
    size_t world_displacements = 0;
    std::map<int, size_t> world_disp_powers;
    size_t entity_solids = 0;     // brush solids owned by any entity
    size_t entities = 0;
    std::set<std::string> models;  // distinct entity "model" values ending in .mdl
    std::map<std::string, size_t> materials;  // lower-cased, over ALL sides (world + entities)
    size_t total_sides = 0;       // world + entity sides
    size_t tool_sides = 0;
    std::map<std::string, size_t> classes;
    Bounds world_bounds;          // over world plane points
};

// Brush entity classes treated as static geometry when selecting a region.
bool is_static_brush_class(std::string_view classname);

struct RegionStats {
    size_t solids = 0;
    std::map<std::string, size_t> solids_by_owner;  // "world" or entity classname
    size_t visible_sides = 0;                       // non-tools/ material
    size_t displacement_sides = 0;
    std::map<std::string, size_t> materials;        // non-tool, lower-cased
    size_t props = 0;                               // prop_static / prop_dynamic / prop_physics
    std::set<std::string> prop_models;
    size_t overlays = 0;                            // info_overlay
};

MapStats compute_stats(const Map& m);
// A solid is in the region when its centroid (solid_centroid) is inside `box`;
// point entities when their origin is inside.
RegionStats compute_region(const Map& m, const Bounds& box);

}  // namespace vmf

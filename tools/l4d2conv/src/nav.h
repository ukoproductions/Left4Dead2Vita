// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Valve navigation meshes (left4dead2/maps/<map>.nav, version 16 sub-version 14) and their
// conversion to .vnav (task 14e). Layout: public Source SDK 2013 area records plus the L4D2
// additions measured on the install (see docs/SPEC_infected_behaviour.md section 1).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "vmf_stats.h"

namespace nav {

struct Area {
    uint32_t id = 0, attributes = 0, l4d2_flags = 0;
    uint16_t place = 0;  // 1-based index into Mesh::places, 0 = none
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // nw = (x0, y0), se = (x1, y1)
    float z_nw = 0, z_ne = 0, z_se = 0, z_sw = 0;
    std::vector<uint32_t> conn[4];          // area ids per direction (N E S W)
    // v0.66.0 what it sees of other areas: (index in Mesh::areas) << 2 | vvisfmt attributes, ascending;
    // and the area (its id, 0 none) whose list counts for the areas its own does not name.
    std::vector<uint32_t> sees;
    uint32_t inherits = 0;
    float light = 0;                        // the mean of its corners, 0..1
};

struct Mesh {
    uint32_t version = 0, sub_version = 0;
    std::vector<std::string> places;
    std::string region_name;  // the L4D2 header string, e.g. "c1streets"
    std::vector<Area> areas;
    uint32_t ladders = 0;
    struct Ladder {  // [SDK] CNavLadder::Save; area ids, 0 = none
        uint32_t id = 0, dir = 0;
        float width = 0, top[3] = {}, bottom[3] = {}, length = 0;
        uint32_t top_area[4] = {};  // forward, left, right, behind
        uint32_t bottom_area = 0;
    };
    std::vector<Ladder> ladder_list;
};

bool parse(const std::vector<uint8_t>& bytes, Mesh* out, std::string* err);
bool load(const std::string& path, Mesh* out, std::string* err);

struct VnavStats {
    size_t areas_in = 0, areas_kept = 0, connections_kept = 0, connections_dropped = 0;
};

// Keeps the areas overlapping `box` grown by `margin` (all if no box); connections to dropped
// areas are removed.
bool build_vnav(const Mesh& m, const std::optional<vmf::Bounds>& box, float margin, std::vector<uint8_t>& out,
                VnavStats* stats, std::string* err);

// v0.66.0 the visibility lists and the areas' light (vvis_format.h) for the .vnav build_vnav makes from
// the same mesh, box and margin; `nav_size` its size. An area's inherited list is written out in full.
struct VvisStats {
    size_t entries = 0, longest = 0;
};
bool build_vvis(const Mesh& m, const std::optional<vmf::Bounds>& box, float margin, uint32_t nav_size, std::vector<uint8_t>& out,
                VvisStats* stats, std::string* err);

}  // namespace nav

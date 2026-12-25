// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the maps' dead bodies (prop_ragdoll): dropped onto the converted map with the runtime's own
// ragdolls, for maps/<name>.vrag (source/shared/vrag_format.h).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gamefs.h"

namespace bodies {

struct Laid {  // what became of one
    int entity = -1;
    std::string model;
    bool own_angles = false;  // the map gives its limbs' angles
    bool asleep = false;
    float seconds = 0;        // until it lay still
    float along = 0, down = 0;
    bool ground = false;      // something solid within 64 units under it
    int limbs_down = 0;        // v1.0.0 how many of its limbs have something right under them
};
struct Stats {
    std::vector<Laid> laid;
    std::vector<std::string> warnings;
};

// `vmap`: the map as written (4-byte aligned). False when the map has no bodies (or none that could be
// done: see the warnings); `out` is then empty.
bool build(const gamefs::GameFS& gfs, const void* vmap, size_t size, std::vector<uint8_t>& out, Stats* stats);

}  // namespace bodies

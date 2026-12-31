// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0: writes a map's .vphys (source/shared/vphys_format.h): its bodies, their shapes and what they are made of.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "breakmodels.h"
#include "phy.h"
#include "vphys_format.h"

namespace physconv {

// What props.cpp finds while it places the props.
struct Bodies {
    struct One {
        int entity = -1;
        uint32_t instance = vphysfmt::kNone;
        std::string shape;  // into `shapes`
        uint32_t flags = 0;
    };
    std::vector<One> list;
    std::map<std::string, phy::Collision> shapes;  // by model path
    // Takes a body of this model, if its .phy is one solid.
    void add(int entity, uint32_t instance, const std::string& model, const phy::Collision& c, uint32_t flags);
};

struct Stats {
    size_t bodies = 0, pieces_of_broken = 0, shapes = 0, pieces = 0, points = 0, left_out = 0, bytes = 0;
};

// A convex solid from its planes (a brush); false if they enclose nothing.
bool hull_of(const std::vector<phy::Plane>& planes, phy::Hull* out);
double volume_of(const phy::Hull& h);

// A number of the .phy's first "solid" block, `def` without it.
float solid_number(const phy::Collision& c, const char* key, float def);

std::vector<uint8_t> write(const Bodies& b, const breakmodels::Surfaces& surfaces, breakmodels::SurfaceTable& table, Stats* st);

}  // namespace physconv

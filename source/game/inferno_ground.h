// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The map as a spreading fire or the Spitter's acid looks at it (inferno.h's Ground).
#pragma once

#include <string.h>

#include "collision.h"
#include "inferno.h"
#include "navmesh.h"

namespace fire {

struct MapGround {
    const coll::World* world = nullptr;
    const navm::NavMesh* nav = nullptr;
    bool small_in_saferoom = false;  // [Bin] outside survival and scavenge, once a survivor has left the start
};

// [Bin] what it traces with: solids, windows, what moves; it falls through grates.
constexpr uint32_t kGroundMask = vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_WINDOW | vmapfmt::CONTENTS_MOVEABLE;

inline float map_line(void* ctx, const float a[3], const float b[3], float normal[3]) {
    const float zero[3] = {0, 0, 0};
    coll::Trace t;
    static_cast<MapGround*>(ctx)->world->trace(a, b, zero, zero, kGroundMask, &t);
    memcpy(normal, t.normal, sizeof t.normal);
    return t.all_solid ? 0.f : t.fraction;
}

inline bool map_clear(void* ctx, const float a[3], const float b[3]) {
    float n[3];
    return map_line(ctx, a, b, n) >= 1.f;
}

inline int map_water(void* ctx, const float at[3], float deep, float* top) {
    const coll::World& w = *static_cast<MapGround*>(ctx)->world;
    if (!w.has_water()) return 0;
    const float zero[3] = {0, 0, 0}, above[3] = {at[0], at[1], at[2] + deep};
    coll::Trace t;
    w.trace(above, at, zero, zero, vmapfmt::CONTENTS_WATER, &t);
    if (t.start_solid || t.all_solid) return 2;
    if (t.fraction >= 1.f) return 0;
    *top = t.end[2];
    return 1;
}

inline bool map_saferoom(void* ctx, const float at[3]) {
    const MapGround& g = *static_cast<MapGround*>(ctx);
    if (!g.small_in_saferoom || !g.nav || !g.nav->ok()) return false;
    const int a = g.nav->nearest_area(at, 10000.f);
    return a >= 0 && (g.nav->spawn_attr(a) & navm::kNavCheckpoint);
}

inline Ground ground(MapGround* g) { return {g, map_line, map_water, map_saferoom}; }

}  // namespace fire

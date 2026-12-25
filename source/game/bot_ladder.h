// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.62.8 how a survivor bot uses a ladder on its path: to the edge above it or straight at its
// face, then along it looking up or down. [Ours] the steps; the climb itself is move::update's.
#pragma once

#include <math.h>

#include "movement.h"
#include "navmesh.h"

namespace sbot {

struct LadderStep {
    bool jump = false;      // push off it
    bool climbing = false;  // look where it climbs and push forward
    float yaw = 0, pitch = 0;
    float dir[2] = {0, 0};  // otherwise: walk this way (level, unit length)
};

// `to`: the path's point on the far end of the ladder.
inline LadderStep ladder_step(const navm::NavMesh::LadderLink& L, const float to[3], const move::State& s) {
    const float* feet = s.pos;
    const bool up = to[2] > (L.foot[2] + L.head[2]) * 0.5f;
    LadderStep r;
    const float* walk = nullptr;
    if (up) {  // over it: on to the floor there
        if (s.ladder < 0 && (feet[2] > L.top_z - 24.f || (s.on_ground && feet[2] > L.head[2] - 24.f))) walk = to;
    } else if (s.on_ground) {
        walk = feet[2] > L.foot[2] + 40.f ? L.foot : to;  // over the edge first; at its foot
    } else if (feet[2] < L.foot[2] + 40.f) {
        if (s.ladder >= 0) r.jump = true;  // down: off it
        else walk = to;
    }
    float wx = -L.normal[0], wy = -L.normal[1];
    if (walk || s.ladder < 0) {  // the way there, or to its middle
        wx = (walk ? walk[0] : L.middle[0]) - feet[0];
        wy = (walk ? walk[1] : L.middle[1]) - feet[1];
        const float l = sqrtf(wx * wx + wy * wy);
        if (l > 1e-3f) wx /= l, wy /= l;
    }
    r.climbing = walk == nullptr;
    r.dir[0] = wx;
    r.dir[1] = wy;
    r.yaw = atan2f(wy, wx) * 57.29577951f;
    r.pitch = up ? -45.f : 60.f;
    return r;
}

}  // namespace sbot

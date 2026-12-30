// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 How a thing that was thrown or let go flies, comes to rest, and stays with what it lies on: a lift takes it
// along, and when what it lay on is gone it falls again. Platform-independent (app/pickups.cpp, the host tests).
#pragma once

#include <math.h>
#include <string.h>

#include "collision.h"

namespace tossed {

struct Fall {
    bool flying = false;
    bool look = false;         // put down by hand: what is under it has yet to be looked up
    float vel[3] = {0, 0, 0};
    float quiet = 0;           // for how long it has hardly moved, and where
    float quiet_at[3] = {0, 0, 0};
    int on = -1;               // the brush model it lies on (-1: the world), and where that was then
    float on_lo[3] = {0, 0, 0}, on_hi[3] = {0, 0, 0};
};

struct Hit {
    bool any = false;          // it struck something
    bool stuck = false;        // it began inside of something
    float normal[3] = {0, 0, 1};
    float into = 0;            // how fast it went into it
    bool rest = false;         // and there it lies now
};

inline void lie(Fall& f, int model, const coll::World& w) {
    f.flying = f.look = false;
    f.vel[0] = f.vel[1] = f.vel[2] = 0;
    f.on = model;
    if (model >= 0) w.model_bounds(static_cast<uint32_t>(model), f.on_lo, f.on_hi);
}

// One step through the air as a box of 2 units each way. `bounces`: it keeps 0.45 of its speed off whatever it
// strikes ([Ours]), and lies when it is slow on a floor or has hardly moved for half a second (in a corner).
inline Hit step(Fall& f, float pos[3], float dt, float gravity, bool bounces, const coll::World& w) {
    static const float mins[3] = {-2, -2, -2}, maxs[3] = {2, 2, 2};
    Hit h;
    f.vel[2] -= gravity * dt;
    const float to[3] = {pos[0] + f.vel[0] * dt, pos[1] + f.vel[1] * dt, pos[2] + f.vel[2] * dt};
    coll::Trace t;
    w.trace(pos, to, mins, maxs, vmapfmt::MASK_SOLID, &t);
    if (t.start_solid) {
        h.stuck = h.rest = true;
        lie(f, t.model, w);
        return h;
    }
    memcpy(pos, t.end, sizeof t.end);
    if (t.fraction < 1.f) {
        h.any = true;
        memcpy(h.normal, t.normal, sizeof h.normal);
        const float vn = f.vel[0] * t.normal[0] + f.vel[1] * t.normal[1] + f.vel[2] * t.normal[2];
        h.into = -vn;
        if (!bounces) return h;
        for (int k = 0; k < 3; ++k) f.vel[k] = (f.vel[k] - 2.f * vn * t.normal[k]) * 0.45f;
    }
    float moved = 0;
    for (int k = 0; k < 3; ++k) moved = fmaxf(moved, fabsf(pos[k] - f.quiet_at[k]));
    if (moved > 1.5f) {
        f.quiet = 0;
        memcpy(f.quiet_at, pos, sizeof f.quiet_at);
    } else {
        f.quiet += dt;
    }
    if (!h.any) return h;
    const float speed = sqrtf(f.vel[0] * f.vel[0] + f.vel[1] * f.vel[1] + f.vel[2] * f.vel[2]);
    if ((t.normal[2] > 0.7f && speed < 40.f) || f.quiet > 0.5f) {
        h.rest = true;
        lie(f, t.model, w);
    }
    return h;
}

// What lies: looks once what is under it when it was put down, goes with what it lies on, and falls when that is
// gone, or has turned. True while it stays where it is or was taken along.
inline bool rest(Fall& f, float pos[3], const coll::World& w) {
    static const float mins[3] = {-2, -2, 0}, maxs[3] = {2, 2, 2};
    if (f.look) {
        const float from[3] = {pos[0], pos[1], pos[2] + 2.f}, to[3] = {pos[0], pos[1], pos[2] - 6.f};
        coll::Trace t;
        w.trace(from, to, mins, maxs, vmapfmt::MASK_SOLID, &t);
        if (!t.start_solid && t.fraction >= 1.f) {
            f = Fall();
            f.flying = true;
            pos[2] += 2.f;
            return false;
        }
        lie(f, t.model, w);
    }
    if (f.on < 0) return true;
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
    bool there = w.model_solid(static_cast<uint32_t>(f.on));
    if (there) {
        w.model_bounds(static_cast<uint32_t>(f.on), lo, hi);
        for (int k = 0; k < 3; ++k) there = there && fabsf((hi[k] - lo[k]) - (f.on_hi[k] - f.on_lo[k])) < 0.1f;
    }
    if (!there) {
        f = Fall();
        f.flying = true;
        pos[2] += 3.f;  // clear of the floor beside it
        return false;
    }
    for (int k = 0; k < 3; ++k) pos[k] += lo[k] - f.on_lo[k];
    memcpy(f.on_lo, lo, sizeof lo);
    memcpy(f.on_hi, hi, sizeof hi);
    return true;
}

}  // namespace tossed

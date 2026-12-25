// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.65.0 one's own survivor seen from outside: how far behind the eyes the camera stands and how it
// gets there ([Bin] client.dll 0x1026b4d0 the distances, 0x10256840 the movement; 0.51 to 0.64 had
// 150 units at once, whatever the reason). Platform-independent and host-tested.
#pragma once

#include <math.h>
#include <string.h>

#include "collision.h"

namespace outside {

// Why the view is outside, the first that holds in this order.
enum class Why : uint8_t {
    None,
    Ledge,      // hanging from an edge
    Tongue,     // hanging from a Smoker's tongue
    Dragged,    // pulled along by it, for more than a second
    Held,       // under a Hunter, pummelled by a Charger
    Ridden,     // by a Jockey
    Carried,    // by a Charger
    Slammed,    // v0.66.1 by a Charger, against a wall or on the ground
    Thrown,     // v0.66.1 by a Tank or a Charger, stumbling, or getting up from a Charger
    Use,        // both hands on somebody or something else: healing, pouring, a defibrillator
    UseButton,  // ... holding a button down
    UseSelf,    // ... healing oneself
    Lift,       // helping somebody up
};

inline float distance(Why w) {
    switch (w) {
        case Why::Ledge: case Why::Thrown: case Why::UseSelf: case Why::Lift: return 64.f;
        case Why::Tongue: case Why::Dragged: return 100.f;
        case Why::Held: case Why::Ridden: case Why::UseButton: return 86.f;
        case Why::Carried: case Why::Slammed: return 240.f;
        case Why::Use: return 128.f;
        default: return 0.f;
    }
}

struct View {
    float dist = 0;                  // behind the eye
    float side[3] = {0, 0, 0};       // and moved towards whom the hands are on

    // `other`: with Use and UseButton, from one's own middle to the middle of what is used.
    void update(Why w, const float* other, float dt) {
        const bool use = (w == Why::Use || w == Why::UseButton) && other;
        // [Bin] half-way there, 10 lower; 50 / first_aid_kit_view_duration (0.5) units a second, twice
        // that on the way back.
        float want[3] = {0, 0, 0};
        if (use) want[0] = other[0] * 0.5f, want[1] = other[1] * 0.5f, want[2] = other[2] * 0.5f - 10.f;
        const bool shifted = fabsf(side[0]) >= 0.01f || fabsf(side[1]) >= 0.01f || fabsf(side[2]) >= 0.01f;
        const bool quick = use || shifted || w == Why::Dragged;
        const float out = quick ? 512.f : 58.f, in = quick || w == Why::Ridden ? 512.f : w == Why::Carried || w == Why::Slammed ? 1024.f : 256.f;
        const float to = distance(w);
        if (dist < to) dist = fminf(to, dist + out * dt);
        else dist = fmaxf(to, dist - in * dt);
        const float d[3] = {want[0] - side[0], want[1] - side[1], want[2] - side[2]};
        const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float step = kShift * (use ? 1.f : 2.f) * dt;
        const float k = l > step ? step / l : 1.f;
        for (int i = 0; i < 3; ++i) side[i] += d[i] * k;
    }

    // Where the camera is for an eye at `eye` looking along `fwd`; `carry` the Charger's velocity
    // while carried. Whatever the 14-unit box meets on the way brings it closer, and it moves out again
    // from there.
    void place(const float eye[3], const float fwd[3], const float* carry, const coll::World& w, float out[3]) {
        float from[3];
        for (int i = 0; i < 3; ++i) from[i] = eye[i] + side[i] + (carry ? carry[i] * 0.1f : 0.f);
        memcpy(out, from, sizeof from);
        if (dist <= 0) return;
        const float to[3] = {from[0] - fwd[0] * dist, from[1] - fwd[1] * dist, from[2] - fwd[2] * dist};
        const float lo[3] = {-7.f, -7.f, -7.f}, hi[3] = {7.f, 7.f, 7.f};
        coll::Trace t;
        w.trace(from, to, lo, hi, kMask, &t);
        memcpy(out, t.end, sizeof from);
        if (t.fraction < 1.f) dist = fmaxf(dist * t.fraction, 0.1f);
    }

    static constexpr float kShift = 100.f;
    static constexpr uint32_t kMask = 0x200400b;  // [Bin] solid, window, grate, moveable, monster
};

}  // namespace outside

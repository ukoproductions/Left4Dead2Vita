// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the blood that spreads under a survivor who is down or dead. Clean-room from
// [Bin] server.dll 0x1034a3a0 (down: "blood_incapacitated") and 0x10336120 (killed:
// "blood_bleedout"); the effects are [Data] particles/blood_fx.pcf (each grows for 20 s and is
// gone after 80).
//
// Down: once each time, when 1.5 s have passed and the body lies still (slower than 10 units a
// second). Dead: at once, if it was slower than 10 along the ground and not flying up. Either
// needs a navigation area within 48 units and a floor (the world's or a moving brush, not a
// movable prop) within 75 units below.
#pragma once

#include <math.h>

namespace blood {

constexpr float kWait = 1.5f, kStill2 = 100.f, kRise = 10.f, kNavNear = 48.f, kDeep = 75.f;

struct Body {
    float down_for = 0;
    bool bled = false, was_dead = true;  // nothing for a body that was dead before it was seen
};

enum class Pool { None, Down, Dead };

// Which pool starts now, before the place is looked at.
inline Pool due(Body& b, bool down, bool dead, const float vel[3], float dt) {
    if (dead) {
        const bool now = !b.was_dead && vel[0] * vel[0] + vel[1] * vel[1] < kStill2 && vel[2] < kRise;
        b.was_dead = true;
        b.down_for = 0;
        b.bled = false;
        return now ? Pool::Dead : Pool::None;
    }
    b.was_dead = false;
    if (!down) {
        b.down_for = 0;
        b.bled = false;
        return Pool::None;
    }
    b.down_for += dt;
    if (b.bled || b.down_for <= kWait || vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2] >= kStill2) return Pool::None;
    b.bled = true;
    return Pool::Down;
}

// The effect's axes (forward, left, up) on a floor with the normal `n`: the angles of the vector
// (n.x, n.z, -n.y), as the game takes them.
inline void axes(const float n[3], float out[3][3]) {
    const float f[3] = {n[0], n[2], -n[1]};
    const float flat = sqrtf(f[0] * f[0] + f[1] * f[1]), len = sqrtf(flat * flat + f[2] * f[2]);
    const float cy = flat > 0 ? f[0] / flat : 1.f, sy = flat > 0 ? f[1] / flat : 0.f;
    const float cp = len > 0 ? flat / len : 1.f, sp = len > 0 ? f[2] / len : 0.f;
    const float o[3][3] = {{cy * cp, sy * cp, sp}, {-sy, cy, 0}, {-cy * sp, -sy * sp, cp}};
    for (int a = 0; a < 3; ++a)
        for (int k = 0; k < 3; ++k) out[a][k] = o[a][k];
}

}  // namespace blood

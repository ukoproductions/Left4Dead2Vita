// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.62.8 A laser sight's beam and dot: where its control points go each frame.
// [Bin] client.dll: the player's own ("weapon_laser_sight_FP"): the beam starts at the gun's
// "flashlight" attachment and runs 32 units along it; the dot is where a line blended between the
// gun's aim and the player's eye ends, so it sits on the crosshair while the gun points ahead and
// leaves it as the gun swings away. Another survivor's ("weapon_laser_sight"): along the gun.
#pragma once

#include <math.h>
#include <string.h>

namespace laser {

constexpr float kRange = 200000.f;       // the player's own
constexpr float kOtherRange = 10000.f;   // another survivor's
constexpr float kBeam = 32.f;            // the drawn beam of the player's own

struct Own {
    float pull = 0;        // how far the spot is drawn toward the view's line, drawn again at each shot
    bool pulled = false;   // since the last shot
};

struct Line {
    float from[3], to[3];
    bool dot;  // false: the gun points too far from the view, no dot
};

// `roll` is uniform in 0..1 (used once after each shot). `spread` is the gun's, `speed` the
// player's; `now` the time in seconds.
inline Line own_line(Own& o, const float gun_at[3], const float gun_fwd[3], const float eye[3], const float view[3], float spread,
                     float speed, float now, float dt, float fired_ago, float roll) {
    Line l;
    const float d = gun_fwd[0] * view[0] + gun_fwd[1] * view[1] + gun_fwd[2] * view[2];
    float w = 1.f;
    l.dot = d + 0.03f >= 1.f;
    if (l.dot) {
        w = (1.f - (1.f - d) * 33.333f * 0.5f) * 1.15f;
        if (w > 1.f) w = 1.f;
    }
    for (int k = 0; k < 3; ++k) {
        l.from[k] = eye[k] * w + gun_at[k] * (1.f - w);
        l.to[k] = l.from[k] + (view[k] * w + gun_fwd[k] * (1.f - w)) * kRange;
    }
    // [Est] the timer the game looks at here is taken to be the time since the last shot.
    if (fired_ago > 1.f) o.pulled = false;
    if (fired_ago <= dt && !o.pulled) {
        o.pull = roll * 2.f;
        o.pulled = true;
    } else {
        o.pull *= 1.f - dt;
        if (fired_ago > dt) o.pulled = false;
    }
    for (int k = 0; k < 2; ++k) l.to[k] += (l.from[k] + view[k] * kRange - l.to[k]) * o.pull;
    // The hand's sway, with the gun's spread and the player's speed.
    float len2 = 0;
    for (int k = 0; k < 3; ++k) len2 += (l.to[k] - l.from[k]) * (l.to[k] - l.from[k]);
    const float a = (spread + speed * 0.2f) * sqrtf(len2) * 0.001f;
    l.to[0] += sinf(now * 3.98f) * a;
    l.to[1] += (sinf(now * 2.18f) + cosf(now * 3.33f)) * 0.5f * a;
    l.to[2] += cosf(now * 4.43f) * a;
    return l;
}

}  // namespace laser

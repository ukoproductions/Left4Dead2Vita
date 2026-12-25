// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Free-fly ("noclip") first-person camera in Source world coordinates (inches, Z-up).
// Yaw 0 = +X, 90 = +Y (counter-clockwise seen from above); positive pitch looks down,
// matching Source/Hammer angles. Pure header: unit-tested on the host.
#pragma once

#include "mat4.h"

namespace rcam {

struct Camera {
    rmath::Vec3 pos;
    float yaw_deg = 0;
    float pitch_deg = 0;
    float roll_deg = 0;  // positive rolls the view clockwise (Source roll; incapacitated view)
};

struct Basis {
    rmath::Vec3 fwd, right, up;
};

inline Basis basis(const Camera& c) {
    const float d2r = 3.14159265f / 180.f;
    const float y = c.yaw_deg * d2r, p = c.pitch_deg * d2r;
    Basis b;
    b.fwd = {cosf(p) * cosf(y), cosf(p) * sinf(y), -sinf(p)};
    // Horizontal right vector from yaw only, so it is valid even at +-90 pitch.
    b.right = {sinf(y), -cosf(y), 0.f};
    b.up = rmath::cross(b.right, b.fwd);
    return b;
}

inline rmath::Mat4 view_matrix(const Camera& c) {
    Basis b = basis(c);
    if (c.roll_deg != 0) {
        const float r = c.roll_deg * 3.14159265f / 180.f, cr = cosf(r), sr = sinf(r);
        const rmath::Vec3 right = rmath::add(rmath::scale(b.right, cr), rmath::scale(b.up, -sr));
        const rmath::Vec3 up = rmath::add(rmath::scale(b.up, cr), rmath::scale(b.right, sr));
        b.right = right;
        b.up = up;
    }
    return rmath::view_from_basis(b.right, b.up, b.fwd, c.pos);
}

struct FlyInput {
    float move_x = 0, move_y = 0;  // left stick: +x strafe right, +y = stick down = backwards
    float look_x = 0, look_y = 0;  // right stick: +x turn right, +y = stick down = look down
    float rise = 0;                // -1 (descend) .. +1 (ascend), world Z
    bool fast = false;
};

struct FlySettings {
    float speed = 320.f;      // units/s at full deflection (Source noclip-like)
    float fast_mult = 3.f;
    float yaw_rate = 150.f;   // deg/s at full deflection
    float pitch_rate = 110.f;
    float pitch_limit = 89.f;
};

inline void fly_update(Camera& c, const FlyInput& in, float dt, const FlySettings& s = FlySettings()) {
    c.yaw_deg -= in.look_x * s.yaw_rate * dt;  // turning right = clockwise = decreasing yaw
    c.pitch_deg += in.look_y * s.pitch_rate * dt;
    if (c.pitch_deg > s.pitch_limit) c.pitch_deg = s.pitch_limit;
    if (c.pitch_deg < -s.pitch_limit) c.pitch_deg = -s.pitch_limit;
    while (c.yaw_deg >= 360.f) c.yaw_deg -= 360.f;
    while (c.yaw_deg < 0.f) c.yaw_deg += 360.f;

    const Basis b = basis(c);
    const float v = s.speed * (in.fast ? s.fast_mult : 1.f) * dt;
    c.pos = rmath::add(c.pos, rmath::scale(b.fwd, -in.move_y * v));  // stick up = forward along view
    c.pos = rmath::add(c.pos, rmath::scale(b.right, in.move_x * v));
    c.pos.z += in.rise * v;
}

}  // namespace rcam

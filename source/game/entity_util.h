// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0: reading the entity lump's text, and rigid transforms, for the entity system's own source
// files (entities.cpp, entities_small.cpp).
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include "entities.h"

namespace ent {
namespace eu {

inline constexpr int kPlayer = -2;  // activator / caller id of the survivor
inline constexpr int kWorld = -1;
// [Bin] cvar elevator_movedelay, "Time delay for elevator movement start" (server.dll strings).
inline constexpr float kElevatorMoveDelay = 0.75f;
// [Bin] cvar z_use_tolerance (server.dll strings): how far from the view direction a usable
// entity may be, as a cosine.
inline constexpr float kUseTolerance = 0.82f;
// [Bin] cvar player_use_radius.
inline constexpr float kUseRadius = 96.f;
// [SDK] trigger_hurt hurts what touches it every half second, damage x 0.5 each time.
inline constexpr float kHurtInterval = 0.5f;
inline constexpr float kHurtForgives = 3.f;  // v0.66.0 [SDK] TRIGGER_HURT_FORGIVE_TIME

inline char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

inline bool ieq(const Str& a, const char* b) {
    const size_t n = strlen(b);
    if (a.n != n) return false;
    for (uint32_t i = 0; i < a.n; ++i)
        if (lower(a.p[i]) != lower(b[i])) return false;
    return true;
}
inline bool ieq(const Str& a, const Str& b) {
    if (a.n != b.n) return false;
    for (uint32_t i = 0; i < a.n; ++i)
        if (lower(a.p[i]) != lower(b.p[i])) return false;
    return true;
}
inline bool istarts(const Str& a, const char* b) {
    const size_t n = strlen(b);
    if (a.n < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (lower(a.p[i]) != lower(b[i])) return false;
    return true;
}
inline bool icontains(const Str& a, const char* b) {  // v1.0.6 [SDK] V_stristr
    const uint32_t n = static_cast<uint32_t>(strlen(b));
    for (uint32_t at = 0; at + n <= a.n; ++at) {
        uint32_t i = 0;
        while (i < n && lower(a.p[at + i]) == lower(b[i])) ++i;
        if (i == n) return true;
    }
    return false;
}
// [SDK] name matching: case-insensitive, a trailing '*' matches any rest.
inline bool names_match(const Str& query, const Str& name) {
    if (query.n && query.p[query.n - 1] == '*') {
        if (name.n < query.n - 1) return false;
        for (uint32_t i = 0; i + 1 < query.n; ++i)
            if (lower(query.p[i]) != lower(name.p[i])) return false;
        return true;
    }
    return ieq(query, name);
}
inline std::string str(const Str& s) { return std::string(s.p ? s.p : "", s.n); }
inline float tof(const Str& s, float def) {
    if (s.empty()) return def;
    char buf[64];
    const uint32_t n = s.n < 63 ? s.n : 63;
    memcpy(buf, s.p, n);
    buf[n] = 0;
    return static_cast<float>(atof(buf));
}
// "x y z" (or one number: z only).
inline int tovec(const Str& s, float out[3]) {
    char buf[96];
    const uint32_t n = s.n < 95 ? s.n : 95;
    memcpy(buf, s.p, n);
    buf[n] = 0;
    return sscanf(buf, "%f %f %f", &out[0], &out[1], &out[2]);
}
// [SDK] QAngle (pitch yaw roll, degrees) to its forward vector.
inline void angle_forward(const float ang[3], float f[3]) {
    const float p = ang[0] * 3.14159265f / 180.f, y = ang[1] * 3.14159265f / 180.f;
    f[0] = cosf(p) * cosf(y);
    f[1] = cosf(p) * sinf(y);
    f[2] = -sinf(p);
}

// Rotation by `deg` degrees about unit axis a (right-handed), rows.
inline void axis_rotation(const float a[3], float deg, float R[9]) {
    const float r = deg * 3.14159265f / 180.f, c = cosf(r), s = sinf(r), t = 1.f - c;
    R[0] = t * a[0] * a[0] + c;        R[1] = t * a[0] * a[1] - s * a[2]; R[2] = t * a[0] * a[2] + s * a[1];
    R[3] = t * a[0] * a[1] + s * a[2]; R[4] = t * a[1] * a[1] + c;        R[5] = t * a[1] * a[2] - s * a[0];
    R[6] = t * a[0] * a[2] - s * a[1]; R[7] = t * a[1] * a[2] + s * a[0]; R[8] = t * a[2] * a[2] + c;
}

// v0.66.0 [SDK] what turns has one of its "angles" (pitch about y, yaw about z, roll about x) counted
// up, so the axis is that of an entity already turned by the angles that come before it (AngleMatrix:
// yaw, then pitch, then roll).
inline void turned_axis(const Str& angles, const float axis[3], float out[3]) {
    float a[3] = {0, 0, 0};
    char buf[64];
    const uint32_t n = angles.n < 63 ? angles.n : 63;
    memcpy(buf, angles.p ? angles.p : "", n);
    buf[n] = 0;
    sscanf(buf, "%f %f %f", &a[0], &a[1], &a[2]);
    const float d2r = 3.14159265f / 180.f, cy = cosf(a[1] * d2r), sy = sinf(a[1] * d2r), cp = cosf(a[0] * d2r), sp = sinf(a[0] * d2r);
    out[0] = axis[0] * cp * cy - axis[1] * sy;
    out[1] = axis[0] * cp * sy + axis[1] * cy;
    out[2] = axis[2] - axis[0] * sp;
}

inline Xf inverse(const Xf& a) {  // a rigid one
    Xf c;
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k) c.m[r * 4 + k] = a.m[k * 4 + r];
        c.m[r * 4 + 3] = -(a.m[r] * a.m[3] + a.m[4 + r] * a.m[7] + a.m[8 + r] * a.m[11]);
    }
    return c;
}

// c = a then b... as transforms: c(p) = a(b(p)).
inline Xf compose(const Xf& a, const Xf& b) {
    Xf c;
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k)
            c.m[r * 4 + k] = a.m[r * 4] * b.m[k] + a.m[r * 4 + 1] * b.m[4 + k] + a.m[r * 4 + 2] * b.m[8 + k];
        c.m[r * 4 + 3] = a.m[r * 4] * b.m[3] + a.m[r * 4 + 1] * b.m[7] + a.m[r * 4 + 2] * b.m[11] + a.m[r * 4 + 3];
    }
    return c;
}

}  // namespace eu
}  // namespace ent

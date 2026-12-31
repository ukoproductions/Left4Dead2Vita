// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Minimal float math for the renderer: 4x4 matrices in OpenGL column-major order
// (m[col * 4 + row]), perspective projection, and frustum/AABB culling.
// Pure header with no platform dependencies, so it is unit-tested on the host.
#pragma once

#include <math.h>

namespace rmath {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

inline Vec3 v3(float x, float y, float z) { return Vec3{x, y, z}; }
inline Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 scale(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(Vec3 a) { return sqrtf(dot(a, a)); }
inline Vec3 normalize(Vec3 a) {
    const float l = length(a);
    return l > 0 ? scale(a, 1.f / l) : Vec3{};
}

struct Mat4 {
    float m[16];
    float& at(int row, int col) { return m[col * 4 + row]; }
    float at(int row, int col) const { return m[col * 4 + row]; }
};

inline Mat4 identity() {
    Mat4 r{};
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.f;
    return r;
}

// r = a * b (apply b first, then a).
inline Mat4 mul(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int c = 0; c < 4; ++c)
        for (int rr = 0; rr < 4; ++rr) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.at(rr, k) * b.at(k, c);
            r.at(rr, c) = s;
        }
    return r;
}

struct Vec4 {
    float x, y, z, w;
};

inline Vec4 transform(const Mat4& a, Vec3 p) {
    return {a.at(0, 0) * p.x + a.at(0, 1) * p.y + a.at(0, 2) * p.z + a.at(0, 3),
            a.at(1, 0) * p.x + a.at(1, 1) * p.y + a.at(1, 2) * p.z + a.at(1, 3),
            a.at(2, 0) * p.x + a.at(2, 1) * p.y + a.at(2, 2) * p.z + a.at(2, 3),
            a.at(3, 0) * p.x + a.at(3, 1) * p.y + a.at(3, 2) * p.z + a.at(3, 3)};
}

// OpenGL-style perspective: right-handed eye space looking down -Z, clip z in [-w, w].
inline Mat4 perspective(float fovy_rad, float aspect, float znear, float zfar) {
    const float f = 1.f / tanf(fovy_rad * 0.5f);
    Mat4 r{};
    r.at(0, 0) = f / aspect;
    r.at(1, 1) = f;
    r.at(2, 2) = (zfar + znear) / (znear - zfar);
    r.at(2, 3) = 2.f * zfar * znear / (znear - zfar);
    r.at(3, 2) = -1.f;
    return r;
}

// Vertical FOV of a view of `fov_rad`, as the engine counts it: across a 4:3 picture. A wider one shows more to the sides, not
// less above and below: 90 are 73.7 up and down, and 106 across the Vita's. v1.1.0 [SDK] ScaleFOVByWidthRatio, [Bin] client.dll
// 0x101bbab3 (x aspect x 0.75, the world's and the hands'). Until 1.0.7 the 90 were taken across the Vita's own picture, which
// showed everything a third too large and the gun one holds onto below the picture.
inline float vfov_of(float fov_rad) { return 2.f * atanf(tanf(fov_rad * 0.5f) * 0.75f); }

// View matrix from an orthonormal camera basis (right, up, forward) and eye position.
// Eye space: +X = right, +Y = up, -Z = forward (OpenGL convention).
inline Mat4 view_from_basis(Vec3 right, Vec3 up, Vec3 fwd, Vec3 eye) {
    Mat4 r = identity();
    r.at(0, 0) = right.x; r.at(0, 1) = right.y; r.at(0, 2) = right.z; r.at(0, 3) = -dot(right, eye);
    r.at(1, 0) = up.x;    r.at(1, 1) = up.y;    r.at(1, 2) = up.z;    r.at(1, 3) = -dot(up, eye);
    r.at(2, 0) = -fwd.x;  r.at(2, 1) = -fwd.y;  r.at(2, 2) = -fwd.z;  r.at(2, 3) = dot(fwd, eye);
    return r;
}

// ---- frustum culling --------------------------------------------------------------------

struct Plane {
    float a, b, c, d;  // inside: a*x + b*y + c*z + d >= 0
};

struct Frustum {
    Plane p[6];  // left, right, bottom, top, near, far
};

// A sphere reaches into the picture.
inline bool sphere_in_view(const Mat4& vp, const float c[3], float r) {
    for (int k = 0; k < 6; ++k) {
        const int row = k / 2;
        const float sg = (k & 1) ? -1.f : 1.f;
        const float a = vp.at(3, 0) + sg * vp.at(row, 0), b = vp.at(3, 1) + sg * vp.at(row, 1), cc = vp.at(3, 2) + sg * vp.at(row, 2),
                    d = vp.at(3, 3) + sg * vp.at(row, 3);
        if (a * c[0] + b * c[1] + cc * c[2] + d < -r * sqrtf(a * a + b * b + cc * cc)) return false;
    }
    return true;
}

// Gribb-Hartmann plane extraction from a clip matrix (projection * view).
inline Frustum frustum_from(const Mat4& clip) {
    Frustum f;
    auto row = [&](int r, float* o) { for (int c = 0; c < 4; ++c) o[c] = clip.at(r, c); };
    float r0[4], r1[4], r2[4], r3[4];
    row(0, r0); row(1, r1); row(2, r2); row(3, r3);
    const float* rows[3] = {r0, r1, r2};
    for (int i = 0; i < 3; ++i) {
        f.p[i * 2] = {r3[0] + rows[i][0], r3[1] + rows[i][1], r3[2] + rows[i][2], r3[3] + rows[i][3]};
        f.p[i * 2 + 1] = {r3[0] - rows[i][0], r3[1] - rows[i][1], r3[2] - rows[i][2], r3[3] - rows[i][3]};
    }
    for (Plane& pl : f.p) {
        const float l = sqrtf(pl.a * pl.a + pl.b * pl.b + pl.c * pl.c);
        if (l > 0) { pl.a /= l; pl.b /= l; pl.c /= l; pl.d /= l; }
    }
    return f;
}

// True if the AABB is entirely outside at least one plane (conservative: may keep some
// boxes that are actually outside near frustum corners).
inline bool aabb_outside(const Frustum& f, const float mn[3], const float mx[3]) {
    for (const Plane& pl : f.p) {
        const float x = pl.a >= 0 ? mx[0] : mn[0];
        const float y = pl.b >= 0 ? mx[1] : mn[1];
        const float z = pl.c >= 0 ? mx[2] : mn[2];
        if (pl.a * x + pl.b * y + pl.c * z + pl.d < 0) return true;
    }
    return false;
}

}  // namespace rmath

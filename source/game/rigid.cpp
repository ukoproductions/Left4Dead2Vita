// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rigid.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace rigid {
namespace {

// [SDK] public/vphysics/performance.h: k_flMaxVelocity, k_flMaxAngularVelocity (3600 degrees a second).
constexpr float kMaxSpeed = 2000.f, kMaxSpin = 62.83185f;
// [Ours] units, units/s, seconds.
constexpr float kSlop = 0.1f;          // bodies sink this far into what they lie on, so that they go on touching it
constexpr float kAside = 0.25f;        // how far past a side's rim something still touches it
constexpr float kPushOut = 120.f;      // the fastest they are pushed out of each other
constexpr float kBounceFrom = 40.f;    // slower than this nothing bounces
constexpr float kStillSpeed = 6.f, kStillSpin = 0.35f, kStillFor = 0.5f;
constexpr float kTremble = 1.f, kTrembleFor = 2.f;
constexpr float kRouses = 10.f;        // faster than this a body wakes what it touches
constexpr float kReportFrom = 24.f;    // [Bin] impact tables: the slowest that does anything (min speed 576 = 24 * 24)
constexpr float kGrownIn = 2.f;
constexpr float kUnder = 24.f;         // farther under the terrain than this it is not in the way
constexpr size_t kPolys = 1024;
constexpr size_t kBlock = 16384;

inline float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline void cross(const float* a, const float* b, float* o) {
    const float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x, o[1] = y, o[2] = z;
}
inline void turned(const float* R, const float* v, float* o) {
    const float x = R[0] * v[0] + R[1] * v[1] + R[2] * v[2], y = R[3] * v[0] + R[4] * v[1] + R[5] * v[2], z = R[6] * v[0] + R[7] * v[1] + R[8] * v[2];
    o[0] = x, o[1] = y, o[2] = z;
}
inline void unturned(const float* R, const float* v, float* o) {
    const float x = R[0] * v[0] + R[3] * v[1] + R[6] * v[2], y = R[1] * v[0] + R[4] * v[1] + R[7] * v[2], z = R[2] * v[0] + R[5] * v[1] + R[8] * v[2];
    o[0] = x, o[1] = y, o[2] = z;
}
inline void plus(float* v, const float* d, float s) { v[0] += d[0] * s, v[1] += d[1] * s, v[2] += d[2] * s; }
inline float len2(const float* v) { return dot(v, v); }

void to_matrix(const float* q, float* R) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    R[0] = 1 - 2 * (y * y + z * z), R[1] = 2 * (x * y - w * z), R[2] = 2 * (x * z + w * y);
    R[3] = 2 * (x * y + w * z), R[4] = 1 - 2 * (x * x + z * z), R[5] = 2 * (y * z - w * x);
    R[6] = 2 * (x * z - w * y), R[7] = 2 * (y * z + w * x), R[8] = 1 - 2 * (x * x + y * y);
}
void to_quat(const float* m, float* q) {  // of the turning part of {R | t}
    const float xx = m[0], yy = m[5], zz = m[10], tr = xx + yy + zz;
    if (tr > 0) {
        const float s = sqrtf(tr + 1.f) * 2.f;
        q[3] = 0.25f * s, q[0] = (m[9] - m[6]) / s, q[1] = (m[2] - m[8]) / s, q[2] = (m[4] - m[1]) / s;
    } else if (xx > yy && xx > zz) {
        const float s = sqrtf(1.f + xx - yy - zz) * 2.f;
        q[3] = (m[9] - m[6]) / s, q[0] = 0.25f * s, q[1] = (m[1] + m[4]) / s, q[2] = (m[2] + m[8]) / s;
    } else if (yy > zz) {
        const float s = sqrtf(1.f + yy - xx - zz) * 2.f;
        q[3] = (m[2] - m[8]) / s, q[0] = (m[1] + m[4]) / s, q[1] = 0.25f * s, q[2] = (m[6] + m[9]) / s;
    } else {
        const float s = sqrtf(1.f + zz - xx - yy) * 2.f;
        q[3] = (m[4] - m[1]) / s, q[0] = (m[2] + m[8]) / s, q[1] = (m[6] + m[9]) / s, q[2] = 0.25f * s;
    }
}
void straighten(float* q) {
    const float l = 1.f / sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int k = 0; k < 4; ++k) q[k] *= l;
}
void quat_mul(const float* a, const float* b, float* o) {
    const float t[4] = {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                        a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    memcpy(o, t, sizeof t);
}
void any_across(const float* n, float* t0, float* t1) {
    const float a[3] = {fabsf(n[0]) > 0.7f ? 0.f : 1.f, fabsf(n[0]) > 0.7f ? 1.f : 0.f, 0.f};
    cross(n, a, t0);
    const float l = 1.f / sqrtf(len2(t0));
    t0[0] *= l, t0[1] *= l, t0[2] *= l;
    cross(n, t0, t1);
}
// The least a list of places reaches along n; and which of them.
float lowest(const float* p, int count, const float* n, int* which) {
    float best = 1e30f;
    int at = 0;
    for (int i = 0; i < count; ++i, p += 3) {
        const float d = p[0] * n[0] + p[1] * n[1] + p[2] * n[2];
        if (d < best) best = d, at = i;
    }
    *which = at;
    return best;
}
// The same for places laid out in fours.
inline float lowest4(const float* p, int count, const float* n) {
    const four::V x = four::all(n[0]), y = four::all(n[1]), z = four::all(n[2]);
    four::V low = four::add_mul(four::add_mul(four::mul(four::load(p), x), four::load(p + 4), y), four::load(p + 8), z);
    for (int i = 4; i < count; i += 4) {
        p += 12;
        low = four::lower(low, four::add_mul(four::add_mul(four::mul(four::load(p), x), four::load(p + 4), y), four::load(p + 8), z));
    }
    return four::least(low);
}
inline int lanes_for(int points) { return (points + 3) / 4 * 12; }
void to_lanes(const float* p, int count, float* out) {
    for (int i = 0; i < (count + 3) / 4 * 4; ++i) {
        const float* q = p + 3 * (i < count ? i : count - 1);
        float* o = out + i / 4 * 12 + i % 4;
        o[0] = q[0], o[4] = q[1], o[8] = q[2];
    }
}
bool apart(const float* amn, const float* amx, const float* bmn, const float* bmx, float by) {
    return amn[0] > bmx[0] + by || bmn[0] > amx[0] + by || amn[1] > bmx[1] + by || bmn[1] > amx[1] + by || amn[2] > bmx[2] + by || bmn[2] > amx[2] + by;
}
bool invert(const float* m, float* o) {  // symmetric: xx yy zz xy xz yz
    const float a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5];
    const float x = b * c - f * f, y = e * f - d * c, z = d * f - b * e, det = a * x + d * y + e * z;
    if (!(fabsf(det) > 1e-20f)) return false;
    const float k = 1.f / det;
    o[0] = x * k, o[1] = (a * c - e * e) * k, o[2] = (a * b - d * d) * k, o[3] = y * k, o[4] = z * k, o[5] = (d * e - a * f) * k;
    return true;
}
// The part of p..q that lies inside all planes (each moved out by `out`), as shares of the way.
bool clip(const float* p, const float* q, const float* planes, int n, float out, int but, float but_out, float* t0, float* t1) {
    float a = 0, b = 1;
    for (int i = 0; i < n; ++i, planes += 4) {
        const float m = planes[3] + (i == but ? but_out : out);
        const float dp = dot(planes, p) - m, dq = dot(planes, q) - m;
        if (dp > 0 && dq > 0) return false;
        if (dp <= 0 && dq <= 0) continue;
        const float t = dp / (dp - dq);
        if (dp > 0) a = t > a ? t : a;
        else b = t < b ? t : b;
        if (a > b) return false;
    }
    *t0 = a, *t1 = b;
    return true;
}

}  // namespace

void Sim::init(const vphysfmt::View* v) {
    clear();
    view_ = v;
}

void Sim::clear() {
    view_ = nullptr;
    bodies_.clear(), free_.clear(), awake_.clear(), moved_.clear(), model_of_.clear(), near_.clear(), joints_.clear(), contacts_.clear(), before_.clear();
    impacts_.clear(), broken_.clear(), root_.clear(), joined_.clear(), polys_.clear(), body_of_model_.clear(), with_.clear(), grown_.clear(), movers_.clear();
    boxes_.clear(), had_.clear();
    apart_.assign(4096, Axis());
    awake_n_ = 0, contact_n_ = 0, clock_ = 0, polys_age_ = 0;
}

int Sim::add(uint32_t shape, const float xf[12], uint32_t flags, int tag, float weight) {
    if (!view_ || shape >= view_->shape_count) return -1;
    int i;
    if (!free_.empty()) i = free_.back(), free_.pop_back();
    else {
        i = static_cast<int>(bodies_.size());
        bodies_.emplace_back();
        near_.emplace_back();
        model_of_.push_back(-1);
        joined_.push_back(false);
    }
    Body& b = bodies_[static_cast<size_t>(i)];
    b = Body();
    near_[static_cast<size_t>(i)].valid = false;
    model_of_[static_cast<size_t>(i)] = -1;
    joined_[static_cast<size_t>(i)] = false;
    const vphysfmt::Shape& s = view_->shapes[shape];
    b.used = true;
    b.shape = static_cast<int>(shape);
    b.flags = flags;
    b.fresh = !(flags & kLight);
    b.tag = tag;
    b.mass = s.mass * weight;
    b.inv_mass = 1.f / b.mass;
    float in[6];
    for (int k = 0; k < 6; ++k) in[k] = s.inertia[k] * weight;
    if (!invert(in, b.inv_i)) {
        const float r = 2.5f / (b.mass * s.radius * s.radius);
        b.inv_i[0] = b.inv_i[1] = b.inv_i[2] = r, b.inv_i[3] = b.inv_i[4] = b.inv_i[5] = 0;
    }
    float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
    for (uint32_t k = 0; k < s.piece_count; ++k)
        for (int a = 0; a < 3; ++a) mn[a] = std::min(mn[a], view_->pieces[s.first_piece + k].mn[a]), mx[a] = std::max(mx[a], view_->pieces[s.first_piece + k].mx[a]);
    b.thin = std::max(1.f, std::min({mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]}));
    place(i, xf);
    return i;
}

void Sim::remove(int i) {
    if (i < 0 || i >= count() || !bodies_[static_cast<size_t>(i)].used) return;
    Body& b = bodies_[static_cast<size_t>(i)];
    if (!b.asleep) awake_.erase(std::find(awake_.begin(), awake_.end(), i));
    if (model_of_[static_cast<size_t>(i)] >= 0) body_of_model_.erase(model_of_[static_cast<size_t>(i)]);
    if (static_cast<size_t>(i) < with_.size()) with_[static_cast<size_t>(i)].clear();
    if (static_cast<size_t>(i) < grown_.size()) grown_[static_cast<size_t>(i)].clear();
    for (Joint& j : joints_)
        if (j.a == i || j.b == i) j.on = false;
    b.used = false;
    b.asleep = true;
    keep_up(i);
    awake_n_ = static_cast<int>(awake_.size());
    float lo[3], hi[3];
    memcpy(lo, b.mn, 12), memcpy(hi, b.mx, 12);
    free_.push_back(i);
    wake_box(lo, hi);
}

void Sim::turn(Body& b) {
    to_matrix(b.q, b.R);
    const float* m = b.inv_i;
    const float I[9] = {m[0], m[3], m[4], m[3], m[1], m[5], m[4], m[5], m[2]};
    float t[9];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) t[r * 3 + c] = b.R[r * 3] * I[c] + b.R[r * 3 + 1] * I[3 + c] + b.R[r * 3 + 2] * I[6 + c];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) b.iw[r * 3 + c] = t[r * 3] * b.R[c * 3] + t[r * 3 + 1] * b.R[c * 3 + 1] + t[r * 3 + 2] * b.R[c * 3 + 2];
}

void Sim::bounds(int i) {
    Body& b = bodies_[static_cast<size_t>(i)];
    const vphysfmt::Shape& s = view_->shapes[b.shape];
    for (int a = 0; a < 3; ++a) b.mn[a] = 1e30f, b.mx[a] = -1e30f;
    for (uint32_t k = 0; k < s.piece_count; ++k) {
        const vphysfmt::Piece& p = view_->pieces[s.first_piece + k];
        for (int a = 0; a < 3; ++a) {
            float mid = b.x[a], half = 0;
            for (int c = 0; c < 3; ++c) {
                mid += b.R[a * 3 + c] * (0.5f * (p.mn[c] + p.mx[c]) - s.com[c]);
                half += fabsf(b.R[a * 3 + c]) * 0.5f * (p.mx[c] - p.mn[c]);
            }
            b.mn[a] = std::min(b.mn[a], mid - half), b.mx[a] = std::max(b.mx[a], mid + half);
        }
    }
    keep_up(i);
}

void Sim::keep_up(int i) {
    const size_t k = static_cast<size_t>(i) / 4, l = static_cast<size_t>(i) % 4;
    while (k >= boxes_.size()) {
        boxes_.emplace_back();
        memset(&boxes_.back(), 0, sizeof boxes_.back());
    }
    const Body& b = bodies_[static_cast<size_t>(i)];
    four::Boxes& x = boxes_[k];
    for (int a = 0; a < 3; ++a) x.mn[a][l] = b.mn[a], x.mx[a][l] = b.mx[a];
    x.bits[l] = b.used, x.id[l] = static_cast<uint32_t>(i);
}

void Sim::place(int i, const float xf[12]) {
    Body& b = bodies_[static_cast<size_t>(i)];
    const vphysfmt::Shape& s = view_->shapes[b.shape];
    to_quat(xf, b.q);
    straighten(b.q);
    turn(b);
    for (int a = 0; a < 3; ++a) b.x[a] = xf[a * 4] * s.com[0] + xf[a * 4 + 1] * s.com[1] + xf[a * 4 + 2] * s.com[2] + xf[a * 4 + 3];
    memset(b.v, 0, sizeof b.v), memset(b.w, 0, sizeof b.w);
    bounds(i);
    memcpy(b.slept_mn, b.mn, 12), memcpy(b.slept_mx, b.mx, 12);
    b.left = false;
    b.still = b.at_for = 0;
    near_[static_cast<size_t>(i)].valid = false;
}

void Sim::pose(int i, float xf[12]) const {
    const Body& b = bodies_[static_cast<size_t>(i)];
    const vphysfmt::Shape& s = view_->shapes[b.shape];
    float c[3];
    turned(b.R, s.com, c);
    for (int a = 0; a < 3; ++a) {
        for (int k = 0; k < 3; ++k) xf[a * 4 + k] = b.R[a * 3 + k];
        xf[a * 4 + 3] = b.x[a] - c[a];
    }
}

void Sim::set_flags(int i, uint32_t flags) {
    Body& b = bodies_[static_cast<size_t>(i)];
    const bool was = b.flags & kFixed;
    b.flags = flags;
    if ((flags & kFixed) && !b.asleep) {
        b.asleep = true;
        awake_.erase(std::find(awake_.begin(), awake_.end(), i));
        awake_n_ = static_cast<int>(awake_.size());
    }
    if (flags & kFixed) memset(b.v, 0, sizeof b.v), memset(b.w, 0, sizeof b.w);
    else if (was) rouse(i);
}
void Sim::set_fixed(int i, bool on) {
    const uint32_t f = bodies_[static_cast<size_t>(i)].flags;
    set_flags(i, on ? f | kFixed : f & ~uint32_t(kFixed));
}

void Sim::set_velocity(int i, const float v[3], const float w[3]) {
    Body& b = bodies_[static_cast<size_t>(i)];
    if (b.flags & kFixed) return;
    memcpy(b.v, v, 12);
    memcpy(b.w, w, 12);
    rouse(i);
}

void Sim::set_model(int i, int model) {
    const int was = model_of_[static_cast<size_t>(i)];
    if (was >= 0) body_of_model_.erase(was);
    model_of_[static_cast<size_t>(i)] = model;
    if (model >= 0) body_of_model_[model] = i;
}

void Sim::set_with(int i, std::vector<int> models) {
    if (static_cast<size_t>(i) >= with_.size()) with_.resize(static_cast<size_t>(i) + 1);
    with_[static_cast<size_t>(i)] = std::move(models);
    near_[static_cast<size_t>(i)].valid = false;
}

void Sim::rouse(int i) {
    Body& b = bodies_[static_cast<size_t>(i)];
    if (!b.used || (b.flags & kFixed)) return;
    b.still = 0;
    if (!b.asleep || static_cast<int>(awake_.size()) >= kMaxAwake) return;
    b.asleep = false;
    b.awake_for = b.at_for = 0;
    memcpy(b.at, b.x, 12), memcpy(b.at_q, b.q, 16);
    memcpy(b.slept_mn, b.mn, 12), memcpy(b.slept_mx, b.mx, 12);
    b.left = false;
    awake_.push_back(i);
    awake_n_ = static_cast<int>(awake_.size());
}

void Sim::wake(int i) {
    if (i >= 0 && i < count()) rouse(i);
}

void Sim::wake_box(const float lo[3], const float hi[3]) {
    for (int i = 0; i < count(); ++i) {
        const Body& b = bodies_[static_cast<size_t>(i)];
        if (b.used && b.asleep && !(b.flags & kFixed) && !apart(b.mn, b.mx, lo, hi, 1.f)) rouse(i);
    }
}

void Sim::push(int i, const float impulse[3], const float* at) {
    Body& b = bodies_[static_cast<size_t>(i)];
    if (!b.used || (b.flags & kFixed)) return;
    rouse(i);
    if (b.asleep) return;  // too many are awake
    plus(b.v, impulse, b.inv_mass);
    if (at) {
        const float r[3] = {at[0] - b.x[0], at[1] - b.x[1], at[2] - b.x[2]};
        float t[3], d[3];
        cross(r, impulse, t);
        turned(b.iw, t, d);
        plus(b.w, d, 1.f);
    }
}

void Sim::add_velocity(int i, const float v[3]) {
    Body& b = bodies_[static_cast<size_t>(i)];
    if (!b.used || (b.flags & kFixed)) return;
    rouse(i);
    if (!b.asleep) plus(b.v, v, 1.f);
}

void Sim::velocity_at(int i, const float p[3], float out[3]) const {
    const Body& b = bodies_[static_cast<size_t>(i)];
    const float r[3] = {p[0] - b.x[0], p[1] - b.x[1], p[2] - b.x[2]};
    cross(b.w, r, out);
    plus(out, b.v, 1.f);
}

int Sim::line(const float a[3], const float b[3], float* t, float n[3], bool only_debris) const {
    int hit = -1;
    for (int i = 0; i < count(); ++i)
        if (bodies_[static_cast<size_t>(i)].used && (!only_debris || (bodies_[static_cast<size_t>(i)].flags & kDebris)) && line_one(i, a, b, t, n)) hit = i;
    return hit;
}

bool Sim::line_one(int i, const float a[3], const float b[3], float* t, float n[3]) const {
    const Body& o = bodies_[static_cast<size_t>(i)];
    float lo[3], hi[3];
    for (int k = 0; k < 3; ++k) lo[k] = std::min(a[k], b[k]), hi[k] = std::max(a[k], b[k]);
    if (apart(o.mn, o.mx, lo, hi, 0.f)) return false;
    const vphysfmt::Shape& s = view_->shapes[o.shape];
    float p[3] = {a[0] - o.x[0], a[1] - o.x[1], a[2] - o.x[2]}, q[3] = {b[0] - o.x[0], b[1] - o.x[1], b[2] - o.x[2]};
    unturned(o.R, p, p), unturned(o.R, q, q);
    plus(p, s.com, 1.f), plus(q, s.com, 1.f);
    bool met = false;
    for (uint32_t k = 0; k < s.piece_count; ++k) {
        const vphysfmt::Piece& pc = view_->pieces[s.first_piece + k];
        float in = 0, out = 1;
        int side = -1;
        for (uint32_t j = 0; j < pc.plane_count && in <= out; ++j) {
            const vphysfmt::Plane& pl = view_->planes[pc.first_plane + j];
            const float dp = dot(pl.n, p) - pl.d, dq = dot(pl.n, q) - pl.d;
            if (dp > 0 && dq > 0) in = 2;
            else if (dp > 0) { if (const float u = dp / (dp - dq); u > in) in = u, side = static_cast<int>(j); }
            else if (dq > 0) out = std::min(out, dp / (dp - dq));
        }
        if (in > out || side < 0 || in >= *t) continue;
        *t = in;
        met = true;
        turned(o.R, view_->planes[pc.first_plane + static_cast<uint32_t>(side)].n, n);
    }
    return met;
}

bool Sim::in_box(int i, const float lo[3], const float hi[3]) const {
    const Body& o = bodies_[static_cast<size_t>(i)];
    if (!o.used || apart(o.mn, o.mx, lo, hi, 0.f)) return false;
    const vphysfmt::Shape& s = view_->shapes[o.shape];
    const float mid[3] = {0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]), 0.5f * (lo[2] + hi[2])}, half[3] = {hi[0] - mid[0], hi[1] - mid[1], hi[2] - mid[2]};
    float c[3] = {mid[0] - o.x[0], mid[1] - o.x[1], mid[2] - o.x[2]};
    unturned(o.R, c, c);
    plus(c, s.com, 1.f);
    for (uint32_t k = 0; k < s.piece_count; ++k) {
        const vphysfmt::Piece& pc = view_->pieces[s.first_piece + k];
        bool clear = false;
        for (uint32_t j = 0; j < pc.plane_count && !clear; ++j) {
            const vphysfmt::Plane& pl = view_->planes[pc.first_plane + j];
            float n[3];
            turned(o.R, pl.n, n);
            clear = dot(pl.n, c) - pl.d > fabsf(n[0]) * half[0] + fabsf(n[1]) * half[1] + fabsf(n[2]) * half[2];
        }
        for (int a = 0; a < 3 && !clear; ++a) {  // and the box's own sides
            float least = 1e30f, most = -1e30f;
            const float* row = &o.R[a * 3];
            for (uint32_t j = 0; j < pc.point_count; ++j) {
                const float* p = view_->points + 3 * (pc.first_point + j);
                const float d = dot(row, p);
                least = std::min(least, d), most = std::max(most, d);
            }
            const float off = o.x[a] - dot(row, s.com);
            clear = least + off > hi[a] || most + off < lo[a];
        }
        if (!clear) return true;
    }
    return false;
}

int Sim::join(const Joint& j) {
    joints_.push_back(j);
    if (j.a >= 0) joined_[static_cast<size_t>(j.a)] = true;
    if (j.b >= 0) joined_[static_cast<size_t>(j.b)] = true;
    return static_cast<int>(joints_.size()) - 1;
}

int Sim::join_at(Joint j, const float at[3], const float axis[3]) {
    if (j.a < 0) return -1;
    const Body &a = bodies_[static_cast<size_t>(j.a)], *b = j.b >= 0 ? &bodies_[static_cast<size_t>(j.b)] : nullptr;
    const float ra[3] = {at[0] - a.x[0], at[1] - a.x[1], at[2] - a.x[2]};
    unturned(a.R, ra, j.at_a), unturned(a.R, axis, j.axis_a);
    if (b) {
        const float rb[3] = {at[0] - b->x[0], at[1] - b->x[1], at[2] - b->x[2]}, qb[4] = {-b->q[0], -b->q[1], -b->q[2], b->q[3]};
        unturned(b->R, rb, j.at_b), unturned(b->R, axis, j.axis_b);
        quat_mul(qb, a.q, j.rel);
    } else {
        memcpy(j.at_b, at, 12), memcpy(j.axis_b, axis, 12), memcpy(j.rel, a.q, 16);
    }
    return join(j);
}

float* Sim::room(size_t n) {
    if (used_ + n > kBlock) ++block_, used_ = 0;
    if (block_ >= blocks_.size()) blocks_.emplace_back(new float[kBlock]);
    float* p = blocks_[block_].get() + used_;
    used_ += n;
    return p;
}

// The pieces of a body where it is now.
const Sim::Hull* Sim::hulls_of(int i) {
    const Hull*& at = hull_at_[static_cast<size_t>(i)];
    if (at) return at;
    const Body& b = bodies_[static_cast<size_t>(i)];
    const vphysfmt::Shape& s = view_->shapes[b.shape];
    constexpr size_t kHulls = 256;
    if (hull_used_ + s.piece_count > kHulls) ++hull_block_, hull_used_ = 0;
    while (hull_block_ >= hull_blocks_.size()) hull_blocks_.emplace_back(new Hull[kHulls]);
    if (s.piece_count > kHulls) return nullptr;
    Hull* h = hull_blocks_[hull_block_].get() + hull_used_;
    hull_used_ += s.piece_count;
    float c[3], o[3];
    turned(b.R, s.com, c);
    for (int a = 0; a < 3; ++a) o[a] = b.x[a] - c[a];
    for (uint32_t k = 0; k < s.piece_count; ++k) {
        const vphysfmt::Piece& p = view_->pieces[s.first_piece + k];
        Hull& u = h[k];
        u = Hull();
        float* pts = room(p.point_count * 3);
        float* pls = room(p.plane_count * 4);
        for (int a = 0; a < 3; ++a) u.mn[a] = 1e30f, u.mx[a] = -1e30f;
        const float* q = view_->points + 3 * p.first_point;
        for (uint32_t j = 0; j < p.point_count; ++j) {
            turned(b.R, q + 3 * j, pts + 3 * j);
            for (int a = 0; a < 3; ++a) {
                const float v = pts[3 * j + static_cast<uint32_t>(a)] += o[a];
                u.mn[a] = v < u.mn[a] ? v : u.mn[a], u.mx[a] = v > u.mx[a] ? v : u.mx[a];
            }
        }
        for (uint32_t j = 0; j < p.plane_count; ++j) {
            const vphysfmt::Plane& f = view_->planes[p.first_plane + j];
            turned(b.R, f.n, pls + 4 * j);
            pls[4 * j + 3] = f.d + dot(pls + 4 * j, o);
        }
        float* fours = room(static_cast<size_t>(lanes_for(static_cast<int>(p.point_count))));
        to_lanes(pts, static_cast<int>(p.point_count), fours);
        u.lanes = fours;
        u.points = pts, u.planes = pls, u.edges = view_->edges + p.first_edge;
        u.point_n = static_cast<int>(p.point_count), u.plane_n = static_cast<int>(p.plane_count), u.edge_n = static_cast<int>(p.edge_count);
    }
    return at = h;
}

// The sides, corners and edges of a brush of the map.
const Sim::Poly* Sim::poly_of(uint32_t id, const coll::World& w) {
    const auto it = polys_.find(id);
    if (it != polys_.end()) {
        it->second.used = clock_;
        return it->second.ok ? &it->second : nullptr;
    }
    if (polys_.size() >= kPolys) {
        // (Everybody looks round anew after that: their lists point here.)
        for (auto i = polys_.begin(); i != polys_.end();) i = clock_ != i->second.used ? polys_.erase(i) : std::next(i);
        ++polys_age_;
        if (polys_.size() >= 4 * kPolys) return nullptr;
    }
    Poly& p = polys_[id];
    p.used = clock_;
    const vmapfmt::CollisionBrush& br = w.brush(id);
    memcpy(p.mn, br.bounds_min, 12), memcpy(p.mx, br.bounds_max, 12);
    const float(*v)[3] = w.terrain_corners(id);
    if (v) {
        uint32_t of = 0;
        const vmapfmt::Plane* f = w.brush_planes(static_cast<int>(id), &of);
        p.triangle = p.ok = true;
        p.planes = {f->n[0], f->n[1], f->n[2], f->d};
        for (int k = 0; k < 3; ++k) p.points.insert(p.points.end(), v[k], v[k] + 3), p.edges.push_back({uint8_t(k), uint8_t((k + 1) % 3)});
        for (int a = 0; a < 3; ++a) p.mn[a] = std::min({v[0][a], v[1][a], v[2][a]}), p.mx[a] = std::max({v[0][a], v[1][a], v[2][a]});
        for (int k = 0; k < 3; ++k) {
            const float *a = v[k], *b = v[(k + 1) % 3], *c = v[(k + 2) % 3];
            const float e[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            float n[3];
            cross(e, f->n, n);
            const float l = sqrtf(len2(n));
            if (l < 1e-6f) return p.ok = false, nullptr;
            for (float& x : n) x /= l;
            float d = dot(n, a);
            if (dot(n, c) > d) n[0] = -n[0], n[1] = -n[1], n[2] = -n[2], d = -d;
            p.sides.insert(p.sides.end(), {n[0], n[1], n[2], d});
        }
        p.lanes.resize(12);
        to_lanes(p.points.data(), 3, p.lanes.data());
        return &p;
    }
    uint32_t count = 0;
    const vmapfmt::Plane* f = w.brush_planes(static_cast<int>(id), &count);
    const double mid[3] = {0.5 * (double(p.mn[0]) + p.mx[0]), 0.5 * (double(p.mn[1]) + p.mx[1]), 0.5 * (double(p.mn[2]) + p.mx[2])};
    const double wide = double(p.mx[0]) - p.mn[0] + p.mx[1] - p.mn[1] + p.mx[2] - p.mn[2] + 64;
    struct P { double x[3]; };
    std::vector<P> face, next, corners;
    auto off = [&](const vmapfmt::Plane& q) { return double(q.d) - q.n[0] * mid[0] - q.n[1] * mid[1] - q.n[2] * mid[2]; };
    for (uint32_t i = 0; i < count; ++i) {
        bool twice = false;
        for (uint32_t j = 0; j < i && !twice; ++j) twice = dot(f[i].n, f[j].n) > 0.99999f && fabs(off(f[i]) - off(f[j])) < 0.01;
        if (twice) continue;
        float t0[3], t1[3];
        any_across(f[i].n, t0, t1);
        const double d = off(f[i]);
        face.clear();
        for (int c = 0; c < 4; ++c) {
            const double u = c == 1 || c == 2 ? wide : -wide, v = c >= 2 ? wide : -wide;
            P q;
            for (int a = 0; a < 3; ++a) q.x[a] = f[i].n[a] * d + t0[a] * u + t1[a] * v;
            face.push_back(q);
        }
        for (uint32_t j = 0; j < count && face.size() >= 3; ++j) {
            if (j == i || (dot(f[i].n, f[j].n) > 0.99999f && fabs(off(f[i]) - off(f[j])) < 0.01)) continue;
            const double e = off(f[j]);
            next.clear();
            for (size_t k = 0; k < face.size(); ++k) {
                const P &a = face[k], &b = face[(k + 1) % face.size()];
                const double da = f[j].n[0] * a.x[0] + f[j].n[1] * a.x[1] + f[j].n[2] * a.x[2] - e, db = f[j].n[0] * b.x[0] + f[j].n[1] * b.x[1] + f[j].n[2] * b.x[2] - e;
                if (da <= 1e-4) next.push_back(a);
                if ((da > 1e-4) != (db > 1e-4)) {
                    const double t = da / (da - db);
                    P q;
                    for (int c = 0; c < 3; ++c) q.x[c] = a.x[c] + (b.x[c] - a.x[c]) * t;
                    next.push_back(q);
                }
            }
            face.swap(next);
        }
        std::vector<int> at;
        for (const P& q : face) {
            int k = 0;
            for (; k < static_cast<int>(corners.size()); ++k) {
                const P& c = corners[static_cast<size_t>(k)];
                if (fabs(c.x[0] - q.x[0]) + fabs(c.x[1] - q.x[1]) + fabs(c.x[2] - q.x[2]) < 0.03) break;
            }
            if (k == static_cast<int>(corners.size())) corners.push_back(q);
            if (at.empty() || (at.back() != k && at.front() != k)) at.push_back(k);
        }
        if (at.size() < 3 || corners.size() > 250) continue;
        p.planes.insert(p.planes.end(), {f[i].n[0], f[i].n[1], f[i].n[2], f[i].d});
        for (size_t k = 0; k < at.size(); ++k) {
            const int a = at[k], b = at[(k + 1) % at.size()];
            bool there = false;
            for (const vphysfmt::Edge& e : p.edges) there = there || (e.a == a && e.b == b) || (e.a == b && e.b == a);
            if (!there) p.edges.push_back({uint8_t(a), uint8_t(b)});
        }
    }
    for (const P& c : corners)
        for (int a = 0; a < 3; ++a) p.points.push_back(static_cast<float>(c.x[a] + mid[a]));
    p.ok = p.planes.size() >= 16 && corners.size() >= 4 && corners.size() <= 250;
    if (p.ok) p.lanes.resize(static_cast<size_t>(lanes_for(static_cast<int>(corners.size())))), to_lanes(p.points.data(), static_cast<int>(corners.size()), p.lanes.data());
    return p.ok ? &p : nullptr;
}

// Piece p (of body a) against c (of body b, or of the map): along which of their sides' directions they overlap the least,
// and where.
void Sim::meet(const Hull& p, int a, int piece, const Hull& c, int b, uint32_t other_id, float reach, float friction, float bounce, uint8_t mat_b, int model,
               const float* xf_now, const float* xf_before, float dt) {
    if (apart(p.mn, p.mx, c.mn, c.mx, reach)) return;
    constexpr int kAxes = 600;
    float sep[kAxes];
    float best = -1e30f;
    int axis = -1;
    const int own = c.plane_n;
    // What was between the two before mostly still is.
    const uint32_t two = (static_cast<uint32_t>(a) * 64u + static_cast<uint32_t>(piece & 63)) * 2654435761u ^ other_id * 40503u ^ (b >= 0 ? 0x80000000u : 0u);
    Axis& known = apart_[(two ^ two >> 15) % apart_.size()];
    if (known.of == two && known.axis < own + p.plane_n) {
        const bool theirs = known.axis < own;
        const float* n = theirs ? c.planes + 4 * known.axis : p.planes + 4 * (known.axis - own);
        if ((theirs ? lowest4(p.lanes, p.point_n, n) : lowest4(c.lanes, c.point_n, n)) - n[3] > reach) return;
    }
    const auto between = [&](int i) { known.of = two, known.axis = static_cast<uint16_t>(i); };
    for (int i = 0; i < own; ++i) {
        const float* n = c.planes + 4 * i;
        const float s = lowest4(p.lanes, p.point_n, n) - n[3];
        if (s > reach) return between(i);
        sep[i] = s;
        if (s > best) best = s, axis = i;
    }
    int axes = own;
    if (c.triangle) {
        if (best < -kUnder) return;
        for (int i = 0; i < c.side_n; ++i) {
            const float* n = c.sides + 4 * i;
            if (lowest4(p.lanes, p.point_n, n) - n[3] > 0) return;
        }
    }
    for (int i = 0; i < p.plane_n; ++i) {
        const float* n = p.planes + 4 * i;
        const float s = lowest4(c.lanes, c.point_n, n) - n[3];
        if (s > reach) return between(own + i);
        if (c.triangle || axes >= kAxes) continue;
        sep[axes++] = s;
        if (s > best + kSlop) best = s, axis = own + i;
    }
    if (axis < 0) return;
    Contact k;
    if (best > -kAside && !c.triangle) {
        // [Ours] they only just touch along another direction as well (what slides along a floor reaches the side of the next
        // one): they go on as they were, or past each other (along the direction they close in the slowest), and don't run
        // into it.
        const float *va = bodies_[static_cast<size_t>(a)].v, *vb = b >= 0 ? bodies_[static_cast<size_t>(b)].v : nullptr;
        const float rel[3] = {va[0] - (vb ? vb[0] : 0.f), va[1] - (vb ? vb[1] : 0.f), va[2] - (vb ? vb[2] : 0.f)};
        const Range had = had_[static_cast<size_t>(a)];
        float most = -1e30f;
        int at = -1;
        for (int i = 0; i < axes; ++i) {
            if (sep[i] < -kAside || (sep[i] > kAside && i != axis)) continue;
            const float* f = i < own ? c.planes + 4 * i : p.planes + 4 * (i - own);
            const float sign = i < own ? 1.f : -1.f, closing = std::max(-sign * dot(f, rel), 0.f);
            bool same = false;
            for (uint32_t q = had.first; q < had.first + had.count && !same; ++q)
                same = before_[q].b == b && before_[q].model == model && sign * dot(f, before_[q].n) > 0.9f;
            const float score = (same ? 40.f : 0.f) + (sep[i] > kAside ? -1e6f : 0.f) - closing + sep[i] + (i < own ? kSlop : 0.f);
            if (score > most) most = score, at = i;
        }
        if (at >= 0) axis = at, best = sep[at];
    }
    // [Ours] a side that another solid of the map lies against is no side: things slide over the seam.
    const std::vector<Beside>* others = b < 0 && model < 0 && !c.triangle && a >= 0 ? &near_[static_cast<size_t>(a)].brushes : nullptr;
    for (int tries = 0;; ++tries) {
        const float* f = axis < own ? c.planes + 4 * axis : p.planes + 4 * (axis - own);
        for (int x = 0; x < 3; ++x) k.n[x] = axis < own ? f[x] : -f[x];
        if (!others) break;
        int low = 0;
        const float d = lowest(p.points, p.point_n, k.n, &low), out = (axis < own ? f[3] - d : -best) + 0.3f;
        float at[3] = {p.points[3 * low] + k.n[0] * out, p.points[3 * low + 1] + k.n[1] * out, p.points[3 * low + 2] + k.n[2] * out};
        bool covered = false;
        for (const Beside& u : *others) {
            if (!u.poly || at[0] < u.mn[0] || at[0] > u.mx[0] || at[1] < u.mn[1] || at[1] > u.mx[1] || at[2] < u.mn[2] || at[2] > u.mx[2]) continue;
            const Poly& o = *u.poly;
            if (o.triangle || o.planes.data() == c.planes) continue;
            bool in = true;
            for (size_t j = 0; j + 3 < o.planes.size() && in; j += 4) in = dot(&o.planes[j], at) < o.planes[j + 3];
            if (in) { covered = true; break; }
        }
        if (!covered) break;
        // (Not farther than a little: what covers this side is in the way itself, and does it better.)
        const float was = best;
        sep[axis] = -1e30f;
        best = -1e30f;
        for (int i = 0; i < axes; ++i)
            if (sep[i] > best) best = sep[i], axis = i;
        if (tries == 6 || best < std::min(was, 0.f) - 2.f) return;
    }
    // The places: what of each one's edges lies in the other, once they are moved together.
    struct Spot { float at[3], gap; };
    Spot spot[64];
    int spots = 0;
    const float together = best > 0 ? best + 0.02f : 0.f;
    auto depth = [&](const float* planes, int n, const float* q, const float* dir) {  // how far q is from coming out along dir
        float d = 1e30f;
        for (int i = 0; i < n; ++i, planes += 4) {
            const float s = dot(planes, dir);
            if (s > 0.05f) d = std::min(d, (planes[3] - dot(planes, q)) / s);
        }
        return d;
    };
    auto take = [&](const Spot& s) {  // of two above each other the lower one counts
        for (int j = 0; j < spots; ++j) {
            float g[3] = {spot[j].at[0] - s.at[0], spot[j].at[1] - s.at[1], spot[j].at[2] - s.at[2]};
            plus(g, k.n, -dot(g, k.n));
            if (len2(g) > 0.09f) continue;
            if (s.gap < spot[j].gap) spot[j] = s;
            return;
        }
        spot[spots++] = s;
    };
    auto edges = [&](const Hull& h, const Hull& in, float shift, const float* dir, bool of_a) {
        const float* pl = in.triangle ? in.sides : in.planes;
        const int n = in.triangle ? in.side_n : in.plane_n;
        for (int i = 0; i < h.edge_n && spots + 2 <= 64; ++i) {
            float u[3], v[3], t0, t1;
            for (int x = 0; x < 3; ++x) u[x] = h.points[3 * h.edges[i].a + x] + dir[x] * shift, v[x] = h.points[3 * h.edges[i].b + x] + dir[x] * shift;
            if (!clip(u, v, pl, n, kAside, -1, 0, &t0, &t1)) continue;
            for (int e = 0; e < 2; ++e) {
                const float t = e ? t1 : t0;
                if (e && (t1 - t0) < 1e-4f) break;
                Spot s;
                for (int x = 0; x < 3; ++x) s.at[x] = u[x] + (v[x] - u[x]) * t;
                float d;
                if (in.triangle) d = in.planes[3] - dot(in.planes, s.at);
                else d = depth(in.planes, in.plane_n, s.at, of_a ? k.n : dir);
                if (d > 1e29f) continue;
                s.gap = together - d;
                if (s.gap > reach || (in.triangle && s.gap < -kUnder)) continue;
                // Back to where it is: on a's surface.
                if (of_a) plus(s.at, dir, -shift);
                else plus(s.at, k.n, s.gap);
                take(s);
            }
        }
    };
    const float back[3] = {-k.n[0], -k.n[1], -k.n[2]};
    edges(p, c, together, back, true);
    // The other's edges: moving it towards a is the same; its places come out against n.
    {
        for (int i = 0; i < c.edge_n && spots + 2 <= 64; ++i) {
            float u[3], v[3], t0, t1;
            for (int x = 0; x < 3; ++x) u[x] = c.points[3 * c.edges[i].a + x] + k.n[x] * together, v[x] = c.points[3 * c.edges[i].b + x] + k.n[x] * together;
            if (!clip(u, v, p.planes, p.plane_n, kAside, -1, 0, &t0, &t1)) continue;
            for (int e = 0; e < 2; ++e) {
                const float t = e ? t1 : t0;
                if (e && (t1 - t0) < 1e-4f) break;
                Spot s;
                for (int x = 0; x < 3; ++x) s.at[x] = u[x] + (v[x] - u[x]) * t;
                const float d = depth(p.planes, p.plane_n, s.at, back);
                if (d > 1e29f) continue;
                s.gap = together - d;
                if (s.gap > reach) continue;
                plus(s.at, back, together);      // on b's surface
                plus(s.at, k.n, s.gap);          // on a's
                take(s);
            }
        }
    }
    if (!spots) return;
    // Four of them: the deepest, the farthest from it, and the two that make the widest four-sided place.
    int pick[4], n = 0;
    {
        int d = 0;
        for (int i = 1; i < spots; ++i)
            if (spot[i].gap < spot[d].gap - 0.01f) d = i;
        pick[n++] = d;
        const float limit = spot[d].gap + 0.3f;
        auto score = [&](auto&& of) {  // those as deep first, the others if there is none
            for (const bool any : {false, true}) {
                int at = -1;
                float most = 0.05f;
                for (int i = 0; i < spots; ++i) {
                    bool taken = !any && spot[i].gap > limit;
                    for (int j = 0; j < n; ++j) taken = taken || pick[j] == i;
                    if (taken) continue;
                    const float s = of(spot[i].at);
                    if (s > most) most = s, at = i;
                }
                if (at >= 0) return at;
            }
            return -1;
        };
        const float* o = spot[d].at;
        const int far = score([&](const float* q) {
            const float g[3] = {q[0] - o[0], q[1] - o[1], q[2] - o[2]};
            return len2(g);
        });
        if (far >= 0) {
            pick[n++] = far;
            const float* e = spot[far].at;
            const float u[3] = {e[0] - o[0], e[1] - o[1], e[2] - o[2]};
            auto area = [&](const float* q) {
                const float g[3] = {q[0] - o[0], q[1] - o[1], q[2] - o[2]};
                float x[3];
                cross(u, g, x);
                return dot(x, k.n);
            };
            const int one = score([&](const float* q) { return area(q); });
            if (one >= 0) pick[n++] = one;
            const int two = score([&](const float* q) { return -area(q); });
            if (two >= 0) pick[n++] = two;
        }
    }
    k.a = a, k.b = b, k.model = model;
    k.friction = friction, k.bounce = bounce, k.mat_b = mat_b;
    k.count = n;
    any_across(k.n, k.t[0], k.t[1]);
    const Body& A = bodies_[static_cast<size_t>(a)];
    for (int i = 0; i < n; ++i) {
        const Spot& s = spot[pick[i]];
        Place& q = k.p[i];
        const float ra[3] = {s.at[0] - A.x[0], s.at[1] - A.x[1], s.at[2] - A.x[2]};
        unturned(A.R, ra, q.la);
        float on[3] = {s.at[0] - k.n[0] * s.gap, s.at[1] - k.n[1] * s.gap, s.at[2] - k.n[2] * s.gap};
        if (b >= 0) {
            const Body& B = bodies_[static_cast<size_t>(b)];
            const float rb[3] = {on[0] - B.x[0], on[1] - B.x[1], on[2] - B.x[2]};
            unturned(B.R, rb, q.lb);
        } else memcpy(q.lb, on, sizeof on);
        q.gap = s.gap;
        memcpy(q.at, s.at, 12);
    }
    if (xf_now && xf_before && dt > 0) {  // what a mover of the map does there
        float mid[3] = {0, 0, 0}, s[3], was[3];
        for (int i = 0; i < n; ++i) plus(mid, k.p[i].lb, 1.f / static_cast<float>(n));
        const float d[3] = {mid[0] - xf_now[3], mid[1] - xf_now[7], mid[2] - xf_now[11]};
        for (int x = 0; x < 3; ++x) s[x] = xf_now[x] * d[0] + xf_now[4 + x] * d[1] + xf_now[8 + x] * d[2];
        for (int x = 0; x < 3; ++x) was[x] = xf_before[x * 4] * s[0] + xf_before[x * 4 + 1] * s[1] + xf_before[x * 4 + 2] * s[2] + xf_before[x * 4 + 3];
        for (int x = 0; x < 3; ++x) k.vs[x] = (mid[x] - was[x]) / dt;
        if (len2(k.vs) > kMaxSpeed * kMaxSpeed) k.vs[0] = k.vs[1] = k.vs[2] = 0;  // it was put there
    }
    contacts_.push_back(k);
}

void Sim::find(float dt, const coll::World& w, const Params& p) {
    before_.swap(contacts_);
    contacts_.clear();
    had_.assign(bodies_.size(), Range());
    for (size_t k = 0; k < before_.size(); ++k) {  // (one body's lie together)
        Range& r = had_[static_cast<size_t>(before_[k].a)];
        if (!r.count) r.first = static_cast<uint32_t>(k);
        r.count = static_cast<uint32_t>(k) - r.first + 1;
    }
    block_ = used_ = hull_block_ = hull_used_ = 0;
    hull_at_.assign(bodies_.size(), nullptr);
    done_.assign(bodies_.size(), false);
    // The brush models that move and are nobody's own.
    struct Model { int id; const float *now, *before; float mn[3], mx[3]; };
    std::vector<Model> moving;
    for (uint32_t m : w.moving()) {
        if (w.model_hidden(m) || body_of_model_.count(static_cast<int>(m))) continue;
        Model o;
        o.id = static_cast<int>(m);
        o.now = w.model_place(m);
        const auto it = movers_.find(static_cast<int>(m));
        o.before = it == movers_.end() ? o.now : it->second.before;
        w.model_bounds(m, o.mn, o.mx);
        moving.push_back(o);
    }
    const auto& mats = view_->materials;
    for (size_t at = 0; at < awake_.size(); ++at) {  // (it may grow: what is touched wakes)
        const int i = awake_[at];
        Body& b = bodies_[static_cast<size_t>(i)];
        const vphysfmt::Shape& s = view_->shapes[b.shape];
        const vphysfmt::Material& ma = mats[s.material];
        const float speed = sqrtf(len2(b.v)) + sqrtf(len2(b.w)) * s.radius;
        const float reach = std::min(speed * dt * 1.5f, 48.f) + 0.5f;
        const Hull* hulls = hulls_of(i);
        done_[static_cast<size_t>(i)] = true;
        if (!hulls) continue;
        for (int a = 0; a < 3; ++a) b.mn[a] = 1e30f, b.mx[a] = -1e30f;
        for (uint32_t k = 0; k < s.piece_count; ++k)
            for (int a = 0; a < 3; ++a) b.mn[a] = std::min(b.mn[a], hulls[k].mn[a]), b.mx[a] = std::max(b.mx[a], hulls[k].mx[a]);
        keep_up(i);
        // The map.
        Near& nr = near_[static_cast<size_t>(i)];
        float lo[3], hi[3];
        for (int a = 0; a < 3; ++a) lo[a] = b.mn[a] - reach, hi[a] = b.mx[a] + reach;
        if (!nr.valid || nr.polys != polys_age_ || !nr.near.holds(lo, hi)) {
            for (int a = 0; a < 3; ++a) lo[a] -= 16.f, hi[a] += 16.f;
            w.gather(lo, hi, p.mask | vmapfmt::CONTENTS_WATER, &nr.near);
            nr.brushes.clear();
            for (uint32_t id : nr.near.brushes) {
                const vmapfmt::CollisionBrush& br = w.brush(id);
                if (!(br.contents & p.mask)) continue;
                Beside u;
                u.id = id;
                u.model = w.brush_model(id);
                if (u.model >= 0 && body_of_model_.count(u.model)) continue;
                memcpy(u.mn, br.bounds_min, 12), memcpy(u.mx, br.bounds_max, 12);
                u.poly = poly_of(id, w);
                if (u.poly && u.poly->triangle) memcpy(u.mn, u.poly->mn, 12), memcpy(u.mx, u.poly->mx, 12);
                nr.brushes.push_back(u);
            }
            nr.polys = polys_age_;
            nr.valid = true;
        }
        const std::vector<int>* const with = static_cast<size_t>(i) < with_.size() && !with_[static_cast<size_t>(i)].empty() ? &with_[static_cast<size_t>(i)] : nullptr;
        auto own = [&](int model) { return with && std::find(with->begin(), with->end(), model) != with->end(); };
        const size_t first = contacts_.size();
        auto against = [&](uint32_t id, const Poly& poly, int model, const float* now, const float* was) {
            Hull h;
            h.planes = poly.planes.data(), h.plane_n = static_cast<int>(poly.planes.size() / 4);
            h.points = poly.points.data(), h.point_n = static_cast<int>(poly.points.size() / 3);
            h.lanes = poly.lanes.data();
            h.sides = poly.sides.data(), h.side_n = static_cast<int>(poly.sides.size() / 4);
            h.edges = poly.edges.data(), h.edge_n = static_cast<int>(poly.edges.size());
            h.triangle = poly.triangle;
            memcpy(h.mn, poly.mn, 12), memcpy(h.mx, poly.mx, 12);
            if (now) {
                float* pts = room(poly.points.size());
                float* pls = room(poly.planes.size());
                float* fours = room(poly.lanes.size());
                for (int a = 0; a < 3; ++a) h.mn[a] = 1e30f, h.mx[a] = -1e30f;
                for (int k = 0; k < h.point_n; ++k)
                    for (int a = 0; a < 3; ++a) {
                        const float* q = h.points + 3 * k;
                        const float v = now[a * 4] * q[0] + now[a * 4 + 1] * q[1] + now[a * 4 + 2] * q[2] + now[a * 4 + 3];
                        pts[3 * k + a] = v;
                        h.mn[a] = std::min(h.mn[a], v), h.mx[a] = std::max(h.mx[a], v);
                    }
                for (int k = 0; k < h.plane_n; ++k) {
                    const float* q = h.planes + 4 * k;
                    float* o = pls + 4 * k;
                    for (int a = 0; a < 3; ++a) o[a] = now[a * 4] * q[0] + now[a * 4 + 1] * q[1] + now[a * 4 + 2] * q[2];
                    o[3] = q[3] + o[0] * now[3] + o[1] * now[7] + o[2] * now[11];
                }
                to_lanes(pts, h.point_n, fours);
                h.points = pts, h.planes = pls, h.lanes = fours;
            }
            // [Data] the map's planes are of a material each (.vsurf); the caller's table says of what.
            const uint8_t mat = brush_material(id);
            const vphysfmt::Material& mb = mats[mat < view_->material_count ? mat : 0];
            for (uint32_t k = 0; k < s.piece_count; ++k)
                meet(hulls[k], i, static_cast<int>(k), h, -1, id, reach, ma.friction * mb.friction, ma.elasticity * mb.elasticity, mat, model, now, was, dt);
        };
        // [Ours] A car that the map has standing in a wall ([Data] up to 16 units deep) would be squeezed out of it at once when it is
        // touched, and hit whoever did. It passes through that one piece from then on; floors still carry it.
        if (grown_.size() < bodies_.size()) grown_.resize(bodies_.size());
        std::vector<uint32_t>& grown = grown_[static_cast<size_t>(i)];
        for (const Beside& u : nr.brushes) {
            if (!u.poly || apart(b.mn, b.mx, u.mn, u.mx, reach) || (u.model >= 0 && (!w.in_place(u.id) || own(u.model)))) continue;
            if (!grown.empty() && std::find(grown.begin(), grown.end(), u.id) != grown.end()) continue;
            const size_t had = contacts_.size();
            against(u.id, *u.poly, u.model, nullptr, nullptr);
            if (!b.fresh) continue;
            bool in = false;
            for (size_t k = had; k < contacts_.size() && !in; ++k)
                for (int q = 0; q < contacts_[k].count && !in; ++q) in = contacts_[k].p[q].gap < -kGrownIn && contacts_[k].n[2] < 0.7f;
            if (in) contacts_.resize(had), grown.push_back(u.id);
        }
        b.fresh = false;
        if (contacts_.size() > first + 1) merge(first);
        for (const Model& m : moving) {
            if (apart(b.mn, b.mx, m.mn, m.mx, reach) || own(m.id)) continue;
            uint32_t from = 0, n = 0;
            w.model_brushes(static_cast<uint32_t>(m.id), &from, &n);
            for (uint32_t id = from; id < from + n; ++id)
                if (w.brush(id).contents & p.mask)
                    if (const Poly* poly = poly_of(id, w)) against(id, *poly, m.id, m.now, m.before);
        }
        // Each other.
        four::V l4[3], h4[3];
        for (int a = 0; a < 3; ++a) l4[a] = four::all(b.mn[a] - reach), h4[a] = four::all(b.mx[a] + reach);
        for (size_t k4 = 0; k4 < boxes_.size(); ++k4) {
            const uint32_t those = four::touching(boxes_[k4], l4, h4, 1u);
            for (int lane = 0; those && lane < 4; ++lane) {
                if (!(those >> (static_cast<uint32_t>(lane) * four::kLane) & 1u)) continue;
                const int j = static_cast<int>(boxes_[k4].id[lane]);
                Body& o = bodies_[static_cast<size_t>(j)];
                if (j == i || done_[static_cast<size_t>(j)] || ((b.flags & kDebris) && (o.flags & kDebris))) continue;
                if (joined_[static_cast<size_t>(i)] && joined_[static_cast<size_t>(j)]) {
                    bool one = false;
                    for (const Joint& q : joints_) one = one || (q.on && !q.touch && ((q.a == i && q.b == j) || (q.a == j && q.b == i)));
                    if (one) continue;
                }
                const Hull* theirs = hulls_of(j);
                if (!theirs) continue;
                const vphysfmt::Shape& os = view_->shapes[o.shape];
                const vphysfmt::Material& mb = mats[os.material];
                const size_t had = contacts_.size();
                for (uint32_t k = 0; k < s.piece_count; ++k) {
                    if (apart(hulls[k].mn, hulls[k].mx, o.mn, o.mx, reach)) continue;
                    for (uint32_t q = 0; q < os.piece_count; ++q)
                        meet(hulls[k], i, static_cast<int>(k), theirs[q], j, static_cast<uint32_t>(j) * 64u + (q & 63u), reach, ma.friction * mb.friction,
                             ma.elasticity * mb.elasticity, static_cast<uint8_t>(os.material), -1, nullptr, nullptr, dt);
                }
                if (contacts_.size() > had + 1) merge(had);
                if (contacts_.size() == had || !o.asleep || (o.flags & kFixed)) continue;
                // It wakes what it runs into.
                if (!(b.flags & kLight) || (o.flags & kLight)) {
                    float near = 1e30f;
                    for (size_t k = had; k < contacts_.size(); ++k)
                        for (int q = 0; q < contacts_[k].count; ++q) near = std::min(near, contacts_[k].p[q].gap);
                    if (near < 0.5f + speed * dt && speed > kRouses) rouse(j);  // (its own turn comes later in this loop)
                }
            }
        }
    }
    // Each goes on with what it pushed with before.
    contact_n_ = 0;
    for (Contact& c : contacts_) {
        contact_n_ += static_cast<uint32_t>(c.count);
        const Range had = had_[static_cast<size_t>(c.a)];
        for (int i = 0; i < c.count; ++i) {
            Contact* from = nullptr;
            int which = 0;
            float best = 1.f;
            for (uint32_t k = had.first; k < had.first + had.count; ++k) {
                Contact& o = before_[k];
                if (o.b != c.b || o.model != c.model || dot(o.n, c.n) < 0.9f) continue;
                for (int j = 0; j < o.count; ++j) {
                    const float d[3] = {c.p[i].la[0] - o.p[j].la[0], c.p[i].la[1] - o.p[j].la[1], c.p[i].la[2] - o.p[j].la[2]};
                    if (len2(d) < best && o.p[j].jn >= 0) best = len2(d), from = &o, which = j;
                }
            }
            if (!from) continue;
            Place& q = from->p[which];
            c.p[i].jn = q.jn;
            float f[3] = {0, 0, 0};
            plus(f, from->t[0], q.jt[0]), plus(f, from->t[1], q.jt[1]);
            c.p[i].jt[0] = dot(f, c.t[0]), c.p[i].jt[1] = dot(f, c.t[1]);
            q.jn = -1;
        }
    }
}

// [Ours] A body of many pieces on a floor of many brushes touches it in dozens of places. Four for each direction hold it as
// well: the deepest, the farthest from that, and the two that make the widest four-sided place with them.
void Sim::merge(size_t from) {
    struct Ref { Contact* c; int i; };
    Ref all[192];
    bool taken[192];
    int n = 0;
    for (size_t k = from; k < contacts_.size(); ++k)
        for (int i = 0; i < contacts_[k].count && n < 192; ++i) all[n] = {&contacts_[k], i}, taken[n++] = false;
    if (n <= 4) return;
    bool kept[192];
    for (int i = 0; i < n; ++i) kept[i] = false;
    auto gap = [&](int i) { return all[i].c->p[all[i].i].gap; };
    for (;;) {
        int d = -1;
        for (int i = 0; i < n; ++i)
            if (!taken[i] && (d < 0 || gap(i) < gap(d) - 0.01f)) d = i;
        if (d < 0) break;
        const float* normal = all[d].c->n;
        int group[192], g = 0;
        for (int i = 0; i < n; ++i)
            if (!taken[i] && dot(all[i].c->n, normal) > 0.985f) group[g++] = i, taken[i] = true;
        kept[d] = true;
        const float* o = all[d].c->p[all[d].i].at;
        const float limit = gap(d) + 0.3f;
        auto pick = [&](auto&& of) {
            for (const bool any : {false, true}) {
                int at = -1;
                float most = 0.05f;
                for (int q = 0; q < g; ++q) {
                    const int i = group[q];
                    if (kept[i] || (!any && gap(i) > limit)) continue;
                    const float s = of(all[i].c->p[all[i].i].at);
                    if (s > most) most = s, at = i;
                }
                if (at >= 0) return at;
            }
            return -1;
        };
        const int far = pick([&](const float* q) {
            const float e[3] = {q[0] - o[0], q[1] - o[1], q[2] - o[2]};
            return len2(e);
        });
        if (far < 0) continue;
        kept[far] = true;
        const float* e = all[far].c->p[all[far].i].at;
        const float u[3] = {e[0] - o[0], e[1] - o[1], e[2] - o[2]};
        for (const float side : {1.f, -1.f}) {
            const int i = pick([&](const float* q) {
                const float v[3] = {q[0] - o[0], q[1] - o[1], q[2] - o[2]};
                float x[3];
                cross(u, v, x);
                return side * dot(x, normal);
            });
            if (i >= 0) kept[i] = true;
        }
    }
    // The others go.
    int at = 0;
    size_t to = from;
    for (size_t k = from; k < contacts_.size(); ++k) {
        Contact& c = contacts_[k];
        int m = 0;
        const int count = c.count;
        for (int i = 0; i < count; ++i, ++at)
            if (at >= n || kept[at]) {
                if (m != i) c.p[m] = c.p[i];
                ++m;
            }
        c.count = m;
        if (!m) continue;
        if (to != k) contacts_[to] = c;
        ++to;
    }
    contacts_.resize(to);
}

namespace {
struct Soft { float rate, mass, keep; };
// (Erin Catto, "Solver2D": a contact as a spring with this many swings a second and this damping.)
Soft soft(float hertz, float damping, float h) {
    const float omega = 6.2831853f * hertz, a1 = 2.f * damping + h * omega, a2 = h * omega * a1, a3 = 1.f / (1.f + a2);
    return {omega / a1, a2 * a3, a3};
}
}  // namespace

void Sim::solve(float h, const Params&, bool bias) {
    const Soft sf = soft(std::min(30.f, 0.25f / h), 10.f, h);
    const float per_h = 1.f / h;
    static const float kNone[3] = {0, 0, 0};
    float dummy[3];
    for (Contact& c : contacts_) {
        Body& a = bodies_[static_cast<size_t>(c.a)];
        Body* b = c.b >= 0 ? &bodies_[static_cast<size_t>(c.b)] : nullptr;
        const bool there = b && !b->asleep;
        const float ima = c.pa ? a.inv_mass : 0.f, imb = c.pb ? b->inv_mass : 0.f;
        float *va = a.v, *wa = a.w;
        float *vb = c.pb ? b->v : dummy, *wb = c.pb ? b->w : dummy;
        const float *ub = there ? b->v : kNone, *sb = there ? b->w : kNone;
        const float *xb = there ? b->dx : kNone, *rb = there ? b->dr : kNone;
        const float* const dir[3] = {c.n, c.t[0], c.t[1]};
        for (int i = 0; i < c.count; ++i) {
            Place& p = c.p[i];
            const auto closing = [&](int d) {
                const float* n = dir[d];
                float s = n[0] * (va[0] - ub[0]) + n[1] * (va[1] - ub[1]) + n[2] * (va[2] - ub[2]) + dot(p.ra[d], wa) - c.with[d];
                if (there) s -= dot(p.rb[d], sb);
                return s;
            };
            const auto push = [&](int d, float j) {
                const float* n = dir[d];
                if (c.pa) {
                    const float k = j * ima;
                    va[0] += n[0] * k, va[1] += n[1] * k, va[2] += n[2] * k;
                    wa[0] += p.ia[d][0] * j, wa[1] += p.ia[d][1] * j, wa[2] += p.ia[d][2] * j;
                }
                if (c.pb) {
                    const float k = -j * imb;
                    vb[0] += n[0] * k, vb[1] += n[1] * k, vb[2] += n[2] * k;
                    wb[0] -= p.ib[d][0] * j, wb[1] -= p.ib[d][1] * j, wb[2] -= p.ib[d][2] * j;
                }
            };
            float gap = p.gap + kSlop + c.n[0] * (a.dx[0] - xb[0]) + c.n[1] * (a.dx[1] - xb[1]) + c.n[2] * (a.dx[2] - xb[2]) + dot(p.ra[0], a.dr);
            if (there) gap -= dot(p.rb[0], rb);
            float want = 0, mass = 1, keep = 0;
            if (gap > 0) want = gap * per_h;
            else if (bias) want = std::max(gap * sf.rate, -kPushOut), mass = sf.mass, keep = sf.keep;
            const float sum = std::max(p.jn - p.mn * mass * (closing(0) + want) - keep * p.jn, 0.f);
            push(0, sum - p.jn);
            p.jn = sum;
            if (sum > p.most) p.most = sum;
            float f0 = p.jt[0] - p.mt[0] * closing(1), f1 = p.jt[1] - p.mt[1] * closing(2);
            const float l = f0 * f0 + f1 * f1, most = c.friction * sum;
            if (l > most * most) {
                const float k = most / sqrtf(l);
                f0 *= k, f1 *= k;
            }
            push(1, f0 - p.jt[0]), push(2, f1 - p.jt[1]);
            p.jt[0] = f0, p.jt[1] = f1;
        }
    }
}

void Sim::solve_joints(float h, bool bias) {
    const Soft sf = soft(std::min(60.f, 0.125f / h), 5.f, h);
    for (size_t k = 0; k < joints_.size(); ++k) {
        Joint& q = joints_[k];
        if (!q.on || q.a < 0) continue;
        Body& a = bodies_[static_cast<size_t>(q.a)];
        Body* b = q.b >= 0 ? &bodies_[static_cast<size_t>(q.b)] : nullptr;
        if (a.asleep && (!b || b->asleep)) continue;
        const bool ma = !a.asleep, mb = b && !b->asleep;
        const float zero[3] = {0, 0, 0};
        const float *vb = mb ? b->v : zero, *wb = mb ? b->w : zero;
        const float* va = ma ? a.v : zero;
        const float* wa = ma ? a.w : zero;
        float ra[3], rb[3] = {0, 0, 0}, off[3];
        turned(a.R, q.at_a, ra);
        if (b) turned(b->R, q.at_b, rb);
        for (int x = 0; x < 3; ++x) off[x] = a.x[x] + ra[x] - (b ? b->x[x] + rb[x] : q.at_b[x]);
        auto twist = [&](const float* n, float j) {
            float d[3];
            if (ma) turned(a.iw, n, d), plus(a.w, d, j);
            if (mb) turned(b->iw, n, d), plus(b->w, d, -j);
        };
        auto angular = [&](const float* n, float error, float* sum, float lo, float hi) {  // error: how far a is turned past b about n
            float d[3], k2 = 0;
            if (ma) turned(a.iw, n, d), k2 += dot(d, n);
            if (mb) turned(b->iw, n, d), k2 += dot(d, n);
            if (k2 <= 0) return;
            const float w = dot(wa, n) - dot(wb, n);
            float j = -(sf.mass * (w + (bias ? error * sf.rate : 0.f)) / k2) - (bias ? sf.keep * *sum : 0.f);
            if (!bias) j = -w / k2;
            const float now = std::min(std::max(*sum + j, lo), hi);
            j = now - *sum;
            *sum = now;
            twist(n, j);
        };
        if (q.kind != Joint::Ball) {
            if (q.kind == Joint::Hinge) {
                float axa[3], axb[3], t[2][3], e[3];
                turned(a.R, q.axis_a, axa);
                if (b) turned(b->R, q.axis_b, axb);
                else memcpy(axb, q.axis_b, 12);
                any_across(axb, t[0], t[1]);
                cross(axb, axa, e);  // turning a about it by this much would bring them apart
                for (int x = 0; x < 2; ++x) angular(t[x], dot(e, t[x]), &q.ja[x], -1e30f, 1e30f);
                if (q.friction > 0) {
                    float d[3], k2 = 0;
                    if (ma) turned(a.iw, axb, d), k2 += dot(d, axb);
                    if (mb) turned(b->iw, axb, d), k2 += dot(d, axb);
                    const float most = q.friction * h, w = dot(wa, axb) - dot(wb, axb);
                    if (k2 > 0) twist(axb, std::min(std::max(-w / k2, -most), most));
                }
            } else {
                float want[4], now[4] = {-a.q[0], -a.q[1], -a.q[2], a.q[3]}, e[4];
                const float id[4] = {0, 0, 0, 1};
                quat_mul(b ? b->q : id, q.rel, want);
                quat_mul(want, now, e);  // from a to where it belongs
                const float s = e[3] < 0 ? -2.f : 2.f;
                const float ax[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
                for (int x = 0; x < 3; ++x) angular(ax[x], -e[x] * s, &q.ja[x], -1e30f, 1e30f);
            }
        } else if (q.lo[0] <= q.hi[0] || q.lo[1] <= q.hi[1] || q.lo[2] <= q.hi[2]) {
            // How a is turned from where it is held, about b's axes.
            float want[4], inv[4], e[4];
            const float id[4] = {0, 0, 0, 1};
            quat_mul(b ? b->q : id, q.rel, want);
            inv[0] = -want[0], inv[1] = -want[1], inv[2] = -want[2], inv[3] = want[3];
            quat_mul(a.q, inv, e);
            const float s = e[3] < 0 ? -1.f : 1.f, l = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
            const float ang = 2.f * atan2f(l, e[3] * s), g = l > 1e-6f ? ang * s / l : 2.f;
            const float v[3] = {e[0] * g, e[1] * g, e[2] * g};
            for (int x = 0; x < 3; ++x) {
                if (q.lo[x] > q.hi[x]) continue;
                float n[3] = {b ? b->R[x] : float(x == 0), b ? b->R[3 + x] : float(x == 1), b ? b->R[6 + x] : float(x == 2)};
                const float at = dot(v, n);
                if (at > q.hi[x]) angular(n, at - q.hi[x], &q.ja[x], -1e30f, 0.f);
                else if (at < q.lo[x]) angular(n, at - q.lo[x], &q.ja[x], 0.f, 1e30f);
                else q.ja[x] = 0;
                if (q.friction > 0) {
                    float d[3], k2 = 0;
                    if (ma) turned(a.iw, n, d), k2 += dot(d, n);
                    if (mb) turned(b->iw, n, d), k2 += dot(d, n);
                    const float most = q.friction * h, w = dot(wa, n) - dot(wb, n);
                    if (k2 > 0) twist(n, std::min(std::max(-w / k2, -most), most));
                }
            }
        }
        // The place itself.
        float K[6] = {0, 0, 0, 0, 0, 0}, inv[6];
        auto weigh = [&](const Body& o, const float* r) {
            for (int x = 0; x < 3; ++x) K[x] += o.inv_mass;
            const float *i = o.iw, S[9] = {0, -r[2], r[1], r[2], 0, -r[0], -r[1], r[0], 0};
            float t[9];
            for (int m = 0; m < 3; ++m)
                for (int n = 0; n < 3; ++n) t[m * 3 + n] = S[m * 3] * i[n] + S[m * 3 + 1] * i[3 + n] + S[m * 3 + 2] * i[6 + n];
            auto at = [&](int m, int n) { return -(t[m * 3] * S[n] + t[m * 3 + 1] * S[3 + n] + t[m * 3 + 2] * S[6 + n]); };
            K[0] += at(0, 0), K[1] += at(1, 1), K[2] += at(2, 2), K[3] += at(0, 1), K[4] += at(0, 2), K[5] += at(1, 2);
        };
        if (ma) weigh(a, ra);
        if (mb) weigh(*b, rb);
        if (!invert(K, inv)) continue;
        float x[3], y[3], rel[3];
        cross(wa, ra, x), cross(wb, rb, y);
        for (int i = 0; i < 3; ++i) rel[i] = va[i] + x[i] - vb[i] - y[i] + (bias ? off[i] * sf.rate : 0.f);
        const float s[3] = {inv[0] * rel[0] + inv[3] * rel[1] + inv[4] * rel[2], inv[3] * rel[0] + inv[1] * rel[1] + inv[5] * rel[2],
                            inv[4] * rel[0] + inv[5] * rel[1] + inv[2] * rel[2]};
        float j[3];
        for (int i = 0; i < 3; ++i) j[i] = bias ? -sf.mass * s[i] - sf.keep * q.j[i] : -s[i], q.j[i] += j[i];
        if (ma) {
            float t[3], d[3];
            plus(a.v, j, a.inv_mass);
            cross(ra, j, t), turned(a.iw, t, d), plus(a.w, d, 1.f);
        }
        if (mb) {
            float t[3], d[3];
            plus(b->v, j, -b->inv_mass);
            cross(rb, j, t), turned(b->iw, t, d), plus(b->w, d, -1.f);
        }
    }
}

// [SDK] vphysics' fluids by what they do: a body is lifted by the water it stands in the place of, by how much lighter its
// material is than water (surfaceproperties "density"; [Data] water 1000), and the water brakes it ([Ours] how much).
void Sim::water(float dt, const coll::World& w) {
    for (int i : awake_) {
        Body& b = bodies_[static_cast<size_t>(i)];
        b.wet = 0;
        const Near& nr = near_[static_cast<size_t>(i)];
        if (!nr.valid) continue;
        for (uint32_t id : nr.near.brushes) {
            const vmapfmt::CollisionBrush& br = w.brush(id);
            if (!(br.contents & vmapfmt::CONTENTS_WATER) || !w.in_place(id)) continue;
            if (b.x[0] < br.bounds_min[0] || b.x[0] > br.bounds_max[0] || b.x[1] < br.bounds_min[1] || b.x[1] > br.bounds_max[1]) continue;
            const float tall = std::max(b.mx[2] - b.mn[2], 0.5f);
            const float in = (std::min(b.mx[2], br.bounds_max[2]) - std::max(b.mn[2], br.bounds_min[2])) / tall;
            b.wet = std::max(b.wet, std::min(in, 1.f));
        }
        if (b.wet <= 0) continue;
        const float density = std::max(view_->materials[view_->shapes[b.shape].material].density, 20.f);
        b.v[2] += kGravity * b.gravity * dt * b.wet * std::min(1000.f / density, 8.f);
        const float brake = std::max(0.f, 1.f - 2.5f * b.wet * dt);
        for (int a = 0; a < 3; ++a) b.v[a] *= brake, b.w[a] *= brake;
    }
}

void Sim::part(float dt, const coll::World& w, const Params& p) {
    find(dt, w, p);
    const int subs = std::max(p.substeps, 1);
    const float h = dt / static_cast<float>(subs);
    std::vector<float>& was = was_;
    was.assign(awake_.size() * 6, 0.f);
    for (size_t k = 0; k < awake_.size(); ++k) {
        Body& b = bodies_[static_cast<size_t>(awake_[k])];
        memcpy(&was[k * 6], b.v, 12), memcpy(&was[k * 6 + 3], b.w, 12);
        memset(b.dx, 0, 12), memset(b.dr, 0, 12);
        root_[static_cast<size_t>(awake_[k])] = static_cast<int>(k);
    }
    for (Contact& c : contacts_) {
        const Body& a = bodies_[static_cast<size_t>(c.a)];
        const Body* b = c.b >= 0 ? &bodies_[static_cast<size_t>(c.b)] : nullptr;
        const bool there = b && !b->asleep;
        c.pb = there && !((a.flags & kLight) && !(b->flags & kLight));
        c.pa = !(there && (b->flags & kLight) && !(a.flags & kLight));
        const float* const dir[3] = {c.n, c.t[0], c.t[1]};
        for (int d = 0; d < 3; ++d) c.with[d] = dot(c.vs, dir[d]);
        for (int i = 0; i < c.count; ++i) {
            Place& q = c.p[i];
            float ra[3], rb[3] = {0, 0, 0}, m[3];
            turned(a.R, q.la, ra);
            if (b) turned(b->R, q.lb, rb);
            for (int d = 0; d < 3; ++d) {
                float k = 0;
                cross(ra, dir[d], q.ra[d]);
                turned(a.iw, q.ra[d], q.ia[d]);
                if (c.pa) k += a.inv_mass + dot(q.ra[d], q.ia[d]);
                if (there) {
                    cross(rb, dir[d], q.rb[d]);
                    turned(b->iw, q.rb[d], q.ib[d]);
                    if (c.pb) k += b->inv_mass + dot(q.rb[d], q.ib[d]);
                }
                m[d] = k > 0 ? 1.f / k : 0.f;
            }
            q.mn = m[0], q.mt[0] = m[1], q.mt[1] = m[2];
            q.vn0 = dot(c.n, a.v) + dot(q.ra[0], a.w) - c.with[0];
            if (there) q.vn0 -= dot(c.n, b->v) + dot(q.rb[0], b->w);
        }
    }
    for (int s = 0; s < subs; ++s) {
        for (int i : awake_) {
            Body& b = bodies_[static_cast<size_t>(i)];
            const vphysfmt::Shape& sh = view_->shapes[b.shape];
            b.v[2] -= p.gravity * b.gravity * h;
            const float dv = std::max(0.f, 1.f - sh.damping * h), dw = std::max(0.f, 1.f - sh.rotdamping * h);
            for (int a = 0; a < 3; ++a) b.v[a] *= dv, b.w[a] *= dw;
        }
        // What they pushed with, once more.
        for (Contact& c : contacts_) {
            Body& a = bodies_[static_cast<size_t>(c.a)];
            Body* b = c.pb ? &bodies_[static_cast<size_t>(c.b)] : nullptr;
            const float* const dir[3] = {c.n, c.t[0], c.t[1]};
            for (int i = 0; i < c.count; ++i) {
                const Place& q = c.p[i];
                if (q.jn == 0) continue;
                const float j[3] = {q.jn, q.jt[0], q.jt[1]};
                for (int d = 0; d < 3; ++d) {
                    if (c.pa) plus(a.v, dir[d], j[d] * a.inv_mass), plus(a.w, q.ia[d], j[d]);
                    if (b) plus(b->v, dir[d], -j[d] * b->inv_mass), plus(b->w, q.ib[d], -j[d]);
                }
            }
        }
        for (Joint& q : joints_) {
            if (!q.on || q.a < 0) continue;
            Body& a = bodies_[static_cast<size_t>(q.a)];
            Body* b = q.b >= 0 ? &bodies_[static_cast<size_t>(q.b)] : nullptr;
            auto one = [&](Body& o, const float* at, float s) {
                if (o.asleep) return;
                float r[3], t[3], d[3];
                turned(o.R, at, r), plus(o.v, q.j, s * o.inv_mass), cross(r, q.j, t), turned(o.iw, t, d), plus(o.w, d, s);
            };
            one(a, q.at_a, 1.f);
            if (b) one(*b, q.at_b, -1.f);
            q.ja[0] = q.ja[1] = q.ja[2] = 0;
        }
        for (int k = 0; k < p.passes; ++k) solve_joints(h, true), solve(h, p, true);
        for (int i : awake_) {
            Body& b = bodies_[static_cast<size_t>(i)];
            const float v2 = len2(b.v), w2 = len2(b.w);
            if (!(v2 < 1e12f) || !(w2 < 1e12f)) memset(b.v, 0, 12), memset(b.w, 0, 12);
            else {
                if (v2 > kMaxSpeed * kMaxSpeed) { const float k = kMaxSpeed / sqrtf(v2); for (float& x : b.v) x *= k; }
                if (w2 > kMaxSpin * kMaxSpin) { const float k = kMaxSpin / sqrtf(w2); for (float& x : b.w) x *= k; }
            }
            plus(b.x, b.v, h), plus(b.dx, b.v, h), plus(b.dr, b.w, h);
            const float d[4] = {b.w[0] * 0.5f * h, b.w[1] * 0.5f * h, b.w[2] * 0.5f * h, 0};
            float q[4];
            quat_mul(d, b.q, q);
            for (int a = 0; a < 4; ++a) b.q[a] += q[a];
            if (joined_[static_cast<size_t>(i)]) straighten(b.q), turn(b);
        }
        solve_joints(h, false), solve(h, p, false);
    }
    // What bounces, does; and what met is told.
    for (Contact& c : contacts_) {
        Body& a = bodies_[static_cast<size_t>(c.a)];
        Body* b = c.b >= 0 ? &bodies_[static_cast<size_t>(c.b)] : nullptr;
        const bool there = b && !b->asleep;
        float fastest = 0;
        int at = -1;
        for (int i = 0; i < c.count; ++i) {
            Place& q = c.p[i];
            if (q.most <= 0) continue;
            if (-q.vn0 > fastest) fastest = -q.vn0, at = i;
            if (c.bounce <= 0 || q.vn0 > -kBounceFrom) continue;
            float vn = dot(c.n, a.v) + dot(q.ra[0], a.w) - c.with[0];
            if (there) vn -= dot(c.n, b->v) + dot(q.rb[0], b->w);
            float j = -q.mn * (vn + std::min(c.bounce, 1.f) * q.vn0);
            const float sum = std::max(q.jn + j, 0.f);
            j = sum - q.jn;
            q.jn = sum;
            if (c.pa) plus(a.v, c.n, j * a.inv_mass), plus(a.w, q.ia[0], j);
            if (c.pb) plus(b->v, c.n, -j * b->inv_mass), plus(b->w, q.ib[0], -j);
        }
        if (at < 0 || fastest < kReportFrom) continue;
        Impact* im = nullptr;
        for (Impact& o : impacts_)
            if (o.a == c.a && o.b == c.b && o.model == c.model) im = &o;
        if (im && im->speed >= fastest) continue;
        if (!im) impacts_.emplace_back(), im = &impacts_.back();
        im->a = c.a, im->b = c.b, im->model = c.model, im->speed = fastest;
        memcpy(im->n, c.n, 12);
        memcpy(im->at, c.p[at].at, 12);
        im->mat_a = static_cast<uint8_t>(view_->shapes[a.shape].material), im->mat_b = c.mat_b;
        memcpy(im->va0, &was[static_cast<size_t>(root_[static_cast<size_t>(c.a)]) * 6], 12);
        memcpy(im->va1, a.v, 12);
        if (there) memcpy(im->vb0, &was[static_cast<size_t>(root_[static_cast<size_t>(c.b)]) * 6], 12), memcpy(im->vb1, b->v, 12);
        else memcpy(im->vb0, c.vs, 12), memcpy(im->vb1, c.vs, 12);
    }
    for (size_t k = 0; k < joints_.size(); ++k) {
        Joint& q = joints_[k];
        if (!q.on || q.breaks_at <= 0) continue;
        if (len2(q.j) > q.breaks_at * h * q.breaks_at * h) q.on = false, broken_.push_back(static_cast<int>(k));
    }
    for (int i : awake_) {
        Body& b = bodies_[static_cast<size_t>(i)];
        straighten(b.q);
        turn(b);
    }
    water(dt, w);
}

// What has lain still for a while with all it touches, sleeps.
void Sim::doze(float dt) {
    for (int i : awake_) {
        Body& b = bodies_[static_cast<size_t>(i)];
        const float r = view_->shapes[b.shape].radius;
        root_[static_cast<size_t>(i)] = i;
        b.awake_for += dt;
        const bool slow = len2(b.v) < kStillSpeed * kStillSpeed && len2(b.w) < kStillSpin * kStillSpin * std::max(1.f, 100.f / (r * r));
        b.still = slow ? b.still + dt : 0;
        b.at_for += dt;
        const float d[3] = {b.x[0] - b.at[0], b.x[1] - b.at[1], b.x[2] - b.at[2]};
        const float turned_by = 1.f - fabsf(b.q[0] * b.at_q[0] + b.q[1] * b.at_q[1] + b.q[2] * b.at_q[2] + b.q[3] * b.at_q[3]);
        if (len2(d) > kTremble * kTremble || turned_by > 0.0004f) memcpy(b.at, b.x, 12), memcpy(b.at_q, b.q, 16), b.at_for = 0;
        if (b.at_for > kTrembleFor && b.wet <= 0) b.still = std::max(b.still, kStillFor);
        if (b.x[2] < -40000.f) b.still = kStillFor;  // out of the map
    }
    auto top = [&](int i) {
        while (root_[static_cast<size_t>(i)] != i) i = root_[static_cast<size_t>(i)] = root_[static_cast<size_t>(root_[static_cast<size_t>(i)])];
        return i;
    };
    auto one = [&](int a, int b) {
        if (a < 0 || b < 0 || bodies_[static_cast<size_t>(a)].asleep || bodies_[static_cast<size_t>(b)].asleep) return;
        a = top(a), b = top(b);
        if (a != b) root_[static_cast<size_t>(a)] = b;
    };
    for (const Contact& c : contacts_) {
        // [Ours] what is debris itself never keeps a prop awake.
        if (c.b >= 0 && ((bodies_[static_cast<size_t>(c.a)].flags ^ bodies_[static_cast<size_t>(c.b)].flags) & kLight)) continue;
        bool on = false;
        for (int i = 0; i < c.count; ++i) on = on || c.p[i].jn > 0;
        if (on) one(c.a, c.b);
        if (len2(c.vs) > 1.f) bodies_[static_cast<size_t>(c.a)].still = 0;
    }
    for (const Joint& j : joints_)
        if (j.on) one(j.a, j.b);
    std::vector<int> restless;
    for (int i : awake_)
        if (bodies_[static_cast<size_t>(i)].still < kStillFor) restless.push_back(top(i));
    std::sort(restless.begin(), restless.end());
    size_t keep = 0;
    for (size_t k = 0; k < awake_.size(); ++k) {
        const int i = awake_[k];
        if (std::binary_search(restless.begin(), restless.end(), top(i))) {
            awake_[keep++] = i;
            continue;
        }
        Body& b = bodies_[static_cast<size_t>(i)];
        b.asleep = true;
        memset(b.v, 0, 12), memset(b.w, 0, 12);
    }
    awake_.resize(keep);
    // What lay on or against something that has moved away wakes.
    const size_t n = awake_.size();
    for (size_t k = 0; k < n; ++k) {
        const int i = awake_[k];
        if (bodies_[static_cast<size_t>(i)].left) continue;
        Body& b = bodies_[static_cast<size_t>(i)];
        const float d = std::max({fabsf(b.mn[0] - b.slept_mn[0]), fabsf(b.mn[1] - b.slept_mn[1]), fabsf(b.mn[2] - b.slept_mn[2]), fabsf(b.mx[0] - b.slept_mx[0]),
                                  fabsf(b.mx[1] - b.slept_mx[1]), fabsf(b.mx[2] - b.slept_mx[2])});
        if (d < 1.f) continue;
        b.left = true;
        if (b.flags & kLight) continue;
        float lo[3], hi[3];
        memcpy(lo, b.slept_mn, 12), memcpy(hi, b.slept_mx, 12);
        wake_box(lo, hi);
    }
    awake_n_ = static_cast<int>(awake_.size());
}

void Sim::step(float dt, const coll::World& w, const Params& p) {
    impacts_.clear();
    broken_.clear();
    moved_.clear();
    ++clock_;
    if (!view_) return;
    // Where the movers of the map are now and were a step ago.
    if (awake_.empty()) {
        movers_.clear();
        return;
    }
    for (uint32_t m : w.moving()) {
        if (body_of_model_.count(static_cast<int>(m))) continue;
        const float* now = w.model_place(m);
        const auto it = movers_.find(static_cast<int>(m));
        if (it == movers_.end()) {
            Mover& o = movers_[static_cast<int>(m)];
            memcpy(o.now, now, sizeof o.now), memcpy(o.before, now, sizeof o.before);
        } else {
            memcpy(it->second.before, it->second.now, sizeof it->second.now);
            memcpy(it->second.now, now, sizeof it->second.now);
        }
    }
    w.skip(nullptr, 0);
    root_.assign(bodies_.size(), 0);
    dt = std::min(dt, 0.1f);
    const int parts = std::max(1, static_cast<int>(ceilf(dt / p.longest - 0.01f)));
    const float each = dt / static_cast<float>(parts);
    std::vector<float> from;
    for (int k = 0; k < parts && !awake_.empty(); ++k) {
        from.assign(awake_.size() * 3, 0.f);
        const std::vector<int> who = awake_;
        for (size_t i = 0; i < who.size(); ++i) memcpy(&from[i * 3], bodies_[static_cast<size_t>(who[i])].x, 12);
        part(each, w, p);
        for (size_t i = 0; i < who.size(); ++i) {  // [Ours] what flew farther than it is thick has not gone through anything
            Body& b = bodies_[static_cast<size_t>(who[i])];
            const float d[3] = {b.x[0] - from[i * 3], b.x[1] - from[i * 3 + 1], b.x[2] - from[i * 3 + 2]};
            if (len2(d) < 0.16f * b.thin * b.thin) continue;
            static const float kNone[3] = {0, 0, 0};
            coll::Trace tr;
            int own[coll::World::kMaxSkip], n = 0;
            if (const int m = model_of_[static_cast<size_t>(who[i])]; m >= 0) own[n++] = m;
            if (static_cast<size_t>(who[i]) < with_.size())
                for (int m : with_[static_cast<size_t>(who[i])])
                    if (n < coll::World::kMaxSkip) own[n++] = m;
            w.skip(own, n);
            w.trace(&from[i * 3], b.x, kNone, kNone, p.mask, &tr);
            w.skip(nullptr, 0);
            if (tr.start_solid) {  // its middle was in something, and it leaves that faster than it is pushed out: not that way
                for (int a = 0; a < 3; ++a) b.x[a] = from[i * 3 + static_cast<size_t>(a)], b.v[a] *= 0.25f;
                continue;
            }
            if (tr.fraction >= 1.f) continue;
            if (tr.model >= 0 && body_of_model_.count(tr.model)) continue;
            for (int a = 0; a < 3; ++a) b.x[a] = from[i * 3 + static_cast<size_t>(a)] + d[a] * tr.fraction * 0.98f;
        }
        for (int i : awake_) {
            bounds(i);
            if (std::find(moved_.begin(), moved_.end(), i) == moved_.end()) moved_.push_back(i);
        }
        doze(each);
    }
}

}  // namespace rigid

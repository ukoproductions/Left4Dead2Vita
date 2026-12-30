// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rock.h"

#include <math.h>
#include <string.h>

namespace rock {

namespace {

constexpr float kPi = 3.14159265f;
const float kZero[3] = {0, 0, 0};

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

void set_turn(Rock* r, float rnd) {
    r->turn[0] = 60.f;
    r->turn[1] = rnd * 240.f - 120.f;
    r->turn[2] = 0;
}

}  // namespace

float meets(const float a[3], const float b[3], const float c[3], const float h[3]) {
    float in = 0.f, out = 1.f;
    for (int k = 0; k < 3; ++k) {
        const float d = b[k] - a[k], lo = c[k] - h[k] - a[k], hi = c[k] + h[k] - a[k];
        if (fabsf(d) < 1e-6f) {
            if (lo > 0 || hi < 0) return 2.f;
            continue;
        }
        in = fmaxf(in, fminf(lo / d, hi / d));
        out = fminf(out, fmaxf(lo / d, hi / d));
    }
    return in <= out ? in : 2.f;
}

float half(float age) { return age >= kGrows ? kHalf : kHalfFirst + (kHalf - kHalfFirst) * fmaxf(age, 0.f) / kGrows; }

void aim(const float eye[3], const float centre[3], const float vel[3], float away, float miss, float at[3]) {
    float off[3] = {0, 0, 0};
    if (miss < -9.f) {
        const float t = away / kForce + kLead;
        off[0] = vel[0] * t;
        off[1] = vel[1] * t;
    } else {  // round the line to them ([SDK] VectorVectors)
        float f[3] = {centre[0] - eye[0], centre[1] - eye[1], centre[2] - eye[2]};
        const float l = sqrtf(dot(f, f));
        if (l > 0)
            for (float& v : f) v /= l;
        float right[3] = {0, -1, 0}, up[3] = {-f[2], 0, 0};
        if (f[0] != 0 || f[1] != 0) {
            const float level = sqrtf(f[0] * f[0] + f[1] * f[1]);
            right[0] = f[1] / level;
            right[1] = -f[0] / level;
            up[0] = right[1] * f[2];
            up[1] = -right[0] * f[2];
            up[2] = right[0] * f[1] - right[1] * f[0];
        }
        const float s = sinf(miss), c = cosf(miss);
        for (int k = 0; k < 3; ++k) off[k] = (right[k] * s + up[k] * c) * kError;
    }
    off[2] += tanf(fminf(away * kLoftRate, kLoftMax) * kPi / 180.f) * away;
    for (int k = 0; k < 3; ++k) at[k] = centre[k] + off[k];
}

void launch(Rock* r, const float hand[3], const float centre[3], const float ang[3], const float look[3], const float own[3], float rnd,
            const coll::World& w, float force) {
    r->age = 0;
    r->health = kHealth;
    memcpy(r->ang, ang, sizeof r->ang);
    set_turn(r, rnd);
    const float h = half(0), lo[3] = {-h, -h, -h}, hi[3] = {h, h, h};
    coll::Trace t;
    w.trace(centre, hand, lo, hi, kMaskClear, &t);
    memcpy(r->pos, t.start_solid || t.all_solid ? centre : t.fraction < 1.f ? t.end : hand, sizeof r->pos);
    for (int k = 0; k < 3; ++k) r->vel[k] = look[k] * force + own[k];
}

void launch_at(Rock* r, const float from[3], const float* to, const float dir[3], float gravity, float rnd) {
    r->age = 0;
    r->health = kHealth;
    memcpy(r->pos, from, sizeof r->pos);
    set_turn(r, rnd);
    for (int k = 0; k < 3; ++k) r->vel[k] = dir[k] * kForce;
    if (!to) return;
    // In the time it takes to fly straight there it falls back to the target's height; what goes into the throw upwards
    // is missing from the level part.
    const float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    const float t = sqrtf(dot(d, d)) / kForce, level = sqrtf(d[0] * d[0] + d[1] * d[1]);
    if (t <= 0) return;
    const float up = (0.5f * kGravity * gravity * t * t + d[2]) / t, along = level > 0 ? (kForce - up) / level : 0.f;
    r->vel[0] = d[0] * along;
    r->vel[1] = d[1] * along;
    r->vel[2] = up;
}

void fly(Rock* r, float dt, float gravity, float radius, const coll::World& w, const Body* bodies, int n, bool puppet, Event* ev) {
    *ev = Event();
    r->age += dt;
    for (int k = 0; k < 3; ++k) r->ang[k] = fmodf(r->ang[k] + r->turn[k] * dt, 360.f);
    // [SDK] PhysicsToss: the mean of the two speeds over the step.
    const float z0 = r->vel[2];
    r->vel[2] -= gravity * kGravity * dt;
    const float to[3] = {r->pos[0] + r->vel[0] * dt, r->pos[1] + r->vel[1] * dt, r->pos[2] + (z0 + r->vel[2]) * 0.5f * dt};
    const float h = half(r->age), lo[3] = {-h, -h, -h}, hi[3] = {h, h, h};
    float from[3];
    memcpy(from, r->pos, sizeof from);
    coll::Trace t;
    w.trace(from, to, lo, hi, vmapfmt::MASK_SOLID, &t);
    if (t.start_solid || t.all_solid) {  // it has grown into a wall: its middle decides
        w.trace(from, to, kZero, kZero, vmapfmt::MASK_SOLID, &t);
        if (t.start_solid || t.all_solid) memcpy(t.end, from, sizeof t.end), t.fraction = 0;
    }
    const bool met = t.fraction < 1.f || t.start_solid;
    memcpy(r->pos, met ? t.end : to, sizeof r->pos);
    if (puppet) return;
    // Whoever its box runs into ...
    float best = 2.f;
    for (int k = 0; k < n; ++k) {
        const float wide[3] = {bodies[k].half[0] + h, bodies[k].half[1] + h, bodies[k].half[2] + h};
        const float f = meets(from, r->pos, bodies[k].centre, wide);
        if (f > 1.f || f >= best) continue;
        best = f;
        ev->body = bodies[k].slot;
        ev->hurts = !bodies[k].down;
    }
    if (ev->body >= 0) {
        for (int k = 0; k < 3; ++k) r->pos[k] = from[k] + (r->pos[k] - from[k]) * best;
        ev->stops = true;
        return;
    }
    // ... and whoever it only goes by.
    const float step[3] = {r->pos[0] - from[0], r->pos[1] - from[1], r->pos[2] - from[2]};
    const float l2 = dot(step, step);
    for (int k = 0; k < n; ++k) {
        const Body& b = bodies[k];
        if (b.down || b.sheltered) continue;
        const float d[3] = {b.centre[0] - from[0], b.centre[1] - from[1], b.centre[2] - from[2]};
        const float f = l2 > 0 ? fmaxf(0.f, fminf(1.f, dot(d, step) / l2)) : 0.f;
        const float near_at[3] = {from[0] + step[0] * f, from[1] + step[1] * f, from[2] + step[2] * f};
        const float g[3] = {b.centre[0] - near_at[0], b.centre[1] - near_at[1], b.centre[2] - near_at[2]};
        if (dot(g, g) >= radius * radius) continue;
        coll::Trace c;
        w.trace(near_at, b.centre, kZero, kZero, kMaskClear, &c);
        if (c.start_solid || c.fraction < 1.f) continue;
        memcpy(r->pos, near_at, sizeof r->pos);
        ev->body = b.slot;
        ev->hurts = ev->stops = true;
        return;
    }
    if (met) {
        ev->stops = true;
        ev->model = t.model;
    }
}

float ray(const Rock& r, const float a[3], const float b[3]) {
    const float h = half(r.age), wide[3] = {h, h, h};
    return meets(a, b, r.pos, wide);
}

}  // namespace rock

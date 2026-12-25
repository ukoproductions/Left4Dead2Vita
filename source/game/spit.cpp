// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "spit.h"

#include <math.h>
#include <string.h>

namespace spit {

namespace {

const float kZero[3] = {0, 0, 0};
const float kMins[3] = {-kHalf, -kHalf, -kHalf}, kMaxs[3] = {kHalf, kHalf, kHalf};

// [Bin] 0x103e2b00: where its acid goes. What it met was the world: there. Else the ground under it.
void burst(const Blob& b, const coll::Trace* met, const coll::World& w, Event* ev) {
    ev->burst = true;
    if (met && met->model < 0) {
        ev->pool = true;
        memcpy(ev->at, met->end, sizeof ev->at);
        memcpy(ev->normal, met->normal, sizeof ev->normal);
        ev->model = -1;
        return;
    }
    const float a[3] = {b.pos[0], b.pos[1], b.pos[2] + 10.f}, c[3] = {b.pos[0], b.pos[1], b.pos[2] - 65536.f};
    coll::Trace t;
    w.trace(a, c, kZero, kZero, vmapfmt::MASK_SOLID, &t);
    if (t.all_solid || t.fraction >= 1.f) return;
    ev->pool = true;
    memcpy(ev->at, t.end, sizeof ev->at);
    memcpy(ev->normal, t.normal, sizeof ev->normal);
    ev->model = t.model;
}

}  // namespace

void launch(Blob* b, const float eye[3], const float feet[3], const coll::World& w, const float rnd[2], float speed) {
    const uint32_t id = b->id;
    *b = Blob();
    b->id = id;
    float d[3] = {feet[0] - eye[0], feet[1] - eye[1], feet[2] - eye[2]};
    const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    const float ahead[3] = {eye[0] + (l > 0 ? d[0] / l : 1.f) * kAhead, eye[1] + (l > 0 ? d[1] / l : 0.f) * kAhead,
                            eye[2] + (l > 0 ? d[2] / l : 0.f) * kAhead};
    coll::Trace t;
    w.trace(eye, ahead, kZero, kZero, vmapfmt::MASK_SOLID, &t);
    memcpy(b->pos, t.start_solid || t.fraction < 1.f ? eye : ahead, sizeof b->pos);
    // Does she see their feet? As far as their body, 16 to each side: the floor they stand on is not in the way.
    float at[3] = {feet[0], feet[1], feet[2]}, body[3];
    const float wide = fmaxf(fabsf(at[0] - b->pos[0]), fabsf(at[1] - b->pos[1])), f = wide > 16.f ? 1.f - 16.f / wide : 0.f;
    for (int k = 0; k < 3; ++k) body[k] = b->pos[k] + (at[k] - b->pos[k]) * f;
    w.trace(b->pos, body, kZero, kZero, vmapfmt::MASK_SOLID, &t);
    if (t.start_solid || t.fraction < 1.f) at[2] += kOver;
    float v2 = 0;
    for (int k = 0; k < 3; ++k) {
        d[k] = at[k] - b->pos[k];
        v2 += d[k] * d[k];
    }
    const float v = v2 > 0 ? speed / sqrtf(v2) : 0.f;
    for (int k = 0; k < 3; ++k) b->vel[k] = d[k] * v;
    // [Bin] a turn of -10 to 10 about two axes ([SDK] degrees a second): it hardly tumbles.
    b->ang[1] = atan2f(d[1], d[0]) * 57.29578f;
    b->turn[0] = rnd[0] * 20.f - 10.f;
    b->turn[1] = rnd[1] * 20.f - 10.f;
}

void fly(Blob* b, float dt, float gravity, const coll::World& w, BodyFn body, void* ctx, Event* ev) {
    *ev = Event();
    b->age += dt;
    for (int k = 0; k < 3; ++k) b->ang[k] += b->turn[k] * dt;
    if ((b->think_in -= dt) <= 0) {  // [Bin] 0x103e2900
        b->think_in += kThink;
        if (b->think_in < 0) b->think_in = 0;
        if (!b->slowed && b->age >= kStraight) {
            b->slowed = b->falls = true;
            for (float& v : b->vel) v *= kSlowed;
        }
        const float s2 = b->vel[0] * b->vel[0] + b->vel[1] * b->vel[1] + b->vel[2] * b->vel[2];
        b->still = s2 <= kStill * kStill ? b->still + 1 : 0;
        if (b->still > 2) return burst(*b, nullptr, w, ev);
    }
    // [SDK] PhysicsToss: the mean of the two speeds over the step.
    const float z0 = b->vel[2];
    if (b->falls) b->vel[2] -= gravity * dt;
    const float to[3] = {b->pos[0] + b->vel[0] * dt, b->pos[1] + b->vel[1] * dt, b->pos[2] + (z0 + b->vel[2]) * 0.5f * dt};
    coll::Trace t;
    w.trace(b->pos, to, kMins, kMaxs, vmapfmt::MASK_SOLID, &t);
    float feet[3];
    if (body && body(ctx, b->pos, t.all_solid ? b->pos : t.end, feet) <= 1.f) {
        memcpy(b->pos, feet, sizeof b->pos);
        return burst(*b, nullptr, w, ev);
    }
    if (t.all_solid) {  // [SDK] trapped: it stays
        for (float& v : b->vel) v = 0;
        return;
    }
    memcpy(b->pos, t.end, sizeof b->pos);
    if (t.fraction >= 1.f) return;
    // [Bin] 0x103e2670: from here on it falls.
    b->falls = true;
    ev->bounced = true;
    if (t.normal[2] < 0) {
        b->vel[0] *= 0.5f;
        b->vel[1] *= 0.5f;
        b->vel[2] = -10.f;
    } else if (t.normal[2] > 0.5f) {
        return burst(*b, &t, w, ev);
    }
    // [SDK] ResolveFlyCollisionBounce: thrown back, or left hanging when that is next to nothing.
    const float into = b->vel[0] * t.normal[0] + b->vel[1] * t.normal[1] + b->vel[2] * t.normal[2];
    float s2 = 0;
    for (int k = 0; k < 3; ++k) {
        b->vel[k] = (b->vel[k] - 2.f * into * t.normal[k]) * kElasticity;
        s2 += b->vel[k] * b->vel[k];
    }
    if (s2 < 30.f * 30.f)
        for (float& v : b->vel) v = 0;
}

}  // namespace spit

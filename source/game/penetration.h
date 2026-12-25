// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.62.9: a bullet going through the world. [Bin] server.dll's rules, written anew:
// - Each surface or body hit uses one of the weapon's PenetrationNumLayers; on the last one the
//   bullet stops. Glass in and glass out uses none.
// - A hit further than PenetrationMaxDistance (0 = no limit) is the last.
// - The way out: the world is felt for open space 12, 24 and 36 units on; a brush entity (a
//   door) has to end within 24.
// - What lies between may be as thick as PenetrationPower times the factor of the material hit;
//   wood into wood and metal into metal count double. The damage is not reduced.
#pragma once
#include <math.h>
#include <stdint.h>

#include "collision.h"

namespace pen {

// [Bin] the factor of a game material ([SDK] its letter: 'C' concrete, 'W' wood ...).
inline float factor(uint8_t material) {
    switch (material) {
        case 'C': case 'P': return 0.4f;            // concrete, computers
        case 'D': case 'M': case 'V': return 0.5f;  // dirt, metal, vents
        case 'T': return 0.65f;                     // tile
        default: return 1.f;
    }
}

constexpr uint32_t kSolid = 0x200400b;  // [Bin] what a bullet has to come out of

using MaterialFn = uint8_t (*)(void* ctx, int plane);

// `hit` is where a bullet flying along `dir` (unit) met the world, with `layers` left, this one
// included. True if it goes on, from `out`; `layers` is then what it has left.
inline bool through(const coll::World& w, const coll::Trace& hit, const float dir[3], float dist, float power, float max_distance,
                    MaterialFn material, void* ctx, int* layers, float out[3]) {
    const float zero[3] = {0, 0, 0};
    if (hit.start_solid) return false;
    const uint8_t in = material ? material(ctx, hit.plane) : 0;
    const bool glass = (hit.contents & 2u) && in == 'Y';
    if (*layers <= 1 && !glass) return false;
    if (max_distance > 0 && dist > max_distance) return false;
    float far_p[3];
    coll::Trace back;
    if (hit.model >= 0) {
        for (int k = 0; k < 3; ++k) far_p[k] = hit.end[k] + dir[k] * 24.f;
        w.trace_model(static_cast<uint32_t>(hit.model), far_p, hit.end, zero, zero, &back);
        if (back.start_solid) return false;
    } else {
        bool open = false;
        for (float d = 12.f; d <= 36.f && !open; d += 12.f) {
            for (int k = 0; k < 3; ++k) far_p[k] = hit.end[k] + dir[k] * d;
            coll::Trace at;
            w.trace(far_p, far_p, zero, zero, kSolid, &at);
            open = !at.start_solid;
        }
        if (!open) return false;
        w.trace(far_p, hit.end, zero, zero, kSolid, &back);
        if (back.start_solid) return false;
    }
    for (int k = 0; k < 3; ++k) out[k] = back.end[k] + dir[k] * 0.1f;  // clear of the surface
    const uint8_t ex = material ? material(ctx, back.plane) : 0;
    if (glass && (back.contents & 2u) && ex == 'Y') return true;
    if (*layers <= 1) return false;
    float f = factor(in);
    if (in == ex && (in == 'W' || in == 'M')) f *= 2.f;
    float t2 = 0;
    for (int k = 0; k < 3; ++k) t2 += (back.end[k] - hit.end[k]) * (back.end[k] - hit.end[k]);
    if (t2 > power * power * f * f) return false;
    --*layers;
    return true;
}

}  // namespace pen

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 What a survivor carries in both hands (a gas can, the cola, a propane tank, ...), by the game's own
// numbers: where it can be handed over or poured, and how it leaves the hands. Platform-independent.
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

namespace carry {

// [Bin] server.dll 0x103cc4e0 (the cola) and 0x103cd680 (a gas can): how near the eye its place is, how far the
// view may be off it (the cosine), for how long the button is held down, and which spawnflag of a
// point_prop_use_target takes it.
struct Rule {
    float range, tolerance, duration;
    uint32_t flag;
};
constexpr Rule kCola = {75.f, 0.1f, 1.95f, 2};    // cola_bottles_use_range, _use_tolerance, _use_duration
constexpr Rule kGasCan = {65.f, 0.1f, 2.f, 1};    // gascan_use_range, gascan_use_tolerance, gas_can_use_duration

// The rule of what is carried; null: nothing takes it anywhere.
inline const Rule* rule(const char* cls) {
    return !strcmp(cls, "weapon_cola_bottles") ? &kCola : !strcmp(cls, "weapon_gascan") ? &kGasCan : nullptr;
}

// [Bin] 0x103c8b90: a target without either flag takes gas cans.
inline bool takes(uint32_t spawnflags, const Rule& r) {
    const uint32_t f = spawnflags & 3u;
    return ((f ? f : 1u) & r.flag) != 0;
}

struct Target {
    int entity = -1;
    float at[3] = {0, 0, 0};
    uint32_t spawnflags = 0;
};

// Is there nothing between a and b?
using SightFn = bool (*)(void* ctx, const float a[3], const float b[3]);

// [Bin] 0x103c8d80: of the targets that take it and lie in range, the one nearest to the middle of the view that
// can be seen from the eye. `fwd` has length 1. Its place in `list`, or -1.
inline int find(const Rule& r, const float eye[3], const float fwd[3], const Target* list, int n, SightFn clear, void* ctx) {
    int best = -1;
    float best_cos = 0;
    for (int i = 0; i < n; ++i) {
        if (!takes(list[i].spawnflags, r)) continue;
        float d[3];
        for (int k = 0; k < 3; ++k) d[k] = list[i].at[k] - eye[k];
        const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len > r.range || len <= 0) continue;
        const float c = (d[0] * fwd[0] + d[1] * fwd[1] + d[2] * fwd[2]) / len;
        if (c <= best_cos || c < r.tolerance) continue;
        best_cos = c;  // (the game keeps it even when the line is not free)
        if (!clear || clear(ctx, eye, list[i].at)) best = i;
    }
    return best;
}

// ---- out of the hands ---------------------------------------------------------------------------------

// The cola and a gas can stay weapons and are tossed ([Bin] 0x103c9410: Weapon_Drop; weapon::check_toss). Anything
// else becomes a physics prop again ([Bin] 0x103c87d0): it starts 20 units before the eye, upright, and with a
// throw gets an impulse along the view.
inline bool tossed(const char* cls) { return rule(cls) != nullptr; }

// [Data] the masses in the models' .phy files (kg).
inline float mass(const char* cls) { return !strcmp(cls, "weapon_gnome") || !strcmp(cls, "weapon_cola_bottles") ? 10.f : 20.f; }

// [Bin] 0x103c8813: player_throwforce 2000, times 0.5 (0.5 kg and less) to 4 (15 kg and more). Units a second.
inline float throw_speed(float kg) {
    const float m = kg < 0.5f ? 0.5f : kg > 15.f ? 15.f : kg;
    return 2000.f * (0.5f + (m - 0.5f) / 14.5f * 3.5f) / kg;
}

// v1.0.6 [Bin] 0x103009a0, 0x10247850, 0x10045360: what a survivor who dies had is tossed, too, whatever it is: from 12
// under the eye to 48 behind the middle of the body, by the way they looked (weapon::check_toss, 0.2, gravity 1).
inline void dead_toss(const float eye[3], const float middle[3], float yaw_deg, float from[3], float to[3]) {
    const float a = yaw_deg * 3.14159265f / 180.f;
    const float ahead[3] = {cosf(a), sinf(a), 0};
    for (int k = 0; k < 3; ++k) {
        from[k] = eye[k] - (k == 2 ? 12.f : 0.f);
        to[k] = middle[k] - ahead[k] * 48.f;
    }
}

// [Bin] 0x103c8390: where it starts: its middle 20 units before the eye; before a wall, so far from it as it is wide.
// `lo`, `hi`: its box at no angles. `reach` gives how far the line gets (0..1).
using ReachFn = float (*)(void* ctx, const float a[3], const float b[3]);
inline void prop_start(const float eye[3], const float dir[3], const float lo[3], const float hi[3], ReachFn reach, void* ctx, float out[3]) {
    float mid[3], to[3];
    for (int k = 0; k < 3; ++k) {
        mid[k] = (lo[k] + hi[k]) * 0.5f;
        to[k] = eye[k] + dir[k] * 20.f;
    }
    const float f = reach ? reach(ctx, eye, to) : 1.f;
    if (f < 1.f) {
        const float wide = hi[0] > hi[1] ? hi[0] : hi[1];
        for (int k = 0; k < 3; ++k) to[k] = eye[k] + (to[k] - eye[k]) * f - dir[k] * wide;
    }
    for (int k = 0; k < 3; ++k) out[k] = to[k] - mid[k];
}

}  // namespace carry

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 How a melee weapon strikes. [Bin] server.dll (facts only, our own code):
// - 0x103ebe90: between an attack's "starttime" and "endtime" ([Data] scripts/melee) the swing goes from its "startdir"
//   to its "enddir": the view's angles and those of the two sides (45 degrees up, down, left or right), mixed by how far
//   it is. Every frame four sweeps are made between the direction of the frame before and this one's.
// - 0x103eb3b0: each sweep is a box, 4 units each way for a level swing and 16 for any other, as long as melee_range (70)
//   times the cosine to where the view looks. What it meets first is hit, each once a swing.
// - 0x103ea580: another survivor is only met in the middle fifth of the swing.
// - 0x103ea5f0: how much each takes (damage_to).
// - 0x103ebad6: the push along the weapon's "force_dir" (ahead, right, up): times melee_force_scalar 20, and 5 more on a
//   living thing.
// - 0x10404ff0, 0x10405280, 0x10405e80: the wounds it leaves (cutout::melee).
#pragma once

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "special_class.h"

namespace swing {

enum class Side : uint8_t { N, S, E, W, NE, SE, SW, NW, None };

inline Side side(const char* s) {
    static const char* const kNames[8] = {"N", "S", "E", "W", "NE", "SE", "SW", "NW"};
    char up[3] = {0, 0, 0};
    for (int k = 0; k < 2 && s && s[k]; ++k) up[k] = static_cast<char>(toupper(static_cast<unsigned char>(s[k])));
    for (int k = 0; k < 8; ++k)
        if (strcmp(up, kNames[k]) == 0) return static_cast<Side>(k);
    return Side::None;
}
// Degrees off the view: Source's angles, down and to the left are positive.
inline float pitch_of(Side s) {
    return s == Side::N || s == Side::NE || s == Side::NW ? -45.f : s == Side::S || s == Side::SE || s == Side::SW ? 45.f : 0.f;
}
inline float yaw_of(Side s) {
    return s == Side::E || s == Side::NE || s == Side::SE ? -45.f : s == Side::W || s == Side::NW || s == Side::SW ? 45.f : 0.f;
}
inline bool level(Side s) { return s == Side::E || s == Side::W; }

constexpr float kRange = 70.f;      // melee_range
constexpr float kForce = 20.f, kForceBody = 5.f;  // melee_force_scalar, melee_force_scalar_combat_character
constexpr float kHeavy = 400.f;     // who weighs more is not pushed
constexpr int kSweeps = 4, kMost = 24;

struct Swing {
    Side from = Side::E, to = Side::W;
    float start = 0, end = 0;  // seconds after the attack began
    bool on = false;
    float t = 0;               // since it began
    bool moved = false;        // `last` is set
    float last[3] = {0, 0, 0};
    uint32_t met[kMost] = {};  // whom it has met
    int met_n = 0;

    void begin(Side a, Side b, float s, float e) {
        *this = Swing();
        from = a, to = b, start = s, end = e > s ? e : s;
        on = true;
    }
    float half() const { return level(from) && level(to) ? 4.f : 16.f; }
    // 0 at its beginning, 1 at its end
    float part() const { return end > start ? fminf(fmaxf((t - start) / (end - start), 0.f), 1.f) : 1.f; }
    bool has(uint32_t id) const {
        for (int k = 0; k < met_n; ++k)
            if (met[k] == id) return true;
        return false;
    }
    void meet(uint32_t id) {
        if (met_n < kMost) met[met_n++] = id;
    }
    // A frame of it: the directions to sweep along (unit length), how many. The view in degrees. A frame that reaches
    // past the end still makes its last sweep there (a slow frame misses nobody: [Ours]).
    int step(float dt, float view_pitch, float view_yaw, float out[kSweeps][3]) {
        if (!on) return 0;
        const float before = t;
        t += dt;
        if (t < start) return 0;
        if (before > end) {
            on = false;
            return 0;
        }
        const float f = part(), k = 3.14159265f / 180.f;
        const float p = (view_pitch + pitch_of(from) * (1.f - f) + pitch_of(to) * f) * k, y = (view_yaw + yaw_of(from) * (1.f - f) + yaw_of(to) * f) * k;
        const float d[3] = {cosf(p) * cosf(y), cosf(p) * sinf(y), -sinf(p)};
        int n = 0;
        if (moved) {
            for (int i = 0; i < kSweeps; ++i) {
                const float g = static_cast<float>(i) / 3.f;
                float v[3], l = 0;
                for (int c = 0; c < 3; ++c) v[c] = last[c] + (d[c] - last[c]) * g, l += v[c] * v[c];
                if (l < 1e-6f) continue;
                l = 1.f / sqrtf(l);
                for (int c = 0; c < 3; ++c) out[n][c] = v[c] * l;
                ++n;
            }
        }
        memcpy(last, d, sizeof last);
        moved = true;
        return n;
    }
};

// What a swing takes from it: a common and most special infected all they have, a Charger 0.65 of what he can have, a
// Witch a quarter, a Tank a twentieth.
inline float damage_to(special::Class c, float health, float most) {
    switch (c) {
        case special::Class::Charger: return most * 0.65f;
        case special::Class::Witch: return most * 0.25f;
        case special::Class::Tank: return most * 0.05f;
        default: return health > 1.f ? health : 1.f;
    }
}

// How far the box `half` each way goes along a + d (0..1) before it meets the box lo..hi; 2 if it does not. 0: it begins in it.
inline float meets(const float a[3], const float d[3], float half, const float lo[3], const float hi[3]) {
    float in = 0, out = 1;
    for (int c = 0; c < 3; ++c) {
        const float l = lo[c] - half - a[c], h = hi[c] + half - a[c];
        if (fabsf(d[c]) < 1e-6f) {
            if (l > 0 || h < 0) return 2.f;
            continue;
        }
        float x = l / d[c], y = h / d[c];
        if (x > y) {
            const float s = x;
            x = y;
            y = s;
        }
        in = fmaxf(in, x);
        out = fminf(out, y);
        if (in > out) return 2.f;
    }
    return in;
}

}  // namespace swing

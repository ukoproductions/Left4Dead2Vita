// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4: adding up light as the lightmap pages and the props' colours hold it (gamma 2.2 bytes at half
// brightness): in linear light, in fixed point; and what a lamp gives a point. For lamp_light.cpp and the
// host tests.
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "vlamp_format.h"

namespace lampmath {

constexpr uint32_t kOne = 1u << 24;  // what the byte 255 stands for, linear

struct Tables {
    uint32_t linear[256];
    uint8_t low[512], high[15 * 512];  // back again: below 512 as it is, then 512 steps an octave

    Tables() {
        for (int b = 0; b < 256; ++b) linear[b] = static_cast<uint32_t>(lround(pow(b / 255.0, 2.2) * kOne));
        const auto code = [](double x) { return static_cast<uint8_t>(lround(255.0 * pow(x / kOne, 1.0 / 2.2))); };
        for (int i = 0; i < 512; ++i) low[i] = code(i);
        for (int o = 0; o < 15; ++o)
            for (int i = 0; i < 512; ++i) high[o * 512 + i] = code((512 + i + 0.5) * (1 << o));
    }
    uint8_t encode(uint32_t x) const {
        if (x >= kOne) return 255;
        if (x < 512) return low[x];
        const int o = 22 - __builtin_clz(x);  // 0 for 512..1023
        return high[o * 512 + ((x >> o) & 511)];
    }
};

// What each byte of a style's light adds at this strength.
inline void scaled(const Tables& t, float strength, uint32_t out[256]) {
    for (int b = 0; b < 256; ++b) out[b] = static_cast<uint32_t>(static_cast<float>(t.linear[b]) * strength + 0.5f);
}

// `n` bytes of light: the base and `S` styles' on top of it, each through its own table (S 0: `styles` of them).
template <int S>
inline void add_up(const Tables& t, const uint8_t* base, const uint8_t* const* light, const uint32_t* const* table, int styles, uint32_t n, uint8_t* out) {
    const int k = S ? S : styles;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t x = table[0][light[0][i]];
        for (int s = 1; s < k; ++s) x += table[s][light[s][i]];
        out[i] = x ? t.encode(t.linear[base[i]] + x) : base[i];
    }
}
inline void relight(const Tables& t, const uint8_t* base, const uint8_t* const* light, const uint32_t* const* table, int styles, uint32_t n, uint8_t* out) {
    if (styles == 0) memcpy(out, base, n);
    else if (styles == 1) add_up<1>(t, base, light, table, styles, n, out);
    else if (styles == 2) add_up<2>(t, base, light, table, styles, n, out);
    else add_up<0>(t, base, light, table, styles, n, out);
}

// [Bin] engine.dll 0x100d55d0, 0x100d57b0: how much of a lamp arrives at a point, `d` the way to it (made a
// direction), without the lit side's own cosine. The converter's rule for what stands still (proplight.cpp).
inline float arrives(const vlampfmt::Lamp& l, float d[3], float* distance) {
    const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], dist = sqrtf(d2);
    *distance = dist;
    float fall;
    if (l.radius != 0.f && d2 > l.radius * l.radius && l.type <= 2) return 0.f;
    if (l.type == 0) {
        fall = d2 < 1.f ? 1.f : 1.f / d2;
    } else if (l.type == 4) {
        fall = l.linear > dist ? l.linear - dist : 0.f;
    } else if (l.type <= 2) {
        const float den = l.constant + l.linear * dist + l.quadratic * d2;
        fall = den > 1e-9f ? 1.f / den : 0.f;
    } else {
        return 0.f;  // a sun has no style
    }
    if (dist > 0.f)
        for (int a = 0; a < 3; ++a) d[a] /= dist;
    if (l.type == 1 || l.type == 4) return fall;
    const float c = -(d[0] * l.normal[0] + d[1] * l.normal[1] + d[2] * l.normal[2]);
    if (l.type == 0) return c > 0.01f ? fall * c : 0.f;
    if (c <= l.stopdot2) return 0.f;
    if (c >= l.stopdot) return fall;
    const float f = (c - l.stopdot2) / (l.stopdot - l.stopdot2);
    return fall * (l.exponent != 0.f && l.exponent != 1.f ? powf(f, l.exponent) : f);
}

}  // namespace lampmath

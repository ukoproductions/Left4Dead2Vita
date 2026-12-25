// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4: colours, light and exposure as the game's shaders reckon them, for a renderer that works in
// display values (gamma 2.2), and what the materials' moving keys are at a moment (vlampfmt::Look).
#pragma once

#include <math.h>
#include <stdint.h>

#include "vlamp_format.h"

namespace tone {

constexpr float kGamma = 2.2f, kInverse = 1.f / 2.2f;

// [Bin] shaderapidx9 0x100556e0, stdshader 0x10049600: a material's or prop's colour up to 1 is a display
// value, from 0.95 on it is 1, and above 1 it is light itself.
inline float light(float c) { return c > 1.f ? c : c >= .95f ? 1.f : c <= 0.f ? 0.f : powf(c, kGamma); }
// The same as a factor on a display value.
inline float shown(float c) { return c > 1.f ? powf(c, kInverse) : c >= .95f ? 1.f : c <= 0.f ? 0.f : c; }
// An amount of light as a factor on a display value.
inline float shown_light(float l) { return l <= 0.f ? 0.f : powf(l, kInverse); }

// [Bin] shaderapidx9 0x10011580: a surface's fog is the fog's colour in linear light times the exposure, taken
// down to a brightness of 1 (fog_max_brightness_after_tonemapping).
inline void fog(const float rgb[3], float exposure, float out[3]) {
    float l[3];
    for (int k = 0; k < 3; ++k) l[k] = (rgb[k] <= 0.f ? 0.f : powf(rgb[k], kGamma)) * exposure;
    const float bright = l[0] * .299f + l[1] * .587f + l[2] * .114f, down = bright < 1.f ? 1.f : 1.f / bright;
    for (int k = 0; k < 3; ++k) out[k] = shown_light(l[k] * down);
}

// [SDK] CSineProxy (and the clamp after it): the glow's channel `k` at `t` seconds, linear light.
inline float glow(const vlampfmt::Look& l, int k, double t) {
    if (!(l.flags & vlampfmt::kPulse)) return l.glow[k];
    const float s = sinf(static_cast<float>(fmod(t / static_cast<double>(l.pulse_period), 1.0)) * 6.2831853f) * .5f + .5f;
    const float v = l.glow_low[k] + (l.glow[k] - l.glow_low[k]) * s;
    return v < 0.f ? 0.f : v > 1.f ? 1.f : v;
}
// [SDK] CTextureScrollMaterialProxy, CLinearRampProxy: how far the picture has slid, kept within one picture.
inline float slid(const vlampfmt::Look& l, int k, double t) {
    const double v = static_cast<double>(l.uv_start[k]) + static_cast<double>(l.uv_rate[k]) * t;
    return static_cast<float>(v - floor(v));
}
// [SDK] CBaseAnimatedTextureProxy: which picture.
inline uint32_t frame(const vlampfmt::Look& l, double t) {
    return l.frame_count ? static_cast<uint32_t>(static_cast<uint64_t>(static_cast<double>(l.frame_rate) * (t < 0 ? 0 : t)) % l.frame_count) : 0;
}

}  // namespace tone

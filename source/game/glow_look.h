// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4: how bright and how big the game draws the glow over a lamp and a spotlight's beam. Pure rules, for
// app/lamp_glows.cpp and the host tests.
//
// [Bin] client.dll: C_Sprite::DrawModel 0x1019d330, the glow's blend ([SDK] c_sprite.cpp StandardGlowBlend),
// the beam with a halo 0x101bd7b0 ([SDK] viewrender_beams.cpp DrawBeamWithHalo).
#pragma once

#include <math.h>
#include <stdint.h>

namespace glowlook {

// [SDK] RenderMode_t, RenderFx_t.
enum Mode { kNormal = 0, kGlow = 3, kAdditive = 5, kEnvironmental = 6, kWorldGlow = 9, kNone = 10 };
constexpr int kNoDissipation = 14;

inline bool glows(int mode) { return mode == kGlow || mode == kWorldGlow; }

// [Bin] 0x100b89e0: the render alpha it is drawn with, before the distance fade.
inline int render_alpha(int mode, int alpha) { return mode == kEnvironmental || mode == kNone ? 0 : mode == kNormal ? 255 : alpha; }

struct Sprite {
    float rgb[3];  // of 1, as its vertices' colours
    float alpha;   // of 1, a factor in linear light
    float scale;
};
// `brightness`: the alpha it spawned with; `instance`: its render alpha now, faded: they multiply. `seen`: how
// much of it is in sight (a glow only). False: not drawn.
inline bool sprite(int mode, int fx, const uint8_t colour[3], int brightness, int instance, float scale, float distance, float seen, Sprite* out) {
    const int a = static_cast<int>(static_cast<float>(brightness) * static_cast<float>(instance) / 255.f + 0.5f);
    if (a <= 0) return false;
    float blend = 1.f;
    if (glows(mode)) {
        if (fx == kNoDissipation) {
            blend = static_cast<float>(a) / 255.f * seen;
        } else {
            const float far2 = 1200.f * 1200.f, d2 = distance * distance;
            blend = d2 > far2 ? seen * far2 / d2 : seen;
            if (mode == kGlow) scale = (scale == 0.f ? 1.f : scale) * distance / 200.f;  // the same size on the screen wherever it is
        }
        if (blend <= 0.f) return false;
    }
    for (int k = 0; k < 3; ++k) out->rgb[k] = floorf(static_cast<float>(colour[k]) * blend) / 255.f;
    out->alpha = static_cast<float>(a) / 255.f;
    out->scale = scale > 0.f ? scale : 1.f;
    return true;
}

// A spotlight's: `to_line`: how far the eye is from the beam's line. Looked at along the beam the strip
// goes and the halo grows.
inline float beam_dim(float to_line, float width) {
    const float v = (to_line - width) / (3.f * width);  // 1 from four widths on, 0 at one
    return v < 0.f ? 0.f : v > 1.f ? 1.f : v;
}
inline float halo_growth(float to_line, float width) {
    const float v = (4.f * width - to_line) / (3.5f * width);  // 1 from four widths on, 2 at a half
    return 1.f + (v < 0.f ? 0.f : v > 1.f ? 1.f : v);
}
// `along`: the cosine between the beam and the way to the eye.
inline float halo_light(float along) {
    const float f = along > 0.f ? 2.f * along : 0.f;
    return f > 1.f ? 1.f : f * f;
}
constexpr float kBeamBrightness = 64.f / 255.f;
constexpr float kHaloProxy = 8.f;  // [Bin] 0x101bf9b0: halo size + 1, at most 8

// What a colour of the vertices is worth on the screen when it brings `light` of its light, linear.
inline float shown(float light) { return light > 0.f ? powf(light, 1.f / 2.2f) : 0.f; }

}  // namespace glowlook

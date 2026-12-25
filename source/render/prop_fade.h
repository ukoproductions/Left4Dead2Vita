// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Prop fading: the game's distance and screen-size fade of props (0.55.12).
//
// [Bin] L4D2's client leaf system fades every renderable that has an alpha property (static props
// get one in the engine's CStaticProp::Init; entities have their own). Per view (not in the 3D
// skybox view or the shadow depth view, and not with cl_leveloverview set):
// - SetFade (client 0x100b8990) stores the prop's distance range as two 16-bit integers;
// - the distance fade (0x100bbe40) works in squared distances: the eye to the closest point of
//   the prop's world bounds, times the FOV factor squared, against the prop's own range clipped
//   to the view's far fade (95% to 100% of zFar), or that far fade alone;
// - the screen-size fade (0x100bc8e0) runs twice, with the level's range (the worldspawn's
//   minpropscreenwidth/maxpropscreenwidth through modelinfo SetLevelScreenFadeRange) and then the
//   view's (CViewRender::GetScreenFadeDistances), taking the smaller fade each time;
// - the render alpha becomes (int)(alpha x fade) clamped to 0..255 (0x100bee51); 0 is not drawn,
//   under 255 is drawn blended.
#pragma once

#include <cmath>
#include <cstdint>

#include "mat4.h"
#include "pixel_vis_math.h"

namespace propfade {

// [Bin] 0x10564c20: the far fade starts at 0.95^2 of zFar squared.
constexpr float kGlobalStartFraction = 0.9025f;
// [Bin] with no fog farz the view's zFar is r_mapextents ("16384") x 1.73205 (0x105486ac).
constexpr float kMapExtents = 16384.f;
constexpr float kExtentsToZFar = 1.73205078f;
// [Bin] the view's screen fade range comes from a table indexed by cpu_level (default "2",
// "CPU Level - Default: High"); that row is 0, 0, which turns the view's pass off.
constexpr float kViewScreenFadeMin = 0.f, kViewScreenFadeMax = 0.f;

// The view's zFar: the map's fog farz, or the default extents.
inline float zfar(float farz) { return farz > 0.f ? farz : kMapExtents * kExtentsToZFar; }

// [Bin] C_BasePlayer::GetFOVDistanceAdjustFactor (0x1001f1a0): current FOV / default FOV, or 1
// when they are equal or the default is under 0.001.
inline float fov_factor(float fov, float default_fov) {
    if (fov == default_fov || 0.001f > default_fov) return 1.f;
    return fov / default_fov;
}

// [Bin] float to int as cvttss2si does (out of range: 0x80000000), then the low 16 bits.
inline uint16_t to_u16(float v) {
    const int32_t i = (v >= -2147483648.f && v < 2147483648.f) ? static_cast<int32_t>(v) : INT32_MIN;
    return static_cast<uint16_t>(static_cast<uint32_t>(i));
}

struct Range {
    uint16_t start = 0, end = 0;  // end 0: no distance range of its own
    float scale = 0.f;            // the screen-size fade's divisor; <= 0: no screen-size fade
};

// [Bin] CClientAlphaProperty::SetFade (0x100b8990): the ends in order; a negative start counts
// back from the end (at least 0).
inline Range set_fade(float scale, float start, float end) {
    if (start > end) {
        const float t = start;
        start = end;
        end = t;
    }
    if (0.f > start) {
        start += end;
        if (0.f > start) start = 0.f;
    }
    Range r;
    r.start = to_u16(start);
    r.end = to_u16(end);
    r.scale = scale;
    return r;
}

// [Bin] 0x100bbe40. d2: the eye to the closest point of the prop's bounds, squared; fov_sq: the
// FOV factor squared; zfar_sq: the view's zFar squared. 1 = not faded.
inline float distance(float d2, float fov_sq, const Range& r, float zfar_sq) {
    const float global_start = zfar_sq * kGlobalStartFraction;
    const float global_inv = 1.f / (zfar_sq - global_start);
    const float d = d2 * fov_sq;
    bool global = true;
    float start = global_start, end = zfar_sq;
    if (r.end != 0) {
        const float s = static_cast<float>(r.start);
        if (global_start > s * s) {
            global = false;
            start = s * s;
        }
        const float e = static_cast<float>(r.end);
        if (zfar_sq > e * e) {
            global = false;
            end = e * e;
        }
    }
    if (start >= d) return 1.f;
    if (d >= end) return 0.f;
    return global ? (end - d) * global_inv : (end - d) / (end - start);
}

// [Bin] 0x100bc8e0 for one prop: pixels is the bounding sphere's projected diameter (0x100bc7b0,
// the same projection as pixelvis::pixel_diameter); returns the smaller of `fade` and this one.
inline float screen(float fade, float pixels, float scale, float min_px, float max_px) {
    if (min_px >= max_px) max_px = min_px;
    if (0.f >= min_px) return fade;
    const float k = max_px == min_px ? 1.f : 1.f / (max_px - min_px);
    if (0.f >= scale) return fade;
    const float size = pixels / scale * 2.f;
    float f = 0.f;
    if (size > min_px) f = (max_px >= 0.f && max_px > size) ? (size - min_px) * k : 1.f;
    return f < fade ? f : fade;
}

// The bounding sphere of world bounds (centre and the distance to the max corner) and its
// projected pixel diameter.
inline float sphere_pixels(const rmath::Mat4& vp, const float up[3], float viewport_h, const float mn[3], const float mx[3]) {
    float c[3], d2 = 0.f;
    for (int a = 0; a < 3; ++a) {
        c[a] = (mn[a] + mx[a]) * 0.5f;
        d2 += (c[a] - mx[a]) * (c[a] - mx[a]);
    }
    return pixelvis::pixel_diameter(vp, c, up, sqrtf(d2), viewport_h);
}

// [Bin] 0x100bee51: the render alpha (0..255) times the fade, truncated and clamped.
inline int alpha(float alpha255, float fade) {
    const float v = alpha255 * fade;
    const int a = (v >= -2147483648.f && v < 2147483648.f) ? static_cast<int>(v) : INT32_MIN;
    return a > 255 ? 255 : (a < 0 ? 0 : a);
}

}  // namespace propfade

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// 0.55.11: pixel visibility, the engine's occlusion test for glows (the particle renderers'
// pixel input). The pure parts: the proxy's shape and its share on screen, the sphere-to-pixels
// measure, and how a query's result becomes a visibility that fades. render/pixel_vis does the
// queries themselves. Host-tested (tests/host/render_math_test.cpp).
//
// [Bin] L4D2's client.dll and materialsystem.dll (addresses below), which match the public
// [SDK] 2013 c_pixel_visibility.cpp: a camera-facing square at the point is drawn twice with
// an occlusion query, once with depth range 0..0.01 to count every pixel it covers and once
// against the scene's depth; the visible share fades in and out over 1/16 s.
#pragma once

#include <math.h>
#include <stdint.h>

#include "mat4.h"

namespace pixelvis {

// [Bin] client.dll 0x1015e3b0, the particle query's GetPixelVisibility: proxy aspect 1, fade
// time 0.0625 s ([SDK] PIXELVIS_DEFAULT_FADE_TIME), sized in world units; the result at least 0.
constexpr float kAspect = 1.f;
constexpr float kFadeTime = 0.0625f;
constexpr float kMinProxyPixels = 5.f;   // [Bin] 0x10557b34 ([SDK] MIN_PROXY_PIXELS, PC)
constexpr float kFullyVisible = 0.95f;   // [Bin] 0x10557c80: a share this high counts as all
constexpr float kCountDepthFar = 0.01f;  // [Bin] 0x1053d120: the counting pass's depth range far
constexpr float kBehindW = 0.001f;       // [Bin] ScreenTransform 0x101c1a70: w below is behind

// [Bin] 0x100897fe: a set's fade rate, 1 / fade time; 8 when the fade time is 0 or less.
inline float fade_rate(float fade_time) { return fade_time > 0.f ? 1.f / fade_time : 8.f; }

// [SDK] mathlib Approach: `value` moved toward `target` by at most `speed`.
inline float approach(float target, float value, float speed) {
    const float d = target - value;
    if (d > speed) return value + speed;
    if (d < -speed) return value - speed;
    return target;
}

inline void xform(const rmath::Mat4& m, const float p[3], float out[4]) {
    for (int r = 0; r < 4; ++r) out[r] = m.at(r, 0) * p[0] + m.at(r, 1) * p[1] + m.at(r, 2) * p[2] + m.at(r, 3);
}

// [Bin] materialsystem.dll ComputePixelDiameterOfSphere (0x1002ac90): the points `r` above and
// below `o` along the camera's up axis, projected (y over w, or y x 1000 when w < 0.001); their
// screen heights apart, in pixels of a viewport `viewport_h` tall.
inline float pixel_diameter(const rmath::Mat4& vp, const float o[3], const float up[3], float r, float viewport_h) {
    const float a[3] = {o[0] + up[0] * r, o[1] + up[1] * r, o[2] + up[2] * r};
    const float b[3] = {o[0] - up[0] * r, o[1] - up[1] * r, o[2] - up[2] * r};
    float ca[4], cb[4];
    xform(vp, a, ca);
    xform(vp, b, cb);
    const float ya = ca[3] >= 0.001f ? ca[1] / ca[3] : ca[1] * 1000.f;
    const float yb = cb[3] >= 0.001f ? cb[1] / cb[3] : cb[1] * 1000.f;
    return fabsf(yb - ya) * static_cast<float>(viewport_h) * 0.5f;
}

// [Bin] ScreenTransform (0x101c1a70): the point's screen x and y (-1..1, y up); false when it is
// behind the camera (w < 0.001).
inline bool screen(const rmath::Mat4& vp, const float p[3], float* x, float* y) {
    float c[4];
    xform(vp, p, c);
    if (c[3] < kBehindW) return false;
    *x = c[0] / c[3];
    *y = c[1] / c[3];
    return true;
}

// The proxy: the centre, then the corners up-left, up-right, down-right, down-left; drawn as
// four triangles from the centre (the binary's pyramid flattened into a plane).
struct Proxy {
    float pt[5][3];
};

// [Bin] client.dll PixelVisibility_DrawProxy (0x10086ea0), its shape and on-screen share:
// - no smaller than kMinProxyPixels across (pixels per unit from pixel_diameter at radius 1,
//   at least 1e-4), measured before the next step;
// - moved toward the camera by the size asked for (not the enlarged one);
// - its corners the enlarged size from the centre along the camera's right and up axes (each
//   axis x sqrt(2)/2, up divided by the aspect).
// Returns the share of its screen rectangle inside the screen (0..1; 0 for no area), or -1 when
// a corner is behind the camera (then it is not drawn).
inline float proxy(const rmath::Mat4& vp, float viewport_h, const float eye[3], const float right[3], const float up[3],
                   const float origin[3], float size, float aspect, Proxy* out) {
    const float forward = size;
    float ppu = pixel_diameter(vp, origin, up, 1.f, viewport_h);
    if (!(ppu > 1e-4f)) ppu = 1e-4f;
    if (kMinProxyPixels > size * ppu) size = kMinProxyPixels / ppu;
    float dir[3] = {origin[0] - eye[0], origin[1] - eye[1], origin[2] - eye[2]};
    // [SDK] VectorNormalize: divided by the length plus FLT_EPSILON.
    const float inv = 1.f / (sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]) + 1.192092896e-07f);
    float c[3];
    for (int k = 0; k < 3; ++k) c[k] = origin[k] - dir[k] * inv * forward;
    const float sx = size * 0.707106781f, sy = sx / aspect;
    for (int k = 0; k < 3; ++k) {
        out->pt[0][k] = c[k];
        out->pt[1][k] = c[k] - right[k] * sx + up[k] * sy;
        out->pt[2][k] = c[k] + right[k] * sx + up[k] * sy;
        out->pt[3][k] = c[k] + right[k] * sx - up[k] * sy;
        out->pt[4][k] = c[k] - right[k] * sx - up[k] * sy;
    }
    float sxy[4][2];
    for (int i = 0; i < 4; ++i)
        if (!screen(vp, out->pt[1 + i], &sxy[i][0], &sxy[i][1])) return -1.f;
    const float total = (sxy[0][1] - sxy[3][1]) * (sxy[1][0] - sxy[0][0]);
    if (total == 0.f) return 0.f;
    const float x1 = sxy[1][0] > 1.f ? 1.f : sxy[1][0], x0 = -1.f > sxy[0][0] ? -1.f : sxy[0][0];
    const float y1 = sxy[0][1] > 1.f ? 1.f : sxy[0][1], y0 = -1.f > sxy[3][1] ? -1.f : sxy[3][1];
    float share = (y1 - y0) * (x1 - x0) / total;
    if (share > 1.f) share = 1.f;
    else if (0.f > share) share = 0.f;
    return share;
}

// One query's state ([Bin] the per-view query node: issue frame +0xc, brightness +0x10,
// on-screen share +0x14, flags +0x20).
enum : uint8_t { kRead = 1, kFailed = 2, kHasResult = 4 };
struct QueryState {
    int frame_issued = -1;
    float brightness = 0.f, clip = 1.f;
    uint8_t flags = 0;
    uint8_t blank = 0;  // v0.66.4 how often in a row the counting pass gave nothing though it was on the screen
};

// v0.66.4 [Ours] The counting pass draws the square in front of everything, at least kMinProxyPixels across. With a good
// part of it on the screen (`clip`, the last issue's share) it can't have covered no pixel at all: a total of 0 is then
// a buffer read before the GPU had written its counts (Vita3K reports the scene done first). True: as if not ready,
// for at most kMaxBlank reads in a row.
constexpr float kSurelyDrawn = 0.25f;
constexpr int kMaxBlank = 8;
// Whether this machine counts at all. After this many squares with nothing in eight reads each and never a count, it
// does not (Vita3K's OpenGL renderer): then the engine's own answer without occlusion queries, the sight trace.
constexpr int kBlankSquares = 4;
inline bool unwritten(QueryState& q, int possible) {
    if (possible != 0 || !(q.clip >= kSurelyDrawn) || q.blank >= kMaxBlank) {
        q.blank = 0;
        return false;
    }
    ++q.blank;
    return true;
}

// [Bin] client.dll 0x100882a0 with r_pixelvisibility_partial 1 (its default): the visibility,
// read once a frame. `pixels` and `possible` are the visible and counting passes' sample counts,
// -1 when not ready (or never issued). Not ready: the last value, and the next issue is skipped
// if it had been issued. Ready: the share (all of it from 0.95) approached at `rate` per second.
inline float read(QueryState& q, int pixels, int possible, float frametime, float rate) {
    if (q.flags & kRead) return q.brightness * q.clip;
    q.flags |= kRead;
    if (q.frame_issued == -1) pixels = possible = -1;
    if (pixels < 0 || possible < 0) {
        if (q.frame_issued >= 0) q.flags |= kFailed;
        else q.flags &= static_cast<uint8_t>(~kFailed);
        return q.brightness * q.clip;
    }
    q.flags |= kHasResult;
    if (possible > 0) {
        float target = static_cast<float>(pixels) / static_cast<float>(possible);
        if (target >= kFullyVisible) target = 1.f;
        else if (0.f > target) target = 0.f;
        q.brightness = approach(target, q.brightness, frametime * rate);
    } else {
        q.brightness = 0.f;
    }
    return q.brightness * q.clip;
}

// [Bin] client.dll 0x10087840, the visible pass's issue: a query whose last read failed is not
// drawn but counts as issued this frame (the next read tries the old one again); `share` is
// draw's result (proxy()): -1 (not drawn) leaves no share and the issue frame as it was.
inline void issued(QueryState& q, int frame, bool failed_skip, float share) {
    if (!failed_skip) {
        q.clip = share;
        if (0.f > share) {
            q.clip = 0.f;
            q.flags &= static_cast<uint8_t>(~(kRead | kFailed));
            return;
        }
    }
    q.frame_issued = frame;
    q.flags &= static_cast<uint8_t>(~(kRead | kFailed));
}

}  // namespace pixelvis

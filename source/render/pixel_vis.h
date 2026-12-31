// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// 0.55.11: pixel visibility ([Bin] client.dll's PixelVisibility_*, the same as the [SDK] 2013
// c_pixel_visibility.cpp). A caller (the particle renderers' pixel input) asks how visible a
// point is; the answer is last frame's occlusion test, faded (pixel_vis_math.h). The tests are
// issued once a frame at the main view's end, against the scene's depth.
#pragma once

#include <stdint.h>

#include <vector>

#include "mat4.h"
#include "pixel_vis_math.h"

namespace render {

class PixelVis {
public:
    // The engine's answer when a point has no hardware query ([SDK] GlowSightDistance with a
    // trace): true when nothing blocks the sight line from `from` to `to`.
    using SightFn = bool (*)(const float from[3], const float to[3], void* user);

    bool init();  // compiles the proxy program; false (logged) on error
    void set_sight(SightFn fn, void* user) {
        sight_ = fn;
        sight_user_ = user;
    }
    // Each frame before any fraction(): [Bin] gpGlobals' frame count and frame time, and the
    // view origin (the sight trace's start).
    void begin_frame(float frametime, const float eye[3]);
    // v1.1.0 The sight traces of the points that were asked for in the last frame, on all cores at once in begin_frame (a user's
    // log: up to 20 a frame, one after another, 1 to 1.9 ms). fraction() takes the answer for a point that has not moved.
    using Parallel = void (*)(void* jobs, int n, void (*fn)(void*, int, int), void* arg);
    void set_parallel(Parallel fn, void* jobs) {
        parallel_ = fn;
        jobs_ = jobs;
    }
    // [Bin] 0x1015e3b0 GetPixelVisibility: the visibility (0..1) of `origin` for the caller
    // `key` (the handle; a new key starts at 0 and fades in). The proxy's size is the first
    // call's ([Bin] a set's parameters are set when it is made); its position is this call's.
    float fraction(uint32_t key, const float origin[3], float size);
    // [Bin] PixelVisibility_EndCurrentView (0x10088a20), the main view's: the counting pass
    // (depth range 0..0.01), then the visible pass, for every set used this frame or the last.
    // Call after the world, models and particles, before the view model. Leaves depth range
    // 0..1, colour and depth writes on, blending off, attribute 0 disabled (as the particle
    // renderer leaves them).
    void end_view(const rmath::Mat4& vp, const float eye[3], const float right[3], const float up[3], int viewport_h);
    // [Bin] PixelVisibility_EndScene: sets unused this frame and the last are freed.
    void end_scene();

    struct Stats {
        uint32_t sets = 0, sets_peak = 0;     // sets alive
        uint32_t issued = 0;                  // proxies drawn (both passes) since the last take
        uint32_t no_query = 0;                // fractions answered by the sight trace (no query free)
        uint32_t not_ready = 0;               // reads whose result was not back yet
        double end_view_ms = 0;               // CPU time in end_view since the last take
        float end_view_ms_max = 0;
        const char* counts = "";               // whether the GPU has counted any pixel so far
    };
    Stats take_stats();

private:
    struct Set {
        uint32_t key = 0;
        float size = 1.f, rate = 16.f;
        float pos[3] = {0, 0, 0};
        int last_used = 0;
        int pair = -1;  // into pairs_, -1: none (answered by the sight trace)
        int seen_in = -1;  // v1.1.0 the frame `clear` is of
        float clear = 0;
        pixelvis::QueryState q;
    };
    struct Pair {
        uint32_t vis = 0, count = 0;  // GL query ids (vitaGL: pointers to its query records)
        bool used = false;
    };
    int find(uint32_t key) const;
    float sight_to(const float at[3]) const;
    int take_pair();
    bool pair_ready(const Pair& p) const;

    std::vector<Set> sets_;
    std::vector<Pair> pairs_;
    bool pool_full_ = false;  // vitaGL has no more query records
    bool counted_ = false, counts_nothing_ = false;  // v0.66.4 (pixelvis::kBlankSquares)
    int blank_ = 0;
    int frame_ = 0;
    float frametime_ = 0.f;
    float eye_[3] = {0, 0, 0};
    SightFn sight_ = nullptr;
    void* sight_user_ = nullptr;
    Parallel parallel_ = nullptr;
    void* jobs_ = nullptr;
    std::vector<int> ask_;  // begin_frame
    unsigned prog_ = 0;
    int u_vp_ = -1;
    bool ready_ = false;
    std::vector<float> verts_;
    Stats stats_;
};

}  // namespace render

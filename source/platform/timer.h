// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Monotonic time and rolling frame statistics.
#pragma once

#include <stdint.h>

#include <algorithm>
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#endif

namespace plat {

#ifdef __vita__
inline uint64_t now_us() { return sceKernelGetProcessTimeWide(); }
// v0.67.0 After some time without a button the Vita dims its screen and goes to standby. To be called for as long as
// that must not happen though nobody presses anything (loading, a cutscene, a lobby); it asks the system every 5 s.
inline void stay_awake() {
    static uint64_t next = 0;
    const uint64_t now = now_us();
    if (now < next) return;
    next = now + 5000000;
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
}
#endif

// Frame timing averaged over a reporting window (default 0.5 s).
class FrameStats {
public:
    explicit FrameStats(uint64_t window_us = 500000) : window_(window_us) {}

    // Call once per frame with the current time; returns the last frame's duration in ms.
    float tick(uint64_t t) {
        if (last_ == 0) { last_ = window_start_ = t; return 0.f; }
        const float dt_ms = static_cast<float>(t - last_) / 1000.f;
        last_ = t;
        ++frames_;
        sum_ms_ += dt_ms;
        if (dt_ms > win_max_) win_max_ = dt_ms;
        if (dt_ms < win_min_) win_min_ = dt_ms;
        if (t - window_start_ >= window_) {
            fps_ = static_cast<float>(frames_) * 1e6f / static_cast<float>(t - window_start_);
            avg_ms_ = sum_ms_ / static_cast<float>(frames_);
            min_ms_ = win_min_;
            max_ms_ = win_max_;
            frames_ = 0;
            sum_ms_ = 0;
            win_min_ = 1e9f;
            win_max_ = 0;
            window_start_ = t;
            ++reports_;
        }
        return dt_ms;
    }

    float fps() const { return fps_; }
    float avg_ms() const { return avg_ms_; }
    float min_ms() const { return min_ms_; }
    float max_ms() const { return max_ms_; }
    uint32_t reports() const { return reports_; }  // completed windows

private:
    uint64_t window_;
    uint64_t last_ = 0, window_start_ = 0;
    uint32_t frames_ = 0, reports_ = 0;
    float sum_ms_ = 0, win_min_ = 1e9f, win_max_ = 0;
    float fps_ = 0, avg_ms_ = 0, min_ms_ = 0, max_ms_ = 0;
};

// v0.63.3 every frame's time between two reports: the median and the slow tail (p95, p99,
// nearest rank) as well as the average. Holds kMax frames; more are counted in the average and
// the worst only.
class FrameTimes {
public:
    static constexpr uint32_t kMax = 4096;
    struct Summary {
        uint32_t frames = 0;
        float seconds = 0, avg = 0, median = 0, p95 = 0, p99 = 0, worst = 0;
        uint32_t over_16 = 0, over_33 = 0;  // frames longer than 16.67 ms (60 fps) and 33.33 ms (30 fps)
    };
    void add(float ms) {
        if (n_ < kMax) t_[n_++] = ms;
        ++frames_;
        sum_ += ms;
        if (ms > worst_) worst_ = ms;
        over_16_ += ms > 1000.f / 60.f;
        over_33_ += ms > 1000.f / 30.f;
    }
    // The frames since the last call; starts over.
    Summary take() {
        Summary s;
        s.frames = frames_;
        s.seconds = sum_ / 1000.f;
        if (frames_) {
            s.avg = sum_ / static_cast<float>(frames_);
            s.worst = worst_;
            std::sort(t_, t_ + n_);
            auto rank = [&](uint32_t pct) {  // nearest rank: the smallest value with pct% at or below it
                uint32_t k = (pct * n_ + 99) / 100;
                return t_[k ? k - 1 : 0];
            };
            s.median = rank(50);
            s.p95 = rank(95);
            s.p99 = rank(99);
            s.over_16 = over_16_;
            s.over_33 = over_33_;
        }
        n_ = frames_ = over_16_ = over_33_ = 0;
        sum_ = worst_ = 0;
        return s;
    }

private:
    float t_[kMax];
    uint32_t n_ = 0, frames_ = 0, over_16_ = 0, over_33_ = 0;
    float sum_ = 0, worst_ = 0;
};

}  // namespace plat

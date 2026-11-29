// Monotonic time and rolling frame statistics.
#pragma once

#include <stdint.h>
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#endif

namespace plat {

#ifdef __vita__
inline uint64_t now_us() { return sceKernelGetProcessTimeWide(); }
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

}  // namespace plat

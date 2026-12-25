// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4: the game's exposure ("tonemap scale"): how bright the scene is shown, by what is in the picture.
// The game's client counts the picture's points by their brightness and brightens or darkens until the brightest
// percent of them lies above 45 % and half of them above 3 %, within the limits the map sets.
// [Bin] client.dll 0x101c51d0 (the steps), 0x101c4eb0 (begins), 0x101c65e0 (wanted), 0x101c5440 (update),
// 0x101c5380 (start), 0x101c7680 (the order), 0x10075270 and server.dll 0x100c1500 (Rule's values).
// The points themselves come from render/exposure_meter.h.
#pragma once

#include <math.h>
#include <stdint.h>

namespace autoexp {

// What env_tonemap_controller sets.
struct Rule {
    float lo = .1f, hi = 8.f;                         // mat_autoexposure_min, _max
    float target = 45.f, bright = 1.f, middle = 3.f;  // SetTonemapPercentTarget, ...PercentBrightPixels, ...MinAvgLum
    float rate = 1.f;                                 // SetTonemapRate: mat_hdr_manual_tonemap_rate
};

constexpr int kSteps = 16;
// Where a step of brightness begins, in linear light: evenly spread for the eye.
inline float edge(int i) { return powf(static_cast<float>(i) / kSteps, 2.5f); }
// Which step a brightness is in.
inline int step_of(float light) {
    const int i = light <= 0.f ? 0 : static_cast<int>(powf(light, .4f) * kSteps);
    return i < kSteps ? i : kSteps - 1;
}

// Where the brightest `percent` of the points begin, 0..1, or -1 without any point. `keep`: a brightness (in %)
// that is good enough when it is in the step found, so that the exposure comes to rest; -1: none.
inline float begins(const uint32_t bins[kSteps], float percent, float keep) {
    uint32_t total = 0;
    for (int i = 0; i < kSteps; ++i) total += bins[i];
    if (!total) return -1.f;
    float seen = 0.f, range = 0.f;
    for (int i = kSteps - 1; i >= 0; --i) {
        const float part = static_cast<float>(bins[i]) / static_cast<float>(total), lo = edge(i), hi = edge(i + 1), need = percent * .01f - seen;
        if (part >= need) {
            if (keep >= 0.f && keep * .01f >= lo && keep * .01f <= hi) return keep * .01f;
            const float at = 1.f - (range + (hi - lo) * need / part);
            return at < lo ? lo : at > hi ? hi : at;
        }
        seen += part;
        range += hi - lo;
    }
    return -1.f;
}

// The exposure this picture asks for, taken at exposure `now`.
inline float wanted(const uint32_t bins[kSteps], float now, const Rule& r) {
    float at = begins(bins, r.bright, r.target);
    if (at < 0.f) at = r.target * .01f;
    float s = r.target * .01f / (at < 1e-4f ? 1e-4f : at);
    const float half = begins(bins, 50.f, -1.f);
    if (half > 0.f && r.middle * .01f / half > s) s = r.middle * .01f / half;
    s *= now;
    if (s > r.hi) s = r.hi;
    if (s < r.lo) s = r.lo;
    return s < .001f ? .001f : s;
}

class Exposure {
public:
    float now() const { return now_; }
    // A map begins.
    void start(const Rule& r) {
        const float m = (r.lo + r.hi) * .5f;
        now_ = goal_ = m > 10.f ? 10.f : m < 1.f ? 1.f : m;
        count_ = 0;
    }
    // Every frame of `dt` seconds. `quick` (the benchmark's views): a twentieth of the way a frame, whatever the
    // time. (Not faster: the picture that is looked at is some frames old, and it would swing.)
    void update(float want, float dt, const Rule& r, bool quick = false) {
        // The mean of the last ten, the oldest and the newest counting most.
        if (count_ < kLast) {
            last_[count_++] = want;
        } else {
            for (int i = 1; i < kLast; ++i) last_[i - 1] = last_[i];
            last_[kLast - 1] = want;
        }
        goal_ = want;
        if (count_ == kLast) {
            float sum = 0.f, all = 0.f;
            for (int i = 0; i < kLast; ++i) {
                const float w = static_cast<float>(i < 5 ? 5 - i : i - 5) * .2f;
                sum += w * last_[i];
                all += w;
            }
            goal_ = sum / all;
            goal_ = goal_ > r.hi ? r.hi : goal_ < r.lo ? r.lo : goal_;
        }
        float rate = r.rate * 2.f;
        if (rate == 0.f || quick) {
            now_ = quick ? now_ + (goal_ - now_) * .05f : goal_;
            return;
        }
        if (now_ > goal_) {  // darker goes up to three times as fast (mat_accelerate_adjust_exposure_down)
            const float fast = 3.f * rate, some = (now_ - goal_) * (fast - rate) * (2.f / 3.f) + rate;
            rate = some < fast ? some : fast;
        }
        // At most 1/64 of the way in a frame. [Ours] counted for 60 frames a second, as a PC draws them.
        const float most = dt * 60.f > 1.f ? dt * 60.f / 64.f : 1.f / 64.f;
        float part = rate * dt;
        part = part > most ? most : part;
        part = part > 1.f ? 1.f : part < 0.f ? 0.f : part;
        now_ += (goal_ - now_) * part;
    }

private:
    static constexpr int kLast = 10;
    float now_ = 1.f, goal_ = 1.f, last_[kLast] = {};
    int count_ = 0;
};

}  // namespace autoexp

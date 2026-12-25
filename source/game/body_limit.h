// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
// v0.67.0 How many dead infected stay on the ground: the client's ragdoll manager.
// [Bin] client.dll 0x10285db0 (every frame), 0x10285660 (one kind's list), 0x10284a40 (out of view), 0x1002d380 (the fade).
// [Data] cfg/splitscreen_off.360.cfg: the console shows 8 of them ("cl_ragdoll_maxcount 8"); the PC's default is 75.
// Until now a body lay there until its slot was needed: after a horde 25 of them were still posed and drawn.
#include <math.h>
#include <stdint.h>

namespace bodies {

enum Kind : uint8_t { Common, Special, Boss, kKinds };
constexpr int kMost = 8;                         // cl_ragdoll_maxcount on the console
constexpr int kMostOf[kKinds] = {45, 9, 3};      // cl_ragdoll_maxcount_generic, _special, _boss
constexpr float kFadePerSecond = 600.f / 255.f;  // g_ragdoll_fadespeed

// Below 30 frames a second (g_ragdoll_max_fps) fewer stay, at 10 (g_ragdoll_min_fps) one of each kind.
struct Rate {
    float fps = 0, share = 1.f;
    void frame(float dt) {
        constexpr float kFast = 30.f, kSlow = 10.f;
        const float now = dt > 0 ? 1.f / dt : 1000.f;
        const bool hitch = fps > 23.f && now < 15.f;  // a single slow frame does not count
        fps = now;
        const float f = now > kFast ? kFast : now < kSlow ? kSlow : now;
        const float want = 1.f - (kFast - f) / (kFast - kSlow);
        share = hitch || f == kFast || want > share ? 1.f : (share + want) * 0.5f;
    }
    int of(int most) const { return fabsf(1.f - share) > 0.01f ? static_cast<int>(lrintf(static_cast<float>(most) * share)) : most; }
};

struct Body {
    Kind kind = Common;
    bool in_view = false, asleep = false;
    uint32_t order = 0;  // of death: the smallest is the oldest
};

// The one that goes this frame (cl__ragdoll_max_remove_per_frame 1), -1: none.
inline int pick(const Body* b, int n, const Rate& r) {
    int count[kKinds] = {};
    for (int i = 0; i < n; ++i) ++count[b[i].kind];
    auto oldest = [&](int kind, bool unseen, bool still) {
        int at = -1;
        for (int i = 0; i < n; ++i)
            if (b[i].kind == kind && (!unseen || !b[i].in_view) && (!still || b[i].asleep) && (at < 0 || b[i].order < b[at].order)) at = i;
        return at;
    };
    // Each kind's own most first, there only bodies that lie still or are out of view; then, with more than kMost
    // altogether, any of them; then no kind may have more than kMost.
    for (int pass = 0; pass < 3; ++pass) {
        if (pass == 1 && n <= r.of(kMost)) return -1;
        for (int k = 0; k < kKinds; ++k) {
            const int most = r.of(pass == 2 ? kMost : kMostOf[k]);
            if (count[k] <= (most > 1 ? most : 1)) continue;
            int i = oldest(k, true, false);
            if (i < 0) i = oldest(k, false, pass == 0);
            if (i >= 0) return i;
        }
    }
    return -1;
}

}  // namespace bodies

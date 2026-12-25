// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.52: env_fade's screen fade (game/screen_fade.h).
#include "game/screen_fade.h"

#include <cmath>
#include <cstdio>

static int failed = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failed;
    }
}
static bool near(float a, float b) { return std::fabs(a - b) < 1e-3f; }

int main() {
    const float black[3] = {0, 0, 0};
    // c1m1's fade_intro: fade in (1) from black, alpha 255, over 2 s.
    fade::Fade f;
    check(fade::alpha(f) == 0, "no fade draws nothing");
    fade::start(f, black, 1.f, 2.f, 2.5f, fade::kIn);
    check(near(fade::alpha(f), 1.f), "a fade-in starts at full alpha");
    fade::update(f, 1.f);
    check(near(fade::alpha(f), 0.5f), "half way through a fade-in");
    fade::update(f, 1.f);
    check(fade::alpha(f) == 0 && f.t < 0, "a fade-in ends clear (its hold time is not used)");
    // c1m1's elevator_fade with the in flag cleared: a fade-out to 100/255 that holds 1 s.
    fade::start(f, black, 100.f / 255.f, 2.f, 1.f, 0);
    check(fade::alpha(f) == 0, "a fade-out starts clear");
    fade::update(f, 1.f);
    check(near(fade::alpha(f), 50.f / 255.f), "half way through a fade-out");
    fade::update(f, 1.5f);
    check(near(fade::alpha(f), 100.f / 255.f), "a fade-out holds");
    fade::update(f, 0.6f);
    check(fade::alpha(f) == 0, "then clears");
    fade::start(f, black, 1.f, 1.f, 0.f, fade::kStayOut);
    fade::update(f, 30.f);
    check(near(fade::alpha(f), 1.f), "stay out keeps the colour up");
    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}

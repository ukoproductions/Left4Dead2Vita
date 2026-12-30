// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 what walking does to the eye and the weapon (source/game/view_motion.h).
#include <cmath>
#include <cstdio>

#include "test.h"
#include "view_motion.h"

TEST(the_eye_goes_up_and_down_with_the_steps) {
    viewmotion::Bob b;
    float lo = 9, hi = -9;
    int ups = 0;
    float was = 0;
    for (int i = 0; i < 240; ++i) {  // 4 s at a run
        const float h = b.step(1.f / 60.f, 220.f, true, false, false);
        lo = std::fmin(lo, h), hi = std::fmax(hi, h);
        if (was <= 0.66f && h > 0.66f) ++ups;
        was = h;
    }
    std::printf("  running: %.2f to %.2f, %d times up in 4 s\n", lo, hi, ups);
    CHECK_NEAR(hi, 2.2f, 0.02f);           // 220 x 0.01, all of it up ...
    CHECK_NEAR(lo, -0.88f, 0.02f);         // ... and 0.3 - 0.7 of it down
    CHECK_EQ(ups, 10);                     // one in 0.4 s
    // In the air it stays; at rest there is none.
    const float h = b.height;
    CHECK_EQ(b.step(1.f / 60.f, 220.f, false, false, false), h);
    CHECK_EQ(b.step(1.f / 60.f, 0.f, true, false, false), 0.f);
    // Ducked it is twice as large for its speed.
    hi = 0;
    for (int i = 0; i < 120; ++i) hi = std::fmax(hi, b.step(1.f / 60.f, 75.f, true, true, false));
    CHECK_NEAR(hi, 1.5f, 0.02f);
    // It ends at 4, whatever the speed.
    hi = 0;
    for (int i = 0; i < 120; ++i) hi = std::fmax(hi, b.step(1.f / 60.f, 900.f, true, false, false));
    CHECK_EQ(hi, 4.f);
}

TEST(the_weapon_is_carried_as_they_walk) {
    viewmotion::Carry c;
    const float still[2] = {0, 0}, run[2] = {0, 220}, walk[2] = {0, 85}, creep[2] = {0, 60};
    float m = c.step_move(0.1f, still, 90, 220, 85, -1, 1);
    CHECK_NEAR(m, 0.f, 1e-6f);
    float t = 0;
    for (; t < 3.f && m < 0.999f; t += 1.f / 60.f) m = c.step_move(1.f / 60.f, run, 90, 220, 85, -1, 1);
    std::printf("  at a run it is out after %.2f s\n", t);
    CHECK_NEAR(t, 1.f, 0.03f);             // one a second out
    for (t = 0; t < 3.f && m > 0.001f; t += 1.f / 60.f) m = c.step_move(1.f / 60.f, still, 90, 220, 85, -1, 1);
    CHECK_NEAR(t, 0.5f, 0.03f);            // two a second back
    for (int i = 0; i < 120; ++i) m = c.step_move(1.f / 60.f, walk, 90, 220, 85, -1, 1);
    CHECK_NEAR(m, 0.5f, 1e-3f);
    for (int i = 0; i < 120; ++i) m = c.step_move(1.f / 60.f, creep, 90, 220, 85, -1, 1);
    CHECK_NEAR(m, 0.f, 1e-3f);             // slower than three quarters of a walk: as at rest
    for (int i = 0; i < 180; ++i) m = c.step_move(1.f / 60.f, run, -90, 220, 85, -1, 1);
    CHECK_NEAR(m, -1.f, 1e-3f);            // backwards
    for (int i = 0; i < 240; ++i) m = c.step_move(1.f / 60.f, run, 0, 220, 85, -1, 1);
    CHECK_NEAR(m, 1.f, 1e-3f);             // sideways is not backwards
    for (int i = 0; i < 240; ++i) m = c.step_move(1.f / 60.f, walk, 90, 85, 85, -1, 1);
    CHECK_NEAR(m, 0.5f, 1e-3f);            // whose run is no faster than a walk
}

TEST(the_weapon_follows_the_eyes) {
    viewmotion::Carry c;
    float a = 0;
    auto look = [&](float pitch, float standing) {
        for (int i = 0; i < 60; ++i) a = c.step_aim(1.f / 60.f, pitch, standing, -1, 1);
        return a;
    };
    CHECK_NEAR(look(0, 1), 0.f, 1e-3f);
    CHECK_NEAR(look(45, 1), 0.5f, 1e-3f);
    CHECK_NEAR(look(-45, 1), -0.5f, 1e-3f);
    CHECK_NEAR(look(45, 0), -0.5f, 1e-3f);   // ducked: as if they looked up
    CHECK_NEAR(look(-45, 0), -0.5f, 1e-3f);
    CHECK_NEAR(look(45, 0.5f), 0.f, 1e-3f);  // half way down
    CHECK_NEAR(look(89, 1), 89.f / 90.f, 1e-3f);
    c = viewmotion::Carry();
    CHECK_NEAR(c.step_aim(0.05f, 90, 1, -1, 1), 0.5f, 1e-4f);  // ten a second
}

TEST_MAIN()

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0: the screen shake (game/screen_shake.h).
#include "game/screen_shake.h"

#include "test.h"

using namespace shake;

static const float kAt[3] = {0, 0, 0};

TEST(weaker_with_distance) {
    const float near[3] = {250, 0, 0}, far[3] = {0, 1001, 0};
    CHECK(std::fabs(felt(kAt, near, 12, 1000) - 9.f) < 1e-4f);
    CHECK(felt(kAt, far, 12, 1000) < 0);
    CHECK(felt(kAt, far, 12, 0) == 12.f);                      // radius 0: everywhere
    CHECK(felt(kAt, kAt, 50, 750) == kMostAmplitude);          // a pipe bomb's 50 counts as 16
    CHECK(std::fabs(felt(kAt, near, 50, 500) - 8.f) < 1e-4f);  // held to 16 first, then the distance
}

TEST(moves_the_view_and_ends) {
    View v;
    v.update(0.016f);
    CHECK(v.offset()[0] == 0 && v.roll() == 0);
    v.command(Command::Start, 8, 2.5f, 1);
    float most = 0, roll = 0, late = 0;
    for (int i = 0; i < 59; ++i) {
        v.update(1.f / 60.f);
        for (int a = 0; a < 3; ++a) {
            const float o = std::fabs(v.offset()[a]);
            CHECK(o <= 8.f);
            if (o > most) most = o;
            if (i >= 54 && o > late) late = o;
        }
        CHECK(std::fabs(v.roll()) <= 2.f);
        roll = std::fmax(roll, std::fabs(v.roll()));
    }
    CHECK(most > 0.5f && roll > 0.05f);
    CHECK(late < 0.1f);  // the square of what is left: 1 % at a tenth of it
    for (int i = 0; i < 3; ++i) v.update(1.f / 60.f);
    CHECK(v.count() == 0 && v.offset()[1] == 0 && v.roll() == 0);
}

TEST(commands) {
    View v;
    v.command(Command::Amplitude, 4, 0, 0);  // none to change
    CHECK(v.count() == 0);
    for (int i = 0; i < kMost + 4; ++i) v.command(Command::Start, 1, 10, 5);
    CHECK(v.count() == kMost);
    v.command(Command::Stop, 0, 0, 0);
    v.update(0.016f);
    CHECK(v.count() == 0);
    v.command(Command::Start, 1, 10, 5);
    v.command(Command::Amplitude, 0, 0, 0);  // no strength left: gone at the next frame
    v.update(0.016f);
    CHECK(v.count() == 0);
}

TEST_MAIN()

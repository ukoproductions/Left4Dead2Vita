// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0: when blood spreads under a survivor (game/blood_pool.h).
#include "game/blood_pool.h"

#include "test.h"

using namespace blood;

static const float kRest[3] = {0, 0, 0};

TEST(down_once_after_a_second_and_a_half) {
    Body b;
    CHECK(due(b, false, false, kRest, 0.1f) == Pool::None);
    int n = 0;
    float at = 0;
    for (int i = 1; i <= 60; ++i)
        if (due(b, true, false, kRest, 0.07f) == Pool::Down) ++n, at = 0.07f * static_cast<float>(i);
    CHECK(n == 1);
    CHECK(at > 1.5f && at < 1.6f);
    // Up again and down again: once more.
    due(b, false, false, kRest, 0.1f);
    n = 0;
    for (int i = 0; i < 60; ++i) n += due(b, true, false, kRest, 0.1f) == Pool::Down;
    CHECK(n == 1);
}

TEST(not_while_moving) {
    Body b;
    const float slide[3] = {8, 8, 0}, slow[3] = {5, 5, 5};
    due(b, false, false, kRest, 0.1f);
    for (int i = 0; i < 60; ++i) CHECK(due(b, true, false, slide, 0.1f) == Pool::None);
    CHECK(due(b, true, false, slow, 0.1f) == Pool::Down);
}

TEST(killed_at_once_and_only_then) {
    Body b;
    CHECK(due(b, false, true, kRest, 0.1f) == Pool::None);  // dead before it was seen
    due(b, false, false, kRest, 0.1f);
    CHECK(due(b, false, true, kRest, 0.1f) == Pool::Dead);
    CHECK(due(b, false, true, kRest, 0.1f) == Pool::None);
    due(b, false, false, kRest, 0.1f);
    const float flung[3] = {0, 0, 200}, falling[3] = {0, 0, -300};
    CHECK(due(b, false, true, flung, 0.1f) == Pool::None);
    due(b, false, false, kRest, 0.1f);
    CHECK(due(b, false, true, falling, 0.1f) == Pool::Dead);
}

TEST(lies_on_the_floor) {
    const float flat[3] = {0, 0, 1};
    float a[3][3];
    axes(flat, a);
    CHECK(std::fabs(a[0][1] - 1) < 1e-5f && std::fabs(a[2][2] - 1) < 1e-5f && std::fabs(a[1][0] + 1) < 1e-5f);
    // A slope along y: the up axis is the floor's normal.
    const float s[3] = {0, -0.6f, 0.8f};
    axes(s, a);
    for (int k = 0; k < 3; ++k) CHECK(std::fabs(a[2][k] - s[k]) < 1e-5f);
}

TEST_MAIN()

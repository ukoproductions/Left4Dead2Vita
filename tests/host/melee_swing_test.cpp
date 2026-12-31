// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 a melee weapon's swing (source/game/melee_swing.h) and the blood it throws on the picture (splatter.h).
#include <cmath>
#include <cstdio>

#include "melee_swing.h"
#include "splatter.h"
#include "test.h"

using swing::Side;

TEST(sides_by_name) {
    CHECK(swing::side("E") == Side::E && swing::side("sw") == Side::SW && swing::side("N") == Side::N);
    CHECK(swing::side("") == Side::None && swing::side(nullptr) == Side::None && swing::side("X") == Side::None);
    CHECK(swing::pitch_of(Side::NE) == -45.f && swing::pitch_of(Side::S) == 45.f && swing::pitch_of(Side::W) == 0.f);
    CHECK(swing::yaw_of(Side::E) == -45.f && swing::yaw_of(Side::NW) == 45.f && swing::yaw_of(Side::N) == 0.f);
}

// From right to left: every direction between the two sides is swept, in order, level, and nothing before or after.
TEST(sweeps_from_side_to_side) {
    for (float dt : {1.f / 60.f, 1.f / 30.f, 0.05f}) {
        swing::Swing s;
        s.begin(Side::E, Side::W, 0.10f, 0.34f);
        CHECK(s.half() == 4.f);
        float before = -1000.f, first = 0, last = 0;
        int n = 0, frames = 0;
        while (s.on && frames < 1000) {
            float d[swing::kSweeps][3];
            const int k = s.step(dt, 0.f, 90.f, d);
            ++frames;
            if (s.t < 0.10f) CHECK_EQ(k, 0);
            for (int i = 0; i < k; ++i) {
                CHECK_NEAR(d[i][0] * d[i][0] + d[i][1] * d[i][1] + d[i][2] * d[i][2], 1.f, 1e-4f);
                CHECK_NEAR(d[i][2], 0.f, 1e-5f);
                const float yaw = atan2f(d[i][1], d[i][0]) * 180.f / 3.14159265f;
                CHECK(yaw >= before - 0.01f);
                before = yaw;
                if (!n++) first = yaw;
                last = yaw;
            }
        }
        CHECK(!s.on && frames < 40);
        CHECK(first < 90.f - 45.f + 25.f && first >= 90.f - 45.f - 0.01f);
        CHECK_NEAR(last, 90.f + 45.f, 0.01f);
    }
}

TEST(up_and_down_is_wider) {
    swing::Swing s;
    s.begin(Side::N, Side::S, 0.f, 0.2f);
    CHECK(s.half() == 16.f);
    float d[swing::kSweeps][3], first = 0, last = 0;
    for (int f = 0; s.on && f < 100; ++f) {
        const int k = s.step(1.f / 60.f, 0.f, 0.f, d);
        if (k && first == 0) first = d[0][2];
        if (k) last = d[k - 1][2];
    }
    CHECK(first > 0.5f && last < -0.7f);  // from above to below
}

TEST(each_once) {
    swing::Swing s;
    s.begin(Side::E, Side::W, 0.f, 0.2f);
    CHECK(!s.has(7));
    s.meet(7);
    CHECK(s.has(7) && !s.has(8));
    for (uint32_t k = 0; k < 100; ++k) s.meet(100 + k);  // no more than it holds
    CHECK(s.met_n == swing::kMost);
}

TEST(what_it_takes) {
    CHECK(swing::damage_to(special::Class::None, 50.f, 50.f) == 50.f);
    CHECK(swing::damage_to(special::Class::Hunter, 250.f, 250.f) == 250.f);
    CHECK(swing::damage_to(special::Class::Charger, 600.f, 600.f) == 390.f);
    CHECK(swing::damage_to(special::Class::Witch, 1000.f, 1000.f) == 250.f);
    CHECK(swing::damage_to(special::Class::Tank, 100.f, 4000.f) == 200.f);  // twenty swings
}

TEST(meets_a_box) {
    const float a[3] = {0, 0, 0}, d[3] = {100, 0, 0}, lo[3] = {50, -5, -5}, hi[3] = {60, 5, 5};
    CHECK_NEAR(swing::meets(a, d, 0.f, lo, hi), 0.5f, 1e-5f);
    CHECK_NEAR(swing::meets(a, d, 10.f, lo, hi), 0.4f, 1e-5f);
    const float aside[3] = {0, 12, 0};
    CHECK(swing::meets(aside, d, 0.f, lo, hi) > 1.f);
    CHECK(swing::meets(aside, d, 8.f, lo, hi) <= 1.f);
    const float in[3] = {55, 0, 0};
    CHECK(swing::meets(in, d, 0.f, lo, hi) == 0.f);
}

TEST(splatter_waits_its_time) {
    splatter::Queue q;
    splatter::Kind k = splatter::Kind::kCount;
    q.near_hit(150.f);  // too far
    CHECK_EQ(q.step(0.016f, &k), 0);
    q.near_hit(50.f), q.near_hit(50.f), q.near_hit(99.f);  // a shell's pellets: one lot of three
    float t = 0;
    int n = 0;
    while (!n && t < 1.f) t += 0.016f, n = q.step(0.016f, &k);
    CHECK_EQ(n, 3);
    CHECK(k == splatter::Kind::Blood && t > 0.23f && t < 0.28f);
    q.add(splatter::Kind::Slash, 1);
    t = 0, n = 0;
    while (!n && t < 1.f) t += 0.016f, n = q.step(0.016f, &k);
    CHECK(n == 1 && k == splatter::Kind::Slash && t < 0.13f);
    q.sawed(0.f), q.sawed(0.f);  // no more than every half second
    int all = 0;
    for (int f = 0; f < 60; ++f) all += q.step(0.016f, &k);
    CHECK_EQ(all, 2);
    for (int f = 0; f < 100; ++f) q.add(splatter::Kind::Club, 1), q.step(0.f, &k);  // no more than wait
    for (all = 0, t = 0; t < 1.f; t += 0.016f) all += q.step(0.016f, &k);
    CHECK_EQ(all, splatter::kWaiting);
}

TEST_MAIN()

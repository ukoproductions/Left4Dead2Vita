// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.3 the red marks that say where a hit came from (source/game/hit_marks.h).
#include <cmath>
#include <cstdio>
#include <cstring>

#include "hit_marks.h"
#include "test.h"

using namespace hitmark;

namespace {

constexpr float kStill[3] = {0, 0, 0};

View looking(float yaw, float pitch) {
    View v;
    v.eye[2] = 62.f;
    v.yaw = yaw;
    v.pitch = pitch;
    return v;
}

// One infected standing at `at` (its feet).
struct One {
    float at[3] = {0, 0, 0};
    bool here = true;
    Finder find() {
        return [this](const dmg::By& by, float out[3]) {
            if (by.kind != dmg::By::Kind::Infected || !here) return false;
            memcpy(out, at, 12);
            out[2] += 62.f;
            return true;
        };
    }
};

// Where the mark for an attacker in that direction (degrees to the left of the look) stands round the
// middle, `after` seconds later: degrees clockwise from the top.
float stands(float left, float pitch, double after, float* radius = nullptr, Quad* out = nullptr, float amount = 5.f) {
    const View v = looking(30.f, pitch);
    One z;
    const float a = (30.f + left) * 3.14159265f / 180.f;
    z.at[0] = 50.f * cosf(a), z.at[1] = 50.f * sinf(a);
    Marks m;
    m.hit(amount, dmg::By::infected(7), z.find(), v, 10.0, kStill);
    Quad q[4];
    const int n = m.draw(z.find(), v, 10.0 + after, q, 4);
    if (n != 1) return -1000.f;
    const float x = q[0].x + q[0].w * 0.5f - 480.f, y = q[0].y + q[0].h * 0.5f - 272.f;
    if (radius) *radius = sqrtf(x * x + y * y);
    if (out) *out = q[0];
    return atan2f(x, -y) * 180.f / 3.14159265f;
}

}  // namespace

TEST(a_mark_stands_where_the_attacker_is) {
    printf("  front %.0f, right %.0f, behind %.0f, left %.0f degrees\n", static_cast<double>(stands(0, 0, 0.5)), static_cast<double>(stands(-90, 0, 0.5)),
           static_cast<double>(stands(180, 0, 0.5)), static_cast<double>(stands(90, 0, 0.5)));
    CHECK(fabsf(stands(0, 0, 0.5)) < 2.f);           // in front: at the top
    CHECK(fabsf(fabsf(stands(180, 0, 0.5)) - 180.f) < 2.f);  // behind: at the bottom
    const float right = stands(-90, 0, 0.5), left = stands(90, 0, 0.5);
    CHECK(right > 45.f && right < 135.f && left < -45.f && left > -135.f);
    CHECK(fabsf(right + left) < 3.f);                // the same on both sides
    CHECK(stands(-45, 0, 0.5) > 0.f && stands(-45, 0, 0.5) < right);
    CHECK(stands(-135, 0, 0.5) > right && stands(-135, 0, 0.5) < 180.f);
}

TEST(a_mark_slides_in_and_fades) {
    float r = 0;
    Quad q;
    stands(0, 0, 0.0, &r, &q);
    CHECK(fabsf(r - 136.f) <= 1.5f && q.alpha == 1.f);  // 120 of 480 on a screen 544 high
    stands(0, 0, 0.05, &r);
    CHECK(fabsf(r - 113.f) <= 1.5f);
    stands(0, 0, 0.1, &r);
    CHECK(fabsf(r - 90.f) <= 1.5f);
    stands(0, 0, 1.39, &r, &q);
    CHECK(q.alpha == 1.f && fabsf(r - 90.f) <= 1.5f);
    stands(0, 0, 1.7, &r, &q);
    CHECK(fabsf(q.alpha - 0.5f) < 0.01f);
    CHECK(stands(0, 0, 2.0) == -1000.f);  // over
}

TEST(a_harder_hit_makes_a_larger_mark) {
    Quad small, large, most;
    stands(0, 0, 0.5, nullptr, &small, 0.f);
    stands(0, 0, 0.5, nullptr, &large, 50.f);
    stands(0, 0, 0.5, nullptr, &most, 1000.f);
    CHECK(small.w == 44.f && small.h == 34.f);
    CHECK(large.w == 66.f && large.h == 50.f);
    CHECK(most.w == 90.f && most.h == 68.f);
}

TEST(one_mark_for_each_attacker_and_it_follows) {
    View v = looking(0, 0);
    One z;
    z.at[0] = 50.f;
    Marks m;
    Quad q[8];
    m.hit(20.f, dmg::By::infected(7), z.find(), v, 1.0, kStill);
    m.hit(5.f, dmg::By::infected(7), z.find(), v, 2.0, kStill);  // again: as new, as large as before
    CHECK(m.count() == 1);
    CHECK(m.draw(z.find(), v, 3.5, q, 8) == 1);
    CHECK(q[0].w > 50.f);
    const float x = q[0].x;
    z.at[0] = 0, z.at[1] = -50.f;  // it walks round to the right
    CHECK(m.draw(z.find(), v, 3.6, q, 8) == 1 && q[0].x > x + 40.f);
    const float there = q[0].x;
    z.here = false;  // it is gone: the mark stays where it was
    CHECK(m.draw(z.find(), v, 3.7, q, 8) == 1 && q[0].x == there);
    m.hit(5.f, dmg::By::infected(8), z.find(), v, 3.7, kStill);
    CHECK(m.count() == 2);
    CHECK(m.draw(z.find(), v, 4.5, q, 8) == 1);  // the first is over
    for (int k = 0; k < 200; ++k) m.hit(1.f, dmg::By(), z.find(), v, 5.0, kStill);  // nobody known: each its own
    CHECK(m.count() == kMost);
    CHECK(m.draw(z.find(), v, 5.1, q, 8) == 8);
    CHECK(m.draw(z.find(), v, 9.0, q, 8) == 0 && m.count() == 0);
}

TEST(whatever_way_the_player_looks_the_numbers_hold) {
    for (float pitch = -89.f; pitch <= 89.f; pitch += 8.9f)
        for (float left = -180.f; left <= 180.f; left += 15.f) {
            float r = 0;
            Quad q;
            const float a = stands(left, pitch, 0.5, &r, &q);
            CHECK(std::isfinite(a) && a > -999.f && fabsf(r - 90.f) <= 2.f && std::isfinite(q.angle));
        }
    // Nearly straight up: the ground's directions decide.
    float x, y, turn;
    const float back[3] = {-1.f, 0, 0};
    place(back, 90.f, looking(0, -89.9f), &x, &y, &turn);
    CHECK(std::isfinite(x) && std::isfinite(y) && y > 272.f);
}

TEST_MAIN()

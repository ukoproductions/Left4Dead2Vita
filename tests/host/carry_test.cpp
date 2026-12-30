// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 what a survivor carries: where it is taken (game/carry.h), and how it flies, lies and goes along with
// what it lies on (game/tossed.h).
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "box_map.h"
#include "carry.h"
#include "collision.h"
#include "test.h"
#include "tossed.h"

namespace {
bool open_line(void*, const float*, const float*) { return true; }
bool shut_line(void*, const float*, const float*) { return false; }
}  // namespace

TEST(who_takes_the_cola_and_who_the_cans) {
    CHECK(carry::rule("weapon_cola_bottles") == &carry::kCola);
    CHECK(carry::rule("weapon_gascan") == &carry::kGasCan);
    CHECK(!carry::rule("weapon_propanetank"));
    CHECK(carry::takes(2, carry::kCola) && !carry::takes(2, carry::kGasCan));
    CHECK(carry::takes(1, carry::kGasCan) && !carry::takes(1, carry::kCola));
    CHECK(carry::takes(0, carry::kGasCan) && !carry::takes(0, carry::kCola));  // the scavenge maps' targets
    CHECK(carry::takes(3, carry::kGasCan) && carry::takes(3, carry::kCola));
}

// Whitaker's shop (c1m2_streets): as near as one gets, looking straight at the door, the slot is off to the side.
TEST(the_cola_is_taken_from_beside_the_slot) {
    carry::Target t[2];
    t[0].entity = 352, t[0].spawnflags = 2;
    t[0].at[0] = -5372, t[0].at[1] = -1980, t[0].at[2] = 669;
    t[1] = t[0], t[1].entity = 7, t[1].spawnflags = 1;  // (one for cans in the same place)
    const float north[3] = {0, 1, 0}, south[3] = {0, -1, 0};
    const float eye[3] = {-5345, -1992, 678};
    CHECK_EQ(carry::find(carry::kCola, eye, north, t, 2, open_line, nullptr), 0);
    CHECK_EQ(carry::find(carry::kCola, eye, south, t, 2, open_line, nullptr), -1);
    CHECK_EQ(carry::find(carry::kCola, eye, north, t, 2, shut_line, nullptr), -1);
    CHECK_EQ(carry::find(carry::kGasCan, eye, north, t, 2, open_line, nullptr), 1);
    const float far_[3] = {-5372, -2060, 669}, near_[3] = {-5372, -2054, 669};  // 80 and 74 units
    CHECK_EQ(carry::find(carry::kCola, far_, north, t, 1, open_line, nullptr), -1);
    CHECK_EQ(carry::find(carry::kCola, near_, north, t, 1, open_line, nullptr), 0);
    // Of two in reach the one nearer to the middle of the view.
    carry::Target two[2] = {t[0], t[0]};
    two[1].at[0] = -5345;
    CHECK_EQ(carry::find(carry::kCola, eye, north, two, 2, open_line, nullptr), 1);
}

TEST(how_hard_a_prop_is_thrown) {
    CHECK_NEAR(carry::throw_speed(20.f), 400.f, 0.01f);   // a propane tank: 2000 x 4 / 20
    CHECK_NEAR(carry::throw_speed(10.f), 558.6f, 0.1f);   // the gnome
    CHECK_NEAR(carry::throw_speed(0.5f), 2000.f, 0.1f);
    CHECK(carry::tossed("weapon_cola_bottles") && carry::tossed("weapon_gascan") && !carry::tossed("weapon_gnome"));
    const float eye[3] = {0, 0, 62}, dir[3] = {1, 0, 0}, lo[3] = {-6, -4, 0}, hi[3] = {6, 4, 20};
    float at[3];
    carry::prop_start(eye, dir, lo, hi, nullptr, nullptr, at);
    CHECK_NEAR(at[0], 20.f, 1e-3f);
    CHECK_NEAR(at[2], 52.f, 1e-3f);  // its middle at the eye's height
    carry::prop_start(eye, dir, lo, hi, [](void*, const float*, const float*) { return 0.5f; }, nullptr, at);
    CHECK_NEAR(at[0], 4.f, 1e-3f);   // a wall 10 units off: back by its half width
}

namespace {
// Lets one go at `pos` with `vel`; the seconds until it lies, or -1.
float fly(const coll::World& w, tossed::Fall& f, float pos[3], const float vel[3], float dt, float most = 15.f) {
    f = tossed::Fall();
    f.flying = true;
    memcpy(f.vel, vel, sizeof f.vel);
    memcpy(f.quiet_at, pos, sizeof f.quiet_at);
    for (float t = 0; t < most; t += dt)
        if (tossed::step(f, pos, dt, 800.f, true, w).rest) return t;
    return -1;
}
}  // namespace

// Thrown from all over a room with a table, a step and corners it always comes to rest on something.
TEST(what_is_thrown_comes_to_rest) {
    BoxMap m;
    m.box(-300, -300, -64, 300, 300, 0);
    m.box(-300, -300, 0, -284, 300, 200), m.box(284, -300, 0, 300, 300, 200);
    m.box(-300, -300, 0, 300, -284, 200), m.box(-300, 284, 0, 300, 300, 200);
    m.box(-40, -40, 30, 40, 40, 34);      // a table's top
    m.box(200, 200, 0, 284, 284, 9);      // a step in a corner
    m.box(-284, -284, 0, -276, -270, 3);  // a strip as wide as the thing itself
    coll::World w;
    w.init(m.view());
    int n = 0, never = 0, high = 0;
    float longest = 0;
    for (int yaw = 0; yaw < 360; yaw += 7)
        for (int p = -60; p <= 80; p += 14)
            for (float dt : {1.f / 60.f, 1.f / 30.f, 0.1f}) {
                const float y = yaw / 57.29578f, r = p / 57.29578f;
                const float vel[3] = {cosf(r) * cosf(y) * 400.f, cosf(r) * sinf(y) * 400.f, -sinf(r) * 400.f};
                float pos[3] = {100, -60, 60};
                tossed::Fall f;
                const float t = fly(w, f, pos, vel, dt);
                ++n;
                if (t < 0) ++never;
                longest = fmaxf(longest, t);
                if (pos[2] > 40.f || pos[2] < 0) ++high;
            }
    std::printf("  %d throws: %d never lie still, the longest took %.1f s\n", n, never, longest);
    CHECK_EQ(never, 0);
    CHECK_EQ(high, 0);
}

// Put down on a lift it goes up with it; put down in the air it falls; and when its support goes it falls on.
TEST(it_goes_with_what_it_lies_on) {
    BoxMap m;
    m.box(-300, -300, -64, 300, 300, 0);
    const float lo[3] = {-50, -50, 0}, hi[3] = {50, 50, 16};
    m.entity("\"classname\" \"func_movelinear\"\n\"origin\" \"0 0 8\"\n", lo, hi);
    coll::World w;
    w.init(m.view());
    CHECK_EQ(w.model_count(), 1u);
    float xf[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    w.set_model(0, xf, true);
    float pos[3] = {10, 10, 16};
    tossed::Fall f;
    f.look = true;
    CHECK(tossed::rest(f, pos, w));
    CHECK_EQ(f.on, 0);
    for (int i = 1; i <= 60; ++i) {
        xf[11] = i * 2.f;
        w.set_model(0, xf, true);
        CHECK(tossed::rest(f, pos, w));
    }
    CHECK_NEAR(pos[2], 136.f, 0.01f);
    // It is taken away.
    w.set_model(0, xf, false);
    CHECK(!tossed::rest(f, pos, w) && f.flying);
    const float still[3] = {0, 0, 0};
    CHECK(fly(w, f, pos, still, 1.f / 60.f) > 0);
    CHECK_NEAR(pos[2], 2.f, 0.1f);
    CHECK_EQ(f.on, -1);
    // Let go in the air.
    float high[3] = {200, 200, 90};
    tossed::Fall g;
    g.look = true;
    CHECK(!tossed::rest(g, high, w) && g.flying);
    // On the floor it stays where it was put.
    float low[3] = {200, 200, 0};
    tossed::Fall s;
    s.look = true;
    CHECK(tossed::rest(s, low, w) && !s.flying && s.on == -1);
    CHECK_EQ(low[2], 0.f);
}

// v1.0.6 what the dead had goes behind them, whichever way they looked.
TEST(what_the_dead_had_falls_behind_them) {
    const float eye[3] = {100, 200, 62}, middle[3] = {100, 200, 36};
    float from[3], to[3];
    carry::dead_toss(eye, middle, 90.f, from, to);
    CHECK_NEAR(from[0], 100.f, 1e-3f);
    CHECK_NEAR(from[1], 200.f, 1e-3f);
    CHECK_NEAR(from[2], 50.f, 1e-3f);
    CHECK_NEAR(to[0], 100.f, 1e-3f);
    CHECK_NEAR(to[1], 152.f, 1e-3f);
    CHECK_NEAR(to[2], 36.f, 1e-3f);
}

TEST_MAIN()

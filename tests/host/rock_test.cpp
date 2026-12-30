// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 the Tank's rock (source/game/rock.h).
#include <cmath>
#include <cstdio>
#include <cstring>

#include "box_map.h"
#include "collision.h"
#include "rock.h"
#include "test.h"

namespace {

constexpr float kDt = 1.f / 30.f;
const float kStill[3] = {0, 0, 0};

struct Flight {
    rock::Rock r;
    rock::Event end;
    float t = 0, nearest = 1e9f;
};

// He stands at the origin with the rock 110 over his feet and throws it at the first of them.
Flight throw_at(const coll::World& w, rock::Body* team, int n, const float vel[3] = kStill, float miss = rock::kNoMiss, float radius = rock::kRadius) {
    Flight f;
    const float hand[3] = {20, 0, 110}, middle[3] = {0, 0, 36}, eye[3] = {0, 0, 62}, ang[3] = {0, 0, 0};
    float* c = team[0].centre;
    float at[3], look[3];
    rock::aim(eye, c, vel, std::sqrt(c[0] * c[0] + c[1] * c[1]), miss, at);
    float l = 0;
    for (int k = 0; k < 3; ++k) look[k] = at[k] - eye[k], l += look[k] * look[k];
    for (float& v : look) v /= std::sqrt(l);
    rock::launch(&f.r, hand, middle, ang, look, kStill, 0.75f, w);
    for (; f.t < 10.f; f.t += kDt) {
        for (int k = 0; k < 3; ++k) c[k] += vel[k] * kDt;
        rock::fly(&f.r, kDt, 800.f, radius, w, team, n, false, &f.end);
        const float d[3] = {f.r.pos[0] - c[0], f.r.pos[1] - c[1], f.r.pos[2] - c[2]};
        f.nearest = std::fmin(f.nearest, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        if (f.end.stops) break;
    }
    return f;
}

rock::Body man(float x, float y, int slot = 0) {
    rock::Body b;
    b.centre[0] = x, b.centre[1] = y, b.centre[2] = 36.f;
    b.slot = slot;
    return b;
}

}  // namespace

TEST(he_aims_ahead_and_higher_the_farther_they_are) {
    const float eye[3] = {0, 0, 62}, c[3] = {800, 0, 36}, run[3] = {0, 200, 50};
    float at[3];
    rock::aim(eye, c, kStill, 800.f, rock::kNoMiss, at);
    CHECK_NEAR(at[0], 800.f, 0.01f);
    CHECK_NEAR(at[2], 36.f + 800.f * std::tan(8.f * 3.14159265f / 180.f), 0.1f);  // 0.01 degrees a unit
    rock::aim(eye, c, run, 800.f, rock::kNoMiss, at);
    CHECK_NEAR(at[1], 200.f * 1.5f, 0.01f);  // the second it flies, and half a second
    CHECK_NEAR(at[2], 36.f + 800.f * std::tan(8.f * 3.14159265f / 180.f), 0.1f);  // not upwards
    rock::aim(eye, c, kStill, 4000.f, rock::kNoMiss, at);
    CHECK_NEAR(at[2], 36.f + 4000.f * std::tan(30.f * 3.14159265f / 180.f), 0.5f);
    // Easy: a hundred units past them, round the line there, and no lead.
    for (float miss : {0.f, 0.7f, -1.5f}) {
        rock::aim(eye, c, run, 800.f, miss, at);
        const float d[3] = {at[0] - c[0], at[1] - c[1], at[2] - 800.f * std::tan(8.f * 3.14159265f / 180.f) - c[2]};
        CHECK_NEAR(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), 100.f, 0.1f);
        CHECK_NEAR(d[0] * 800.f + d[2] * -26.f, 0.f, 1.f);  // square to the line
    }
}

TEST(a_rock_hits_who_stands_there_and_who_runs) {
    BoxMap m;
    m.box(-4000, -4000, -16, 4000, 4000, 0);
    coll::World w;
    w.init(m.view());
    for (float away : {300.f, 700.f, 1000.f}) {
        rock::Body b = man(away, 0);
        const Flight f = throw_at(w, &b, 1);
        std::printf("  %.0f away: after %.2f s, body %d, %.0f from their middle\n", away, f.t, f.end.body, f.nearest);
        CHECK(f.end.stops && f.end.body == 0 && f.end.hurts);
        CHECK(f.nearest <= 100.f);
        CHECK(f.t > away / 800.f - 0.25f && f.t < away / 800.f + 0.1f);
    }
    rock::Body far = man(1200, 0);  // the game's numbers: it falls short, to their feet
    const Flight g = throw_at(w, &far, 1);
    std::printf("  1200 away: it lands %.0f from their middle\n", g.nearest);
    CHECK(g.end.stops && g.end.body < 0 && g.nearest < 125.f);
    // Running across: half a second of what he leads by is too much for one who runs on.
    rock::Body b = man(700, 0);
    const float run[3] = {0, 220, 0};
    const Flight f = throw_at(w, &b, 1, run);
    std::printf("  running across at 220: %s, %.0f at the nearest\n", f.end.body == 0 ? "hit" : "missed", f.nearest);
    CHECK_NEAR(f.nearest, 110.f, 25.f);
}

TEST(a_rock_does_not_reach_round_a_wall) {
    BoxMap m;
    m.box(-4000, -4000, -16, 4000, 4000, 0);
    m.box(300, -40, 0, 700, -24, 512);  // 24 beside its way
    coll::World w;
    w.init(m.view());
    rock::Body team[2] = {man(700, 0), man(500, -70, 1)};  // the second stands behind the wall, near its way
    const Flight f = throw_at(w, team, 2);
    CHECK(f.end.body != 1);
    team[1] = man(500, 70, 1);  // ... and here in the open
    const Flight g = throw_at(w, team, 2);
    CHECK(g.end.body == 1 && g.end.hurts);
    team[1].sheltered = true;  // in a saferoom
    team[0] = man(700, 0);
    CHECK(throw_at(w, team, 2).end.body != 1);
    team[1].sheltered = false;
    team[1].down = true;       // down: only when it runs into them, and not hurt
    team[0] = man(700, 0);
    CHECK(throw_at(w, team, 2).end.body != 1);
    team[1] = man(500, 0, 1);
    team[1].down = true;
    team[0] = man(700, 0);
    team[1].centre[2] = 90.f;
    const Flight h = throw_at(w, team, 2);
    CHECK(h.end.stops && h.end.body == 1 && !h.end.hurts);
}

TEST(a_rock_falls_slowly_grows_and_bursts_on_the_world) {
    BoxMap m;
    m.box(-9000, -4000, -16, 9000, 4000, 0);
    coll::World w;
    w.init(m.view());
    rock::Rock r;
    const float hand[3] = {0, 0, 1000}, look[3] = {1, 0, 0}, ang[3] = {0, 0, 0};
    rock::launch(&r, hand, hand, ang, look, kStill, 0.5f, w);
    CHECK_NEAR(rock::half(r.age), 4.f, 0.001f);
    CHECK(!rock::can_be_shot(r));
    rock::Event ev;
    float t = 0;
    for (; t < 1.f - kDt * 0.5f; t += kDt) rock::fly(&r, kDt, 800.f, 100.f, w, nullptr, 0, false, &ev);
    CHECK_NEAR(r.pos[0], 800.f, 1.f);
    CHECK_NEAR(r.pos[2], 1000.f - 160.f, 1.f);  // 0.4 of 800
    CHECK_NEAR(r.ang[0], 60.f, 0.5f);
    CHECK_NEAR(rock::half(r.age), 16.f, 0.001f);
    CHECK(rock::can_be_shot(r));
    const float a[3] = {800, -200, 850}, b[3] = {800, 200, 850}, c[3] = {800, -200, 870}, d[3] = {800, 200, 870};
    CHECK_NEAR(rock::ray(r, a, b), 184.f / 400.f, 0.01f);
    CHECK(rock::ray(r, c, d) > 1.f);
    for (; t < 10.f && !ev.stops; t += kDt) rock::fly(&r, kDt, 800.f, 100.f, w, nullptr, 0, false, &ev);
    CHECK(ev.stops && ev.body < 0 && ev.model < 0);
    CHECK_NEAR(r.pos[2], 16.f, 0.5f);
    CHECK_NEAR(t, std::sqrt(2.f * 984.f / 320.f), 0.08f);
}

TEST(a_wall_keeps_it_on_his_side) {
    BoxMap m;
    m.box(-4000, -4000, -16, 4000, 4000, 0);
    m.box(40, -4000, 0, 56, 4000, 512);
    coll::World w;
    w.init(m.view());
    const float middle[3] = {0, 0, 36}, hand[3] = {90, 0, 100}, look[3] = {1, 0, 0}, ang[3] = {0, 0, 0};
    rock::Rock r;
    rock::launch(&r, hand, middle, ang, look, kStill, 0.f, w);
    CHECK(r.pos[0] < 40.f);
    rock::Event ev;
    rock::fly(&r, kDt, 800.f, 100.f, w, nullptr, 0, false, &ev);
    CHECK(ev.stops && r.pos[0] < 40.f);
}

TEST(a_maps_launcher_lands_on_its_target) {
    BoxMap m;
    m.box(-9000, -9000, -2016, 9000, 9000, -2000);
    coll::World w;
    w.init(m.view());
    const float from[3] = {0, 0, 500}, dir[3] = {1, 0, 0};
    for (float away : {400.f, 900.f}) {
        const float to[3] = {away, 100, 300};
        rock::Rock r;
        rock::launch_at(&r, from, to, dir, 800.f, 0.f);
        rock::Event ev;
        float best = 1e9f;
        for (float t = 0; t < 3.f; t += kDt / 4) {
            rock::fly(&r, kDt / 4, 800.f, 100.f, w, nullptr, 0, false, &ev);
            const float d[3] = {r.pos[0] - to[0], r.pos[1] - to[1], r.pos[2] - to[2]};
            best = std::fmin(best, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        }
        std::printf("  a launcher at %.0f: %.0f past its target at the nearest\n", away, best);
        CHECK(best < 90.f);  // [Bin] its sum leaves the climb out of the level speed: it falls short, by the more the farther
    }
}

TEST_MAIN()

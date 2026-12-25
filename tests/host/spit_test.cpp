// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.2 the Spitter's spit in the air (source/game/spit.h) and the acid it leaves on a real floor.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "box_map.h"
#include "collision.h"
#include "inferno_ground.h"
#include "spit.h"
#include "test.h"

namespace {

constexpr float kDt = 1.f / 30.f;

struct Shot {
    float t = 0, top = 0, slowest = 1e9f, fastest = 0;  // while it flies straight
    int bounces = 0;
    spit::Event end;
    float at[3] = {0, 0, 0};
};

Shot fly(const coll::World& w, const float eye[3], const float feet[3], spit::BodyFn body = nullptr, void* ctx = nullptr, float dt = kDt) {
    spit::Blob b;
    const float rnd[2] = {0.5f, 0.25f};
    spit::launch(&b, eye, feet, w, rnd);
    Shot s;
    for (; s.t < 20.f; s.t += dt) {
        const float v = std::sqrt(b.vel[0] * b.vel[0] + b.vel[1] * b.vel[1] + b.vel[2] * b.vel[2]);
        if (!b.falls) s.slowest = std::min(s.slowest, v), s.fastest = std::max(s.fastest, v);
        s.top = std::max(s.top, b.pos[2]);
        spit::fly(&b, dt, 800.f, w, body, ctx, &s.end);
        s.bounces += s.end.bounced;
        std::memcpy(s.at, b.pos, 12);
        if (s.end.burst) break;
    }
    return s;
}

struct Man {
    float x, y;
    static float in_way(void* c, const float a[3], const float b[3], float feet[3]) {  // a wide flat box is enough here
        const Man& m = *static_cast<Man*>(c);
        const float d = b[0] - a[0];
        if (d <= 0) return 2.f;
        const float f = (m.x - 18.f - a[0]) / d;
        if (f < 0 || f > 1) return 2.f;
        const float y = a[1] + (b[1] - a[1]) * f, z = a[2] + (b[2] - a[2]) * f;
        if (std::fabs(y - m.y) > 18.f || z < -2.f || z > 74.f) return 2.f;
        feet[0] = m.x, feet[1] = m.y, feet[2] = 0;
        return f;
    }
};

}  // namespace

TEST(spit_flies_straight_and_bursts_on_the_floor) {
    BoxMap m;
    m.box(-3000, -3000, -16, 3000, 3000, 0);
    const vmapfmt::VmapView& v = m.view();
    coll::World w;
    w.init(v);
    const float eye[3] = {0, 0, 62}, feet[3] = {600, 0, 0};
    const Shot s = fly(w, eye, feet);
    std::printf("  600 away: lands after %.2f s at (%.0f %.0f %.1f), %.0f to %.0f a second, never above %.0f\n", s.t, s.end.at[0], s.end.at[1], s.end.at[2], s.slowest, s.fastest, s.top);
    CHECK(s.end.burst && s.end.pool);
    CHECK(s.top <= 62.f);                       // no arc
    CHECK_NEAR(s.slowest, 900.f, 0.5f);
    CHECK_NEAR(s.fastest, 900.f, 0.5f);
    CHECK_NEAR(s.end.at[0], 600.f, 30.f);       // at their feet
    CHECK_NEAR(s.end.at[2], 2.f, 0.1f);         // its own box is 2 to each side
    CHECK(s.end.normal[2] > 0.99f);
    CHECK_EQ(s.bounces, 1);
    CHECK(s.t > 0.55f && s.t < 0.75f);
}

TEST(spit_falls_after_a_second) {
    BoxMap m;
    m.box(-3000, -3000, -16, 200, 3000, 0);             // a cliff's edge ...
    m.box(200, -3000, -2016, 6000, 3000, -2000);        // ... and the ground far below
    coll::World w;
    w.init(m.view());
    const float eye[3] = {0, 0, 62}, far[3] = {2000, 0, 62};
    const Shot s = fly(w, eye, far);
    std::printf("  into the open: lands after %.2f s at (%.0f %.0f %.0f)\n", s.t, s.end.at[0], s.end.at[1], s.end.at[2]);
    CHECK(s.end.pool);
    CHECK_NEAR(s.end.at[2], -1998.f, 1.f);
    // 924 in the first second, then 270 a second for as long as 2060 units of falling take.
    CHECK_NEAR(s.end.at[0], 924.f + 270.f * std::sqrt(2.f * 2060.f / 800.f), 40.f);
}

TEST(spit_drops_down_a_wall_and_lands_on_the_one_it_hits) {
    BoxMap m;
    m.box(-3000, -3000, -16, 3000, 3000, 0);
    m.box(400, -3000, 0, 416, 3000, 512);
    coll::World w;
    w.init(m.view());
    // Behind a wall: it goes for 50 over their feet, meets the wall and falls to its foot.
    const float eye[3] = {0, 0, 62}, feet[3] = {600, 0, 0};
    const Shot s = fly(w, eye, feet);
    std::printf("  a wall between: %d bounces, lands after %.2f s at (%.0f %.0f %.1f)\n", s.bounces, s.t, s.end.at[0], s.end.at[1], s.end.at[2]);
    CHECK(s.bounces >= 2);
    CHECK(s.end.pool && s.end.at[0] < 398.1f && s.end.at[0] > 300.f);
    CHECK_NEAR(s.end.at[2], 2.f, 0.1f);
    // Somebody in the way: at their feet, on the floor itself.
    Man man{300.f, 0};
    const Shot h = fly(w, eye, feet, Man::in_way, &man);
    std::printf("  a survivor in the way: at (%.0f %.0f %.1f)\n", h.end.at[0], h.end.at[1], h.end.at[2]);
    CHECK(h.end.pool);
    CHECK_NEAR(h.end.at[0], 300.f, 0.1f);
    CHECK_NEAR(h.end.at[2], 0.f, 0.1f);
    CHECK_EQ(h.bounces, 0);
}

TEST(acid_keeps_to_its_side_of_a_wall_and_to_the_floor) {
    BoxMap m;
    m.box(-3000, -3000, -16, 3000, 3000, 0);
    m.box(40, -3000, 0, 56, 3000, 512);
    m.box(-3000, 60, 0, 40, 140, 24);  // a step to one side
    coll::World w;
    w.init(m.view());
    fire::MapGround g{&w, nullptr, false};
    const float at[3] = {0, 0, 2}, up[3] = {0, 0, 1};
    int steps = 0;
    for (uint32_t seed = 1; seed <= 20; ++seed) {
        fire::Inferno f;
        CHECK(f.start(fire::kAcid, at, up, nullptr, seed, fire::ground(&g)));
        for (int i = 0; i < 90; ++i) f.update(kDt, fire::ground(&g));
        CHECK(f.count() >= 6);
        for (int i = 0; i < f.count(); ++i) {
            const float* p = f.flame(i).pos;
            CHECK(p[0] < 40.f);
            const bool step = p[1] > 60.f && p[1] < 140.f;
            steps += step;
            if (i) CHECK_NEAR(p[2], step ? 24.f : 0.f, 0.05f);
        }
    }
    std::printf("  %d pieces of 20 pools lie on the step\n", steps);
    CHECK(steps > 0);
}

TEST_MAIN()

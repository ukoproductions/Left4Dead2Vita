// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0: which screen effect plays and how it changes (game/screen_effect.h).
#include "game/screen_effect.h"

#include "test.h"

using namespace screenfx;

static void run(ScreenEffect& e, const Input& in, float seconds, float dt = 1.f / 60.f) {
    for (float t = 0; t < seconds; t += dt) e.update(in, dt);
}
static bool same(const Values& a, const Values& b, float tol = 2e-2f) {
    return std::fabs(a.contrast - b.contrast) < tol && std::fabs(a.edge - b.edge) < tol && std::fabs(a.start - b.start) < tol &&
           std::fabs(a.end - b.end) < tol && std::fabs(a.blur - b.blur) < tol && std::fabs(a.fade - b.fade) < tol;
}

TEST(nothing_leaves_the_picture_alone) {
    ScreenEffect e;
    Input in;
    CHECK(e.plain());
    run(e, in, 2.f);
    CHECK(e.plain());
}

TEST(down_goes_dark_with_the_health) {
    ScreenEffect e;
    Input in;
    in.down = true;
    in.health = 300;
    e.update(in, 1.f / 60.f);
    CHECK(e.id() == Incap1);
    run(e, in, 0.25f);
    CHECK(e.values().contrast > 0.3f && e.values().contrast < 0.7f);  // half of the half second
    run(e, in, 1.f);
    CHECK(same(e.values(), kTable[Incap1]));
    in.health = 75;  // a quarter: incap_2
    run(e, in, 3.f);
    CHECK(same(e.values(), kTable[Incap2]));
    CHECK_NEAR(e.values().fade, 0.f, 2e-2f);
    in.health = 1;
    run(e, in, 3.f);
    CHECK(e.values().fade > 0.95f);
    // Helped up: back to the usual picture with the progress.
    in.helped = true;
    in.help_done = 1.f;
    run(e, in, 1.f);
    CHECK(same(e.values(), kTable[Default]));
}

TEST(an_edge_shows_no_effect_a_tongue_and_a_hunter_do) {
    ScreenEffect e;
    Input in;
    in.down = in.ledge = true;
    in.health = 200;
    run(e, in, 1.f);
    CHECK(e.id() == Default && e.plain());
    in = Input();
    in.choked = true;
    run(e, in, 1.f);
    CHECK(e.id() == Choked && same(e.values(), kTable[Choked]));
    in.pinned = true;  // first on the list
    run(e, in, 1.f);
    CHECK(e.id() == Pounced && same(e.values(), kTable[Pounced]));
    in.down = true;
    in.health = 300;
    run(e, in, 4.f);
    CHECK_NEAR(e.values().fade, 0.f, 1e-2f);  // no black above 150
    in.health = 75;
    run(e, in, 4.f);
    CHECK_NEAR(e.values().fade, 0.5f, 2e-2f);
}

TEST(bile_eases_off_with_its_time) {
    ScreenEffect e;
    Input in;
    in.bile = 1.f;
    run(e, in, 0.5f);
    CHECK(e.id() == It && same(e.values(), kTable[It]));
    in.bile = 0.6f;
    run(e, in, 0.1f);
    CHECK_NEAR(e.values().contrast, -0.42f, 1e-3f);
    in.bile = 0.4f;
    run(e, in, 0.1f);
    CHECK_NEAR(e.values().edge, -0.7f * 0.32f, 1e-3f);
    in.bile = 0.05f;
    run(e, in, 0.1f);
    CHECK_NEAR(e.values().contrast, 0.f, 1e-3f);
}

TEST(pills_flash_then_settle) {
    ScreenEffect e;
    Input in;
    e.pills();
    run(e, in, 0.3f);
    CHECK(e.id() == Pills1);
    CHECK_NEAR(e.values().contrast, 2.5f, 1e-2f);
    run(e, in, 1.6f);
    CHECK(e.id() == Pills2);
    CHECK_NEAR(e.values().contrast, -0.3f, 1e-2f);  // -0.4 held to -0.3
    run(e, in, 2.f);
    CHECK(e.id() == Default && e.plain());
    e.healed();
    run(e, in, 1.f);
    CHECK(e.id() == Healed);
    CHECK_NEAR(e.values().contrast, -0.3f, 1e-2f);
}

TEST(last_life_keeps_its_colours) {
    ScreenEffect e;
    Input in;
    in.last_life = true;
    run(e, in, 0.5f);
    CHECK(e.id() == ThirdStrike);
    CHECK_NEAR(e.last_life_colours(), 1.f, 1e-3f);
    in.down = true;  // the colours stay, the effect is the one of being down
    in.health = 300;
    run(e, in, 1.f);
    CHECK(e.id() == Incap1);
    CHECK_NEAR(e.last_life_colours(), 1.f, 1e-3f);
    in.alive = false;
    run(e, in, 1.f);
    CHECK_NEAR(e.last_life_colours(), 0.f, 1e-3f);
    CHECK(e.id() == Default);
}

TEST(stress_and_fire) {
    ScreenEffect e;
    Input in;
    in.on_fire = true;
    run(e, in, 1.f);
    CHECK(e.id() == OnFire && same(e.values(), kTable[OnFire]));
    in.intensity = 1.f;
    run(e, in, 2.5f);
    CHECK(e.id() == HighStress);
    CHECK_NEAR(e.values().contrast, 0.6f, 1e-2f);
    CHECK_NEAR(e.values().edge, 0.3f, 1e-2f);
}

TEST_MAIN()

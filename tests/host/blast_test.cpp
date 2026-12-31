// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 what an explosion does to whom (source/game/blast.h).
#include "../../source/game/blast.h"
#include "test.h"

using tune::Difficulty;

TEST(it_falls_evenly_to_nothing) {
    const float at[3] = {0, 0, 1}, near_[3] = {100, 0, 1}, far_[3] = {0, 399, 1}, out[3] = {500, 0, 1};
    CHECK_NEAR(blast::arrives(25.f, 400.f, at, at), 25.f, 1e-4f);
    CHECK_NEAR(blast::arrives(25.f, 400.f, at, near_), 18.75f, 1e-4f);
    CHECK(blast::arrives(25.f, 400.f, at, far_) > 0);
    CHECK_NEAR(blast::arrives(25.f, 400.f, at, out), 0.f, 1e-6f);
}

TEST(five_points_of_a_survivor) {
    const float from[3] = {200, 0, 1}, feet[3] = {0, 0, 0};
    CHECK_NEAR(blast::seen(from, feet, 36.f, 0.f, [](const float*, const float*) { return true; }), 1.f, 1e-5f);
    // Behind a wall 40 high: the head only.
    CHECK_NEAR(blast::seen(from, feet, 36.f, 0.f, [](const float*, const float* to) { return to[2] > 40.f; }), 0.2f, 1e-5f);
    // Facing along x, the right side is at -y.
    CHECK_NEAR(blast::seen(from, feet, 36.f, 0.f, [](const float*, const float* to) { return to[1] < -10.f; }), 0.1f, 1e-5f);
}

// v1.1.0 an explosive round's burst: as much on a teammate as a bullet, on oneself too, and no Tank stumbles from it.
TEST(an_explosive_rounds_burst) {
    blast::Doer mate;
    mate.survivor = mate.round = true;
    blast::Doer me = mate;
    me.self = true;
    CHECK_NEAR(blast::friendly(Difficulty::Normal, dmg::kBlast, mate), 0.035f, 1e-6f);
    CHECK_NEAR(blast::friendly(Difficulty::Normal, dmg::kBlast, me), 0.035f, 1e-6f);
    CHECK_NEAR(blast::friendly(Difficulty::Easy, dmg::kBlast, me), 0.f, 1e-6f);
    CHECK_NEAR(blast::friendly(Difficulty::Impossible, dmg::kBlast, mate), 0.5f, 1e-6f);
    CHECK(blast::stumbles(20.f, 30.f, 250.f, false, mate, 3));
    CHECK(!blast::stumbles(14.f, 30.f, 250.f, false, mate, 3));
    CHECK(!blast::stumbles(30.f, 30.f, 4000.f, false, mate, 8));
}

TEST(friendly_fire) {
    blast::Doer mate;
    mate.survivor = true;
    CHECK_NEAR(blast::friendly(Difficulty::Easy, dmg::kBullet, mate), 0.f, 1e-6f);
    CHECK_NEAR(blast::friendly(Difficulty::Normal, dmg::kBullet, mate), 0.035f, 1e-6f);
    CHECK_NEAR(blast::friendly(Difficulty::Hard, dmg::kBullet, mate), 0.105f, 1e-6f);
    CHECK_NEAR(blast::friendly(Difficulty::Impossible, dmg::kBullet, mate), 0.5f, 1e-6f);
    CHECK_NEAR(blast::friendly(Difficulty::Normal, dmg::kBlast, mate), 0.1f, 1e-6f);
    CHECK_NEAR(blast::friendly(Difficulty::Hard, dmg::kSlash | blast::kMelee, mate), 0.035f, 1e-6f);
    mate.launcher = true;
    CHECK_NEAR(blast::friendly(Difficulty::Impossible, dmg::kBlast, mate), 0.06f, 1e-6f);
    mate.launcher = false;
    mate.bot = true;
    CHECK_NEAR(blast::friendly(Difficulty::Impossible, dmg::kBullet, mate), 0.f, 1e-6f);
    blast::Doer me;
    me.survivor = me.self = true;
    CHECK_NEAR(blast::friendly(Difficulty::Easy, dmg::kBlast, me), 1.f, 1e-6f);  // one's own bomb
    CHECK_NEAR(blast::friendly(Difficulty::Easy, dmg::kBlast, blast::Doer()), 1.f, 1e-6f);  // the map's
    CHECK_NEAR(blast::at_least(0.4f), 1.f, 1e-6f);
    CHECK_NEAR(blast::at_least(0.f), 0.f, 1e-6f);
}

TEST(stray_bullets_are_forgiven) {
    const float eye[3] = {0, 0, 64}, feet[3] = {200, 0, 0};
    const float on[3] = {1, 0, 0}, beside[3] = {0.98995f, 0.14142f, 0}, over[3] = {0.98995f, 0, 0.14142f};
    CHECK(blast::aimed_at(eye, on, feet, 16.f, 71.f));
    CHECK(!blast::aimed_at(eye, beside, feet, 16.f, 71.f));
    CHECK(!blast::aimed_at(eye, over, feet, 16.f, 71.f));
}

TEST(who_stumbles) {
    blast::Doer by;
    CHECK(!blast::stumbles(20.f, 25.f, 100.f, false, by, 3));  // the map's
    by.survivor = true;
    CHECK(blast::stumbles(13.f, 25.f, 250.f, false, by, 3));
    CHECK(!blast::stumbles(12.f, 25.f, 250.f, false, by, 3));
    CHECK(!blast::stumbles(20.f, 25.f, 15.f, false, by, 2));  // it dies
    CHECK(blast::stumbles(20.f, 25.f, 4000.f, false, by, 8));  // a pipe bomb moves a Tank
    CHECK(!blast::stumbles(2.f, 25.f, 100.f, false, by, 0));   // a teammate's, after the friendly fire
    CHECK(!blast::stumbles(20.f, 25.f, 100.f, true, by, 0));
    by.launcher = true;
    CHECK(!blast::stumbles(900.f, 400.f, 4000.f, false, by, 8));
    CHECK(!blast::stumbles(300.f, 400.f, 600.f, false, by, 6));
    CHECK(blast::stumbles(300.f, 400.f, 600.f, false, by, 1));
    by.self = true;
    CHECK(blast::stumbles(30.f, 40.f, 100.f, false, by, 0));
}

TEST_MAIN()

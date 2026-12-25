// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.45: the survivor bots' rules (source/game/survivor_bot.*) and the [SDK] toss
// (weapon::check_toss) the thrown carried props use.
#include <cmath>

#include "survivor_bot.h"
#include "test.h"
#include "weapon.h"

TEST(saccade_turns_at_most_speed_times_dt) {
    // 350 degrees a second for 0.1 s: 35 degrees toward the target, the short way round.
    CHECK_NEAR(sbot::saccade(0.f, 90.f, 350.f, 0.1f), 35.f, 1e-4f);
    CHECK_NEAR(sbot::saccade(170.f, -170.f, 350.f, 0.01f), 173.5f, 1e-3f);
    CHECK_NEAR(sbot::saccade(10.f, 12.f, 1000.f, 0.1f), 12.f, 1e-4f);
}

TEST(follow_starts_past_neighbor_range_and_stops_inside_separation) {
    sbot::Tuning t;
    CHECK(!sbot::want_follow(250.f, false, t));  // inside 300: feels safe
    CHECK(sbot::want_follow(310.f, false, t));   // past 300: sets off
    CHECK(sbot::want_follow(250.f, true, t));    // moving: keeps on until 200
    CHECK(!sbot::want_follow(190.f, true, t));
}

TEST(common_danger_follows_the_bots_threat_test) {
    sbot::Tuning t;
    CHECK(sbot::common_dangerous_if_seen(1400.f, false, 0, t));  // after someone: any range
    CHECK(sbot::common_dangerous_if_seen(290.f, true, 0, t));    // calm, too close for comfort
    CHECK(!sbot::common_dangerous_if_seen(400.f, true, 2, t));   // calm, 300-600, not crowded
    CHECK(sbot::common_dangerous_if_seen(400.f, true, 3, t));    // calm, 300-600, three others near
    CHECK(!sbot::common_dangerous_if_seen(650.f, true, 9, t));   // calm, past 600
}

namespace {
// The body under a steady view and velocity for `secs`, 60 steps a second from `now`.
void hold(sbot::Body* b, sbot::Body::In in, float secs, float* now) {
    in.dt = 1.f / 60.f;
    for (int k = 0; k < static_cast<int>(secs * 60.f + 0.5f); ++k) {
        *now += in.dt;
        in.now = *now;
        b->update(in);
    }
}
}  // namespace

TEST(the_legs_blend_follows_the_way_it_moves) {
    float now = 0;
    sbot::Body b;
    sbot::Body::In in;
    in.top_speed = 220.f;
    in.vel[0] = 220.f;
    hold(&b, in, 1.f, &now);
    CHECK_NEAR(b.move_x, 1.f, 1e-3f);
    CHECK_NEAR(b.move_y, 0.f, 1e-3f);
    CHECK_NEAR(b.feet, 0.f, 1e-3f);
    // Half speed: half the blend, and the same on every frame (the old one flipped between two).
    in.vel[0] = 110.f;
    float last = -1;
    for (int k = 0; k < 10; ++k) {
        hold(&b, in, 1.f / 60.f, &now);
        CHECK_NEAR(b.move_x, 0.5f, 1e-3f);
        if (last >= 0) CHECK_NEAR(b.move_x, last, 1e-6f);
        last = b.move_x;
    }
    // +Y is to the left at yaw 0: [Data] move_y -1 is the clip that moves left.
    sbot::Body side;
    in.vel[0] = 0;
    in.vel[1] = 110.f;
    side.update(in);
    CHECK_NEAR(side.move_x, 0.f, 1e-3f);
    CHECK_NEAR(side.move_y, -0.5f, 1e-3f);
    // Standing: nothing.
    in.vel[1] = 0.4f;
    side.update(in);
    CHECK_EQ(side.move_x, 0.f);
    CHECK_EQ(side.move_y, 0.f);
}

TEST(the_feet_stay_put_until_the_view_is_a_quarter_turn_off) {
    float now = 0;
    sbot::Body b;
    sbot::Body::In in;
    in.top_speed = 220.f;
    hold(&b, in, 0.5f, &now);
    CHECK_NEAR(b.feet, 0.f, 1e-3f);
    in.eye_yaw = 60.f;
    hold(&b, in, 1.f, &now);
    CHECK_NEAR(b.feet, 0.f, 1e-3f);  // within a quarter turn: the body and the head turn
    CHECK_NEAR(b.body_yaw + b.head_yaw, 60.f, 1.f);
    hold(&b, in, 2.5f, &now);        // the view at rest for 2 s: the feet come round
    CHECK_NEAR(b.feet, 60.f, 1.5f);
    // Past a quarter turn they follow at once, no faster than 100 degrees a second.
    in.eye_yaw = -150.f;
    const float from = b.feet;
    hold(&b, in, 0.5f, &now);
    CHECK(fabsf(remainderf(b.feet - from, 360.f)) <= 50.5f);
    CHECK(fabsf(remainderf(b.feet - from, 360.f)) > 45.f);
}

TEST(running_the_feet_go_with_the_movement) {
    float now = 0;
    sbot::Body b;
    sbot::Body::In in;
    in.top_speed = 220.f;
    in.vel[1] = 220.f;  // to the left, looking ahead
    hold(&b, in, 2.f, &now);
    CHECK_NEAR(b.feet, 90.f, 1.f);
    CHECK_NEAR(b.move_x, 1.f, 0.01f);  // the forward run, the body turned to the view
    // Straight back: the feet face the view and the legs run backwards.
    in.vel[1] = 0;
    in.vel[0] = -220.f;
    hold(&b, in, 3.f, &now);
    CHECK_NEAR(b.feet, 0.f, 1.f);
    CHECK_NEAR(b.move_x, -1.f, 0.01f);
}

TEST(a_downed_survivor_turns_only_its_body) {
    float now = 0;
    sbot::Body b;
    sbot::Body::In in;
    in.top_speed = 0;
    in.down = true;
    hold(&b, in, 0.2f, &now);
    in.eye_yaw = 120.f;
    hold(&b, in, 4.f, &now);
    CHECK_NEAR(b.feet, 0.f, 1e-3f);
    in.square = false;
    in.down = false;
    hold(&b, in, 4.f, &now);
    CHECK_NEAR(b.feet, 120.f, 1.5f);
}

TEST(check_toss_lands_on_the_target) {
    // From the eye to 32 units ahead at the same height: the apex capped at 0.2 x the length.
    const float from[3] = {0, 0, 64}, to[3] = {32, 0, 64};
    float v[3];
    CHECK(weapon::check_toss(from, to, 0.2f, 800.f, nullptr, nullptr, v));
    // Flight time: up and down from the apex 6.4 units above.
    const float t = 2.f * std::sqrt(6.4f / 400.f);
    CHECK_NEAR(v[0] * t, 32.f, 1e-3f);
    CHECK_NEAR(v[2], 800.f * t * 0.5f, 1e-3f);
    // Too close: no toss.
    const float near_to[3] = {4, 0, 64};
    CHECK(!weapon::check_toss(from, near_to, 0.2f, 800.f, nullptr, nullptr, v));
    CHECK_EQ(v[0], 0.f);
}

TEST_MAIN()

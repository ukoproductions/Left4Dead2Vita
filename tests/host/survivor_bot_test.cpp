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

TEST(move_params_follow_the_velocity_in_the_body_frame) {
    float mx = 0, my = 0;
    const float fwd[3] = {200.f, 0, 0};
    sbot::move_params(fwd, 0.f, 200.f, &mx, &my);
    CHECK_NEAR(mx, 1.f, 1e-4f);
    CHECK_NEAR(my, 0.f, 1e-4f);
    const float left[3] = {0, 100.f, 0};  // +Y is the body's left at yaw 0
    sbot::move_params(left, 0.f, 200.f, &mx, &my);
    CHECK_NEAR(mx, 0.f, 1e-4f);
    CHECK_NEAR(my, 0.5f, 1e-4f);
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

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 Trains on their paths (game/track_train.h) and what turns on the spot (game/rotating.h), with
// the numbers of the maps that use them [Data].
#include <cmath>
#include <cstdio>
#include <vector>

#include "rotating.h"
#include "test.h"
#include "track_train.h"

namespace {

struct Log : track::Events {
    std::vector<int> nodes;
    int starts = 0;
    void passed(int n) override { nodes.push_back(n); }
    void started() override { ++starts; }
};

track::Path make(const std::vector<std::vector<float>>& at) {  // x y z [speed [flags]]
    track::Path p;
    for (size_t i = 0; i < at.size(); ++i) {
        track::Node n;
        n.entity = static_cast<int>(100 + i);
        for (int a = 0; a < 3; ++a) n.at[a] = at[i][static_cast<size_t>(a)];
        n.speed = at[i].size() > 3 ? at[i][3] : 0.f;
        n.flags = at[i].size() > 4 ? static_cast<uint32_t>(at[i][4]) : 0u;
        p.nodes.push_back(n);
    }
    return p;
}

constexpr float kTick = 1.f / 30.f;  // the server's

// Runs it until it stands, or `most` seconds; how long that took.
float run(track::Train* t, const track::Path& p, Log& log, float most, float dt = kTick) {
    float s = 0;
    while (s < most) {
        t->think(p, dt, log);
        if (!t->moving()) break;
        const float d = t->step(dt);
        t->moved(p, d, log);
        s += d;
    }
    return s;
}

}  // namespace

TEST(c3m1_ferry_crosses_and_comes_back) {
    track::Path p = make({{-4496, 6064, 19}, {-5248, 6064, 19}});
    p.link(0, 1, false);
    track::Train t;
    t.max_speed = 20;
    t.height = 4;
    t.flags = 16;
    Log log;
    t.place(p, 0, log);
    CHECK_EQ(log.nodes.size(), size_t(1));  // the map tells its first point at the start
    CHECK_EQ(t.at[2], 23.f);
    CHECK(!t.moving());
    t.set_share(p, 0.5f, log);  // what ferry_button_relay sends
    CHECK_EQ(log.starts, 1);
    CHECK_EQ(t.speed, 10.f);
    const float there = run(&t, p, log, 200);
    std::printf("  over in %.1f s, stands at %.2f\n", there, t.at[0]);
    CHECK_NEAR(there, 75.2f, 0.05f);
    CHECK_NEAR(t.at[0], -5248.f, 0.01f);
    CHECK_EQ(log.nodes.size(), size_t(2));
    CHECK_EQ(log.nodes.back(), 1);
    CHECK(!t.moving());
    // Back, at its full speed.
    t.start(p, false, log);
    CHECK_EQ(t.speed, -20.f);
    const float back = run(&t, p, log, 200);
    std::printf("  back in %.1f s, stands at %.2f\n", back, t.at[0]);
    CHECK_NEAR(back, 37.6f, 0.15f);
    CHECK(t.at[0] < -4496.f && t.at[0] > -4500.f);  // the game stops it a little short of its first point
    CHECK_EQ(log.nodes.back(), 0);
    CHECK_EQ(log.starts, 2);
}

TEST(c11m2_dumpster_comes_down) {
    track::Path p = make({{6779, 3915, 980}, {6778.77f, 3915.27f, 580}});
    p.link(0, 1, false);
    track::Train t;
    t.max_speed = 7;
    t.height = 4;
    t.flags = 528;
    Log log;
    t.place(p, 0, log);
    t.start(p, true, log);
    const float s = run(&t, p, log, 200);
    CHECK_NEAR(s, 400.f / 7.f, 0.1f);
    CHECK_NEAR(t.at[2], 584.f, 0.01f);
    CHECK_EQ(log.nodes.size(), size_t(2));
}

TEST(c7m1_train_slows_down_into_the_yard) {
    // "velocitytype" 1: from one point's speed to the next's; the last has none, so it keeps the 5.
    track::Path p = make({{12704, 2768, 50, 200}, {13160, 2768, 50, 5}, {13168, 2768, 50}});
    p.link(0, 1, false);
    p.link(1, 2, false);
    track::Train t;
    t.max_speed = 200;
    t.velocity_type = 1;
    Log log;
    t.place(p, 0, log);
    t.start(p, true, log);
    float s = 0;
    while (t.at[0] < 12704 + 228 && s < 30) {
        t.think(p, kTick, log);
        t.moved(p, t.step(kTick), log);
        s += kTick;
    }
    CHECK_NEAR(t.speed, 102.5f, 4.f);  // half-way
    s += run(&t, p, log, 60);
    std::printf("  in the yard after %.2f s\n", s);
    CHECK_NEAR(s, 456.f / 195.f * std::log(40.f) + 8.f / 5.f, 0.3f);
    CHECK_NEAR(t.at[0], 13168.f, 0.01f);
    CHECK_EQ(log.nodes.size(), size_t(3));
}

TEST(c2m2_climber_goes_round_for_ever) {
    // The last point leads to one that teleports: it is there at once, and up it goes again.
    track::Path p = make({{2702, -1036, 12, 0, 16}, {2718, -1034, 14}, {2656, -1035, 101}, {2647, -1037, 91}});
    p.link(0, 1, false);
    p.link(1, 2, false);
    p.link(2, 3, false);
    p.link(3, 0, false);
    track::Train t;
    t.max_speed = 3;
    t.flags = 17;
    Log log;
    t.place(p, 0, log);
    t.start(p, true, log);
    const float s = run(&t, p, log, 200);
    CHECK(s >= 200.f - kTick);
    CHECK(t.moving());
    const float round = (std::sqrt(16.f * 16 + 2 * 2 + 2 * 2) + std::sqrt(62.f * 62 + 1 + 87 * 87) + std::sqrt(9.f * 9 + 2 * 2 + 10 * 10)) / 3.f;
    std::printf("  %zu points in 200 s, a round %.1f s\n", log.nodes.size(), round);
    CHECK_NEAR(static_cast<float>(log.nodes.size()), 4.f * 200.f / round, 1.5f);
    for (size_t i = 1; i < log.nodes.size(); ++i) CHECK_EQ(log.nodes[i], (log.nodes[i - 1] + 1) % 4);
}

TEST(c13m1_bunker_door_waits_for_the_button) {
    track::Path p = make({{1056, -112, 701, 20}, {1056, -343, 701, 20}});
    p.link(0, 1, false);
    track::Train t;
    t.max_speed = 20;
    t.velocity_type = 1;
    t.flags = 529;
    Log log;
    t.place(p, 0, log);
    t.start(p, true, log);  // pressed
    CHECK_NEAR(run(&t, p, log, 3.f), 3.f, 0.05f);
    t.stop();  // let go
    const float y = t.at[1];
    CHECK_NEAR(y, -112.f - 60.f, 1.f);
    CHECK(!t.moving());
    run(&t, p, log, 3.f);
    CHECK_EQ(t.at[1], y);
    CHECK_EQ(log.nodes.size(), size_t(1));
    t.start(p, true, log);  // and again
    CHECK_NEAR(run(&t, p, log, 60.f), (231.f - 60.f) / 20.f, 0.1f);
    CHECK_NEAR(t.at[1], -343.f, 0.01f);
    CHECK_EQ(log.nodes.size(), size_t(2));
    CHECK_EQ(log.starts, 2);
}

TEST(a_train_that_nobody_drives_takes_a_points_speed) {
    // Spawnflag 2 ([Bin] only then), c5m4's float.
    for (const uint32_t flags : {530u, 528u}) {
        track::Path p = make({{0, 0, 0}, {100, 0, 0, 40}, {500, 0, 0}});
        p.link(0, 1, false);
        p.link(1, 2, false);
        track::Train t;
        t.max_speed = 10;
        t.flags = flags;
        Log log;
        t.place(p, 0, log);
        t.start(p, true, log);
        const float s = run(&t, p, log, 200);
        CHECK_NEAR(s, flags & 2 ? 10.f + 10.f : 50.f, 0.2f);
    }
}

TEST(a_path_switches_off_and_takes_its_branch) {
    track::Path p = make({{0, 0, 0}, {100, 0, 0}, {200, 0, 0}, {100, 100, 0}});
    p.link(1, 3, true);
    p.link(0, 1, false);
    p.link(1, 2, false);
    CHECK_EQ(p.next(1), 2);
    p.nodes[1].flags |= track::kAlternate;
    CHECK_EQ(p.next(1), 3);
    CHECK_EQ(p.previous(3), 1);
    p.nodes[1].flags |= track::kBranchReverse;
    CHECK_EQ(p.next(1), 2);
    CHECK_EQ(p.previous(1), 3);
    // A switched-off point ends the way before it.
    p.nodes[2].flags |= track::kDisabled;
    track::Train t;
    t.max_speed = 50;
    Log log;
    t.place(p, 0, log);
    t.start(p, true, log);
    CHECK_NEAR(run(&t, p, log, 60), 2.f, 0.05f);
    CHECK_NEAR(t.at[0], 100.f, 0.01f);
}

// ---- turning -----------------------------------------------------------------------------

TEST(c10m4_power_pole_falls_ever_faster) {
    spin::Rotator r;
    r.most = 100;
    r.friction = 0.2f;
    r.ramps = true;  // spawnflag 16
    CHECK(!r.turning());
    r.start();
    CHECK_EQ(r.speed, 0.f);
    CHECK(r.turning());
    CHECK_EQ(r.turn(0.05f), 0.f);  // the first change comes after a tenth of a second
    float angle = r.turn(0.06f), t = 0.11f;
    CHECK_NEAR(r.speed, 4.f, 1e-4f);
    while (angle < 90.f && t < 10.f) {
        angle += r.turn(kTick);
        t += kTick;
    }
    std::printf("  it has fallen after %.2f s, at %.0f degrees a second\n", t, r.speed);
    CHECK_NEAR(t, 2.2f, 0.1f);
    r.turn(5.f);
    CHECK_EQ(r.speed, 100.f);
    r.stop();
    r.turn(0.15f);
    CHECK_NEAR(r.speed, 98.f, 1e-3f);  // half as fast down
    r.turn(10.f);
    CHECK_EQ(r.speed, 0.f);
    CHECK(!r.turning());
}

TEST(a_fan_without_steps_is_at_once_at_its_speed) {
    spin::Rotator r;
    r.most = 15;  // c2m2's carousel
    r.start();
    CHECK_EQ(r.speed, 15.f);
    CHECK_NEAR(r.turn(2.f), 30.f, 1e-4f);
    r.reverse();
    CHECK_EQ(r.speed, -15.f);
    r.stop();
    CHECK_EQ(r.speed, 0.f);
    r.start();  // the direction stays
    CHECK_EQ(r.speed, -15.f);
    r.start_forward();
    CHECK_EQ(r.speed, 15.f);
    r.set_share(-0.5f);
    CHECK_EQ(r.speed, -7.5f);
    r.set_share(3.f);
    CHECK_EQ(r.speed, 15.f);
    r.toggle();
    CHECK_EQ(r.speed, 0.f);
    r.toggle();
    CHECK_EQ(r.speed, 15.f);
}

TEST(a_ramping_fan_stops_before_it_turns_round) {
    spin::Rotator r;
    r.most = 100;
    r.ramps = true;
    r.start();
    r.turn(1.f);
    CHECK_EQ(r.speed, 100.f);  // 20 a step, five steps
    r.reverse();
    r.turn(0.55f);
    CHECK_NEAR(r.speed, 50.f, 1e-3f);
    r.turn(0.5f);
    CHECK_EQ(r.speed, 0.f);
    CHECK(r.turning());
    r.turn(0.5f);
    CHECK_NEAR(r.speed, -100.f, 1e-3f);
    // However long the frames are, it turns as far.
    float a = 0, b = 0;
    for (const float dt : {1.f / 60.f, 1.f / 20.f}) {
        spin::Rotator q;
        q.most = 360;
        q.ramps = true;
        q.start();
        float sum = 0;
        for (int i = 0; i < static_cast<int>(2.f / dt + 0.5f); ++i) sum += q.turn(dt);
        (a == 0 ? a : b) = sum;
    }
    CHECK_NEAR(a, b, 0.05f);
}

TEST_MAIN()

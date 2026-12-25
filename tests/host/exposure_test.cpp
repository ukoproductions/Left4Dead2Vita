// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4 How bright the scene is shown (source/game/auto_exposure.h): what a picture's brightness asks for, and how
// the exposure gets there and comes to rest.
#include <cmath>
#include <cstdio>
#include <vector>

#include "auto_exposure.h"
#include "test.h"

using namespace autoexp;

namespace {

// A scene: how much light each point sends out. What the picture shows of it at an exposure, counted.
struct Scene {
    std::vector<float> light;
    void add(int n, float l) { light.insert(light.end(), static_cast<size_t>(n), l); }
    void count(float exposure, uint32_t bins[kSteps]) const {
        for (int i = 0; i < kSteps; ++i) bins[i] = 0;
        for (const float l : light) ++bins[step_of(std::fmin(1.f, l * exposure))];
    }
};

// Looks at it for some seconds, 60 frames each.
void watch(const Scene& s, Exposure* e, const Rule& r, float seconds) {
    for (int i = 0; i < static_cast<int>(seconds * 60.f); ++i) {
        uint32_t bins[kSteps];
        s.count(e->now(), bins);
        e->update(wanted(bins, e->now(), r), 1.f / 60.f, r);
    }
}

}  // namespace

TEST(the_steps_of_brightness) {
    CHECK_NEAR(edge(0), 0.f, 0.f);
    CHECK_NEAR(edge(8), std::pow(.5f, 2.5f), 1e-6f);
    CHECK_NEAR(edge(kSteps), 1.f, 0.f);
    CHECK_EQ(step_of(0.f), 0);
    CHECK_EQ(step_of(-1.f), 0);
    CHECK_EQ(step_of(1.f), kSteps - 1);
    CHECK_EQ(step_of(9.f), kSteps - 1);
    for (int i = 0; i < kSteps; ++i) CHECK_EQ(step_of((edge(i) + edge(i + 1)) * .5f), i);
}

TEST(where_the_brightest_begin) {
    uint32_t b[kSteps] = {};
    CHECK_NEAR(begins(b, 1.f, 45.f), -1.f, 0.f);  // nothing seen
    b[0] = 100;
    CHECK_NEAR(begins(b, 1.f, -1.f), edge(1) - .01f * edge(1), 1e-5f);  // all dark: near the first step's upper end
    b[kSteps - 1] = 100;
    // Half of all is in the brightest step, so its brightest percent is a fiftieth of that step down from 1.
    CHECK_NEAR(begins(b, 1.f, -1.f), 1.f - (1.f - edge(15)) * .02f, 1e-5f);
    CHECK_NEAR(begins(b, 50.f, -1.f), edge(15), 1e-5f);
    // A value good enough is kept when it is in the step found, not otherwise.
    uint32_t c[kSteps] = {};
    c[11] = 7;
    CHECK(edge(11) < .45f && edge(12) > .45f);
    CHECK_NEAR(begins(c, 1.f, 45.f), .45f, 1e-6f);
    CHECK(begins(c, 1.f, 60.f) != .6f);
}

TEST(a_dark_place_and_a_bright_one) {
    const Rule r{.25f, 9.f, 45.f, 1.f, 3.f, 1.f};
    Scene night, noon;
    night.add(990, .0005f);
    night.add(10, .004f);
    noon.add(500, .2f);
    noon.add(500, 1.5f);
    Exposure e;
    e.start(r);
    CHECK_NEAR(e.now(), 4.625f, 1e-4f);  // between the limits
    watch(night, &e, r, 20.f);
    CHECK_NEAR(e.now(), 9.f, .01f);  // as far as the map lets it
    watch(noon, &e, r, 20.f);
    CHECK(e.now() < .5f && e.now() >= .25f);
    // It rests where the brightest percent lies about at the 45 %, and does not move any more.
    CHECK(1.5f * e.now() >= edge(11) && 1.5f * e.now() <= edge(12));
    const float rest = e.now();
    watch(noon, &e, r, 2.f);
    CHECK_NEAR(e.now(), rest, 1e-3f);
}

TEST(half_of_the_picture_must_be_seen) {
    // A lamp in a dark room: its few points alone would darken the picture, the room's brighten it again.
    const Rule r{1.f, 5.f, 45.f, 1.f, 3.f, .25f};
    Scene room;
    room.add(950, .004f);
    room.add(50, 1.f);
    Exposure e;
    e.start(r);
    watch(room, &e, r, 30.f);
    CHECK_NEAR(e.now(), 5.f, .01f);
    // Five times the light in the room, and the lamp counts.
    Scene lit;
    lit.add(950, .05f);
    lit.add(50, 1.f);
    watch(lit, &e, r, 30.f);
    CHECK(e.now() < 1.05f);
    // [Data] c1's maps look at the brightest 5 %.
    Rule five = r;
    five.bright = 6.f;
    watch(lit, &e, five, 30.f);
    CHECK_NEAR(e.now(), 5.f, .01f);
}

TEST(how_fast_it_goes) {
    Rule r{.1f, 16.f, 45.f, 1.f, 3.f, .25f};
    Exposure up, down, stop;
    up.start(r), down.start(r), stop.start(r);
    const float from = up.now();
    for (int i = 0; i < 60; ++i) up.update(16.f, 1.f / 60.f, r), down.update(.1f, 1.f / 60.f, r), stop.update(16.f, 0.f, r);
    CHECK_NEAR(stop.now(), from, 0.f);  // a paused game
    // Half of the way in 1.4 s at a rate of .25 (doubled: .5 a second).
    CHECK_NEAR((up.now() - from) / (16.f - from), 1.f - std::pow(1.f - .5f / 60.f, 60.f), 1e-3f);
    // Darker goes up to three times as fast, and never more than 1/64 in a frame.
    const float d = (from - down.now()) / (from - .1f);
    CHECK(d > .55f && d <= 1.f - std::pow(1.f - 1.f / 64.f, 60.f) + 1e-3f);
    // [Data] c4m3's lightning asks for a rate of 1000 and an exposure of 50.
    r.rate = 1000.f, r.lo = r.hi = 50.f;
    Exposure flash;
    flash.start(Rule{1.f, 5.f, 45.f, 1.f, 3.f, .25f});
    const float was = flash.now();
    for (int i = 0; i < 6; ++i) flash.update(50.f, 1.f / 60.f, r);
    CHECK_NEAR((flash.now() - was) / (50.f - was), 1.f - std::pow(1.f - 1.f / 64.f, 6.f), 1e-3f);
    // The same at half the frame rate.
    Exposure slow;
    slow.start(Rule{1.f, 5.f, 45.f, 1.f, 3.f, .25f});
    for (int i = 0; i < 3; ++i) slow.update(50.f, 1.f / 30.f, r);
    CHECK_NEAR(slow.now(), flash.now(), .1f);
}

TEST(it_starts_between_the_limits) {
    Exposure e;
    e.start(Rule{});
    CHECK_NEAR(e.now(), 4.05f, 1e-4f);
    e.start(Rule{50.f, 50.f});
    CHECK_NEAR(e.now(), 10.f, 0.f);
    e.start(Rule{.1f, .5f});
    CHECK_NEAR(e.now(), 1.f, 0.f);
}

TEST_MAIN()

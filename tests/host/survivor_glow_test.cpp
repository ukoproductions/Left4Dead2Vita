// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 the survivors' outlines (source/game/survivor_glow.h) against what was read of the game.
#include <cmath>

#include "noise.h"
#include "survivor_glow.h"
#include "test.h"

namespace {

constexpr float kDt = 1.f / 60.f;

sglow::Mate at(float x, float y = 0) {
    sglow::Mate m;
    m.eye[0] = x;
    m.eye[1] = y;
    return m;
}

float after(sglow::Glow& g, const sglow::Mate& m, bool seen, float seconds, const sglow::Looker& by = sglow::Looker()) {
    for (float t = 0; t < seconds - 1e-4f; t += kDt) g.update(by, m, seen, kDt);
    return g.strength();
}

bool rgb_is(const sglow::Glow& g, const sglow::Mate& m, float r, float gr, float b) {
    float c[3];
    g.color(m, c);
    return fabsf(c[0] - r) < 0.01f && fabsf(c[1] - gr) < 0.01f && fabsf(c[2] - b) < 0.01f;
}

}  // namespace

// Behind a wall somebody appears within half a second, and goes in half a second when they can be seen again.
TEST(behind_a_wall) {
    sglow::Glow g;
    const sglow::Mate m = at(300);
    CHECK_NEAR(after(g, m, true, 2.f), 0.f, 1e-4f);
    g.update(sglow::Looker(), m, false, kDt);
    CHECK_NEAR(g.strength(), 0.f, 1e-4f);
    CHECK_NEAR(after(g, m, false, 0.25f), 0.5f, 0.04f);
    CHECK_NEAR(after(g, m, false, 1.f), 1.f, 1e-4f);
    CHECK(rgb_is(g, m, 0.3f, 0.4f, 1.f));
    CHECK_NEAR(after(g, m, true, 0.25f), 0.5f, 0.05f);
    CHECK_NEAR(after(g, m, true, 0.5f), 0.f, 1e-4f);
    CHECK(rgb_is(g, m, 0, 0, 0));
    // Half there, it goes from the half.
    g.update(sglow::Looker(), m, false, kDt);
    const float half = after(g, m, false, 0.25f);
    g.update(sglow::Looker(), m, true, kDt);
    CHECK_NEAR(g.strength(), half, 0.05f);
    CHECK_NEAR(after(g, m, true, 0.27f), 0.f, 0.02f);
}

// Far away the distance alone does it, also in sight.
TEST(far_away) {
    CHECK_NEAR(sglow::by_distance(0), 0.f, 0);
    CHECK_NEAR(sglow::by_distance(500), 0.f, 0);
    CHECK_NEAR(sglow::by_distance(501), 0.001f, 1e-4f);
    CHECK_NEAR(sglow::by_distance(1000), 0.5f, 1e-4f);
    CHECK_NEAR(sglow::by_distance(1500), 1.f, 0);
    CHECK_NEAR(sglow::by_distance(9000), 1.f, 0);
    sglow::Glow g;
    CHECK_NEAR(after(g, at(1000), true, 2.f), 0.5f, 1e-3f);
    sglow::Looker zoomed;
    zoomed.zoom = 0.5f;
    CHECK_NEAR(after(g, at(1000), true, 2.f, zoomed), 0.f, 1e-3f);
}

// Who is down, held, dead or covered in bile; and who looks while down themselves.
TEST(in_trouble) {
    sglow::Glow g;
    sglow::Mate m = at(200);
    m.down = true;
    after(g, m, true, 1.f);
    CHECK(rgb_is(g, m, 1.f, 0.4f, 0.f));
    m = at(200);
    m.hanging = true;
    after(g, m, true, 1.f);
    CHECK(rgb_is(g, m, 1.f, 0.4f, 0.f));
    m = at(200);
    m.held = true;
    after(g, m, true, 1.f);
    CHECK(rgb_is(g, m, 1.f, 0.4f, 0.f));
    m = at(200);
    m.waits = true;  // v1.0.6 in a rescue closet
    after(g, m, true, 1.f);
    CHECK(rgb_is(g, m, 1.f, 0.4f, 0.f));
    m = at(200);
    m.biled = true;
    after(g, m, true, 1.f);
    CHECK(rgb_is(g, m, 1.f, 0.4f, 0.f));
    sglow::Looker down;
    down.down = true;
    m = at(200);
    after(g, m, true, 0.1f, down);
    CHECK(rgb_is(g, m, 0.3f, 0.4f, 1.f));
}

// Out of the view nothing glows, and who was behind a wall all along is there at once when one turns round.
TEST(turning_round) {
    sglow::Glow g;
    after(g, at(300), false, 1.f);
    CHECK_NEAR(after(g, at(-300), false, 1.f), 0.f, 0);
    CHECK_NEAR(after(g, at(300), false, kDt), 1.f, 1e-4f);
    // 63 degrees to the side is in, 64 is out (a cosine of 0.45).
    CHECK_NEAR(after(g, at(300.f * 0.454f, 300.f * 0.891f), false, kDt), 1.f, 1e-4f);
    CHECK_NEAR(after(g, at(300.f * 0.438f, 300.f * 0.899f), false, kDt), 0.f, 0);
}

TEST(what_counts_as_held) {
    using P = held::Pin;
    CHECK(!sglow::counts_as_held(P::None) && !sglow::counts_as_held(P::Carry) && !sglow::counts_as_held(P::Slam));
    CHECK(sglow::counts_as_held(P::Tongue) && sglow::counts_as_held(P::Choke) && sglow::counts_as_held(P::Pounce) && sglow::counts_as_held(P::Pound) && sglow::counts_as_held(P::Ride));
    CHECK(!sglow::shows_itself(P::Tongue) && !sglow::shows_itself(P::Choke) && !sglow::shows_itself(P::None));
    CHECK(sglow::shows_itself(P::Pounce) && sglow::shows_itself(P::Carry) && sglow::shows_itself(P::Pound) && sglow::shows_itself(P::Ride));
}

TEST_MAIN()

// v1.1.0 for the infected: as loud as they are, in the colour of their health, and only in front.
TEST(as_the_infected_see_them) {
    noise::Level l;
    CHECK(l.outline() == 0.f && !l.can_warp());
    l.make();
    l.update(0.5f, false);
    CHECK_NEAR(l.outline(), 1.f, 1e-4f);
    l.update(1.f, false);  // 40 of 135 less
    CHECK_NEAR(l.outline(), 95.f / 135.f, 1e-3f);
    CHECK(l.can_warp());
    l.make(50.f);  // less than what is there: it does not count
    CHECK_NEAR(l.now(), 95.f, 1e-2f);
    l.update(2.2f, false);
    CHECK(!l.can_warp());
    l.update(1.f, false);
    CHECK(l.outline() == 0.f);
    l.update(0.01f, true);  // held, or down: never silent
    CHECK(l.now() == noise::kMax);

    CHECK_EQ(sglow::health_level(true, false, 300.f, 100.f), 0);
    CHECK_EQ(sglow::health_level(false, true, 1.f, 100.f), 0);
    CHECK_EQ(sglow::health_level(false, false, 24.f, 100.f), 1);
    CHECK_EQ(sglow::health_level(false, false, 39.f, 100.f), 2);
    CHECK_EQ(sglow::health_level(false, false, 40.f, 100.f), 3);

    sglow::Glow g;
    const sglow::Looker by;
    g.by_noise(by, at(5000), 0.5f);
    CHECK_NEAR(g.strength(), 0.5f, 1e-4f);
    float c[3];
    g.health_color(at(5000), 3, false, 0.f, c);
    CHECK_NEAR(c[1], 0.345f, 1e-3f);
    g.by_noise(by, at(-300), 1.f);
    CHECK(g.strength() == 0.f);
}

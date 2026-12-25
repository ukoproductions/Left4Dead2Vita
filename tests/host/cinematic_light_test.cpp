// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0: the light on a held or hanging survivor (game/cinematic_light.h).
#include "game/cinematic_light.h"

#include "test.h"

using cinelight::Cinematic;
using cinelight::Input;
using cinelight::Light;
using cinelight::Why;

static Input at(Why w) {
    Input in;
    in.why = w;
    const float b[3] = {100, 200, 50}, o[3] = {130, 200, 60};
    memcpy(in.body, b, sizeof b);
    memcpy(in.other, o, sizeof o);
    return in;
}
static float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static bool square(const Light& l) {  // an orthonormal frame
    return std::fabs(dot(l.fwd, l.fwd) - 1) < 1e-4f && std::fabs(dot(l.right, l.right) - 1) < 1e-4f && std::fabs(dot(l.up, l.up) - 1) < 1e-4f &&
           std::fabs(dot(l.fwd, l.right)) < 1e-4f && std::fabs(dot(l.fwd, l.up)) < 1e-4f && std::fabs(dot(l.right, l.up)) < 1e-4f;
}

TEST(nobody_held_no_light) {
    Cinematic c;
    const Light& l = c.update(at(Why::None), 0.016f);
    CHECK(!l.on);
    CHECK_NEAR(l.scene, 1.f, 1e-6f);
}

TEST(red_over_a_hunter_a_charger_and_a_ledge) {
    Cinematic c;
    Light l = c.update(at(Why::Pounced), 0.016f);
    CHECK(l.on && square(l));
    CHECK_NEAR(l.pos[0], 130.f, 1e-3f);
    CHECK_NEAR(l.pos[2], 150.f, 1e-3f);
    CHECK_NEAR(l.fwd[2], -1.f, 1e-6f);
    CHECK_NEAR(l.fov, 68.f, 1e-3f);
    // 3 x 7 x 0.25 x 2.5 x 0.4 and so on, at once; the scene at 0.4.
    CHECK_NEAR(l.rgb[0], 5.25f, 1e-3f);
    CHECK_NEAR(l.rgb[1], 0.525f, 1e-3f);
    CHECK_NEAR(l.rgb[2], 0.0875f, 1e-3f);
    CHECK_NEAR(l.scene, 0.4f, 1e-6f);
    CHECK_NEAR(cinelight::to_display(l.scene), 0.6594f, 1e-3f);
    l = c.update(at(Why::Pounded), 0.016f);
    CHECK_NEAR(l.pos[0], 130.f, 1e-3f);
    CHECK_NEAR(l.pos[2], 180.f, 1e-3f);
    CHECK_NEAR(l.fov, 70.f, 1e-3f);
    l = c.update(at(Why::Ledge), 0.016f);
    CHECK_NEAR(l.pos[0], 100.f, 1e-3f);
    CHECK_NEAR(l.pos[2], 170.f, 1e-3f);
    CHECK_NEAR(l.rgb[0], 5.25f, 1e-3f);
}

TEST(yellow_under_a_jockey) {
    Cinematic c;
    const Light& l = c.update(at(Why::Ridden), 0.016f);
    CHECK_NEAR(l.pos[2], 170.f, 1e-3f);
    CHECK_NEAR(l.rgb[0], 0.525f, 1e-3f);
    CHECK_NEAR(l.rgb[1], 0.525f, 1e-3f);
    CHECK_NEAR(l.rgb[2], 0.f, 1e-6f);
    CHECK_NEAR(l.scene, 0.4f, 1e-6f);
}

TEST(white_and_no_darkening_when_dragged_or_healing) {
    Cinematic c;
    Light l = c.update(at(Why::Dragged), 0.016f);
    CHECK_NEAR(l.pos[2], 140.f, 1e-3f);
    CHECK_NEAR(l.fov, 60.f, 1e-3f);
    CHECK_NEAR(l.rgb[0], 1.3125f, 1e-3f);
    CHECK_NEAR(l.rgb[2], 1.3125f, 1e-3f);
    CHECK_NEAR(l.scene, 1.f, 1e-6f);
    Input in = at(Why::HealSelf);
    in.yaw_deg = 90;
    l = c.update(in, 0.016f);
    CHECK_NEAR(l.pos[0], 100.f, 1e-3f);
    CHECK_NEAR(l.pos[1], 290.f, 1e-3f);
    CHECK_NEAR(l.pos[2], 190.f, 1e-3f);
    CHECK_NEAR(l.fov, 40.f, 1e-3f);
    CHECK(square(l));
    // It looks at the survivor's origin.
    const float to[3] = {in.body[0] - l.pos[0], in.body[1] - l.pos[1], in.body[2] - l.pos[2]};
    CHECK_NEAR(dot(l.fwd, to), std::sqrt(dot(to, to)), 1e-3f);
}

TEST(hanging_from_a_tongue_comes_up_over_three_seconds) {
    Cinematic c;
    Input in = at(Why::Hung);
    in.pull[0] = 0;
    in.pull[1] = -2;  // any length
    Light l = c.update(in, 0.1f);
    CHECK_NEAR(l.pos[0], 100.f, 1e-3f);
    CHECK_NEAR(l.pos[1], 155.f, 1e-3f);
    CHECK_NEAR(l.pos[2], 130.f, 1e-3f);
    CHECK_NEAR(l.rgb[0], 0.f, 1e-6f);
    CHECK_NEAR(l.scene, 1.f, 1e-6f);
    CHECK(square(l));
    const float to[3] = {0, 45, 50 + 36 - 130.f};
    CHECK_NEAR(dot(l.fwd, to), std::sqrt(dot(to, to)), 1e-3f);
    for (int i = 0; i < 15; ++i) l = c.update(in, 0.1f);
    CHECK_NEAR(l.scene, 0.7f, 1e-3f);
    CHECK_NEAR(l.rgb[0], 3 * 7 * 0.5f * 0.625f * 0.7f, 1e-2f);
    for (int i = 0; i < 20; ++i) l = c.update(in, 0.1f);
    CHECK_NEAR(l.scene, 0.4f, 1e-4f);
    CHECK_NEAR(l.rgb[0], 5.25f, 1e-3f);
    // Dragged first: the timer runs from when the light came on.
    Cinematic d;
    d.update(at(Why::Dragged), 0.1f);
    for (int i = 0; i < 30; ++i) d.update(at(Why::Dragged), 0.1f);
    CHECK_NEAR(d.update(in, 0.1f).scene, 0.4f, 1e-4f);
    // And again from nothing after it went out.
    d.update(at(Why::None), 0.1f);
    CHECK_NEAR(d.update(in, 0.1f).scene, 1.f, 1e-4f);
}

TEST_MAIN()

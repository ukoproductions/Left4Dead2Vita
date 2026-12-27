// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.5 what a dead survivor's player sees (source/game/spectator.h).
#include <cmath>
#include <cstring>
#include <vector>

#include "box_map.h"
#include "collision.h"
#include "spectator.h"
#include "test.h"

using namespace spectate;

namespace {

constexpr float kFrame = 1.f / 60.f;

struct Game {
    BoxMap map;
    coll::World world;
    std::vector<Target> all{{0, false, 0}, {1, false, 0}, {2, false, 0}};
    Spectator s;
    float look[2] = {30.f, 0.f};
    Subject who;
    float pos[3] = {0, 0, 62.f}, ang[3] = {0, 0, 0};

    Game() {
        map.box(-2048, -2048, -64, 2048, 2048, 0);
        map.box(400, -2048, 0, 420, 2048, 512);  // a wall
    }
    void go() { world.init(map.view()); }
    void step(float seconds, Input in = {}, bool dead = true) {
        const int n = static_cast<int>(seconds / kFrame + 0.5f);
        for (int k = 0; k < n; ++k) {
            for (Target& t : all)
                if (t.dead) t.dead_for += kFrame;
            s.update(dead, look, in, all.data(), static_cast<int>(all.size()), kFrame);
            in.next = in.previous = in.mode = false;
            if (s.view() == View::None) continue;
            float from[3];
            memcpy(from, pos, sizeof from);
            who.eye = s.view() == View::Body ? kDeadEye : 62.f;
            s.camera(who, world, from, kFrame, pos, ang);
        }
    }
    void press(bool Input::*what) {
        Input in;
        in.*what = true;
        step(kFrame, in);
    }
    float far_off() const {  // from the feet, across the ground
        return hypotf(pos[0] - who.feet[0], pos[1] - who.feet[1]);
    }
};

}  // namespace

TEST(the_camera_stays_with_the_body_for_six_seconds) {
    Game g;
    g.go();
    g.step(kFrame, {}, false);
    CHECK(g.s.view() == View::None);
    g.step(1.f);
    CHECK(g.s.view() == View::Body);
    CHECK(g.s.target() == -1);
    CHECK_NEAR(g.ang[0], 30.f, 0.01f);        // the view goes on from where the player looked
    CHECK_NEAR(g.far_off(), 16.f + 48.f, 2.f);  // 48 units further each second
    g.step(2.f);
    CHECK_NEAR(g.far_off(), 96.f, 0.5f);      // and no further than this
    CHECK_NEAR(g.pos[2], kDeadEye, 0.5f);
    g.press(&Input::next);
    CHECK(g.s.view() == View::Body);          // no skipping it
    g.step(2.9f);
    CHECK(g.s.view() == View::Body);
    g.step(0.3f);
    CHECK(g.s.view() == View::Chase);
    CHECK(g.s.target() == 0);
}

TEST(the_keys_go_round_the_living) {
    Game g;
    g.go();
    g.all[1].dead = true;
    g.all[1].dead_for = 100.f;
    g.step(6.2f);
    CHECK(g.s.target() == 0);
    g.press(&Input::next);
    CHECK(g.s.target() == 2);
    g.press(&Input::next);
    CHECK(g.s.target() == 0);
    g.press(&Input::previous);
    CHECK(g.s.target() == 2);
    // The one who is watched dies: watched for six seconds more, from behind; then the first of the living.
    g.press(&Input::mode);
    CHECK(g.s.view() == View::Eyes);
    g.all[2].dead = true;
    g.step(5.9f);
    CHECK(g.s.target() == 2);
    CHECK(g.s.view() == View::Chase);
    g.step(0.3f);
    CHECK(g.s.target() == 0);
    CHECK(g.s.view() == View::Eyes);  // as chosen
    // Nobody left.
    g.all[0].dead = true;
    g.step(6.2f);
    CHECK(g.s.view() == View::Body);
    CHECK(g.s.target() == -1);
    // Alive again, and dead again later: the view chosen last.
    g.step(kFrame, {}, false);
    CHECK(g.s.view() == View::None);
    for (Target& t : g.all) t = Target{t.id, false, 0};
    g.step(6.2f);
    CHECK(g.s.view() == View::Eyes);
}

TEST(the_view_swings_behind_whom_it_watches) {
    Game g;
    g.go();
    g.who.yaw = 170.f;
    g.look[0] = 10.f;
    g.step(6.2f);  // nobody touched the stick: it has begun to swing
    const float then = g.ang[0];
    CHECK(then > 10.f);
    g.step(6.f);
    CHECK_NEAR(g.ang[0], 185.f, 1.f);  // 15 to the side
    CHECK_NEAR(g.ang[1], 15.f, 0.5f);  // 15 down
    CHECK_NEAR(g.ang[2], 0.f, 1e-6f);
    // Turned by hand it stays for three seconds.
    Input in;
    in.left = -1.f;
    g.step(0.5f, in);
    const float mine = g.ang[0];
    g.step(2.9f);
    CHECK_NEAR(g.ang[0], mine, 0.01f);
    g.step(1.f);
    CHECK(g.ang[0] > mine + 10.f);
}

TEST(the_camera_does_not_go_through_walls) {
    Game g;
    g.go();
    g.who.feet[0] = 380.f;  // 20 before the wall, seen from its side
    g.look[0] = 180.f;
    g.who.yaw = 165.f;
    g.step(8.f);
    CHECK(g.s.view() == View::Chase);
    CHECK(g.pos[0] < 400.f - 5.9f);
    CHECK(g.pos[0] > 385.f);
}

TEST(through_the_eyes) {
    Game g;
    g.go();
    g.who.feet[1] = 100.f;
    g.who.yaw = 77.f;
    g.who.pitch = -5.f;
    g.who.roll = 20.f;
    g.step(6.1f);
    g.press(&Input::mode);
    CHECK(g.s.view() == View::Eyes);
    CHECK_NEAR(g.pos[1], 100.f, 1e-4f);
    CHECK_NEAR(g.pos[2], 62.f, 1e-4f);
    CHECK_NEAR(g.ang[0], 77.f, 1e-4f);
    CHECK_NEAR(g.ang[1], -5.f, 1e-4f);
    CHECK_NEAR(g.ang[2], 20.f, 1e-4f);
    g.press(&Input::mode);
    CHECK(g.s.view() == View::Chase);
    CHECK(g.far_off() < 20.f);  // the camera leaves from close by again
}

TEST_MAIN()

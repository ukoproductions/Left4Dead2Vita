// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 what a chapter hands to the next (game/handover.h): where things and survivors come to be.
#include <math.h>

#include "handover.h"
#include "nav_maker.h"
#include "test.h"

using namespace handover;

namespace {

// Two saferooms of three areas each, a hall between them; the first one's door stands in its last area.
struct Level {
    NavMaker n;
    Rooms rooms;
    Level() {
        const uint32_t safe = navm::kNavCheckpoint;
        const int a = n.area(0, 0, 100, 100, 0, safe), b = n.area(100, 0, 300, 100, 0, safe), c = n.area(300, 0, 340, 100, 0, safe);
        const int h = n.area(340, 0, 2000, 100, 0);
        const int d = n.area(2000, 0, 2040, 100, 64, safe), e = n.area(2040, 0, 2300, 100, 64, safe);
        n.link(a, b), n.link(b, c), n.link(c, h), n.link(h, d), n.link(d, e);
        CHECK(n.build());
        rooms = n.mesh.saferooms();
    }
};
bool yes(const float*, bool) { return true; }
bool no(const float*, bool) { return false; }

}  // namespace

TEST(what_goes_along_keeps_its_place_at_the_landmark) {
    Join j;
    const float was[3] = {100, 200, 30}, is[3] = {-5000, 70, -10};
    memcpy(j.was, was, sizeof was), memcpy(j.is, is, sizeof is);
    float p[3] = {110, 190, 40};
    j.carry(p);
    CHECK_NEAR(p[0], -4990, 1e-3);
    CHECK_NEAR(p[1], 60, 1e-3);
    CHECK_NEAR(p[2], 0, 1e-3);
    CHECK_NEAR(j.carry_yaw(30), 30, 1e-3);
    // Cold Stream's third and fourth chapter: half round about the landmark, and as high as before.
    j.turned = turns("ColdStream3_coldstream4");
    CHECK(j.turned);
    CHECK(!turns("landmark_C") && !turns(""));
    float q[3] = {110, 190, 40};
    j.carry(q);
    CHECK_NEAR(q[0], -5010, 1e-3);
    CHECK_NEAR(q[1], 80, 1e-3);
    CHECK_NEAR(q[2], 0, 1e-3);
    CHECK_NEAR(j.carry_yaw(30), 210, 1e-3);
}

TEST(the_first_saferoom_is_the_one_at_the_landmark) {
    Level l;
    CHECK_EQ(static_cast<int>(l.rooms.size()), 2);
    const float near_first[3] = {-300, 50, 0}, near_last[3] = {1500, 50, 0};
    const int first = room_at(l.rooms, near_first), last = room_at(l.rooms, near_last);
    CHECK(first >= 0 && last >= 0 && first != last);
    const Box b = around(l.rooms[static_cast<size_t>(first)], kAround);
    const float in[3] = {-140, 240, 100}, out[3] = {-160, 50, 0}, far[3] = {600, 50, 0};
    CHECK(b.holds(in));
    CHECK(!b.holds(out) && !b.holds(far));
    CHECK_EQ(room_at(Rooms(), near_first), -1);
}

TEST(of_the_loose_props_four_go_along) {
    CHECK(prop_goes_along("weapon_gascan") && prop_goes_along("weapon_propanetank") && prop_goes_along("weapon_oxygentank") && prop_goes_along("weapon_gnome"));
    CHECK(!prop_goes_along("weapon_fireworkcrate"));
}

TEST(a_survivor_stands_where_it_stood_unless_something_is_there) {
    Level l;
    uint32_t rng = 7;
    const float want[3] = {150, 50, 0};
    float at[3];
    CHECK(near_spot(l.n.mesh, want, false, yes, yes, &rng, at));
    CHECK(at[0] == want[0] && at[1] == want[1] && at[2] == want[2]);
    // Its place is taken: somewhere within 150 units, on an area.
    const Free but_there = [&](const float p[3], bool) { return fabsf(p[0] - want[0]) > 32 || fabsf(p[1] - want[1]) > 32; };
    for (int k = 0; k < 200; ++k) {
        CHECK(near_spot(l.n.mesh, want, false, but_there, yes, &rng, at));
        CHECK(but_there(at, false));
        CHECK(at[0] >= 0 && at[0] <= 300 && at[1] >= 0 && at[1] <= 100 && at[2] == 0);
    }
    // Nothing within 150: within 1000.
    const Free far_off = [&](const float p[3], bool) { return p[0] > 400; };
    CHECK(near_spot(l.n.mesh, want, false, far_off, yes, &rng, at));
    CHECK(at[0] > 400 && at[0] <= 1150);
    // Nothing at all, or no floor under any place: it stays where it wanted to be.
    CHECK(!near_spot(l.n.mesh, want, true, no, yes, &rng, at));
    CHECK(at[0] == want[0] && at[1] == want[1]);
    CHECK(!near_spot(l.n.mesh, want, false, but_there, no, &rng, at));
}

TEST(the_others_stand_anywhere_in_the_room_but_not_in_its_door) {
    Level l;
    const float mark[3] = {0, 0, 0};
    const navm::NavMesh::Saferoom& room = l.rooms[static_cast<size_t>(room_at(l.rooms, mark))];
    const std::vector<float> doors = {338, 50, 50};
    uint32_t rng = 3;
    int small = 0;
    for (int k = 0; k < 600; ++k) {
        float at[3];
        CHECK(room_spot(l.n.mesh, room, doors, yes, &rng, at));
        CHECK(at[0] >= 0 && at[0] <= 300 && at[1] >= 0 && at[1] <= 100 && at[2] == 0);
        small += at[0] < 100;
    }
    CHECK(small > 140 && small < 260);  // the smaller of the two areas is a third of the floor
    float at[3];
    CHECK(!room_spot(l.n.mesh, room, doors, no, &rng, at));
}

TEST_MAIN()

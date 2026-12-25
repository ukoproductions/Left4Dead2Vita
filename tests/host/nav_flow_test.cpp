// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 how far along the map a place is, as the game measures it (game/navmesh.h: the goal, the flow
// measured back from it, the main route), and the volumes that change nav areas.
#include <math.h>

#include "nav_maker.h"
#include "test.h"

using namespace navm;

namespace {

// A row of `n` areas of 100 x 100 along x, linked both ways.
void row(NavMaker* k, int n, float x0 = 0, float y0 = 0, float z = 0) {
    const int first = static_cast<int>(k->m.areas.size());
    for (int i = 0; i < n; ++i) {
        k->area(x0 + 100.f * i, y0, x0 + 100.f * i + 100.f, y0 + 100.f, z);
        if (i) k->link(first + i - 1, first + i);
    }
}

}  // namespace

TEST(flow_is_measured_back_from_the_goal) {
    NavMaker k;
    row(&k, 10);                                     // 0..9
    row(&k, 3, 400, 100);                            // 10..12, beside 4, 5, 6: a dead end from 4 on
    k.m.areas[10].x1 = 500;
    for (int i = 10; i < 13; ++i) k.m.areas[static_cast<size_t>(i)].y0 = 100.f + 100.f * (i - 10), k.m.areas[static_cast<size_t>(i)].y1 = 200.f + 100.f * (i - 10),
                                  k.m.areas[static_cast<size_t>(i)].x0 = 400, k.m.areas[static_cast<size_t>(i)].x1 = 500;
    for (auto& c : k.m.areas[10].conn) c.clear();
    for (auto& c : k.m.areas[11].conn) c.clear();
    for (auto& c : k.m.areas[12].conn) c.clear();
    k.link(4, 10), k.link(10, 11), k.link(11, 12);
    const int behind = k.area(-100, 0, 0, 100);
    k.link(behind, 0);
    const int apart = k.area(5000, 0, 5100, 100);
    CHECK(k.build());
    k.mesh.compute_flow(0, 9);
    CHECK_EQ(k.mesh.goal(), 9);
    CHECK_NEAR(k.mesh.flow(0), 0.f, 0.01f);
    CHECK_NEAR(k.mesh.flow(5), 500.f, 0.01f);
    CHECK_NEAR(k.mesh.flow(9), 900.f, 0.01f);
    CHECK_NEAR(k.mesh.flow(10), 300.f, 0.01f);       // a dead end counts back
    CHECK_NEAR(k.mesh.flow(12), 100.f, 0.01f);
    CHECK_NEAR(k.mesh.flow(behind), -100.f, 0.01f);  // behind the start: less than 0
    CHECK(k.mesh.has_flow(behind));
    CHECK(!k.mesh.has_flow(apart));
    CHECK_NEAR(k.mesh.from_start(12), 700.f, 0.01f);
    CHECK_NEAR(k.mesh.from_start(apart), -1.f, 0.01f);
    CHECK_NEAR(k.mesh.max_flow(), 900.f, 0.01f);
    k.mesh.compute_route(nullptr);
    CHECK_EQ(k.mesh.route().size(), size_t(10));
    CHECK_NEAR(k.mesh.route_length(), 900.f, 0.01f);
    CHECK_EQ(k.mesh.onward(4), 5);
    CHECK_EQ(k.mesh.onward(12), 11);                 // the only way on
}

TEST(flow_climbs_66_and_drops_240) {
    NavMaker k;
    k.area(0, 0, 100, 100, 0);
    k.area(100, 0, 200, 100, 60);                    // a climb of 60: fine
    k.area(200, 0, 300, 100, 300);                   // one of 240: not
    k.area(300, 0, 400, 100, 60);                    // the drop of 240 from there: fine
    k.link(0, 1), k.link(1, 2), k.link(2, 3);
    CHECK(k.build());
    k.mesh.compute_flow(2, 3);
    CHECK_EQ(k.mesh.goal(), 3);
    CHECK(!k.mesh.has_flow(0));                      // cannot climb to 2 any more
    k.mesh.compute_flow(0, 3);
    CHECK_EQ(k.mesh.goal(), -1);                     // [Ours] then it is measured from the start
    CHECK_NEAR(k.mesh.flow(0), 0.f, 0.01f);
    CHECK(k.mesh.flow(3) > k.mesh.flow(1));
    CHECK(k.mesh.from_start(3) > 0);                 // this one asks nothing of the climbs
}

TEST(route_avoids_the_dark_and_ladders_cost) {
    NavMaker k;
    row(&k, 5);                                      // 0..4 the short way, dark in the middle
    k.area(0, 100, 500, 200);                        // 5 beside it, bright
    k.m.areas[2].light = 0.f;                        // [Bin] x 3 when pitch dark
    k.link(0, 5), k.link(5, 4);
    CHECK(k.build());
    CHECK_EQ(int(k.sights.light()[0]), 255);
    CHECK_EQ(int(k.sights.light()[2]), 0);
    k.mesh.compute_flow(0, 4);
    k.mesh.compute_route(nullptr);
    CHECK_EQ(k.mesh.route().size(), size_t(5));      // 400 along the row; 2 x 223.6 = 447 beside it
    k.mesh.compute_route(k.sights.light());
    CHECK_EQ(k.mesh.route().size(), size_t(3));      // 600 now
    CHECK_NEAR(k.mesh.route_length(), 2.f * sqrtf(200.f * 200.f + 100.f * 100.f), 0.1f);
}

TEST(goal_the_first_hint_that_fits) {
    NavMaker k;
    row(&k, 12);
    k.m.areas[0].l4d2_flags = kNavPlayerStart | kNavCheckpoint;
    k.m.areas[10].l4d2_flags = k.m.areas[11].l4d2_flags = kNavCheckpoint;
    k.m.areas[11].x1 = 1400;                         // the larger one
    k.m.areas[6].l4d2_flags = kNavFinale;
    CHECK(k.build());
    NavMesh::GoalHints h;
    CHECK_EQ(k.mesh.goal_area(h), 6);                // nothing but a FINALE area
    h.exits = {1500, 50, 32};
    CHECK_EQ(k.mesh.goal_area(h), 11);               // the largest area of the room with a way out
    h.exits = {50, 50, 32};
    CHECK_EQ(k.mesh.goal_area(h), 0);                // [Bin] that is why leftover level changes must go
    const float target[3] = {350, 50, 10};
    h.target = target;
    CHECK_EQ(k.mesh.goal_area(h), 3);
    h = NavMesh::GoalHints();
    h.finales = {250, 50, 10};                       // on plain ground: no good
    CHECK_EQ(k.mesh.goal_area(h), 6);
    h.finales = {680, 50, 10};
    CHECK_EQ(k.mesh.goal_area(h), 6);
    const std::vector<NavMesh::Saferoom> rooms = k.mesh.saferooms(&h);
    CHECK_EQ(rooms.size(), size_t(2));
}

TEST(volumes_mark_nav_areas) {
    NavMaker k;
    row(&k, 6);
    CHECK(k.build());
    const float mn[3] = {150, 20, -10}, mx[3] = {350, 80, 50};
    auto in = [](const float*, const float*) { return true; };
    CHECK_EQ(k.mesh.apply_region(mn, mx, kNavNoMobs | kNavEmpty, kMeshMobOnly, false, in), 3);  // 1, 2, 3
    CHECK_EQ(k.mesh.spawn_attr(0), 0u);
    CHECK_EQ(k.mesh.spawn_attr(2), uint32_t(kNavNoMobs | kNavEmpty));
    CHECK_EQ(k.mesh.mesh_attr(3) & kMeshMobOnly, uint32_t(kMeshMobOnly));
    CHECK_EQ(k.mesh.apply_region(mn, mx, kNavEmpty, 0, true, in), 3);                          // remove_attributes
    CHECK_EQ(k.mesh.spawn_attr(2), uint32_t(kNavNoMobs));
    k.mesh.compute_flow(0, 5);
    CHECK_EQ(k.mesh.goal(), -1);                     // nobody walks through MOB_ONLY areas
    k.mesh.reset_attributes();
    CHECK_EQ(k.mesh.spawn_attr(2), 0u);
    k.mesh.compute_flow(0, 5);
    CHECK_EQ(k.mesh.goal(), 5);
}

TEST(search_goes_over_one_way_links_and_stops) {
    NavMaker k;
    row(&k, 8);
    const int up = k.area(0, -100, 100, 0, 200);     // drops onto 0 only
    k.link(up, 0, false);
    CHECK(k.build());
    float c[3];
    k.mesh.middle(0, c);
    std::vector<int> got;
    auto all = [&](int a) { got.push_back(a); return true; };
    k.mesh.search_around(0, c, 1000.f, false, all);
    CHECK_EQ(got.size(), size_t(8));
    got.clear();
    k.mesh.search_around(0, c, 1000.f, true, all);
    CHECK_EQ(got.size(), size_t(9));                 // and where one comes from
    got.clear();
    k.mesh.search_around(0, c, 250.f, false, all);
    CHECK_EQ(got.size(), size_t(3));                 // [SDK] by the nearest point: 1 at 50, 2 at 150; 3 at 250 is out
    got.clear();
    k.mesh.search_around(0, c, 1000.f, false, [&](int a) { got.push_back(a); return a != 3; });
    CHECK_EQ(got.size(), size_t(4));                 // no further than 3
}

// [SDK] func_nav_blocker, CNavArea::IsBlocked: [Data] ten of them are for one team only ("teamToBlock").
TEST(blockers_for_one_team) {
    NavMaker k;
    row(&k, 5);
    CHECK(k.build());
    using navm::NavMesh;
    const float from[3] = {50, 50, 0}, to[3] = {450, 50, 0};
    navm::Path way;
    auto open = [&](int team) { return k.mesh.find_path(from, to, 18.f, 16.f, &way, 0.f, false, team); };
    CHECK(open(NavMesh::kSurvivors) && open(NavMesh::kInfected) && open(NavMesh::kAnyTeam));
    k.mesh.set_blockers({210, 0, -10, 290, 100, 60, 3, 0});
    CHECK(k.mesh.blocked(2, NavMesh::kInfected) && !k.mesh.blocked(2, NavMesh::kSurvivors) && k.mesh.blocked(2));
    CHECK(open(NavMesh::kSurvivors) && !open(NavMesh::kInfected) && !open(NavMesh::kAnyTeam));
    k.mesh.set_blockers({210, 0, -10, 290, 100, 60, 3, 0, 230, 0, 0, 240, 100, 60, 2, 0});
    CHECK(!open(NavMesh::kSurvivors) && !open(NavMesh::kInfected));
    k.mesh.set_blockers({210, 0, -10, 290, 100, 60, -1, 0});
    CHECK(!open(NavMesh::kSurvivors) && !open(NavMesh::kInfected) && !k.mesh.blocked(1));
    k.mesh.set_blockers({});
    CHECK(open(NavMesh::kAnyTeam));
}

// v0.67.0 [Bin] "affectsFlow": the way to the map's end does not lead through it either, once it is measured anew.
TEST(blockers_and_the_way) {
    NavMaker k;
    row(&k, 5);
    CHECK(k.build());
    k.mesh.compute_flow(0, 4);
    CHECK_EQ(k.mesh.goal(), 4);
    CHECK(!k.mesh.set_blockers({210, 0, -10, 290, 100, 60, 2, 0}));  // one that does not
    k.mesh.remeasure(nullptr);
    CHECK_EQ(k.mesh.goal(), 4);
    CHECK(k.mesh.set_blockers({210, 0, -10, 290, 100, 60, 2, 1}));
    CHECK(!k.mesh.set_blockers({210, 0, -10, 290, 100, 60, 2, 1}));  // the same as before
    CHECK_EQ(k.mesh.goal(), 4);                                       // not yet
    k.mesh.remeasure(nullptr);
    CHECK_EQ(k.mesh.goal(), -1);
    CHECK(k.mesh.set_blockers({}));
    k.mesh.remeasure(nullptr);
    CHECK_EQ(k.mesh.goal(), 4);
    CHECK(!k.mesh.set_blockers({210, 0, -10, 290, 100, 60, 3, 1}));  // [Bin] 0x102ee1f6 asks for the survivors
}

TEST_MAIN()

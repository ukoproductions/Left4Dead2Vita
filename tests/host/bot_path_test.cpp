// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.3: how a survivor bot finds its way and walks it (source/game/bot_path.*, bot_feet.*), and what of a
// map stands in it (ent::System::way_thing, platform). The rules are the game's (docs/SPEC_survivor_bots.md
// sections 12 and 13).
#include <math.h>
#include <string.h>

#include "bot_feet.h"
#include "box_map.h"
#include "collision.h"
#include "entities.h"
#include "infected_way.h"
#include "movement.h"
#include "nav_maker.h"
#include "test.h"

namespace {

// A bot on a map of boxes with a nav mesh: it thinks ten times a second and moves sixty times.
struct Walk {
    BoxMap map;
    NavMaker nav;
    coll::World w;
    move::State mv;
    move::Params mp;
    bpath::Feet feet;
    bpath::World bw;
    bpath::Shape sh;
    bpath::Cost cost;
    uint32_t rng = 7;
    float yaw = 0;
    int stuck = 0;       // how often it said so
    float highest = -1e9f, widest = -1e9f;

    void start(float x, float y, float z) {
        CHECK(nav.build());
        w.init(map.view());
        mp.max_speed = 220.f;
        const float at[3] = {x, y, z};
        move::spawn(mv, at, w, mp);
        bw.solid = &w;
        bw.nav = &nav.mesh;
        cost.nav = &nav.mesh;
        feet.put(mv.pos);
    }
    int area() const { return nav.mesh.find_area(mv.pos); }
    void think(const bpath::Errand& e) {
        feet.think(bw, sh, cost, e, area(), false, yaw, 0.1f, &rng, &mv);
        if (feet.want.stuck) ++stuck;
        if (feet.want.look) yaw = atan2f(feet.want.at[1] - mv.pos[1], feet.want.at[0] - mv.pos[0]) * 57.29578f;
    }
    void move(float dt) {
        const bpath::Keys k = feet.press(&nav.mesh, mv, yaw, dt);
        move::Input in;
        in.forward = k.forward;
        in.right = k.right;
        in.jump = k.jump;
        in.yaw_deg = yaw;
        in.auto_duck = true;
        move::update(mv, in, dt, w, mp);
        highest = fmaxf(highest, mv.pos[2]);
        widest = fmaxf(widest, mv.pos[1]);
    }
    // Until it stands within 40 of the place: how long that took, or -1.
    float go(const bpath::Errand& e, float most) {
        for (int f = 0; f < static_cast<int>(most * 60.f); ++f) {
            if (f % 6 == 0) think(e);
            move(1.f / 60.f);
            if (hypotf(mv.pos[0] - e.to[0], mv.pos[1] - e.to[1]) < 40.f && fabsf(mv.pos[2] - e.to[2]) < 20.f) return static_cast<float>(f) / 60.f;
        }
        return -1.f;
    }
};

bpath::Errand place(float x, float y, float z) {
    bpath::Errand e;
    e.go = true;
    e.to[0] = x, e.to[1] = y, e.to[2] = z;
    return e;
}

bpath::Errand person(int who, float x, float y, float z) {
    bpath::Errand e = place(x, y, z);
    e.whom = who;
    return e;
}

// Four areas in a row along +X, 200 long each, on one floor.
void row(Walk* k, float floor = 0) {
    k->map.box(-400, -400, floor - 32, 1200, 400, floor);
    int was = -1;
    for (int i = 0; i < 4; ++i) {
        const int a = k->nav.area(static_cast<float>(i) * 200.f, -100, static_cast<float>(i) * 200.f + 200.f, 100, floor);
        if (was >= 0) k->nav.link(was, a);
        was = a;
    }
}

}  // namespace

TEST(what_a_way_costs) {
    NavMaker n;
    const int a = n.area(0, 0, 200, 200), b = n.area(200, 0, 400, 200), low = n.area(400, 0, 600, 200, -118.f), high = n.area(0, 200, 200, 400, 40.f),
              top = n.area(0, 400, 200, 600, 120.f), wall = n.area(200, 200, 400, 400, 0.f);
    n.link(a, b);
    n.link(b, low);
    n.link(a, high);
    n.link(high, top);
    n.link(b, wall);
    CHECK(n.build());
    bpath::Cost c;
    c.nav = &n.mesh;
    c.who = 0;  // cos(0) = 1: ten times the length and as much again, for every area
    const float flat = c.cost(a, b, nullptr);
    CHECK_NEAR(flat, 200.f * (1.f + 20.f), 1e-2f);
    // Up to 18 it steps, up to 57 it jumps (twice the length), above that it cannot.
    CHECK_NEAR(c.cost(a, high, nullptr), sqrtf(200.f * 200.f + 40.f * 40.f) * 2.f * 21.f, 0.5f);
    CHECK(c.cost(high, top, nullptr) < 0);
    // Down it goes to 200 deep, dearer the deeper.
    CHECK_NEAR(c.cost(b, low, nullptr), sqrtf(200.f * 200.f + 118.f * 118.f) * (1.f + 100.f / 82.f) * 21.f, 0.5f);
    // Fire: a hundred times (over the taste of it), and not at all for one that takes its time.
    c.burns = [&](int area) { return area == b; };
    CHECK_NEAR(c.cost(a, b, nullptr), 200.f * (100.f + 20.f), 0.5f);
    CHECK_NEAR(c.cost(b, a, nullptr), flat, 0.5f);
    c.hurry = false;
    CHECK(c.cost(a, b, nullptr) < 0);
    c.burns = nullptr;
    // Water: from 18 deep, ten times and up; a place no human sees: ten times; the dearest of them counts.
    c.water = [&](int area) { return area == b ? 37.5f : 0.f; };
    CHECK_NEAR(c.cost(a, b, nullptr), 200.f * (15.f + 20.f), 0.5f);
    c.seen = [](int) { return false; };
    CHECK_NEAR(c.cost(a, b, nullptr), 200.f * (15.f + 20.f), 0.5f);
    CHECK_NEAR(c.cost(b, a, nullptr), 200.f * (10.f + 20.f), 0.5f);
}

TEST(it_walks_to_a_place_and_stops_there) {
    Walk k;
    row(&k);
    k.start(20, 0, 0);
    const float t = k.go(place(760, 30, 0), 8.f);
    CHECK(t > 3.f && t < 4.5f);  // 740 units at 220
    CHECK_EQ(k.feet.planned(), 1);
    // Told to stand it stands.
    bpath::Errand none;
    for (int f = 0; f < 60; ++f) {
        if (f % 6 == 0) k.think(none);
        k.move(1.f / 60.f);
    }
    CHECK(hypotf(k.mv.vel[0], k.mv.vel[1]) < 1.f);
    CHECK(!k.feet.walker.has_route());
    CHECK_EQ(k.stuck, 0);
}

// [Bin] only some errands look ahead along the way (Errand::ahead) and leave points out; all others go from one
// point to the next.
TEST(who_looks_ahead_leaves_points_out) {
    float took[2], side[2];
    for (int ahead = 0; ahead < 2; ++ahead) {
        Walk k;
        k.map.box(-400, -400, -32, 1200, 400, 0);  // open floor; the areas lead round by one side of it
        const int a = k.nav.area(0, -100, 200, 100), b = k.nav.area(200, 60, 250, 100), c = k.nav.area(250, -100, 700, 100);
        k.nav.link(a, b);
        k.nav.link(b, c);
        k.start(20, 0, 0);
        bpath::Errand e = place(660, 0, 0);
        e.ahead = ahead ? 200.f : 0.f;
        took[ahead] = k.go(e, 8.f);
        side[ahead] = k.widest;
        CHECK_EQ(k.stuck, 0);
    }
    CHECK(took[0] > 0 && took[1] > 0);
    CHECK(side[0] > 50.f);  // through the narrow area
    CHECK(side[1] < side[0] - 15.f && took[1] < took[0]);
}

TEST(it_jumps_onto_a_ledge) {
    Walk k;
    k.map.box(-400, -400, -32, 400, 400, 0);
    k.map.box(400, -400, -32, 1200, 400, 48);
    const int a = k.nav.area(0, -100, 200, 100), b = k.nav.area(200, -100, 400, 100), c = k.nav.area(400, -100, 700, 100, 48.f);
    k.nav.link(a, b);
    k.nav.link(b, c);
    k.start(20, 0, 0);
    CHECK(k.go(place(600, 0, 48), 10.f) > 0);
    CHECK_EQ(k.stuck, 0);
}

// [SDK] PathFollower::Avoid feels ahead a little to its left and to its right. (Squarely against something it
// does nothing: the mesh keeps its ways off what is that wide.)
TEST(it_steps_round_the_corner_of_what_stands_in_its_way) {
    Walk k;
    row(&k);
    k.map.box(380, -60, 0, 440, -4, 100);
    k.start(20, 0, 0);
    CHECK(k.go(place(760, 0, 0), 12.f) > 0);
}

TEST(it_climbs_over_what_is_low_enough) {
    Walk k;
    row(&k);
    k.map.box(380, -400, 0, 420, 400, 44);  // a wall across the whole of it
    k.start(20, 0, 0);
    CHECK(k.go(place(760, 0, 0), 12.f) > 0);
    CHECK(k.highest > 44.f);
}

// A wall the mesh knows nothing of: it says that it is stuck, and is put on at one of its next points.
TEST(behind_a_wall_it_gets_stuck_and_is_put_on) {
    Walk k;
    row(&k);
    k.map.box(395, -400, 0, 405, 400, 200);
    k.start(300, 0, 0);
    const bpath::Errand e = place(760, 0, 0);
    CHECK(k.go(e, 8.f) < 0);
    CHECK(k.stuck >= 2);  // after a second and a half or so, and every second from then on
    float to[3];
    bool along = false;
    CHECK(bpath::unstick(k.bw, k.sh, k.feet.walker, k.mv.pos, nullptr, 0, &k.rng, to, &along));
    CHECK(along);
    CHECK(to[0] > 420.f);
    move::spawn(k.mv, to, k.w, k.mp);
    k.feet.put(k.mv.pos);
    CHECK(k.go(e, 6.f) > 0);
    // Without a way: behind a teammate, 10 units, if there is room.
    bpath::Walker w;
    bpath::Mate m;
    m.feet[0] = 100.f;
    m.feet[2] = 0.05f;
    m.yaw = 90.f;
    CHECK(bpath::unstick(k.bw, k.sh, w, k.mv.pos, &m, 1, &k.rng, to, &along));
    CHECK(!along);
    CHECK_NEAR(to[0], 100.f, 1e-3f);
    CHECK_NEAR(to[1], -10.f, 1e-3f);
    m.feet[0] = 400.f;  // in the wall
    CHECK(!bpath::unstick(k.bw, k.sh, w, k.mv.pos, &m, 1, &k.rng, to, &along));
}

// [SDK] ChasePath: the way to somebody is worked out again when they have moved a third of the distance from
// its end, at most twice a second; one to a place only when it has ended.
TEST(a_way_to_somebody_is_kept_while_it_will_do) {
    Walk k;
    row(&k);
    k.start(20, 0, 0);
    k.think(person(1, 700, 0, 0));
    CHECK_EQ(k.feet.planned(), 1);
    k.think(person(1, 500, 0, 0));  // 200 from its end, 480 from the bot: more than a third, but too soon
    CHECK_EQ(k.feet.planned(), 1);
    for (int i = 0; i < 5; ++i) k.think(person(1, 560, 0, 0));
    CHECK_EQ(k.feet.planned(), 1);  // 140 of 540: it will do
    k.think(person(1, 500, 0, 0));
    CHECK_EQ(k.feet.planned(), 2);
    k.think(person(2, 520, 0, 0));  // somebody else: at once
    CHECK_EQ(k.feet.planned(), 3);
    // It stands for a while and goes on along the same way.
    bpath::Errand wait;
    wait.paused = true;
    for (int i = 0; i < 20; ++i) k.think(wait);
    CHECK(k.feet.walker.has_route());
    k.think(person(2, 520, 0, 0));
    CHECK_EQ(k.feet.planned(), 3);
    k.think(place(400, 0, 0));
    CHECK_EQ(k.feet.planned(), 4);
    for (int i = 0; i < 20; ++i) k.think(place(400, 0, 0));
    CHECK_EQ(k.feet.planned(), 4);
}

TEST(nobody_out_of_reach_is_walked_to) {
    Walk k;
    row(&k);
    k.nav.area(0, 300, 200, 390);  // an area nothing leads to
    k.start(20, 0, 0);
    k.think(person(1, 100, 350, 0));
    CHECK(!k.feet.walker.has_route());
    CHECK(k.feet.no_way());
    const int was = k.feet.planned();
    for (int i = 0; i < 10; ++i) k.think(person(1, 100, 350, 0));  // 0.005 s a unit: 1.8 s
    CHECK_EQ(k.feet.planned(), was);
    for (int i = 0; i < 10; ++i) k.think(person(1, 100, 350, 0));
    CHECK_EQ(k.feet.planned(), was + 1);
}

// [Bin] 0x102fc0b0: a lift or a train under its feet, not a brush that only rides on one; and what stands in a way.
TEST(platforms_and_things_in_the_way) {
    BoxMap m;
    m.box(-1000, -1000, -32, 1000, 1000, 0);
    const float lo[3] = {-50, -50, -8}, hi[3] = {50, 50, 8};
    m.entity("\"classname\" \"path_track\"\n\"targetname\" \"p1\"\n\"origin\" \"0 0 100\"\n\"target\" \"p2\"\n");
    m.entity("\"classname\" \"path_track\"\n\"targetname\" \"p2\"\n\"origin\" \"400 0 100\"\n");
    const int lift = m.entity("\"classname\" \"func_elevator\"\n\"targetname\" \"lift\"\n\"origin\" \"0 300 100\"\n", lo, hi);
    const int train = m.entity("\"classname\" \"func_tracktrain\"\n\"targetname\" \"ferry\"\n\"target\" \"p1\"\n\"origin\" \"0 0 100\"\n\"startspeed\" \"100\"\n\"speed\" \"0\"\n", lo, hi);
    m.entity("\"classname\" \"func_brush\"\n\"targetname\" \"rail\"\n\"parentname\" \"ferry\"\n\"origin\" \"0 0 130\"\n\"Solidity\" \"2\"\n", lo, hi);
    m.entity("\"classname\" \"func_brush\"\n\"targetname\" \"flap\"\n\"origin\" \"0 600 100\"\n\"Solidity\" \"0\"\n", lo, hi);
    m.entity("\"classname\" \"func_door\"\n\"targetname\" \"gate\"\n\"origin\" \"0 -300 100\"\n\"speed\" \"100\"\n\"wait\" \"-1\"\n", lo, hi);
    m.entity("\"classname\" \"func_breakable\"\n\"targetname\" \"pane\"\n\"origin\" \"0 -600 100\"\n\"health\" \"10\"\n", lo, hi);
    coll::World w;
    w.init(m.view());
    ent::System s;
    CHECK(s.init(m.view(), &w));
    CHECK_EQ(s.platform(0), lift);
    CHECK_EQ(s.platform(1), train);
    CHECK_EQ(s.platform(2), -1);
    CHECK_EQ(s.platform(-1), -1);
    CHECK(!s.under_way(lift) && !s.under_way(train));
    bpath::Thing t[6];
    for (int i = 0; i < 6; ++i) s.way_thing(i, &t[i]);
    CHECK(!t[2].open && t[3].open);  // a brush that is always there, one that comes and goes
    CHECK(t[4].open && !t[4].climb); // a door
    CHECK(t[5].breaks && !t[4].breaks);
}

// v0.66.3 [Bin] of the floor and a platform level with it the floor is met.
TEST(the_world_is_met_before_what_stands_level_with_it) {
    BoxMap m;
    m.box(-200, -200, -32, 0, 200, 0);
    const float lo[3] = {-60, -60, -8}, hi[3] = {60, 60, 0};
    m.entity("\"classname\" \"func_elevator\"\n\"targetname\" \"lift\"\n\"origin\" \"60 0 0\"\n", lo, hi);
    coll::World w;
    w.init(m.view());
    const float mn[3] = {-16, -16, 0}, mx[3] = {16, 16, 71};
    auto under = [&](float x) {
        const float a[3] = {x, 0, 2}, b[3] = {x, 0, -4};
        coll::Trace t;
        w.trace(a, b, mn, mx, vmapfmt::MASK_PLAYERSOLID, &t);
        CHECK(t.fraction < 1.f);
        return t.model;
    };
    CHECK_EQ(under(-60), -1);
    CHECK_EQ(under(60), 0);
    CHECK_EQ(under(5), -1);  // one foot on each
}

// [Bin] 0x102f2650, 0x103bc6c0.
TEST(where_the_rescue_is_boarded_and_waited_for) {
    NavMaker n;
    int a[7], was = -1;
    for (int i = 0; i < 7; ++i) {
        a[i] = n.area(static_cast<float>(i) * 100.f, 0, static_cast<float>(i) * 100.f + 100.f, 100, 0, i >= 3 ? static_cast<uint32_t>(navm::kNavRescueVehicle) : 0u);
        if (was >= 0) n.link(was, a[i]);
        was = a[i];
    }
    CHECK(n.build());
    CHECK_EQ(n.mesh.rescue_area(), a[6]);
    CHECK_EQ(n.mesh.rescue_wait(a[6]), a[2]);
    NavMaker none;
    none.area(0, 0, 100, 100);
    CHECK(none.build());
    CHECK_EQ(none.mesh.rescue_area(), -1);
    CHECK_EQ(none.mesh.rescue_wait(-1), -1);
}

// v0.66.5 the areas are looked up by the squares of a grid: the answer is that of going through all of them.
TEST(the_grid_finds_the_same_area) {
    NavMaker k;
    uint32_t seed = 7;
    auto rnd = [&](float lo, float hi) {
        seed = seed * 1664525u + 1013904223u;
        return lo + (hi - lo) * static_cast<float>(seed >> 8) / 16777216.f;
    };
    for (int i = 0; i < 260; ++i) {
        const float x = 32.f * floorf(rnd(-50, 50)), y = 32.f * floorf(rnd(-50, 50));
        k.area(x, y, x + 32.f * floorf(rnd(1, 12)), y + 32.f * floorf(rnd(1, 12)), 10.f * floorf(rnd(-20, 40)));
    }
    k.build();
    const navm::NavMesh& nav = k.mesh;
    int bad = 0, found = 0;
    for (int n = 0; n < 12000; ++n) {
        float p[3] = {rnd(-2600, 2900), rnd(-2600, 2900), rnd(-300, 600)};
        if (n & 1) p[0] = 32.f * floorf(p[0] / 32.f), p[1] = 32.f * floorf(p[1] / 32.f), p[2] = 10.f * floorf(p[2] / 10.f);
        for (const float most : {0.f, 50.f, 128.f, 200.f, 350.f, 10000.f}) {
            int best = -1, near = -1, under = -1;
            float best_z = -1e30f, best_d = most * most, dz_best = 1e30f, sum_best = most;
            for (uint32_t i = 0; i < nav.area_count(); ++i) {
                const vnavfmt::VnavArea& a = nav.area(static_cast<int>(i));
                const float qx = fminf(fmaxf(p[0], a.x0), a.x1), qy = fminf(fmaxf(p[1], a.y0), a.y1);
                const float d2 = (p[0] - qx) * (p[0] - qx) + (p[1] - qy) * (p[1] - qy);
                const float z = nav.height(static_cast<int>(i), p[0], p[1]), d = d2 + (p[2] - z) * (p[2] - z);
                if (d2 == 0 && p[2] >= z - 5.f && p[2] <= z + 120.f && z > best_z) best_z = z, best = static_cast<int>(i);
                if ((d2 < best_d || d2 == 0) && d < best_d) best_d = d, near = static_cast<int>(i);
                const float dz = p[2] - z;
                if (d2 == 0 && dz >= -32.f && dz <= 64.f && fabsf(dz) < dz_best) dz_best = fabsf(dz), under = static_cast<int>(i);
            }
            if (under < 0)
                for (uint32_t i = 0; i < nav.area_count(); ++i) {
                    const vnavfmt::VnavArea& a = nav.area(static_cast<int>(i));
                    const float qx = fminf(fmaxf(p[0], a.x0), a.x1), qy = fminf(fmaxf(p[1], a.y0), a.y1);
                    const float d = sqrtf((p[0] - qx) * (p[0] - qx) + (p[1] - qy) * (p[1] - qy)) + fabsf(p[2] - nav.height(static_cast<int>(i), qx, qy));
                    if (d < sum_best) sum_best = d, under = static_cast<int>(i);
                }
            bad += nav.nearest_area(p, most) != (best >= 0 ? best : near);
            bad += nav.find_area(p, most) != under;
            found += best >= 0 || near >= 0;
        }
    }
    CHECK_EQ(bad, 0);
    CHECK(found > 20000);
}

// v0.67.0 whether there is a way at all is known without looking for it, for everybody and on any mesh: the same as going
// over every link; and without one the way ends in the area that lies nearest to the place, among those it leads to.
TEST(what_can_be_reached_at_all) {
    uint32_t rng = 4711;
    auto rnd = [&](uint32_t n) { return rng ^= rng << 13, rng ^= rng >> 17, rng ^= rng << 5, rng % n; };
    int yes = 0, no = 0, parts = 0;
    for (int round = 0; round < 12; ++round) {
        NavMaker k;
        constexpr int N = 14;
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                static const uint32_t kMarks[] = {navm::kMeshTankOnly, navm::kMeshMobOnly, navm::kMeshPlayerClip, navm::kMeshCrouch};
                const float z = static_cast<float>(rnd(4)) * 30.f + (rnd(8) == 0 ? 150.f : 0.f);
                k.area(x * 100.f, y * 100.f, x * 100.f + 100.f, y * 100.f + 100.f, z, 0, rnd(6) == 0 ? kMarks[rnd(4)] : 0u);
            }
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
                for (int d = 0; d < 2; ++d) {
                    const int a = y * N + x, b = d ? a + N : a + 1;
                    if ((d ? y : x) == N - 1 || rnd(3) == 0) continue;
                    const uint32_t how = rnd(5);
                    k.link(how == 0 ? b : a, how == 0 ? a : b, how > 1);  // some lead one way only
                }
        CHECK(k.build());
        std::vector<float> boxes;
        for (int i = 0; i < 6; ++i) {
            const float x = static_cast<float>(rnd(N)) * 100.f, y = static_cast<float>(rnd(N)) * 100.f;
            for (float v : {x + 20.f, y + 20.f, -50.f, x + 80.f, y + 80.f, 400.f, i % 3 == 0 ? -1.f : i % 3 == 1 ? 2.f : 3.f, 0.f}) boxes.push_back(v);
        }
        k.mesh.set_blockers(boxes);
        bpath::Cost bot;
        bot.nav = &k.mesh;
        iway::Cost calm, wild, witch, tank, hunter;
        for (iway::Cost* c : {&calm, &wild, &witch, &tank, &hunter}) c->nav = &k.mesh;
        calm.enraged = false;
        witch.cls = special::Class::Witch, tank.cls = special::Class::Tank, hunter.cls = special::Class::Hunter;
        witch.enraged = false, tank.climb = 200.f, hunter.climb = 57.f;
        const navm::NavMesh::Toll* tolls[] = {&bot, &calm, &wild, &witch, &tank, &hunter};
        for (int q = 0; q < 240; ++q) {
            const navm::NavMesh::Toll& toll = *tolls[q % 6];
            const int team = q % 6 ? navm::NavMesh::kInfected : navm::NavMesh::kSurvivors;
            const int from = static_cast<int>(rnd(N * N)), to = static_cast<int>(rnd(N * N));
            std::vector<char> been(N * N, 0);
            std::vector<int> open;
            if (!k.mesh.blocked(from, team)) open.push_back(from);
            been[static_cast<size_t>(from)] = 1;
            while (!open.empty()) {
                const int a = open.back();
                open.pop_back();
                for (uint32_t l = 0; l < k.mesh.area(a).conn_count; ++l) {
                    const int b = k.mesh.neighbour(a, l);
                    if (been[static_cast<size_t>(b)] || k.mesh.blocked(b, team) || toll.cost(a, b, nullptr, k.mesh.step_up(a, b)) < 0) continue;
                    been[static_cast<size_t>(b)] = 1;
                    open.push_back(b);
                }
            }
            float at[3];
            k.mesh.middle(to, at);
            at[0] += static_cast<float>(rnd(60)) - 30.f, at[1] += static_cast<float>(rnd(60)) - 30.f;
            const bool there = been[static_cast<size_t>(to)] && !k.mesh.blocked(to, team) && !k.mesh.blocked(from, team);
            CHECK_EQ(k.mesh.reachable(from, to, at, toll, team), there);
            std::vector<navm::NavMesh::Step> way;
            CHECK_EQ(k.mesh.search(from, to, at, toll, team, &way), there);
            CHECK(!way.empty() && way[0].area == from);
            auto off = [&](int a) {
                float m[3];
                k.mesh.middle(a, m);
                return sqrtf((m[0] - at[0]) * (m[0] - at[0]) + (m[1] - at[1]) * (m[1] - at[1]) + (m[2] - at[2]) * (m[2] - at[2]));
            };
            if (there) {
                CHECK_EQ(way.back().area, to);
                ++yes;
            } else {
                float best = off(from);
                for (int a = 0; a < N * N; ++a)
                    if (been[static_cast<size_t>(a)]) best = fminf(best, off(a));
                CHECK_NEAR(off(way.back().area), best, 1e-3f);
                ++no;
            }
        }
        const navm::NavMesh::Work w = k.mesh.take_work();
        CHECK(w.searches > 0 && w.vain > 0 && w.joins >= 5);
        parts += static_cast<int>(w.joins);
        // Something opens: another answer at once.
        k.mesh.set_blockers({});
        for (int a = 0; a < N * N; a += 7) {
            float at[3];
            k.mesh.middle(a, at);
            std::vector<navm::NavMesh::Step> way;
            CHECK_EQ(k.mesh.reachable(0, a, at, bot, navm::NavMesh::kSurvivors), k.mesh.search(0, a, at, bot, navm::NavMesh::kSurvivors, &way));
        }
    }
    CHECK(yes > 300 && no > 300 && parts < 12 * 12);
}

TEST_MAIN()

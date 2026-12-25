// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.5: the legs of the commons (source/game/zombie_loco.*) on maps of boxes, with their walker
// (bot_path.*) in front of them and what a way costs them (infected_way.*). The rules are the game's
// (docs/SPEC_infected_behaviour.md section 2).
#include <math.h>
#include <string.h>

#include <vector>

#include "bot_path.h"
#include "box_map.h"
#include "collision.h"
#include "infected_way.h"
#include "nav_maker.h"
#include "test.h"
#include "zombie_loco.h"

namespace {

// One common on a map of boxes with a nav mesh, ten steps a second. Its climbing clip is made up: up by its
// height first, then 40 units on, as the game's are.
struct Run {
    BoxMap map;
    NavMaker nav;
    coll::World w;
    bpath::World bw;
    bpath::Shape sh = zloco::shape(250.f);
    iway::Cost cost;
    bpath::Walker walker;
    zloco::Legs legs;
    zloco::Scene scene;
    uint32_t rng = 7;
    int clip = 0;             // the height of the climb it plays, 0 none
    float clip_at = 0;
    std::vector<int> climbs;  // those it has done
    int leaps = 0, stuck = 0, touches = 0, lands = 0;
    bool ducked = false;
    float highest = -1e9f;
    static constexpr float kUp = 0.7f, kClip = 1.f, kOn = 40.f;

    void start(float x, float y, float z, float yaw = 0) {
        CHECK(nav.build());
        w.init(map.view());
        bw.solid = &w;
        bw.nav = &nav.mesh;
        bw.mask = vmapfmt::MASK_NPCSOLID;
        bw.team = navm::NavMesh::kInfected;
        bw.cross = bpath::Cross::Spread;
        cost.nav = &nav.mesh;
        scene.way = &bw;
        const float at[3] = {x, y, z};
        legs.reset(at, yaw, 250.f);
        walker.reset(at);
    }
    bool plan(float x, float y, float z) {
        const float to[3] = {x, y, z};
        bpath::Route r;
        const bool ok = bpath::plan(bw, sh, cost, legs.feet, nav.mesh.find_area(legs.feet), to, -1, &r);
        walker.set(std::move(r));
        return ok;
    }
    zloco::Clip played() {
        zloco::Clip c;
        if (!clip) return c;
        auto up = [&](float t) { return static_cast<float>(clip) * fminf(t / kUp, 1.f); };
        auto on = [&](float t) { return kOn * fminf(fmaxf(t - kUp, 0.f) / (kClip - kUp), 1.f); };
        const float to = fminf(clip_at + zloco::kStep, kClip);
        c.xy = c.z = true;
        c.delta[0] = on(to) - on(clip_at);
        c.delta[2] = up(to) - up(clip_at);
        clip_at = to;
        return c;
    }
    // `straight`: at a place, without its way.
    void tick(const float* straight = nullptr) {
        if (clip && clip_at >= kClip - 1e-4f) clip = 0;
        legs.begin();
        bpath::Here h;
        memcpy(h.feet, legs.feet, sizeof h.feet);
        memcpy(h.vel, legs.vel, sizeof h.vel);
        memcpy(h.floor, legs.normal, sizeof h.floor);
        h.on_ground = legs.on_ground;
        h.ducked = legs.posture == zloco::Posture::Crouch;
        h.on_ladder = legs.ladder >= 0;
        h.area = nav.mesh.find_area(legs.feet);
        h.busy = legs.busy;
        h.motion = legs.motion;
        if (straight) {
            legs.want = legs.run;
            legs.face(straight);
            legs.approach(straight);
            walker.rest(h);
            walker.pace(legs.run);
        } else {
            bpath::Want want;
            walker.step(bw, sh, h, &rng, &want);
            if (want.climb) {
                clip = legs.climb_up(scene, want.spot, want.up);
                clip_at = 0;
                if (clip) legs.climbs(want.spot), climbs.push_back(clip);
            }
            if (want.leap) legs.jump_gap(want.spot), ++leaps;
            if (want.ladder >= 0) {
                const bpath::Segment& g = walker.route.seg[static_cast<size_t>(want.ladder)];
                legs.take_ladder(scene, g.link, g.kind == bpath::Kind::LadderUp);
            }
            if (want.look && legs.on_ground) legs.face(want.at);
            if (want.ask) legs.approach(want.to);
            legs.want = want.speed;
        }
        bool now = false;
        legs.step(scene, played(), true, &walker, &now);
        stuck += now;
        touches += legs.touch_n;
        lands += legs.landed;
        ducked = ducked || legs.posture == zloco::Posture::Crouch;
        highest = fmaxf(highest, legs.feet[2]);
    }
    float speed() const { return hypotf(legs.vel[0], legs.vel[1]); }
    // Until it stands within 30 of the place: how long that took, or -1.
    float go(float x, float y, float z, float most) {
        for (int i = 1; i <= static_cast<int>(most * 10.f + 0.5f); ++i) {
            tick();
            if (legs.on_ground && !clip && hypotf(legs.feet[0] - x, legs.feet[1] - y) < 30.f && fabsf(legs.feet[2] - z) < 20.f) return static_cast<float>(i) * 0.1f;
        }
        return -1.f;
    }
};

// Areas in a row along +X, 200 long each, on one floor.
void row(Run* k, int n = 4) {
    k->map.box(-400, -400, -32, 200.f * static_cast<float>(n) + 400.f, 400, 0);
    int was = -1;
    for (int i = 0; i < n; ++i) {
        const int a = k->nav.area(static_cast<float>(i) * 200.f, -100, static_cast<float>(i) * 200.f + 200.f, 100);
        if (was >= 0) k->nav.link(was, a);
        was = a;
    }
}

}  // namespace

// [Bin] 0x103f8390: 500 units/s2 less the fourth power of how near it is to its top speed.
TEST(it_gathers_speed_as_the_games_does) {
    Run k;
    row(&k, 8);
    k.start(20, 0, 0);
    const float at[3] = {1500, 0, 0};
    float v = 0;
    for (int i = 0; i < 12; ++i) {
        k.tick(at);
        const float part = v / 250.f;
        v = fminf(v + 50.f * (1.f - part * part * part * part), 250.f);
        CHECK_NEAR(k.speed(), v, 0.6f);
    }
    // Along its way it slows down a little where that turns.
    CHECK(k.plan(1500, 0, 0));
    const float t = k.go(1500, 0, 0, 6.f);
    std::printf("    the other %.0f units in %.1f s\n", 1500.f - 20.f - 250.f, t);
    CHECK(t > 0);
    CHECK_EQ(k.stuck, 0);
    CHECK_EQ(k.climbs.size(), size_t(0));
}

TEST(it_turns_250_degrees_a_second) {
    Run k;
    row(&k);
    k.start(400, 0, 0, 180.f);
    const float at[3] = {700, 0, 0};
    k.tick(at);
    CHECK_NEAR(fabsf(k.legs.yaw), 155.f, 0.1f);
    for (int i = 0; i < 7; ++i) k.tick(at);
    CHECK_NEAR(k.legs.yaw, 0.f, 0.1f);
}

// [Bin] 0x103fb020: whatever is in its way up to 180 high it climbs, with the clip that is nearest in height.
TEST(it_climbs_every_ledge_up_to_180) {
    for (const float high : {24.f, 30.f, 41.f, 48.f, 60.f, 72.f, 97.f, 120.f, 150.f, 168.f, 178.f}) {
        Run k;
        k.map.box(-400, -400, -32, 1200, 400, 0);
        k.map.box(400, -400, 0, 1200, 400, high);
        const int a = k.nav.area(0, -100, 200, 100), b = k.nav.area(200, -100, 400, 100), c = k.nav.area(400, -100, 800, 100, high);
        k.nav.link(a, b);
        k.nav.link(b, c);
        k.start(20, 0, 0);
        CHECK(k.plan(700, 0, high));
        const float t = k.go(700, 0, high, 10.f);
        if (t < 0) std::printf("    %.0f high: at %.0f %.0f %.0f\n", high, k.legs.feet[0], k.legs.feet[1], k.legs.feet[2]);
        CHECK(t > 0);
        CHECK_EQ(k.climbs.size(), size_t(1));
        int clip = 24;
        while (clip < 168 && high >= static_cast<float>(clip) + 6.f) clip += 12;
        if (!k.climbs.empty()) CHECK_EQ(k.climbs[0], clip);
        CHECK(k.highest < high + 1.f);  // it does not fly over it
        CHECK_EQ(k.stuck, 0);
    }
}

TEST(over_a_wall_it_climbs_and_drops_behind_it) {
    for (const float high : {40.f, 72.f, 120.f}) {
        Run k;
        row(&k);
        k.map.box(380, -400, 0, 420, 400, high);
        k.start(20, 0, 0);
        CHECK(k.plan(760, 0, 0));
        const float t = k.go(760, 0, 0, 12.f);
        if (t < 0) std::printf("    %.0f high: at %.0f %.0f %.0f\n", high, k.legs.feet[0], k.legs.feet[1], k.legs.feet[2]);
        CHECK(t > 0);
        CHECK_EQ(k.climbs.size(), size_t(1));
    }
}

TEST(what_is_higher_stops_it) {
    Run k;
    row(&k);
    k.map.box(395, -400, 0, 405, 400, 260);
    k.start(20, 0, 0);
    CHECK(k.plan(760, 0, 0));
    CHECK(k.go(760, 0, 0, 8.f) < 0);
    CHECK(k.stuck >= 2);
    CHECK(k.climbs.empty());
    CHECK(k.touches > 0);
}

// [Bin] 0x103f8440: over a gap in the mesh it jumps.
TEST(it_jumps_a_gap) {
    Run k;
    k.map.box(-400, -400, -400, 300, 400, 0);
    k.map.box(420, -400, -400, 1200, 400, 0);
    const int a = k.nav.area(0, -100, 300, 100), b = k.nav.area(420, -100, 800, 100);
    k.nav.link(a, b);
    k.start(20, 0, 0);
    CHECK(k.plan(760, 0, 0));
    CHECK(k.go(760, 0, 0, 8.f) > 0);
    CHECK_EQ(k.leaps, 1);
    CHECK(k.highest > 10.f);
}

// It steps off a ledge, falls with 1000 units/s2 and says how hard it came down.
TEST(it_falls_and_lands) {
    Run k;
    k.map.box(-400, -400, -32, 400, 400, 160);
    k.map.box(400, -400, -32, 1200, 400, 0);
    const int a = k.nav.area(0, -100, 400, 100, 160), b = k.nav.area(400, -100, 800, 100);
    k.nav.link(a, b, false);
    k.start(20, 0, 160);
    CHECK(k.plan(760, 0, 0));
    bool off = false, down = false;
    for (int i = 0; i < 60 && !down; ++i) {
        k.tick();
        off = off || k.legs.left_ground;
        down = k.legs.landed;
    }
    CHECK(off && down);
    CHECK(k.legs.fell < -400.f && k.legs.fell > -620.f);  // 160 units: 566 by the book
    CHECK(k.legs.ran > 100.f);
    CHECK(k.go(760, 0, 0, 6.f) > 0);
}

// [Bin] 0x103f9850: it ducks under what leaves 32 units free and stands up again behind it. It keeps the speed
// it has (nothing brakes it); from a standstill it would get to three quarters of it.
TEST(it_ducks_under_a_low_beam_and_stands_up_again) {
    Run k;
    row(&k);
    k.map.box(300, -400, 40, 500, 400, 200);
    k.start(20, 0, 0);
    CHECK(k.plan(760, 0, 0));
    bool stood = false, there = false;
    for (int i = 0; i < 60 && !there; ++i) {
        k.tick();
        if (k.legs.feet[0] > 380 && k.legs.feet[0] < 480) CHECK(k.legs.posture == zloco::Posture::Crouch);
        if (k.legs.feet[0] > 540) stood = stood || k.legs.posture == zloco::Posture::Stand;
        there = hypotf(k.legs.feet[0] - 760.f, k.legs.feet[1]) < 30.f;
    }
    CHECK(k.ducked && stood && there);
    CHECK(k.climbs.empty());
    Run slow;  // it starts under the beam
    row(&slow);
    slow.map.box(100, -400, 40, 700, 400, 200);
    slow.start(120, 0, 0);
    slow.legs.posture = slow.legs.wanted = zloco::Posture::Crouch;
    const float at[3] = {1500, 0, 0};
    for (int i = 0; i < 15; ++i) slow.tick(at);
    CHECK(slow.legs.posture == zloco::Posture::Crouch);
    CHECK_NEAR(slow.speed(), 187.5f, 1.f);
}

TEST(along_a_wall_it_slides) {
    Run k;
    row(&k);
    k.map.box(-400, 60, 0, 1200, 70, 200);
    k.start(100, 30, 0);
    const float at[3] = {700, 300, 0};  // beyond the wall
    for (int i = 0; i < 20; ++i) k.tick(at);
    CHECK(k.legs.feet[0] > 250.f);
    CHECK(k.legs.feet[1] <= 47.f + 0.1f);
    CHECK(k.touches > 0);
}

// [Bin] 0x103f8af0: a survivor's body is solid to it, and it hears of the contact.
TEST(a_survivor_is_solid) {
    Run k;
    row(&k);
    k.start(20, 0, 0);
    zloco::Body b;
    b.who = 3;
    const float at[3] = {400, 0, 0};
    for (int i = 0; i < 3; ++i) b.mins[i] = at[i] + (i < 2 ? -16.f : 0.f), b.maxs[i] = at[i] + (i < 2 ? 16.f : 72.f);
    k.scene.bodies = &b;
    k.scene.body_n = 1;
    bool met = false;
    for (int i = 0; i < 40; ++i) {
        k.tick(at);
        for (int j = 0; j < k.legs.touch_n; ++j) met = met || k.legs.touch[j].who == 3;
    }
    CHECK(met);
    CHECK_NEAR(k.legs.feet[0], 400.f - 16.f - 13.f, 1.5f);
}

// [Bin] 0x103fa320: those that run into each other push each other aside; nothing else keeps them apart.
TEST(others_push_it_aside) {
    Run k;
    row(&k);
    k.start(100, 0, 0);
    const float at[3] = {700, 0, 0};
    float other[1][3];
    k.scene.near = other;
    k.scene.near_n = 1;
    for (int i = 0; i < 10; ++i) {
        other[0][0] = k.legs.feet[0];
        other[0][1] = k.legs.feet[1] - 6.f;
        other[0][2] = 0;
        k.tick(at);
    }
    CHECK(k.legs.feet[1] > 10.f);
    CHECK(k.legs.feet[0] > 200.f);
}

// Thin things (a window pane, a crate's slat) break as it runs through them.
TEST(it_runs_through_what_is_thin) {
    Run k;
    row(&k);
    const float lo[3] = {396, -400, 0}, hi[3] = {404, 400, 128};
    k.map.entity("\"classname\" \"func_breakable\"\n\"origin\" \"400 0 0\"\n\"health\" \"5\"\n", lo, hi);
    k.start(20, 0, 0);
    k.bw.thing = [](int) {
        bpath::Thing t;
        t.open = t.thin = true;
        return t;
    };
    CHECK(k.plan(760, 0, 0));
    int broke = 0;
    for (int i = 0; i < 40; ++i) {
        k.tick();
        broke += k.legs.burst_n;
        if (k.legs.burst_n) k.w.set_hidden(0, true);  // it is gone then
    }
    CHECK_EQ(broke, 1);
    CHECK(k.legs.feet[0] > 700.f);
    CHECK(k.climbs.empty());
}

TEST(it_climbs_a_ladder_and_steps_off_above) {
    Run k;
    k.map.box(-400, -400, -32, 1200, 400, 0);
    k.map.box(400, -400, 0, 1200, 400, 240);
    k.map.box(396, -16, 0, 400, 16, 240, 0x20000000u);  // CONTENTS_LADDER
    const int a = k.nav.area(0, -100, 400, 100), b = k.nav.area(400, -100, 800, 100, 240);
    (void)a;
    (void)b;
    k.start(20, 0, 0);
    navm::NavMesh::Ladder l;
    const float mn[3] = {396, -16, 0}, mx[3] = {400, 16, 240}, n[3] = {-1, 0, 0};
    memcpy(l.mn, mn, sizeof mn);
    memcpy(l.mx, mx, sizeof mx);
    memcpy(l.normal, n, sizeof n);
    k.nav.mesh.set_ladders(&l, 1);
    CHECK_EQ(k.nav.mesh.ladder_links().size(), size_t(1));
    CHECK(k.plan(700, 0, 240));
    using Rung = zloco::Legs::Rung;
    bool climbing = false, off = false;
    float t = 0;
    int dismount = 0;
    // The game's clips: 91.6 units in 1.03 s on the ladder, 50 on and 60 up to get off it.
    for (int i = 0; i < 100 && !off; ++i) {
        k.legs.begin();
        bpath::Here h;
        memcpy(h.feet, k.legs.feet, sizeof h.feet);
        memcpy(h.vel, k.legs.vel, sizeof h.vel);
        h.on_ground = k.legs.on_ground;
        h.on_ladder = k.legs.ladder >= 0;
        h.area = k.nav.mesh.find_area(k.legs.feet);
        h.motion = k.legs.motion;
        bpath::Want want;
        k.walker.step(k.bw, k.sh, h, &k.rng, &want);
        if (want.ladder >= 0) {
            const bpath::Segment& g = k.walker.route.seg[static_cast<size_t>(want.ladder)];
            k.legs.take_ladder(k.scene, g.link, g.kind == bpath::Kind::LadderUp);
        }
        if (want.look && k.legs.on_ground) k.legs.face(want.at);
        if (want.ask) k.legs.approach(want.to);
        k.legs.want = want.speed;
        zloco::Clip c;
        if (dismount) {
            c.xy = c.z = true;
            c.delta[0] = dismount > 5 ? 10.f : 0.f;
            c.delta[2] = dismount <= 5 ? 13.f : 0.f;
        } else if (climbing) {
            c.z = true;
            c.delta[2] = 8.9f;
        }
        const Rung r = k.legs.step(k.scene, c, true, &k.walker);
        if (dismount && ++dismount > 10) {
            k.legs.leave_ladder();
            k.walker.climbed();
            dismount = 0;
            off = true;
        }
        if (r == Rung::Climb) climbing = true;
        if (r == Rung::Dismount) dismount = 1;
        t += 0.1f;
    }
    CHECK(off);
    CHECK(climbing);
    if (!off) std::printf("    at %.0f %.0f %.0f, ladder %d\n", k.legs.feet[0], k.legs.feet[1], k.legs.feet[2], k.legs.ladder);
    CHECK(k.go(700, 0, 240, 4.f) > 0);
}

// [Bin] a posture that does not move it (sitting, lying, getting up) keeps it where it is.
TEST(sitting_it_stays) {
    Run k;
    row(&k);
    k.start(100, 0, 0);
    const float at[3] = {700, 0, 0};
    for (int i = 0; i < 5; ++i) k.tick(at);
    const float x = k.legs.feet[0];
    CHECK(x > 120.f);
    for (int i = 0; i < 10; ++i) {
        k.legs.begin();
        k.legs.step(k.scene, zloco::Clip(), false);
    }
    CHECK(k.legs.feet[0] < x + 1.f);
    CHECK(k.legs.on_ground);
}

// A clip that carries it over the ground (the slow walk of a calm one) meets walls and falls off edges too.
TEST(a_clip_carries_it) {
    Run k;
    row(&k);
    k.map.box(200, -400, 0, 220, 400, 200);
    k.start(100, 0, 0);
    zloco::Clip c;
    c.xy = true;
    c.delta[0] = 2.f;
    c.turn = 0;
    bool wall = false;
    for (int i = 0; i < 80; ++i) {
        k.legs.begin();
        k.legs.step(k.scene, c, true);
        for (int j = 0; j < k.legs.touch_n; ++j) wall = wall || (k.legs.touch[j].model < 0 && k.legs.touch[j].who < 0 && k.legs.touch[j].normal[0] < -0.9f);
        if (i == 10) CHECK_NEAR(k.legs.feet[0], 122.f, 0.5f);
    }
    CHECK(wall);
    CHECK_NEAR(k.legs.feet[0], 187.f, 0.2f);
}

// [Bin] 0x103fe500.
TEST(what_a_way_costs_the_infected) {
    NavMaker n;
    const int a = n.area(0, 0, 200, 200), b = n.area(200, 0, 400, 200), up = n.area(0, 200, 200, 400, 100.f), top = n.area(0, 400, 200, 600, 300.f),
              low = n.area(200, 200, 400, 400, 0.f, 0, navm::kMeshCrouch), mob = n.area(400, 0, 600, 200, 0.f, 0, navm::kMeshMobOnly),
              tank = n.area(400, 200, 600, 400, 0.f, 0, navm::kMeshTankOnly);
    n.link(a, b);
    n.link(a, up);
    n.link(up, top);
    n.link(b, low);
    n.link(b, mob);
    n.link(low, tank);
    CHECK(n.build());
    iway::Cost c;
    c.nav = &n.mesh;
    CHECK_NEAR(c.cost(a, b, nullptr), 200.f, 1e-3f);
    // A climb: as far as it is high, up to four times that for a timid one; 180 and no more.
    const float way = sqrtf(200.f * 200.f + 100.f * 100.f);
    c.bold = 1.f;
    CHECK_NEAR(c.cost(a, up, nullptr), way + 100.f, 1e-2f);
    c.bold = 0.f;
    CHECK_NEAR(c.cost(a, up, nullptr), way + 400.f, 1e-2f);
    CHECK(c.cost(up, top, nullptr) < 0);
    CHECK_NEAR(c.cost(up, a, nullptr), way, 1e-2f);  // down it costs nothing more
    // Crawl spaces are open to them, not to the special ones; places for the Tank alone are not; a mob's are
    // to one that is enraged.
    CHECK(c.cost(b, low, nullptr) > 0);
    CHECK(c.cost(low, tank, nullptr) < 0);
    CHECK(c.cost(b, mob, nullptr) > 0);
    c.enraged = false;
    CHECK(c.cost(b, mob, nullptr) < 0);
    c.enraged = true;
    // Where many of them are it is dearer: 50000 a head over the area's size.
    std::vector<uint8_t> heads(n.mesh.area_count(), 0);
    heads[static_cast<size_t>(b)] = 3;
    c.crowd = heads.data();
    CHECK_NEAR(c.cost(a, b, nullptr), 200.f + 3.f * 50000.f / 200.f, 1e-2f);
    c.crowd = nullptr;
    c.cls = special::Class::Hunter;
    c.climb = 57.f;
    CHECK(c.cost(b, low, nullptr) < 0);
    CHECK(c.cost(a, up, nullptr) < 0);
    std::vector<uint8_t> seen(n.mesh.area_count(), 0);
    seen[static_cast<size_t>(b)] = 2;
    c.watched = seen.data();
    CHECK_NEAR(c.cost(a, b, nullptr), 600.f, 1e-2f);
    seen[static_cast<size_t>(b)] = 1;
    CHECK_NEAR(c.cost(a, b, nullptr), 400.f, 1e-2f);
    c.cls = special::Class::Tank;
    c.climb = 200.f;
    c.watched = nullptr;
    CHECK(c.cost(low, tank, nullptr) > 0);
}

TEST_MAIN()

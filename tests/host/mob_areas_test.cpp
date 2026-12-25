// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 where the director's infected come from: what the survivors see, their active areas
// (game/area_state.h), mobs and special infected (game/mob_areas.h), the wanderers and the threats
// (game/wanderers.h).
#include <math.h>

#include <algorithm>

#include "mob_areas.h"
#include "nav_maker.h"
#include "test.h"
#include "wanderers.h"

using namespace navm;

namespace {

// A street of 40 areas of 100 x 100 along x with the start room (0, 1) and the end saferoom (38, 39),
// and a row of 40 behind a wall on its south side (40..79), joined at every tenth area. Areas on the
// same side see each other whole; the other side is not seen.
struct Street : NavMaker {
    Street() {
        for (int side = 0; side < 2; ++side)
            for (int i = 0; i < 40; ++i) {
                area(100.f * i, side * 120.f, 100.f * i + 100.f, side * 120.f + 100.f);
                if (i) link(side * 40 + i - 1, side * 40 + i);
            }
        for (int i = 5; i < 40; i += 10) link(i, 40 + i);
        m.areas[0].l4d2_flags = m.areas[1].l4d2_flags = kNavPlayerStart;
        m.areas[38].l4d2_flags = m.areas[39].l4d2_flags = kNavCheckpoint;
    }
    void see() {
        for (int side = 0; side < 2; ++side)
            for (int a = 0; a < 40; ++a)
                for (int b = 0; b < 40; ++b)
                    if (a != b) sees(side * 40 + a, side * 40 + b, vvisfmt::kPotentially | vvisfmt::kCompletely);
    }
    bool ready() {
        see();
        if (!build()) return false;
        mesh.compute_flow(0, 39);
        mesh.compute_route(nullptr);
        return mesh.goal() == 39;
    }
};

// The app's side: the wall between y 100 and 120 hides; every place has room unless `full`.
struct Game {
    std::vector<float> placed;
    std::vector<int> in;
    bool full = false;
    areas::Host host;
    Game() {
        host.ctx = this;
        host.clear = [](void*, const float a[3], const float b[3]) { return (a[1] < 110.f) == (b[1] < 110.f); };
        host.place = [](void* c, const float p[3], int area) {
            Game& g = *static_cast<Game*>(c);
            if (g.full) return false;
            g.placed.insert(g.placed.end(), p, p + 3);
            g.in.push_back(area);
            return true;
        };
        host.fits = [](void* c, const float*, float, float) { return !static_cast<Game*>(c)->full; };
    }
};

void stand(areas::Team* t, int slot, const NavMesh& nav, int area, float look_x = 1.f) {
    areas::Survivor& s = t->s[slot];
    s.alive = true;
    s.area = area;
    nav.middle(area, s.pos);
    for (int k = 0; k < 3; ++k) s.eye[k] = s.pos[k];
    s.eye[2] += 62.f;
    s.look[0] = look_x, s.look[1] = s.look[2] = 0;
    t->n = std::max(t->n, slot + 1);
}

bool has(const std::vector<int>& v, int a) { return std::find(v.begin(), v.end(), a) != v.end(); }

}  // namespace

TEST(visibility_file_is_what_the_nav_says) {
    NavMaker k;
    for (int i = 0; i < 300; ++i) k.area(100.f * i, 0, 100.f * i + 100.f, 100);
    k.sees(0, 1, 1), k.sees(0, 2, 3), k.sees(0, 299, 1);
    k.m.areas[5].inherits = k.m.areas[0].id;         // all of area 0's, but
    k.sees(5, 2, 0), k.sees(5, 7, 3);                // not 2, and 7
    k.m.areas[3].light = 0.5f;
    CHECK(k.build());
    std::vector<uint32_t> got;
    auto take = [&](uint32_t a, uint8_t what) { got.push_back(a << 2 | what); };
    CHECK(k.sights.each(0, take));
    CHECK(got == (std::vector<uint32_t>{1 << 2 | 1, 2 << 2 | 3, 299 << 2 | 1}));
    got.clear();
    CHECK(k.sights.each(5, take));
    CHECK(got == (std::vector<uint32_t>{1 << 2 | 1, 7 << 2 | 3, 299 << 2 | 1}));
    got.clear();
    CHECK(k.sights.each(4, take));
    CHECK(got.empty());
    CHECK_EQ(int(k.sights.light()[3]), 127);
}

TEST(visibility_file_broken_or_of_another_map) {
    Street k;
    CHECK(k.ready());
    const uint32_t size = static_cast<uint32_t>(k.vvis.size()), nav_size = reinterpret_cast<vvisfmt::Header*>(k.vvis.data())->nav_size;
    areas::Sights s;
    CHECK(s.open(NavMaker::read, &k.vvis, size, nav_size, 80));
    CHECK(!s.open(NavMaker::read, &k.vvis, size, nav_size + 4, 80));
    CHECK(!s.open(NavMaker::read, &k.vvis, size, nav_size, 81));
    CHECK(!s.ok());
    uint32_t rng = 7;
    for (int t = 0; t < 4000; ++t) {                 // never past its end, whatever a file says
        std::vector<uint8_t> bad = k.vvis;
        for (int n = 1 + areas::random_int(&rng, 6); n > 0; --n) bad[static_cast<size_t>(areas::random_int(&rng, static_cast<int>(t & 1 ? bad.size() : 420)))] = static_cast<uint8_t>(areas::random_int(&rng, 256));
        if (t % 5 == 0) bad.resize(static_cast<size_t>(areas::random_int(&rng, static_cast<int>(bad.size()))));
        if (!s.open(NavMaker::read, &bad, static_cast<uint32_t>(bad.size()), nav_size, 80)) continue;
        for (int a = -1; a < 82; ++a) s.each(a, [](uint32_t b, uint8_t) { CHECK(b < 80); });
    }
}

TEST(what_a_survivor_sees) {
    Street k;
    CHECK(k.ready());
    Game g;
    areas::Team t;
    stand(&t, 0, k.mesh, 10, 1.f);
    const float ahead[3] = {1500, 50, 40}, back[3] = {500, 50, 40}, wall[3] = {1500, 170, 40};
    CHECK(areas::seen(k.mesh, t, g.host, ahead, 15, true));
    CHECK(!areas::seen(k.mesh, t, g.host, back, 5, true));   // behind its back
    CHECK(areas::seen(k.mesh, t, g.host, back, 5, false));
    CHECK(!areas::seen(k.mesh, t, g.host, wall, 55, false));
    const float side[3] = {1150, 50 + 120, 62};              // 100 ahead, 120 aside: more than 45 degrees
    CHECK(!areas::seen(k.mesh, t, g.host, side, -1, true));
    t.fog_end = 400;
    CHECK(!areas::seen(k.mesh, t, g.host, ahead, 15, true));
    CHECK(t.beyond_fog(ahead));
    t.fog_end = 1000;
    CHECK(areas::seen(k.mesh, t, g.host, ahead, 15, true));
    CHECK(!t.beyond_fog(ahead));
    k.mesh.set_spawn_attr(15, kNavObscured, true);           // 450 away
    CHECK(!areas::seen(k.mesh, t, g.host, ahead, 15, true));
    CHECK(areas::box_seen(k.mesh, t, g.host, back, 32, 72, 5));
    CHECK(!areas::box_seen(k.mesh, t, g.host, wall, 32, 72, 55));
    const float edge[3] = {1500, 118, 0};                    // its middle hidden, a side of it not
    CHECK(areas::box_seen(k.mesh, t, g.host, edge, 32, 72, 55));
    t.s[0].alive = false;
    CHECK(!areas::seen(k.mesh, t, g.host, ahead, 14, false));
}

TEST(active_areas_and_cleared_ones) {
    Street k;
    k.m.areas[30].l4d2_flags = kNavStopScan;
    k.m.areas[8].l4d2_flags = kNavObscured, k.m.areas[20].l4d2_flags = kNavObscured;
    k.m.areas[7].l4d2_flags = kNavNotClearable;
    CHECK(k.ready());
    areas::State st;
    st.reset(&k.mesh, &k.sights);
    areas::Team t;
    stand(&t, 0, k.mesh, 10);
    stand(&t, 1, k.mesh, 10);
    CHECK(st.uncleared(12));
    st.update(t, 1000.f);
    CHECK(!st.active_set(0).empty() && st.active_set(1).empty());  // [Ours] one survivor a call
    CHECK_EQ(st.entered().size(), st.active_set(0).size());
    st.update(t, 1000.f);
    CHECK_EQ(st.active_set(1).size(), st.active_set(0).size());
    CHECK_EQ(st.entered().size(), st.active_set(0).size());        // nothing new
    CHECK(st.active(15) && st.active(55) && !st.active(35));       // within 1000, round the corner too
    CHECK(st.potentially_visible(0) && st.completely_visible(39) && !st.potentially_visible(50));
    CHECK(!st.uncleared(12) && st.uncleared(50));                  // all it sees whole is cleared
    CHECK(st.uncleared(7));                                        // but not that one
    CHECK(!st.uncleared(1) && !st.uncleared(39));                  // [Bin] neither the start nor a saferoom ever is
    CHECK(st.completely_visible(8) && !st.completely_visible(20)); // obscured: only within 400
    CHECK(st.potentially_visible(20));
    st.entered().clear();
    st.take_revealed();
    stand(&t, 0, k.mesh, 25);
    st.update(t, 1000.f);
    CHECK(st.active(29) && !has(st.active_set(0), 30));            // the search stops there
    CHECK(has(st.active_set(0), 65) && has(st.active_set(0), 74)); // over the other street
    CHECK(has(st.entered(), 25) && !has(st.entered(), 18));        // 18 was in the other's set
    CHECK_NEAR(st.take_revealed(), 0.f, 1.f);                      // the same street
    stand(&t, 0, k.mesh, 60);
    st.update(t, 1000.f);
    CHECK_NEAR(st.take_revealed(), 40.f * 100.f * 100.f, 1.f);     // the other one, all of it new
    CHECK_EQ(st.take_vistas(), 0);                                 // 400,000: not enough for the music
    t.s[0].alive = t.s[1].alive = false;
    st.update(t, 1000.f);
    CHECK(!st.active(15) && !st.potentially_visible(0) && st.active_set(1).empty());
    CHECK(!st.uncleared(12));                                      // that stays
    st.reset(&k.mesh, &k.sights);
    CHECK(st.uncleared(12));
}

TEST(zombie_border) {
    Street k;
    CHECK(k.ready());
    areas::State st;
    st.reset(&k.mesh, &k.sights);
    st.set_borders({2000, 0, 0, -1, 0, 0});  // nothing east of x 2000
    CHECK(!st.beyond_border(10) && st.beyond_border(25));
    areas::Team t;
    stand(&t, 0, k.mesh, 18);
    st.update(t, 1000.f);
    CHECK(has(st.active_set(0), 17) && !has(st.active_set(0), 22));
}

TEST(mob_directions) {
    Street k;
    k.m.areas[70].z_nw = k.m.areas[70].z_ne = k.m.areas[70].z_se = k.m.areas[70].z_sw = 60;
    CHECK(k.ready());
    areas::State st;
    st.reset(&k.mesh, &k.sights);
    areas::Team t;
    stand(&t, 0, k.mesh, 25);
    stand(&t, 1, k.mesh, 20);
    st.update(t, 1500.f, true);
    mobarea::Places places;
    mobarea::Ask ask;
    auto list = [&](int dir) { places.reset(); return places.list(k.mesh, st, t, ask, dir, 0); };
    // Their own street is seen whole: only the other one is left.
    const std::vector<int> any = list(mobarea::kAnywhere);
    CHECK(any.size() > 20);
    for (int a : any) CHECK(a >= 40);
    for (int a : list(mobarea::kBehind)) CHECK(k.mesh.flow(a) <= 2000.f);
    for (int a : list(mobarea::kInFront)) CHECK(k.mesh.flow(a) >= 2500.f);
    CHECK(!list(mobarea::kBehind).empty() && !list(mobarea::kInFront).empty());
    ask.behind = 700;
    for (int a : list(mobarea::kBehind)) CHECK(k.mesh.flow(a) <= 1300.f);
    t.biled = 1;
    for (int a : list(mobarea::kNearItVictim)) CHECK(k.mesh.flow(a) >= 1000.f && k.mesh.flow(a) <= 4000.f);
    CHECK(list(mobarea::kAbove).empty());
    t.s[0].pos[2] = t.s[1].pos[2] = -60;
    CHECK(list(mobarea::kAbove) == std::vector<int>{70});
    t.s[0].pos[2] = t.s[1].pos[2] = 0;
    // Marks and shapes.
    k.mesh.set_spawn_attr(50, kNavNoMobs, true);
    k.mesh.set_spawn_attr(51, kNavFinale, true);
    k.mesh.set_spawn_attr(52, kNavRescueCloset, true);
    std::vector<int> now = list(mobarea::kAnywhere);
    CHECK(!has(now, 50) && !has(now, 51) && !has(now, 52) && has(now, 53));
    CHECK(has(list(mobarea::kSpecialsAnywhere), 50));
    ask.rule = mobarea::Rule::NearFinale;
    CHECK(list(mobarea::kAnywhere) == std::vector<int>{51});
    ask.rule = mobarea::Rule::Any;
    CHECK(has(list(mobarea::kAnywhere), 51) && has(list(mobarea::kAnywhere), 53));
    // Cleared ground is no hindrance in normal play, but it is in an event and for special infected.
    ask.rule = mobarea::Rule::Normal;
    st.clear(53);
    CHECK(has(list(mobarea::kAnywhere), 53) && !has(list(mobarea::kSpecialsAnywhere), 53));
    ask.event = true;
    CHECK(!has(list(mobarea::kAnywhere), 53));
    ask.ignore_clear = true;
    CHECK(has(list(mobarea::kAnywhere), 53) && has(list(mobarea::kSpecialsAnywhere), 53));
}

TEST(finale_mobs_come_from_anywhere_on_the_map) {
    Street k;
    k.m.areas[78].l4d2_flags = k.m.areas[79].l4d2_flags = kNavFinale;
    CHECK(k.ready());
    areas::State st;
    st.reset(&k.mesh, &k.sights);
    areas::Team t;
    stand(&t, 0, k.mesh, 10);
    st.update(t, 500.f, true);
    mobarea::Places places;
    mobarea::Ask ask;
    ask.rule = mobarea::Rule::FinaleList;
    CHECK(places.list(k.mesh, st, t, ask, mobarea::kBehind, 0) == (std::vector<int>{78, 79}));
    ask.rule = mobarea::Rule::Normal;
    CHECK(!has(places.list(k.mesh, st, t, ask, mobarea::kBehind, 0), 78));
    // A survival round without a fitting FINALE area: round the survivors, but still FINALE only.
    ask.rule = mobarea::Rule::FinaleListOrNormal;
    st.clear(78), st.clear(79);
    ask.event = true;
    places.reset();
    CHECK(places.list(k.mesh, st, t, ask, 0, 0).empty());
    k.mesh.set_spawn_attr(55, kNavFinale, true);
    st.reset(&k.mesh, &k.sights);
    places.reset();
    CHECK(places.list(k.mesh, st, t, ask, 0, 0) == (std::vector<int>{55, 78, 79}));
    // A map without FINALE areas: its BATTLEFIELD ones.
    for (int a : {55, 78, 79}) k.mesh.set_spawn_attr(a, kNavFinale, false);
    k.mesh.set_spawn_attr(60, kNavBattlefield, true);
    places.reset();
    CHECK(places.list(k.mesh, st, t, ask, 0, 0) == std::vector<int>{60});
}

TEST(mob_comes_a_few_a_frame_out_of_view) {
    Street k;
    CHECK(k.ready());
    areas::State st;
    st.reset(&k.mesh, &k.sights);
    areas::Team t;
    stand(&t, 0, k.mesh, 20);
    st.update(t, 1500.f, true);
    mobarea::Places places;
    mobarea::Ask ask;
    ask.direction = mobarea::kBehind;
    Game g;
    uint32_t rng = 3;
    CHECK_EQ(places.mob(k.mesh, st, t, ask, 50, 25, 0, &rng, g.host), 4);
    CHECK_EQ(places.chosen_count(), 2);
    int made = 4, frames = 1;
    for (; made < 50 && frames < 400; ++frames) made += places.mob(k.mesh, st, t, ask, 50 - made, 50, frames / 60.f, &rng, g.host);
    CHECK_EQ(made, 50);
    CHECK(frames < 40);
    for (int a : g.in) CHECK(a >= 40 && a <= 60);
    CHECK_EQ(places.mob(k.mesh, st, t, ask, 10, 0, 9, &rng, g.host), 0);  // no room: it waits
    CHECK_EQ(places.mob(k.mesh, st, t, ask, 3, 9, 9, &rng, g.host), 3);
    // An area gives 0.0064 a square unit: 64 on 100 x 100; a small one hands on to its neighbour.
    NavMaker s;
    for (int i = 0; i < 20; ++i) {
        s.area(25.f * i, 0, 25.f * i + 25.f, 25);
        if (i) s.link(i - 1, i);
    }
    CHECK(s.build());
    s.mesh.compute_flow(0, 19);
    areas::State ss;
    ss.reset(&s.mesh, &s.sights);
    areas::Team u;
    stand(&u, 0, s.mesh, 0);
    u.s[0].look[0] = -1.f;
    ss.update(u, 1500.f, true);
    places.reset();
    g.in.clear();
    ask.direction = 0;
    CHECK_EQ(places.mob(s.mesh, ss, u, ask, 4, 25, 0, &rng, g.host), 4);
    for (int f = 1; f < 9; ++f) places.mob(s.mesh, ss, u, ask, 4, 25, f / 60.f, &rng, g.host);
    std::vector<int> per(20, 0);
    for (int a : g.in) ++per[static_cast<size_t>(a)];
    for (int n : per) CHECK(n <= 4);
    CHECK_EQ(g.in.size(), size_t(36));
}

TEST(mob_points_in_view_are_not_used) {
    // One street alone, partly seen: a mob may stand up behind the survivor, never before it.
    NavMaker k;
    for (int i = 0; i < 30; ++i) {
        k.area(100.f * i, 0, 100.f * i + 100.f, 100);
        if (i) k.link(i - 1, i);
    }
    k.all_see(vvisfmt::kPotentially);
    CHECK(k.build());
    k.mesh.compute_flow(0, 29);
    areas::State st;
    st.reset(&k.mesh, &k.sights);
    areas::Team t;
    stand(&t, 0, k.mesh, 15, 1.f);
    st.update(t, 1500.f, true);
    Game g;
    mobarea::Places places;
    mobarea::Ask ask;
    uint32_t rng = 11;
    int made = 0;
    for (int f = 0; f < 3000; ++f) made += places.mob(k.mesh, st, t, ask, 5, 25, f / 60.f, &rng, g.host);
    CHECK(made > 100);
    for (size_t i = 0; i < g.placed.size(); i += 3) CHECK(g.placed[i] < 1650.f);
    // [Data] ZombieSpawnInFog: beyond the fog it may.
    t.fog_end = 600;
    ask.in_fog = true;
    g.placed.clear();
    for (int f = 0; f < 3000; ++f) places.mob(k.mesh, st, t, ask, 5, 25, 60 + f / 60.f, &rng, g.host);
    float far = 0;
    for (size_t i = 0; i < g.placed.size(); i += 3) {
        far = std::max(far, g.placed[i]);
        CHECK(g.placed[i] < 1650.f || g.placed[i] > 1550.f + 600.f);
    }
    CHECK(far > 2200.f);
}

TEST(open_ground_prefers_the_near_and_the_lone) {
    NavMaker k;  // 30 x 30 areas of 100
    for (int y = 0; y < 30; ++y)
        for (int x = 0; x < 30; ++x) {
            k.area(100.f * x, 100.f * y, 100.f * x + 100.f, 100.f * y + 100.f);
            if (x) k.link(y * 30 + x - 1, y * 30 + x);
            if (y) k.link(y * 30 + x - 30, y * 30 + x);
        }
    CHECK(k.build());
    k.mesh.compute_flow(0, 899);
    areas::State st;
    st.reset(&k.mesh, &k.sights);
    areas::Team t;
    stand(&t, 0, k.mesh, 0), stand(&t, 1, k.mesh, 1), stand(&t, 2, k.mesh, 29 * 30 + 29);  // two together, one alone
    st.update(t, 5000.f, true);
    mobarea::Places places;
    mobarea::Ask ask;
    ask.direction = mobarea::kLargeVolume;
    Game g;
    g.host.clear = [](void*, const float*, const float*) { return false; };
    uint32_t rng = 5;
    int lone = 0, pair = 0;
    for (int n = 0; n < 300; ++n) {
        places.choose_again();
        places.mob(k.mesh, st, t, ask, 1, 25, n * 0.001f, &rng, g.host);
        CHECK_EQ(places.chosen_count(), 4);
        for (int i = 0; i < 4; ++i) {
            float c[3];
            k.mesh.middle(places.chosen(i), c);
            (c[0] + c[1] > 3000.f ? lone : pair)++;
        }
    }
    CHECK(lone > 3 * pair);  // five times as likely
}

TEST(special_infected_places) {
    Street k;
    CHECK(k.ready());
    areas::State st;
    st.reset(&k.mesh, &k.sights);
    areas::Team t;
    stand(&t, 0, k.mesh, 20);
    st.update(t, 1500.f, true);
    mobarea::Places places;
    mobarea::Ask ask;
    Game g;
    uint32_t rng = 9;
    float at[3];
    int area = -1, ahead = 0, ok = 0;
    for (int n = 0; n < 200; ++n) {
        if (!places.special(k.mesh, &st, t, ask, special::Class::Hunter, 5, 0, &rng, g.host, at, &area)) continue;
        ++ok;
        CHECK(area >= 40);
        const float dx = at[0] - t.s[0].pos[0], dy = at[1] - t.s[0].pos[1], dz = at[2] - t.s[0].pos[2];
        CHECK(sqrtf(dx * dx + dy * dy + dz * dz) >= 549.9f - fabsf(dz));  // z_spawn_safety_range
        ahead += k.mesh.flow(area) >= 2000.f;
    }
    CHECK(ok > 150);
    CHECK(ahead > ok * 3 / 4);  // in front, unless half the tries were in vain
    // Seen from anywhere, even behind a back: not there, and the area is done with.
    k.mesh.middle(5, at);
    st.reset(&k.mesh, &k.sights);
    CHECK(!mobarea::special_fits(k.mesh, &st, t, ask, special::Class::Boomer, at, 5, g.host));
    CHECK(!st.uncleared(5));
    k.mesh.middle(70, at);
    CHECK(mobarea::special_fits(k.mesh, &st, t, ask, special::Class::Boomer, at, 70, g.host));
    k.mesh.set_spawn_attr(70, kNavCheckpoint, true);
    ask.left_start = false;
    CHECK(!mobarea::special_fits(k.mesh, &st, t, ask, special::Class::Boomer, at, 70, g.host));
    ask.left_start = true;
    CHECK(mobarea::special_fits(k.mesh, &st, t, ask, special::Class::Boomer, at, 70, g.host));
    g.full = true;
    CHECK(!mobarea::special_fits(k.mesh, &st, t, ask, special::Class::Boomer, at, 70, g.host));
}

TEST(wanderers_dealt_by_the_route) {
    Street k;
    k.m.areas[60].l4d2_flags = kNavEmpty;
    CHECK(k.ready());
    CHECK_NEAR(k.mesh.route_length(), 3900.f, 1.f);
    areas::State st;
    st.reset(&k.mesh, &k.sights);
    wander::Population pop;
    uint32_t rng = 21;
    CHECK_EQ(pop.place(k.mesh, &st, 0.03f, &rng), 117);  // 3900 * 0.03
    CHECK_EQ(pop.left(st, k.mesh), 117);
    for (int a : {0, 1, 38, 39, 60}) CHECK_EQ(st.population(a), 0);
    Game g;
    areas::Team t;
    stand(&t, 0, k.mesh, 20);
    st.update(t, 1000.f, true);
    int seen_ones = 0;
    for (int a = 2; a < 38; ++a) seen_ones += st.population(a);
    CHECK_EQ(seen_ones, 0);                              // all the street is in sight: cleared
    int other = 0;
    for (int a : st.active_set(0)) other += st.population(a);
    CHECK(other > 5);
    CHECK_EQ(pop.step(k.mesh, &st, t, false, 25, false, 0, &rng, g.host), 0);  // an event is on
    CHECK(st.entered().empty());
    int made = 0;
    for (int f = 0; f < 600; ++f) made += pop.step(k.mesh, &st, t, true, 25 - made, false, f / 60.f, &rng, g.host);
    const int most = std::min(other, 25);
    CHECK_EQ(made, most);                                // the sweep finds them all the same
    for (int a : g.in) CHECK(a >= 40 && st.active(a));
    // No room there: they move on, none is lost.
    areas::State s2;
    s2.reset(&k.mesh, &k.sights);
    wander::Population p2;
    p2.place(k.mesh, &s2, 0.03f, &rng);
    s2.update(t, 1000.f, true);
    g.full = true;
    const int before = p2.left(s2, k.mesh);
    for (int f = 0; f < 600; ++f) p2.step(k.mesh, &s2, t, true, 25, false, f / 60.f, &rng, g.host);
    CHECK_EQ(p2.left(s2, k.mesh), before);
}

TEST(threats_along_the_route) {
    NavMaker k;
    for (int side = 0; side < 2; ++side)
        for (int i = 0; i < 300; ++i) {
            k.area(100.f * i, side * 120.f, 100.f * i + 100.f, side * 120.f + 100.f);
            if (i) k.link(side * 300 + i - 1, side * 300 + i);
        }
    for (int i = 5; i < 300; i += 10) k.link(i, 300 + i);
    CHECK(k.build());
    k.mesh.compute_flow(0, 299);
    k.mesh.compute_route(nullptr);
    CHECK_NEAR(k.mesh.route_length(), 29900.f, 1.f);
    uint32_t rng = 31;
    for (int n = 0; n < 50; ++n) {
        const int marked = wander::mark_threats(&k.mesh, true, 1500.f, &rng);
        std::vector<float> at;
        for (int a = 0; a < 600; ++a)
            if (k.mesh.spawn_attr(a) & kNavThreat) at.push_back(0.5f * (k.mesh.area(a).x0 + k.mesh.area(a).x1));
        CHECK_EQ(int(at.size()), marked);
        CHECK(marked >= 2 && marked <= 5);
        std::sort(at.begin(), at.end());
        CHECK(at[0] >= 3000.f - 250.f && at[0] <= 3000.f + 7475.f + 350.f);
        for (size_t i = 1; i < at.size(); ++i) CHECK(at[i] - at[i - 1] >= 7475.f * 0.8f - 600.f && at[i] - at[i - 1] <= 7475.f * 1.2f + 600.f);
    }
    // The threat goes to the first area further on where nobody would see it.
    areas::State st;
    st.reset(&k.mesh, &k.sights);
    areas::Team t;
    stand(&t, 0, k.mesh, 100);
    st.update(t, 1500.f, true);
    Game g;
    g.host.clear = [](void*, const float a[3], const float b[3]) { return (a[1] < 110.f) == (b[1] < 110.f) && b[0] < 12050.f; };
    mobarea::Places places;
    mobarea::Ask ask;
    float at[3];
    int area = -1;
    CHECK(wander::threat_place(k.mesh, &st, t, ask, &places, special::Class::Witch, 112, 0, &rng, g.host, at, &area));
    CHECK_EQ(area, 120);                                 // x 12050 is its middle, and that is hidden
    k.mesh.set_spawn_attr(120, kNavNoThreat, true);
    CHECK(wander::threat_place(k.mesh, &st, t, ask, &places, special::Class::Witch, 112, 0, &rng, g.host, at, &area));
    CHECK_EQ(area, 121);
    st.add_population(119, 2), st.add_population(130, 2);
    wander::clear_around(k.mesh, &st, 121, at);
    CHECK_EQ(st.population(119), 0);
    CHECK_EQ(st.population(130), 2);
}

TEST_MAIN()

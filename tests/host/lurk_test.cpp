// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 what the special infected do between their attacks (game/lurk.h).
#include "lurk.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "nav_maker.h"
#include "test.h"

using namespace lurk;

namespace {

// A street of 40 areas of 100 units (0 to 39), and beside each a yard (40 to 79) that the street leads into. The survivors
// stand in area 5. They see the street up to area 19 whole, 20 to 24 a little, and none of the yards but those of 10 to 12.
struct Street : NavMaker {
    areas::State st;
    areas::Team team;
    Street() {
        for (int i = 0; i < 40; ++i) area(100.f * static_cast<float>(i), 0, 100.f * static_cast<float>(i + 1), 100, 0, i == 0 ? 0x80u : i == 39 ? 0x800u : 0u);
        for (int i = 0; i < 40; ++i) area(100.f * static_cast<float>(i), 100, 100.f * static_cast<float>(i + 1), 200, i == 30 ? 90.f : 0.f);
        for (int i = 0; i < 39; ++i) link(i, i + 1);
        for (int i = 0; i < 40; ++i) link(i, 40 + i);
        for (int i = 0; i < 25; ++i)
            if (i != 5) sees(5, i, static_cast<uint8_t>(i < 20 ? vvisfmt::kPotentially | vvisfmt::kCompletely : vvisfmt::kPotentially));
        for (int i = 50; i < 53; ++i) sees(5, i, vvisfmt::kPotentially | vvisfmt::kCompletely);
    }
    bool ready() {
        if (!build()) return false;
        mesh.compute_flow(0, 39);
        mesh.compute_route(nullptr);
        st.reset(&mesh, &sights);
        team.n = 1;
        team.s[0].alive = true;
        team.s[0].area = 5;
        st.update(team, 1500.f, true);
        return st.lists();
    }
};

// One special infected, in the middle of area `area`, whose victim is in area 5.
struct One {
    Street& k;
    Mind m;
    Facts f;
    float team[1][3];
    uint32_t rng = 7;
    One(Street& s, special::Class c, int area) : k(s) {
        f.cls = c;
        f.nav = &k.mesh, f.areas = &k.st;
        f.team = team, f.team_n = 1;
        f.rng = &rng;
        f.their = f.first_area = 5;
        f.first = 0;
        k.mesh.middle(5, team[0]);
        memcpy(f.victim, team[0], sizeof f.victim);
        f.victim_flow = f.first_flow = k.mesh.flow(5);
        f.ready = true;
        put(area);
    }
    void put(int area) {
        m.area = area;
        k.mesh.middle(area, f.at);
        const float d[3] = {f.at[0] - f.victim[0], f.at[1] - f.victim[1], f.at[2] - f.victim[2]};
        f.range = f.near_free = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        f.next = area < 40 ? area - 1 : area - 40;
    }
    Act now(int times = 1) {
        for (int i = 0; i < times; ++i) think(&m, f);
        return m.act;
    }
    void view(bool on) { m.in_view = m.in_open = on; }
};

}  // namespace

TEST(far_ahead_it_waits) {
    Street k;
    CHECK(k.ready());
    CHECK(k.mesh.flow(30) - 1500.f > k.mesh.flow(5));
    for (special::Class c : {special::Class::Hunter, special::Class::Boomer, special::Class::Smoker}) {
        One o(k, c, 30);
        CHECK(o.now() == Act::Still);
        CHECK(!o.m.strikes);
        o.f.scene.aggressive = true;
        CHECK(o.now() != Act::Still);
        o.f.scene.aggressive = false;
        o.view(true);
        CHECK(o.now() != Act::Still || c == special::Class::Smoker);
        One near(k, c, 19);  // 1400 ahead
        near.f.next = -1;
        CHECK(near.now() != Act::Still);
    }
    One j(k, special::Class::Jockey, 30);  // a Jockey never does
    CHECK(j.now() == Act::Fight);
    One h(k, special::Class::Hunter, 30);  // nor a Hunter on fire
    h.f.burning = true;
    CHECK(h.now() == Act::Fight);
}

TEST(round_a_corner_a_hunter_lets_them_come) {
    Street k;
    CHECK(k.ready());
    One o(k, special::Class::Hunter, 47);  // a yard by the street, 200 from them
    CHECK(o.now() == Act::Still && o.m.strikes && o.m.crouched);
    o.view(true);
    CHECK(o.now() == Act::Fight);
    o.view(false);
    CHECK(o.now() == Act::Still);
    o.f.trouble = true;
    CHECK(o.now() == Act::Fight);
    o.f.trouble = false;
    o.f.scene.event = true;
    CHECK(o.now() == Act::Fight);
    o.f.scene.event = false;
    o.f.scene.finale = true;
    CHECK(o.now() == Act::Fight);
    o.f.scene.finale = false;
    o.f.victim_flow = k.mesh.flow(7) + 600.f;  // they went past
    CHECK(o.now() == Act::Fight);
    One in(k, special::Class::Hunter, 10);  // where they might see it
    CHECK(in.now() == Act::Fight);
    // A Boomer goes by what they see whole: 21 and 22 not, 19 yes.
    One b(k, special::Class::Boomer, 22);
    b.f.victim_flow = k.mesh.flow(8);
    CHECK(b.now() == Act::Fight);
    b.put(20);
    CHECK(b.now() == Act::Still);
    One h(k, special::Class::Hunter, 20);
    CHECK(h.now() == Act::Fight);
}

TEST(a_hurt_hunter_leaps_into_cover) {
    Street k;
    CHECK(k.ready());
    One o(k, special::Class::Hunter, 9);
    o.view(true);
    o.m.flee = true;
    CHECK(o.now() == Act::Leap);
    CHECK_EQ(o.m.goal, 56);  // of the yards nobody sees within 750, the farthest from them
    CHECK(o.now(30) == Act::Leap);
    // One too close, or all of them far away: no.
    One c(k, special::Class::Hunter, 9);
    c.m.flee = true;
    c.team[0][0] = c.f.at[0] + 60, c.team[0][1] = c.f.at[1];
    CHECK(c.now() == Act::Fight && !c.m.flee);
    c.m.flee = true, c.m.retry_in = 0;
    c.team[0][0] = c.f.at[0] + 1100;
    CHECK(c.now() == Act::Fight);
    // What he cannot see the middle of is no cover for him.
    One b(k, special::Class::Hunter, 9);
    b.m.flee = true;
    b.f.clear = [](const float p[3]) { return p[1] < 100; };
    CHECK(b.now() == Act::Fight);
    // A victim to be left alone, even close by.
    One s(k, special::Class::Hunter, 9);
    s.f.spared = true;
    CHECK(s.now() == Act::Leap);
}

TEST(a_boomer_seen_too_long_hides_and_comes_back) {
    Street k;
    CHECK(k.ready());
    One o(k, special::Class::Boomer, 15);  // 1000 away: beyond his reach and 250 more
    o.view(true);
    CHECK(o.now(10) == Act::Fight);
    CHECK(o.now(2) == Act::Cover);
    CHECK(o.m.goal >= 40);
    CHECK(o.now(20) == Act::Cover);
    o.put(o.m.goal);
    o.view(false);
    CHECK(o.now() == Act::Hide);
    int n = 0;
    while (o.now() == Act::Hide && n < 100) ++n;
    CHECK(n >= 39 && n <= 61);
    // Out in the open again while he hides: at once.
    o.view(true);
    o.m.exposed = 5;
    o.put(15);
    CHECK(o.now() == Act::Cover);
    o.m.act = Act::Hide, o.m.left = 5, o.m.in_open = true, o.m.in_view = false, o.m.exposed = -1;
    CHECK(o.now() != Act::Hide);
    // In the calm after a peak he keeps hiding, and goes into cover without waiting.
    One c(k, special::Class::Boomer, 9);
    c.view(true);
    c.f.scene.calm = true;
    CHECK(c.now() == Act::Cover);
    c.view(false);
    CHECK(c.now() == Act::Hide && c.now(100) == Act::Hide);
    // Empty: into cover, unless somebody is covered already.
    One e(k, special::Class::Boomer, 9);
    e.view(true);
    e.f.ready = false;
    e.f.biled = true;
    CHECK(e.now() == Act::Fight);
    e.f.biled = false;
    CHECK(e.now() == Act::Cover);
    e.view(false);
    e.m.act = Act::Fight;
    CHECK(e.now() == Act::Still);
}

TEST(a_smoker_goes_for_a_high_place) {
    Street k;
    // A roof over area 12, that the survivors' area sees whole.
    k.m.areas[52].z_nw = k.m.areas[52].z_ne = k.m.areas[52].z_se = k.m.areas[52].z_sw = 120;
    CHECK(k.ready());
    One o(k, special::Class::Smoker, 10);
    CHECK(o.now() == Act::Height);
    CHECK_EQ(o.m.goal, 52);
    CHECK(o.m.strikes);
    CHECK(o.now(25) == Act::Height);
    o.m.lost = true;  // no way up there: straight at them, for two seconds
    CHECK(o.now() == Act::Fight);
    CHECK(o.now(18) == Act::Fight);
    // His tongue is not back: into cover, if anybody could see him; else he stays.
    One c(k, special::Class::Smoker, 10);
    c.f.ready = false;
    c.view(true);
    CHECK(c.now() == Act::Cover);
    CHECK(c.m.goal >= 40 && !k.st.seen_by(c.m.goal));
    c.m.there = true;
    c.view(false);
    CHECK(c.now() == Act::Still && !c.m.strikes);
    // On the way there his chance comes.
    One s(k, special::Class::Smoker, 10);
    s.f.ready = false;
    s.view(true);
    CHECK(s.now() == Act::Cover);
    s.f.ready = s.f.sees = true;
    CHECK(s.now() != Act::Cover);
}

TEST(a_charger_waits_until_he_is_found_out) {
    Street k;
    CHECK(k.ready());
    auto fresh = [&] { return One(k, special::Class::Charger, 47); };
    One o = fresh();
    o.f.team = o.team, o.f.rng = &o.rng;
    CHECK(o.now(200) == Act::Still);
    o.view(true);
    CHECK(o.now() == Act::Fight);
    o.view(false);
    CHECK(o.now() == Act::Fight);  // for good
    One m = fresh();
    m.f.team = m.team, m.f.rng = &m.rng;
    m.f.scene.mob_in = 5;
    CHECK(m.now() == Act::Still);
    m.f.scene.mob_in = 1.5f;
    CHECK(m.now() == Act::Fight);
    // Somebody stands above him: out from there, and out of sight he waits again.
    One u(k, special::Class::Charger, 9);
    u.m.waits = false;
    u.view(true);
    u.f.victim[0] = u.f.at[0] + 50, u.f.victim[1] = u.f.at[1], u.f.victim[2] = u.f.at[2] + 60;
    CHECK(u.now() == Act::Cover);
    u.view(false);
    u.f.victim[2] = u.f.at[2];
    CHECK(u.now() == Act::Still && u.m.waits);
}

TEST(a_spitter_lies_in_ambush) {
    Street k;
    CHECK(k.ready());
    One o(k, special::Class::Spitter, 24);
    CHECK(o.now() == Act::Perch);
    CHECK(o.m.goal >= 20 && o.m.goal < 39);  // on the way along the map, beyond them, not seen whole, no saferoom
    CHECK(!o.m.strikes);
    o.put(o.m.goal);
    o.m.there = true;
    CHECK(o.now() == Act::Ambush);
    CHECK(o.now(290) == Act::Ambush);
    CHECK(o.now(15) == Act::Fight);  // half a minute at most
    auto waits = [&](One& w) {
        w.f.team = w.team, w.f.rng = &w.rng;
        w.m.begun = true;
        w.m.act = Act::Ambush;
        w.m.left = 30;
    };
    One a(k, special::Class::Spitter, 24);
    waits(a);
    a.team[0][0] = a.f.at[0] - 700;
    CHECK(a.now() == Act::Fight);
    One b(k, special::Class::Spitter, 24);
    waits(b);
    b.f.ready = false;
    b.team[0][0] = b.f.at[0] - 700;
    CHECK(b.now() == Act::Ambush);
    b.view(true);  // seen, and nothing to spit yet: elsewhere
    CHECK(b.now() == Act::Perch);
    One c(k, special::Class::Spitter, 24);
    waits(c);
    c.f.first_flow = k.mesh.flow(24) + 1;
    CHECK(c.now() == Act::Fight);
    One h(k, special::Class::Spitter, 24);
    waits(h);
    h.m.hurt = true;
    CHECK(h.now() == Act::Fight);
    // After a spit: about every other time.
    int n = 0;
    uint32_t rng = 3;
    for (int i = 0; i < 2000; ++i) {
        Mind m;
        spat(&m, &rng);
        n += m.act == Act::Perch;
    }
    std::printf("    after 2000 spits %d ambushes\n", n);
    CHECK(n > 900 && n < 1080);
    // In a finale there is no lying about.
    One f(k, special::Class::Spitter, 24);
    f.f.scene.finale = true;
    CHECK(f.now() == Act::Fight);
}

TEST(without_a_place_on_the_mesh_it_fights) {
    Street k;
    CHECK(k.ready());
    for (int c = 1; c <= 6; ++c) {
        One o(k, static_cast<special::Class>(c), 30);
        o.m.area = -1;
        CHECK(o.now() == Act::Fight);
    }
}

TEST_MAIN()

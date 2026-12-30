// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 pills that become a first aid kit or a defibrillator (game/pill_change.h).
#include <map>
#include <set>

#include "mutation.h"
#include "nav_maker.h"
#include "pill_change.h"
#include "test.h"

using namespace pills;

namespace {

One one(float health, bool kit, bool last = false, bool defib = false) {
    One o;
    o.alive = true, o.health = health, o.kit = kit, o.last_life = last, o.defibrillator = defib;
    return o;
}

struct Way {
    std::map<int, Is> is;
    std::set<int> seen;
    int changes = 0;
    World world() {
        World w;
        w.is = [this](int i) { return is[i]; };
        w.seen = [this](int i) { return seen.count(i) != 0; };
        w.become = [this](int i, Is to) { is[i] = to, ++changes; };
        return w;
    }
};
std::vector<Thing> row(std::vector<float> flows) {
    std::vector<Thing> t;
    for (size_t i = 0; i < flows.size(); ++i) t.push_back({static_cast<int>(i), flows[i], false});
    return t;
}

}  // namespace

TEST(the_team_needs_a_kit_for_each_who_is_hurt_and_has_none) {
    One t[4] = {one(100, true), one(30, false), one(49, false), one(20, true)};
    CHECK_EQ(needs(t, 4).kits, 1);  // two without; the healthy one's kit counts for one of them
    t[0] = one(50, false);
    CHECK_EQ(needs(t, 4).kits, 2);
    t[1].alive = false;
    CHECK_EQ(needs(t, 4).kits, 1);
    CHECK(!needs(t, 4).defibrillator);
    t[2].last_life = true;
    CHECK(needs(t, 4).defibrillator);
    t[0].defibrillator = true;
    CHECK(!needs(t, 4).defibrillator);
}

TEST(pills_ahead_become_what_is_needed) {
    Way way;
    way.is = {{0, Is::Pills}, {1, Is::Pills}, {2, Is::Pills}, {3, Is::Pills}, {4, Is::Pills}};
    Change c;
    c.start(row({400, 1200, 1500, 2900, 3500}));
    const One t[2] = {one(20, false, true), one(30, false)};
    // Item 0 is 600 behind the leader, 4 is 2500 ahead: neither changes.
    c.step(0.1f, 1000, t, 2, way.world());
    CHECK(way.is[0] == Is::Pills && way.is[4] == Is::Pills);
    CHECK(way.is[1] == Is::Kit && way.is[2] == Is::Kit);
    CHECK(way.is[3] == Is::Defibrillator);
    CHECK_EQ(way.changes, 3);
    CHECK_EQ(static_cast<int>(c.left()), 4);
    // The two kits and the defibrillator that lie there now are what was needed.
    for (int k = 0; k < 100; ++k) c.step(0.1f, 1000, t, 2, way.world());
    CHECK_EQ(way.changes, 3);
    // One of the kits is taken by somebody who then still has less than 50: one is needed less, and one lies there less.
    way.is[1] = Is::Gone;
    const One after[2] = {one(20, true, true), one(30, false)};
    for (int k = 0; k < 100; ++k) c.step(0.1f, 1600, after, 2, way.world());
    CHECK_EQ(way.changes, 3);
}

TEST(what_somebody_has_seen_stays_what_it_is) {
    Way way;
    way.is = {{0, Is::Pills}, {1, Is::Pills}};
    way.seen = {0};
    Change c;
    c.start(row({300, 600}));
    const One healthy[1] = {one(100, false)}, hurt[1] = {one(10, false)};
    c.step(1, 0, healthy, 1, way.world());
    way.seen.clear();
    c.step(5, 0, hurt, 1, way.world());
    CHECK(way.is[0] == Is::Pills && way.is[1] == Is::Kit);
}

TEST(it_is_looked_at_every_five_seconds) {
    Way way;
    way.is = {{0, Is::Pills}};
    Change c;
    c.start(row({100}));
    const One healthy[1] = {one(100, false)}, hurt[1] = {one(10, false)};
    c.step(0.1f, 0, healthy, 1, way.world());
    for (int k = 0; k < 49; ++k) c.step(0.1f, 0, hurt, 1, way.world());
    CHECK(way.is[0] == Is::Pills);
    c.step(0.2f, 0, hurt, 1, way.world());
    CHECK(way.is[0] == Is::Kit);
}

TEST(the_first_table_that_has_an_option_counts) {
    float v[mutation::kOptions] = {};
    bool has[mutation::kOptions] = {};
    mutation::Rules r;
    CHECK(r.claw() == 1.f && !r.on(mutation::kHurry) && r.on(mutation::kPills, true) && !r.gnome());
    v[mutation::kClaw] = 15, has[mutation::kClaw] = true;
    v[mutation::kPills] = 0, has[mutation::kPills] = true;
    r.add(v, has);
    v[mutation::kClaw] = 3, v[mutation::kVip] = 1, has[mutation::kVip] = true;
    r.add(v, has);
    CHECK(r.claw() == 15.f && !r.on(mutation::kPills, true) && r.gnome());
}

TEST(what_the_modes_script_says_of_things) {
    int asked = 0;
    const mutation::Things t = mutation::things([&](const char* fn, const char* about, int number, float* value, std::string* text) {
        ++asked;
        const std::string f = fn, a = about ? about : "";
        *value = 1.f;
        if (f == "AllowWeaponSpawn") return *value = a == "weapon_rifle" || a == "ammo" ? 0.f : 1.f, 1;
        if (f == "ConvertWeaponSpawn") {
            *text = a == "weapon_pipe_bomb" ? "weapon_vomitjar_spawn" : a == "weapon_vomitjar" ? "weapon_molotov_spawn" : a == "weapon_smg" ? "weapon_rifle_spawn" : "";
            if (!text->empty()) return 2;
            return *value = 0, 1;
        }
        if (f == "ShouldAvoidItem") return *value = a == "weapon_molotov", 1;
        if (f == "AllowFallenSurvivorItem") return *value = a != "weapon_first_aid_kit", 1;
        if (f == "GetDefaultItem" && number < 2) return *text = number ? "pistol_magnum" : "weapon_rifle_m60", 2;
        if (f == "ConvertZombieClass") return *value = number == 3 ? 5.f : number == 4 ? 12.f : static_cast<float>(number), 1;
        return 0;
    });
    CHECK(asked > 100);
    CHECK(!t.allows("weapon_rifle") && !t.allows("ammo") && t.allows("weapon_smg"));
    CHECK(t.spawned("weapon_pipe_bomb") == "weapon_molotov");  // one after the other
    CHECK(t.spawned("weapon_smg").empty());                     // it would be one that is not allowed
    CHECK(t.spawned("weapon_pistol") == "weapon_pistol" && t.spawned("weapon_rifle").empty());
    CHECK(t.avoids("weapon_molotov") && !t.avoids("weapon_pistol"));
    CHECK(!t.on_fallen("weapon_first_aid_kit") && t.on_fallen("weapon_pain_pills") && !t.on_fallen("weapon_rifle"));
    CHECK_EQ(t.first.size(), 2u);
    CHECK(t.zombie[3] == 5 && t.zombie[4] == 4 && t.zombie[1] == 1 && t.zombie[8] == 8);  // a Hunter comes as a Jockey; 12 is no class
    const mutation::Things none = mutation::things([](const char*, const char*, int, float*, std::string*) { return 0; });
    CHECK(none.allows("weapon_rifle") && none.spawned("weapon_smg") == "weapon_smg" && none.first.empty());
}

TEST(the_gnome_lies_near_the_start) {
    NavMaker n;
    const int start = n.area(0, 0, 200, 200, 0, navm::kNavPlayerStart);
    const int shut = n.area(200, 0, 400, 200, 10, navm::kNavCheckpoint), room = n.area(400, 0, 500, 200, 20, navm::kNavCheckpoint);
    n.link(start, shut), n.link(shut, room);
    CHECK(n.build());
    const float at[3] = {100, 100, 0};
    uint32_t rng = 7;
    float out[3];
    int in_room = 0;
    for (int k = 0; k < 50; ++k) {
        CHECK(mutation::gnome_spot(n.mesh, at, [](const float p[3]) { return p[0] > 400; }, &rng, out));
        in_room += out[0] >= 400 && out[0] <= 500 && out[1] >= 0 && out[1] <= 200 && fabsf(out[2] - 20.f) < 0.01f;
    }
    CHECK_EQ(in_room, 50);
    CHECK(!mutation::gnome_spot(n.mesh, at, [](const float*) { return false; }, &rng, out));
}

TEST_MAIN()

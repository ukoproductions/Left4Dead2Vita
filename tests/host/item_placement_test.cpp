// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.62.8: which item spawns a round uses (game/item_placement.h), on a made-up nav mesh: a
// corridor of 40 areas, 600 x 600 units each, the first the start, the last five a finale.
#include <string.h>

#include <vector>

#include "item_placement.h"
#include "test.h"

namespace {

constexpr int kN = 40;
constexpr float kSize = 600.f;

struct Corridor {
    vnavfmt::VnavHeader h{};
    std::vector<vnavfmt::VnavArea> areas;
    std::vector<vnavfmt::VnavConnection> conns;
    navm::NavMesh nav;
    Corridor() {
        areas.resize(kN);
        for (int x = 0; x < kN; ++x) {
            vnavfmt::VnavArea& a = areas[static_cast<size_t>(x)];
            memset(&a, 0, sizeof a);
            a.x0 = x * kSize, a.x1 = a.x0 + kSize, a.y0 = 0, a.y1 = kSize;
            a.l4d2_flags = x == 0 ? navm::kNavPlayerStart : x >= kN - 5 ? navm::kNavFinale : 0;
            a.nav_id = static_cast<uint32_t>(x);
            a.conn_first = static_cast<uint32_t>(conns.size());
            if (x > 0) conns.push_back({static_cast<uint32_t>(x - 1), 3u});
            if (x + 1 < kN) conns.push_back({static_cast<uint32_t>(x + 1), 1u});
            a.conn_count = static_cast<uint32_t>(conns.size()) - a.conn_first;
        }
        memcpy(h.magic, "VNAV", 4);
        h.version = vnavfmt::kVnavVersion;
        h.bounds_max[0] = kN * kSize, h.bounds_max[1] = kSize;
        h.areas.count = kN;
        h.connections.count = static_cast<uint32_t>(conns.size());
        vnavfmt::VnavView v;
        v.header = &h;
        v.areas = areas.data();
        v.connections = conns.data();
        nav.init(v);
        nav.compute_flow(0);
    }
};

place::Spawn at(place::Pool p, float x) {
    place::Spawn s;
    s.pool = p;
    s.pos[0] = x;
    s.pos[1] = 300;
    return s;
}
int left(const std::vector<place::Spawn>& v) {
    int n = 0;
    for (const place::Spawn& s : v) n += s.removed ? 0 : 1;
    return n;
}

}  // namespace

TEST(items_are_thinned_to_the_map_density_and_spread_out) {
    Corridor c;
    CHECK(c.nav.ok());
    // 35 walkable areas outside the finale: 35 / 36 of 100 yards square, so int(6.48 x 0.97) = 6.
    place::Params p;
    for (uint32_t seed = 1; seed < 40; ++seed) {
        std::vector<place::Spawn> v;
        for (int i = 2; i < 34; ++i) v.push_back(at(place::kPills, i * kSize + 300));
        uint32_t rng = seed * 7919u;
        place::thin(v, &c.nav, p, &rng);
        CHECK_EQ(left(v), 6);
        // Spread: both halves of the corridor have some.
        int low = 0;
        for (const place::Spawn& s : v) low += !s.removed && s.pos[0] < 18 * kSize ? 1 : 0;
        CHECK(low >= 1 && low <= 5);
    }
}

TEST(different_seeds_choose_different_spawns_and_the_same_seed_the_same) {
    Corridor c;
    place::Params p;
    auto run = [&](uint32_t seed) {
        std::vector<place::Spawn> v;
        for (int i = 2; i < 34; ++i) v.push_back(at(place::kMolotov, i * kSize + 300));
        place::thin(v, &c.nav, p, &seed);
        std::vector<bool> r;
        for (const place::Spawn& s : v) r.push_back(s.removed);
        return r;
    };
    CHECK(run(5) == run(5));
    int differ = 0;
    for (uint32_t s = 10; s < 20; ++s) differ += run(s) != run(s + 100) ? 1 : 0;
    CHECK(differ >= 8);
}

TEST(the_start_must_exist_and_negative_densities_are_left_alone) {
    Corridor c;
    place::Params p;
    for (float& d : p.density) d = 0;
    p.super_density = 0;
    p.density[place::kMagnum] = -1;
    std::vector<place::Spawn> v;
    v.push_back(at(place::kPills, 300));          // in the start area
    v.push_back(at(place::kPills, 5 * kSize));    // out
    v.push_back(at(place::kPills, 8 * kSize));    // must exist
    v.back().must_exist = true;
    v.push_back(at(place::kMagnum, 9 * kSize));   // all of them
    v.push_back(at(place::kGasCan, 300));         // a prop, even at the start: out
    v.back().prop = true;
    v.push_back(at(place::kNoPool, 9 * kSize));   // a kind that is not thinned
    uint32_t rng = 3;
    place::thin(v, &c.nav, p, &rng);
    const bool want[] = {false, true, false, false, true, false};
    for (size_t i = 0; i < v.size(); ++i) CHECK_EQ(v[i].removed, want[i]);
}

TEST(a_cluster_stays_or_goes_as_one) {
    Corridor c;
    place::Params p;
    p.density[place::kDefib] = 3;  // int(3 x 0.97) = 2 clusters
    for (uint32_t seed = 1; seed < 20; ++seed) {
        std::vector<place::Spawn> v;
        for (int i = 2; i < 30; i += 4)
            for (int k = 0; k < 3; ++k) v.push_back(at(place::kDefib, i * kSize + 300 + k * 20));
        uint32_t rng = seed;
        place::thin(v, &c.nav, p, &rng);
        CHECK_EQ(left(v), 6);
        for (size_t i = 0; i < v.size(); i += 3) CHECK(v[i].removed == v[i + 1].removed && v[i].removed == v[i + 2].removed);
    }
}

TEST(a_finale_area_has_its_own_count) {
    Corridor c;
    place::Params p;
    for (uint32_t seed = 1; seed < 20; ++seed) {
        std::vector<place::Spawn> v;
        for (int i = 0; i < 12; ++i) v.push_back(at(i % 2 ? place::kMolotov : place::kPipeBomb, 35 * kSize + 200 + i * 220));
        v.push_back(at(place::kPills, 36 * kSize + 100));
        v.push_back(at(place::kPills, 37 * kSize + 100));
        uint32_t rng = seed;
        place::thin(v, &c.nav, p, &rng);
        CHECK_EQ(left(v), 3 + 2);  // three throwables or props between them; the pills all stay
    }
}

TEST(the_super_weapons_share_one_number) {
    Corridor c;
    place::Params p;
    p.super_density = 2.5f;  // int(2.5 x 0.97) = 2
    std::vector<place::Spawn> v;
    for (int i = 2; i < 12; ++i) v.push_back(at(place::kChainsaw, i * kSize));
    for (int i = 2; i < 12; ++i) v.push_back(at(place::kGrenadeLauncher, i * kSize));
    for (int i = 2; i < 12; ++i) v.push_back(at(place::kM60, i * kSize));
    uint32_t rng = 77;
    place::thin(v, &c.nav, p, &rng);
    CHECK_EQ(left(v), 2);
}

TEST(the_spawner_table_and_the_map_keys) {
    CHECK(!strcmp(place::item_spawn_class(2), "weapon_first_aid_kit_spawn"));
    CHECK(!strcmp(place::item_spawn_class(9), ""));
    CHECK(!strcmp(place::item_spawn_class(18), "weapon_rifle_m60_spawn"));
    CHECK(!strcmp(place::item_spawn_class(99), ""));
    CHECK_EQ(place::pool_of("weapon_rifle_spawn"), place::kNoPool);
    place::Params p;
    p.set("painpilldensity", 2);
    CHECK(p.density[place::kPills] == 2.f);
}

TEST_MAIN()

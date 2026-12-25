// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.43: common infected population sets (source/game/population.*) on the game's own
// scripts/population.txt, read from the local install.
#include <cstdio>
#include <map>
#include <string>

#include "gamefs.h"
#include "population.h"
#include "test.h"

#ifndef L4D2_GAME_DIR
#error "L4D2_GAME_DIR must be defined"
#endif

namespace {
bool load(population::Table* t) {
    gamefs::GameFS fs;
    std::string err;
    if (!fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err)) return false;
    std::vector<uint8_t> b;
    return fs.read("scripts/population.txt", b) && t->load(reinterpret_cast<const char*>(b.data()), b.size());
}
}  // namespace

TEST(loads_the_game_population_sets) {
    population::Table t;
    CHECK(load(&t));
    std::printf("  %zu sets\n", t.count());
    CHECK(t.count() > 50);
    const int d = t.find("default");
    CHECK(d >= 0);
    CHECK_EQ(t.set(d).entries.size(), size_t(5));
    CHECK_NEAR(t.set(d).total, 100.f, 0.01f);
}

TEST(c1_streets_have_ceda_and_mobs_fall_back_to_the_base_set) {
    population::Table t;
    CHECK(load(&t));
    // [Data] c1streets: 5 of 100 are common_male_ceda; it has no _mob set.
    const int c = t.pick_set("", "c1streets", true);
    CHECK_EQ(t.set(c).name, std::string("c1streets"));
    std::map<std::string, int> n;
    for (int i = 0; i < 20000; ++i) ++n[t.pick_model(c, (i + 0.5f) / 20000.f, [](const std::string&) { return true; })];
    CHECK(n["common_male_ceda"] > 900 && n["common_male_ceda"] < 1100);
    // A place takes precedence over the region; an unknown name falls back to "default".
    CHECK_EQ(t.set(t.pick_set("defaultmilltown", "c1streets", true)).name, std::string("defaultmilltown_mob"));
    CHECK_EQ(t.set(t.pick_set("nowhere", "nothing", false)).name, std::string("default"));
    // Only usable models are picked.
    CHECK_EQ(t.pick_model(c, 0.99f, [](const std::string& m) { return m == "common_female_tshirt_skirt"; }),
             std::string("common_female_tshirt_skirt"));
}

TEST_MAIN()

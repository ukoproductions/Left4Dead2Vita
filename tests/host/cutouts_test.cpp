// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.50.2: wounds (source/game/cutouts.*) on the game's own scripts/damagecutout*.txt, read
// from the local install, and the [Bin] rules for adding them.
#include <cstdio>
#include <string>

#include "cutouts.h"
#include "gamefs.h"
#include "test.h"

#ifndef L4D2_GAME_DIR
#error "L4D2_GAME_DIR must be defined"
#endif

namespace {
bool load(int list, std::vector<cutout::Cutout>* out) {
    gamefs::GameFS fs;
    std::string err;
    if (!fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err)) return false;
    std::vector<uint8_t> b;
    return fs.read(cutout::list_file(list), b) && cutout::parse(reinterpret_cast<const char*>(b.data()), b.size(), out);
}
int find(const std::vector<cutout::Cutout>& s, const char* model) {
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i].model == model) return static_cast<int>(i);
    return -1;
}
}  // namespace

TEST(loads_every_cutout_list) {
    for (int l = 0; l < cutout::kListCount; ++l) {
        std::vector<cutout::Cutout> s;
        CHECK(load(l, &s));
        std::printf("  %s: %zu\n", cutout::list_file(l), s.size());
        CHECK(s.size() >= 9);
    }
}

TEST(reads_the_fields) {
    std::vector<cutout::Cutout> s;
    CHECK(load(cutout::kDefault, &s));
    const int brain = find(s, "common_infected_w_head_brain");
    CHECK(brain >= 0);
    const cutout::Cutout& c = s[static_cast<size_t>(brain)];
    CHECK(c.type & cutout::kGunshot);
    CHECK(c.type & cutout::kDismember);
    CHECK(c.fatal);
    CHECK(c.hitbox_count == 1 && c.hitboxes[0] == 15);
    CHECK(!c.gibs.empty());
    CHECK(c.ell_count == 1);
    CHECK(!c.exclusions.empty());
    // The ellipsoid holds its own centre and not a point past its radius.
    CHECK(cutout::inside(c.ell[0], c.ell[0].center));
    const float far[3] = {c.ell[0].center[0] + 100.f, c.ell[0].center[1], c.ell[0].center[2]};
    CHECK(!cutout::inside(c.ell[0], far));
}

TEST(two_wounds_at_most_and_no_repeats) {
    std::vector<cutout::Cutout> s;
    CHECK(load(cutout::kDefault, &s));
    const int arm = find(s, "common_infected_w_l_arm_upper"), leg = find(s, "common_infected_w_r_leg_upper"),
              groin = find(s, "common_infected_w_groin");
    CHECK(arm >= 0 && leg >= 0 && groin >= 0);
    cutout::Wounds w;
    CHECK(cutout::request(s, &w, arm));
    CHECK(!cutout::request(s, &w, arm));  // the same wound twice
    CHECK(cutout::request(s, &w, leg));
    CHECK(!cutout::request(s, &w, groin));  // both slots taken
    CHECK(w.w[0] == arm && w.w[1] == leg);
}

TEST(the_first_wounds_exclusions_block_the_second) {
    std::vector<cutout::Cutout> s;
    CHECK(load(cutout::kDefault, &s));
    const int brain = find(s, "common_infected_w_head_brain");
    const cutout::Cutout& c = s[static_cast<size_t>(brain)];
    CHECK(!c.exclusions.empty());
    cutout::Wounds w;
    CHECK(cutout::request(s, &w, brain));
    const int ex = c.exclusions[0];
    if (s[static_cast<size_t>(ex)].hitbox_count > 0 && s[static_cast<size_t>(ex)].ell_count < 2) CHECK(!cutout::request(s, &w, ex));
}

TEST(gunshot_wounds_need_a_fatal_hit_for_fatal_cutouts) {
    std::vector<cutout::Cutout> s;
    CHECK(load(cutout::kDefault, &s));
    uint32_t rng = 1;
    // Hitbox 15 (the brain) has only a fatal wound: a hit that does not kill leaves none.
    cutout::Wounds w;
    CHECK(cutout::gunshot(s, &w, 15, false, &rng) == -1);
    const int got = cutout::gunshot(s, &w, 15, true, &rng);
    CHECK(got == find(s, "common_infected_w_head_brain"));
    // An arm (hitbox 17, not fatal) can go on a hit that does not kill.
    cutout::Wounds w2;
    CHECK(cutout::gunshot(s, &w2, 17, false, &rng) >= 0);
}

TEST(lists_by_model) {
    CHECK(cutout::list_for_model("common_male_tshirt_cargos", false) == cutout::kDefault);
    CHECK(cutout::list_for_model("common_female_tanktop_jeans", false) == cutout::kFemale);
    CHECK(cutout::list_for_model("common_male01", true) == cutout::kL4D1);
    CHECK(cutout::list_for_model("common_female01", true) == cutout::kFemaleL4D1);
    CHECK(cutout::list_for_model("common_male_ceda", false) == cutout::kCeda);
    CHECK(cutout::list_for_model("common_male_riot", true) == cutout::kRiot);
    CHECK(cutout::list_for_model("common_male_jimmy", false) == cutout::kNone);
}

TEST_MAIN()

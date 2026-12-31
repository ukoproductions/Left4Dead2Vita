// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 the maps' ropes (source/game/rope.h) and the wind (source/game/wind.h).
#include "test.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <string>

#include "box_map.h"
#include "rope.h"

namespace {
rope::Def keys(std::map<std::string, std::string> m, uint32_t flags = 0) {
    return rope::def_of([&](const char* k) { return m.count(k) ? m[k] : std::string(); }, flags);
}
float lowest(const rope::Rope& r) {
    float z = 1e9f;
    for (int i = 0; i < r.def.nodes; ++i) z = std::fmin(z, r.seen[i][2]);
    return z;
}
}  // namespace

TEST(what_its_keys_say) {
    const rope::Def d = keys({{"Type", "0"}, {"RopeMaterial", "cable\\Metal.vmt"}, {"Slack", "25"}, {"Subdiv", "2"}, {"Dangling", "1"}});
    CHECK(d.nodes == 10 && d.material == "cable/metal" && d.slack == 25 && d.dangling && d.wind && !d.collide);
    CHECK_EQ(keys({}).nodes, 5);
    CHECK_EQ(keys({{"Type", "1"}}).nodes, 4);
    CHECK_EQ(keys({{"Type", "2"}}).nodes, 2);
    CHECK(keys({{"RopeShader", "1"}}).material == "cable/rope");
}

TEST(a_rope_hangs_between_its_ends) {
    rope::Ropes all;
    const float a[3] = {0, 0, 100}, b[3] = {400, 0, 100};
    const int tight = all.add(keys({{"Type", "0"}, {"Slack", "0"}}), 1, 2, a, b), slack = all.add(keys({{"Type", "0"}, {"Slack", "200"}}), 1, 2, a, b);
    CHECK_EQ(all[tight].length, 400);
    CHECK_EQ(all[tight].link(), 33.f);
    all.hang(tight, nullptr), all.hang(slack, nullptr);
    for (int i : {tight, slack}) {
        const rope::Rope& r = all[i];
        CHECK(std::fabs(r.seen[0][0]) < 0.01f && std::fabs(r.seen[9][0] - 400.f) < 0.01f);
        CHECK(std::fabs((lowest(r) - r.seen[4][2])) < 1.f && std::fabs(r.seen[4][2] - r.seen[5][2]) < 1.f);  // even on both sides
        CHECK(r.mn[2] <= lowest(r) && r.mx[0] >= 400.f);
    }
    std::printf("  lowest: tight %.1f, slack %.1f\n", lowest(all[tight]), lowest(all[slack]));
    CHECK(lowest(all[tight]) > 85.f && lowest(all[slack]) < 20.f && lowest(all[slack]) > -120.f);
}

TEST(it_rests_until_somebody_is_near_and_it_blows) {
    rope::Ropes all;
    const float a[3] = {0, 0, 100}, b[3] = {400, 0, 100};
    all.add(keys({{"Type", "0"}, {"Slack", "150"}}), 1, 2, a, b);
    all.add(keys({{"Type", "0"}, {"Slack", "150"}, {"NoWind", "1"}}), 1, 2, a, b);
    all.hang(0, nullptr), all.hang(1, nullptr);
    const float far[1][3] = {{0, 5000, 0}}, near[1][3] = {{0, 500, 0}};
    for (int i = 0; i < 60; ++i) all.update(1.f / 60, far, 1, nullptr, 0, nullptr);
    CHECK_EQ(all.moving(), 0);
    float side = 0;
    for (int i = 0; i < 60 * 20; ++i) {
        all.update(1.f / 60, near, 1, nullptr, 0, nullptr);
        CHECK_EQ(all.moving(), 1);
        side = std::fmax(side, std::fabs(all[0].seen[4][1]));
    }
    std::printf("  gusts move it %.2f units to the side\n", side);
    CHECK(side > 0.05f && side < 30.f);
    // a map with wind: pushed the way it blows
    wind::Wind w;
    w.entity = 7;
    wind::Keys k;
    k.min_wind = k.max_wind = 50, k.min_gust = k.max_gust = 50, k.min_gust_delay = 10, k.gust_for = 5, k.yaw = 90;
    w.init(k, 3);
    float mean = 0;
    for (int i = 0; i < 60 * 20; ++i) {
        w.step(1.f / 60);
        all.update(1.f / 60, near, 1, &w, 1, nullptr);
        if (i >= 600) mean += all[0].seen[4][1] / 600.f;
    }
    CHECK(std::fabs(std::sqrt(w.v[0] * w.v[0] + w.v[1] * w.v[1]) - 50.f) < 10.1f && w.v[1] > 0);
    std::printf("  a wind of 50 holds it %.1f units to the side\n", mean);
    CHECK(mean > 10.f && mean < 60.f);
    CHECK(wind::at(&w, 1, a) == &w);
}

TEST(broken_it_falls_and_with_collide_it_lies_on_the_ground) {
    BoxMap m;
    m.box(-2048, -2048, -16, 2048, 2048, 0);
    coll::World w;
    w.init(m.view());
    rope::Ropes all;
    const float a[3] = {0, 0, 100}, b[3] = {200, 0, 100};
    all.add(keys({{"Type", "0"}, {"Slack", "100"}, {"Collide", "1"}, {"NoWind", "1"}}), 1, 2, a, b);
    all.hang(0, &w);
    all.let_go(0, 0);
    int frames = 0;
    do all.update(1.f / 60, nullptr, 0, nullptr, 0, &w);
    while (all.moving() && ++frames < 60 * 20);
    std::printf("  at rest after %d frames, lowest %.2f, its free end at (%.1f %.1f %.1f)\n", frames, lowest(all[0]), all[0].seen[0][0], all[0].seen[0][1], all[0].seen[0][2]);
    CHECK(lowest(all[0]) > 1.5f && lowest(all[0]) < 6.f);
    CHECK(std::fabs(all[0].seen[9][2] - 100.f) < 0.01f);
}

TEST(an_end_that_moves_takes_it_along) {
    rope::Ropes all;
    const float a[3] = {0, 0, 100}, b[3] = {200, 0, 100}, c[3] = {200, 0, 300};
    all.add(keys({{"Type", "0"}, {"Slack", "100"}, {"NoWind", "1"}}, 1), 1, 2, a, b);
    all.hang(0, nullptr);
    all.end_at(0, 1, c);
    CHECK_EQ(all[0].length, 282 + 100);
    for (int i = 0; i < 120; ++i) all.update(1.f / 60, nullptr, 0, nullptr, 0, nullptr);
    CHECK(std::fabs(all[0].seen[9][2] - 300.f) < 0.01f);
    // one with nowhere to go to and no leave to dangle is none
    const int none = all.add(keys({}), 3, -1, a, nullptr), loose = all.add(keys({{"Dangling", "1"}, {"Slack", "150"}}), 3, -1, a, nullptr);
    CHECK(!all[none].lives && all[loose].lives);
    all.hang(loose, nullptr);
    std::printf("  hanging down from 100: %.1f\n", lowest(all[loose]));
    CHECK(lowest(all[loose]) < 55.f && lowest(all[loose]) > 30.f);
}

TEST(the_curve_that_is_drawn) {
    rope::Ropes all;
    const float a[3] = {0, 0, 100}, b[3] = {400, 0, 100};
    all.add(keys({{"Type", "0"}, {"Slack", "100"}}), 1, 2, a, b);
    all.hang(0, nullptr);
    rope::Point p[rope::kMaxPoints];
    const int n = rope::curve(all[0], 64, p);
    CHECK_EQ(n, 28);
    CHECK(std::fabs(p[0].p[0]) < 0.01f && std::fabs(p[27].p[0] - 400.f) < 0.01f);
    CHECK(std::fabs(p[3].p[2] - all[0].seen[1][2]) < 0.01f);  // through the nodes
    CHECK(std::fabs(p[27].v - 400.f / 19.f / 64.f * 27.f) < 0.01f);
    for (int i = 1; i < n; ++i) CHECK(p[i].along[0] > 0 && p[i].node > p[i - 1].node);
}

TEST(what_two_hundred_and_fifty_cost) {
    rope::Ropes all;
    for (int i = 0; i < 250; ++i) {
        const float a[3] = {0, i * 4.f, 100}, b[3] = {400, i * 4.f, 100};
        all.add(keys({{"Type", "0"}, {"Slack", "100"}}), 1, 2, a, b);
    }
    const float eye[1][3] = {{0, 500, 0}};
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 600; ++i) all.update(1.f / 60, eye, 1, nullptr, 0, nullptr);
    std::printf("  %.1f us a frame for %d\n", std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 600, all.moving());
}

TEST_MAIN()

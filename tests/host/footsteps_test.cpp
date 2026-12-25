// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Host tests: v0.65.0 footsteps (source/game/footsteps.h) over a small version 2 .vsurf.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../../source/game/footsteps.h"
#include "test.h"

namespace {
struct Built {
    std::vector<uint8_t> file;
    vsurffmt::View v;
};
// A table of surfaces (name, prefix of its sounds) and the planes' numbers.
Built build(const std::vector<std::pair<const char*, const char*>>& surfs, const std::vector<uint8_t>& planes) {
    std::vector<char> str(1, 0);
    auto put = [&](const std::string& s) {
        const uint32_t o = uint32_t(str.size());
        str.insert(str.end(), s.begin(), s.end());
        str.push_back(0);
        return o;
    };
    std::vector<vsurffmt::Surface> t(surfs.size() + 1);
    for (size_t i = 0; i < surfs.size(); ++i) {
        vsurffmt::Surface& s = t[i + 1];
        const std::string p = surfs[i].second;
        s.name = put(surfs[i].first);
        s.walk_left = put(p + ".WalkLeft");
        s.walk_right = put(p + ".WalkRight");
        s.run_left = put(p + ".RunLeft");
        s.run_right = put(p + ".RunRight");
        s.material = 'C';
    }
    while (str.size() % 4) str.push_back(0);
    vsurffmt::Header h{};
    std::memcpy(h.magic, vsurffmt::kMagic, 4);
    h.version = vsurffmt::kVersion;
    h.plane_count = uint32_t(planes.size());
    h.surface_count = uint32_t(t.size());
    Built b;
    auto add = [&](const void* p, size_t n) { b.file.insert(b.file.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n); };
    add(&h, sizeof h);
    add(t.data(), t.size() * sizeof t[0]);
    const uint32_t ss = uint32_t(str.size());
    add(&ss, 4);
    add(str.data(), str.size());
    add(planes.data(), planes.size());
    CHECK(vsurffmt::parse(b.file.data(), b.file.size(), &b.v));
    return b;
}
}  // namespace

TEST(a_surface_file_gives_each_planes_surface) {
    const Built b = build({{"concrete", "concrete"}, {"carpet", "dirt"}}, {1, 0, 2, 1});
    CHECK(b.v.plane_count == 4 && b.v.surface_count == 3);
    CHECK(b.v.surface(0) && std::strcmp(b.v.str(b.v.surface(0)->run_left), "concrete.RunLeft") == 0);
    CHECK(b.v.surface(1) == nullptr);  // unknown
    CHECK(b.v.surface(2) && std::strcmp(b.v.str(b.v.surface(2)->walk_right), "dirt.WalkRight") == 0);
    CHECK(b.v.surface(9) == nullptr && b.v.surface(-1) == nullptr);
    CHECK(b.v.material(0) == 'C' && b.v.material(1) == 0);
    // A version 1 file: the letters, no footsteps.
    std::vector<uint8_t> v1(16);
    std::memcpy(v1.data(), vsurffmt::kMagic, 4);
    const uint32_t ver = 1, n = 2, zero = 0;
    std::memcpy(v1.data() + 4, &ver, 4);
    std::memcpy(v1.data() + 8, &n, 4);
    std::memcpy(v1.data() + 12, &zero, 4);
    v1.push_back('M');
    v1.push_back(0);
    vsurffmt::View v;
    CHECK(vsurffmt::parse(v1.data(), v1.size(), &v));
    CHECK(v.material(0) == 'M' && v.surface(0) == nullptr);
    // A truncated file is refused.
    CHECK(!vsurffmt::parse(b.file.data(), b.file.size() - 1, &v));
}

TEST(steps_name_the_class_and_the_surfaces_sound) {
    const Built b = build({{"concrete", "concrete"}, {"water", "water"}, {"wade", "wade"}, {"ladder", "ladder"}}, {1});
    char out[2][128];
    steps::Step s;
    s.left = true;
    s.vel[0] = 220.f;
    const vsurffmt::Surface* g = steps::surface(b.v, s, 0);
    CHECK(steps::names(b.v, s, steps::class_name(special::Class::None, true), g, out));
    CHECK(std::strcmp(out[0], "Survivor.concrete.RunLeft") == 0 && std::strcmp(out[1], "concrete.RunLeft") == 0);
    s.left = false;
    s.vel[0] = 85.f;  // walking
    CHECK(steps::names(b.v, s, "Survivor", g, out) && std::strcmp(out[0], "Survivor.concrete.WalkRight") == 0);
    // The run sounds start at 110 units/s.
    s.vel[0] = 109.9f;
    CHECK(steps::names(b.v, s, "Survivor", g, out) && std::strcmp(out[0], "Survivor.concrete.WalkRight") == 0);
    s.vel[0] = 110.f;
    CHECK(steps::names(b.v, s, "Survivor", g, out) && std::strcmp(out[0], "Survivor.concrete.RunRight") == 0);
    // A landing counts the fall; ordinary steps do not.
    s.vel[0] = 0.f;
    s.vel[2] = -300.f;
    CHECK(steps::names(b.v, s, "Survivor", g, out) && std::strcmp(out[0], "Survivor.concrete.WalkRight") == 0);
    s.forced = true;
    CHECK(steps::names(b.v, s, "Survivor", g, out) && std::strcmp(out[0], "Survivor.concrete.RunRight") == 0);
    s.forced = false;
    s.vel[2] = 0.f;
    // Water: shallow "water", up to the waist "wade"; a ladder.
    s.water = 1;
    CHECK(std::strcmp(b.v.str(steps::surface(b.v, s, 0)->name), "water") == 0);
    s.water = 2;
    CHECK(std::strcmp(b.v.str(steps::surface(b.v, s, 0)->name), "wade") == 0);
    s.ladder = true;
    CHECK(std::strcmp(b.v.str(steps::surface(b.v, s, 0)->name), "ladder") == 0);
}

TEST(infected_steps_follow_their_class) {
    const Built b = build({{"dirt", "dirt"}}, {1});
    const vsurffmt::Surface* g = b.v.surface(0);
    char out[2][128];
    steps::Step s;
    s.nextbot = true;
    s.vel[0] = 5.f;  // a common slower than 10 units/s: no step
    CHECK(!steps::names(b.v, s, steps::class_name(special::Class::None, false), g, out));
    s.vel[0] = 200.f;
    CHECK(steps::names(b.v, s, "Infected", g, out) && std::strcmp(out[0], "Infected.dirt.RunRight") == 0);
    s.nextbot = false;
    s.left = true;
    CHECK(steps::names(b.v, s, steps::class_name(special::Class::Charger, false), g, out) && std::strcmp(out[0], "Charger.Default.RunLeft") == 0);
    CHECK(std::strcmp(steps::class_name(special::Class::Smoker, false), "Infected") == 0);
    CHECK(std::strcmp(steps::class_name(special::Class::Tank, false), "Tank") == 0);
    CHECK(steps::class_name(special::Class::Hunter, false)[0] == 0);
    // The Witch always runs.
    s.run_speed = 0.f;
    s.vel[0] = 1.f;
    CHECK(steps::names(b.v, s, "Witch", g, out) && std::strcmp(out[0], "Witch.dirt.RunLeft") == 0);
}

TEST(one_step_in_two_tenths_of_a_second) {
    steps::Timer t;
    CHECK(t.due(0.0, false));
    t.start(0.0);
    CHECK(!t.due(0.21, false) && t.due(0.21, true) && t.due(0.23, false));
}

TEST_MAIN()

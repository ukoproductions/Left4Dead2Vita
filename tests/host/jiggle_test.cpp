// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 bones that swing by themselves (source/anim/jiggle.h), with the game's own models where it is installed.
#include "test.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "chr_writer.h"
#include "gamefs.h"
#include "mdl.h"
#include "../../source/anim/jiggle.h"
#include "../../source/anim/pose.h"
#include "../../source/shared/vchr_reader.h"

namespace {
bool have_game() { return std::filesystem::exists(std::string(L4D2_GAME_DIR) + "/left4dead2/pak01_dir.vpk"); }
gamefs::GameFS& gfs() {
    static gamefs::GameFS f;
    static bool mounted = [] {
        std::string err;
        return f.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err);
    }();
    (void)mounted;
    return f;
}

// Forward along +x, up along +z, at x y z, turned about z.
void goal_at(float x, float y, float z, float yaw, float g[12]) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float m[12] = {-s, 0, c, x, c, 0, s, y, 0, 1, 0, z};
    std::memcpy(g, m, sizeof m);
}
float dist(const float* a, const float* b) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }
bool sound(const float m[12]) {  // a turn and a place, nothing else
    for (int k = 0; k < 12; ++k)
        if (!std::isfinite(m[k])) return false;
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b) {
            const float d = m[a] * m[b] + m[4 + a] * m[4 + b] + m[8 + a] * m[8 + b];
            if (std::fabs(d - (a == b ? 1.f : 0.f)) > 0.01f) return false;
        }
    return true;
}
vchrfmt::VchrJiggle tail() {
    vchrfmt::VchrJiggle j{};
    j.flags = vchrfmt::JIGGLE_FLEXIBLE | vchrfmt::JIGGLE_LENGTH | vchrfmt::JIGGLE_ANGLE;
    j.length = 10, j.tip_mass = 0;
    j.yaw_stiffness = j.pitch_stiffness = 100, j.yaw_damping = j.pitch_damping = 4;
    j.angle_limit = 0.6f;
    return j;
}
}  // namespace

TEST(a_swinging_bone_lags_behind_and_comes_to_rest) {
    const vchrfmt::VchrJiggle j = tail();
    jiggle::State s;
    float g[12], o[12];
    double t = 0;
    goal_at(0, 0, 0, 0, g);
    jiggle::step(j, s, t, g, o);
    for (int k = 0; k < 12; ++k) CHECK_NEAR(o[k], g[k], 1e-5);
    // The body steps aside: the tip stays behind, never farther than its limit, and then swings back.
    float most = 0;
    bool across = false;
    for (int k = 0; k < 240; ++k) {
        t += 1.0 / 60;
        goal_at(0, k < 30 ? 2.f * static_cast<float>(k) : 60.f, 0, 0, g);
        jiggle::step(j, s, t, g, o);
        CHECK(sound(o));
        CHECK(o[3] == g[3] && o[7] == g[7] && o[11] == g[11]);
        const float an = std::acos(std::min(1.f, o[2] * g[2] + o[6] * g[6] + o[10] * g[10]));
        most = std::max(most, an);
        across = across || (k > 30 && o[6] > 0.02f);
    }
    std::printf("  at most %.2f rad behind; it swings past: %d; at rest %.4f %.4f\n", most, across, o[6], o[10]);
    CHECK(most > 0.2f && most < 0.75f);
    CHECK(across);
    CHECK_NEAR(o[6], 0, 0.01);
}

TEST(its_weight_makes_it_hang_and_its_limits_hold_it) {
    vchrfmt::VchrJiggle j = tail();
    j.flags = vchrfmt::JIGGLE_RIGID | vchrfmt::JIGGLE_LENGTH | vchrfmt::JIGGLE_PITCH;
    j.tip_mass = 400;
    j.min_pitch = -0.5f, j.max_pitch = 0.2f, j.pitch_friction = 2;
    jiggle::State s;
    float g[12], o[12];
    goal_at(0, 0, 0, 0, g);
    for (int k = 0; k < 300; ++k) {
        jiggle::step(j, s, k / 60.0, g, o);
        CHECK(sound(o));
    }
    CHECK_NEAR(std::asin(o[10]), -0.5, 0.02);  // straight down is out of its reach
}

TEST(a_base_on_a_spring_stays_in_its_box) {
    vchrfmt::VchrJiggle j{};
    j.flags = vchrfmt::JIGGLE_BASE;
    j.length = 1;
    j.base_mass = 0, j.base_stiffness = 100, j.base_damping = 2;
    j.base_min_left = j.base_min_up = j.base_min_forward = -1.5f, j.base_max_left = j.base_max_up = j.base_max_forward = 1.5f;
    jiggle::State s;
    float g[12], o[12], most = 0;
    for (int k = 0; k < 300; ++k) {
        goal_at(0, 0, k < 60 ? 4.f * std::sin(static_cast<float>(k) * 0.4f) : 0, 0, g);
        jiggle::step(j, s, k / 60.0, g, o);
        const float d = std::fabs(o[11] - g[11]);
        CHECK(d <= 1.501f);
        most = std::max(most, d);
        for (int a = 0; a < 12; ++a)
            if (a != 3 && a != 7 && a != 11) CHECK(o[a] == g[a]);
    }
    CHECK(most > 0.5f);
    CHECK_NEAR(o[11], 0, 0.02);
}

TEST(after_a_pause_it_begins_anew) {
    const vchrfmt::VchrJiggle j = tail();
    jiggle::State s;
    float g[12], o[12];
    goal_at(0, 0, 0, 0, g);
    jiggle::step(j, s, 0, g, o);
    goal_at(5000, 300, -20, 1.f, g);
    jiggle::step(j, s, 3.0, g, o);  // (it wasn't drawn)
    for (int k = 0; k < 12; ++k) CHECK_NEAR(o[k], g[k], 1e-3);
    goal_at(5000, 300, -20, 4.1f, g);  // turned about within a frame: it is behind its base
    jiggle::step(j, s, 3.016, g, o);
    CHECK(o[2] * g[2] + o[6] * g[6] > 0.7f);
}

TEST(the_games_own_bones_swing_through_a_file) {
    if (!have_game()) return;
    struct Of { const char* model; uint32_t least; };
    for (const Of of : {Of{"models/infected/witch.mdl", 5}, Of{"models/infected/boomer.mdl", 1}, Of{"models/infected/hulk.mdl", 1}, Of{"models/survivors/survivor_teenangst.mdl", 1},
                        Of{"models/v_models/v_medkit.mdl", 1}, Of{"models/v_models/v_molotov.mdl", 1}, Of{"models/infected/hunter.mdl", 0}}) {
        mdl::Model m;
        std::string err;
        if (!mdl::load(gfs(), of.model, &m, &err)) {
            std::printf("  %s: %s\n", of.model, err.c_str());
            continue;
        }
        chrw::CharacterInput in;
        in.name = of.model, in.model = &m;
        in.materials = {{"a", "ta", 1, ""}};
        in.mesh_material.assign(m.meshes.size(), 0);
        std::vector<uint8_t> file;
        CHECK(chrw::build_vchr(in, file, &err));
        vchrfmt::VchrView v;
        const char* why = nullptr;
        CHECK(vchrfmt::parse_vchr(file.data(), file.size(), &v, &why));
        CHECK(of.least ? v.jiggle_count >= of.least : v.jiggle_count == 0);
        CHECK(v.jiggle_count <= static_cast<uint32_t>(jiggle::Body::kMax));
        if (std::getenv("JIGGLE"))
            for (uint32_t q = 0; q < v.jiggle_count; ++q) {
                const vchrfmt::VchrJiggle& j = v.jiggles[q];
                std::printf("    %-26s flags %02x length %.0f mass %.0f yaw %.0f %.0f pitch %.0f %.0f along %.0f %.0f angle %.2f | base %.0f %.0f %.0f, left %.1f..%.1f up %.1f..%.1f fwd %.1f..%.1f\n", v.str(v.bones[j.bone].name), j.flags, j.length, j.tip_mass,
                            j.yaw_stiffness, j.yaw_damping, j.pitch_stiffness, j.pitch_damping, j.along_stiffness, j.along_damping, j.angle_limit, j.base_mass, j.base_stiffness, j.base_damping, j.base_min_left, j.base_max_left,
                            j.base_min_up, j.base_max_up, j.base_min_forward, j.base_max_forward);
            }
        // It runs, turns and stops: no bone goes farther from where it is posed than its length allows.
        auto pose = std::make_unique<anim::Pose>();
        auto scratch = std::make_unique<anim::PoseScratch>(), still = std::make_unique<anim::PoseScratch>();
        anim::bind_pose(v, pose.get());
        jiggle::Body swing;
        std::vector<float> skin(anim::kMaxBones * 12), plain(anim::kMaxBones * 12);
        float most = 0, last = 0, lever = 0;
        for (uint32_t q = 0; q < v.jiggle_count; ++q) lever = std::max(lever, v.jiggles[q].length);
        bool whole = true;
        for (int k = 0; k < 600; ++k) {
            const float t = static_cast<float>(k) / 60.f, yaw = k < 300 ? 2.f * std::sin(t * 3.f) : 0.f, c = std::cos(yaw), s = std::sin(yaw), x = k < 300 ? 220.f * t : 1100.f;
            const float place[12] = {c, -s, 0, x, s, c, 0, 0, 0, 0, 1, 0};
            swing.now = t;
            anim::skin_matrices(v, *pose, place, skin.data(), scratch.get(), &swing);
            anim::skin_matrices(v, *pose, place, plain.data(), still.get());
            last = 0;
            for (uint32_t q = 0; q < v.jiggle_count; ++q) {
                const vchrfmt::VchrJiggle& j = v.jiggles[q];
                const float *now = scratch->world + j.bone * 12, *was = still->world + j.bone * 12;
                whole = whole && sound(now);
                float a[3], b[3];
                for (int r = 0; r < 3; ++r) a[r] = now[r * 4 + 3] + now[r * 4 + 2] * j.length, b[r] = was[r * 4 + 3] + was[r * 4 + 2] * j.length;
                last = std::max(last, dist(a, b));
            }
            most = std::max(most, last);
            for (uint32_t b = 0; b < v.header->bones.count && !v.jiggle_count; ++b) whole = whole && std::memcmp(&skin[b * 12], &plain[b * 12], 48) == 0;
        }
        std::printf("  %-42s %2u bones: up to %5.1f units off while it runs, %.2f at rest\n", of.model, v.jiggle_count, most, last);
        CHECK(whole);
        if (of.least) CHECK(most > 0.05f && most < 25.f + 2.f * lever);  // (what hangs on another one goes with that)
        // A file whose numbers are broken is not taken.
        if (v.jiggle_count) {
            std::vector<uint8_t> bad = file;
            const uint32_t at = v.header->jiggles;
            const uint32_t many = 100000;
            std::memcpy(&bad[at], &many, 4);
            vchrfmt::VchrView w;
            CHECK(!vchrfmt::parse_vchr(bad.data(), bad.size(), &w, &why));
            bad = file;
            const int32_t bone = -1;
            std::memcpy(&bad[at + 4], &bone, 4);
            CHECK(!vchrfmt::parse_vchr(bad.data(), bad.size(), &w, &why));
        }
    }
}

TEST_MAIN()

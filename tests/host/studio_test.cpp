// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Studio animation decoding (studio.h): value codecs, forward kinematics, and the real L4D2
// infected animation libraries (skipped when the game is not installed).
#include <cmath>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>

#include "mdl.h"
#include "studio.h"
#include "test.h"

namespace {

bool have_game() { return std::filesystem::exists(std::string(L4D2_GAME_DIR) + "/left4dead2/pak01_dir.vpk"); }

gamefs::GameFS& fs() {
    static gamefs::GameFS f;
    static bool mounted = [] {
        std::string err;
        return f.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err);
    }();
    (void)mounted;
    return f;
}

float qdot(const studio::Quat& a, const studio::Quat& b) {
    return std::fabs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]);
}
float qangle_deg(const studio::Quat& a, const studio::Quat& b) {
    return 2 * std::acos(std::min(1.0f, qdot(a, b))) * 57.29578f;
}

// Test encoder for Quaternion48S, written from the format description (independent of the
// decoder): drop the largest component, store the next three cyclically.
void encode48s(studio::Quat q, uint8_t out[6]) {
    int L = 0;
    for (int i = 1; i < 4; ++i)
        if (std::fabs(q[i]) > std::fabs(q[L])) L = i;
    const int offset = (L + 1) & 3;
    uint16_t w[3];
    for (int i = 0; i < 3; ++i) {
        const int v = static_cast<int>(std::lround(q[(offset + i) & 3] * 23168.0f)) + 16384;
        w[i] = static_cast<uint16_t>(v & 0x7fff);
    }
    w[0] |= static_cast<uint16_t>((offset >> 1) << 15);
    w[1] |= static_cast<uint16_t>((offset & 1) << 15);
    w[2] |= static_cast<uint16_t>((q[L] < 0 ? 1 : 0) << 15);
    std::memcpy(out, w, 6);
}

// Libraries are decoded once and shared between tests.
const studio::Library* lib(const std::string& path) {
    static std::map<std::string, studio::Library> cache;
    auto it = cache.find(path);
    if (it != cache.end()) return &it->second;
    studio::Library L;
    std::string err;
    if (!studio::load(fs(), path, &L, &err)) {
        std::printf("    load %s failed: %s\n", path.c_str(), err.c_str());
        return nullptr;
    }
    return &(cache[path] = std::move(L));
}

}  // namespace

TEST(half_floats_decode) {
    CHECK_NEAR(studio::half_to_float(0x3c00), 1.0f, 0);
    CHECK_NEAR(studio::half_to_float(0xc000), -2.0f, 0);
    CHECK_NEAR(studio::half_to_float(0x0000), 0.0f, 0);
    CHECK_NEAR(studio::half_to_float(0x5640), 100.0f, 0);
    CHECK_NEAR(studio::half_to_float(0x0001), 5.9604645e-8f, 1e-12);  // subnormal
}

TEST(quaternion48_decodes_identity_and_sign) {
    uint8_t b[6];
    const uint16_t id[3] = {32768, 32768, 16384};
    std::memcpy(b, id, 6);
    studio::Quat q = studio::quat48(b);
    CHECK_NEAR(q[3], 1.0f, 1e-6);
    const uint16_t neg[3] = {32768, 32768, 16384 | 0x8000};
    std::memcpy(b, neg, 6);
    q = studio::quat48(b);
    CHECK_NEAR(q[3], -1.0f, 1e-6);
}

TEST(quaternion48s_round_trips_every_offset) {
    // One quaternion per possible largest component, both signs.
    const studio::Quat cases[] = {{0.9f, 0.1f, -0.3f, 0.2f}, {0.1f, -0.8f, 0.4f, 0.3f}, {0.2f, 0.3f, 0.85f, -0.1f},
                                  {0.1f, 0.2f, 0.3f, -0.9f}, {0.5f, 0.5f, 0.5f, 0.5f}, {-0.6f, 0.2f, 0.1f, 0.7f}};
    for (studio::Quat q : cases) {
        const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        for (float& c : q) c /= n;
        uint8_t b[6];
        encode48s(q, b);
        const studio::Quat d = studio::quat48s(b);
        for (int i = 0; i < 4; ++i) CHECK_NEAR(d[i], q[i], 1e-4);
    }
}

TEST(angle_quaternion_follows_source_convention) {
    // RadianEuler(x = roll, y = pitch, z = yaw): yaw 90 degrees is a rotation about +Z.
    const studio::Quat q = studio::angle_quat({0, 0, M_PI / 2});
    CHECK_NEAR(q[2], std::sqrt(0.5f), 1e-6);
    CHECK_NEAR(q[3], std::sqrt(0.5f), 1e-6);
    const studio::Mat34 m = studio::quat_matrix(q, {1, 2, 3});
    const mdl::Vec3 p = studio::transform(m, {1, 0, 0});  // +X turns to +Y, then translates
    CHECK_NEAR(p.x, 1.0, 1e-5);
    CHECK_NEAR(p.y, 3.0, 1e-5);
    CHECK_NEAR(p.z, 3.0, 1e-5);
}

TEST(rejects_garbage) {
    studio::Library L;
    std::string err;
    std::vector<uint8_t> junk(1024, 0x41), none;
    CHECK(!studio::parse(junk, none, &L, &err));
    CHECK(!err.empty());
}

TEST(common_infected_bind_pose_matches_inverse_bind) {
    if (!have_game()) return;
    // The body's skeleton: forward kinematics of the bind pose times poseToBone is identity,
    // so skinning with an unanimated pose reproduces the static mesh exactly.
    std::vector<uint8_t> bytes;
    CHECK(fs().read("models/infected/common_male_tshirt_cargos.mdl", bytes));
    std::vector<mdl::Bone> bones;
    std::string err;
    CHECK(mdl::parse_bones(bytes, &bones, &err));
    CHECK_EQ(bones.size(), size_t(33));
    std::vector<studio::Quat> rot;
    std::vector<mdl::Vec3> pos;
    for (const mdl::Bone& b : bones) {
        rot.push_back({b.quat[0], b.quat[1], b.quat[2], b.quat[3]});
        pos.push_back(b.pos);
    }
    std::vector<studio::Mat34> model;
    studio::pose_to_model(bones, rot.data(), pos.data(), &model);
    float worst = 0;
    for (size_t b = 0; b < bones.size(); ++b) {
        const studio::Mat34 s = studio::skin_matrix(model[b], bones[b]);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 4; ++j) worst = std::max(worst, std::fabs(s.m[i][j] - (i == j ? 1.0f : 0.0f)));
    }
    std::printf("    bind * poseToBone worst deviation from identity: %g\n", worst);
    CHECK(worst < 1e-3f);
}

TEST(anim_common_decodes_completely) {
    if (!have_game()) return;
    const studio::Library* L = lib("models/infected/anim_common.mdl");
    CHECK(L != nullptr);
    if (!L) return;
    CHECK_EQ(L->bones.size(), size_t(29));
    CHECK_EQ(L->anims.size(), size_t(648));
    CHECK_EQ(L->sequences.size(), size_t(407));
    CHECK_EQ(L->pose_params.size(), size_t(5));
    size_t events = 0;
    for (const studio::Sequence& s : L->sequences) events += s.events.size();
    CHECK_EQ(events, size_t(1182));
    // Every decoded rotation is a finite unit quaternion.
    size_t bad = 0;
    for (const studio::Animation& a : L->anims)
        for (const studio::Quat& q : a.rot) {
            const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            if (!std::isfinite(n) || std::fabs(n - 1) > 1e-3f) ++bad;
        }
    CHECK_EQ(bad, size_t(0));
}

TEST(common_body_skeleton_contains_every_animated_bone) {
    if (!have_game()) return;
    // Include models are bound by bone name (the engine's virtual model does the same).
    const studio::Library* A = lib("models/infected/anim_common.mdl");
    std::vector<uint8_t> bytes;
    CHECK(fs().read("models/infected/common_male_tshirt_cargos.mdl", bytes));
    std::vector<mdl::Bone> body;
    std::string err;
    CHECK(mdl::parse_bones(bytes, &body, &err));
    if (!A) return;
    size_t missing = 0;
    for (const mdl::Bone& b : A->bones) {
        bool found = false;
        for (const mdl::Bone& c : body) found = found || c.name == b.name;
        missing += !found;
    }
    CHECK_EQ(missing, size_t(0));
}

TEST(looping_sequences_close_and_bone_lengths_hold) {
    if (!have_game()) return;
    for (const char* path : {"models/infected/anim_common.mdl", "models/infected/anim_hulk.mdl",
                             "models/infected/anim_witch.mdl", "models/infected/anim_hunter.mdl",
                             "models/infected/anim_spitter.mdl", "models/infected/anim_common_female.mdl"}) {
        const studio::Library* L = lib(path);
        CHECK(L != nullptr);
        if (!L) continue;
        const size_t nb = L->bones.size();
        // Looping sequences: studiomdl makes the last frame equal the first.
        size_t loops = 0, open = 0;
        float worst_gap = 0;
        for (const studio::Sequence& s : L->sequences) {
            if (!s.looping()) continue;
            for (int ai : s.anims) {
                const studio::Animation& a = L->anims[static_cast<size_t>(ai)];
                if (a.frames < 2) continue;
                ++loops;
                float worst = 0;
                for (size_t b = 0; b < nb; ++b)
                    worst = std::max(worst, qangle_deg(a.rot[b], a.rot[(static_cast<size_t>(a.frames) - 1) * nb + b]));
                worst_gap = std::max(worst_gap, worst);
                open += worst > 1.0f;
            }
        }
        // Bone lengths: within one animation, every non-root bone keeps a constant translation
        // length across its frames (to 1% or 0.25 inch; anim_hulk a_RunN_3 bobs Spine0 by
        // 0.22 inch, a decode error would be far larger). Animations may use slightly different
        // lengths than the body's bind skeleton (e.g. anim_common's @Idle_Neutral_* set), so
        // the bind length is not the reference. Ragdoll-baked death animations (names containing
        // "death") do stretch in the shipped data and are excluded, as are the hulk's thrown
        // debris bone and the spitter's neck_expand bones.
        size_t frames = 0, stretched = 0;
        for (const studio::Animation& a : L->anims) {
            std::string lower = a.name;
            for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (a.delta() || lower.find("death") != std::string::npos) continue;
            frames += static_cast<size_t>(a.frames);
            for (size_t b = 1; b < nb; ++b) {
                const std::string& bn = L->bones[b].name;
                if (bn.find("debris") != std::string::npos || bn.find("neck_expand") != std::string::npos) continue;
                double lo = 1e30, hi = 0;
                for (int f = 0; f < a.frames; ++f) {
                    const mdl::Vec3& p = a.pos[static_cast<size_t>(f) * nb + b];
                    const double l = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
                    lo = std::min(lo, l);
                    hi = std::max(hi, l);
                }
                if (hi - lo > std::max(0.25, 0.01 * hi)) ++stretched;
            }
        }
        std::printf("    %s: %zu looping animations, %zu not closed; %zu frames, %zu stretched bones\n", path, loops, open,
                    frames, stretched);
        // Loops close to 1 degree, except anim_witch's 175-frame a_WalkZero (2.7 degrees on the
        // upper arm in the shipped data).
        CHECK(worst_gap < 3.0f);
        CHECK(open <= 2);
        CHECK_EQ(stretched, size_t(0));
    }
}

TEST_MAIN()

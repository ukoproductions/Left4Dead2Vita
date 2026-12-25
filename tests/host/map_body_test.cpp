// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the maps' dead bodies (source/game/map_body.h): their starting pose, and the real ones of a
// converted map dropped onto it with the game's own models.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "animator.h"
#include "bodies.h"
#include "chr_writer.h"
#include "gamefs.h"
#include "map_body.h"
#include "mdl.h"
#include "phy.h"
#include "ragdoll.h"
#include "studio.h"
#include "test.h"
#include "vchr_reader.h"
#include "vrag_format.h"

namespace {

bool have_game() { return std::filesystem::exists(std::string(L4D2_GAME_DIR) + "/left4dead2/pak01_dir.vpk"); }

struct Body {
    std::vector<uint8_t> vb;
    std::vector<std::vector<uint8_t>> ab;
    std::vector<vchrfmt::VanmView> libs;
    vchrfmt::VchrView view;
    anim::Rig rig;
    float ref[ragdoll::kMaxBodies][4];
    bool ok = false;
};

// A model as chrconv makes it (its own sequences first, then its includes').
Body& load(const std::string& model) {
    static gamefs::GameFS fs;
    static bool mounted = [] {
        std::string err;
        return fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err);
    }();
    (void)mounted;
    static std::map<std::string, Body> all;
    Body& b = all[model];
    if (!b.vb.empty()) return b;
    mdl::Model m;
    studio::Library meta;
    std::string err;
    std::vector<int> every(8, -1);
    if (!mdl::load(fs, model, &m, &err, 0, &every) || !studio::load(fs, model, &meta, &err, false)) {
        std::printf("  %s: %s\n", model.c_str(), err.c_str());
        return b;
    }
    chrw::CharacterInput in;
    in.name = "body";
    in.model = &m;
    in.materials = {{"a", "ta", 0, ""}};
    in.mesh_material.assign(m.meshes.size(), 0);
    std::vector<std::string> from = {model};
    from.insert(from.end(), meta.includes.begin(), meta.includes.end());
    for (const std::string& pp : from) {
        phy::Collision pc;
        if (!phy::load(fs, pp, &pc, &err)) continue;
        chrw::PhyInput pin;
        pin.text = pc.text;
        pin.solid_points.resize(static_cast<size_t>(pc.solid_count));
        for (const phy::Hull& hl : pc.hulls)
            for (const phy::Vec3& q : hl.points) pin.solid_points[static_cast<size_t>(hl.solid)].push_back({q.x, q.y, q.z});
        if (!chrw::build_ragdoll(pin, m, in.ragdoll, &err)) std::printf("  ragdoll of %s: %s\n", pp.c_str(), err.c_str());
        break;
    }
    if (!chrw::build_vchr(in, b.vb, &err)) return b;
    const char* perr = nullptr;
    if (!vchrfmt::parse_vchr(b.vb.data(), b.vb.size(), &b.view, &perr)) return b;
    std::vector<std::string> lib = meta.includes;
    if (!meta.sequences.empty()) lib.insert(lib.begin(), model);
    b.ab.resize(lib.size());
    b.libs.resize(lib.size());
    std::vector<const vchrfmt::VanmView*> ptr;
    for (size_t i = 0; i < lib.size(); ++i) {
        studio::Library L;
        if (!studio::load(fs, lib[i], &L, &err) || !chrw::build_vanm(L, b.ab[i], &err) || !vchrfmt::parse_vanm(b.ab[i].data(), b.ab[i].size(), &b.libs[i], &perr)) return b;
        ptr.push_back(&b.libs[i]);
    }
    b.ok = b.rig.init(b.view, ptr.data(), static_cast<int>(ptr.size())) && ragdoll::bind_reference(b.view, b.ref);
    return b;
}

// The body of one entity as it starts.
void start_pose(const Body& b, const float org[3], const float ang[3], const char* limbs, float* world) {
    static anim::Pose pose;
    static anim::PoseScratch scratch;
    static float skin[anim::kMaxBones * 12];
    anim::Animator a;
    a.reset(&b.rig);
    a.play(anim::SeqRef{0, 0});
    a.pose(&pose);
    float place[12];
    mapbody::angle_matrix(ang, org, place);
    anim::skin_matrices(b.view, pose, place, skin, &scratch);
    std::memcpy(world, scratch.world, b.view.header->bones.count * 12 * sizeof(float));
    mapbody::Limbs l;
    if (mapbody::parse_limbs(limbs, &l)) mapbody::pose_limbs(b.view, l, org, world);
}

}  // namespace

TEST(angle_override_reads_as_the_engine_reads_it) {
    mapbody::Limbs l;
    CHECK_EQ(mapbody::parse_limbs("", &l), 0);
    CHECK_EQ(mapbody::parse_limbs("0,71.00 178.73 162.60,1,-10.54 118.56 -151.19", &l), 2);
    CHECK_EQ(l.limb[1], 1);
    CHECK_EQ(l.ang[0][1], 178.73f);
    CHECK_EQ(l.ang[1][2], -151.19f);
    CHECK_EQ(mapbody::parse_limbs("1, 22.5 123.0 0.0, 2, 0 0 0, 3, 0 0 180.0", &l), 3);  // the SDK's own example
    CHECK_EQ(l.limb[2], 3);
    CHECK_EQ(l.ang[2][2], 180.f);
}

TEST(limbs_take_their_angles_and_hang_together) {
    if (!have_game()) return;
    Body& b = load("models/deadbodies/dead_police_male01.mdl");
    CHECK(b.ok);
    if (!b.ok) return;
    static float world[anim::kMaxBones * 12];
    const float org[3] = {100, 200, 300}, ang[3] = {0, 90, 0};
    const char* text = "0,71.00 178.73 162.60,1,-10.54 118.56 -151.19,2,4.54 106.41 -128.09,3,21.82 -150.99 -139.86";
    start_pose(b, org, ang, text, world);
    mapbody::Limbs l;
    mapbody::parse_limbs(text, &l);
    std::printf("  %u limbs\n", b.view.header->ragdoll.count);
    for (int k = 0; k < l.count; ++k) {
        const vchrfmt::VchrRagdollBody& rb = b.view.ragdoll[l.limb[k]];
        const float* m = world + rb.bone * 12;
        float want[12];
        const float at[3] = {m[3], m[7], m[11]};
        mapbody::angle_matrix(l.ang[k], at, want);
        for (int i = 0; i < 12; ++i) CHECK_NEAR(m[i], want[i], 1e-4f);
        if (rb.parent < 0) {
            for (int a = 0; a < 3; ++a) CHECK_NEAR(at[a], org[a], 1e-4f);  // the root is where the entity is
            continue;
        }
        // As far from its parent as in the bind pose.
        const int pb = b.view.ragdoll[rb.parent].bone;
        float ci[12], pi[12];
        mapbody::detail::inverse(b.view.bones[rb.bone].pose_to_bone, ci);
        mapbody::detail::inverse(b.view.bones[pb].pose_to_bone, pi);
        const float bind = hypotf(hypotf(ci[3] - pi[3], ci[7] - pi[7]), ci[11] - pi[11]);
        const float* q = world + pb * 12;
        CHECK_NEAR(hypotf(hypotf(m[3] - q[3], m[7] - q[7]), m[11] - q[11]), bind, 1e-3f);
    }
}

TEST(body_numbers_pick_the_parts) {
    if (!have_game()) return;
    Body& b = load("models/infected/common_military_male01.mdl");
    CHECK(b.ok);
    if (!b.ok) return;
    std::printf("  body 0..5: %x %x %x %x %x %x\n", mapbody::groups(b.view, 0), mapbody::groups(b.view, 1), mapbody::groups(b.view, 2), mapbody::groups(b.view, 3),
                mapbody::groups(b.view, 4), mapbody::groups(b.view, 5));
    CHECK_EQ(mapbody::groups(b.view, 0), 0u);
}

// The bodies of real maps, dropped onto the converted map: each comes to rest where the mapper put it, on
// something. c7m2's lie on a conveyor belt over a steep heap of gravel; where those four end is anybody's guess.
TEST(the_maps_bodies_come_to_rest) {
    if (!have_game()) return;
    gamefs::GameFS fs;
    std::string merr;
    CHECK(fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &merr));
    const struct { const char* map; int bodies; float most_down, most_along; } kMaps[] = {{"c8m2_subway", 13, 90.f, 80.f}, {"c9m1_alleys", 10, 20.f, 8.f}, {"c7m2_barge", 4, 1e9f, 1e9f}};
    for (const auto& k : kMaps) {
        const std::string path = std::string(L4D2VITA_ROOT) + "/build/conv_066/maps/" + k.map + ".vmap";
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) {
            std::printf("  SKIP: no build/conv_066/maps/%s.vmap\n", k.map);
            continue;
        }
        std::fseek(f, 0, SEEK_END);
        const size_t n = static_cast<size_t>(std::ftell(f));
        std::fseek(f, 0, SEEK_SET);
        std::vector<uint32_t> buf((n + 3) / 4);
        const bool read = std::fread(buf.data(), 1, n, f) == n;
        std::fclose(f);
        CHECK(read);
        std::vector<uint8_t> out;
        bodies::Stats st;
        CHECK(bodies::build(fs, buf.data(), n, out, &st));
        for (const std::string& w : st.warnings) std::printf("  %s\n", w.c_str());
        CHECK_EQ(static_cast<int>(st.laid.size()), k.bodies);
        CHECK(st.warnings.empty());
        for (const bodies::Laid& l : st.laid) {
            std::printf("  %-12s %-52s %s still after %4.1f s, %5.1f along, %6.1f down, %2d limbs on something\n", k.map, l.model.c_str(), l.own_angles ? "angles" : "      ", l.seconds, l.along, l.down,
                        l.limbs_down);
            CHECK(l.asleep);
            CHECK(l.ground);
            CHECK(l.down < k.most_down);
            CHECK(l.along < k.most_along);
        }
        // The file reads back, and nothing cut short or changed in it does.
        std::vector<uint32_t> al((out.size() + 3) / 4);
        std::memcpy(al.data(), out.data(), out.size());
        vragfmt::View v;
        CHECK(vragfmt::parse(al.data(), out.size(), &v));
        CHECK_EQ(static_cast<int>(v.header->body_count), k.bodies);
        for (uint32_t i = 0; i < v.header->body_count; ++i)
            for (int a = 0; a < 3; ++a) CHECK(v.bodies[i].maxs[a] - v.bodies[i].mins[a] > 4.f && v.bodies[i].maxs[a] - v.bodies[i].mins[a] < 100.f);
        for (size_t cut = 0; cut < out.size(); cut += 97) CHECK(!vragfmt::parse(al.data(), cut, &v));
        reinterpret_cast<vragfmt::Body*>(al.data() + 4)->bone_count = 200000;
        CHECK(!vragfmt::parse(al.data(), out.size(), &v));
    }
}

TEST_MAIN()

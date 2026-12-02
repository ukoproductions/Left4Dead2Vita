// Character conversion (task 14): Infected palette bake, DXT1 encoder, and .vchr / .vanm
// round trips through the shared readers (real game data; skipped without the install).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>

#include "chr_writer.h"
#include "infected_material.h"
#include "mdl.h"
#include "studio.h"
#include "test.h"
#include "vanm_sample.h"
#include "vchr_reader.h"
#include "vtf.h"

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

}  // namespace

TEST(infected_bake_follows_skin_mask_and_luminance) {
    // Palette 4x4: rows 0-1 skin ramps, rows 2-3 clothing ramps; texel colour = row index.
    infmat::Palette pal;
    pal.img.w = 4;
    pal.img.h = 4;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            const uint8_t px[4] = {uint8_t(y * 60), uint8_t(x * 80), 7, 255};
            pal.img.rgba.insert(pal.img.rgba.end(), px, px + 4);
        }
    infmat::Image base;
    base.w = 3;
    base.h = 1;
    base.rgba = {0, 0, 255, 255,   // skin, brightest
                 0, 0, 0, 0,       // clothes, darkest
                 0, 0, 128, 255};  // half/half
    const infmat::Image out = infmat::bake(base, pal, 1, 0);  // skin row 1, cloth row 2
    CHECK_EQ(int(out.rgba[0]), 60);    // skin row
    CHECK_EQ(int(out.rgba[1]), 240);   // x = 3
    CHECK_EQ(int(out.rgba[4]), 120);   // cloth row (2)
    CHECK_EQ(int(out.rgba[5]), 0);     // x = 0
    CHECK(out.rgba[8] > 60 && out.rgba[8] < 120);
    CHECK_EQ(int(out.rgba[11]), 255);
}

TEST(dxt1_encoder_round_trips_through_the_decoder) {
    uint8_t block[64], enc[8], dec[64];
    // Solid colour: exact up to RGB565 quantisation.
    for (int i = 0; i < 16; ++i) {
        block[i * 4 + 0] = 200;
        block[i * 4 + 1] = 100;
        block[i * 4 + 2] = 50;
        block[i * 4 + 3] = 255;
    }
    chrw::encode_dxt1_block(block, enc);
    vtf::decode_dxt1_block(enc, dec, false);
    for (int i = 0; i < 16; ++i)
        for (int c = 0; c < 3; ++c) CHECK(std::abs(dec[i * 4 + c] - block[i * 4 + c]) <= 4);
    // Two-colour gradient: every texel within one palette step.
    for (int i = 0; i < 16; ++i)
        for (int c = 0; c < 3; ++c) block[i * 4 + c] = uint8_t(i < 8 ? 20 : 220);
    chrw::encode_dxt1_block(block, enc);
    vtf::decode_dxt1_block(enc, dec, false);
    int worst = 0;
    for (int i = 0; i < 16; ++i)
        for (int c = 0; c < 3; ++c) worst = std::max(worst, std::abs(dec[i * 4 + c] - block[i * 4 + c]));
    CHECK(worst <= 20);
}

TEST(quaternion48s_encoder_matches_shared_decoder) {
    std::mt19937 rng(7);
    std::normal_distribution<float> n(0, 1);
    float worst = 0;
    for (int i = 0; i < 2000; ++i) {
        studio::Quat q{n(rng), n(rng), n(rng), n(rng)};
        const float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        for (float& c : q) c /= l;
        uint8_t b[6];
        studio::encode_quat48s(q, b);
        float d[4];
        vchrfmt::decode_q48s(b, d);
        for (int k = 0; k < 4; ++k) worst = std::max(worst, std::fabs(d[k] - q[k]));
        const studio::Quat s = studio::quat48s(b);
        for (int k = 0; k < 4; ++k) CHECK_NEAR(s[k], d[k], 1e-6);
    }
    std::printf("    worst component error %g\n", worst);
    CHECK(worst < 1e-4f);
}

TEST(vanm_round_trip_reproduces_decoded_animation) {
    if (!have_game()) return;
    for (const char* path : {"models/infected/anim_common.mdl", "models/infected/anim_hulk.mdl"}) {
        studio::Library L;
        std::string err;
        CHECK(studio::load(gfs(), path, &L, &err));
        std::vector<uint8_t> bytes;
        chrw::VanmStats st;
        CHECK(chrw::build_vanm(L, bytes, &err, &st));
        vchrfmt::VanmView v;
        const char* perr = nullptr;
        const bool ok = vchrfmt::parse_vanm(bytes.data(), bytes.size(), &v, &perr);
        if (!ok) std::printf("    parse: %s\n", perr);
        CHECK(ok);
        if (!ok) continue;
        CHECK_EQ(size_t(v.header->anims.count), L.anims.size());
        CHECK_EQ(size_t(v.header->sequences.count), L.sequences.size());
        CHECK_EQ(size_t(v.header->events.count), st.events);
        // Every frame of every animation: rotations within Quaternion48S precision,
        // translations exact (floats).
        const size_t nb = L.bones.size();
        std::vector<float> rot(nb * 4), pos(nb * 3);
        float worst_rot = 0;
        double worst_pos = 0;
        for (size_t a = 0; a < L.anims.size(); ++a) {
            const studio::Animation& A = L.anims[a];
            for (int f = 0; f < A.frames; ++f) {
                vchrfmt::sample_frame(v, v.anims[a], uint32_t(f), rot.data(), pos.data());
                for (size_t b = 0; b < nb; ++b) {
                    const studio::Quat& q = A.rot[size_t(f) * nb + b];
                    const float d = std::fabs(q[0] * rot[b * 4] + q[1] * rot[b * 4 + 1] + q[2] * rot[b * 4 + 2] + q[3] * rot[b * 4 + 3]);
                    worst_rot = std::max(worst_rot, 1 - d);
                    const mdl::Vec3& p = A.pos[size_t(f) * nb + b];
                    worst_pos = std::max({worst_pos, std::fabs(p.x - double(pos[b * 3])), std::fabs(p.y - double(pos[b * 3 + 1])), std::fabs(p.z - double(pos[b * 3 + 2]))});
                }
            }
        }
        std::printf("    %s: %.1f MB, worst 1-|dot| %g, worst position error %g\n", path, bytes.size() / 1048576.0, worst_rot, worst_pos);
        CHECK(worst_rot < 1e-7f * 100);  // < 1e-5: well under 0.5 degree
        CHECK(worst_pos < 1e-3);
    }
}

TEST(vchr_round_trip_keeps_mesh_skeleton_and_weights) {
    if (!have_game()) return;
    mdl::Model m;
    std::string err;
    CHECK(mdl::load(gfs(), "models/infected/common_male_tshirt_cargos.mdl", &m, &err));
    chrw::CharacterInput in;
    in.name = "models/infected/common_male_tshirt_cargos.mdl";
    in.model = &m;
    in.materials = {{"a", "ta", 1}, {"b", "tb", 1}};
    for (size_t i = 0; i < m.meshes.size(); ++i) in.mesh_material.push_back(int(i % 2));
    in.anim_libs = {"anim_common"};
    in.variant_count = 4;
    std::vector<uint8_t> bytes;
    CHECK(chrw::build_vchr(in, bytes, &err));
    vchrfmt::VchrView v;
    const char* perr = nullptr;
    CHECK(vchrfmt::parse_vchr(bytes.data(), bytes.size(), &v, &perr));
    if (!v.header) return;
    CHECK_EQ(size_t(v.header->bones.count), m.bones.size());
    CHECK_EQ(size_t(v.header->vertices.count), m.verts.size());
    CHECK_EQ(size_t(v.header->indices.count / 3), m.triangle_count());
    CHECK_EQ(std::string(v.str(v.anim_libs[0])), std::string("anim_common"));
    size_t bad_sum = 0;
    for (uint32_t i = 0; i < v.header->vertices.count; ++i) {
        const vchrfmt::VchrVertex& x = v.vertices[i];
        bad_sum += (x.weight[0] + x.weight[1] + x.weight[2]) != 255;
        CHECK_NEAR(x.pos[0], m.verts[i].pos.x, 1e-4);
    }
    CHECK_EQ(bad_sum, size_t(0));
    // Bones keep names and parents.
    for (uint32_t b = 0; b < v.header->bones.count; ++b) {
        CHECK_EQ(std::string(v.str(v.bones[b].name)), m.bones[b].name);
        CHECK_EQ(v.bones[b].parent, m.bones[b].parent);
    }
}

TEST_MAIN()

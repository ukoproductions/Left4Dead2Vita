// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Character conversion (task 14): Infected palette bake, DXT1 encoder, and .vchr / .vanm
// round trips through the shared readers (real game data; skipped without the install).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>

#include "chr_writer.h"
#include "pose.h"
#include "infected_material.h"
#include "mdl.h"
#include "studio.h"
#include "test.h"
#include "vanm_sample.h"
#include "vchr_reader.h"
#include "vertex_cache.h"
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

// v0.55: a library loaded without its animation data, each animation read when first sampled,
// samples exactly like the whole file: same bytes, same poses, same sequence data.
namespace {
struct SplitSource {
    const std::vector<uint8_t>* file;
    const vchrfmt::VanmView* view;
    std::vector<std::vector<uint8_t>> got;
    std::vector<const uint8_t*> table;
    int fetches = 0;
};
const uint8_t* split_fetch(void* ctx, uint32_t k) {
    SplitSource& src = *static_cast<SplitSource*>(ctx);
    const vchrfmt::VanmView& v = *src.view;
    const vchrfmt::VanmAnim& a = v.anims[k];
    const size_t at = size_t(v.header->blob.offset) + a.channel_flags;
    const size_t n = size_t(a.frame_data) + size_t(a.frames) * a.frame_stride - a.channel_flags;
    src.got[k].assign(src.file->begin() + long(at), src.file->begin() + long(at + n));
    ++src.fetches;
    src.table[k] = src.got[k].data();
    return src.table[k];
}
}  // namespace

TEST(vanm_split_samples_like_the_whole_file) {
    if (!have_game()) return;
    for (const char* path : {"models/infected/anim_common.mdl", "models/survivors/anim_gambler.mdl"}) {
        studio::Library L;
        std::string err;
        CHECK(studio::load(gfs(), path, &L, &err));
        std::vector<uint8_t> bytes;
        chrw::VanmStats st;
        CHECK(chrw::build_vanm(L, bytes, &err, &st));
        vchrfmt::VanmView whole;
        CHECK(vchrfmt::parse_vanm(bytes.data(), bytes.size(), &whole, nullptr));
        vchrfmt::VanmSplit sp;
        const bool can = vchrfmt::vanm_split(bytes.data(), bytes.size(), &sp);
        CHECK(can);
        if (!can) continue;
        // On whole 4-byte units, so everything kept stays aligned (the Vita's word loads fault
        // otherwise; x86 doesn't, so the pointers are checked below as well).
        CHECK_EQ(sp.hole_at % 4, 0u);
        CHECK_EQ(sp.hole_len % 4, 0u);
        std::vector<uint8_t> cut(bytes.begin(), bytes.begin() + sp.hole_at);
        cut.insert(cut.end(), bytes.begin() + sp.hole_at + sp.hole_len, bytes.end());
        vchrfmt::VanmView part;
        const char* perr = nullptr;
        const bool ok = vchrfmt::parse_vanm(cut.data(), cut.size(), &part, &perr, &sp);
        if (!ok) std::printf("    split parse: %s\n", perr);
        CHECK(ok);
        if (!ok) continue;
        const uint32_t na = part.header->anims.count;
        SplitSource src{&bytes, &part, std::vector<std::vector<uint8_t>>(na), std::vector<const uint8_t*>(na, nullptr), 0};
        part.anim_data = src.table.data();
        part.fetch = split_fetch;
        part.fetch_ctx = &src;
        // Sequence data outside the animations: identical.
        bool seq_same = true;
        for (uint32_t i = 0; i < part.header->sequences.count; ++i) {
            const vchrfmt::VanmSequence& s = part.sequences[i];
            const uint32_t n = s.group[0] * s.group[1];
            seq_same &= memcmp(part.grid(s), whole.grid(whole.sequences[i]), n * 2) == 0;
            seq_same &= memcmp(part.pose_keys(s), whole.pose_keys(whole.sequences[i]), (s.group[0] + s.group[1]) * 4) == 0;
            seq_same &= (part.bone_weights(s) == nullptr) == (whole.bone_weights(whole.sequences[i]) == nullptr);
            if (part.bone_weights(s))
                seq_same &= memcmp(part.bone_weights(s), whole.bone_weights(whole.sequences[i]), part.bone_count() * 4) == 0;
            // Aligned relative to the buffer (which is 16-aligned on the Vita).
            seq_same &= (reinterpret_cast<const uint8_t*>(part.pose_keys(s)) - cut.data()) % 4 == 0;
            seq_same &= (reinterpret_cast<const uint8_t*>(part.grid(s)) - cut.data()) % 2 == 0;
            if (part.bone_weights(s)) seq_same &= (reinterpret_cast<const uint8_t*>(part.bone_weights(s)) - cut.data()) % 4 == 0;
        }
        CHECK(seq_same);
        // Every frame of every animation: bit for bit.
        const size_t nb = part.bone_count();
        std::vector<float> r0(nb * 4), p0(nb * 3), r1(nb * 4), p1(nb * 3);
        bool same = true;
        for (uint32_t k = 0; k < na; ++k)
            for (uint32_t f = 0; f < part.anims[k].frames; ++f) {
                vchrfmt::sample_frame(whole, whole.anims[k], f, r0.data(), p0.data());
                vchrfmt::sample_frame(part, part.anims[k], f, r1.data(), p1.data());
                same &= memcmp(r0.data(), r1.data(), r0.size() * 4) == 0 && memcmp(p0.data(), p1.data(), p0.size() * 4) == 0;
            }
        CHECK(same);
        CHECK_EQ(src.fetches, int(na));  // each read once
        std::printf("    %s: %.1f MB whole, %.2f MB kept without the animation data\n", path, bytes.size() / 1048576.0,
                    cut.size() / 1048576.0);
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
    in.materials = {{"a", "ta", 1, ""}, {"b", "tb", 1, ""}};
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

// [SDK] eyes: the eight survivors' eyeball meshes get the iris texture by projection. Each eye's
// vertex nearest the texture centre is near it (the eye's front), and every coordinate stays
// within the texture.
// v1.0.1 what stays in the Vita's memory of a model once the GPU has its vertices and indices.
TEST(a_model_without_its_mesh_keeps_all_the_rest) {
    if (!have_game()) return;
    int n = 0;
    uint64_t whole = 0, left = 0;
    for (const char* model : {"models/infected/boomer.mdl", "models/infected/common_male_tshirt_cargos.mdl", "models/v_models/v_rifle.mdl"}) {
        mdl::Model m;
        std::string err;
        if (!mdl::load(gfs(), model, &m, &err)) continue;
        chrw::CharacterInput in;
        in.name = model;
        in.model = &m;
        in.anim_libs = {"anim_common", "another"};
        in.materials = {{"a", "ta", 1, ""}, {"b", "tb", 1, ""}};
        for (size_t i = 0; i < m.meshes.size(); ++i) in.mesh_material.push_back(int(i % 2));
        studio::Library meta;
        if (studio::load(gfs(), model, &meta, &err, false)) {
            in.attachments = meta.attachments;
            in.hitboxes = meta.hitboxes;
        }
        std::vector<uint8_t> file, kept;
        if (!chrw::build_vchr(in, file, &err)) {
            std::printf("  %s: %s\n", model, err.c_str());
            continue;
        }
        vchrfmt::VchrView v, w;
        const char* why = nullptr;
        CHECK(vchrfmt::parse_vchr(file.data(), file.size(), &v, &why));
        w = v;
        uint32_t at = 0;
        const uint32_t len = vchrfmt::vchr_mesh_hole(v, &at);
        CHECK(len % 16 == 0 && len >= v.header->vertices.count * sizeof(vchrfmt::VchrVertex));
        if (!len) continue;
        kept.assign(file.size() - len, 0xEE);
        vchrfmt::vchr_without_mesh(&w, at, len, kept.data());
        file.assign(file.size(), 0xDD);  // nothing may point there any more
        const std::vector<uint8_t> again = [&] {
            std::vector<uint8_t> f;
            chrw::build_vchr(in, f, &err);
            return f;
        }();
        CHECK(vchrfmt::parse_vchr(again.data(), again.size(), &v, &why));
        CHECK(!w.vertices && !w.indices);
        const vchrfmt::VchrHeader &a = *v.header, &b = *w.header;
        CHECK_EQ(b.file_size, static_cast<uint32_t>(kept.size()));
        CHECK(a.vertices.count == b.vertices.count && a.indices.count == b.indices.count && a.variant_count == b.variant_count);
        CHECK(memcmp(a.bounds_min, b.bounds_min, sizeof a.bounds_min) == 0 && a.name == b.name);
        const auto same = [&](const auto* p, const auto* q, const vchrfmt::Section& s, const vchrfmt::Section& t) {
            CHECK_EQ(s.count, t.count);
            if (!s.count) return;
            CHECK(memcmp(p, q, s.count * sizeof *p) == 0);
            CHECK(reinterpret_cast<const uint8_t*>(q) == kept.data() + t.offset);
        };
        same(v.strings, w.strings, a.strings, b.strings);
        same(v.bones, w.bones, a.bones, b.bones);
        same(v.meshes, w.meshes, a.meshes, b.meshes);
        same(v.materials, w.materials, a.materials, b.materials);
        same(v.attachments, w.attachments, a.attachments, b.attachments);
        same(v.anim_libs, w.anim_libs, a.anim_libs, b.anim_libs);
        same(v.hitboxes, w.hitboxes, a.hitboxes, b.hitboxes);
        same(v.ragdoll, w.ragdoll, a.ragdoll, b.ragdoll);
        CHECK(v.jiggle_count == w.jiggle_count && !v.jiggles == !w.jiggles);  // v1.1.0
        if (v.jiggles) CHECK(memcmp(v.jiggles, w.jiggles, v.jiggle_count * sizeof *v.jiggles) == 0 && reinterpret_cast<const uint8_t*>(w.jiggles) == kept.data() + b.jiggles + 4);
        CHECK_EQ(vchrfmt::vchr_mesh_hole(w, &at), 0u);  // not twice
        whole += again.size();
        left += kept.size();
        ++n;
    }
    std::printf("  %d models: %llu KB of %llu KB stay\n", n, static_cast<unsigned long long>(left >> 10), static_cast<unsigned long long>(whole >> 10));
    CHECK(n == 3);
}

TEST(survivor_eyes_get_projected_iris_coordinates) {
    if (!have_game()) return;
    for (const char* who : {"coach", "gambler", "mechanic", "producer", "namvet", "teenangst", "biker", "manager"}) {
        mdl::Model m;
        std::string err;
        CHECK(mdl::load(gfs(), std::string("models/survivors/survivor_") + who + ".mdl", &m, &err));
        CHECK_EQ(m.eyeballs.size(), size_t(2));
        const int n = mdl::eyeball_uvs(&m);
        CHECK(n > 0);
        for (size_t e = 0; e < m.eyeballs.size(); ++e) {
            int ordinal = -1;
            for (const mdl::Mesh& me : m.meshes)
                if (me.eyeball == static_cast<int>(e)) ordinal = me.ordinal;
            CHECK(ordinal >= 0);
            float lo = 1e9f, hi = -1e9f, du = 1, dv = 1;
            double best = -1e9;
            for (const mdl::Vertex& v : m.verts) {
                if (v.mesh_ordinal != ordinal) continue;
                lo = std::min({lo, v.u, v.v});
                hi = std::max({hi, v.u, v.v});
                const double c = std::fabs(v.u - 0.5f) + std::fabs(v.v - 0.5f);
                if (-c > best) {
                    best = -c;
                    du = v.u - 0.5f;
                    dv = v.v - 0.5f;
                }
            }
            std::printf("  %-9s eye %zu: uv %.2f..%.2f, nearest the centre %+.2f %+.2f\n", who, e, lo, hi, du, dv);
            CHECK(lo >= 0.f && hi <= 1.f);
            CHECK(std::fabs(du) < 0.1f && std::fabs(dv) < 0.1f);
        }
    }
}

TEST(vertex_cache_reorder_keeps_every_triangle_and_its_winding) {
    if (!have_game()) return;
    mdl::Model m;
    std::string err;
    CHECK(mdl::load(gfs(), "models/infected/common_male_tshirt_cargos.mdl", &m, &err));
    for (const mdl::Mesh& me : m.meshes) {
        std::vector<uint16_t> in(me.tris.begin(), me.tris.end()), out(in.size());
        CHECK(vcache::optimize(in.data(), uint32_t(in.size()), uint32_t(m.verts.size()), out.data()));
        // The same multiset of triangles, each rotated to a canonical start (winding kept).
        auto canon = [](const std::vector<uint16_t>& ix) {
            std::vector<std::array<uint16_t, 3>> t;
            for (size_t i = 0; i < ix.size(); i += 3) {
                std::array<uint16_t, 3> a = {ix[i], ix[i + 1], ix[i + 2]};
                while (a[0] != std::min({a[0], a[1], a[2]})) std::rotate(a.begin(), a.begin() + 1, a.end());
                t.push_back(a);
            }
            std::sort(t.begin(), t.end());
            return t;
        };
        CHECK(canon(in) == canon(out));
        const float before = vcache::fifo_acmr(in.data(), uint32_t(in.size()), 16);
        const float after = vcache::fifo_acmr(out.data(), uint32_t(out.size()), 16);
        std::printf("    mesh: %zu tris, FIFO-16 misses per triangle %.3f -> %.3f\n", in.size() / 3, before, after);
        CHECK(after < before);
    }
}

TEST(vchr_meshes_in_vertex_cache_order_keep_every_triangle) {
    if (!have_game()) return;
    for (const char* path : {"models/infected/common_male_tshirt_cargos.mdl", "models/infected/hunter.mdl"}) {
        mdl::Model m;
        std::string err;
        CHECK(mdl::load(gfs(), path, &m, &err));
        chrw::CharacterInput in;
        in.name = path;
        in.model = &m;
        in.materials = {{"a", "ta", 1, ""}};
        in.mesh_material.assign(m.meshes.size(), 0);
        std::vector<uint8_t> bytes;
        CHECK(chrw::build_vchr(in, bytes, &err));
        vchrfmt::VchrView v;
        const char* perr = nullptr;
        CHECK(vchrfmt::parse_vchr(bytes.data(), bytes.size(), &v, &perr));  // also checks weights past `bones` are 0
        if (!v.header) continue;
        // The same triangles (winding kept) as the model, in any order and split.
        auto canon = [](const uint16_t* ix, size_t n) {
            std::vector<std::array<uint16_t, 3>> t;
            for (size_t i = 0; i + 2 < n; i += 3) {
                std::array<uint16_t, 3> a = {ix[i], ix[i + 1], ix[i + 2]};
                while (a[0] != std::min({a[0], a[1], a[2]})) std::rotate(a.begin(), a.begin() + 1, a.end());
                t.push_back(a);
            }
            return t;
        };
        std::vector<std::array<uint16_t, 3>> want, got;
        std::vector<uint16_t> orig;
        for (const mdl::Mesh& me : m.meshes) orig.insert(orig.end(), me.tris.begin(), me.tris.end());
        want = canon(orig.data(), orig.size());
        got = canon(v.indices, v.header->indices.count);
        std::sort(want.begin(), want.end());
        std::sort(got.begin(), got.end());
        CHECK(want == got);
        float before = 0, after = 0;
        for (uint32_t i = 0; i < v.header->meshes.count; ++i) {
            const vchrfmt::VchrMesh& me = v.meshes[i];
            CHECK_EQ(me.bones, 3u);
            after += vcache::fifo_acmr(v.indices + me.index_start, me.index_count, 16) * (me.index_count / 3);
        }
        before = vcache::fifo_acmr(orig.data(), uint32_t(orig.size()), 16) * (orig.size() / 3);
        std::printf("    %s: %u meshes, FIFO-16 misses %.0f -> %.0f\n", path, v.header->meshes.count, before, after);
        CHECK_EQ(size_t(v.header->meshes.count), m.meshes.size());
        CHECK(after < before);
    }
}

TEST(runtime_pose_matches_converter_skinning) {
    if (!have_game()) return;
    // Body and library through the runtime formats; pose with source/anim; compare the
    // skinning matrices with studio's (host) forward kinematics of the decoded frame.
    mdl::Model m;
    std::string err;
    CHECK(mdl::load(gfs(), "models/infected/common_male_tshirt_cargos.mdl", &m, &err));
    studio::Library L;
    CHECK(studio::load(gfs(), "models/infected/anim_common.mdl", &L, &err));
    chrw::CharacterInput in;
    in.name = "body";
    in.model = &m;
    in.materials = {{"a", "ta", 0, ""}};
    in.mesh_material.assign(m.meshes.size(), 0);
    std::vector<uint8_t> vb, ab;
    CHECK(chrw::build_vchr(in, vb, &err));
    CHECK(chrw::build_vanm(L, ab, &err));
    vchrfmt::VchrView body;
    vchrfmt::VanmView lib;
    const char* perr = nullptr;
    CHECK(vchrfmt::parse_vchr(vb.data(), vb.size(), &body, &perr));
    CHECK(vchrfmt::parse_vanm(ab.data(), ab.size(), &lib, &perr));
    if (!body.header || !lib.header) return;
    int16_t map[anim::kMaxBones];
    CHECK_EQ(anim::bind(body, lib, map), uint32_t(29));
    size_t ai = 0;
    for (size_t i = 0; i < L.anims.size(); ++i)
        if (L.anims[i].name == "@Walk_Neutral_01") ai = i;
    const studio::Animation& A = L.anims[ai];
    const float ident[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    static anim::Pose pose;
    std::vector<float> skin(m.bones.size() * 12);
    float worst = 0;
    for (int f : {0, 7, 100, A.frames - 1}) {
        anim::bind_pose(body, &pose);
        anim::sample(lib, lib.anims[ai], float(f) / float(A.frames - 1), false, map, body.header->bones.count, &pose);
        anim::skin_matrices(body, pose, ident, skin.data());
        // Reference: studio FK with the decoded frame on the body skeleton.
        std::vector<studio::Quat> rot;
        std::vector<mdl::Vec3> pos;
        for (const mdl::Bone& b : m.bones) {
            int k = -1;
            for (size_t j = 0; j < L.bones.size(); ++j)
                if (L.bones[j].name == b.name) k = int(j);
            if (k >= 0) {
                rot.push_back(A.rot[size_t(f) * L.bones.size() + size_t(k)]);
                pos.push_back(A.pos[size_t(f) * L.bones.size() + size_t(k)]);
            } else {
                rot.push_back({b.quat[0], b.quat[1], b.quat[2], b.quat[3]});
                pos.push_back(b.pos);
            }
        }
        std::vector<studio::Mat34> model;
        studio::pose_to_model(m.bones, rot.data(), pos.data(), &model);
        for (size_t b = 0; b < m.bones.size(); ++b) {
            const studio::Mat34 s = studio::skin_matrix(model[b], m.bones[b]);
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c) {
                    const float tol = c == 3 ? 0.05f : 2e-3f;  // translation in inches
                    worst = std::max(worst, std::fabs(s.m[r][c] - skin[b * 12 + size_t(r) * 4 + size_t(c)]) / tol);
                }
        }
    }
    std::printf("    worst skin-matrix deviation / tolerance: %.3f\n", worst);
    CHECK(worst < 1.0f);
}

// Height span (max - min z) of the posed bone origins.
static float bone_span(const vchrfmt::VchrView& body, const anim::Pose& pose) {
    static float skin[anim::kMaxBones * 12];
    const float ident[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    anim::skin_matrices(body, pose, ident, skin);
    float lo = 1e9f, hi = -1e9f;
    for (uint32_t b = 0; b < body.header->bones.count; ++b) {
        const float* m = body.bones[b].pose_to_bone;  // bone origin in bind = -R^T t
        float bp[3];
        for (int c = 0; c < 3; ++c) bp[c] = -(m[c] * m[3] + m[4 + c] * m[7] + m[8 + c] * m[11]);
        const float* S = skin + b * 12;
        const float z = S[8] * bp[0] + S[9] * bp[1] + S[10] * bp[2] + S[11];
        lo = std::min(lo, z);
        hi = std::max(hi, z);
    }
    return hi - lo;
}

TEST(layered_sequences_compose_like_the_engine) {
    if (!have_game()) return;
    // The hunter's lunge/pounce idles have all-zero bone weights over an empty animation; their
    // pose is entirely in pose-parameter-weighted, cycle-pose-driven auto layers. Sampling only
    // the sequence's own animation collapses every bone to the origin (seen on hardware).
    mdl::Model m;
    std::string err;
    CHECK(mdl::load(gfs(), "models/infected/hunter.mdl", &m, &err));
    studio::Library L;
    CHECK(studio::load(gfs(), "models/infected/anim_hunter.mdl", &L, &err));
    chrw::CharacterInput in;
    in.name = "hunter";
    in.model = &m;
    in.materials = {{"a", "ta", 0, ""}};
    in.mesh_material.assign(m.meshes.size(), 0);
    std::vector<uint8_t> vb, ab;
    CHECK(chrw::build_vchr(in, vb, &err));
    CHECK(chrw::build_vanm(L, ab, &err));
    vchrfmt::VchrView body;
    vchrfmt::VanmView lib;
    const char* perr = nullptr;
    CHECK(vchrfmt::parse_vchr(vb.data(), vb.size(), &body, &perr));
    CHECK(vchrfmt::parse_vanm(ab.data(), ab.size(), &lib, &perr));
    if (!body.header || !lib.header) return;
    int16_t map[anim::kMaxBones];
    CHECK_EQ(anim::bind(body, lib, map), body.header->bones.count);
    float params[anim::kMaxPoseParams];
    anim::default_params(lib, params);
    const uint32_t nb = body.header->bones.count;
    static anim::Pose a, b;
    int layered = 0, plain = 0;
    for (uint32_t s = 0; s < lib.header->sequences.count; ++s) {
        const vchrfmt::VanmSequence& q = lib.sequences[s];
        if (!(q.flags & vchrfmt::VANMS_LOOPING) || (q.flags & vchrfmt::VANMS_DELTA)) continue;
        const vchrfmt::VanmAnim& an = lib.anims[lib.grid(q)[0]];
        // Every looping sequence keeps a standing-size skeleton when composed.
        anim::bind_pose(body, &a);
        anim::accumulate(lib, int(s), 0.3f, 1.f, params, map, nb, &a);
        const float span = bone_span(body, a);
        if (span < 15.f) std::printf("    %s collapses: bone height span %.1f\n", lib.str(q.label), span);
        CHECK(span >= 15.f);  // the crouch walk is ~23
        if (q.layer_count) ++layered;
        // Without layers, a single-cell, unweighted sequence is exactly its animation.
        bool unweighted = true;
        if (const float* w = lib.bone_weights(q))
            for (uint32_t k = 0; k < lib.bone_count(); ++k) unweighted = unweighted && w[k] == 1.f;
        if (q.layer_count == 0 && q.group[0] * q.group[1] == 1 && unweighted) {
            anim::bind_pose(body, &b);
            anim::sample(lib, an, 0.3f, true, map, nb, &b);
            for (uint32_t k = 0; k < nb * 4; ++k) CHECK(std::fabs(a.rot[k] - b.rot[k]) < 1e-5f);
            for (uint32_t k = 0; k < nb * 3; ++k) CHECK(std::fabs(a.pos[k] - b.pos[k]) < 1e-4f);
            ++plain;
        }
    }
    // The broken case on hardware, explicitly: the wrapper alone collapses, composed it does not.
    for (const char* label : {"lunge_nav_idle_01", "pounce_idle_01"}) {
        int s = -1;
        for (uint32_t i = 0; i < lib.header->sequences.count; ++i)
            if (std::strcmp(lib.str(lib.sequences[i].label), label) == 0) s = int(i);
        CHECK(s >= 0);
        if (s < 0) continue;
        CHECK(lib.sequences[s].cycle_pose == -1 && lib.sequences[s].layer_count == 4);
        anim::bind_pose(body, &b);
        anim::sample(lib, lib.anims[lib.grid(lib.sequences[s])[0]], 0.3f, true, map, nb, &b);
        CHECK(bone_span(body, b) < 1.f);
        const vchrfmt::VanmLayer& L0 = lib.layers[lib.sequences[s].layer_first];
        CHECK(lib.sequences[L0.sequence].cycle_pose >= 0);  // vert_vel drives the leap cycle
    }
    std::printf("    %d layered and %d plain looping sequences checked\n", layered, plain);
    CHECK(layered > 0 && plain > 0);
}

TEST(layers_apply_on_top_of_the_base_pose) {
    if (!have_game()) return;
    // Common Sitting01 is one held pose (no animated channel) at full bone weight; its motion
    // is the additive SittingIdlenoise layer. Layers must go after the base pose, or the base
    // overwrites them and the zombie sits perfectly still (seen on hardware, 0.14.2).
    mdl::Model m;
    std::string err;
    CHECK(mdl::load(gfs(), "models/infected/common_male_tshirt_cargos.mdl", &m, &err));
    studio::Library L;
    CHECK(studio::load(gfs(), "models/infected/anim_common.mdl", &L, &err));
    chrw::CharacterInput in;
    in.name = "body";
    in.model = &m;
    in.materials = {{"a", "ta", 0, ""}};
    in.mesh_material.assign(m.meshes.size(), 0);
    std::vector<uint8_t> vb, ab;
    CHECK(chrw::build_vchr(in, vb, &err));
    CHECK(chrw::build_vanm(L, ab, &err));
    vchrfmt::VchrView body;
    vchrfmt::VanmView lib;
    const char* perr = nullptr;
    CHECK(vchrfmt::parse_vchr(vb.data(), vb.size(), &body, &perr));
    CHECK(vchrfmt::parse_vanm(ab.data(), ab.size(), &lib, &perr));
    if (!body.header || !lib.header) return;
    int16_t map[anim::kMaxBones];
    anim::bind(body, lib, map);
    float params[anim::kMaxPoseParams];
    anim::default_params(lib, params);
    int seq = -1;
    for (uint32_t i = 0; i < lib.header->sequences.count; ++i)
        if (std::strcmp(lib.str(lib.sequences[i].label), "Sitting01") == 0) seq = int(i);
    CHECK(seq >= 0);
    if (seq < 0) return;
    const uint32_t nb = body.header->bones.count;
    static anim::Pose a, b;
    anim::bind_pose(body, &a);
    anim::accumulate(lib, seq, 0.f, 1.f, params, map, nb, &a);
    float most = 0;
    for (int k = 1; k < 12; ++k) {
        anim::bind_pose(body, &b);
        anim::accumulate(lib, seq, float(k) / 12.f, 1.f, params, map, nb, &b);
        for (uint32_t i = 0; i < nb; ++i) {
            const float* p = a.rot + i * 4;
            const float* q = b.rot + i * 4;
            const float d = std::fabs(p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3]);
            most = std::max(most, 2.f * std::acos(std::min(1.f, d)) * 57.29578f);
        }
    }
    std::printf("    Sitting01: largest bone rotation over the cycle %.1f deg\n", most);
    CHECK(most > 3.f);
}

TEST_MAIN()

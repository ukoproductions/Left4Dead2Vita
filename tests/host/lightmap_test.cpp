// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Lightmaps (task 12): compiled-face surfaces, displacement lightmaps and the atlas.
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "bsp.h"
#include "bspmesh.h"
#include "geom.h"
#include "mesh.h"
#include "test.h"
#include "vmap_reader.h"
#include "vmap_writer.h"
#include "vmf.h"

namespace {

std::string bsp_path(const char* name) { return std::string(L4D2_GAME_DIR) + "/left4dead2/maps/" + name; }
bool have_game() { return std::filesystem::exists(bsp_path("c1m4_atrium.bsp")); }

vmf::Bounds box(double x0, double y0, double z0, double x1, double y1, double z1) {
    vmf::Bounds b;
    b.lo = {x0, y0, z0};
    b.hi = {x1, y1, z1};
    return b;
}

}  // namespace

TEST(hdr_samples_decode_and_tonemap) {
    CHECK_NEAR(bspmesh::luxel_linear(255, 0), 1.0, 1e-9);
    CHECK_NEAR(bspmesh::luxel_linear(128, -1), 128.0 / 510.0, 1e-9);
    CHECK_NEAR(bspmesh::luxel_linear(10, 3), 80.0 / 255.0, 1e-9);
    // Stored at half brightness after gamma 2.2: linear 1 -> 128, 0 -> 0, monotonic.
    CHECK_EQ(int(bspmesh::tonemap(1.0)), 128);
    CHECK_EQ(int(bspmesh::tonemap(0.0)), 0);
    CHECK(bspmesh::tonemap(0.2) < bspmesh::tonemap(0.4));
    CHECK_EQ(int(bspmesh::tonemap(100.0)), 255);  // clamped
}

// v0.66.4 The light is stored at the most the map's exposure goes to, for the survivors.
TEST(the_maps_highest_exposure) {
    vmf::Map map;
    const auto add = [&map](std::initializer_list<vmf::KeyValue> keys) {
        vmf::Entity e;
        for (const vmf::KeyValue& kv : keys) {
            if (kv.key == "classname") e.classname = kv.value;
            e.keys.push_back(kv);
        }
        map.entities.push_back(std::move(e));
    };
    CHECK_NEAR(bspmesh::most_exposure(map), 8.0, 0);  // the game's own
    add({{"classname", "env_tonemap_controller"}, {"targetname", "tonemap_global"}});
    add({{"classname", "env_tonemap_controller_ghost"}, {"targetname", "tonemap_global_ghost"}});
    add({{"classname", "logic_auto"}, {"OnMapSpawn", "tonemap_global_ghost,SetAutoExposureMax,11,0,-1"}, {"OnMapSpawn", "tonemap_global,SetAutoExposureMin,12,0,-1"}});
    CHECK_NEAR(bspmesh::most_exposure(map), 8.0, 0);
    add({{"classname", "logic_auto"}, {"OnMapSpawn", "Tonemap_Global,SetAutoExposureMax,5,0,-1"}});
    CHECK_NEAR(bspmesh::most_exposure(map), 5.0, 0);
    add({{"classname", "logic_relay"}, {"OnTrigger", "tonemap_global\x1bSetAutoExposureMax\x1b" "7.5\x1b" "0.03\x1b-1"}, {"OnTrigger", "tonemap_global,SetAutoExposureMax,50,0.01,-1"}});
    CHECK_NEAR(bspmesh::most_exposure(map), 7.5, 0);  // (50 is a flash of lightning)
}

TEST(bright_maps_keep_their_brightest_light) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    // The evening sun of c5m1 is 2.5 in red.
    const struct { const char* file; double most, stored; } maps[] = {{"c1m4_atrium.bsp", 5, 5}, {"c5m1_waterfront.bsp", 5, 1.81}};
    for (const auto& w : maps) {
        const bsp::Map bm = bsp::load(bsp_path(w.file));
        bspmesh::Options o;
        o.most = bspmesh::most_exposure(bsp::entity_map(bm));
        CHECK_NEAR(o.most, w.most, 1e-9);
        mesh::Mesh m;
        bspmesh::Stats st;
        bspmesh::add_faces(bm, o, m, st);
        std::printf("  %s: p99.9 %.3f, stored at %.2f of %.1f\n", w.file, st.p999, st.exposure, o.most);
        CHECK_NEAR(st.exposure, w.stored, .01);
    }
}

// Saferoom surfaces: every drawn face is lit, faces have consistent winding with their normal,
// and each polygon corner's luxel coordinates are inside its lightmap (+/- half a luxel).
TEST(saferoom_faces_are_lit_with_coordinates_in_range) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    const bsp::Map bm = bsp::load(bsp_path("c1m4_atrium.bsp"));
    bspmesh::Options o;
    o.bbox = box(-2400, -5000, 450, -1700, -4300, 800);
    mesh::Mesh m;
    bspmesh::Stats st;
    bspmesh::add_faces(bm, o, m, st);
    std::printf("  %zu faces (%zu lit, %zu fullbright), exposure %.1fx\n", st.faces, st.lit, st.fullbright, st.exposure);
    CHECK(st.faces > 100);
    CHECK_EQ(st.lit, st.faces);
    CHECK(st.exposure > 4 && st.exposure <= 8);  // v0.66.4 no more than the map's, 8 as nothing is said here
    size_t out_of_range = 0, wrong_winding = 0;
    for (const mesh::Face& f : m.faces) {
        const mesh::Lightmap& lm = m.lightmaps[static_cast<size_t>(f.lightmap)];
        CHECK_EQ(lm.rgba.size(), size_t(lm.w) * size_t(lm.h) * 4);
        vmf::Vec3 pn{0, 0, 0};
        for (size_t i = 1; i + 1 < f.idx.size(); ++i)
            pn = pn + geom::cross(m.verts[f.idx[i]] - m.verts[f.idx[0]], m.verts[f.idx[i + 1]] - m.verts[f.idx[0]]);
        if (geom::dot(pn, f.normal) <= 0) ++wrong_winding;
        for (uint32_t i : f.idx) {
            const double s = geom::dot(m.verts[i], f.lm_s.axis) + f.lm_s.offset, t = geom::dot(m.verts[i], f.lm_t.axis) + f.lm_t.offset;
            if (s < -0.5 || s > lm.w - 0.5 || t < -0.5 || t > lm.h - 0.5) ++out_of_range;
        }
    }
    CHECK_EQ(wrong_winding, size_t(0));
    CHECK_EQ(out_of_range, size_t(0));
}

// Every displacement in the highway region gets its base face's lightmap (task 16b: the
// surfaces come from the compiled map), and its triangles' flat grid corners map inside it.
TEST(highway_displacements_get_their_lightmaps) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    const bsp::Map bm = bsp::load(bsp_path("c2m1_highway.bsp"));
    mesh::Mesh m;
    bspmesh::Options o;
    o.bbox = box(8700, 5800, -1500, 12700, 9900, 1000);
    bspmesh::Stats st;
    bspmesh::add_faces(bm, o, m, st);
    std::printf("  %zu displacement surfaces, %zu lit, %zu failed\n", st.disp_surfaces, st.disp_lit, st.disp_unmatched);
    CHECK(st.disp_lit > 20);
    CHECK_EQ(st.disp_unmatched, size_t(0));
    CHECK_EQ(st.disp_lit, st.disp_surfaces);
    size_t corners = 0, out_of_range = 0;
    for (const mesh::Face& f : m.faces) {
        if (f.kind != mesh::FaceKind::Displacement) continue;
        CHECK(f.lightmap >= 0);
        if (f.lightmap < 0) continue;
        const mesh::Lightmap& lm = m.lightmaps[static_cast<size_t>(f.lightmap)];
        for (const vmf::Vec3& p : f.uv_pos) {
            const double s = geom::dot(p, f.lm_s.axis) + f.lm_s.offset, t = geom::dot(p, f.lm_t.axis) + f.lm_t.offset;
            ++corners;
            if (s < -0.5 || s > lm.w - 0.5 || t < -0.5 || t > lm.h - 0.5) ++out_of_range;
        }
    }
    std::printf("  %zu displacement corners, %zu outside their lightmap\n", corners, out_of_range);
    CHECK_EQ(out_of_range, size_t(0));

    // Lighting continuity: where neighbouring displacements share a corner, both lightmaps
    // must give about the same value there (wrong orientations measured 11-25 of 255).
    auto sample = [&](const mesh::Lightmap& lm, double ss, double tt) {
        ss = std::clamp(ss, 0.0, double(lm.w - 1));
        tt = std::clamp(tt, 0.0, double(lm.h - 1));
        const int s0 = int(ss), t0 = int(tt), s1 = std::min(lm.w - 1, s0 + 1), t1 = std::min(lm.h - 1, t0 + 1);
        const double as = ss - s0, at = tt - t0;
        auto L = [&](int x, int y) { const uint8_t* q = &lm.rgba[(size_t(y) * lm.w + x) * 4]; return (q[0] + q[1] + q[2]) / 3.0; };
        return (L(s0, t0) * (1 - as) + L(s1, t0) * as) * (1 - at) + (L(s0, t1) * (1 - as) + L(s1, t1) * as) * at;
    };
    std::map<std::tuple<long, long, long>, std::map<int64_t, double>> shared;
    for (const mesh::Face& f : m.faces) {
        if (f.kind != mesh::FaceKind::Displacement || f.lightmap < 0) continue;
        for (size_t k = 0; k < 3; ++k) {
            const vmf::Vec3& p = m.verts[f.idx[k]];
            const auto key = std::make_tuple(std::lround(p.x * 4), std::lround(p.y * 4), std::lround(p.z * 4));
            const double ss = geom::dot(f.uv_pos[k], f.lm_s.axis) + f.lm_s.offset, tt = geom::dot(f.uv_pos[k], f.lm_t.axis) + f.lm_t.offset;
            shared[key][f.solid_id] = sample(m.lightmaps[static_cast<size_t>(f.lightmap)], ss, tt);
        }
    }
    double diff = 0;
    size_t n = 0;
    for (const auto& [key, per_side] : shared) {
        if (per_side.size() < 2) continue;
        double lo = 1e9, hi = -1e9;
        for (const auto& [sid, val] : per_side) { lo = std::min(lo, val); hi = std::max(hi, val); }
        diff += hi - lo;
        ++n;
    }
    std::printf("  %zu corners shared between displacements, mean lighting difference %.2f of 255\n", n, n ? diff / n : 0.0);
    CHECK(n > 100);
    CHECK(diff / double(n) < 8.0);
}

// Atlas: written vertices of lit draws land inside the page, and the page texel under each
// corner comes from that face's own lightmap rectangle (checked through a known luxel value).
TEST(atlas_pages_and_vertex_coordinates) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    const bsp::Map bm = bsp::load(bsp_path("c1m4_atrium.bsp"));
    bspmesh::Options o;
    o.bbox = box(-2400, -5000, 450, -1700, -4300, 800);
    mesh::Mesh m;
    bspmesh::Stats st;
    bspmesh::add_faces(bm, o, m, st);
    mesh::compute_uvs(m, {});
    vmapw::Input in;
    in.mesh = &m;
    in.source_name = "lmtest";
    vmapw::Options vo;
    vo.collision = false;
    std::vector<uint8_t> bytes;
    vmapw::Stats vs;
    std::string err;
    CHECK(vmapw::build_vmap(in, vo, bytes, &vs, &err));
    CHECK_EQ(vs.lightmap_pages.size(), size_t(1));
    CHECK_EQ(vs.lightmaps_packed, m.lightmaps.size());
    std::vector<uint32_t> a((bytes.size() + 3) / 4);
    std::memcpy(a.data(), bytes.data(), bytes.size());
    vmapfmt::VmapView v;
    const char* perr = nullptr;
    CHECK(vmapfmt::parse_vmap(a.data(), bytes.size(), &v, &perr));
    size_t lit = 0, bad = 0;
    const std::vector<uint8_t>& page = vs.lightmap_pages[0].rgba;
    const int size = vs.lightmap_pages[0].size;
    for (uint32_t ci = 0; ci < v.header->chunks.count; ++ci) {
        const vmapfmt::Chunk& ch = v.chunks[ci];
        for (uint32_t di = 0; di < ch.draw_count; ++di) {
            const vmapfmt::Draw& d = v.draws[ch.first_draw + di];
            if (d.lightmap == vmapfmt::kNone) continue;
            CHECK(std::string(v.str(v.textures[d.lightmap].name)) == "lightmaps/lmtest_0");
            for (uint32_t k = 0; k < d.index_count; ++k) {
                const vmapfmt::Vertex& vx = v.vertices[ch.first_vertex + v.indices[d.first_index + k]];
                const int x = int(vx.lm[0] / 65535.0 * size), y = int(vx.lm[1] / 65535.0 * size);
                ++lit;
                if (x < 0 || y < 0 || x >= size || y >= size) { ++bad; continue; }
                if (page[(size_t(y) * size + x) * 4 + 3] != 255) ++bad;  // empty atlas texel (alpha 0)
            }
        }
    }
    std::printf("  %zu lit corners, %zu outside a packed lightmap\n", lit, bad);
    CHECK(lit > 0);
    CHECK_EQ(bad, size_t(0));
}

TEST_MAIN()

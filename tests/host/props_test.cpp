// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Studio model reader (mdl.h) and prop placement (props.h).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "geom.h"
#include "mdl.h"
#include "phy.h"
#include "props.h"
#include "proplight.h"
#include "bsp.h"
#include <map>
#include <tuple>
#include "test.h"

namespace {

bool have_game() { return std::filesystem::exists(std::string(L4D2_GAME_DIR) + "/left4dead2/pak01_dir.vpk"); }

bool mount(gamefs::GameFS& fs) {
    std::string err;
    return fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err);
}

// Fraction of triangles whose geometric normal (CCW) points the same way as their vertex normals.
double winding_agreement(const mdl::Model& m) {
    size_t agree = 0, total = 0;
    for (const mdl::Mesh& me : m.meshes)
        for (size_t t = 0; t + 2 < me.tris.size(); t += 3) {
            const mdl::Vertex &a = m.verts[me.tris[t]], &b = m.verts[me.tris[t + 1]], &c = m.verts[me.tris[t + 2]];
            const vmf::Vec3 n = geom::cross(b.pos - a.pos, c.pos - a.pos);
            const double d = geom::dot(n, a.normal + b.normal + c.normal);
            if (d != 0) { ++total; agree += d > 0; }
        }
    return total ? double(agree) / total : 0;
}

}  // namespace

TEST(angle_matrix_follows_source_convention) {
    double m[3][3];
    props::angle_matrix(0, 90, 0, m);  // yaw 90: forward (+X) turns to +Y
    CHECK_NEAR(m[0][0], 0.0, 1e-9);
    CHECK_NEAR(m[1][0], 1.0, 1e-9);
    props::angle_matrix(90, 0, 0, m);  // pitch 90: forward points down
    CHECK_NEAR(m[2][0], -1.0, 1e-9);
    props::angle_matrix(0, 0, 90, m);  // roll 90: left (+Y) turns to +Z
    CHECK_NEAR(m[2][1], 1.0, 1e-9);
}

TEST(rejects_garbage_files) {
    mdl::Model md;
    std::string err;
    std::vector<uint8_t> junk(512, 0x41);
    CHECK(!mdl::parse(junk, junk, junk, &md, &err));
    CHECK(!err.empty());
}

TEST(loads_real_models_with_ccw_winding) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    gamefs::GameFS fs;
    CHECK(mount(fs));
    for (const char* name : {"models/props/cs_office/vending_machine.mdl", "models/props_vehicles/bus01_2.mdl",
                             "models/props_foliage/urban_tree_giant01.mdl"}) {
        mdl::Model md;
        std::string err;
        CHECK(mdl::load(fs, name, &md, &err));
        if (!err.empty()) std::printf("  %s: %s\n", name, err.c_str());
        const double w = winding_agreement(md);
        std::printf("  %s: v%d, %zu verts, %zu tris, %zu meshes, winding %.1f%%\n", name, md.version, md.verts.size(),
                    md.triangle_count(), md.meshes.size(), 100 * w);
        CHECK(md.triangle_count() > 100);
        CHECK(w > 0.9);
        for (const mdl::Mesh& me : md.meshes) CHECK(!mdl::resolve_material(fs, md, md.texture_for(0, me.material)).empty());
    }
}

TEST(saferoom_props_are_placed_inside_the_region) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    gamefs::GameFS fs;
    CHECK(mount(fs));
    const vmf::Map map = bsp::entity_map(bsp::load(std::string(L4D2_GAME_DIR) + "/left4dead2/maps/c1m4_atrium.bsp"));
    props::Options po;
    vmf::Bounds b;
    b.lo = {-2400, -5000, 450};
    b.hi = {-1700, -4300, 800};
    po.bbox = b;
    mesh::Mesh m;
    props::Stats st;
    props::add_props(map, fs, po, m, st);
    std::printf("  %zu placed, %zu triangles, %zu outside, %zu disabled, %zu failed\n", st.placed, st.triangles, st.outside,
                st.disabled, st.failed);
    CHECK_EQ(st.failed, size_t(0));
    CHECK(st.placed >= 40);
    // Every prop triangle has model UVs and three corner normals; geometry stays near the region.
    size_t far = 0;
    for (const mesh::Face& f : m.faces) {
        CHECK(f.kind == mesh::FaceKind::Prop);
        CHECK_EQ(f.uv.size(), size_t(3));
        for (uint32_t i : f.idx) {
            const vmf::Vec3& p = m.verts[i];
            if (p.x < b.lo.x - 600 || p.x > b.hi.x + 600 || p.y < b.lo.y - 600 || p.y > b.hi.y + 600) ++far;
        }
    }
    CHECK_EQ(far, size_t(0));
}

TEST(phy_hulls_match_the_model_and_are_convex) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    gamefs::GameFS fs;
    CHECK(mount(fs));
    for (const char* name : {"models/props/cs_office/vending_machine.mdl", "models/props_vehicles/bus01_2.mdl"}) {
        phy::Collision col;
        mdl::Model md;
        std::string err;
        CHECK(phy::load(fs, name, &col, &err));
        CHECK(mdl::load(fs, name, &md, &err));
        vmf::Bounds hb, mb;
        for (const phy::Hull& h : col.hulls) {
            std::vector<phy::Plane> planes;
            CHECK(phy::hull_planes(h.points, h.tris, planes));
            for (const vmf::Vec3& p : h.points) hb.add(p);
        }
        for (const mdl::Vertex& v : md.verts) mb.add(v.pos);
        std::printf("  %s: %zu hulls, hull (%.0f %.0f %.0f)-(%.0f %.0f %.0f), mesh (%.0f %.0f %.0f)-(%.0f %.0f %.0f)\n", name,
                    col.hulls.size(), hb.lo.x, hb.lo.y, hb.lo.z, hb.hi.x, hb.hi.y, hb.hi.z, mb.lo.x, mb.lo.y, mb.lo.z, mb.hi.x, mb.hi.y, mb.hi.z);
        // Same axes and units as the render mesh: bounds agree within a few inches (top within 10).
        CHECK_NEAR(hb.lo.x, mb.lo.x, 6.0); CHECK_NEAR(hb.hi.x, mb.hi.x, 6.0);
        CHECK_NEAR(hb.lo.y, mb.lo.y, 6.0); CHECK_NEAR(hb.hi.y, mb.hi.y, 6.0);
        CHECK_NEAR(hb.lo.z, mb.lo.z, 6.0); CHECK_NEAR(hb.hi.z, mb.hi.z, 10.0);  // roof details are not collidable
    }
    std::vector<uint8_t> junk(256, 7);
    phy::Collision col;
    std::string err;
    CHECK(!phy::parse(junk, &col, &err));
}

TEST(vertical_top_of_a_box) {
    std::vector<phy::Plane> box = {{{1, 0, 0}, 10}, {{-1, 0, 0}, 10}, {{0, 1, 0}, 10}, {{0, -1, 0}, 10}, {{0, 0, 1}, 5}, {{0, 0, -1}, 3}};
    CHECK_NEAR(props::vertical_top(box, 0, 0), 5.0, 1e-9);
    CHECK(props::vertical_top(box, 20, 0) < -1e299);  // line misses the box
}

// v0.62.9: an awake physics prop falls, tips over and lies down; one asleep (spawnflag 1) or
// held by motiondisabled (8) stays where the map has it.
TEST(physics_props_settle_onto_the_ground) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    gamefs::GameFS fs;
    CHECK(mount(fs));
    struct Case { const char* model; const char* angles; const char* flags; double height; bool falls; double top; };
    const Case cases[] = {{"models/props_debris/paintbucket01.mdl", "0 30 0", "0", 5, true, 0},
                          {"models/props_debris/paintbucket01.mdl", "0 30 0", "0", 100, true, 0},
                          {"models/props_debris/paintbucket01.mdl", "0 30 0", "1", 100, false, 0},
                          {"models/props_junk/cinderblock01a.mdl", "0 260 -39", "260", 42, true, 12},  // c8m1's: 12 x 12 x 24, lying flat
                          {"models/props_junk/cinderblock01a.mdl", "0 260 -39", "8", 42, false, 0}};
    for (const Case& c : cases) {
        vmf::Map map;
        vmf::Entity e;
        e.classname = "prop_physics";
        e.keys = {{"classname", "prop_physics"}, {"model", c.model}, {"angles", c.angles}, {"spawnflags", c.flags}};
        e.origin = vmf::Vec3{0, 0, c.height};
        map.entities.push_back(e);
        props::Options po;
        settle::World solids;
        solids.add({{{0, 0, 1}, 0}, {{0, 0, -1}, 64}, {{1, 0, 0}, 500}, {{-1, 0, 0}, 500}, {{0, 1, 0}, 500}, {{0, -1, 0}, 500}});
        po.solids = &solids;
        mesh::Mesh m;
        props::Stats st;
        props::add_props(map, fs, po, m, st);
        double bottom = 1e30, top = -1e30;
        for (const vmf::Vec3& v : m.verts) {
            bottom = std::min(bottom, v.z);
            top = std::max(top, v.z);
        }
        std::printf("  %s at %.0f, flags %s: settled %zu, from %.2f to %.2f\n", c.model, c.height, c.flags, st.settled, bottom, top);
        CHECK_EQ(st.placed, size_t(1));
        CHECK_EQ(st.settled, size_t(c.falls ? 1 : 0));
        if (c.falls) CHECK(std::fabs(bottom) < 0.6);
        else CHECK(bottom > 20);
        if (c.top > 0) CHECK(top < c.top);
    }
}

// Task 12c hardware report: colour streaks on baked props. .vhv colours are a stream for the
// VTX hardware vertex order, so they must be read per triangle corner; corners sharing position
// and normal (texture seams) then get identical colours.
TEST(baked_prop_lighting_is_aligned_per_corner) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    gamefs::GameFS fs;
    CHECK(mount(fs));
    const bsp::Map bm = bsp::load(std::string(L4D2_GAME_DIR) + "/left4dead2/maps/c2m1_highway.bsp");
    std::string err;
    CHECK(fs.add_pakfile(bm.pakfile, "pak", &err));
    vmf::Bounds b;
    b.lo = {8700, 5800, -1500};
    b.hi = {12700, 9900, 1000};
    proplight::Lighting L(bm, fs, b);
    const vmf::Map map = bsp::entity_map(bm);
    size_t props = 0, pairs = 0;
    double diff = 0;
    for (const vmf::Entity& e : map.entities) {
        if (e.classname != "prop_static" || !e.origin || !b.contains(*e.origin)) continue;
        const std::string model(e.get("model"));
        mdl::Model md;
        if (!mdl::load(fs, model, &md, &err)) continue;
        double ang[3] = {0, 0, 0};
        std::sscanf(std::string(e.get("angles")).c_str(), "%lf %lf %lf", &ang[0], &ang[1], &ang[2]);
        double m[3][3];
        props::angle_matrix(ang[0], ang[1], ang[2], m);
        std::vector<std::vector<std::array<float, 3>>> lin;
        const size_t before = L.baked;
        L.vertex_light(e.classname, model, *e.origin, m, *e.origin, md, lin);
        if (L.baked == before) continue;
        ++props;
        std::map<std::tuple<long, long, long, long, long, long>, std::array<float, 3>> seen;
        for (size_t mi = 0; mi < md.meshes.size(); ++mi)
            for (size_t k = 0; k < md.meshes[mi].tris.size(); ++k) {
                const mdl::Vertex& v = md.verts[md.meshes[mi].tris[k]];
                const auto key = std::make_tuple(std::lround(v.pos.x * 8), std::lround(v.pos.y * 8), std::lround(v.pos.z * 8),
                                                 std::lround(v.normal.x * 20), std::lround(v.normal.y * 20), std::lround(v.normal.z * 20));
                auto it = seen.find(key);
                if (it == seen.end()) { seen.emplace(key, lin[mi][k]); continue; }
                for (int ch = 0; ch < 3; ++ch) diff += std::fabs(it->second[size_t(ch)] - lin[mi][k][size_t(ch)]);
                ++pairs;
            }
    }
    std::printf("  %zu baked props, %zu shared corners, mean colour difference %.5f\n", props, pairs, pairs ? diff / double(pairs) : 0.0);
    CHECK(props >= 40);
    CHECK(pairs > 1000);
    CHECK(diff / double(pairs) < 0.001);
}

TEST_MAIN()

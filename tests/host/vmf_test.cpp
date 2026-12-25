// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "test.h"
#include "vmf.h"
#include "vmf_stats.h"

#ifndef TEST_DATA_DIR
#error "TEST_DATA_DIR must be defined"
#endif

static const std::string kCube = std::string(TEST_DATA_DIR) + "/cube.vmf";

TEST(number_helpers) {
    vmf::Vec3 v;
    CHECK(vmf::parse_vec3("1 -2.5 3e2", v));
    CHECK_NEAR(v.y, -2.5, 1e-12);
    CHECK_NEAR(v.z, 300.0, 1e-12);
    CHECK(vmf::parse_vec3("[10192 11744 -3352]", v));
    CHECK_NEAR(v.x, 10192.0, 1e-12);
    CHECK(!vmf::parse_vec3("1 2", v));
    CHECK(!vmf::parse_vec3("1 2 x", v));

    std::array<vmf::Vec3, 3> p;
    CHECK(vmf::parse_plane("(-2360 -3513.8799 984) (-2360 -3513.8799 -0) (-2360 -3481.8799 -0)", p));
    CHECK_NEAR(p[0].y, -3513.8799, 1e-9);
    CHECK_NEAR(p[2].y, -3481.8799, 1e-9);
    CHECK(!vmf::parse_plane("(0 0 0) (1 1 1)", p));

    vmf::TexAxis a;
    CHECK(vmf::parse_tex_axis("[0 -1 0 12.5] 0.25", a));
    CHECK_NEAR(a.axis.y, -1.0, 1e-12);
    CHECK_NEAR(a.offset, 12.5, 1e-12);
    CHECK_NEAR(a.scale, 0.25, 1e-12);
    CHECK(vmf::parse_tex_axis("[+1 0 0 0] 0.25", a));

    CHECK(vmf::is_tool_material("TOOLS/TOOLSNODRAW"));
    CHECK(vmf::is_tool_material("tools/toolsclip"));
    CHECK(!vmf::is_tool_material("tool/x"));
    CHECK(!vmf::is_tool_material("concrete/tools"));
}

TEST(loads_cube_fixture) {
    vmf::Map m = vmf::load_file(kCube);
    CHECK_EQ(m.warnings.size(), size_t(0));
    for (const auto& w : m.warnings) std::printf("  warning: %s\n", w.c_str());
    CHECK_EQ(m.world_get("skyname"), std::string_view("sky_test"));
    CHECK_EQ(m.world_solids.size(), size_t(2));
    CHECK_EQ(m.entities.size(), size_t(3));

    const vmf::Solid& cube = m.world_solids[0];
    CHECK_EQ(cube.id, int64_t(2));
    CHECK_EQ(cube.sides.size(), size_t(6));
    CHECK_EQ(cube.sides[0].material, std::string("DEV/DEV_MEASUREGENERIC01"));
    CHECK_NEAR(cube.sides[0].plane[1].x, 128.0, 1e-12);
    CHECK_NEAR(cube.sides[0].uaxis.scale, 0.25, 1e-12);
    CHECK_NEAR(cube.sides[0].vaxis.axis.y, -1.0, 1e-12);
    CHECK(!cube.sides[0].disp.has_value());

    vmf::Vec3 c = vmf::solid_centroid(cube);
    // Average of the 18 plane points, which is NOT the geometric centre in general
    // (it depends on which 3 points Hammer wrote per side). Hand-computed sums: 1152, 1024, 1152.
    CHECK_NEAR(c.x, 1152.0 / 18.0, 1e-9);
    CHECK_NEAR(c.y, 1024.0 / 18.0, 1e-9);
    CHECK_NEAR(c.z, 1152.0 / 18.0, 1e-9);
}

TEST(loads_displacement) {
    vmf::Map m = vmf::load_file(kCube);
    const vmf::Side& top = m.world_solids[1].sides[0];
    CHECK(top.disp.has_value());
    const vmf::DispInfo& d = *top.disp;
    CHECK_EQ(d.power, 2);
    CHECK_EQ(d.grid_size(), 5);
    CHECK_EQ(d.normals.size(), size_t(25));
    CHECK_EQ(d.distances.size(), size_t(25));
    CHECK_NEAR(d.start_position.x, 512.0, 1e-12);
    CHECK_NEAR(d.distances[2 * 5 + 2], 16.0f, 1e-6);  // centre vertex
    CHECK_NEAR(d.distances[1 * 5 + 2], 8.0f, 1e-6);
    CHECK_NEAR(d.alphas[12], 255.0f, 1e-6);
    CHECK_NEAR(d.normals[7].z, 1.0, 1e-12);
    CHECK(!m.world_solids[1].sides[1].disp.has_value());
}

TEST(loads_entities) {
    vmf::Map m = vmf::load_file(kCube);
    const vmf::Entity& det = m.entities[0];
    CHECK_EQ(det.classname, std::string("func_detail"));
    CHECK_EQ(det.solids.size(), size_t(1));
    CHECK_EQ(det.solids[0].sides.size(), size_t(4));
    CHECK(!det.origin.has_value());

    const vmf::Entity& prop = m.entities[1];
    CHECK_EQ(prop.get("model"), std::string_view("models/props/test_crate.mdl"));
    CHECK_EQ(prop.get("MODEL"), std::string_view("models/props/test_crate.mdl"));
    CHECK(prop.origin.has_value());
    CHECK_NEAR(prop.origin->y, 64.0, 1e-12);
}

TEST(stats_on_fixture) {
    vmf::Map m = vmf::load_file(kCube);
    vmf::MapStats s = vmf::compute_stats(m);
    CHECK_EQ(s.world_solids, size_t(2));
    CHECK_EQ(s.world_sides, size_t(12));
    CHECK_EQ(s.world_displacements, size_t(1));
    CHECK_EQ(s.world_disp_powers[2], size_t(1));
    CHECK_EQ(s.entity_solids, size_t(1));
    CHECK_EQ(s.entities, size_t(3));
    CHECK_EQ(s.models.size(), size_t(1));
    CHECK_EQ(s.total_sides, size_t(16));
    CHECK_EQ(s.tool_sides, size_t(6));
    CHECK_EQ(s.materials.size(), size_t(3));  // dev/... (case-folded), tools/toolsnodraw, nature/...
    CHECK_EQ(s.materials["dev/dev_measuregeneric01"], size_t(9));
    CHECK_NEAR(s.world_bounds.hi.x, 576.0, 1e-12);
    CHECK_NEAR(s.world_bounds.lo.z, 0.0, 1e-12);
}

TEST(region_filter) {
    vmf::Map m = vmf::load_file(kCube);
    vmf::Bounds box;
    box.lo = {-10, -10, -10};
    box.hi = {200, 200, 200};
    vmf::RegionStats r = vmf::compute_region(m, box);
    CHECK_EQ(r.solids, size_t(1));        // only the cube
    CHECK_EQ(r.visible_sides, size_t(5)); // 6 sides minus one nodraw
    CHECK_EQ(r.props, size_t(1));
    CHECK_EQ(r.materials.size(), size_t(1));

    box.hi = {2000, 2000, 2000};
    r = vmf::compute_region(m, box);
    CHECK_EQ(r.solids, size_t(3));
    CHECK_EQ(r.solids_by_owner["func_detail"], size_t(1));
    CHECK_EQ(r.displacement_sides, size_t(1));
}

TEST(malformed_numbers_become_warnings) {
    kv::Document d = kv::parse(
        "world { solid { \"id\" \"x\" side { \"id\" \"1\" \"plane\" \"(0 0) (1 1 1) (2 2 2)\" "
        "\"material\" \"a\" \"uaxis\" \"bad\" } } }");
    vmf::Map m = vmf::load(d);
    CHECK_EQ(m.world_solids.size(), size_t(1));
    CHECK(m.warnings.size() >= 3);  // bad id, bad plane, bad uaxis (+ fewer than 4 sides)
}

TEST_MAIN()

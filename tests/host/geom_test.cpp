#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "geom.h"
#include "mesh.h"
#include "preview.h"
#include "test.h"

#ifndef TEST_DATA_DIR
#error "TEST_DATA_DIR must be defined"
#endif
#ifndef TEST_TMP_DIR
#error "TEST_TMP_DIR must be defined"
#endif

using geom::cross;
using geom::dot;
using geom::length;
using geom::normalize;
using vmf::Vec3;

namespace {

// Makes a VMF side whose plane has outward normal `n` through point `p`, following the
// Hammer convention outward = cross(p2 - p0, p1 - p0).
vmf::Side side_from(const Vec3& n_in, const Vec3& p) {
    const Vec3 n = normalize(n_in);
    Vec3 ref = std::fabs(n.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
    const Vec3 u = normalize(cross(ref, n));
    const Vec3 v = cross(u, n);  // cross(v, u) == n
    vmf::Side s;
    s.plane = {p, p + u * 64.0, p + v * 64.0};
    s.material = "dev/test";
    return s;
}

Vec3 rotate(const Vec3& v, double yaw_deg, double pitch_deg) {
    const double y = yaw_deg * M_PI / 180, p = pitch_deg * M_PI / 180;
    const Vec3 a{v.x, v.y * std::cos(p) - v.z * std::sin(p), v.y * std::sin(p) + v.z * std::cos(p)};  // about X
    return {a.x * std::cos(y) - a.y * std::sin(y), a.x * std::sin(y) + a.y * std::cos(y), a.z};      // about Z
}

// Axis-aligned box of half-size h around c, optionally rotated about its centre.
vmf::Solid box(const Vec3& c, const Vec3& h, double yaw = 0, double pitch = 0) {
    vmf::Solid s;
    s.id = 1;
    const Vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const double half[3] = {h.x, h.y, h.z};
    int id = 1;
    for (int a = 0; a < 3; ++a)
        for (double sign : {1.0, -1.0}) {
            const Vec3 n = rotate(axes[a] * sign, yaw, pitch);
            vmf::Side sd = side_from(n, c + n * half[a]);
            sd.id = id++;
            s.sides.push_back(sd);
        }
    return s;
}

std::string slurp(const std::string& p) {
    std::ifstream f(p);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

}  // namespace

TEST(plane_convention_matches_hammer) {
    geom::Plane p;
    // Top face of the fixture cube (z = 128, brush below it): outward is +Z.
    CHECK(geom::plane_from_points({Vec3{0, 128, 128}, Vec3{128, 128, 128}, Vec3{128, 0, 128}}, p));
    CHECK_NEAR(p.n.z, 1.0, 1e-12);
    CHECK_NEAR(p.d, 128.0, 1e-9);
    // First side of c1m4_atrium_d.vmf solid 2 (x = -2360 face of a brush spanning x -2360..-2328).
    CHECK(geom::plane_from_points({Vec3{-2360, -3513.8799, 984}, Vec3{-2360, -3513.8799, 0}, Vec3{-2360, -3481.8799, 0}}, p));
    CHECK_NEAR(p.n.x, -1.0, 1e-12);
    CHECK_NEAR(p.d, 2360.0, 1e-9);
    CHECK(!geom::plane_from_points({Vec3{0, 0, 0}, Vec3{1, 1, 1}, Vec3{2, 2, 2}}, p));  // collinear
}

TEST(base_winding_is_ccw_around_normal) {
    for (const Vec3& n : {Vec3{0, 0, 1}, Vec3{0, 0, -1}, Vec3{1, 0, 0}, Vec3{0, -1, 0}, normalize(Vec3{1, 2, -3})}) {
        geom::Plane p{n, 10};
        geom::Winding w = geom::base_winding(p, 100);
        CHECK_EQ(w.size(), size_t(4));
        CHECK(dot(geom::polygon_normal(w), n) > 0.999);
        for (const Vec3& v : w) CHECK_NEAR(p.distance(v), 0.0, 1e-9);
    }
}

TEST(clip_winding_halves_a_square) {
    geom::Winding w = geom::base_winding(geom::Plane{{0, 0, 1}, 0}, 10);  // 20x20 square at z=0
    geom::clip_winding(w, geom::Plane{{1, 0, 0}, 0}, 0.01);              // keep x <= 0
    CHECK_NEAR(geom::polygon_area(w), 200.0, 1e-9);
    for (const Vec3& v : w) CHECK(v.x <= 1e-9);
    geom::clip_winding(w, geom::Plane{{-1, 0, 0}, 20}, 0.01);  // keep x >= -20: no-op
    CHECK_NEAR(geom::polygon_area(w), 200.0, 1e-9);
    geom::clip_winding(w, geom::Plane{{-1, 0, 0}, -5}, 0.01);  // keep x >= 5: removes all
    CHECK(w.empty());
}

TEST(fixture_cube_polygonizes_exactly) {
    vmf::Map m = vmf::load_file(std::string(TEST_DATA_DIR) + "/cube.vmf");
    geom::BrushPolys b = geom::build_brush(m.world_solids[0]);
    CHECK(b.ok);
    CHECK_EQ(b.faces.size(), size_t(6));
    CHECK_EQ(b.redundant_sides, 0);
    CHECK_NEAR(geom::brush_volume(b), 128.0 * 128.0 * 128.0, 1e-6);
    CHECK_EQ(geom::count_open_edges(b, 0.05), size_t(0));
    for (const geom::Face& f : b.faces) {
        CHECK_EQ(f.verts.size(), size_t(4));
        CHECK_NEAR(geom::polygon_area(f.verts), 128.0 * 128.0, 1e-6);
        CHECK(dot(geom::polygon_normal(f.verts), f.plane.n) > 0.9999);  // CCW seen from outside
        for (const Vec3& v : f.verts) {
            CHECK(v.x >= -1e-9 && v.x <= 128 + 1e-9);
            CHECK(v.y >= -1e-9 && v.y <= 128 + 1e-9);
            CHECK(v.z >= -1e-9 && v.z <= 128 + 1e-9);
        }
    }
}

TEST(fixture_unbounded_brush_is_rejected) {
    vmf::Map m = vmf::load_file(std::string(TEST_DATA_DIR) + "/cube.vmf");
    geom::BrushPolys b = geom::build_brush(m.entities[0].solids[0]);  // 4-sided func_detail
    CHECK(!b.ok);
    CHECK(!b.error.empty());
}

TEST(rotated_boxes_keep_volume_and_closure) {
    for (double yaw : {0.0, 17.0, 45.0, 133.0})
        for (double pitch : {0.0, 23.0, 60.0}) {
            geom::BrushPolys b = geom::build_brush(box({1000, -2000, 300}, {64, 32, 16}, yaw, pitch));
            CHECK(b.ok);
            CHECK_EQ(b.faces.size(), size_t(6));
            CHECK_NEAR(geom::brush_volume(b), 128.0 * 64.0 * 32.0, 1e-3);
        }
}

TEST(wedge_and_redundant_planes) {
    // Unit box with one corner cut by a diagonal plane -> 7 faces, volume = box - corner prism.
    vmf::Solid s = box({0, 0, 0}, {64, 64, 64});
    s.sides.push_back(side_from({1, 1, 0}, {32, 32, 0}));  // cuts the +x+y edge
    geom::BrushPolys b = geom::build_brush(s);
    CHECK(b.ok);
    CHECK_EQ(b.faces.size(), size_t(7));
    // Removed prism: right triangle with legs 64 (from x+y=64 to the corner (64,64)) x height 128.
    CHECK_NEAR(geom::brush_volume(b), 128.0 * 128.0 * 128.0 - 0.5 * 64 * 64 * 128, 1e-3);

    // A plane entirely outside the brush clips nothing and yields no face.
    vmf::Solid s2 = box({0, 0, 0}, {64, 64, 64});
    s2.sides.push_back(side_from({1, 0, 0}, {500, 0, 0}));
    geom::BrushPolys b2 = geom::build_brush(s2);
    CHECK(b2.ok);
    CHECK_EQ(b2.faces.size(), size_t(6));
    CHECK_EQ(b2.redundant_sides, 1);

    // An exact duplicate side contributes one face only.
    vmf::Solid s3 = box({0, 0, 0}, {64, 64, 64});
    s3.sides.push_back(s3.sides[0]);
    geom::BrushPolys b3 = geom::build_brush(s3);
    CHECK(b3.ok);
    CHECK_EQ(b3.faces.size(), size_t(6));
}

TEST(mesh_build_on_fixture) {
    vmf::Map m = vmf::load_file(std::string(TEST_DATA_DIR) + "/cube.vmf");
    mesh::BuildStats st;
    mesh::Mesh me = mesh::build(m, {}, st);
    CHECK_EQ(st.brushes, size_t(3));
    CHECK_EQ(st.brushes_failed, size_t(1));       // the deliberately unbounded func_detail
    CHECK_EQ(st.faces, size_t(6));                // 5 cube faces + 1 displacement base
    CHECK_EQ(st.tool_faces_skipped, size_t(6));   // 1 cube nodraw + 5 nodraw on the disp brush
    CHECK_EQ(st.displacement_faces, size_t(1));
    CHECK_EQ(me.verts.size(), size_t(8 + 4));     // welded: 8 cube corners + disp top quad
    CHECK_EQ(me.materials.size(), size_t(2));

    mesh::BuildOptions with_tools;
    with_tools.include_tools = true;
    mesh::BuildStats st2;
    mesh::Mesh me2 = mesh::build(m, with_tools, st2);
    CHECK_EQ(st2.faces, size_t(12));
    CHECK_EQ(me2.verts.size(), size_t(16));
}

TEST(obj_export_roundtrip_counts_and_axes) {
    vmf::Map m = vmf::load_file(std::string(TEST_DATA_DIR) + "/cube.vmf");
    mesh::BuildStats st;
    mesh::Mesh me = mesh::build(m, {}, st);
    const std::string path = std::string(TEST_TMP_DIR) + "/geom_test_cube.obj";
    mesh::ObjOptions o;
    o.scale = 1.0;
    std::string err;
    CHECK(mesh::write_obj(me, path, o, &err));
    const std::string obj = slurp(path);
    size_t v = 0, f = 0;
    std::istringstream in(obj);
    std::string line;
    bool saw_corner = false;
    while (std::getline(in, line)) {
        if (line.rfind("v ", 0) == 0) {
            ++v;
            // Source (128, 128, 0) -> Y-up OBJ (128, 0, -128)
            if (line == "v 128.000000 0.000000 -128.000000") saw_corner = true;
        }
        if (line.rfind("f ", 0) == 0) ++f;
    }
    CHECK_EQ(v, me.verts.size());
    CHECK_EQ(f, me.faces.size());
    CHECK(saw_corner);
    CHECK(obj.find("mtllib geom_test_cube.mtl") != std::string::npos);
    CHECK(obj.find("g displacement_base") != std::string::npos);
    const std::string mtl = slurp(std::string(TEST_TMP_DIR) + "/geom_test_cube.mtl");
    CHECK(mtl.find("newmtl dev/dev_measuregeneric01") != std::string::npos);
}

TEST(png_checksums_and_file) {
    const char* iend = "IEND";
    CHECK_EQ(preview::crc32(reinterpret_cast<const uint8_t*>(iend), 4), uint32_t(0xAE426082u));
    const char* wiki = "Wikipedia";
    CHECK_EQ(preview::adler32(reinterpret_cast<const uint8_t*>(wiki), 9), uint32_t(0x11E60398u));

    preview::Image img;
    img.w = 300;  // > 65535 raw bytes -> multiple stored deflate blocks
    img.h = 100;
    img.rgb.assign(300 * 100 * 3, 200);
    const std::string path = std::string(TEST_TMP_DIR) + "/geom_test.png";
    std::string err;
    CHECK(preview::write_png(img, path, &err));
    const std::string png = slurp(path);
    CHECK(png.size() > 90000);
    CHECK(png.compare(0, 8, std::string("\x89PNG\r\n\x1a\n", 8)) == 0);
}

TEST(preview_renders_cube_from_inside_and_outside) {
    vmf::Map m = vmf::load_file(std::string(TEST_DATA_DIR) + "/cube.vmf");
    mesh::BuildStats st;
    mesh::Mesh me = mesh::build(m, {}, st);

    preview::Camera outside;  // iso: sees the top and two sides of the cube
    preview::RenderStats rs;
    preview::Image a = preview::render(me, outside, 200, 120, &rs);
    CHECK(rs.faces_drawn >= 2);
    CHECK(rs.pixels_written > 1000);

    // Camera inside the cube looking along -X: outward-facing walls are all back faces and
    // nothing else lies in that direction. (Looking +X would correctly see the displacement
    // brush's top face at x=512 through the culled wall.)
    preview::Camera inside;
    inside.mode = preview::Camera::Mode::Perspective;
    inside.eye = {64, 64, 64};
    inside.yaw_deg = 180;
    inside.pitch_deg = 0;
    preview::RenderStats rs2;
    preview::render(me, inside, 200, 120, &rs2);
    CHECK_EQ(rs2.faces_drawn, size_t(0));

    inside.yaw_deg = 0;  // and the +X case: exactly the displacement top face
    preview::RenderStats rs3;
    preview::render(me, inside, 200, 120, &rs3);
    CHECK_EQ(rs3.faces_drawn, size_t(1));
}

TEST_MAIN()

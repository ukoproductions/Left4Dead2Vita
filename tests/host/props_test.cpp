// Studio model reader (mdl.h) and prop placement (props.h).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "geom.h"
#include "mdl.h"
#include "props.h"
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
    vmf::Map map = vmf::load_file(std::string(VMF_DIR) + "/c1m4_atrium_d.vmf");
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

TEST_MAIN()

// Collision traces and player movement (source/game) on synthetic worlds built through the
// real converter path (VMF text -> vmapw::build_vmap -> vmapfmt::parse_vmap -> coll::World),
// plus walking on the converted c1m1 rooftop and c2m1 terrain when the game is installed.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

#include "bsp.h"
#include "collision.h"
#include "mesh.h"
#include "movement.h"
#include "test.h"
#include "vmap_reader.h"
#include "vmap_writer.h"
#include "vmf.h"

#ifndef VMF_DIR
#error "VMF_DIR must be defined"
#endif
#ifndef L4D2_GAME_DIR
#error "L4D2_GAME_DIR must be defined"
#endif

namespace {

// Axis-aligned box as a VMF solid, plane points in Hammer order (outward = (p2-p0) x (p1-p0)).
std::string box(int id, double x0, double y0, double z0, double x1, double y1, double z1, const char* mat = "dev/dev_measuregeneric01") {
    std::ostringstream o;
    auto side = [&](int sid, double ax, double ay, double az, double bx, double by, double bz, double cx, double cy, double cz) {
        o << "side { \"id\" \"" << sid << "\" \"plane\" \"(" << ax << " " << ay << " " << az << ") (" << bx << " " << by << " " << bz
          << ") (" << cx << " " << cy << " " << cz << ")\" \"material\" \"" << mat
          << "\" \"uaxis\" \"[1 0 0 0] 0.25\" \"vaxis\" \"[0 -1 0 0] 0.25\" }\n";
    };
    o << "solid { \"id\" \"" << id << "\"\n";
    side(id * 10 + 1, x0, y1, z1, x1, y1, z1, x1, y0, z1);  // top    (+Z)
    side(id * 10 + 2, x0, y0, z0, x1, y0, z0, x1, y1, z0);  // bottom (-Z)
    side(id * 10 + 3, x0, y1, z1, x0, y0, z1, x0, y0, z0);  // -X
    side(id * 10 + 4, x1, y1, z0, x1, y0, z0, x1, y0, z1);  // +X
    side(id * 10 + 5, x1, y1, z1, x0, y1, z1, x0, y1, z0);  // +Y
    side(id * 10 + 6, x1, y0, z0, x0, y0, z0, x0, y0, z1);  // -Y
    o << "}\n";
    return o.str();
}

struct TestWorld {
    std::vector<uint32_t> buf;  // 4-byte aligned .vmap bytes
    size_t size = 0;
    vmapfmt::VmapView view;
    coll::World world;
};

bool build_world(const std::string& vmf_text, TestWorld& tw) {
    kv::Document doc = kv::parse(vmf_text);
    vmf::Map map = vmf::load(doc);
    mesh::BuildStats bs;
    mesh::Mesh me = mesh::build(map, {}, bs);
    mesh::compute_uvs(me, {});
    vmapw::Input in;
    in.mesh = &me;
    in.map = &map;
    std::vector<uint8_t> bytes;
    vmapw::Stats st;
    if (!vmapw::build_vmap(in, {}, bytes, &st, nullptr)) return false;
    tw.buf.assign((bytes.size() + 3) / 4, 0);
    std::memcpy(tw.buf.data(), bytes.data(), bytes.size());
    tw.size = bytes.size();
    const char* err = nullptr;
    if (!vmapfmt::parse_vmap(tw.buf.data(), tw.size, &tw.view, &err)) return false;
    tw.world.init(tw.view);
    return true;
}

// Floor 2048x2048 at z=0, a 16-unit step at x 100..200, a 24-unit block at x 300..400 (both
// spanning y -100..100), and a tall wall at x 600..632.
std::string steps_vmf() {
    std::string s = "world { \"id\" \"1\" \"classname\" \"worldspawn\"\n";
    s += box(2, -1024, -1024, -64, 1024, 1024, 0);
    s += box(3, 100, -100, 0, 200, 100, 16);
    s += box(4, 300, -100, 0, 400, 100, 24);
    s += box(5, 600, -1024, 0, 632, 1024, 512);
    s += box(6, -300, -300, 0, -200, -200, 64, "tools/toolsplayerclip");
    s += "}\n";
    return s;
}

const float kZero[3] = {0, 0, 0};
const float kHullMin[3] = {-16, -16, 0};
const float kHullMax[3] = {16, 16, 71};

}  // namespace

TEST(trace_point_and_box_against_floor) {
    TestWorld tw;
    CHECK(build_world(steps_vmf(), tw));
    CHECK_EQ(tw.world.brush_count(), 5u);
    coll::Trace tr;
    const float a[3] = {0, 0, 100}, b[3] = {0, 0, -100};
    tw.world.trace(a, b, kZero, kZero, vmapfmt::MASK_PLAYERSOLID, &tr);
    CHECK(tr.fraction < 1.f);
    CHECK_NEAR(tr.end[2], 0.f, 0.05f);          // stops at the floor, a hair above
    CHECK(tr.end[2] >= 0.f);
    CHECK_NEAR(tr.normal[2], 1.f, 1e-6f);
    CHECK_EQ(tr.contents, uint32_t(vmapfmt::CONTENTS_SOLID));
    // Box (feet origin) falling onto the 16-unit step lands on its top.
    const float c[3] = {150, 0, 200}, d[3] = {150, 0, -10};
    tw.world.trace(c, d, kHullMin, kHullMax, vmapfmt::MASK_PLAYERSOLID, &tr);
    CHECK_NEAR(tr.end[2], 16.f, 0.05f);
    // Horizontal box sweep into the wall stops one half-width (16) before it.
    const float e[3] = {500, 0, 10}, f[3] = {700, 0, 10};
    tw.world.trace(e, f, kHullMin, kHullMax, vmapfmt::MASK_PLAYERSOLID, &tr);
    CHECK_NEAR(tr.end[0], 600.f - 16.f, 0.05f);
    CHECK_NEAR(tr.normal[0], -1.f, 1e-6f);
    // Starting inside a solid is reported.
    const float g[3] = {150, 0, 5};
    tw.world.trace(g, g, kZero, kZero, vmapfmt::MASK_PLAYERSOLID, &tr);
    CHECK(tr.start_solid);
    CHECK(tr.all_solid);
    // Masks: the playerclip brush blocks players but not a SOLID-only trace.
    const float h[3] = {-250, -250, 200}, i[3] = {-250, -250, 1};
    tw.world.trace(h, i, kZero, kZero, vmapfmt::MASK_PLAYERSOLID, &tr);
    CHECK_NEAR(tr.end[2], 64.f, 0.05f);
    CHECK_EQ(tr.contents, uint32_t(vmapfmt::CONTENTS_PLAYERCLIP));
    tw.world.trace(h, i, kZero, kZero, vmapfmt::CONTENTS_SOLID, &tr);
    CHECK_EQ(tr.fraction, 1.f);
}

TEST(player_falls_lands_and_stays_on_ground) {
    TestWorld tw;
    CHECK(build_world(steps_vmf(), tw));
    move::Params p;
    move::State s;
    const float start[3] = {-500, 0, 300};
    move::spawn(s, start, tw.world, p);
    CHECK(!s.on_ground);
    move::Input in;
    for (int i = 0; i < 180; ++i) move::update(s, in, 1.f / 60.f, tw.world, p);  // 3 s
    CHECK(s.on_ground);
    CHECK_NEAR(s.pos[2], 0.f, 0.1f);
    CHECK_NEAR(s.pos[0], -500.f, 1e-3f);  // no drift
    // Free fall from 300 units takes sqrt(2*300/800) = 0.87 s; after 3 s we are at rest.
    CHECK_NEAR(s.vel[2], 0.f, 1e-3f);
}

TEST(walking_climbs_16_steps_but_not_24) {
    TestWorld tw;
    CHECK(build_world(steps_vmf(), tw));
    move::Params p;
    move::State s;
    const float start[3] = {0, 0, 1};
    move::spawn(s, start, tw.world, p);
    move::Input in;
    in.forward = 1;   // walk +X (yaw 0)
    float max_z = 0;
    for (int i = 0; i < 90; ++i) {
        move::update(s, in, 1.f / 60.f, tw.world, p);
        max_z = std::max(max_z, s.pos[2]);
    }
    // After 1.5 s we crossed the 16-unit step (x 100..200). (Acceleration from rest is slowed by
    // friction's 100 u/s minimum control speed, as in Source, so 1 s covers just under 200.)
    CHECK(max_z > 15.5f);
    CHECK(s.pos[0] > 200.f);
    // Keep walking: the 24-unit block at x=300 stops us at x = 300 - 16.
    for (int i = 0; i < 120; ++i) move::update(s, in, 1.f / 60.f, tw.world, p);
    CHECK_NEAR(s.pos[0], 300.f - 16.f, 0.1f);
    CHECK(s.on_ground);
    CHECK(s.pos[2] < 1.f);
    // Speed on flat ground converges to max_speed (sideways along the block face is free).
    in.forward = 0;
    in.right = -1;  // yaw 0: right = -Y, so -1 walks +Y
    for (int i = 0; i < 60; ++i) move::update(s, in, 1.f / 60.f, tw.world, p);
    CHECK_NEAR(std::sqrt(s.vel[0] * s.vel[0] + s.vel[1] * s.vel[1]), p.max_speed, 1.0f);
}

TEST(jump_reaches_expected_height_and_lands) {
    TestWorld tw;
    CHECK(build_world(steps_vmf(), tw));
    move::Params p;
    move::State s;
    const float start[3] = {-500, 500, 1};
    move::spawn(s, start, tw.world, p);
    move::Input in;
    move::update(s, in, 1.f / 60.f, tw.world, p);
    CHECK(s.on_ground);
    in.jump = true;
    move::update(s, in, 1.f / 60.f, tw.world, p);
    in.jump = false;
    float peak = 0;
    for (int i = 0; i < 120; ++i) {
        move::update(s, in, 1.f / 60.f, tw.world, p);
        peak = std::max(peak, s.pos[2]);
    }
    // v^2 / 2g = 300^2 / 1600 = 56.25
    CHECK_NEAR(peak, 56.25f, 2.0f);
    CHECK(s.on_ground);
}

TEST(wall_blocks_and_slides) {
    TestWorld tw;
    CHECK(build_world(steps_vmf(), tw));
    move::Params p;
    move::State s;
    const float start[3] = {500, -200, 1};
    move::spawn(s, start, tw.world, p);
    move::Input in;
    in.forward = 1;
    in.yaw_deg = 30;  // diagonal into the wall at x = 600: slides along +Y
    for (int i = 0; i < 120; ++i) move::update(s, in, 1.f / 60.f, tw.world, p);
    CHECK(s.pos[0] <= 600.f - 16.f + 0.05f);
    CHECK(s.pos[0] > 600.f - 16.f - 1.f);
    CHECK(s.pos[1] > 0.f);  // kept sliding sideways
}

// --- Real converted regions (needs the game install and the VMF submodule) ---
namespace {
bool have_game() { return std::filesystem::exists(std::string(L4D2_GAME_DIR) + "/left4dead2/maps/c1m1_hotel.bsp"); }

bool build_real(const char* vmf_file, const char* bsp_file, const vmf::Bounds& box_, TestWorld& tw, vmapw::Stats* st_out) {
    vmf::Map map = vmf::load_file(std::string(VMF_DIR) + "/" + vmf_file);
    bsp::Map bm = bsp::load(std::string(L4D2_GAME_DIR) + "/left4dead2/maps/" + bsp_file);
    mesh::BuildOptions bo;
    bo.bbox = box_;
    mesh::BuildStats bs;
    mesh::Mesh me = mesh::build(map, bo, bs);
    mesh::compute_uvs(me, {});
    vmapw::Input in;
    in.mesh = &me;
    in.map = &map;
    in.bsp = &bm;
    in.bbox = box_;
    std::vector<uint8_t> bytes;
    vmapw::Stats st;
    if (!vmapw::build_vmap(in, {}, bytes, &st, nullptr)) return false;
    if (st_out) *st_out = st;
    tw.buf.assign((bytes.size() + 3) / 4, 0);
    std::memcpy(tw.buf.data(), bytes.data(), bytes.size());
    tw.size = bytes.size();
    const char* err = nullptr;
    if (!vmapfmt::parse_vmap(tw.buf.data(), tw.size, &tw.view, &err)) return false;
    tw.world.init(tw.view);
    return true;
}
}  // namespace

TEST(rooftop_spawn_lands_and_walks_without_falling_through) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    vmf::Bounds b;
    b.lo = {0, 5000, 2780};
    b.hi = {1300, 6400, 3050};
    TestWorld tw;
    vmapw::Stats st;
    CHECK(build_real("c1m1_hotel_d.vmf", "c1m1_hotel.bsp", b, tw, &st));
    CHECK_EQ(st.coll_source, std::string("bsp"));
    std::printf("  rooftop collision: %zu brushes (%zu displacement prisms)\n", st.coll_brushes, st.coll_disp_tris);
    const vmapfmt::VmapHeader& h = *tw.view.header;
    move::Params p;
    move::State s;
    const float feet[3] = {h.spawn_origin[0], h.spawn_origin[1], h.spawn_origin[2] - p.eye_height};
    move::spawn(s, feet, tw.world, p);
    move::Input in;
    for (int i = 0; i < 60; ++i) move::update(s, in, 1.f / 60.f, tw.world, p);
    CHECK(s.on_ground);
    CHECK_NEAR(s.pos[2], 2848.f, 1.f);  // survivors stand on the z=2848 roof
    // Walk in eight directions for 2 s each; we must stay on the roof level (no falling through).
    for (int dir = 0; dir < 8; ++dir) {
        move::State w = s;
        in.forward = 1;
        in.yaw_deg = dir * 45.f;
        float min_z = 1e9f;
        for (int i = 0; i < 120; ++i) {
            move::update(w, in, 1.f / 60.f, tw.world, p);
            min_z = std::min(min_z, w.pos[2]);
        }
        CHECK(min_z > 2848.f - 40.f);  // roof is mostly flat; small dips (vents, gutters) allowed
        CHECK(!w.stuck);
    }
}

TEST(highway_terrain_walk_stays_on_displacements) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    vmf::Bounds b;
    b.lo = {8700, 5800, -1500};
    b.hi = {12700, 9900, 1000};
    TestWorld tw;
    vmapw::Stats st;
    CHECK(build_real("c2m1_highway_d.vmf", "c2m1_highway.bsp", b, tw, &st));
    std::printf("  highway collision: %zu brushes (%zu displacement prisms)\n", st.coll_brushes, st.coll_disp_tris);
    CHECK(st.coll_disp_tris > 1000);
    const vmapfmt::VmapHeader& h = *tw.view.header;
    move::Params p;
    move::State s;
    const float feet[3] = {h.spawn_origin[0], h.spawn_origin[1], h.spawn_origin[2] - p.eye_height + 8.f};
    move::spawn(s, feet, tw.world, p);
    move::Input in;
    for (int i = 0; i < 60; ++i) move::update(s, in, 1.f / 60.f, tw.world, p);
    CHECK(s.on_ground);
    // Walk 4 s in several directions; every frame, a point trace straight down from just above
    // the feet must find ground within a step's height (i.e. we never sink into the terrain).
    for (int dir = 0; dir < 4; ++dir) {
        move::State w = s;
        in.forward = 1;
        in.yaw_deg = h.spawn_yaw_deg + dir * 90.f;
        int grounded = 0, frames = 240, sunk = 0;
        for (int i = 0; i < frames; ++i) {
            move::update(w, in, 1.f / 60.f, tw.world, p);
            grounded += w.on_ground;
            coll::Trace tr;
            const float a[3] = {w.pos[0], w.pos[1], w.pos[2] + 1.f}, d[3] = {w.pos[0], w.pos[1], w.pos[2] - 64.f};
            tw.world.trace(a, d, kZero, kZero, vmapfmt::MASK_PLAYERSOLID, &tr);
            if (tr.start_solid) ++sunk;
        }
        std::printf("  dir %d: on ground %d/%d frames, sunk %d, end (%.0f %.0f %.0f)\n", dir, grounded, frames, sunk, w.pos[0], w.pos[1], w.pos[2]);
        CHECK_EQ(sunk, 0);
        CHECK(grounded > frames / 2);
    }
}

// Hardware report (task 9): an invisible wall at y ~7168 near x 10600..11100 on the highway.
// It is the map's own tools/toolsclip (PLAYERCLIP) brush; the viewer ignores clips by default.
TEST(highway_player_clip_blocks_only_with_clip_mask) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    vmf::Bounds b;
    b.lo = {8700, 5800, -1500};
    b.hi = {12700, 9900, 1000};
    TestWorld tw;
    CHECK(build_real("c2m1_highway_d.vmf", "c2m1_highway.bsp", b, tw, nullptr));
    move::Params p;
    const float a[3] = {10800, 7400, -440}, e[3] = {10800, 7000, -440};
    coll::Trace with, without;
    tw.world.trace(a, e, p.hull_mins, p.hull_maxs, vmapfmt::MASK_PLAYERSOLID, &with);
    tw.world.trace(a, e, p.hull_mins, p.hull_maxs, vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP, &without);
    std::printf("  with clips: fraction %.3f end y %.1f contents 0x%x; without: fraction %.3f contents 0x%x\n", with.fraction,
                with.end[1], with.contents, without.fraction, without.contents);
    CHECK(with.fraction < 1.f);
    CHECK((with.contents & vmapfmt::CONTENTS_PLAYERCLIP) != 0);
    CHECK(with.end[1] > 7160.f && with.end[1] < 7175.f);
    CHECK(without.fraction > with.fraction);
    CHECK((without.contents & vmapfmt::CONTENTS_PLAYERCLIP) == 0);
}

TEST_MAIN()

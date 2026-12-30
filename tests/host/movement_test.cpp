// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Collision traces and player movement (source/game) on synthetic worlds built through the
// real converter path (VMF text -> vmapw::build_vmap -> vmapfmt::parse_vmap -> coll::World),
// plus walking on the converted c1m1 rooftop and c2m1 terrain when the game is installed.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

#include "entities.h"
#include "box_map.h"
#include "bsp.h"
#include "bspmesh.h"
#include "collision.h"
#include "mesh.h"
#include "bot_ladder.h"
#include "movement.h"
#include "penetration.h"
#include "props.h"
#include "test.h"
#include "vmap_reader.h"
#include "vmap_writer.h"
#include "vmf.h"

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

bool build_world(const std::string& vmf_text, TestWorld& tw, const std::vector<props::CollisionHull>* hulls = nullptr) {
    kv::Document doc = kv::parse(vmf_text);
    vmf::Map map = vmf::load(doc);
    mesh::BuildStats bs;
    mesh::Mesh me = mesh::build(map, {}, bs);
    mesh::compute_uvs(me, {});
    vmapw::Input in;
    in.mesh = &me;
    in.map = &map;
    in.prop_hulls = hulls;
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

bool build_real(const char* bsp_file, const vmf::Bounds& box_, TestWorld& tw, vmapw::Stats* st_out, bool with_props = false,
                const vmf::Map** map_out = nullptr) {
    static vmf::Map keep;  // for map_out
    bsp::Map bm = bsp::load(std::string(L4D2_GAME_DIR) + "/left4dead2/maps/" + bsp_file);
    vmf::Map map = bsp::entity_map(bm);
    mesh::Mesh me;
    bspmesh::Options bo;
    bo.bbox = box_;
    bspmesh::Stats bs;
    bspmesh::add_faces(bm, bo, me, bs);
    std::vector<props::CollisionHull> hulls;
    if (with_props) {
        gamefs::GameFS fs;
        std::string err;
        if (!fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err)) return false;
        props::Options po;
        po.bbox = box_;
        props::Stats ps;
        props::add_props(map, fs, po, me, ps, &hulls);
    }
    mesh::compute_uvs(me, {});
    vmapw::Input in;
    in.prop_hulls = &hulls;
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
    if (map_out) {
        keep = std::move(map);
        *map_out = &keep;
    }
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
    CHECK(build_real("c1m1_hotel.bsp", b, tw, &st));
    CHECK_EQ(st.coll_source, std::string("bsp"));
    std::printf("  rooftop collision: %zu brushes (%zu displacement prisms)\n", st.coll_brushes, st.coll_disp_tris);
    const vmapfmt::VmapHeader& h = *tw.view.header;
    move::Params p;
    move::State s;
    const float feet[3] = {h.spawn_origin[0], h.spawn_origin[1], h.spawn_origin[2] - vmapfmt::kStartAboveFeet};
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
    CHECK(build_real("c2m1_highway.bsp", b, tw, &st));
    std::printf("  highway collision: %zu brushes (%zu displacement prisms)\n", st.coll_brushes, st.coll_disp_tris);
    CHECK(st.coll_disp_tris > 1000);
    const vmapfmt::VmapHeader& h = *tw.view.header;
    move::Params p;
    move::State s;
    const float feet[3] = {h.spawn_origin[0], h.spawn_origin[1], h.spawn_origin[2] - vmapfmt::kStartAboveFeet + 8.f};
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

// v0.63.3: line traces skip the cells and brushes the line cannot touch. On the highway's
// terrain, buildings and clips, with lines of every length (to brush corners too, where ties and
// grazes happen), every field of every result must be what the full box scan gives.
TEST(line_traces_match_the_full_scan) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    vmf::Bounds b;
    b.lo = {8700, 5800, -1500};
    b.hi = {12700, 9900, 1000};
    TestWorld tw;
    vmapw::Stats st;
    CHECK(build_real("c2m1_highway.bsp", b, tw, &st));
    const vmapfmt::VmapView& v = tw.view;
    const uint32_t nb = v.header->coll_brushes.count;
    uint32_t r = 12345;
    auto rnd = [&]() {
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        return r;
    };
    auto u = [&]() { return static_cast<float>(rnd() >> 8) / 16777216.f; };
    const uint32_t masks[3] = {vmapfmt::MASK_SOLID, vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE,
                               vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP};
    int differ = 0, hits = 0;
    for (int i = 0; i < 20000; ++i) {
        const vmapfmt::CollisionBrush& br = v.coll_brushes[rnd() % nb];
        float s[3], e[3];
        for (int a = 0; a < 3; ++a) s[a] = (br.bounds_min[a] + br.bounds_max[a]) * 0.5f;
        s[2] = br.bounds_max[2] + 8.f + 64.f * u();
        const float len = 8.f + 1500.f * u(), th = 6.2831853f * u(), ph = (u() - 0.6f) * 1.2f;
        e[0] = s[0] + len * cosf(th) * cosf(ph);
        e[1] = s[1] + len * sinf(th) * cosf(ph);
        e[2] = s[2] + len * sinf(ph);
        if (i % 4 == 3) {  // a corner of the next brush near the far end
            for (uint32_t k = 0, j = rnd() % nb; k < 4000; ++k, j = (j + 1) % nb) {
                const vmapfmt::CollisionBrush& c = v.coll_brushes[j];
                float d2 = 0;
                for (int a = 0; a < 3; ++a) d2 += (c.bounds_min[a] - e[a]) * (c.bounds_min[a] - e[a]);
                if (d2 > 200.f * 200.f) continue;
                for (int a = 0; a < 3; ++a) e[a] = ((rnd() & 1) ? c.bounds_min[a] : c.bounds_max[a]) + (u() - 0.5f) * 0.1f;
                break;
            }
        }
        coll::Trace fast, full;
        tw.world.set_reference_broadphase(false);
        tw.world.trace(s, e, kZero, kZero, masks[i % 3], &fast);
        tw.world.set_reference_broadphase(true);
        tw.world.trace(s, e, kZero, kZero, masks[i % 3], &full);
        hits += full.fraction < 1.f;
        if (memcmp(&fast.fraction, &full.fraction, sizeof fast.fraction) || memcmp(fast.end, full.end, sizeof fast.end) ||
            memcmp(fast.normal, full.normal, sizeof fast.normal) || fast.contents != full.contents || fast.brush != full.brush ||
            fast.model != full.model || fast.plane != full.plane || fast.start_solid != full.start_solid || fast.all_solid != full.all_solid)
            ++differ;
    }
    tw.world.set_reference_broadphase(false);
    std::printf("  20000 lines, %d hit something, %d differ\n", hits, differ);
    CHECK(hits > 2000);
    CHECK_EQ(differ, 0);
}

// v1.0.6: boxes of every size, standing still, going a few units or far (the flashlight's beam), in places the last sweep
// was at and in others, with models moved, hidden and passed through: every field is what the full scan gives.
TEST(box_traces_match_the_full_scan) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    vmf::Bounds b;
    b.lo = {8700, 5800, -1500};
    b.hi = {12700, 9900, 1000};
    TestWorld tw;
    vmapw::Stats st;
    CHECK(build_real("c2m1_highway.bsp", b, tw, &st));
    const vmapfmt::VmapView& v = tw.view;
    const uint32_t nb = v.header->coll_brushes.count;
    uint32_t r = 4321;
    auto u = [&]() {
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        return static_cast<float>(r >> 8) / 16777216.f;
    };
    const float bmn[3] = {9900, 7000, -1500}, bmx[3] = {10100, 7300, 1000};
    tw.world.add_box(bmn, bmx, vmapfmt::CONTENTS_SOLID, true);
    for (uint32_t m = 0; m < tw.world.model_count(); m += 3) {
        const float up[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 24};
        tw.world.set_model(m, up, true);
    }
    for (uint32_t m = 1; m < tw.world.model_count(); m += 5) tw.world.set_hidden(m, true);
    const uint32_t masks[4] = {vmapfmt::MASK_PLAYERSOLID, vmapfmt::MASK_SOLID, vmapfmt::MASK_NPCSOLID, vmapfmt::MASK_SHOT};
    int differ[3] = {0, 0, 0}, hits[3] = {0, 0, 0}, solid = 0;
    float s[3] = {0, 0, 0};
    for (int i = 0; i < 30000; ++i) {
        if (i % 6 == 0) {  // a new place; the five after it are near
            const vmapfmt::CollisionBrush& br = v.coll_brushes[static_cast<uint32_t>(u() * static_cast<float>(nb - 1))];
            for (int a = 0; a < 3; ++a) s[a] = br.bounds_min[a] + u() * (br.bounds_max[a] - br.bounds_min[a]);
            if (i % 4) s[2] = br.bounds_max[2] + (i % 12 == 0 ? 0.03f : 30.f * u());
        } else {
            for (int a = 0; a < 3; ++a) s[a] += 16.f * (u() - 0.5f);
        }
        const int kind = i % 13 == 0 ? 2 : i % 3 == 0 ? 0 : 1;  // still, near, far
        const float len = kind == 0 ? 0.f : kind == 1 ? 90.f * u() * u() : 1500.f * u(), th = 6.2831853f * u(), ph = (u() - 0.5f) * (i % 4 ? 0.8f : 3.1f);
        float e[3] = {s[0] + len * cosf(th) * cosf(ph), s[1] + len * sinf(th) * cosf(ph), s[2] + len * sinf(ph)};
        if (i % 7 == 0) e[0] = s[0], e[1] = s[1];
        const float half = i % 5 == 0 ? 1.5f : i % 5 == 1 ? 40.f * u() : 16.f, tall = i % 5 == 0 ? 1.5f : 71.f;
        const float mn[3] = {-half, -half, i % 5 == 0 ? -1.5f : 0.f}, mx[3] = {half, half, tall};
        const int passes[2] = {2, 4};
        tw.world.skip(passes, i % 9 == 0 ? 2 : 0);
        coll::Trace fast, full;
        tw.world.set_reference_broadphase(false);
        tw.world.trace(s, e, mn, mx, masks[i % 4], &fast);
        tw.world.set_reference_broadphase(true);
        tw.world.trace(s, e, mn, mx, masks[i % 4], &full);
        hits[kind] += full.fraction < 1.f;
        solid += full.all_solid;
        if (memcmp(&fast.fraction, &full.fraction, sizeof fast.fraction) || memcmp(fast.end, full.end, sizeof fast.end) ||
            memcmp(fast.normal, full.normal, sizeof fast.normal) || fast.contents != full.contents || fast.brush != full.brush ||
            fast.model != full.model || fast.plane != full.plane || fast.start_solid != full.start_solid || fast.all_solid != full.all_solid)
            ++differ[kind];
    }
    tw.world.skip(nullptr, 0);
    tw.world.set_reference_broadphase(false);
    std::printf("  30000 boxes: still %d in something, %d differ; near %d hit, %d differ; far %d hit, %d differ; %d all solid\n", hits[0], differ[0], hits[1],
                differ[1], hits[2], differ[2], solid);
    CHECK(hits[0] > 1000);
    CHECK(hits[1] > 2000);
    CHECK(hits[2] > 500);
    CHECK_EQ(differ[0] + differ[1] + differ[2], 0);
}

// v0.66.6: the lines of a falling piece go against what gather() found round it. Everything that counts for the
// piece (how far, which side, in what) must be what trace() says, in small boxes on brushes and terrain.
TEST(lines_in_a_gathered_box_match_a_trace) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    vmf::Bounds b;
    b.lo = {8700, 5800, -1500};
    b.hi = {12700, 9900, 1000};
    TestWorld tw;
    vmapw::Stats st;
    CHECK(build_real("c2m1_highway.bsp", b, tw, &st));
    const vmapfmt::VmapView& v = tw.view;
    uint32_t r = 777;
    auto u = [&]() {
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        return static_cast<float>(r >> 8) / 16777216.f;
    };
    // A box made at run time and a brush model that moved, if the map has one, are met as well.
    const float bmn[3] = {9900, 7000, -1500}, bmx[3] = {10100, 7300, 1000};
    tw.world.add_box(bmn, bmx, vmapfmt::CONTENTS_SOLID, true);
    if (tw.world.model_count()) {
        const float up[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 24};
        tw.world.set_model(0, up, true);
    }
    int lines = 0, hits = 0, in = 0, differ = 0, empties = 0;
    coll::World::Near near;
    for (int i = 0; i < 3000; ++i) {
        const vmapfmt::CollisionBrush& br = v.coll_brushes[static_cast<uint32_t>(u() * static_cast<float>(v.header->coll_brushes.count - 1))];
        float at[3], lo[3], hi[3];
        for (int a = 0; a < 3; ++a) at[a] = br.bounds_min[a] + u() * (br.bounds_max[a] - br.bounds_min[a]);
        if (i % 3) at[2] = br.bounds_max[2] + 20.f * u();
        if (i % 50 == 0) at[0] = 9900.f + 200.f * u(), at[1] = 7000.f + 300.f * u();
        const float half = 4.f + 40.f * u();
        for (int a = 0; a < 3; ++a) lo[a] = at[a] - half, hi[a] = at[a] + half;
        tw.world.gather(lo, hi, vmapfmt::MASK_SOLID, &near);
        CHECK(near.holds(lo, hi));
        empties += near.empty();
        for (int k = 0; k < 9; ++k) {
            float s[3], e[3];
            for (int a = 0; a < 3; ++a) s[a] = lo[a] + u() * (hi[a] - lo[a]), e[a] = lo[a] + u() * (hi[a] - lo[a]);
            coll::Trace full, fast;
            tw.world.trace(s, e, kZero, kZero, vmapfmt::MASK_SOLID, &full);
            tw.world.trace_near(near, s, e, vmapfmt::MASK_SOLID, &fast);
            ++lines;
            hits += full.fraction < 1.f;
            in += full.start_solid;
            if (near.empty()) differ += full.fraction < 1.f || full.start_solid;
            // Two brushes met at the very same place: either one's side.
            const bool same_place = memcmp(&fast.fraction, &full.fraction, sizeof fast.fraction) == 0 && memcmp(fast.end, full.end, sizeof fast.end) == 0;
            const bool same_side = memcmp(fast.normal, full.normal, sizeof fast.normal) == 0;
            if (!same_place || fast.start_solid != full.start_solid || fast.all_solid != full.all_solid) ++differ;
            else if (!same_side && fast.brush == full.brush) ++differ;
        }
    }
    std::printf("  %d lines in 3000 boxes (%d with nothing in them), %d hit something, %d start in something, %d differ\n", lines, empties, hits, in, differ);
    CHECK(hits > 3000);
    CHECK_EQ(differ, 0);
}

// Hardware report (task 9): an invisible wall at y ~7168 near x 10600..11100 on the highway.
// It is the map's own tools/toolsclip (PLAYERCLIP) brush; the viewer ignores clips by default.
TEST(highway_player_clip_blocks_only_with_clip_mask) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    vmf::Bounds b;
    b.lo = {8700, 5800, -1500};
    b.hi = {12700, 9900, 1000};
    TestWorld tw;
    CHECK(build_real("c2m1_highway.bsp", b, tw, nullptr));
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

// Task 11b: props collide through their .phy hulls. Walk a hull-sized box at every concrete
// barrier in the highway region from 120 units in front: it must stop at the barrier's face
// (barrier half-thickness 12 + hull half-width 16), and pass straight through without props.
TEST(highway_concrete_barriers_block_the_player) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    vmf::Bounds b;
    b.lo = {8700, 5800, -1500};
    b.hi = {12700, 9900, 1000};
    TestWorld with, without;
    const vmf::Map* map = nullptr;
    vmapw::Stats st;
    CHECK(build_real("c2m1_highway.bsp", b, with, &st, true, &map));
    CHECK(build_real("c2m1_highway.bsp", b, without, nullptr));
    std::printf("  %zu prop hulls in collision\n", st.coll_prop_hulls);
    CHECK(st.coll_prop_hulls > 500);
    move::Params p;
    int tested = 0, blocked = 0, free_without = 0;
    for (const vmf::Entity& e : map->entities) {
        if (e.classname != "prop_static" || e.get("model") != "models/props_fortifications/concrete_barrier001_128_reference.mdl" || !e.origin)
            continue;
        const vmf::Vec3 o = *e.origin;
        if (o.x < b.lo.x || o.x > b.hi.x || o.y < b.lo.y || o.y > b.hi.y) continue;
        double ang[3] = {0, 0, 0};
        std::sscanf(std::string(e.get("angles")).c_str(), "%lf %lf %lf", &ang[0], &ang[1], &ang[2]);
        double m[3][3];
        props::angle_matrix(ang[0], ang[1], ang[2], m);
        const double fx = m[0][0], fy = m[1][0];  // barrier's local +X (its thin axis) in world space
        const float start[3] = {float(o.x + fx * 120), float(o.y + fy * 120), float(o.z + 2)};
        const float end[3] = {float(o.x), float(o.y), float(o.z + 2)};
        coll::Trace t1, t2;
        // The viewer's default mask: player clips off (the map also clips these barriers).
        const uint32_t mask = vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP;
        with.world.trace(start, end, p.hull_mins, p.hull_maxs, mask, &t1);
        without.world.trace(start, end, p.hull_mins, p.hull_maxs, mask, &t2);
        if (t1.start_solid || t2.start_solid) continue;  // start point is inside something else
        ++tested;
        const double dist = std::hypot(t1.end[0] - o.x, t1.end[1] - o.y);
        if (t1.fraction < 1.f && dist > 24 && dist < 34) ++blocked;
        if (t2.fraction > 0.8f) ++free_without;  // gets past the barrier face (sloped terrain may stop it later)
    }
    std::printf("  concrete barriers: %d tested, %d block at their face, %d open without props\n", tested, blocked, free_without);
    CHECK(tested >= 5);
    CHECK_EQ(blocked, tested);
    CHECK_EQ(free_without, tested);
}

namespace {

// Exact box-vs-convex-polytope overlap by the separating axis theorem: candidate axes are the
// polytope's face normals, the box axes and cross products of polytope edges with box axes.
// Independent of the trace code: used to check that traces stop at real contact.
bool box_overlaps(const std::vector<vmf::Vec3>& pts, const std::vector<std::array<int, 3>>& tris, const float pos[3]) {
    const double lo[3] = {pos[0] - 16.0, pos[1] - 16.0, pos[2] + 0.0}, hi[3] = {pos[0] + 16.0, pos[1] + 16.0, pos[2] + 71.0};
    std::vector<vmf::Vec3> axes = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (const auto& t : tris) {
        const vmf::Vec3 &a = pts[size_t(t[0])], &b = pts[size_t(t[1])], &c = pts[size_t(t[2])];
        axes.push_back(geom::cross(b - a, c - a));
        for (const vmf::Vec3& e : {b - a, c - b, a - c})
            for (const vmf::Vec3& ax : {vmf::Vec3{1, 0, 0}, vmf::Vec3{0, 1, 0}, vmf::Vec3{0, 0, 1}}) axes.push_back(geom::cross(e, ax));
    }
    for (const vmf::Vec3& n : axes) {
        if (geom::length(n) < 1e-9) continue;
        double pmin = 1e30, pmax = -1e30;
        for (const vmf::Vec3& p : pts) { const double d = geom::dot(n, p); pmin = std::min(pmin, d); pmax = std::max(pmax, d); }
        double bmin = 0, bmax = 0;
        for (int k = 0; k < 3; ++k) {
            const double nk = k == 0 ? n.x : k == 1 ? n.y : n.z;
            bmin += nk * (nk > 0 ? lo[k] : hi[k]);
            bmax += nk * (nk > 0 ? hi[k] : lo[k]);
        }
        const double tol = 1e-3 * geom::length(n);
        if (pmax < bmin - tol || bmax < pmin - tol) return false;  // separated
    }
    return true;
}

}  // namespace

// Task 11c: prop hulls get edge bevels, so a swept player box stops at real contact with a
// slanted prop instead of on phantom planes. Rotated wedge + tetrahedron, sweeps from 64
// directions at several heights: never overlapping, and stopping at real contact (overlap within 1 unit further).
TEST(prop_hull_traces_stop_at_real_contact) {
    struct Shape { std::vector<vmf::Vec3> pts; std::vector<std::array<int, 3>> tris; };
    std::vector<Shape> shapes;
    {   // wedge: 120 long, 80 wide, slope up to 60, rotated 30 degrees about Z, at (0, 0)
        const double c = std::cos(0.5236), sn = std::sin(0.5236);
        auto R = [&](double x, double y, double z) { return vmf::Vec3{x * c - y * sn, x * sn + y * c, z}; };
        Shape w;
        w.pts = {R(-60, -40, 0), R(60, -40, 0), R(60, 40, 0), R(-60, 40, 0), R(60, -40, 60), R(60, 40, 60)};
        w.tris = {{0, 1, 2}, {0, 2, 3}, {1, 4, 5}, {1, 5, 2}, {0, 3, 5}, {0, 5, 4}, {0, 4, 1}, {3, 2, 5}};
        shapes.push_back(w);
    }
    {   // tetrahedron at (300, 0)
        Shape t;
        t.pts = {{260, -40, 0}, {340, -30, 0}, {300, 50, 0}, {305, 0, 90}};
        t.tris = {{0, 1, 2}, {0, 1, 3}, {1, 2, 3}, {2, 0, 3}};
        shapes.push_back(t);
    }
    std::vector<props::CollisionHull> hulls;
    for (const Shape& sh : shapes) {
        props::CollisionHull h;
        CHECK(phy::hull_planes(sh.pts, sh.tris, h.planes));
        for (const vmf::Vec3& p : sh.pts) h.bounds.add(p);
        hulls.push_back(h);
    }
    std::printf("  hull planes: wedge %zu, tetrahedron %zu\n", hulls[0].planes.size(), hulls[1].planes.size());
    std::string vmf = "world { \"id\" \"1\" \"classname\" \"worldspawn\"\n";
    vmf += box(2, -1024, -1024, -400, 1024, 1024, -300);  // floor well below (so it never interferes)
    vmf += "}\n";
    TestWorld tw;
    CHECK(build_world(vmf, tw, &hulls));
    const uint32_t mask = vmapfmt::MASK_PLAYERSOLID;
    int sweeps = 0, overlap = 0, phantom = 0;
    for (size_t si = 0; si < shapes.size(); ++si) {
        const vmf::Vec3 c = si == 0 ? vmf::Vec3{0, 0, 0} : vmf::Vec3{300, 0, 0};
        for (int k = 0; k < 64; ++k) {
            const double a = k * 2 * 3.14159265 / 64;
            for (double z : {-40.0, 5.0, 30.0, 55.0, 80.0}) {
                const float start[3] = {float(c.x + std::cos(a) * 200), float(c.y + std::sin(a) * 200), float(z)};
                const float end[3] = {float(c.x), float(c.y), float(z)};
                if (box_overlaps(shapes[si].pts, shapes[si].tris, start)) continue;
                coll::Trace tr;
                tw.world.trace(start, end, kHullMin, kHullMax, mask, &tr);
                ++sweeps;
                if (box_overlaps(shapes[si].pts, shapes[si].tris, tr.end)) ++overlap;
                if (tr.fraction < 1.f) {
                    // Real contact: the box overlaps the shape just past the stop. Probe a few
                    // small steps (a box grazing a slanted corner only overlaps briefly).
                    const float dx = end[0] - start[0], dy = end[1] - start[1], len = std::sqrt(dx * dx + dy * dy);
                    bool touches = false;
                    for (float step : {0.25f, 0.5f, 1.0f}) {
                        const float f2[3] = {tr.end[0] + dx / len * step, tr.end[1] + dy / len * step, tr.end[2]};
                        touches = touches || box_overlaps(shapes[si].pts, shapes[si].tris, f2);
                    }
                    if (!touches) ++phantom;
                }
            }
        }
    }
    std::printf("  %d sweeps: %d end overlapping, %d stopped without real contact\n", sweeps, overlap, phantom);
    CHECK(sweeps > 300);
    CHECK_EQ(overlap, 0);
    CHECK_EQ(phantom, 0);
}

// Hardware report (task 11c): the saferoom's checkpoint doorway was sealed. The .phy reader
// had taken IVP's broadphase wrapper ledge (convex hull of the whole door frame) for a
// collision piece. Through the middle of the doorway must be open; the frame posts block.
TEST(saferoom_checkpoint_doorway_is_passable) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    vmf::Bounds b;
    b.lo = {-2400, -5000, 450};
    b.hi = {-1700, -4300, 800};
    TestWorld tw;
    vmapw::Stats st;
    CHECK(build_real("c1m4_atrium.bsp", b, tw, &st, true));
    move::Params p;
    const uint32_t mask = vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP;
    auto through = [&](float x) {
        const float s[3] = {x, -4700, 540}, e[3] = {x, -4850, 540};
        coll::Trace t;
        tw.world.trace(s, e, p.hull_mins, p.hull_maxs, mask, &t);
        return t.fraction == 1.f;
    };
    std::printf("  %zu prop hulls; doorway centre open %d, frame post blocks %d\n", st.coll_prop_hulls, int(through(-2018)),
                int(!through(-2045)));
    CHECK(through(-2018));
    CHECK(!through(-2045));
}

// Crouching ([SDK] timings, [Bin] the hulls, 71 and 55 tall): a 60-unit gap under a ceiling stops a standing
// survivor and lets a crouched one through; under it, letting go of crouch keeps the survivor
// ducked until there is room to stand.
TEST(crouch_passes_under_a_low_ceiling) {
    std::string v = "world { \"id\" \"1\" \"classname\" \"worldspawn\"\n";
    v += box(2, -1024, -1024, -64, 1024, 1024, 0);
    v += box(3, 100, -1024, 60, 300, 1024, 140);  // ceiling 60 above the floor
    v += "}\n";
    TestWorld tw;
    CHECK(build_world(v, tw));
    move::Params p;
    move::State s;
    const float start[3] = {0, 0, 1};
    move::spawn(s, start, tw.world, p);
    move::Input in;
    in.forward = 1;
    for (int i = 0; i < 120; ++i) move::update(s, in, 1.f / 60.f, tw.world, p);
    CHECK_NEAR(s.pos[0], 100.f - 16.f, 0.1f);  // standing: blocked
    CHECK(!s.ducked);
    CHECK_NEAR(move::eye_height(s, p), p.eye_height, 0.01f);
    in.duck = true;
    for (int i = 0; i < 12; ++i) move::update(s, in, 1.f / 60.f, tw.world, p);
    CHECK(!s.ducked);  // 0.2 s: still going down
    for (int i = 0; i < 18; ++i) move::update(s, in, 1.f / 60.f, tw.world, p);
    CHECK(s.ducked);   // after 0.4 s
    CHECK_NEAR(move::eye_height(s, p), p.duck_eye_height, 0.01f);
    CHECK_NEAR(move::hull_height(s, p), p.duck_hull_height, 0.01f);
    p.max_speed = 75.f;  // [Bin] survivor_crouch_speed (the player sets it while ducked)
    for (int i = 0; i < 60; ++i) move::update(s, in, 1.f / 60.f, tw.world, p);
    CHECK(s.pos[0] > 120.f && s.pos[0] < 280.f);  // under the ceiling
    in.duck = false;
    in.forward = 0;
    for (int i = 0; i < 30; ++i) move::update(s, in, 1.f / 60.f, tw.world, p);
    CHECK(s.ducked);  // no room to stand
    in.forward = 1;
    in.duck = false;
    for (int i = 0; i < 600 && s.ducked; ++i) {
        p.max_speed = 75.f;
        move::update(s, in, 1.f / 60.f, tw.world, p);
    }
    std::printf("  stood up at x %.0f\n", s.pos[0]);
    CHECK(!s.ducked && s.pos[0] > 300.f + 16.f - 1.f);
    // In the air, ducking is instant and lifts the feet.
    move::State a = s;
    a.pos[2] = 200.f;
    a.on_ground = false;
    a.vel[0] = a.vel[1] = a.vel[2] = 0;
    move::Input j;
    j.duck = true;
    move::update(a, j, 1.f / 60.f, tw.world, p);
    CHECK(a.ducked);
    CHECK(a.pos[2] > 200.f + 15.f);  // 71 - 55
}

// Ladders: c2m1's func_simpleladder volumes with a level normal. Walking into one looking up
// climbs it; jumping pushes off along its normal. The climbing is checked on all of them with
// the player clips off: most are the infected's (team 2), standing behind player clips.
TEST(c2m1_ladder_climbs) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    vmf::Bounds b;
    b.lo = {-1e5, -1e5, -1e5};
    b.hi = {1e5, 1e5, 1e5};
    TestWorld tw;
    const vmf::Map* map = nullptr;
    CHECK(build_real("c2m1_highway.bsp", b, tw, nullptr, false, &map));
    std::vector<move::Ladder> ladders;
    std::vector<std::string> teams;
    for (uint32_t m = 0; m < tw.view.header->brush_models.count; ++m) {
        const vmf::Entity& e = map->entities[tw.view.brush_models[m].entity];
        if (e.classname != "func_simpleladder") continue;
        move::Ladder L;
        L.model = m;
        L.normal[0] = std::stof(std::string(e.get("normal.x")));
        L.normal[1] = std::stof(std::string(e.get("normal.y")));
        L.normal[2] = std::stof(std::string(e.get("normal.z")));
        if (std::fabs(L.normal[2]) > 0.7f) continue;
        teams.push_back(std::string(e.get("team")));
        ladders.push_back(L);
    }
    std::printf("  %zu climbable ladders\n", ladders.size());
    CHECK(!ladders.empty());
    move::Params p;
    p.mask &= ~vmapfmt::CONTENTS_PLAYERCLIP;
    int climbed = 0, tried = 0;
    for (size_t li = 0; li < ladders.size(); ++li) {
        const move::Ladder& L = ladders[li];
        float mn[3], mx[3];
        tw.world.model_bounds(L.model, mn, mx);
        if (mx[2] - mn[2] < 128.f) continue;
        ++tried;
        // Stand 24 units out from the face, at the bottom, facing the ladder.
        float c[3] = {(mn[0] + mx[0]) * 0.5f, (mn[1] + mx[1]) * 0.5f, mn[2] + 40.f};
        const float half = std::fabs(L.normal[0]) * (mx[0] - mn[0]) * 0.5f + std::fabs(L.normal[1]) * (mx[1] - mn[1]) * 0.5f;
        for (int k = 0; k < 2; ++k) c[k] += L.normal[k] * (half + 16.f + 8.f);
        move::State s;
        move::spawn(s, c, tw.world, p);
        if (s.stuck) continue;
        move::Input in;
        in.ladders = ladders.data();
        in.ladder_count = static_cast<int>(ladders.size());
        in.yaw_deg = std::atan2(-L.normal[1], -L.normal[0]) * 180.f / 3.14159265f;
        in.pitch_deg = -40.f;  // looking up
        in.forward = 1;
        // Settle on the floor first (not moving), then walk in.
        move::Input idle;
        for (int i = 0; i < 30; ++i) move::update(s, idle, 1.f / 60.f, tw.world, p);
        const float z0 = s.pos[2];
        bool on = false;
        float top = z0, at[2] = {s.pos[0], s.pos[1]};
        for (int i = 0; i < 150; ++i) {
            move::update(s, in, 1.f / 60.f, tw.world, p);
            if (!on && s.ladder >= 0) at[0] = s.pos[0], at[1] = s.pos[1];
            on = on || s.ladder >= 0;
            top = std::max(top, s.pos[2]);
        }
        const float rise = top - z0;
        if (tried <= 3)
            std::printf("  ladder %zu: normal (%.2f %.2f) box (%.0f %.0f %.0f)-(%.0f %.0f %.0f) start (%.0f %.0f %.0f) now (%.0f %.0f %.0f) on %d rise %.0f\n",
                        li, L.normal[0], L.normal[1], mn[0], mn[1], mn[2], mx[0], mx[1], mx[2], c[0], c[1], c[2], s.pos[0], s.pos[1], s.pos[2],
                        on, rise);
        std::printf("  ladder %zu team %s: %s\n", li, teams[li].c_str(), on && rise > 60.f ? "climbed" : s.stuck ? "start in solid" : "not climbed");
        if (on && rise > 60.f) {
            ++climbed;
            if (climbed == 1) {
                std::printf("  ladder %zu (model %u): rose %.0f units\n", li, L.model, rise);
                // Back onto it (below the top) to test the jump.
                s.pos[0] = at[0];
                s.pos[1] = at[1];
                s.pos[2] = z0 + 32.f;
                s.vel[0] = s.vel[1] = s.vel[2] = 0;
                s.ladder = -1;
                in.jump = false;
                for (int i = 0; i < 10; ++i) move::update(s, in, 1.f / 60.f, tw.world, p);
                CHECK(s.ladder >= 0);
                // Jump off: away along the normal.
                in.jump = true;
                move::update(s, in, 1.f / 60.f, tw.world, p);
                CHECK(s.ladder < 0);
                CHECK(s.vel[0] * L.normal[0] + s.vel[1] * L.normal[1] > 200.f);
            }
        }
    }
    std::printf("  %d of %d tall ladders climbed from their foot\n", climbed, tried);
    CHECK(climbed > 0);
    CHECK(climbed * 4 >= tried * 3);
}

// v0.62.8 c5m4's tall ladder rises 52 units over the floor it leads to: a bot climbs it, steps over
// its solid top and lands there, and climbs back down (sbot::ladder_step, as the survivor bots).
TEST(bots_climb_a_ladder_both_ways) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    navm::NavMesh::LadderLink L;
    const float hz = 1.f / 30.f;
    vmf::Bounds b;
    b.lo = {-1e5, -1e5, -1e5};
    b.hi = {1e5, 1e5, 1e5};
    TestWorld tw;
    CHECK(build_real("c5m4_quarter.bsp", b, tw, nullptr));
    ent::System ents;
    ents.init(tw.view, &tw.world);
    std::vector<move::Ladder> ladders;
    bool found = false;
    for (uint32_t m = 0; m < tw.view.header->brush_models.count; ++m) {
        const int e = tw.view.brush_models[m].entity;  // into the .vmap's own entity list
        if (!ents.is_class(e, "func_simpleladder")) continue;
        move::Ladder l;
        l.model = m;
        l.normal[0] = std::stof(ents.value(e, "normal.x"));
        l.normal[1] = std::stof(ents.value(e, "normal.y"));
        l.normal[2] = std::stof(ents.value(e, "normal.z"));
        l.climb = (ents.value(e, "team").empty() || ents.value(e, "team") == "0") && (tw.world.model_contents(m) & vmapfmt::CONTENTS_LADDER);
        if (l.climb) {
            float mn[3], mx[3];
            tw.world.model_bounds(m, mn, mx);
            if (std::hypot((mn[0] + mx[0]) * 0.5f - 1636.f, (mn[1] + mx[1]) * 0.5f + 3486.f) > 60.f) {
                ladders.push_back(l);
                continue;
            }
            L.normal[0] = l.normal[0], L.normal[1] = l.normal[1];
            L.middle[0] = (mn[0] + mx[0]) * 0.5f, L.middle[1] = (mn[1] + mx[1]) * 0.5f;
            L.top_z = mx[2];
            found = true;
        }
        ladders.push_back(l);
    }
    CHECK(found);
    if (!found) return;
    const float foot[3] = {1618, -3486, 65}, head[3] = {1612, -3434, 449};
    std::memcpy(L.foot, foot, sizeof foot);
    std::memcpy(L.head, head, sizeof head);
    for (int up = 1; up >= 0; --up) {
        const float* from = up ? L.foot : L.head;
        const float* to = up ? L.head : L.foot;
        move::Params p;
        move::State s;
        move::spawn(s, from, tw.world, p);
        bool there = false;
        float t = 0, still = 0, climbed = 0;
        for (; t < 20.f && !there; t += hz) {
            const sbot::LadderStep st = sbot::ladder_step(L, to, s);
            move::Input in;
            in.ladders = ladders.data();
            in.ladder_count = static_cast<int>(ladders.size());
            in.forward = 1;
            in.yaw_deg = st.yaw;
            in.pitch_deg = st.climbing ? st.pitch : 0.f;
            in.jump = st.jump || still > 1.f;  // (a bot stuck for a second jumps)
            if (still > 1.f) still = 0;
            const float was[3] = {s.pos[0], s.pos[1], s.pos[2]};
            move::update(s, in, hz, tw.world, p);
            const float moved = std::fabs(s.pos[0] - was[0]) + std::fabs(s.pos[1] - was[1]) + std::fabs(s.pos[2] - was[2]);
            still = moved < 0.27f ? still + hz : 0.f;
            if (s.ladder >= 0) climbed += hz;
            there = s.on_ground && std::fabs(s.pos[2] - to[2]) < 24.f && std::hypot(s.pos[0] - to[0], s.pos[1] - to[1]) < 24.f;
        }
        std::printf("  %s: %s in %.1f s, %.1f s of it climbing\n", up ? "up" : "down", there ? "there" : "not there", t, climbed);
        CHECK(there);
        CHECK(climbed > 3.f);  // [Bin] 100 units a second, over 380 high
    }
}

TEST(bullets_go_through_walls_by_material_and_thickness) {
    // Walls across x: 8 thick, 32 thick and 64 thick, each on its own line (y).
    std::string s = "world { \"id\" \"1\" \"classname\" \"worldspawn\"\n";
    s += box(2, 100, 0, 0, 108, 50, 100);
    s += box(3, 100, 100, 0, 132, 150, 100);
    s += box(4, 100, 200, 0, 164, 250, 100);
    s += "}\n";
    TestWorld tw;
    CHECK(build_world(s, tw));
    static uint8_t mat;
    const pen::MaterialFn fn = [](void*, int) { return mat; };
    const float dir[3] = {1, 0, 0}, zero[3] = {0, 0, 0};
    auto shoot = [&](float y, uint8_t m, float power, int layers, float maxd, float* x, int* left) {
        mat = m;
        const float a[3] = {0, y, 50}, b[3] = {1000, y, 50};
        coll::Trace t;
        tw.world.trace(a, b, zero, zero, vmapfmt::MASK_SHOT, &t);
        float out[3] = {0, 0, 0};
        *left = layers;
        const bool r = pen::through(tw.world, t, dir, t.fraction * 1000.f, power, maxd, fn, nullptr, left, out);
        *x = out[0];
        return r;
    };
    float x;
    int left;
    CHECK(shoot(25, 'C', 50, 2, 0, &x, &left));  // 8 <= 50 x 0.4
    CHECK(std::fabs(x - 108.f) < 0.5f);
    CHECK(left == 1);
    CHECK(!shoot(25, 'C', 50, 1, 0, &x, &left));   // the last layer stays in the wall
    CHECK(!shoot(25, 'C', 50, 2, 50, &x, &left));  // beyond PenetrationMaxDistance
    CHECK(!shoot(125, 'C', 50, 2, 0, &x, &left));  // 32 > 20
    CHECK(shoot(125, 'W', 30, 2, 0, &x, &left));   // wood to wood: 60
    CHECK(shoot(125, 'M', 50, 2, 0, &x, &left));   // metal to metal: 50
    CHECK(!shoot(125, 'M', 30, 2, 0, &x, &left));  // 30
    CHECK(!shoot(225, 'W', 50, 2, 0, &x, &left));  // no way out within 36
}

// v0.66.0 a survivor in a world with entities, moved by them and by its own movement alone.
namespace {
struct Rider {
    move::Params mp;
    move::State ms;
    float turned = 0;
    Rider(const coll::World& w, float x, float y, float z) {
        mp.mask = vmapfmt::MASK_PLAYERSOLID;
        const float feet[3] = {x, y, z};
        move::spawn(ms, feet, w, mp);
        for (int i = 0; i < 30; ++i) move::update(ms, move::Input(), 1.f / 60.f, w, mp);
    }
    void step(ent::System& s, const coll::World& w, float dt = 1.f / 60.f) {
        ent::PlayerView pv;
        ent::Effects fx;
        pv.present = pv.alive = true;
        std::memcpy(pv.feet, ms.pos, sizeof pv.feet);
        std::memcpy(pv.mins, mp.hull_mins, sizeof pv.mins);
        std::memcpy(pv.maxs, mp.hull_maxs, sizeof pv.maxs);
        pv.ground_model = ms.on_ground ? ms.ground_model : -1;
        s.update(dt, pv, &fx);
        for (int a = 0; a < 3; ++a) ms.pos[a] += fx.carry[a];
        turned += fx.turn[1];
        for (int a = 0; a < 3; ++a) ms.vel[a] += fx.impulse[a];
        if (fx.impulse[2] > 0) ms.on_ground = false;
        if (fx.push[0] != 0 || fx.push[1] != 0 || fx.push[2] != 0) move::push(ms, fx.push);
        move::update(ms, move::Input(), dt, w, mp);
    }
};
}  // namespace

TEST(a_turning_floor_takes_its_riders_round) {
    BoxMap m;
    m.box(-1024, -1024, -64, 1024, 1024, 0);
    m.box(-40, 100, 16, 40, 140, 200);
    const float lo[3] = {-160, -160, 0}, hi[3] = {160, 160, 16};
    m.entity("\"classname\" \"func_rotating\"\n\"targetname\" \"table\"\n\"origin\" \"0 0 8\"\n\"maxspeed\" \"15\"\n\"solidbsp\" \"0\"\n\"spawnflags\" \"0\"\n", lo, hi);
    struct { coll::World world; } tw;
    tw.world.init(m.view());
    ent::System s;
    CHECK(s.init(m.view(), &tw.world, "table"));
    const int table = s.find("table");
    CHECK(table >= 0 && s.model_of(table) >= 0);
    Rider p(tw.world, 90, 0, 30);
    CHECK_EQ(p.ms.ground_model, s.model_of(table));
    const float height = p.ms.pos[2];  // whoever lands within 2 units of a floor stands
    CHECK(height >= 16.f && height <= 18.f);
    s.post("table", "Start", "", 0);
    for (int i = 0; i < 121; ++i) p.step(s, tw.world);  // the input goes out with the first
    const float at = std::atan2(p.ms.pos[1], p.ms.pos[0]) * 57.29578f, r = std::hypot(p.ms.pos[0], p.ms.pos[1]);
    std::printf("  2 s on: %.2f degrees round, %.2f from the middle, the view turned %.2f, at height %.3f\n", at, r, p.turned, p.ms.pos[2]);
    // [SDK] the corner of its box at the back of the way keeps its place on the floor, so the rider goes
    // round a point 16 units off the middle, and outward: from (90, 0) about (-16, 16).
    CHECK_NEAR(p.turned, 30.f, 0.3f);
    const float th = p.turned / 57.29578f, ex = -16.f + 106.f * std::cos(th) + 16.f * std::sin(th), ey = 16.f + 106.f * std::sin(th) - 16.f * std::cos(th);
    CHECK_NEAR(p.ms.pos[0], ex, 0.1f);
    CHECK_NEAR(p.ms.pos[1], ey, 0.1f);
    CHECK_NEAR(p.ms.pos[2], height, 0.05f);
    // The wall over its far side: it takes the rider along as far as that, and goes on under it.
    for (int i = 0; i < 60 * 6; ++i) p.step(s, tw.world);
    const float held[3] = {p.ms.pos[0], p.ms.pos[1], p.ms.pos[2]}, before = p.turned;
    for (int i = 0; i < 60; ++i) p.step(s, tw.world);
    std::printf("  at the wall: (%.1f %.1f %.1f), turned %.1f, a second later (%.1f %.1f %.1f), %.1f\n", held[0], held[1], held[2], before, p.ms.pos[0], p.ms.pos[1],
                p.ms.pos[2], p.turned);
    coll::Trace tr;
    tw.world.trace(p.ms.pos, p.ms.pos, p.mp.hull_mins, p.mp.hull_maxs, p.mp.mask, &tr);
    CHECK(!tr.start_solid);
    CHECK_NEAR(p.ms.pos[0], held[0], 0.01f);
    CHECK_NEAR(p.turned - before, 15.f, 0.3f);
}

TEST(a_push_is_a_base_velocity) {
    auto windy = [&](const char* dir, const char* speed, const char* flags, float x0, float x1) {
        BoxMap m;
        m.box(-1024, -1024, -64, 1024, 1024, 0);
        const float lo[3] = {x0, -100, 0}, hi[3] = {x1, 100, 100};
        m.entity(std::string("\"classname\" \"trigger_push\"\n\"targetname\" \"wind\"\n\"pushdir\" \"") + dir + "\"\n\"speed\" \"" + speed + "\"\n\"spawnflags\" \"" + flags + "\"\n",
                 lo, hi, true);
        return m;
    };
    struct Made { coll::World world; };
    {  // along the floor: at its speed from the first moment, friction or not; out of it, slowing down
        BoxMap m = windy("0 0 0", "100", "1", -50, 200);
        Made tw;
        tw.world.init(m.view());
        ent::System s;
        CHECK(s.init(m.view(), &tw.world, "wind"));
        Rider p(tw.world, 0, 0, 2);
        for (int i = 0; i < 6; ++i) p.step(s, tw.world);
        const float x = p.ms.pos[0];
        for (int i = 0; i < 60; ++i) p.step(s, tw.world);
        std::printf("  in the wind: %.1f units in a second\n", p.ms.pos[0] - x);
        CHECK_NEAR(p.ms.pos[0] - x, 100.f, 1.f);
        CHECK_EQ(p.ms.ground_model, -1);
        for (int i = 0; i < 60 * 4; ++i) p.step(s, tw.world);
        std::printf("  out of it at 216 it comes to rest at %.1f, speed %.2f\n", p.ms.pos[0], std::hypot(p.ms.vel[0], p.ms.vel[1]));
        CHECK(p.ms.pos[0] > 216.f && p.ms.pos[0] < 260.f);
        CHECK(std::hypot(p.ms.vel[0], p.ms.vel[1]) < 1.f);
    }
    // Upwards it works like gravity: 400 does not lift anybody (gravity takes 800); 2000 does, off the ground
    // to the top of the trigger (100 units at 2000 - 800) and on up with what it had (1200 / 800 of that).
    for (const char* speed : {"400", "2000"}) {
        BoxMap m = windy("-90 0 0", speed, "1", -50, 50);
        Made tw;
        tw.world.init(m.view());
        ent::System s;
        CHECK(s.init(m.view(), &tw.world, "wind"));
        Rider p(tw.world, 0, 0, 2);
        float top = 0;
        for (int i = 0; i < 90; ++i) {
            p.step(s, tw.world);
            top = std::max(top, p.ms.pos[2]);
        }
        std::printf("  at %s: up to %.1f\n", speed, top);
        if (speed[0] == '4') CHECK(top < 10.f);
        else CHECK_NEAR(top, 250.f, 15.f);
    }
    {  // spawnflag 128: once, onto the velocity, and it is gone
        BoxMap m = windy("0 90 0", "300", "129", -50, 50);
        Made tw;
        tw.world.init(m.view());
        ent::System s;
        CHECK(s.init(m.view(), &tw.world, "wind"));
        const int e = s.find("wind");
        Rider p(tw.world, 0, 0, 2);
        p.step(s, tw.world);
        CHECK(!s.alive(e));
        std::printf("  one push: %.0f units/s\n", p.ms.vel[1]);
        CHECK(p.ms.vel[1] > 200.f && p.ms.vel[1] <= 300.f);
    }
}

// v0.66.0 [Bin] 0x102d2f00: a climbable brush of the world takes every survivor, on every side but those
// textured for the infected ([Data] No Mercy's subway has both kinds).
TEST(ladders_that_are_brushes_of_the_world) {
    for (const bool infected : {false, true}) {
        BoxMap m;
        m.box(-512, -512, -16, 512, 512, 0);
        m.box(100, -512, 0, 512, 512, 160);  // a wall to climb up on
        const uint32_t ladder = static_cast<uint32_t>(m.brushes.size());
        m.box(96, -24, 0, 100, 24, 160, vmapfmt::CONTENTS_LADDER | vmapfmt::CONTENTS_GRATE);
        if (infected) m.ladder_sides.push_back(m.brushes[ladder].first_plane + 1);  // the one that looks along -x
        coll::World w;
        w.init(m.view());
        CHECK_EQ(w.ladder_brushes().size(), static_cast<size_t>(1));
        CHECK_EQ(w.any_side_for_infected(ladder), infected);
        move::Ladder L;
        L.brush = static_cast<int>(w.ladder_brushes()[0]);
        L.normal[0] = 0, L.normal[2] = 1;
        move::Params p;
        move::State s;
        const float at[3] = {60, 10, 0};
        move::spawn(s, at, w, p);
        move::Input in;
        in.ladders = &L;
        in.ladder_count = 1;
        in.pitch_deg = -40;
        in.forward = 1;
        bool on = false;
        for (int i = 0; i < 120; ++i) {
            move::update(s, in, 1.f / 60.f, w, p);
            on = on || s.ladder >= 0;
        }
        CHECK_EQ(on, !infected);
        if (infected) {
            CHECK_NEAR(s.pos[2], 0.f, 0.1f);  // it is solid all the same
            CHECK_NEAR(s.pos[0], 80.f, 0.1f);
            // From beside, along the wall: that side is anybody's.
            const float beside[3] = {83.9f, 60, 0};
            move::spawn(s, beside, w, p);
            in.yaw_deg = -90;
            for (int i = 0; i < 40; ++i) move::update(s, in, 1.f / 60.f, w, p);
            CHECK(s.ladder >= 0 && s.pos[2] > 40.f);
        } else {
            CHECK_NEAR(s.pos[2], 160.f, 0.1f);
            CHECK(s.on_ground && s.pos[0] > 90.f);  // over the top
            CHECK_NEAR(s.pos[1], 10.f, 0.1f);  // nobody pulls them to its middle: it is the world's
        }
    }
}

// One on something that moves (c11m2's crane): climbed where it is now, and only while that is solid.
TEST(ladders_on_what_moves) {
    BoxMap m;
    m.box(-512, -512, -16, 512, 512, 0);
    const float lo[3] = {100, -100, 300}, hi[3] = {200, 100, 460};
    const int e = m.entity("\"classname\" \"func_brush\"\n", lo, hi);
    CHECK_EQ(e, 1);
    m.brushes.back().contents = vmapfmt::CONTENTS_LADDER | vmapfmt::CONTENTS_GRATE | vmapfmt::CONTENTS_MOVEABLE;
    coll::World w;
    w.init(m.view());
    CHECK_EQ(w.ladder_brushes().size(), static_cast<size_t>(1));
    move::Ladder L;
    L.brush = static_cast<int>(w.ladder_brushes()[0]);
    L.normal[0] = 0, L.normal[2] = 1;
    move::Input in;
    in.ladders = &L;
    in.ladder_count = 1;
    in.pitch_deg = -40;
    in.forward = 1;
    auto climbs = [&]() {
        move::Params p;
        move::State s;
        const float at[3] = {60, 30, 0};
        move::spawn(s, at, w, p);
        for (int i = 0; i < 130; ++i) move::update(s, in, 1.f / 60.f, w, p);
        return s;
    };
    CHECK_NEAR(climbs().pos[2], 0.f, 0.1f);  // it hangs overhead
    float xf[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -300};
    w.set_model(0, xf, true);
    float mn[3], mx[3];
    move::ladder_bounds(w, L, mn, mx);
    CHECK_NEAR(mn[2], 0.f, 0.01f);
    CHECK_NEAR(mx[2], 160.f, 0.01f);
    const move::State up = climbs();
    CHECK_NEAR(up.pos[2], 160.f, 0.1f);
    CHECK_NEAR(up.pos[1], 0.f, 8.f);  // [Bin] towards the middle of what it belongs to
    w.set_model(0, xf, false);
    CHECK(climbs().pos[2] < 1.f && climbs().pos[0] > 110.f);  // gone: walked through
}

TEST_MAIN()

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 the physics of solid bodies (source/game/rigid.h).
#include "test.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

#include "box_map.h"
#include "phys_shapes.h"
#include "rigid.h"

namespace {

constexpr float kStep = 1.f / 60.f;
struct At {
    float m[12];
    At(float x, float y, float z, float yaw = 0, float pitch = 0) {  // pitch about y
        const float c = std::cos(yaw), s = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
        const float r[12] = {c * cp, -s, c * sp, x, s * cp, c, s * sp, y, -sp, 0, cp, z};
        std::memcpy(m, r, sizeof m);
    }
};
rigid::Params params() {
    rigid::Params p;
    p.mask = vmapfmt::MASK_SOLID;
    return p;
}
void run(rigid::Sim& s, const coll::World& w, float seconds, float dt = kStep) {
    for (float t = 0; t < seconds; t += dt) s.step(dt, w, params());
}
struct Room {
    BoxMap map;
    coll::World w;
    PhysShapes sh;
    rigid::Sim s;
    void open() { w.init(map.view()), s.init(sh.view()); }
};

}  // namespace

TEST(a_box_falls_and_lies_still) {
    Room r;
    r.map.box(-512, -512, -16, 512, 512, 0);
    const uint32_t box = r.sh.box(32, 24, 16, 30);
    r.open();
    const int i = r.s.add(box, At(0, 0, 100).m, 0, 7);
    r.s.wake(i);
    // Half g t^2: after a quarter of a second it is 25 units lower.
    run(r.s, r.w, 0.25f);
    CHECK_NEAR(r.s.body(i).x[2], 100 - 25, 1.5);
    run(r.s, r.w, 3);
    const rigid::Body& b = r.s.body(i);
    std::printf("  it lies at %.2f (8 is flat), %d awake\n", b.x[2], r.s.awake());
    CHECK_NEAR(b.x[2], 8, 0.2);
    CHECK(b.asleep);
    CHECK(b.R[8] > 0.9999f);
    CHECK_NEAR(b.x[0], 0, 0.5);
    CHECK_EQ(b.tag, 7);
    CHECK_EQ(r.s.awake(), 0);
}

TEST(a_tilted_box_comes_down_flat) {
    Room r;
    r.map.box(-512, -512, -16, 512, 512, 0);
    const uint32_t box = r.sh.box(32, 24, 16, 30);
    r.open();
    int flat = 0, asleep = 0;
    for (int k = 0; k < 24; ++k) {
        const int i = r.s.add(box, At(-400.f + 160.f * float(k % 6), -300.f + 160.f * float(k / 6), 60, 0.3f * float(k), 0.13f * float(k)).m, 0, k);
        r.s.wake(i);
    }
    run(r.s, r.w, 5);
    for (int i = 0; i < 24; ++i) {
        const rigid::Body& b = r.s.body(i);
        asleep += b.asleep;
        const float up = std::max({std::fabs(b.R[6]), std::fabs(b.R[7]), std::fabs(b.R[8])});
        const float half = std::fabs(b.R[6]) > 0.9f ? 16.f : std::fabs(b.R[7]) > 0.9f ? 12.f : 8.f;
        flat += up > 0.9995f && std::fabs(b.x[2] - half) < 0.3f;
    }
    std::printf("  %d of 24 lie flat, %d asleep\n", flat, asleep);
    CHECK_EQ(flat, 24);
    CHECK_EQ(asleep, 24);
}

TEST(friction_holds_on_a_slope_and_not_on_a_steeper_one) {
    // Two boxes on a ramp made of one slanted brush: friction 0.8 * 0.8 = 0.64 holds up to 32.6 degrees.
    for (const float degrees : {25.f, 40.f}) {
        Room r;
        const float a = degrees * 0.0174533f;
        r.map.box(-1024, -512, -512, 1024, 512, 512);
        vmapfmt::Plane top{{std::sin(a), 0, std::cos(a)}, 0};  // it falls towards +x
        r.map.planes.push_back(top);
        r.map.brushes[0].plane_count = 7;
        const uint32_t box = r.sh.box(32, 32, 16, 30);
        r.open();
        const int i = r.s.add(box, At(8.1f * std::sin(a), 0, 8.1f * std::cos(a), 0, a).m, 0, 0);
        const float x0 = r.s.body(i).x[0];
        r.s.wake(i);
        run(r.s, r.w, 1);
        const float slid = (r.s.body(i).x[0] - x0) / std::cos(a), want = degrees < 30 ? 0.f : 0.5f * 800.f * (std::sin(a) - 0.64f * std::cos(a));
        std::printf("  %.0f degrees: it slid %.1f units in a second (%.1f by the book)\n", degrees, slid, want);
        CHECK_NEAR(slid, want, degrees < 30 ? 0.5 : 0.1 * want);
    }
}

TEST(a_pile_stays_up) {
    Room r;
    r.map.box(-512, -512, -16, 512, 512, 0);
    const uint32_t box = r.sh.box(32, 32, 32, 40);
    r.open();
    for (int k = 0; k < 6; ++k) r.s.wake(r.s.add(box, At(0, 0, 16.f + 32.2f * float(k)).m, 0, k));
    run(r.s, r.w, 4);
    for (int k = 0; k < 6; ++k) {
        std::printf("  %d at %.2f %.2f %.2f\n", k, r.s.body(k).x[0], r.s.body(k).x[1], r.s.body(k).x[2]);
        CHECK_NEAR(r.s.body(k).x[2], 16 + 32 * k, 1.6);
        CHECK_NEAR(r.s.body(k).x[0], 0, 1.0);
    }
    CHECK_EQ(r.s.awake(), 0);
    // The lowest is taken away: the others come down.
    r.s.remove(0);
    run(r.s, r.w, 3);
    CHECK_NEAR(r.s.body(1).x[2], 16, 1.5);
    CHECK_NEAR(r.s.body(5).x[2], 16 + 32 * 4, 4.0);
}

TEST(it_slides_over_the_seam_of_two_floors) {
    Room r;
    for (int k = 0; k < 16; ++k) r.map.box(-512.f + 64.f * float(k), -512, -16, -448.f + 64.f * float(k), 512, 0);
    const uint32_t ice = r.sh.material(0.05f, 0, 2000), box = r.sh.box(32, 24, 16, 30, ice);
    r.open();
    const int i = r.s.add(box, At(-440, 0, 8.05f).m, 0, 0);
    const float v[3] = {400, 0, 0}, w[3] = {0, 0, 0};
    r.s.set_velocity(i, v, w);
    float highest = 0, slowest = 1e9f;
    for (int k = 0; k < 90; ++k) {
        r.s.step(kStep, r.w, params());
        highest = std::max(highest, r.s.body(i).x[2]);
        slowest = std::min(slowest, r.s.body(i).v[0]);
    }
    std::printf("  over 9 seams: never higher than %.2f (8 is flat), never slower than %.0f\n", highest, slowest);
    CHECK(highest < 8.6f);
    CHECK(slowest > 330);
    CHECK(r.s.body(i).x[0] > 60);
}

TEST(nothing_goes_through_a_wall) {
    int out = 0, n = 0;
    for (const float speed : {300.f, 700.f, 1200.f, 2000.f})
        for (int k = 0; k < 12; ++k) {
            Room r;
            r.map.box(-4096, -4096, -16, 4096, 4096, 0);
            r.map.box(200, -4096, 0, 204, 4096, 2048);
            const uint32_t can = r.sh.box(6, 6, 10, 2), plank = r.sh.box(60, 8, 2, 15);
            r.open();
            const int i = r.s.add(k & 1 ? can : plank, At(0, 0, 60, 0.4f * float(k), 0.3f * float(k)).m, 0, 0);
            const float a = 0.05f * float(k), v[3] = {speed * std::cos(a), speed * std::sin(a), 100}, w[3] = {3, float(k), 2};
            r.s.set_velocity(i, v, w);
            run(r.s, r.w, 2, k % 3 ? kStep : 1.f / 25.f);
            const float* x = r.s.body(i).x;
            ++n;
            if (x[0] > 204 || x[2] < -2) ++out, std::printf("  %d at %.0f: ends at %.0f %.0f %.0f\n", k, speed, x[0], x[1], x[2]);
        }
    std::printf("  %d of %d went through\n", out, n);
    CHECK_EQ(out, 0);
}

TEST(what_they_hit_is_told_and_moved) {
    Room r;
    r.map.box(-512, -512, -16, 512, 512, 0);
    const uint32_t light = r.sh.box(16, 16, 16, 5), heavy = r.sh.box(16, 16, 16, 500);
    r.open();
    const int a = r.s.add(heavy, At(-60, 0, 8.05f).m, 0, 1), b = r.s.add(light, At(0, 0, 8.05f).m, 0, 2);
    const float v[3] = {300, 0, 0}, w[3] = {0, 0, 0};
    r.s.set_velocity(a, v, w);
    bool met = false;
    float was = 0;
    for (int k = 0; k < 30 && !met; ++k) {
        r.s.step(kStep, r.w, params());
        for (const rigid::Impact& im : r.s.impacts())
            if ((im.a == a && im.b == b) || (im.a == b && im.b == a)) met = true, was = im.speed;
    }
    std::printf("  met at %.0f; then the light one moves at %.0f, the heavy one at %.0f\n", was, r.s.body(b).v[0], r.s.body(a).v[0]);
    CHECK(met);
    CHECK(was > 180 && was < 301);
    CHECK(r.s.body(b).v[0] > r.s.body(a).v[0]);
    CHECK(r.s.body(a).v[0] > 0.9f * was * 0.9f);
}

TEST(a_push_high_up_tips_it_over_and_one_low_down_does_not) {
    for (const float at : {6.f, 60.f}) {
        Room r;
        r.map.box(-512, -512, -16, 512, 512, 0);
        const uint32_t box = r.sh.box(16, 16, 64, 30);
        r.open();
        const int i = r.s.add(box, At(0, 0, 32.05f).m, 0, 0);
        const float push[3] = {30 * 90, 0, 0}, where[3] = {-8, 0, at};
        r.s.push(i, push, where);
        run(r.s, r.w, 3);
        std::printf("  pushed at %.0f: its up is %.2f\n", at, r.s.body(i).R[8]);
        CHECK(at > 30 ? r.s.body(i).R[8] < 0.2f : r.s.body(i).R[8] > 0.99f);
    }
}

TEST(a_lift_carries_it) {
    Room r;
    r.map.box(-512, -512, -16, 512, 512, 0);
    const float lo[3] = {-64, -64, 0}, hi[3] = {64, 64, 8};
    r.map.entity("\"classname\" \"func_movelinear\"\n", lo, hi);
    const uint32_t box = r.sh.box(32, 32, 32, 40);
    r.open();
    const int i = r.s.add(box, At(0, 0, 24.05f).m, 0, 0);
    r.s.wake(i);
    float worst = 0;
    for (int k = 0; k <= 120; ++k) {  // up at 100 a second for two seconds
        const float xf[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 100.f * float(k) * kStep};
        r.w.set_model(0, xf, true);
        r.s.step(kStep, r.w, params());
        if (k > 10) worst = std::max(worst, std::fabs(r.s.body(i).x[2] - (24 + xf[11])));
    }
    std::printf("  at most %.2f units off the lift\n", worst);
    CHECK(worst < 2.5f);
    CHECK(!r.s.body(i).asleep);
    run(r.s, r.w, 2);
    CHECK_NEAR(r.s.body(i).x[2], 224, 0.3);
    CHECK(r.s.body(i).asleep);
}

TEST(joints_hold) {
    Room r;
    r.map.box(-512, -512, -16, 512, 512, 0);
    const uint32_t link = r.sh.box(4, 4, 20, 3), door = r.sh.box(48, 2, 96, 40);
    r.open();
    // A chain of eight, hung up at 400, its end pulled aside.
    int last = -1;
    std::vector<int> chain;
    for (int k = 0; k < 8; ++k) {
        const int i = r.s.add(link, At(0, 0, 390.f - 20.f * float(k)).m, 0, 0);
        rigid::Joint j;
        j.a = i, j.b = last;
        j.at_a[2] = 10;
        if (last < 0) j.at_b[2] = 400;
        else j.at_b[2] = -10;
        r.s.join(j);
        chain.push_back(last = i);
    }
    const float push[3] = {3 * 300, 0, 0};
    r.s.push(last, push, nullptr);
    float longest = 0, aside = 0;
    for (int k = 0; k < 240; ++k) {
        r.s.step(kStep, r.w, params());
        const float* x = r.s.body(last).x;
        const float d = std::sqrt(x[0] * x[0] + x[1] * x[1] + (400 - x[2]) * (400 - x[2]));
        longest = std::max(longest, d), aside = std::max(aside, std::fabs(x[0]));
    }
    std::printf("  the chain's end: at most %.1f from its hook (150), %.0f aside\n", longest, aside);
    CHECK(longest < 153);
    CHECK(aside > 15);
    // A door on its hinge.
    const int d = r.s.add(door, At(100 + 24, 100, 60).m, 0, 0);
    rigid::Joint h;
    h.kind = rigid::Joint::Hinge, h.a = d;
    h.at_a[0] = -24, h.at_b[0] = 100, h.at_b[1] = 100, h.at_b[2] = 60;
    r.s.join(h);
    const float kick[3] = {0, 40 * 60, 0}, at[3] = {148, 100, 60};
    r.s.push(d, kick, at);
    float up = 1, off = 0;
    for (int k = 0; k < 120; ++k) {
        r.s.step(kStep, r.w, params());
        const rigid::Body& b = r.s.body(d);
        up = std::min(up, b.R[8]);
        off = std::max(off, std::fabs(std::hypot(b.x[0] - 100, b.x[1] - 100) - 24));
    }
    std::printf("  the door: upright %.4f, %.2f off its hinge, turned to %.2f\n", up, off, r.s.body(d).R[0]);
    CHECK(up > 0.999f);
    CHECK(off < 0.5f);
    CHECK(r.s.body(d).R[0] < 0.7f);
}

TEST(wood_floats_and_metal_sinks) {
    Room r;
    r.map.box(-512, -512, -16, 512, 512, 0);
    r.map.box(-512, -512, 0, 512, 512, 200, vmapfmt::CONTENTS_WATER);
    const uint32_t wood = r.sh.box(32, 32, 16, 20, r.sh.material(0.8f, 0.1f, 700)), metal = r.sh.box(32, 32, 16, 100, r.sh.material(0.8f, 0.1f, 2700));
    r.open();
    const int a = r.s.add(wood, At(-100, 0, 100).m, 0, 0), b = r.s.add(metal, At(100, 0, 100).m, 0, 0);
    r.s.wake(a), r.s.wake(b);
    run(r.s, r.w, 8);
    std::printf("  wood at %.1f, metal at %.1f (water up to 200)\n", r.s.body(a).x[2], r.s.body(b).x[2]);
    CHECK(r.s.body(a).x[2] > 190 && r.s.body(a).x[2] < 206);
    CHECK_NEAR(r.s.body(b).x[2], 8, 0.3);
}

TEST(debris_moves_nothing_and_a_line_finds_it) {
    Room r;
    r.map.box(-512, -512, -16, 512, 512, 0);
    const uint32_t box = r.sh.box(32, 32, 32, 40), bit = r.sh.box(6, 6, 6, 40);
    r.open();
    const int a = r.s.add(box, At(0, 0, 16).m, 0, 0), b = r.s.add(bit, At(-60, 0, 10).m, rigid::kDebris | rigid::kLight, 0);
    const float v[3] = {600, 0, 0}, w[3] = {0, 0, 0};
    r.s.set_velocity(b, v, w);
    run(r.s, r.w, 2);
    CHECK_NEAR(r.s.body(a).x[0], 0, 0.01);
    CHECK(r.s.body(b).x[0] < -18);
    const float* x = r.s.body(b).x;
    const float from[3] = {x[0], x[1], 100}, to[3] = {x[0], x[1], -100};
    float t = 1, n[3] = {0, 0, 0};
    CHECK_EQ(r.s.line(from, to, &t, n, true), b);
    CHECK_NEAR(100 - 200 * t, 6, 0.5);
    CHECK(n[2] > 0.99f);
    const float lo[3] = {-20, -20, 30}, hi[3] = {20, 20, 60}, above[3] = {-20, -20, 33};
    CHECK(r.s.in_box(a, lo, hi));
    CHECK(!r.s.in_box(a, above, hi));
}

TEST(a_bad_file_is_refused) {
    PhysShapes sh;
    sh.box(10, 10, 10, 5);
    sh.box(20, 10, 10, 5);
    sh.body(3, 1, 1);
    const std::vector<uint8_t> good = sh.bytes();
    vphysfmt::View v;
    CHECK(vphysfmt::parse(good.data(), good.size(), &v));
    CHECK_EQ(v.body_count, 1u);
    for (size_t n = 0; n < good.size(); n += 7) CHECK(!vphysfmt::parse(good.data(), n, &v));
    uint32_t seed = 1;
    int taken = 0;
    for (int k = 0; k < 20000; ++k) {
        std::vector<uint8_t> bad = good;
        for (int j = 0; j < 3; ++j) seed = seed * 1664525u + 1013904223u, bad[seed % 320] = static_cast<uint8_t>(seed >> 24);
        if (!vphysfmt::parse(bad.data(), bad.size(), &v)) continue;
        ++taken;
        for (uint32_t i = 0; i < v.shape_count; ++i) CHECK(v.shapes[i].first_piece + v.shapes[i].piece_count <= v.piece_count);
    }
    std::printf("  %d of 20000 altered files can still be read, and point nowhere outside\n", taken);
}

// Real maps, when they have been converted (build/phys): what the converter laid down lies still when it wakes, nothing
// falls through the ground, and what it takes.
namespace {
std::vector<uint8_t> read(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
}  // namespace
TEST(the_props_of_real_maps) {
    for (const char* name : {"c6m1_riverbank", "c11m2_offices", "c2m1_highway", "c8m4_interior", "c1m2_streets", "c5m3_cemetery"}) {
        const std::string dir = std::string(PHYS_MAPS) + "/" + name + "/maps/" + name;
        const std::vector<uint8_t> map = read(dir + ".vmap"), phys = read(dir + ".vphys");
        vmapfmt::VmapView mv;
        vphysfmt::View pv;
        const char* err = nullptr;
        if (map.empty() || !vmapfmt::parse_vmap(map.data(), map.size(), &mv, &err) || !vphysfmt::parse(phys.data(), phys.size(), &pv)) {
            std::printf("  %s is not there\n", name);
            continue;
        }
        coll::World w;
        w.init(mv);
        rigid::Sim s;
        s.init(&pv);
        std::vector<int> model_of(16384, -1);
        for (uint32_t m = 0; m < mv.header->brush_models.count; ++m)
            if (mv.brush_models[m].entity < model_of.size()) model_of[mv.brush_models[m].entity] = int(m);
        // [SDK] props.h: 1 it sleeps until something touches it, 8 it doesn't move. (Here the first are left asleep.)
        std::vector<int> flags(16384, 0);
        const std::string text(mv.entities, mv.entities_size);
        int e = -1;
        for (size_t at = 0; (at = text.find_first_of("{\"", at)) != std::string::npos; ++at) {
            if (text[at] == '{') { ++e; continue; }
            if (text.compare(at, 14, "\"spawnflags\" \"") == 0 && e >= 0 && e < 16384) flags[size_t(e)] = std::atoi(text.c_str() + at + 14);
            at = text.find('\n', at);
            if (at == std::string::npos) break;
        }
        std::vector<int> all;
        for (uint32_t k = 0; k < pv.body_count; ++k) {
            const vphysfmt::Body& b = pv.bodies[k];
            if (b.flags) continue;
            const int i = s.add(b.shape, mv.prop_instances[b.instance].xform, flags[size_t(b.entity)] & 8 ? uint32_t(rigid::kFixed) : 0u, int(k));
            const int m = b.entity >= 0 && size_t(b.entity) < model_of.size() ? model_of[size_t(b.entity)] : -1;
            if (m >= 0) s.set_model(i, m), w.set_hidden(uint32_t(m), true);
            if (!(flags[size_t(b.entity)] & 9)) all.push_back(i);
        }
        // One small group after the other wakes.
        int moved = 0, awake = 0, lost = 0;
        double steps = 0, us = 0, worst = 0, contacts = 0, bodies = 0;
        for (size_t at = 0; at < all.size(); at += 24) {
            std::vector<std::array<float, 3>> was;
            for (size_t k = at; k < std::min(at + 24, all.size()); ++k) s.wake(all[k]), was.push_back({s.body(all[k]).x[0], s.body(all[k]).x[1], s.body(all[k]).x[2]});
            for (int k = 0; k < 150; ++k) {
                bodies += s.awake();
                const auto t0 = std::chrono::steady_clock::now();
                s.step(kStep, w, params());
                const double t = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
                us += t, worst = std::max(worst, t), ++steps, contacts += s.contacts();
            }
            for (size_t k = at; k < std::min(at + 24, all.size()); ++k) {
                const float* x = s.body(all[k]).x;
                const auto& o = was[k - at];
                const float d = std::sqrt((x[0] - o[0]) * (x[0] - o[0]) + (x[1] - o[1]) * (x[1] - o[1]) + (x[2] - o[2]) * (x[2] - o[2]));
                moved += d > 4;
                lost += o[2] - x[2] > 200;
                if (d > 40 && std::getenv("PHYS_DEBUG"))
                    std::printf("    body %d entity %d moved %.0f (%.0f down) from %.0f %.0f %.0f\n", all[k], pv.bodies[s.body(all[k]).tag].entity, d, o[2] - x[2], o[0], o[1], o[2]);
            }
            awake = s.awake();
        }
        std::printf("  %-16s %4zu bodies: %3d moved over 4 units, %d fell far, %d never slept; a step %.0f us (%.0f at most), %.1f awake, %.0f contacts\n", name, all.size(), moved, lost,
                    awake, us / steps, worst, bodies / steps, contacts / steps);
        CHECK(lost <= int(all.size() / 50));
    }
}

TEST_MAIN()

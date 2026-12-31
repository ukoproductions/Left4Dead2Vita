// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 25: the particle simulation (source/game/particles.cpp) on the game's own systems, converted
// by pcf_convert from the install's .pcf files.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <cstring>
#include <thread>

#include "gamefs.h"
#include "particles.h"
#include "pcf_convert.h"
#include "test.h"

namespace {

#ifndef L4D2_GAME_DIR
#define L4D2_GAME_DIR ""
#endif

struct Fixture {
    pcfc::Result r;
    particles::System sys;
    bool ok = false;
};

Fixture& fixture() {
    static Fixture f;
    static bool tried = false;
    if (tried) return f;
    tried = true;
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) {
        std::printf("  (no game install: %s)\n", err.c_str());
        return f;
    }
    if (!pcfc::convert(fs, {"weapon_muzzle_flash_pistol_FP", "blood_impact_infected_01", "blood_impact_headshot_01"}, &f.r, &err)) {
        std::printf("  convert: %s\n", err.c_str());
        return f;
    }
    const char* e = nullptr;
    f.ok = f.sys.load(f.r.vpcf.data(), f.r.vpcf.size(), &e);
    if (!f.ok) std::printf("  load: %s\n", e ? e : "?");
    return f;
}

bool finite_particles(const particles::System& s) {
    for (const auto& in : s.instances())
        for (const auto& p : in.p) {
            for (int k = 0; k < 3; ++k)
                if (!std::isfinite(p.pos[k]) || !std::isfinite(p.vel[k])) return false;
            if (!std::isfinite(p.radius) || !std::isfinite(p.alpha) || p.alpha < -1e-4f || p.alpha > 1.0001f) return false;
        }
    return true;
}

}  // namespace

TEST(converted_systems_load) {
    Fixture& f = fixture();
    CHECK(f.ok);
    if (!f.ok) return;
    CHECK(f.sys.view().find("weapon_muzzle_flash_pistol_FP") >= 0);
    CHECK(f.sys.view().find("blood_impact_red_01_goop") >= 0);
    const auto& s = f.sys.view().systems[f.sys.view().find("weapon_muzzle_flash_pistol_main2")];
    CHECK_NEAR(s.max_dt, 0.0075f, 1e-6f);
    CHECK_EQ(s.min_frames, 1u);
    CHECK(s.flags == 0u || s.flags == vpcf::SYS_VIEW_MODEL);
    CHECK(f.sys.view().systems[f.sys.view().find("weapon_muzzle_flash_pistol_FP")].flags & vpcf::SYS_VIEW_MODEL);
}

// A 30 fps frame is longer than the flash's particles live; "minimum rendered frames" must still
// leave particles for the first drawn frame, and the effect must end soon after.
TEST(muzzle_flash_is_seen_for_one_frame_and_ends) {
    Fixture& f = fixture();
    if (!f.ok) return;
    particles::System& s = f.sys;
    particles::ControlPoint cp;
    cp.pos[0] = 100.f;
    const int id = s.start("weapon_muzzle_flash_pistol_FP", cp);
    CHECK(id > 0);
    s.update(1.f / 30.f);
    int flash = 0, core = 0, sparks = 0;
    const int main2 = s.view().find("weapon_muzzle_flash_pistol_main2");
    const int core2 = s.view().find("weapon_muzzle_flash_pistol_core2");
    const int sp = s.view().find("weapon_muzzle_flash_sparks5");
    for (const auto& in : s.instances()) {
        if (in.def == main2) flash += static_cast<int>(in.p.size());
        if (in.def == core2) core += static_cast<int>(in.p.size());
        if (in.def == sp) sparks += static_cast<int>(in.p.size());
    }
    std::printf("  first frame: flash %d core %d sparks %d (total %d)\n", flash, core, sparks, s.particle_count());
    CHECK(flash > 0);
    CHECK(core > 0);
    CHECK(finite_particles(s));
    s.drawn();
    float t = 1.f / 30.f;
    while (s.alive(id) && t < 5.f) {
        s.update(1.f / 30.f);
        s.drawn();
        CHECK(finite_particles(s));
        t += 1.f / 30.f;
    }
    std::printf("  effect ended after %.2f s\n", t);
    CHECK(!s.alive(id));
    CHECK(t < 2.f);  // the smoke lives at most 1 s
}

TEST(blood_sprays_toward_the_shooter_and_fades) {
    Fixture& f = fixture();
    if (!f.ok) return;
    particles::System& s = f.sys;
    particles::ControlPoint cp;  // forward +x: toward the shooter
    cp.pos[2] = 50.f;
    const int id = s.start("blood_impact_infected_01", cp);
    CHECK(id > 0);
    s.update(1.f / 30.f);
    s.drawn();
    const int n0 = s.particle_count();
    std::printf("  first frame: %d particles in %d systems\n", n0, static_cast<int>(s.instances().size()));
    CHECK(n0 >= 25);  // [Data] the backspray alone emits 25
    // The goop flies forward and up (its local speed: x 96..132, z 24..50).
    const int main = s.view().find("blood_impact_red_01_goop");
    float vx = 0, vz = 0;
    int nm = 0;
    for (const auto& in : s.instances())
        if (in.def == main)
            for (const auto& p : in.p) {
                vx += p.vel[0];
                vz += p.vel[2];
                ++nm;
            }
    CHECK(nm > 0 && vx / static_cast<float>(nm) > 30.f);
    CHECK(nm > 0 && vz > 0.f);
    float t = 1.f / 30.f;
    int max_n = n0;
    while (s.alive(id) && t < 5.f) {
        s.update(1.f / 30.f);
        s.drawn();
        CHECK(finite_particles(s));
        if (s.particle_count() > max_n) max_n = s.particle_count();
        t += 1.f / 30.f;
    }
    std::printf("  ended after %.2f s, at most %d particles\n", t, max_n);
    CHECK(!s.alive(id));
    CHECK(t <= 3.f);
}

TEST(headshot_blood_runs_and_ends) {
    Fixture& f = fixture();
    if (!f.ok) return;
    particles::System& s = f.sys;
    particles::ControlPoint cp;
    const float down[3][3] = {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}};
    std::memcpy(cp.axis, down, sizeof down);
    const int id = s.start("blood_impact_headshot_01", cp);
    CHECK(id > 0);
    int max_n = 0;
    float t = 0;
    while (s.alive(id) && t < 10.f) {
        s.update(1.f / 30.f);
        s.drawn();
        CHECK(finite_particles(s));
        if (s.particle_count() > max_n) max_n = s.particle_count();
        t += 1.f / 30.f;
    }
    std::printf("  headshot: at most %d particles, ended after %.2f s\n", max_n, t);
    CHECK(max_n > 0);
    CHECK(!s.alive(id));
}

TEST(sheet_frames_stay_inside_the_texture) {
    Fixture& f = fixture();
    if (!f.ok) return;
    particles::System& s = f.sys;
    particles::ControlPoint cp;
    s.start("blood_impact_infected_01", cp);
    s.start("weapon_muzzle_flash_pistol_FP", cp);
    int checked = 0;
    for (int frame = 0; frame < 30; ++frame) {
        s.update(1.f / 30.f);
        s.drawn();
        for (const auto& in : s.instances()) {
            const vpcf::System& d = s.view().systems[in.def];
            if (d.material == vpcf::kNone) continue;
            const vpcf::Op* r = particles::draw_op(s.view(), d);
            for (const auto& p : in.p) {
                float uv[4], uv2[4];
                const float b = particles::frame_uv(s.view(), s.view().materials[d.material], r, p, uv, uv2);
                CHECK(b >= 0.f && b <= 1.f);
                for (float u : uv) CHECK(u >= 0.f && u <= 1.f);
                for (float u : uv2) CHECK(u >= 0.f && u <= 1.f);
                CHECK(uv[2] > uv[0] && uv[3] > uv[1]);
                ++checked;
            }
        }
    }
    std::printf("  %d sprite frames checked\n", checked);
    CHECK(checked > 0);
}

TEST(many_effects_stay_cheap) {
    Fixture& f = fixture();
    if (!f.ok) return;
    particles::System& s = f.sys;
    // A busy moment: 30 blood hits and 10 shots in flight [Ours: a stress case].
    particles::ControlPoint cp;
    for (int i = 0; i < 30; ++i) {
        cp.pos[0] = static_cast<float>(i) * 10.f;
        s.start("blood_impact_infected_01", cp);
    }
    for (int i = 0; i < 10; ++i) s.start("weapon_muzzle_flash_pistol_FP", cp);
    int peak = 0;
    for (int frame = 0; frame < 60; ++frame) {
        s.update(1.f / 30.f);
        s.drawn();
        if (s.particle_count() > peak) peak = s.particle_count();
    }
    std::printf("  peak %d particles\n", peak);
    CHECK(peak > 0);
    CHECK(s.particle_count() == 0);
}

// The c1m1 fires (task 25, fire): converted the same way, by name.
Fixture& fire_fixture() {
    static Fixture f;
    static bool tried = false;
    if (tried) return f;
    tried = true;
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) return f;
    if (!pcfc::convert(fs, {"emergency_light_strobe", "inferno_grow", "molotov_groundfire_low", "c1m1_fire_particles_1", "fire_window_hotel"},
                       &f.r, &err)) {
        std::printf("  convert: %s\n", err.c_str());
        return f;
    }
    const char* e = nullptr;
    f.ok = f.sys.load(f.r.vpcf.data(), f.r.vpcf.size(), &e);
    if (!f.ok) std::printf("  load: %s\n", e ? e : "?");
    return f;
}

int count_of(const particles::System& s, const char* system) {
    const int d = s.view().find(system);
    int n = 0;
    for (const auto& in : s.instances())
        if (in.def == d) n += static_cast<int>(in.p.size());
    return n;
}

// [Data] the strobe's emitter has a fade-in window at 0.8 of a 1 s fade-oscillate period:
// [Bin] the emitter runs only while its strength is above 0, so it flashes once a second.
TEST(strobe_emits_only_in_its_window) {
    Fixture& f = fire_fixture();
    if (!f.ok) return;
    particles::System& s = f.sys;
    particles::ControlPoint cp;
    const int id = s.start("emergency_light_strobe", cp);
    CHECK(id > 0);
    float t = 0;
    int before = -1, during = 0;
    while (t < 0.95f) {
        s.update(1.f / 60.f);
        s.drawn();
        t += 1.f / 60.f;
        if (t > 0.7f && t < 0.75f) before = count_of(s, "emergency_light_strobe");
        if (t > 0.85f) during = std::max(during, count_of(s, "emergency_light_strobe"));
    }
    std::printf("  strobe: %d particles at 0.7 s, %d after 0.85 s\n", before, during);
    CHECK_EQ(before, 0);
    CHECK(during > 0);
    CHECK(finite_particles(s));
    s.kill(id);
    CHECK(!s.alive(id));
}

// [Data] inferno_grow places flames at a random control point up to the highest supplied,
// which grows over 2 s ([Bin] "randomly distribute to highest supplied Control Point").
TEST(fire_spreads_to_its_control_points) {
    Fixture& f = fire_fixture();
    if (!f.ok) return;
    particles::System& s = f.sys;
    particles::ControlPoint cps[6];
    for (int i = 0; i < 6; ++i) cps[i].pos[0] = 100.f * static_cast<float>(i);
    const int id = s.start("inferno_grow", cps, 6);
    CHECK(id > 0);
    float far_early = 0, far_late = 0;
    int peak = 0;
    for (int frame = 0; frame < 30 * 6; ++frame) {
        s.update(1.f / 30.f);
        s.drawn();
        float far = 0;
        for (const auto& in : s.instances())
            for (const auto& p : in.p) far = std::max(far, p.pos[0]);
        if (frame == 5) far_early = far;
        far_late = std::max(far_late, far);
        peak = std::max(peak, s.particle_count());
        CHECK(finite_particles(s));
    }
    std::printf("  inferno_grow: furthest x %.0f after 0.2 s, %.0f by 6 s; peak %d particles\n", far_early, far_late, peak);
    CHECK(far_early < 300.f);
    CHECK(far_late > 400.f);
    // Stop: no more emission, the particles live out.
    s.stop(id);
    float t = 0;
    while (s.alive(id) && t < 20.f) {
        s.update(1.f / 30.f);
        s.drawn();
        t += 1.f / 30.f;
    }
    std::printf("  stopped: gone after %.2f s\n", t);
    CHECK(!s.alive(id));
}

TEST(map_fires_run_within_budget) {
    Fixture& f = fire_fixture();
    if (!f.ok) return;
    particles::System& s = f.sys;
    particles::ControlPoint cps[4];
    for (int i = 0; i < 4; ++i) cps[i].pos[1] = 64.f * static_cast<float>(i);
    const char* names[] = {"molotov_groundfire_low", "c1m1_fire_particles_1", "fire_window_hotel"};
    int ids[3];
    for (int i = 0; i < 3; ++i) {
        ids[i] = s.start(names[i], cps, 4);
        CHECK(ids[i] > 0);
    }
    int peak = 0;
    for (int frame = 0; frame < 30 * 8; ++frame) {
        s.update(1.f / 30.f);
        s.drawn();
        peak = std::max(peak, s.particle_count());
        CHECK(finite_particles(s));
    }
    std::printf("  three fires: peak %d particles\n", peak);
    CHECK(peak > 0);
    for (int id : ids) s.kill(id);
    CHECK(s.particle_count() == 0);
}

// 0.55.11: [Bin] the renderers' visibility inputs, converted from the game's own systems.
TEST(visibility_inputs_convert_and_scale) {
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) return;
    pcfc::Result r;
    CHECK(pcfc::convert(fs, {"steam_doorway", "burning_character_glow"}, &r, &err));
    particles::System sys;
    const char* e = nullptr;
    CHECK(sys.load(r.vpcf.data(), r.vpcf.size(), &e));
    const vpcf::View& v = sys.view();
    using namespace vpcf;
    // steam_doorway: distance 450..950 takes the alpha from 1 to 0; its pixel input is off (the
    // file's input minimum 1 equals the default maximum).
    const int sd = v.find("steam_doorway");
    CHECK(sd >= 0);
    if (sd < 0) return;
    const Op* op = particles::draw_op(v, v.systems[sd]);
    CHECK(op != nullptr);
    if (!op) return;
    const float* p = op->p + kVisFirst;
    CHECK_NEAR(p[VIS_CP], 0.f, 1e-6f);
    CHECK_NEAR(p[VIS_DIST_MIN], 450.f, 1e-3f);
    CHECK_NEAR(p[VIS_DIST_MAX], 950.f, 1e-3f);
    CHECK_NEAR(p[VIS_ALPHA_MIN], 1.f, 1e-6f);
    CHECK_NEAR(p[VIS_ALPHA_MAX], 0.f, 1e-6f);
    CHECK_NEAR(p[VIS_RADIUS_MIN], 1.f, 1e-6f);  // the binary's defaults where the file is silent
    CHECK_NEAR(p[VIS_RADIUS_MAX], 1.f, 1e-6f);
    CHECK_NEAR(p[VIS_PROXY_RADIUS], 1.f, 1e-6f);
    CHECK(particles::vis_enabled(v, *op));
    CHECK(!particles::vis_uses_pixels(*op));
    particles::Instance in;
    in.cp.resize(3);
    in.cp_count = 1;
    in.cp[0].pos[0] = 100.f;
    const float near_eye[3] = {-200, 0, 0}, mid_eye[3] = {-600, 0, 0}, far_eye[3] = {-900, 0, 0};
    CHECK_NEAR(particles::vis_scales(*op, in, near_eye, 0.f).alpha, 1.f, 1e-5f);
    CHECK_NEAR(particles::vis_scales(*op, in, mid_eye, 0.f).alpha, 0.5f, 1e-5f);
    CHECK_NEAR(particles::vis_scales(*op, in, far_eye, 0.f).alpha, 0.f, 1e-5f);
    CHECK_NEAR(particles::vis_scales(*op, in, mid_eye, 0.f).radius, 1.f, 1e-6f);
    // burning_character_glow: the pixel input at control point 2 (input minimum 0.25, proxy
    // radius 12: the remap is 1, so the visibility is the pixel visibility).
    const int bg = v.find("burning_character_glow");
    CHECK(bg >= 0);
    if (bg < 0) return;
    op = particles::draw_op(v, v.systems[bg]);
    CHECK(op != nullptr);
    if (!op) return;
    CHECK(particles::vis_uses_pixels(*op));
    CHECK_NEAR(op->p[kVisFirst + VIS_CP], 2.f, 1e-6f);
    CHECK_NEAR(op->p[kVisFirst + VIS_PROXY_RADIUS], 12.f, 1e-5f);
    in.cp_count = 3;
    in.cp[2].pos[2] = 50.f;
    CHECK_NEAR(particles::vis_point(*op, in)[2], 50.f, 1e-6f);
    in.cp_count = 2;  // fewer supplied: the highest one
    CHECK_NEAR(particles::vis_point(*op, in)[0], in.cp[1].pos[0], 1e-6f);
    CHECK_NEAR(particles::vis_scales(*op, in, near_eye, 0.4f).alpha, 0.4f, 1e-5f);
    CHECK_NEAR(particles::vis_scales(*op, in, near_eye, 0.f).alpha, 0.f, 1e-6f);
}

// v0.66.2 the Spitter's spit and acid (docs/SPEC_infected_behaviour.md section 9).
namespace {
Fixture& spit_fixture() {
    static Fixture f;
    static bool tried = false;
    if (tried) return f;
    tried = true;
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) return f;
    if (!pcfc::convert(fs, {"spitter_projectile", "spitter_areaofdenial", "molotov_groundfire", "tanker_fireball", "smoker_tongue",
                                "smoker_tongue_fall", "weapon_laser_sight"}, &f.r, &err)) {
        std::printf("  convert: %s\n", err.c_str());
        return f;
    }
    for (const std::string& w : f.r.warnings) std::printf("  converter: %s\n", w.c_str());
    const char* e = nullptr;
    f.ok = f.sys.load(f.r.vpcf.data(), f.r.vpcf.size(), &e);
    if (!f.ok) std::printf("  load: %s\n", e ? e : "?");
    return f;
}
const particles::Instance* instance_of(const particles::System& s, const char* name) {
    const int d = s.view().find(name);
    for (const auto& in : s.instances())
        if (in.def == d) return &in;
    return nullptr;
}
// A floor at height 0, except where x > 60: there it falls away.
float floor_trace(void*, const float a[3], const float b[3], bool, float n[3]) {
    if (n) n[0] = n[1] = 0.f, n[2] = 1.f;
    if (a[0] > 60.f || a[2] < 0.f || b[2] >= 0.f) return 1.f;
    return a[2] / (a[2] - b[2]);
}
}  // namespace

TEST(the_goo_and_the_spit_have_their_materials) {
    Fixture& f = spit_fixture();
    CHECK(f.ok);
    if (!f.ok) return;
    const vpcf::View& v = f.sys.view();
    CHECK(v.looks != nullptr);
    if (!v.looks) return;
    const vpcf::System& goo = v.systems[v.find("spitter_areaofdenial_base_refract")];
    CHECK(goo.material != vpcf::kNone);
    const vpcf::MaterialLook& g = v.looks[goo.material];
    CHECK_EQ(g.look, static_cast<uint32_t>(vpcf::LOOK_REFRACT));
    CHECK_NEAR(g.refract, 0.07625f, 1e-6f);
    CHECK(std::strcmp(v.str(g.noise), "liquids/water_noise") == 0);
    CHECK(std::strcmp(v.str(v.materials[goo.material].texture), "particle/warp_pool_01_normal") == 0);
    CHECK_EQ(vpcf::initial_particles(goo), 2u);
    // Drawn twice: facing the camera, and flat on the ground.
    const vpcf::Op* a = particles::draw_op(v, goo);
    const vpcf::Op* b = a ? particles::draw_op(v, goo, a) : nullptr;
    CHECK(a && b && !particles::draw_op(v, goo, b));
    if (a && b) {
        CHECK_NEAR(a->p[2], 0.f, 1e-6f);
        CHECK_NEAR(b->p[2], 2.f, 1e-6f);
        CHECK_NEAR(b->p[vpcf::kOrientCp], -1.f, 1e-6f);
    }
    const vpcf::System& spit = v.systems[v.find("spitter_projectile")];
    const vpcf::MaterialLook& c = v.looks[spit.material];
    CHECK_EQ(c.look, static_cast<uint32_t>(vpcf::LOOK_CUT));
    CHECK_EQ(c.outline, 1u);
    CHECK_NEAR(c.outline_color[3], 0.25f, 1e-6f);
    CHECK_NEAR(c.outline_at[0], 0.415f, 1e-6f);
    CHECK_NEAR(c.outline_at[3], 0.5f, 1e-6f);
    // What brightens instead of covering ($mod2x): the glow over burning ground.
    const int glow = v.find("molotov_groundfire_child_glow");
    CHECK(glow >= 0);
    if (glow >= 0) CHECK_EQ(v.materials[v.systems[glow].material].blend, static_cast<uint32_t>(vpcf::BLEND_MOD2X));
    bool noise = false, normal = false;
    for (const std::string& t : f.r.textures) noise |= t == "liquids/water_noise", normal |= t == "particle/warp_pool_01_normal";
    CHECK(noise && normal);
}

TEST(the_spit_leaves_an_even_trail) {
    Fixture& f = spit_fixture();
    if (!f.ok) return;
    particles::System& s = f.sys;
    particles::ControlPoint cp;
    const int id = s.start("spitter_projectile", cp);
    CHECK(id > 0);
    for (int frame = 0; frame < 18; ++frame) {
        cp.pos[0] += 30.f;  // 900 units a second at 30 frames
        s.move(id, cp);
        s.update(1.f / 30.f);
        s.drawn();
        CHECK(finite_particles(s));
    }
    const particles::Instance* blob = instance_of(s, "spitter_projectile");
    const particles::Instance* rope = instance_of(s, "spitter_projectile_trail");
    CHECK(blob && rope);
    if (!blob || !rope) return;
    CHECK(blob->p.size() >= 8);
    // The rope's particles in the order they were made: evenly along the way, not in a clump a frame.
    std::vector<particles::Particle> q = rope->p;
    std::sort(q.begin(), q.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    float widest = 0;
    int clumps = 0;
    for (size_t i = 1; i < q.size(); ++i) {
        const float gap = q[i].pos[0] - q[i - 1].pos[0];
        widest = std::max(widest, gap);
        clumps += std::fabs(gap) < 0.01f;
    }
    float ahead = -1e9f, behind = 1e9f;
    for (const auto& p : blob->p) ahead = std::max(ahead, p.pos[0] - cp.pos[0]), behind = std::min(behind, p.pos[0] - cp.pos[0]);
    std::printf("  blob: %d particles, %.0f to %.0f from the spit; rope: %d, widest gap %.1f, %d in one place\n", static_cast<int>(blob->p.size()),
                behind, ahead, static_cast<int>(q.size()), widest, clumps);
    CHECK(q.size() > 6);
    CHECK(clumps == 0);
    CHECK(widest < 60.f);
    s.kill(id);
}

TEST(the_acid_covers_its_pieces_and_goes) {
    Fixture& f = spit_fixture();
    if (!f.ok) return;
    particles::System& s = f.sys;
    s.set_world(floor_trace, nullptr);
    particles::ControlPoint cp;
    // Another effect started before it and ended first: the pool's parts stay behind their parent.
    const int other = s.start("tanker_fireball", cp);
    const int id = s.start("spitter_areaofdenial", cp);
    CHECK(id > 0);
    s.kill(other);
    float piece[10][3];
    int pieces = 1;
    piece[0][0] = piece[0][1] = piece[0][2] = 0;
    int puddles = 0, bubbles = 0, steam = 0, drops = 0, all = 0, near_none = 0, in_air = 0, past_edge = 0;
    float t = 0, green = 0;
    for (int frame = 0; frame < 30 * 14 && s.alive(id); ++frame) {
        if (frame % 6 == 5 && pieces < 10) {
            const float a = static_cast<float>(pieces) * 0.698f;
            piece[pieces][0] = 90.f * std::cos(a);
            piece[pieces][1] = 90.f * std::sin(a);
            piece[pieces][2] = 0;
            std::memcpy(cp.pos, piece[pieces], sizeof cp.pos);
            s.move(id, pieces++, cp);
        }
        if (frame == 30 * 7) s.stop(id);
        s.update(1.f / 30.f);
        s.drawn();
        t += 1.f / 30.f;
        CHECK(finite_particles(s));
        const auto size_of = [&](const char* n) {
            const particles::Instance* in = instance_of(s, n);
            return in ? static_cast<int>(in->p.size()) : 0;
        };
        puddles = std::max(puddles, size_of("spitter_areaofdenial_base_refract"));
        bubbles = std::max(bubbles, size_of("spitter_areaofdenial_low"));
        steam = std::max(steam, size_of("spitter_areaofdenial_base4"));
        all = std::max(all, s.particle_count());
        for (const auto& in : s.instances())
            if (in.def == s.view().find("spitter_areaofdenial_cloud")) drops = std::max(drops, static_cast<int>(in.p.size()));
        if (const particles::Instance* in = instance_of(s, "spitter_areaofdenial_base_refract"))
            for (const auto& p : in->p) {
                float best = 1e9f;
                for (int k = 0; k < pieces; ++k) best = std::min(best, std::hypot(p.pos[0] - piece[k][0], p.pos[1] - piece[k][1]));
                near_none += best > 40.01f;
                in_air += std::fabs(p.pos[2] - 1.5f) > 0.01f;
                past_edge += p.pos[0] > 60.f;
                green = std::max(green, p.color[1]);
            }
    }
    std::printf("  at most %d puddles, %d bubbles, %d puffs of steam, %d drops, %d in all; gone after %.1f s\n", puddles, bubbles, steam, drops, all, t);
    CHECK(puddles > 100 && puddles < 260);
    CHECK(bubbles > 100 && bubbles <= 800);
    CHECK(steam > 20);
    CHECK(drops > 50);
    CHECK_EQ(near_none, 0);
    CHECK_EQ(in_air, 0);     // each on the ground, 1.5 above it
    CHECK_EQ(past_edge, 0);  // none where there is no ground within 48 units
    CHECK_NEAR(green, 1.f, 1e-4f);
    CHECK(!s.alive(id));
    CHECK(t > 7.f && t < 12.f);
    s.set_world(nullptr, nullptr);
}

// [Bin] 0x103bf8b0: the sheet runs by the second, whatever the particle's lifetime.
// v1.0.1 the Smoker's tongue: a rope of 25 particles from his mouth to its tip.
TEST(the_tongue_reaches_from_the_mouth_to_its_tip) {
    Fixture& f = spit_fixture();
    if (!f.ok) return;
    const vpcf::View& v = f.sys.view();
    // Its material is the game's "Cable": the picture along the way, by the picture's height.
    const vpcf::System& t = v.systems[v.find("smoker_tongue")];
    CHECK_EQ(v.looks[t.material].look, static_cast<uint32_t>(vpcf::LOOK_CABLE));
    CHECK_EQ(v.looks[t.material].tall, 256u);
    // A rope has no visibility inputs: read as such, the zeros in their place hid it.
    for (const char* name : {"smoker_tongue", "smoker_tongue_fall", "spitter_projectile_trail", "weapon_laser_sight"}) {
        const int n = v.find(name);
        CHECK(n >= 0);
        const vpcf::Op* op = n >= 0 ? particles::draw_op(v, v.systems[n]) : nullptr;
        CHECK(op && op->type == vpcf::RENDER_ROPE && !particles::vis_enabled(v, *op));
    }
    particles::System& s = f.sys;
    const float mouth[3] = {0, 0, 120}, victim[3] = {400, 0, 100};
    particles::ControlPoint cp[2];
    std::memcpy(cp[0].pos, mouth, sizeof mouth);
    std::memcpy(cp[1].pos, mouth, sizeof mouth);
    const int id = s.start("smoker_tongue", cp, 2);
    CHECK(id > 0);
    float gap = 0, bend = 0, near_end = 0, far_end = 0;
    for (int frame = 0; frame < 60; ++frame) {
        const float at = std::min(1.f, static_cast<float>(frame) / 18.f);  // it flies there, then holds
        for (int k = 0; k < 3; ++k) cp[1].pos[k] = mouth[k] + (victim[k] - mouth[k]) * at;
        s.move(id, 0, cp[0]);
        s.move(id, 1, cp[1]);
        s.update(1.f / 30.f);
        s.drawn();
        CHECK(finite_particles(s));
        const particles::Instance* rope = instance_of(s, "smoker_tongue");
        CHECK(rope && rope->visible && rope->p.size() == 25);
        if (!rope || frame < 30) continue;
        std::vector<particles::Particle> q = rope->p;
        std::sort(q.begin(), q.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
        float lo = 1e9f, hi = -1e9f;
        for (size_t i = 0; i < q.size(); ++i) {
            lo = std::min(lo, q[i].pos[0]), hi = std::max(hi, q[i].pos[0]);
            if (i) gap = std::max(gap, std::fabs(q[i].pos[0] - q[i - 1].pos[0]));
            bend = std::max(bend, std::fabs(q[i].pos[2] - (120.f - 20.f * q[i].pos[0] / 400.f)));
        }
        near_end = std::max(near_end, std::fabs(lo)), far_end = std::max(far_end, std::fabs(hi - 400.f));
    }
    std::printf("  tongue: ends %.1f and %.1f from where they belong, widest gap %.1f, at most %.1f off the line\n", near_end, far_end, gap, bend);
    CHECK(near_end < 25.f && far_end < 25.f);
    CHECK(gap < 40.f);
    CHECK(bend < 12.f);
    s.kill(id);
}

TEST(sheets_run_by_the_second) {
    Fixture& f = spit_fixture();
    if (!f.ok) return;
    const vpcf::View& v = f.sys.view();
    const vpcf::System& d = v.systems[v.find("spitter_projectile_trail_2")];
    const vpcf::Material& m = v.materials[d.material];
    vpcf::Op op = *particles::draw_op(v, d);
    CHECK(m.seq_count > 0);
    particles::Particle p{};
    p.seq = 0;
    const vpcf::Sequence& q = v.sequences[m.seq_first];
    CHECK(q.frame_count > 8);
    op.p[0] = 0.5f;  // half a pass a second
    op.p[1] = 0.f;
    float uv[4], uv2[4], want[4];
    p.age = 1.f;
    p.life = 2.f;
    particles::frame_uv(v, m, &op, p, want, uv2);
    p.life = 50.f;
    particles::frame_uv(v, m, &op, p, uv, uv2);
    CHECK(std::memcmp(uv, want, sizeof uv) == 0);
    const vpcf::Frame& half = v.frames[q.frame_first + q.frame_count / 2];
    CHECK_NEAR(uv[0], half.uv[0], 1e-6f);
    CHECK_NEAR(uv[1], half.uv[1], 1e-6f);
    op.p[0] = static_cast<float>(q.frame_count) / 4.f;  // as FPS: a quarter of the frames in a second
    op.p[1] = 1.f;
    particles::frame_uv(v, m, &op, p, uv, uv2);
    CHECK_NEAR(uv[0], v.frames[q.frame_first + q.frame_count / 4].uv[0], 1e-6f);
}

// v1.0.6 The game's smoke and mist: one row of the sheet gives the shape, a second one the colour.
Fixture& smoke_fixture() {
    static Fixture f;
    static bool tried = false;
    if (tried) return f;
    tried = true;
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) return f;
    if (!pcfc::convert(fs, {"smoker_smokecloud", "gas_explosion_initialburst_smoke", "weapon_pipebomb_child_explosion", "fog_volume_1024_512"}, &f.r, &err)) return f;
    const char* e = nullptr;
    f.ok = f.sys.load(f.r.vpcf.data(), f.r.vpcf.size(), &e);
    if (!f.ok) std::printf("  load: %s\n", e ? e : "?");
    return f;
}

TEST(smoke_has_two_rows_of_pictures) {
    Fixture& f = smoke_fixture();
    if (!f.ok) return;
    const vpcf::View& v = f.sys.view();
    CHECK_EQ(v.header->version, 7u);
    CHECK(v.v7() && v.more);
    if (!v.more) return;
    for (const std::string& w : f.r.warnings) CHECK(w.find("second sequence") == std::string::npos);
    auto of = [&](const char* name) -> const vpcf::MaterialMore& { return v.more[v.systems[v.find(name)].material]; };
    CHECK_EQ(of("smoker_smokecloud").dual, 2u);
    CHECK_NEAR(of("smoker_smokecloud").zoom, 24.f, 1e-6f);
    CHECK_NEAR(of("smoker_smokecloud").fog, 1.f, 1e-6f);
    CHECK_EQ(of("smoker_smokecloud").noz, 0u);
    CHECK_EQ(of("weapon_pipebomb_child_explosion").dual, 2u);
    CHECK_NEAR(of("weapon_pipebomb_child_explosion").zoom, 2.f, 1e-6f);
    CHECK_NEAR(of("weapon_pipebomb_child_explosion").fog, 0.f, 1e-6f);
    CHECK_EQ(of("weapon_pipebomb_child_explosion").noz, 1u);
    // [Data] the cloud's second sequence is 5 to 19; the explosion's "19 to 5", which the game's
    // rounding makes 7 to 19.
    struct { const char* name; int lo, hi; } want[2] = {{"smoker_smokecloud", 5, 19}, {"gas_explosion_initialburst_smoke", 7, 19}};
    for (const auto& w : want) {
        int lo = 99, hi = -1, n = 0;
        for (int round = 0; round < 40; ++round) {
            particles::ControlPoint cp;
            const int id = f.sys.start(w.name, cp);
            CHECK(id > 0);
            for (int i = 0; i < 20; ++i) f.sys.update(1.f / 30.f), f.sys.drawn();
            for (const particles::Instance& in : f.sys.instances()) {
                if (in.effect != id || std::strcmp(v.str(v.systems[in.def].name), w.name) != 0) continue;
                for (const particles::Particle& p : in.p) {
                    lo = std::min(lo, p.seq2), hi = std::max(hi, p.seq2), ++n;
                    CHECK(p.seq == 0 || p.seq == 1);
                }
            }
            f.sys.kill(id);
        }
        CHECK(n > 40);
        CHECK(lo >= w.lo && hi <= w.hi && hi - lo > 5);
        if (lo < w.lo || hi > w.hi) std::printf("  %s: %d to %d\n", w.name, lo, hi);
    }
}

// Its pictures grow from their middle, each going on where it was when the last one gave way to it.
TEST(the_second_row_grows_without_a_jump) {
    Fixture& f = smoke_fixture();
    if (!f.ok || !f.sys.view().more) return;
    const vpcf::View& v = f.sys.view();
    const vpcf::System& d = v.systems[v.find("smoker_smokecloud")];
    const vpcf::Material& m = v.materials[d.material];
    vpcf::Op op = *particles::draw_op(v, d);
    CHECK(op.type == vpcf::RENDER_SPRITES);
    CHECK(op.p[vpcf::kRate2] > 0.f);
    const float zoom = v.more[d.material].zoom;
    particles::Particle p{};
    p.seq2 = 5;
    const vpcf::Sequence& q = v.sequences[m.seq_first + 5];
    CHECK(q.frame_count > 2 && q.total > 0.f);
    op.p[0] = 0.f;  // the first row stands still
    op.p[1] = 0.f;
    op.p[vpcf::kRate2] = 1.f;  // the second runs through in a second
    const float one = v.frames[q.frame_first].duration / q.total;
    float uv[4], uv2[4];
    auto size = [](const float r[4]) { return r[2] - r[0]; };
    const float whole = size(v.frames[q.frame_first].uv);
    p.age = 0.f;
    CHECK_NEAR(particles::frame_uv_second(v, m, zoom, &op, p, uv, uv2), 0.f, 1e-4f);
    CHECK_NEAR(size(uv), whole * 0.5f * (1.f + 1.f / zoom), 1e-5f);  // half way
    CHECK_NEAR(size(uv2), size(v.frames[q.frame_first + 1].uv), 1e-5f);  // all of the next
    p.age = one * 0.999f;
    CHECK(particles::frame_uv_second(v, m, zoom, &op, p, uv, uv2) > 0.99f);
    CHECK_NEAR(size(uv), whole / zoom, whole * 0.01f);
    float next[4], after[4];
    p.age = one * 1.001f;
    CHECK(particles::frame_uv_second(v, m, zoom, &op, p, next, after) < 0.01f);
    for (int k = 0; k < 4; ++k) CHECK_NEAR(uv2[k], next[k], whole * 0.01f);
    // Always within its own frame.
    for (int i = 0; i < 200; ++i) {
        p.age = static_cast<float>(i) * 0.01f;
        particles::frame_uv_second(v, m, zoom, &op, p, uv, uv2);
        bool in = false;
        for (uint32_t k = 0; k < q.frame_count; ++k) {
            const float* r = v.frames[q.frame_first + k].uv;
            in = in || (uv[0] >= r[0] - 1e-5f && uv[1] >= r[1] - 1e-5f && uv[2] <= r[2] + 1e-5f && uv[3] <= r[3] + 1e-5f);
        }
        CHECK(in);
    }
    // The first row does not follow the second's rate.
    float a[4], b[4];
    p.age = 0.f, particles::frame_uv(v, m, &op, p, a, uv2);
    p.age = 0.7f, particles::frame_uv(v, m, &op, p, b, uv2);
    CHECK(std::memcmp(a, b, sizeof a) == 0);
}

// A file from the last converter: the same without what versions 6 and 7 added.
TEST(files_of_the_version_before_still_load) {
    Fixture& f = spit_fixture();
    if (!f.ok) return;
    std::vector<uint8_t> old = f.r.vpcf;
    vpcf::Header h;
    std::memcpy(&h, old.data(), sizeof h);
    CHECK_EQ(h.version, 7u);
    CHECK(h.looks != 0);
    h.version = 6;
    std::memcpy(old.data(), &h, sizeof h);
    {
        particles::System six;
        const char* why = nullptr;
        CHECK(six.load(old.data(), old.size(), &why));
        CHECK(six.view().looks != nullptr && six.view().more == nullptr);
    }
    h.version = 5;
    std::memcpy(old.data(), &h, sizeof h);
    particles::System s;
    const char* e = nullptr;
    CHECK(s.load(old.data(), old.size(), &e));
    CHECK(s.view().looks == nullptr);
    particles::ControlPoint cp;
    const int id = s.start("molotov_groundfire", cp);
    CHECK(id > 0);
    for (int i = 0; i < 60; ++i) {
        s.update(1.f / 30.f);
        s.drawn();
        CHECK(finite_particles(s));
    }
    CHECK(s.particle_count() > 0);
}

// v1.1.0 Many effects at once, stepped one after another and by three threads: the same particles, to the last bit.
namespace {
void run_on_threads(void*, int n, void (*fn)(void*, int, int), void* arg) {
    std::atomic<int> next{0};
    auto work = [&](int w) {
        for (int i; (i = next++) < n;) fn(arg, i, w);
    };
    std::thread a(work, 1), b(work, 2);
    work(0);
    a.join();
    b.join();
}
}  // namespace

TEST(side_by_side_as_one_after_another) {
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) return;
    const std::vector<std::string> names = {"gas_explosion_main", "fire_window_hotel2", "spitter_areaofdenial", "boomer_explode", "blood_impact_infected_01", "molotov_explosion",
                                            "weapon_muzzle_flash_pistol_FP", "smoke_gib_01", "tank_rock_throw_ground"};
    pcfc::Result file;
    std::vector<std::string> have;
    for (const std::string& n : names) {
        pcfc::Result one;
        if (pcfc::convert(fs, {n}, &one, &err)) have.push_back(n);
    }
    std::printf("    %zu of %zu effects are in this game\n", have.size(), names.size());
    CHECK(have.size() >= 4);
    CHECK(pcfc::convert(fs, have, &file, &err));
    particles::System s[2];
    const char* e = nullptr;
    for (particles::System& x : s) CHECK(x.load(file.vpcf.data(), file.vpcf.size(), &e));
    s[1].set_parallel(run_on_threads, nullptr);
    size_t most = 0, steps = 0;
    for (int f = 0; f < 240; ++f) {
        if (f % 6 == 0 && f < 150)
            for (particles::System& x : s) {
                particles::ControlPoint cp;
                cp.pos[0] = static_cast<float>(f * 3), cp.pos[1] = static_cast<float>((f * 7) % 100);
                x.start(have[static_cast<size_t>(f / 6) % have.size()].c_str(), cp);
            }
        for (particles::System& x : s) {
            x.update(1.f / 40.f);
            x.drawn();
        }
        CHECK_EQ(s[0].instances().size(), s[1].instances().size());
        for (size_t i = 0; i < s[0].instances().size() && i < s[1].instances().size(); ++i) {
            const particles::Instance &a = s[0].instances()[i], &b = s[1].instances()[i];
            bool same = a.def == b.def && a.rng == b.rng && a.p.size() == b.p.size();
            for (size_t k = 0; same && k < a.p.size(); ++k)
                same = std::memcmp(a.p[k].pos, b.p[k].pos, 12) == 0 && std::memcmp(a.p[k].vel, b.p[k].vel, 12) == 0 && a.p[k].alpha == b.p[k].alpha &&
                       a.p[k].radius == b.p[k].radius && a.p[k].rot == b.p[k].rot && a.p[k].id == b.p[k].id;
            CHECK(same);
            steps += a.p.size();
        }
        most = std::max(most, static_cast<size_t>(s[0].particle_count()));
    }
    std::printf("    at most %zu particles in %zu steps of one, all the same\n", most, steps);
    CHECK(most > 200);
}

// v1.1.0 the blood on the picture: every spot lies where a particle of its parent was, none in the middle; and it all ends.
TEST(blood_on_the_picture) {
    gamefs::GameFS fs;
    std::string err;
    pcfc::Result r;
    if (!fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err)) return;
    CHECK(pcfc::convert(fs, {"screen_blood_splatter", "screen_blood_splatter_melee", "screen_blood_splatter_melee_blunt", "screen_mud_splatter",
                             "blood_chainsaw_constant_fp", "gore_wound_arterial_spray_1", "gore_wound_fullbody_1"}, &r, &err));
    for (const std::string& w : r.warnings) CHECK(w.find("control points from particle positions\" (") == std::string::npos);
    particles::System s;
    const char* e = nullptr;
    CHECK(s.load(r.vpcf.data(), r.vpcf.size(), &e));
    for (const char* name : {"screen_blood_splatter", "screen_blood_splatter_melee", "screen_blood_splatter_melee_blunt", "screen_mud_splatter"}) {
        int seen = 0, middle = 0, first = -1, most = 0;
        float t = 0, far = 0;
        for (int run = 0; run < 20; ++run) {
            const int id = s.start(name, particles::ControlPoint());
            CHECK(id > 0);
            t = 0;
            for (int f = 0; f < 900 && s.alive(id); ++f, t += 1.f / 60.f) {
                s.update(1.f / 60.f);
                int n = 0;
                for (const particles::Instance& in : s.instances()) {
                    if (!particles::draw_op(s.view(), s.view().systems[in.def])) continue;
                    for (const particles::Particle& p : in.p) {
                        ++n;
                        const float d = std::sqrt(p.pos[0] * p.pos[0] + p.pos[1] * p.pos[1]);
                        far = std::max(far, d);
                        if (f == 30 || p.age < 0.02f) ++seen, middle += d < 5.f;
                    }
                }
                most = std::max(most, n);
                if (n && first < 0) first = f;
                CHECK(finite_particles(s));
            }
            CHECK(!s.alive(id));
        }
        std::printf("    %s: first in frame %d, at most %d spots, %d of %d in the middle, %.0f out, over after %.1f s\n", name, first, most, middle, seen, far, t);
        CHECK(first >= 0 && first <= 3);
        CHECK(seen > 40 && middle * 10 < seen && far > 60.f && far < 260.f);
    }
    // The chainsaw's spray and a wound's go on until they are stopped, and turn about their axis without flying off.
    const int saw = s.start("blood_chainsaw_constant_fp", particles::ControlPoint());
    for (int f = 0; f < 240; ++f) s.update(1.f / 60.f);
    CHECK(s.alive(saw) && s.particle_count() > 30 && finite_particles(s));
    s.stop(saw);
    for (int f = 0; f < 400; ++f) s.update(1.f / 60.f);
    CHECK(!s.alive(saw));
}

// v1.1.0 what a pipe bomb throws about: pushed off the ground it lies on, and bouncing off it.
TEST(the_sparks_of_a_bomb_leave_the_ground) {
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) return;
    pcfc::Result r;
    CHECK(pcfc::convert(fs, {"weapon_pipebomb", "weapon_pipebomb_blinking_light"}, &r, &err));
    for (const std::string& w : r.warnings) CHECK(w.find("not supported") == std::string::npos);
    particles::System s;
    const char* e = nullptr;
    CHECK(s.load(r.vpcf.data(), r.vpcf.size(), &e));
    // The floor of floor_trace at 0, everywhere.
    s.set_world([](void*, const float a[3], const float b[3], bool, float n[3]) {
        if (n) n[0] = n[1] = 0.f, n[2] = 1.f;
        if (a[2] < 0.f) return 0.f;
        return b[2] >= 0.f ? 1.f : a[2] / (a[2] - b[2]);
    }, nullptr);
    particles::ControlPoint cp;
    cp.pos[2] = 2.f;
    CHECK(s.start("weapon_pipebomb", cp) > 0);
    float highest = 0.f, lowest = 1e9f, widest = 0.f;
    int most = 0, told = 0;
    float t = 0.f;
    for (; t < 12.f && !s.instances().empty(); t += 1.f / 60.f) {
        s.update(1.f / 60.f);
        s.drawn();
        most = std::max(most, s.particle_count());
        CHECK(finite_particles(s));
        for (const auto& in : s.instances()) {
            const std::string name = s.view().str(s.view().systems[in.def].name);
            // Control point 1 is 10 above the bomb, 11 and 12 the push from the ground: up, by the share of the 90 it feels for.
            if (in.parent && in.cp_count > 12 && name == "weapon_pipebomb_child_shrapnel") {
                ++told;
                CHECK_NEAR(in.cp[1].pos[2], 12.f, 1e-3f);
                CHECK_NEAR(in.cp[11].pos[2], 1.f - 12.f / 90.f, 1e-3f);
                CHECK_NEAR(in.cp[12].pos[0], 1.f - 12.f / 90.f, 1e-3f);
            }
            if (name.find("spark") == std::string::npos && name.find("shrapnel") == std::string::npos) continue;
            for (const auto& p : in.p) {
                highest = std::max(highest, p.pos[2]);
                lowest = std::min(lowest, p.pos[2]);
                widest = std::max(widest, std::sqrt(p.pos[0] * p.pos[0] + p.pos[1] * p.pos[1]));
            }
        }
    }
    std::printf("  a pipe bomb: up to %d particles, %.1f s, sparks up to %.0f high and %.0f wide, the lowest at %.1f\n", most, t, highest, widest, lowest);
    CHECK(told > 0);
    CHECK(highest > 40.f && widest > 60.f);
    CHECK(t < 10.f);           // it ends by itself
    CHECK(s.endless("weapon_pipebomb_blinking_light"));  // that one doesn't: whoever starts it has to stop it
    CHECK(!s.endless("weapon_pipebomb"));
}

// v1.1.0 what a bullet draws: one spark from the muzzle to where it hit, and gone when it is there. And nothing of the
// bomb's flash that the game keeps at the world's origin is drawn on the bomb.
TEST(a_tracer_flies_from_the_muzzle_to_the_hit) {
    std::string dir = L4D2_GAME_DIR, err;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) dir = e;
    gamefs::GameFS fs;
    if (!fs.mount_gameinfo(dir, "left4dead2", &err)) return;
    pcfc::Result r;
    CHECK(pcfc::convert(fs, {"weapon_tracers", "weapon_tracers_incendiary", "weapon_tracers_explosive", "weapon_pipebomb"}, &r, &err));
    // (the one that isn't: which way the wake behind an explosive one faces)
    for (const std::string& w : r.warnings) CHECK(w.find("not supported") == std::string::npos || w.find("Normal Align to CP") != std::string::npos);
    particles::System s;
    const char* e = nullptr;
    CHECK(s.load(r.vpcf.data(), r.vpcf.size(), &e));
    particles::ControlPoint cp[2];
    cp[0].pos[0] = 100.f;
    cp[1].pos[0] = 100.f;
    cp[1].pos[1] = 2000.f;
    CHECK(s.start("weapon_tracers", cp, 2) > 0);
    float far = 0.f, t = 0.f;
    int seen = 0;
    for (; t < 2.f && !s.instances().empty(); t += 1.f / 60.f) {
        s.update(1.f / 60.f);
        for (const auto& in : s.instances())
            for (const auto& p : in.p) {
                ++seen;
                CHECK_NEAR(p.pos[0], 100.f, 0.1f);
                far = std::max(far, p.pos[1]);
            }
    }
    std::printf("  a tracer: %.2f s, as far as %.0f\n", t, far);
    CHECK(seen > 0 && far > 1000.f && far < 2010.f);
    CHECK(t > 2000.f / 9000.f - 0.05f && t < 2000.f / 7000.f + 0.2f);
    cp[0].pos[0] = cp[0].pos[1] = 5000.f;
    CHECK(s.start("weapon_pipebomb", cp[0]) > 0);
    for (t = 0.f; t < 0.3f; t += 1.f / 60.f) {
        s.update(1.f / 60.f);
        for (const auto& in : s.instances()) {
            if (std::string(s.view().str(s.view().systems[in.def].name)) != "weapon_pipebomb_child_flash_screen") continue;
            for (const auto& p : in.p) CHECK(std::fabs(p.pos[0]) < 3.f && std::fabs(p.pos[1]) < 3.f);
        }
    }
}

TEST_MAIN()

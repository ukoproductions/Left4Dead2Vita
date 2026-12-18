// Task 25: the particle simulation (source/game/particles.cpp) on the game's own systems, converted
// by pcf_convert from the install's .pcf files.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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

TEST_MAIN()

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 25: particle systems from the game's .pcf definitions (converted to .vpcf by pcfconv).
// An effect is a system and its children, started at a control point (position and axes:
// x forward, y left, z up, [SDK] the control point's matrix). Each frame the emitters add
// particles, the initializers set them up, and the operators move, fade and kill them, with
// the parameters from the files ([Data]) and the operators' meaning from the Source SDK's
// particle library [SDK]. Noise-driven initializers draw uniform random values in the same
// ranges instead of the engine's noise field [Ours].
//
// v0.66.2 [Bin] client.dll 0x1036d340: a new particle is set up in two rounds. In the first run
// the initializers that give an attribute its value, in the file's order, each only while one of
// the attributes it writes has none yet; in the second those that change one (offsets, warps,
// added velocity, remaps, the ground), all of them, in the file's order. A control point is taken
// where it was when the particle was made, so what flies leaves an even trail.
//
// Platform-independent (host tests and the Vita); render/particle_renderer draws the result.
#pragma once

#include <stdint.h>

#include <vector>

#include "vpcf_format.h"

namespace particles {

struct ControlPoint {
    float pos[3] = {0, 0, 0};
    float axis[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};  // forward, left, up (world)
};

struct Particle {
    uint32_t id;                // per instance: seeds the particle's own random values
    float pos[3], vel[3];
    float was[3];               // v1.0.1 where it was before this step's movement
    float radius, radius0;
    float rot, spin;            // radians, and v1.1.0 radians a second
    float color[3], color0[3];
    float alpha, alpha0;
    float alpha2;               // v0.62.8 field 16: a second alpha, multiplied in when drawn
    float life, age;            // seconds
    float created;              // system time at creation
    float trail;                // trail length (seconds of travel)
    float fade;                 // Alpha Fade Out Random: this particle's fade time
    float cull;                 // Cull Random: this particle's draw
    float osc_rate, osc_freq;   // Oscillate Scalar
    float osc_st, osc_en;       // its random start and end times (cached at creation: the same
    int32_t osc_op;             //   values the hash gives each step), for op osc_op; -1 none
    float fade_in;              // Alpha Fade In Random: this particle's fade-in time
    int32_t seq;
    int32_t seq2;               // v1.0.6 field 13: the second sequence ($dualsequence)
    float life0;                // v0.66.2 the lifetime it was made with
    float glow[4];              // field 22 (and 23): its outline's colour and alpha
    float side;                 // v1.1.0 the cosine of its yaw: 1 seen from the front, -1 from behind (mirrored), between narrower
};

struct Instance {
    int def = -1;               // system index, -1: free
    int effect = 0;             // effect id (shared by a system and its children)
    float time = 0, delay = 0;  // seconds since start (after the delay)
    float emit_acc = 0;
    bool emitted = false;       // instantaneous emitters done
    int drawn = 0;              // frames drawn with particles (System::drawn)
    bool view_model = false;    // [SDK] the effect's root is a "view model effect": drawn with the weapon
    bool stopped = false;       // emission stopped; the particles live out their lives
    bool dormant = false;       // [SDK] neither simulated nor drawn (its entity is outside the PVS)
    bool visible = true;        // in the view and within "maximum draw distance" (System::set_view)
    float unseen = 0;           // seconds not visible ("time to sleep when not drawn")
    float step_acc = 0;         // time held back by "minimum simulation time step"
    float bmin[3] = {0, 0, 0}, bmax[3] = {0, 0, 0};  // particle bounds after the last step (radius included)
    uint32_t seed = 0;          // random per instance: operators' time offset, time scale, strength
    uint32_t rng = 1;           // v1.1.0 its own random numbers, so that the systems can be stepped side by side
    uint32_t uid = 0;           // unique per instance, never 0: keys its pixel visibility query
    uint32_t next_id = 0;
    int cp_count = 1;           // control points supplied (the highest is cp_count - 1)
    std::vector<ControlPoint> cp, cp_prev;  // cp_count each; now, and at the last update
    float from = 0, span = 0;   // v0.66.2 this update: the time it began at, and its length
    float h = 0;                // this step's length
    float before = 0.05f;       // v1.1.0 the one's before it ([SDK] m_flPreviousDt, 0.05 at first): what an initializer moves a particle by is its way in that time
    uint32_t gives = 0;         // the control points it has placed for its children too, a bit each
    int cast = -1;              // INIT_REPULSE: the control point of its children it says its push to (and the next one)
    float push[6] = {0, 0, 0, 0, 0, 0}, push_at = -1.f;  // that push: the way, how strong; the time it was felt for at
    uint32_t parent = 0;        // the uid of the system it is a child of, 0: none
    bool led = false;           // v1.1.0 its control points are its parent's particles (or that one's parent's)
    uint32_t parent_next = 0;   // the parent's particle whose turn it is
    uint32_t fresh = 0;         // the first particle made in this update
    bool begun = false;         // its initial particles are there
    float flock[4] = {0, 0, 0, 0};  // Movement Match Particle Velocities: the last step's direction and speed
    std::vector<Particle> p;
    bool done() const;
};

class System {
public:
    // Keeps pointers into `data`, which must outlive the system.
    bool load(const void* data, size_t size, const char** err);
    const vpcf::View& view() const { return v_; }
    // Starts the named effect at `cp`; returns its id (> 0) or 0.
    int start(const char* name, const ControlPoint& cp) { return start(name, &cp, 1); }
    // With control points 0..count-1 ([SDK] an info_particle_system's origin and its cpointN
    // targets; count is at most vpcf::kMaxControlPoints).
    int start(const char* name, const ControlPoint* cps, int count);
    // Moves an effect's control point 0 (particles locked to it follow).
    void move(int effect, const ControlPoint& cp) { move(effect, 0, cp); }
    void move(int effect, int index, const ControlPoint& cp);
    // [SDK] "Stop": emission ends, the particles live out their lives.
    void stop(int effect);
    // [SDK] "DestroyImmediately": the effect and its particles are gone.
    void kill(int effect);
    // [SDK] a dormant client entity's effects are neither simulated nor drawn until it wakes.
    void set_dormant(int effect, bool dormant);
    // The view for this frame's culling ([SDK] the systems' level of detail): an instance whose
    // bounds are outside the planes (a x + b y + c z + d < 0 outside) or farther from `eye`
    // than its "maximum draw distance" is not drawn, and after "time to sleep when not drawn"
    // unseen it is not simulated. Without a view everything counts as seen.
    void set_view(const float eye[3], const float planes[6][4]);
    void update(float dt);
    // v1.1.0 who steps many systems at once: `run` calls fn(arg, item, worker) for every item 0..n-1, on up to kWorkers
    // threads (worker 0..kWorkers-1), and returns when all are done. Without it update() does them one after another, with
    // the same result: a system touches only itself and the map. (One that reads its parent's particles comes after them all.)
    static constexpr int kWorkers = 4;
    using RunFn = void (*)(void* ctx, int n, void (*fn)(void* arg, int item, int worker), void* arg);
    void set_parallel(RunFn run, void* ctx) { run_ = run, run_ctx_ = ctx; }
    // Call after drawing a frame: counts it for systems' "minimum rendered frames".
    void drawn();
    bool alive(int effect) const;
    const std::vector<Instance>& instances() const { return inst_; }
    int particle_count() const;
    // v0.66.2 the map, for what is put on the ground: how far the way from a to b is clear
    // (1: all of it), water counting as ground when `water`; v1.1.0 `n`, when given: what it met faces that way.
    using TraceFn = float (*)(void* ctx, const float a[3], const float b[3], bool water, float n[3]);
    void set_world(TraceFn fn, void* ctx) { trace_ = fn, trace_ctx_ = ctx; }
    // v1.0.6 does an effect of this name go on until it is told to stop (a fire, a leak), or end by itself?
    bool endless(const char* name) const;

private:
    void add(int sys, int effect, float delay, const ControlPoint* cps, int count, bool view_model, uint32_t parent);
    const Instance* parent_of(const Instance& in) const;
    void initialize(Instance& in, Particle& p, const vpcf::Op& o);
    void move(Instance& in, const vpcf::Op& o, float h, int worker);
    bool reads_parent(const Instance& in) const;
    void child_points(const Instance& in);  // v1.1.0 what it places for its children: OP_CHILD_CPS, OP_SET_CPS and the like, INIT_REPULSE
    void place_points(Instance& in);
    void feel(Instance& in, const float at[3], float reach, float push[4]) const;
    void waves(float dt);
    void advance_all(float dt);
    void advance(Instance& in, float dt, int worker);
    void hold(Instance& in, bool fresh);
    void sweep(bool (*gone)(const System&, const Instance&, int), int arg);
    float strength(const vpcf::Op& o, const Instance& in) const;
    void step(Instance& in, float h, bool first, bool last, int worker);
    void spawn(Instance& in, int n, float t0, float t1);
    void init_particle(Instance& in, Particle& p);
    static float rnd(Instance& in);  // 0..1
    static float rnd(Instance& in, float a, float b) { return a + (b - a) * rnd(in); }
    vpcf::View v_;
    std::vector<Instance> inst_;
    uint32_t rng_ = 0x9e3779b9u;
    uint32_t next_uid_ = 1;
    bool have_view_ = false;
    float eye_[3] = {0, 0, 0}, planes_[6][4] = {};
    int next_effect_ = 1;
    TraceFn trace_ = nullptr;
    void* trace_ctx_ = nullptr;
    std::vector<float> accel_[kWorkers];  // move()'s, three a particle
    RunFn run_ = nullptr;
    void* run_ctx_ = nullptr;
    float dt_ = 0;                        // update()'s, for the items
    std::vector<uint8_t> hit_[kWorkers];  // move()'s, one a particle
    std::vector<bool> leads_;             // v1.1.0 by system: it places control points for its children
    std::vector<uint32_t> work_, late_;   // the systems to step, those after their parents
    std::vector<uint8_t> wave_;           // late_'s: how many parents deep
};

// The first renderer op that draws system `s` (sprites, a trail or a rope), or nullptr; `after`: the
// next one after it (v0.66.2: a system is drawn once by each).
const vpcf::Op* draw_op(const vpcf::View& v, const vpcf::System& s, const vpcf::Op* after = nullptr);
// render_screen_velocity_rotate's op for system `s`, or nullptr.
const vpcf::Op* screen_rotate_op(const vpcf::View& v, const vpcf::System& s);

// v1.1.0 what frame_uv keeps of a file's sheets, worked out now: to be called before several threads use it.
void know_sheets(const vpcf::View& v);
// The sheet frame of particle `p` for material `m` drawn by renderer op `r` (nullptr: no
// animation): out uv (u0 v0 u1 v1) and the next frame's uv2; returns how far toward the next
// frame to blend (0 unless the material has $blendframes).
float frame_uv(const vpcf::View& v, const vpcf::Material& m, const vpcf::Op* r, const Particle& p, float uv[4], float uv2[4], int which[2] = nullptr);
// v1.0.6 The same for its second sequence, at the renderer's second rate, with the material's zoom done.
float frame_uv_second(const vpcf::View& v, const vpcf::Material& m, float zoom, const vpcf::Op* r, const Particle& p, float uv[4], float uv2[4]);

// [Bin] client.dll 0x103c1200: how visible a sprite or trail renderer's control point is, as
// scales of its particles' alpha and radius (vpcf::VisParam). The renderer multiplies them in
// before the material's size rules, the alpha clamped to 0..1.
struct VisScales {
    float alpha = 1.f, radius = 1.f;
};
// The renderer has visibility inputs: its control point number is 0 or more (and the file
// carries them: a version 4 file draws as before).
bool vis_enabled(const vpcf::View& v, const vpcf::Op& r);
// Its pixel input is on (input minimum and maximum differ): it needs the point's pixel
// visibility, the share of a proxy there that is not hidden (render/pixel_vis).
bool vis_uses_pixels(const vpcf::Op& r);
// The point the pixel and distance inputs measure: the control point, at most the highest supplied.
const float* vis_point(const vpcf::Op& r, const Instance& in);
// The scales seen from the camera at `eye`; `pixels` is the point's pixel visibility (used only
// when the pixel input is on).
VisScales vis_scales(const vpcf::Op& r, const Instance& in, const float eye[3], float pixels);

}  // namespace particles

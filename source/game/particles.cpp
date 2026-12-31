// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 25: see particles.h. Each operator's parameter slots are the ones pcf_convert.cpp packs
// (op_defs there); the meaning of each operator is the Source SDK particle library's [SDK].
#include "particles.h"

#include <math.h>
#include <string.h>

#include <vector>

namespace particles {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kDeg = kPi / 180.f;
constexpr int kMaxSteps = 16;  // [Ours] bounds the work of one update after a long frame

inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
inline float lerpf(float t, float a, float b) { return a + (b - a) * t; }
// [SDK] SimpleSpline: 3x^2 - 2x^3.
inline float spline(float x) { return x * x * (3.f - 2.f * x); }
inline float spline_remap_clamped(float v, float a, float b, float c, float d) {
    if (a == b) return v >= b ? d : c;
    return c + (d - c) * spline(clampf((v - a) / (b - a), 0.f, 1.f));
}
inline float remap_clamped(float v, float a, float b, float c, float d) {
    if (a == b) return v >= b ? d : c;
    return c + (d - c) * clampf((v - a) / (b - a), 0.f, 1.f);
}
// [SDK] Bias(x, b): x / ((1/b - 2)(1 - x) + 1).
inline float bias(float x, float b) {
    if (b <= 0.f) return 0.f;
    return x / ((1.f / b - 2.f) * (1.f - x) + 1.f);
}
// A random value in 0..1 from a seed (per particle or per instance): [Bin] the engine draws
// these from a table indexed by the seed; a hash gives the same kind of fixed value [Ours].
inline float hrand(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return static_cast<float>(x >> 8) * (1.f / 16777216.f);
}
inline float prand(const Particle& p, uint32_t op, uint32_t k) { return hrand(p.id * 0x9e3779b1u + op * 0x85ebca6bu + k * 0xc2b2ae35u); }
inline int cp_index(const Instance& in, float q) {
    const int i = static_cast<int>(q);
    return i < 0 ? 0 : i >= in.cp_count ? in.cp_count - 1 : i;  // [Bin] an unsupplied point: the highest one given
}
inline const ControlPoint& cpn(const Instance& in, float q) { return in.cp[static_cast<size_t>(cp_index(in, q))]; }
// v0.66.2 [Bin] 0x1036ae10: a control point where it was at `time`, within this update.
inline ControlPoint cp_then(const Instance& in, float q, float time) {
    const size_t i = static_cast<size_t>(cp_index(in, q));
    ControlPoint c = in.cp[i];
    if (in.span > 0.f && time < in.from + in.span) {
        const float f = clampf((time - in.from) / in.span, 0.f, 1.f);
        for (int k = 0; k < 3; ++k) c.pos[k] = lerpf(f, in.cp_prev[i].pos[k], c.pos[k]);
    }
    return c;
}
inline float life_frac(const Particle& p) { return p.life > 0.f ? p.age / p.life : 1.f; }
// [SDK] the particle fields operators read and write by number.
inline float get_field(const Particle& p, int f) {
    switch (f) {
        case 1: return p.life;
        case 3: return p.radius;
        case 4: return p.rot;
        case 7: return p.alpha;
        case 8: return p.created;
        case 9: return static_cast<float>(p.seq);
        case 10: return p.trail;
        case 13: return static_cast<float>(p.seq2);
        case 16: return p.alpha2;
        default: return 0.f;
    }
}
inline void set_field(Particle& p, int f, float v) {
    switch (f) {
        case 1: p.life = v; break;
        case 3: p.radius = v; break;
        case 4: p.rot = v; break;
        case 7: p.alpha = v; break;
        case 9: p.seq = static_cast<int32_t>(v); break;
        case 10: p.trail = v; break;
        case 13: p.seq2 = static_cast<int32_t>(v); break;
        case 16: p.alpha2 = v; break;
        default: break;
    }
}
// v0.66.2 what the field had when the particle was made (the fields we keep that of).
inline float first_field(const Particle& p, int f) {
    switch (f) {
        case 1: return p.life0;
        case 3: return p.radius0;
        case 7: return p.alpha0;
        case 16: return 1.f;
        default: return get_field(p, f);
    }
}
inline void local_to_world(const ControlPoint& cp, const float l[3], float w[3]) {
    for (int k = 0; k < 3; ++k) w[k] = cp.axis[0][k] * l[0] + cp.axis[1][k] * l[1] + cp.axis[2][k] * l[2];
}
inline void world_to_local(const ControlPoint& cp, const float w[3], float l[3]) {
    for (int a = 0; a < 3; ++a) l[a] = cp.axis[a][0] * w[0] + cp.axis[a][1] * w[1] + cp.axis[a][2] * w[2];
}

// v0.62.8 [SDK] a point on the straight path between two control points: particle `id` of `n`.
// (The path's bulge is not converted: the laser sights' paths have none.) The last of the n is
// at the end point [Est].
void path_point(const Instance& in, const float* q, uint32_t id, float out[3]) {
    const int hi = in.cp_count - 1;
    int a = static_cast<int>(q[0]), b = static_cast<int>(q[1]);
    a = a < 0 || a > hi ? hi : a;
    b = b < 0 || b > hi ? hi : b;
    const uint32_t n = q[2] < 2.f ? 2u : static_cast<uint32_t>(q[2]);
    const float t = static_cast<float>(id % n) / static_cast<float>(n - 1);
    for (int k = 0; k < 3; ++k) out[k] = in.cp[a].pos[k] + (in.cp[b].pos[k] - in.cp[a].pos[k]) * t;
}

// A smooth noise field, -1..1 ([Ours] value noise on the unit lattice: the engine's own lattice
// values are not known to us).
float noise3(const float p[3]) {
    int32_t c[3];
    float f[3];
    for (int k = 0; k < 3; ++k) {
        const float fl = floorf(p[k]);
        c[k] = static_cast<int32_t>(fl);
        const float t = p[k] - fl;
        f[k] = t * t * (3.f - 2.f * t);
    }
    auto at = [&](int x, int y, int z) {
        uint32_t h = static_cast<uint32_t>(c[0] + x) * 0x8da6b343u ^ static_cast<uint32_t>(c[1] + y) * 0xd8163841u ^
                     static_cast<uint32_t>(c[2] + z) * 0xcb1ab31fu;
        h ^= h >> 13;
        h *= 0x5bd1e995u;
        h ^= h >> 15;
        return static_cast<float>(h & 0xFFFFu) * (2.f / 65535.f) - 1.f;
    };
    float v = 0;
    for (int i = 0; i < 8; ++i) {
        const int x = i & 1, y = i >> 1 & 1, z = i >> 2;
        v += at(x, y, z) * (x ? f[0] : 1.f - f[0]) * (y ? f[1] : 1.f - f[1]) * (z ? f[2] : 1.f - f[2]);
    }
    return v;
}

// v0.66.2 [Bin] client.dll, slots 3 and 24 of each C_INIT_ class: the attributes an initializer
// writes, a bit a field, and whether it changes what others gave (the second round).
struct Writes {
    uint32_t fields;
    bool second;
};
Writes writes(const vpcf::Op& o, bool v6) {
    const float* q = o.p;
    auto bit = [](float f) { return 1u << (static_cast<uint32_t>(f) & 31u); };
    switch (o.type) {
        case vpcf::INIT_SPHERE:
        case vpcf::INIT_BOX:
        case vpcf::INIT_PATH:
        case vpcf::INIT_PATH_RANDOM: return {0x5, false};
        case vpcf::INIT_PARENT: return {0x7, false};
        case vpcf::INIT_LIFETIME: return {0x2, false};
        case vpcf::INIT_COLOR: return {v6 ? bit(q[8]) : 0x40u, false};
        case vpcf::INIT_ALPHA: return {0x80, false};
        case vpcf::INIT_RADIUS: return {0x8, false};
        case vpcf::INIT_ROTATION: return {0x10, false};
        case vpcf::INIT_SEQUENCE: return {0x200, false};
        case vpcf::INIT_SEQUENCE2: return {0x2000, false};
        case vpcf::INIT_TRAIL_LENGTH: return {0x400, false};
        case vpcf::INIT_NOISE_SCALAR: return {bit(q[2]), false};
        case vpcf::INIT_ROTATION_SPEED: return {0x20, false};
        case vpcf::INIT_YAW: return {0x1000, false};
        case vpcf::INIT_BETWEEN: return {0x7, false};
        default: return {~0u, true};
    }
}

bool emitters_done(const vpcf::View& v, const Instance& in) {
    if (in.stopped) return true;
    const vpcf::System& s = v.systems[in.def];
    for (uint32_t i = 0; i < s.op_count; ++i) {
        const vpcf::Op& o = v.ops[s.op_first + i];
        if (o.kind != vpcf::KIND_EMITTER) continue;
        if (o.type == vpcf::EMIT_INSTANT && !in.emitted) return false;
        if (o.type == vpcf::EMIT_CONTINUOUS && (o.p[1] <= 0.f || in.time < o.p[2] + o.p[1])) return false;
    }
    return true;
}

}  // namespace

bool Instance::done() const { return def < 0; }

bool System::load(const void* data, size_t size, const char** err) {
    inst_.clear();
    leads_.clear();
    if (!vpcf::parse(data, size, &v_, err)) return false;
    leads_.assign(v_.header->systems.count, false);  // v1.1.0
    for (uint32_t s = 0; s < v_.header->systems.count; ++s)
        for (uint32_t i = 0; i < v_.systems[s].op_count; ++i)
            switch (const vpcf::Op& o = v_.ops[v_.systems[s].op_first + i]; o.type) {
                case vpcf::OP_CHILD_CPS:
                case vpcf::OP_SET_CPS:
                case vpcf::OP_CP_PLAYER:
                case vpcf::OP_CP_CENTER: leads_[s] = leads_[s] || v_.systems[s].child_count > 0; break;
                case vpcf::INIT_REPULSE: leads_[s] = leads_[s] || (v_.systems[s].child_count > 0 && o.p[13] >= 0.f); break;
                default: break;
            }
    return true;
}

float System::rnd(Instance& in) {
    // xorshift32
    in.rng ^= in.rng << 13;
    in.rng ^= in.rng >> 17;
    in.rng ^= in.rng << 5;
    return static_cast<float>(in.rng >> 8) * (1.f / 16777216.f);
}

void System::add(int sys, int effect, float delay, const ControlPoint* cps, int count, bool view_model, uint32_t parent) {
    const vpcf::System& s = v_.systems[sys];
    Instance in;
    in.def = sys;
    in.effect = effect;
    in.delay = delay;
    in.view_model = view_model;
    in.cp_count = count;
    in.cp.assign(cps, cps + count);
    in.cp_prev = in.cp;
    in.parent = parent;
    for (const Instance& p : inst_)  // v1.1.0
        if (parent && p.uid == parent) in.led = p.led || leads_[static_cast<size_t>(p.def)];
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    in.seed = rng_;
    in.rng = rng_ * 2654435769u;  // (never 0: the seed is not, and the factor is odd)
    in.uid = next_uid_++;
    if (next_uid_ == 0) next_uid_ = 1;
    in.p.reserve(s.max_particles < 64u ? s.max_particles : 64u);  // v0.66.2 grows: an acid pool may hold 2000, a flash holds 3
    const uint32_t uid = in.uid;
    inst_.push_back(static_cast<Instance&&>(in));
    // [SDK] children start with the parent, after their own delay.
    for (uint32_t c = 0; c < s.child_count; ++c) {
        const vpcf::Child& ch = v_.children[s.child_first + c];
        add(static_cast<int>(ch.system), effect, delay + ch.delay, cps, count, view_model, uid);
    }
}

bool System::endless(const char* name) const {
    std::vector<int> open;
    const int first = v_.find(name);
    if (first >= 0) open.push_back(first);
    for (size_t at = 0; at < open.size() && at < 256; ++at) {  // (a system is nobody's child's child: the converter saw to it)
        const vpcf::System& s = v_.systems[open[at]];
        for (uint32_t i = 0; i < s.op_count; ++i) {
            const vpcf::Op& o = v_.ops[s.op_first + i];
            if (o.kind == vpcf::KIND_EMITTER && o.type == vpcf::EMIT_CONTINUOUS && o.p[1] <= 0.f) return true;
        }
        for (uint32_t c = 0; c < s.child_count; ++c) open.push_back(static_cast<int>(v_.children[s.child_first + c].system));
    }
    return false;
}

int System::start(const char* name, const ControlPoint* cps, int count) {
    const int sys = v_.find(name);
    if (sys < 0 || count < 1) return 0;
    if (count > vpcf::kMaxControlPoints) count = vpcf::kMaxControlPoints;
    const int id = next_effect_++;
    if (next_effect_ <= 0) next_effect_ = 1;
    add(sys, id, 0.f, cps, count, (v_.systems[sys].flags & vpcf::SYS_VIEW_MODEL) != 0, 0);
    return id;
}

void System::move(int effect, int index, const ControlPoint& cp) {
    if (index < 0 || index >= vpcf::kMaxControlPoints) return;
    for (Instance& in : inst_)
        if (in.effect == effect) {
            if (index >= in.cp_count) {
                const ControlPoint first = in.cp[0];
                in.cp_count = index + 1;
                in.cp.resize(static_cast<size_t>(in.cp_count), first);
                in.cp_prev.resize(static_cast<size_t>(in.cp_count), first);
                in.cp_prev[static_cast<size_t>(index)] = cp;
            }
            in.cp[static_cast<size_t>(index)] = cp;
        }
}

const Instance* System::parent_of(const Instance& in) const {
    for (const Instance& p : inst_)
        if (p.uid == in.parent) return &p;
    return nullptr;
}

void System::stop(int effect) {
    for (Instance& in : inst_)
        if (in.effect == effect) in.stopped = true;
}

void System::set_dormant(int effect, bool dormant) {
    for (Instance& in : inst_)
        if (in.effect == effect) in.dormant = dormant;
}

void System::set_view(const float eye[3], const float planes[6][4]) {
    have_view_ = true;
    memcpy(eye_, eye, sizeof eye_);
    memcpy(planes_, planes, sizeof planes_);
}

// v0.66.2 The rest keeps its order: a child comes after its parent, whose particles it may need.
void System::sweep(bool (*gone)(const System&, const Instance&, int), int arg) {
    size_t n = 0;
    for (size_t i = 0; i < inst_.size(); ++i) {
        if (gone(*this, inst_[i], arg)) continue;
        if (n != i) inst_[n] = static_cast<Instance&&>(inst_[i]);
        ++n;
    }
    inst_.resize(n);
}

void System::kill(int effect) {
    sweep([](const System&, const Instance& in, int e) { return in.effect == e; }, effect);
}

// [Bin] client.dll's operator strength: the system's time, shifted and scaled by the random
// time offset and time scale when they have a seed, or the time within the fade-oscillate
// period; 0 before the fade-in starts or after the fade-out ends, rising and falling linearly
// between; with a strength seed, scaled by the random strength.
float System::strength(const vpcf::Op& o, const Instance& in) const {
    const float* f = o.fade;
    if (f[0] == 0.f && f[1] == 0.f && f[2] == 0.f && f[3] == 0.f && f[4] == 0.f && o.seed[2] == 0) return 1.f;
    float t = in.time;
    if (o.seed[0] != 0) t = fmaxf(0.f, t + lerpf(hrand(in.seed + o.seed[0]), o.time_offset[0], o.time_offset[1]));
    if (o.seed[1] != 0 && t > f[0]) t = f[0] + (t - f[0]) / fmaxf(1e-4f, lerpf(hrand(in.seed + o.seed[1]), o.time_scale[0], o.time_scale[1]));
    if (f[4] > 0.f) t = fmodf(in.time / f[4], 1.f);
    float s;
    if (f[0] > t || (f[3] > 0.f && t > f[3])) {
        s = 0.f;
    } else {
        const float in_end = fmaxf(f[1], f[0]), out_start = fmaxf(f[2], in_end), out_end = fmaxf(f[3], out_start);
        s = 1.f;
        if (in_end > t && in_end > f[0]) s = fminf(s, (t - f[0]) / (in_end - f[0]));
        if (t > out_start && out_end > out_start) s = fminf(s, (out_end - t) / (out_end - out_start));
    }
    if (o.seed[2] != 0) s *= fmaxf(0.f, lerpf(hrand(in.seed + o.seed[2]), o.strength[0], o.strength[1]) * s);
    return s;
}

bool System::alive(int effect) const {
    for (const Instance& in : inst_)
        if (in.effect == effect) return true;
    return false;
}

int System::particle_count() const {
    int n = 0;
    for (const Instance& in : inst_) n += static_cast<int>(in.p.size());
    return n;
}

void System::drawn() {
    for (Instance& in : inst_)
        if (!in.p.empty()) ++in.drawn;
}

void System::init_particle(Instance& in, Particle& p) {
    const vpcf::System& s = v_.systems[in.def];
    p.id = in.next_id++;
    // [SDK] the defaults before any initializer: the system's radius and colour, lifetime 1.
    memcpy(p.pos, cp_then(in, 0.f, p.created).pos, sizeof p.pos);
    p.vel[0] = p.vel[1] = p.vel[2] = 0.f;
    p.radius = s.radius;
    p.rot = 0.f;
    p.spin = 0.f;
    memcpy(p.color, s.color, sizeof p.color);
    p.alpha = s.alpha;
    p.alpha2 = 1.f;
    p.life = 1.f;
    p.trail = 0.1f;
    p.fade = 0.f;
    p.cull = rnd(in);
    p.osc_rate = p.osc_freq = 0.f;
    p.osc_st = p.osc_en = 0.f;
    p.osc_op = -1;
    p.fade_in = 0.f;
    p.seq = p.seq2 = 0;
    p.glow[0] = p.glow[1] = p.glow[2] = p.glow[3] = 1.f;
    p.side = 1.f;
    // v0.66.2 [Bin] 0x1036d340, the two rounds (particles.h). No initializer asks for its strength.
    const bool v6 = v_.v6();
    uint32_t open = ~0u;
    for (int round = 0; round < 2; ++round)
        for (uint32_t i = 0; i < s.op_count; ++i) {
            const vpcf::Op& o = v_.ops[s.op_first + i];
            if (o.kind != vpcf::KIND_INIT) continue;
            const Writes w = writes(o, v6);
            if (w.second != (round == 1) || (!w.second && !(open & w.fields))) continue;
            initialize(in, p, o);
            if (!w.second) open &= ~w.fields;
        }
    // Per-particle values the operators need.
    for (uint32_t i = 0; i < s.op_count; ++i) {
        const vpcf::Op& o = v_.ops[s.op_first + i];
        if (o.kind != vpcf::KIND_OP) continue;
        const float* q = o.p;
        if (o.type == vpcf::OP_ALPHA_FADE_OUT) {
            p.fade = q[0] + (q[1] - q[0]) * powf(rnd(in), q[2]);
            if (q[3] != 0.f) p.fade *= p.life;
        } else if (o.type == vpcf::OP_FADE_IN) {
            p.fade_in = q[0] + (q[1] - q[0]) * powf(rnd(in), q[2]);
            if (q[3] != 0.f) p.fade_in *= p.life;
        } else if (o.type == vpcf::OP_OSCILLATE) {
            p.osc_rate = rnd(in, q[1], q[2]);
            p.osc_freq = rnd(in, q[3], q[4]);
            p.osc_st = lerpf(prand(p, i, 0), q[6], q[7]);
            p.osc_en = lerpf(prand(p, i, 1), q[8], q[9]);
            p.osc_op = static_cast<int32_t>(i);
        }
    }
    p.radius0 = p.radius;
    p.alpha0 = p.alpha;
    p.life0 = p.life;
    memcpy(p.color0, p.color, sizeof p.color);
}

void System::initialize(Instance& in, Particle& p, const vpcf::Op& o) {
    const vpcf::System& s = v_.systems[in.def];
    const ControlPoint& cp = in.cp[0];
    const vpcf::Material* mat = s.material != vpcf::kNone ? &v_.materials[s.material] : nullptr;
    const float* q = o.p;
    {
        switch (o.type) {
            case vpcf::INIT_SPHERE: {
                // [Bin] "randomly distribute to highest supplied Control Point": a random point
                // from the given one to the highest supplied, which grows from the given one over
                // the growth time.
                int ci = static_cast<int>(q[18]);
                if (q[19] != 0.f) {
                    const float g = q[20] != 0.f ? fminf(in.time, q[20]) / q[20] : 1.f;
                    const int hi = static_cast<int>(floorf(static_cast<float>(in.cp_count - 1) * g));
                    ci += static_cast<int>(static_cast<float>(hi - ci + 1) * rnd(in));
                }
                const ControlPoint cp = cp_then(in, static_cast<float>(ci), p.created);
                // [SDK] a random point in the unit sphere, its length kept; abs/bias per axis,
                // renormalised; distance = lerp(length, min, max). The direction also carries the
                // random speed; the local speed is added in the control point's frame.
                float r[3], len2;
                do {
                    for (int k = 0; k < 3; ++k) r[k] = rnd(in, -1.f, 1.f);
                    len2 = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
                } while (len2 > 1.f || len2 < 1e-12f);
                const float len = sqrtf(len2);
                for (int k = 0; k < 3; ++k) {
                    if (q[5 + k] != 0.f) r[k] = fabsf(r[k]);
                    r[k] *= q[2 + k];
                }
                const float n = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
                float dir[3] = {0, 0, 0};
                if (n > 1e-12f)
                    for (int k = 0; k < 3; ++k) dir[k] = r[k] / n;
                if (q[8] != 0.f) {
                    float w[3];
                    local_to_world(cp, dir, w);
                    memcpy(dir, w, sizeof w);
                }
                const float dist = lerpf(len, q[0], q[1]);
                const float speed = q[9] + (q[10] - q[9]) * powf(rnd(in), q[11]);
                float ls[3], lw[3];
                for (int k = 0; k < 3; ++k) ls[k] = rnd(in, q[12 + k], q[15 + k]);
                local_to_world(cp, ls, lw);
                for (int k = 0; k < 3; ++k) {
                    p.pos[k] = cp.pos[k] + dir[k] * dist;
                    p.vel[k] = dir[k] * speed + lw[k];
                }
                break;
            }
            case vpcf::INIT_LIFETIME: p.life = q[0] + (q[1] - q[0]) * powf(rnd(in), q[2]); break;
            case vpcf::INIT_COLOR: {
                const float t = rnd(in);
                float* c = v_.v6() && static_cast<int>(q[8]) == 22 ? p.glow : p.color;  // v0.66.2 22: the outline's
                for (int k = 0; k < 3; ++k) c[k] = lerpf(t, q[k], q[4 + k]) * (1.f / 255.f);
                break;
            }
            case vpcf::INIT_ALPHA: p.alpha = (q[0] + (q[1] - q[0]) * powf(rnd(in), q[2])) * (1.f / 255.f); break;
            case vpcf::INIT_RADIUS: p.radius = q[0] + (q[1] - q[0]) * powf(rnd(in), q[2]); break;
            case vpcf::INIT_ROTATION: p.rot = (q[0] + q[1] + (q[2] - q[1]) * powf(rnd(in), q[3])) * kDeg; break;
            case vpcf::INIT_SEQUENCE:
            case vpcf::INIT_SEQUENCE2: {  // v1.0.6 [Bin] 0x1039f370
                // v1.0.6 [Bin] client.dll 0x1039e7bf: cut off towards 0, so "19 to 5" works too (7 to 19).
                const int lo = static_cast<int>(q[0]), hi = static_cast<int>(q[1]);
                int s2 = lo + static_cast<int>(rnd(in) * static_cast<float>(hi - lo + 1));
                if (s2 > hi && hi >= lo) s2 = hi;
                (o.type == vpcf::INIT_SEQUENCE ? p.seq : p.seq2) = s2;
                break;
            }
            case vpcf::INIT_TRAIL_LENGTH: p.trail = q[0] + (q[1] - q[0]) * powf(rnd(in), q[2]); break;
            case vpcf::INIT_VELOCITY_NOISE: {
                // [SDK] adds a velocity between the minimum and maximum (local: in the CP's frame);
                // uniform random in place of the noise field [Ours].
                float l[3], w[3];
                for (int k = 0; k < 3; ++k) l[k] = rnd(in, q[k], q[3 + k]);
                if (q[6] != 0.f) local_to_world(cp, l, w);
                else memcpy(w, l, sizeof w);
                for (int k = 0; k < 3; ++k) p.vel[k] += w[k];
                break;
            }
            case vpcf::INIT_PREAGE:
                // [SDK] the particle starts this fraction of its lifetime old.
                p.created -= rnd(in, q[0], q[1]) * p.life;
                break;
            case vpcf::INIT_OFFSET: {
                float l[3], w[3];
                for (int k = 0; k < 3; ++k) l[k] = rnd(in, q[k], q[3 + k]) * (q[7] != 0.f ? p.radius : 1.f);
                if (q[6] != 0.f) local_to_world(cp, l, w);
                else memcpy(w, l, sizeof w);
                for (int k = 0; k < 3; ++k) p.pos[k] += w[k];
                break;
            }
            case vpcf::INIT_WARP: {
                // [SDK] scales the offset from the control point per axis (in its frame); with a
                // transition time, min..max follow the system's age instead of a random value.
                // v0.66.2 [Bin] 0x10397970: by the time it was made, from the transition's start, the
                // sizes the other way round when reversed; the velocity it has is scaled as well.
                const ControlPoint cp = cp_then(in, q[7], p.created);
                const float *a = q[9] != 0.f ? q + 3 : q, *b = q[9] != 0.f ? q : q + 3;
                float w[3];
                if (q[6] > 0.f) {
                    const float t = clampf((p.created - q[8]) / q[6], 0.f, 1.f);
                    for (int k = 0; k < 3; ++k) w[k] = lerpf(t, a[k], b[k]);
                } else {
                    for (int k = 0; k < 3; ++k) w[k] = rnd(in, q[k], q[3 + k]);
                }
                float d[3] = {p.pos[0] - cp.pos[0], p.pos[1] - cp.pos[1], p.pos[2] - cp.pos[2]}, l[3];
                world_to_local(cp, d, l);
                for (int k = 0; k < 3; ++k) l[k] *= w[k];
                local_to_world(cp, l, d);
                for (int k = 0; k < 3; ++k) p.pos[k] = cp.pos[k] + d[k];
                world_to_local(cp, p.vel, l);
                for (int k = 0; k < 3; ++k) l[k] *= w[k];
                local_to_world(cp, l, p.vel);
                break;
            }
            case vpcf::INIT_NOISE_SCALAR:
            case vpcf::INIT_REMAP_SCALAR: {
                float val;
                if (o.type == vpcf::INIT_NOISE_SCALAR) {
                    val = rnd(in, q[0], q[1]);  // uniform in place of the noise field [Ours]
                } else {
                    // [SDK] only for particles created inside the emitter-time window, if given;
                    // with "only active within specified input range", only for inputs inside it.
                    if (q[6] >= 0.f && q[7] >= 0.f && (p.created < q[6] || p.created >= q[7])) break;
                    const float in_v = get_field(p, static_cast<int>(q[0]));
                    if (q[9] != 0.f && (in_v < fminf(q[2], q[3]) || in_v > fmaxf(q[2], q[3]))) break;
                    val = remap_clamped(in_v, q[2], q[3], q[4], q[5]);
                }
                const int out = static_cast<int>(o.type == vpcf::INIT_NOISE_SCALAR ? q[2] : q[1]);
                // "output is scalar of initial random range": scales the value the field has.
                if (o.type == vpcf::INIT_REMAP_SCALAR && q[8] != 0.f) val *= get_field(p, out);
                set_field(p, out, val);
                break;
            }
            case vpcf::INIT_PATH: path_point(in, q, p.id, p.pos); break;
            case vpcf::INIT_PATH_RANDOM: {  // v1.1.0 [SDK] anywhere on the way, and up to "maximum distance" off it on each axis
                const ControlPoint from = cp_then(in, q[0], p.created), to = cp_then(in, q[1], p.created);
                const float t = rnd(in, 0.f, 1.f);
                for (int k = 0; k < 3; ++k) p.pos[k] = from.pos[k] + (to.pos[k] - from.pos[k]) * t + rnd(in, -q[2], q[2]);
                break;
            }
            case vpcf::INIT_REMAP_DISTANCE: {
                // [SDK] the distance to the control point, remapped (clamped) into the field.
                const ControlPoint c = cp_then(in, q[5], p.created);
                const float d[3] = {p.pos[0] - c.pos[0], p.pos[1] - c.pos[1], p.pos[2] - c.pos[2]};
                const float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (q[7] != 0.f && (dist < q[0] || dist > q[1])) break;
                const int out = static_cast<int>(q[2]);
                float val = remap_clamped(dist, q[0], q[1], q[3], q[4]);
                if (q[6] != 0.f) val *= get_field(p, out);
                set_field(p, out, val);
                break;
            }
            case vpcf::INIT_VELOCITY_RANDOM: {
                // [SDK] a random direction at a random speed, plus a random speed in the control
                // point's frame.
                float r[3], len2;
                do {
                    for (int k = 0; k < 3; ++k) r[k] = rnd(in, -1.f, 1.f);
                    len2 = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
                } while (len2 > 1.f || len2 < 1e-12f);
                const float sp = rnd(in, q[1], q[2]) / sqrtf(len2);
                float l[3], w[3];
                for (int k = 0; k < 3; ++k) l[k] = rnd(in, q[3 + k], q[6 + k]);
                local_to_world(cpn(in, q[0]), l, w);
                for (int k = 0; k < 3; ++k) p.vel[k] += r[k] * sp + w[k];
                break;
            }
            case vpcf::INIT_BOX: {
                // [SDK] a random point in the box around the control point (world axes).
                const ControlPoint c = cp_then(in, q[6], p.created);
                for (int k = 0; k < 3; ++k) p.pos[k] = c.pos[k] + rnd(in, q[k], q[3 + k]);
                break;
            }
            case vpcf::INIT_REMAP_VECTOR: {
                if (q[10] >= 0.f && q[11] >= 0.f && (p.created < q[10] || p.created >= q[11])) break;
                const float t = q[3] != q[2] ? clampf((p.created - q[2]) / (q[3] - q[2]), 0.f, 1.f) : 1.f;
                float l[3], w[3];
                for (int k = 0; k < 3; ++k) l[k] = lerpf(t, q[4 + k], q[7 + k]);
                if (static_cast<int>(q[1]) == 0) {
                    // Position: an offset from the control point, in its frame when local. v0.66.2 [Bin]
                    // 0x103984b0: it is put there, at rest, wherever it was.
                    const ControlPoint c = cp_then(in, q[13], p.created);
                    if (q[12] != 0.f) local_to_world(c, l, w);
                    else memcpy(w, l, sizeof w);
                    for (int k = 0; k < 3; ++k) {
                        p.pos[k] = c.pos[k] + w[k];
                        p.vel[k] = 0.f;
                    }
                } else if (static_cast<int>(q[1]) == 6) {
                    for (int k = 0; k < 3; ++k) p.color[k] = q[14] != 0.f ? p.color[k] * l[k] : l[k];  // v0.66.2 of what it had
                }
                break;
            }
            case vpcf::INIT_VELOCITY_CP:
                // [SDK, from memory] adds the control point's own motion x the scale. [Bin]
                // server.dll dispatches the infected's blood with control point 1 at the
                // infected's origin, fixed for the effect's life: no motion, so the velocity the
                // other initializers gave stays.
                break;
            case vpcf::INIT_LIFETIME_SEQUENCE:
                // [SDK] the lifetime of one pass through the particle's sheet sequence.
                if (mat && mat->seq_count > 0 && q[0] > 0.f) {
                    uint32_t sq = static_cast<uint32_t>(p.seq < 0 ? 0 : p.seq);
                    if (sq >= mat->seq_count) sq = mat->seq_count - 1;
                    // v0.66.2 [Bin] 0x10397fa2: its frames' durations together, not their number.
                    const vpcf::Sequence& sn = v_.sequences[mat->seq_first + sq];
                    p.life = (sn.total > 0.f ? sn.total : static_cast<float>(sn.frame_count)) / q[0];
                }
                break;
            case vpcf::INIT_YAW_FLIP:  // half a turn about the upright axis
                if (rnd(in) < q[0]) p.side = -p.side;
                break;
            case vpcf::INIT_YAW: p.side = cosf((q[0] + lerpf(powf(rnd(in), q[3]), q[1], q[2])) * kDeg); break;  // v1.1.0 [SDK]
            case vpcf::INIT_ROTATION_SPEED:  // v1.1.0 [SDK]
                p.spin = (q[0] + lerpf(powf(rnd(in), q[3]), q[1], q[2])) * kDeg;
                if (q[4] != 0.f && rnd(in) < 0.5f) p.spin = -p.spin;
                break;
            case vpcf::INIT_BETWEEN: {
                // v1.1.0 [Bin] 0x1038ae70: straight to the other control point (or somewhere about it), alive until it is there.
                const ControlPoint c = cp_then(in, q[4], p.created);
                float d[3], r[3] = {0, 0, 0}, l2;
                if (q[2] != 0.f) {
                    do {
                        for (float& x : r) x = rnd(in, -1.f, 1.f);
                        l2 = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
                    } while (l2 > 1.f);
                }
                for (int k = 0; k < 3; ++k) d[k] = c.pos[k] + r[k] * q[2] - p.pos[k];
                float far = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                const float speed = lerpf(rnd(in), q[0], q[1]);
                if (far <= 0.f || speed <= 0.f) {
                    p.life = 0.f;
                    break;
                }
                for (float& x : d) x /= far;
                if (q[3] > 0.f) {
                    for (int k = 0; k < 3; ++k) p.pos[k] += d[k] * q[3];
                    far = fmaxf(0.f, far - q[3]);
                }
                p.life = far / speed;
                for (int k = 0; k < 3; ++k) p.vel[k] = d[k] * speed;
                break;
            }
            case vpcf::INIT_INHERIT: {
                // v1.1.0 [Bin] 0x1038bd30: the control point's own way since the last step, x the scale, is where it comes from.
                const size_t ci = static_cast<size_t>(cp_index(in, q[0]));
                for (int k = 0; k < 3; ++k) p.vel[k] += (in.cp[ci].pos[k] - in.cp_prev[ci].pos[k]) * q[1] / in.before;
                break;
            }
            case vpcf::INIT_REPULSE: {
                // v1.1.0 [Bin] 0x10398920: away from what is near: the share of the reach that something takes in each of
                // the six directions, all together the way and how strong; without any, up and no push. The strength runs
                // between the two speeds and counts again; the speeds are units a step.
                float w[4];
                if (q[7] != 0.f) feel(in, p.pos, q[8] != 0.f ? p.radius : q[11], w);
                else if (q[12] != 0.f) {  // the parent's, as two of the control points
                    const ControlPoint &way = cpn(in, q[6]), &amount = cpn(in, q[6] + 1.f);
                    memcpy(w, way.pos, sizeof way.pos);
                    w[3] = amount.pos[0];
                } else {
                    if (in.push_at != in.time) {
                        in.push_at = in.time;
                        feel(in, cp_then(in, q[6], p.created).pos, q[11], in.push);
                        for (int k = 0; k < 3; ++k) in.push[k] *= in.push[3];
                        in.cast = static_cast<int>(q[13]);
                    }
                    memcpy(w, in.push, sizeof w);
                }
                if (q[7] != 0.f)
                    for (int k = 0; k < 3; ++k) w[k] *= w[3];
                for (int k = 0; k < 3; ++k) {
                    const float d = w[k] * lerpf(w[3], q[k], q[3 + k]) * (q[10] != 0.f ? p.radius : 1.f);
                    p.pos[k] += d;
                    if (q[9] == 0.f) p.vel[k] += d / in.before;
                }
                break;
            }
            case vpcf::INIT_PARENT: {
                // v0.66.2 [Bin] 0x10399a10: where one of the parent's particles was when this one was
                // made: one at random, or each in turn; without any, it has no life.
                const Instance* from = in.parent ? parent_of(in) : nullptr;
                if (!in.parent) {
                    p.pos[0] = p.pos[1] = p.pos[2] = 0.f;
                    break;
                }
                if (!from || from->p.empty()) {
                    p.life = 0.f;
                    break;
                }
                const uint32_t n = static_cast<uint32_t>(from->p.size());
                if (q[1] != 0.f) in.parent_next = static_cast<uint32_t>(rnd(in) * static_cast<float>(n));
                if (in.parent_next >= n) in.parent_next = 0;
                const Particle& a = from->p[in.parent_next++];
                const float f = in.h > 0.f ? clampf((p.created - (in.time - in.h)) / in.h, 0.f, 1.f) : 1.f;
                for (int k = 0; k < 3; ++k) {
                    p.pos[k] = a.pos[k] - a.vel[k] * in.h * (1.f - f);
                    p.vel[k] = a.vel[k] * f * q[0];
                }
                break;
            }
            case vpcf::INIT_GROUND: {
                // v0.66.2 [Bin] 0x103971a0: onto what is below it.
                const float down[3] = {p.pos[0], p.pos[1], p.pos[2] - q[1]};
                const float f = trace_ ? trace_(trace_ctx_, p.pos, down, q[3] != 0.f, nullptr) : 1.f;
                if (f >= 1.f && q[2] != 0.f) p.life = -1.f;
                p.pos[2] -= q[1] * f - q[0];
                break;
            }
            default: break;
        }
    }
}

// v1.1.0 [Bin] 0x10398920: what is within `reach` of `at` in the six directions: the way from it all, and how strong.
void System::feel(Instance&, const float at[3], float reach, float push[4]) const {
    push[0] = push[1] = push[2] = push[3] = 0.f;
    for (int k = 0; k < 6 && trace_; ++k) {
        const float s = k & 1 ? -1.f : 1.f;
        float to[3] = {at[0], at[1], at[2]};
        to[k >> 1] += s * reach;
        const float near = 1.f - trace_(trace_ctx_, at, to, false, nullptr);
        push[k >> 1] -= s * near;
        push[3] += near;
    }
    const float len = sqrtf(push[0] * push[0] + push[1] * push[1] + push[2] * push[2]);
    if (len <= 0.f) {
        push[2] = 1.f;
        push[3] = 0.f;
        return;
    }
    for (int k = 0; k < 3; ++k) push[k] /= len;
}

// v1.1.0 the operators that place control points, before the emitters ([Bin] their slot 29): its own and its children's.
void System::place_points(Instance& in) {
    const vpcf::System& s = v_.systems[in.def];
    auto place = [&](float number, const float pos[3]) {
        const int n = static_cast<int>(clampf(number, 0.f, vpcf::kMaxControlPoints - 1.f));
        const bool is_new = n >= in.cp_count;
        if (is_new) {
            const ControlPoint zero = in.cp[0];
            in.cp_count = n + 1;
            in.cp.resize(static_cast<size_t>(in.cp_count), zero);
            in.cp_prev.resize(static_cast<size_t>(in.cp_count), zero);
        }
        memcpy(in.cp[static_cast<size_t>(n)].pos, pos, sizeof in.cp[0].pos);
        if (is_new) in.cp_prev[static_cast<size_t>(n)] = in.cp[static_cast<size_t>(n)];
        if (n < 32) in.gives |= 1u << n;
    };
    for (uint32_t i = 0; i < s.op_count; ++i) {
        const vpcf::Op& o = v_.ops[s.op_first + i];
        if (o.kind != vpcf::KIND_OP || (o.type != vpcf::OP_SET_CPS && o.type != vpcf::OP_CP_PLAYER && o.type != vpcf::OP_CP_CENTER)) continue;
        if (strength(o, in) <= 0.f) continue;
        const float* q = o.p;
        float at[3];
        if (o.type == vpcf::OP_SET_CPS) {  // [Bin] 0x103aa2f0
            const ControlPoint head = cpn(in, q[1]);
            for (int c = 0; c < 4; ++c) {
                const float* c0 = q + 2 + c * 4;
                memcpy(at, c0 + 1, sizeof at);
                if (q[0] == 0.f) {
                    local_to_world(head, c0 + 1, at);
                    for (int k = 0; k < 3; ++k) at[k] += head.pos[k];
                }
                place(c0[0], at);
            }
        } else if (o.type == vpcf::OP_CP_PLAYER) {  // [Bin] 0x103ac0f0: the eye
            if (!have_view_) continue;
            for (int k = 0; k < 3; ++k) at[k] = eye_[k] + q[1 + k];
            place(q[0], at);
        } else {  // [Bin] 0x103adce0: the middle of the room they take
            if (in.p.empty()) continue;
            for (int k = 0; k < 3; ++k) at[k] = (in.bmin[k] + in.bmax[k]) * 0.5f + q[1 + k];
            place(q[0], at);
        }
    }
}

void System::spawn(Instance& in, int n, float t0, float t1) {
    const vpcf::System& s = v_.systems[in.def];
    for (int i = 0; i < n; ++i) {
        if (in.p.size() >= s.max_particles) return;
        Particle p;
        // Creation times spread evenly over the emission interval.
        p.created = n > 1 ? lerpf((static_cast<float>(i) + 1.f) / static_cast<float>(n), t0, t1) : t1;
        init_particle(in, p);
        p.age = in.time - p.created;
        in.p.push_back(p);
    }
}

// Movement Lock to Control Point: what the control point moved since the last update moves the
// particles too (with "lock rotation", turns them with it). v0.66.2 [Bin] 0x103b5570: one made in
// between goes along for its share of that time (its place was the point's at that moment), and the
// hold loosens between two shares of its life, each drawn for the particle between two numbers.
void System::hold(Instance& in, bool fresh) {
    const vpcf::System& s = v_.systems[in.def];
    const float now_t = in.from + in.span;
    for (uint32_t i = 0; i < s.op_count; ++i) {
        const vpcf::Op& o = v_.ops[s.op_first + i];
        if (o.kind != vpcf::KIND_OP || o.type != vpcf::OP_LOCK_CP || strength(o, in) <= 0.f) continue;
        const size_t ci = static_cast<size_t>(cp_index(in, o.p[0]));
        const ControlPoint &now = in.cp[ci], &was = in.cp_prev[ci];
        const float* q = o.p;
        const bool loosens = v_.v6() && q[2] < 1.f;
        for (Particle& p : in.p) {
            if ((p.id >= in.fresh) != fresh) continue;
            float w = fresh && in.span > 0.f ? clampf((now_t - p.created) / in.span, 0.f, 1.f) : 1.f;
            if (loosens) {
                const float st = lerpf(powf(prand(p, i, 0), q[4]), q[2], q[3]), en = lerpf(powf(prand(p, i, 1), q[7]), q[5], q[6]);
                const float f = clampf(life_frac(p), 0.f, 1.f);
                w *= 1.f - (en != st ? clampf((f - st) / (en - st), 0.f, 1.f) : f > st ? 1.f : 0.f);
            }
            if (w <= 0.f) continue;
            if (q[1] != 0.f) {
                float d[3] = {p.pos[0] - was.pos[0], p.pos[1] - was.pos[1], p.pos[2] - was.pos[2]}, l[3], v[3];
                world_to_local(was, d, l);
                local_to_world(now, l, d);
                world_to_local(was, p.vel, l);
                local_to_world(now, l, v);
                for (int k = 0; k < 3; ++k) {
                    p.pos[k] += (now.pos[k] + d[k] - p.pos[k]) * w;
                    p.vel[k] += (v[k] - p.vel[k]) * w;
                }
            } else {
                for (int k = 0; k < 3; ++k) p.pos[k] += (now.pos[k] - was.pos[k]) * w;
            }
        }
    }
}

void System::step(Instance& in, float h, bool first, bool last, int worker) {
    const vpcf::System& s = v_.systems[in.def];
    if (first) hold(in, false);  // those that were there, before new ones come
    const float t0 = in.time;
    in.h = h;
    in.time += h;
    const float t1 = in.time;
    for (Particle& p : in.p) p.age = t1 - p.created;
    place_points(in);
    // Emitters.
    for (uint32_t i = 0; i < s.op_count && !in.stopped; ++i) {
        const vpcf::Op& o = v_.ops[s.op_first + i];
        if (o.kind != vpcf::KIND_EMITTER) continue;
        const float str = strength(o, in);
        if (str <= 0.f) continue;
        if (o.type == vpcf::EMIT_INSTANT) {
            if (!in.emitted && t1 >= o.p[1]) {
                in.emitted = true;
                spawn(in, static_cast<int>(o.p[0]), o.p[1], o.p[1]);
            }
        } else if (o.type == vpcf::EMIT_CONTINUOUS) {
            const float a = t0 > o.p[2] ? t0 : o.p[2];
            const float end = o.p[1] > 0.f ? o.p[2] + o.p[1] : 1e30f;
            const float b = t1 < end ? t1 : end;
            if (b > a) {
                // [Bin] the rate x the strength, and x ("scale emission to used control
                // points" x the highest control point) when that is not 0.
                float rate = o.p[0] * str;
                float cps = o.p[3] * static_cast<float>(in.cp_count - 1);
                if (v_.v6()) {  // v0.66.2 [Bin] 0x1037f5e0: x the parent's particles; x a part of a control point's place
                    const Instance* up = o.p[4] != 0.f && in.parent ? parent_of(in) : nullptr;
                    if (o.p[4] != 0.f) cps = in.parent ? o.p[3] * (up ? static_cast<float>(up->p.size()) : 0.f) : o.p[3];
                    if (o.p[4] != 0.f && cps == 0.f) rate = 0.f;
                    if (o.p[5] >= 0.f) rate *= fmaxf(0.f, cpn(in, o.p[5]).pos[static_cast<int>(clampf(o.p[6], 0.f, 2.f))]);
                }
                if (cps != 0.f) rate *= cps;
                in.emit_acc += (b - a) * rate;
                const int n = static_cast<int>(in.emit_acc);
                in.emit_acc -= static_cast<float>(n);
                if (n > 0) spawn(in, n, a, b);
            }
        }
    }
    // Operators, in the file's order.
    bool follows = false;  // v1.0.1 the speed is what each has really moved, as in the game ([Bin] 0x103bca20: it keeps
                           // no speed, only where a particle was); so far where one of the tongue's operators asks for it
    for (Particle& p : in.p) memcpy(p.was, p.pos, sizeof p.was);
    for (uint32_t i = 0; i < s.op_count; ++i) {
        const vpcf::Op& o = v_.ops[s.op_first + i];
        if (o.kind != vpcf::KIND_OP) continue;
        const float str = strength(o, in);
        if (str <= 0.f) continue;
        const float* q = o.p;
        switch (o.type) {
            case vpcf::OP_MOVE: move(in, o, h, worker); break;
            case vpcf::OP_MAX_VELOCITY:  // v0.66.2 [Bin] 0x103af130
                for (Particle& p : in.p) {
                    const float v = sqrtf(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1] + p.vel[2] * p.vel[2]);
                    if (v <= q[0] || v <= 0.f) continue;
                    for (int k = 0; k < 3; ++k) {
                        const float cut = p.vel[k] * (q[0] / v);
                        p.pos[k] += (cut - p.vel[k]) * h;
                        p.vel[k] = cut;
                    }
                }
                break;
            case vpcf::OP_REMAP_SPEED: {
                // v0.66.2 [Bin] 0x103b40c0: its speed, remapped, into a field.
                const int out = static_cast<int>(q[0]);
                for (Particle& p : in.p) {
                    const float v = sqrtf(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1] + p.vel[2] * p.vel[2]);
                    float val = remap_clamped(v, q[1], q[2], q[3], q[4]);
                    if (q[5] != 0.f) val *= first_field(p, out);
                    if (p.life >= 0.f) set_field(p, out, lerpf(str, get_field(p, out), val));
                }
                break;
            }
            case vpcf::OP_MATCH_VELOCITY: {
                // v0.66.2 [Bin] 0x103b7e70: each a little toward the direction and speed they all had
                // the step before.
                const float* f = in.flock;
                const bool has = f[0] != 0.f || f[1] != 0.f || f[2] != 0.f;
                float sum[3] = {0, 0, 0}, speeds = 0;
                for (Particle& p : in.p) {
                    const float v = sqrtf(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1] + p.vel[2] * p.vel[2]);
                    for (int k = 0; k < 3; ++k) sum[k] += p.vel[k];
                    speeds += v;
                    if (!has || v <= 0.f) continue;
                    float d[3];
                    for (int k = 0; k < 3; ++k) d[k] = lerpf(q[0], p.vel[k] / v, f[k]);
                    const float n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    if (n < 1e-6f) continue;
                    const float to = lerpf(q[1], v, f[3]) / n;
                    for (int k = 0; k < 3; ++k) {
                        p.pos[k] += (d[k] * to - p.vel[k]) * h;
                        p.vel[k] = d[k] * to;
                    }
                }
                const float n = sqrtf(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
                for (int k = 0; k < 3; ++k) in.flock[k] = n > 0.f ? sum[k] / n : 0.f;
                in.flock[3] = in.p.empty() ? 0.f : speeds / static_cast<float>(in.p.size());
                break;
            }
            case vpcf::OP_DECAY:
                for (Particle& p : in.p)
                    if (p.age >= p.life) p.life = -1.f;
                break;
            case vpcf::OP_ALPHA_FADE_DECAY:
                // [SDK] alpha x (start->1 over the fade-in, 1->end over the fade-out), by lifetime
                // fraction; the particle ends at the end of its life.
                for (Particle& p : in.p) {
                    if (p.life < 0.f) continue;
                    const float f = p.life > 0.f ? p.age / p.life : 1.f;
                    if (f >= 1.f) {
                        p.life = -1.f;
                        continue;
                    }
                    float a = 1.f;
                    if (f < q[3]) a = spline_remap_clamped(f, q[2], q[3], q[0], 1.f);
                    else if (f >= q[4]) a = spline_remap_clamped(f, q[4], q[5], 1.f, q[1]);
                    p.alpha = p.alpha0 * a;
                }
                break;
            case vpcf::OP_ALPHA_FADE_OUT:
                // [SDK] only inside the fade-out: eased, or linear and biased by "fade bias".
                for (Particle& p : in.p) {
                    if (p.life < 0.f) continue;
                    const float start = p.life - p.fade;
                    if (p.age <= start) continue;
                    const float f = q[4] != 0.f ? spline_remap_clamped(p.age, start, p.life, 1.f, 0.f)
                                                : bias(remap_clamped(p.age, start, p.life, 1.f, 0.f), q[5]);
                    p.alpha = p.alpha0 * f;
                }
                break;
            case vpcf::OP_FADE_IN:
                // [SDK] only inside the fade-in: eased from 0 to the initial alpha.
                for (Particle& p : in.p)
                    if (p.life >= 0.f && p.age < p.fade_in) p.alpha = p.alpha0 * spline_remap_clamped(p.age, 0.f, p.fade_in, 0.f, 1.f);
                break;
            case vpcf::OP_COLOR_FADE:
                for (Particle& p : in.p) {
                    const float f = p.life > 0.f ? p.age / p.life : 1.f;
                    float t = q[5] > q[4] ? clampf((f - q[4]) / (q[5] - q[4]), 0.f, 1.f) : (f >= q[5] ? 1.f : 0.f);
                    if (v_.v6()) {
                        if (q[6] != 0.f) t = spline(t);  // v0.66.2 "ease_in_and_out", on unless the file says no
                        if (static_cast<int>(q[7]) != 6) break;
                    }
                    for (int k = 0; k < 3; ++k) p.color[k] = lerpf(t, p.color0[k], q[k] * (1.f / 255.f));
                }
                break;
            case vpcf::OP_RADIUS_SCALE:
                for (Particle& p : in.p) {
                    const float f = p.life > 0.f ? p.age / p.life : 1.f;
                    if (f < q[0]) continue;
                    const float t = q[1] > q[0] ? clampf((f - q[0]) / (q[1] - q[0]), 0.f, 1.f) : 1.f;
                    p.radius = p.radius0 * lerpf(q[5] != 0.f ? spline(t) : bias(t, q[4]), q[2], q[3]);
                }
                break;
            case vpcf::OP_CULL_RANDOM:
                // [SDK] the given share of particles ends during the window (each particle keeps
                // one random draw, so the share stays as set).
                for (Particle& p : in.p) {
                    const float f = p.life > 0.f ? p.age / p.life : 1.f;
                    if (f >= q[0] && f <= q[1] && p.cull < q[2]) p.life = -1.f;
                }
                break;
            case vpcf::OP_LOCK_CP: break;  // above, before the emitters
            case vpcf::OP_ROTATE:  // v1.1.0 [SDK] "Rotation Basic": each at its own speed
                for (Particle& p : in.p) p.rot += p.spin * h;
                break;
            case vpcf::OP_SPIN:
                // [SDK] roll at the rate (deg/s), easing to the minimum rate by the stop time.
                for (Particle& p : in.p) {
                    float rate = q[0];
                    if (q[1] > 0.f) rate = lerpf(clampf(p.age / q[1], 0.f, 1.f), q[0], q[2]);
                    p.rot += rate * kDeg * h;
                }
                break;
            case vpcf::OP_OSCILLATE: {
                // [SDK] between the particle's random start and end times (lifetime fractions with
                // "start/end proportional"): the field changes by rate x cos((t x frequency x
                // multiplier + phase) x pi) per second, t the lifetime fraction ("proportional") or age.
                const int field = static_cast<int>(q[0]);
                for (Particle& p : in.p) {
                    const bool cached = p.osc_op == static_cast<int32_t>(i);
                    const float st = cached ? p.osc_st : lerpf(prand(p, i, 0), q[6], q[7]);
                    const float en = cached ? p.osc_en : lerpf(prand(p, i, 1), q[8], q[9]);
                    const float tt = q[10] != 0.f ? life_frac(p) : p.age;
                    if (tt < st || tt > en) continue;
                    const float ph = q[5] != 0.f ? life_frac(p) : p.age;
                    const float d = p.osc_rate * cosf((ph * p.osc_freq * q[11] + q[12]) * kPi) * h * str;
                    if (field == 4) p.rot += d;
                    else if (field == 7) p.alpha = clampf(p.alpha + d, 0.f, 1.f);
                    else if (field == 3) p.radius += d;
                    else if (field == 10) p.trail += d;
                }
                break;
            }
            case vpcf::OP_PATH:
                // v1.0.1 [Bin] 0x103af950: no farther from its place on the path than "maximum
                // distance", and a little nearer each step ("cohesion strength"); where it was before
                // is held the same way. At 0, or at a cohesion of 1, it is on the path.
                for (Particle& p : in.p) {
                    float at[3];
                    path_point(in, q, p.id, at);
                    if (!(q[3] > 0.f) || q[4] >= 1.f) {
                        memcpy(p.pos, at, sizeof at);
                        continue;
                    }
                    for (float* x : {p.pos, p.was}) {
                        const float d[3] = {x[0] - at[0], x[1] - at[1], x[2] - at[2]};
                        const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                        const float f = (1.f - q[4]) * (len > q[3] ? q[3] / len : 1.f);
                        for (int k = 0; k < 3; ++k) x[k] = at[k] + d[k] * f;
                    }
                }
                follows = follows || (q[3] > 0.f && q[4] < 1.f);
                break;
            case vpcf::OP_DAMPEN: {
                // v1.0.1 [Bin] 0x103aab60: within the range of the control point only a share of the
                // step is made: (distance / range) ^ "dampen scale".
                const ControlPoint& c = cpn(in, q[0]);
                for (Particle& p : in.p) {
                    if (!(q[1] > 0.f)) break;
                    const float d[3] = {p.pos[0] - c.pos[0], p.pos[1] - c.pos[1], p.pos[2] - c.pos[2]};
                    const float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    if (dist > q[1]) continue;
                    const float f = powf(dist / q[1], q[2]);
                    for (int k = 0; k < 3; ++k) p.pos[k] += (p.was[k] + (p.pos[k] - p.was[k]) * f - p.pos[k]) * str;
                }
                follows = follows || q[1] > 0.f;
                break;
            }
            case vpcf::OP_NOISE_SCALAR:
                // [SDK] the noise at the particle's place (x the coordinate scale), into the range.
                for (Particle& p : in.p) {
                    const float at[3] = {p.pos[0] * q[3], p.pos[1] * q[3], p.pos[2] * q[3]};
                    set_field(p, static_cast<int>(q[2]), q[0] + (q[1] - q[0]) * (0.5f + 0.5f * noise3(at)));
                }
                break;
            case vpcf::OP_REMAP_DISTANCE:
                for (Particle& p : in.p) {
                    const ControlPoint& c = cpn(in, q[5]);
                    const float d[3] = {p.pos[0] - c.pos[0], p.pos[1] - c.pos[1], p.pos[2] - c.pos[2]};
                    const float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    if (q[7] != 0.f && (dist < q[0] || dist > q[1])) continue;
                    float val = remap_clamped(dist, q[0], q[1], q[3], q[4]);
                    if (q[6] != 0.f) val *= static_cast<int>(q[2]) == 7 ? p.alpha0 : static_cast<int>(q[2]) == 3 ? p.radius0 : 1.f;
                    set_field(p, static_cast<int>(q[2]), val);
                }
                break;
            case vpcf::OP_REMAP_CP_DISTANCE: {
                const ControlPoint &a = cpn(in, q[5]), &b = cpn(in, q[6]);
                const float d[3] = {a.pos[0] - b.pos[0], a.pos[1] - b.pos[1], a.pos[2] - b.pos[2]};
                const float val = remap_clamped(sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), q[0], q[1], q[3], q[4]);
                for (Particle& p : in.p)
                    set_field(p, static_cast<int>(q[2]), q[7] != 0.f ? val * (static_cast<int>(q[2]) == 7 ? p.alpha0 : 1.f) : val);
                break;
            }
            case vpcf::OP_OSCILLATE_VECTOR: {
                // [SDK] as Oscillate Scalar, per component: position (0) or colour (6).
                const int field = static_cast<int>(q[0]);
                for (Particle& p : in.p) {
                    const float st = lerpf(prand(p, i, 0), q[14], q[15]), en = lerpf(prand(p, i, 1), q[16], q[17]);
                    const float tt = q[18] != 0.f ? life_frac(p) : p.age;
                    if (tt < st || tt > en) continue;
                    const float ph = q[13] != 0.f ? life_frac(p) : p.age;
                    for (int k = 0; k < 3; ++k) {
                        const float rate = lerpf(prand(p, i, 2 + k), q[1 + k], q[4 + k]);
                        const float freq = lerpf(prand(p, i, 5 + k), q[7 + k], q[10 + k]);
                        const float d = rate * cosf((ph * freq * q[19] + q[20]) * kPi) * h * str;
                        if (field == 0) p.pos[k] += d;
                        else if (field == 6) p.color[k] = clampf(p.color[k] + d, 0.f, 1.f);
                    }
                }
                break;
            }
            default: break;
        }
    }
    if (follows && h > 0.f)
        for (Particle& p : in.p)
            for (int k = 0; k < 3; ++k) p.vel[k] = (p.pos[k] - p.was[k]) / h;
    if (last && in.next_id != in.fresh) hold(in, true);
    if (h > 0.f) in.before = h;
    // Remove the ended particles; the bounds of the rest.
    for (size_t i = 0; i < in.p.size();) {
        if (in.p[i].life < 0.f) {
            in.p[i] = in.p.back();
            in.p.pop_back();
        } else {
            ++i;
        }
    }
    if (!in.p.empty()) {
        float r = 0;
        for (int k = 0; k < 3; ++k) in.bmin[k] = in.bmax[k] = in.p[0].pos[k];
        for (const Particle& p : in.p) {
            for (int k = 0; k < 3; ++k) {
                in.bmin[k] = fminf(in.bmin[k], p.pos[k]);
                in.bmax[k] = fmaxf(in.bmax[k], p.pos[k]);
            }
            r = fmaxf(r, p.radius);
        }
        for (int k = 0; k < 3; ++k) {
            in.bmin[k] -= r;
            in.bmax[k] += r;
        }
    }
}

// v0.66.2 Movement Basic ([Bin] 0x103bca20): the drag, gravity and every force of the system, then what
// holds the particles back, over and over until nothing moves (at most "max constraint passes").
void System::move(Instance& in, const vpcf::Op& o, float h, int worker) {
    std::vector<float>& accel = accel_[worker];
    const vpcf::System& s = v_.systems[in.def];
    const float* q = o.p;
    // [SDK] drag: the velocity keeps (1 - drag) per 1/30 s; then gravity.
    const float keep = powf(clampf(1.f - q[3], 0.f, 1.f), h * 30.f);
    bool forces = false, holds = false;
    for (uint32_t i = 0; i < s.op_count; ++i) {
        const vpcf::Op& f = v_.ops[s.op_first + i];
        holds = holds || f.kind == vpcf::KIND_CONSTRAINT;
        if (f.kind != vpcf::KIND_FORCE) continue;
        const float str = strength(f, in);
        if (str <= 0.f) continue;
        if (!forces) accel.assign(in.p.size() * 3, 0.f);
        forces = true;
        float* a = accel.data();
        if (f.type == vpcf::FORCE_RANDOM) {  // [Bin] 0x1037a9c0: anew each step
            for (size_t n = 0; n < in.p.size(); ++n, a += 3)
                for (int k = 0; k < 3; ++k) a[k] += rnd(in, f.p[k], f.p[3 + k]) * str;
        } else if (f.type == vpcf::FORCE_TWIST) {  // v1.1.0 [SDK] C_OP_TwistAroundAxis: round the axis through the first point
            const ControlPoint& c = in.cp[0];
            float ax[3] = {f.p[1], f.p[2], f.p[3]};
            if (f.p[4] != 0.f) local_to_world(c, &f.p[1], ax);
            for (size_t n = 0; n < in.p.size(); ++n, a += 3) {
                const float* p = in.p[n].pos;
                float d[3] = {p[0] - c.pos[0], p[1] - c.pos[1], p[2] - c.pos[2]};
                const float along = d[0] * ax[0] + d[1] * ax[1] + d[2] * ax[2];
                for (int k = 0; k < 3; ++k) d[k] -= ax[k] * along;
                const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (l < 1e-6f) continue;
                const float g = f.p[0] * str / l;
                a[0] += (d[1] * ax[2] - d[2] * ax[1]) * g;
                a[1] += (d[2] * ax[0] - d[0] * ax[2]) * g;
                a[2] += (d[0] * ax[1] - d[1] * ax[0]) * g;
            }
        } else if (f.type == vpcf::FORCE_PULL) {  // [Bin] 0x1037c150: amount / distance^falloff
            const ControlPoint& c = cpn(in, f.p[2]);
            for (size_t n = 0; n < in.p.size(); ++n, a += 3) {
                const float* p = in.p[n].pos;
                const float d[3] = {c.pos[0] - p[0], c.pos[1] - p[1], c.pos[2] - p[2]};
                const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (len <= 0.f) continue;
                const float g = f.p[0] * str * powf(len, -f.p[1]) / len;
                for (int k = 0; k < 3; ++k) a[k] += d[k] * g;
            }
        }
    }
    const float* a = forces ? accel.data() : nullptr;
    for (Particle& p : in.p) {
        for (int k = 0; k < 3; ++k) {
            p.vel[k] = p.vel[k] * keep + (a ? q[k] + a[k] : q[k]) * h;
            p.pos[k] += p.vel[k] * h;
        }
        if (a) a += 3;
    }
    if (!holds) return;
    bool moved = true;
    std::vector<uint8_t>& hit = hit_[worker];
    hit.assign(in.p.size(), 1);  // v1.1.0 who has to be looked at again: nothing has changed for the others
    for (int pass = 0; moved && pass < static_cast<int>(q[4]); ++pass) {
        moved = false;
        for (uint32_t i = 0; i < s.op_count; ++i) {
            const vpcf::Op& c = v_.ops[s.op_first + i];
            if (c.kind == vpcf::KIND_CONSTRAINT && c.type == vpcf::CONSTRAINT_TRACE && trace_ && strength(c, in) > 0.f) {
                // v1.0.1 [Bin] 0x1037a010: the way of each this step, its radius ahead; it stays where that
                // meets something. v1.1.0 and goes on from there: what went along it x the slide, and one unit
                // a step off it, as light off a mirror, x the bounce. ("collision mode" says how often the game
                // asks the map anew; here each asks for its own way, every time.)
                for (size_t n = 0; n < in.p.size(); ++n) {
                    Particle& p = in.p[n];
                    if (!hit[n]) continue;
                    hit[n] = 0;
                    const float d[3] = {p.vel[0] * h, p.vel[1] * h, p.vel[2] * h};
                    const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    if (len < 1e-4f) continue;
                    const float ahead = p.radius * c.p[0], all = len + ahead;
                    const float from[3] = {p.pos[0] - d[0], p.pos[1] - d[1], p.pos[2] - d[2]};
                    const float to[3] = {p.pos[0] + d[0] / len * ahead, p.pos[1] + d[1] / len * ahead, p.pos[2] + d[2] / len * ahead};
                    float face[3] = {0, 0, 0};
                    const float f = trace_(trace_ctx_, from, to, false, face);
                    if (f >= 1.f) continue;
                    if (c.p[3] != 0.f) {
                        p.life = -1.f;
                        continue;
                    }
                    if (c.p[1] != 0.f || c.p[2] != 0.f) {
                        const float into = d[0] * face[0] + d[1] * face[1] + d[2] * face[2];
                        for (int k = 0; k < 3; ++k) {
                            const float on = c.p[1] * (d[k] - 2.f * into * face[k]) / len + c.p[2] * (d[k] - into * face[k]);
                            p.pos[k] = from[k] + d[k] * f + on * (1.f - f);
                            p.vel[k] = on / h;
                        }
                        hit[n] = 1;
                        moved = true;
                        continue;
                    }
                    const float go = fmaxf(0.f, f * all - ahead) / len;
                    for (int k = 0; k < 3; ++k) {
                        p.pos[k] = from[k] + d[k] * go;
                        p.vel[k] = 0.f;
                    }
                }
                continue;
            }
            if (c.kind == vpcf::KIND_CONSTRAINT && c.type == vpcf::CONSTRAINT_DISTANCE && strength(c, in) > 0.f) {
                // v1.1.0 [Bin] 0x103734b0: no nearer and no farther than this from a point of the control point's, or of the world's.
                float mid[3];
                memcpy(mid, c.p + 3, sizeof mid);
                if (c.p[6] == 0.f) {
                    const ControlPoint& at = cpn(in, c.p[2]);
                    local_to_world(at, c.p + 3, mid);
                    for (int k = 0; k < 3; ++k) mid[k] += at.pos[k];
                }
                for (size_t which = 0; which < in.p.size(); ++which) {
                    Particle& p = in.p[which];
                    const float d[3] = {p.pos[0] - mid[0], p.pos[1] - mid[1], p.pos[2] - mid[2]};
                    const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    const float want = l < c.p[0] ? c.p[0] : l > c.p[1] ? c.p[1] : l;
                    if (l <= 0.f || fabsf(want - l) < 1e-3f) continue;
                    moved = true;
                    hit[which] = 1;
                    for (int k = 0; k < 3; ++k) {
                        const float by = d[k] * (want / l - 1.f);
                        p.pos[k] += by;
                        if (h > 0.f) p.vel[k] += by / h;
                    }
                }
                continue;
            }
            if (c.kind != vpcf::KIND_CONSTRAINT || c.type != vpcf::CONSTRAINT_PLANE || strength(c, in) <= 0.f) continue;
            // [Bin] 0x103764c0: a particle stays its radius before the plane.
            const ControlPoint& at = cpn(in, c.p[6]);
            float n[3], pt[3];
            memcpy(n, c.p + 3, sizeof n);
            if (c.p[8] == 0.f) local_to_world(at, c.p + 3, n);
            memcpy(pt, c.p, sizeof pt);
            if (c.p[7] == 0.f) {
                local_to_world(at, c.p, pt);
                for (int k = 0; k < 3; ++k) pt[k] += at.pos[k];
            }
            const float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len <= 0.f) continue;
            for (float& x : n) x /= len;
            for (size_t which = 0; which < in.p.size(); ++which) {
                Particle& p = in.p[which];
                const float d = (p.pos[0] - pt[0]) * n[0] + (p.pos[1] - pt[1]) * n[1] + (p.pos[2] - pt[2]) * n[2] - p.radius;
                if (d >= -1e-4f) continue;
                moved = true;
                hit[which] = 1;
                for (int k = 0; k < 3; ++k) {
                    p.pos[k] -= n[k] * d;
                    if (h > 0.f) p.vel[k] -= n[k] * d / h;  // it came from where it was to here
                }
            }
        }
    }
}

// v1.1.0 [SDK] C_OP_SetChildControlPoints: its particles are the control points of its children, and theirs. And what
// place_points() has placed, and the push of an INIT_REPULSE.
void System::child_points(const Instance& in) {
    const vpcf::System& s = v_.systems[in.def];
    std::vector<uint32_t> of;
    auto give = [&](int n, const float pos[3]) {
        if (n < 0 || n >= vpcf::kMaxControlPoints) return;
        of.assign(1, in.uid);
        for (size_t at = 0; at < of.size() && at < 16; ++at)
            for (Instance& c : inst_) {
                if (c.def < 0 || c.parent != of[at]) continue;
                of.push_back(c.uid);
                if (n >= c.cp_count) {
                    const ControlPoint zero = c.cp[0];
                    c.cp_count = n + 1;
                    c.cp.resize(static_cast<size_t>(c.cp_count), zero);
                    c.cp_prev.resize(static_cast<size_t>(c.cp_count), zero);
                }
                ControlPoint& cp = c.cp[static_cast<size_t>(n)];
                memcpy(cp.pos, pos, sizeof cp.pos);
                if (c.time <= 0.f) c.cp_prev[static_cast<size_t>(n)] = cp;
            }
    };
    for (uint32_t i = 0; i < s.op_count; ++i) {
        const vpcf::Op& o = v_.ops[s.op_first + i];
        if (o.kind != vpcf::KIND_OP || o.type != vpcf::OP_CHILD_CPS || strength(o, in) <= 0.f) continue;
        const int first = static_cast<int>(clampf(o.p[1], 0.f, vpcf::kMaxControlPoints - 1.f));
        for (size_t k = 0; k < in.p.size() && static_cast<float>(k + 1) <= o.p[0]; ++k) give(first + static_cast<int>(k), in.p[k].pos);
    }
    for (int n = 0; n < 32 && in.gives >> n; ++n)
        if (in.gives >> n & 1u) give(n, in.cp[static_cast<size_t>(n)].pos);
    if (in.cast >= 0) {
        give(in.cast, in.push);
        give(in.cast + 1, in.push + 3);
    }
}

bool System::reads_parent(const Instance& in) const {
    if (in.led) return true;
    if (!in.parent) return false;
    const vpcf::System& s = v_.systems[in.def];
    for (uint32_t i = 0; i < s.op_count; ++i) {
        const vpcf::Op& o = v_.ops[s.op_first + i];
        if ((o.kind == vpcf::KIND_INIT && o.type == vpcf::INIT_PARENT) || (o.kind == vpcf::KIND_EMITTER && v_.v6() && o.p[4] != 0.f)) return true;
    }
    return false;
}

void System::update(float dt) {
    if (dt <= 0.f) return;
    dt_ = dt;
    work_.clear();
    late_.clear();
    for (size_t i = 0; i < inst_.size(); ++i) {
        if (inst_[i].dormant) continue;
        if (reads_parent(inst_[i])) {
            late_.push_back(static_cast<uint32_t>(i));
            continue;
        }
        work_.push_back(static_cast<uint32_t>(i));
    }
    advance_all(dt);
    if (!late_.empty()) waves(dt);
    // Remove finished systems.
    sweep([](const System& sy, const Instance& in, int) {
        return !in.dormant && in.delay <= 0.f && in.p.empty() && emitters_done(sy.view(), in);
    }, 0);
}

// v1.1.0 Those that need what their parents have done now: the children first, then the children's children.
void System::waves(float dt) {
    for (const uint32_t i : work_)
        if (leads_[static_cast<size_t>(inst_[i].def)]) child_points(inst_[i]);
    wave_.assign(late_.size(), 0);
    int last = 0;
    for (size_t k = 0; k < late_.size(); ++k) {
        int deep = 0;
        for (const Instance* p = parent_of(inst_[late_[k]]); p && deep < 15 && reads_parent(*p); p = parent_of(*p)) ++deep;
        wave_[k] = static_cast<uint8_t>(deep);
        if (deep > last) last = deep;
    }
    for (int w = 0; w <= last; ++w) {
        work_.clear();
        for (size_t k = 0; k < late_.size(); ++k)
            if (wave_[k] == w) work_.push_back(late_[k]);
        advance_all(dt);
        for (const uint32_t i : work_)
            if (leads_[static_cast<size_t>(inst_[i].def)]) child_points(inst_[i]);
    }
}

// The systems of work_, side by side when there is enough to do.
void System::advance_all(float dt) {
    size_t particles = 0;
    for (const uint32_t i : work_) particles += inst_[i].p.size();
    constexpr size_t kWorthSharing = 128;  // [Ours] fewer particles are stepped before a worker has woken
    if (run_ && work_.size() > 1 && particles >= kWorthSharing)
        run_(run_ctx_, static_cast<int>(work_.size()), [](void* arg, int item, int worker) {
            System& s = *static_cast<System*>(arg);
            s.advance(s.inst_[s.work_[static_cast<size_t>(item)]], s.dt_, worker);
        }, this);
    else
        for (const uint32_t i : work_) advance(inst_[i], dt, 0);
}

void System::advance(Instance& in, float dt, int worker) {
    const vpcf::System& s = v_.systems[in.def];
    {
        // [SDK] level of detail ([Data] each system's values): seen = bounds in the view and
        // within "maximum draw distance" (to the nearest point of the bounds [Ours]); unseen for
        // "time to sleep when not drawn", the system is not simulated.
        if (have_view_ && !in.view_model) {
            float mn[3], mx[3];
            if (in.p.empty()) {
                memcpy(mn, in.cp[0].pos, sizeof mn);
                memcpy(mx, in.cp[0].pos, sizeof mx);
                for (const ControlPoint& c : in.cp)  // v0.66.2 a spreading fire's all over it
                    for (int k = 0; k < 3; ++k) mn[k] = fminf(mn[k], c.pos[k]), mx[k] = fmaxf(mx[k], c.pos[k]);
            } else {
                memcpy(mn, in.bmin, sizeof mn);
                memcpy(mx, in.bmax, sizeof mx);
            }
            bool vis = true;
            for (int k = 0; k < 6 && vis; ++k) {
                const float* pl = planes_[k];
                const float x = pl[0] >= 0 ? mx[0] : mn[0], y = pl[1] >= 0 ? mx[1] : mn[1], z = pl[2] >= 0 ? mx[2] : mn[2];
                if (pl[0] * x + pl[1] * y + pl[2] * z + pl[3] < 0) vis = false;
            }
            if (vis) {
                float d2 = 0;
                for (int k = 0; k < 3; ++k) {
                    const float e = eye_[k] < mn[k] ? mn[k] - eye_[k] : eye_[k] > mx[k] ? eye_[k] - mx[k] : 0.f;
                    d2 += e * e;
                }
                vis = d2 <= s.draw_dist * s.draw_dist;
            }
            in.visible = vis;
            in.unseen = vis ? 0.f : in.unseen + dt;
            if (!vis && in.unseen > s.sleep_time && in.delay <= 0.f) {
                in.cp_prev = in.cp;  // v0.66.2 it wakes where its points are then
                return;
            }
        }
        float t = dt;
        if (in.delay > 0.f) {
            in.delay -= t;
            if (in.delay > 0.f) {
                in.cp_prev = in.cp;
                return;
            }
            t = -in.delay;
            in.delay = 0.f;
        }
        // "minimum rendered frames": until drawn that often, a frame advances the system by at
        // most one simulation step, so a flash shorter than a frame is still seen [SDK intent; the
        // exact clamp is Ours].
        if (s.max_dt > 0.f && in.drawn < static_cast<int>(s.min_frames) && t > s.max_dt) t = s.max_dt;
        // [SDK] "minimum simulation time step": time is held back until a step that long.
        // [Ours] v1.1.0 but not for the first step of a system that places another's control points, nor of that one: it
        // begins as soon as it has them (the blood on the picture; the DLL's own order there is not known).
        const bool led = in.led || leads_[static_cast<size_t>(in.def)];
        if (in.led && in.cp_count <= 1) {
            if (!parent_of(in)) in.stopped = true;
            return;
        }
        if (s.min_step > 0.f && (in.begun || !led)) {
            in.step_acc += t;
            if (in.step_acc < s.min_step) return;
            t = in.step_acc;
            in.step_acc = 0.f;
        }
        int n = 1;
        if (s.max_dt > 0.f) {
            n = static_cast<int>(ceilf(t / s.max_dt - 1e-4f));
            if (n < 1) n = 1;
            if (n > kMaxSteps) n = kMaxSteps;
        }
        const float h = t / static_cast<float>(n);
        in.from = in.time;
        in.span = t;
        if (!in.begun) {  // v0.66.2 [Bin] 0x1036d61c: "initial_particles", before anything else
            in.begun = true;
            in.h = 0.f;
            spawn(in, static_cast<int>(vpcf::initial_particles(s)), in.time, in.time);
        }
        in.fresh = in.next_id;
        for (int k = 0; k < n; ++k) step(in, h, k == 0, k == n - 1, worker);
        in.cp_prev = in.cp;
    }
}

const vpcf::Op* draw_op(const vpcf::View& v, const vpcf::System& s, const vpcf::Op* after) {
    for (uint32_t i = after ? static_cast<uint32_t>(after - (v.ops + s.op_first)) + 1 : 0; i < s.op_count; ++i) {
        const vpcf::Op& o = v.ops[s.op_first + i];
        if (o.kind == vpcf::KIND_RENDER && (o.type == vpcf::RENDER_SPRITES || o.type == vpcf::RENDER_TRAIL || o.type == vpcf::RENDER_ROPE)) return &o;
    }
    return nullptr;
}

namespace {
// [Bin] the visibility inputs' remap: (x - a) / (b - a) clamped to 0..1; equal ends step at b
// (not reached: each input is used only when its ends differ).
float vis_remap(float x, float a, float b) {
    if (a == b) return x >= b ? 1.f : 0.f;
    const float t = (x - a) / (b - a);
    return t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
}
}  // namespace

// v1.0.1 only sprites and trails have these inputs: read from a rope's op they are zeros, which hid every
// rope (laser sights, the Spitter's trail, the Smoker's tongue).
bool vis_enabled(const vpcf::View& v, const vpcf::Op& r) {
    return r.type != vpcf::RENDER_ROPE && v.has_visibility() && r.p[vpcf::kVisFirst + vpcf::VIS_CP] >= 0.f;
}

bool vis_uses_pixels(const vpcf::Op& r) {
    const float* v = r.p + vpcf::kVisFirst;
    return v[vpcf::VIS_INPUT_MIN] != v[vpcf::VIS_INPUT_MAX];
}

const float* vis_point(const vpcf::Op& r, const Instance& in) {
    int cp = static_cast<int>(r.p[vpcf::kVisFirst + vpcf::VIS_CP]);
    if (cp > in.cp_count - 1) cp = in.cp_count - 1;  // [Bin] the highest control point at most
    if (cp < 0) cp = 0;
    return in.cp[cp].pos;
}

VisScales vis_scales(const vpcf::Op& r, const Instance& in, const float eye[3], float pixels) {
    using namespace vpcf;
    const float* v = r.p + kVisFirst;
    const float* pt = vis_point(r, in);
    float vis = 1.f;
    // [Bin] the pixel input remaps the proxy radius (the binary's operand, not the pixel count)
    // and scales by the pixel visibility: with the default input 0..1 and radius 1, the
    // visibility itself.
    if (v[VIS_INPUT_MIN] != v[VIS_INPUT_MAX]) vis = vis_remap(v[VIS_PROXY_RADIUS], v[VIS_INPUT_MIN], v[VIS_INPUT_MAX]) * pixels;
    // [Bin] the dot input: the direction from the camera to the control point (its own, at the
    // system's time) against the control point's forward axis.
    if (v[VIS_DOT_MIN] != v[VIS_DOT_MAX]) {
        static const ControlPoint none;
        const size_t cp = static_cast<size_t>(v[VIS_CP]);
        const ControlPoint& c = cp < in.cp.size() ? in.cp[cp] : none;
        float d[3] = {c.pos[0] - eye[0], c.pos[1] - eye[1], c.pos[2] - eye[2]};
        // [SDK] VectorNormalize: divided by the length plus FLT_EPSILON.
        const float inv = 1.f / (sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) + 1.192092896e-07f);
        const float dot = (d[0] * c.axis[0][0] + d[1] * c.axis[0][1] + d[2] * c.axis[0][2]) * inv;
        vis *= vis_remap(dot, v[VIS_DOT_MIN], v[VIS_DOT_MAX]);
    }
    // [Bin] the distance input: from the camera to the point.
    if (v[VIS_DIST_MIN] != v[VIS_DIST_MAX]) {
        const float d[3] = {pt[0] - eye[0], pt[1] - eye[1], pt[2] - eye[2]};
        vis *= vis_remap(sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), v[VIS_DIST_MIN], v[VIS_DIST_MAX]);
    }
    VisScales out;
    out.alpha = v[VIS_ALPHA_MIN] + (v[VIS_ALPHA_MAX] - v[VIS_ALPHA_MIN]) * vis;
    out.radius = v[VIS_RADIUS_MIN] + (v[VIS_RADIUS_MAX] - v[VIS_RADIUS_MIN]) * vis;
    return out;
}

const vpcf::Op* screen_rotate_op(const vpcf::View& v, const vpcf::System& s) {
    for (uint32_t i = 0; i < s.op_count; ++i) {
        const vpcf::Op& o = v.ops[s.op_first + i];
        if (o.kind == vpcf::KIND_RENDER && o.type == vpcf::RENDER_SCREEN_VEL_ROTATE) return &o;
    }
    return nullptr;
}

// Of sequence `seq`, run at `rate`. Both sequences go by the same law ([Bin] 0x103c5060).
static const vpcf::View* g_uniform_of = nullptr;
static std::vector<int8_t> g_uniform;  // a sequence's frames last as long as each other

void know_sheets(const vpcf::View& v) {
    if (g_uniform_of == &v && g_uniform.size() == v.header->sequences.count) return;
    g_uniform.assign(v.header->sequences.count, 1);
    for (uint32_t q = 0; q < v.header->sequences.count; ++q) {
        const vpcf::Sequence& s = v.sequences[q];
        for (uint32_t k = 1; k < s.frame_count; ++k)
            if (v.frames[s.frame_first + k].duration != v.frames[s.frame_first].duration) g_uniform[q] = 0;
    }
    g_uniform_of = &v;
}

static float sheet_uv(const vpcf::View& v, const vpcf::Material& m, const vpcf::Op* r, const Particle& p, int seq, float rate, float uv[4], float uv2[4], int which[2] = nullptr) {
    if (which) which[0] = which[1] = -1;
    uv[0] = uv[1] = 0.f;
    uv[2] = uv[3] = 1.f;
    memcpy(uv2, uv, 4 * sizeof(float));
    if (m.seq_count == 0) return 0.f;
    uint32_t sq = static_cast<uint32_t>(seq < 0 ? 0 : seq);
    if (sq >= m.seq_count) sq = m.seq_count - 1;
    const vpcf::Sequence& s = v.sequences[m.seq_first + sq];
    const vpcf::Frame* fr = v.frames + s.frame_first;
    float cycle = 0.f;  // passes through the sequence
    if (r) {
        // v0.66.2 [Bin] 0x103c9100, 0x103bf8b0: "animation rate" is passes through the sequence a
        // second (0.66.1 and before: a lifetime); "as FPS", units of its frames' durations a second.
        // "animation_fit_lifetime" is only looked at for materials that are not SpriteCards.
        cycle = p.age * rate;
        if (r->type == vpcf::RENDER_SPRITES && r->p[1] != 0.f) cycle /= s.total > 0.f ? s.total : static_cast<float>(s.frame_count);
    }
    if (s.clamp) cycle = clampf(cycle, 0.f, 0.99999f);
    else cycle -= floorf(cycle);
    float tt = cycle * s.total;
    uint32_t f = 0;
    float blend = 0.f;
    // Sequences whose frames all last as long (most sheets): the frame by division, the same
    // answer the walk below gives. Checked once per sequence. [Ours]
    // v1.1.0 All of them at once, by the first who asks (know_sheets): afterwards only read, by several threads.
    know_sheets(v);
    if (s.total > 0.f && g_uniform[m.seq_first + sq] == 1 && fr[0].duration > 0.f) {
        const float x = tt / fr[0].duration;
        f = static_cast<uint32_t>(x);
        if (f >= s.frame_count) f = s.frame_count - 1;
        blend = clampf(tt - static_cast<float>(f) * fr[0].duration, 0.f, fr[0].duration) / fr[0].duration;
    } else if (s.total > 0.f) {
        while (f + 1 < s.frame_count && tt >= fr[f].duration) {
            tt -= fr[f].duration;
            ++f;
        }
        blend = fr[f].duration > 0.f ? clampf(tt / fr[f].duration, 0.f, 1.f) : 0.f;
    } else {
        const float x = cycle * static_cast<float>(s.frame_count);
        f = static_cast<uint32_t>(x);
        if (f >= s.frame_count) f = s.frame_count - 1;
        blend = clampf(x - static_cast<float>(f), 0.f, 1.f);
    }
    uint32_t g = f + 1;
    if (g >= s.frame_count) {
        g = s.clamp ? f : 0;
    }
    memcpy(uv, fr[f].uv, sizeof fr[f].uv);
    memcpy(uv2, fr[g].uv, sizeof fr[g].uv);
    if (which) which[0] = static_cast<int>(s.frame_first + f), which[1] = static_cast<int>(s.frame_first + g);
    return m.blendframes && g != f ? blend : 0.f;
}

float frame_uv(const vpcf::View& v, const vpcf::Material& m, const vpcf::Op* r, const Particle& p, float uv[4], float uv2[4], int which[2]) {
    return sheet_uv(v, m, r, p, p.seq, r ? r->p[0] : 0.f, uv, uv2, which);
}

float frame_uv_second(const vpcf::View& v, const vpcf::Material& m, float zoom, const vpcf::Op* r, const Particle& p, float uv[4], float uv2[4]) {
    const float blend = sheet_uv(v, m, r, p, p.seq2, r && r->type == vpcf::RENDER_SPRITES && v.v7() ? r->p[vpcf::kRate2] : 0.f, uv, uv2);
    if (!(zoom > 1.f)) return blend;
    // [Bin] spritecard_vs20 static 259: each picture is seen from its middle outwards, less of it the
    // longer it is shown: this frame from half way down to 1 / zoom, the next from all of it to half way.
    const float s1 = 1.f / zoom, s0 = 0.5f * (1.f + s1), a = s0 + (s1 - s0) * blend, b = 1.f + (s0 - 1.f) * blend;
    auto shrink = [](float q[4], float k) {
        for (int i = 0; i < 2; ++i) {
            const float mid = 0.5f * (q[i] + q[i + 2]), half = 0.5f * (q[i + 2] - q[i]) * k;
            q[i] = mid - half;
            q[i + 2] = mid + half;
        }
    };
    shrink(uv, a);
    shrink(uv2, b);
    return blend;
}

}  // namespace particles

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
inline const ControlPoint& cpn(const Instance& in, float q) {
    int i = static_cast<int>(q);
    if (i < 0) i = 0;
    if (i >= in.cp_count) i = in.cp_count - 1;  // [Ours] an unsupplied point: the highest one given
    return in.cp[i];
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
        case 16: p.alpha2 = v; break;
        default: break;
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
    return vpcf::parse(data, size, &v_, err);
}

float System::rnd() {
    // xorshift32
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return static_cast<float>(rng_ >> 8) * (1.f / 16777216.f);
}

void System::add(int sys, int effect, float delay, const ControlPoint* cps, int count, bool view_model) {
    const vpcf::System& s = v_.systems[sys];
    Instance in;
    in.def = sys;
    in.effect = effect;
    in.delay = delay;
    in.view_model = view_model;
    in.cp_count = count;
    for (int i = 0; i < count; ++i) in.cp[i] = in.cp_prev[i] = cps[i];
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    in.seed = rng_;
    in.uid = next_uid_++;
    if (next_uid_ == 0) next_uid_ = 1;
    in.p.reserve(s.max_particles);
    inst_.push_back(static_cast<Instance&&>(in));
    // [SDK] children start with the parent, after their own delay.
    for (uint32_t c = 0; c < s.child_count; ++c) {
        const vpcf::Child& ch = v_.children[s.child_first + c];
        add(static_cast<int>(ch.system), effect, delay + ch.delay, cps, count, view_model);
    }
}

int System::start(const char* name, const ControlPoint* cps, int count) {
    const int sys = v_.find(name);
    if (sys < 0 || count < 1) return 0;
    if (count > vpcf::kMaxControlPoints) count = vpcf::kMaxControlPoints;
    const int id = next_effect_++;
    if (next_effect_ <= 0) next_effect_ = 1;
    add(sys, id, 0.f, cps, count, (v_.systems[sys].flags & vpcf::SYS_VIEW_MODEL) != 0);
    return id;
}

void System::move(int effect, int index, const ControlPoint& cp) {
    if (index < 0 || index >= vpcf::kMaxControlPoints) return;
    for (Instance& in : inst_)
        if (in.effect == effect) {
            in.cp[index] = cp;
            if (index >= in.cp_count) {
                for (int i = in.cp_count; i < index; ++i) in.cp[i] = in.cp_prev[i] = in.cp[0];
                in.cp_prev[index] = cp;
                in.cp_count = index + 1;
            }
        }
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

void System::kill(int effect) {
    for (size_t i = 0; i < inst_.size();) {
        if (inst_[i].effect == effect) {
            inst_[i] = static_cast<Instance&&>(inst_.back());
            inst_.pop_back();
        } else {
            ++i;
        }
    }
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
    const ControlPoint& cp = in.cp[0];
    p.id = in.next_id++;
    // [SDK] the defaults before any initializer: the system's radius and colour, lifetime 1.
    memcpy(p.pos, cp.pos, sizeof p.pos);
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
    p.cull = rnd();
    p.osc_rate = p.osc_freq = 0.f;
    p.osc_st = p.osc_en = 0.f;
    p.osc_op = -1;
    p.fade_in = 0.f;
    p.seq = 0;
    const vpcf::Material* mat = s.material != vpcf::kNone ? &v_.materials[s.material] : nullptr;
    for (uint32_t i = 0; i < s.op_count; ++i) {
        const vpcf::Op& o = v_.ops[s.op_first + i];
        const float* q = o.p;
        if (o.kind != vpcf::KIND_INIT || strength(o, in) <= 0.f) continue;
        switch (o.type) {
            case vpcf::INIT_SPHERE: {
                // [Bin] "randomly distribute to highest supplied Control Point": a random point
                // from the given one to the highest supplied, which grows from the given one over
                // the growth time.
                int ci = static_cast<int>(q[18]);
                if (q[19] != 0.f) {
                    const float g = q[20] != 0.f ? fminf(in.time, q[20]) / q[20] : 1.f;
                    const int hi = static_cast<int>(floorf(static_cast<float>(in.cp_count - 1) * g));
                    ci += static_cast<int>(static_cast<float>(hi - ci + 1) * rnd());
                }
                const ControlPoint& cp = cpn(in, static_cast<float>(ci));
                // [SDK] a random point in the unit sphere, its length kept; abs/bias per axis,
                // renormalised; distance = lerp(length, min, max). The direction also carries the
                // random speed; the local speed is added in the control point's frame.
                float r[3], len2;
                do {
                    for (int k = 0; k < 3; ++k) r[k] = rnd(-1.f, 1.f);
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
                const float speed = q[9] + (q[10] - q[9]) * powf(rnd(), q[11]);
                float ls[3], lw[3];
                for (int k = 0; k < 3; ++k) ls[k] = rnd(q[12 + k], q[15 + k]);
                local_to_world(cp, ls, lw);
                for (int k = 0; k < 3; ++k) {
                    p.pos[k] = cp.pos[k] + dir[k] * dist;
                    p.vel[k] = dir[k] * speed + lw[k];
                }
                break;
            }
            case vpcf::INIT_LIFETIME: p.life = q[0] + (q[1] - q[0]) * powf(rnd(), q[2]); break;
            case vpcf::INIT_COLOR: {
                const float t = rnd();
                for (int k = 0; k < 3; ++k) p.color[k] = lerpf(t, q[k], q[4 + k]) * (1.f / 255.f);
                break;
            }
            case vpcf::INIT_ALPHA: p.alpha = (q[0] + (q[1] - q[0]) * powf(rnd(), q[2])) * (1.f / 255.f); break;
            case vpcf::INIT_RADIUS: p.radius = q[0] + (q[1] - q[0]) * powf(rnd(), q[2]); break;
            case vpcf::INIT_ROTATION: p.rot = (q[0] + q[1] + (q[2] - q[1]) * powf(rnd(), q[3])) * kDeg; break;
            case vpcf::INIT_SEQUENCE: {
                const int lo = static_cast<int>(q[0]), hi = static_cast<int>(q[1]);
                p.seq = hi > lo ? lo + static_cast<int>(rnd() * static_cast<float>(hi - lo + 1)) : lo;
                if (p.seq > hi && hi >= lo) p.seq = hi;
                break;
            }
            case vpcf::INIT_SEQUENCE2: break;  // the second sequence ($dualsequence) is not drawn
            case vpcf::INIT_TRAIL_LENGTH: p.trail = q[0] + (q[1] - q[0]) * powf(rnd(), q[2]); break;
            case vpcf::INIT_VELOCITY_NOISE: {
                // [SDK] adds a velocity between the minimum and maximum (local: in the CP's frame);
                // uniform random in place of the noise field [Ours].
                float l[3], w[3];
                for (int k = 0; k < 3; ++k) l[k] = rnd(q[k], q[3 + k]);
                if (q[6] != 0.f) local_to_world(cp, l, w);
                else memcpy(w, l, sizeof w);
                for (int k = 0; k < 3; ++k) p.vel[k] += w[k];
                break;
            }
            case vpcf::INIT_PREAGE:
                // [SDK] the particle starts this fraction of its lifetime old.
                p.created -= rnd(q[0], q[1]) * p.life;
                break;
            case vpcf::INIT_OFFSET: {
                float l[3], w[3];
                for (int k = 0; k < 3; ++k) l[k] = rnd(q[k], q[3 + k]) * (q[7] != 0.f ? p.radius : 1.f);
                if (q[6] != 0.f) local_to_world(cp, l, w);
                else memcpy(w, l, sizeof w);
                for (int k = 0; k < 3; ++k) p.pos[k] += w[k];
                break;
            }
            case vpcf::INIT_WARP: {
                // [SDK] scales the offset from the control point per axis (in its frame); with a
                // transition time, min..max follow the system's age instead of a random value.
                const ControlPoint& cp = cpn(in, q[7]);
                float w[3];
                if (q[6] > 0.f) {
                    const float t = clampf(in.time / q[6], 0.f, 1.f);
                    for (int k = 0; k < 3; ++k) w[k] = lerpf(t, q[k], q[3 + k]);
                } else {
                    for (int k = 0; k < 3; ++k) w[k] = rnd(q[k], q[3 + k]);
                }
                float d[3] = {p.pos[0] - cp.pos[0], p.pos[1] - cp.pos[1], p.pos[2] - cp.pos[2]}, l[3];
                world_to_local(cp, d, l);
                for (int k = 0; k < 3; ++k) l[k] *= w[k];
                local_to_world(cp, l, d);
                for (int k = 0; k < 3; ++k) p.pos[k] = cp.pos[k] + d[k];
                break;
            }
            case vpcf::INIT_NOISE_SCALAR:
            case vpcf::INIT_REMAP_SCALAR: {
                float val;
                if (o.type == vpcf::INIT_NOISE_SCALAR) {
                    val = rnd(q[0], q[1]);  // uniform in place of the noise field [Ours]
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
            case vpcf::INIT_REMAP_DISTANCE: {
                // [SDK] the distance to the control point, remapped (clamped) into the field.
                const ControlPoint& c = cpn(in, q[5]);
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
                    for (int k = 0; k < 3; ++k) r[k] = rnd(-1.f, 1.f);
                    len2 = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
                } while (len2 > 1.f || len2 < 1e-12f);
                const float sp = rnd(q[1], q[2]) / sqrtf(len2);
                float l[3], w[3];
                for (int k = 0; k < 3; ++k) l[k] = rnd(q[3 + k], q[6 + k]);
                local_to_world(cpn(in, q[0]), l, w);
                for (int k = 0; k < 3; ++k) p.vel[k] += r[k] * sp + w[k];
                break;
            }
            case vpcf::INIT_BOX: {
                // [SDK] a random point in the box around the control point (world axes).
                const ControlPoint& c = cpn(in, q[6]);
                for (int k = 0; k < 3; ++k) p.pos[k] = c.pos[k] + rnd(q[k], q[3 + k]);
                break;
            }
            case vpcf::INIT_REMAP_VECTOR: {
                if (q[10] >= 0.f && q[11] >= 0.f && (p.created < q[10] || p.created >= q[11])) break;
                const float t = q[3] != q[2] ? clampf((p.created - q[2]) / (q[3] - q[2]), 0.f, 1.f) : 1.f;
                float l[3], w[3];
                for (int k = 0; k < 3; ++k) l[k] = lerpf(t, q[4 + k], q[7 + k]);
                if (static_cast<int>(q[1]) == 0) {
                    // Position: an offset from the control point, in its frame when local.
                    if (q[12] != 0.f) local_to_world(cpn(in, q[13]), l, w);
                    else memcpy(w, l, sizeof w);
                    for (int k = 0; k < 3; ++k) p.pos[k] += w[k];
                } else if (static_cast<int>(q[1]) == 6) {
                    memcpy(p.color, l, sizeof l);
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
                    p.life = static_cast<float>(v_.sequences[mat->seq_first + sq].frame_count) / q[0];
                }
                break;
            case vpcf::INIT_YAW_FLIP: break;  // yaw only matters to non-camera-facing sprites
            default: break;
        }
    }
    // Per-particle values the operators need.
    for (uint32_t i = 0; i < s.op_count; ++i) {
        const vpcf::Op& o = v_.ops[s.op_first + i];
        if (o.kind != vpcf::KIND_OP) continue;
        const float* q = o.p;
        if (o.type == vpcf::OP_ALPHA_FADE_OUT) {
            p.fade = q[0] + (q[1] - q[0]) * powf(rnd(), q[2]);
            if (q[3] != 0.f) p.fade *= p.life;
        } else if (o.type == vpcf::OP_FADE_IN) {
            p.fade_in = q[0] + (q[1] - q[0]) * powf(rnd(), q[2]);
            if (q[3] != 0.f) p.fade_in *= p.life;
        } else if (o.type == vpcf::OP_OSCILLATE) {
            p.osc_rate = rnd(q[1], q[2]);
            p.osc_freq = rnd(q[3], q[4]);
            p.osc_st = lerpf(prand(p, i, 0), q[6], q[7]);
            p.osc_en = lerpf(prand(p, i, 1), q[8], q[9]);
            p.osc_op = static_cast<int32_t>(i);
        }
    }
    p.radius0 = p.radius;
    p.alpha0 = p.alpha;
    memcpy(p.color0, p.color, sizeof p.color);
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

void System::step(Instance& in, float h, bool lock) {
    const vpcf::System& s = v_.systems[in.def];
    // Movement Lock to Control Point: the control point's motion since the last update moves the
    // particles that already existed (with "lock rotation", rotates them with it too).
    if (lock) {
        for (uint32_t i = 0; i < s.op_count; ++i) {
            const vpcf::Op& o = v_.ops[s.op_first + i];
            if (o.kind != vpcf::KIND_OP || o.type != vpcf::OP_LOCK_CP || strength(o, in) <= 0.f) continue;
            int ci = static_cast<int>(o.p[0]);
            if (ci < 0 || ci >= in.cp_count) ci = 0;
            const ControlPoint &now = in.cp[ci], &was = in.cp_prev[ci];
            for (Particle& p : in.p) {
                if (o.p[1] != 0.f) {
                    float d[3] = {p.pos[0] - was.pos[0], p.pos[1] - was.pos[1], p.pos[2] - was.pos[2]}, l[3];
                    world_to_local(was, d, l);
                    local_to_world(now, l, d);
                    for (int k = 0; k < 3; ++k) p.pos[k] = now.pos[k] + d[k];
                    world_to_local(was, p.vel, l);
                    local_to_world(now, l, p.vel);
                } else {
                    for (int k = 0; k < 3; ++k) p.pos[k] += now.pos[k] - was.pos[k];
                }
            }
        }
    }
    const float t0 = in.time;
    in.time += h;
    const float t1 = in.time;
    for (Particle& p : in.p) p.age = t1 - p.created;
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
                const float cps = o.p[3] * static_cast<float>(in.cp_count - 1);
                if (cps != 0.f) rate *= cps;
                in.emit_acc += (b - a) * rate;
                const int n = static_cast<int>(in.emit_acc);
                in.emit_acc -= static_cast<float>(n);
                if (n > 0) spawn(in, n, a, b);
            }
        }
    }
    // Operators, in the file's order.
    for (uint32_t i = 0; i < s.op_count; ++i) {
        const vpcf::Op& o = v_.ops[s.op_first + i];
        if (o.kind != vpcf::KIND_OP) continue;
        const float str = strength(o, in);
        if (str <= 0.f) continue;
        const float* q = o.p;
        switch (o.type) {
            case vpcf::OP_MOVE: {
                // [SDK] drag: the velocity keeps (1 - drag) per 1/30 s; then gravity.
                const float keep = powf(clampf(1.f - q[3], 0.f, 1.f), h * 30.f);
                for (Particle& p : in.p)
                    for (int k = 0; k < 3; ++k) {
                        p.vel[k] = p.vel[k] * keep + q[k] * h;
                        p.pos[k] += p.vel[k] * h;
                    }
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
                    const float t = q[5] > q[4] ? clampf((f - q[4]) / (q[5] - q[4]), 0.f, 1.f) : (f >= q[5] ? 1.f : 0.f);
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
                for (Particle& p : in.p) path_point(in, q, p.id, p.pos);
                break;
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

void System::update(float dt) {
    if (dt <= 0.f) return;
    for (size_t ii = 0; ii < inst_.size(); ++ii) {
        Instance& in = inst_[ii];
        if (in.dormant) continue;
        const vpcf::System& s = v_.systems[in.def];
        // [SDK] level of detail ([Data] each system's values): seen = bounds in the view and
        // within "maximum draw distance" (to the nearest point of the bounds [Ours]); unseen for
        // "time to sleep when not drawn", the system is not simulated.
        if (have_view_ && !in.view_model) {
            float mn[3], mx[3];
            if (in.p.empty()) {
                memcpy(mn, in.cp[0].pos, sizeof mn);
                memcpy(mx, in.cp[0].pos, sizeof mx);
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
            if (!vis && in.unseen > s.sleep_time && in.delay <= 0.f) continue;
        }
        float t = dt;
        if (in.delay > 0.f) {
            in.delay -= t;
            if (in.delay > 0.f) {
                for (int c = 0; c < in.cp_count; ++c) in.cp_prev[c] = in.cp[c];
                continue;
            }
            t = -in.delay;
            in.delay = 0.f;
        }
        // "minimum rendered frames": until drawn that often, a frame advances the system by at
        // most one simulation step, so a flash shorter than a frame is still seen [SDK intent; the
        // exact clamp is Ours].
        if (s.max_dt > 0.f && in.drawn < static_cast<int>(s.min_frames) && t > s.max_dt) t = s.max_dt;
        // [SDK] "minimum simulation time step": time is held back until a step that long.
        if (s.min_step > 0.f) {
            in.step_acc += t;
            if (in.step_acc < s.min_step) continue;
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
        for (int k = 0; k < n; ++k) step(in, h, k == 0);
        for (int c = 0; c < in.cp_count; ++c) in.cp_prev[c] = in.cp[c];
    }
    // Remove finished systems.
    for (size_t i = 0; i < inst_.size();) {
        Instance& in = inst_[i];
        if (!in.dormant && in.delay <= 0.f && in.p.empty() && emitters_done(v_, in)) {
            inst_[i] = static_cast<Instance&&>(inst_.back());
            inst_.pop_back();
        } else {
            ++i;
        }
    }
}

const vpcf::Op* draw_op(const vpcf::View& v, const vpcf::System& s) {
    for (uint32_t i = 0; i < s.op_count; ++i) {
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

bool vis_enabled(const vpcf::View& v, const vpcf::Op& r) { return v.has_visibility() && r.p[vpcf::kVisFirst + vpcf::VIS_CP] >= 0.f; }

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
        int cp = static_cast<int>(v[VIS_CP]);
        if (cp >= kMaxControlPoints) cp = kMaxControlPoints - 1;
        const ControlPoint& c = in.cp[cp];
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

float frame_uv(const vpcf::View& v, const vpcf::Material& m, const vpcf::Op* r, const Particle& p, float uv[4], float uv2[4]) {
    uv[0] = uv[1] = 0.f;
    uv[2] = uv[3] = 1.f;
    memcpy(uv2, uv, 4 * sizeof(float));
    if (m.seq_count == 0) return 0.f;
    uint32_t sq = static_cast<uint32_t>(p.seq < 0 ? 0 : p.seq);
    if (sq >= m.seq_count) sq = m.seq_count - 1;
    const vpcf::Sequence& s = v.sequences[m.seq_first + sq];
    const vpcf::Frame* fr = v.frames + s.frame_first;
    float cycle = 0.f;  // passes through the sequence
    if (r) {
        const float rate = r->p[0];
        // [SDK] as FPS: frames per second; otherwise passes through the sequence per lifetime.
        if (r->type == vpcf::RENDER_SPRITES && r->p[3] != 0.f)
            cycle = p.life > 0.f ? p.age / p.life : 0.f;  // [SDK] animation_fit_lifetime: one pass per lifetime
        else if (r->p[1] != 0.f) cycle = p.age * rate / static_cast<float>(s.frame_count);
        else cycle = p.life > 0.f ? p.age / p.life * rate : 0.f;
    }
    if (s.clamp) cycle = clampf(cycle, 0.f, 0.99999f);
    else cycle -= floorf(cycle);
    float tt = cycle * s.total;
    uint32_t f = 0;
    float blend = 0.f;
    // Sequences whose frames all last as long (most sheets): the frame by division, the same
    // answer the walk below gives. Checked once per sequence. [Ours]
    static const vpcf::View* uniform_of = nullptr;
    static std::vector<int8_t> uniform;  // -1 unknown, 0 no, 1 yes
    if (uniform_of != &v || uniform.size() != v.header->sequences.count) {
        uniform_of = &v;
        uniform.assign(v.header->sequences.count, -1);
    }
    int8_t& uni = uniform[m.seq_first + sq];
    if (uni < 0) {
        uni = 1;
        for (uint32_t k = 1; k < s.frame_count; ++k)
            if (fr[k].duration != fr[0].duration) uni = 0;
    }
    if (s.total > 0.f && uni == 1 && fr[0].duration > 0.f) {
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
    return m.blendframes && g != f ? blend : 0.f;
}

}  // namespace particles

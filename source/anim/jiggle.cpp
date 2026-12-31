// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jiggle.h"

#include <math.h>
#include <string.h>

namespace jiggle {

namespace {
struct V {
    float x, y, z;
};
inline V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V operator*(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline V unit(V a) {
    const float l = dot(a, a);
    return l > 1e-20f ? a * (1.f / sqrtf(l)) : V{0, 0, 0};
}
inline V get(const float* p) { return {p[0], p[1], p[2]}; }
inline void put(float* p, V a) { p[0] = a.x, p[1] = a.y, p[2] = a.z; }

// The end of a turn about `axis`: the point back into the plane it stands at, and what it does there.
// `side` is that plane's normal, `along` and `axis` lie in it.
void stop(State& s, V base, V side, V axis, V along, float friction, float bounce) {
    const V at = get(s.tip) - base;
    put(s.tip, base + axis * dot(axis, at) + along * dot(along, at));
    const V v = get(s.tip_vel), in = axis * dot(axis, v) + along * dot(along, v);
    put(s.tip_acc, get(s.tip_acc) - in * friction);
    put(s.tip_vel, in - side * (dot(side, v) * bounce));
}
}  // namespace

void step(const vchrfmt::VchrJiggle& j, State& s, double now, const float goal[12], float out[12]) {
    const V left{goal[0], goal[4], goal[8]}, up{goal[1], goal[5], goal[9]}, fwd{goal[2], goal[6], goal[10]}, base{goal[3], goal[7], goal[11]};
    const V goal_tip = base + fwd * j.length;
    bool anew = now - s.last > 0.5 || now < s.last;
    if (!anew && j.length > 0) anew = dot(unit(goal_tip - base), unit(get(s.tip) - base)) < -0.9f;
    if (anew) {
        s.last = now;
        put(s.base, base), put(s.base_last, base), put(s.tip, goal_tip);
        put(s.base_vel, {0, 0, 0}), put(s.base_acc, {0, 0, 0}), put(s.tip_vel, {0, 0, 0}), put(s.tip_acc, {0, 0, 0});
    }
    const float dt = fminf(fmaxf(static_cast<float>(now - s.last), 0.001f), 0.0333f);
    s.last = now;
    memcpy(out, goal, 12 * sizeof(float));
    if (j.flags & (vchrfmt::JIGGLE_FLEXIBLE | vchrfmt::JIGGLE_RIGID)) {
        s.tip_acc[2] -= j.tip_mass;
        if (j.flags & vchrfmt::JIGGLE_FLEXIBLE) {
            const V e = goal_tip - get(s.tip), v = get(s.tip_vel);
            V a = left * (j.yaw_stiffness * dot(left, e) - j.yaw_damping * dot(left, v)) + up * (j.pitch_stiffness * dot(up, e) - j.pitch_damping * dot(up, v));
            if (!(j.flags & vchrfmt::JIGGLE_LENGTH)) a = a + fwd * (j.along_stiffness * dot(fwd, e) - j.along_damping * dot(fwd, v));
            put(s.tip_acc, get(s.tip_acc) + a);
        }
        put(s.tip_vel, get(s.tip_vel) + get(s.tip_acc) * dt);
        put(s.tip, get(s.tip) + get(s.tip_vel) * dt);
        s.tip_acc[0] = s.tip_acc[1] = s.tip_acc[2] = 0;
        if (j.flags & vchrfmt::JIGGLE_YAW) {
            const V at = get(s.tip) - base;
            const float a = atan2f(dot(left, at), dot(fwd, at)), l = a < j.min_yaw ? j.min_yaw : a > j.max_yaw ? j.max_yaw : a;
            if (l != a) {
                const float c = cosf(l), n = sinf(l);
                stop(s, base, left * c - fwd * n, up, left * n + fwd * c, j.yaw_friction, j.yaw_bounce);
            }
        }
        if (j.flags & vchrfmt::JIGGLE_PITCH) {
            const V at = get(s.tip) - base;
            const float a = atan2f(dot(up, at), dot(fwd, at)), l = a < j.min_pitch ? j.min_pitch : a > j.max_pitch ? j.max_pitch : a;
            if (l != a) {
                const float c = cosf(l), n = sinf(l);
                stop(s, base, up * c - fwd * n, left, up * n + fwd * c, j.pitch_friction, j.pitch_bounce);
            }
        }
        V f = unit(get(s.tip) - base);
        if (j.flags & vchrfmt::JIGGLE_ANGLE) {
            const float c = fminf(1.f, fmaxf(-1.f, dot(f, fwd))), a = c < 0 ? 6.2831853f - acosf(c) : acosf(c);  // (the turn the long way round, as there)
            if (a > j.angle_limit) {
                put(s.tip, goal_tip - unit(goal_tip - get(s.tip)) * (j.length * sinf(j.angle_limit)));
                f = unit(get(s.tip) - base);
            }
        }
        if (j.flags & vchrfmt::JIGGLE_LENGTH) {
            put(s.tip, base + f * j.length);
            put(s.tip_vel, get(s.tip_vel) - f * dot(get(s.tip_vel), f));
        }
        const V l = unit(cross(up, f)), u = cross(f, l);
        if (dot(l, l) > 0.5f) {  // (never along `up`: the limits are nearer; but no body without a side)
            out[0] = l.x, out[4] = l.y, out[8] = l.z;
            out[1] = u.x, out[5] = u.y, out[9] = u.z;
            out[2] = f.x, out[6] = f.y, out[10] = f.z;
        }
    }
    if (j.flags & vchrfmt::JIGGLE_BASE) {
        s.base_acc[2] -= j.base_mass;
        put(s.base_acc, get(s.base_acc) + (base - get(s.base)) * j.base_stiffness - get(s.base_vel) * j.base_damping);
        put(s.base_vel, get(s.base_vel) + get(s.base_acc) * dt);
        put(s.base, get(s.base) + get(s.base_vel) * dt);
        const V v = get(s.base_vel), e = get(s.base) - base;
        const V axis[3] = {left, up, fwd};
        const float lo[3] = {j.base_min_left, j.base_min_up, j.base_min_forward}, hi[3] = {j.base_max_left, j.base_max_up, j.base_max_forward},
                    rub[3] = {j.base_left_friction, j.base_up_friction, j.base_forward_friction};
        V a{0, 0, 0}, p = base;
        for (int k = 0; k < 3; ++k) {
            const float x = dot(axis[k], e), c = x < lo[k] ? lo[k] : x > hi[k] ? hi[k] : x;
            if (c != x) a = a - (v - axis[k] * dot(axis[k], v)) * rub[k];
            p = p + axis[k] * c;
        }
        put(s.base_acc, a);  // (taken up by the next step)
        put(s.base_vel, (p - get(s.base_last)) * (1.f / dt));
        put(s.base, p), put(s.base_last, p);
        out[3] = p.x, out[7] = p.y, out[11] = p.z;
    }
}

}  // namespace jiggle

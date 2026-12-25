// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ledge.h"

#include <math.h>
#include <string.h>

#include "navmesh.h"

namespace ledge {

namespace {

constexpr float kWalkable = 0.7f;

struct Hull {
    const coll::World& w;
    const move::Params& p;
    float duck_max[3];
    Hull(const coll::World& world, const move::Params& params) : w(world), p(params), duck_max{params.hull_maxs[0], params.hull_maxs[1], params.duck_hull_height} {}
    void standing(const float a[3], const float b[3], coll::Trace* t) const { w.trace(a, b, p.hull_mins, p.hull_maxs, p.mask, t); }
    void ducked(const float a[3], const float b[3], coll::Trace* t) const { w.trace(a, b, p.hull_mins, duck_max, p.mask, t); }
};

}  // namespace

float fall_damage(float down) {
    if (down <= kSafeSpeed) return 0.f;
    const float k = (down - kSafeSpeed) / (kFatalSpeed - kSafeSpeed);
    return k * k * 100.f;
}

float falling_to(const move::State& s, const move::Params& p, const coll::World& w) {
    if (s.on_ground || s.ladder >= 0) return 0.f;
    constexpr float kEnough = 200.f + 50.f;  // [Bin] survivor_incap_max_fall_damage + 50
    const float hmax[3] = {p.hull_maxs[0], p.hull_maxs[1], move::hull_height(s, p)};
    float pos[3] = {s.pos[0], s.pos[1], s.pos[2]};
    float v[3] = {s.vel[0] * 0.5f, s.vel[1] * 0.5f, s.vel[2] * 0.5f};
    const float g = p.gravity * 0.1f;
    float dmg = 0;
    for (int i = 0; i < 30 && dmg < kEnough; ++i) {
        const float to[3] = {pos[0] + v[0] * 0.1f, pos[1] + v[1] * 0.1f, pos[2] + v[2] * 0.1f};
        coll::Trace t;
        w.trace(pos, to, p.hull_mins, hmax, p.mask, &t);
        if (t.start_solid || t.all_solid) return 0.f;
        const bool hit = t.fraction < 1.f, floor = hit && t.normal[2] > kWalkable;
        // [Bin] landing: half of the gravity the rest of the step would have added comes back.
        if (floor) v[2] += (1.f - t.fraction) * g * 0.5f;
        dmg = fall_damage(-v[2]);
        if (floor) return dmg;
        if (hit) {
            const float* n = t.normal;
            if (fabsf(v[0]) < 0.01f && fabsf(v[1]) < 0.01f) {  // straight down onto a steep slope
                v[0] = n[0] * n[2];
                v[1] = n[1] * n[2];
                v[2] = -(n[0] * n[0] + n[1] * n[1]);
            } else {
                const float into = (v[0] * n[0] + v[1] * n[1] + v[2] * n[2]) * 1.5f;
                float o[3];
                for (int k = 0; k < 3; ++k) {
                    o[k] = v[k] - n[k] * into;
                    if (fabsf(o[k]) < 0.1f) o[k] = 0;
                }
                if (o[0] * v[0] + o[1] * v[1] > 0) memcpy(v, o, sizeof v);
                else {
                    v[0] = v[1] = 0;
                    v[2] = fminf(v[2], o[2]);
                }
            }
        } else {
            v[2] -= g;
        }
        memcpy(pos, t.end, sizeof pos);
    }
    return dmg;
}

bool find(const move::State& s, const move::Params& p, const float dir[2], const coll::World& w, const Env& e, Hold* out) {
    if (s.vel[2] < -400.f) return false;  // [Bin] falling too fast to hold on
    const float len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1]);
    if (len < 0.01f) return false;
    const float d[2] = {dir[0] / len, dir[1] / len};
    const float* o = s.pos;
    const Hull hull(w, p);
    auto held = [&](int model) { return model < 0 || !e.holds || e.holds(e.ctx, model); };
    coll::Trace t;
    // A wall behind, within 64, and nothing below for 40.
    const float back[3] = {o[0] - d[0] * 64.f, o[1] - d[1] * 64.f, o[2]};
    hull.standing(o, back, &t);
    if (t.start_solid || t.fraction >= 1.f) return false;
    const float below[3] = {o[0], o[1], o[2] - 40.f};
    hull.standing(o, below, &t);
    if (t.start_solid || t.fraction < 1.f) return false;
    // Where the body comes to rest against it.
    bool wall = false;
    for (int i = 0; i < 3 && !wall; ++i) {
        const float to[3] = {back[0], back[1], o[2] - 40.f * static_cast<float>(i)};
        hull.standing(o, to, &t);
        wall = !t.start_solid && t.fraction < 1.f;
    }
    if (!wall || !held(t.model)) return false;
    const float at[3] = {t.end[0], t.end[1], t.end[2]};
    const float normal[3] = {t.normal[0], t.normal[1], t.normal[2]};
    const int model = t.model;
    // Up 64, over the edge and down onto it.
    const float up[3] = {at[0], at[1], at[2] + 64.f};
    hull.ducked(at, up, &t);
    if (t.fraction < 1.f) {
        const float a[3] = {o[0], o[1], at[2]}, b[3] = {o[0], o[1], at[2] + 64.f};
        hull.ducked(a, b, &t);
        if (t.start_solid || t.fraction < 1.f) return false;
    }
    const float top[3] = {t.end[0], t.end[1], t.end[2]};
    const float over[3] = {top[0] - d[0] * 32.f, top[1] - d[1] * 32.f, top[2]};
    hull.ducked(top, over, &t);
    if (t.start_solid || t.fraction < 0.1f) return false;
    const float in[3] = {t.end[0], t.end[1], t.end[2]}, down[3] = {in[0], in[1], in[2] - 65.f};
    hull.ducked(in, down, &t);
    if (t.start_solid || t.fraction >= 1.f || t.normal[2] < kWalkable || !held(t.model)) return false;
    Hold h;
    memcpy(h.stand, t.end, sizeof h.stand);
    memcpy(h.normal, normal, sizeof h.normal);
    h.model = model;
    h.hang[0] = at[0];
    h.hang[1] = at[1];
    h.hang[2] = h.stand[2] - p.hull_maxs[2];
    // No floor to stand on just below the edge.
    {
        const float lo[3] = {-8.f, -8.f, 0.f}, hi[3] = {8.f, 8.f, 1.f};
        const float a[3] = {at[0], at[1], h.stand[2]}, b[3] = {at[0], at[1], h.stand[2] - 60.f};
        w.trace(a, b, lo, hi, p.mask, &t);
        if (t.start_solid || (t.fraction < 1.f && t.normal[2] >= kWalkable)) return false;
    }
    if (e.nav && e.nav->ok()) {
        h.area = e.nav->nearest_area(h.hang, 120.f);
        if (h.area < 0 || !e.nav->has_flow(h.area)) return false;
    }
    memcpy(h.drop, h.hang, sizeof h.drop);
    // [Bin] on a wall that runs askew it hangs further in: the hull's corner, not its side, met it.
    float yaw = atan2f(normal[1], normal[0]);
    if (yaw < 0) yaw += 6.28318531f;
    while (yaw > 1.57079633f) yaw -= 1.57079633f;
    const float m = fmaxf(cosf(yaw), sinf(yaw));
    for (int k = 0; k < 2; ++k) h.hang[k] += (h.stand[k] - h.hang[k]) * (1.f - m);
    h.hang[2] += e.raise;
    if (model >= 0 && e.placed && !e.placed(e.ctx, model, h.at)) return false;
    *out = h;
    return true;
}

Caught look(const move::State& s, const move::Params& p, float yaw, float ladder_ago, bool jump_held, const move::Ladder* ladders, int ladder_count,
            const coll::World& w, const Env& e, Hold* out, int* ladder, float at[3], float face[3]) {
    if (s.on_ground || s.ladder >= 0 || !e.able || jump_held) return Caught::Nothing;
    const float dmg = falling_to(s, p, w);
    if (dmg < kLadderDamage || ladder_ago < 1.f) return Caught::Nothing;
    // [Bin] z_grab_ledges_solo 0: the last survivor on their feet falls.
    const bool edge = dmg >= kLedgeDamage && e.enabled && e.standing > 1;
    float dirs[8][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
    for (int i = 0; i < 4; ++i) {
        const float a = (yaw + 90.f * static_cast<float>(i)) * 0.01745329252f;
        dirs[4 + i][0] = cosf(a);
        dirs[4 + i][1] = sinf(a);
        dirs[4 + i][2] = 0;
    }
    // A ladder within 64 with nothing before it.
    int near[8], near_count = 0;
    const float reach = 64.f + 1.f;
    for (int i = 0; i < ladder_count && near_count < 8; ++i) {
        if (!ladders[i].climb) continue;
        float mn[3], mx[3];
        move::ladder_bounds(w, ladders[i], mn, mx);
        if (s.pos[0] + p.hull_maxs[0] + reach < mn[0] || s.pos[0] + p.hull_mins[0] - reach > mx[0] || s.pos[1] + p.hull_maxs[1] + reach < mn[1] ||
            s.pos[1] + p.hull_mins[1] - reach > mx[1] || s.pos[2] + p.hull_maxs[2] < mn[2] || s.pos[2] > mx[2])
            continue;
        near[near_count++] = i;
    }
    if (near_count > 0)
        for (const float(&d)[3] : dirs) {
            const float to[3] = {s.pos[0] + d[0] * 64.f, s.pos[1] + d[1] * 64.f, s.pos[2]};
            const float hmax[3] = {p.hull_maxs[0], p.hull_maxs[1], move::hull_height(s, p)};
            coll::Trace wall;
            w.trace(s.pos, to, p.hull_mins, hmax, p.mask, &wall);
            float best = wall.fraction + 2.f / 64.f;  // [Bin] a clip brush 2 deep may lie over it
            int found = -1;
            for (int i = 0; i < near_count; ++i) {
                float a[3], n[3], f = 1.f;
                if (!move::ladder_within(s.pos, ladders[near[i]], d, 64.f, w, p, hmax, a, n, &f) || f > best) continue;
                best = f;
                found = near[i];
                memcpy(at, a, 12);
                memcpy(face, n, 12);
            }
            if (found >= 0) {
                *ladder = found;
                return Caught::Ladder;
            }
        }
    if (!edge) return Caught::Nothing;
    for (const float(&d)[3] : dirs)
        if (find(s, p, d, w, e, out)) return Caught::Edge;
    return Caught::Nothing;
}

}  // namespace ledge

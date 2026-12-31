// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "movement.h"

#include <math.h>

namespace move {

namespace {

inline float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline void copy3(float d[3], const float s[3]) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; }

void box_trace(const coll::World& w, const Params& p, const float a[3], const float b[3], coll::Trace* tr) {
    w.trace(a, b, p.hull_mins, p.hull_maxs, p.mask, tr);
    for (int i = 0; i < p.near_count; ++i) {  // v0.62.8 the ladders stop it too
        if (p.near[i]->brush >= 0) continue;  // v0.66.0 the trace above met it
        coll::Trace t;
        w.trace_model(p.near[i]->model, a, b, p.hull_mins, p.hull_maxs, &t);
        // [Ours] one it already stands in lets it out (never stuck in a ladder).
        if (!t.start_solid && t.fraction < tr->fraction && !tr->start_solid) *tr = t;
    }
}

// Removes the velocity component into the plane (overbounce slightly > 1 keeps us off it).
void clip_velocity(const float in[3], const float n[3], float out[3], float overbounce) {
    const float backoff = dot3(in, n) * overbounce;
    for (int i = 0; i < 3; ++i) {
        out[i] = in[i] - n[i] * backoff;
        if (out[i] > -0.003f && out[i] < 0.003f) out[i] = 0;
    }
}

// v0.65.0 what the hull ran into (State::touched): the first model of the step whose face is a wall,
// else the first of any.
void note_touch(State& s, const coll::Trace& tr) {
    if (tr.model < 0 || tr.fraction >= 1.f) return;
    if (s.touched >= 0 && (s.touched_face[2] < 0.7f || tr.normal[2] >= 0.7f)) return;
    s.touched = tr.model;
    copy3(s.touched_face, tr.normal);
    s.touched_speed = sqrtf(dot3(s.vel, s.vel));
}

// Moves s.pos by s.vel * dt, sliding along anything hit (up to 4 bumps). Returns the number
// of planes touched.
int slide_move(State& s, float dt, const coll::World& w, const Params& p) {
    float planes[5][3];
    int nplanes = 0;
    float original[3];
    copy3(original, s.vel);
    float time_left = dt;
    for (int bump = 0; bump < 4; ++bump) {
        if (s.vel[0] == 0 && s.vel[1] == 0 && s.vel[2] == 0) break;
        const float end[3] = {s.pos[0] + s.vel[0] * time_left, s.pos[1] + s.vel[1] * time_left, s.pos[2] + s.vel[2] * time_left};
        coll::Trace tr;
        box_trace(w, p, s.pos, end, &tr);
        for (int k = 0; k < 4 && p.gives_way && tr.model >= 0 && tr.fraction < 1.f &&
                        p.gives_way(p.gives_way_to, tr.model, sqrtf(dot3(s.vel, s.vel)), -dot3(s.vel, tr.normal));
             ++k)
            box_trace(w, p, s.pos, end, &tr);
        if (tr.start_solid) s.in_solid = true;
        if (tr.all_solid) {  // trapped: stop dead
            s.vel[0] = s.vel[1] = s.vel[2] = 0;
            return 4;
        }
        if (tr.fraction > 0) {
            copy3(s.pos, tr.end);
            copy3(original, s.vel);
            nplanes = 0;
        }
        if (tr.fraction == 1.f) break;
        note_touch(s, tr);
        time_left -= time_left * tr.fraction;
        if (nplanes >= 5) { s.vel[0] = s.vel[1] = s.vel[2] = 0; break; }
        copy3(planes[nplanes++], tr.normal);

        // Find a velocity parallel to every plane touched so far.
        int i;
        for (i = 0; i < nplanes; ++i) {
            clip_velocity(original, planes[i], s.vel, 1.001f);
            int j;
            for (j = 0; j < nplanes; ++j)
                if (j != i && dot3(s.vel, planes[j]) < 0) break;
            if (j == nplanes) break;  // good for all planes
        }
        if (i == nplanes) {
            if (nplanes != 2) { s.vel[0] = s.vel[1] = s.vel[2] = 0; break; }
            // Slide along the crease between the two planes.
            const float* a = planes[0];
            const float* b = planes[1];
            float dir[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
            const float len = sqrtf(dot3(dir, dir));
            if (len < 1e-6f) { s.vel[0] = s.vel[1] = s.vel[2] = 0; break; }
            for (int k = 0; k < 3; ++k) dir[k] /= len;
            const float d = dot3(dir, s.vel);
            for (int k = 0; k < 3; ++k) s.vel[k] = dir[k] * d;
        }
        // Never move against the original direction (prevents jitter in corners).
        if (dot3(s.vel, original) <= 0) { s.vel[0] = s.vel[1] = s.vel[2] = 0; break; }
    }
    return nplanes;
}

// [SDK] coordsize.h: DIST_EPSILON, the collision epsilon (1/32 unit), and COORD_RESOLUTION.
constexpr float kDistEpsilon = 0.03125f, kCoordResolution = 1.f / 32.f;

bool standable(const coll::Trace& tr, const Params& p) { return tr.fraction < 1.f && tr.normal[2] >= p.walkable_normal_z; }

// [SDK] CGameMovement::CategorizePosition (and SetGroundEntity): on the ground when the hull traced 2 units down meets
// ground that can be stood on (normal z 0.7 or more); failing that, when one of the hull's four
// quarter boxes does (TryTouchGroundInQuadrants, in its order: -x -y, +x +y, -x +y, +x -y).
// Moving up faster than NON_JUMP_VELOCITY 140 (or up a ladder) is never on the ground.
// v0.63.5 the quarter boxes; and the position is left where it is, as the SDK leaves it
// (StayOnGround keeps a walking player down). Before, this pulled the player down to the ground
// it found, 2 units at most: walking down a slope or stairs dropped further than that in a
// frame, so the player left the ground, fell and landed again every few frames.
void categorize(State& s, const coll::World& w, const Params& p) {
    s.ground_model = -1;
    if (s.vel[2] > 140.f || (s.ladder >= 0 && s.vel[2] > 0)) { s.on_ground = false; return; }
    const float down[3] = {s.pos[0], s.pos[1], s.pos[2] - 2.f};
    coll::Trace tr;
    box_trace(w, p, s.pos, down, &tr);
    if (!standable(tr, p)) {
        const float* mn = p.hull_mins;
        const float* mx = p.hull_maxs;
        const float q[4][6] = {{mn[0], mn[1], mn[2], fminf(0.f, mx[0]), fminf(0.f, mx[1]), mx[2]},
                               {fmaxf(0.f, mn[0]), fmaxf(0.f, mn[1]), mn[2], mx[0], mx[1], mx[2]},
                               {mn[0], fmaxf(0.f, mn[1]), mn[2], fminf(0.f, mx[0]), mx[1], mx[2]},
                               {fmaxf(0.f, mn[0]), mn[1], mn[2], mx[0], fminf(0.f, mx[1]), mx[2]}};
        Params qp = p;
        for (int k = 0; k < 4; ++k) {
            for (int a = 0; a < 3; ++a) qp.hull_mins[a] = q[k][a], qp.hull_maxs[a] = q[k][3 + a];
            box_trace(w, qp, s.pos, down, &tr);
            if (standable(tr, p)) break;
        }
    }
    if (standable(tr, p)) {
        s.on_ground = true;
        copy3(s.ground_normal, tr.normal);
        s.ground_model = tr.model;
        s.vel[2] = 0;  // [SDK] SetGroundEntity: on ground, no vertical speed
    } else {
        s.on_ground = false;
    }
}

void friction(State& s, float dt, const Params& p) {
    const float speed = sqrtf(s.vel[0] * s.vel[0] + s.vel[1] * s.vel[1]);
    if (speed < 0.1f) { s.vel[0] = s.vel[1] = 0; return; }
    const float control = speed < p.stop_speed ? p.stop_speed : speed;
    float ns = speed - control * p.friction * dt;
    if (ns < 0) ns = 0;
    const float k = ns / speed;
    s.vel[0] *= k;
    s.vel[1] *= k;
}

void accelerate(State& s, const float wishdir[3], float wishspeed, float accel, float dt) {
    const float current = dot3(s.vel, wishdir);
    const float add = wishspeed - current;
    if (add <= 0) return;
    float a = accel * dt * wishspeed;
    if (a > add) a = add;
    for (int i = 0; i < 3; ++i) s.vel[i] += a * wishdir[i];
}

// [SDK] CGameMovement::StayOnGround: from up to 2 units above (as far as there is room) the hull
// is traced down to the step height below the feet; ground that can be stood on, met on the way
// (not at once, not missed, not from inside), puts the feet on it.
void stay_on_ground(State& s, const coll::World& w, const Params& p) {
    float start[3] = {s.pos[0], s.pos[1], s.pos[2] + 2.f};
    const float end[3] = {s.pos[0], s.pos[1], s.pos[2] - p.step_height};
    coll::Trace tr;
    box_trace(w, p, s.pos, start, &tr);
    copy3(start, tr.end);
    box_trace(w, p, start, end, &tr);
    if (tr.fraction > 0.f && tr.fraction < 1.f && !tr.start_solid && tr.normal[2] >= p.walkable_normal_z &&
        fabsf(s.pos[2] - tr.end[2]) > 0.5f * kCoordResolution)
        copy3(s.pos, tr.end);
}

// v0.66.3 [Bin] 0x102d6cd0: where the hull gets to on its way to `dest`: past two faces at most, sliding along
// them, and what it cannot stand on is an upright wall to it. `lift`: up by that much first and down again
// at the end. The velocity is what it really covered, and level.
struct Slid {
    float end[3], vel[3];
    float stands;  // the upright part of the normal of what it met last (0: nothing)
};

void slide_to(State& s, const float dest[3], float lift, float dt, const coll::World& w, const Params& p, Slid* out) {
    coll::Trace tr;
    auto go = [&](const float a[3], const float b[3]) {
        box_trace(w, p, a, b, &tr);
        for (int k = 0; k < 4 && p.gives_way && tr.model >= 0 && tr.fraction < 1.f &&
                        p.gives_way(p.gives_way_to, tr.model, sqrtf(dot3(s.vel, s.vel)), -dot3(s.vel, tr.normal));
             ++k)
            box_trace(w, p, a, b, &tr);
    };
    float at[3], to[3], d[3], up = 0;
    copy3(at, s.pos);
    copy3(to, dest);
    for (int i = 0; i < 3; ++i) d[i] = dest[i] - s.pos[i];
    if (lift > 0) {
        const float high[3] = {at[0], at[1], at[2] + lift};
        box_trace(w, p, at, high, &tr);
        if (tr.fraction > 0 && !tr.start_solid) {
            up = tr.end[2] - at[2];
            at[2] += up;
            to[2] += up;
        }
    }
    go(at, to);
    if (tr.start_solid) s.in_solid = true;
    for (int face = 0; face < 2 && tr.fraction < 1.f; ++face) {
        note_touch(s, tr);
        float n[3] = {tr.normal[0], tr.normal[1], tr.normal[2]};
        if (face == 0 && n[2] < p.walkable_normal_z) {
            n[2] = 0;
            const float l = sqrtf(n[0] * n[0] + n[1] * n[1]);
            if (l > 0) n[0] /= l, n[1] /= l;
        }
        for (float& v : d) v *= 1.f - tr.fraction;
        const float into = dot3(d, n);
        for (int i = 0; i < 3; ++i) d[i] -= n[i] * into;
        copy3(at, tr.end);
        for (int i = 0; i < 3; ++i) to[i] = at[i] + d[i];
        go(at, to);
        if (face == 0 && tr.fraction == 0 && d[2] < 0) {
            d[2] = 0;
            to[2] = at[2];
            go(at, to);
        }
    }
    if (up > 0.01f) {
        const float from[3] = {tr.end[0], tr.end[1], tr.end[2]}, down[3] = {from[0], from[1], from[2] - up};
        box_trace(w, p, from, down, &tr);
    }
    copy3(out->end, tr.end);
    for (int i = 0; i < 2; ++i) out->vel[i] = (tr.end[i] - s.pos[i]) / dt;
    out->vel[2] = 0;
    out->stands = tr.fraction < 1.f ? tr.normal[2] : 0.f;
}

// v0.66.3 [Bin] 0x102d7f30, CTerrorGameMovement's StepMove: level, or a step higher when that comes down on
// something to stand on and was faster. True: up the step.
bool step_move(State& s, const float dest[3], float dt, const coll::World& w, const Params& p, bool only_up = false) {
    Slid flat, high;
    slide_to(s, dest, 0.f, dt, w, p, &flat);
    bool there = true;
    for (int i = 0; i < 3; ++i) there = there && fabsf(flat.end[i] - dest[i]) < 0.01f;
    if (!there) {
        slide_to(s, dest, p.step_height, dt, w, p, &high);
        if (high.stands > p.walkable_normal_z && dot3(high.vel, high.vel) > dot3(flat.vel, flat.vel)) {
            copy3(s.pos, high.end);
            copy3(s.vel, high.vel);
            return true;
        }
    }
    if (only_up) return false;
    copy3(s.pos, flat.end);
    copy3(s.vel, flat.vel);
    return false;
}

// v0.66.3 [Bin] 0x102d3d10: who stopped short of `dest` crouches by itself for the next 0.75 s when a crouched
// hull gets on from there: at this height one time, a step higher (and down again onto a floor) the next.
void find_low_way(State& s, const float dest[3], bool stepped, const coll::World& w, const Params& p) {
    if (s.ducked) return;
    const float dx = dest[0] - s.pos[0], dy = dest[1] - s.pos[1];
    if (dx * dx + dy * dy < 0.01f) return;
    if (s.touched >= 0 && p.usable && p.usable(p.gives_way_to, s.touched)) return;
    Params low = p;
    low.hull_maxs[2] = p.duck_hull_height;
    const bool raised = !stepped && s.odd;
    s.odd = !s.odd;
    const float up = raised ? p.step_height : 0.f;
    const float a[3] = {s.pos[0], s.pos[1], s.pos[2] + up}, b[3] = {dest[0], dest[1], dest[2] + up};
    coll::Trace tr;
    box_trace(w, low, a, b, &tr);
    if (tr.fraction < 1.f || tr.start_solid) return;
    if (raised) {
        const float down[3] = {b[0], b[1], b[2] - up};
        box_trace(w, low, b, down, &tr);
        if (tr.fraction < 1.f && tr.normal[2] < p.walkable_normal_z) return;
    }
    s.auto_duck_for = 0.75f;
}

void add_base(State& s, float k) {
    for (int a = 0; a < 3; ++a) s.vel[a] += k * s.base[a];
}

// v0.66.3 [Bin] 0x102d8300, CTerrorGameMovement's WalkMove, after friction and acceleration: no faster than its
// top speed, the base velocity on for the move and off again, below 1 unit/s it stops, and the feet are
// kept down. [Ours] The game moves in ticks of 1/30 s; a shorter frame gains less speed from a standstill
// and lands on the slanted edge of a kerb where a tick gets past it. So what stops a frame is tried once
// more as far as a tick goes (`more`: the speed it would have gained by then).
constexpr float kTick = 1.f / 30.f;

void walk_move(State& s, const float more[3], float dt, const coll::World& w, const Params& p, bool auto_duck) {
    auto hold = [&](float v[3]) {
        const float speed = sqrtf(dot3(v, v));
        if (speed > p.max_speed)
            for (int i = 0; i < 2; ++i) v[i] *= p.max_speed / speed;
    };
    hold(s.vel);
    add_base(s, 1.f);
    if (sqrtf(dot3(s.vel, s.vel)) < 1.f) {
        s.vel[0] = s.vel[1] = s.vel[2] = 0;
        add_base(s, -1.f);
        return;
    }
    const float from[3] = {s.pos[0], s.pos[1], s.pos[2]};
    float tick[3] = {s.vel[0] + more[0], s.vel[1] + more[1], 0.f};
    const float dest[3] = {from[0] + s.vel[0] * dt, from[1] + s.vel[1] * dt, from[2]};
    const float speed = sqrtf(dot3(s.vel, s.vel));
    bool stepped = step_move(s, dest, dt, w, p);
    if (!stepped && dt < kTick - 1e-4f && dot3(s.vel, s.vel) < 0.25f * speed * speed) {
        State t = s;
        copy3(t.pos, from);
        hold(tick);
        copy3(t.vel, tick);
        const float far[3] = {from[0] + tick[0] * kTick, from[1] + tick[1] * kTick, from[2]};
        if (step_move(t, far, kTick, w, p, true)) {
            s = t;
            stepped = true;
        }
    }
    if (auto_duck) find_low_way(s, dest, stepped, w, p);
    add_base(s, -1.f);
    stay_on_ground(s, w, p);
}

// v0.66.3 [Bin] server.dll 0x100f8830, CGameMovement::CheckStuck: who stands in something is put at the first
// free one of 27 places round about, the next 27 of these 54 the next time (0.05 s later at the earliest);
// while nothing is wrong it looks once a second. [Ours] and at once when a step's own trace began in
// something: our doors and lifts do not push as the game's do.
constexpr float kNudge[54][3] = {
    {0, 0, -.125f}, {0, 0, .125f}, {0, -.125f, 0}, {0, .125f, 0}, {-.125f, 0, 0}, {.125f, 0, 0},
    {-.125f, -.125f, -.125f}, {-.125f, -.125f, .125f}, {-.125f, .125f, -.125f}, {-.125f, .125f, .125f},
    {.125f, -.125f, -.125f}, {.125f, -.125f, .125f}, {.125f, .125f, -.125f}, {.125f, .125f, .125f},
    {0, 0, 1}, {0, 0, 6}, {0, -2, 0}, {0, 2, 0}, {-2, 0, 0}, {2, 0, 0},
    {-2, -2, 0}, {-2, 0, 0}, {-2, 2, 0}, {0, -2, 0}, {0, 2, 0}, {2, -2, 0}, {2, 0, 0}, {2, 2, 0},
    {-2, -2, 1}, {-2, 0, 1}, {-2, 2, 1}, {0, -2, 1}, {0, 0, 1}, {0, 2, 1}, {2, -2, 1}, {2, 0, 1}, {2, 2, 1},
    {-2, -2, 6}, {-2, 0, 6}, {-2, 2, 6}, {0, -2, 6}, {0, 0, 6}, {0, 2, 6}, {2, -2, 6}, {2, 0, 6}, {2, 2, 6},
    {12, 0, 0}, {-12, 0, 0}, {0, 12, 0}, {0, -12, 0}, {0, 0, 12}, {0, 0, 18}, {0, 0, 24}, {0, 0, 32}};

void check_stuck(State& s, float dt, const coll::World& w, const Params& p) {
    s.check_in -= dt;
    if (s.check_in > 0 && !(s.in_solid && !s.stuck)) return;
    s.in_solid = false;
    coll::Trace tr;
    box_trace(w, p, s.pos, s.pos, &tr);
    s.stuck = tr.start_solid;
    for (int i = 0; s.stuck && i < 27; ++i) {
        const float* n = kNudge[s.nudge++ % 54];
        const float at[3] = {s.pos[0] + n[0], s.pos[1] + n[1], s.pos[2] + n[2]};
        box_trace(w, p, at, at, &tr);
        if (tr.start_solid) continue;
        copy3(s.pos, at);
        s.stuck = false;
    }
    if (!s.stuck) s.nudge = 0;
    s.check_in = s.stuck ? 0.05f : 1.f;
}

// Crouch: the ducked hull and view, timed as the SDK's (see Params).
void duck(State& s, bool want, float dt, const coll::World& w, const Params& p) {
    const float delta = p.hull_maxs[2] - p.duck_hull_height;
    Params stand = p, low = p;
    low.hull_maxs[2] = p.duck_hull_height;
    if (want) {
        if (s.ducked) { s.duck_amount = 1.f; return; }
        if (!s.on_ground) {
            // In the air: duck at once, lifting the feet as far as there is room (head stays).
            coll::Trace tr;
            const float up[3] = {s.pos[0], s.pos[1], s.pos[2] + delta};
            box_trace(w, low, s.pos, up, &tr);
            if (!tr.all_solid) copy3(s.pos, tr.end);
            s.ducked = true;
            s.duck_amount = 1.f;
            return;
        }
        s.duck_amount += p.time_to_duck > 0 ? dt / p.time_to_duck : 1.f;
        if (s.duck_amount >= 1.f) {
            s.duck_amount = 1.f;
            s.ducked = true;
        }
        return;
    }
    if (!s.ducked) {
        s.duck_amount -= p.time_to_unduck > 0 ? dt / p.time_to_unduck : 1.f;
        if (s.duck_amount < 0) s.duck_amount = 0;
        return;
    }
    // Standing up needs room for the standing hull (in the air, with the feet lowered).
    float at[3] = {s.pos[0], s.pos[1], s.on_ground ? s.pos[2] : s.pos[2] - delta};
    coll::Trace tr;
    box_trace(w, stand, at, at, &tr);
    if (tr.start_solid) {
        if (s.on_ground) return;
        at[2] = s.pos[2];  // in the air: try standing where the feet are
        box_trace(w, stand, at, at, &tr);
        if (tr.start_solid) return;
    }
    if (!s.on_ground) {
        copy3(s.pos, at);
        s.ducked = false;
        s.duck_amount = 0;
        return;
    }
    s.duck_amount -= p.time_to_unduck > 0 ? dt / p.time_to_unduck : 1.f;
    if (s.duck_amount <= 0) {
        s.duck_amount = 0;
        s.ducked = false;
    }
}

// v0.62.8 may the face `n` (the way it looks) of ladder L be climbed? [Bin] server.dll
// CTerrorGameMovement's ladder test (0x102d2f00): an entity normal that points straight up allows
// every side; otherwise both are levelled and must agree to a dot of 0.9.
bool ladder_face(const Ladder& L, const float n[3]) {
    if (L.normal[2] >= 1.f || n[2] >= 1.f) return true;
    const float la = sqrtf(L.normal[0] * L.normal[0] + L.normal[1] * L.normal[1]), lb = sqrtf(n[0] * n[0] + n[1] * n[1]);
    if (la < 1e-4f || lb < 1e-4f) return false;
    return (L.normal[0] * n[0] + L.normal[1] * n[1]) / (la * lb) >= 0.9f;
}

// The ladder met within `reach` along `dir`, and the face of it.
bool find_ladder(const State& s, const Ladder& L, const float dir[3], float reach, const coll::World& w, const Params& p, float n[3]) {
    float at[3], f;
    if (!ladder_within(s.pos, L, dir, reach, w, p, p.hull_maxs, at, n, &f)) return false;
    if (L.brush < 0) return true;
    // v0.66.0 nothing before it.
    const float to[3] = {s.pos[0] + dir[0] * reach, s.pos[1] + dir[1] * reach, s.pos[2] + dir[2] * reach};
    coll::Trace first;
    w.trace(s.pos, to, p.hull_mins, p.hull_maxs, p.mask, &first);
    return first.brush == L.brush || first.fraction >= f;
}

// Ladders. [SDK] CGameMovement::LadderMove as L4D2 has it ([Bin] server.dll 0x100fba20): a
// survivor moving towards a ladder within 2 units climbs it (from the ground only when facing it,
// z_min_ladder_mount_dot 0.5); once on, the ladder holds while it is within 10 units behind its
// face. Returns true if this step was a ladder move.
bool ladder_move(State& s, const Input& in, float dt, const coll::World& w, const Params& p) {
    if (!in.ladders || in.ladder_count <= 0) { s.ladder = -1; return false; }
    const float yr = in.yaw_deg * 3.14159265f / 180.f, pr = in.pitch_deg * 3.14159265f / 180.f;
    // [SDK] the view's forward includes the pitch; right is level.
    const float fwd[3] = {cosf(pr) * cosf(yr), cosf(pr) * sinf(yr), -sinf(pr)};
    const float rgt[3] = {sinf(yr), -cosf(yr), 0};
    const float fm = in.forward * p.climb_speed, sm = in.right * p.climb_speed;
    const bool was_on = s.ladder >= 0;
    float dir[3];
    if (was_on) {
        for (int k = 0; k < 3; ++k) dir[k] = -s.ladder_normal[k];
    } else {
        if (fm == 0 && sm == 0) { s.ladder = -1; return false; }
        for (int k = 0; k < 3; ++k) dir[k] = fwd[k] * fm + rgt[k] * sm;
        const float len = sqrtf(dot3(dir, dir));
        if (len < 1e-4f) return false;
        for (float& c : dir) c /= len;
    }
    int found = -1;
    float n[3] = {0, 0, 0};
    for (int i = -1; i < in.ladder_count && found < 0; ++i) {  // the one it is on first
        const int k = i < 0 ? s.ladder : i;
        if (k < 0 || k >= in.ladder_count || !(p.infected ? in.ladders[k].theirs : in.ladders[k].climb)) continue;
        if (!find_ladder(s, in.ladders[k], dir, was_on ? 10.f : 2.f, w, p, n)) continue;
        if (!was_on) {
            if (dot3(dir, n) >= 0) continue;  // moving away from that side
            const float nl = sqrtf(n[0] * n[0] + n[1] * n[1]);
            if (s.on_ground && (fabsf(fwd[2]) >= 1.f || nl < 1e-4f || -(cosf(yr) * n[0] + sinf(yr) * n[1]) / nl < 0.5f)) continue;
        }
        found = k;
    }
    s.ladder = found;
    if (found < 0) return false;
    copy3(s.ladder_normal, n);
    bool floor = s.on_ground;
    s.on_ground = false;
    if (in.jump) {  // [SDK] push off the ladder
        for (int k = 0; k < 3; ++k) s.vel[k] = n[k] * p.ladder_jump_speed;
        s.ladder = -1;
        return true;
    }
    if (!floor) {
        coll::Trace tr;
        const float down[3] = {s.pos[0], s.pos[1], s.pos[2] - 2.f};
        box_trace(w, p, s.pos, down, &tr);
        floor = tr.fraction < 1.f && tr.normal[2] >= p.walkable_normal_z;
    }
    float perp[3] = {-n[1], n[0], 0};  // up x n
    const float pl = sqrtf(dot3(perp, perp));
    if (pl > 1e-4f)
        for (float& c : perp) c /= pl;
    const float climb[3] = {n[1] * perp[2] - n[2] * perp[1], n[2] * perp[0] - n[0] * perp[2], n[0] * perp[1] - n[1] * perp[0]};
    // [Bin] ladder_autocenter: unless looking along the wall (or climbing sideways, over twice as much
    // as forward), the survivor goes straight up or down its middle. v0.66.0 On a wide one too (0x100fc0e9:
    // only the infected need it narrower than three hull widths). A brush of the world has no middle to go
    // to; another entity's is the middle of all of it.
    const Ladder& L = in.ladders[found];
    const int whole = L.brush < 0 ? static_cast<int>(L.model) : w.brush_model(static_cast<uint32_t>(L.brush));
    float mn[3] = {s.pos[0], s.pos[1], 0}, mx[3] = {s.pos[0], s.pos[1], 0};
    if (whole >= 0) w.model_bounds(static_cast<uint32_t>(whole), mn, mx);
    const float nl = sqrtf(n[0] * n[0] + n[1] * n[1]);
    const float facing = nl > 1e-4f ? -(cosf(yr) * n[0] + sinf(yr) * n[1]) / nl : 0.f;
    const bool along = fabsf(facing) < 0.5f && fabsf(fwd[2]) < 1.f;
    const bool sideways = fm == 0 ? sm != 0 : fabsf(sm / fm) > 2.f;
    float v[3];
    if (fm == 0 && sm == 0) {
        for (float& c : s.vel) c = 0;  // it holds on
        return true;
    }
    if (!along && !sideways) {
        for (int k = 0; k < 3; ++k) v[k] = fwd[k] * fm;
        // [Bin] ladder_horizon -0.3: up unless looking further down than that; backing, reversed.
        const float look = (fm > 0 ? 1.f : -1.f) * dot3(climb, fwd);
        const float way = (look > (fm >= 0 ? -0.3f : 0.3f) ? 1.f : -1.f) * fabsf(fm);
        for (int k = 0; k < 3; ++k) s.vel[k] = climb[k] * way;
        const float off[3] = {(mn[0] + mx[0]) * 0.5f - s.pos[0], (mn[1] + mx[1]) * 0.5f - s.pos[1], 0};
        const float lat = dot3(off, perp);
        for (int k = 0; k < 3; ++k) s.vel[k] += perp[k] * lat;
    } else {
        // [SDK] the wanted velocity, split against the ladder's face: the part along the face is
        // kept, and the part into the face turns into climbing along it.
        for (int k = 0; k < 3; ++k) v[k] = fwd[k] * fm + rgt[k] * sm;
        const float into = dot3(v, n);
        for (int k = 0; k < 3; ++k) s.vel[k] = v[k] - n[k] * into - into * climb[k];
    }
    // [SDK] standing on the floor and backing away: step off the ladder (MAX_CLIMB_SPEED 200).
    if (floor && dot3(v, n) > 0)
        for (int k = 0; k < 3; ++k) s.vel[k] += n[k] * 200.f;
    slide_move(s, dt, w, p);
    return true;
}

}  // namespace

void ladder_bounds(const coll::World& w, const Ladder& L, float mn[3], float mx[3]) {
    if (L.brush >= 0) w.brush_bounds(static_cast<uint32_t>(L.brush), mn, mx);
    else w.model_bounds(L.model, mn, mx);
}

bool ladder_within(const float from[3], const Ladder& L, const float dir[3], float reach, const coll::World& w, const Params& p, const float hmax[3],
                   float at[3], float face[3], float* fraction) {
    const float to[3] = {from[0] + dir[0] * reach, from[1] + dir[1] * reach, from[2] + dir[2] * reach};
    coll::Trace tr;
    if (L.brush >= 0) w.trace_one(static_cast<uint32_t>(L.brush), from, to, p.hull_mins, hmax, &tr);
    else w.trace_model(L.model, from, to, p.hull_mins, hmax, &tr);
    if (tr.start_solid || tr.fraction >= 1.f || fabsf(tr.normal[2]) > 0.95f) return false;
    if (L.brush >= 0 ? !p.infected && w.side_for_infected(static_cast<uint32_t>(L.brush), tr.normal) : !ladder_face(L, tr.normal)) return false;
    copy3(at, tr.end);
    copy3(face, tr.normal);
    *fraction = tr.fraction;
    return true;
}

float hull_height(const State& s, const Params& p) { return s.ducked ? p.duck_hull_height : p.hull_maxs[2]; }

float eye_height(const State& s, const Params& p) {
    // [SDK] the view moves along a smooth curve while ducking.
    const float t = s.duck_amount < 0 ? 0.f : s.duck_amount > 1 ? 1.f : s.duck_amount;
    const float k = t * t * (3.f - 2.f * t);
    const float stand = p.eye_height, low = p.duck_eye_height;
    return stand + (low - stand) * k;
}

void spawn(State& s, const float feet[3], const coll::World& w, const Params& p) {
    s = State();
    copy3(s.pos, feet);
    // Nudge up out of overlap in small steps.
    for (float dz = 0; dz <= p.step_height; dz += 1.f) {
        const float at[3] = {feet[0], feet[1], feet[2] + dz};
        coll::Trace tr;
        box_trace(w, p, at, at, &tr);
        if (!tr.start_solid) {
            copy3(s.pos, at);
            break;
        }
    }
    categorize(s, w, p);
}

void go_to(State& s, const float feet[3], const coll::World& w, const Params& p) {
    step_move(s, feet, 1.f, w, p);
    s.vel[0] = s.vel[1] = s.vel[2] = 0;
}

void push(State& s, const float v[3]) {
    for (int a = 0; a < 3; ++a) s.base[a] = v[a] + (s.based ? s.base[a] : 0.f);
    s.based = true;
    if (s.base[2] > 0 && s.on_ground) {
        s.on_ground = false;
        s.pos[2] += 1.f;
    }
}

void update(State& s, const Input& in, float dt, const coll::World& w, const Params& given) {
    if (dt <= 0) return;
    if (dt > 0.05f) dt = 0.05f;  // keep steps small after a hitch
    s.touched = -1;
    if (!s.based && dot3(s.base, s.base) > 0) {  // v0.66.0 [SDK] CheckMovingGround
        add_base(s, 1.f + dt * 0.5f);
        s.base[0] = s.base[1] = s.base[2] = 0;
    }
    s.based = false;
    Params params = given;
    params.near_count = 0;
    const float reach = 48.f + (fabsf(s.vel[0]) + fabsf(s.vel[1]) + fabsf(s.vel[2]) + 450.f) * dt;
    for (int i = 0; i < in.ladder_count && params.near_count < 8; ++i) {
        if (in.ladders[i].brush >= 0) continue;
        float mn[3], mx[3];
        w.model_bounds(in.ladders[i].model, mn, mx);
        if (s.pos[0] + reach < mn[0] || s.pos[0] - reach > mx[0] || s.pos[1] + reach < mn[1] || s.pos[1] - reach > mx[1] ||
            s.pos[2] + reach + 72.f < mn[2] || s.pos[2] - reach > mx[2])
            continue;
        params.near[params.near_count++] = &in.ladders[i];
    }
    // Crouch first (not while on a ladder), then move with the hull it leaves.
    const bool low = in.duck || s.auto_duck_for > 0;  // v0.66.3
    s.auto_duck_for = fmaxf(s.auto_duck_for - dt, 0.f);
    if (s.ladder < 0 || !low) {
        categorize(s, w, params);
        duck(s, low && s.ladder < 0, dt, w, params);
    }
    Params p = params;
    p.hull_maxs[2] = hull_height(s, params);
    if (ladder_move(s, in, dt, w, p)) return;

    check_stuck(s, dt, w, p);
    categorize(s, w, p);

    // Wish direction from the stick, horizontal only.
    const float yr = in.yaw_deg * 3.14159265f / 180.f;
    const float fwd[3] = {cosf(yr), sinf(yr), 0};
    const float rgt[3] = {sinf(yr), -cosf(yr), 0};
    float wish[3] = {fwd[0] * in.forward + rgt[0] * in.right, fwd[1] * in.forward + rgt[1] * in.right, 0};
    float wishspeed = sqrtf(wish[0] * wish[0] + wish[1] * wish[1]);
    if (wishspeed > 1e-4f) { wish[0] /= wishspeed; wish[1] /= wishspeed; }
    if (wishspeed > 1.f) wishspeed = 1.f;
    wishspeed *= p.max_speed;

    if (s.on_ground) {
        if (in.jump) {
            s.vel[2] = p.jump_speed;
            s.on_ground = false;
        } else {
            s.vel[2] = 0;
            s.base[2] = 0;
            friction(s, dt, p);
            accelerate(s, wish, wishspeed, p.accelerate, dt);
            const float gain = dt < kTick ? p.accelerate * wishspeed * (kTick - dt) : 0.f;
            const float more[3] = {wish[0] * gain, wish[1] * gain, 0.f};
            walk_move(s, more, dt, w, p, in.auto_duck);
            categorize(s, w, p);
            return;
        }
    }
    // Air: limited control, gravity (half before and half after the move, as Source does).
    accelerate(s, wish, wishspeed < p.air_wish_cap ? wishspeed : p.air_wish_cap, p.air_accelerate, dt);
    s.vel[2] -= p.gravity * dt * 0.5f;
    s.vel[2] += s.base[2] * dt;  // v0.66.0 [SDK] StartGravity: a push upwards works like gravity
    s.base[2] = 0;
    add_base(s, 1.f);
    slide_move(s, dt, w, p);
    add_base(s, -1.f);
    s.vel[2] -= p.gravity * dt * 0.5f;
    categorize(s, w, p);
    if (s.on_ground && s.vel[2] < 0) s.vel[2] = 0;
}

}  // namespace move

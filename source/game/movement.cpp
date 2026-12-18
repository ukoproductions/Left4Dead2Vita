#include "movement.h"

#include <math.h>

namespace move {

namespace {

inline float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline void copy3(float d[3], const float s[3]) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; }

void box_trace(const coll::World& w, const Params& p, const float a[3], const float b[3], coll::Trace* tr) {
    w.trace(a, b, p.hull_mins, p.hull_maxs, p.mask, tr);
    for (int i = 0; i < p.near_count; ++i) {  // v0.62.8 the ladders stop it too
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

void categorize(State& s, const coll::World& w, const Params& p) {
    // Moving up fast (jumping) is never "on ground"; v0.62.8 [SDK] nor is climbing up a ladder.
    s.ground_model = -1;
    if (s.vel[2] > 140.f || (s.ladder >= 0 && s.vel[2] > 0)) { s.on_ground = false; return; }
    const float down[3] = {s.pos[0], s.pos[1], s.pos[2] - 2.f};
    coll::Trace tr;
    box_trace(w, p, s.pos, down, &tr);
    if (tr.fraction < 1.f && tr.normal[2] >= p.walkable_normal_z) {
        s.on_ground = true;
        copy3(s.ground_normal, tr.normal);
        s.ground_model = tr.model;
        if (!tr.start_solid) copy3(s.pos, tr.end);  // stick to the ground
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

// Ground move with stair stepping: compare a plain slide with "step up, slide, step down"
// and keep whichever went further horizontally (as Source does).
void ground_move(State& s, float dt, const coll::World& w, const Params& p) {
    State plain = s;
    slide_move(plain, dt, w, p);

    State stepped = s;
    coll::Trace tr;
    const float up[3] = {s.pos[0], s.pos[1], s.pos[2] + p.step_height};
    box_trace(w, p, s.pos, up, &tr);
    if (!tr.all_solid) {
        copy3(stepped.pos, tr.end);
        slide_move(stepped, dt, w, p);
        const float down[3] = {stepped.pos[0], stepped.pos[1], stepped.pos[2] - p.step_height - 0.5f};
        box_trace(w, p, stepped.pos, down, &tr);
        const bool landed = tr.fraction < 1.f && tr.normal[2] >= p.walkable_normal_z && !tr.all_solid;
        copy3(stepped.pos, tr.end);
        const float dp = (plain.pos[0] - s.pos[0]) * (plain.pos[0] - s.pos[0]) + (plain.pos[1] - s.pos[1]) * (plain.pos[1] - s.pos[1]);
        const float ds = (stepped.pos[0] - s.pos[0]) * (stepped.pos[0] - s.pos[0]) + (stepped.pos[1] - s.pos[1]) * (stepped.pos[1] - s.pos[1]);
        if (landed && ds > dp + 0.01f) {
            stepped.vel[2] = plain.vel[2];
            s = stepped;
            return;
        }
    }
    s = plain;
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
    const float to[3] = {s.pos[0] + dir[0] * reach, s.pos[1] + dir[1] * reach, s.pos[2] + dir[2] * reach};
    coll::Trace tr;
    w.trace_model(L.model, s.pos, to, p.hull_mins, p.hull_maxs, &tr);
    if (tr.start_solid || tr.fraction >= 1.f || fabsf(tr.normal[2]) > 0.95f || !ladder_face(L, tr.normal)) return false;
    copy3(n, tr.normal);
    return true;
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
        if (k < 0 || k >= in.ladder_count || !in.ladders[k].climb) continue;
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
    // [Bin] ladder_autocenter: on a ladder narrower than three hull widths, unless looking along
    // the wall (or climbing sideways, over twice as much as forward), the survivor goes straight
    // up or down its middle.
    const Ladder& L = in.ladders[found];
    float mn[3], mx[3];
    w.model_bounds(L.model, mn, mx);
    const float nl = sqrtf(n[0] * n[0] + n[1] * n[1]);
    const float facing = nl > 1e-4f ? -(cosf(yr) * n[0] + sinf(yr) * n[1]) / nl : 0.f;
    const float width = L.normal[0] == 0.f ? mx[0] - mn[0] : mx[1] - mn[1];
    const bool along = fabsf(facing) < 0.5f && fabsf(fwd[2]) < 1.f;
    const bool sideways = fm == 0 ? sm != 0 : fabsf(sm / fm) > 2.f;
    float v[3];
    if (fm == 0 && sm == 0) {
        for (float& c : s.vel) c = 0;  // it holds on
        return true;
    }
    if (!along && !sideways && p.hull_maxs[1] * 3.f > width) {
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

void update(State& s, const Input& in, float dt, const coll::World& w, const Params& given) {
    if (dt <= 0) return;
    if (dt > 0.05f) dt = 0.05f;  // keep steps small after a hitch
    Params params = given;
    params.near_count = 0;
    const float reach = 48.f + (fabsf(s.vel[0]) + fabsf(s.vel[1]) + fabsf(s.vel[2]) + 450.f) * dt;
    for (int i = 0; i < in.ladder_count && params.near_count < 8; ++i) {
        float mn[3], mx[3];
        w.model_bounds(in.ladders[i].model, mn, mx);
        if (s.pos[0] + reach < mn[0] || s.pos[0] - reach > mx[0] || s.pos[1] + reach < mn[1] || s.pos[1] - reach > mx[1] ||
            s.pos[2] + reach + 72.f < mn[2] || s.pos[2] - reach > mx[2])
            continue;
        params.near[params.near_count++] = &in.ladders[i];
    }
    // Crouch first (not while on a ladder), then move with the hull it leaves.
    if (s.ladder < 0 || !in.duck) {
        categorize(s, w, params);
        duck(s, in.duck && s.ladder < 0, dt, w, params);
    }
    Params p = params;
    p.hull_maxs[2] = hull_height(s, params);
    if (ladder_move(s, in, dt, w, p)) return;

    // Stuck check: if we start inside something, try to pop up (e.g. after a map edit).
    {
        coll::Trace tr;
        box_trace(w, p, s.pos, s.pos, &tr);
        s.stuck = tr.start_solid;
        if (s.stuck) {
            for (float dz = 1; dz <= p.step_height; dz += 1.f) {
                const float at[3] = {s.pos[0], s.pos[1], s.pos[2] + dz};
                box_trace(w, p, at, at, &tr);
                if (!tr.start_solid) { copy3(s.pos, at); s.stuck = false; break; }
            }
        }
    }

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
            friction(s, dt, p);
            accelerate(s, wish, wishspeed, p.accelerate, dt);
            ground_move(s, dt, w, p);
            categorize(s, w, p);
            return;
        }
    }
    // Air: limited control, gravity (half before and half after the move, as Source does).
    accelerate(s, wish, wishspeed < p.air_wish_cap ? wishspeed : p.air_wish_cap, p.air_accelerate, dt);
    s.vel[2] -= p.gravity * dt * 0.5f;
    slide_move(s, dt, w, p);
    s.vel[2] -= p.gravity * dt * 0.5f;
    categorize(s, w, p);
    if (s.on_ground && s.vel[2] < 0) s.vel[2] = 0;
}

}  // namespace move

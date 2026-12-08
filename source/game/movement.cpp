#include "movement.h"

#include <math.h>

namespace move {

namespace {

inline float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline void copy3(float d[3], const float s[3]) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; }

void box_trace(const coll::World& w, const Params& p, const float a[3], const float b[3], coll::Trace* tr) {
    w.trace(a, b, p.hull_mins, p.hull_maxs, p.mask, tr);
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
    // Moving up fast (jumping) is never "on ground".
    s.ground_model = -1;
    if (s.vel[2] > 140.f) { s.on_ground = false; return; }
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

// Ladders. [SDK] CGameMovement::LadderMove, with the map's func_simpleladder volumes in place
// of CONTENTS_LADDER brushes: a survivor moving towards a ladder whose volume its hull reaches
// (2 units ahead, the SDK's trace length) climbs it; while climbing, the ladder holds as long
// as the hull reaches it towards its face. Returns true if this step was a ladder move.
bool ladder_move(State& s, const Input& in, float dt, const coll::World& w, const Params& p) {
    if (!in.ladders || in.ladder_count <= 0) { s.ladder = -1; return false; }
    const float yr = in.yaw_deg * 3.14159265f / 180.f, pr = in.pitch_deg * 3.14159265f / 180.f;
    // [SDK] the view's forward includes the pitch; right is level.
    const float fwd[3] = {cosf(pr) * cosf(yr), cosf(pr) * sinf(yr), -sinf(pr)};
    const float rgt[3] = {sinf(yr), -cosf(yr), 0};
    const float fm = in.forward * p.climb_speed, sm = in.right * p.climb_speed;
    int found = -1;
    for (int pass = 0; pass < 2 && found < 0; ++pass) {
        for (int i = 0; i < in.ladder_count && found < 0; ++i) {
            const Ladder& L = in.ladders[i];
            float dir[3];
            if (pass == 0) {  // already on this one: towards its face
                if (i != s.ladder) continue;
                for (int k = 0; k < 3; ++k) dir[k] = -L.normal[k];
            } else {  // getting on: only when moving towards it
                if (i == s.ladder || (fm == 0 && sm == 0)) continue;
                for (int k = 0; k < 3; ++k) dir[k] = fwd[k] * fm + rgt[k] * sm;
                const float len = sqrtf(dot3(dir, dir));
                if (len < 1e-4f) continue;
                for (float& c : dir) c /= len;
                if (dot3(dir, L.normal) >= 0) continue;
            }
            const float at[3] = {s.pos[0] + dir[0] * 2.f, s.pos[1] + dir[1] * 2.f, s.pos[2] + dir[2] * 2.f};
            if (w.box_in_model(L.model, at, p.hull_mins, p.hull_maxs)) found = i;
        }
    }
    s.ladder = found;
    if (found < 0) return false;
    const float* n = in.ladders[found].normal;
    s.on_ground = false;
    if (in.jump) {  // [SDK] push off the ladder
        for (int k = 0; k < 3; ++k) s.vel[k] = n[k] * p.ladder_jump_speed;
        s.ladder = -1;
        return true;
    }
    // [SDK] the wanted velocity, split against the ladder's face: the part along the face is
    // kept, and the part into the face turns into climbing along it.
    float v[3];
    for (int k = 0; k < 3; ++k) v[k] = fwd[k] * fm + rgt[k] * sm;
    const float up[3] = {0, 0, 1};
    float perp[3] = {up[1] * n[2] - up[2] * n[1], up[2] * n[0] - up[0] * n[2], up[0] * n[1] - up[1] * n[0]};
    const float pl = sqrtf(dot3(perp, perp));
    if (pl > 1e-4f)
        for (float& c : perp) c /= pl;
    const float into = dot3(v, n);
    float lateral[3];
    for (int k = 0; k < 3; ++k) lateral[k] = v[k] - n[k] * into;
    const float climb[3] = {n[1] * perp[2] - n[2] * perp[1], n[2] * perp[0] - n[0] * perp[2], n[0] * perp[1] - n[1] * perp[0]};
    for (int k = 0; k < 3; ++k) s.vel[k] = lateral[k] - into * climb[k];
    // [SDK] standing on the floor and backing away: step off the ladder.
    coll::Trace tr;
    const float down[3] = {s.pos[0], s.pos[1], s.pos[2] - 2.f};
    box_trace(w, p, s.pos, down, &tr);
    if (tr.fraction < 1.f && tr.normal[2] >= p.walkable_normal_z && into > 0)
        for (int k = 0; k < 3; ++k) s.vel[k] += n[k] * p.climb_speed;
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

void update(State& s, const Input& in, float dt, const coll::World& w, const Params& params) {
    if (dt <= 0) return;
    if (dt > 0.05f) dt = 0.05f;  // keep steps small after a hitch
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

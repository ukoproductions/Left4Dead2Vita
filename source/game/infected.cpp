#include "infected.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace infected {
namespace {

constexpr float kPi = 3.14159265f;

// Activity names per state (spec section 4/5), tried in order: commons' ACT_TERROR_* first,
// then the generic ACT_* the hunter uses.
const char* const kIdle[] = {"ACT_TERROR_IDLE_NEUTRAL", "ACT_IDLE", nullptr};
const char* const kWander[] = {"ACT_TERROR_WALK_NEUTRAL", "ACT_WALK", nullptr};
const char* const kShamble[] = {"ACT_TERROR_SHAMBLE", nullptr};
const char* const kSit[] = {"ACT_TERROR_SIT_IDLE", nullptr};
const char* const kLie[] = {"ACT_TERROR_LIE_IDLE", nullptr};
const char* const kReactStand[] = {"ACT_TERROR_NEUTRAL_TO_ALERT", "ACT_TERROR_IDLE_ACQUIRE", nullptr};
const char* const kReactSit[] = {"ACT_TERROR_SIT_TO_STAND_ALERT", nullptr};
const char* const kReactLie[] = {"ACT_TERROR_LIE_TO_STAND_ALERT", nullptr};
const char* const kChase[] = {"ACT_TERROR_RUN_INTENSE", "ACT_RUN", nullptr};
const char* const kAttack[] = {"ACT_TERROR_ATTACK_CONTINUOUSLY", nullptr};  // punching, full body
// [Data] Punching a survivor on the ground: anim_common's AttackIncap_01/_03 carry this activity
// ([Bin] the server registers it next to z_attack_incapacitated_damage).
const char* const kAttackLow[] = {"ACT_TERROR_ATTACK_LOW_CONTINUOUSLY", "ACT_TERROR_ATTACK_CONTINUOUSLY", nullptr};
// The swipe while running, and the hunter's claw: gesture wrappers (all-zero bone weights, the
// motion in their layers), played in the animator's gesture slot over the base activity.
const char* const kSwipe = "ACT_TERROR_ATTACK";
const char* const kLostStart[] = {"ACT_TERROR_UNABLE_TO_REACH_TARGET", nullptr};
const char* const kLost[] = {"ACT_TERROR_IDLE_ALERT", "ACT_IDLE", nullptr};
const char* const kLandHard[] = {"ACT_TERROR_JUMP_LANDING_HARD", "ACT_TERROR_JUMP_LANDING", nullptr};
// Task 19 [Data]: anim_common's death and shove clips (the game mostly ragdolls; we play these).
const char* const kDieStand[] = {"ACT_TERROR_DIE_FROM_STAND", "ACT_DIESIMPLE", nullptr};
const char* const kDieRunning[] = {"ACT_TERROR_DIE_WHILE_RUNNING", "ACT_TERROR_DIE_FROM_STAND", "ACT_DIESIMPLE", nullptr};
const char* const kShovedBack[] = {"ACT_TERROR_SHOVED_BACKWARD", nullptr};
const char* const kShovedFwd[] = {"ACT_TERROR_SHOVED_FORWARD", "ACT_TERROR_SHOVED_BACKWARD", nullptr};
const char* const kShovedLeft[] = {"ACT_TERROR_SHOVED_LEFTWARD", "ACT_TERROR_SHOVED_BACKWARD", nullptr};
const char* const kShovedRight[] = {"ACT_TERROR_SHOVED_RIGHTWARD", "ACT_TERROR_SHOVED_BACKWARD", nullptr};

// A full-body punch clip (commons), as opposed to the hunter's claw gesture over an idle.
bool punching(const Agent* a) { return strcmp(a->activity, kAttack[0]) == 0 || strcmp(a->activity, kAttackLow[0]) == 0; }

float frand(uint32_t* rng) { return static_cast<float>(anim::next_random(rng) >> 8) / 16777216.f; }

float wrap180(float a) {
    a = fmodf(a + 180.f, 360.f);
    if (a < 0) a += 360.f;
    return a - 180.f;
}

float dist2d(const float a[3], const float b[3]) { return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1])); }

float yaw_to(const float from[3], const float to[3]) { return atan2f(to[1] - from[1], to[0] - from[0]) * 180.f / kPi; }

// Plays a weighted sequence of the first activity of `names` the model has.
bool play_first(Agent* a, const char* const* names) {
    for (int i = 0; names[i]; ++i) {
        const anim::SeqRef s = anim::select_weighted(*a->rig, names[i], &a->rng);
        if (!s.valid()) continue;
        a->anim.play(s);
        a->activity = names[i];
        return true;
    }
    return false;
}

bool has_any(const Agent* a, const char* const* names) {
    for (int i = 0; names[i]; ++i)
        if (anim::count_activity(*a->rig, names[i]) > 0) return true;
    return false;
}

void clear_path(Agent* a) {
    a->path.count = 0;
    a->path_next = 0;
}

void enter(Agent* a, State s, const Tuning& t);

// [Bin] InfectedAlert: the time from noticing to attacking grows with distance, from
// acquire_near_time at acquire_near_range to acquire_far_time at acquire_far_range, times a
// random factor 1 +- acquire_variance.
float acquire_time(Agent* a, float d, const Tuning& t) {
    float k = (d - t.acquire_near_range) / (t.acquire_far_range - t.acquire_near_range);
    k = k < 0 ? 0 : k > 1 ? 1 : k;
    const float base = t.acquire_near_time + k * (t.acquire_far_time - t.acquire_near_time);
    return base * (1.f - t.acquire_variance + 2.f * t.acquire_variance * frand(&a->rng));
}

// The pose the agent is reacting from decides the get-up clip.
void enter_react(Agent* a, float d, const Tuning& t) {
    const State from = a->state;
    const char* const* names = from == State::Sit ? kReactSit : from == State::Lie ? kReactLie : kReactStand;
    a->reacted_from = from;
    if (!play_first(a, names) && !play_first(a, kLost)) {  // e.g. the hunter: no reaction clips
        enter(a, State::Chase, t);
        return;
    }
    a->timer = acquire_time(a, d, t);
    a->state = State::React;
}

void enter(Agent* a, State s, const Tuning& t) {
    switch (s) {
        case State::Idle:
            if (!play_first(a, kIdle)) return;
            a->timer = 4.f + 8.f * frand(&a->rng);
            break;
        case State::Wander:
            if (!play_first(a, kWander)) return enter(a, State::Idle, t);
            a->timer = 15.f;
            clear_path(a);
            a->repath_in = 0;
            break;
        case State::Shamble:
            if (!play_first(a, kShamble)) return enter(a, State::Wander, t);
            break;
        case State::Sit:
            if (!play_first(a, kSit)) return enter(a, State::Idle, t);
            break;
        case State::Lie:
            if (!play_first(a, kLie)) return enter(a, State::Idle, t);
            break;
        case State::React:
            return enter_react(a, 0.f, t);
        case State::Chase:
            if (!play_first(a, kChase) && !play_first(a, kWander)) return enter(a, State::Idle, t);
            a->attack_in = 0;
            clear_path(a);
            a->repath_in = 0;
            a->no_path_for = 0;
            break;
        case State::Attack:
            // Commons punch with a looping full-body clip; the hunter has none and claws with its
            // gesture over an alert idle.
            if (!play_first(a, a->victim_down ? kAttackLow : kAttack) && !play_first(a, kLost)) return enter(a, State::Chase, t);
            clear_path(a);
            break;
        case State::Lost:
            if (!play_first(a, kLostStart) && !play_first(a, kLost)) return enter(a, State::Idle, t);
            a->timer = t.lost_for;
            a->repath_in = 1.f;
            break;
        case State::Land:
            if (!play_first(a, kLandHard)) return;  // no clip: just carry on
            break;
        case State::Climb:
        case State::Shoved:
        case State::Dead:
            return;  // only through start_climb / shove / damage
        case State::kCount:
            return;
    }
    a->state = s;
}

void turn_toward(Agent* a, float target_deg, float rate, float dt) {
    const float d = wrap180(target_deg - a->yaw_deg), step = rate * dt;
    a->yaw_deg = wrap180(a->yaw_deg + (d > step ? step : d < -step ? -step : d));
}

// Horizontal move by (dx, dy) with the hull (bottom raised by the step height), sliding along
// what it hits once. Returns the fraction of the wanted distance actually moved, or -1 if the
// hull starts inside something.
float move_flat(Agent* a, float dx, float dy, const coll::World& w, const Tuning& t) {
    const float mins[3] = {-t.hull_radius, -t.hull_radius, t.step_height}, maxs[3] = {t.hull_radius, t.hull_radius, t.hull_height};
    const float want = sqrtf(dx * dx + dy * dy);
    if (want <= 0) return 1.f;
    float moved = 0;
    for (int pass = 0; pass < 2; ++pass) {
        const float to[3] = {a->pos[0] + dx, a->pos[1] + dy, a->pos[2]};
        coll::Trace tr;
        w.trace(a->pos, to, mins, maxs, kMaskNpcSolid, &tr);
        if (tr.start_solid) return pass == 0 ? -1.f : moved / want;
        a->pos[0] = tr.end[0];
        a->pos[1] = tr.end[1];
        moved += sqrtf(dx * dx + dy * dy) * tr.fraction;
        if (tr.fraction >= 1.f) break;
        // Slide: the rest of the move without the part into the plane.
        const float rx = dx * (1.f - tr.fraction), ry = dy * (1.f - tr.fraction);
        const float into = rx * tr.normal[0] + ry * tr.normal[1];
        dx = rx - tr.normal[0] * into;
        dy = ry - tr.normal[1] * into;
    }
    return moved / want;
}

// Ground snap or fall (gravity) after a horizontal move.
void settle(Agent* a, float dt, const coll::World& w, const Tuning& t) {
    const float zero[3] = {0, 0, 0};
    const float up[3] = {a->pos[0], a->pos[1], a->pos[2] + t.step_height};
    if (a->on_ground) {
        const float down[3] = {a->pos[0], a->pos[1], a->pos[2] - t.step_height};
        coll::Trace g;
        w.trace(up, down, zero, zero, kMaskNpcSolid, &g);
        if (!g.start_solid && g.fraction < 1.f) {
            a->pos[2] = g.end[2];
            return;
        }
        a->on_ground = false;  // walked off a ledge
        a->vz = 0;
        a->fall_from = a->pos[2];
    }
    a->vz -= t.gravity * dt;
    const float down[3] = {a->pos[0], a->pos[1], a->pos[2] + a->vz * dt};
    coll::Trace g;
    w.trace(up, down, zero, zero, kMaskNpcSolid, &g);
    if (!g.start_solid && g.fraction < 1.f) {
        a->pos[2] = g.end[2];
        a->on_ground = true;
        const float impact = -a->vz;
        a->vz = 0;
        // [Bin] landing clip when hitting the ground faster than land_speed.
        if (impact > t.land_speed && (a->state == State::Chase || a->state == State::Wander)) {
            a->after_land = a->state;
            enter(a, State::Land, t);
        }
    } else {
        a->pos[2] = down[2];
    }
}

// [Bin] Commons run at z_speed (times their own factor), the run cycle's playback rate matched
// to it; everything else moves at its clip's ground speed (the hunter's run, the walks).
float move_speed(Agent* a, const Tuning& t) {
    const float g = a->anim.ground_speed();
    if (a->state == State::Chase && strcmp(a->activity, kChase[0]) == 0 && g > 1.f) {
        const float v = t.run_speed * a->speed_scale;
        a->anim.set_rate(v / g);
        return v;
    }
    a->anim.set_rate(1.f);
    return g;
}

// [Ours] Getting round what is in front. NextBot steers around obstacles with side feelers
// ([SDK], nb_allow_avoiding); this is our simpler version:
//  1. a sidestep of a few units square to the heading, repeated each frame until the way
//     ahead is clear. It keeps to one side while that side is free (so it slides round an
//     obstacle rather than jittering), and turns back once after 1.5 s without getting
//     forward. This also centres an agent in a gap narrower than the nav mesh thinks.
//  2. failing that, headings 35, 70 and 100 degrees either side, the first that gets 60% of
//     the way being kept for a moment.
bool sidestep(Agent* a, float yaw_deg, float dt, const coll::World& w, const Tuning& t) {
    const float step = 4.f;
    if ((a->sidestep_for += dt) > 1.5f) {
        a->sidestep_for = 0;
        a->detour_side = static_cast<int8_t>(-a->detour_side);
    }
    for (int side = 0; side < 2; ++side) {
        const float sgn = side == 0 ? a->detour_side : -a->detour_side;
        const float hr = (yaw_deg + sgn * 90.f) * kPi / 180.f;
        float saved[3];
        memcpy(saved, a->pos, 12);
        if (move_flat(a, cosf(hr) * step, sinf(hr) * step, w, t) >= 0.5f) {
            if (sgn != a->detour_side) a->sidestep_for = 0;
            a->detour_side = static_cast<int8_t>(sgn);
            return true;
        }
        memcpy(a->pos, saved, 12);
    }
    return false;
}

bool detour(Agent* a, float yaw_deg, float dist, const coll::World& w, const Tuning& t) {
    static const float kAngles[] = {35.f, 70.f, 100.f};
    for (float ang : kAngles)
        for (int side = 0; side < 2; ++side) {
            const float sgn = side == 0 ? a->detour_side : -a->detour_side;
            const float h = yaw_deg + sgn * ang, hr = h * kPi / 180.f;
            float saved[3];
            memcpy(saved, a->pos, 12);
            if (move_flat(a, cosf(hr) * dist, sinf(hr) * dist, w, t) >= 0.6f) {
                a->detour_side = static_cast<int8_t>(sgn);
                a->detour_yaw = h;
                a->detour_for = t.detour_time;
                return true;
            }
            memcpy(a->pos, saved, 12);
        }
    return false;
}

// [Ours] The hull overlaps the world (e.g. after dropping beside something): moves to the
// nearest free spot within 32 units (rings of 16 directions), if any.
bool unstick(Agent* a, const coll::World& w, const Tuning& t) {
    const float r = t.hull_radius, mins[3] = {-r, -r, t.step_height}, maxs[3] = {r, r, t.hull_height};
    for (float d = 2.f; d <= 32.f; d += 2.f)
        for (int k = 0; k < 16; ++k) {
            const float ang = k * (2.f * kPi / 16.f);
            const float p[3] = {a->pos[0] + cosf(ang) * d, a->pos[1] + sinf(ang) * d, a->pos[2]};
            coll::Trace tr;
            w.trace(p, p, mins, maxs, kMaskNpcSolid, &tr);
            if (!tr.start_solid) {
                memcpy(a->pos, p, 12);
                return true;
            }
        }
    return false;
}

// Follows the path at the animation's ground speed. Returns false when the path is used up.
bool follow(Agent* a, float dt, float turn_rate, const Context& ctx, const Tuning& t) {
    while (a->path_next < a->path.count && dist2d(a->pos, a->path.pts[a->path_next]) < t.waypoint_reached &&
           a->path_next + 1 < a->path.count)
        ++a->path_next;
    if (a->path_next >= a->path.count) return false;
    const float* wp = a->path.pts[a->path_next];
    const bool detouring = a->detour_for > 0;
    if (detouring) a->detour_for -= dt;
    const float heading = detouring ? a->detour_yaw : yaw_to(a->pos, wp);
    turn_toward(a, heading, turn_rate, dt);
    const float speed = move_speed(a, t);
    // Moves along the facing (the run and walk clips cannot strafe); slower while turning hard.
    const float err = fabsf(wrap180(heading - a->yaw_deg));
    const float k = err > 90.f ? 0.f : cosf(err * kPi / 180.f);
    float d = speed * dt * k;
    const float left = dist2d(a->pos, wp);
    if (!detouring && a->path_next + 1 == a->path.count && d > left) d = left;
    const float yr = a->yaw_deg * kPi / 180.f;
    a->blocked = false;
    if (d > 0) {
        const float got = move_flat(a, cosf(yr) * d, sinf(yr) * d, *ctx.world, t);
        if (got < 0) {
            a->blocked = !unstick(a, *ctx.world, t);
        } else if (got < 0.25f) {
            // Head-on into something: step round it; blocked only if nothing gets anywhere.
            const float want = yaw_to(a->pos, wp);
            a->detour_for = 0;
            a->blocked = !sidestep(a, want, dt, *ctx.world, t) && !detour(a, want, speed * dt, *ctx.world, t);
        } else {
            a->sidestep_for = 0;
        }
    }
    return !(a->path_next + 1 == a->path.count && dist2d(a->pos, wp) < 4.f);
}

// Plans to `goal` (feet); with no navigation mesh, a straight line. `climbing`: connections up
// to max_climb may be used (chasing), and when the mesh has no way there at all but the goal is
// near, a straight line is tried (the goal may be on something the mesh does not cover).
bool plan(Agent* a, const float goal[3], const Context& ctx, const Tuning& t, bool climbing = false) {
    clear_path(a);
    if (ctx.nav && ctx.nav->ok()) {
        if (ctx.nav->find_path(a->pos, goal, t.step_height, t.hull_radius, &a->path, climbing ? t.max_climb : 0.f)) return true;
        if (!climbing || dist2d(a->pos, goal) > 600.f) return false;  // [Ours]
    }
    memcpy(a->path.pts[0], goal, 12);
    a->path.climb[0] = 0;
    a->path.count = 1;
    return true;
}

// [Ours] A ledge ahead along `yaw_deg`: an obstacle within climb_look_ahead whose top, just past
// its face, is more than a step and at most max_climb above the feet, with room for the hull on
// top and headroom to rise. `top` gets the standing spot on it.
bool find_ledge(const Agent* a, float yaw_deg, const coll::World& w, const Tuning& t, float top[3]) {
    const float r = t.hull_radius, yr = yaw_deg * kPi / 180.f, dx = cosf(yr), dy = sinf(yr);
    const float mins[3] = {-r, -r, t.step_height}, maxs[3] = {r, r, t.hull_height}, zero[3] = {0, 0, 0};
    const float ahead[3] = {a->pos[0] + dx * t.climb_look_ahead, a->pos[1] + dy * t.climb_look_ahead, a->pos[2]};
    coll::Trace face;
    w.trace(a->pos, ahead, mins, maxs, kMaskNpcSolid, &face);
    if (face.start_solid || face.fraction >= 1.f) return false;  // nothing in the way
    const float d = t.climb_look_ahead * face.fraction + 2.f * r + 2.f;
    const float hi[3] = {a->pos[0] + dx * d, a->pos[1] + dy * d, a->pos[2] + t.max_climb + 2.f};
    const float lo[3] = {hi[0], hi[1], a->pos[2] + t.step_height};
    coll::Trace down;
    w.trace(hi, lo, zero, zero, kMaskNpcSolid, &down);
    if (down.start_solid || down.fraction >= 1.f || down.normal[2] < 0.7f) return false;
    const float h = down.end[2] - a->pos[2];
    if (h <= t.step_height || h > t.max_climb) return false;
    const float room_min[3] = {-r, -r, 1.f};
    coll::Trace room;
    w.trace(down.end, down.end, room_min, maxs, kMaskNpcSolid, &room);
    if (room.start_solid) return false;
    const float up[3] = {a->pos[0], a->pos[1], a->pos[2] + h + 2.f};
    coll::Trace rise;
    w.trace(a->pos, up, mins, maxs, kMaskNpcSolid, &rise);
    if (rise.start_solid || rise.fraction < 1.f) return false;
    memcpy(top, down.end, 12);
    return true;
}

// Starts climbing onto `top`. [Data] The clip is the model's ACT_TERROR_CLIMB_<h>_FROM_STAND for
// the smallest h (in 12s, 24..168) at or above the ledge. Its root motion (rise, then forward)
// is followed, scaled to the real height and distance. Without clips (the hunter) a jump with
// a made-up path ([Ours]).
bool start_climb(Agent* a, const float top[3]) {
    const float h = top[2] - a->pos[2];
    int clip = static_cast<int>(ceilf(h / 12.f)) * 12;
    if (clip < 24) clip = 24;
    anim::SeqRef s;
    for (; clip <= 168 && !s.valid(); clip += 12) {
        char name[48];
        snprintf(name, sizeof name, "ACT_TERROR_CLIMB_%d_FROM_STAND", clip);
        s = anim::select_weighted(*a->rig, name, &a->rng);
        if (s.valid()) a->activity = "ACT_TERROR_CLIMB";
    }
    memcpy(a->climb_from, a->pos, 12);
    memcpy(a->climb_to, top, 12);
    a->yaw_deg = yaw_to(a->pos, top);
    a->climb_yaw = a->yaw_deg;
    a->climb_t = 0;
    a->anim.set_rate(1.f);
    a->anim.stop_gesture();
    float now[3], end[3];
    if (s.valid() && anim::root_motion(*a->rig, s, 0.f, now, end) && end[2] > 1.f) {
        a->anim.play(s);
        a->climb_synthetic = false;
        a->climb_scale_v = h / end[2];
        const float l = sqrtf(end[0] * end[0] + end[1] * end[1]), dist = dist2d(a->pos, top);
        float k = l > 1.f ? dist / l : 1.f;
        a->climb_scale_h = k < 0.3f ? 0.3f : k > 2.f ? 2.f : k;
    } else {
        static const char* const kJump[] = {"ACT_JUMP", "ACT_RUN", nullptr};
        if (!play_first(a, kJump)) return false;
        a->climb_synthetic = true;
        a->climb_len = 0.35f + h / 400.f;
    }
    a->state = State::Climb;
    a->on_ground = false;
    a->vz = 0;
    return true;
}

// Places a climbing agent along its climb; true when it is done.
bool climb_step(Agent* a, float dt) {
    if (a->climb_synthetic) {
        a->climb_t += dt;
        const float f = a->climb_t / a->climb_len, h = a->climb_to[2] - a->climb_from[2];
        const float rise = f / 0.6f > 1.f ? 1.f : f / 0.6f, along = f < 0.4f ? 0.f : (f - 0.4f) / 0.6f > 1.f ? 1.f : (f - 0.4f) / 0.6f;
        for (int k = 0; k < 2; ++k) a->pos[k] = a->climb_from[k] + (a->climb_to[k] - a->climb_from[k]) * along;
        a->pos[2] = a->climb_from[2] + (h + 4.f) * rise * (2.f - rise) - 4.f * along;
        return f >= 1.f;
    }
    float m[3];
    anim::root_motion(*a->rig, a->anim.current(), a->anim.cycle(), m);
    const float yr = a->climb_yaw * kPi / 180.f, c = cosf(yr), s = sinf(yr);
    a->pos[0] = a->climb_from[0] + (c * m[0] - s * m[1]) * a->climb_scale_h;
    a->pos[1] = a->climb_from[1] + (s * m[0] + c * m[1]) * a->climb_scale_h;
    a->pos[2] = a->climb_from[2] + m[2] * a->climb_scale_v;
    return a->anim.finished();
}

float attention(const Agent* a, const Tuning& t) {
    return a->state == State::Lie ? t.attention_lying : a->state == State::Sit ? t.attention_sitting : 1.f;
}

float player_speed(const Context& ctx) {
    return ctx.player_vel ? sqrtf(ctx.player_vel[0] * ctx.player_vel[0] + ctx.player_vel[1] * ctx.player_vel[1]) : 0.f;
}

// [SDK] NextBot range to an entity: from the bot's position to the nearest point of the
// entity's hull.
float hull_range(const Agent* a, const Context& ctx, const Tuning& t) {
    const float r = t.player_hull_radius;
    const float lo[3] = {ctx.player[0] - r, ctx.player[1] - r, ctx.player[2]};
    const float hi[3] = {ctx.player[0] + r, ctx.player[1] + r, ctx.player[2] + t.player_hull_height};
    float d2 = 0;
    for (int i = 0; i < 3; ++i) {
        const float v = a->pos[i] < lo[i] ? lo[i] - a->pos[i] : a->pos[i] > hi[i] ? a->pos[i] - hi[i] : 0.f;
        d2 += v * v;
    }
    return sqrtf(d2);
}

bool line_of_sight(const Agent* a, const Context& ctx, const Tuning& t) {
    const bool down = a->state == State::Sit || a->state == State::Lie;
    const float eye[3] = {a->pos[0], a->pos[1], a->pos[2] + (down ? 24.f : t.eye_height)};
    const float target[3] = {ctx.player[0], ctx.player[1], ctx.player[2] + ctx.player_eye_height};
    const float zero[3] = {0, 0, 0};
    coll::Trace tr;
    ctx.world->trace(eye, target, zero, zero, kMaskSight, &tr);
    return !tr.start_solid && tr.fraction >= 1.f;
}

// Spec section 3: near, heard running, or seen.
bool notices(const Agent* a, const Context& ctx, const Tuning& t) {
    const float d = dist2d(a->pos, ctx.player), dz = fabsf(ctx.player[2] - a->pos[2]);
    if (d < t.notice_near_range && dz < 96.f) return true;
    const float sp = player_speed(ctx);
    if (sp > t.hear_min_speed && dz < 256.f) {
        if (d < t.hear_runner_near) return true;
        if (d < t.hear_runner_far && d > 1.f) {
            // Moving straight at us: the survivor's velocity against the direction to them.
            const float dot = ((ctx.player[0] - a->pos[0]) * ctx.player_vel[0] + (ctx.player[1] - a->pos[1]) * ctx.player_vel[1]) / (d * sp);
            if (dot < t.hear_toward_dot) return true;
        }
    }
    if (d > t.vision_range * attention(a, t)) return false;
    if (fabsf(wrap180(yaw_to(a->pos, ctx.player) - a->yaw_deg)) > t.sight_half_angle_deg) return false;
    return line_of_sight(a, ctx, t);
}

bool calm(State s) { return s == State::Idle || s == State::Wander || s == State::Shamble || s == State::Sit || s == State::Lie; }

}  // namespace

const char* state_name(State s) {
    switch (s) {
        case State::Idle: return "idle";
        case State::Wander: return "wander";
        case State::Shamble: return "shamble";
        case State::Sit: return "sit";
        case State::Lie: return "lie";
        case State::React: return "react";
        case State::Chase: return "chase";
        case State::Attack: return "attack";
        case State::Lost: return "lost";
        case State::Land: return "land";
        case State::Climb: return "climb";
        case State::Shoved: return "shoved";
        case State::Dead: return "dead";
        case State::kCount: break;
    }
    return "?";
}

namespace {


// The ray a + t*d (t in [0, tmax]) against the box [mn, mx]: entry t, or -1.
float slab(const float a[3], const float d[3], const float mn[3], const float mx[3], float tmax) {
    float t0 = 0, t1 = tmax;
    for (int k = 0; k < 3; ++k) {
        if (fabsf(d[k]) < 1e-9f) {
            if (a[k] < mn[k] || a[k] > mx[k]) return -1;
            continue;
        }
        float ta = (mn[k] - a[k]) / d[k], tb = (mx[k] - a[k]) / d[k];
        if (ta > tb) {
            const float x = ta;
            ta = tb;
            tb = x;
        }
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
        if (t0 > t1) return -1;
    }
    return t0;
}

// p into the space of a bone whose skinning matrix is S = W * P (W the bone's world transform,
// P its pose_to_bone; both rigid): W^-1 p = P * S^-1 p, with S^-1 = [R^T | -R^T t].
void to_bone(const float* S, const float* P, const float p[3], bool dir, float out[3]) {
    float q[3] = {p[0], p[1], p[2]};
    if (!dir)
        for (int k = 0; k < 3; ++k) q[k] -= S[k * 4 + 3];
    float r[3];
    for (int c = 0; c < 3; ++c) r[c] = S[c] * q[0] + S[4 + c] * q[1] + S[8 + c] * q[2];
    for (int k = 0; k < 3; ++k) out[k] = P[k * 4] * r[0] + P[k * 4 + 1] * r[1] + P[k * 4 + 2] * r[2] + (dir ? 0.f : P[k * 4 + 3]);
}

}  // namespace

float ray_hitboxes(const vchrfmt::VchrView& v, const float* skin, const float a[3], const float d[3], float tmax, int* group) {
    float best = -1;
    for (uint32_t h = 0; h < v.header->hitboxes.count; ++h) {
        const vchrfmt::VchrHitbox& hb = v.hitboxes[h];
        const float* S = skin + hb.bone * 12;
        const float* P = v.bones[hb.bone].pose_to_bone;
        float la[3], ld[3];
        to_bone(S, P, a, false, la);
        to_bone(S, P, d, true, ld);
        const float th = slab(la, ld, hb.mins, hb.maxs, best >= 0 ? best : tmax);
        if (th >= 0 && (best < 0 || th < best)) {
            best = th;
            if (group) *group = hb.group;
        }
    }
    return best;
}

bool alive(const Agent* a) { return a->state != State::Dead; }


const char* hit_tag(int group, const float pos[3], float yaw_deg, const float from[3]) {
    const float yr = yaw_deg * 3.14159265f / 180.f;
    const bool front = (from[0] - pos[0]) * cosf(yr) + (from[1] - pos[1]) * sinf(yr) >= 0.f;
    switch (group) {
        case 1: return front ? "AE_HIT_HEAD_FRONT" : "AE_HIT_HEAD_BACK";
        case 2: return front ? "AE_HIT_CHEST" : "AE_HIT_BACK_UPPER";
        case 3: return front ? "AE_HIT_STOMACH" : "AE_HIT_BACK_LOWER";
        case 4: return front ? "AE_HIT_SHOULDER_LEFT_FRONT" : "AE_HIT_SHOULDER_LEFT_BACK";
        case 5: return front ? "AE_HIT_SHOULDER_RIGHT_FRONT" : "AE_HIT_SHOULDER_RIGHT_BACK";
        case 6: return front ? "AE_HIT_LEG_LEFT_FRONT" : "AE_HIT_LEG_LEFT_BACK";
        case 7: return front ? "AE_HIT_LEG_RIGHT_FRONT" : "AE_HIT_LEG_RIGHT_BACK";
        default: return front ? "AE_HIT_FRONT" : "AE_HIT_BACK";
    }
}

bool damage(Agent* a, float amount, bool headshot, const float from[3], const Tuning& t, int group) {
    if (a->state == State::Dead) return false;
    a->health -= amount;
    if (!headshot && a->health > 0.f) {
        // [Ours] a hurt calm agent turns on the shooter.
        if (calm(a->state)) enter(a, State::Chase, t);
        return false;
    }
    const bool running = a->state == State::Chase && a->anim.ground_speed() > 50.f;
    a->anim.stop_gesture();
    // A clip tagged for the hit (then for its side, then any); none (the hunter): the ragdoll
    // takes over at once.
    a->death_tag = "";
    const char* tags[2] = {hit_tag(headshot ? 1 : group, a->pos, a->yaw_deg, from), hit_tag(0, a->pos, a->yaw_deg, from)};
    const char* const* acts = running ? kDieRunning : kDieStand;
    bool played = false;
    for (int k = 0; k < 2 && !played; ++k)
        for (int i = 0; acts[i] && !played; ++i) {
            const anim::SeqRef s = anim::select_weighted_tagged(*a->rig, acts[i], tags[k], &a->rng);
            if (!s.valid()) continue;
            a->anim.play(s);
            a->activity = acts[i];
            a->death_tag = tags[k];
            played = true;
        }
    if (!played) played = play_first(a, acts);
    a->death_clip = played;
    a->state = State::Dead;
    a->dead_for = 0;
    a->pending_hits = a->hits_on_player = 0;
    clear_path(a);
    return true;
}

void shove(Agent* a, const float from[3], const Tuning& t) {
    (void)t;
    if (a->state == State::Dead || a->state == State::Climb) return;
    float dx = a->pos[0] - from[0], dy = a->pos[1] - from[1];
    const float len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-3f) { dx = cosf(a->yaw_deg * kPi / 180.f); dy = sinf(a->yaw_deg * kPi / 180.f); }
    else { dx /= len; dy /= len; }
    a->shove_dir[0] = dx;
    a->shove_dir[1] = dy;
    // Push direction in the agent's frame: along its facing = shoved forward.
    const float yr = a->yaw_deg * kPi / 180.f, fx = cosf(yr), fy = sinf(yr);
    const float along = dx * fx + dy * fy, side = dx * -fy + dy * fx;  // side > 0: pushed to its left
    const char* const* names = fabsf(along) >= fabsf(side) ? (along < 0 ? kShovedBack : kShovedFwd) : (side > 0 ? kShovedLeft : kShovedRight);
    a->anim.stop_gesture();
    if (!play_first(a, names)) return;  // no shove clips (the hunter): unaffected
    a->state = State::Shoved;
    a->timer = 0;
    a->pending_hits = a->hits_on_player = 0;  // a swing in progress is cut off
    clear_path(a);
}

void Agent::on_event(const char* name, int32_t, const char*) {
    ++events;
    if (strstr(name, "FOOTSTEP")) ++footsteps;
    else if (strcmp(name, "AE_ATTACK_HIT") == 0 && pending_hits < 255) ++pending_hits;
}

void Agent::model_matrix(float m[12]) const {
    const float yr = yaw_deg * kPi / 180.f, c = cosf(yr), s = sinf(yr);
    const float r[12] = {c, -s, 0, pos[0], s, c, 0, pos[1], 0, 0, 1, pos[2]};
    memcpy(m, r, sizeof r);
}

bool spawn(Agent* a, const anim::Rig* rig, const float feet[3], float yaw_deg, uint32_t seed, const Tuning& t) {
    a->rig = rig;
    a->anim.reset(rig);
    a->anim.set_param("move_x", 1.f);  // locomotion grids: moving forward
    a->rng = seed ? seed : 1;
    memcpy(a->pos, feet, sizeof a->pos);
    a->yaw_deg = wrap180(yaw_deg);
    a->vz = 0;
    a->on_ground = true;
    a->events = a->footsteps = 0;
    a->pending_hits = a->hits_on_player = 0;
    a->speed_scale = 0.9f + 0.2f * frand(&a->rng);  // [Bin] z_speed * RandomFloat(0.9, 1.1)
    a->perceive_in = t.perception_period * frand(&a->rng);  // staggered
    clear_path(a);
    a->state = State::Idle;
    if (frand(&a->rng) < t.ambient_chance) {
        const bool sit = has_any(a, kSit), lie = has_any(a, kLie);
        if (sit || lie) {
            enter(a, (sit && (!lie || frand(&a->rng) < 0.5f)) ? State::Sit : State::Lie, t);
            return true;
        }
    }
    enter(a, State::Idle, t);
    return a->anim.current().valid();
}

void update(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    if (!a->rig || !ctx.world) return;
    if (a->state == State::Dead || a->state == State::Shoved) {
        // The clip plays out; a shove carries the body along the push at the clip's ground
        // speed [Ours: the direction from the push, the speed from the clip].
        const float gs = a->anim.ground_speed();
        if (a->state == State::Shoved && gs > 0.f) move_flat(a, a->shove_dir[0] * gs * dt, a->shove_dir[1] * gs * dt, *ctx.world, t);
        settle(a, dt, *ctx.world, t);
        a->anim.advance(dt, nullptr);
        a->pending_hits = 0;
        if (a->state == State::Dead) {
            if (a->anim.finished()) a->dead_for += dt;
        } else if (a->anim.finished() || (a->timer += dt) >= t.shove_stun) {
            enter(a, ctx.player ? State::Chase : State::Idle, t);  // [Ours] back after the player
        }
        return;
    }
    a->victim_down = ctx.player && ctx.player_down;
    // Perception (calm agents only; once alerted they keep after the player).
    if (ctx.player && calm(a->state) && (a->perceive_in -= dt) <= 0) {
        a->perceive_in += t.perception_period;
        if (notices(a, ctx, t)) enter_react(a, dist2d(a->pos, ctx.player), t);
    }
    switch (a->state) {
        case State::Idle:
            if ((a->timer -= dt) <= 0) enter(a, (has_any(a, kShamble) && frand(&a->rng) < 0.4f) ? State::Shamble : State::Wander, t);
            break;
        case State::Wander: {
            if (a->path.count == 0) {
                // A random reachable area nearby (or a random heading without a mesh).
                float goal[3];
                bool ok = false;
                if (ctx.nav && ctx.nav->ok()) {
                    const int from = ctx.nav->find_area(a->pos);
                    const int to = ctx.nav->random_reachable(from, t.wander_radius, &a->rng);
                    if (to >= 0 && to != from) {
                        const vnavfmt::VnavArea& ar = ctx.nav->area(to);
                        goal[0] = ar.x0 + (ar.x1 - ar.x0) * (0.25f + 0.5f * frand(&a->rng));
                        goal[1] = ar.y0 + (ar.y1 - ar.y0) * (0.25f + 0.5f * frand(&a->rng));
                        goal[2] = ctx.nav->height(to, goal[0], goal[1]);
                        ok = plan(a, goal, ctx, t);
                    }
                } else {
                    const float h = (a->yaw_deg + (frand(&a->rng) - 0.5f) * 240.f) * kPi / 180.f, r = 100.f + 300.f * frand(&a->rng);
                    goal[0] = a->pos[0] + cosf(h) * r;
                    goal[1] = a->pos[1] + sinf(h) * r;
                    goal[2] = a->pos[2];
                    ok = plan(a, goal, ctx, t);
                }
                if (!ok) {
                    enter(a, State::Idle, t);
                    break;
                }
            }
            const float before[3] = {a->pos[0], a->pos[1], a->pos[2]};
            const bool more = follow(a, dt, t.yaw_rate, ctx, t);
            const bool stuck = a->anim.ground_speed() > 1.f && dist2d(before, a->pos) < 0.05f * a->anim.ground_speed() * dt;
            if (!more || stuck || (a->timer -= dt) <= 0) enter(a, State::Idle, t);
            break;
        }
        case State::Shamble:
            break;  // left when the clip finishes (below)
        case State::React: {
            // [Bin] "Watch our victim": face them until the alert time is up. Getting up from
            // sitting or lying finishes its clip first.
            if (ctx.player) turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
            const bool getting_up = a->reacted_from == State::Sit || a->reacted_from == State::Lie;
            if ((a->timer -= dt) <= 0 && !(getting_up && !a->anim.finished())) enter(a, State::Chase, t);
            break;
        }
        case State::Sit:
        case State::Lie:
            break;
        case State::Chase: {
            if (!ctx.player) {
                enter(a, State::Idle, t);
                break;
            }
            // [Bin] ChaseVictim: punch a survivor who is (nearly) standing still within
            // attack_min_range; swipe on the run within attack_on_the_run_range, once per
            // attack_interval.
            const float range = hull_range(a, ctx, t);
            if (range < t.attack_min_range && player_speed(ctx) < t.victim_still_speed) {
                enter(a, State::Attack, t);
                break;
            }
            a->attack_in -= dt;
            if (range < t.attack_on_the_run_range && a->attack_in <= 0 && !a->anim.gesture_active()) {
                const anim::SeqRef g = anim::select_weighted(*a->rig, kSwipe, &a->rng);
                if (g.valid()) a->anim.play_gesture(g);
                a->attack_in = t.attack_interval;
            }
            if ((a->repath_in -= dt) <= 0 || a->path_next >= a->path.count) {
                a->repath_in = t.repath_period;
                if (plan(a, ctx.player, ctx, t, true)) a->no_path_for = 0;
            }
            if (a->path.count == 0) {
                a->no_path_for += dt;
                if (a->no_path_for > t.give_up_after) enter(a, State::Lost, t);
                break;
            }
            if (range < t.attack_min_range) {  // [Ours] in reach of a moving survivor: keep facing, do not walk into them
                turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
                break;
            }
            follow(a, dt, t.yaw_rate, ctx, t);
            // [Ours] Progress watchdog: getting no closer to the waypoint (an obstacle the nav mesh
            // does not know about, or a waypoint under a prop) counts as stuck.
            bool no_progress = false;
            if (a->path_next < a->path.count) {
                const float dw = dist2d(a->pos, a->path.pts[a->path_next]);
                if (a->path_next != a->progress_wp || dw < a->progress_best - 16.f) {
                    a->progress_wp = a->path_next;
                    a->progress_best = dw;
                    a->progress_for = 0;
                } else if ((a->progress_for += dt) > 1.f) {
                    no_progress = true;
                }
                if (a->progress_for > 3.f) {  // re-plan from here; nothing better: Lost
                    a->progress_for = 0;
                    a->progress_wp = -1;
                    if (!plan(a, ctx.player, ctx, t, true) || a->path.count <= 1) {
                        enter(a, State::Lost, t);
                        break;
                    }
                }
            }
            // Up onto what is in the way, when blocked or when the next waypoint is a climb above
            // us close by ([SDK] NextBot climbs to ledges on its path; the probe is ours).
            if (a->path_next < a->path.count) {
                const float* wp = a->path.pts[a->path_next];
                const bool above = wp[2] - a->pos[2] > t.step_height && dist2d(a->pos, wp) < t.climb_look_ahead + 2.f * t.hull_radius + 16.f;
                if (a->blocked || above || no_progress) {
                    float top[3];
                    if ((find_ledge(a, a->yaw_deg, *ctx.world, t, top) || find_ledge(a, yaw_to(a->pos, wp), *ctx.world, t, top)) &&
                        start_climb(a, top)) {
                        a->blocked_for = 0;
                        a->progress_wp = -1;
                        break;
                    }
                }
            }
            if (a->blocked) {
                if ((a->blocked_for += dt) > t.blocked_give_up) {
                    a->blocked_for = 0;
                    enter(a, State::Lost, t);
                }
            } else {
                a->blocked_for = 0;
            }
            break;
        }
        case State::Attack:
            if (!ctx.player) {
                enter(a, State::Idle, t);
                break;
            }
            turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
            // [Bin] PunchVictim ends when the survivor is beyond attack_max_range.
            if (hull_range(a, ctx, t) > t.attack_max_range) {
                a->anim.stop_gesture();
                enter(a, State::Chase, t);
                break;
            }
            // The survivor went down or got up: switch between the standing and the low punch.
            if (punching(a) && (strcmp(a->activity, kAttackLow[0]) == 0) != a->victim_down &&
                anim::count_activity(*a->rig, kAttackLow[0]) > 0) {
                enter(a, State::Attack, t);
                break;
            }
            // No full-body punch (the hunter): claw with the gesture, back to back.
            if (!punching(a) && !a->anim.gesture_active()) {
                const anim::SeqRef g = anim::select_weighted(*a->rig, kSwipe, &a->rng);
                if (g.valid()) a->anim.play_gesture(g);
            }
            break;
        case State::Lost:
            if (ctx.player && (a->repath_in -= dt) <= 0) {
                a->repath_in = 1.f;
                navm::Path p;
                if (!ctx.nav || !ctx.nav->ok() || ctx.nav->find_path(a->pos, ctx.player, t.step_height, t.hull_radius, &p, t.max_climb) ||
                    dist2d(a->pos, ctx.player) < 600.f) {  // near: try straight at them (and climb) again
                    enter(a, State::Chase, t);
                    break;
                }
            }
            if ((a->timer -= dt) <= 0) enter(a, State::Idle, t);
            break;
        case State::Land:
        case State::Climb:
        case State::Shoved:
        case State::Dead:
        case State::kCount:
            break;
    }
    if (a->state != State::Climb) settle(a, dt, *ctx.world, t);
    a->anim.advance(dt, a);
    // [Bin] the attack animations' AE_ATTACK_HIT events are the claw hits (about one a second:
    // Melee_01 has 21 over 20.9 s); each reaches a survivor within z_attack_max_range.
    if (a->pending_hits) {
        if (ctx.player && hull_range(a, ctx, t) <= t.attack_max_range) {
            const int n = a->hits_on_player + a->pending_hits;
            a->hits_on_player = static_cast<uint8_t>(n > 255 ? 255 : n);
        }
        a->pending_hits = 0;
    }
    if (a->state == State::Climb) {
        if (climb_step(a, dt)) {
            memcpy(a->pos, a->climb_to, 12);
            a->on_ground = true;
            a->vz = 0;
            enter(a, State::Chase, t);
        }
        return;
    }
    if (a->anim.finished()) {
        // One-shot clips: most idles and walks are re-picked; reactions and landings move on.
        switch (a->state) {
            case State::React:  // got up / alerted before the alert time is up: alert idles
                if (a->timer <= 0) enter(a, State::Chase, t);
                else play_first(a, kLost);
                break;
            case State::Shamble: enter(a, State::Idle, t); break;
            case State::Land: enter(a, a->after_land, t); break;
            case State::Lost: play_first(a, kLost); break;  // after "unable to reach": alert idles
            case State::Idle: play_first(a, kIdle); break;
            case State::Wander: play_first(a, kWander); break;
            case State::Chase: play_first(a, kChase); break;
            case State::Attack:
                if (!play_first(a, kAttack)) play_first(a, kLost);
                break;
            case State::Sit: play_first(a, kSit); break;
            case State::Lie: play_first(a, kLie); break;
            case State::Climb:
            case State::Shoved:
            case State::Dead:
            case State::kCount: break;
        }
    }
}

void separate(Agent* agents, int n, const coll::World& w, const Tuning& t) {
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j) {
            Agent& a = agents[i];
            Agent& b = agents[j];
            if (fabsf(a.pos[2] - b.pos[2]) > 48.f) continue;
            if (a.state == State::Dead || b.state == State::Dead) continue;  // corpses do not block
            float dx = b.pos[0] - a.pos[0], dy = b.pos[1] - a.pos[1];
            float d = sqrtf(dx * dx + dy * dy);
            if (d >= t.separation) continue;
            if (d < 1e-3f) {
                dx = 1.f;
                dy = 0.f;
                d = 1.f;
            } else {
                dx /= d;
                dy /= d;
            }
            const float push = 0.5f * (t.separation - d);
            // Seated and lying agents do not get pushed.
            if (a.state == State::Climb || b.state == State::Climb) continue;  // on their way up
            const bool fa = a.state == State::Sit || a.state == State::Lie, fb = b.state == State::Sit || b.state == State::Lie;
            if (!fa) move_flat(&a, -dx * push * (fb ? 2.f : 1.f), -dy * push * (fb ? 2.f : 1.f), w, t);
            if (!fb) move_flat(&b, dx * push * (fa ? 2.f : 1.f), dy * push * (fa ? 2.f : 1.f), w, t);
        }
}

bool find_spot(const coll::World& w, const float from[3], float yaw_deg, float distance, const Tuning& t, float out[3]) {
    const float yr = yaw_deg * kPi / 180.f;
    const float knee = 24.f;
    const float a[3] = {from[0], from[1], from[2] + knee};
    const float b[3] = {from[0] + cosf(yr) * distance, from[1] + sinf(yr) * distance, from[2] + knee};
    const float r = t.hull_radius, mins[3] = {-r, -r, 0}, maxs[3] = {r, r, t.hull_height - knee};
    coll::Trace los;
    w.trace(a, b, mins, maxs, kMaskNpcSolid, &los);
    if (los.start_solid) return false;
    const float d = distance * los.fraction - (los.fraction < 1.f ? 2.f * r : 0.f);
    if (d < 64.f) return false;
    const float top[3] = {from[0] + cosf(yr) * d, from[1] + sinf(yr) * d, from[2] + knee};
    const float bottom[3] = {top[0], top[1], top[2] - 512.f}, zero[3] = {0, 0, 0};
    coll::Trace g;
    w.trace(top, bottom, zero, zero, kMaskNpcSolid, &g);
    if (g.start_solid || g.fraction >= 1.f || g.normal[2] < 0.7f) return false;
    const float hmins[3] = {-r, -r, t.step_height}, hmaxs[3] = {r, r, t.hull_height};
    coll::Trace room;
    w.trace(g.end, g.end, hmins, hmaxs, kMaskNpcSolid, &room);
    if (room.start_solid) return false;
    memcpy(out, g.end, 12);
    return true;
}

void rush(Agent* a, const Tuning& t) {
    if (!alive(a)) return;
    enter(a, State::Chase, t);
}

}  // namespace infected

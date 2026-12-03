#include "infected.h"

#include <math.h>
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
// The swipe while running, and the hunter's claw: gesture wrappers (all-zero bone weights, the
// motion in their layers), played in the animator's gesture slot over the base activity.
const char* const kSwipe = "ACT_TERROR_ATTACK";
const char* const kLostStart[] = {"ACT_TERROR_UNABLE_TO_REACH_TARGET", nullptr};
const char* const kLost[] = {"ACT_TERROR_IDLE_ALERT", "ACT_IDLE", nullptr};
const char* const kLandHard[] = {"ACT_TERROR_JUMP_LANDING_HARD", "ACT_TERROR_JUMP_LANDING", nullptr};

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
            if (!play_first(a, kAttack) && !play_first(a, kLost)) return enter(a, State::Chase, t);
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
// what it hits once. Returns the fraction of the wanted distance actually moved.
float move_flat(Agent* a, float dx, float dy, const coll::World& w, const Tuning& t) {
    const float mins[3] = {-t.hull_radius, -t.hull_radius, t.step_height}, maxs[3] = {t.hull_radius, t.hull_radius, t.hull_height};
    const float want = sqrtf(dx * dx + dy * dy);
    if (want <= 0) return 1.f;
    float moved = 0;
    for (int pass = 0; pass < 2; ++pass) {
        const float to[3] = {a->pos[0] + dx, a->pos[1] + dy, a->pos[2]};
        coll::Trace tr;
        w.trace(a->pos, to, mins, maxs, kMaskNpcSolid, &tr);
        if (tr.start_solid) return moved / want;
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

// Follows the path at the animation's ground speed. Returns false when the path is used up.
bool follow(Agent* a, float dt, float turn_rate, const Context& ctx, const Tuning& t) {
    while (a->path_next < a->path.count && dist2d(a->pos, a->path.pts[a->path_next]) < t.waypoint_reached &&
           a->path_next + 1 < a->path.count)
        ++a->path_next;
    if (a->path_next >= a->path.count) return false;
    const float* wp = a->path.pts[a->path_next];
    turn_toward(a, yaw_to(a->pos, wp), turn_rate, dt);
    const float speed = move_speed(a, t);
    // Moves along the facing (the run and walk clips cannot strafe); slower while turning hard.
    const float err = fabsf(wrap180(yaw_to(a->pos, wp) - a->yaw_deg));
    const float k = err > 90.f ? 0.f : cosf(err * kPi / 180.f);
    float d = speed * dt * k;
    const float left = dist2d(a->pos, wp);
    if (a->path_next + 1 == a->path.count && d > left) d = left;
    const float yr = a->yaw_deg * kPi / 180.f;
    if (d > 0) move_flat(a, cosf(yr) * d, sinf(yr) * d, *ctx.world, t);
    return !(a->path_next + 1 == a->path.count && dist2d(a->pos, wp) < 4.f);
}

// Plans to `goal` (feet); with no navigation mesh, a straight line.
bool plan(Agent* a, const float goal[3], const Context& ctx, const Tuning& t) {
    clear_path(a);
    if (ctx.nav && ctx.nav->ok()) return ctx.nav->find_path(a->pos, goal, t.step_height, t.hull_radius, &a->path);
    memcpy(a->path.pts[0], goal, 12);
    a->path.count = 1;
    return true;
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
        case State::kCount: break;
    }
    return "?";
}

void Agent::on_event(const char* name, int32_t, const char*) {
    ++events;
    if (strstr(name, "FOOTSTEP")) ++footsteps;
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
                if (plan(a, ctx.player, ctx, t)) a->no_path_for = 0;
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
            // No full-body punch (the hunter): claw with the gesture, back to back.
            if (strcmp(a->activity, kAttack[0]) != 0 && !a->anim.gesture_active()) {
                const anim::SeqRef g = anim::select_weighted(*a->rig, kSwipe, &a->rng);
                if (g.valid()) a->anim.play_gesture(g);
            }
            break;
        case State::Lost:
            if (ctx.player && (a->repath_in -= dt) <= 0) {
                a->repath_in = 1.f;
                navm::Path p;
                if (!ctx.nav || !ctx.nav->ok() || ctx.nav->find_path(a->pos, ctx.player, t.step_height, t.hull_radius, &p)) {
                    enter(a, State::Chase, t);
                    break;
                }
            }
            if ((a->timer -= dt) <= 0) enter(a, State::Idle, t);
            break;
        case State::Land:
        case State::kCount:
            break;
    }
    settle(a, dt, *ctx.world, t);
    a->anim.advance(dt, a);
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

}  // namespace infected

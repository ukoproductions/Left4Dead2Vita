// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "infected.h"

#include "player_zombie.h"
#include "rock.h"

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
const char* const kAlertToNeutral[] = {"ACT_TERROR_ALERT_TO_NEUTRAL", nullptr};
const char* const kLandHard[] = {"ACT_TERROR_JUMP_LANDING_HARD", "ACT_TERROR_JUMP_LANDING", nullptr};
// Task 19 [Data]: anim_common's death and shove clips (the game mostly ragdolls; we play these).
const char* const kDieStand[] = {"ACT_TERROR_DIE_FROM_STAND", "ACT_DIESIMPLE", nullptr};
const char* const kDieRunning[] = {"ACT_TERROR_DIE_WHILE_RUNNING", "ACT_TERROR_DIE_FROM_STAND", "ACT_DIESIMPLE", nullptr};
const char* const kRunOnFire[] = {"ACT_TERROR_RUN_ON_FIRE", nullptr};  // v0.66.0 [Bin] InfectedBurn
const char* const kShovedBack[] = {"ACT_TERROR_SHOVED_BACKWARD", nullptr};
const char* const kShovedFwd[] = {"ACT_TERROR_SHOVED_FORWARD", "ACT_TERROR_SHOVED_BACKWARD", nullptr};
const char* const kShovedLeft[] = {"ACT_TERROR_SHOVED_LEFTWARD", "ACT_TERROR_SHOVED_BACKWARD", nullptr};
const char* const kShovedRight[] = {"ACT_TERROR_SHOVED_RIGHTWARD", "ACT_TERROR_SHOVED_BACKWARD", nullptr};

// v1.0.1 What this file, common_mind.cpp, held.h (the Charger's blows by whom he holds) and the crowd
// (app/infected_crowd.cpp) spell; read_ahead_test compares them.
const char* const kActivities[] = {
    "ACT_CLIMB_DOWN", "ACT_CLIMB_UP", "ACT_CROUCHIDLE", "ACT_DIESIMPLE", "ACT_HULK_ATTACK_LOW", "ACT_HULK_THROW", "ACT_IDLE", "ACT_JOCKEY_POUNCE",
    "ACT_JUMP", "ACT_RUN", "ACT_RUN_CROUCH", "ACT_SECONDARYATTACK", "ACT_TANK_OVERHEAD_THROW", "ACT_TERROR_ABOUT_FACE_NEUTRAL", "ACT_TERROR_ALERT_TO_NEUTRAL",
    "ACT_TERROR_ATTACK", "ACT_TERROR_ATTACK_CONTINUOUSLY", "ACT_TERROR_ATTACK_DOOR_CONTINUOUSLY", "ACT_TERROR_ATTACK_LOW_CONTINUOUSLY",
    "ACT_TERROR_CHARGER_CHARGE", "ACT_TERROR_CHARGER_POUND*", "ACT_TERROR_CLIMB", "ACT_TERROR_CLIMB_*",
    "ACT_TERROR_CRAWL_RUN", "ACT_TERROR_CROUCH_RUN_INTENSE", "ACT_TERROR_DIE_FROM_STAND", "ACT_TERROR_DIE_WHILE_RUNNING",
    "ACT_TERROR_FACE_LEFT_NEUTRAL", "ACT_TERROR_FACE_RIGHT_NEUTRAL", "ACT_TERROR_FALL", "ACT_TERROR_HULK_VICTORY", "ACT_TERROR_HULK_VICTORY_B",
    "ACT_TERROR_HUNTER_FALL_IDLE", "ACT_TERROR_HUNTER_LUNGE", "ACT_TERROR_HUNTER_POUNCE", "ACT_TERROR_HUNTER_POUNCE_KNOCKOFF_BACKWARD",
    "ACT_TERROR_HUNTER_POUNCE_MELEE", "ACT_TERROR_IDLE_ACQUIRE", "ACT_TERROR_IDLE_ALERT", "ACT_TERROR_IDLE_ALERT_AHEAD",
    "ACT_TERROR_IDLE_ALERT_BEHIND", "ACT_TERROR_IDLE_ALERT_INJURED_AHEAD", "ACT_TERROR_IDLE_ALERT_INJURED_BEHIND",
    "ACT_TERROR_IDLE_ALERT_INJURED_LEFT", "ACT_TERROR_IDLE_ALERT_INJURED_RIGHT", "ACT_TERROR_IDLE_ALERT_LEFT", "ACT_TERROR_IDLE_ALERT_RIGHT",
    "ACT_TERROR_IDLE_NEUTRAL", "ACT_TERROR_JOCKEY_RIDE", "ACT_TERROR_JUMP_LANDING", "ACT_TERROR_JUMP_LANDING_HARD",
    "ACT_TERROR_JUMP_LANDING_HARD_NEUTRAL", "ACT_TERROR_JUMP_OVER_GAP", "ACT_TERROR_LADDER_DISMOUNT", "ACT_TERROR_LEAN_BACKWARD_IDLE",
    "ACT_TERROR_LEAN_FORWARD_IDLE", "ACT_TERROR_LEAN_LEFTWARD_IDLE", "ACT_TERROR_LEAN_RIGHTWARD_IDLE", "ACT_TERROR_LIE_FROM_STAND",
    "ACT_TERROR_LIE_IDLE", "ACT_TERROR_LIE_TO_SIT", "ACT_TERROR_LIE_TO_STAND", "ACT_TERROR_LIE_TO_STAND_ALERT", "ACT_TERROR_NEUTRAL_TO_ALERT",
    "ACT_TERROR_REACH_THROUGH_DOOR", "ACT_TERROR_RUN_INTENSE", "ACT_TERROR_RUN_INTENSE_TO_STAND_ALERT", "ACT_TERROR_RUN_ON_FIRE",
    "ACT_TERROR_RUN_ON_FIRE_INTENSE", "ACT_TERROR_SHAMBLE", "ACT_TERROR_SHOVED_BACKWARD", "ACT_TERROR_SHOVED_BACKWARD_FROM_SIT",
    "ACT_TERROR_SHOVED_BACKWARD_INTO_WALL", "ACT_TERROR_SHOVED_FORWARD", "ACT_TERROR_SHOVED_FORWARD_INTO_WALL", "ACT_TERROR_SHOVED_LEFTWARD",
    "ACT_TERROR_SHOVED_LEFTWARD_FROM_SIT", "ACT_TERROR_SHOVED_LEFTWARD_INTO_WALL", "ACT_TERROR_SHOVED_RIGHTWARD",
    "ACT_TERROR_SHOVED_RIGHTWARD_FROM_SIT", "ACT_TERROR_SHOVED_RIGHTWARD_INTO_WALL", "ACT_TERROR_SIT_FROM_STAND", "ACT_TERROR_SIT_IDLE",
    "ACT_TERROR_SIT_TO_LIE", "ACT_TERROR_SIT_TO_STAND", "ACT_TERROR_SIT_TO_STAND_ALERT", "ACT_TERROR_SLAM_GROUND",
    "ACT_TERROR_SMOKER_CRITICAL_ATTACK_IDLE", "ACT_TERROR_SMOKER_END_TONGUE_ATTACK", "ACT_TERROR_SMOKER_PREPARE_TONGUE_LAUNCH",
    "ACT_TERROR_SMOKER_REELING_IN_TONGUE_IDLE", "ACT_TERROR_SMOKER_SENDING_OUT_TONGUE", "ACT_TERROR_SMOKER_SENDING_OUT_TONGUE_IDLE",
    "ACT_TERROR_SPITTER_SPIT", "ACT_TERROR_UNABLE_TO_REACH_TARGET", "ACT_TERROR_WALK_NEUTRAL", "ACT_TERROR_WITCH_ANGRY",
    "ACT_TERROR_WITCH_ANGRY_HIGH", "ACT_TERROR_WITCH_IDLE", "ACT_TERROR_WITCH_IDLE_PRE_RETREAT", "ACT_TERROR_WITCH_KILL_DISPLAY",
    "ACT_TERROR_WITCH_KILL_LOOP", "ACT_TERROR_WITCH_RETREAT", "ACT_TERROR_WITCH_WANDER_ACQUIRE", "ACT_TERROR_WITCH_WANDER_IDLE",
    "ACT_TERROR_WITCH_WANDER_WALK", "ACT_WALK"};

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

// v0.65.0 [SDK] ILocomotion::StuckMonitor: a runner that has not got 100 units from where it was
// in the time it takes at a tenth of its speed is stuck.
void unstuck(Agent* a) {
    memcpy(a->stuck_at, a->pos, 12);
    a->stuck_for = 0;
    a->stuck = false;
}
void stuck_monitor(Agent* a, float dt, float speed) {
    const float d[3] = {a->pos[0] - a->stuck_at[0], a->pos[1] - a->stuck_at[1], a->pos[2] - a->stuck_at[2]};
    if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 100.f * 100.f) unstuck(a);
    else if ((a->stuck_for += dt) > 100.f / (0.1f * speed + 0.1f)) a->stuck = true;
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
    a->alert_close = d <= t.acquire_near_range;
    a->state = State::React;
    unstuck(a);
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
            for (int i = 0; kLandHard[i]; ++i) {  // v1.0.1 [Data] the Tank's only adds to what he does: he does not stop for it
                const anim::SeqRef s = anim::select_weighted(*a->rig, kLandHard[i], &a->rng);
                if (!s.valid()) continue;
                if (!anim::additive(*a->rig, s)) break;
                a->anim.play_gesture(s);
                return;
            }
            if (!play_first(a, kLandHard)) return;  // no clip: just carry on
            break;
        case State::Climb:
        case State::Shoved:
        case State::Dead:
        case State::Ability:
        case State::Smash:
            return;  // only through start_climb / shove / damage / the specials' code / meet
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
    const uint32_t solid = solid_for(a);
    const float mins[3] = {-t.hull_radius, -t.hull_radius, t.step_height}, maxs[3] = {t.hull_radius, t.hull_radius, t.hull_height};
    const float want = sqrtf(dx * dx + dy * dy);
    if (want <= 0) return 1.f;
    float moved = 0;
    for (int pass = 0; pass < 2; ++pass) {
        const float to[3] = {a->pos[0] + dx, a->pos[1] + dy, a->pos[2]};
        coll::Trace tr;
        w.trace(a->pos, to, mins, maxs, solid, &tr);
        if (tr.start_solid) return pass == 0 ? -1.f : moved / want;
        a->pos[0] = tr.end[0];
        a->pos[1] = tr.end[1];
        const float step = sqrtf(dx * dx + dy * dy);
        moved += step * tr.fraction;
        if (tr.fraction >= 1.f) break;
        if (tr.model >= 0 && a->hit_model < 0 && step > 0) {  // v0.65.0 the first of the step
            a->hit_model = tr.model;
            memcpy(a->hit_normal, tr.normal, 12);
            a->hit_dir[0] = dx / step;
            a->hit_dir[1] = dy / step;
        }
        memcpy(a->wall, tr.normal, 12);  // v1.1.0
        // Slide: the rest of the move without the part into the plane.
        const float rx = dx * (1.f - tr.fraction), ry = dy * (1.f - tr.fraction);
        const float into = rx * tr.normal[0] + ry * tr.normal[1];
        dx = rx - tr.normal[0] * into;
        dy = ry - tr.normal[1] * into;
    }
    return moved / want;
}

void hull_box(const Agent* a, const Tuning& t, float mn[3], float mx[3]) {
    for (int k = 0; k < 2; ++k) {
        mn[k] = a->pos[k] - t.hull_radius;
        mx[k] = a->pos[k] + t.hull_radius;
    }
    mn[2] = a->pos[2];
    mx[2] = a->pos[2] + t.hull_height;
}

const char* const kBeatDoor[] = {"ACT_TERROR_ATTACK_DOOR_CONTINUOUSLY", "ACT_TERROR_ATTACK_CONTINUOUSLY", nullptr};
const char* const kReachDoor[] = {"ACT_TERROR_REACH_THROUGH_DOOR", "ACT_TERROR_ATTACK_DOOR_CONTINUOUSLY", "ACT_TERROR_ATTACK_CONTINUOUSLY", nullptr};

// [Bin] PunchVictim's start (0x10413330): a door is beaten on, a saferoom's reached through; what
// has its middle above the feet is punched standing, else low.
void begin_smash(Agent* a, const obst::Obstacle& o) {
    float c[3];
    o.centre(c);
    a->smash_clip = o.is_door() ? (o.checkpoint ? kReachDoor : kBeatDoor) : a->pos[2] <= c[2] ? kAttack : kAttackLow;
    if (!play_first(a, a->smash_clip)) return;
    a->smash = a->hit_model;
    a->smash_t = 0;
    a->anim.set_rate(1.f);
    a->anim.stop_gesture();
    a->state = State::Smash;
}

// Which way it faces for that: square to a door, at the middle of anything else.
float smash_facing(const Agent* a, const obst::Obstacle& o) {
    float c[3];
    o.centre(c);
    if (!o.is_door()) return yaw_to(a->pos, c);
    const bool x = o.maxs[0] - o.mins[0] < o.maxs[1] - o.mins[1];
    const float d = x ? c[0] - a->pos[0] : c[1] - a->pos[1];
    return x ? (d > 0 ? 0.f : 180.f) : d > 0 ? 90.f : -90.f;
}

enum class Met : uint8_t { Nothing, Through, Busy };

// What it does about what the last move ran into, going `speed`. Through: that gives way; Busy: it
// stays at it, no way round is looked for.
// - [Bin] 0x103f94e0: a NextBot (a common, the Witch) runs straight through something thin; a
//   special does as any player, above 120 units a second (0x102d5a20).
// - [Bin] ChaseVictim::OnContact 0x10411bf0: a chasing common beats on a closed door, a locked
//   func_door and a prop_wall_breakable met head-on; opens a func_door, once a second; an open
//   door it is stuck on takes 2000. Anything else that breaks: at once when it is not to be walked
//   on, else only once it is stuck.
// - [Bin] the specials (0x1042fda0 and its likes): any door and anything that breaks, open or
//   not, is looked at for a second and clawed (claw_step); the Witch slashes it (0x1041f0c0).
Met meet(Agent* a, float speed, const Context& ctx, const Tuning&) {
    if (a->hit_model < 0 || !ctx.obstacle) return Met::Nothing;
    using C = special::Class;
    const bool bot = a->cls == C::None || a->cls == C::Witch;
    obst::Obstacle o;
    if (!ctx.obstacle(a->hit_model, a->cls == C::Tank ? obst::By::Tank : obst::By::Infected, &o)) return Met::Nothing;
    if (o.thin && (bot || speed > obst::kRunSpeed)) {
        strike(a, a->hit_model, bot ? obst::Striker::Burst : obst::Striker::Dash);
        return Met::Through;
    }
    if (a->cls == C::None) {
        if (a->state != State::Chase) return Met::Nothing;
        const float into = -(a->hit_normal[0] * a->hit_dir[0] + a->hit_normal[1] * a->hit_dir[1]);
        bool beat = false;
        switch (o.kind) {
            case obst::Kind::PropDoor:
                beat = o.door == obst::Door::Closed;
                if (o.door == obst::Door::Open && a->stuck) strike(a, a->hit_model, obst::Striker::StuckOn);
                break;
            case obst::Kind::FuncDoor:
                beat = o.locked;
                if (!beat && a->claw_in <= 0) {
                    a->claw_in = 1.f;
                    strike(a, a->hit_model, obst::Striker::Use);
                }
                break;
            case obst::Kind::Wall: beat = into > 0.99f; break;
            case obst::Kind::Smashable: beat = a->stuck ? into > 0.f : !o.walkable && into > 0.9f; break;
            case obst::Kind::Loose:
            case obst::Kind::None: break;
        }
        if (beat) begin_smash(a, o);
        return a->state == State::Smash ? Met::Busy : Met::Nothing;
    }
    if (a->hit_normal[2] >= 0.8f || (a->cls == C::Witch && (!a->startled || a->retreating))) return Met::Nothing;
    if (o.kind == obst::Kind::Loose && a->swing_in > 0) return Met::Nothing;  // v1.1.0 it has just hit it
    float c[3];
    o.centre(c);
    a->smash = a->hit_model;
    a->smash_t = 0;
    a->smash_yaw = yaw_to(a->pos, c);
    return Met::Busy;
}

// In the air (a lunge, a leap): whether what was met gives way. [Bin] CLunge 0x103650d0: a pounce
// into a prop door, z_pounce_door_damage once.
bool fly_through(Agent* a, float speed, const Context& ctx) {
    if (a->hit_model < 0 || !ctx.obstacle) return false;
    obst::Obstacle o;
    if (!ctx.obstacle(a->hit_model, obst::By::Infected, &o)) return false;
    if (o.thin && speed > obst::kRunSpeed) {
        strike(a, a->hit_model, obst::Striker::Dash);
        return true;
    }
    if (a->cls == special::Class::Hunter && o.kind == obst::Kind::PropDoor && a->smash < 0) {
        a->smash = a->hit_model;
        strike(a, a->hit_model, obst::Striker::Pounce);
    }
    return false;
}

// Ground snap or fall (gravity) after a horizontal move.
void settle(Agent* a, float dt, const coll::World& w, const Tuning& t) {
    const uint32_t solid = solid_for(a);
    const float zero[3] = {0, 0, 0};
    const float up[3] = {a->pos[0], a->pos[1], a->pos[2] + t.step_height};
    if (a->on_ground) {
        const float down[3] = {a->pos[0], a->pos[1], a->pos[2] - t.step_height};
        coll::Trace g;
        w.trace(up, down, zero, zero, solid, &g);
        if (!g.start_solid && g.fraction < 1.f) {
            a->pos[2] = g.end[2];
            a->ground_model = g.model;
            return;
        }
        a->on_ground = false;  // walked off a ledge
        a->ground_model = -1;
        a->vz = 0;
        a->fall_from = a->pos[2];
    }
    // v0.66.1 [SDK] the specials are players: sv_gravity.
    a->vz -= (a->cls == special::Class::None || a->cls == special::Class::Witch ? t.gravity : t.sp.gravity) * dt;
    const float down[3] = {a->pos[0], a->pos[1], a->pos[2] + a->vz * dt};
    coll::Trace g;
    w.trace(up, down, zero, zero, solid, &g);
    if (!g.start_solid && g.fraction < 1.f) {
        a->pos[2] = g.end[2];
        a->on_ground = true;
        a->ground_model = g.model;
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
    if (a->cls == special::Class::Witch && a->wander && !a->startled && g > 1.f) {
        // v0.51.3 [Bin] WitchWander walks at 35 (her walk clip's rate matched to it).
        a->anim.set_rate(t.sp.witch_wander_speed / g);
        return t.sp.witch_wander_speed;
    }
    if (a->state == State::Chase && (strcmp(a->activity, kChase[0]) == 0 || a->cls != special::Class::None) && g > 1.f) {
        // v0.50: a special runs at its class's speed ([Bin] z_<class>_speed).
        const float v = a->cls != special::Class::None ? (a->lurk.crouched ? lurk::kCrouchSpeed : t.sp.speed[static_cast<int>(a->cls)]) : t.run_speed * a->speed_scale;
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
    const uint32_t solid = solid_for(a);
    const float r = t.hull_radius, mins[3] = {-r, -r, t.step_height}, maxs[3] = {r, r, t.hull_height};
    for (float d = 2.f; d <= 32.f; d += 2.f)
        for (int k = 0; k < 16; ++k) {
            const float ang = k * (2.f * kPi / 16.f);
            const float p[3] = {a->pos[0] + cosf(ang) * d, a->pos[1] + sinf(ang) * d, a->pos[2]};
            coll::Trace tr;
            w.trace(p, p, mins, maxs, solid, &tr);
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
    const bool clawing = a->cls != special::Class::None && a->smash >= 0;  // v0.65.0 looking at what is in its way
    turn_toward(a, clawing ? a->smash_yaw : heading, turn_rate, dt);
    const float speed = move_speed(a, t);
    // Moves along the facing (the run and walk clips cannot strafe); slower while turning hard.
    // v0.62.9 a chase goes where it is heading at full speed while the body turns after it ([SDK]
    // NextBotGroundLocomotion moves along the approach, not the facing).
    const bool chasing = a->state == State::Chase;
    const float err = fabsf(wrap180(heading - a->yaw_deg));
    const float k = chasing ? 1.f : err > 90.f ? 0.f : cosf(err * kPi / 180.f);
    float d = speed * dt * k;
    const float left = dist2d(a->pos, wp);
    if (!detouring && a->path_next + 1 == a->path.count && d > left) d = left;
    const float yr = (chasing ? heading : a->yaw_deg) * kPi / 180.f;
    a->blocked = false;
    if (d > 0) {
        const float got = move_flat(a, cosf(yr) * d, sinf(yr) * d, *ctx.world, t);
        const Met met = meet(a, speed, ctx, t);
        if (met != Met::Nothing) {
            a->detour_for = a->sidestep_for = 0;
        } else if (got < 0) {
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
        if (ctx.nav->find_path(a->pos, goal, t.step_height, t.hull_radius, &a->path, climbing ? t.max_climb : 0.f, false, navm::NavMesh::kInfected)) return true;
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
    const uint32_t solid = solid_for(a);
    const float r = t.hull_radius, yr = yaw_deg * kPi / 180.f, dx = cosf(yr), dy = sinf(yr);
    const float mins[3] = {-r, -r, t.step_height}, maxs[3] = {r, r, t.hull_height}, zero[3] = {0, 0, 0};
    const float ahead[3] = {a->pos[0] + dx * t.climb_look_ahead, a->pos[1] + dy * t.climb_look_ahead, a->pos[2]};
    coll::Trace face;
    w.trace(a->pos, ahead, mins, maxs, solid, &face);
    if (face.start_solid || face.fraction >= 1.f) return false;  // nothing in the way
    const float d = t.climb_look_ahead * face.fraction + 2.f * r + 2.f;
    const float hi[3] = {a->pos[0] + dx * d, a->pos[1] + dy * d, a->pos[2] + t.max_climb + 2.f};
    const float lo[3] = {hi[0], hi[1], a->pos[2] + t.step_height};
    coll::Trace down;
    w.trace(hi, lo, zero, zero, solid, &down);
    if (down.start_solid || down.fraction >= 1.f || down.normal[2] < 0.7f) return false;
    const float h = down.end[2] - a->pos[2];
    if (h <= t.step_height || h > t.max_climb) return false;
    const float room_min[3] = {-r, -r, 1.f};
    coll::Trace room;
    w.trace(down.end, down.end, room_min, maxs, solid, &room);
    if (room.start_solid) return false;
    const float up[3] = {a->pos[0], a->pos[1], a->pos[2] + h + 2.f};
    coll::Trace rise;
    w.trace(a->pos, up, mins, maxs, solid, &rise);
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

// v0.62.9 [SDK] DirectChasePath: with nothing between them an infected runs straight at its
// victim, at where they are going to be (ChasePath::PredictSubjectPosition), instead of along a
// path. Whether the way is clear is checked each [Bin] nb_update_frequency 0.1 s; the aim moves
// with the survivor every frame. Before this an infected ran to where the survivor was at its
// last path (up to 0.5 s before) and waited there for the next, so it never closed in.
bool walkable(const float from[3], const float to[3], const coll::World& w, const Tuning& t, uint32_t solid, float* fraction) {
    // [SDK] ILocomotion::IsPotentiallyTraversable: a hull half as wide, from the step height up.
    const float r = 0.5f * t.hull_radius;
    const float mins[3] = {-r, -r, t.step_height}, maxs[3] = {r, r, t.hull_height * 0.5f};
    coll::Trace tr;
    w.trace(from, to, mins, maxs, solid, &tr);
    *fraction = tr.start_solid ? 0.f : tr.fraction;
    return !tr.start_solid && tr.fraction >= 1.f;
}

bool direct_chase(Agent* a, const Context& ctx, const Tuning& t) {
    const float* p = ctx.player;
    float dx = p[0] - a->pos[0], dy = p[1] - a->pos[1];
    const float range = sqrtf(dx * dx + dy * dy);
    a->lead[0] = a->lead[1] = 0;
    float f = 1.f;
    if (ctx.player_vel && range < 500.f) {  // [SDK] GetLeadRadius
        const float speed = a->cls != special::Class::None ? t.sp.speed[static_cast<int>(a->cls)] : t.run_speed * a->speed_scale;
        const float time = 0.5f + range / (speed + 0.0001f);
        float lx = ctx.player_vel[0] * time, ly = ctx.player_vel[1] * time;
        dx /= range + 0.0001f;
        dy /= range + 0.0001f;
        if (dx * lx + dy * ly < 0.f) {  // coming at it: only their sideways speed counts
            const float side = -dy * lx + dx * ly;
            lx = -dy * side;
            ly = dx * side;
        }
        if (lx * lx + ly * ly > 36.f) {  // not through walls
            const float to[3] = {p[0] + lx, p[1] + ly, p[2]};
            walkable(p, to, *ctx.world, t, solid_for(a), &f);
            lx *= f;
            ly *= f;
            // Nor over a drop: there must be ground within a climb below.
            const float up[3] = {p[0] + lx, p[1] + ly, p[2] + t.step_height}, down[3] = {up[0], up[1], p[2] - t.max_climb};
            const float zero[3] = {0, 0, 0};
            coll::Trace g;
            ctx.world->trace(up, down, zero, zero, kMaskNpcSolid, &g);
            if (g.fraction >= 1.f) lx = ly = 0;
        }
        a->lead[0] = lx;
        a->lead[1] = ly;
    }
    const float to[3] = {p[0] + a->lead[0], p[1] + a->lead[1], p[2]};
    return walkable(a->pos, to, *ctx.world, t, solid_for(a), &f);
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
    return ctx.world->clear(eye, target, kMaskSight, true);
}

// Spec section 3: near, heard running, or seen.
bool notices(const Agent* a, const Context& ctx, const Tuning& t) {
    const float d = dist2d(a->pos, ctx.player), dz = fabsf(ctx.player[2] - a->pos[2]);
    if (d < t.notice_near_range && dz < 96.f) return true;
    const float sp = player_speed(ctx);
    if (sp > t.hear_min_speed && dz < 256.f && (d < t.hear_gunfire_range || line_of_sight(a, ctx, t))) {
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

// v0.43.3: at the end of the alert time. One alerted close by (within z_acquire_near_range,
// where the alert time is shortest) attacks regardless. [Bin] an alerted infected sees as far as
// z_vision_range_alert while it watches the survivor; [Data] the commons' own
// ACT_TERROR_ALERT_TO_NEUTRAL clip. [Ours] reading: it attacks only if it still sees or hears the
// survivor (or they are within z_notice_near_range); otherwise it calms down and goes back to
// wandering. Seeing a survivor from far away, or a survivor walking past out of sight, no
// longer sends every infected running.
bool still_notices(const Agent* a, const Context& ctx, const Tuning& t) {
    if (!ctx.player) return false;
    const float d = dist2d(a->pos, ctx.player), dz = fabsf(ctx.player[2] - a->pos[2]);
    if (d < t.notice_near_range && dz < 96.f) return true;
    if (player_speed(ctx) > t.hear_min_speed && dz < 256.f && d < t.hear_runner_near && (d < t.hear_gunfire_range || line_of_sight(a, ctx, t)))
        return true;
    return d < t.vision_range_alert && line_of_sight(a, ctx, t);
}

void end_alert(Agent* a, const Context& ctx, const Tuning& t) {
    if (a->alert_close || still_notices(a, ctx, t)) {
        enter(a, State::Chase, t);
        return;
    }
    enter(a, State::Idle, t);
    play_first(a, kAlertToNeutral);  // then the idles are re-picked when it ends
}


// ---- v0.50 special infected ------------------------------------------------------------
// Each special chases like a common (its own speed) until its ability's conditions hold, then
// enters State::Ability: Windup -> Fly -> Pin (holding a survivor) or Recover. [Bin] numbers from
// Tuning::Special; the clips are the model's own activities ([Data]). [Ours] where marked.

const char* const kHunterCrouch[] = {"ACT_CROUCHIDLE", "ACT_IDLE", nullptr};
const char* const kHunterLunge[] = {"ACT_TERROR_HUNTER_LUNGE", "ACT_JUMP", nullptr};
const char* const kHunterFall[] = {"ACT_TERROR_HUNTER_FALL_IDLE", "ACT_JUMP", nullptr};
const char* const kHunterPounce[] = {"ACT_TERROR_HUNTER_POUNCE", nullptr};
const char* const kHunterShred[] = {"ACT_TERROR_HUNTER_POUNCE_MELEE", "ACT_TERROR_HUNTER_POUNCE", nullptr};
const char* const kHunterKnockoff[] = {"ACT_TERROR_HUNTER_POUNCE_KNOCKOFF_BACKWARD", "ACT_TERROR_SHOVED_BACKWARD", nullptr};
const char* const kSmokerPrepare[] = {"ACT_TERROR_SMOKER_PREPARE_TONGUE_LAUNCH", nullptr};
const char* const kSmokerSend[] = {"ACT_TERROR_SMOKER_SENDING_OUT_TONGUE", nullptr};
const char* const kSmokerSendIdle[] = {"ACT_TERROR_SMOKER_SENDING_OUT_TONGUE_IDLE", "ACT_IDLE", nullptr};
const char* const kSmokerReel[] = {"ACT_TERROR_SMOKER_REELING_IN_TONGUE_IDLE", "ACT_IDLE", nullptr};
const char* const kSmokerChoke[] = {"ACT_TERROR_SMOKER_CRITICAL_ATTACK_IDLE", "ACT_IDLE", nullptr};
const char* const kSmokerEnd[] = {"ACT_TERROR_SMOKER_END_TONGUE_ATTACK", "ACT_IDLE", nullptr};
const char* const kBoomerVomit[] = {"ACT_SECONDARYATTACK", "ACT_IDLE", nullptr};
const char* const kSpitterSpit[] = {"ACT_TERROR_SPITTER_SPIT", "ACT_IDLE", nullptr};
const char* const kJockeyLeap[] = {"ACT_JOCKEY_POUNCE", "ACT_JUMP", nullptr};
const char* const kJockeyRide[] = {"ACT_TERROR_JOCKEY_RIDE", nullptr};
const char* const kChargerCharge[] = {"ACT_TERROR_CHARGER_CHARGE", "ACT_RUN", nullptr};
const char* const kSpecialIdle[] = {"ACT_IDLE", nullptr};
const char* const kLowIdle[] = {"ACT_CROUCHIDLE", "ACT_IDLE", nullptr};
const char* const kCrouchedRun[] = {"ACT_RUN_CROUCH", "ACT_RUN", nullptr};
// v0.51 [Data] anim_hulk: the punch (AE_ATTACK_HIT at 0.51), the low punch at a survivor on the
// ground, and the throws (AE_ATTACK_HIT: the rock is in his hands; AE_ATTACK_END: it leaves them; [Bin]
// tank_rock_overhead_percent 100: always overhead).
const char* const kTankPunchLow[] = {"ACT_HULK_ATTACK_LOW", nullptr};
const char* const kTankThrow[] = {"ACT_TANK_OVERHEAD_THROW", "ACT_HULK_THROW", nullptr};
// [Data] anim_witch.
const char* const kWitchSit[] = {"ACT_TERROR_WITCH_IDLE", "ACT_IDLE", nullptr};
const char* const kWitchAngry[] = {"ACT_TERROR_WITCH_ANGRY", "ACT_TERROR_WITCH_IDLE", nullptr};
const char* const kWitchAngryHigh[] = {"ACT_TERROR_WITCH_ANGRY_HIGH", "ACT_TERROR_WITCH_ANGRY", nullptr};
const char* const kWitchRun[] = {"ACT_TERROR_RUN_INTENSE", nullptr};
const char* const kWitchRunOnFire[] = {"ACT_TERROR_RUN_ON_FIRE_INTENSE", "ACT_TERROR_RUN_INTENSE", nullptr};  // v0.51.3 [Bin]

const char* const kWitchKill[] = {"ACT_TERROR_WITCH_KILL_LOOP", "ACT_TERROR_ATTACK_CONTINUOUSLY", nullptr};
const char* const kWitchRetreat[] = {"ACT_TERROR_WITCH_RETREAT", "ACT_TERROR_RUN_INTENSE", nullptr};
const char* const kWitchPreRetreat[] = {"ACT_TERROR_WITCH_IDLE_PRE_RETREAT", nullptr};
const char* const kWitchKillDisplay[] = {"ACT_TERROR_WITCH_KILL_DISPLAY", nullptr};

// ---- v0.59.1 the specials' sounds ([Bin] server.dll; the lines are [Data] the game's
// game_sounds_infected_special scripts) ----------------------------------------------------
bool six(const Agent* a) { return a->cls != special::Class::None && !special::boss(a->cls); }
void add_sfx(Agent* a, const char* name) {
    if (a->sfx_n < 4) a->sfx[a->sfx_n++] = name;
}
// [Bin] the voice helper: lock < 0 only plays the line; lock > 0 holds the voice that long;
// lock 0 holds it until the line ends, then 0.2 s.
void say_line(Agent* a, const char* line, float lock) {
    a->say = line;
    if (lock > 0) {
        a->voice_lock = lock;
        a->lock_to_clip = false;
    } else if (lock == 0) {
        a->voice_lock = 0.2f;
        a->lock_to_clip = true;
        a->voice_busy = true;  // until the caller says the line is over
    }
}
bool voice_free(const Agent* a) { return a->voice_lock <= 0 && !(a->lock_to_clip && a->voice_busy); }
float urand(Agent* a, float lo, float hi) { return lo + (hi - lo) * frand(&a->rng); }

void enter_phase(Agent* a, Phase ph, const char* const* clip) {
    a->state = State::Ability;
    a->phase = ph;
    a->phase_t = 0;
    a->anim.stop_gesture();
    if (clip) play_first(a, clip);
    clear_path(a);
}

// v1.0.1 [Data] the Tank's punch is a wrapper too (kSwipe): nothing but layers, which goes over his standing. Until now it
// was all he played, and at its first and last frame, where its layers have no weight, he lay flat: his model's bind
// pose does.
void punch(Agent* a, bool low) {
    if (low && anim::count_activity(*a->rig, kTankPunchLow[0]) > 0) return enter_phase(a, Phase::Punch, kTankPunchLow);
    enter_phase(a, Phase::Punch, kSpecialIdle);
    const anim::SeqRef g = anim::select_weighted(*a->rig, kSwipe, &a->rng);
    if (g.valid()) a->anim.play_gesture(g);
}
bool punched(const Agent* a) { return strcmp(a->activity, kTankPunchLow[0]) == 0 ? a->anim.finished() : !a->anim.gesture_active(); }

// The ability is over: back to the chase (after `cooldown` seconds it may be used again).
void end_ability(Agent* a, float cooldown, const Tuning& t) {
    a->phase = Phase::None;
    a->pin = Pin::None;
    a->victim = -2;
    a->cooldown = cooldown;
    a->fly[0] = a->fly[1] = a->fly[2] = 0;
    a->state = State::Idle;
    a->lurk.act = lurk::Act::Fight;
    a->lurk.strikes = true;
    a->lurk.leaving = false;
    a->lurk.ready_for = a->lurk.left = a->lurk.think_in = 0;
    enter(a, State::Chase, t);
}

// The middle of the survivor's body.
void victim_centre(const Context& ctx, float out[3]) {
    out[0] = ctx.player[0];
    out[1] = ctx.player[1];
    out[2] = ctx.player[2] + (ctx.player_down ? 16.f : 36.f);
}

// A ballistic launch at `speed` horizontally towards `to`, lofted to arrive there (at most
// `max_loft` degrees up). [Ours] the arc; the speeds are [Bin].
void launch(Agent* a, const float to[3], float speed, float max_loft, const Tuning& t) {
    const float dx = to[0] - a->pos[0], dy = to[1] - a->pos[1], dz = to[2] - (a->pos[2] + 32.f);
    const float d = sqrtf(dx * dx + dy * dy);
    const float time = d > 1.f ? d / speed : 0.1f;
    float vz = (dz + 0.5f * t.sp.gravity * time * time) / time;
    const float cap = speed * tanf(max_loft * kPi / 180.f);
    if (vz > cap) vz = cap;
    a->fly[0] = d > 1.f ? dx / d * speed : 0.f;
    a->fly[1] = d > 1.f ? dy / d * speed : 0.f;
    a->fly[2] = vz;
    a->on_ground = false;
    a->yaw_deg = yaw_to(a->pos, to);
    a->smash = -1;
}

constexpr float kWallKickTime = 0.5f, kWallKickAway = 0.2f;
// One step of flight: 0 in the air, 1 landed, 2 hit a wall.
int fly_step(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    const coll::World& w = *ctx.world;
    const uint32_t solid = solid_for(a);
    const float f = move_flat(a, a->fly[0] * dt, a->fly[1] * dt, w, t);
    const bool through = fly_through(a, sqrtf(a->fly[0] * a->fly[0] + a->fly[1] * a->fly[1] + a->fly[2] * a->fly[2]), ctx);  // v0.65.0
    const bool wall = !through && f >= 0.f && f < 0.5f && (a->fly[0] != 0 || a->fly[1] != 0);
    a->fly[2] -= t.sp.gravity * dt;
    const float r = t.hull_radius, mins[3] = {-r, -r, 0}, maxs[3] = {r, r, t.hull_height};
    const float to[3] = {a->pos[0], a->pos[1], a->pos[2] + a->fly[2] * dt};
    coll::Trace tr;
    w.trace(a->pos, to, mins, maxs, solid, &tr);
    if (!tr.start_solid) memcpy(a->pos, tr.end, 12);
    if (!tr.start_solid && tr.fraction < 1.f) {
        if (a->fly[2] < 0) {
            a->on_ground = true;
            a->vz = 0;
            return 1;
        }
        a->fly[2] = 0;  // a ceiling
    }
    if (wall) a->wall_for = kWallKickTime;  // v1.1.0
    return wall ? 2 : 0;
}

// Touching the survivor's body (an upright segment) with ours.
bool touches(const Agent* a, const Context& ctx, float reach) {
    const float c[3] = {a->pos[0], a->pos[1], a->pos[2] + 32.f};
    const float top = ctx.player[2] + (ctx.player_down ? 30.f : 72.f);
    const float z = c[2] < ctx.player[2] ? ctx.player[2] : c[2] > top ? top : c[2];
    const float dx = c[0] - ctx.player[0], dy = c[1] - ctx.player[1], dz = c[2] - z;
    return dx * dx + dy * dy + dz * dz < reach * reach;
}

// v0.65.0 [Bin] a special at what blocks it: looked at for a second (Critical, 1.0 s), clawed once
// aimed at (IsHeadAimingOnTarget: cosine 0.98). CClaw: a swing that hits is over in
// claw_swing_interval 1 s. The Tank punches.
void claw_step(Agent* a, float dt, const Context& ctx, const Tuning&) {
    if (a->smash < 0) return;
    if ((a->smash_t += dt) > 1.f) {
        a->smash = -1;
        return;
    }
    const bool tank = a->cls == special::Class::Tank;
    obst::Obstacle o;
    if (!ctx.obstacle || !ctx.obstacle(a->smash, tank ? obst::By::Tank : obst::By::Infected, &o)) {
        a->smash = -1;
        return;
    }
    if (fabsf(wrap180(a->smash_yaw - a->yaw_deg)) > 11.5f) return;
    if (tank) {
        if (a->swing_in <= 0) punch(a, false);
        return;
    }
    if (a->claw_in > 0) return;
    const anim::SeqRef g = anim::select_weighted(*a->rig, kSwipe, &a->rng);
    if (g.valid()) a->anim.play_gesture(g);
    strike(a, a->smash, obst::Striker::Claw);
    a->claw_in = 1.f;
}

// ---- v0.66.1 the Charger ([Bin] server.dll; docs/SPEC_infected_behaviour.md section 8) --------------

// 0x1043a360: whether it charges at the survivor it is after.
bool sees_a_charge(const Agent* a, const Context& ctx, const Tuning& t) {
    const Tuning::Special& sp = t.sp;
    const float d[3] = {ctx.player[0] - a->pos[0], ctx.player[1] - a->pos[1], ctx.player[2] - a->pos[2]};
    const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], flat = sqrtf(d[0] * d[0] + d[1] * d[1]);
    if (d2 >= sp.charge_far * sp.charge_far || d2 <= sp.charge_near * sp.charge_near || fabsf(d[2]) > sp.charge_height || flat < 1.f) return false;
    const float yr = a->yaw_deg * kPi / 180.f;
    if ((d[0] * cosf(yr) + d[1] * sinf(yr)) / flat < sp.charge_aim) return false;
    // A box of 40 gets there, or as far as something that gives way.
    const float from[3] = {a->pos[0], a->pos[1], a->pos[2] + 36.f}, to[3] = {ctx.player[0], ctx.player[1], ctx.player[2] + 36.f};
    if (ctx.world->charge_blocked(from, to)) return false;  // v1.1.0 [Bin] 0x104394c0: a func_block_charge between the two
    const float lo[3] = {-20.f, -20.f, -20.f}, hi[3] = {20.f, 20.f, 20.f};
    coll::Trace tr;
    ctx.world->trace(from, to, lo, hi, solid_for(a), &tr);
    if (!tr.start_solid && tr.fraction >= 1.f) return true;
    obst::Obstacle o;
    return tr.model >= 0 && ctx.obstacle && ctx.obstacle(tr.model, obst::By::Infected, &o) && o.kind == obst::Kind::Smashable;
}

// The movement of any player on the ground whom nothing pushes: sv_friction 4, sv_stopspeed 75.
void roll_out(Agent* a, float dt) {
    const float v = sqrtf(a->fly[0] * a->fly[0] + a->fly[1] * a->fly[1]);
    const float keep = v > 0.1f ? fmaxf(0.f, v - fmaxf(v, 75.f) * 4.f * dt) / v : 0.f;
    a->fly[0] *= keep;
    a->fly[1] *= keep;
}

// 0x1043bc90: it has seen its chance. While it reacts it turns to the survivor, if that is before it, but no
// longer runs; the charge starts from the speed that is left.
void react(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    const float to = yaw_to(a->pos, ctx.player);
    if (cosf((to - a->yaw_deg) * kPi / 180.f) > 0.6f) turn_toward(a, to, t.yaw_rate, dt);
    if (a->on_ground) roll_out(a, dt);
    move_flat(a, a->fly[0] * dt, a->fly[1] * dt, *ctx.world, t);
}

void begin_charge(Agent* a) {
    enter_phase(a, Phase::Fly, kChargerCharge);
    say_line(a, "ChargerZombie.Charge", -1);  // v0.59.1 [Bin] charger_charge_start
    a->smash = -1;
    a->charge_met = 0;
    a->charge_look = 0.1f;
    memcpy(a->charge_from, a->pos, sizeof a->charge_from);
}

void struck(Agent* a, Agent::Struck::Kind kind, int slot, bool drop, const Tuning& t) {
    if (a->struck_n >= 4) return;
    Agent::Struck& s = a->struck[a->struck_n++];
    s.kind = kind;
    s.slot = static_cast<uint8_t>(slot);
    s.drop = drop;
    s.share = fmaxf(0.5f, fminf(1.f, a->phase_t / t.sp.charge_duration));
    const float v = sqrtf(a->fly[0] * a->fly[0] + a->fly[1] * a->fly[1]);
    const float yr = a->yaw_deg * kPi / 180.f;
    s.dir[0] = v > 1.f ? a->fly[0] / v : cosf(yr);
    s.dir[1] = v > 1.f ? a->fly[1] / v : sinf(yr);
}

// 0x1032cf90, away from a point 12 units before it: thrown back by the wall, as far as its clip goes.
void reel(Agent* a) {
    add_sfx(a, "ChargerZombie.Stagger");
    const float yr = a->yaw_deg * kPi / 180.f;
    a->shove_dir[0] = -cosf(yr);
    a->shove_dir[1] = -sinf(yr);
    play_first(a, kShovedBack);
}

// 0x10331690: the survivor of `slot` is slammed against a wall, or on the ground. It pounds it after 0.75 or 1 s.
void slam(Agent* a, int slot, bool wall, const Tuning& t) {
    const bool carried = a->pin == Pin::Carry;
    struck(a, Agent::Struck::Slammed, slot, wall && carried && a->grab_z - a->pos[2] > 360.f, t);
    add_sfx(a, "ChargerZombie.ImpactHard");
    enter_phase(a, Phase::Pin, wall ? nullptr : kSpecialIdle);
    a->pin = Pin::Slam;
    a->pin_t = 0;
    a->victim = static_cast<int8_t>(slot - 1);
    a->wall_slam = wall;
    a->slam_carried = carried;
    a->tick = wall ? 0.75f : 1.f;
    a->pending_hits = 0;
    a->fly[0] = a->fly[1] = a->fly[2] = 0;
    if (wall) return reel(a);
    const anim::SeqRef g = anim::select_weighted(*a->rig, "ACT_TERROR_SLAM_GROUND", &a->rng);
    if (g.valid()) a->anim.play_gesture(g);
}

// 0x10361d70, 0x10361400: into a wall with nobody in its grip. It staggers if this charge has hit no one.
void crash(Agent* a, const Tuning& t) {
    add_sfx(a, "ChargerZombie.ImpactHard");
    a->crashed = true;
    end_ability(a, t.sp.charge_interval, t);
    if (a->charge_met) return;
    reel(a);
    a->state = State::Shoved;
    a->timer = 0;
    a->pending_hits = a->hits_on_player = 0;
    clear_path(a);
}

// 0x10362fe0, 0x10362740: what gives way to a charge, once: a door takes 1000, a loose prop
// z_charge_prop_damage; something thin or light breaks.
bool charge_through(Agent* a, int model, const Context& ctx) {
    obst::Obstacle o;
    if (model < 0 || model == a->smash || !ctx.obstacle || !ctx.obstacle(model, obst::By::Charger, &o)) return false;
    if (o.kind == obst::Kind::Loose) {  // v1.1.0 pushed on; it is in the way as before
        strike(a, model, obst::Striker::Charge);
        a->smash = model;
        return false;
    }
    if (o.kind != obst::Kind::Smashable && (o.kind != obst::Kind::PropDoor || o.checkpoint)) return false;
    strike(a, model, o.thin ? obst::Striker::Dash : obst::Striker::Charge);
    a->smash = model;
    return true;
}

// One step along its velocity with a player's hull (its own as an infected where that one does not fit),
// raised by a step as in move_flat. It slides along what it meets, and loses the speed into it.
void charge_move(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    const uint32_t solid = solid_for(a);
    float r = 16.f, h = 72.f, left = dt;
    for (int pass = 0; pass < 4 && left > 1e-5f; ++pass) {
        const float mins[3] = {-r, -r, t.step_height}, maxs[3] = {r, r, h};
        const float to[3] = {a->pos[0] + a->fly[0] * left, a->pos[1] + a->fly[1] * left, a->pos[2]};
        coll::Trace tr;
        ctx.world->trace(a->pos, to, mins, maxs, solid, &tr);
        if (tr.start_solid) {
            if (r <= t.hull_radius) return;
            r = t.hull_radius;
            h = t.hull_height;
            continue;
        }
        a->pos[0] = tr.end[0];
        a->pos[1] = tr.end[1];
        if (tr.fraction >= 1.f || charge_through(a, tr.model, ctx)) return;
        const float into = a->fly[0] * tr.normal[0] + a->fly[1] * tr.normal[1];
        if (into < 0) {
            a->fly[0] -= tr.normal[0] * into;
            a->fly[1] -= tr.normal[1] * into;
        }
        left *= 1.f - tr.fraction;
    }
}

// 0x10363880, one step of a charge.
void charge_step(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    const Tuning::Special& sp = t.sp;
    const float yr = a->yaw_deg * kPi / 180.f, fx = cosf(yr), fy = sinf(yr);
    a->anim.set_rate(1.f);
    a->pin_t += dt;
    if (a->on_ground) {
        // The movement of any player with the stick held forward (sv_accelerate 5), at z_charge_max_speed: it
        // does not steer, and nothing speeds it up in the air.
        roll_out(a, dt);
        const float add = sp.charge_max_speed - (a->fly[0] * fx + a->fly[1] * fy);
        if (add > 0) {
            const float go = fminf(add, 5.f * sp.charge_max_speed * dt);
            a->fly[0] += fx * go;
            a->fly[1] += fy * go;
        }
    }
    const float from[2] = {a->pos[0], a->pos[1]};
    float way[2] = {a->fly[0], a->fly[1]};
    charge_move(a, dt, ctx, t);
    {
        const float m[2] = {a->pos[0] - from[0], a->pos[1] - from[1]};
        if (m[0] * m[0] + m[1] * m[1] > 0.01f) way[0] = m[0], way[1] = m[1];
        const float l = sqrtf(way[0] * way[0] + way[1] * way[1]);
        way[0] = l > 0 ? way[0] / l : fx;
        way[1] = l > 0 ? way[1] / l : fy;
    }
    // Whoever stands in its way, each once: taken along, or thrown aside when it already carries someone.
    for (int s = 0; s < ctx.team_n; ++s) {
        const Context::Body& b = ctx.team[s];
        if (!b.up || (a->charge_met & (1u << s))) continue;
        if (fabsf(b.feet[0] - a->pos[0]) > 33.f || fabsf(b.feet[1] - a->pos[1]) > 33.f) continue;
        if (a->pos[2] > b.feet[2] + b.height + 1.f || b.feet[2] > a->pos[2] + 73.f) continue;
        a->charge_met = static_cast<uint8_t>(a->charge_met | (1u << s));
        add_sfx(a, "ChargerZombie.HitPerson");
        if (a->pin == Pin::Carry) {
            struck(a, Agent::Struck::Flung, s, false, t);
            continue;
        }
        const float mid[3] = {b.feet[0], b.feet[1], b.feet[2] + b.height * 0.5f};
        const float to[3] = {mid[0] + way[0] * 34.f, mid[1] + way[1] * 34.f, mid[2]};
        const float lo[3] = {-13.f, -13.f, -24.f}, hi[3] = {13.f, 13.f, 24.f};
        coll::Trace tr;
        ctx.world->trace(mid, to, lo, hi, vmapfmt::MASK_PLAYERSOLID, &tr);
        if (tr.start_solid || tr.fraction < 1.f) return slam(a, s, true, t);  // a wall right behind it
        a->pin = Pin::Carry;
        a->pin_t = 0;
        a->grab_z = a->pos[2];
        a->victim = static_cast<int8_t>(s - 1);
        struck(a, Agent::Struck::Grabbed, s, false, t);
    }
    const bool carries = a->pin == Pin::Carry;
    if (a->on_ground) {
        // What is right in front of it, a body's length further with someone in its grip.
        const float reach = carries ? 24.f : 6.f;
        const float mid[3] = {a->pos[0], a->pos[1], a->pos[2] + 36.f}, to[3] = {mid[0] + fx * reach, mid[1] + fy * reach, mid[2]};
        const float lo[3] = {-15.f, -15.f, -12.f}, hi[3] = {15.f, 15.f, 24.f};
        coll::Trace tr;
        ctx.world->trace(mid, to, lo, hi, carries ? vmapfmt::MASK_PLAYERSOLID : solid_for(a), &tr);
        if ((tr.start_solid || tr.fraction < 1.f) && !charge_through(a, tr.model, ctx)) {
            if (carries) return slam(a, a->victim + 1, true, t);
            if (!tr.start_solid && fabsf(tr.normal[0] * fx + tr.normal[1] * fy) > 0.7f) return crash(a, t);
        }
        if (a->phase_t >= sp.charge_duration) {
            if (carries) return slam(a, a->victim + 1, false, t);
            return end_ability(a, sp.charge_interval, t);
        }
    } else if (a->phase_t > sp.charge_duration + 8.f) {  // [Ours] hung up somewhere in the air
        return end_ability(a, sp.charge_interval, t);
    }
    if (!carries && (a->charge_look -= dt) <= 0) {
        a->charge_look = 0.1f;
        const float m[3] = {a->pos[0] - a->charge_from[0], a->pos[1] - a->charge_from[1], a->pos[2] - a->charge_from[2]};
        memcpy(a->charge_from, a->pos, sizeof a->charge_from);
        if (m[0] * m[0] + m[1] * m[1] + m[2] * m[2] <= 8.f * 8.f) crash(a, t);  // z_charger_impact_epsilon
    }
}

// 0x10342390: which way it pounds next. On the ground first, and always while the survivor is down; else one
// that the place allows, and every other time not the same again.
void next_pound(Agent* a, const Context& ctx, bool first) {
    using P = held::Pound;
    P next = P::Down;
    if (!first && !ctx.player_down) {
        P can[3] = {P::Down};
        int n = 1;
        const float zero[3] = {0, 0, 0}, yr = a->yaw_deg * kPi / 180.f;
        const float up[3] = {a->pos[0], a->pos[1], a->pos[2] + 158.f};
        coll::Trace tr;
        ctx.world->trace(a->pos, up, zero, zero, vmapfmt::MASK_PLAYERSOLID, &tr);
        if (!tr.start_solid && tr.fraction < 1.f && tr.fraction * 158.f >= 148.f) can[n++] = P::Up;
        const float mid[3] = {a->pos[0], a->pos[1], a->pos[2] + 36.f}, on[3] = {mid[0] + cosf(yr) * 62.f, mid[1] + sinf(yr) * 62.f, mid[2]};
        ctx.world->trace(mid, on, zero, zero, vmapfmt::MASK_PLAYERSOLID, &tr);
        if (!tr.start_solid && tr.fraction < 1.f && tr.fraction * 62.f >= 50.f) can[n++] = P::North;
        if (n > 1 && frand(&a->rng) < 0.5f)
            for (int k = 0; k < n; ++k)
                if (can[k] == a->pound) {
                    can[k] = can[--n];
                    break;
                }
        const int k = static_cast<int>(frand(&a->rng) * static_cast<float>(n));
        next = can[k < n ? k : n - 1];
    }
    a->pound = next;
    const int who = ctx.team && ctx.slot >= 0 && ctx.slot < ctx.team_n ? ctx.team[ctx.slot].character : 0;
    const char* const names[] = {held::charger_clip(next, who), "ACT_TERROR_CHARGER_POUND_DOWN", "ACT_TERROR_CHARGER_POUND", nullptr};
    play_first(a, names);
}

// Slammed, then pounded until somebody ends it. It never turns meanwhile.
void pound_step(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    a->pin_t += dt;
    a->anim.set_rate(1.f);
    if (a->pin == Pin::Slam) {
        a->pending_hits = 0;
        if (a->wall_slam && !a->anim.finished()) {
            const float v = a->anim.ground_speed() * dt;
            move_flat(a, a->shove_dir[0] * v, a->shove_dir[1] * v, *ctx.world, t);
        }
        if ((a->tick -= dt) > 0) return;
        a->pin = Pin::Pound;
        a->pin_t = 0;
        a->anim.stop_gesture();
        say_line(a, "ChargerZombie.VocalizePummel", -1);
        return next_pound(a, ctx, true);
    }
    if (a->anim.finished()) next_pound(a, ctx, false);
    // [Data] the pound clips' AE_CHARGER_POUND_IMPACT events are the blows.
    for (; a->pending_hits > 0; --a->pending_hits) a->pin_damage += t.sp.pound_damage;
}

// It no longer runs, but has the speed it ran at.
void coast(Agent* a, const Tuning& t) {
    const float v = a->lurk.act == lurk::Act::Still ? 0.f : move_speed(a, t), yr = a->yaw_deg * kPi / 180.f;
    a->fly[0] = cosf(yr) * v;
    a->fly[1] = sinf(yr) * v;
    a->fly[2] = 0;
}

// From the chase: true when the special starts its ability now.
bool try_ability(Agent* a, const Context& ctx, const Tuning& t) {
    const Tuning::Special& sp = t.sp;
    if (a->cls == special::Class::Tank && ctx.player) {
        // v0.51 [Bin] a punch at a survivor within tank_attack_range (pinned or down too), once
        // the last swing's interval is over; a throw at one farther than tank_throw_allow_range in
        // sight and not down (v1.0.6), every tank_throw_min_interval.
        if (a->swing_in <= 0 && hull_range(a, ctx, t) <= sp.tank_attack_range) {
            punch(a, ctx.player_down);
            a->smash = -1;
            return true;
        }
        const float dx = ctx.player[0] - a->pos[0], dy = ctx.player[1] - a->pos[1], dz = ctx.player[2] - a->pos[2];
        if (a->cooldown <= 0 && !ctx.player_down && dx * dx + dy * dy + dz * dz > sp.tank_throw_range * sp.tank_throw_range &&
            line_of_sight(a, ctx, t)) {
            enter_phase(a, Phase::Throw, kTankThrow);
            a->cooldown = sp.tank_throw_interval;
            a->lets_go = a->rock_kind = 0;
            a->rock_miss = sp.tank_misses ? urand(a, -kPi, kPi) * 0.5f : rock::kNoMiss;
            add_sfx(a, "HulkZombie.Throw.Pickup");
            return true;
        }
        return false;
    }
    if (a->cooldown > 0 || !ctx.player || ctx.player_pinned) return false;
    if (a->cls == special::Class::Charger && ctx.player_spared) return false;  // v1.0.6 [Bin] 0x1043b393
    const float d = dist2d(a->pos, ctx.player), dz = ctx.player[2] - a->pos[2];
    const float d3 = sqrtf(d * d + dz * dz);
    switch (a->cls) {
        case special::Class::Hunter:
            // [Bin] v1.0.6 z_hunter_lunge_distance; [Ours] not at a survivor already down.
            if (d3 > sp.pounce_range || d3 < 48.f || ctx.player_down || !line_of_sight(a, ctx, t)) return false;
            enter_phase(a, Phase::Windup, kHunterCrouch);
            // Crouched for z_pounce_crouch_delay (he may be already), and a moment more by the difficulty.
            a->tick = fmaxf(0.f, sp.pounce_crouch - a->lurk.ready_for) + urand(a, sp.charge_react[0], sp.charge_react[1]);
            a->lurk.leaving = false;
            return true;
        case special::Class::Smoker:
            if (d3 > sp.tongue_range || d3 < 64.f || !line_of_sight(a, ctx, t)) return false;
            enter_phase(a, Phase::Windup, kSmokerPrepare);
            say_line(a, "SmokerZombie.Warn", 0);  // v0.59.1 [Bin] aiming at its victim
            return true;
        case special::Class::Boomer:
            if (d3 > sp.vomit_range || !line_of_sight(a, ctx, t)) return false;
            enter_phase(a, Phase::Windup, kBoomerVomit);
            say_line(a, "BoomerZombie.Warn", 0);  // v0.59.1 [Bin] aiming its vomit
            return true;
        case special::Class::Spitter:
            if (d3 > sp.spit_range || d3 < 96.f || !line_of_sight(a, ctx, t)) return false;
            enter_phase(a, Phase::Windup, kSpitterSpit);
            return true;
        case special::Class::Jockey:
            if (d3 > sp.leap_range || ctx.player_down || !line_of_sight(a, ctx, t)) return false;
            coast(a, t);
            enter_phase(a, Phase::Windup, kSpecialIdle);
            a->tick = urand(a, sp.charge_react[0], sp.charge_react[1]);  // v1.0.6
            return true;
        case special::Class::Charger:
            if (ctx.player_down || !sees_a_charge(a, ctx, t)) return false;
            coast(a, t);
            enter_phase(a, Phase::Windup, kSpecialIdle);
            a->lurk.waits = false;
            a->tick = urand(a, sp.charge_react[0], sp.charge_react[1]);
            return true;
        default:
            return false;
    }
}

void look_about(Agent* a, float dt, const Context& ctx, const Tuning& t);

void special_step(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    const Tuning::Special& sp = t.sp;
    a->phase_t += dt;
    a->pin_damage = 0;
    a->shots = 0;
    const bool has_victim = ctx.player != nullptr;
    // Lost the survivor (dead, gone): let go.
    if (!has_victim) {
        end_ability(a, 1.f, t);
        return;
    }
    bool moved_by_us = false;  // position set here (riding, flying): no ground settle
    switch (a->cls) {
        case special::Class::Hunter:
            if (a->phase == Phase::Windup) {
                turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
                if (a->lurk.flee) {  // v1.0.6 hurt while he gets ready: away, if there is a place
                    a->lurk.think_in = 0;
                    look_about(a, dt, ctx, t);
                    a->lurk.flee = false;
                    if (a->lurk.act == lurk::Act::Leap) {
                        a->phase = Phase::None;
                        a->state = State::Idle;
                        enter(a, State::Chase, t);
                        break;
                    }
                    a->lurk.act = lurk::Act::Fight;
                }
                if (a->phase_t >= a->tick) {
                    if (!line_of_sight(a, ctx, t) || ctx.player_pinned) {
                        end_ability(a, 0.5f, t);
                        break;
                    }
                    enter_phase(a, Phase::Fly, kHunterLunge);
                    // v0.59.1 [Bin] HunterZombie.Pounce, or HunterZombie.Lunge within 1.5 s of it.
                    if (a->pounce_said >= 0 && a->pounce_said < 1.5f) {
                        say_line(a, "HunterZombie.Lunge", -1);
                    } else {
                        say_line(a, "HunterZombie.Pounce", -1);
                        a->pounce_said = 0;
                    }
                    float c[3];
                    victim_centre(ctx, c);
                    memcpy(a->aim, c, 12);
                    launch(a, c, sp.pounce_speed, sp.pounce_max_loft, t);
                }
            } else if (a->phase == Phase::Fly) {
                moved_by_us = true;
                if (!a->lurk.leaving && !ctx.player_pinned && !ctx.player_down && touches(a, ctx, 40.f)) {
                    enter_phase(a, Phase::Pin, kHunterPounce);
                    a->pin = Pin::Pounce;
                    add_sfx(a, "HunterZombie.Pounce.Hit");  // v0.59.1 [Bin]
                    a->tick = -sp.pounce_delay;  // [Bin] z_pounce_damage_delay before the first
                    memcpy(a->pos, ctx.player, 12);
                    a->on_ground = true;
                    break;
                }
                if (a->anim.finished()) play_first(a, kHunterFall);
                const int r = fly_step(a, dt, ctx, t);
                if (r == 1) {  // v0.59.1 [Bin] landed with no one under it
                    if (!a->lurk.leaving) add_sfx(a, "HunterZombie.Pounce.Miss");
                    add_sfx(a, "HunterZombie.LungeLand");
                }
                if (r != 0 || a->phase_t > 3.f) {
                    if (r == 2) {  // [Ours] off a wall: drop
                        a->fly[0] = a->fly[1] = 0;
                        if (a->phase_t <= 3.f) break;
                    }
                    end_ability(a, sp.lunge_again, t);
                }
            } else if (a->phase == Phase::Pin) {
                moved_by_us = true;
                memcpy(a->pos, ctx.player, 12);
                if (a->anim.finished()) play_first(a, kHunterShred);
                if ((a->tick += dt) >= sp.pounce_interval) {  // [Bin] z_pounce_damage every z_pounce_damage_interval
                    a->tick -= sp.pounce_interval;
                    a->pin_damage += sp.pounce_damage;
                }
            } else if (a->phase == Phase::Recover) {
                if (a->anim.finished() || a->phase_t > sp.pounce_stagger + 1.f) end_ability(a, sp.lunge_again, t);
            }
            break;
        case special::Class::Jockey:
            if (a->phase == Phase::Windup) {
                react(a, dt, ctx, t);
                if ((a->tick -= dt) > 0) break;
                if (ctx.player_pinned || ctx.player_down || !line_of_sight(a, ctx, t)) {
                    end_ability(a, 0, t);
                    break;
                }
                enter_phase(a, Phase::Fly, kJockeyLeap);
                float c[3];
                victim_centre(ctx, c);
                launch(a, c, sp.leap_speed, 45.f, t);  // [Bin] jockey_pounce_max_loft_angle 45
            } else if (a->phase == Phase::Fly) {
                moved_by_us = true;
                if (!ctx.player_pinned && !ctx.player_down && touches(a, ctx, 40.f)) {
                    enter_phase(a, Phase::Pin, kJockeyRide);
                    a->pin = Pin::Ride;
                    a->tick = -sp.ride_delay;  // [Bin] z_jockey_ride_damage_delay
                    memcpy(a->pos, ctx.player, 12);
                    a->on_ground = true;
                    break;
                }
                const int r = fly_step(a, dt, ctx, t);
                if (r == 2) a->fly[0] = a->fly[1] = 0;
                if (r == 1 || a->phase_t > 3.f) end_ability(a, sp.leap_again, t);  // [Bin] z_jockey_leap_again_timer
            } else if (a->phase == Phase::Pin) {
                moved_by_us = true;
                memcpy(a->pos, ctx.player, 12);
                a->yaw_deg = atan2f(a->ride_dir[1], a->ride_dir[0]) * 180.f / kPi;
                if ((a->tick += dt) >= sp.ride_interval) {
                    a->tick -= sp.ride_interval;
                    a->pin_damage += sp.ride_damage;
                }
            } else {
                if (a->anim.finished() || a->phase_t > 1.5f) end_ability(a, sp.leap_again, t);
            }
            break;
        case special::Class::Smoker: {
            const bool sees = line_of_sight(a, ctx, t);
            const float d = dist2d(a->pos, ctx.player);
            if (a->phase == Phase::Windup) {
                turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
                if (a->phase_t >= sp.tongue_aim) {  // v1.0.6 [Bin] (until now the clip's end, if that was sooner)
                    if (!sees || ctx.player_pinned) {
                        end_ability(a, 1.f, t);
                        break;
                    }
                    enter_phase(a, Phase::Fly, kSmokerSend);
                    memcpy(a->aim, ctx.player, 12);
                    add_sfx(a, "SmokerZombie.TongueAttack");  // v0.59.1 [Bin] (TongueFly loops while it flies)
                }
            } else if (a->phase == Phase::Fly) {
                // [Bin] the tongue flies at tongue_fly_speed; it grabs if the survivor is still
                // in sight when it gets there.
                turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
                if (a->anim.finished()) play_first(a, kSmokerSendIdle);
                const float dz = ctx.player[2] - a->pos[2];
                if (a->phase_t * sp.tongue_speed >= sqrtf(d * d + dz * dz)) {
                    if (!sees || ctx.player_pinned || sqrtf(d * d + dz * dz) > sp.tongue_range) {
                        enter_phase(a, Phase::Recover, kSmokerEnd);
                        a->cooldown = sp.tongue_miss_delay;  // [Bin] tongue_miss_delay
                        break;
                    }
                    enter_phase(a, Phase::Pin, kSmokerReel);
                    a->pin = d < sp.choke_range ? Pin::Choke : Pin::Tongue;
                    add_sfx(a, "SmokerZombie.TongueHit");  // v0.59.1 [Bin]
                    if (a->pin == Pin::Tongue) add_sfx(a, "SmokerZombie.TongueRetract");  // [Bin] the pull starts
                    if (a->pin == Pin::Choke) play_first(a, kSmokerChoke);
                    a->tick = 0;
                    a->hurt_in_pin = 0;
                    a->los_lost = 0;
                    a->progress_t = 0;
                    memcpy(a->pin_from, ctx.player, 12);
                }
            } else if (a->phase == Phase::Pin) {
                turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
                a->los_lost = sees ? 0.f : a->los_lost + dt;
                // [Bin] freed by damage to the Smoker (tongue_break_from_damage_amount) or out
                // of sight for tongue_los_forgiveness_time.
                if (a->hurt_in_pin >= sp.tongue_break_damage || a->los_lost > sp.tongue_los_forgive) {
                    enter_phase(a, Phase::Recover, kSmokerEnd);
                    a->pin = Pin::None;
                    a->cooldown = sp.tongue_hit_delay;
                    break;
                }
                if (a->pin == Pin::Tongue) {
                    if ((a->tick += dt) >= 1.f) {  // [Ours] the drag damage once a second
                        a->tick -= 1.f;
                        a->pin_damage += sp.tongue_drag_damage;
                    }
                    // [Bin] no progress (snagged on something) for the early-choke delay: choked
                    // where they are; reeled in close: choked at the Smoker.
                    const float moved = dist2d(a->pin_from, ctx.player);
                    if (moved >= sp.tongue_no_progress) {
                        memcpy(a->pin_from, ctx.player, 12);
                        a->progress_t = 0;
                    } else {
                        a->progress_t += dt;
                    }
                    if (d < sp.choke_range || a->progress_t > sp.tongue_no_progress_time) {
                        a->pin = Pin::Choke;
                        a->tick = 0;
                        play_first(a, kSmokerChoke);
                    }
                } else if ((a->tick += dt) >= sp.tongue_choke_interval) {
                    a->tick -= sp.tongue_choke_interval;
                    a->pin_damage += sp.tongue_choke_damage;
                }
            } else if (a->phase == Phase::Recover) {
                if (a->anim.finished() || a->phase_t > 2.f) end_ability(a, a->cooldown, t);
            }
            break;
        }
        case special::Class::Boomer:
            turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
            // [Bin] boomer_vomit_delay, then z_vomit_duration of spray (the crowd tests who is in it).
            if (a->phase_t >= sp.vomit_delay && a->phase_t - dt < sp.vomit_delay) say_line(a, "Vomit.Use", -1);  // v0.59.1 [Bin]
            if (a->phase_t >= sp.vomit_delay && a->phase_t < sp.vomit_delay + sp.vomit_duration) a->shots |= 2;
            if (a->phase_t >= sp.vomit_delay + sp.vomit_duration && (a->anim.finished() || a->phase_t > 4.f))
                end_ability(a, sp.vomit_interval, t);
            break;
        case special::Class::Spitter:
            turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
            if (a->phase == Phase::Windup && a->phase_t >= sp.spit_latency) {  // [Bin] z_spit_latency
                a->phase = Phase::Recover;
                memcpy(a->aim, ctx.player, 12);
                a->shots |= 1;
                say_line(a, "SpitterZombie.Spit", -1);  // v0.59.1 [Bin] the spit ability used
            }
            if (a->phase == Phase::Recover && (a->anim.finished() || a->phase_t > 2.f)) {
                end_ability(a, sp.spit_interval, t);
                lurk::spat(&a->lurk, &a->rng);
            }
            break;
        case special::Class::Charger:
            // v0.66.1 [Bin] the whole charge by the game's rules (until now the range, the start, the speed, the
            // grip and what followed were our own, and the two bodies stood 40 units apart).
            if (a->phase == Phase::Windup) {
                react(a, dt, ctx, t);
                if ((a->tick -= dt) <= 0) begin_charge(a);
            } else if (a->phase == Phase::Fly) {
                charge_step(a, dt, ctx, t);
            } else if (a->phase == Phase::Pin) {
                pound_step(a, dt, ctx, t);
            } else {
                end_ability(a, sp.charge_interval, t);
            }
            break;
        case special::Class::Tank: {
            // v0.51 the punch and the throw: facing the survivor, the clip's AE_ATTACK_HIT is the
            // moment the fist lands or the rock leaves the hand.
            turn_toward(a, a->phase == Phase::Punch && a->smash >= 0 ? a->smash_yaw : yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
            if (a->phase == Phase::Punch) {
                for (; a->pending_hits > 0; --a->pending_hits) {
                    obst::Obstacle o;  // v0.65.0 what it punches at in its way
                    if (a->smash >= 0 && ctx.obstacle && ctx.obstacle(a->smash, obst::By::Tank, &o)) {
                        float mn[3], mx[3];
                        hull_box(a, t, mn, mx);
                        if (obst::gap(o, mn, mx) <= sp.tank_swing_range) {
                            strike(a, a->smash, obst::Striker::Tank);
                            a->shots |= 8;
                        }
                    }
                    // [Bin] tank_swing_range from the hull, within tank_swing_arc of its facing.
                    const float face = wrap180(yaw_to(a->pos, ctx.player) - a->yaw_deg);
                    if (hull_range(a, ctx, t) <= sp.tank_swing_range && fabsf(face) <= sp.tank_swing_arc * 0.5f) {
                        if (a->hits_on_player < 255) ++a->hits_on_player;
                        a->shots |= 8;  // a punch landed
                    }
                }
                if (punched(a)) {
                    a->smash = -1;
                    a->swing_in = (a->shots & 8) || a->tick > 0 ? sp.tank_swing_interval : sp.tank_swing_miss;
                    a->tick = 0;
                    const float keep = a->cooldown;
                    end_ability(a, keep, t);
                } else if (a->shots & 8) {
                    a->tick = 1;  // remembered until the clip ends
                }
            } else {
                // v1.0.6 [Bin] the rock is in his hands from AE_ATTACK_HIT (holds_rock) and leaves them at
                // AE_ATTACK_END, where he looks ([Ours] his eyes are there at once).
                a->pending_hits = 0;
                if (a->lets_go) {
                    a->lets_go = 0;
                    float to[3];
                    victim_centre(ctx, to);
                    const float eye[3] = {a->pos[0], a->pos[1], a->pos[2] + t.eye_height}, still[3] = {0, 0, 0};
                    const float d[3] = {ctx.player[0] - a->pos[0], ctx.player[1] - a->pos[1], ctx.player[2] - a->pos[2]};
                    rock::aim(eye, to, ctx.player_vel ? ctx.player_vel : still, sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), a->rock_miss, a->rock_at);
                    a->shots |= 16;
                    add_sfx(a, "HulkZombie.Throw");
                }
                if (a->anim.finished()) end_ability(a, a->cooldown, t);
            }
            break;
        }
        default:
            end_ability(a, 1.f, t);
            break;
    }
    if (a->state != State::Ability) return;  // ended this step: the chase takes over next step
    if (!moved_by_us) settle(a, dt, *ctx.world, t);
    a->anim.advance(dt, a);
    if (a->cls != special::Class::Charger && a->cls != special::Class::Tank) a->pending_hits = 0;
}

// v0.51 the Witch. Calm: she sits crying; a survivor near her makes her angry ([Bin] the anger
// rule in Tuning::Special), anger falls again without one; at full anger she attacks that
// survivor and never calms down again. She runs at them (z_witch_speed), slashes within
// z_witch_attack_range, and once they are dead she runs off and is gone ([Bin] the retreat
// ranges). [Ours] she needs a line of sight to a survivor to count them as a threat.
// v0.51.3 [Bin] WitchWander (server.dll's wandering Witch, by day):
// - starts at ACT_TERROR_WITCH_WANDER_IDLE, her first area picked 0-1 s later, growl timer 2 s.
// - A survivor within z_witch_wander_personal_space (240) starts a z_witch_wander_personal_time
//   (10 s) timer; while it runs she growls every 1-2 s by the time left (under a quarter:
//   WitchZombie.GrowlHigh, under half: GrowlMedium, else GrowlLow). Run out: she plays
//   ACT_TERROR_WITCH_WANDER_ACQUIRE with WitchZombie.Scream, and once it ends attacks that
//   survivor. Nobody near: the timer stops; WanderWitchZombie.Despair every 4-6 s.
// - Walking: an area within 960 units (shuffled), not hers, at least 36 x 36, within 120 units
//   of her height, not NOTHREAT; the goal a random point in its middle half (+-0.25 of its size
//   from the centre). At ACT_TERROR_WITCH_WANDER_WALK, speed 35. No path: the next try in 3-6 s
//   (whole seconds). Not moved since the last tick on the way: the path is dropped and the next
//   area picked 1-2 s later. Between walks, ACT_TERROR_WITCH_WANDER_IDLE.
// [Ours] "within 960": straight-line distance (the game measures along the mesh) and our own
// path cost (the game's WanderingWitchPathCost); the personal-space survivor is the player
// only; the music cues (z_witch_wander_music_*) and her head turning are not done.
const char* const kWitchWanderIdle[] = {"ACT_TERROR_WITCH_WANDER_IDLE", "ACT_TERROR_WITCH_IDLE", nullptr};
const char* const kWitchWanderWalk[] = {"ACT_TERROR_WITCH_WANDER_WALK", nullptr};
const char* const kWitchWanderAcquire[] = {"ACT_TERROR_WITCH_WANDER_ACQUIRE", nullptr};

bool wander_pick(Agent* a, const Context& ctx, const Tuning& t) {
    if (!ctx.nav || !ctx.nav->ok()) return false;
    const navm::NavMesh& nav = *ctx.nav;
    const int here = nav.find_area(a->pos);
    const float r = t.sp.witch_wander_area_range;
    int cand[256], nc = 0;
    for (uint32_t k = 0; k < nav.area_count() && nc < 256; ++k) {
        const int i = static_cast<int>(k);
        if (i == here) continue;
        const vnavfmt::VnavArea& ar = nav.area(i);
        if (ar.x1 - ar.x0 < 36.f || ar.y1 - ar.y0 < 36.f) continue;
        if (nav.spawn_attr(i) & navm::kNavNoThreat) continue;
        const float cx = (ar.x0 + ar.x1) * 0.5f, cy = (ar.y0 + ar.y1) * 0.5f, cz = nav.height(i, cx, cy);
        if (fabsf(cz - a->pos[2]) > 120.f) continue;
        const float dx = cx - a->pos[0], dy = cy - a->pos[1], dz = cz - a->pos[2];
        if (dx * dx + dy * dy + dz * dz > r * r) continue;
        cand[nc++] = i;
    }
    if (nc > 0) {
        const int i = cand[anim::next_random(&a->rng) % static_cast<uint32_t>(nc)];
        const vnavfmt::VnavArea& ar = nav.area(i);
        const float sx = ar.x1 - ar.x0, sy = ar.y1 - ar.y0;
        float goal[3] = {(ar.x0 + ar.x1) * 0.5f + (frand(&a->rng) - 0.5f) * 0.5f * sx, (ar.y0 + ar.y1) * 0.5f + (frand(&a->rng) - 0.5f) * 0.5f * sy, 0};
        goal[2] = nav.height(i, goal[0], goal[1]);
        if (plan(a, goal, ctx, t)) {
            a->wander_fails = 0;
            return true;
        }
    }
    ++a->wander_fails;
    clear_path(a);
    return false;
}

void witch_wander_step(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    const Tuning::Special& sp = t.sp;
    if (a->provoked) {
        if (strcmp(a->activity, kWitchWanderAcquire[0]) != 0) {
            play_first(a, kWitchWanderAcquire);
            clear_path(a);
            a->say = "WitchZombie.Scream";  // [Data]
        } else if (a->anim.finished()) {
            a->startled = true;  // WitchAttack on the survivor who stayed close
            a->wander = false;
        }
        if (ctx.player) turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
        settle(a, dt, *ctx.world, t);
        a->anim.advance(dt, a);
        a->pending_hits = 0;
        return;
    }
    a->growl_in -= dt;
    bool near = false;
    if (ctx.player) {
        const float dx = ctx.player[0] - a->pos[0], dy = ctx.player[1] - a->pos[1], dz = ctx.player[2] - a->pos[2];
        near = dx * dx + dy * dy + dz * dz <= sp.witch_wander_personal_space * sp.witch_wander_personal_space;
    }
    if (near) {
        if (a->personal_left < 0) {
            a->personal_left = sp.witch_wander_personal_time;
        } else if ((a->personal_left -= dt) <= 0) {
            a->provoked = true;
        } else if (a->growl_in <= 0) {
            const float left = a->personal_left / sp.witch_wander_personal_time;
            a->say = left < 0.25f ? "WitchZombie.GrowlHigh" : left < 0.5f ? "WitchZombie.GrowlMedium" : "WitchZombie.GrowlLow";
            a->growl_in = 1.f + frand(&a->rng);
        }
    } else {
        a->personal_left = -1;
        if (a->growl_in <= 0) {
            a->say = "WanderWitchZombie.Despair";  // [Data]
            a->growl_in = 4.f + 2.f * frand(&a->rng);
        }
    }
    a->wander_in -= dt;
    if (a->path.count == 0 || a->path_next >= a->path.count) {
        if (strcmp(a->activity, kWitchWanderIdle[0]) != 0) play_first(a, kWitchWanderIdle);
        a->state = State::Idle;
        if (a->wander_in <= 0 && !wander_pick(a, ctx, t))
            a->wander_in = static_cast<float>(3 + anim::next_random(&a->rng) % 4u);  // [Bin] RandomInt(3, 6)
        memcpy(a->last_pos, a->pos, 12);
    } else {
        if (dist2d(a->pos, a->last_pos) == 0.f && a->pos[2] == a->last_pos[2] && strcmp(a->activity, kWitchWanderWalk[0]) == 0) {
            clear_path(a);
            a->wander_in = 1.f + frand(&a->rng);
        } else {
            memcpy(a->last_pos, a->pos, 12);
            if (strcmp(a->activity, kWitchWanderWalk[0]) != 0) play_first(a, kWitchWanderWalk);
            a->state = State::Wander;
            if (!follow(a, dt, t.yaw_rate, ctx, t)) clear_path(a);
        }
    }
    settle(a, dt, *ctx.world, t);
    a->anim.advance(dt, a);
    a->pending_hits = 0;
}

void witch_step(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    const Tuning::Special& sp = t.sp;
    a->pending_hits = 0;
    a->say = nullptr;
    a->say_in -= dt;
    if (a->wander && !a->startled) {
        witch_wander_step(a, dt, ctx, t);
        return;
    }
    if (!a->startled) {
        bool threat = false, near = false;
        float factor = 0;
        if (ctx.player) {
            const float dx = ctx.player[0] - a->pos[0], dy = ctx.player[1] - a->pos[1], dz = ctx.player[2] - a->pos[2];
            const float d = sqrtf(dx * dx + dy * dy + dz * dz);
            // [Bin] the survivor aims at her: the view within cos 0.98 of any of her eye, her hull's
            // centre or her feet (CTerrorPlayer's IsLookingAt for an entity, v0.51.3; before, one
            // point 40 up: my own). Her eye and hull are our infected's (t.eye_height, hull_height).
            bool looking = false;
            if (ctx.player_look) {
                const float eye_z = ctx.player[2] + ctx.player_eye_height;
                for (const float up : {t.eye_height, t.hull_height * 0.5f, 0.f}) {
                    const float v[3] = {a->pos[0] - ctx.player[0], a->pos[1] - ctx.player[1], a->pos[2] + up - eye_z};
                    const float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                    if (l > 1e-3f && (ctx.player_look[0] * v[0] + ctx.player_look[1] * v[1] + ctx.player_look[2] * v[2]) / l > 0.98f) looking = true;
                }
            }
            const bool seen = line_of_sight(a, ctx, t);
            // [Bin] hostile: a flashlight aimed at her from within z_witch_flashlight_range in
            // sight, or a weapon fired in the last 0.5 s (the player's fired timer, any range), or
            // within z_witch_personal_space. A hostile survivor counts to
            // z_witch_threat_hostile_range, any other to z_witch_threat_normal_range, each + 50.
            const bool hostile = (ctx.player_flashlight && looking && d < sp.witch_flashlight_range && seen) ||
                                 ctx.player_fired_ago < 0.5f || d < sp.witch_personal_space;
            near = d < sp.witch_personal_space && seen;
            const float range = (hostile ? sp.witch_hostile_range : sp.witch_normal_range) + 50.f;
            if (d <= range && seen) {
                threat = true;
                factor = 1.f;
                // [Bin] z_witch_hostile_at_me_anger when a hostile survivor looks at her, half of it
                // when not.
                if (hostile) factor = looking ? sp.witch_at_me_anger : sp.witch_at_me_anger * 0.5f;
                // [Bin] beyond the normal range the rate falls off linearly to the hostile range.
                if (d > sp.witch_normal_range)
                    factor *= 1.f - (d - sp.witch_normal_range) / (sp.witch_hostile_range - sp.witch_normal_range);
                if (factor < 0) factor = 0;
                factor *= sp.witch_easy_factor;
            }
        }
        const float before = a->anger;
        if (threat) a->anger += sp.witch_anger_rate * factor * dt;
        else a->anger -= sp.witch_relax_rate * dt;
        if (a->anger < 0) a->anger = 0;
        if (threat && a->anger >= 1.f) {
            a->anger = 1.f;
            a->startled = true;
            a->say = "WitchZombie.Rage";  // [Data]
            a->say_in = 1.f + frand(&a->rng);
        } else {
            if (a->anger <= 0) {
                // [Bin] calm: crying (ACT_TERROR_WITCH_IDLE), WitchZombie.Despair every 4-6 s;
                if (strcmp(a->activity, kWitchSit[0]) != 0) play_first(a, kWitchSit);
                if (a->say_in <= 0) {
                    a->say = "WitchZombie.Despair";
                    a->say_in = 4.f + 2.f * frand(&a->rng);
                }
            } else {
                if (before <= 0) {
                    // Just turned angry. [Bin] someone in her personal space and in sight:
                    // WitchZombie.Surprised, her first growl a second later; else the growl at once.
                    if (near) {
                        a->say = "WitchZombie.Surprised";
                        a->say_in = 1.f;
                    } else {
                        a->say_in = 0;
                    }
                    play_first(a, kWitchAngry);
                }
                // [Bin] the pose switches at 0.54 either way.
                if (a->anger >= sp.witch_angry_high && strcmp(a->activity, kWitchAngryHigh[0]) != 0) play_first(a, kWitchAngryHigh);
                if (a->anger < sp.witch_angry_high && strcmp(a->activity, kWitchAngry[0]) != 0) play_first(a, kWitchAngry);
                // [Bin] the growl for the anger; crossing up into a higher one this step: at once.
                const char* g = a->anger < sp.witch_growl_low      ? "WitchZombie.GrowlLow"
                                : a->anger < sp.witch_growl_medium ? "WitchZombie.GrowlMedium"
                                                                   : "WitchZombie.GrowlHigh";
                const bool rose = (a->anger >= sp.witch_growl_medium && before < sp.witch_growl_medium) ||
                                  (a->anger >= sp.witch_growl_low && before < sp.witch_growl_low);
                if (rose && a->say_in > 0 && a->say == nullptr) a->say_in = 0;
                if (a->say_in <= 0 && a->say == nullptr) {
                    a->say = g;
                    a->say_in = a->anger < sp.witch_growl_medium ? 0.75f + 0.75f * frand(&a->rng) : 1.5f + 0.5f * frand(&a->rng);
                }
                if (threat) turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate * 0.25f, dt);
            }
            settle(a, dt, *ctx.world, t);
            a->anim.advance(dt, nullptr);
            return;
        }
    }
    if (a->retreating || !ctx.player) {
        // [Bin] WitchRetreat: ACT_TERROR_WITCH_IDLE_PRE_RETREAT where she stands, then off at
        // ACT_TERROR_WITCH_RETREAT; WitchZombie.RetreatHorror at once and every 1.5-2.5 s. The
        // crowd removes her after z_witch_retreat_min_duration with no survivor within
        // z_witch_retreat_exit_range, unseen for z_witch_retreat_exit_hidden_duration.
        if (!a->retreating) {
            a->retreating = true;
            a->retreat_t = a->unseen_t = 0;
            a->say_in = 0;
            a->kill_phase = 0;
            play_first(a, kWitchPreRetreat);
            clear_path(a);
            a->repath_in = 0;
        }
        a->retreat_t += dt;
        const bool seen_now = ctx.player && line_of_sight(a, ctx, t);
        a->unseen_t = seen_now ? 0.f : a->unseen_t + dt;
        if (a->say_in <= 0 && a->say == nullptr) {
            a->say = "WitchZombie.RetreatHorror";  // [Data]
            a->say_in = 1.5f + frand(&a->rng);
        }
        if (strcmp(a->activity, kWitchPreRetreat[0]) == 0 && !a->anim.finished()) {
            settle(a, dt, *ctx.world, t);
            a->anim.advance(dt, a);
            a->pending_hits = 0;
            return;
        }
        if (strcmp(a->activity, kWitchRetreat[0]) != 0) play_first(a, kWitchRetreat);
        if ((a->repath_in -= dt) <= 0 || a->path_next >= a->path.count) {
            a->repath_in = 3.f;
            bool ok = false;
            if (ctx.nav && ctx.nav->ok()) {
                const int from = ctx.nav->find_area(a->pos);
                uint32_t r = a->rng;
                for (int k = 0; k < 8 && !ok; ++k) {
                    const int to = ctx.nav->random_reachable(from, sp.witch_retreat_min * 2.f, &r, navm::NavMesh::kInfected);
                    if (to < 0) continue;
                    const vnavfmt::VnavArea& ar = ctx.nav->area(to);
                    float g[3] = {(ar.x0 + ar.x1) * 0.5f, (ar.y0 + ar.y1) * 0.5f, 0};
                    g[2] = ctx.nav->height(to, g[0], g[1]);
                    if (ctx.player && dist2d(g, ctx.player) < sp.witch_retreat_min) continue;
                    ok = plan(a, g, ctx, t);
                }
                a->rng = r;
            }
            if (!ok) a->repath_in = 1.f;
        }
        follow(a, dt, t.yaw_rate, ctx, t);
        settle(a, dt, *ctx.world, t);
        a->anim.advance(dt, a);
        a->pending_hits = 0;
        return;
    }
    // [Bin] WitchKillIncapVictim: the victim moved over 60 units ends it (back to the attack).
    if (a->kill_phase && (!ctx.player_down || dist2d(a->kill_at, ctx.player) > 60.f)) {
        a->kill_phase = 0;
        a->frenzy = false;
    }
    if (a->kill_phase == 1 && a->anim.finished()) {
        // [Bin] then the kill loop (ACT_TERROR_WITCH_KILL_LOOP): WitchZombie.Scream as it starts,
        // WitchZombie.KillingFrenzy after 1 s and every 0.5-1 s after.
        a->kill_phase = 2;
        a->kill_t = 1.f;
        a->say = "WitchZombie.Scream";
        play_first(a, kWitchKill);
        a->state = State::Attack;
    }
    if (a->kill_phase) {
        if (a->kill_phase == 2 && (a->kill_t -= dt) <= 0) {
            a->say = "WitchZombie.KillingFrenzy";
            a->kill_t = 0.5f + 0.5f * frand(&a->rng);
        }
        turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
        settle(a, dt, *ctx.world, t);
        a->anim.advance(dt, a);
        for (; a->pending_hits > 0; --a->pending_hits)
            if (hull_range(a, ctx, t) <= sp.witch_attack_range && a->hits_on_player < 255) ++a->hits_on_player;
        return;
    }
    // [Bin] WitchAttack: WitchZombie.Rage every 1-2 s.
    if (a->say_in <= 0 && a->say == nullptr) {
        a->say = "WitchZombie.Rage";
        a->say_in = 1.f + frand(&a->rng);
    }
    const float range = hull_range(a, ctx, t);
    if (range <= sp.witch_attack_range && ctx.player_down && !a->frenzy) {
        // [Bin] her victim incapacitated: WitchZombie.RageBeforeKillingFrenzy and
        // ACT_TERROR_WITCH_KILL_DISPLAY played through where she stands, then the kill.
        a->frenzy = true;
        a->say = "WitchZombie.RageBeforeKillingFrenzy";
        a->kill_phase = 1;
        a->kill_at[0] = ctx.player[0];
        a->kill_at[1] = ctx.player[1];
        play_first(a, kWitchKillDisplay);
        a->state = State::Attack;
        clear_path(a);
        settle(a, dt, *ctx.world, t);
        a->anim.advance(dt, a);
        a->pending_hits = 0;
        return;
    }
    // v0.51.3 [Bin] WitchAttack: she runs her path at the victim the whole time
    // (ACT_TERROR_RUN_INTENSE; ACT_TERROR_RUN_ON_FIRE_INTENSE burning; ACT_TERROR_CROUCH_RUN_INTENSE
    // crouched, not modelled: our agents never crouch) and, within 1.5 x
    // z_witch_attack_range of a victim she can see, swings ACT_TERROR_ATTACK as a gesture over the
    // run, again each time it has ended. (0.51.0 stopped her for a full-body
    // ACT_TERROR_ATTACK_CONTINUOUSLY within the range: my own.)
    const char* const* run = a->burning ? kWitchRunOnFire : kWitchRun;
    if (a->state != State::Chase || strcmp(a->activity, run[0]) != 0) {
        play_first(a, run);
        a->state = State::Chase;
        clear_path(a);
        a->repath_in = 0;
    }
    if ((a->repath_in -= dt) <= 0 || a->path_next >= a->path.count) {
        a->repath_in = t.repath_period;
        plan(a, ctx.player, ctx, t, true);
    }
    if (a->path.count > 0) follow(a, dt, t.yaw_rate, ctx, t);
    else turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
    // v0.65.0 [Bin] 0x1041f0c0: the same swing at what is in her way.
    if (a->smash >= 0 && (a->smash_t += dt) > 1.f) a->smash = -1;
    if ((a->smash >= 0 || (range <= 1.5f * sp.witch_attack_range && line_of_sight(a, ctx, t))) && !a->anim.gesture_active()) {
        const anim::SeqRef g = anim::select_weighted(*a->rig, kSwipe, &a->rng);
        if (g.valid()) a->anim.play_gesture(g);
    }
    settle(a, dt, *ctx.world, t);
    a->anim.advance(dt, a);
    // Her slashes: each AE_ATTACK_HIT within reach is a hit (the crowd applies z_witch_damage, or
    // z_witch_damage_per_kill_hit at a survivor on the ground).
    for (; a->pending_hits > 0; --a->pending_hits) {
        if (hull_range(a, ctx, t) <= sp.witch_attack_range && a->hits_on_player < 255) ++a->hits_on_player;
        if (a->smash >= 0) strike(a, a->smash, obst::Striker::Witch);
    }
}

}  // namespace

// ---- v0.65.0 what it ran into (obstacle.h, docs/SPEC_breakables.md) --------------------------
// The blows go to the crowd: agents think side by side, and the map's entities change only after.
void strike(Agent* a, int model, obst::Striker who, int n) {
    for (int i = 0; i < a->blow_count; ++i) {
        Agent::Blow& b = a->blows[i];
        if (b.model != model || b.who != who) continue;
        b.count = static_cast<uint8_t>(b.count + n > 255 ? 255 : b.count + n);
        return;
    }
    if (a->blow_count >= 4) return;
    Agent::Blow& b = a->blows[a->blow_count++];
    b.model = model;
    b.who = who;
    b.count = static_cast<uint8_t>(n);
}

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
        case State::Ability: return "ability";
        case State::Smash: return "smash";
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

float ray_hitboxes(const vchrfmt::VchrView& v, const float* skin, const float a[3], const float d[3], float tmax, int* group, int* hitbox) {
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
            if (hitbox) *hitbox = static_cast<int>(h);
        }
    }
    return best;
}

// The boxes touch as long as their shadows do on each of the 15 axes that can part them: the time both do is what the
// spans of all axes have in common.
float sweep_hitboxes(const vchrfmt::VchrView& v, const float* skin, const float a[3], const float d[3], float half, float tmax, int* group,
                     int* hitbox) {
    float best = -1;
    for (uint32_t h = 0; h < v.header->hitboxes.count; ++h) {
        const vchrfmt::VchrHitbox& hb = v.hitboxes[h];
        const float* S = skin + hb.bone * 12;
        const float* P = v.bones[hb.bone].pose_to_bone;
        float la[3], ld[3], w[3][3], e[3];  // in the bone's space: the way, and the swept box' own axes
        to_bone(S, P, a, false, la);
        to_bone(S, P, d, true, ld);
        for (int c = 0; c < 3; ++c) {
            const float x[3] = {c == 0 ? 1.f : 0.f, c == 1 ? 1.f : 0.f, c == 2 ? 1.f : 0.f};
            to_bone(S, P, x, true, w[c]);
            la[c] -= (hb.mins[c] + hb.maxs[c]) * 0.5f;
            e[c] = (hb.maxs[c] - hb.mins[c]) * 0.5f;
        }
        float t0 = 0, t1 = best >= 0 ? best : tmax;
        auto axis = [&](const float n[3]) {
            const float r = e[0] * fabsf(n[0]) + e[1] * fabsf(n[1]) + e[2] * fabsf(n[2]) +
                            half * (fabsf(n[0] * w[0][0] + n[1] * w[0][1] + n[2] * w[0][2]) + fabsf(n[0] * w[1][0] + n[1] * w[1][1] + n[2] * w[1][2]) +
                                    fabsf(n[0] * w[2][0] + n[1] * w[2][1] + n[2] * w[2][2]));
            const float p = n[0] * la[0] + n[1] * la[1] + n[2] * la[2], q = n[0] * ld[0] + n[1] * ld[1] + n[2] * ld[2];
            if (fabsf(q) < 1e-7f) return fabsf(p) <= r;
            float x = (-r - p) / q, y = (r - p) / q;
            if (x > y) {
                const float s = x;
                x = y;
                y = s;
            }
            if (x > t0) t0 = x;
            if (y < t1) t1 = y;
            return t0 <= t1;
        };
        bool on = true;
        for (int c = 0; c < 3 && on; ++c) {
            const float x[3] = {c == 0 ? 1.f : 0.f, c == 1 ? 1.f : 0.f, c == 2 ? 1.f : 0.f};
            on = axis(x) && axis(w[c]);
        }
        for (int c = 0; c < 3 && on; ++c) {
            const float* u = w[c];  // across it and each of the hitbox' own
            const float n0[3] = {0, u[2], -u[1]}, n1[3] = {-u[2], 0, u[0]}, n2[3] = {u[1], -u[0], 0};
            for (const float* n : {n0, n1, n2})
                if (on && n[0] * n[0] + n[1] * n[1] + n[2] * n[2] > 1e-6f) on = axis(n);
        }
        if (!on || (best >= 0 && t0 >= best)) continue;
        best = t0;
        if (group) *group = hb.group;
        if (hitbox) *hitbox = static_cast<int>(h);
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

bool catch_fire(Agent* a, const Tuning& t) {
    if (a->burn_run > 0) {  // [Bin] 0x10414ed0
        a->burn_turn_for = 0.3f + 0.3f * frand(&a->rng);
        return false;
    }
    if (a->state == State::Dead || a->cls != special::Class::None) return false;
    a->anim.stop_gesture();
    if (!play_first(a, kRunOnFire)) return damage(a, a->health + 1.f, false, a->pos, t, 0, false);
    a->health = 0;
    a->head_shot = false;
    a->death_tag = "";
    a->death_clip = true;
    a->state = State::Dead;
    a->dead_for = 0;
    a->pending_hits = a->hits_on_player = 0;
    a->burn_run = 5.f + 3.f * frand(&a->rng);
    a->burn_turn = -40.f + 80.f * frand(&a->rng);
    a->burn_turn_for = 0;
    clear_path(a);
    return true;
}

namespace {
// v0.59.1 [Bin] 0x10306950 at most every 0.7 s: PainShort for bullets, clubs and shoves, else Pain (the Charger has Pain only);
// the voice to the line's end.
void cry(Agent* a, bool short_pain) {
    if (a->pain_in > 0) return;
    a->pain_in = 0.7f;
    static const char* const kPain[] = {nullptr, "SmokerZombie.Pain", "BoomerZombie.Pain", "HunterZombie.Pain",
                                        "SpitterZombie.Pain", "JockeyZombie.Pain", "ChargerZombie.Pain"};
    static const char* const kShort[] = {nullptr, "SmokerZombie.PainShort", "BoomerZombie.PainShort", "HunterZombie.PainShort",
                                         "SpitterZombie.PainShort", "JockeyZombie.PainShort", "ChargerZombie.Pain"};
    say_line(a, (short_pain ? kShort : kPain)[static_cast<int>(a->cls)], 0);
}
}  // namespace

bool damage(Agent* a, float amount, bool headshot, const float from[3], const Tuning& t, int group, bool short_pain, uint32_t by_infected) {
    if (a->state == State::Dead) {
        // [Bin] 0x10414ed0: one that runs on fire falls to a hit in the head and to nothing else.
        if (a->burn_run <= 0 || (!headshot && group != 1)) return false;
        a->burn_run = 0;
        a->head_shot = true;
        a->death_tag = hit_tag(1, a->pos, a->yaw_deg, from);
        const anim::SeqRef s = anim::select_weighted_tagged(*a->rig, kDieRunning[0], a->death_tag, &a->rng);
        a->death_clip = s.valid();
        if (s.valid()) {
            a->anim.play(s);
            a->activity = kDieRunning[0];
        }
        return false;
    }
    if (a->cls != special::Class::None) {
        // v0.50: specials have health ([Bin] z_<class>_health); a head hit is not fatal by
        // itself (what it adds is in bullet_factor).
        headshot = false;
        if (a->cls == special::Class::Witch) a->startled = true;  // [Obs] hurting her makes her attack
        if (a->pin != Pin::None) a->hurt_in_pin += amount;
    } else if (headshot && !cmind::dies_by_the_head(a->mind)) {
        headshot = false;  // v1.0.6
    }
    a->health -= amount;
    if (six(a)) {
        using C = special::Class;
        if (a->health <= 0.f) {
            // v0.59.1 [Bin] the death: <Class>Zombie.Death; the Smoker's cloud
            // (SmokerZombie.Explode) and the Boomer's burst (BoomerZombie.Detonate).
            static const char* const kDeath[] = {nullptr, "SmokerZombie.Death", nullptr, "HunterZombie.Death",
                                                 "SpitterZombie.Death", "JockeyZombie.Death", "ChargerZombie.Death"};
            if (kDeath[static_cast<int>(a->cls)]) say_line(a, kDeath[static_cast<int>(a->cls)], -1);
            if (a->cls == C::Smoker) add_sfx(a, "SmokerZombie.Explode");
            if (a->cls == C::Boomer) add_sfx(a, "BoomerZombie.Detonate");
            a->loop = nullptr;
        } else {
            cry(a, short_pain);
            a->lurk.hurt = true;
            // v1.0.6 [Bin] 0x104455c0 hurt, a Hunter makes off; not by fire.
            if (a->cls == C::Hunter && (a->state == State::Chase || a->phase == Phase::Windup) && a->lurk.act != lurk::Act::Leap && (short_pain || !a->burning)) a->lurk.flee = true;
        }
    }
    if (!headshot && a->health > 0.f) {
        // [Ours] a hurt calm agent turns on the shooter.
        if (a->cls == special::Class::None) cmind::hurt(a, from, by_infected, t);
        else if (calm(a->state)) enter(a, State::Chase, t);
        return false;
    }
    a->head_shot = headshot || group == 1;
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
    a->phase = Phase::None;
    a->pin = Pin::None;
    a->victim = -2;
    a->dead_for = 0;
    a->pending_hits = a->hits_on_player = 0;
    clear_path(a);
    return true;
}

namespace {
bool counts_shoves(special::Class c) { return c != special::Class::None && c != special::Class::Tank && c != special::Class::Witch; }

int draw_shoves(Agent* a, const Tuning& t) {
    const int lo = t.sp.shove_min, hi = t.sp.shove_max > lo ? t.sp.shove_max : lo;
    const int n = lo + static_cast<int>(frand(&a->rng) * static_cast<float>(hi - lo + 1));
    return n > hi ? hi : n < 1 ? 1 : n > 250 ? 250 : n;
}

void forget_shoves(Agent* a, float dt, const Tuning& t) {
    if (!a->shove_n) return;
    for (int k = 0; k < a->shove_n; ++k) a->shove_left[k] -= dt;
    int old = 0;
    while (old < a->shove_n && a->shove_left[old] <= 0) ++old;
    if (!old) return;
    a->shove_n = static_cast<uint8_t>(a->shove_n - old);
    memmove(a->shove_left, a->shove_left + old, a->shove_n * sizeof a->shove_left[0]);
    if (!a->shove_n) a->shove_most = static_cast<uint8_t>(draw_shoves(a, t));
}

bool note_shove(Agent* a, const Tuning& t) {
    if (!counts_shoves(a->cls)) return false;
    constexpr int kMost = static_cast<int>(sizeof a->shove_left / sizeof a->shove_left[0]);
    if (!a->shove_most) a->shove_most = static_cast<uint8_t>(draw_shoves(a, t));
    if (a->shove_n == kMost) memmove(a->shove_left, a->shove_left + 1, --a->shove_n * sizeof a->shove_left[0]);
    a->shove_left[a->shove_n++] = t.sp.shove_interval;
    return a->shove_n >= a->shove_most;
}
}  // namespace

bool almost_shoved_dead(const Agent& a) {
    return (a.cls == special::Class::Boomer || a.cls == special::Class::Smoker || a.cls == special::Class::Hunter) && a.shove_most && a.shove_n + 1 >= a.shove_most;
}

bool shove(Agent* a, const float from[3], const Tuning& t, bool blast) {
    if (a->state == State::Dead || a->state == State::Climb) return false;
    if (a->cls == special::Class::None) {  // v0.66.6 a survivor's shove may be its last; a blast only staggers it
        if (blast) cmind::stagger(a, from, t);
        else if (cmind::shove(a, from, true, t) == cmind::Shove::Dies) damage(a, a->health + 1.f, false, from, t);
        return false;
    }
    // v0.50 [Bin] z_charger_allow_shove 0: the Charger shrugs shoves off. A special holding a
    // survivor is knocked off them (release); one flying cannot be reached.
    if (!blast && ((a->cls == special::Class::Charger && !t.sp.charger_shoved) || a->cls == special::Class::Tank)) return false;  // v0.51 [Obs] nor the Tank
    if (a->cls == special::Class::Witch) {  // v1.0.6 [Bin] 0x103ee2e4 she does not stagger; [Ours] it startles her
        a->startled = true;
        return false;
    }
    if (a->state == State::Ability && a->phase == Phase::Fly && a->cls != special::Class::Smoker) return false;
    const bool enough = note_shove(a, t);
    if (!enough && six(a)) cry(a, true);  // v1.0.6 [Bin] 0x1032c395
    if (a->cls == special::Class::Hunter) a->lurk.flee = true;  // [Bin] 0x104456a0
    if (a->state == State::Ability) {
        release(a, true, t);
        if (a->state == State::Ability) return enough;  // the knock-off clip plays
    }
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
    if (!play_first(a, names)) return enough;  // no shove clips (the hunter): unaffected
    a->state = State::Shoved;
    a->timer = 0;
    a->pending_hits = a->hits_on_player = 0;  // a swing in progress is cut off
    clear_path(a);
    return enough;
}

void Agent::on_event(const char* name, int32_t id, const char* options) {
    ++events;
    // v0.59.1 [SDK] AE_CL_PLAYSOUND (5004 in older models): the sound script in its options;
    // [Bin] the Charger's pound: AE_CHARGER_POUND_IMPACT ChargerZombie.Pummel (with the blow),
    // AE_CHARGER_POUND_VOCALIZE ChargerZombie.VocalizePummel.
    if (id == 5004 || (name && (strcmp(name, "AE_CL_PLAYSOUND") == 0 || strcmp(name, "AE_SV_PLAYSOUND") == 0))) {
        if (options && options[0]) add_sfx(this, options);
        return;
    }
    if (name && strcmp(name, "AE_CL_CREATE_PARTICLE_EFFECT") == 0) {  // v1.0.6
        if (options && options[0] && clip_fx_n < 4) clip_fx[clip_fx_n++] = options;
        return;
    }
    if (name && strcmp(name, "AE_ATTACK_END") == 0) lets_go = 1;
    if (name && strcmp(name, "AE_CHARGER_POUND_IMPACT") == 0) add_sfx(this, "ChargerZombie.Pummel");
    if (name && strcmp(name, "AE_CHARGER_POUND_VOCALIZE") == 0) say_line(this, "ChargerZombie.VocalizePummel", -1);
    if (strstr(name, "FOOTSTEP")) {
        ++footsteps;
        steps |= strstr(name, "RIGHT") ? 2 : 1;  // v0.65.0
    }
    else if ((strcmp(name, "AE_ATTACK_HIT") == 0 || strcmp(name, "AE_CHARGER_POUND_IMPACT") == 0) && pending_hits < 255) ++pending_hits;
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
    a->say = nullptr;  // v0.59.1: no sounds left from the slot's last occupant
    a->sfx_n = a->clip_fx_n = 0;
    a->loop = nullptr;
    a->events = a->footsteps = 0;
    a->steps = 0;
    a->pending_hits = a->hits_on_player = 0;
    a->speed_scale = 0.9f + 0.2f * frand(&a->rng);  // [Bin] z_speed * RandomFloat(0.9, 1.1)
    a->perceive_in = t.perception_period * frand(&a->rng);  // staggered
    clear_path(a);
    a->state = State::Idle;
    const uint32_t lot = a->rng;
    cmind::begin(a, t);  // v0.66.6 how it is and what it does is common_mind.cpp's
    if (!a->anim.current().valid()) {  // a special infected's body, made one afterwards
        a->rng = lot;
        frand(&a->rng);
        enter(a, State::Idle, t);
    }
    return a->anim.current().valid();
}

// v0.59.1 [Bin] a special's mood (the rule below, in tank_voice's comment): every 0.25 s;
// true when it turns alert.
bool update_mood(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    a->seen_ago = ctx.player && line_of_sight(a, ctx, t) ? 0.f : a->seen_ago + dt;
    if ((a->mood_check -= dt) > 0) return false;
    a->mood_check = 0.25f;
    bool below = false;
    if (ctx.player) {
        const float d[3] = {ctx.player[0] - a->pos[0], ctx.player[1] - a->pos[1], ctx.player[2] - a->pos[2]};
        const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        below = l > 0 && d[2] / l < -0.7071f;
    }
    if (a->mood == 0 && (below || a->seen_ago < 1.f)) {
        a->mood = 1;
        return true;
    }
    if (a->mood == 1 && !below && a->seen_ago > 5.f) a->mood = 0;
    if (a->mood == 2 && a->seen_ago > 25.f) a->mood = 0;
    return false;
}

// v0.51.2 [Bin] the Tank's voice (server.dll's special-infected voice update and mood):
// - mood, every 0.25 s: normal -> alert when it saw a survivor within the last 1 s, or the
//   nearest survivor lies more than 45 degrees below it (direction z < -0.7071); alert -> normal
//   after 5 s without sight unless that survivor is still that far below; engaged -> normal
//   after 25 s.
// - normal: HulkZombie.Growl (one time in four) or HulkZombie.Breathe, the next after 1-2 s;
//   alert or engaged: HulkZombie.Yell, the next after 4-6 s; entering alert: HulkZombie.Yell, the
//   next after 3-5 s. Silent while incapacitated (a Tank is never).
// On fire: HulkZombie.PainFire every 3-5 s instead (v0.51.3). Not yet: what sets "engaged".
void tank_voice(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    if (a->burning) {
        a->seen_ago = ctx.player && line_of_sight(a, ctx, t) ? 0.f : a->seen_ago + dt;
        // v0.51.3 [Bin] on fire, in place of the mood's lines: HulkZombie.PainFire every 3-5 s.
        if ((a->voice_in -= dt) <= 0) {
            a->say = "HulkZombie.PainFire";
            a->voice_in = 3.f + 2.f * frand(&a->rng);
        }
        return;
    }
    if (update_mood(a, dt, ctx, t)) {
        a->say = "HulkZombie.Yell";
        a->voice_in = 3.f + 2.f * frand(&a->rng);
        return;
    }
    if ((a->voice_in -= dt) > 0) return;
    if (a->mood == 0) {
        a->say = frand(&a->rng) < 0.25f ? "HulkZombie.Growl" : "HulkZombie.Breathe";
        a->voice_in = 1.f + frand(&a->rng);
    } else {
        a->say = "HulkZombie.Yell";
        a->voice_in = 4.f + 2.f * frand(&a->rng);
    }
}

// v0.59.1 [Bin] a special's voice, from server.dll's per-frame voice update for the infected
// team (alive, not a ghost), with the voice lock and the next-line timer:
// - on turning alert: SmokerZombie / ChargerZombie / SpitterZombie.Recognize, BoomerZombie.Rage
//   (the voice held 3-5 s).
// - the next line, when both timers are over: the Smoker, while its tongue holds someone,
//   SmokerZombie.Attack (to the line's end, the next in 1-2 s), else SmokerZombie.Breathe (held
//   and next 4-6 s); the Boomer, calm, BoomerZombie.Groan (2-3 s), else BoomerZombie.Voice (to the
//   end, next 1-2 s); the Spitter (not when engaged) and the Charger (not charging)
//   <Class>Zombie.Voice, the next in 3-5 s, held that long when calm, else to the line's end;
//   the Hunter and the Jockey nothing here (next in 4-6 s).
// - the Hunter: pinning, HunterZombie.Pounce.shred (to the end); crouched to pounce,
//   HunterZombie.Warn (held 3-4.5 s) when the survivor looks at it (cos > 0.8), else
//   HunterZombie.Growl (2-3.5 s).
// - the Jockey: JockeyZombie.Recognize whenever the voice is free (held 2-3.5 s); [Est] not
//   while riding (JockeyZombie.Ride loops then).
// - a claw swing: SmokerZombie.Attack, BoomerZombie.Attack, the Hunter PlayerZombie.Attack.
void special_voice(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    using C = special::Class;
    if (!(a->lock_to_clip && a->voice_busy)) a->voice_lock -= dt;
    if (a->voice_lock <= 0) a->lock_to_clip = false;
    if (a->pain_in > 0) a->pain_in -= dt;
    if (a->pounce_said >= 0) a->pounce_said += dt;
    a->voice_in -= dt;
    if (!a->spoke_spawn) {
        // [Bin] spawning (not as a ghost): <Class>Zombie.Alert; the Boomer's gurgle loop too.
        a->spoke_spawn = true;
        static const char* const kAlert[] = {nullptr, "SmokerZombie.Alert", "BoomerZombie.Alert", "HunterZombie.Alert",
                                             "SpitterZombie.Alert", "JockeyZombie.Alert", "ChargerZombie.Alert"};
        say_line(a, kAlert[static_cast<int>(a->cls)], 0);
    }
    a->loop = a->cls == C::Boomer ? "BoomerZombie.Gurgle" : a->cls == C::Jockey && a->pin == Pin::Ride ? "JockeyZombie.Ride"
              : a->cls == C::Smoker && a->phase == Phase::Fly                                    ? "SmokerZombie.TongueFly"
                                                                                                  : nullptr;
    if (update_mood(a, dt, ctx, t) && voice_free(a)) {
        const char* r = a->cls == C::Smoker ? "SmokerZombie.Recognize" : a->cls == C::Charger ? "ChargerZombie.Recognize"
                      : a->cls == C::Spitter ? "SpitterZombie.Recognize" : a->cls == C::Boomer ? "BoomerZombie.Rage" : nullptr;
        if (r) say_line(a, r, urand(a, 3.f, 5.f));
    }
    if (a->cls == C::Hunter && voice_free(a)) {
        if (a->pin == Pin::Pounce) {
            say_line(a, "HunterZombie.Pounce.shred", 0);
        } else if (a->phase == Phase::Windup) {
            bool looked_at = false;
            if (ctx.player && ctx.player_look && line_of_sight(a, ctx, t)) {
                const float e[3] = {ctx.player[0], ctx.player[1], ctx.player[2] + ctx.player_eye_height};
                float d[3] = {a->pos[0] - e[0], a->pos[1] - e[1], a->pos[2] + 32.f - e[2]};
                const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                looked_at = l > 0 && (d[0] * ctx.player_look[0] + d[1] * ctx.player_look[1] + d[2] * ctx.player_look[2]) / l > 0.8f;
            }
            if (looked_at) say_line(a, "HunterZombie.Warn", urand(a, 3.f, 4.5f));
            else say_line(a, "HunterZombie.Growl", urand(a, 2.f, 3.5f));
        }
    }
    if (a->cls == C::Jockey && a->pin != Pin::Ride && voice_free(a)) say_line(a, "JockeyZombie.Recognize", urand(a, 2.f, 3.5f));
    if (a->voice_in <= 0 && voice_free(a)) {
        const bool calm_mood = a->mood == 0;
        switch (a->cls) {
            case C::Smoker:
                if (a->pin != Pin::None) {
                    say_line(a, "SmokerZombie.Attack", 0);
                    a->voice_in = urand(a, 1.f, 2.f);
                } else {
                    const float v = urand(a, 4.f, 6.f);
                    say_line(a, "SmokerZombie.Breathe", v);
                    a->voice_in = v;
                }
                break;
            case C::Boomer:
                if (calm_mood) {
                    const float v = urand(a, 2.f, 3.f);
                    say_line(a, "BoomerZombie.Groan", v);
                    a->voice_in = v;
                } else {
                    say_line(a, "BoomerZombie.Voice", 0);
                    a->voice_in = urand(a, 1.f, 2.f);
                }
                break;
            case C::Spitter:
            case C::Charger:
                if ((a->cls == C::Spitter && a->mood == 2) || (a->cls == C::Charger && a->phase == Phase::Fly)) break;
                {
                    const float v = urand(a, 3.f, 5.f);
                    say_line(a, a->cls == C::Spitter ? "SpitterZombie.Voice" : "ChargerZombie.Voice", calm_mood ? v : 0.f);
                    a->voice_in = v;
                }
                break;
            default:
                a->voice_in = urand(a, 4.f, 6.f);
                break;
        }
    }
    if (a->state == State::Attack && punching(a) && voice_free(a)) {
        const char* c = a->cls == C::Smoker ? "SmokerZombie.Attack" : a->cls == C::Boomer ? "BoomerZombie.Attack"
                      : a->cls == C::Hunter ? "PlayerZombie.Attack" : nullptr;
        if (c) say_line(a, c, 0);
    }
}

// v0.66.0 [SDK] a base velocity (trigger_push) for `dt`: the special infected alone, as players. Along
// the ground with its hull; upwards it leaves the ground and keeps the speed.
void push(Agent* a, const float v[3], float dt, const coll::World& w, const Tuning& t) {
    const int model = a->hit_model;  // not something it ran into
    float normal[3], dir[2];
    memcpy(normal, a->hit_normal, sizeof normal);
    memcpy(dir, a->hit_dir, sizeof dir);
    move_flat(a, v[0] * dt, v[1] * dt, w, t);
    a->hit_model = model;
    memcpy(a->hit_normal, normal, sizeof normal);
    memcpy(a->hit_dir, dir, sizeof dir);
    if (v[2] <= 0) return;
    if (a->on_ground) {
        a->on_ground = false;
        a->ground_model = -1;
        a->fall_from = a->pos[2];
        a->vz = 0;
    }
    if (a->vz < v[2]) a->vz = v[2];
    if (a->cls == special::Class::None) a->mind.legs.vel[2] = a->vz, a->mind.legs.on_ground = false;
}

void consume_sounds(Agent* a, bool busy) {
    a->say = nullptr;
    a->sfx_n = 0;
    a->voice_busy = busy;
}

namespace {
// Where the clip has its two moments (-1: it does not).
void rock_moments(const Agent& a, float* hit, float* end) {
    *hit = *end = -1.f;
    const anim::SeqRef r = a.anim.current();
    if (a.cls != special::Class::Tank || a.state == State::Dead || !a.rig || !r.valid()) return;
    const vchrfmt::VanmView& v = *a.rig->lib[r.lib];
    const vchrfmt::VanmSequence& q = v.sequences[r.seq];
    for (uint32_t k = 0; k < q.event_count; ++k) {
        const char* n = v.str(v.events[q.event_first + k].name);
        if (strcmp(n, "AE_ATTACK_HIT") == 0) *hit = v.events[q.event_first + k].cycle;
        else if (strcmp(n, "AE_ATTACK_END") == 0) *end = v.events[q.event_first + k].cycle;
    }
}
}  // namespace

bool throwing(const Agent& a) {
    float hit, end;
    rock_moments(a, &hit, &end);
    return hit >= 0 && end >= 0;
}

bool holds_rock(const Agent& a) {
    float hit, end;
    rock_moments(a, &hit, &end);
    return hit >= 0 && a.anim.cycle() >= hit && a.anim.cycle() < end;
}

namespace {
// v1.0.6 a special between its attacks (lurk.h): what it sees of its situation, ten times a second.
void look_about(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    lurk::Mind& m = a->lurk;
    if (!ctx.around || !ctx.around->areas || !ctx.around->areas->lists() || !ctx.nav || !ctx.nav->ok() || !ctx.team || ctx.baited || m.area < 0 ||
        ctx.slot >= ctx.team_n) {
        m.act = lurk::Act::Fight;
        m.strikes = true;
        m.crouched = m.flee = false;
        return;
    }
    if ((m.think_in -= dt) > 0) return;
    m.think_in = lurk::kEvery;
    lurk::Facts f;
    f.cls = a->cls;
    f.nav = ctx.nav;
    f.areas = ctx.around->areas;
    f.scene = ctx.around->specials;
    memcpy(f.at, a->pos, sizeof f.at);
    float team[areas::kMaxSlots][3];
    for (int k = 0; k < ctx.team_n && k < areas::kMaxSlots; ++k) {
        const Context::Body& b = ctx.team[k];
        if (!b.alive) continue;
        memcpy(team[f.team_n++], b.feet, sizeof team[0]);
        f.biled = f.biled || b.biled;
        if (b.up && !b.held) {
            const float e[3] = {b.feet[0] - a->pos[0], b.feet[1] - a->pos[1], b.feet[2] - a->pos[2]};
            f.near_free = fminf(f.near_free, sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]));
        }
        if (f.first < 0 || b.flow > f.first_flow) f.first = k, f.first_flow = b.flow, f.first_area = b.area;
    }
    f.team = team;
    const Context::Body& v = ctx.team[ctx.slot];
    memcpy(f.victim, ctx.player, sizeof f.victim);
    f.slot = ctx.slot;
    f.their = v.area;
    f.victim_flow = v.flow;
    const float d[3] = {f.victim[0] - a->pos[0], f.victim[1] - a->pos[1], f.victim[2] - a->pos[2]};
    f.range = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    f.ready = a->cooldown <= 0;
    f.sees = line_of_sight(a, ctx, t);
    f.burning = a->burning;
    f.trouble = v.held || v.hurt_ago < 3.f;  // [Bin] 0x10308ae0
    f.spared = ctx.player_spared;
    f.rng = &a->rng;
    // The next area its way leads into (our ways have no list of them: looked at every 40 units).
    const float* from = a->pos;
    for (int n = a->path_next, looks = 0; n < a->path.count && f.next < 0; from = a->path.pts[n++]) {
        const float* const p = a->path.pts[n];
        const float l = dist2d(from, p);
        for (float s = fminf(40.f, l); looks < 16 && f.next < 0; s = fminf(s + 40.f, l)) {
            const float k = l > 1.f ? s / l : 1.f;
            const float q[3] = {from[0] + (p[0] - from[0]) * k, from[1] + (p[1] - from[1]) * k, from[2] + (p[2] - from[2]) * k};
            const int at = ctx.nav->find_area(q);
            if (at >= 0 && at != m.area) f.next = at;
            ++looks;
            if (s >= l) break;
        }
    }
    const float speed = t.sp.speed[static_cast<int>(a->cls)];
    if (a->stuck) f.stuck = a->stuck_for - 100.f / (0.1f * speed + 0.1f);  // [SDK] since it counts as stuck
    f.clear = [&](const float p[3]) {
        const float eye[3] = {a->pos[0], a->pos[1], a->pos[2] + t.eye_height};
        return ctx.world->clear(eye, p, kMaskSight, true);
    };
    const lurk::Act was = m.act;
    lurk::think(&m, f);
    m.hurt = false;
    if ((m.act != was && !(m.act == lurk::Act::Still && m.strikes)) || m.fresh) {
        a->repath_in = 0;
        a->direct = false;
        a->progress_wp = -1;
        a->no_path_for = a->progress_for = a->blocked_for = 0;
        clear_path(a);
        unstuck(a);
    }
}

// Its body, for what it is at: a clip that is not that one yet.
void pose_for(Agent* a, const char* const* names) {
    for (int i = 0; names[i]; ++i) {
        if (strcmp(a->activity, names[i]) == 0) return;
        if (anim::count_activity(*a->rig, names[i]) > 0) break;
    }
    play_first(a, names);
}

// True: it is not on its way anywhere this step. (A Hunter leaves at once.)
bool lurking(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    lurk::Mind& m = a->lurk;
    m.ready_for = m.crouched ? m.ready_for + dt : 0.f;
    if (m.act == lurk::Act::Leap) {
        const float d = dist2d(a->pos, m.to);
        turn_toward(a, yaw_to(a->pos, m.to), t.yaw_rate, dt);
        pose_for(a, kHunterCrouch);
        clear_path(a);
        if (a->on_ground && a->cooldown <= 0 && (m.leap_in += dt) >= 0.2f) {
            // [Bin] aimed above the place by hunter_pounce_loft_rate for each unit of the way, at most 45 degrees.
            const float up = tanf(fminf(d * 0.035f, 45.f) * kPi / 180.f) * d;
            const float to[3] = {m.to[0], m.to[1], m.to[2] + up};
            enter_phase(a, Phase::Fly, kHunterLunge);
            say_line(a, "HunterZombie.Lunge", -1);
            launch(a, to, t.sp.pounce_speed, t.sp.pounce_max_loft, t);
            m.leaving = true;
            m.leap_in = 0;
        } else if (m.leap_in > 2.f) {
            m.act = lurk::Act::Fight;
        }
        return true;
    }
    m.leap_in = 0;
    if (!lurk::stays(m) && !(lurk::goes(m) && (m.there || m.goal < 0))) {
        pose_for(a, m.crouched ? kCrouchedRun : kChase);
        return false;
    }
    if (ctx.player) turn_toward(a, yaw_to(a->pos, ctx.player), t.yaw_rate, dt);
    const bool low = m.crouched || m.act == lurk::Act::Hide || m.act == lurk::Act::Ambush;
    pose_for(a, low ? kLowIdle : kSpecialIdle);
    unstuck(a);
    if (m.act == lurk::Act::Still && m.strikes) {  // in ambush: it keeps the way in mind that it would go
        if (ctx.player && ((a->repath_in -= dt) <= 0 || a->path.count == 0)) {
            a->repath_in = t.repath_period;
            a->direct = false;
            plan(a, ctx.player, ctx, t, true);
        }
    } else {
        clear_path(a);
    }
    return true;
}

}  // namespace

const char* const* activities(int* count) {
    *count = static_cast<int>(sizeof kActivities / sizeof kActivities[0]);
    return kActivities;
}

void update(Agent* a, float dt, const Context& ctx, const Tuning& t) {
    if (!a->rig || !ctx.world) return;
    a->hit_model = -1;
    if (a->cls == special::Class::None && a->state != State::Dead) {
        cmind::update(a, dt, ctx, t);
        return;
    }
    if (six(a) && a->state != State::Dead) special_voice(a, dt, ctx, t);
    if (a->cls == special::Class::Tank) {
        a->say = nullptr;
        if (a->state != State::Dead) tank_voice(a, dt, ctx, t);
        if (a->victory && a->state != State::Dead) {
            // v0.51.3 [Bin] the mission lost: ACT_TERROR_HULK_VICTORY (or _B) where it stands.
            const char* const want = a->victory == 2 ? "ACT_TERROR_HULK_VICTORY_B" : "ACT_TERROR_HULK_VICTORY";
            if (strcmp(a->activity, want) != 0) {
                const char* const names[] = {want, "ACT_TERROR_HULK_VICTORY", nullptr};
                play_first(a, names);
                clear_path(a);
                a->state = State::Idle;
            }
            settle(a, dt, *ctx.world, t);
            a->anim.advance(dt, a);
            a->pending_hits = 0;
            return;
        }
    }
    if (a->cls != special::Class::None) {
        forget_shoves(a, dt, t);  // v1.0.6
        a->pin_damage = 0;
        a->shots = 0;
        a->struck_n = 0;
        a->crashed = false;
        if (a->cooldown > 0) a->cooldown -= dt;
        if (a->swing_in > 0) a->swing_in -= dt;
        if (a->state == State::Ability) {
            special_step(a, dt, ctx, t);
            return;
        }
    }
    if (a->state == State::Dead || a->state == State::Shoved) {
        // The clip plays out; a shove carries the body along the push at the clip's ground
        // speed [Ours: the direction from the push, the speed from the clip].
        const float gs = a->anim.ground_speed();
        if (a->burn_run > 0) {  // v0.66.0 on fire: straight on at the clip's own pace [Est]
            if (a->burn_turn_for > 0) {
                a->burn_turn_for -= dt;
                a->yaw_deg = wrap180(a->yaw_deg + a->burn_turn * dt);
            }
            const float yr = a->yaw_deg * kPi / 180.f;
            if (gs > 0.f) move_flat(a, cosf(yr) * gs * dt, sinf(yr) * gs * dt, *ctx.world, t);
            if ((a->burn_run -= dt) <= 0) {  // [Bin] 0x10414de2: it falls where it is
                a->burn_run = 0;
                a->death_clip = false;
            }
        }
        if (a->state == State::Shoved && gs > 0.f) move_flat(a, a->shove_dir[0] * gs * dt, a->shove_dir[1] * gs * dt, *ctx.world, t);
        settle(a, dt, *ctx.world, t);
        a->anim.advance(dt, nullptr);
        a->pending_hits = 0;
        if (a->state == State::Dead) {
            if (a->anim.finished()) a->dead_for += dt;
        } else if (a->anim.finished() || (a->cls == special::Class::None && (a->timer += dt) >= t.shove_stun)) {
            // (v0.66.1 [Bin] 0x103403f0: a player's stumble, a special's too, lasts as long as its clip)
            enter(a, ctx.player ? State::Chase : State::Idle, t);  // [Ours] back after the player
        }
        return;
    }
    if (a->cls == special::Class::Witch) {
        witch_step(a, dt, ctx, t);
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
                    const int to = ctx.nav->random_reachable(from, t.wander_radius, &a->rng, navm::NavMesh::kInfected);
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
            if ((a->timer -= dt) <= 0 && !(getting_up && !a->anim.finished())) end_alert(a, ctx, t);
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
            // v0.50: a special's ability.
            const bool lurks = six(a) && a->cls != special::Class::Jockey;
            if (lurks) look_about(a, dt, ctx, t);
            if (a->cls != special::Class::None && (!lurks || a->lurk.strikes) && try_ability(a, ctx, t)) break;
            // v1.0.6 on its way somewhere else than to its victim, or staying where it is (lurk.h).
            const bool elsewhere = lurks && lurk::goes(a->lurk);
            const bool busy = elsewhere || (lurks && lurk::stays(a->lurk) && !a->lurk.strikes) || (lurks && a->lurk.act == lurk::Act::Leap);
            if (busy && lurking(a, dt, ctx, t)) break;
            const float* const goal = elsewhere ? a->lurk.to : ctx.player;
            const float range = elsewhere ? 1e9f : hull_range(a, ctx, t);
            const bool tank = a->cls == special::Class::Tank;  // v0.51: punches only through its ability
            if (!tank && range < t.attack_min_range && player_speed(ctx) < t.victim_still_speed) {
                enter(a, State::Attack, t);
                break;
            }
            a->attack_in -= dt;
            if (!tank && range < t.attack_on_the_run_range && a->attack_in <= 0 && !a->anim.gesture_active()) {
                const anim::SeqRef g = anim::select_weighted(*a->rig, kSwipe, &a->rng);
                if (g.valid()) a->anim.play_gesture(g);
                a->attack_in = t.attack_interval;
            }
            if (lurks && !busy && lurking(a, dt, ctx, t)) break;
            // v0.62.9 straight at them when the way is clear, else along a path.
            if ((a->direct_in -= dt) <= 0) {
                a->direct_in = 0.1f;
                const bool was = a->direct;
                a->direct = !elsewhere && direct_chase(a, ctx, t);
                if (a->direct != was) a->progress_wp = -1;
                if (was && !a->direct) a->repath_in = 0;  // off the old path: a new one at once
            }
            a->repath_in -= dt;
            if (a->direct) {
                a->path.pts[0][0] = ctx.player[0] + a->lead[0];
                a->path.pts[0][1] = ctx.player[1] + a->lead[1];
                a->path.pts[0][2] = ctx.player[2];
                a->path.climb[0] = 0;
                a->path.ladder[0] = 0;
                a->path.count = 1;
                a->path_next = 0;
                a->no_path_for = 0;
            } else {
                // [SDK] ChasePath: at the path's end at once, else no sooner than 0.5 s after the last.
                const bool ended = a->path.count > 0 && a->path_next + 1 >= a->path.count &&
                                   dist2d(a->pos, a->path.pts[a->path.count - 1]) < 8.f && a->repath_in < t.repath_period - 0.1f;
                if (a->repath_in <= 0 || ended || a->path_next >= a->path.count) {
                    a->repath_in = t.repath_period;
                    if (elsewhere) a->repath_in *= 4.f;  // [Ours] the place does not move
                    if (plan(a, goal, ctx, t, true)) a->no_path_for = 0;
                    else if (elsewhere) a->lurk.lost = true;
                    a->lurk.fresh = false;
                }
            }
            if (elsewhere && a->lurk.lost) {
                clear_path(a);
                break;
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
            stuck_monitor(a, dt, t.run_speed * a->speed_scale);
            if (a->claw_in > 0) a->claw_in -= dt;
            const bool more = follow(a, dt, t.yaw_rate, ctx, t);
            if (a->state != State::Chase) break;  // v0.65.0 it beats on what is in its way
            if (elsewhere && (!more || dist2d(a->pos, goal) < 16.f)) {
                a->lurk.there = true;
                break;
            }
            if (a->cls != special::Class::None) {
                claw_step(a, dt, ctx, t);
                if (a->state != State::Chase) break;
            }
            // [Ours] Progress watchdog: getting no closer to the waypoint (an obstacle the nav mesh
            // does not know about, or a waypoint under a prop) counts as stuck.
            bool no_progress = false;
            if (a->path_next < a->path.count) {
                const float dw = dist2d(a->pos, a->path.pts[a->path_next]);
                // v0.62.9 the last waypoint runs away with the survivor: there, moving is progress
                // (a chase that did not close in for 3 s was given up).
                const bool last = a->path_next + 1 == a->path.count;
                const float mx = a->pos[0] - a->progress_pos[0], my = a->pos[1] - a->progress_pos[1];
                if (a->path_next != a->progress_wp || dw < a->progress_best - 16.f || (last && mx * mx + my * my > 48.f * 48.f)) {
                    a->progress_wp = a->path_next;
                    a->progress_best = dw;
                    a->progress_pos[0] = a->pos[0];
                    a->progress_pos[1] = a->pos[1];
                    a->progress_for = 0;
                } else if ((a->progress_for += dt) > 1.f) {
                    no_progress = true;
                }
                if (a->progress_for > 3.f) {  // re-plan from here; nothing better: Lost
                    a->progress_for = 0;
                    a->progress_wp = -1;
                    if (!plan(a, goal, ctx, t, true) || a->path.count <= 1) {
                        if (elsewhere) a->lurk.lost = true;
                        else enter(a, State::Lost, t);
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
                    if (elsewhere) a->lurk.lost = true;
                    else enter(a, State::Lost, t);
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
                if (!ctx.nav || !ctx.nav->ok() || ctx.nav->find_path(a->pos, ctx.player, t.step_height, t.hull_radius, &p, t.max_climb, false, navm::NavMesh::kInfected) ||
                    dist2d(a->pos, ctx.player) < 600.f) {  // near: try straight at them (and climb) again
                    enter(a, State::Chase, t);
                    break;
                }
            }
            if ((a->timer -= dt) <= 0) enter(a, State::Idle, t);
            break;
        case State::Smash: {
            // v0.65.0 [Bin] PunchVictim::Update 0x10413530 on what is in its way: until it is gone,
            // out of reach (z_attack_max_range) or, not a door, three seconds are over.
            obst::Obstacle o;
            float mn[3], mx[3];
            hull_box(a, t, mn, mx);
            a->smash_t += dt;
            if (!ctx.player || !ctx.obstacle || !ctx.obstacle(a->smash, obst::By::Infected, &o) || obst::gap(o, mn, mx) > t.attack_max_range ||
                (!o.is_door() && a->smash_t >= 3.f)) {
                a->smash = -1;
                unstuck(a);
                a->progress_wp = -1;
                a->blocked_for = 0;
                enter(a, ctx.player ? State::Chase : State::Idle, t);
                break;
            }
            turn_toward(a, smash_facing(a, o), t.yaw_rate, dt);
            break;
        }
        case State::Land:
        case State::Climb:
        case State::Shoved:
        case State::Dead:
        case State::Ability:
        case State::kCount:
            break;
    }
    if (a->state != State::Climb) settle(a, dt, *ctx.world, t);
    a->anim.advance(dt, a);
    // [Bin] the attack animations' AE_ATTACK_HIT events are the claw hits (about one a second:
    // Melee_01 has 21 over 20.9 s); each reaches a survivor within z_attack_max_range.
    if (a->pending_hits && a->state == State::Smash) {
        // v0.65.0 [Bin] each blow needs the reach and a clear line from the eyes to its middle.
        obst::Obstacle o;
        float mn[3], mx[3], c[3];
        hull_box(a, t, mn, mx);
        if (ctx.obstacle && ctx.obstacle(a->smash, obst::By::Infected, &o) && obst::gap(o, mn, mx) <= t.attack_max_range) {
            const float eye[3] = {a->pos[0], a->pos[1], a->pos[2] + t.eye_height}, zero[3] = {0, 0, 0};
            o.centre(c);
            coll::Trace tr;
            ctx.world->trace(eye, c, zero, zero, kMaskSight, &tr);
            if (tr.fraction >= 1.f || tr.model == a->smash) strike(a, a->smash, obst::Striker::Common, a->pending_hits);
        }
        a->pending_hits = 0;
    }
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
                if (a->timer <= 0) end_alert(a, ctx, t);
                else play_first(a, kLost);
                break;
            case State::Shamble: enter(a, State::Idle, t); break;
            case State::Land: enter(a, a->after_land, t); break;
            case State::Lost: play_first(a, kLost); break;  // after "unable to reach": alert idles
            case State::Idle: play_first(a, kIdle); break;
            case State::Wander: play_first(a, kWander); break;
            case State::Chase: {
                const char* const again[] = {a->cls != special::Class::None ? a->activity : kChase[0], "ACT_RUN", nullptr};  // v1.0.6 it may stand (lurk.h)
                play_first(a, again);
                break;
            }
            case State::Attack:
                if (!play_first(a, kAttack)) play_first(a, kLost);
                break;
            case State::Sit: play_first(a, kSit); break;
            case State::Lie: play_first(a, kLie); break;
            case State::Smash:
                if (a->smash_clip) play_first(a, a->smash_clip);
                break;
            case State::Climb:
            case State::Shoved:
            case State::Dead:
            case State::Ability:
            case State::kCount: break;
        }
    }
}

// ---- v1.1.0 a player's infected ---------------------------------------------------------------
namespace {

const char* const kJump[] = {"ACT_JUMP", "ACT_IDLE", nullptr};
const char* const kClimb[] = {"ACT_CLIMB_UP", "ACT_RUN", "ACT_IDLE", nullptr};

void eye_of(const Agent* a, const Drive& d, const Tuning& t, float eye[3], float fwd[3]) {
    eye[0] = a->pos[0], eye[1] = a->pos[1], eye[2] = a->pos[2] + (d.low ? 46.f : t.eye_height);
    const float y = d.yaw * kPi / 180.f, p = d.pitch * kPi / 180.f;
    fwd[0] = cosf(p) * cosf(y), fwd[1] = cosf(p) * sinf(y), fwd[2] = -sinf(p);
}

// `ctx` as the infected's own thinking has it, with survivor `slot` for its victim.
void aim_at(Context* c, int slot) {
    const Context::Body& b = c->team[slot];
    c->player = b.feet;
    c->player_vel = b.vel;
    c->player_down = b.alive && !b.up;
    c->player_pinned = b.held;
    c->player_eye_height = b.eye;
    c->slot = slot;
}
// ... with nobody, only a place (`at`): nothing takes hold of that.
void aim_at(Context* c, const float at[3]) {
    c->player = at;
    c->player_vel = nullptr;
    c->player_down = false;
    c->player_pinned = true;
    c->player_eye_height = 0;
    c->slot = 0;
}

// The survivor nearest to the middle of the view, within the cone and in sight: the slot, -1 none.
int aimed(const Agent* a, const Drive& d, const Context& ctx, const Tuning& t, float range, float cone, bool standing) {
    float eye[3], f[3];
    eye_of(a, d, t, eye, f);
    int best = -1;
    float most = cone;
    for (int s = 0; s < ctx.team_n; ++s) {
        const Context::Body& b = ctx.team[s];
        if (!b.alive || (standing && (!b.up || b.held))) continue;
        const float v[3] = {b.feet[0] - eye[0], b.feet[1] - eye[1], b.feet[2] + (b.up ? b.height * 0.6f : 16.f) - eye[2]};
        const float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l > range || l < 1.f) continue;
        const float c = (v[0] * f[0] + v[1] * f[1] + v[2] * f[2]) / l;
        if (c < most) continue;
        Context to = ctx;
        aim_at(&to, s);
        if (!line_of_sight(a, to, t)) continue;
        most = c;
        best = s;
    }
    return best;
}

// What the view meets first within `range`.
void looked_at(const Agent* a, const Drive& d, const Context& ctx, const Tuning& t, float range, float out[3]) {
    float eye[3], f[3];
    eye_of(a, d, t, eye, f);
    const float to[3] = {eye[0] + f[0] * range, eye[1] + f[1] * range, eye[2] + f[2] * range}, o[3] = {0, 0, 0};
    coll::Trace tr;
    ctx.world->trace(eye, to, o, o, vmapfmt::MASK_SHOT, &tr);
    memcpy(out, tr.end, 12);
}

// [Bin] CClaw: a swing out to claw_range (farther straight down); a miss is over sooner than a hit. [Est] it hits who is
// nearest to the middle of the view, within 45 degrees of it.
void claw(Agent* a, const Drive& d, const Context& ctx, const Tuning& t) {
    const anim::SeqRef g = anim::select_weighted(*a->rig, kSwipe, &a->rng);
    if (g.valid()) a->anim.play_gesture(g);
    float eye[3], f[3];
    eye_of(a, d, t, eye, f);
    const float reach = pz::claw_range(d.pitch);
    int who = -1;
    float most = 0.7f;
    for (int s = 0; s < ctx.team_n; ++s) {
        const Context::Body& b = ctx.team[s];
        if (!b.alive) continue;
        // The nearest point of their body to the eye.
        const float top = b.feet[2] + (b.up ? b.height : 30.f), z = eye[2] < b.feet[2] ? b.feet[2] : eye[2] > top ? top : eye[2];
        const float v[3] = {b.feet[0] - eye[0], b.feet[1] - eye[1], z - eye[2]};
        const float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l > reach + 16.f) continue;
        const float flat = sqrtf(v[0] * v[0] + v[1] * v[1]), ff = sqrtf(f[0] * f[0] + f[1] * f[1]);
        const float c = flat < 1.f || ff < 0.1f ? 1.f : (v[0] * f[0] + v[1] * f[1]) / (flat * ff);
        if (c < most) continue;
        most = c;
        who = s;
    }
    if (who >= 0) {
        a->claw_at = static_cast<int8_t>(who - 1);
        ++a->hits_on_player;
        a->claw_in = pz::kClawInterval;
        return;
    }
    a->claw_in = pz::kClawMiss;
    // A door, a window or the like.
    const float to[3] = {eye[0] + f[0] * reach, eye[1] + f[1] * reach, eye[2] + f[2] * reach}, lo[3] = {-4, -4, -4}, hi[3] = {4, 4, 4};
    coll::Trace tr;
    ctx.world->trace(eye, to, lo, hi, solid_for(a), &tr);
    obst::Obstacle o;
    const bool fist = a->cls == special::Class::Tank;  // v1.1.0 a car as well
    if (!tr.start_solid && tr.fraction < 1.f && tr.model >= 0 && ctx.obstacle && ctx.obstacle(tr.model, fist ? obst::By::Tank : obst::By::Infected, &o)) {
        strike(a, tr.model, fist ? obst::Striker::Tank : obst::Striker::Claw);
        a->claw_in = pz::kClawInterval;
    }
}

// The legs, by how the player moves.
void legs(Agent* a, const Drive& d) {
    const float v = sqrtf(d.vel[0] * d.vel[0] + d.vel[1] * d.vel[1]);
    const char* const* clip = d.on_ladder ? kClimb : !d.on_ground ? kJump : v > 12.f ? (d.low ? kCrouchedRun : kChase) : d.low ? kLowIdle : kSpecialIdle;
    pose_for(a, clip);
    const float g = a->anim.ground_speed();
    a->anim.set_rate(d.on_ladder ? (fabsf(d.vel[2]) > 5.f ? 1.f : 0.f) : d.on_ground && v > 12.f && g > 1.f ? v / g : 1.f);
}

void place(Agent* a, const Drive& d) {
    memcpy(a->pos, d.pos, 12);
    a->on_ground = d.on_ground;
    a->vz = d.on_ground ? 0.f : d.vel[2];
    a->fall_from = a->pos[2];
    a->yaw_deg = d.yaw;
}

// [Bin] CLunge (0x10365620): the way they look, at z_lunge_power; along the floor when that is a little below it.
void lunge(Agent* a, const float look[3], bool on_ground, float power) {
    float f[3] = {look[0], look[1], look[2]};
    enter_phase(a, Phase::Fly, kHunterLunge);
    if (a->pounce_said >= 0 && a->pounce_said < 1.5f) {
        say_line(a, "HunterZombie.Lunge", -1);
    } else {
        say_line(a, "HunterZombie.Pounce", -1);
        a->pounce_said = 0;
    }
    if (on_ground && f[2] < 0 && f[2] > -0.7f) f[2] = 0;
    for (int k = 0; k < 3; ++k) a->fly[k] = f[k] * power;
    if (on_ground && a->fly[2] < 60.f) a->fly[2] = 60.f;  // [Ours] off the ground
    memcpy(a->leapt_from, a->pos, 12);
    a->on_ground = false;
    a->low_for = 0;
    a->wall_for = 0;
    a->victim = -2;
}

// The ability, when the button is pressed. False: not now.
bool use(Agent* a, const Drive& d, const Context& ctx, const Tuning& t) {
    const Tuning::Special& sp = t.sp;
    if (!ready(*a, t)) return false;
    float eye[3], f[3];
    eye_of(a, d, t, eye, f);
    switch (a->cls) {
        case special::Class::Hunter: lunge(a, f, d.on_ground, sp.lunge_power); return true;
        case special::Class::Jockey: {
            enter_phase(a, Phase::Fly, kJockeyLeap);
            const float to[3] = {a->pos[0] + f[0] * 200.f, a->pos[1] + f[1] * 200.f, a->pos[2] + 36.f + f[2] * 200.f};
            launch(a, to, sp.leap_speed, 45.f, t);
            a->yaw_deg = d.yaw;
            a->victim = -2;
            return true;
        }
        case special::Class::Smoker: {
            const int who = aimed(a, d, ctx, t, sp.tongue_range, 0.985f, true);  // [Bin] tongue_vs_cone_start_tolerance 0.015
            a->victim = static_cast<int8_t>(who < 0 ? -2 : who - 1);
            looked_at(a, d, ctx, t, sp.tongue_range, a->aim);
            enter_phase(a, Phase::Fly, kSmokerSend);
            add_sfx(a, "SmokerZombie.TongueAttack");
            return true;
        }
        case special::Class::Boomer:
            enter_phase(a, Phase::Windup, kBoomerVomit);
            a->victim = -2;
            return true;
        case special::Class::Spitter:
            enter_phase(a, Phase::Windup, kSpitterSpit);
            a->victim = -2;
            return true;
        case special::Class::Charger:
            enter_phase(a, Phase::Windup, kSpecialIdle);
            a->fly[0] = a->fly[1] = a->fly[2] = 0;
            a->tick = sp.charge_warmup;
            a->victim = -2;
            return true;
        case special::Class::Tank:
            punch(a, false);
            a->smash = -1;
            a->victim = -2;
            return true;
        default:
            return false;
    }
}

}  // namespace

void show(Agent* a, float dt, const Drive& d) {
    if (!a->rig) return;
    place(a, d);
    a->state = State::Idle;
    legs(a, d);
    a->anim.advance(dt, a);
    a->pending_hits = 0;
    a->events = a->footsteps = 0;
    a->steps = 0;
    a->sfx_n = a->clip_fx_n = 0;
    a->say = nullptr;
}

bool drives_itself(const Agent& a) {
    if (a.state == State::Shoved || a.state == State::Dead) return true;
    return a.state == State::Ability && a.phase != Phase::Punch && !rooted(a);
}
bool rooted(const Agent& a) {
    if (a.state != State::Ability || a.pin == Pin::Pounce || a.pin == Pin::Ride) return false;
    return a.cls == special::Class::Smoker || a.cls == special::Class::Boomer || a.cls == special::Class::Spitter || a.phase == Phase::Throw;
}
bool ready(const Agent& a, const Tuning& t) {
    if (a.state == State::Ability || a.state == State::Shoved || a.state == State::Dead) return false;
    if (a.cls == special::Class::Tank) return a.swing_in <= 0;
    return a.cooldown <= 0 && (a.cls != special::Class::Hunter || a.low_for >= t.sp.pounce_crouch);
}

void drive(Agent* a, float dt, const Drive& d, const Context& ctx, const Tuning& t) {
    if (!a->rig || !ctx.world) return;
    a->look_pitch = d.pitch;
    a->low_for = d.low ? a->low_for + dt : 0.f;
    if (a->claw_in > 0) a->claw_in -= dt;
    if (a->state == State::Dead || a->state == State::Shoved) {
        Context c = ctx;
        if (!c.player && c.team_n > 0) aim_at(&c, 0);
        update(a, dt, c, t);
        return;
    }
    // Its sounds go by the nearest survivor.
    Context c = ctx;
    float spot[3];
    memcpy(spot, a->aim, 12);
    int near = -1;
    float nd = 1e30f;
    for (int s = 0; s < ctx.team_n; ++s) {
        const Context::Body& b = ctx.team[s];
        const float dd = dist2d(a->pos, b.feet) + fabsf(b.feet[2] - a->pos[2]);
        if (b.alive && dd < nd) nd = dd, near = s;
    }
    if (near >= 0) aim_at(&c, near);
    else aim_at(&c, spot);
    if (six(a)) special_voice(a, dt, c, t);
    if (a->cls == special::Class::Tank) {
        a->say = nullptr;
        tank_voice(a, dt, c, t);
    }
    forget_shoves(a, dt, t);
    a->pin_damage = 0;
    a->shots = 0;
    a->struck_n = 0;
    a->crashed = false;
    if (a->cooldown > 0) a->cooldown -= dt;
    if (a->swing_in > 0) a->swing_in -= dt;
    a->events = a->footsteps = 0;
    if (a->state != State::Ability) {
        place(a, d);
        if (d.attack && use(a, d, ctx, t)) {
            // it begins with the next step
        } else if (d.attack2 && a->cls == special::Class::Tank && a->cooldown <= 0 && d.on_ground) {
            enter_phase(a, Phase::Throw, kTankThrow);  // [Bin] his second attack throws, every z_tank_throw_interval
            a->cooldown = t.sp.tank_throw_interval;
            a->lets_go = a->rock_kind = 0;
            a->rock_miss = rock::kNoMiss;
            a->victim = -2;
            add_sfx(a, "HulkZombie.Throw.Pickup");
        } else {
            if (d.attack2 && a->cls != special::Class::Tank && a->claw_in <= 0) claw(a, d, ctx, t);
            a->state = State::Idle;
            legs(a, d);
            a->anim.advance(dt, a);
            a->pending_hits = 0;
            return;
        }
    }
    // v1.1.0 Off a wall. [Bin] 0x10365620: within half a second of meeting it, when they look away from it (the cosine to its
    // normal at least 0.2; z_lunge_reflect, which would turn a look into the wall around, is 0).
    if (a->wall_for > 0) a->wall_for -= dt;
    if (d.attack && a->cls == special::Class::Hunter && a->phase == Phase::Fly && a->wall_for > 0) {
        float eye[3], f[3];
        eye_of(a, d, t, eye, f);
        if (f[0] * a->wall[0] + f[1] * a->wall[1] + f[2] * a->wall[2] >= kWallKickAway) {
            lunge(a, f, false, t.sp.lunge_power);
            a->yaw_deg = d.yaw;
        }
    }
    // An ability: the infected's own steps, for whoever it has got or is about to.
    int who = a->victim + 1;  // 0.. a slot; -1 nobody
    if (a->victim == -2) who = -1;
    if (who >= ctx.team_n || (who >= 0 && !ctx.team[who].alive)) {
        if (a->pin != Pin::None) return release(a, false, t);
        a->victim = -2;
        who = -1;
    }
    const bool flies = a->phase == Phase::Fly && (a->cls == special::Class::Hunter || a->cls == special::Class::Jockey);
    if (flies)
        for (int s = 0; s < ctx.team_n && who < 0; ++s) {
            const Context::Body& b = ctx.team[s];
            if (!b.up || b.held) continue;
            Context to = ctx;
            aim_at(&to, s);
            if (touches(a, to, 40.f)) who = s;
        }
    if (a->phase == Phase::Punch) {  // whoever his fist meets: the nearest in front of him
        place(a, d);
        const float y = d.yaw * kPi / 180.f;
        float best = 1e30f;
        for (int s = 0; s < ctx.team_n; ++s) {
            const Context::Body& b = ctx.team[s];
            const float v[2] = {b.feet[0] - a->pos[0], b.feet[1] - a->pos[1]}, l = sqrtf(v[0] * v[0] + v[1] * v[1]);
            if (!b.alive || l >= best || (l > 1.f && v[0] * cosf(y) + v[1] * sinf(y) < 0.3f * l)) continue;
            best = l;
            who = s;
        }
    }
    if (who >= 0) {
        aim_at(&c, who);
        if (a->victim == who - 1) c.player_pinned = false;  // by us
    } else {
        if (a->cls != special::Class::Smoker) looked_at(a, d, ctx, t, a->cls == special::Class::Spitter ? t.sp.spit_range : 1500.f, spot);
        aim_at(&c, spot);
    }
    const Phase was = a->phase;
    const float yaw = a->yaw_deg;
    if (a->cls == special::Class::Charger && a->phase == Phase::Windup) {
        // [Bin] z_charge_warmup: then it runs the way they look.
        place(a, d);
        a->phase_t += dt;
        if ((a->tick -= dt) <= 0) begin_charge(a);
        a->anim.advance(dt, a);
        a->pending_hits = 0;
        return;
    }
    if (a->pin == Pin::Ride) {
        // [Est] the Jockey steers where they look.
        a->ride_dir[0] = cosf(d.yaw * kPi / 180.f);
        a->ride_dir[1] = sinf(d.yaw * kPi / 180.f);
    }
    if (d.let_go && a->cls == special::Class::Smoker && a->phase == Phase::Pin) return release(a, false, t);
    a->yaw_deg = rooted(*a) || a->phase == Phase::Punch ? d.yaw : yaw;
    a->lurk.leaving = false;
    a->lurk.flee = false;
    special_step(a, dt, c, t);
    if (a->state != State::Ability) {
        a->state = State::Idle;
        a->low_for = 0;
        return;
    }
    if (rooted(*a) && a->pin == Pin::None) a->yaw_deg = d.yaw;
    if (a->phase == Phase::Punch) {
        a->yaw_deg = d.yaw;
        if (a->hits_on_player) a->claw_at = static_cast<int8_t>(who - 1);
    }
    if (a->phase == Phase::Pin && was != Phase::Pin && who >= 0) {
        a->victim = static_cast<int8_t>(who - 1);
        if (a->cls == special::Class::Hunter) {
            const float m[3] = {a->pos[0] - a->leapt_from[0], a->pos[1] - a->leapt_from[1], a->pos[2] - a->leapt_from[2]};
            a->pounce_extra = pz::pounce_bonus(sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]));
        }
    }
}

void separate(Agent* agents, int n, const coll::World& w, const Tuning& t) {
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j) {
            Agent& a = agents[i];
            Agent& b = agents[j];
            if (a.cls == special::Class::None || b.cls == special::Class::None) continue;  // v0.66.6 their legs keep apart by themselves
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
            // v0.66.1 nor one that holds a survivor or charges: the pair would come apart.
            auto stays = [](const Agent& x) {
                return x.state == State::Sit || x.state == State::Lie ||
                       (x.state == State::Ability && (x.pin != Pin::None || (x.cls == special::Class::Charger && x.phase == Phase::Fly)));
            };
            const bool fa = stays(a), fb = stays(b);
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

bool is_calm(State s) { return calm(s); }

bool stands_around(const Agent& a) { return calm(a.state) && !(a.cls == special::Class::None && a.mind.mob); }

Mood mood(const Agent& a, const Tuning& t) {
    if (a.cls == special::Class::None && a.state != State::Dead) {
        const cmind::Mind& m = a.mind;
        if (m.arousal == 2) return cmind::doing(m) == cmind::Act::Punch ? Mood::Punching : Mood::Enraged;
        if (m.arousal == 1) return Mood::Alert;
        return m.legs.posture == zloco::Posture::Stand ? Mood::Calm : Mood::Resting;
    }
    if (a.cls == special::Class::Witch && a.state != State::Dead) {
        if ((a.startled || a.state == State::Chase || a.state == State::Attack) && !a.retreating) return Mood::Enraged;
        if (a.personal_left < 0 || t.sp.witch_wander_personal_time <= 0) return Mood::Calm;
        const float left = a.personal_left / t.sp.witch_wander_personal_time;
        return left < 0.25f ? Mood::Furious : left < 0.5f ? Mood::Angry : left < 0.75f ? Mood::Uneasy : Mood::Alert;
    }
    switch (a.state) {
        case State::Idle:
        case State::Wander:
        case State::Shamble: return Mood::Calm;
        case State::Sit:
        case State::Lie: return Mood::Resting;
        case State::React:
        case State::Lost: return Mood::Alert;
        case State::Attack:
        case State::Smash: return Mood::Punching;
        case State::Dead: return Mood::Calm;
        default: return Mood::Enraged;
    }
}

void make_special(Agent* a, special::Class c, const Tuning& t) {
    a->mind = cmind::Mind();
    a->lurk = lurk::Mind();
    a->cls = c;
    a->health = t.sp.health[static_cast<int>(c)];
    if (c == special::Class::Tank) a->health *= t.sp.tank_health_scale;
    a->shove_most = 0, a->shove_n = 0;
    a->anger = 0;
    a->startled = a->retreating = false;
    a->swing_in = 0;
    a->lets_go = 0;
    // v0.59.1: the sounds start afresh (the spawn's Alert line first).
    a->say = nullptr;
    a->sfx_n = 0;
    a->loop = nullptr;
    a->voice_lock = a->pain_in = 0;
    a->lock_to_clip = a->voice_busy = false;
    a->pounce_said = -1.f;
    a->spoke_spawn = false;
    a->mood = 0;
    a->mood_check = 0;
    a->seen_ago = 1e9f;
    a->voice_in = 0;
    if (c == special::Class::Witch) {
        // v0.51: she sits where she is placed until disturbed.
        a->phase = Phase::None;
        a->pin = Pin::None;
        a->cooldown = 0;
        a->victim = -2;
        a->speed_scale = 1.f;
        play_first(a, kWitchSit);
        a->state = State::Sit;
        return;
    }
    a->phase = Phase::None;
    a->pin = Pin::None;
    a->cooldown = 0;
    a->victim = -2;
    a->speed_scale = 1.f;
    enter(a, State::Chase, t);
}

void release(Agent* a, bool knocked, const Tuning& t) {
    if (a->state != State::Ability) return;
    const Pin was = a->pin;
    a->pin = Pin::None;
    a->victim = -2;
    // v0.59.1 [Bin] pounce_end: HunterZombie.Pounce.Cancel ([Data] knocked off, the knock-off
    // clip's own sound event says it).
    if (a->cls == special::Class::Hunter && was == Pin::Pounce && !knocked) say_line(a, "HunterZombie.Pounce.Cancel", -1);
    if (a->cls == special::Class::Hunter && was == Pin::Pounce && knocked) {
        // [Bin] knocked off: staggered for z_max_hunter_pounce_stagger_duration ([Data] the
        // knock-off clip).
        enter_phase(a, Phase::Recover, kHunterKnockoff);
        a->cooldown = t.sp.lunge_again;
        return;
    }
    if (a->cls == special::Class::Smoker) {
        enter_phase(a, Phase::Recover, kSmokerEnd);
        a->cooldown = was != Pin::None ? t.sp.tongue_hit_delay : t.sp.tongue_miss_delay;
        return;
    }
    end_ability(a, a->cls == special::Class::Jockey ? t.sp.leap_again : a->cls == special::Class::Charger ? (was == Pin::Pound ? t.sp.charge_again : t.sp.charge_interval) : 1.f, t);
}

void rush(Agent* a, const Tuning& t) {
    if (a->cls == special::Class::None) {
        a->mind.mob = true;  // one of a mob: it is told whom to go for until it runs
        return;
    }
    if (!alive(a) || a->cls == special::Class::Witch) return;  // v0.51: she keeps to her anger rule
    enter(a, State::Chase, t);
}

bool hear_noise(Agent* a, const float src[3], const coll::World& w, const Tuning& t) {
    if (a->cls == special::Class::None) return false;  // [Bin] it hears the survivors themselves (Mind::heard)
    if (!alive(a) || !calm(a->state) || a->cls == special::Class::Witch) return false;
    const float dx = src[0] - a->pos[0], dy = src[1] - a->pos[1], dz = src[2] - (a->pos[2] + t.eye_height);
    const float d = sqrtf(dx * dx + dy * dy + dz * dz);
    if (d > t.force_attack_sound_range) return false;
    if (d > t.hear_gunfire_range) {
        const float ear[3] = {a->pos[0], a->pos[1], a->pos[2] + t.eye_height};
        if (!w.clear(ear, src, kMaskSight, true)) return false;
    }
    enter_react(a, d, t);
    a->alert_close = true;  // [Bin] z_force_attack_from_sound_range: a gunshot forces the attack
    return true;
}

}  // namespace infected

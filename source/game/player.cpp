#include "player.h"

#include <math.h>
#include <string.h>

namespace player {

namespace {

float frand(uint32_t& s, float lo, float hi) {  // xorshift32
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return lo + (hi - lo) * static_cast<float>(s & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
}

void go_down(Player& p) {
    p.life = Life::Incapacitated;
    p.incap_count += 1;
    p.health = 0;
    p.temp_health = 0;
    p.incap_health = p.tune.incap_health;
    p.mv.vel[0] = p.mv.vel[1] = 0;
}

void die(Player& p) {
    p.life = Life::Dead;
    p.health = p.temp_health = p.incap_health = 0;
    p.mv.vel[0] = p.mv.vel[1] = 0;
}

}  // namespace

void spawn(Player& p, const float feet[3], float yaw, const coll::World& w) {
    const uint32_t rng = p.rng;
    const tune::Difficulty diff = p.difficulty;
    const uint32_t mask = p.mp.mask;
    p = Player();
    p.rng = rng;
    p.difficulty = diff;
    p.mp.mask = mask;
    // [Bin] movement values that differ from the Source defaults movement.h starts from.
    p.mp.max_speed = p.tune.speed;
    p.mp.accelerate = 5.f;   // sv_accelerate
    p.mp.stop_speed = 75.f;  // sv_stopspeed
    p.health = p.tune.max_health;
    p.yaw = yaw;
    move::spawn(p.mv, feet, w, p.mp);
}

float total_health(const Player& p) { return p.life == Life::Alive ? p.health + p.temp_health : 0.f; }

bool limping(const Player& p) { return p.life == Life::Alive && total_health(p) < p.tune.limp_health; }

bool last_life(const Player& p) { return p.life == Life::Alive && p.incap_count >= p.tune.max_incapacitated_count; }

float eye_height(const Player& p) { return p.life == Life::Alive ? move::eye_height(p.mv, p.mp) : p.tune.incap_eye_height; }

float current_max_speed(const Player& p) {
    if (p.life != Life::Alive) return 0.f;
    float s = limping(p) ? p.tune.limp_walk_speed : p.tune.speed;
    if (p.slow_for > 0) s *= p.tune.damage_speed_factor;
    if (p.mv.ducked && s > p.tune.crouch_speed) s = p.tune.crouch_speed;  // [Bin] survivor_crouch_speed
    return s;
}

float view_roll(const Player& p) { return p.life == Life::Alive ? 0.f : p.tune.incap_roll; }

float flash_alpha(const Player& p) {
    if (p.flash <= 0 || p.tune.screen_fade_duration <= 0) return 0.f;
    return (p.tune.screen_fade_alpha / 255.f) * (p.flash / p.tune.screen_fade_duration);
}

bool mob_hit_allowed(Player& p) {
    if (p.mob_hit_wait > 0) return false;
    p.mob_hit_wait = tune::mob_hit_interval(p.difficulty);
    return true;
}

Result take_damage(Player& p, const dmg::Info& d) {
    Result r;
    if (p.life == Life::Dead || d.amount <= 0) return r;
    float amount = d.amount;
    // v0.56.0 [Bin] fire on a survivor: times survivor_burn_factor_<difficulty>.
    if ((d.type & dmg::kBurn) && !(d.type & dmg::kBullet)) amount *= tune::survivor_burn_factor(p.difficulty);
    const bool infected = d.attacker == dmg::Attacker::Infected;
    if (infected && d.has_from) {
        // From behind: the attacker lies behind the survivor's facing.
        const float to[2] = {d.from[0] - p.mv.pos[0], d.from[1] - p.mv.pos[1]};
        const float len = sqrtf(to[0] * to[0] + to[1] * to[1]);
        const float yr = p.yaw * 3.14159265f / 180.f;
        if (len > 1e-3f && (to[0] * cosf(yr) + to[1] * sinf(yr)) / len < p.tune.hit_from_behind_cosine)
            amount *= p.tune.hit_from_behind_factor;
    }
    if (infected && p.life == Life::Incapacitated) amount *= p.tune.hit_incap_factor[static_cast<int>(p.difficulty)];
    r.taken = amount;
    p.damage_taken += amount;  // v0.60.0 the stats' damage taken

    if (p.life == Life::Incapacitated) {
        p.incap_health -= amount;
        if (p.incap_health <= 0) {
            die(p);
            r.died = true;
        }
    } else {
        // Temporary health goes first ([Obs]).
        const float from_temp = amount < p.temp_health ? amount : p.temp_health;
        p.temp_health -= from_temp;
        p.health -= amount - from_temp;
        const bool always = d.from_witch && p.witch_always_kills && p.difficulty != tune::Difficulty::Easy;
        if (p.health + p.temp_health <= 0 || always) {
            if (d.from_witch && (p.difficulty == tune::Difficulty::Impossible || always)) {
                die(p);  // the Witch kills instead of putting the survivor down
                r.died = true;
            } else if ((d.type & dmg::kFall) && amount > p.tune.incap_max_fall_damage) {
                die(p);
                r.died = true;
            } else if (p.incap_count >= p.tune.max_incapacitated_count) {
                die(p);  // the third time down kills
                r.died = true;
            } else {
                go_down(p);
                r.went_down = true;
            }
        }
    }
    if (infected) {
        p.slow_for = p.tune.damage_slow_time;
        // View kick ([Bin] z_claw_hit ranges, [SDK] spring; see tune::ViewPunch).
        p.punch_vel[0] += frand(p.rng, p.tune.claw_hit_pitch[0], p.tune.claw_hit_pitch[1]) * p.punch_tune.punch_scale;
        p.punch_vel[1] += frand(p.rng, p.tune.claw_hit_yaw[0], p.tune.claw_hit_yaw[1]) * p.punch_tune.punch_scale;
    }
    p.flash = p.tune.screen_fade_duration;
    return r;
}

void fling(Player& p, const float from[3], float force, float getup, const coll::World& w) {
    float d[3] = {p.mv.pos[0] - from[0], p.mv.pos[1] - from[1], 0};
    float l = sqrtf(d[0] * d[0] + d[1] * d[1]);
    if (l < 1e-3f) {
        const float yr = p.yaw * 3.14159265f / 180.f;  // straight under it: backwards
        d[0] = -cosf(yr);
        d[1] = -sinf(yr);
        l = 1;
    }
    d[0] /= l;
    d[1] /= l;
    d[2] = 0.2f;
    l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    for (int k = 0; k < 3; ++k) p.mv.vel[k] = d[k] / l * force;
    coll::Trace tr;
    const float up[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + 18.f};
    const float hmax[3] = {p.mp.hull_maxs[0], p.mp.hull_maxs[1], move::hull_height(p.mv, p.mp)};
    w.trace(p.mv.pos, up, p.mp.hull_mins, hmax, p.mp.mask, &tr);
    if (!tr.start_solid && tr.fraction >= 1.f) memcpy(p.mv.pos, tr.end, sizeof tr.end);
    p.mv.on_ground = false;
    p.flung = true;
    p.getup = getup;
}

bool controlled(const Player& p) { return !p.flung && p.getup <= 0; }

void avoid_teammates(const Player& p, bool self_bot, const Mate* mates, int n, const coll::World& w, Input* in) {
    if (p.life != Life::Alive || !controlled(p) || p.mv.ladder >= 0) return;
    const float w2 = p.mp.hull_maxs[0] * 2.f, h = move::hull_height(p.mv, p.mp);
    const float* a = p.mv.pos;
    for (int i = 0; i < n; ++i) {
        const float* b = mates[i].pos;
        // Both boxes raised by half their own height.
        if (fabsf(a[0] - b[0]) >= w2 || fabsf(a[1] - b[1]) >= w2) continue;
        const float lo = a[2] + h * 0.5f, hi = lo + h, mlo = b[2] + mates[i].height * 0.5f, mhi = mlo + mates[i].height;
        if (lo > mhi || mlo > hi) continue;
        // Only the first overlapping teammate counts.
        if (!self_bot && mates[i].bot) return;
        const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] + mates[i].height * 0.5f - (a[2] + h * 0.5f)};
        const float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        // [Bin] 0 at a hull's diagonal apart, sv_player_max_separation_force 500 at no distance
        // (a bot off a player also times sb_pushscale 1).
        float force = (1.f - dist / (w2 * 1.41421356f)) * 500.f;
        if (force < 0.01f) return;
        // Along the right of the movement, or of the view when standing still.
        float rx = p.mv.vel[1], ry = -p.mv.vel[0];
        const float v2 = rx * rx + ry * ry;
        const float yaw = p.yaw * 0.01745329252f, cy = cosf(yaw), sy = sinf(yaw);
        if (v2 > 0.1f) rx /= sqrtf(v2), ry /= sqrtf(v2);
        else rx = sy, ry = -cy;
        if (rx * d[0] + ry * d[1] >= 0.f) rx = -rx, ry = -ry;  // away from the teammate
        const float top = current_max_speed(p);
        const float cap = p.mv.ducked && p.mv.on_ground ? top * 1.33333f : top;
        if (force > cap) force = cap;
        // Not where there is no ground 20 units that way within a step down.
        const float from[3] = {a[0] + rx * 20.f, a[1] + ry * 20.f, a[2]};
        const float to[3] = {from[0], from[1], a[2] - p.mp.step_height};
        const float hmax[3] = {p.mp.hull_maxs[0], p.mp.hull_maxs[1], h};
        coll::Trace tr;
        w.trace(from, to, p.mp.hull_mins, hmax, p.mp.mask, &tr);
        if (tr.fraction >= 1.f && !tr.start_solid) return;
        // Added to the command, whose full stick is z_forwardspeed / z_sidespeed 450; the move
        // then tops out at the survivor's speed.
        const float own = sqrtf(in->forward * in->forward + in->right * in->right);
        const float f = in->forward * 450.f + (rx * cy + ry * sy) * force;
        const float r = in->right * 450.f + (rx * sy - ry * cy) * force;
        const float len = sqrtf(f * f + r * r);
        if (len < 1e-3f || top < 1.f) return;
        float want = fmaxf(fminf(own, 1.f), fminf(force / top, 1.f));
        if (want * top > len) want = len / top;
        in->forward = f / len * want;
        in->right = r / len * want;
        return;
    }
}

void update(Player& p, const Input& in, float dt, const coll::World& w) {
    // Looking (the same rates as the fly camera).
    p.yaw -= in.look_x * 150.f * dt;
    p.pitch += in.look_y * 110.f * dt;
    if (p.pitch > 89.f) p.pitch = 89.f;
    if (p.pitch < -89.f) p.pitch = -89.f;
    while (p.yaw >= 360.f) p.yaw -= 360.f;
    while (p.yaw < 0.f) p.yaw += 360.f;

    // Health over time.
    if (p.life == Life::Alive && p.temp_health > 0) {
        p.temp_health -= p.tune.temp_decay_rate * dt;
        if (p.temp_health < 0) p.temp_health = 0;
    } else if (p.life == Life::Incapacitated) {
        p.incap_health -= p.tune.incap_decay_rate * dt;
        if (p.incap_health <= 0) die(p);
    }
    if (p.slow_for > 0) p.slow_for -= dt;
    if (p.flash > 0) p.flash -= dt;
    if (p.mob_hit_wait > 0) p.mob_hit_wait -= dt;

    // Moving: down or dead survivors only fall; v0.51.1 nor do the flung, nor while getting up.
    move::Input mi;
    if (p.flung && p.mv.on_ground && p.mv.vel[2] <= 0) p.flung = false;  // landed: getting up
    else if (!p.flung && p.getup > 0) p.getup -= dt;
    if (p.life == Life::Alive && controlled(p)) {
        mi.forward = in.forward;
        mi.right = in.right;
        mi.jump = in.jump;
        mi.duck = in.duck;
    }
    mi.yaw_deg = p.yaw;
    mi.pitch_deg = p.pitch;
    if (p.life == Life::Alive) {
        mi.ladders = in.ladders;
        mi.ladder_count = in.ladder_count;
    }
    p.mp.max_speed = current_max_speed(p);
    const bool airborne = !p.mv.on_ground && p.mv.ladder < 0;
    const float fall_speed = -p.mv.vel[2];
    move::update(p.mv, mi, dt, w, p.mp);
    if (p.life != Life::Alive) p.mv.vel[0] = p.mv.vel[1] = 0;
    if (!p.flung && p.getup > 0 && p.mv.on_ground) p.mv.vel[0] = p.mv.vel[1] = 0;  // getting up: still
    // v0.50 [Bin] the game rules' fall damage: landing faster than 580 units/s costs
    // (speed - 580) * 100 / 520 * 1.25 health ([SDK] the speed is the downward speed at the
    // moment of landing). A survivor alive or down takes it as fall damage (above
    // survivor_incap_max_fall_damage it kills: take_damage).
    p.fell = 0;
    if (airborne && p.mv.on_ground && p.life != Life::Dead && fall_speed > 580.f) {
        dmg::Info d;
        d.amount = (fall_speed - 580.f) * (100.f / 520.f) * 1.25f;
        d.type = dmg::kFall;
        d.attacker = dmg::Attacker::World;
        p.fell = take_damage(p, d).taken;
        if (p.fell <= 0) p.fell = 0.001f;
    }

    // View punch spring ([SDK] DecayPunchAngle, in our words): damp the velocity, pull back
    // toward zero, integrate.
    float damp = 1.f - p.punch_tune.damping * dt;
    if (damp < 0) damp = 0;
    for (int k = 0; k < 2; ++k) {
        p.punch_vel[k] *= damp;
        p.punch_vel[k] -= p.punch[k] * p.punch_tune.spring * dt;
        p.punch[k] += p.punch_vel[k] * dt;
    }
}

void revive(Player& p) {
    if (p.life != Life::Incapacitated) return;
    p.life = Life::Alive;
    p.health = 1.f;
    p.temp_health = p.tune.revive_health;
    p.incap_health = 0;
}

void defibrillate(Player& p) {
    if (p.life != Life::Dead) return;
    p.life = Life::Alive;
    p.health = 50.f;
    p.temp_health = 0;
    p.incap_health = 0;
    p.incap_count = 0;
}

}  // namespace player

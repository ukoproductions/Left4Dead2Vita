// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "player.h"

#include <math.h>
#include <string.h>

#include "navmesh.h"

namespace player {

namespace {

float frand(uint32_t& s, float lo, float hi) {  // xorshift32
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return lo + (hi - lo) * static_cast<float>(s & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
}

bool in_water_at(const coll::World& w, const float feet[3]) {
    const float at[3] = {feet[0], feet[1], feet[2] + 1.f}, none[3] = {0, 0, 0};
    coll::Trace t;
    w.trace(at, at, none, none, vmapfmt::CONTENTS_WATER, &t);
    return t.start_solid || (t.contents & vmapfmt::CONTENTS_WATER);
}

void go_down(Player& p) {
    p.life = Life::Incapacitated;
    p.incap_count += 1;
    p.health = 0;
    p.temp_health = 0;
    p.incap_health = p.tune.incap_health;
    p.drain_in = 1.f;
    p.hang.was = false;
    p.mv.vel[0] = p.mv.vel[1] = 0;
}

void die(Player& p) {
    p.life = Life::Dead;
    p.health = p.temp_health = p.incap_health = 0;
    p.hang.on = false;
    p.mv.vel[0] = p.mv.vel[1] = 0;
}

// v0.65.0 no longer hanging: on its own feet, or falling.
void let_go(Player& p, const float at[3], float health, float temp, Hang::Did did) {
    p.life = Life::Alive;
    p.health = health;
    p.temp_health = temp;
    p.incap_health = 0;
    p.hang.on = false;
    p.hang.falling = did == Hang::Did::Slipped;
    p.hang.did = did;
    memcpy(p.mv.pos, at, sizeof p.mv.pos);
    p.mv.vel[0] = p.mv.vel[1] = 0;
    p.mv.vel[2] = did == Hang::Did::Slipped ? -1.f : 0.f;
    p.mv.on_ground = false;
}

// v0.65.0 [Bin] (server.dll 0x1034a3a0) once a second one that is down loses 3 health, or 12 with
// nobody of the team left standing or on a Smoker's tongue; not while someone lifts it, nor under a
// Hunter. At nothing left it dies; one that hangs lets go and falls (0x10333120).
void drain(Player& p, const Input& in, float dt) {
    p.drain_in -= dt;
    if (p.drain_in > 0 || in.helped || in.pounced) return;
    p.drain_in = 1.f;
    p.felt.keep(stress::kBleedHold);  // v0.66.0
    const float had = p.incap_health;
    p.incap_health -= in.tongued || in.standing <= 0 ? p.tune.incap_hopeless_decay_rate : p.tune.incap_decay_rate;
    p.drained = had - p.incap_health;
    if (p.incap_health > 0) return;
    if (p.hang.on) let_go(p, p.hang.hold.drop, 1.f, 0.f, Hang::Did::Slipped);
    else die(p);
}

// v0.65.0 [Bin] a step of hanging (0x102d3930, 0x10316a40).
void hang(Player& p, const Input& in, float dt, const coll::World& w) {
    Hang& h = p.hang;
    move::State& s = p.mv;
    h.since += dt;
    s.vel[0] = s.vel[1] = s.vel[2] = 0;
    s.on_ground = false;
    s.ground_model = -1;
    if (h.hold.model >= 0 && in.ledges && in.ledges->placed) {  // what it held on to has moved
        float at[6];
        bool same = in.ledges->placed(in.ledges->ctx, h.hold.model, at);
        for (int k = 0; same && k < 6; ++k) same = fabsf(at[k] - h.hold.at[k]) < 0.01f;
        if (!same) return let_go(p, h.hold.drop, h.health, h.temp, Hang::Did::Released);
    }
    h.check -= dt;
    if (h.check <= 0 && !in.helped) {
        h.check = p.tune.ledge_check_time;
        // A floor (or anything it is in) within 100 under a point 12 out from the wall: it steps down.
        const float lo[3] = {-2.f, -2.f, 0.f}, hi[3] = {2.f, 2.f, 1.f};
        const float a[3] = {h.hold.hang[0] + h.hold.normal[0] * 12.f, h.hold.hang[1] + h.hold.normal[1] * 12.f, h.hold.hang[2] + h.hold.normal[2] * 12.f};
        const float b[3] = {a[0], a[1], a[2] - 100.f};
        coll::Trace t;
        w.trace(a, b, lo, hi, p.mp.mask, &t);
        if (t.start_solid || (t.fraction < 1.f && t.normal[2] >= 0.7f)) return let_go(p, h.hold.hang, h.health, h.temp, Hang::Did::Released);
    }
    if (in.helped && in.climb) {  // the clip that climbs up carries it, facing the wall
        const float yr = hang_yaw(p) * 0.01745329252f, c = cosf(yr), n = sinf(yr);
        s.pos[0] = h.hold.hang[0] + in.climb[0] * c - in.climb[1] * n;
        s.pos[1] = h.hold.hang[1] + in.climb[0] * n + in.climb[1] * c;
        s.pos[2] = h.hold.hang[2] + in.climb[2];
        s.ducked = in.climb_ducked;
        s.duck_amount = in.climb_ducked ? 1.f : 0.f;
        return;
    }
    s.ducked = false;
    s.duck_amount = 0;
    const float d[3] = {h.hold.hang[0] - s.pos[0], h.hold.hang[1] - s.pos[1], h.hold.hang[2] - s.pos[2]};
    if (h.since < 1.f && d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 1.f) {  // [Bin] four fifths of the way there each tick
        const float left = powf(0.2f, dt * 30.f);
        for (int k = 0; k < 3; ++k) s.pos[k] = h.hold.hang[k] - d[k] * left;
    } else {
        memcpy(s.pos, h.hold.hang, sizeof s.pos);
    }
}

// Does its hull fit at `at`, standing or else crouched?
bool fits(const Player& p, const coll::World& w, const float at[3], bool ducked) {
    const float hmax[3] = {p.mp.hull_maxs[0], p.mp.hull_maxs[1], ducked ? p.mp.duck_hull_height : p.mp.hull_maxs[2]};
    coll::Trace t;
    w.trace(at, at, p.mp.hull_mins, hmax, p.mp.mask, &t);
    return !t.start_solid;
}

// v0.65.0 [Bin] (0x103028e0) where one pulled up is put: where the climb left it, 18 and 36 higher,
// 18 to each side of it, then from where it was to stand towards the middle of the nav area.
void put_on_top(Player& p, const coll::World& w, const navm::NavMesh* nav) {
    const ledge::Hold& h = p.hang.hold;
    // [Ours] without the clip's movement (a survivor converted before 0.65) it is still below.
    const bool climbed = p.mv.pos[2] > h.stand[2] - 20.f;
    const float* o = climbed ? p.mv.pos : h.stand;
    const float from[3] = {o[0], o[1], o[2]};
    static const float kTry[7][3] = {{0, 0, 0}, {0, 0, 18}, {0, 0, 36}, {18, 0, 18}, {-18, 0, 18}, {0, 18, 18}, {0, -18, 18}};
    for (int duck = p.mv.ducked ? 1 : 0; duck < 2; ++duck) {
        float at[3];
        auto take = [&]() {
            if (!fits(p, w, at, duck != 0)) return false;
            memcpy(p.mv.pos, at, sizeof at);
            p.mv.ducked = duck != 0;
            p.mv.duck_amount = duck ? 1.f : 0.f;
            return true;
        };
        for (const float(&t)[3] : kTry) {
            for (int k = 0; k < 3; ++k) at[k] = from[k] + t[k];
            if (take()) return;
        }
        if (nav && h.area >= 0 && static_cast<uint32_t>(h.area) < nav->area_count()) {
            const vnavfmt::VnavArea& a = nav->area(h.area);
            const float mid[2] = {(a.x0 + a.x1) * 0.5f, (a.y0 + a.y1) * 0.5f};
            float d[3] = {mid[0] - h.stand[0], mid[1] - h.stand[1], nav->height(h.area, mid[0], mid[1]) - h.stand[2]};
            const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), go = fminf(l, p.mp.hull_maxs[1] * 2.f - 1.f);
            if (l > 1e-3f) {
                for (int k = 0; k < 3; ++k) at[k] = h.stand[k] + d[k] / l * go + (k == 2 ? 18.f : 0.f);
                if (take()) return;
            }
        }
    }
    memcpy(p.mv.pos, h.stand, sizeof p.mv.pos);  // the search for the edge found it free, crouched
    p.mv.ducked = true;
    p.mv.duck_amount = 1.f;
}

// View punch spring ([SDK] DecayPunchAngle, in our words): damp the velocity, pull back
// toward zero, integrate.
void view_spring(Player& p, float dt) {
    float damp = 1.f - p.punch_tune.damping * dt;
    if (damp < 0) damp = 0;
    for (int k = 0; k < 2; ++k) {
        p.punch_vel[k] *= damp;
        p.punch_vel[k] -= p.punch[k] * p.punch_tune.spring * dt;
        p.punch[k] += p.punch_vel[k] * dt;
    }
}

// What passes with time, however it moves: health, being down, the timers.
void pass_time(Player& p, const Input& in, float dt) {
    if (p.life == Life::Alive && p.temp_health > 0) {
        p.temp_health -= p.tune.temp_decay_rate * dt;
        if (p.temp_health < 0) p.temp_health = 0;
    }
    p.hang.did = Hang::Did::Nothing;
    p.fell = 0;
    p.drained = 0;
    if (p.life == Life::Incapacitated) drain(p, in, dt);
    if (p.slowed < 1.f && p.mv.on_ground) p.slowed = fminf(1.f, p.slowed + p.tune.damage_speed_recover * dt);
    if (p.adrenaline > 0) p.adrenaline -= dt;
    if (p.safe_for > 0) p.safe_for -= dt;
    if (p.falls_free > 0) p.falls_free -= dt;
    if (p.room_for > 0) p.room_for -= dt;
    p.ladder_ago = p.mv.ladder >= 0 ? 0.f : p.ladder_ago + dt;
    p.attacked_ago += dt;
    p.enemy_seen_ago += dt;
    if (p.flash > 0) p.flash -= dt;
    if (p.mob_hit_wait > 0) p.mob_hit_wait -= dt;
    float sum = 0;
    for (Player::CommonHit& h : p.common_hits)
        if (h.left > 0 && (h.left -= dt) > 0) sum += h.amount;
    p.common_dps = sum / tune::kCommonWindow;
}

// [SDK] CGameMovement::CheckWater: in water at the feet. Looked at ten times a second ([Ours], each
// step in the game).
void wade(Player& p, const Input& in, float dt, const coll::World& w) {
    p.water_in -= dt;
    if (p.water_in > 0) return;
    p.water_in = 0.1f;
    p.in_water = in.water_slows && w.has_water() && in_water_at(w, p.mv.pos);
}

// v0.65.0 in the air it reaches for a ladder or an edge if the fall would hurt ([Bin] with every
// step of the movement, before it: CTerrorGameMovement's ladder move).
void reach(Player& p, const Input& in, const coll::World& w) {
    if (p.life != Life::Alive || p.hang.falling || !in.ledges || p.mv.on_ground || p.mv.ladder >= 0) return;
    ledge::Hold hold;
    int ladder = -1;
    float at[3], face[3];
    const ledge::Caught got =
        ledge::look(p.mv, p.mp, p.yaw, p.ladder_ago, in.jump_held || in.jump, in.ladders, in.ladder_count, w, *in.ledges, &hold, &ladder, at, face);
    if (got == ledge::Caught::Edge) start_hanging(p, hold);
    else if (got == ledge::Caught::Ladder) {
        p.flung = false;
        p.mv.ladder = ladder;
        memcpy(p.mv.ladder_normal, face, sizeof p.mv.ladder_normal);
        memcpy(p.mv.pos, at, sizeof p.mv.pos);
        p.mv.vel[0] = p.mv.vel[1] = p.mv.vel[2] = 0;
    }
}

// v0.65.0 [Bin] the game rules' fall damage (0x102d9230): landing at 560 units/s costs nothing, at
// 720 a full health, with the square between and beyond (0.50 to 0.64 had the Counter-Strike rule:
// 580, and 24 health for every 100 more). [SDK] `speed` is the downward speed at the moment of
// landing, and landing in water costs nothing. Alive or down, it is fall damage: 200 or more kills
// outright (take_damage).
void land(Player& p, float speed, const coll::World& w) {
    const float cost = p.life != Life::Dead ? ledge::fall_damage(speed) : 0.f;
    if (cost <= 0) return;
    if (w.has_water() && in_water_at(w, p.mv.pos)) return;
    dmg::Info d;
    d.amount = cost;
    d.type = dmg::kFall;
    d.attacker = dmg::Attacker::World;
    d.by.kind = dmg::By::Kind::World;  // [SDK] the world's own hit
    p.fell = take_damage(p, d).taken;
    if (p.fell <= 0) p.fell = 0.001f;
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

// (Where nobody may go down at all, in Death's Door, the script alone says who is on the last life.)
static bool on_last(const Player& p) { return p.third || (p.incap_count > 0 && p.incap_count >= p.tune.max_incapacitated_count); }

bool last_life(const Player& p) { return p.life == Life::Alive && on_last(p); }

bool heart_beats(const Player& p) { return (p.life == Life::Alive || p.hang.on) && on_last(p); }

float eye_height(const Player& p) {
    if (p.hang.on) return p.tune.ledge_eye_height;
    return p.life == Life::Alive ? move::eye_height(p.mv, p.mp) : p.tune.incap_eye_height;
}

void eye_at(const Player& p, float out[3]) {
    out[0] = p.mv.pos[0], out[1] = p.mv.pos[1], out[2] = p.mv.pos[2] + eye_height(p);
    if (p.at_gun)
        for (int k = 0; k < 3; ++k) out[k] = p.gun_eye[k];
}

float hang_yaw(const Player& p) {
    const float y = atan2f(-p.hang.hold.normal[1], -p.hang.hold.normal[0]) * 57.2957795f;
    return y < 0 ? y + 360.f : y;
}

void start_hanging(Player& p, const ledge::Hold& hold) {
    Hang h;
    h.on = h.was = true;
    h.hold = hold;
    h.health = p.health;
    h.temp = floorf(p.temp_health);  // [Bin] kept as a whole number
    h.check = p.tune.ledge_check_time;
    h.did = Hang::Did::Grabbed;
    p.hang = h;
    p.felt.event(stress::kCaughtLedge);  // v0.66.0
    p.life = Life::Incapacitated;
    p.incap_health = p.tune.ledge_health;
    p.drain_in = 1.f;
    p.flung = false;
    p.getup = 0;
    p.mv.vel[0] = p.mv.vel[1] = p.mv.vel[2] = 0;
    p.mv.on_ground = false;
    p.mv.ladder = -1;
    p.mv.ducked = false;
    p.mv.duck_amount = 0;
}

float stair_view_offset(Player& p, float frametime) {
    const float z = p.mv.pos[2], offset = eye_height(p);
    if (p.mv.on_ground && p.mv.ground_model < 0 && z != p.view_old_z && p.view_old_offset == offset) {
        const float dir = z > p.view_old_z ? 1.f : -1.f;
        p.view_old_z += (frametime > 0 ? frametime : 0.f) * 150.f * dir;
        const float step = 18.f;
        if (dir > 0) {
            if (p.view_old_z > z) p.view_old_z = z;
            if (z - p.view_old_z > step) p.view_old_z = z - step;
        } else {
            if (p.view_old_z < z) p.view_old_z = z;
            if (z - p.view_old_z < -step) p.view_old_z = z + step;
        }
        return p.view_old_z - z;
    }
    p.view_old_z = z;
    p.view_old_offset = offset;
    return 0.f;
}

float run_speed(const Player& p) {
    // v0.65.0 [Bin] (0x102c9a30) the first of these that holds
    if (p.adrenaline > 0) return p.tune.adrenaline_speed;
    if (p.fading && p.temp_health <= 0 && p.health <= 1.f) return p.tune.fading_speed;
    if (p.in_water) return p.tune.water_speed;
    return limping(p) ? p.tune.limp_speed : p.tune.speed;
}

float standing(const Player& p) {
    const float up = p.mp.eye_height, down = p.mp.duck_eye_height;
    return up != down ? (eye_height(p) - down) / (up - down) : 1.f;
}

float current_max_speed(const Player& p) {
    if (p.life != Life::Alive) return 0.f;
    // Crouched survivor_crouch_speed (0x102d5404); and what the last hit left of it, on the ground (0x10238f80).
    const float s = p.mv.ducked || p.mv.duck_amount > 0 ? p.tune.crouch_speed : p.scoped ? fminf(run_speed(p), kWalkSpeed) : run_speed(p);
    return p.mv.on_ground ? s * p.slowed : s;
}

float ridden_speed(const Player& p, float least) {
    if (p.in_water) return p.tune.water_speed;
    return p.tune.speed * fmaxf(least, fminf(total_health(p) / 100.f, 1.f));
}

float view_roll(const Player& p) { return p.life == Life::Alive || p.hang.on ? 0.f : p.tune.incap_roll; }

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
    if (p.safe_for > 0 && d.type != dmg::kFall) return r;  // v0.65.0 [Bin] (0x10301580) just rescued
    if ((d.type & dmg::kFall) && p.falls_free > 0) {  // v0.66.0 [Bin] (0x10333160)
        if (p.falls_free_once) p.falls_free = 0;
        return r;
    }
    float amount = d.amount;
    // v0.56.0 [Bin] fire on a survivor: times survivor_burn_factor_<difficulty>.
    if ((d.type & dmg::kBurn) && !(d.type & dmg::kBullet)) amount *= tune::survivor_burn_factor(p.difficulty);
    const bool infected = d.attacker == dmg::Attacker::Infected;
    // [Bin] 0x1032a010: a common's hit on a downed survivor goes by the difficulty. On any other it does half
    // from behind (the way they look), and half again while a chainsaw cuts in their hands. A special's is
    // never scaled (until v0.66.1 every infected's was: a Tank's or a Witch's hit in the back did half).
    if (infected && d.common) {
        if (p.life == Life::Incapacitated) {
            amount *= p.tune.hit_incap_factor[static_cast<int>(p.difficulty)];
        } else {
            const float to[2] = {d.from[0] - p.mv.pos[0], d.from[1] - p.mv.pos[1]};
            const float len = sqrtf(to[0] * to[0] + to[1] * to[1]);
            const float yr = p.yaw * 3.14159265f / 180.f;
            if (d.has_from && len > 1e-3f && (to[0] * cosf(yr) + to[1] * sinf(yr)) / len < p.tune.hit_from_behind_cosine)
                amount *= p.tune.hit_from_behind_factor;
            if (p.sawing) amount *= p.tune.hit_chainsawer_factor;
        }
        p.common_hits[p.common_next] = {d.amount, tune::kCommonWindow};  // as dealt
        p.common_next = (p.common_next + 1) % 32;
    }
    // [Bin] 0x1032a504: acid does 1 at a time to whoever is down or under a Hunter or a Charger, half to a bot.
    if (d.type & dmg::kAcid) {
        if (p.life == Life::Incapacitated || p.held_by == held::Pin::Pounce || p.held_by == held::Pin::Pound) amount = 1.f;
        else if (p.bot) amount *= 0.5f;
        else amount = tune::acid_beside_commons(amount, p.common_dps, p.difficulty);
    }
    r.taken = amount;
    p.damage_taken += amount;  // v0.60.0 the stats' damage taken
    if (infected && !d.common && !d.from_witch) p.damage_by_specials += amount;  // v1.1.0
    if (p.struck.amount <= 0) p.struck = {amount, d.by};  // v1.0.3
    if (infected) p.attacked_ago = 0;
    // v0.66.0 [Bin] (0x10306260) an enemy's hit wears it down; nobody's only when it burns or shocks.
    const bool nobody = d.attacker == dmg::Attacker::World || d.attacker == dmg::Attacker::Debug;
    if (infected || (nobody && (d.type == dmg::kShock || (d.type & dmg::kBurn))))
        p.felt.event(stress::hurt(amount, p.tune.max_health, p.life == Life::Incapacitated));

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
        if (p.health + p.temp_health <= 0 || always || (d.type & dmg::kDowns)) {
            if (d.from_witch && (p.difficulty == tune::Difficulty::Impossible || always)) {
                die(p);  // the Witch kills instead of putting the survivor down
                r.died = true;
            } else if ((d.type & dmg::kFall) && amount >= p.tune.incap_max_fall_damage) {
                die(p);
                r.died = true;
            } else if (p.hang.falling) {
                die(p);  // v0.65.0 [Bin] it had let go of an edge
                r.died = true;
            } else if (p.incap_count >= p.tune.max_incapacitated_count) {
                die(p);  // the third time down kills
                r.died = true;
            } else {
                // v0.66.0 [Bin] not by a teammate's shot in a quiet moment.
                if (d.attacker != dmg::Attacker::Survivor || p.enemy_seen_ago < stress::kRecentEnemy)
                    p.felt.event(stress::went_down(p.incap_count));
                go_down(p);
                r.went_down = true;
            }
        }
    }
    // [Bin] 0x10331ae0: a common's hit leaves a quarter of the speed, and so does a teammate's, though not with
    // adrenaline or under a Jockey. Any other hurt gives it back, a special's too (until v0.66.1 theirs slowed).
    if (!(infected && d.common) && d.attacker != dmg::Attacker::Survivor) p.slowed = 1.f;
    else if (p.adrenaline <= 0 && p.held_by != held::Pin::Ride && !p.keeps_pace) p.slowed = p.tune.damage_speed_factor;
    if (infected) {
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
    for (int k = 0; k < 3; ++k) d[k] /= l;
    hurl(p, d, force, held::Rise::TankThrown, getup, w);
}

void run_aside(Player& p, const float push[3]) {
    float* v = p.mv.vel;
    const float had = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    float n[3];
    for (int k = 0; k < 3; ++k) n[k] = v[k] + push[k];
    const float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (l < 1e-3f) return;
    const float capped = l < 220.f ? l : 220.f, now = capped > had ? capped : had;
    for (int k = 0; k < 3; ++k) v[k] = n[k] / l * now;
}

void hurl(Player& p, const float dir[3], float force, held::Rise how, float getup, const coll::World& w) {
    for (int k = 0; k < 3; ++k) p.mv.vel[k] = dir[k] * force;
    coll::Trace tr;
    const float up[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + 18.f};
    const float hmax[3] = {p.mp.hull_maxs[0], p.mp.hull_maxs[1], move::hull_height(p.mv, p.mp)};
    w.trace(p.mv.pos, up, p.mp.hull_mins, hmax, p.mp.mask, &tr);
    if (!tr.start_solid && tr.fraction >= 1.f) memcpy(p.mv.pos, tr.end, sizeof tr.end);
    p.mv.on_ground = false;
    p.mv.ladder = -1;
    lie(p, how, getup);
    p.flung = true;
    p.seen_from_outside = 3.f;
}

void lie(Player& p, held::Rise how, float secs) {
    p.flung = false;
    p.getup = secs;
    p.rise = how;
    p.rise_t = 0;
    p.body_held = false;
}

bool note_hold(Player& p, held::Pin now, held::Pin* was) {
    using P = held::Pin;
    const P before = p.held_by;
    p.held_by = now;
    if (now == before) return false;
    if (now != P::None && now != P::Slam) {  // whoever grabs it ends that
        p.flung = false;
        p.getup = 0;
        p.rise = held::Rise::None;
        p.body_held = false;
        return false;
    }
    if (now != P::None || before == P::Slam) return false;
    *was = before;
    if (before != P::Carry) p.safe_for = fmaxf(p.safe_for, p.tune.rescued_time);
    return true;
}

bool controlled(const Player& p) { return !p.flung && p.getup <= 0; }

void avoid_teammates(const Player& p, bool self_bot, const Mate* mates, int n, const coll::World& w, Input* in) {
    if (p.life != Life::Alive || !controlled(p) || p.mv.ladder >= 0 || p.room_for > 0) return;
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
    // v1.0.0 [Bin] client 0x101364a4 "+lookspin": half a turn in joy_lookspin_default (0.35 s), the way the last turn went; the
    // stick turns nothing until it is over.
    constexpr float kSpinTime = 0.35f;
    if (in.turn_around && p.spin_left <= 0) p.spin_left = kSpinTime;
    if (p.spin_left > 0) {
        const float step = fminf(dt, p.spin_left);
        p.spin_left -= step;
        p.yaw += (p.last_turn >= 0 ? 180.f : -180.f) / kSpinTime * step;
    } else {
        if (in.look_x != 0) p.last_turn = -in.look_x;
        p.yaw -= in.look_x * 150.f * dt;
        p.pitch += in.look_y * 110.f * dt;
    }
    if (p.pitch > 89.f) p.pitch = 89.f;
    if (p.pitch < -89.f) p.pitch = -89.f;
    while (p.yaw >= 360.f) p.yaw -= 360.f;
    while (p.yaw < 0.f) p.yaw += 360.f;

    pass_time(p, in, dt);
    wade(p, in, dt, w);
    reach(p, in, w);
    if (p.hang.on) {
        hang(p, in, dt, w);
        view_spring(p, dt);
        return;
    }

    // Moving: down or dead survivors only fall; v0.51.1 nor do the flung, nor while getting up.
    move::Input mi;
    p.rise_t += dt;
    if (p.seen_from_outside > 0) p.seen_from_outside -= dt;
    if (p.flung && p.mv.on_ground && p.mv.vel[2] <= 0) p.flung = false, p.rise_t = 0;  // landed: getting up
    else if (!p.flung && p.getup > 0) p.getup -= dt;
    if (p.life == Life::Alive && controlled(p)) {
        mi.forward = in.forward;
        mi.right = in.right;
        mi.jump = in.jump;
        mi.duck = in.duck;
        mi.auto_duck = in.auto_duck;
    }
    mi.yaw_deg = p.yaw;
    mi.pitch_deg = p.pitch;
    if (p.life == Life::Alive) {
        mi.ladders = in.ladders;
        mi.ladder_count = in.ladder_count;
    }
    p.mp.max_speed = current_max_speed(p);
    // v0.66.0 [Bin] 0x102c9a30: walking counts on the ground, and not crouched.
    if (in.walk && p.life == Life::Alive && p.mv.on_ground && !p.mv.ducked && p.mv.duck_amount <= 0)
        p.mp.max_speed = fminf(p.mp.max_speed, p.tune.walk_speed * p.slowed);
    const bool airborne = !p.mv.on_ground && p.mv.ladder < 0;
    const float fall_speed = -p.mv.vel[2];
    move::update(p.mv, mi, dt, w, p.mp);
    if (p.life != Life::Alive) p.mv.vel[0] = p.mv.vel[1] = 0;
    if (airborne && p.mv.on_ground) land(p, fall_speed, w);
    view_spring(p, dt);
}

void follow(Player& p, const Input& in, float landed, float dt, const coll::World& w) {
    pass_time(p, in, dt);
    wade(p, in, dt, w);
    reach(p, in, w);
    if (p.hang.on) hang(p, in, dt, w);
    else if (landed > 0) land(p, landed, w);
}

void revive(Player& p, const coll::World* w, const navm::NavMesh* nav) {
    if (p.life != Life::Incapacitated) return;
    if (p.hang.on) {
        // v0.65.0 [Bin] (0x1031fa20) it keeps the share of its health that it had strength left;
        // what is lost goes from the temporary health first.
        const float total = p.hang.health + p.hang.temp, kept = floorf(p.incap_health / p.tune.incap_health * total);
        float health = 1.f, temp = p.tune.revive_health;
        if (total > 1.f && kept > 1.f) {
            const float lost = total - kept;
            health = p.hang.temp > lost ? p.hang.health : kept;
            temp = p.hang.temp > lost ? p.hang.temp - lost : 0.f;
        }
        p.room_for = p.tune.rescued_time;
        if (w) put_on_top(p, *w, nav);
        else memcpy(p.mv.pos, p.hang.hold.stand, sizeof p.mv.pos);
        const float at[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2]};
        return let_go(p, at, health, temp, Hang::Did::Nothing);
    }
    p.life = Life::Alive;
    p.health = 1.f;
    p.temp_health = p.tune.revive_health;
    p.incap_health = 0;
    p.fading = true;
    p.hang.falling = false;
    p.safe_for = p.tune.rescued_time;
}

// v0.65.0 [Bin] (0x103cd270) the temporary health goes with it.
void use_kit(Player& p) {
    p.health = floorf(p.health + (p.tune.max_health - p.health) * p.tune.first_aid_heal_percent);
    p.temp_health = 0;
    p.incap_count = 0;
    p.third = false;
    p.fading = false;
}

void fade(Player& p) {
    p.temp_health = p.health;
    p.health = 1.f;
    p.fading = true;
}

void soothe(Player& p, float amount) {
    p.temp_health = fmaxf(0.f, fminf(p.temp_health + amount, p.tune.max_health - p.health));
}

void use_pills(Player& p, bool adrenaline) {
    p.temp_health = fminf(p.temp_health + (adrenaline ? 25.f : p.tune.pain_pills_health), p.tune.max_health - p.health);
    if (adrenaline) p.adrenaline = p.tune.adrenaline_time;
}

void defibrillate(Player& p) {
    if (p.life != Life::Dead) return;
    p.life = Life::Alive;
    p.health = 50.f;
    p.temp_health = 0;
    p.incap_health = 0;
    p.incap_count = 0;
    p.third = false;
    p.fading = false;
    p.hang = Hang();
}

}  // namespace player

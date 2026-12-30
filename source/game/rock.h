// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6: the Tank's rock. [Bin] server.dll CTankRock and his throw (0x10367c70 .. 0x1036a300), his aim
// 0x10472e60, what it does to what it meets 0x103684e0 with the damages of 0x102661a0. Our own code from what
// they do:
//
//   He tears it out of the ground and lifts it over his head with it in his hands (his clip's AE_ATTACK_HIT);
//   it leaves them at AE_ATTACK_END, at 800 units a second the way he looks, plus his own speed. Cut short
//   (he dies, he stumbles), the rock in his hands is just gone.
//   All that time he looks at where the survivor will be: half a second and the flight's time ahead, higher by a
//   hundredth of a degree a unit away and 30 at the most. On Easy he does not lead, he misses by 100 units.
//   It falls with 0.4 of the world's gravity. Its box grows from 4 units to each side to 16 in half a second;
//   from then on it can be shot to pieces (50 health).
//   A survivor who stands within 100 units (75 on Easy) of its way, with nothing between and not in a saferoom, is hit;
//   one who is down only when it runs into them, and then nothing happens to them. Infected are hit where it goes
//   and do not stop it; a door within 40 units is, and what breaks does not stop it either. Anything else ends it.
//
// Platform-independent and host-tested.
#pragma once

#include <stdint.h>

#include "collision.h"

namespace rock {

constexpr float kForce = 800.f;       // z_tank_throw_force
constexpr float kGravity = 0.4f;      // of the world's
constexpr float kHalfFirst = 4.f, kHalf = 16.f, kGrows = 0.5f;
constexpr float kHealth = 50.f;       // z_tank_throw_health
constexpr float kRadius = 100.f;      // z_tank_rock_radius
constexpr float kDoor = 40.f;         // a door this near it
constexpr float kLead = 0.5f;         // tank_throw_lead_time_factor, seconds
constexpr float kLoftRate = 0.01f, kLoftMax = 30.f;  // tank_throw_loft_rate, tank_throw_max_loft_angle (degrees)
constexpr float kError = 100.f;       // tank_throw_aim_error, on Easy
constexpr float kInfected = 1000.f;   // [Bin] what it does to any other infected: z_witch_health
constexpr float kThing = 999.9f;      // ... and to a door or whatever breaks
constexpr uint32_t kMaskClear = 0x200400bu;  // what counts as in between

// [Data] what he finds under his feet: a tree in the green, a lump of concrete anywhere else.
enum class Kind : uint8_t { Chunk, Trunk, kCount };
inline Kind kind_on(char surface) { return surface == 'O' ? Kind::Trunk : Kind::Chunk; }

struct Rock {
    float pos[3] = {0, 0, 0}, vel[3] = {0, 0, 0};
    float ang[3] = {0, 0, 0}, turn[3] = {0, 0, 0};  // degrees; degrees a second
    float age = 0, health = kHealth;
    float damage = 0;    // 0: a Tank's, by the difficulty; else the map's own
    uint32_t id = 0;
    uint32_t by = 0;     // the Tank's uid; 0: the map's
    Kind kind = Kind::Chunk;
    uint32_t met[8] = {};  // the infected it has hit, each once
    uint8_t met_n = 0;
};

float half(float age);                                   // its box, to each side
inline bool can_be_shot(const Rock& r) { return r.age >= kGrows && r.health > 0; }

// Where he looks to throw at one whose middle is `centre`, moving with `vel`, `away` units from him.
// `miss`: Easy's angle, his alone for this throw (radians); below -9 there is none.
constexpr float kNoMiss = -10.f;
void aim(const float eye[3], const float centre[3], const float vel[3], float away, float miss, float at[3]);

// From his hands: `hand` where they hold it, `centre` his middle (a wall between the two keeps it on his side), `look`
// the way he looks, `own` his speed, `rnd` 0..1.
// `force`: z_tank_throw_force, as the mode has it.
void launch(Rock* r, const float hand[3], const float centre[3], const float ang[3], const float look[3], const float own[3], float rnd,
            const coll::World& w, float force = kForce);
// [Bin] 0x10369fa0, 0x1036a1e0: a map's env_rock_launcher, at `to`, or that way when null.
void launch_at(Rock* r, const float from[3], const float* to, const float dir[3], float gravity, float rnd);

struct Body {
    float centre[3] = {0, 0, 0}, half[3] = {16.f, 16.f, 36.f};
    int slot = 0;
    bool down = false, sheltered = false;  // incapacitated; in a saferoom
};
struct Event {
    int body = -1;       // the slot of the survivor it met
    bool hurts = false;  // ... who is not down already
    bool stops = false;  // it has met something that ends it, at Rock::pos
    int model = -1;      // the brush model it met: the caller breaks it, and only one that holds ends the rock
};
// `radius`: kRadius, by the difficulty. A joined player's (`puppet`) only flies.
void fly(Rock* r, float dt, float gravity, float radius, const coll::World& w, const Body* bodies, int n, bool puppet, Event* ev);

// How far along a..b a line meets its box (above 1: not); the same for any box about `centre`.
float ray(const Rock& r, const float a[3], const float b[3]);
float meets(const float a[3], const float b[3], const float centre[3], const float half[3]);

}  // namespace rock

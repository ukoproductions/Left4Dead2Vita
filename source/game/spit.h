// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.2: the Spitter's spit in the air. [Bin] server.dll CSpitAbility (0x10366a10) and
// CSpitterProjectile (0x103e28b0 .. 0x103e2f30), its movement [SDK] a thrown grenade's (CBaseEntity's
// "fly, bounce" move). Our own code from what they do:
//
//   It leaves 24 units ahead of her eyes (or from them, with something in the way) for the survivor's
//   feet, 50 above those when anything stands between, at 900 a second. It flies straight: no
//   gravity for its first second. Then, or as soon as it meets a wall, it falls; the second takes 0.7 of
//   its speed too.
//   A floor (or anything it can lie on) bursts it, and a survivor does, at their feet; a wall throws it back
//   a little; other infected are not in its way. When it has lain nearly still for a moment it bursts too.
//
// Not done: a breakable floor lets it lie, the sky swallows it.
//
// Platform-independent and host-tested.
#pragma once

#include <stdint.h>

#include "collision.h"

namespace spit {

constexpr float kSpeed = 900.f;     // z_spit_velocity
constexpr float kAhead = 24.f;      // from her eyes
constexpr float kOver = 50.f;       // over the feet of one it does not see whole
constexpr float kHalf = 2.f;        // [SDK] a grenade's box
constexpr float kStraight = 1.f;    // s without gravity
constexpr float kSlowed = 0.3f;     // of its speed, then
constexpr float kThink = 0.1f;
constexpr float kStill = 5.f;       // units a second: as good as lying
constexpr float kElasticity = 0.75f * 0.2f;  // its own times the surface's ([Data] concrete's; not asked)

struct Blob {
    float pos[3] = {0, 0, 0}, vel[3] = {0, 0, 0};
    float ang[3] = {0, 0, 0}, turn[3] = {0, 0, 0};  // degrees; degrees a second
    float age = 0, think_in = kThink;
    int still = 0;       // looks in a row at which it hardly moved
    bool falls = false, slowed = false;
    uint32_t id = 0;
    uint32_t by = 0;     // v1.0.3 the Spitter's uid
};

// The nearest survivor in the way of a box of 2 to each side from a to b: how far along (above 1: none),
// and where their feet are.
using BodyFn = float (*)(void* ctx, const float a[3], const float b[3], float feet[3]);

struct Event {
    bool bounced = false;  // "SpitProjectile.Bounce"
    bool burst = false;    // it is gone, ...
    bool pool = false;     // ... and there is ground for its acid:
    float at[3] = {0, 0, 0}, normal[3] = {0, 0, 1};
    int model = -1;        // the brush model that lies on, -1 the world
};

// eye: hers; feet: the one she spits at. `rnd`: two random numbers 0..1, for its tumbling.
void launch(Blob* b, const float eye[3], const float feet[3], const coll::World& w, const float rnd[2], float speed = kSpeed);
void fly(Blob* b, float dt, float gravity, const coll::World& w, BodyFn body, void* ctx, Event* ev);

}  // namespace spit

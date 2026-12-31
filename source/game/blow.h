// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 What struck an infected, for the blood and the wound it leaves; and the blood of one hit, to be drawn. The same
// for everybody's hits: the player's, the bots', another Vita's.
#pragma once

#include <stdint.h>

#include "melee_swing.h"

namespace blow {

enum class Kind : uint8_t { None, Bullet, Swing, Saw, kCount };
enum Flags : uint8_t {
    kWounds = 1,   // ammunition that leaves wounds
    kSniper = 2,
    kSlash = 4,    // a blade
    kClub = 8,
    kHeads = 16,   // takes heads off ("decapitates")
    kAll = 31,
};

constexpr int kMaxHitbox = 62;

struct Blow {
    Kind kind = Kind::None;
    uint8_t flags = 0;
    int hitbox = -1;                      // -1: none known
    swing::Side from = swing::Side::None, to = swing::Side::None;
    float yaw = 0;                        // where who struck looked (degrees)
    float amount = 0;                     // the damage before armour and the head's share: how much it bleeds
    float at[3] = {0, 0, 0};              // where
    float dir[3] = {0, 0, 0};             // which way the blood goes (a bullet's way, across a blade's; a club has none)
    float push[3] = {0, 0, 0};            // which way it is knocked (length 1, or none)
};

// [SDK] TraceBleed: under 10 damage one stain, under 25 two, else four; each up to `noise` off the way of the hit.
inline int stains(float amount) { return amount < 10.f ? 1 : amount < 25.f ? 2 : 4; }
inline float noise(int stains) { return stains == 1 ? 0.1f : stains == 2 ? 0.2f : 0.3f; }

struct Bleed {
    uint32_t uid = 0;
    int by = -2;              // who did it: -1 the player, 0.. a bot, -2 nobody known
    Kind kind = Kind::None;   // None: a blast's wound, no blood of its own
    bool buckshot = false, burst = false;  // burst: blood_impact_headshot_01
    bool own = false;         // a hit of this Vita's on another's infected: drawn already, only `burst` is news
    uint8_t stains = 0, group = 0;
    float at[3] = {0, 0, 0}, dir[3] = {0, 0, 0}, push[3] = {0, 0, 0};
    int wound = -1;           // a new one, and which it has now
    int wounds[2] = {-1, -1};
};

}  // namespace blow

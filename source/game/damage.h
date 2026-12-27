// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// A damage event, in the spirit of Source's CTakeDamageInfo ([SDK]): who did how much of what
// kind, from where. The victim applies its own rules (player.h). Platform-independent.
#pragma once

#include <stdint.h>

namespace dmg {

// Damage type bits, the values Source uses ([SDK] DMG_*).
enum Type : uint32_t {
    kGeneric = 0,
    kCrush = 1u << 0,
    kBullet = 1u << 1,
    kSlash = 1u << 2,
    kBurn = 1u << 3,
    kFall = 1u << 5,
    kBlast = 1u << 6,
    kClub = 1u << 7,
    kShock = 1u << 8,
    kAcid = 1u << 10,   // v0.66.1 [Bin] what marks the Spitter's acid (DMG_ENERGYBEAM)
    kDowns = 1u << 15,  // v0.66.1 [Bin] whoever it hits goes down, whatever health is left
};

enum class Attacker : uint8_t { World, Infected, Survivor, Debug };

// v1.0.3 Whose hit it is, for the marks round the crosshair (hit_marks.h). Unknown: nothing the
// player's own game knows of ([Bin] a trigger, the map's own fire or explosion).
struct By {
    enum class Kind : uint8_t { Unknown, World, Infected, Survivor, kCount } kind = Kind::Unknown;
    int32_t id = 0;  // Infected: its uid; Survivor: -1 this Vita's own, 0.. another
    static By infected(uint32_t uid) { return {Kind::Infected, static_cast<int32_t>(uid)}; }
    static By survivor(int who) { return {Kind::Survivor, who}; }
    bool operator==(const By& o) const { return kind == o.kind && id == o.id; }
};

struct Info {
    float amount = 0;
    uint32_t type = kGeneric;
    Attacker attacker = Attacker::World;
    bool from_witch = false; // v0.56.0: the Witch's slash (player::take_damage's witch rule)
    bool common = false;     // v0.66.1: a common infected's hit (only theirs are scaled: take_damage)
    bool has_from = false;   // from[] is valid: the attacker's position (direction of the hit)
    float from[3] = {0, 0, 0};
    By by;                   // v1.0.3
};

}  // namespace dmg

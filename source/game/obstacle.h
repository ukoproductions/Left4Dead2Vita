// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.65.0: what stands in the way of an infected or a survivor bot, and what is done about it.
//
// The game has one test for "this can be smashed" that commons, specials, the Tank, the Witch and
// the survivor bots all ask when they run into something ([Bin] server.dll 0x1012a600, [SDK]
// IsBreakableEntity is its older self), and one rule for who strikes a door how hard. Both live in
// entities.cpp (System::obstacle, System::blow); the infected and the bots only see this record.
// docs/SPEC_breakables.md has the rules in full.
#pragma once

#include <stdint.h>

namespace obst {

enum class Kind : uint8_t {
    None,
    PropDoor,   // prop_door_rotating (a saferoom's: `checkpoint`)
    FuncDoor,   // func_door, func_door_rotating
    Wall,       // prop_wall_breakable
    Smashable,  // glass, boards, crates, ...: health 1 to 200
};
enum class Door : uint8_t { Closed, Opening, Open, Closing };

struct Obstacle {
    Kind kind = Kind::None;
    Door door = Door::Closed;
    bool locked = false;
    bool checkpoint = false;
    bool walkable = true;  // [Data] prop data "AIWalkable": an infected leaves it alone until it is stuck
    bool thin = false;     // [Bin] 0x10351d30: health 10 or less: run straight through
    int entity = -1;
    float mins[3] = {0, 0, 0}, maxs[3] = {0, 0, 0};  // its box in the world

    bool is_door() const { return kind == Kind::PropDoor || kind == Kind::FuncDoor; }
    void centre(float out[3]) const {
        for (int a = 0; a < 3; ++a) out[a] = (mins[a] + maxs[a]) * 0.5f;
    }
};

// Who strikes. Burst: a NextBot (a common, the Witch) running through something thin. RunInto: a
// player (a survivor, a special) doing so.
// StuckOn: a common that cannot get past an open door; Use: it opens a func_door.
enum class Striker : uint8_t { Common, Claw, Tank, Witch, Charge, Pounce, Burst, RunInto, StuckOn, Use };

// Who asks what a thing is: [Data] some may only be broken by a Tank, or by the infected.
enum class By : uint8_t { Survivor, Infected, Tank };

// [Bin] the damage of a blow: PunchVictim and the claws (z_door_pound_damage 60, a claw five times
// that, a Tank twenty; z_breakable_damage 4, a Tank 999.9), the Witch's slash (1000 to a door, 100
// to the rest), a charge into a door (1000) or a loose prop (z_charge_prop_damage 20), a pounce
// into a door (z_pounce_door_damage 500), and the two ways of running through something thin.
constexpr float kDoorPound = 60.f, kClawDoor = 5.f, kTankDoor = 20.f, kBreakable = 4.f, kTankBreakable = 999.9f;
constexpr float kWitchDoor = 1000.f, kWitchBreakable = 100.f, kChargeDoor = 1000.f, kChargeProp = 20.f, kPounceDoor = 500.f;
constexpr float kBurst = 100.f, kRunInto = 10.f, kRunSpeed = 120.f, kThinHealth = 10.f, kSmashableHealth = 200.f, kStuckOn = 2000.f;

// How far a box [mn, mx] is from the obstacle's (0 when they touch).
inline float gap(const Obstacle& o, const float mn[3], const float mx[3]) {
    float d2 = 0;
    for (int a = 0; a < 3; ++a) {
        const float d = o.mins[a] > mx[a] ? o.mins[a] - mx[a] : mn[a] > o.maxs[a] ? mn[a] - o.maxs[a] : 0.f;
        d2 += d * d;
    }
    return __builtin_sqrtf(d2);
}

}  // namespace obst

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.1 a survivor in the hands of a Special Infected, thrown, or getting up again: where it is, which way
// its body faces and which clip it plays. [Bin] server.dll 0x10342930 (the survivors' clips), 0x10342390 (the
// Charger's), 0x10346a40 (the carry); client.dll 0x10280a00 (the pair in step), 0x10280d40 (facing).
// docs/SPEC_infected_behaviour.md, section 8. Platform-independent and host-tested.
#pragma once

#include <math.h>
#include <stdint.h>

namespace held {

// What a special does to the survivor it holds. Slam: a Charger has slammed it and is about to pound it.
enum class Pin : uint8_t { None, Pounce, Tongue, Choke, Ride, Carry, Pound, Slam };

// Which way a Charger pounds: on the ground, against a ceiling, against a wall.
enum class Pound : uint8_t { Down, Up, North };

// The survivors' numbers in the game: a Charger has clips of its own for two of them.
constexpr int kProducer = 1, kCoach = 2;

inline const char* charger_clip(Pound p, int character) {
    if (p == Pound::Up) return "ACT_TERROR_CHARGER_POUND_UP";
    if (p == Pound::North) return "ACT_TERROR_CHARGER_POUND_NORTH";
    return character == kProducer ? "ACT_TERROR_CHARGER_POUND_DOWN_PRODUCER"
         : character == kCoach    ? "ACT_TERROR_CHARGER_POUND_DOWN_COACH" : "ACT_TERROR_CHARGER_POUND_DOWN";
}

inline const char* pounded_clip(Pound p, bool down) {
    return down ? "ACT_TERROR_CHARGER_POUNDED_INCAP"
         : p == Pound::Up ? "ACT_TERROR_CHARGER_POUNDED_UP"
         : p == Pound::North ? "ACT_TERROR_CHARGER_POUNDED_NORTH" : "ACT_TERROR_CHARGER_POUNDED_DOWN";
}

// A Charger and its survivor are drawn from one and the same point, face to face. Where the survivor is
// after `dt`: carried, on its way there over the first 0.2 s; pounded, 0.8 of what is left with each of the
// game's 30 steps a second. `since`: seconds since that began. Slammed while carried: where the Charger ended
// up, and there it stays until the pounding (together() is false then).
constexpr float kGrabTime = 0.2f, kStep = 30.f;
inline bool together(Pin pin, float since, bool carried) {
    return pin == Pin::Carry || pin == Pin::Pound || (pin == Pin::Slam && carried && since <= 0);
}
inline void draw_in(Pin pin, float since, const float at[3], float dt, float pos[3]) {
    float left = 0;
    if (pin == Pin::Carry) left = since < kGrabTime ? powf(1.f - fmaxf(since, 0.f) / kGrabTime, dt * kStep) : 0.f;
    else if (pin == Pin::Pound) left = powf(0.8f, dt * kStep);
    for (int k = 0; k < 3; ++k) pos[k] = at[k] + (pos[k] - at[k]) * left;
}

// What keeps a survivor from doing anything once nobody holds it (or not yet).
enum class Rise : uint8_t { None, TankThrown, ChargerThrown, SlammedWall, SlammedGround, FromPounce, FromPound, HitByRock };

// Its clip: `flying` thrown and still in the air, `t` seconds since that (or the landing) began.
inline const char* clip(Rise r, bool flying, float t) {
    constexpr float kHit = 1.f / 6.f;  // [Data] the length of both HIT_BY clips
    switch (r) {
        case Rise::ChargerThrown:
            return !flying ? "ACT_TERROR_CHARGERHIT_LAND_SLOW" : t < kHit ? "ACT_TERROR_HIT_BY_CHARGER" : "ACT_TERROR_IDLE_FALL_FROM_CHARGERHIT";
        case Rise::SlammedWall: return "ACT_TERROR_SLAMMED_WALL";
        case Rise::SlammedGround: return "ACT_TERROR_SLAMMED_GROUND";
        case Rise::FromPounce: return "ACT_TERROR_POUNCED_TO_STAND";
        case Rise::FromPound: return "ACT_TERROR_CHARGERHIT_LAND_SLOW";
        case Rise::HitByRock: return "ACT_TERROR_TANKROCK_TO_STAND";  // v1.0.6 [Bin] 0x10316fd0: knocked flat where it stands
        default:
            return !flying ? "ACT_TERROR_TANKPUNCH_LAND" : t < kHit ? "ACT_TERROR_HIT_BY_TANKPUNCH" : "ACT_TERROR_IDLE_FALL_FROM_TANKPUNCH";
    }
}

inline bool slammed(Rise r) { return r == Rise::SlammedWall || r == Rise::SlammedGround; }

// [Bin] 0x1032cf90: stumbling along `to` (degrees), by how that lies to the way it faces.
inline const char* stumble_clip(float to, float yaw) {
    float d = fmodf(to - yaw + 540.f, 360.f);
    if (d < 0) d += 360.f;
    d -= 180.f;
    return fabsf(d) <= 45.f ? "ACT_TERROR_SHOVED_FORWARD" : fabsf(d) >= 135.f ? "ACT_TERROR_SHOVED_BACKWARD"
         : d > 0 ? "ACT_TERROR_SHOVED_LEFTWARD" : "ACT_TERROR_SHOVED_RIGHTWARD";
}
// ... and for how long ([Bin] survivor_max_tongue_stagger_duration). Its clip moves it.
constexpr float kStumbleTime = 1.5f;

}  // namespace held

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 the rules for a player on the infected's side ([Bin] server.dll; docs/SPEC_modes.md, "Playing as the infected"): how long
// the dead wait, where a ghost may come to life, who controls the Tank and for how long, which infected comes next. Numbers only:
// what it looks at comes from app/play_infected.
#pragma once

#include <stdint.h>

#include "special_class.h"

namespace pz {

struct Numbers {  // convars; Versus' own values come from the mode ([Data] gamemodes.txt)
    float delay_min = 20.f, delay_max = 30.f;   // z_ghost_delay_min / max (a script's ZombieGhostDelayMin / Max before them)
    float delay_least = 3.f;                    // z_ghost_delay_minspawn
    float runner = 0.5f, runner_flow = 3000.f;  // z_ghost_runner_spawn_multiplier, _dist
    float safety = 200.f;                       // z_spawn_safety_range
    float travel = 1000.f;                      // z_ghost_travel_distance
    float ghost_speed = 450.f;                  // z_ghost_speed
    bool frustration = true;                    // z_frustration
    float lifetime = 20.f, los_delay = 2.f, frustration_wait = 10.f;  // z_frustration_lifetime, _los_delay, _spawn_delay
};

// The way a team mate runs ahead of the others: the dead come back sooner then. `ahead`: flow before the next one.
struct Runner {
    bool free = false;      // on their feet and not held; no Tank is about, no finale runs
    float ahead = 0, away = 0;
};
constexpr float kRunnerAway = 1200.f;

// Seconds until a dead infected player becomes a ghost. `near`: from where they died to the nearest survivor; `line`: the
// distance from which it is the shortest wait.
float ghost_delay(const Numbers& n, bool left_start, float near, float line, int players, int most, const Runner& r);

// Why a ghost can't come to life here (net::PzSelfMsg::blocks has the same bits).
enum Block : uint16_t {
    kDisabled = 1, kStart = 2, kFinale = 4, kTank = 8, kEscaped = 16, kTimeOut = 32, kStampede = 64,
    kSeen = 128, kClose = 256, kRestricted = 512, kInside = 1024,
};
struct Ghost {
    bool disabled = false;       // director_no_specials, or the scripts' cm_MaxSpecials 0
    bool left_start = true;      // a survivor left the start area
    bool begun = true;           // the finale, the survival or scavenge round (true where there is none to wait for)
    bool tank = false;           // [Bin] a Tank battle is on in the finale
    bool escaped = false;
    bool stampede = false;       // the mode lets ghosts come with a mob only, and none is under way
    bool seen = false;           // a survivor can see where they stand
    float flat = 1e9f, up = 1e9f, walk = 1e9f;  // to the nearest survivor: on the plane, in height, along the ground (1e9: no way)
    bool restricted = false;     // the start room before it is left, and areas marked so
    bool inside = false;         // no room for the body
};
uint16_t blocks(const Numbers& n, const Ghost& g);

// The Tank's control: out of all survivors' sight it slips away.
struct Frustration {
    float control = 100.f;       // %; what the meter shows
    float unseen = 0;            // seconds
    float wait = 0;              // z_frustration_spawn_delay is over at 0
    void begin(const Numbers& n) { *this = Frustration(), wait = n.frustration_wait; }
    // True: the control is lost now. `counts`: the start has been left and it is not doing something to a survivor.
    bool update(const Numbers& n, float dt, bool in_sight, bool counts);
    bool lost() const { return control <= 0; }
};
constexpr int kPasses = 2;       // [Bin] it goes to other players that often, then to the director's own

// Who gets the Tank: by tickets, or anybody when nobody has one. `may`: who is on the infected's side and has not had this one.
// `r`: 0 to 1. -1: nobody.
int lottery(const float tickets[4], const bool may[4], float r);

// Which one a dead player comes back as: any class with fewer about than its limit (`about`: alive or somebody's ghost), and
// [Est] not the same as last time while there is another. None: every place is taken.
special::Class next_class(const int about[special::kClassCount], const int limit[special::kClassCount], special::Class last, float r);

// The claws of a player's infected ([Bin] CClaw).
constexpr float kClawRange = 52.f, kClawRangeDown = 70.f, kClawSwing = 0.2f, kClawInterval = 1.f, kClawMiss = 0.5f;
// How far they reach: farther when looking straight down.
float claw_range(float pitch_deg);
// [Bin] 0x10333d90: what a Hunter's pounce does on landing, by how far it went and at what speed (at most `most` over `from`..`to` units).
float pounce_bonus(float distance, float from = 300.f, float to = 1000.f, float most = 24.f);

}  // namespace pz

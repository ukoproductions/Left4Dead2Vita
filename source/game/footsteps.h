// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Footsteps of the survivors and the infected (v0.65.0).
//
// [Bin client.dll] read from the function both share (the players' and the NextBots'):
// - They come from the animations' AE_FOOTSTEP_LEFT / AE_FOOTSTEP_RIGHT events: a survivor's only
//   while on the ground, and one more, forced, when they land.
// - At most one in sv_footstepinterval (0.22 s); a forced one ignores that and starts it again.
// - A common infected slower than 10 units/s (seen from above) makes none; a survivor any speed.
//   A Hunter makes none on a surface.
// - The surface: a ladder's, "wade" in water up to the waist or higher, "water" in shallower
//   water, else what the feet stand on.
// - From 110 units/s the surface's run sound of that foot, else its walk one (the Witch: always
//   run). A forced step counts the fall in its speed.
// - The class's own sound first ("Survivor.concrete.RunLeft"; the Charger's are
//   "Charger.Default.RunLeft/RunRight"), then the surface's plain one. The script's own volume,
//   channel, pitch and level.
// The surfaces: maps/<name>.vsurf version 2 (vsurf_format.h).
//
// Platform-independent and host-tested.
#pragma once

#include <stddef.h>

#include "../shared/vsurf_format.h"
#include "special_class.h"

namespace steps {

constexpr float kInterval = 0.22f;  // [Bin] sv_footstepinterval
constexpr float kRunSpeed = 110.f;  // [Bin] a survivor's and a common's (the Witch's: 0)
constexpr float kMinNextBotSpeed = 10.f;

struct Step {
    bool left = false;
    bool forced = false;    // landing
    bool nextbot = false;   // a common infected or the Witch
    bool ladder = false;
    int water = 0;          // [SDK] CheckWater's level: 0 none, 1 feet, 2 waist, 3 eyes
    float vel[3] = {0, 0, 0};
    float run_speed = kRunSpeed;
};

// The timer of one walker.
struct Timer {
    double next = -1;
    bool due(double now, bool forced) const { return forced || now >= next; }
    void start(double now) { next = now + kInterval; }
};

// "Survivor", "Infected" (commons, Smoker, Spitter), "Boomer", "Jockey", "Tank", "Witch",
// "Charger"; "" for a Hunter on a surface.
const char* class_name(special::Class c, bool survivor);

float speed(const Step& s);  // the vertical part only when forced

// The surface a step is on (null: no step), from the plane under the feet (collision Trace::plane).
const vsurffmt::Surface* surface(const vsurffmt::View& v, const Step& s, int plane);

// The sound names to try, in order; empty ones are skipped. False: no step at all.
bool names(const vsurffmt::View& v, const Step& s, const char* cls, const vsurffmt::Surface* surf, char out[2][128]);

}  // namespace steps

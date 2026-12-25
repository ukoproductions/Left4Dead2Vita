// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.60.0 func_timescale: the game's time scale, blended toward a wanted value ([Bin] server.dll,
// facts only; c1m4's escape slows to 0.035 for the car's jump: [Data] timeScalein
// "desiredTimescale" .035, "acceleration" 0.1, "minBlendRate" 0.033, "blendDeltaMultiplier" 3).
//
// [Bin] the shared time-scale state (server.dll 0x100eb0f0 / 0x100eb310 / 0x100eb400):
//   - at rest: wanted = current = 1, blend rate = min blend rate, acceleration 0.05,
//     min blend rate 0.1, blend delta multiplier 3.0;
//   - Start (CFuncTimescale InputStart, 0x100ead20): the entity's four keys become wanted,
//     acceleration, min blend rate and delta multiplier (only while not already started);
//   - Stop (0x100ead70): wanted 1 with the same rates (only while started);
//   - Reset (0x100eadc0): wanted = current = 1 at once (only while started);
//   - each frame, on real time: while current != wanted (and not on the first frame):
//       target_rate = max(min blend rate, |wanted - current|) * delta multiplier;
//       rate = rate > target_rate ? target_rate : Approach(target_rate, rate, acceleration);
//       current = Approach(wanted, current, rate * real frame time);
//     else rate = min blend rate.
// The engine's time scale (host_timescale) is then `current`: the game's clock runs that fast.
#pragma once

#include <cmath>

namespace timescale {

// [SDK] Approach(target, value, speed): value moved toward target by at most speed.
inline float approach(float target, float value, float speed) {
    const float d = target - value;
    if (d > speed) return value + speed;
    if (d < -speed) return value - speed;
    return target;
}

struct Blend {
    float wanted = 1.f, current = 1.f, rate = 0.1f;
    float acceleration = 0.05f, min_rate = 0.1f, delta_mul = 3.f;
    bool primed = false;  // a frame has been seen (the first frame only takes the time)

    // [Bin] the shared state's two setters: a new wanted value with its rates (Start passes the
    // entity's keys, Stop 1 with the same keys), or at once back to 1 (Reset). Whether the
    // entity is started is the caller's (each func_timescale keeps its own flag).
    void blend_to(float desired, float accel, float min_blend, float delta_multiplier) {
        wanted = desired;
        acceleration = accel;
        min_rate = min_blend;
        delta_mul = delta_multiplier;
    }
    void reset() { wanted = current = 1.f; }
    // One frame of real time `real_dt` (seconds). Returns the game's time scale.
    float update(float real_dt) {
        if (current != wanted && primed) {
            const float target = std::fmax(min_rate, std::fabs(wanted - current)) * delta_mul;
            rate = rate > target ? target : approach(target, rate, acceleration);
            current = approach(wanted, current, rate * real_dt);
        } else {
            rate = min_rate;
        }
        primed = true;
        return current;
    }
};

}  // namespace timescale

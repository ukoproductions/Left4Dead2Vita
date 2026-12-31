// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 how much noise a survivor makes, in the modes in which people play the infected: by it their outlines show through walls
// for the infected (game/survivor_glow.h), and a ghost can be put beside them only while there is some (app/play_infected.h).
// Platform-independent and host-tested.
// [Bin] server.dll 0x10314120 (making it), 0x10302140 (what is left of it), 0x10346d00 (who is held or down is never silent);
// client.dll 0x102550e0 (what the outline makes of it).
#pragma once

#include <math.h>

namespace noise {

constexpr float kMax = 135.f;      // z_noise_level_max; a step (z_noise_level_footstep) and a word (z_noise_level_vocalize) are as much
constexpr float kHold = 0.5f;      // z_noise_level_hold_time
constexpr float kFade = 40.f;      // z_noise_level_fade_rate, a second
constexpr float kWarpLeft = 0.25f; // [Bin] 0x10321b90: seconds that must be left of it for a ghost to come there

class Level {
public:
    float now() const { return level_ <= 0 || age_ <= kHold ? level_ : fmaxf(0.f, level_ - (age_ - kHold) * kFade); }
    void make(float much = kMax) {
        much = fminf(much, kMax);
        if (now() > much) return;
        level_ = much;
        age_ = 0;
    }
    // Each frame. `caught`: held by an infected, or down.
    void update(float dt, bool caught) {
        age_ += dt;
        if (caught && now() < kMax * 0.75f) make();
    }
    void clear() { level_ = age_ = 0; }
    float outline() const { return level_ > 0 ? now() / level_ : 0.f; }  // 0..1
    bool can_warp() const { return level_ / kFade + kHold - age_ > kWarpLeft && level_ > 0; }

private:
    float level_ = 0, age_ = 0;
};

}  // namespace noise

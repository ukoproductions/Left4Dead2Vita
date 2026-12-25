// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 what wears a survivor down: how much each event adds to its intensity, the director's
// measure of the pressure on it (docs/SPEC_director.md section 1). Facts from server.dll [Bin]
// unless marked; nothing here is copied from it.
//
// The survivor (game/player) and the app put down what happened in a Felt; the director
// (game/director) takes it once a step.
#pragma once

#include "special_class.h"

namespace stress {

constexpr float kFactor = 0.25f;     // intensity_factor
constexpr float kHold = 5.f;         // after an event it does not fall for at least this long
constexpr float kNearRange = 150.f;  // intensity_enemy_death_near_range
constexpr float kFarRange = 500.f;   // intensity_enemy_death_far_range
constexpr float kFastCommon = 150.f; // a common that ran faster than this when it died

// What an event of strength 1 to 5 adds; 5 fills it.
constexpr float share(int strength) {
    return strength <= 0 ? 0.f : strength == 1 ? 0.05f : strength == 2 ? 0.2f : strength == 3 ? 0.5f : 1.f;
}

struct Felt {
    float raise = 0;    // to add
    bool full = false;  // straight to 1
    float hold = 0;     // it does not fall for at least this long from now

    void event(int strength) {
        if (strength <= 0) return;
        if (strength >= 5) full = true;
        else raise += share(strength) * kFactor;
        keep(kHold);
    }
    void keep(float seconds) { hold = seconds > hold ? seconds : hold; }
    bool any() const { return raise > 0 || full || hold > 0; }
    Felt take() {
        const Felt f = *this;
        *this = Felt();
        return f;
    }
};

// Hurt by `damage` (after the survivor's own factors) out of `full` health.
inline int hurt(float damage, float full, bool down) {
    if (down) return 3;
    const float part = full > 0 ? damage / full : 1.f;
    return part < 0.2f ? 2 : part < 0.5f ? 3 : 4;
}

// Going down; `times_before`: how often it was down since it was last healed.
inline int went_down(int times_before) { return times_before > 0 ? 4 : 5; }

constexpr int kCaughtLedge = 3;

// An infected dies `distance` from the survivor; `speed`: how fast it was moving.
inline int death(special::Class cls, float distance, float speed) {
    const bool boss = cls == special::Class::Tank || cls == special::Class::Witch;
    if (distance < kNearRange) return boss ? 4 : cls != special::Class::None || speed > kFastCommon ? 2 : 1;
    if (distance < kFarRange) return boss ? 3 : 1;
    return 0;
}

// How long being down keeps it up, a second of bleeding at a time; and seeing an infected that is
// not calm within kThreatRange, looked for every kLookEvery.
constexpr float kBleedHold = 1.f;
constexpr float kThreatHold = 0.5f, kLookEvery = 0.5f;
constexpr float kThreatRange = 750.f;   // survivor_intensity_decay_threat_range
constexpr float kRecentEnemy = 5.f;     // survivor_intensity_recent_enemy_duration

// One survivor's intensity.
struct Level {
    float value = 0;
    float hold = 0;

    void feel(const Felt& f) {
        value = f.full ? 1.f : value + f.raise;
        if (value > 1.f) value = 1.f;
        if (f.hold > hold) hold = f.hold;
    }
    // `decay_time`: seconds from 1 to 0 (intensity_decay_time).
    void pass(float dt, float decay_time) {
        if (hold > 0) {
            hold -= dt;
            if (hold > 0) return;
            dt = -hold;
            hold = 0;
        }
        value -= decay_time > 0 ? dt / decay_time : value;
        if (value < 0) value = 0;
    }
};

}  // namespace stress

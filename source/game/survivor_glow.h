// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 the outlines by which the survivors find each other through walls: how strongly somebody glows for the one who
// looks, and in which colour (docs/SPEC_use.md, "The survivors' outlines"). Platform-independent and host-tested.
// [Bin] client.dll 0x10257da0 (how strongly) and 0x10257960 (which colour); the numbers are the settings' defaults.
#pragma once

#include <math.h>

#include "held.h"

namespace sglow {

constexpr float kHiddenDelay = 0.f;          // cl_glow_los_delay
constexpr float kFadeIn = 0.5f;              // cl_glow_los_fade_in_time
constexpr float kFadeOut = 0.5f;             // cl_glow_los_fade_out_time
constexpr float kBrightness = 1.f;           // cl_glow_brightness
constexpr float kRangeExp = 1.f;             // cl_glow_range_exp
constexpr float kNear = 500.f, kFar = 1500.f;  // from there on the distance alone makes them glow, and in full from there
constexpr float kAhead = 0.45f;              // the cosine within which somebody is in front of the one who looks
constexpr unsigned kSightMask = 0x6081u;     // [Bin] solid, opaque, movable and "opaque though not drawn"; people do not count

constexpr float kSurvivor[3] = {0.3f, 0.4f, 1.f};          // cl_glow_survivor
constexpr float kHurt[3] = {1.f, 0.4f, 0.f};               // cl_glow_survivor_hurt
constexpr float kBile[3] = {1.f, 0.4f, 0.f};               // cl_glow_survivor_vomit
constexpr float kInfectedBile[3] = {0.79f, 0.07f, 0.72f};  // cl_glow_infected_vomit
constexpr float kAbility[3] = {1.f, 0.f, 0.f};             // cl_glow_ability

// v1.1.0 as the infected see them. [Bin] client.dll 0x102524d0 (cl_glow_survivor_health_crit, _low, _med, _high), 0x1026ece0.
constexpr float kInfected[3] = {0.3f, 0.4f, 1.f};          // cl_glow_infected: each other
constexpr float kHealth[4][3] = {{0.63f, 0.098f, 0.098f}, {0.7f, 0.25f, 0.f}, {0.59f, 0.48f, 0.032f}, {0.039f, 0.69f, 0.196f}};
constexpr float kLimp = 40.f;                              // survivor_limp_health
constexpr float kBleed = 0.3f, kBleedSpeed = 10.f;         // cl_glow_survivor_health_bleed_pulse_amount, _speed
// Which of kHealth: `health` with what pills and shots lend (cl_glow_survivor_health_include_buffer 1).
inline int health_level(bool down, bool last_life, float health, float max_health) {
    const float part = max_health > 0 ? fmaxf(0.f, fminf(1.f, health / max_health)) : 0.f;
    if (down || (last_life && health <= 1.f)) return 0;
    return part < 0.25f ? 1 : part < kLimp * 0.01f ? 2 : 3;
}

struct Looker {
    float view[3] = {0, 0, 0}, fwd[3] = {1, 0, 0};  // where the picture is taken from, and which way
    float eye[3] = {0, 0, 0};                       // the eye of the survivor who looks
    float zoom = 1.f;   // [SDK] GetFOVDistanceAdjustFactor: a zoomed view counts everything as nearer
    bool down = false;  // incapacitated: sees everybody
};

struct Mate {
    float eye[3] = {0, 0, 0};  // of one who waits: the place's
    bool down = false;         // incapacitated
    bool hanging = false;      // from a ledge
    bool held = false;         // counts_as_held(), below
    // [Bin] 0x10257edb, 0x102541b0: of the dead only those glow who wait in a rescue closet, there; never a body.
    bool waits = false;
    bool biled = false;
};

// [Bin] who counts as held: by a tongue, a Hunter, a Charger that pounds, a Jockey. Being carried does not.
inline bool counts_as_held(held::Pin p) {
    return p == held::Pin::Tongue || p == held::Pin::Choke || p == held::Pin::Pounce || p == held::Pin::Pound || p == held::Pin::Ride;
}

// [Bin] the specials that glow while they have hold of somebody (else than the one who looks): Hunter, Charger, Jockey.
inline bool shows_itself(held::Pin p) {
    return p == held::Pin::Pounce || p == held::Pin::Carry || p == held::Pin::Slam || p == held::Pin::Pound || p == held::Pin::Ride;
}

// How strongly the distance alone makes somebody glow.
inline float by_distance(float d) {
    if (d <= kNear) return 0.f;
    if (d >= kFar) return fminf(1.f, 1.5f * kBrightness);
    const float x = 1.f - (kFar - d) * 0.001f;
    return fminf(kRangeExp == 1.f ? x : powf(x, kRangeExp), 1.5f * kBrightness);
}

// One survivor, as one player sees them.
class Glow {
public:
    // Each frame. `seen`: a line from eye to eye is free (kSightMask).
    void update(const Looker& by, const Mate& m, bool seen, float dt) {
        const float before = strength_;
        const auto length = [](const float* d) { return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); };
        const float d[3] = {m.eye[0] - by.view[0], m.eye[1] - by.view[1], m.eye[2] - by.view[2]};
        const float e[3] = {m.eye[0] - by.eye[0], m.eye[1] - by.eye[1], m.eye[2] - by.eye[2]};
        const float along = d[0] * by.fwd[0] + d[1] * by.fwd[1] + d[2] * by.fwd[2];
        if (hidden_for_ >= 0) hidden_for_ += dt;
        if (seen_for_ >= 0) seen_for_ += dt;
        strength_ = 0;
        if (along < kAhead * length(d)) {
            if (hidden_for_ < 0) hidden_for_ = 0;
            return;
        }
        if (m.waits || by.down) {
            strength_ = 1.f;
            return;
        }
        if (seen) {
            // It goes from where it was, so its time starts as much earlier.
            if (seen_for_ < 0) seen_for_ = kFadeOut * fmaxf(0.f, fminf(1.f, 1.f - before));
            hidden_for_ = -1.f;
            if (seen_for_ < kFadeOut) strength_ = 1.f - fmaxf(0.f, fminf(1.f, seen_for_ / kFadeOut));
        } else {
            if (hidden_for_ < 0) hidden_for_ = 0;
            strength_ = hidden_for_ < kHiddenDelay ? 0.f : fminf(1.f, (hidden_for_ - kHiddenDelay) / kFadeIn);
            seen_for_ = -1.f;
        }
        if (m.down || m.held) strength_ = 1.f;
        strength_ = fmaxf(strength_, by_distance(length(e) * by.zoom));
    }
    // v1.1.0 [Bin] 0x10258047: for one of the infected a survivor shows as loud as they are (noise::Level::outline), however near.
    void by_noise(const Looker& by, const Mate& m, float loud) {
        const float d[3] = {m.eye[0] - by.view[0], m.eye[1] - by.view[1], m.eye[2] - by.view[2]};
        const float along = d[0] * by.fwd[0] + d[1] * by.fwd[1] + d[2] * by.fwd[2];
        strength_ = along < kAhead * sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) ? 0.f : fmaxf(0.f, fminf(1.f, loud));
        hidden_for_ = seen_for_ = -1.f;
    }
    // ... in the colour of their health; it beats while borrowed health runs out. `now`: the time, in seconds.
    void health_color(const Mate& m, int level, bool bleeds, float now, float rgb[3]) const {
        const float* c = m.biled ? kInfectedBile : kHealth[level < 0 ? 0 : level > 3 ? 3 : level];
        const float s = (m.biled ? 1.f : strength_) * (bleeds && !m.biled ? sinf(now * kBleedSpeed) * kBleed + 1.f : 1.f);
        for (int k = 0; k < 3; ++k) rgb[k] = c[k] * s * kBrightness;
    }
    // Nobody to be seen (gone, or put somewhere else in this moment).
    void clear() { strength_ = 0, hidden_for_ = seen_for_ = -1.f; }

    // The colour to add round them, 0 0 0 for none.
    void color(const Mate& m, float rgb[3]) const {
        const bool hurt = m.down || m.hanging || m.held || m.waits;
        const float* c = m.biled ? kBile : hurt ? kHurt : kSurvivor;
        const float s = m.biled || (hurt && !m.waits) ? 1.f : strength_;
        for (int k = 0; k < 3; ++k) rgb[k] = c[k] * s * kBrightness;
    }
    float strength() const { return strength_; }

private:
    float strength_ = 0;
    float hidden_for_ = -1.f;  // since they went out of sight (or out of the view), -1: they are in sight
    float seen_for_ = -1.f;    // since they came into sight, -1: they are not
};

}  // namespace sglow

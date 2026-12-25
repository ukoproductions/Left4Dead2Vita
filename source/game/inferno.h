// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// What spreads over the ground: a fire (a molotov's burst, a gas can going up) and the Spitter's acid.
// The game's own rules for both ([Bin] server.dll CInferno, and CInsectSwarm on top of it; our own code
// from what they do). v0.66.2: until then a fire's rules were partly our own and the acid was one circle.
//
//   Pieces ("flames") are made one after another; each tries for its first 5 s to make children.
//   Where a child goes: on along the way its parent came, turned by up to the kind's angle, 50 to 75
//   units off, pushed along by what was thrown (less with each generation and with the parent's age),
//   laid against the parent's floor; it needs floor under it, a clear way 30 above it, and 60 units to
//   every other piece's middle, which is 40 above that piece. At most 16 traces a go.
//   They all go out together, at the end of the kind's life.
//   Whoever comes within 60 of a piece's middle, with nothing solid between, is hurt five times a second.
//
// Platform-independent and host-tested.
#pragma once

#include <stdint.h>

namespace fire {

constexpr int kMaxFlames = 32;      // inferno_max_flames
constexpr int kMaxDepth = 4;        // inferno_child_spawn_max_depth: generations
constexpr float kThink = 0.1f;      // s between two looks of its own
constexpr float kSpawnDuration = 5.f, kInitialInterval = 0.05f, kMaxInterval = 1.f;  // s
constexpr float kNearest = 50.f, kFarthest = 75.f;  // a child from its parent
constexpr float kMaxRange = 500.f;  // inferno_max_range
constexpr float kSurfaceOffset = 20.f;  // inferno_surface_offset: off a wall
constexpr float kVelocityFactor = 0.003f, kVelocityDecay = 0.2f, kForwardLoss = 0.9f;
constexpr int kTraces = 16;         // inferno_max_trace_per_tick
constexpr float kFlameWidth = 30.f, kFlameHeight = 80.f, kFlameMiddle = 40.f, kReach = 60.f;
constexpr float kTick = 0.2f;       // s between two bites
constexpr float kDamage = 40.f, kGrow = 2.f;  // a fire's: inferno_damage a second, growing from none

struct Kind {
    int most;     // pieces in all
    float angle;  // inferno_spawn_angle, inferno_acid_spawn_angle: degrees
    float life;   // s, for the whole of it
    float every;  // s between two goes at spreading (0: at every look)
    float wade;   // water over a spot may be this deep: the piece lies on it
    bool acid;    // whoever's feet are more than 20 above a piece is not touched
};
constexpr Kind kFire{kMaxFlames, 45.f, 15.f, 0.f, 30.f, false};
constexpr Kind kAcid{10, 120.f, 7.f, 0.2f, 60.f, true};
constexpr int kFewPieces = 2;  // acid on something that moves, in a saferoom left behind, or under a dead Spitter

struct Flame {
    float pos[3] = {0, 0, 0};
    float normal[3] = {0, 0, 1};
    int parent = -1, depth = 0;
    int due = 0;            // children it may still make
    float next = 0;         // the age (of the whole) at which it gets the next
    float spawns_until = 0;
    float born = 0;
};

// The world as it looks at it. `line`: how far along a..b one gets (1: all the way) and the normal of
// what stops it. `water`: 0 dry at `at`, 1 water no deeper than `deep` (its surface in *top), 2 deeper.
// `saferoom`: acid makes no more there than its first piece's children (null: nowhere).
struct Ground {
    void* ctx = nullptr;
    float (*line)(void* ctx, const float a[3], const float b[3], float normal[3]) = nullptr;
    int (*water)(void* ctx, const float at[3], float deep, float* top) = nullptr;
    bool (*saferoom)(void* ctx, const float at[3]) = nullptr;
};

class Inferno {
public:
    // At `pos` on a surface looking along `normal`; `push`: the velocity it came with (null: none).
    // `most`: fewer pieces than the kind's own (0: those). False: it cannot be there (deep water).
    bool start(const Kind& kind, const float pos[3], const float normal[3], const float push[3], uint32_t seed, const Ground& g, int most = 0);
    void update(float dt, const Ground& g);
    void put_out();  // all of it, at the next update
    bool active() const { return n_ > 0; }
    int count() const { return n_; }  // its pieces: 0..count()-1, in the order they were made
    const Flame& flame(int i) const { return flames_[i]; }
    const Kind& kind() const { return kind_; }
    float age() const { return age_; }
    const float* origin() const { return origin_; }
    // It bites in this step (five times a second), and what a fire's bite does: DMG_BURN.
    bool bites() const { return bite_; }
    float burn() const { return bite_ ? kDamage * kTick * (age_ < kGrow ? age_ / kGrow : 1.f) : 0.f; }
    // The box it looks in: 30 to each side of its pieces, from the lowest to 80 above the highest.
    bool box(float mins[3], float maxs[3]) const;
    // The middles of its pieces; returns how many.
    int centres(float (*out)[3]) const;
    // Whether it reaches the box [mins, maxs]. `clear` ([Bin] asked for players only): nothing solid
    // between a piece's middle and the nearest point of the box.
    using LineFn = bool (*)(void* ctx, const float from[3], const float to[3]);
    bool touches(const float mins[3], const float maxs[3], LineFn clear = nullptr, void* ctx = nullptr) const;

    // For a joined player's Vita, which only shows it: pieces as the host has them, `age` seconds old. update()
    // then only lets it grow older and end; it doesn't spread or bite.
    void show(const Kind& kind, const float (*at)[3], int n, float age);

private:
    float rand01();
    float between(float a, float b) { return a + (b - a) * rand01(); }
    void think(const Ground& g);
    void spread(const Ground& g);
    bool add(const float pos[3], const float normal[3], int parent, int depth, const Ground& g);
    Flame flames_[kMaxFlames];
    Kind kind_ = kFire;
    int n_ = 0, most_ = 0, turn_ = 0;
    bool bite_ = false, out_ = false, shown_ = false;
    float age_ = 0, think_in_ = 0, next_spread_ = 0, next_bite_ = 0;
    float origin_[3] = {0, 0, 0}, push_[3] = {0, 0, 0};
    uint32_t rng_ = 1;
};

}  // namespace fire

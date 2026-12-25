// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.65.0 hanging from ledges: when a survivor in the air catches hold of an edge, and where it
// then hangs, stands and drops ([Bin] server.dll, docs/SPEC_ledges.md; the rules are the game's,
// the code is ours). player::update asks for it; the hanging itself is in game/player.
// Platform-independent and host-tested.
#pragma once

#include "collision.h"
#include "movement.h"

namespace navm {
class NavMesh;
}

namespace ledge {

// [Bin] fall_speed_safe, fall_speed_fatal.
constexpr float kSafeSpeed = 560.f, kFatalSpeed = 720.f;
// [Bin] a fall that would cost this much makes a survivor reach for an edge; one that would cost
// at least 1, for a ladder.
constexpr float kLedgeDamage = 95.f, kLadderDamage = 1.f;

// What landing at `down` units/s costs a survivor: ((down - 560) / 160) squared, times 100.
float fall_damage(float down);

// What the rules ask of the map beyond its solids.
struct Env {
    const navm::NavMesh* nav = nullptr;  // null: not asked for a nav area by the edge
    // May brush model or prop `model` be held on to? ([Bin] not a door nor a prop_dynamic.) null: all.
    bool (*holds)(void* ctx, int model) = nullptr;
    // Where it stands and how it is turned: one that moves lets go. null: nothing moves.
    bool (*placed)(void* ctx, int model, float at[6]) = nullptr;
    void* ctx = nullptr;
    int standing = 4;     // the living survivors on their feet, this one counted
    bool enabled = true;  // [Data] the map's EnableLedgeHang / DisableLedgeHang
    bool able = true;     // [Bin] able to act, or held by a tongue
    float raise = 0;      // [Bin] by survivor: Rochelle hangs 8 higher, Ellis 3
};

struct Hold {
    float hang[3] = {};    // where its feet are while it hangs
    float stand[3] = {};   // on top, where it ends up
    float drop[3] = {};    // where it is put when it lets go
    float normal[3] = {};  // of the wall it hangs on, away from it
    int model = -1;        // the brush model or prop it holds on to, -1 the world
    float at[6] = {};      // ... where that stood
    int area = -1;         // the nav area it goes by
};

// The damage this fall would end in: the flight carried on in tenths of a second ([Bin] up to 30,
// from half the present speed). 0 on the ground, on a ladder, or when it starts in a solid.
float falling_to(const move::State& s, const move::Params& p, const coll::World& w);

// Is there an edge to hang from towards -`dir` (level, `dir` pointing away from the wall)?
bool find(const move::State& s, const move::Params& p, const float dir[2], const coll::World& w, const Env& e, Hold* out);

enum class Caught : uint8_t { Nothing, Ladder, Edge };
// The look a survivor in the air takes at every step of its movement. `yaw` is its view's,
// `ladder_ago` how long ago it was on a ladder. Ladder: *ladder is its index in `ladders`, `at`
// where it catches it and `face` the side of it. Edge: *out is where it hangs.
Caught look(const move::State& s, const move::Params& p, float yaw, float ladder_ago, bool jump_held, const move::Ladder* ladders, int ladder_count,
            const coll::World& w, const Env& e, Hold* out, int* ladder, float at[3], float face[3]);

}  // namespace ledge

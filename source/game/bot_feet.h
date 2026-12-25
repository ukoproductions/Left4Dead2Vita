// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.3: what carries a survivor bot to where it is told to go. Between two thoughts (ten a second) the
// keys stay as the last one pressed them; a thought works out the way, renews it or gives it up by the
// game's rules, and lets the walker (bot_path.h) take the next step along it. [Bin] ChasePath as the bots
// use it (0x103ba280) for somebody, 0x103ba930 for a place. Platform-independent; host-tested (bot_path_test).
#pragma once

#include "bot_path.h"
#include "movement.h"

namespace bpath {

// Where to go.
struct Errand {
    bool go = false;
    bool paused = false;   // it stands for now, and goes on along the same way later
    float to[3] = {0, 0, 0};
    int area = -1;         // the nav area of `to` (for somebody the one they were last in), -1: looked for
    int whom = 0;          // somebody, by a number of the caller's own; 0: a place
    float again_lo = 0, again_hi = 0;  // a place: worked out anew after a time between these; 0: only when the way has ended
    float ahead = 0;       // v0.67.0 Walker::look_ahead
};

struct Keys {
    float forward = 0, right = 0;
    bool jump = false;
    bool climbing = false;  // on a ladder, or getting onto one: it looks this way
    float yaw = 0, pitch = 0;
};

class Feet {
public:
    Walker walker;
    Want want;           // what the last thought came to: a spot to look at, stuck, a way given up

    // A thought, `dt` after the last one. `area`: the nav area it stands in, or stood in last. `yaw`: where
    // it looks. A leap over a gap sets `mv`'s speed ([SDK] JumpAcrossGap).
    void think(const World& w, const Shape& s, const Cost& cost, const Errand& e, int area, bool edge_of_fire, float yaw, float dt, uint32_t* rng,
               move::State* mv);
    // Every frame.
    Keys press(const navm::NavMesh* nav, const move::State& mv, float yaw, float dt);
    void stop();                     // something else has its body: no way, no keys
    void put(const float feet[3]);   // it stands somewhere else now
    bool going() const { return going_; }
    bool climbing() const { return link_ >= 0; }
    int planned() const { return planned_; }  // ways worked out so far
    bool no_way() const { return no_way_; }   // the last of them did not lead all the way

private:
    void renew(const World& w, const Shape& s, const Cost& cost, const Errand& e, int area, float dt, uint32_t* rng, const move::State& mv);
    bool plan_to(const World& w, const Shape& s, const Cost& cost, const Errand& e, int area, const move::State& mv);

    bool going_ = false;
    Keys keys_;
    int link_ = -1;                  // the ladder it is on or gets onto (NavMesh::ladder_links()): climbed to its end,
    bool up_ = false;                // whatever it is told meanwhile ([SDK] PlayerLocomotion::TraverseLadder)
    float climb_for_ = 0;
    bool fresh_ = true;              // the next errand is a new one, wherever it leads
    int whom_ = 0;                   // whom, or where to, the way leads
    float to_[3] = {0, 0, 0};
    float again_in_ = 0, fail_in_ = 0, renew_in_ = 0;
    int planned_ = 0;
    bool no_way_ = false;
};

}  // namespace bpath

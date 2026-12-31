// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.5 what a player sees whose survivor is dead: their own body for the first seconds, then the game of a
// teammate, from behind or through their eyes (docs/SPEC_spectator.md). Platform-independent and host-tested.
#pragma once

#include <stdint.h>

#include "collision.h"

namespace spectate {

constexpr float kDeathTime = 6.f;  // [Bin] server.dll 0x10243600: that long the camera stays with the body

enum class View : uint8_t {
    None,   // alive
    Body,   // [Bin] the death camera, round one's own body
    Chase,  // behind a teammate ([Bin] what cl_ideal_spec_mode 5 stands for, the first view after a start)
    Eyes,   // through their eyes (4)
};

// Somebody who could be watched. Handed over in the order of the players.
struct Target {
    int id = -1;
    bool dead = false;
    float dead_for = 0;  // seconds, while dead
};

struct Input {
    bool next = false, previous = false, mode = false;  // [Bin] client.dll 0x100c4230: fire, shove, jump
    float left = 0, down = 0;                           // degrees the stick turns the view by, in this frame
};

// The one the camera is about.
struct Subject {
    float feet[3] = {0, 0, 0};
    float hull = 71.f;                    // how high its hull is
    float eye = 62.f;                     // its eye over the feet; one's own body: kDeadEye
    float yaw = 0, pitch = 0, roll = 0;   // where it looks
    bool tall = false;                    // [Bin] Coach and Francis
};
constexpr float kDeadEye = 14.f;  // [Bin] client.dll's view heights: a dead player's

class Spectator {
public:
    // Each frame, with whether one's own survivor is dead and where the player looks (yaw, pitch), which the view starts from.
    // v1.1.0 `at_once`: who plays the infected has no body to look at first.
    void update(bool dead, const float look[2], const Input& in, const Target* t, int n, float dt, bool at_once = false);
    View view() const { return view_; }
    int target() const { return view_ == View::Chase || view_ == View::Eyes ? target_ : -1; }  // -1: nobody
    float dead_for() const { return dead_for_; }
    // The camera for the one it is about: `pos`, `ang` (yaw, pitch, roll). `from` is where the last picture was taken from.
    void camera(const Subject& s, const coll::World& w, const float from[3], float dt, float pos[3], float ang[3]);

private:
    View view_ = View::None, ideal_ = View::Chase;
    int target_ = -1;
    float dead_for_ = 0, dist_ = 0;
    float still_ = 0;  // since the player last turned the view
    float yaw_ = 0, pitch_ = 0;
};

}  // namespace spectate

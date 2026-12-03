// First-person walking movement against coll::World, in the style of Source's player
// movement (simplified): ground friction and acceleration, air control, gravity, jumping,
// sliding along up to four clip planes per move, and stair stepping. Platform-independent.
//
// Values are typical Source defaults; L4D2's exact cvars are not known to us, so treat them
// as tuning starting points, not reproductions.
#pragma once

#include <stdint.h>

#include "collision.h"

namespace move {

struct Params {
    float gravity = 800.f;          // units/s^2
    float max_speed = 220.f;        // run speed, units/s
    float accelerate = 6.f;         // ground acceleration factor
    float air_accelerate = 10.f;
    float air_wish_cap = 30.f;      // max air wish speed (Source: 30)
    float friction = 4.f;
    float stop_speed = 100.f;
    float jump_speed = 300.f;       // initial upward velocity (~56 units high)
    float step_height = 18.f;
    float walkable_normal_z = 0.7f; // steeper than ~45.6 degrees is not ground
    float hull_mins[3] = {-16.f, -16.f, 0.f};
    float hull_maxs[3] = {16.f, 16.f, 71.f};
    float eye_height = 64.f;
    uint32_t mask = vmapfmt::MASK_PLAYERSOLID;
};

struct State {
    float pos[3] = {0, 0, 0};  // feet (bottom centre of the hull)
    float vel[3] = {0, 0, 0};
    bool on_ground = false;
    float ground_normal[3] = {0, 0, 1};
    int ground_model = -1;     // brush model stood on (task 24), -1 = static world or none
    bool stuck = false;        // could not leave a solid this frame
};

struct Input {
    float forward = 0;   // -1..1 (stick up = +1)
    float right = 0;     // -1..1
    float yaw_deg = 0;   // view yaw (Source convention: 0 = +X, 90 = +Y)
    bool jump = false;   // pressed this frame
};

// Places the player at `feet`, nudging up (max step_height) out of any overlap.
void spawn(State& s, const float feet[3], const coll::World& w, const Params& p);

// Advances one step of `dt` seconds.
void update(State& s, const Input& in, float dt, const coll::World& w, const Params& p);

}  // namespace move

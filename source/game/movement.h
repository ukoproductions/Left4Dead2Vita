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

struct Ladder;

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
    // Crouching. [SDK] gamemovement / shareddefs: the ducked hull is 36 tall with the eyes at
    // 28; ducking takes 0.4 s on the ground (the view lowers, then the hull shrinks), standing
    // up 0.2 s, and in the air both are instant, the feet moving so the head stays put.
    // [Pending] L4D2's own survivor duck hull and view.
    float duck_hull_height = 36.f;
    float duck_eye_height = 28.f;
    float time_to_duck = 0.4f;
    float time_to_unduck = 0.2f;
    // Ladders. v0.62.8 [Bin] a survivor climbs at 100 units/s (server.dll 0x102d25d0; 200 is a
    // ghost's); a jump pushes off along the ladder's normal at 270 (0x1060dbd4).
    float climb_speed = 100.f;
    float ladder_jump_speed = 270.f;
    // v0.62.8 set by update(): the ladders near enough to touch this step (solid).
    const Ladder* near[8] = {};
    int near_count = 0;
};

// A ladder volume ([Data] func_simpleladder: a brush model whose outward "normal.x/y/z" the
// entity gives).
struct Ladder {
    uint32_t model = 0;
    float normal[3] = {1, 0, 0};
    // v0.62.8 [Data] the survivors' own, and with a brush to climb (some are only clip pieces).
    // [Bin] CFuncSimpleLadder::Spawn gives it a solid brush model, and its contents (GRATE |
    // LADDER) stop a player: every ladder is solid to survivors, its top edge can be stood on.
    bool climb = true;
};

struct State {
    float pos[3] = {0, 0, 0};  // feet (bottom centre of the hull)
    float vel[3] = {0, 0, 0};
    bool on_ground = false;
    float ground_normal[3] = {0, 0, 1};
    int ground_model = -1;     // brush model stood on (task 24), -1 = static world or none
    bool stuck = false;        // could not leave a solid this frame
    bool ducked = false;       // the ducked hull is in use
    float duck_amount = 0;     // 0 standing .. 1 ducked (the view's position)
    int ladder = -1;           // index of the ladder being climbed, -1 = none
    float ladder_normal[3] = {1, 0, 0};  // v0.62.8 the side of it being climbed
};

// The hull height and eye height for the current crouch state.
float hull_height(const State& s, const Params& p);
float eye_height(const State& s, const Params& p);

struct Input {
    float forward = 0;   // -1..1 (stick up = +1)
    float right = 0;     // -1..1
    float yaw_deg = 0;   // view yaw (Source convention: 0 = +X, 90 = +Y)
    float pitch_deg = 0; // view pitch (down = +), for climbing ladders
    bool jump = false;   // pressed this frame
    bool duck = false;   // held
    const Ladder* ladders = nullptr;  // the map's ladders (may be null)
    int ladder_count = 0;
};

// Places the player at `feet`, nudging up (max step_height) out of any overlap.
void spawn(State& s, const float feet[3], const coll::World& w, const Params& p);

// Advances one step of `dt` seconds.
void update(State& s, const Input& in, float dt, const coll::World& w, const Params& p);

}  // namespace move

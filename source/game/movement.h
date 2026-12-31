// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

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
    float eye_height = 62.f;  // v1.0.6 [Bin] CTerrorGameRules' view vectors (server.dll 0x107acee0, client.dll 0x106e8550); 64 before
    uint32_t mask = vmapfmt::MASK_PLAYERSOLID;
    bool infected = false;  // v1.1.0 a player of the infected: their own ladders and sides of ladders too
    // Crouching. [Bin] the same vectors: the ducked hull is 55 tall with the eyes at 44 (before v1.0.6 the SDK's 36 and
    // 28). [SDK] gamemovement: ducking takes 0.4 s on the ground (the view lowers, then the hull shrinks), standing
    // up 0.2 s, and in the air both are instant, the feet moving so the head stays put.
    float duck_hull_height = 55.f;
    float duck_eye_height = 44.f;
    float time_to_duck = 0.4f;
    float time_to_unduck = 0.2f;
    // Ladders. v0.62.8 [Bin] a survivor climbs at 100 units/s (server.dll 0x102d25d0; 200 is a
    // ghost's); a jump pushes off along the ladder's normal at 270 (0x1060dbd4).
    float climb_speed = 100.f;
    float ladder_jump_speed = 270.f;
    // v0.65.0 [Bin] server.dll 0x102d5a20: a player who runs into something thin breaks it and goes
    // on through at the same speed. Asked for each brush or prop model met, with the speed and how
    // much of it goes into the face; true when it is gone.
    bool (*gives_way)(void* who, int model, float speed, float into) = nullptr;
    void* gives_way_to = nullptr;
    // v0.66.3 [Bin] 0x10300110: is that model something to use (a door, a button)? Nobody crouches by itself
    // before one.
    bool (*usable)(void* who, int model) = nullptr;
    // v0.62.8 set by update(): the ladders near enough to touch this step (solid).
    const Ladder* near[8] = {};
    int near_count = 0;
};

// A ladder volume ([Data] func_simpleladder: a brush model whose outward "normal.x/y/z" the
// entity gives).
struct Ladder {
    uint32_t model = 0;
    // v0.66.0 >= 0: a brush of the world or of another entity made to be climbed (CONTENTS_LADDER). It is
    // solid by itself, and [Bin] (server.dll 0x102d2f00) any survivor climbs it, on every side but those
    // textured for the infected.
    int brush = -1;
    float normal[3] = {1, 0, 0};
    // v0.62.8 [Data] the survivors' own, and with a brush to climb (some are only clip pieces).
    // [Bin] CFuncSimpleLadder::Spawn gives it a solid brush model, and its contents (GRATE |
    // LADDER) stop a player: every ladder is solid to survivors, its top edge can be stood on.
    bool climb = true;
    bool theirs = true;  // v1.1.0 the infected climb it ([Data] every func_simpleladder there is)
};

struct State {
    float pos[3] = {0, 0, 0};  // feet (bottom centre of the hull)
    float vel[3] = {0, 0, 0};
    bool on_ground = false;
    float ground_normal[3] = {0, 0, 1};
    int ground_model = -1;     // brush model stood on (task 24), -1 = static world or none
    bool stuck = false;        // it stands in something and no place beside is free
    bool ducked = false;       // the ducked hull is in use
    float duck_amount = 0;     // 0 standing .. 1 ducked (the view's position)
    int ladder = -1;           // index of the ladder being climbed, -1 = none
    float ladder_normal[3] = {1, 0, 0};  // v0.62.8 the side of it being climbed
    // v0.65.0 the brush or prop model the last step ran into (-1 none), the face it met and how fast
    // it was going ([SDK] MoveHelper's AddToTouched: what an entity's touch and a bot's OnContact
    // are told).
    int touched = -1;
    float touched_face[3] = {0, 0, 0}, touched_speed = 0;
    // v0.66.0 [SDK] the base velocity: what a trigger_push gives whoever is in it. The movement adds it to
    // the own one for each step; when nothing pushes any more it stays as momentum.
    float base[3] = {0, 0, 0};
    bool based = false;  // given since the last step
    // v0.66.3 [Bin] m_autoCrouchTimer: how much longer it crouches by itself (Input::auto_duck).
    float auto_duck_for = 0;
    bool odd = false;    // every other step: what the search for a low way alternates by
    // v0.66.3 [Bin] m_StuckLast and the time of the next look: see check_stuck() in movement.cpp.
    float check_in = 0;
    int nudge = 0;
    bool in_solid = false;  // the last step's own trace began in something
};

// v0.66.0 [SDK] CTriggerPush::Touch ([Bin] server.dll 0x101fdb10): every tick, `v` units a second.
void push(State& s, const float v[3]);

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
    // v0.66.3 [Bin] m_isAutoCrouchEnabled (0x102c8900): it crouches by itself where only a crouched hull gets
    // on. A survivor bot always, a player inside a trigger_auto_crouch.
    bool auto_duck = false;
    const Ladder* ladders = nullptr;  // the map's ladders (may be null)
    int ladder_count = 0;
};

// v0.65.0 the side of ladder L a hull (p's, `hmax` its top corner) meets within `reach` along `dir`:
// where it stops there, which way that side looks, and how far along that is (0..1). False when it
// meets none that may be climbed.
void ladder_bounds(const coll::World& w, const Ladder& L, float mn[3], float mx[3]);  // v0.66.0 where it is now
bool ladder_within(const float from[3], const Ladder& L, const float dir[3], float reach, const coll::World& w, const Params& p, const float hmax[3],
                   float at[3], float face[3], float* fraction);

// Places the player at `feet`, nudging up (max step_height) out of any overlap.
void spawn(State& s, const float feet[3], const coll::World& w, const Params& p);

// v1.1.0 [Bin] 0x102d8310: whoever has a mounted gun is taken to its spot at once, as one step of walking would (0x102d7f30).
void go_to(State& s, const float feet[3], const coll::World& w, const Params& p);

// Advances one step of `dt` seconds.
void update(State& s, const Input& in, float dt, const coll::World& w, const Params& p);

}  // namespace move

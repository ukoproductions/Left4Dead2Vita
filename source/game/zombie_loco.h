// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.6: the legs of the commons and the Witch: how they run, turn, slide along what they meet, duck under
// it, fall, climb ledges, jump gaps and use ladders. [Bin] server.dll's ZombieBotLocomotion (its table at
// 0x106d8bf4) and the part of ZombieBotBody that lets a clip move the body; [SDK] ILocomotion.
// docs/SPEC_infected_behaviour.md section 2 has the rules with their addresses.
//
// They take a step ten times a second, as the game's do. A step at one moment works out where the body is at
// the next; the caller draws it on its way in between, as the game's clients do.
// Platform-independent; host-tested (zombie_loco_test).
#pragma once

#include <stdint.h>

#include "bot_path.h"
#include "collision.h"
#include "navmesh.h"

namespace zloco {

constexpr float kStep = 0.1f;  // [Bin] nb_update_frequency

// [SDK] IBody::PostureType, in its order.
enum class Posture : uint8_t { Stand, Crouch, Sit, Crawl, Lie };

// [Bin] their measures and settings (nb_*: the server's defaults).
constexpr float kWidth = 26.f, kStand = 68.f, kCrouch = 32.f, kLie = 16.f;
constexpr float kStepUp = 18.f, kClimb = 180.f, kDrop = 200.f, kWalk = 75.f, kSlope = 0.6f;
constexpr float kGravity = 1000.f, kAccel = 500.f, kYawRate = 250.f, kSideFriction = 3.f;
constexpr float kLeanMax = 30.f, kLeanRate = 3.f;

// A survivor's body: solid to them ([Bin] 0x103f8af0; other infected are not).
struct Body {
    float mins[3] = {0, 0, 0}, maxs[3] = {0, 0, 0};
    int who = 0;
    bool on_ladder = false;
};

// Something it ran into ([SDK] OnContact).
struct Touch {
    int model = -1;        // a brush or prop model; -1: the world, or a survivor
    int who = -1;          // a survivor
    float normal[3] = {0, 0, 0};
    float dir[2] = {0, 0};  // the level way it was going
    bool start_solid = false;
};

// Everything around it, for one step.
struct Scene {
    const bpath::World* way = nullptr;  // the map, what is solid to it, and what its things are
    const Body* bodies = nullptr;
    int body_n = 0;
    const float (*near)[3] = nullptr;   // the feet of the others close by
    int near_n = 0;
    bool calm = false;                  // v1.0.6 it wanders about: breaks nothing that only the infected break
};

// What the clip that plays does with the body.
struct Clip {
    bool xy = false, z = false;          // it moves it itself: over the ground, up and down
    float delta[3] = {0, 0, 0};          // how far in this step, in the body's own axes
    float turn = 0;                      // degrees
    int8_t then_xy = -1, then_z = -1;    // v0.66.6 what holds for the one that comes after it (-1 the same)
};

struct Legs {
    // Where it will be at the end of the step.
    float feet[3] = {0, 0, 0};
    float yaw = 0;
    float vel[3] = {0, 0, 0}, acc[3] = {0, 0, 0};
    float run = 250.f;                   // [Bin] z_speed x RandomFloat(0.9, 1.1), its own
    float want = 250.f;                  // [SDK] GetDesiredSpeed
    float accel = kAccel, yaw_rate = kYawRate;  // the Witch has her own while she walks
    float ground_speed = 0;
    float normal[3] = {0, 0, 1};         // the ground's
    float motion[3] = {1, 0, 0};         // the way it goes, along the ground
    float lean = 0;                      // degrees, into a turn
    bool on_ground = true;
    int ground = -1;                     // the brush model it stands on, -1 the world
    bool busy = false, over_gap = false;  // climbing or jumping
    bool climbing = false;               // up to a ledge
    bool falling = false;
    Posture posture = Posture::Stand, wanted = Posture::Stand;
    // A ladder (NavMesh::ladder_links) it is on, and which way.
    int ladder = -1;
    bool ladder_up = false, dismounting = false;

    // What happened in the last step.
    bool landed = false, left_ground = false;
    float fell = 0, ran = 0;             // ... how fast it came down (less than 0), and over the ground
    Touch touch[4];
    int touch_n = 0;
    int burst[4] = {-1, -1, -1, -1};     // thin things it ran straight through
    int burst_n = 0;
    int met[4] = {-1, -1, -1, -1};       // v0.66.6 others it is against (Scene::near)
    int met_n = 0;

    void reset(const float at[3], float yaw_deg, float run_speed);  // put somewhere
    void begin() { touch_n = burst_n = met_n = 0, landed = left_ground = false; }  // of a step: what the last one brought is dealt with
    void shift(const float by[3]);       // moved from outside (a lift, a push)

    // The mind's wishes, before `update`.
    void approach(const float goal[3], float weight = 1.f);  // [SDK] Approach: several are weighed
    void face(const float at[2]);        // [SDK] FaceTowards: as far round as it turns in a step
    void face_now(float yaw_deg);
    void halt() { vel[0] = vel[1] = vel[2] = acc[0] = acc[1] = acc[2] = 0; }
    bool asked() const { return asked_; }
    bool trying() const { return idle_ <= 0.25f; }  // [SDK] IsAttemptingToMove
    float speed_limit() const { return posture == Posture::Stand ? run : 0.75f * run; }
    float width() const { return kWidth; }
    float height() const;

    // [Bin] 0x103fb020, ClimbUpToLedge: it goes up to the wall `ledge` lies on, that way, faces it and stands
    // where a clip of the returned height ends on the ledge (24, 36, .. 168: ACT_TERROR_CLIMB_<h>_FROM_STAND;
    // 0: it finds no wall there, and stays). The caller plays the clip, then calls `climbs`.
    int climb_up(const Scene& w, const float ledge[3], const float dir[2]);
    void climbs(const float ledge[3]);
    void jump_gap(const float land[3]);  // [Bin] 0x103f8440
    // [Bin] 0x103fbec0, 0x103fbfb0: onto a ladder. The caller plays ACT_CLIMB_UP or ACT_CLIMB_DOWN.
    void take_ladder(const Scene& w, int link, bool up);
    void leave_ladder() { ladder = -1, dismounting = false; }

    // One step: the clip moves the body ([Bin] ZombieBotBody::Update), then it goes where it was asked to.
    // `mobile`: [SDK] IsPostureMobile (not sitting, lying or changing). `walker` keeps the stuck monitor
    // (`stuck_now`: it is stuck, told once a second). On a ladder the answer is the clip that needs next.
    enum class Rung : uint8_t { None, Climb, Dismount };
    Rung step(const Scene& w, const Clip& c, bool mobile, bpath::Walker* walker = nullptr, bool* stuck_now = nullptr, float dt = kStep);

    // [Bin] could it stand there, its whole body? (InfectedSitDown, InfectedLieDown: `room` wide)
    static bool room(const bpath::World& w, const float at[3], float half, float low, float high);

private:
    void carried(const Scene& w, const Clip& c, float dt);
    void apply(bool mobile, float dt);
    bool rung(const Scene& w, Rung* r);
    void ground_rule(const Scene& w);
    void place(const Scene& w, const float to[3]);
    void slide(const Scene& w, const float goal[3], float out[3]);
    struct Hit;
    bool meet(const Scene& w, const float a[3], const float b[3], const float lo[3], const float hi[3], Hit* h);
    bool free_way(const Scene& w, const float a[3], const float b[3], const float lo[3], const float hi[3]) const;
    void note(const Hit& h, const float a[3], const float b[3]);

    float sum_[3] = {0, 0, 0}, weight_ = 0;  // the goals asked for, less the feet
    bool asked_ = false;
    float idle_ = 1.f;
    bool pose_again_ = false;            // [Bin] +0x13c: stand up, or duck, as there is room
    float last_ok_[3] = {0, 0, 0};       // [Bin] +0x88: where it last was not inside something
    float ledge_[3] = {0, 0, 0};
    float clip_vel_[3] = {0, 0, 0};
    bool clip_z_ = false;
    int through_ = -1;                   // [Bin] +0x14c: a loose prop it was inside of, for a second
    float through_for_ = 0;
};

// The walker's shape for them (bpath), with this one's own run speed.
inline bpath::Shape shape(float run) {
    bpath::Shape s;
    s.width = kWidth;
    s.stand = kStand;
    s.crouch = kCrouch;
    s.step = kStepUp;
    s.jump = kClimb;
    s.drop = kDrop;
    s.run = run;
    s.walk = kWalk;
    s.slope = kSlope;
    s.climber = true;
    return s;
}

}  // namespace zloco

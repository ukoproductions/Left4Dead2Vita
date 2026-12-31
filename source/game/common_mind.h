// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.6: the mind of a common infected: standing about, staggering, leaning, sitting and lying, noticing
// somebody, being alert, chasing, punching and being shoved. [Bin] server.dll's behaviours of the class
// Infected (InfectedBehavior, InfectedWander, InfectedAlert, InfectedAttack and what they contain), its eyes
// (ZombieBotVision) and its body (ZombieBotBody); docs/SPEC_infected_behaviour.md section 3 has the rules with
// their addresses. Its legs are zombie_loco.h, its way bot_path.h.
//
// It takes ten steps a second, as the game's do: it looks, its behaviours decide, its body plays the clip and
// lets it move it, its legs go. What happens in between (a touch, an ended clip, a sound, a shove) leaves a
// wish on the behaviour that cares; the next step acts on it. The place it is drawn at is on the way from one
// step's to the next.
//
// Burning and dying are infected.cpp's, its voice infected_voice.h's. Not here yet: blinded by fire, the ambient
// mobs, a clown's calls. Platform-independent; host-tested (infected_test).
#pragma once

#include <stdint.h>

#include "area_state.h"
#include "bot_path.h"
#include "lurk.h"
#include "zombie_loco.h"

namespace infected {
struct Agent;
struct Context;
struct Tuning;
}  // namespace infected

namespace cmind {

// What it plays; the names of the clips' activities are in common_mind.cpp.
enum class Clip : uint8_t {
    None,
    IdleNeutral, IdleAlert, IdleAcquire,
    Ahead, AheadHurt, Behind, BehindHurt, Left, LeftHurt, Right, RightHurt,  // alert: turning that way
    LeanForward, LeanBackward, LeanLeft, LeanRight,
    AlertToNeutral, FaceLeft, FaceRight, AboutFace,
    Walk, Run, RunToStand, CrouchRun, CrawlRun,
    Punch, PunchLow, PunchDoor, ReachDoor, Unable,
    ShovedForward, ShovedBackward, ShovedLeft, ShovedRight,                  // the way it goes
    WallForward, WallBackward, WallLeft, WallRight,                          // ... into a wall
    SitShovedBackward, SitShovedRight, SitShovedLeft,
    SitIdle, SitFromStand, SitToStand, SitToStandAlert, SitToLie,
    LieIdle, LieFromStand, LieToStand, LieToStandAlert, LieToSit,
    JumpGap, LandHard, LandNeutral, Fall, ClimbUp, ClimbDown, Dismount,
    Climb24, Climb36, Climb48, Climb60, Climb72, Climb84, Climb96, Climb108, Climb120, Climb132, Climb144, Climb156, Climb168,
    kCount
};
const char* clip_activity(Clip c);

// [SDK] IBody::ActivityType: who moves the body while the clip plays.
enum : uint8_t {
    kMovesLevel = 1,   // the clip, over the ground
    kMovesUp = 2,      // the clip, up and down
    kNoInterrupt = 4,  // nothing else starts before it is over
    kPassing = 8,      // nothing to go back to after a landing
    kOwnRate = 16,     // each infected at its own pace
};

// Its behaviours. One contains the next; one may cover another, which waits then.
enum class Act : uint8_t {
    None,
    Behavior,                                               // the outermost
    Wander, Alert, Attack,                                  // in it
    Dazed, Stagger, Standing, Lean, Sit, Lie, Posture,      // in Wander (Posture over any)
    Chase, Punch, Lost,                                     // in Attack
    Shoved,                                                 // over any
    Flee                                                    // v1.0.6 in Behavior: the fallen survivor's
};
const char* act_name(Act a);

// Whom it is after.
struct Prey {
    enum Kind : uint8_t { Nobody, Survivor, Lure, Infected, Thing } kind = Nobody;
    int8_t slot = -1;     // Survivor: Context::team's; Lure: Around::lure's
    int16_t model = -1;   // Thing: a brush or prop model in its way
    uint32_t uid = 0;     // Infected: the crowd's number of it
    bool operator==(const Prey& o) const { return kind == o.kind && slot == o.slot && model == o.model && uid == o.uid; }
    static Prey survivor(int s) { Prey p; p.kind = Survivor, p.slot = static_cast<int8_t>(s); return p; }
    static Prey thing(int m) { Prey p; p.kind = Thing, p.model = static_cast<int16_t>(m); return p; }
    static Prey infected(uint32_t u) { Prey p; p.kind = Infected, p.uid = u; return p; }
    static Prey lure(int which) { Prey p; p.kind = Lure, p.slot = static_cast<int8_t>(which); return p; }
};

// Another infected near it.
struct Other {
    float feet[3] = {0, 0, 0};
    uint32_t uid = 0;        // the crowd's number of it
    float half = 13.f, height = 68.f;
    bool standing = true;
    bool special = false;    // one of the player-like special ones (it goes straight through those)
    bool witch = false;
    bool enraged = false;    // a common after somebody
    bool biled = false;
    bool moving = false;
};
constexpr int kMaxOthers = 40;
constexpr int kTeam = 5;  // v1.1.0 slots of survivors: the player's and the others' (InfectedCrowd::kSurvivors)

// What draws them ([Data] game_sounds: "Reaction").
enum : uint8_t {
    kBeeping = 0,  // "SeekAndDestroy": a pipe bomb's beep, an oxygen tank's whine
    kBile = 1,     // "ChaseFromAnywhere": bile on the ground
    kLures = 2
};

// What all the minds share while a frame's updates run; the crowd fills it in.
struct Around {
    const bpath::World* way = nullptr;  // the map: what is solid to them, and what its things are to them
    const uint8_t* crowd = nullptr;     // of each area: how many of the infected are in it (null: not counted)
    const areas::State* areas = nullptr;  // which areas a survivor might see (null: not known)
    const Other* others = nullptr;      // every living infected
    int other_n = 0;
    bool panic = false;                 // an event is on, or a survival round runs
    bool daylight = false;              // [Data] worldspawn "timeofday" 2, 3 or 4
    bool ready = true;                  // the round has begun
    float fog_end = 0;                  // 0: no fog that hides anybody
    lurk::Scene specials;               // v1.0.6 what the special infected go by
    bool lure[kLures] = {false, false};
    float lure_at[kLures][3] = {};
};

// A behaviour to begin, with what it is told.
struct Start {
    Act act = Act::None;
    Prey prey;                    // Attack, Punch
    float at[3] = {0, 0, 0};      // Alert: the place; Shoved: where the pusher stands; Lean: the wall's normal
    bool flag = false;            // Alert: it was hurt; Wander: it only stands there; Shoved: then Alert, at `then`
    Clip clip = Clip::None;       // Standing
    float secs = -1.f;            // ... for so long (less than 0: until the clip ends)
    zloco::Posture pose = zloco::Posture::Stand;  // Posture
    float then[3] = {0, 0, 0};
    bool away = false;            // v1.0.6 Shoved: then it flees
};

// [SDK] ActionResult.
enum class Do : uint8_t { Go, Change, Suspend, Done, Sustain };
struct Result {
    Do what = Do::Go;
    uint8_t prio = 0;     // [SDK] of an event: 1 try, 2 important, 3 critical
    bool itself = false;  // Change: it begins itself
    Start next;
};

struct Timer {
    float end = -1.f;
    void start(float now, float secs) { end = now + secs; }
    void stop() { end = -1.f; }
    bool on() const { return end > 0; }                   // [SDK] HasStarted
    bool over(float now) const { return now >= end; }     // [SDK] IsElapsed (one that never ran is over)
};

struct Action {
    Act act = Act::None;
    int8_t parent = -1, child = -1, under = -1, over = -1;
    bool started = false, suspended = false, flag = false;
    Start s;
    Result wish;        // what an event asked for
    Timer t[5];
    float v[2] = {0, 0};
    Clip clip = Clip::None;
};
constexpr int kActions = 14;

struct Mind {
    zloco::Legs legs;
    bpath::Walker walker;
    float now = 1.f;             // its clock, seconds
    float since = 0;             // of the step under way
    float from[3] = {0, 0, 0}, from_yaw = 0, from_lean = 0;  // where that began
    float drawn[3] = {0, 0, 0}, drawn_yaw = 0;  // what the last update left as the agent's place
    // The pose parameters, and what they were when the step began.
    enum Param : uint8_t { kMoveX, kMoveY, kLean, kBodyYaw, kBodyPitch, kParams };
    float param[kParams] = {1.f, 0, 0, 0, 0}, was[kParams] = {1.f, 0, 0, 0, 0};
    bool begun = false, fresh = false, eyes_known = false;
    uint8_t traits = 0;          // game/uncommon.h
    int16_t area = -1;           // [SDK] GetLastKnownArea

    // Its behaviours.
    Action act[kActions];
    int8_t top = -1;
    int8_t shoves = 0;           // it takes so many more

    // Its body.
    Clip clip = Clip::None, base = Clip::None, last = Clip::None;  // playing; to go back to; the one whose pose stays
    uint8_t clip_flags = 0, base_flags = 0;
    bool changing = false;       // its posture
    uint8_t arousal = 0;         // [SDK] 0 calm, 1 alert, 2 enraged
    // [Bin] its model's "forward" point: its eyes, from its feet, and which way they look, both along the
    // world's axes and as they were when it was last looked up, 1 to 2 s ago (set_eyes, by the crowd).
    float eye[3] = {0, 0, 62.f}, gaze[3] = {1.f, 0, 0};
    float eye_in = 0;            // until that is due again

    // Its eyes: whom they know.
    int8_t sees = -1;
    float look_at = 0, look_calm = 0.5f;

    bool mob = false;            // [Bin] m_mobRush: the director sent it
    float bold = 1.f;            // [Bin] +0x1cf0
    float own_rate = 1.f;
    // [SDK] INextBot's immobile status.
    float anchor[3] = {0, 0, 0}, anchor_in = 0, still_since = -1.f;
    // [SDK] ChasePath.
    Timer way_fails, way_lives;
    Prey way_to;
    bool has_way = false;
    float use_in = 0;            // until it uses a func_door again

    // Heard since the last step: a survivor's sound (a bit for each of them), a lure's (a bit for each).
    uint8_t heard = 0, lured = 0;
    // What the crowd is to see to.
    bool begone = false;         // it has not moved for too long, where no survivor might see it
    uint8_t hits[kTeam] = {};    // its blows that landed on a survivor, for each of them
    uint8_t hits_it = 0;               // ... and on another infected, this one:
    uint32_t hit_uid = 0;
    struct Push { int8_t slot = -1; float dir[3] = {0, 0, 0}; } push;  // a survivor it runs aside
    uint32_t knocks[4] = {0, 0, 0, 0};  // other infected it ran into while it was flung
    uint8_t knock_n = 0, knock_told = 0;
    uint16_t ways = 0, climbs = 0, stucks = 0;  // counted for the reports and the tests
};

// A new common at the agent's place.
void begin(infected::Agent* a, const infected::Tuning& t);
void update(infected::Agent* a, float dt, const infected::Context& c, const infected::Tuning& t);

// Its eyes are due to be looked up (mind.eye_in ran out): from its feet, and the way they look, one long.
void set_eyes(infected::Agent* a, const float eye[3], const float look[3]);

// What happens to it from outside, on the main thread, between the updates.
// [Bin] told to attack somebody (OnCommandAttack): the director's mobs, bile on a survivor or on an infected.
void attack(infected::Agent* a, const Prey& who, const infected::Tuning& t);
enum class Shove : uint8_t { Nothing, Staggers, Dies };
// Shoved from `from`; `survivor`: by one of them, else by another infected or a bomb.
Shove shove(infected::Agent* a, const float from[3], bool survivor, const infected::Tuning& t);
// Buckshot from close by: it staggers, and that counts as no shove.
void stagger(infected::Agent* a, const float from[3], const infected::Tuning& t);
// Hurt by a survivor, who stands at `from`; or by another infected (its number, else 0).
void hurt(infected::Agent* a, const float from[3], uint32_t by_infected, const infected::Tuning& t);
// Another infected died at `at` by a survivor's hand; `club`: of a blow.
void other_killed(infected::Agent* a, const float at[3], bool club, const infected::Context& c, const infected::Tuning& t);

// v1.0.6 [Bin] 0x10415028, 0x103fdcf0: is a hit in the head the end of it? Not of Jimmy Gibbs Jr.; of a fallen survivor
// only while he stands, sits or strolls about and knows of nobody.
bool dies_by_the_head(const Mind& m);

// What it is about, for the rest of the game.
Act doing(const Mind& m);              // the innermost behaviour
Prey prey(const Mind& m);              // whom it is after, Nobody when calm

}  // namespace cmind

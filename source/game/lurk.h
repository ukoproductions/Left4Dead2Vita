// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6: what the special infected do between their attacks. Until now every one of them ran straight at the
// survivors from the moment it came. [Bin] server.dll, their NextBot behaviours; facts only, the code is our own.
//
// How they know they are seen (0x1028fcc0): one of the middle, the feet and the head in the open before a survivor's
// eyes, nearer than the fog hides (in an OBSCURED area within 400): "in the open". "In view": and that survivor looks
// there. All of the below that wait or go on by being seen mean the view; the Boomer who hides, the Charger who gets
// away and the Smoker whose tongue is not ready mean the open.
//
// All but the Jockey, who only ever attacks, and the Spitter:
//   Far ahead (Hunter 0x10445a47, Boomer 0x1042fc73, Smoker 0x1045ca6f): in nobody's view and more than
//   z_attack_flow_range 1500 of the way farther along the map than its victim, it stands still and lets them come.
// The Hunter and the Boomer (0x10445e55, 0x1042faf1):
//   Ambush: more than 30 from its victim, in nobody's view, in an area no survivor might see (the Boomer: none sees all
//   of), while the next one of its way is one: it stays where it is. Not when it burns (Hunter), a finale or a mob event
//   is on, its victim is held by another or was not long ago (0x10308ae0), or has got 500 past it (0x10424b50).
// The Hunter (0x104455c0, 0x104456a0, 0x10446530): hurt by anything but fire while his victim is farther than
//   hunter_committed_attack_range 75, or shoved, or before a victim who is to be left alone: he leaps away, into cover
//   within z_hunter_lunge_distance 750 that he sees and no survivor might; not if one is nearer than 75 or farther than
//   hunter_leap_away_give_up_range 1000.
// The Boomer (0x1042f4e0): his ability not back yet and in nobody's view: he stands still. In view, and his victim in no
//   trouble, he goes for cover if he has been so for more than boomer_exposed_time_tolerance 1 and is more than 250
//   beyond his reach (not in a finale); or his ability is not back and nobody is covered in bile; or it is the calm
//   after a peak (below). The cover is within 1.5 times his distance; none: again after 1 s. He stops at the first
//   place that is out of the open, and hides there 4 to 6 s, unless seen or (calm) longer.
// The Smoker (0x1045c880): his tongue ready, he goes for a place above his victim (0x1045d410: at least 18 higher, in an
//   area seen whole from the victim's, within 0.9 of tongue_range; by chance, the higher the likelier), looked for anew
//   every 3 s, and shoots as soon as he can; without such a place straight for the victim, for 2 s. His tongue not
//   ready and in the open, he goes to cover within Smoker_escape_range 750, to its end; else he stands still.
// The Charger (0x1043aff0): comes waiting, until he is in view, burns, a finale or a mob event is on, the next mob is
//   less than 2 s away, or his victim has got 500 past him. He goes for cover within 1800 before a victim who is to be
//   left alone, and from under one who stands above him; once out of the open he waits again.
// The Spitter (0x104696f0, 0x10468d20, 0x10468590): looks for an ambush within 1.5 times z_spitter_range 850: an area on
//   the escape route, farther along than the first survivor and not seen whole from theirs, at least 30 by 30, neither
//   to be crouched in nor in a saferoom; one time in five the highest, else any. There (or, without one, where she is, if
//   out of view) she waits for up to z_spitter_max_wait_time 30 s: until seen, hurt, passed, or one comes within 720
//   while her spit is ready. After a spit she does the same again every other time.
//
// Cover (0x1042f030, 0x10424d70): of the areas around, the one that the fewest survivors might see, and of those the one
// farthest from its nearest survivor, that it sees the middle of from where it stands.
// The calm after a peak (0x10425ee0): the director's tempo is relaxing on Easy or Normal, and it is no finale.
// Mode scripts: cm_AggressiveSpecials (none of the waiting), cm_SpecialsRetreatToCover.
// Platform-independent; host-tested (lurk_test).
#pragma once

#include <stdint.h>

#include <functional>

#include "navmesh.h"
#include "special_class.h"

namespace areas {
class State;
}

namespace lurk {

constexpr float kFarAhead = 1500.f;       // z_attack_flow_range
constexpr float kPassed = 500.f;
constexpr float kLungeFrom = 750.f;       // z_hunter_lunge_distance
constexpr float kCommitted = 75.f;        // hunter_committed_attack_range
constexpr float kGiveUp = 1000.f;         // hunter_leap_away_give_up_range
constexpr float kExposed = 1.f;           // boomer_exposed_time_tolerance
constexpr float kBeyondReach = 250.f;
constexpr float kSmokerEscape = 750.f;    // Smoker_escape_range
constexpr float kChargerEscape = 1800.f;
constexpr float kSpitterWait = 30.f;      // z_spitter_max_wait_time
constexpr float kSpringAt = 720.f;
constexpr int kHighChance = 20;           // z_spitter_high_chance
constexpr float kTongue = 750.f, kVomit = 300.f, kSpit = 850.f;  // tongue_range, z_vomit_range, z_spitter_range
constexpr float kCrouchSpeed = 75.f;      // z_crouch_speed, any infected's (0x102c9f8c)
constexpr float kReady = 500.f;           // hunter_pounce_ready_range

// What holds for all of them, from the director.
struct Scene {
    bool finale = false, event = false;   // a finale runs; mobs come one after the other
    bool aggressive = false;              // the infected are players' own, Survival, cm_AggressiveSpecials
    bool retreat = false;                 // cm_SpecialsRetreatToCover
    bool calm = false;                    // the calm after a peak
    float mob_in = 1e9f;                  // seconds until the next mob
};

enum class Act : uint8_t {
    Fight,    // the way to its victim, and its attack
    Still,    // stays where it is, watching its victim
    Leap,     // the Hunter: away
    Cover,    // on its way to cover
    Hide,     // the Boomer, there
    Height,   // the Smoker, on his way to a place above
    Perch,    // the Spitter, on her way to her ambush
    Ambush    // ... and there
};
const char* act_name(Act a);

using Clear = std::function<bool(const float p[3])>;  // does it see that point from where it stands?

// What it knows when it thinks.
struct Facts {
    special::Class cls = special::Class::None;
    const navm::NavMesh* nav = nullptr;
    const areas::State* areas = nullptr;
    Scene scene;
    float at[3] = {0, 0, 0};              // its feet
    const float (*team)[3] = nullptr;     // the living survivors' feet
    int team_n = 0;
    float victim[3] = {0, 0, 0};
    int slot = 0, their = -1;             // which survivor that is, and the area they stand in
    float range = 0;                      // to them
    float victim_flow = -1e30f;           // how far along the map they are
    int first = -1, first_area = -1;      // the survivor farthest along
    float first_flow = -1e30f, last_flow = -1e30f;  // ... and the last one
    int next = -1;                        // the area its way goes to next; -1: it has none
    bool ready = false;                   // its ability is back
    bool sees = false;                    // it sees its victim
    bool burning = false;
    bool trouble = false;                 // the victim is held, or was hurt just now
    bool spared = false;                  // the victim is to be left alone
    bool biled = false;                   // somebody is covered in bile
    float near_free = 1e30f;              // how far the nearest survivor is who stands and is not held
    float stuck = 0;                      // seconds without getting anywhere
    uint32_t* rng = nullptr;
    Clear clear;
};

struct Mind {
    Act act = Act::Fight;
    const char* why = "";
    bool in_view = false, in_open = false;  // (the crowd's) a survivor sees it
    int area = -1;                          // (the crowd's) where it stands
    bool strikes = true;                    // it uses its ability when it can, whatever else it does
    bool crouched = false;                  // the Hunter gets ready
    float ready_for = 0;                    // ... for so long
    bool waits = true;                      // the Charger, until he is found out
    bool flee = false;                      // the Hunter: at the next chance
    bool begun = false;                     // the Spitter has looked for her first ambush
    float think_in = 0;                     // until it looks at things again (ten times a second)
    float exposed = -1.f;                   // the Boomer: seconds in view, less than 0: he is not
    float retry_in = 0;                     // until it may look for cover again
    float leap_in = 0;                      // (the body's) the Hunter, about to leap away: how long he has been
    bool leaving = false;                   // (the body's) ... and flies away from them, not at them
    float left = 0;                         // Hide, Ambush: seconds more; Height: until the place is looked for anew
    float to[3] = {0, 0, 0};                // where it goes (Leap, Cover, Height, Perch)
    int goal = -1;                          // ... which is in this area
    bool fresh = false;                     // ... and new: no way there has been looked for yet
    bool there = false, lost = false;       // (the body's) it has come there; there is no way
    bool hurt = false;                      // (the body's) it was hurt since it last thought
};

constexpr float kEvery = 0.1f;              // how often it thinks
void think(Mind* m, const Facts& f);
// The Spitter has spat: every other time she looks for a place again [Bin].
void spat(Mind* m, uint32_t* rng);
inline bool goes(const Mind& m) { return m.act == Act::Cover || m.act == Act::Height || m.act == Act::Perch; }
inline bool stays(const Mind& m) { return m.act == Act::Still || m.act == Act::Hide || m.act == Act::Ambush; }

// The best cover around `at` (in area `from`) within `range`; -1 none. `watchers`: how many survivors might see it.
// `team`: where the living survivors stand.
int cover(const navm::NavMesh& nav, const areas::State& st, special::Class cls, int from, const float at[3], float range, const float (*team)[3],
          int team_n, const Clear& clear, int* watchers);
// A place above the victim, who stands at `victim` in area `their` and is survivor `slot`; -1 none.
int height(const navm::NavMesh& nav, const areas::State& st, int from, const float at[3], float reach, const float victim[3], int their, int slot,
           uint32_t* rng);
// The Spitter's ambush; survivor `first` is the farthest along, at `flow`; -1 none.
int ambush(const navm::NavMesh& nav, const areas::State& st, int from, const float at[3], float range, int first, float flow, uint32_t* rng);

// Is it more than kPassed behind its victim? (flows; NavMesh::kNoFlow: not known)
inline bool passed(float own, float victim) { return own != navm::NavMesh::kNoFlow && victim > own + kPassed; }
inline bool far_ahead(float own, float victim) { return own != navm::NavMesh::kNoFlow && victim > -1e29f && own - kFarAhead > victim; }

}  // namespace lurk

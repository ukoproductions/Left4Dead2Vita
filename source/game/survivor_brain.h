// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.65.0: how a survivor bot judges what is around it and what it does about it: which infected
// are dangerous, which one to shoot, when to shoot and shove, where to aim, which gun, who needs
// saving first, who needs healing, how the head turns. Clean-room: the rules and the numbers are
// facts read from server.dll ([Bin], docs/SPEC_survivor_bots.md sections 4 to 8), the code is our
// own. Platform-independent and host-tested (survivor_brain_test).
#pragma once

#include <stdint.h>

#include "special_class.h"
#include "survivor_bot.h"

namespace sbot {

constexpr int kNobody = -9;  // no survivor (-1 is the player, 0.. the bots)

// ---- infected and survivors as a bot sees them ----

struct Foe {
    special::Class cls = special::Class::None;
    float pos[3] = {0, 0, 0};  // feet
    float yaw = 0;             // its facing, degrees
    enum Mood : uint8_t { Calm, Alert, Angry };
    Mood mood = Calm;
    bool ready = false;     // its ability can be used now or is in use (tongue, vomit)
    bool busy = false;      // [Bin] 0x102d3320 it staggers: not ambushed
    bool fragile = false;   // v1.0.6 [Bin] 0x1038c840 the next shove would burst it: neither ambushed nor shoved
    bool lunging = false;   // a Hunter crouched to pounce or in the air
    bool throwing = false;  // a Tank with a rock in its hands
    int holds = kNobody;    // the survivor it holds
};

struct Subject {
    int id = kNobody;
    float feet[3] = {0, 0, 0};
    bool rescuer = false;   // the team's designated rescuer
    bool helpless = false;  // down or held
};

struct Situation {
    int tanks = 0, witches = 0;  // alive
};

// The answer to a test that may hang on whether the survivor sees the infected: the caller traces
// a line only on IfSeen.
enum class Verdict : uint8_t { No, IfSeen, Yes };

// [Bin] whether `f` is dangerous to `s` right now (the bots back off from such a threat, and it
// comes before every other target).
Verdict dangerous_now(const Subject& s, const Foe& f, const Situation& t);
// [Bin] whether `f` is worth a shot for `s`'s sake. `crowd`: the other known infected within
// kThreatCrowdRange of it (counting may stop at kThreatCrowd).
Verdict worth_firing(const Subject& s, const Foe& f, const Situation& t, int crowd, const Tuning& tu);
// Whether worth_firing needs `crowd` counted.
bool crowd_matters(const Subject& s, const Foe& f, const Tuning& tu);

// A known infected as the bot ranks it.
struct Ranked {
    bool now = false;    // dangerous_now for the bot
    bool worth = false;  // worth_firing for the bot
    special::Class cls = special::Class::None;
    float dist = 0;
};
// [Bin] whether `a` is a more dangerous threat than `b`.
bool more_dangerous(const Ranked& a, const Ranked& b);

// [Bin] a bot backs off from a dangerous threat closer than this (0: never). `reloading`: its own
// gun; `near`: known infected in sight within common_danger_crowd_range (500).
// v1.0.6 `dist`: how far away it is; `seen`: in view.
float danger_range(const Foe& f, bool reloading, int near, const Tuning& tu, float dist = 1e9f, bool seen = true);

// ---- fighting ----

// [Bin] a survivor is in combat when ridden by a Jockey; or it fired within 3 s and had an enemy
// in view within 6; or it was hurt within 3 s. Strictly: 1.5, 3 and 1.5.
struct Combat {
    float fired_at = -1000.f, sighted_at = -1000.f, hurt_at = -1000.f;
    bool in(float now, bool strict = false) const;
};
constexpr float kSightedRange = 2000.f, kSightedDot = 0.7f;  // [Bin] an enemy in view: see Combat

// [Bin] how long the aim must have been steady before a shot at something `range` away.
float steady_time(float range);
// [Bin] the part of an infected's height a bot aims at. `pose`: a common's (0 standing, 1 crouched
// or sitting, 2 lying). `eyes` v1.0.6: where only the head counts (mutation.h), a common's eyes.
float aim_height(const Foe& f, int pose, bool eyes = false);

// [Bin] whether a bot shoves the infected it fights (in view and within kShoveRange of its hull).
// `timer_up`: its shove timer for commons (1 to 2 s) has run out; `roll`: 0..100.
bool want_shove(const Foe& f, bool timer_up, bool reloading, float roll);
constexpr float kShoveRange = 50.f;

// [Bin] which gun: the primary while it has ammo; a shotgun gives way to the pistol for something
// farther than 750 until it is within 500, a sniper rifle for something within 300 until it is
// past 500 (never against a Tank or a Witch).
// v1.0.6 `blade`: the other weapon is a melee weapon or a chainsaw, which either gives way to within 180, not in a finale or
// a scripted panic (`event`).
enum class GunType : uint8_t { Other, Shotgun, Sniper };
enum class Hand : uint8_t { Keep, Primary, Pistol };
Hand best_gun(GunType primary, bool primary_has_ammo, bool has_second, bool holding_primary, bool reloading, bool threat,
              special::Class cls, float dist, bool blade = false, bool event = false);
constexpr float kBladeReach = 80.f;  // v1.0.6 [Bin] 0x103b4f07: no blow at anything whose middle is farther from the eyes

// ---- the head ----
// [SDK] NextBotPlayerBody::Upkeep / AimHeadTowards, with the game's own numbers ([Bin]): a look has
// a priority and a duration; the head turns at up to `rate`, eased in over 0.25 s and out as it
// comes onto the point, and it is steady while it turns slower than 100 degrees a second.
struct Head {
    enum Priority : int { Boring, Interesting, Important, Critical, Mandatory };
    float yaw = 0, pitch = 0;
    // Asks for a look at `at` (a point in the world) for `seconds`. `track`: the point is something
    // moving, to be followed while the look lasts (call follow each step). False when refused: a
    // more important look is on, or one as important has not settled yet.
    bool look(const float at[3], Priority p, float seconds, float now, uint32_t subject = 0);
    // The followed subject is at `at` now, moving at `vel` (null: still).
    void follow(uint32_t subject, const float at[3], const float vel[3]);
    // One step: turns from the eye toward the point.
    void update(const float eye[3], float rate, float now, float dt);
    bool on_target() const { return on_target_; }     // within cos 0.98 of the point
    float steady_for(float now) const { return steady_since_ < 0 ? 0.f : now - steady_since_; }
    bool busy(Priority p, float now) const { return prio_ > p && now < until_; }
    uint32_t subject() const { return subject_; }
    void set(float y, float p) { yaw = y, pitch = p; }
    void forward(float f[3]) const;

private:
    float at_[3] = {0, 0, 0};
    uint32_t subject_ = 0;
    int prio_ = -1;
    float until_ = -1.f, began_ = 0;
    bool active_ = false, sighted_ = false, on_target_ = false;
    float steady_since_ = -1.f;
    float was_yaw_ = 0, was_pitch_ = 0;
};
constexpr float kFieldOfView = 90.f;  // [Bin] the bots' field of view, degrees

// ---- noticing ----
constexpr float kVisionRange = 1500.f;          // [Bin] survivor_vision_range
constexpr float kVisionRangeObscured = 750.f;   // [Bin] survivor_vision_range_obscured
constexpr float kForgetAfter = 30.f;            // [Bin] a threat not seen for this long
// [Bin] the chance (0..1) that a sound an infected makes `dist` away is noticed: sure within
// sb_near_hearing_range (500), none past sb_far_hearing_range (1500). It is acted on 0.3 to 1 s
// later.
float hear_chance(float dist);

// ---- helping ----

// A teammate, for the choice of whom to help. Distances are from the bot.
struct Mate {
    int id = kNobody;
    bool human = false, alive = true, down = false, hanging = false;
    special::Class held_by = special::Class::None;
    float held_for = 0;        // seconds held
    float dist = 0;
    float hurt_ago = 1000.f;   // seconds since it was last hurt
    bool reachable = true;
    bool witch = false;        // a Witch attacks it within 180
    bool being_revived = false;  // by someone else
    bool nearest = true;       // no other free teammate is nearer to it than this bot
};
struct Helper {
    bool rescuer = false;      // this bot is the designated rescuer
    int difficulty = 1;        // 0 Easy .. 3 Expert
    bool versus = false;
    int tanks = 0;
    bool escaping = false;     // the rescue vehicle is here and a human is in it
};
enum class Save : uint8_t { None, Dispatch, Dislodge, Revive };
struct SaveOrder {
    Save what = Save::None;
    int who = kNobody;
    const char* speak = nullptr;  // the response-rule concept it says, or null
};
// [Bin] sb_friend_immobilized_reaction_time_*: how long a friend is held before a bot goes.
float reaction_time(const Helper& h);
// [Bin] a teammate in immediate trouble, checked every update: a downed one a Witch is on, then one
// pounced on, tongued, pummelled, ridden, then a downed human, then a downed bot.
SaveOrder save_in_trouble(const Mate* m, int n, const Helper& h);
// [Bin] the calmer check, every 1 to 2 s: a downed human, then a downed bot this bot is nearest to.
SaveOrder rescue_friend(const Mate* m, int n, const Helper& h);

// [Bin] SurvivorLiberateBesiegedFriend: how close a bot goes to the friend before it helps.
float reach_of_friend(bool melee, bool held, bool down, bool hanging, float my_height_above);

// [Bin] HealAnyoneWhoNeedsIt, every 1 to 2 s.
enum class Heal : uint8_t { None, HealFriend, GivePills, HealSelf, TakePills };
struct Patient {
    int id = kNobody;
    float health = 100, temp = 0;
    float dist = 0;
    bool in_combat = false;      // or held, or someone is already healing them: left alone
    bool nearest = true;         // no other kit carrier is nearer
    bool pills_slot_free = true;
};
struct Healer {
    float health = 100, temp = 0;
    bool in_combat = false, near_exit = false;  // near_exit: within 1500 flow of the end saferoom
    int tanks = 0;
    bool kit = false, pills = false, adrenaline = false;
    float human_dist = 0;        // to the closest human (0: none)
    float hurt_ago = 1000.f;
};
struct HealChoice {
    Heal what = Heal::None;
    int who = kNobody;
};
HealChoice choose_heal(const Healer& me, const Patient* friend_, const Tuning& tu);

// [Bin] SurvivorLegsRetreat ends 1.5 times the danger range away, or this long out of sight.
constexpr float kRetreatFactor = 1.5f, kRetreatUnseen = 1.f;

}  // namespace sbot

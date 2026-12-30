// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "survivor_brain.h"

#include <math.h>
#include <string.h>

namespace sbot {

namespace {

constexpr float kDeg = 3.14159265f / 180.f;

float dist3(const float a[3], const float b[3]) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

// How squarely the infected faces a point: the cosine across the ground.
float facing(const Foe& f, const float to[3]) {
    const float dx = to[0] - f.pos[0], dy = to[1] - f.pos[1];
    const float l = sqrtf(dx * dx + dy * dy);
    return l < 1.f ? 1.f : (cosf(f.yaw * kDeg) * dx + sinf(f.yaw * kDeg) * dy) / l;
}

float wrap(float a) {
    while (a > 180.f) a -= 360.f;
    while (a < -180.f) a += 360.f;
    return a;
}

Verdict seen_within(float d, float range) { return d <= range ? Verdict::IfSeen : Verdict::No; }

// [Bin] the numbers of the danger test, with the cvar where there is one.
constexpr float kCommonNow = 100.f, kCommonNowBusy = 36.f, kCommonFacing = 0.5f;
constexpr float kTongueRange = 750.f * 1.25f;    // tongue_range
constexpr float kSpecialNow = 300.f;             // Smoker, Hunter, Charger without a victim
constexpr float kBoomerNow = 200.f * 1.2f;       // z_exploding_outer_radius
constexpr float kBoomerVomit = 300.f * 2.f;      // z_vomit_range
constexpr float kHunterFacing = 0.8f;
constexpr float kSpitRange = 900.f;              // z_spit_range
constexpr float kJockeyLeap = 200.f;             // z_jockey_leap_range
constexpr float kWitchFacing = 0.7071f;
constexpr float kTankClose = 300.f, kTankFar = 750.f, kTankFacing = 0.7f;
constexpr float kMobbed = 48.f;                  // a common this close to a helpless survivor

}  // namespace

Verdict dangerous_now(const Subject& s, const Foe& f, const Situation& t) {
    const float d = dist3(s.feet, f.pos);
    const bool holding = f.holds != kNobody;
    switch (f.cls) {
        case special::Class::None:
            if (f.mood != Foe::Angry || d > (t.tanks > 0 || s.rescuer ? kCommonNowBusy : kCommonNow)) return Verdict::No;
            return facing(f, s.feet) >= kCommonFacing ? Verdict::IfSeen : Verdict::No;
        case special::Class::Smoker:
            if (holding) return f.holds == s.id ? Verdict::Yes : Verdict::No;
            return seen_within(d, f.ready ? kTongueRange : kSpecialNow);
        case special::Class::Boomer:
            return seen_within(d, f.ready ? kBoomerVomit : kBoomerNow);
        case special::Class::Hunter:
            if (holding) return f.holds == s.id ? Verdict::Yes : Verdict::No;
            if (f.lunging && facing(f, s.feet) > kHunterFacing) return Verdict::Yes;
            return seen_within(d, kSpecialNow);
        case special::Class::Spitter:
            return seen_within(d, kSpitRange);
        case special::Class::Jockey:
            if (holding) return f.holds == s.id ? Verdict::Yes : Verdict::No;
            return seen_within(d, kJockeyLeap);
        case special::Class::Charger:
            if (holding) return f.holds == s.id ? Verdict::Yes : Verdict::No;
            return seen_within(d, kSpecialNow);
        case special::Class::Witch:
            if (f.mood == Foe::Calm) return Verdict::No;
            if (f.mood == Foe::Angry) return Verdict::Yes;
            return facing(f, s.feet) >= kWitchFacing ? Verdict::Yes : Verdict::No;
        case special::Class::Tank:
            if (d <= kTankClose) return Verdict::Yes;
            if (f.throwing) return Verdict::IfSeen;
            // The game asks whether the Tank's nav area can be seen from the survivor's; ours asks
            // whether the survivor sees the Tank ([Ours], we keep no table of areas in view).
            return d <= kTankFar && facing(f, s.feet) >= kTankFacing ? Verdict::IfSeen : Verdict::No;
        default:
            return Verdict::No;
    }
}

bool crowd_matters(const Subject& s, const Foe& f, const Tuning& tu) {
    if (f.cls != special::Class::None || f.mood != Foe::Calm) return false;
    const float d = dist3(s.feet, f.pos);
    return d >= tu.threat_medium && d < tu.threat_far;
}

Verdict worth_firing(const Subject& s, const Foe& f, const Situation& t, int crowd, const Tuning& tu) {
    const float d = dist3(s.feet, f.pos);
    if (f.cls == special::Class::Tank) return Verdict::Yes;
    if (f.cls != special::Class::None) return d < tu.threat_very_far ? Verdict::Yes : Verdict::No;
    if ((t.tanks > 0 || s.rescuer) && d <= kMobbed && s.helpless) return Verdict::Yes;
    return common_dangerous_if_seen(d, f.mood == Foe::Calm, crowd, tu) ? Verdict::IfSeen : Verdict::No;
}

bool more_dangerous(const Ranked& a, const Ranked& b) {
    if (a.now != b.now) return a.now;
    if (!a.now) {
        if (a.cls != b.cls && (a.cls == special::Class::Tank || b.cls == special::Class::Tank)) return a.cls == special::Class::Tank;
        if (a.worth != b.worth) return a.worth;
    }
    return a.dist < b.dist;
}

float danger_range(const Foe& f, bool reloading, int near, const Tuning& tu, float dist, bool seen) {
    switch (f.cls) {
        case special::Class::None: return reloading || near >= tu.common_danger_crowd ? tu.common_danger_range : 0.f;
        case special::Class::Boomer:  // v1.0.6 [Bin] 0x1038ec9b
            if (!seen) return 450.f;
            if (!f.ready || f.busy) return 200.f * 1.1f;  // z_exploding_outer_radius
            return f.fragile || dist >= 100.f ? 500.f : 0.f;  // so close that a shove does better
        case special::Class::Tank: return 450.f;
        case special::Class::Witch: return 300.f;
        default: return f.busy ? 0.f : 125.f;
    }
}

bool Combat::in(float now, bool strict) const {
    const float fired = strict ? 1.5f : 3.f, sighted = strict ? 3.f : 6.f, hurt = strict ? 1.5f : 3.f;
    return (now - fired_at < fired && now - sighted_at < sighted) || now - hurt_at < hurt;
}

float steady_time(float range) {
    if (range <= 500.f) return 0.3f;
    if (range >= 3000.f) return 1.f;
    return 0.3f + (range - 500.f) * 0.7f / 2500.f;
}

float aim_height(const Foe& f, int pose, bool eyes) {
    switch (f.cls) {
        case special::Class::None: return pose == 0 ? (eyes ? 0.85f : 0.6f) : pose == 1 ? 0.5f : 0.25f;
        case special::Class::Witch: return 0.25f;
        case special::Class::Hunter:
        case special::Class::Jockey: return f.holds == kNobody ? 0.25f : 0.85f;
        default: return 0.85f;
    }
}

bool want_shove(const Foe& f, bool timer_up, bool reloading, float roll) {
    const bool holding = f.holds != kNobody;
    switch (f.cls) {
        case special::Class::None: return timer_up || reloading;
        case special::Class::Boomer: return !f.fragile;  // v1.0.6 [Bin] 0x103b6275
        case special::Class::Smoker:
        case special::Class::Spitter: return true;
        case special::Class::Hunter: return !holding || roll <= 25.f;
        case special::Class::Jockey: return roll <= 25.f;
        default: return false;  // the Charger, the Tank and the Witch
    }
}

Hand best_gun(GunType primary, bool primary_has_ammo, bool has_second, bool holding_primary, bool reloading, bool threat,
              special::Class cls, float dist, bool blade, bool event) {
    if (!primary_has_ammo) return has_second ? Hand::Pistol : Hand::Keep;
    if (threat && primary != GunType::Other) {
        if (cls == special::Class::Tank || cls == special::Class::Witch) return Hand::Primary;
        const bool pistol = has_second && !blade, cuts = has_second && blade && !event && dist < 180.f;
        if (primary == GunType::Shotgun) {
            if ((dist > 750.f && pistol) || cuts) return Hand::Pistol;
            return dist < 500.f ? Hand::Primary : Hand::Keep;
        }
        if ((dist < 300.f && pistol) || cuts) return Hand::Pistol;
        return dist > 500.f ? Hand::Primary : Hand::Keep;
    }
    return holding_primary || reloading ? Hand::Keep : Hand::Primary;
}

// ---- the head ----

namespace {
constexpr float kSettle = 0.3f;      // [Bin] nb_head_aim_settle_duration
constexpr float kSteadyRate = 100.f; // [Bin] nb_head_aim_steady_max_rate
constexpr float kLead = 0.15f;       // [Bin] seconds a moving subject is led by
constexpr float kEaseIn = 0.25f;     // [Bin] every look of the survivor bots
constexpr float kEaseOut = 0.7f;     // [Bin]
}  // namespace

bool Head::look(const float at[3], Priority p, float seconds, float now, uint32_t subject) {
    if (active_ && prio_ == p && steady_for(now) < kSettle) return false;
    if (active_ && prio_ > p && now < until_) return false;
    until_ = now + (seconds > 0 ? seconds : 0.1f);
    const float d = dist3(at, at_);
    const bool same = active_ && (subject ? subject == subject_ : !subject_ && d < 1.f);
    prio_ = p;
    if (same) return true;
    memcpy(at_, at, sizeof at_);
    subject_ = subject;
    began_ = now;
    active_ = true;
    sighted_ = false;
    return true;
}

void Head::follow(uint32_t subject, const float at[3], const float vel[3]) {
    if (!subject || subject != subject_) return;
    for (int k = 0; k < 3; ++k) at_[k] = at[k] + (vel ? vel[k] * kLead : 0.f);
}

void Head::update(const float eye[3], float rate, float now, float dt) {
    if (dt < 1e-5f) return;
    const float most = kSteadyRate * dt;
    if (fabsf(wrap(yaw - was_yaw_)) > most || fabsf(wrap(pitch - was_pitch_)) > most) steady_since_ = -1.f;
    else if (steady_since_ < 0) steady_since_ = now;
    was_yaw_ = yaw;
    was_pitch_ = pitch;
    if (!active_ || (sighted_ && now >= until_)) return;
    float to[3] = {at_[0] - eye[0], at_[1] - eye[1], at_[2] - eye[2]};
    const float l = sqrtf(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
    if (l < 1.f) return;
    for (float& v : to) v /= l;
    float f[3];
    forward(f);
    const float dot = f[0] * to[0] + f[1] * to[1] + f[2] * to[2];
    on_target_ = dot > 0.98f;
    sighted_ = sighted_ || on_target_;
    if (dot > kEaseOut) rate *= sinf(1.57f * (1.f + (dot - kEaseOut) / (1.f - kEaseOut) * (0.02f - 1.f)));
    const float since = now - began_;
    if (since < kEaseIn) rate *= since / kEaseIn;
    const float want_yaw = atan2f(to[1], to[0]) / kDeg, want_pitch = -atan2f(to[2], sqrtf(to[0] * to[0] + to[1] * to[1])) / kDeg;
    yaw = saccade(yaw, want_yaw, rate, dt);
    pitch = saccade(pitch, want_pitch, rate, dt);
}

void Head::forward(float f[3]) const {
    const float cp = cosf(pitch * kDeg);
    f[0] = cp * cosf(yaw * kDeg);
    f[1] = cp * sinf(yaw * kDeg);
    f[2] = -sinf(pitch * kDeg);
}

float hear_chance(float dist) {
    if (dist >= 1500.f) return 0.f;
    return dist <= 500.f ? 1.f : 1.f - (dist - 500.f) / 1000.f;
}

// ---- helping ----

float reaction_time(const Helper& h) {
    float t = h.versus || h.difficulty >= 3 ? 0.5f : h.difficulty == 2 ? 1.f : 2.f;
    return h.rescuer && t > 1.f ? 1.f : t;
}

SaveOrder save_in_trouble(const Mate* m, int n, const Helper& h) {
    const char* const kRevive = "SurvivorBotMovingToReviveFriend";
    const float wait = reaction_time(h);
    // The nearest teammate for whom `test` holds, a human before a bot.
    auto pick = [&](auto test) -> const Mate* {
        const Mate* best = nullptr;
        for (int i = 0; i < n; ++i) {
            const Mate& a = m[i];
            if (!a.alive || !a.reachable || !test(a)) continue;
            if (!best || (a.human != best->human ? a.human : a.dist < best->dist)) best = &a;
        }
        return best;
    };
    if (h.tanks <= 0)
        if (const Mate* a = pick([](const Mate& x) { return x.down && x.witch; })) return {Save::Dispatch, a->id, kRevive};
    auto held = [&](special::Class c, float for_) {
        return pick([&](const Mate& x) { return x.held_by == c && x.held_for >= for_; });
    };
    if (const Mate* a = held(special::Class::Hunter, wait)) return {Save::Dislodge, a->id, "SurvivorBotMoveToSavePouncedFriend"};
    if (const Mate* a = held(special::Class::Smoker, wait))
        return a->hanging ? SaveOrder{Save::Revive, a->id, kRevive} : SaveOrder{Save::Dislodge, a->id, "SurvivorBotMoveToSaveTonguedFriend"};
    if (const Mate* a = held(special::Class::Charger, 0)) return {Save::Dispatch, a->id, "SurvivorBotMoveToSavePummeledFriend"};
    if (const Mate* a = held(special::Class::Jockey, 0)) return {Save::Dislodge, a->id, nullptr};
    auto to_lift = [](const Mate& x) { return x.down && !x.being_revived && x.held_by == special::Class::None; };
    if (h.tanks <= 0)
        if (const Mate* a = pick([&](const Mate& x) { return x.human && to_lift(x); })) return {Save::Revive, a->id, kRevive};
    if (!h.escaping)
        if (const Mate* a = pick([&](const Mate& x) { return !x.human && to_lift(x) && (x.dist < 150.f || x.hurt_ago > 1.5f); }))
            return {Save::Revive, a->id, kRevive};
    return {};
}

SaveOrder rescue_friend(const Mate* m, int n, const Helper& h) {
    const char* const kRevive = "SurvivorBotMovingToReviveFriend";
    const Mate* human = nullptr;
    const Mate* bot = nullptr;
    for (int i = 0; i < n; ++i) {
        const Mate& a = m[i];
        if (!a.alive || !a.reachable || !a.down || a.being_revived || a.held_by != special::Class::None || a.witch) continue;
        const Mate*& slot = a.human ? human : bot;
        if (!slot || a.dist < slot->dist) slot = &a;
    }
    if (human && (human->hurt_ago > 1.5f || h.rescuer)) return {Save::Revive, human->id, kRevive};
    if (bot && !h.escaping && bot->hurt_ago > 1.5f) return {Save::Revive, bot->id, kRevive};
    return {};
}

float reach_of_friend(bool melee, bool held, bool down, bool hanging, float my_height_above) {
    if (melee && held) return 24.f;
    if (down && !held && !hanging && my_height_above >= 12.f) return 24.f;
    return 50.f;
}

HealChoice choose_heal(const Healer& me, const Patient* f, const Tuning& tu) {
    const float mine = me.health + me.temp * tu.temp_health_consider;
    bool safe = me.tanks <= 0 && !me.near_exit && !me.in_combat;
    if (f && !f->in_combat) {
        const float theirs = f->health + f->temp * tu.temp_health_consider;
        if (theirs < 50.f && theirs < mine + tu.toughness_buffer && f->dist < 1000.f) {
            if (theirs < 30.f && safe && me.kit && f->nearest) return {Heal::HealFriend, f->id};
            if ((me.pills || me.adrenaline) && f->pills_slot_free) return {Heal::GivePills, f->id};
        }
    }
    if (me.human_dist > 400.f) safe = false;
    if (mine < 30.f && safe && me.kit) return {Heal::HealSelf, kNobody};
    if (me.health + me.temp < 50.f && (me.pills || (me.adrenaline && me.hurt_ago > 2.f))) return {Heal::TakePills, kNobody};
    return {};
}

}  // namespace sbot

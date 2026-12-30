// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The game's tuning values used by the player rules (task 17, docs/SPEC_player.md).
//
// [Bin]: the default of the named convar in the install's server.dll (read 2026-12-03),
// recorded here as numbers. [Ours]: our choice where the game's rule is not known yet; each is
// listed in the spec as debt. Platform-independent.
#pragma once

namespace tune {

// z_difficulty: Easy, Normal, Hard (Advanced), Impossible (Expert).
enum class Difficulty { Easy, Normal, Hard, Impossible };

inline const char* difficulty_name(Difficulty d) {
    switch (d) {
        case Difficulty::Easy: return "EASY";
        case Difficulty::Normal: return "NORMAL";
        case Difficulty::Hard: return "ADVANCED";
        case Difficulty::Impossible: return "EXPERT";
    }
    return "?";
}

// [Bin] the damage of a common infected's claw hit: 1 times the difficulty's factor (Easy 1,
// Normal 2, Advanced 5, Expert 20), at least 1; on an incapacitated survivor
// z_attack_incapacitated_damage (10) instead. The victim's own factors (from behind,
// incapacitated) are applied by player::take_damage.
// v1.0.6 `base`: a mutation's own number for that 1 (mutation.h).
inline float common_claw_damage(Difficulty d, bool victim_incapacitated, float base = 1.f) {
    if (victim_incapacitated) return 10.f;
    static const float k[4] = {1.f, 2.f, 5.f, 20.f};
    const float amount = base * k[static_cast<int>(d)];
    return amount > 1.f ? amount : 1.f;
}

// v0.56.0 [Bin] z_throttle_hit_interval_<difficulty> ("Minimum time between damaging a
// Survivor from a mob"; easy 0.5, normal 0.33, hard 0.5, expert 1 s): a common's hit on a
// survivor hit by a common less than this ago does nothing (server.dll 0x10311900, each
// survivor's own timer). See player::mob_hit_allowed.
inline float mob_hit_interval(Difficulty d) {
    static const float k[4] = {0.5f, 0.33f, 0.5f, 1.f};
    return k[static_cast<int>(d)];
}

// v0.66.1 [Bin] the Spitter's acid (CInsectSwarm): the health it takes a second at `age` seconds, between
// whole ones in proportion (0x10383050, its table 0x107b4b04); on Easy half of the whole second's number. It
// is a kind of fire: it builds up over its first 2 s and hurts every 0.2 s (0x103856d0).
constexpr float kAcidLife = 7.f, kAcidTick = 0.2f;
inline float acid_dps(float age, Difficulty d) {
    static const float k[9] = {0.f, 5.f, 10.f, 20.f, 30.f, 30.f, 20.f, 7.f, 0.f};
    if (age < 0.f || age >= 8.f) return 0.f;
    const int i = static_cast<int>(age);
    const float whole = d == Difficulty::Easy ? k[i] * 0.5f : k[i];
    return (whole + (k[i + 1] - k[i]) * (age - static_cast<float>(i))) * (age < 2.f ? age * 0.5f : 1.f);
}
// v0.66.1 [Bin] 0x1032a504: what is left of that for a human from whom commons took `dps` health a second over
// the last kCommonWindow seconds (common_dps_window): less, the more they took, but never under 1.
constexpr float kCommonWindow = 10.f;
inline float acid_beside_commons(float amount, float dps, Difficulty d) {
    static const float k[4] = {2.f, 6.f, 10.f, 20.f};
    const float share = dps / k[static_cast<int>(d)];
    if (share <= 0.5f) return amount;
    amount *= share >= 1.f ? 0.35f : 1.f - (share - 0.5f) * 1.3f;  // from all of it down to spit_scaling_min_scale
    return amount < 1.f ? 1.f : amount;
}

// v0.56.0 [Bin] survivor_burn_factor_<difficulty> ("Flame damage multiplier"; easy 0.2, normal
// 0.2, hard 0.4, expert 1): fire damage (burn, not bullet) on a survivor (server.dll 0x10301660).
inline float survivor_burn_factor(Difficulty d) {
    static const float k[4] = {0.2f, 0.2f, 0.4f, 1.f};
    return k[static_cast<int>(d)];
}

// v0.56.1 [Bin] server.dll 0x10405ef6..0x10406034, the infected's damage: a buckshot pellet
// (DMG_BUCKSHOT) from an attacker within z_shotgun_bonus_damage_range (100) of the victim does
// dmg + dmg * (z_shotgun_bonus_damage_multiplier (5) - 1) * (1 - range_to_attacker / 100)^2,
// before the head / non-head factor. It applies to the commons, and to the Witch except in
// realism (base) and in mp_gamemode mutation8 or mutation12.
inline float shotgun_bonus(float range_to_attacker) {
    const float range = 100.f, multiplier = 5.f;
    if (range_to_attacker > range) return 1.f;
    const float t = 1.f - range_to_attacker / range;
    return 1.f + (multiplier - 1.f) * t * t;
}

// [Bin] Damage a survivor's weapon does to a common infected away from the head: times
// z_non_head_damage_factor_<difficulty> (easy 2, normal 1, hard 0.75, expert 0.5) times
// z_non_head_damage_factor_multiplier (1). A head hit (hit group 1) sets the headshot flag,
// which kills a common outright, and skips this factor.
// v0.56.0 [Bin] (server.dll 0x10406052..0x104060ff): with z_use_next_difficulty_damage_factor
// the next difficulty's factor is used (Expert stays Expert). Realism sets that and a
// multiplier of 0.5 ([Data] gamemodes.txt); the callers read both from the mode's convars.
inline float non_head_damage_factor(Difficulty d, bool next_difficulty = false, float multiplier = 1.f) {
    static const float k[4] = {2.f, 1.f, 0.75f, 0.5f};
    int i = static_cast<int>(d) + (next_difficulty ? 1 : 0);
    if (i > 3) i = 3;
    return k[i] * multiplier;
}

struct Survivor {
    float max_health = 100.f;              // [SDK] player default; [Pending] where L4D2 sets it
    int max_incapacitated_count = 2;       // [Bin] survivor_max_incapacitated_count
    float incap_health = 300.f;            // [Bin] survivor_incap_health
    float incap_decay_rate = 3.f;          // [Bin] survivor_incap_decay_rate, once a second
    float incap_hopeless_decay_rate = 12.f;  // v0.65.0 [Bin] ... with nobody left standing, or on a tongue
    float incap_max_fall_damage = 200.f;   // [Bin] survivor_incap_max_fall_damage
    float incap_eye_height = 24.f;         // [Bin] survivor_incapacitated_eye_height
    float incap_roll = 20.f;               // [Bin] survivor_incapacitated_roll, degrees
    float ledge_health = 300.f;            // v0.65.0 [Bin] survivor_ledge_grab_health
    float ledge_check_time = 3.f;          // [Bin] survivor_ledge_grab_ground_check_time
    float ledge_eye_height = 85.f;         // [Bin] survivor_hanging_eye_height
    float rescued_time = 2.f;              // [Bin] nothing but a fall hurts one just lifted or let go by a special
    float revive_health = 30.f;            // [Bin] survivor_revive_health (temporary)
    float temp_decay_rate = 0.27f;         // [Bin] pain_pills_decay_rate, per second
    float limp_health = 40.f;              // [Bin] survivor_limp_health
    // v0.65.0 [Bin] the running speeds as the survivor's own top speed has them (server.dll
    // 0x102c9a30): constants there, except adrenaline's and the last one. (survivor_speed 210,
    // which 0.17 to 0.64 used, isn't read by the movement at all.)
    float speed = 220.f;
    float limp_speed = 150.f;              // below survivor_limp_health (0.17 to 0.64: 85)
    float water_speed = 115.f;             // feet in water, unless the script says WaterSlowsMovement false
    float fading_speed = 85.f;             // [Bin] survivor_fumes_walk_speed: put on its feet, and the temporary health gone
    float adrenaline_speed = 260.f;        // [Bin] adrenaline_run_speed
    float adrenaline_time = 15.f;          // [Bin] adrenaline_duration
    float adrenaline_help = 0.5f;          // [Bin] adrenaline_revive_speedup, adrenaline_backpack_speedup
    float crouch_speed = 75.f;             // [Bin] survivor_crouch_speed
    float walk_speed = 85.f;               // v0.66.0 [Bin] 0x102c9e80: walking, every survivor
    float damage_speed_factor = 0.25f;     // [Bin] survivor_damage_speed_factor
    float damage_speed_recover = 1.f / 3.f;  // v0.65.0 [Bin] (0x102d593b) back to full by this a second, on the ground
    float hit_from_behind_factor = 0.5f;   // [Bin] z_hit_from_behind_factor
    float hit_from_behind_cosine = 0.f;    // [Bin] z_hit_from_behind_cosine
    float hit_incap_factor[4] = {0.1f, 1.f, 1.f, 1.f};  // [Bin] z_hit_incap_factor_easy/normal/hard/expert
    float hit_chainsawer_factor = 0.5f;   // [Bin] z_hit_chainsawer_factor
    float claw_hit_pitch[2] = {-20.f, 20.f};  // [Bin] z_claw_hit_pitch_min/max
    float claw_hit_yaw[2] = {-20.f, 20.f};    // [Bin] z_claw_hit_yaw_min/max
    float screen_fade_alpha = 30.f;        // [Bin] z_damage_screen_fade_alpha (of 255)
    float screen_fade_duration = 0.5f;     // [Bin] z_damage_screen_fade_duration, seconds
    float first_aid_heal_percent = 0.8f;   // [Bin] first_aid_heal_percent
    float pain_pills_health = 50.f;        // [Bin] pain_pills_health_value (pills, later)
};

// [SDK] view punch spring (DecayPunchAngle): velocity damping per second and spring constant.
// [Ours] claw kicks are scaled by punch_scale before entering the spring; with the SDK's own
// factor (20) a 20-degree kick would swing the view about 25 degrees. [Pending] observation.
struct ViewPunch {
    float damping = 9.f;
    float spring = 65.f;
    float punch_scale = 4.f;
};

}  // namespace tune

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
inline float common_claw_damage(Difficulty d, bool victim_incapacitated) {
    if (victim_incapacitated) return 10.f;
    static const float k[4] = {1.f, 2.f, 5.f, 20.f};
    return k[static_cast<int>(d)];
}

// v0.56.0 [Bin] z_throttle_hit_interval_<difficulty> ("Minimum time between damaging a
// Survivor from a mob"; easy 0.5, normal 0.33, hard 0.5, expert 1 s): a common's hit on a
// survivor hit by a common less than this ago does nothing (server.dll 0x10311900, each
// survivor's own timer). See player::mob_hit_allowed.
inline float mob_hit_interval(Difficulty d) {
    static const float k[4] = {0.5f, 0.33f, 0.5f, 1.f};
    return k[static_cast<int>(d)];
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
    float incap_decay_rate = 3.f;          // [Bin] survivor_incap_decay_rate, per second
    float incap_max_fall_damage = 200.f;   // [Bin] survivor_incap_max_fall_damage
    float incap_eye_height = 24.f;         // [Bin] survivor_incapacitated_eye_height
    float incap_roll = 20.f;               // [Bin] survivor_incapacitated_roll, degrees
    float revive_health = 30.f;            // [Bin] survivor_revive_health (temporary)
    float temp_decay_rate = 0.27f;         // [Bin] pain_pills_decay_rate, per second
    float limp_health = 40.f;              // [Bin] survivor_limp_health
    float limp_walk_speed = 85.f;          // [Bin] survivor_limp_walk_speed
    float speed = 210.f;                   // [Bin] survivor_speed
    float crouch_speed = 75.f;             // [Bin] survivor_crouch_speed
    float damage_speed_factor = 0.25f;     // [Bin] survivor_damage_speed_factor
    float damage_slow_time = 0.5f;         // [Ours] how long a hit slows; [Pending]
    float hit_from_behind_factor = 0.5f;   // [Bin] z_hit_from_behind_factor
    float hit_from_behind_cosine = 0.f;    // [Bin] z_hit_from_behind_cosine
    float hit_incap_factor[4] = {0.1f, 1.f, 1.f, 1.f};  // [Bin] z_hit_incap_factor_easy/normal/hard/expert
    float claw_hit_pitch[2] = {-20.f, 20.f};  // [Bin] z_claw_hit_pitch_min/max
    float claw_hit_yaw[2] = {-20.f, 20.f};    // [Bin] z_claw_hit_yaw_min/max
    float screen_fade_alpha = 30.f;        // [Bin] z_damage_screen_fade_alpha (of 255)
    float screen_fade_duration = 0.5f;     // [Bin] z_damage_screen_fade_duration, seconds
    float first_aid_heal_percent = 0.8f;   // [Bin] first_aid_heal_percent (health kits, later)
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

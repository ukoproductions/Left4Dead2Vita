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

// [Bin] Damage a survivor's weapon does to a common infected away from the head: times
// z_non_head_damage_factor_<difficulty> (easy 2, normal 1, hard 0.75, expert 0.5) times
// z_non_head_damage_factor_multiplier (1). A head hit (hit group 1) sets the headshot flag,
// which kills a common outright, and skips this factor.
inline float non_head_damage_factor(Difficulty d) {
    static const float k[4] = {2.f, 1.f, 0.75f, 0.5f};
    return k[static_cast<int>(d)] * 1.f;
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

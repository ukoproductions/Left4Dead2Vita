// The AI Director's pacing for the common infected: how tense the survivor is, when to build
// up the threat, hold it at its peak, back off, and let the survivor relax, and when a mob comes.
//
// Sources:
// - [Bin] every numeric default below is the game's own cvar default, read from server.dll as
//   data (name = cvar).
// - [Obs] the shape is the documented L4D director: survivor intensity rises with damage,
//   incapacitation and infected dying close by, and decays when no threat is near. Pacing
//   cycles BUILD_UP -> SUSTAIN_PEAK -> PEAK_FADE -> RELAX. Mobs come on a timer during
//   build-up, mostly from behind. Wanderers populate the map except while relaxing tense.
// - [Ours] the exact intensity increments and the reading of a few cvars, noted where used.
//
// Platform-independent and host-tested; the app turns its orders into spawns
// (InfectedCrowd::spawn_mob / spawn_away). Specials, bosses, panic events and finales are not here.
#pragma once

#include <stdint.h>

namespace director {

struct Tuning {
    // Intensity.
    float intensity_threshold = 0.9f;        // director_intensity_threshold: a peak
    float relax_threshold = 0.9f;            // director_intensity_relax_threshold
    float relax_allow_wanderers[4] = {0.3f, 0.3f, 0.5f, 0.8f};  // ..._allow_wanderers_threshold (easy, normal; _hard, _expert)
    float intensity_decay_time = 30.f;       // intensity_decay_time: seconds from 1 to 0
    float intensity_factor = 0.25f;          // intensity_factor
    float enemy_death_near_range = 150.f;    // intensity_enemy_death_near_range
    float enemy_death_far_range = 500.f;     // intensity_enemy_death_far_range
    float decay_threat_range = 750.f;        // survivor_intensity_decay_threat_range
    float recent_enemy_duration = 5.f;       // survivor_intensity_recent_enemy_duration
    // Pacing.
    float build_up_min_interval = 15.f;      // director_build_up_min_interval
    float sustain_peak_min = 3.f, sustain_peak_max = 5.f;   // director_sustain_peak_min/max_time
    float relax_min = 30.f, relax_max = 45.f;               // director_relax_min/max_interval
    float relax_max_flow_travel = 3000.f;    // director_relax_max_flow_travel
    // Mobs (index: easy, normal, hard, expert).
    float mob_min_interval[4] = {120.f, 90.f, 90.f, 90.f};    // z_mob_spawn_min_interval_*
    float mob_max_interval[4] = {240.f, 180.f, 180.f, 180.f}; // z_mob_spawn_max_interval_*
    int mob_min_size = 10, mob_max_size = 30;                 // z_mob_spawn_min/max_size
    float mob_recharge_rate = 0.0025f;       // z_mob_recharge_rate (per second; [Ours] reading)
    int mobs_behind_chance = 75;             // z_spawn_mobs_behind_chance (percent)
    // Where and how many.
    float spawn_range = 1500.f;              // z_spawn_range
    float safety_range = 550.f;              // z_spawn_safety_range: never closer
    float discard_range = 2500.f;            // z_discard_range: out-of-sight infected removed beyond
    int common_limit = 30;                   // z_common_limit
    int background_limit = 20;               // z_background_limit: wanderers
};

enum class Phase : uint8_t { BuildUp, SustainPeak, PeakFade, Relax };
const char* phase_name(Phase p);

// What happened to the survivor this step.
struct Events {
    float damage = 0;           // health lost
    bool incapacitated = false; // went down this step
    // Infected killed this step, by distance from the survivor.
    float kill_dist[32];
    int kills = 0;
    bool threat_near = false;   // a living infected is chasing or attacking within decay_threat_range
    float flow = -1;            // the survivor's flow (nav distance from the start), -1 unknown
};

// What the app should do this step.
struct Orders {
    int mob = 0;                // spawn a mob of this many (0: none); they rush the survivor
    bool mob_behind = true;     // from behind (lower flow) or ahead
    int wanderers = 0;          // keep this many wandering infected around (0: none now)
};

class Director {
public:
    // difficulty: 0 easy .. 3 expert. seed: random state.
    void start(int difficulty, uint32_t seed);
    Orders update(float dt, const Events& ev, int living_commons);

    float intensity() const { return intensity_; }
    Phase phase() const { return phase_; }
    float phase_time() const { return phase_t_; }
    float mob_timer() const { return mob_timer_; }
    float mob_charge() const { return mob_charge_; }
    Tuning tune;

private:
    float rand01();
    float rand_range(float a, float b) { return a + (b - a) * rand01(); }
    void enter(Phase p);
    int difficulty_ = 1;
    uint32_t rng_ = 0x9E3779B9u;
    float intensity_ = 0;
    float since_threat_ = 1e9f;
    Phase phase_ = Phase::BuildUp;
    float phase_t_ = 0, phase_len_ = 0;
    float relax_flow_ = -1;
    float flow_ = -1;
    float mob_timer_ = 0;
    float mob_charge_ = 0;
};

}  // namespace director

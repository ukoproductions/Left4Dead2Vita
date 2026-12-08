#include "director.h"

namespace director {

const char* phase_name(Phase p) {
    switch (p) {
        case Phase::BuildUp: return "BUILD_UP";
        case Phase::SustainPeak: return "SUSTAIN_PEAK";
        case Phase::PeakFade: return "PEAK_FADE";
        case Phase::Relax: return "RELAX";
    }
    return "?";
}

float Director::rand01() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return static_cast<float>(rng_ >> 8) / 16777216.f;
}

void Director::start(int difficulty, uint32_t seed) {
    difficulty_ = difficulty < 0 ? 0 : difficulty > 3 ? 3 : difficulty;
    rng_ = seed ? seed : 0x9E3779B9u;
    intensity_ = 0;
    since_threat_ = 1e9f;
    flow_ = relax_flow_ = -1;
    mob_charge_ = 0;
    // [Obs] a chapter opens calm: the survivors leave the saferoom into a relax period.
    enter(Phase::Relax);
    mob_timer_ = rand_range(tune.mob_min_interval[difficulty_], tune.mob_max_interval[difficulty_]);
}

void Director::enter(Phase p) {
    phase_ = p;
    phase_t_ = 0;
    phase_len_ = 0;
    if (p == Phase::SustainPeak) phase_len_ = rand_range(tune.sustain_peak_min, tune.sustain_peak_max);
    if (p == Phase::Relax) {
        phase_len_ = rand_range(tune.relax_min, tune.relax_max);
        relax_flow_ = flow_;
    }
}

Orders Director::update(float dt, const Events& ev, int living_commons) {
    Orders o;
    if (dt <= 0) return o;
    if (ev.flow >= 0) flow_ = ev.flow;
    if (phase_ == Phase::Relax && relax_flow_ < 0) relax_flow_ = flow_;  // the first known flow of this relax

    // Intensity. [Ours] increments: damage adds intensity_factor per 25 health lost; going down
    // is the most there is; a kill adds a fifth of intensity_factor within the near range,
    // falling to nothing at the far range.
    float add = ev.damage * tune.intensity_factor / 25.f;
    for (int i = 0; i < ev.kills && i < 32; ++i) {
        const float d = ev.kill_dist[i];
        if (d >= tune.enemy_death_far_range) continue;
        float k = 1.f;
        if (d > tune.enemy_death_near_range)
            k = 1.f - (d - tune.enemy_death_near_range) / (tune.enemy_death_far_range - tune.enemy_death_near_range);
        add += tune.intensity_factor * 0.2f * k;
    }
    intensity_ += add;
    if (ev.incapacitated) intensity_ = 1.f;
    if (intensity_ > 1.f) intensity_ = 1.f;
    // Decay only once no threat has been near for recent_enemy_duration ([Bin] names).
    since_threat_ = ev.threat_near ? 0.f : since_threat_ + dt;
    if (since_threat_ >= tune.recent_enemy_duration && tune.intensity_decay_time > 0) {
        intensity_ -= dt / tune.intensity_decay_time;
        if (intensity_ < 0) intensity_ = 0;
    }

    // Pacing.
    phase_t_ += dt;
    switch (phase_) {
        case Phase::BuildUp:
            // [Ours] reading of director_build_up_min_interval: a peak counts after that long.
            if (intensity_ >= tune.intensity_threshold && phase_t_ >= tune.build_up_min_interval) enter(Phase::SustainPeak);
            break;
        case Phase::SustainPeak:
            if (phase_t_ >= phase_len_) enter(Phase::PeakFade);
            break;
        case Phase::PeakFade:
            // Back off until the fighting is over and the survivor has calmed below the relax threshold.
            if (!ev.threat_near && intensity_ < tune.relax_threshold) enter(Phase::Relax);
            break;
        case Phase::Relax: {
            const bool travelled = relax_flow_ >= 0 && flow_ >= 0 && flow_ - relax_flow_ > tune.relax_max_flow_travel;
            if (phase_t_ >= phase_len_ || travelled) enter(Phase::BuildUp);
            break;
        }
    }

    // Mobs: the timer runs always; a mob comes when it is up during build-up. Its size grows
    // with the recharge since the last one.
    mob_charge_ += tune.mob_recharge_rate * dt;
    if (mob_charge_ > 1.f) mob_charge_ = 1.f;
    mob_timer_ -= dt;
    if (mob_timer_ <= 0 && phase_ == Phase::BuildUp) {
        int size = tune.mob_min_size + static_cast<int>((tune.mob_max_size - tune.mob_min_size) * mob_charge_ + 0.5f);
        const int room = tune.common_limit - living_commons;
        if (size > room) size = room;
        if (size > 0) {
            o.mob = size;
            o.mob_behind = rand01() * 100.f < static_cast<float>(tune.mobs_behind_chance);
            mob_charge_ = 0;
        }
        mob_timer_ = rand_range(tune.mob_min_interval[difficulty_], tune.mob_max_interval[difficulty_]);
    }

    // Wanderers: none while the peak fades; while relaxing only once the survivor is calm enough.
    bool wanderers = phase_ == Phase::BuildUp || phase_ == Phase::SustainPeak;
    if (phase_ == Phase::Relax) wanderers = intensity_ < tune.relax_allow_wanderers[difficulty_];
    if (wanderers) o.wanderers = tune.background_limit;
    return o;
}

}  // namespace director

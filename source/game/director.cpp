#include "director.h"

#include <ctype.h>
#include <string.h>

namespace director {

const char* panic_stage_name(PanicStage s) {
    switch (s) {
        case PanicStage::None: return "STAGE_NONE";
        case PanicStage::MegaMob: return "STAGE_MEGA_MOB";
        case PanicStage::WaitForCombatToEnd: return "STAGE_WAIT_FOR_COMBAT_TO_END";
        case PanicStage::Pause: return "STAGE_PAUSE";
    }
    return "?";
}

const char* finale_stage_name(FinaleStage s) {
    switch (s) {
        case FinaleStage::None: return "NONE";
        case FinaleStage::HordeAttack1: return "FINALE_HORDE_ATTACK_1";
        case FinaleStage::HalftimeBoss: return "FINALE_HALFTIME_BOSS";
        case FinaleStage::HordeAttack2: return "FINALE_HORDE_ATTACK_2";
        case FinaleStage::FinalBoss: return "FINALE_FINAL_BOSS";
        case FinaleStage::HordeEscape: return "FINALE_HORDE_ESCAPE";
        case FinaleStage::Gauntlet: return "FINALE_GAUNTLET_HORDE";
        case FinaleStage::Scavenge: return "FINALE_SCAVENGE";
        case FinaleStage::Won: return "FINALE_WON";
        case FinaleStage::CustomPanic: return "FINALE_CUSTOM_PANIC";
        case FinaleStage::CustomTank: return "FINALE_CUSTOM_TANK";
        case FinaleStage::CustomDelay: return "FINALE_CUSTOM_DELAY";
        case FinaleStage::CustomScripted: return "FINALE_CUSTOM_SCRIPTED";
    }
    return "?";
}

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
    base_.clear();
    base_.apply(base_options());
    stage_opts_.clear();
    finale_opts_.clear();
    local_opts_.clear();
    local_ = finale_def_ = custom_ = nullptr;
    custom_finale_ = false;
    gas_touched_ = gas_poured_ = delay_top_ = delay_poured_ = 0;
    stages_.clear();
    stage_ = -1;
    stage_t_ = stage_len_ = 0;
    stage_end_asked_ = false;
    fires_.clear();
    out_ = 0;
    panic_ = PanicStage::None;
    waves_left_ = horde_left_ = mob_left_ = pending_horde_ = 0;
    mob_retry_t_ = 0;
    panic_t_ = pause_len_ = batch_t_ = 0;
    finale_ = FinaleStage::None;
    finale_delay_ = -1;
    boss_on_[0] = boss_on_[1] = false;
    tanks_left_ = tanks_alive_ = 0;
    boss_stage_wait_ = false;
    boss_retry_t_ = 0;
    warning_ = false;
    speed_avg_ = 0;
    gen_presses_ = 1;
    gen_queued_ = gen_last_vo_stage_ = 0;
    gen_pending_ = true;
    special_rng_ = seed ^ 0x2545F491u;
    special_rng_ = special_rng_ * 1664525u + 1013904223u;
    special_initial_ = tune.special_initial_min + (tune.special_initial_max - tune.special_initial_min) * static_cast<float>(special_rng_ >> 8) / 16777216.f;
    for (float& w : class_wait_) w = 0;
    for (float& t : slot_t_) t = 0;
    lost_t_ = 0;
    special_gap_t_ = 0;
    // [Obs] a chapter opens calm: the survivors leave the saferoom into a relax period.
    enter(Phase::Relax);
    mob_timer_ = rand_range(tune.mob_min_interval[difficulty_], tune.mob_max_interval[difficulty_]);
}

// v0.50 special infected. [Bin] once the survivors leave the start area, the first comes after
// director_special_initial_spawn_delay_min..max; at most z_minion_limit live at once (the
// scripts' MaxSpecials), each class up to its z_<class>_limit (<Class>Limit); a class comes
// back director_special_respawn_interval (SpecialRespawnInterval) after its last one died.
// v0.50.1 [Bin] a special takes a free slot whose countdown is over; its death restarts that
// slot's countdown (SpecialRespawnInterval), so after a fight the next ones wait.
// [Ours] not while relaxing; at most max_dominators pinning classes at once (your brief); the
// class picked at random among those allowed, ones with none alive first.
void Director::step_specials(float dt, const Events& ev, Orders* o) {
    const float respawn = option(kSpecialRespawnInterval, tune.special_respawn);
    const int max = static_cast<int>(option(kMaxSpecials, static_cast<float>(tune.max_specials)));
    int slots = max < 3 ? 3 : max;  // [Bin] never fewer than 3 slots
    if (slots > kMaxSlots) slots = kMaxSlots;
    int alive = 0, dominators = 0, died = 0;
    for (int c = 1; c < special::kSpecialEnd; ++c) {
        if (ev.specials_died[c] > 0) class_wait_[c] = respawn;
        else if (class_wait_[c] > 0) class_wait_[c] -= dt;
        alive += ev.specials_alive[c];
        died += ev.specials_died[c];
        if (special::dominator(static_cast<special::Class>(c))) dominators += ev.specials_alive[c];
    }
    // A death frees one held slot, which then waits the respawn interval.
    for (int i = 0; i < slots && died > 0; ++i)
        if (slot_t_[i] >= kSlotHeld) {
            slot_t_[i] = respawn;
            --died;
        }
    int held = 0;
    for (int i = 0; i < slots; ++i) {
        if (slot_t_[i] >= kSlotHeld) ++held;
        else if (slot_t_[i] > 0) slot_t_[i] -= dt;
    }
    // Specials placed by other means (scripts) or lost without a death report: free their slots.
    // (after 1 s, so a special placed this step and not yet counted alive keeps its slot).
    lost_t_ = held > alive ? lost_t_ + dt : 0.f;
    for (int i = 0; i < slots && held > alive && lost_t_ > 1.f; ++i)
        if (slot_t_[i] >= kSlotHeld) {
            slot_t_[i] = respawn;
            --held;
        }
    if (ev.in_start_area) return;
    if (special_initial_ > 0) {
        special_initial_ -= dt;
        return;
    }
    if ((special_gap_t_ -= dt) > 0) return;
    if (phase_ == Phase::Relax && finale_ == FinaleStage::None && panic_ == PanicStage::None) return;
    if (alive >= max) return;
    int free_slot = -1;
    for (int i = 0; i < slots && free_slot < 0; ++i)
        if (slot_t_[i] <= 0) free_slot = i;
    if (free_slot < 0) return;  // every slot held or still counting down
    static const Key limit_key[special::kSpecialEnd] = {kMaxSpecials, kSmokerLimit, kBoomerLimit, kHunterLimit,
                                                        kSpitterLimit, kJockeyLimit, kChargerLimit};
    special::Class pick[special::kClassCount];
    int n = 0;
    for (int pass = 0; pass < 2 && n == 0; ++pass)
        for (int c = 1; c < special::kSpecialEnd; ++c) {
            const special::Class cls = static_cast<special::Class>(c);
            const int lim = static_cast<int>(option(limit_key[c], static_cast<float>(tune.class_limit)));
            if (ev.specials_alive[c] >= lim || class_wait_[c] > 0) continue;
            if (special::dominator(cls) && dominators >= tune.max_dominators) continue;
            if (pass == 0 && ev.specials_alive[c] > 0) continue;  // none alive first
            pick[n++] = cls;
        }
    if (n == 0) return;
    special_rng_ = special_rng_ * 1664525u + 1013904223u;
    int k = static_cast<int>(static_cast<float>(special_rng_ >> 8) / 16777216.f * static_cast<float>(n));
    if (k >= n) k = n - 1;
    o->special = pick[k];
}

void Director::vomit_mob() {
    int size = static_cast<int>(option(kMobMaxSize, static_cast<float>(tune.mob_max_size)));
    if (size > tune.vita_common_cap) size = tune.vita_common_cap;
    if (size <= 0) return;
    mob_left_ += size;
    special_rng_ = special_rng_ * 1664525u + 1013904223u;
    mob_behind_ = (special_rng_ >> 31) != 0;
    mob_retry_t_ = 0;
}

void Director::special_placed(special::Class c, bool ok) {
    special_gap_t_ = ok ? tune.special_gap : 0.5f;  // [Ours] no room: look again shortly
    if (ok)
        for (float& t : slot_t_)
            if (t <= 0) {
                t = kSlotHeld;
                break;
            }
    (void)c;
}

void Director::set_script_options(const Options* local, const Options* map) {
    has_vm_local_ = local != nullptr;
    if (local) vm_local_ = *local;
    if (map) vm_map_ = *map;
    else vm_map_.clear();
}

float Director::option(Key k, float def) const {
    // [Bin]/[SDK] the director asks LocalScript, then MapScript, then DirectorScript
    // (director_base) for each option.
    if (has_vm_local_) {
        if (vm_local_.has(k)) return vm_local_.get(k, def);
    } else if (local_opts_.has(k)) return local_opts_.get(k, def);
    if (finale_opts_.has(k)) return finale_opts_.get(k, def);
    if (stage_opts_.has(k)) return stage_opts_.get(k, def);
    if (vm_map_.has(k)) return vm_map_.get(k, def);
    if (finale_opts_.has(k)) return finale_opts_.get(k, def);
    if (stage_opts_.has(k)) return stage_opts_.get(k, def);
    return base_.get(k, def);
}

int Director::common_limit() const {
    int limit = static_cast<int>(option(kCommonLimit, static_cast<float>(tune.common_limit)));
    if (finale_ == FinaleStage::HordeEscape) {
        const float e = option(kHordeEscapeCommonLimit, -1.f);
        if (e >= 0) limit = static_cast<int>(e);
    }
    return limit < tune.vita_common_cap ? limit : tune.vita_common_cap;
}

void Director::enter(Phase p) {
    phase_ = p;
    phase_t_ = 0;
    phase_len_ = 0;
    if (p == Phase::SustainPeak)
        phase_len_ = rand_range(option(kSustainPeakMinTime, tune.sustain_peak_min), option(kSustainPeakMaxTime, tune.sustain_peak_max));
    if (p == Phase::Relax) {
        phase_len_ = rand_range(option(kRelaxMinInterval, tune.relax_min), option(kRelaxMaxInterval, tune.relax_max));
        relax_flow_ = flow_;
    }
}

Orders Director::update(float dt, const Events& ev, int living_commons) {
    Orders o;
    if (dt <= 0) return o;
    if (ev.flow >= 0) flow_ = ev.flow;
    if (phase_ == Phase::Relax && relax_flow_ < 0) relax_flow_ = flow_;  // the first known flow of this relax
    // [Ours] "averaged survivor speed": about the last second.
    speed_avg_ += (ev.speed - speed_avg_) * (dt < 1.f ? dt : 1.f);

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

    // Pacing (the scripts' SustainPeak*, IntensityRelaxThreshold, Relax* over the cvars). It
    // starts once the survivor leaves the starting safe area.
    if (!ev.in_start_area) phase_t_ += dt;
    switch (ev.in_start_area ? Phase::Relax : phase_) {
        case Phase::BuildUp:
            // [Ours] reading of director_build_up_min_interval: a peak counts after that long.
            if (intensity_ >= tune.intensity_threshold && phase_t_ >= tune.build_up_min_interval) enter(Phase::SustainPeak);
            break;
        case Phase::SustainPeak:
            if (phase_t_ >= phase_len_) enter(Phase::PeakFade);
            break;
        case Phase::PeakFade:
            // Back off until the fighting is over and the survivor has calmed below the relax threshold.
            if (!ev.threat_near && intensity_ < option(kIntensityRelaxThreshold, tune.relax_threshold)) enter(Phase::Relax);
            break;
        case Phase::Relax: {
            if (ev.in_start_area) break;
            const bool travelled =
                relax_flow_ >= 0 && flow_ >= 0 && flow_ - relax_flow_ > option(kRelaxMaxFlowTravel, tune.relax_max_flow_travel);
            if (phase_t_ >= phase_len_ || travelled) enter(Phase::BuildUp);
            break;
        }
    }

    // Map events (panic waves, scripts, finales).
    since_threat_for_events_ = since_threat_;
    tanks_alive_ = ev.specials_alive[static_cast<int>(special::Class::Tank)];
    step_scripts(dt, living_commons);
    step_events(dt, living_commons);
    step_bosses(dt, ev, &o);
    o.horde = pending_horde_;
    o.horde_behind = pending_horde_behind_;
    pending_horde_ = 0;
    const bool horde_on = panic_ != PanicStage::None;

    // Mobs: the timer runs always; a mob comes when it is up during build-up (with
    // PanicForever in every phase, but for relax with PausePanicWhenRelaxing; [Ours] reading).
    // Its size is MobSpawnSize, or grows from MobMinSize to MobMaxSize with the recharge since
    // the last one. [Ours] not while a panic wave runs.
    if (!ev.in_start_area) {
        mob_charge_ += option(kMobRechargeRate, tune.mob_recharge_rate) * dt;
        if (mob_charge_ > 1.f) mob_charge_ = 1.f;
        mob_timer_ -= dt;
    }
    const bool forever = option(kPanicForever, 0) != 0;
    const bool mob_phase =
        phase_ == Phase::BuildUp || (forever && !(phase_ == Phase::Relax && option(kPausePanicWhenRelaxing, 0) != 0));
    if (mob_timer_ <= 0 && mob_phase && !horde_on) {
        int size;
        if (option(kMobSpawnSize, -1.f) >= 0) {
            size = static_cast<int>(option(kMobSpawnSize, 0));
        } else {
            const float lo = option(kMobMinSize, static_cast<float>(tune.mob_min_size));
            const float hi = option(kMobMaxSize, static_cast<float>(tune.mob_max_size));
            size = static_cast<int>(lo + (hi - lo) * mob_charge_ + 0.5f);
        }
        if (size > tune.vita_common_cap) size = tune.vita_common_cap;  // [Ours, Vita]
        if (size > 0) {
            mob_left_ += size;
            const int dir = static_cast<int>(option(kPreferredMobDirection, kSpawnNoPreference));
            if (dir == kSpawnBehind) mob_behind_ = true;
            else if (dir == kSpawnInFront) mob_behind_ = false;
            else if (dir == kSpawnAnywhere) mob_behind_ = rand01() < 0.5f;
            else mob_behind_ = rand01() * 100.f < static_cast<float>(tune.mobs_behind_chance);
            mob_charge_ = 0;
            mob_retry_t_ = 0;
        }
        mob_timer_ = rand_range(option(kMobSpawnMinTime, tune.mob_min_interval[difficulty_]),
                                option(kMobSpawnMaxTime, tune.mob_max_interval[difficulty_]));
    }
    if (mob_left_ > 0) {
        mob_retry_t_ -= dt;
        if (mob_retry_t_ <= 0) {
            mob_retry_t_ = tune.horde_batch_interval;
            o.mob = mob_left_;
            o.mob_behind = mob_behind_;
        }
    }

    // Wanderers: none while the peak fades; while relaxing only once the survivor is calm
    // enough; always with AlwaysAllowWanderers. [Ours] none while a panic wave takes the slots.
    bool wanderers = phase_ == Phase::BuildUp || phase_ == Phase::SustainPeak;
    if (phase_ == Phase::Relax) wanderers = intensity_ < tune.relax_allow_wanderers[difficulty_];
    if (option(kAlwaysAllowWanderers, 0) != 0) wanderers = true;
    if (horde_on) wanderers = false;
    if (wanderers) o.wanderers = tune.background_limit;

    step_specials(dt, ev, &o);
    o.common_limit = common_limit();
    o.spawn_range = option(kZombieSpawnRange, tune.spawn_range);
    o.reserved_wanderers = static_cast<int>(option(kNumReservedWanderers, 0));
    o.mega_mob_warning = warning_;
    warning_ = false;
    o.out = out_;
    out_ = 0;
    return o;
}

void Director::clamp_mob_timer() {
    // [Ours] new options take effect now: a mob timer running longer than the new
    // MobSpawnMaxTime is cut to it.
    const float hi = option(kMobSpawnMaxTime, tune.mob_max_interval[difficulty_]);
    if (mob_timer_ > hi) mob_timer_ = hi;
}

void Director::mob_placed(int n) {
    mob_left_ -= n;
    if (mob_left_ < 0) mob_left_ = 0;
    // MobMaxPending: what could not be placed waits, up to this many. [Ours] none waits when
    // no script sets it (c3m1_barge's 0 reads as "none").
    const int cap = static_cast<int>(option(kMobMaxPending, 0));
    if (mob_left_ > cap) mob_left_ = cap < 0 ? 0 : cap;
}

// ---- map events -------------------------------------------------------------------------

void Director::start_panic(int waves) {
    panic_ = PanicStage::MegaMob;
    waves_left_ = waves;
    horde_left_ = static_cast<int>(option(kMegaMobSize, static_cast<float>(tune.mega_mob_size)));
    panic_t_ = 0;
    batch_t_ = 0;
}

void Director::panic_event(bool forced) {
    if (finale_ != FinaleStage::None) return;  // [Ours] the finale runs its own waves
    if ((panic_ != PanicStage::None || custom_) && !forced) return;  // one at a time; ForcePanicEvent restarts
    start_panic(1);
}

void Director::load(const ScriptDef* s, Options* layer) {
    layer->clear();
    layer->apply(s->options);
    clamp_mob_timer();
    if (s->reset_mob_timer) mob_timer_ = 0;  // Director.ResetMobTimer(): a mob as soon as building up
    if (s->mega_mob_warning) warning_ = true;
    fires_.insert(fires_.end(), s->fires.begin(), s->fires.end());
}

void Director::scripted_panic(const char* name) {
    if (finale_ != FinaleStage::None) return;
    const ScriptDef* s = find_script(name);
    if (s && !s->stages.empty()) start_custom(s, false);
    else panic_event(false);  // [Ours] a script with no stages: a plain panic event
}

bool Director::begin_script(const char* name) {
    const ScriptDef* s = find_script(name);
    end_script();
    if (!s) return false;  // the game loads nothing for a name with no script
    local_ = s;
    load(s, &local_opts_);
    if (s->code == kCodeScavengeDelay) delay_top_ = delay_poured_ = 0;  // [Data] c1m4_delay: "reset"
    return true;
}

void Director::end_script() {
    has_vm_local_ = false;
    local_ = nullptr;
    local_opts_.clear();
}

void Director::finale_start(int type) {
    if (finale_ != FinaleStage::None) return;
    panic_ = PanicStage::None;
    horde_left_ = 0;
    finale_delay_ = -1;
    finale_def_ = finale_override_ ? finale_override_ : finale_script(map_.c_str(), type);
    if (finale_def_) load(finale_def_, &finale_opts_);
    if (type == 1) {
        finale_ = FinaleStage::Gauntlet;  // director_gauntlet: mobs forever (PanicForever)
    } else if (finale_def_ && !finale_def_->stages.empty()) {
        start_custom(finale_def_, true);
    } else if (type == 4) {
        finale_ = FinaleStage::Scavenge;
        start_panic(-1);
    } else {
        finale_ = FinaleStage::HordeAttack1;
        start_panic(tune.finale_panic_waves);
    }
}

void Director::start_custom(const ScriptDef* s, bool finale) {
    custom_ = s;
    custom_finale_ = finale;
    stages_ = difficulty_ >= 2 && !s->stages_hard.empty() ? s->stages_hard : s->stages;
    for (size_t i = 0; i + 1 < stages_.size(); ++i)
        if (stages_[i].coin_swap && rand01() < 0.5f) {
            const Stage t = stages_[i];
            stages_[i] = stages_[i + 1];
            stages_[i + 1] = t;
            ++i;
        }
    begin_stage(0);
}

void Director::begin_stage(int i) {
    stage_ = i;
    stage_t_ = stage_len_ = 0;
    stage_end_asked_ = false;
    gen_pending_ = false;
    const int n = static_cast<int>(stages_.size());
    if (i >= n) {
        if (custom_finale_) {
            start_escape();
        } else {
            custom_ = nullptr;
            stage_ = -1;
            out_ |= kPanicEventFinished;
            enter(Phase::PeakFade);  // [Ours] back off after the event
        }
        return;
    }
    const int num = i + 1;
    if (on_stage) on_stage(num, static_cast<int>(stages_[static_cast<size_t>(i)].type));
    for (const StageFire& f : custom_->stage_fires)
        if (f.stage == num || (f.stage == 0 && num == n)) fires_.push_back(f.fire);
    const Stage& st = stages_[static_cast<size_t>(i)];
    if (custom_->stage_options) {
        // [Data] OnBeginCustomFinaleStage: the first stage's set, else the panic or tank set;
        // a panic's MegaMobSize is random in [MegaMobMinSize, MegaMobMaxSize).
        stage_opts_.clear();
        if (i == 0) stage_opts_.apply(custom_->first_stage);
        else if (st.type == StageType::Panic) stage_opts_.apply(custom_->panic_stage);
        else if (st.type == StageType::Tank) stage_opts_.apply(custom_->tank_stage);
        if (i != 0 && st.type == StageType::Panic && custom_->mega_max > custom_->mega_min)
            stage_opts_.set(kMegaMobSize, static_cast<float>(custom_->mega_min + static_cast<int>(rand01() * (custom_->mega_max - custom_->mega_min))));
        clamp_mob_timer();
        if (custom_->reset_mob_timer) mob_timer_ = 0;
    }
    if (custom_finale_) {
        static const FinaleStage kStage[] = {FinaleStage::CustomPanic, FinaleStage::CustomTank, FinaleStage::CustomDelay,
                                             FinaleStage::CustomScripted};
        finale_ = kStage[static_cast<int>(st.type)];
    }
    switch (st.type) {
        case StageType::Panic:
            start_panic(st.value >= 1 ? static_cast<int>(st.value) : 1);
            break;
        case StageType::Tank:
            // v0.51 [Data] the stage's value is how many Tanks ([Ours] at least one); it ends
            // when they are all dead.
            tanks_left_ = st.value >= 1 ? static_cast<int>(st.value) : 1;
            break;
        case StageType::Delay:
            stage_len_ = st.value_max > st.value ? rand_range(st.value, st.value_max) : st.value;
            // [Ours] reading: the finale pauses between stages (FinalePause; the maps that
            // listen for it are the ones with delay stages).
            if (custom_finale_) out_ |= kFinalePause;
            break;
        case StageType::Scripted:
            if (*st.script) begin_script(st.script);
            break;
    }
}

void Director::end_stage() {
    if (!custom_ || stage_ < 0 || stage_ >= static_cast<int>(stages_.size())) return;
    const Stage& st = stages_[static_cast<size_t>(stage_)];
    if (st.type == StageType::Panic) {
        panic_ = PanicStage::None;
        horde_left_ = 0;
    }
    if (st.type == StageType::Scripted && *st.script && local_ == find_script(st.script)) end_script();
    out_ |= kCustomPanicStageFinished;  // [Data] c2m5 counts its stages with it
    begin_stage(stage_ + 1);
}

void Director::start_escape() {
    custom_ = nullptr;
    stage_ = -1;
    stage_opts_.clear();
    finale_ = FinaleStage::HordeEscape;
    out_ |= kFinaleEscapeStarted;
    start_panic(-1);  // the horde keeps coming until the rescue leaves
}

void Director::advance_finale() {
    if (custom_ && custom_finale_) {
        end_stage();
    } else if (finale_delay_ > 0) {
        finale_delay_ = 1e-4f;
    }
}

void Director::end_custom_stage() {
    if (custom_ && stage_ >= 0 && stage_ < static_cast<int>(stages_.size()) &&
        stages_[static_cast<size_t>(stage_)].type == StageType::Scripted)
        stage_end_asked_ = true;
}

void Director::gauntlet_stop() {
    if (finale_ != FinaleStage::Gauntlet) return;
    panic_ = PanicStage::None;
    horde_left_ = 0;
    finale_ = FinaleStage::FinalBoss;  // v0.51: its Tank, then the escape
    finale_delay_ = -1;
    tanks_left_ = 1;
    boss_stage_wait_ = true;
}

void Director::escape_finished() {
    if (finale_ == FinaleStage::None || finale_ == FinaleStage::Won) return;
    finale_ = FinaleStage::Won;
    custom_ = nullptr;
    stage_ = -1;
    panic_ = PanicStage::None;
    horde_left_ = mob_left_ = 0;
    out_ |= kEscapeVehicleLeaving | kFinaleWon;
}

void Director::horde_placed(int n) {
    horde_left_ -= n;
    if (horde_left_ < 0) horde_left_ = 0;
}

bool Director::script_call(const char* code) {
    // The function's name: what comes before "(", after the last ".".
    std::string c = code ? code : "";
    const size_t paren = c.find('(');
    if (paren != std::string::npos) c.resize(paren);
    const size_t dot = c.rfind('.');
    if (dot != std::string::npos) c = c.substr(dot + 1);
    while (!c.empty() && c.back() == ' ') c.pop_back();
    while (!c.empty() && c.front() == ' ') c.erase(0, 1);
    const bool delay = local_ && local_->code == kCodeScavengeDelay;
    if (c == "EndDelay") {
        if (!delay) return true;  // [Data] a no-op outside a delay
        fires_.push_back({"timer_delay_end", "Disable", "", 0});
        fires_.push_back({"timer_delay_end", "ResetTimer", "", 0});
        fires_.push_back({"timer_delay_abort", "Disable", "", 0});
        fires_.push_back({"timer_delay_abort", "ResetTimer", "", 0});
        end_custom_stage();
        return true;
    }
    if (c == "AbortDelay") {
        if (delay) fires_.push_back({"timer_delay_abort", "enable", "", 0});
        return true;
    }
    if (c == "GeneratorButtonPressed") {
        if (finale_def_ && finale_def_->code == kCodeGenerator && finale_ != FinaleStage::None) {
            generator_pressed();
            return true;
        }
        if (local_ && local_->code == kCodeGeneratorStart) {
            end_script();
            fires_.push_back({"generator_start_model", "Enable", "", 0});
            fires_.push_back({"generator_start_model", "ForceFinaleStart", "", 0});
            fires_.push_back({"generator_start_model", "Disable", "", 0});
            return true;
        }
        return false;
    }
    // v0.51.5 [Data] c1m4_atrium_finale / c6m3_port_finale: a can picked up or poured. The
    // needed pour triggers relay_car_ready; a pour (or two of either) in a delay aborts it;
    // the 4th of either ends the first stage (c1m4_finale_wave_1's "gimme").
    if ((c == "GasCanTouched" || c == "GasCanPoured") && finale_def_ && finale_def_->cans_needed > 0) {
        if (c == "GasCanPoured") {
            ++gas_poured_;
            ++delay_poured_;
            if (gas_poured_ == finale_def_->cans_needed) fires_.push_back({"relay_car_ready", "trigger", "", 0});
        } else {
            ++gas_touched_;
        }
        const int touched_or_poured = gas_poured_ + gas_touched_;
        ++delay_top_;
        if ((delay_top_ >= 2 || delay_poured_ >= 1) && delay) fires_.push_back({"timer_delay_abort", "enable", "", 0});
        if (touched_or_poured == 4) fires_.push_back({"@director", "EndCustomScriptedStage", "", 0});
        return true;
    }
    if (c == "GasCanPoured") return true;  // [Data] c1m4_atrium / c6m3_port: an empty function before the finale
    if (c == "EnableEscapeTanks") {
        finale_opts_.set(kEscapeSpawnTanks, 1);
        return true;
    }
    return false;
}

void Director::generator_pressed() {
    // [Data] c7m3_port_finale GeneratorButtonPressed(): a press in a panic or tank stage moves
    // on (and, in the first of a pair, queues the next delay's end); one in a delay ends it.
    ++gen_presses_;
    const int cur = custom_ ? stage_ + 1 : -1;
    int now = 0;
    if (cur == 1 || cur == 4) {
        ++gen_queued_;
        now = 1;
    } else if (cur == 2 || cur == 5) {
        now = 2;
    } else if (cur == 3 || cur == 6) {
        now = 1;
    } else if (cur <= 0) {
        ++gen_queued_;
    }
    for (int k = 0; k < now; ++k) advance_finale();
}

void Director::step_scripts(float dt, int living) {
    (void)dt;
    // [Data] director_gauntlet RecalculateLimits(): the mob grows with progress over the bridge
    // (BridgeSpan 20000) from 5 to 20, plus up to 15 more for moving fast (50 to 200 units/s);
    // the limit is 1.5 mobs, at most 30.
    if (finale_def_ && finale_def_->code == kCodeGauntlet && finale_ == FinaleStage::Gauntlet) {
        float progress = flow_ / 20000.f;
        progress = progress < 0 ? 0 : progress > 1 ? 1 : progress;
        float size = 5.f + progress * (20.f - 5.f);
        float speed = (speed_avg_ - 50.f) / (200.f - 50.f);
        speed = speed < 0 ? 0 : speed > 1 ? 1 : speed;
        size += speed * 15.f;
        float limit = size * 1.5f;
        if (limit > 30.f) limit = 30.f;
        finale_opts_.set(kMobSpawnSize, size);
        finale_opts_.set(kCommonLimit, limit);
    }
    // [Data] c7m3_port_finale Update(): a queued delay ends once the fighting is over and few
    // infected are left; the survivors are told to start the next generator otherwise.
    if (finale_def_ && finale_def_->code == kCodeGenerator && custom_ && stage_ >= 0 &&
        stage_ < static_cast<int>(stages_.size()) && stages_[static_cast<size_t>(stage_)].type == StageType::Delay) {
        const int cur = stage_ + 1;
        const bool calm = since_threat_for_events_ >= tune.recent_enemy_duration && mob_left_ + horde_left_ < 1;
        if (gen_queued_ > 0 && !gen_pending_ && calm && living < 5) {
            --gen_queued_;
            advance_finale();
            return;
        }
        if (cur > 1 && cur < 7 && cur != gen_last_vo_stage_ && gen_presses_ < 3 && gen_queued_ == 0 && !gen_pending_ && calm && living < 1) {
            gen_last_vo_stage_ = cur;
            out_ |= kUserDefinedScriptEvent1;
        }
    }
}

void Director::next_finale_stage() {
    switch (finale_) {
        case FinaleStage::HordeAttack1:
            // v0.51: the halftime Tank; the next wave once it is dead.
            finale_ = FinaleStage::HalftimeBoss;
            tanks_left_ = 1;
            boss_stage_wait_ = true;
            out_ |= kFinalePause;
            break;
        case FinaleStage::HalftimeBoss:
            finale_ = FinaleStage::HordeAttack2;
            start_panic(tune.finale_panic_waves);
            break;
        case FinaleStage::HordeAttack2:
            finale_ = FinaleStage::FinalBoss;  // v0.51: the final Tank; the escape once it is dead
            tanks_left_ = 1;
            boss_stage_wait_ = true;
            out_ |= kFinalePause;
            break;
        case FinaleStage::FinalBoss:
            start_escape();
            break;
        default:
            break;
    }
}

void Director::step_events(float dt, int living) {
    // v0.51: a halftime or final Tank is dead: on to the next stage after the usual pause.
    if (boss_stage_wait_ && tanks_left_ <= 0 && tanks_alive_ <= 0) {
        boss_stage_wait_ = false;
        finale_delay_ = tune.finale_stage_delay;
    }
    if (finale_delay_ > 0) {
        finale_delay_ -= dt;
        if (finale_delay_ <= 0) {
            finale_delay_ = -1;
            next_finale_stage();
        }
    }
    // Custom stages that end on time or when asked.
    if (custom_ && stage_ >= 0 && stage_ < static_cast<int>(stages_.size())) {
        stage_t_ += dt;
        const Stage& st = stages_[static_cast<size_t>(stage_)];
        if (st.type == StageType::Tank && tanks_left_ <= 0 && tanks_alive_ <= 0) end_stage();
        else if (st.type == StageType::Delay && st.value < 9000.f && stage_t_ >= stage_len_) end_stage();
        else if (st.type == StageType::Scripted && stage_end_asked_ && stage_t_ >= option(kMinimumStageTime, 0)) end_stage();
    }
    if (panic_ == PanicStage::None) return;
    panic_t_ += dt;
    switch (panic_) {
        case PanicStage::MegaMob:
            if (horde_left_ <= 0) {
                panic_ = PanicStage::WaitForCombatToEnd;
                panic_t_ = 0;
                break;
            }
            batch_t_ -= dt;
            if (batch_t_ <= 0) {
                batch_t_ = tune.horde_batch_interval;
                int n = horde_left_ < tune.horde_batch ? horde_left_ : tune.horde_batch;
                const int room = common_limit() - living;
                if (n > room) n = room;
                if (n > 0) {
                    pending_horde_ = n;
                    pending_horde_behind_ = rand01() * 100.f < static_cast<float>(tune.mobs_behind_chance);
                }
            }
            break;
        case PanicStage::WaitForCombatToEnd:
            // [Ours] reading: combat is over once nothing has threatened the survivor for
            // survivor_intensity_recent_enemy_duration.
            if (since_threat_for_events_ < tune.recent_enemy_duration || panic_t_ < tune.recent_enemy_duration) break;
            if (waves_left_ > 0) --waves_left_;
            if (waves_left_ == 0) {
                // STAGE_DONE.
                panic_ = PanicStage::None;
                if (custom_ && stage_ >= 0 && stage_ < static_cast<int>(stages_.size()) &&
                    stages_[static_cast<size_t>(stage_)].type == StageType::Panic) {
                    end_stage();
                } else if (finale_ == FinaleStage::None) {
                    out_ |= kPanicEventFinished;
                    enter(Phase::PeakFade);  // [Ours] back off after the event
                } else {
                    next_finale_stage();
                }
                break;
            }
            panic_ = PanicStage::Pause;
            panic_t_ = 0;
            pause_len_ = rand_range(tune.panic_pause_min, tune.panic_pause_max);
            break;
        case PanicStage::Pause:
            if (panic_t_ >= pause_len_) {
                panic_ = PanicStage::MegaMob;
                horde_left_ = static_cast<int>(option(kMegaMobSize, static_cast<float>(tune.mega_mob_size)));
                panic_t_ = 0;
                batch_t_ = 0;
            }
            break;
        case PanicStage::None:
            break;
    }
}

// v0.51 bosses ------------------------------------------------------------------------------------

void Director::plan_bosses(int kind, float max_flow) {
    max_flow_ = max_flow;
    boss_on_[0] = boss_on_[1] = false;
    if (max_flow <= 0) return;
    // [Bin] the cvars by map: versus_boss_flow_min/max (0.25..0.9), _intro (0.5..0.75), _finale
    // (0.25..0.6); versus_tank_chance / versus_witch_chance 0.75, _intro 0.3, _finale 0.1.
    float lo = 0.25f, hi = 0.9f, tank_p = 0.75f, witch_p = 0.75f;
    if (kind == 0) lo = 0.5f, hi = 0.75f, tank_p = witch_p = 0.3f;
    else if (kind == 2) lo = 0.25f, hi = 0.6f, tank_p = witch_p = 0.1f;
    // [Bin] the Witch is rolled, then the Tank; on a first or finale map a Witch means no Tank.
    const bool witch = rand01() < witch_p;
    bool tank = rand01() < tank_p;
    if (witch && kind != 1) tank = false;
    if (witch) boss_frac_[1] = rand_range(lo, hi);
    if (tank) boss_frac_[0] = rand_range(lo, hi);
    if (witch && tank) {
        // [Bin] at least versus_boss_padding_min..max (0.1..0.3, random) of the flow apart: the
        // later one is pushed past the earlier (kept within the range).
        const float pad = rand_range(0.1f, 0.3f);
        float& t = boss_frac_[0];
        float& w = boss_frac_[1];
        if (t > w) {
            w = w < lo ? lo : w > hi - pad ? hi - pad : w;
            t = w + pad > t ? w + pad : (t > hi ? hi : t);
        } else {
            t = t < lo ? lo : t > hi - pad ? hi - pad : t;
            w = t + pad > w ? t + pad : (w > hi ? hi : w);
        }
    }
    boss_on_[0] = tank;
    boss_on_[1] = witch;
}

void Director::boss_placed(special::Class c, bool ok, bool none) {
    if (c == special::Class::Tank && tanks_left_ > 0 && (ok || none)) {
        --tanks_left_;  // a finale's Tank
        if (none) tanks_left_ = 0;
        return;
    }
    const int k = c == special::Class::Tank ? 0 : 1;
    if (ok || none) {
        boss_on_[k] = false;
        return;
    }
    // [Bin] no hidden spot: the boss moves on to 0.1 past the survivors' flow (at most 0.99).
    const float f = max_flow_ > 0 && flow_ >= 0 ? flow_ / max_flow_ + 0.1f : boss_frac_[k];
    boss_frac_[k] = f < 0.99f ? f : 0.99f;
    boss_retry_t_ = 0.5f;  // [Ours] look again shortly
}

void Director::step_bosses(float dt, const Events& ev, Orders* o) {
    // A finale's Tanks: near the survivors.
    if (tanks_left_ > 0) {
        o->boss = special::Class::Tank;
        o->boss_flow = -1;
        return;
    }
    if (boss_retry_t_ > 0) boss_retry_t_ -= dt;
    // [Bin] the map's boss: none before the survivors leave the start, while a finale runs (its
    // own Tanks), with ProhibitBosses (or director_no_bosses), or while a Tank lives. When the
    // survivors' flow + versus_boss_buffer (2200) reaches its flow, it goes in at that flow + 2200.
    if (ev.in_start_area || flow_ < 0 || max_flow_ <= 0 || boss_retry_t_ > 0) return;
    if (finale_ != FinaleStage::None || option(kProhibitBosses, 0) != 0 || tanks_alive_ > 0) return;
    constexpr float kBuffer = 2200.f;
    for (int k = 0; k < 2; ++k) {
        if (!boss_on_[k]) continue;
        if (option(k == 0 ? kTankLimit : kWitchLimit, 1.f) <= 0) continue;  // [Ours] reading of the limits
        if (flow_ + kBuffer < boss_frac_[k] * max_flow_) continue;
        o->boss = k == 0 ? special::Class::Tank : special::Class::Witch;
        o->boss_flow = flow_ + kBuffer < max_flow_ ? flow_ + kBuffer : max_flow_;
        return;
    }
}

}  // namespace director

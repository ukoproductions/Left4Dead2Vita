// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "director.h"

#include <ctype.h>
#include <string.h>

#include <utility>

namespace director {

const char* panic_stage_name(PanicStage s) {
    switch (s) {
        case PanicStage::InitialDelay: return "STAGE_INITIAL_DELAY";
        case PanicStage::MegaMob: return "STAGE_MEGA_MOB";
        case PanicStage::WaitForCombatToEnd: return "STAGE_WAIT_FOR_COMBAT_TO_END";
        case PanicStage::Pause: return "STAGE_PAUSE";
        case PanicStage::Done: return "STAGE_DONE";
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
        case FinaleStage::CustomPanic: return "FINALE_CUSTOM_PANIC";
        case FinaleStage::CustomTank: return "FINALE_CUSTOM_TANK";
        case FinaleStage::CustomScripted: return "FINALE_CUSTOM_SCRIPTED";
        case FinaleStage::CustomDelay: return "FINALE_CUSTOM_DELAY";
        case FinaleStage::GauntletStart: return "FINALE_GAUNTLET_START";
        case FinaleStage::GauntletHorde: return "FINALE_GAUNTLET_HORDE";
        case FinaleStage::GauntletBonusTime: return "FINALE_GAUNTLET_HORDE_BONUSTIME";
        case FinaleStage::GauntletBossIncoming: return "FINALE_GAUNTLET_BOSS_INCOMING";
        case FinaleStage::GauntletBoss: return "FINALE_GAUNTLET_BOSS";
        case FinaleStage::GauntletEscape: return "FINALE_GAUNTLET_ESCAPE";
        case FinaleStage::Won: return "FINALE_WON";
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
    for (int k = 0; k < kMaxTeam; ++k) {
        stress_[k] = stress::Level();
        alive_[k] = false;
    }
    sv_ = Survival();  // v0.57.1 (survival_mode_ stays: the app sets it per round)
    sv_started_now_ = false;
    flow_ = reached_ = -1;
    in_combat_ = one_in_arena_ = all_in_arena_ = all_in_finale_ = biled_ = false;
    speed_avg_ = 0;
    living_ = 0;
    left_ = all_left_ = false;
    carried_ = -1;
    mob_timer_ = mob_speed_ = 0;
    mob_size_ = static_cast<float>(tune.mob_min_size);
    pending_ = mobs_called_ = mob_signal_ = 0;
    direction_ = kSpawnAnywhere;
    afresh_ = false;
    panic_ = Panic();
    arena_done_ = false;
    event_ = Event::None;
    state_ = FinaleStage::None;
    won_ = false;
    state_timer_ = tank_timer_ = bonus_timer_ = gauntlet_timer_ = Timer();
    tank_wanted_ = tank_due_ = tank_came_ = false;
    tank_tries_ = tank_due_for_ = 0;
    stage_tanks_ = 0;
    gauntlet_flow_ = bonus_ = kite_flow_ = 0;
    base_.clear();
    base_.apply(base_options());
    stage_opts_.clear();
    finale_opts_.clear();
    local_opts_.clear();
    local_ = finale_def_ = custom_ = nullptr;
    gas_touched_ = gas_poured_ = delay_top_ = delay_poured_ = 0;
    stages_.clear();
    stage_ = ends_asked_ = 0;
    stage_t_ = 0;
    fires_.clear();
    out_ = 0;
    finale_changed_ = false;
    boss_on_[0] = boss_on_[1] = false;
    tanks_left_ = tanks_alive_ = tanks_awake_ = 0;
    tank_woke_flow_ = 0;
    boss_retry_t_ = 0;
    threat_tank_ = false;
    shuffle_deck(Threat::Nothing);
    warning_ = false;
    gen_presses_ = 1;
    gen_queued_ = gen_last_vo_stage_ = 0;
    special_rng_ = seed ^ 0x2545F491u;
    special_rng_ = special_rng_ * 1664525u + 1013904223u;
    class_started_ = false;
    progress_ = 0;  // set_progress after start
    for (float& t : class_t_) t = 0;
    for (float& t : since_death_) t = -1;
    for (float& t : slot_t_) t = 0;
    lost_t_ = 0;
    // [Bin] (0x10265af0) a round opens with a coin's toss: a rest of up to half a minute, which
    // runs while the survivors are still in the saferoom, or the build-up right away.
    const float rest = rand_range(-30.f, 30.f);
    enter(rest > 0 ? Phase::Relax : Phase::BuildUp, rest > 0 ? rest : 0.f);
}

// v0.59.1 special infected: a clean-room version of server.dll's special spawn update
// (CDirector, called every director update in co-op, in every tempo phase). [Bin]:
// - Each of the six classes has its own timer, started on the first update out of the start
//   area at a random SpecialInitialSpawnDelayMin..Max (director_special_initial_spawn_delay_min
//   30 / max 60), so the first specials arrive one by one, not together.
// - At most MaxSpecials alive (default by difficulty and the chapter's place in its campaign;
//   director_base sets 2). There are max(MaxSpecials, 3) slots; a special holds one while it
//   lives, and its death restarts that slot's countdown (SpecialRespawnInterval).
// - A class may come when its timer has run out, its last one died more than
//   SpecialRespawnInterval ago (director_special_respawn_interval 45; 10 during a finale or a
//   scripted panic, director_special_battlefield_respawn_interval), and it is allowed now
//   (<Class>Limit, default 1 each; a pinning class only while no more than DominatorLimit (2)
//   pinning classes are alive). A class not allowed now waits 20 s; one picked but not placed, 5 s.
// - One is picked at random among those that may come; while there is room the next one is
//   looked at in the same way (here, on the next update).
int Director::max_specials() const {
    if (no_bots_) return 0;
    if (sv_.on && !mutation_.has(kMaxSpecials)) return sv_.limit[6];
    if (teams_ && !mutation_.has(kMaxSpecials)) return tune.team_specials;  // v1.1.0
    // [Bin] the default when no script sets MaxSpecials: by difficulty (z_difficulty) and the
    // chapter's progress (0 first chapter, 4 the last).
    static const int kTable[4][5] = {{1, 1, 1, 2, 2}, {1, 2, 2, 3, 3}, {1, 2, 3, 3, 3}, {3, 3, 3, 3, 3}};
    return static_cast<int>(option(kMaxSpecials, static_cast<float>(kTable[difficulty_][progress_])));
}

void Director::class_limits(int out[special::kClassCount]) const {
    static const Key limit_key[special::kSpecialEnd] = {kMaxSpecials, kSmokerLimit, kBoomerLimit, kHunterLimit,
                                                        kSpitterLimit, kJockeyLimit, kChargerLimit};
    // v0.57.1 survival's limits: smoker, boomer, hunter, charger, spitter, jockey.
    static const int kSurvivalSlot[special::kSpecialEnd] = {6, 0, 1, 2, 4, 5, 3};
    for (int c = 0; c < special::kClassCount; ++c) {
        out[c] = 0;
        if (c < 1 || c >= special::kSpecialEnd) continue;
        const float usual = option(kBaseSpecialLimit, static_cast<float>(tune.class_limit[c]));
        out[c] = sv_.on ? sv_.limit[kSurvivalSlot[c]] : static_cast<int>(option(limit_key[c], usual));
    }
}

float Director::special_respawn() const {
    if (sv_.on && !mutation_.has(kSpecialRespawnInterval)) return sv_.special_interval;
    if (teams_ && !mutation_.has(kSpecialRespawnInterval)) return tune.team_respawn;  // v1.1.0
    const float def = event_ != Event::None ? tune.special_battlefield_respawn : tune.special_respawn;
    return option(kSpecialRespawnInterval, def);
}

void Director::set_progress(int index, int count) {
    // [Bin] 0 on the first chapter and on maps outside a campaign, 4 on the last; in between the
    // chapter's index + 1 for campaigns of fewer than 5 chapters, else its index (at most 4).
    int p = 0;
    if (count > 0 && index > 0) {
        if (index + 1 == count) p = 4;
        else if (count < 5) p = index + 1;
        else p = index < 4 ? index : 4;
    }
    progress_ = p > 4 ? 4 : p;
}

float Director::special_timer() const {
    if (!class_started_) return -1.f;
    float m = 1e9f;
    for (int c = 1; c < special::kSpecialEnd; ++c) m = class_t_[c] < m ? class_t_[c] : m;
    return m;
}

// v1.0.6 [Bin] (0x10264ba0) A survival round always lets them come. Otherwise not in the calm after a peak, nor while a Tank
// is after the survivors: unless they have left it behind, are fleeing at a gauntlet's end, or a script allows it. Nor while
// all of them stand in an arena whose event has not begun, nor all in the finale's area before the finale.
bool Director::specials_allowed() const {
    if (survival_mode_) return sv_.on;
    const bool behind = tanks_awake_ > 0 && tank_bypassed();
    const bool fleeing = event_ == Event::Gauntlet && state_ == FinaleStage::GauntletEscape;
    if (!behind && !fleeing && option(kShouldAllowSpecialsWithTank, 0) == 0) {
        if (phase_ == Phase::PeakFade || phase_ == Phase::Relax) return false;
        if (tanks_awake_ > 0) return false;
    }
    if (!arena_done_ && all_in_arena_ && panic_.stage == PanicStage::Done && state_ != FinaleStage::CustomScripted &&
        event_ != Event::Gauntlet)
        return false;
    return !(all_in_finale_ && event_ == Event::None);
}

void Director::step_specials(float dt, const Events& ev, Orders* o) {
    const float respawn = special_respawn(), countdown = option(kSpecialSlotCountdown, respawn);
    int alive = 0, died = 0, dominators = 0;
    for (int c = 1; c < special::kSpecialEnd; ++c) {
        if (ev.specials_died[c] > 0) since_death_[c] = 0;
        else if (since_death_[c] >= 0) since_death_[c] += dt;
        if (class_t_[c] > 0) class_t_[c] -= dt;
        alive += ev.specials_alive[c];
        died += ev.specials_died[c];
        // [Bin] DominatorLimit counts the pinning classes with one alive.
        if (special::dominator(static_cast<special::Class>(c)) && ev.specials_alive[c] > 0) ++dominators;
    }
    const int max = (survival_mode_ && !sv_.on) ? 0 : max_specials();
    int slots = max < 3 ? 3 : max;
    if (slots > kMaxSlots) slots = kMaxSlots;
    // A death frees one held slot, which then counts down (GetSpecialSlotCountdownTime, by
    // default the respawn interval).
    for (int i = 0; i < slots && died > 0; ++i)
        if (slot_t_[i] >= kSlotHeld) {
            slot_t_[i] = countdown;
            --died;
        }
    int held = 0;
    for (int i = 0; i < slots; ++i) {
        if (slot_t_[i] >= kSlotHeld) ++held;
        else if (slot_t_[i] > 0) slot_t_[i] -= dt;
    }
    // [Ours] specials placed by other means (scripts) or lost without a death report free their
    // slots after 1 s.
    lost_t_ = held > alive ? lost_t_ + dt : 0.f;
    for (int i = 0; i < slots && held > alive && lost_t_ > 1.f; ++i)
        if (slot_t_[i] >= kSlotHeld) {
            slot_t_[i] = countdown;
            --held;
        }
    if (ev.in_start_area && !sv_.on) return;
    if (!class_started_) {
        class_started_ = true;
        const float lo = option(kSpecialInitialSpawnDelayMin, tune.special_initial_min);
        const float hi = option(kSpecialInitialSpawnDelayMax, tune.special_initial_max);
        for (int c = 1; c < special::kSpecialEnd; ++c) {
            special_rng_ = special_rng_ * 1664525u + 1013904223u;
            class_t_[c] = lo + (hi - lo) * static_cast<float>(special_rng_ >> 8) / 16777216.f;
        }
    }
    if (!specials_allowed()) return;
    if (alive >= max) return;
    int free_slot = -1;
    for (int i = 0; i < slots && free_slot < 0; ++i)
        if (slot_t_[i] <= 0) free_slot = i;
    if (free_slot < 0) return;  // every slot held or still counting down
    int limits[special::kClassCount];
    class_limits(limits);
    const int dom_limit = static_cast<int>(option(kDominatorLimit, static_cast<float>(tune.max_dominators)));
    special::Class pick[special::kClassCount];
    int n = 0;
    for (int c = 1; c < special::kSpecialEnd; ++c) {
        if (class_t_[c] > 0) continue;
        const float since = since_death_[c] < 0 ? 99999.9f : since_death_[c];
        if (since <= respawn) continue;
        const special::Class cls = static_cast<special::Class>(c);
        const int lim = limits[c];
        bool allowed = lim > 0 && ev.specials_alive[c] < lim;
        if (allowed && special::dominator(cls) && dominators > dom_limit) allowed = false;
        if (!allowed) {
            class_t_[c] = tune.special_class_retry;
            continue;
        }
        pick[n++] = cls;
    }
    if (n == 0) return;
    special_rng_ = special_rng_ * 1664525u + 1013904223u;
    int k = static_cast<int>(static_cast<float>(special_rng_ >> 8) / 16777216.f * static_cast<float>(n));
    if (k >= n) k = n - 1;
    o->special = pick[k];
}

void Director::special_placed(special::Class c, bool ok) {
    if (!ok) {
        // [Bin] no place found: that class waits 5 s.
        const int i = static_cast<int>(c);
        if (i > 0 && i < special::kSpecialEnd) class_t_[i] = tune.special_place_retry;
        return;
    }
    for (float& t : slot_t_)
        if (t <= 0) {
            t = kSlotHeld;
            break;
        }
}

void Director::set_script_options(const Options* local, const Options* map) {
    has_vm_local_ = local != nullptr;
    if (local) vm_local_ = *local;
    if (map) vm_map_ = *map;
    else vm_map_.clear();
}

void Director::set_script_options(const Options* challenge, const Options* local, const Options* map, const Options* dir) {
    set_script_options(local, map);
    has_vm_challenge_ = challenge != nullptr;
    if (challenge) vm_challenge_ = *challenge;
    if (dir) vm_dir_ = *dir;
    else vm_dir_.clear();
}

float Director::option(Key k, float def) const {
    if (mutation_.has(k) && mutation_.get(k, -1.f) >= 0) return mutation_.get(k, def);
    if (vm_scripts_) {
        // v0.56.1 [Bin] only the game's scripts: ChallengeScript, LocalScript, MapScript,
        // DirectorScript (director_base), then the convar defaults.
        if (has_vm_challenge_ && vm_challenge_.has(k)) return vm_challenge_.get(k, def);
        if (has_vm_local_ && vm_local_.has(k)) return vm_local_.get(k, def);
        if (vm_map_.has(k)) return vm_map_.get(k, def);
        if (vm_dir_.has(k)) return vm_dir_.get(k, def);
        // v0.59.1: then the game's own defaults; base_ is this port's copy of director_base, which
        // the game's scripts already gave as DirectorScript.
        return def;
    }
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

// ---- numbers ---------------------------------------------------------------------------------

float Director::intensity() const {
    float m = 0;
    for (int s = 0; s < kMaxTeam; ++s)
        if (alive_[s] && stress_[s].value > m) m = stress_[s].value;
    return m;
}

// [Bin] (0x10265d00) CommonLimit: a finale's escape can have its own; once a survivor is biled, a
// gauntlet's own limit gives way to the usual one, and a scripted event's to BileMobSize.
int Director::size_limit() const {
    const float limit = option(kCommonLimit, static_cast<float>(tune.common_limit));
    if (mutation_.has(kCommonLimit) && mutation_.get(kCommonLimit, -1.f) >= 0) {  // [Bin] a mutation's (0x10276560)
        const float b = biled_ ? option(kBileMobSize, -1.f) : -1.f;
        return static_cast<int>(b >= 0 ? b : limit);
    }
    if (state_ == FinaleStage::HordeEscape) {
        const float e = option(kHordeEscapeCommonLimit, -1.f);
        if (e != -1.f) return static_cast<int>(e);
    }
    if (biled_ && event_ == Event::Gauntlet) return tune.common_limit;
    if (biled_ && (event_ == Event::Custom || event_ == Event::ScriptedPanic || event_ == Event::Scavenge))
        return static_cast<int>(option(kBileMobSize, limit));
    return static_cast<int>(limit);
}

int Director::common_limit() const {
    const int limit = size_limit();
    return limit < tune.vita_common_cap ? limit : tune.vita_common_cap;
}

int Director::mob_size() const { return static_cast<int>(option(kMobSpawnSize, mob_size_)); }

// ---- one update ------------------------------------------------------------------------------

Orders Director::update(float dt, const Events& ev, int living_commons) {
    Orders o;
    if (dt <= 0) return o;
    for (int s = 0; s < kMaxTeam; ++s) {
        alive_[s] = ev.team_n <= 0 ? s == 0 : s < ev.team_n && ev.team[s].alive;
        if (!alive_[s]) {
            stress_[s] = stress::Level();
            continue;
        }
        if (ev.team_n > 0) stress_[s].feel(ev.team[s].felt);
        stress_[s].pass(dt, tune.intensity_decay_time);
    }
    if (ev.flow >= 0) flow_ = ev.flow;
    if (flow_ > reached_) reached_ = flow_;
    in_combat_ = ev.in_combat;
    one_in_arena_ = ev.one_in_arena;
    all_in_arena_ = ev.all_in_arena;
    all_in_finale_ = ev.all_in_finale;
    biled_ = ev.biled;
    living_ = living_commons;
    // [Ours] "averaged survivor speed": about the last second.
    speed_avg_ += (ev.speed - speed_avg_) * (dt < 1.f ? dt : 1.f);
    phase_t_ += dt;
    phase_left_ -= dt;  // in the saferoom too
    if (phase_ == Phase::Relax && phase_flow_ < 0) phase_flow_ = flow_;  // the first known flow of this relax

    // [Bin] nothing else moves until a survivor leaves the starting safe area (a survival round
    // starts by its radio instead).
    if ((!ev.in_start_area || sv_.on) && !won_) {
        if (!left_) leave_start();
        if (!ev.in_checkpoint) all_left_ = true;
        if (mob_timer_ > 0) mob_timer_ -= dt;
        for (Timer* t : {&state_timer_, &tank_timer_, &bonus_timer_, &gauntlet_timer_}) t->pass(dt);
        stage_t_ += dt;
        tank_tries_ = tank_wanted_ ? tank_tries_ + dt : 0;
        tank_due_for_ = tank_due_ ? tank_due_for_ + dt : 0;
        step_scripts();
        // The order is the game's (0x102742e0).
        step_survival(dt);
        step_mobs();
        step_panic(dt);
        // [Bin] the Tanks that are not calm; where the survivors were when the first of them woke.
        if (ev.tanks_awake > 0 && tanks_awake_ == 0) tank_woke_flow_ = flow_ > 0 ? flow_ : 0;
        tanks_awake_ = ev.tanks_awake;
        tanks_alive_ = ev.specials_alive[static_cast<int>(special::Class::Tank)];
        step_tempo();
        if (all_left_) {
            // [Bin] the longer the last mob is ago, the bigger the next: its size grows, and ever faster.
            mob_speed_ += dt * option(kMobRechargeRate, tune.mob_recharge_rate);
            mob_size_ += dt * mob_speed_;
            const float most = option(kMobMaxSize, static_cast<float>(tune.mob_max_size));
            if (mob_size_ > most) mob_size_ = most;
        }
        step_gauntlet_bonus();
        step_bosses(dt, ev, &o);
    }
    step_specials(dt, ev, &o);

    o.mob = won_ ? 0 : pending_;
    o.mob_direction = direction_;
    o.mob_afresh = afresh_;
    afresh_ = false;
    o.wanderers_allowed = wanderers_allowed();
    o.wanderers = o.wanderers_allowed && event_ == Event::None && !survival_mode_;
    o.common_limit = common_limit();
    o.spawn_range = option(kZombieSpawnRange, tune.spawn_range);
    o.discard_range = option(kZombieDiscardRange, tune.discard_range);
    {
        // v0.59.1 [Bin] the mob spawn areas: a survival round uses the map's FINALE areas (else the
        // usual ones); a finale its FINALE areas; v0.66.0 a panic event that began in an arena the
        // map's BATTLEFIELD areas; otherwise the areas around the survivors, which must be FINALE
        // ones in a gauntlet and must not be anywhere else (EnforceFinaleNavSpawnRules, default 1).
        const bool enforce = option(kEnforceFinaleNavSpawnRules, 1.f) != 0.f;
        if (sv_.on) o.mob_areas = MobAreas::FinaleListOrNormal;
        else if (event_ == Event::Standard || event_ == Event::Custom || event_ == Event::Scavenge) o.mob_areas = MobAreas::FinaleList;
        else if (event_ == Event::Gauntlet) o.mob_areas = enforce ? MobAreas::NearFinale : MobAreas::Any;
        else if (panic_.battlefield) o.mob_areas = MobAreas::Battlefield;
        else o.mob_areas = enforce ? MobAreas::Normal : MobAreas::Any;
    }
    const bool arena = panic_.battlefield && panic_.stage != PanicStage::Done;
    o.event = event_ != Event::None || sv_.on || arena;
    o.gauntlet = event_ == Event::Gauntlet;
    o.gauntlet_escape = o.gauntlet && state_ == FinaleStage::GauntletEscape;
    o.ignore_clear = option(kShouldIgnoreClearStateForSpawn, 0) != 0;
    o.constrain_large = option(kShouldConstrainLargeVolumeSpawn, 1.f) != 0;
    o.in_fog = option(kZombieSpawnInFog, 0) != 0;
    o.dont_clear = option(kZombieDontClear, 0) != 0;
    o.behind = option(kSpawnBehindSurvivorsDistance, 0);
    o.special_direction = static_cast<int>(option(kPreferredSpecialDirection, -1.f));
    o.reserved_wanderers = static_cast<int>(option(kNumReservedWanderers, 0));
    o.mega_mob_warning = warning_;
    warning_ = false;
    o.out = out_;
    out_ = 0;
    return o;
}

// [Bin] (0x10265680)
bool Director::wanderers_allowed() const {
    if (survival_mode_) return false;  // v0.57.1 [Obs] no wandering infected in survival
    if (option(kAlwaysAllowWanderers, 0) != 0) return true;
    if (tanks_awake_ > 0 && tank_bypassed()) return true;
    if (phase_ != Phase::Relax && phase_ != Phase::PeakFade) return true;
    return intensity() < option(kIntensityRelaxAllowWanderersThreshold, tune.relax_allow_wanderers[difficulty_]);
}

// ---- the tempo -------------------------------------------------------------------------------

void Director::enter(Phase p, float seconds) {
    phase_ = p;
    phase_t_ = 0;
    phase_left_ = seconds;
    if (p == Phase::PeakFade || p == Phase::Relax) phase_flow_ = flow_;
}

// [Bin] (0x10266ca0) a finale, a scripted panic and a survival round keep it in BUILD_UP; its timer
// runs on meanwhile.
void Director::step_tempo() {
    if (option(kLockTempo, event_ != Event::None || sv_.on || locked_mode_ ? 1.f : 0.f) != 0) {
        if (phase_ != Phase::BuildUp) {
            phase_ = Phase::BuildUp;
            phase_t_ = 0;
        }
        return;
    }
    const float top = intensity();
    const bool travelled =
        phase_flow_ >= 0 && flow_ > phase_flow_ + option(kRelaxMaxFlowTravel, tune.relax_max_flow_travel);
    switch (phase_) {
        case Phase::BuildUp:
            if (phase_left_ <= 0 && top >= option(kIntensityThreshold, tune.intensity_threshold))
                enter(Phase::SustainPeak,
                      rand_range(option(kSustainPeakMinTime, tune.sustain_peak_min), option(kSustainPeakMaxTime, tune.sustain_peak_max)));
            break;
        case Phase::SustainPeak:
            if (phase_left_ <= 0) enter(Phase::PeakFade, 0);
            break;
        case Phase::PeakFade:
            // Every survivor calmer than the threshold and no Tank after them; or they have moved on.
            if (travelled || (tanks_awake_ <= 0 && top < option(kIntensityRelaxThreshold, tune.relax_threshold)))
                enter(Phase::Relax, rand_range(option(kRelaxMinInterval, tune.relax_min), option(kRelaxMaxInterval, tune.relax_max)));
            break;
        case Phase::Relax:
            if (travelled || phase_left_ <= 0) enter(Phase::BuildUp, option(kBuildUpMinInterval, tune.build_up_min_interval));
            break;
    }
}

// ---- mobs ------------------------------------------------------------------------------------

// [Bin] (0x1026e640) the first survivor outside the saferoom.
void Director::leave_start() {
    left_ = true;
    mob_size_ = option(kMobMinSize, static_cast<float>(tune.mob_min_size));
    mob_speed_ = 0;
    mob_timer_ = carried_ >= 0 ? (carried_ > 30.f ? carried_ : 30.f) : rand_range(0.25f * mob_interval_min(), mob_interval_max());
}

void Director::restart_mob_timer() {
    mob_size_ = option(kMobMinSize, static_cast<float>(tune.mob_min_size));
    mob_speed_ = 0;
    mob_timer_ = rand_range(mob_interval_min(), mob_interval_max());
}

// [Bin] (0x1035a9b0) `size` more to come. Without a preference three mobs in four come from behind;
// the others, and a gauntlet's from in front.
void Director::spawn_mob(int size) {
    if (size <= 0) return;
    pending_ += size;
    const int cap = static_cast<int>(option(kMobMaxPending, 0));
    if (cap > 0 && pending_ > cap) pending_ = cap;
    if (pending_ >= tune.mob_notify) ++mobs_called_;
    int d = static_cast<int>(option(kPreferredMobDirection, kSpawnNoPreference));
    if (d == kSpawnNoPreference) {
        if (event_ == Event::Gauntlet && state_ != FinaleStage::GauntletEscape) d = kSpawnInFront;
        else d = rand01() * 100.f < static_cast<float>(tune.mobs_behind_chance) ? kSpawnBehind : kSpawnAnywhere;
    }
    direction_ = d;
    mob_signal_ = d == kSpawnBehind ? 2 : 1;
    afresh_ = true;
}

// [Bin] (0x1028a030) not during a panic event, a Tank stage or a delay; nor while every survivor
// stands in an arena whose event has not begun. (A scripted panic that ends in a delay leaves its
// state behind, and with it the ban: the game's own doing.)
bool Director::mobs_allowed() const {
    if (state_ == FinaleStage::CustomScripted) return true;
    if (state_ == FinaleStage::CustomTank && option(kShouldAllowMobsWithTank, 0) != 0) return true;
    if (panic_.stage != PanicStage::Done) return false;
    if (!arena_done_ && all_in_arena_) return false;
    return state_ != FinaleStage::CustomDelay;
}

// [Bin] (0x10270040, 0x1026cd00) a mob when its timer is up.
void Director::step_mobs() {
    if (survival_mode_) return;  // its own hordes only
    if (event_ == Event::None && (phase_ == Phase::Relax || phase_ == Phase::PeakFade)) return;
    if (event_ != Event::None && step_event()) return;
    // v1.0.6 (0x1026cd00) A mode may have none that come by the clock.
    if (option(kNoMobSpawns, 0) != 0 || tune.no_mobs) return;
    if (!mobs_allowed() || phase_ != Phase::BuildUp || mob_timer_ > 0) return;
    // With a Tank after them and not left behind, the mob is only put off.
    if (tanks_awake_ <= 0 || tank_bypassed() || option(kShouldAllowMobsWithTank, 0) != 0) spawn_mob(mob_size());
    restart_mob_timer();
}

void Director::mob_placed(int n) {
    pending_ -= n;
    if (pending_ < 0) pending_ = 0;
}

// [Bin] (0x104abc20) the infected near a biled survivor come for it, and a mob makes up the
// numbers from around it.
void Director::vomit_mob(int told) {
    const float most = option(kMobMaxSize, static_cast<float>(tune.mob_max_size));
    const bool scripted = event_ == Event::Custom || event_ == Event::ScriptedPanic || event_ == Event::Scavenge;
    const int size = static_cast<int>(scripted ? option(kBileMobSize, most) : most);
    if (told < size) {
        if (pending_ < size - told) pending_ = size - told;
        direction_ = kSpawnNearItVictim;
        afresh_ = true;
    }
    restart_mob_timer();
}

// ---- panic events ----------------------------------------------------------------------------

void Director::panic_event(bool forced) {
    if (survival_mode_ && !forced) {  // v0.57.1 [Bin] PanicEvent: the survival round starts instead
        survival_start();
        return;
    }
    if (!forced && panic_.ask_again > 0) return;
    if (start_panic(0)) panic_.ask_again = 90.f;
}

// [Bin] (0x1028a0b0) an event restarts the one that runs, but not within 3 s of it. One that begins
// with a survivor in a FINALE or BATTLEFIELD area is that arena's: its waves come from there, two of
// them late in a campaign.
bool Director::start_panic(int waves) {
    Panic& p = panic_;
    if (p.again > 0) return false;
    p.again = 3.f;
    pending_ = 0;
    p.stage = PanicStage::InitialDelay;
    p.left = rand_range(1.f, 2.f);
    p.waves = waves > 0 ? waves : 1;
    p.sent = 0;
    p.warned = false;
    if (!arena_done_ && one_in_arena_) {
        arena_done_ = p.battlefield = true;
        if (waves <= 0) p.waves = progress_ >= 2 ? 2 : 1;
    }
    if (size_limit() != 0) out_ |= kPanicEventStarted;
    return true;
}

// [Bin] (0x1028c4e0)
void Director::step_panic(float dt) {
    Panic& p = panic_;
    if (p.again > 0) p.again -= dt;
    if (p.ask_again > 0) p.ask_again -= dt;
    p.left -= dt;
    if (p.mega_in >= 0 && (p.mega_in -= dt) <= 0) {
        p.mega_in = -1;
        spawn_mob(static_cast<int>(option(kMegaMobSize, static_cast<float>(tune.mega_mob_size))));
    }
    // A gauntlet does not go by the option (director_panic_forever, 0).
    const bool forever = event_ != Event::Gauntlet && option(kPanicForever, 0) != 0;
    switch (p.stage) {
        case PanicStage::InitialDelay:
            if (p.left <= 0) p.stage = PanicStage::MegaMob;
            break;
        case PanicStage::MegaMob:
            if (!p.warned && size_limit() != 0) p.warned = warning_ = true;
            if (option(kMegaMobSize, static_cast<float>(tune.mega_mob_size)) > 1.f) p.mega_in = rand_range(2.f, 4.f);
            ++p.sent;
            p.stage = PanicStage::WaitForCombatToEnd;
            p.left = 10.f;
            break;
        case PanicStage::WaitForCombatToEnd:
            // 10 s after the last of the wave has come.
            if (size_limit() == 0) pending_ = 0;
            if (pending_ > 0) p.left = 10.f;
            if (p.left > 0) break;
            if (p.sent >= p.waves && !forever) {
                panic_done();
                break;
            }
            p.stage = PanicStage::Pause;
            p.left = rand_range(option(kPanicWavePauseMin, tune.panic_pause_min), option(kPanicWavePauseMax, tune.panic_pause_max));
            if (event_ != Event::None && !forever) out_ |= kFinalePause;
            break;
        case PanicStage::Pause:
            if (p.left <= 0 && (phase_ == Phase::BuildUp || option(kPausePanicWhenRelaxing, 0) == 0)) p.stage = PanicStage::MegaMob;
            break;
        case PanicStage::Done:
            break;
    }
}

void Director::panic_done() {
    restart_mob_timer();
    panic_.stage = PanicStage::Done;
    panic_.battlefield = false;
    out_ |= kPanicEventFinished;
    if (state_ == FinaleStage::CustomPanic && (event_ == Event::Custom || event_ == Event::ScriptedPanic || event_ == Event::Scavenge))
        next_stage();
}

// ---- survival --------------------------------------------------------------------------------

// v0.57.1 [Bin] survival (server.dll), facts only:
// - The round starts (0x1028e640) from the info_director's PanicEvent in a survival mode
//   (0x1028e9f0), once; it loads "<map>_survival" (the app) and fires survival_round_start.
//   Each special class's limit starts at 1 and all specials' at 3; the stage intervals start
//   at survival_horde_stage_interval 60, survival_tank_stage_interval 80,
//   survival_special_spawn_interval 20 and survival_lull_time 15. The first STAGE_MEGA_MOB
//   comes at once, the first Tank after half the tank interval, the first rise of the special
//   limits after survival_special_stage_interval (60).
// - Each update (0x1028eee0): during a lull nothing else happens; when it ends ("Lull
//   ended.") the Tank timer restarts at the tank interval and a horde comes at once.
// - A horde ("HORDE ATTACK!"): a mega mob, then the horde interval drops by
//   survival_horde_stage_interval_decay (2) to no less than 10.
// - Every special stage interval each limit rises by survival_<class>_limit_increase (smoker,
//   hunter, spitter, jockey 1; boomer, charger 0; all specials 1) up to survival_max_<class>
//   (hunters 3, smokers 4, boomers 2, chargers 2, spitters 3, jockeys 2; specials 8), and the
//   special spawn interval drops by survival_special_spawn_interval_decay (1) to no less than 1.
// - When the Tank timer is up a Tank is placed (tried again until one is). A stage's Tanks:
//   {1,1,1,1,2,1,1,1,1,1,2}[stage], 2 from stage 11 on; the next of a stage after
//   survival_tank_multiple_spawn_delay (10). A stage done: after tank_stages_per_lull of them
//   (1, at most 3) a lull ("Starting a lull. Next wave: %d") of the lull time, which then grows
//   by survival_lull_time_increment (15) up to survival_lull_time_max (60) while the round is
//   under 600 s, else shrinks by it to no less than survival_lull_time; every second wave one
//   more tank stage per lull and the tank interval drops by survival_tank_stage_interval_decay
//   (20) to no less than 20.
void Director::survival_start() {
    if (sv_.on) return;
    sv_ = Survival();
    sv_.on = true;
    sv_.horde_t = 0;
    sv_.tank_t = sv_.tank_interval * 0.5f;
    sv_.special_stage_t = 60.f;  // survival_special_stage_interval
    sv_started_now_ = true;
}

void Director::step_survival(float dt) {
    if (!sv_.on) return;
    sv_.clock += dt;
    bool lull_ended = false;
    if (sv_.lull_t >= 0) {
        sv_.lull_t -= dt;
        if (sv_.lull_t > 0) return;
        sv_.lull_t = -1;
        sv_.tank_t = sv_.tank_interval;
        lull_ended = true;
    }
    sv_.horde_t -= dt;
    if (sv_.horde_t <= 0 || lull_ended) {
        // v0.66.0 [Bin] (0x1028ed40) a mega mob of its own, no panic event: the warning, and the mob
        // 2 to 4 s later.
        out_ |= kPanicEventStarted;
        warning_ = true;
        if (option(kMegaMobSize, static_cast<float>(tune.mega_mob_size)) > 1.f) panic_.mega_in = rand_range(2.f, 4.f);
        sv_.horde_t = sv_.horde_interval;
        sv_.horde_interval -= 2.f;  // survival_horde_stage_interval_decay
        if (sv_.horde_interval < 10.f) sv_.horde_interval = 10.f;
    }
    sv_.special_stage_t -= dt;
    if (sv_.special_stage_t <= 0) {
        static const int kInc[7] = {1, 0, 1, 0, 1, 1, 1};  // survival_*_limit_increase
        static const int kMax[7] = {4, 2, 3, 2, 3, 2, 8};  // survival_max_*
        for (int k = 0; k < 7; ++k) {
            sv_.limit[k] += kInc[k];
            if (sv_.limit[k] > kMax[k]) sv_.limit[k] = kMax[k];
        }
        sv_.special_stage_t = 60.f;
        sv_.special_interval -= 1.f;  // survival_special_spawn_interval_decay
        if (sv_.special_interval < 1.f) sv_.special_interval = 1.f;
    }
    sv_.tank_t -= dt;
    if (sv_.tank_t <= 0 && !sv_.tank_pending) {
        sv_.tank_pending = true;
        ++tanks_left_;
    }
}

void Director::survival_tank_placed() {
    sv_.tank_pending = false;
    static const int kTanks[11] = {1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 2};
    sv_.tanks_this_stage = sv_.stage < 11 ? kTanks[sv_.stage] : 2;
    ++sv_.tanks_spawned;
    if (sv_.tanks_spawned < sv_.tanks_this_stage) {
        sv_.tank_t = 10.f;  // survival_tank_multiple_spawn_delay
        return;
    }
    if (++sv_.tank_stages_done >= sv_.tank_stages_per_lull) {
        ++sv_.wave;
        sv_.tank_stages_done = 0;
        sv_.lull_t = sv_.lull_time;
        if (sv_.clock < 600.f) {
            sv_.lull_time += 15.f;  // survival_lull_time_increment
            if (sv_.lull_time > 60.f) sv_.lull_time = 60.f;  // survival_lull_time_max
        } else {
            sv_.lull_time -= 15.f;
            if (sv_.lull_time < 15.f) sv_.lull_time = 15.f;  // survival_lull_time
        }
        if (sv_.wave % 2 == 0) {
            if (++sv_.tank_stages_per_lull > sv_.max_tank_stages) sv_.tank_stages_per_lull = sv_.max_tank_stages;
            sv_.tank_interval -= 20.f;  // survival_tank_stage_interval_decay
            if (sv_.tank_interval < 20.f) sv_.tank_interval = 20.f;
        }
    }
    ++sv_.stage;
    sv_.tanks_spawned = 0;
    sv_.tank_t = sv_.tank_interval;
}

// ---- scripts ---------------------------------------------------------------------------------

void Director::load(const ScriptDef* s, Options* layer) {
    layer->clear();
    layer->apply(s->options);
    if (s->reset_mob_timer) mob_timer_ = 0;  // Director.ResetMobTimer(): a mob as soon as building up
    if (s->mega_mob_warning) warning_ = true;
    fires_.insert(fires_.end(), s->fires.begin(), s->fires.end());
}

bool Director::begin_script(const char* name) {
    if (vm_scripts_) {  // v0.56.1: the VM runs it (main.cpp); nothing of ours
        end_script();
        return true;
    }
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

void Director::end_local_script() {
    end_script();
    if (on_end_script) on_end_script();
}

void Director::scripted_panic(const char* name) {
    const ScriptDef* s = find_script(name);
    if (s && !s->stages.empty()) scripted_panic_def(s);
    else panic_event(false);  // [Ours] no version of ours with stages: a plain panic event
}

// [Bin] (0x1026ee50) its first stage a second later.
void Director::scripted_panic_def(const ScriptDef* s) {
    if (!s || in_finale()) return;  // [Ours] the finale's stages go on
    pending_ = 0;
    start_custom(s, Event::ScriptedPanic, 1.f);
}

// ---- finales ---------------------------------------------------------------------------------

void Director::set_state(FinaleStage s) {
    state_ = s;
    state_timer_.stop();
    tank_wanted_ = false;
    if (event_ != Event::ScriptedPanic) finale_changed_ = true;
}

// [Bin] (0x1028a8a0)
void Director::finale_start(int type) {
    if (in_finale() || won_) return;  // [Ours] once
    pending_ = 0;
    ends_asked_ = 0;
    tank_due_ = tank_came_ = false;
    finale_def_ = finale_override_ ? finale_override_ : finale_script(map_.c_str(), type);
    if (finale_def_) load(finale_def_, &finale_opts_);
    if (type == 1) {
        event_ = Event::Gauntlet;
        set_state(FinaleStage::GauntletStart);
        gauntlet_flow_ = progress_flow() + option(kGauntletMovementThreshold, tune.gauntlet_threshold);
        gauntlet_timer_.start(option(kGauntletMovementTimerLength, tune.gauntlet_timer));
        bonus_ = 0;
        bonus_timer_.stop();
    } else if (type != 0 && finale_def_ && !finale_def_->stages.empty()) {
        start_custom(finale_def_, type == 4 ? Event::Scavenge : Event::Custom, tune.finale_stage_delay);
    } else {  // [Ours] also for a map whose script lists no stages
        event_ = Event::Standard;
        set_state(FinaleStage::HordeAttack1);
        start_panic(tune.finale_panic_waves);
    }
}

void Director::start_custom(const ScriptDef* s, Event e, float delay) {
    event_ = e;
    custom_ = s;
    stages_ = difficulty_ >= 2 && !s->stages_hard.empty() ? s->stages_hard : s->stages;
    for (size_t i = 0; i + 1 < stages_.size(); ++i)
        if (stages_[i].coin_swap && rand01() < 0.5f) {
            const Stage t = stages_[i];
            stages_[i] = stages_[i + 1];
            stages_[i + 1] = t;
            ++i;
        }
    stage_ = 0;
    set_state(FinaleStage::CustomDelay);
    state_timer_.start(delay);
}

// [Bin] (0x1028b650, 0x1028b270) the script's next stage; after the last a scripted panic is over
// and a finale's rescue comes.
void Director::next_stage() {
    out_ |= kCustomPanicStageFinished;
    ++stage_;
    stage_t_ = 0;
    const int n = static_cast<int>(stages_.size());
    if (stage_ > n) {
        end_local_script();
        if (event_ != Event::ScriptedPanic) return start_escape();
        event_ = Event::None;
        custom_ = nullptr;
        stage_ = 0;
        stage_opts_.clear();
        return;
    }
    const Stage st = stages_[static_cast<size_t>(stage_ - 1)];
    // The stage's script is loaded before OnBeginCustomFinaleStage(num, type).
    if (st.type == StageType::Scripted) {
        if (vm_scripts_) {
            if (on_scripted_stage) on_scripted_stage(st.script ? st.script : "");
        } else if (st.script && *st.script) {
            begin_script(st.script);
        }
    }
    switch (st.type) {
        case StageType::Panic:
            set_state(FinaleStage::CustomPanic);
            break;
        case StageType::Tank:
            // How many Tanks, one on Easy; the first in a second.
            set_state(FinaleStage::CustomTank);
            stage_tanks_ = difficulty_ > 0 && st.value >= 1 ? static_cast<int>(st.value) : 1;
            tank_due_ = false;
            tank_timer_.start(1.f);
            break;
        case StageType::Delay:
            set_state(FinaleStage::CustomDelay);
            if (st.value >= 0) state_timer_.start(st.value_max > st.value ? rand_range(st.value, st.value_max) : st.value);
            break;
        case StageType::Scripted:
            set_state(FinaleStage::CustomScripted);
            break;
    }
    if (on_stage) on_stage(stage_, static_cast<int>(st.type));
    for (const StageFire& f : custom_->stage_fires)
        if (f.stage == stage_ || (f.stage == 0 && stage_ == n)) fires_.push_back(f.fire);
    if (custom_->stage_options) {
        // [Data] OnBeginCustomFinaleStage: the first stage's set, else the panic or tank set;
        // a panic's MegaMobSize is random in [MegaMobMinSize, MegaMobMaxSize).
        stage_opts_.clear();
        if (stage_ == 1) stage_opts_.apply(custom_->first_stage);
        else if (st.type == StageType::Panic) stage_opts_.apply(custom_->panic_stage);
        else if (st.type == StageType::Tank) stage_opts_.apply(custom_->tank_stage);
        if (stage_ != 1 && st.type == StageType::Panic && custom_->mega_max > custom_->mega_min)
            stage_opts_.set(kMegaMobSize, static_cast<float>(custom_->mega_min + static_cast<int>(rand01() * (custom_->mega_max - custom_->mega_min))));
        if (custom_->reset_mob_timer) mob_timer_ = 0;
    }
}

void Director::start_escape() {
    custom_ = nullptr;
    stage_ = 0;
    stage_opts_.clear();
    out_ |= kFinaleEscapeStarted;
    set_state(FinaleStage::HordeEscape);
    state_timer_.start(1.f);  // its first Tank
}

// [Bin] the pause of a standard finale (director_finale_stage_delay), begun the first time it is
// asked for: true once it is over.
bool Director::pause_over() {
    if (!state_timer_.on) {
        state_timer_.start(tune.finale_stage_delay);
        out_ |= kFinalePause;
        return false;
    }
    return state_timer_.up();
}

// [Bin] (0x1028b8a0) one update of the event's state.
bool Director::step_event() {
    const bool panic_over = panic_.stage == PanicStage::Done;
    // A Tank that was placed counts once it was awake; [Ours] or if it is gone already.
    const bool tank_seen = tanks_awake_ > 0 || (tank_due_for_ > 1.f && tanks_alive_ <= 0);
    switch (state_) {
        // The standard finale: waves, a Tank, waves, a Tank, the escape.
        case FinaleStage::HordeAttack1:
        case FinaleStage::HordeAttack2:
            if (panic_over && !in_combat_ && pause_over()) tank_wanted_ = true;  // event_tank() goes on
            return true;
        case FinaleStage::HalftimeBoss:
        case FinaleStage::FinalBoss: {
            const bool last = state_ == FinaleStage::FinalBoss;
            if (tank_due_) {
                if (tank_seen) tank_due_ = false;
                return true;
            }
            if (tanks_awake_ > 0 || in_combat_) return true;
            if (last && !state_timer_.on) out_ |= kFinaleEscapeStarted;
            if (!pause_over()) return true;
            set_state(last ? FinaleStage::HordeEscape : FinaleStage::HordeAttack2);
            if (last) state_timer_.start(2.f * tune.finale_stage_delay);
            start_panic(last ? 1 : tune.finale_panic_waves);
            return true;
        }
        case FinaleStage::HordeEscape:
            // One wave after the other, and Tank after Tank, until the rescue leaves.
            if (panic_over) start_panic(1);
            if (state_timer_.up() && tanks_awake_ <= 0 && option(kEscapeSpawnTanks, 1.f) != 0) tank_wanted_ = true;
            return true;

        // A script's stages.
        case FinaleStage::CustomPanic:
            // panic_done() goes on to the next stage.
            if (panic_over && stage_ >= 1 && stage_ <= static_cast<int>(stages_.size()))
                start_panic(static_cast<int>(stages_[static_cast<size_t>(stage_ - 1)].value));
            return true;
        case FinaleStage::CustomTank:
            if (stage_tanks_ > 0) {
                // [Ours] the game looks in ten places and then does without; ours keeps trying for 10 s.
                if (tank_timer_.up()) tank_wanted_ = true;
                if (tank_wanted_ && tank_tries_ > 10.f) event_tank(false, true);
            } else if (tank_due_) {
                if (tank_seen) tank_due_ = false;
            } else if (tanks_awake_ <= 0) {
                next_stage();
            }
            return option(kShouldAllowMobsWithTank, 0) == 0;
        case FinaleStage::CustomDelay:
            if (state_timer_.on && state_timer_.up()) next_stage();
            return true;
        case FinaleStage::CustomScripted:
            if (ends_asked_ <= 0 || stage_t_ < option(kMinimumStageTime, 1.f)) return false;
            --ends_asked_;
            end_local_script();
            next_stage();
            return true;

        // The gauntlet: mobs from in front without end, later when the survivors take their time; a
        // Tank at the first GauntletStopPanic; after the second they only chase them to the rescue.
        case FinaleStage::GauntletStart:
            tank_came_ = false;
            set_state(FinaleStage::GauntletHorde);
            spawn_mob(mob_size());
            mob_timer_ = rand_range(mob_interval_min(), mob_interval_max());
            return true;
        case FinaleStage::GauntletHorde:
            if (mob_timer_ > mob_interval_max()) mob_timer_ = rand_range(mob_interval_min(), mob_interval_max());
            if (mob_timer_ > 0) return true;
            if (bonus_ > 0) bonus_timer_.start(bonus_);
            set_state(FinaleStage::GauntletBonusTime);
            return true;
        case FinaleStage::GauntletBonusTime:
            if (!bonus_timer_.up()) return true;
            bonus_timer_.stop();
            mob_timer_ = rand_range(mob_interval_min(), mob_interval_max());
            pending_ = 0;
            spawn_mob(mob_size());
            set_state(FinaleStage::GauntletHorde);
            return true;
        case FinaleStage::GauntletBossIncoming:
            // Until the last common is dead, or they run on.
            if (living_ > 0 && !kited()) return true;
            kite_flow_ = progress_flow();
            set_state(FinaleStage::GauntletBoss);
            return true;
        case FinaleStage::GauntletBoss:
            if (kited()) {
                set_state(FinaleStage::GauntletHorde);
            } else if (tank_due_) {
                if (tanks_awake_ > 0) tank_came_ = true;
                if (tank_timer_.up()) tank_due_ = false;
            } else if (tanks_awake_ <= 0) {
                if (tank_came_) set_state(FinaleStage::GauntletHorde);
                else tank_wanted_ = true;
            }
            return true;
        case FinaleStage::GauntletEscape:
            if (tank_due_ && (tanks_awake_ > 0 || tank_timer_.up())) {
                tank_due_ = false;
                tank_timer_.stop();
            }
            if (tanks_awake_ <= 0) {
                if (!tank_timer_.on) tank_timer_.start(20.f);
                else if (tank_timer_.up()) tank_wanted_ = true;
            }
            if (mob_timer_ > 0) return true;
            mob_timer_ = mob_interval_min();
            pending_ = 0;
            spawn_mob(mob_size());
            return true;
        case FinaleStage::None:
        case FinaleStage::Won:
            break;
    }
    return true;
}

bool Director::kited() const { return reached_ > kite_flow_ + option(kCustomTankKiteDistance, tune.gauntlet_kite); }

// [Bin] (0x10289000) every 500 units on, the next mob of a gauntlet comes in a second; every 10 s
// without gives 5 s more of a rest before it, 30 at most.
void Director::step_gauntlet_bonus() {
    if (event_ != Event::Gauntlet) return;
    if (reached_ > gauntlet_flow_) {
        bonus_ = 0;
        gauntlet_flow_ = reached_ + option(kGauntletMovementThreshold, tune.gauntlet_threshold);
        gauntlet_timer_.start(option(kGauntletMovementTimerLength, tune.gauntlet_timer));
        bonus_timer_.stop();
        mob_timer_ = 1.f;
    }
    if (!gauntlet_timer_.up()) return;
    gauntlet_timer_.start(option(kGauntletMovementTimerLength, tune.gauntlet_timer));
    bonus_ += option(kGauntletMovementBonus, tune.gauntlet_bonus);
    const float most = option(kGauntletMovementBonusMax, tune.gauntlet_bonus_max);
    if (bonus_ > most) bonus_ = most;
}

// The Tank the event asked for has been placed, or (`none`) never will be.
void Director::event_tank(bool ok, bool none) {
    if (state_ == FinaleStage::HordeEscape) {  // [Bin] found a place or not, 5 s to the next try
        tank_wanted_ = false;
        state_timer_.start(tune.finale_stage_delay);
        return;
    }
    if (!ok && !none) return;  // again on the next update
    tank_wanted_ = false;
    tank_due_for_ = 0;
    switch (state_) {
        case FinaleStage::HordeAttack1:
        case FinaleStage::HordeAttack2:
            tank_due_ = ok;
            set_state(state_ == FinaleStage::HordeAttack1 ? FinaleStage::HalftimeBoss : FinaleStage::FinalBoss);
            break;
        case FinaleStage::CustomTank:
            tank_due_ = tank_due_ || ok;
            --stage_tanks_;
            tank_timer_.start(tune.finale_tank_spacing);
            break;
        case FinaleStage::GauntletBoss:
            tank_due_ = ok;
            tank_came_ = none;
            tank_timer_.start(5.f);
            break;
        case FinaleStage::GauntletEscape:
            tank_due_ = ok;
            tank_timer_.start(ok ? 5.f : 20.f);
            break;
        default:
            break;
    }
}

void Director::advance_finale() {
    if (in_finale() && !won_) next_stage();
    else if (event_ == Event::ScriptedPanic) next_stage();
}

// [Bin] each one counts, whatever the stage: a scripted stage begun later uses up the ones before.
void Director::end_custom_stage() { ++ends_asked_; }

// [Bin] (0x1028acb0)
void Director::gauntlet_stop() {
    if (event_ != Event::Gauntlet || (state_ != FinaleStage::GauntletHorde && state_ != FinaleStage::GauntletBonusTime)) return;
    if (tank_came_) {
        tank_due_ = false;
        tank_timer_.stop();
        set_state(FinaleStage::GauntletEscape);
        return;
    }
    tank_due_ = false;
    pending_ = 0;
    kite_flow_ = progress_flow();
    set_state(FinaleStage::GauntletBossIncoming);
}

void Director::escape_finished() {
    if (!in_finale() || won_) return;
    won_ = true;
    finale_changed_ = true;
    custom_ = nullptr;
    stage_ = 0;
    panic_ = Panic();
    pending_ = 0;
    tank_wanted_ = false;
    out_ |= kEscapeVehicleLeaving | kFinaleWon;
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
        if (finale_def_ && finale_def_->code == kCodeGenerator && in_finale()) {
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
    const int cur = custom_ ? stage_ : -1;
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

void Director::step_scripts() {
    if (vm_scripts_) return;  // v0.56.1: the game's scripts do this themselves (their Update())
    // [Data] director_gauntlet RecalculateLimits(): the mob grows with progress over the bridge
    // (BridgeSpan 20000) from 5 to 20, plus up to 15 more for moving fast (50 to 200 units/s);
    // the limit is 1.5 mobs, at most 30.
    if (finale_def_ && finale_def_->code == kCodeGauntlet && event_ == Event::Gauntlet) {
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
    if (finale_def_ && finale_def_->code == kCodeGenerator && custom_ && stage_ >= 1 && state_ == FinaleStage::CustomDelay) {
        const bool calm = !in_combat_ && pending_ < 1;
        if (gen_queued_ > 0 && calm && living_ < 5) {
            --gen_queued_;
            advance_finale();
            return;
        }
        if (stage_ > 1 && stage_ < 7 && stage_ != gen_last_vo_stage_ && gen_presses_ < 3 && gen_queued_ == 0 && calm && living_ < 1) {
            gen_last_vo_stage_ = stage_;
            out_ |= kUserDefinedScriptEvent1;
        }
    }
}

// v0.66.0 threats ----------------------------------------------------------------------------------

void Director::shuffle_deck(Threat last) {
    deck_[0] = Threat::Witch, deck_[1] = Threat::Tank, deck_[2] = Threat::Nothing;
    for (int i = 2; i > 0; --i) std::swap(deck_[i], deck_[static_cast<int>(rand01() * static_cast<float>(i + 1)) % (i + 1)]);
    // Never two Tanks in a row.
    if (last == Threat::Tank && deck_[0] == Threat::Tank) std::swap(deck_[0], deck_[rand01() < 0.5f ? 1 : 2]);
    card_ = 0;
}

Director::Threat Director::threat_card(bool finale_area) {
    if (event_ != Event::None || survival_mode_ || finale_area || option(kProhibitBosses, 0) != 0) return Threat::Refused;
    const int no = static_cast<int>(option(kDisallowThreatType, 0));  // [Bin] ZOMBIE_WITCH 7, ZOMBIE_TANK 8
    for (;;) {
        const Threat c = deck_[card_];
        if (c == Threat::Nothing || (c == Threat::Witch && no != 7) || (c == Threat::Tank && no != 8 && !threat_tank_ && rand01() < 0.75f)) return c;
        if (++card_ == 3) shuffle_deck(Threat::Nothing);
    }
}

void Director::threat_placed(Threat t, bool ok) {
    if (!ok || t == Threat::Refused) return;
    if (t == Threat::Tank) threat_tank_ = true;
    if (++card_ == 3) shuffle_deck(t);
}

// v0.51 bosses ------------------------------------------------------------------------------------

void Director::plan_bosses(int kind, float max_flow, const float* chapter) {
    max_flow_ = max_flow;
    boss_on_[0] = boss_on_[1] = false;
    if (max_flow <= 0) return;
    // [Bin] the cvars by map: versus_boss_flow_min/max (0.25..0.9), _intro (0.5..0.75), _finale
    // (0.25..0.6); versus_tank_chance / versus_witch_chance 0.75, _intro 0.3, _finale 0.1.
    float lo = 0.25f, hi = 0.9f, tank_p = 0.75f, witch_p = 0.75f;
    if (kind == 0) lo = 0.5f, hi = 0.75f, tank_p = witch_p = 0.3f;
    else if (kind == 2) lo = 0.25f, hi = 0.6f, tank_p = witch_p = 0.1f;
    bool apart = kind != 1;
    if (chapter) {  // v1.1.0 [Data] the chapter's own versus_boss_spawning
        if (chapter[0] >= 0) lo = chapter[0];
        if (chapter[1] >= lo) hi = chapter[1];
        if (chapter[2] >= 0) tank_p = chapter[2];
        if (chapter[3] >= 0) witch_p = chapter[3];
        if (chapter[4] >= 0) apart = chapter[4] == 0;
    }
    // [Bin] the Witch is rolled, then the Tank; on a first or finale map a Witch means no Tank.
    const bool witch = rand01() < witch_p;
    bool tank = rand01() < tank_p;
    if (witch && apart) tank = false;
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
    for (int k = 0; k < 2; ++k) kept_on_[k] = boss_on_[k], kept_frac_[k] = boss_frac_[k];
}

void Director::same_bosses(float max_flow) {
    max_flow_ = max_flow;
    for (int k = 0; k < 2; ++k) boss_on_[k] = max_flow > 0 && kept_on_[k], boss_frac_[k] = kept_frac_[k];
}

void Director::boss_placed(special::Class c, bool ok, bool none) {
    if (c == special::Class::Tank && sv_.tank_pending && tanks_left_ > 0) {  // v0.57.1
        if (ok) {
            --tanks_left_;
            survival_tank_placed();
        } else if (none) {
            --tanks_left_;
            sv_.tank_pending = false;  // [Bin] tried again on the next update
        }
        return;
    }
    if (c == special::Class::Tank && tank_wanted_) return event_tank(ok, none);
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
    // A finale's or a survival round's Tanks: near the survivors.
    if (tanks_left_ > 0 || tank_wanted_) {
        o->boss = special::Class::Tank;
        o->boss_flow = -1;
        return;
    }
    if (boss_retry_t_ > 0) boss_retry_t_ -= dt;
    // [Bin] the map's boss: none before the survivors leave the start, while a finale runs (its
    // own Tanks), with ProhibitBosses (or director_no_bosses), or while a Tank lives. When the
    // survivors' flow + versus_boss_buffer (2200) reaches its flow, it goes in at that flow + 2200.
    if (survival_mode_) return;  // v0.57.1 survival: its own Tanks only
    if (ev.in_start_area || flow_ < 0 || max_flow_ <= 0 || boss_retry_t_ > 0) return;
    if (in_finale() || option(kProhibitBosses, 0) != 0 || tanks_alive_ > 0) return;
    constexpr float kBuffer = 2200.f;
    for (int k = 0; k < 2; ++k) {
        if (!boss_on_[k]) continue;
        if ((k == 0 ? tank_limit() : witch_limit()) == 0) continue;
        if (flow_ + kBuffer < boss_frac_[k] * max_flow_) continue;
        o->boss = k == 0 ? special::Class::Tank : special::Class::Witch;
        o->boss_flow = flow_ + kBuffer < max_flow_ ? flow_ + kBuffer : max_flow_;
        return;
    }
}

}  // namespace director

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The AI Director's pacing: how worn down the survivors are, when to build up the threat, hold it
// at its peak, back off and let them relax, when a mob comes, and how the map's events and finales
// run. v0.66.0 follows the game's own rules (docs/SPEC_director.md), written from facts read in
// server.dll; nothing is copied from it.
//
// Sources:
// - [Bin] every numeric default below is the game's own cvar default, read from server.dll as
//   data (name = cvar), and so are the rules, unless marked otherwise.
// - [Data] what the game's scripts set.
// - [Ours] our own choice, noted where it is used.
//
// In short:
// - Each survivor's intensity (game/stress.h) rises with what happens to it; the highest one
//   drives the tempo BUILD_UP -> SUSTAIN_PEAK -> PEAK_FADE -> RELAX.
// - Mobs come on a timer, in BUILD_UP only, and grow the longer the last one is ago. What a mob, a
//   panic wave or a Boomer's bile asks for goes into one count of infected still to come, and they
//   arrive as CommonLimit leaves room.
// - A panic event runs INITIAL_DELAY -> MEGA_MOB -> WAIT_FOR_COMBAT_TO_END -> PAUSE -> MEGA_MOB
//   ... -> DONE.
// - A finale is one of three: the standard one, a gauntlet, or the stages its script lists (a
//   scripted panic runs the same way). Its states have the game's numbers (the scripts' FINALE_*).
// - Director scripts (game/director_scripts.h, clean-room versions of the game's VScripts, used
//   only without the game's own): DirectorOptions come in layers, see option().
//
// Platform-independent and host-tested; the app turns its orders into spawns.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "director_scripts.h"
#include "special_class.h"
#include "stress.h"

namespace director {

struct Tuning {
    // Tempo.
    float intensity_threshold = 0.9f;        // director_intensity_threshold: a peak
    float relax_threshold = 0.9f;            // director_intensity_relax_threshold
    float relax_allow_wanderers[4] = {0.3f, 0.3f, 0.5f, 0.8f};  // ..._allow_wanderers_threshold (easy, normal; _hard, _expert)
    float intensity_decay_time = 30.f;       // intensity_decay_time: seconds from 1 to 0
    float build_up_min_interval = 15.f;      // director_build_up_min_interval
    float sustain_peak_min = 3.f, sustain_peak_max = 5.f;   // director_sustain_peak_min/max_time
    float relax_min = 30.f, relax_max = 45.f;               // director_relax_min/max_interval
    float relax_max_flow_travel = 3000.f;    // director_relax_max_flow_travel
    // Mobs (index: easy, normal, hard, expert).
    float mob_min_interval[4] = {120.f, 90.f, 90.f, 90.f};    // z_mob_spawn_min_interval_*
    float mob_max_interval[4] = {240.f, 180.f, 180.f, 180.f}; // z_mob_spawn_max_interval_*
    int mob_min_size = 10, mob_max_size = 30;                 // z_mob_spawn_min/max_size
    float wander_density = 0.03f;  // v1.0.6 [Bin] 0x10265ef0 z_wandering_density
    bool no_mobs = false;                    // v1.0.6 director_no_mobs: none that come by the clock
    float mob_recharge_rate = 0.0025f;       // z_mob_recharge_rate
    int mobs_behind_chance = 75;             // z_spawn_mobs_behind_chance (percent)
    int mob_notify = 10;                     // z_mob_min_notify_count: a mob the survivors hear of
    float tank_bypass_travel = 1500.f;       // director_tank_bypass_max_flow_travel
    // Where and how many.
    float spawn_range = 1500.f;              // z_spawn_range
    float safety_range = 550.f;              // z_spawn_safety_range: never closer
    float discard_range = 2500.f;            // z_discard_range: out-of-sight infected removed beyond
    int common_limit = 30;                   // z_common_limit
    // [Ours, Vita] a hard cap on living commons over every layer (cvar, scripts, finale stages):
    // the PS Vita's budget. A mob or a panic wave still totals its size: the rest wait their turn.
    int vita_common_cap = 25;
    // Panic events and finales.
    int mega_mob_size = 50;                  // z_mega_mob_size: one panic wave
    float panic_pause_min = 5.f, panic_pause_max = 7.f;     // director_panic_wave_pause_min/max
    int finale_panic_waves = 2;              // director_finale_panic_waves
    float finale_stage_delay = 5.f;          // director_finale_stage_delay
    float finale_tank_spacing = 10.f;        // director_custom_finale_tank_spacing
    // The gauntlet (director_gauntlet_*).
    float gauntlet_threshold = 500.f, gauntlet_timer = 10.f, gauntlet_bonus = 5.f, gauntlet_bonus_max = 30.f;
    float gauntlet_kite = 3000.f;
    // v0.50: special infected (coop).
    int max_specials = 3;                    // z_minion_limit: living specials at once
    int class_limit[special::kClassCount] = {1, 1, 1, 1, 1, 1, 1, 1, 1};  // z_smoker_limit .. z_charger_limit, by special::Class (v1.1.0 each its own)
    int team_specials = 4;                   // v1.1.0 z_max_player_zombies: in the modes with teams, instead of MaxSpecials
    float team_respawn = 20.f;               // ... and versus_special_respawn_interval
    float special_initial_min = 30.f;        // director_special_initial_spawn_delay_min
    float special_initial_max = 60.f;        // director_special_initial_spawn_delay_max
    float special_respawn = 45.f;            // director_special_respawn_interval: a class after its last one died
    // [Ours, your brief] at most two of the pinning classes (Smoker, Hunter, Jockey, Charger) at once.
    int max_dominators = 2;                  // v0.59.1 [Bin] DominatorLimit's default
    // v0.59.1 [Bin] a class not allowed now is looked at again 20 s later; one with no place found, 5 s.
    float special_class_retry = 20.f;
    float special_place_retry = 5.f;
    float special_battlefield_respawn = 10.f;  // director_special_battlefield_respawn_interval
};

// [Bin] a panic event's stages (server.dll's director log text).
enum class PanicStage : uint8_t { InitialDelay, MegaMob, WaitForCombatToEnd, Pause, Done };
// v0.66.0 [Data] the finale states, with the game's numbers (its scripts' FINALE_* constants); a
// scripted panic uses the CUSTOM ones too.
enum class FinaleStage : int8_t {
    None = -1,
    HordeAttack1 = 1, HalftimeBoss = 2, HordeAttack2 = 4, FinalBoss = 5, HordeEscape = 6,
    CustomPanic = 7, CustomTank = 8, CustomScripted = 9, CustomDelay = 10,
    GauntletStart = 12, GauntletHorde = 13, GauntletBonusTime = 14, GauntletBossIncoming = 15, GauntletBoss = 16, GauntletEscape = 17,
    Won = 100,  // [Ours] the rescue has left
};
const char* panic_stage_name(PanicStage s);
const char* finale_stage_name(FinaleStage s);
// [Bin] what is on: the finales by trigger_finale's "type", or a ScriptedPanicEvent. A plain panic
// event is none of them.
enum class Event : uint8_t { Standard = 0, Gauntlet = 1, Custom = 2, ScriptedPanic = 3, Scavenge = 4, None = 5 };

// What the app passes on to the map's entities and the scripts (Orders::out bits).
enum Out : uint32_t {
    // [Bin] the game event "panic_event_finished". (info_director's OnPanicEventFinished is in the
    // game's data, but nothing in server.dll ever fires it.)
    kPanicEventFinished = 1,
    kCustomPanicStageFinished = 2,  // info_director OnCustomPanicStageFinished: before every stage of a script, the first too
    kFinalePause = 4,               // trigger_finale FinalePause (between a finale's waves and stages)
    kFinaleEscapeStarted = 8,       // trigger_finale FinaleEscapeStarted
    kEscapeVehicleLeaving = 16,     // trigger_finale EscapeVehicleLeaving
    kFinaleWon = 32,                // trigger_finale FinaleWon: the campaign is over
    kUserDefinedScriptEvent1 = 64,  // info_director OnUserDefinedScriptEvent1 (Director.UserDefinedEvent1)
    kPanicEventStarted = 128,       // v0.66.0 the game event "create_panic_event"
};

enum class Phase : uint8_t { BuildUp, SustainPeak, PeakFade, Relax };
const char* phase_name(Phase p);

// What happened since the last step.
// v0.62.4 the survivors the director watches at most (4, and the L4D1 set beside them).
constexpr int kMaxTeam = 8;

struct SurvivorEvents {
    bool alive = true;   // standing, down or hanging
    stress::Felt felt;   // v0.66.0 what wore it down
};

struct Events {
    // v0.62.4 every survivor, by a fixed slot each (the same survivor in the same slot every
    // step). team_n 0: one survivor that nothing happens to.
    SurvivorEvents team[kMaxTeam];
    int team_n = 0;
    float flow = -1;            // the furthest living survivor's (nav distance from the start), -1 unknown
    float speed = 0;            // the lead survivor's horizontal speed (units/s)
    // v0.43.2: no survivor has left the starting safe area yet: nothing comes until one has.
    bool in_start_area = false;
    // v0.66.0 [Bin]
    bool in_checkpoint = false;  // a living survivor stands in a CHECKPOINT area
    bool in_combat = false;      // a survivor is fighting (sbot::Combat)
    bool one_in_arena = false;   // a living survivor stands in a FINALE or BATTLEFIELD area ...
    bool all_in_arena = false;   // ... every one does
    bool all_in_finale = false;  // v1.0.6 every one stands in a FINALE area
    bool biled = false;          // a living survivor is covered in a Boomer's bile
    int tanks_awake = 0;         // living Tanks that are not calm
    // v0.50: living special infected by class, and those that died this step.
    int specials_alive[special::kClassCount] = {};
    int specials_died[special::kClassCount] = {};
};

// What the app should do this step.
// v0.59.1 [Bin] where a mob may come from (ZombieManager's spawn area collection):
// - Normal: the areas around the survivors, never a FINALE area;
// - NearFinale: the same areas, only FINALE ones (a gauntlet finale);
// - FinaleList: the map's FINALE areas, wherever they are (a finale);
// - FinaleListOrNormal: the same, else the areas around the survivors (a survival round);
// - Any: the areas around the survivors (EnforceFinaleNavSpawnRules 0);
// - Battlefield (v0.66.0): the map's BATTLEFIELD areas (a panic event that began in an arena).
enum class MobAreas : uint8_t { Normal, NearFinale, FinaleList, FinaleListOrNormal, Any, Battlefield };

struct Orders {
    // v0.66.0 infected of mobs, panic waves and bile still to come: as many as fit now, all of them
    // rushing in; report with mob_placed.
    int mob = 0;
    int mob_direction = kSpawnAnywhere;     // MobDirection: which side of the survivors
    bool mob_afresh = false;                // a new mob: where it comes from is chosen again
    MobAreas mob_areas = MobAreas::Normal;
    // v0.66.0 wandering infected may appear now, up to CommonLimit (not while an event runs); and
    // whether the director allows them at all: those it does not are removed as soon as nobody sees them.
    bool wanderers = false, wanderers_allowed = true;
    int common_limit = 30;      // CommonLimit: never more commons than this
    float spawn_range = 1500;   // ZombieSpawnRange: how far away infected appear
    float discard_range = 2500; // v0.66.0 ZombieDiscardRange: out of sight beyond it they are removed
    int reserved_wanderers = 0; // NumReservedWanderers: this many wanderers are not removed before they are passed
    bool mega_mob_warning = false;  // the survivors hear a mega mob coming
    uint32_t out = 0;           // Out bits
    // v0.66.0 [Bin] how the places for them all are chosen (game/mob_areas.h, area_state.h).
    bool event = false;             // an event, a survival round or an arena panic is on
    bool gauntlet = false, gauntlet_escape = false;
    bool ignore_clear = false;      // ShouldIgnoreClearStateForSpawn
    bool constrain_large = true;    // ShouldConstrainLargeVolumeSpawn
    bool in_fog = false;            // ZombieSpawnInFog
    bool dont_clear = false;        // ZombieDontClear
    float behind = 0;               // SpawnBehindSurvivorsDistance
    int special_direction = -1;     // PreferredSpecialDirection; -1 none
    // v0.50: a special infected to place now (None: none); report with special_placed.
    special::Class special = special::Class::None;
    // v0.51: a Tank or Witch to place now (None: none); report with boss_placed. boss_flow >= 0:
    // on the map's flow there (ahead of the survivors, out of their sight); < 0: near the
    // survivors out of sight (a finale's Tanks).
    special::Class boss = special::Class::None;
    float boss_flow = -1;
};

class Director {
public:
    // difficulty: 0 easy .. 3 expert. seed: random state.
    void start(int difficulty, uint32_t seed);
    Orders update(float dt, const Events& ev, int living_commons);

    // v0.62.4 the highest of the living survivors' intensities.
    float intensity() const;
    float intensity_of(int slot) const { return slot >= 0 && slot < kMaxTeam ? stress_[slot].value : 0.f; }
    Phase phase() const { return phase_; }
    float phase_time() const { return phase_t_; }
    float mob_timer() const { return mob_timer_; }
    // v1.0.6 [Bin] 0x10425ee0: the calm after a peak, in which the special infected keep out of sight.
    bool calm() const { return difficulty_ <= 1 && (phase_ == Phase::PeakFade || phase_ == Phase::Relax) && !(tanks_awake_ > 0 && tank_bypassed()); }
    int mob_size() const;                     // of the next mob
    // v0.66.0 [Bin] a chapter's mob timer goes on in the next one: what was left of it, at least
    // 30 s, counts from the moment the survivors leave the saferoom. After start().
    void carry_mob_timer(float left) { carried_ = left; }

    // Map events.
    void set_map(const char* map) { map_ = map ? map : ""; }  // finds "<map>_finale"
    // PanicEvent, or ForcePanicEvent. [Bin] the first is refused for 90 s after the last of either.
    void panic_event(bool forced);
    // v0.57.1 [Bin] survival (server.dll 0x1028e640 / 0x1028eee0): in a survival mode the
    // info_director's PanicEvent starts the round (0x1028e9f0) instead of a panic.
    void set_survival(bool on) { survival_mode_ = on; }
    bool survival_mode() const { return survival_mode_; }
    bool survival_running() const { return sv_.on; }
    float survival_time() const { return sv_.clock; }   // seconds since the round started
    int survival_wave() const { return sv_.wave; }
    bool take_survival_start() {                         // the round just started (once)
        const bool s = sv_started_now_;
        sv_started_now_ = false;
        return s;
    }
    void survival_start();
    // v0.66.0 [Bin] scavenge and the modes based on versus keep the tempo in BUILD_UP.
    void set_tempo_locked(bool on) { locked_mode_ = on; }
    void scripted_panic(const char* name);    // ScriptedPanicEvent: the script's stages
    // v0.56.1: a ScriptedPanicEvent whose stages the game's script gave (main.cpp reads them from
    // the VM; none: it ends at once).
    void scripted_panic_def(const ScriptDef* s);
    // v0.56.1 [Bin] the game's own scripts run in the VM and are the only source of scripts:
    // options and stages come from them (set_script_options, set_finale_override,
    // scripted_panic_def), a scripted stage's script is loaded by on_scripted_stage, and none of
    // our hand-written versions (director_scripts.cpp: options, fires, special code) is used.
    void set_vm_scripts(bool on) { vm_scripts_ = on; }
    // v0.56.1: true once after a finale's state was set (a stage began or the finale moved on),
    // for the game's finale music rule (main.cpp; [Bin] server.dll 0x1028a3b0 runs on every set,
    // not for a scripted panic).
    bool take_finale_change() {
        const bool c = finale_changed_;
        finale_changed_ = false;
        return c;
    }
    bool vm_scripts() const { return vm_scripts_; }
    // v0.56.1 [Bin] a scripted stage's script (A_CustomFinaleValue<N>): LocalScript is emptied
    // and the script runs into it (server.dll 0x1026af40), before OnBeginCustomFinaleStage.
    void (*on_scripted_stage)(const char* script) = nullptr;
    bool begin_script(const char* name);      // replaces the running script; false: no such script
    void end_script();
    // v0.66.0 the game empties LocalScript here (a scripted stage or panic is over).
    void (*on_end_script)() = nullptr;
    // v0.53: DirectorOptions read from the game's own scripts in the VM (game/vscript.h).
    // `local`: the running script's (LocalScript); replaces our version's options while set.
    // `map`: the map script's (MapScript), under the local and finale ones, over director_base.
    void set_script_options(const Options* local, const Options* map);
    // v0.56.1 [Bin] all four layers, as director_base's GetDirectorOptions() stacks them:
    // ChallengeScript over LocalScript over MapScript over DirectorScript (director_base).
    void set_script_options(const Options* challenge, const Options* local, const Options* map, const Options* dir);
    // v0.66.0 a mutation's own (mutation_key_name): before all of them. Numbers below 0 are not set.
    void set_mutation_options(const Options& o) { mutation_ = o; }
    // v0.66.0 [Bin] (0x10264b00, 0x10264b60) no more Tanks awake, or Witches, than this; below 0: no limit.
    int tank_limit() const { return static_cast<int>(option(kTankLimit, -1.f)); }
    int witch_limit() const { return static_cast<int>(option(kWitchLimit, -1.f)); }
    void finale_start(int type);              // trigger_finale "type"
    void gauntlet_stop();                     // GauntletStopPanic
    void escape_finished();                   // FinaleEscapeFinished
    void advance_finale();                    // AdvanceFinaleState: the next finale stage now
    void end_custom_stage();                  // EndCustomScriptedStage
    // v0.53.2: the game scripts' Director.ResetMobTimer() / PlayMegaMobWarningSounds().
    void reset_mob_timer() { mob_timer_ = 0; }
    // v0.53.3: the finale built from the game's own finale script (main.cpp), used by the next
    // finale_start instead of our version (null: ours). Must outlive the finale.
    void set_finale_override(const ScriptDef* s) { finale_override_ = s; }
    // v0.53.3: called as each custom stage begins (1-based number, the stage's STAGE_ type), as
    // the game calls the finale script's OnBeginCustomFinaleStage(num, type).
    void (*on_stage)(int num, int type) = nullptr;
    int tanks_alive() const { return tanks_alive_; }
    void mega_mob_warning() { warning_ = true; }
    // RunScriptCode: a call into the running scripts ("...LocalScript.EndDelay()"). False:
    // nothing here implements it.
    bool script_call(const char* code);
    void mob_placed(int n);                   // how many of Orders::mob were placed
    void mob_back(int n) { pending_ += n; }   // v0.66.0 [Bin] stuck on their way to one covered in bile: they come again
    // v0.50: Orders::special was placed (false: no room found; asked again later).
    void special_placed(special::Class c, bool ok);
    // v0.66.0 [Bin] co-op's Witches and Tanks: a threat area of the map (game/wanderers.h) has come
    // near the survivors for the first time. What waits there is the next card of a deck of three, a
    // Witch, a Tank and nothing, shuffled again when it is used up (0x10274ce0, 0x10266120,
    // 0x1025e150). A Tank's card counts three times in four, and only until one has come in this map.
    // Refused: not now (an event, survival, ProhibitBosses, a FINALE area): the area keeps its mark.
    enum class Threat : uint8_t { Refused, Nothing, Witch, Tank };
    Threat threat_card(bool finale_area);
    void threat_placed(Threat t, bool ok);    // the card was used; false: there was no place for it
    // WanderingZombieDensityModifier: wanderers a unit of the map's route.
    float wander_density() const { return option(kWanderingZombieDensityModifier, tune.wander_density); }
    // v0.51 [Bin] the boss plan, once per map, of the modes based on versus: whether this map gets a
    // Tank and a Witch and where along its flow (versus_boss_* and versus_tank/witch_chance*). `kind`:
    // 0 the campaign's first map, 1 a middle one, 2 its finale. max_flow: the nav mesh's.
    void plan_bosses(int kind, float max_flow, const float* chapter = nullptr);  // v1.1.0 `chapter`: [Data] its versus_boss_spawning (5 numbers, -1: the convar's)
    void same_bosses(float max_flow);  // v1.1.0 [Bin] the second half has them where the first had
    // Orders::boss was placed (false: no hidden spot there; tried again further on). `none`: the
    // class cannot be placed at all (no model): given up.
    void boss_placed(special::Class c, bool ok, bool none = false);
    float tank_flow() const { return boss_on_[0] ? boss_frac_[0] * max_flow_ : -1.f; }  // -1: none planned
    float witch_flow() const { return boss_on_[1] ? boss_frac_[1] * max_flow_ : -1.f; }
    // v0.66.0 [Bin] a survivor was covered in bile, and `told` infected within 1500 of it heard: a
    // mob makes up for those that did not.
    void vomit_mob(int told);
    // v0.59.1: the soonest a special class's own timer runs out (< 0 before they start).
    float special_timer() const;
    // v0.59.1 [Bin] the chapter's place in its campaign, for MaxSpecials' default: index 0-based,
    // count the campaign's chapters (0: not in a campaign).
    void set_progress(int chapter_index, int chapter_count);
    int max_specials_now() const { return max_specials(); }
    // v1.1.0 [Bin] 0x10265750, 0x10290550: a mode in which two teams play (all that is based on versus or scavenge, or lets
    // players be infected). How many of each class there may be, by special::Class.
    void set_teams(bool on) { teams_ = on; }
    // v1.1.0 [Bin] 0x1027444e: the Tank run in a mode with teams has no infected but its players' (director_allow_infected_bots is not
    // asked there).
    void set_no_infected_bots(bool on) { no_bots_ = on; }
    void class_limits(int out[special::kClassCount]) const;
    float special_respawn_now() const { return special_respawn(); }
    // EntFire calls the scripts made since the last call.
    void take_fires(std::vector<Fire>* out) { out->insert(out->end(), fires_.begin(), fires_.end()); fires_.clear(); }

    PanicStage panic_stage() const { return panic_.stage; }
    bool arena_panic() const { return panic_.battlefield && panic_.stage != PanicStage::Done; }  // v1.0.6 one goes on
    bool arena_done() const { return arena_done_; }                                              // ... has begun this round
    // The finale's state (None: no finale).
    FinaleStage finale_stage() const { return won_ ? FinaleStage::Won : in_finale() ? state_ : FinaleStage::None; }
    bool in_finale() const { return event_ != Event::None && event_ != Event::ScriptedPanic; }
    Event event() const { return event_; }
    const char* script_name() const { return local_ ? local_->name : ""; }
    const char* finale_script_name() const { return finale_def_ ? finale_def_->name : ""; }
    int finale_stage_number() const { return custom_ ? stage_ : 0; }  // 1-based; 0: none
    int mob_pending() const { return pending_; }
    // v0.66.0 how many mobs of at least z_mob_min_notify_count have been asked for this round.
    int mobs_called() const { return mobs_called_; }
    // v0.66.0 [Bin] 0x1035a9b0: every mob asked for is heard by the survivors, one from behind them otherwise
    // than the rest: 0 no mob since asked, 1 one, 2 one from behind.
    int take_mob_signal() { const int s = mob_signal_; mob_signal_ = 0; return s; }
    // A DirectorOptions value as the director sees it now (every layer).
    float option(Key k, float def) const;
    int common_limit() const;
    // v1.0.6 [Bin] (0x10264ba0) special infected may come now.
    bool specials_allowed() const;
    Tuning tune;

private:
    float rand01();
    float rand_range(float a, float b) { return a + (b - a) * rand01(); }
    int difficulty_ = 1;
    uint32_t rng_ = 0x9E3779B9u;
    // The survivors.
    stress::Level stress_[kMaxTeam];
    bool alive_[kMaxTeam] = {};
    float flow_ = -1;             // the furthest living survivor's
    float reached_ = -1;          // the furthest any has been
    int living_ = 0;              // commons
    bool in_combat_ = false, one_in_arena_ = false, all_in_arena_ = false, all_in_finale_ = false, biled_ = false;
    float speed_avg_ = 0;
    // [Bin] a countdown as the game's: one that is stopped counts as up.
    struct Timer {
        bool on = false;
        float left = 0;
        void start(float s) { on = true, left = s; }
        void stop() { on = false, left = 0; }
        void pass(float dt) { if (on) left -= dt; }
        bool up() const { return left <= 0; }
    };
    // The tempo.
    void step_tempo();
    void enter(Phase p, float seconds);
    Phase phase_ = Phase::BuildUp;
    float phase_t_ = 0;           // seconds in it
    float phase_left_ = 0;        // its timer (it runs on while the tempo is locked)
    float phase_flow_ = -1;       // the furthest survivor when it began (PEAK_FADE, RELAX); -1 unknown
    bool locked_mode_ = false;
    bool wanderers_allowed() const;
    // Mobs.
    bool left_ = false;           // the first survivor has left the starting safe area
    bool all_left_ = false;       // no living survivor stood in a CHECKPOINT since
    float carried_ = -1;          // the last chapter's mob timer
    float mob_timer_ = 0;
    float mob_size_ = 0, mob_speed_ = 0;
    int pending_ = 0;             // infected still to come, of every mob
    int direction_ = kSpawnAnywhere;
    bool afresh_ = false;
    int mobs_called_ = 0;
    int mob_signal_ = 0;
    void leave_start();
    void restart_mob_timer();
    void spawn_mob(int size);
    void step_mobs();
    bool mobs_allowed() const;
    int size_limit() const;       // CommonLimit before the Vita's cap
    float mob_interval_min() const { return option(kMobSpawnMinTime, tune.mob_min_interval[difficulty_]); }
    float mob_interval_max() const { return option(kMobSpawnMaxTime, tune.mob_max_interval[difficulty_]); }
    // Panic events.
    struct Panic {
        PanicStage stage = PanicStage::Done;
        float left = 0;           // the stage's timer
        int waves = 0, sent = 0;
        float mega_in = -1;       // the wave's mob comes in ... (< 0: none due)
        float again = 0;          // no event starts so soon after the last
        float ask_again = 0;      // ... nor for the map's PanicEvent
        bool warned = false;
        bool battlefield = false; // it began in an arena
    };
    Panic panic_;
    bool arena_done_ = false;     // an event has begun in an arena this round
    bool start_panic(int waves);  // 0: as many as the game gives a panic event
    void step_panic(float dt);
    void panic_done();
    // The event that is on, and its state.
    Event event_ = Event::None;
    FinaleStage state_ = FinaleStage::None;
    bool won_ = false;
    Timer state_timer_;
    void set_state(FinaleStage s);
    bool step_event();            // true: the timer's mobs wait
    bool pause_over();
    void start_escape();
    // The event's Tanks.
    bool tank_wanted_ = false;    // one to place now
    float tank_tries_ = 0;        // [Ours] for this long
    bool tank_due_ = false;       // placed, not seen awake yet
    float tank_due_for_ = 0;
    bool tank_came_ = false;      // one was awake
    Timer tank_timer_;            // to the next
    int stage_tanks_ = 0;         // a CUSTOM_TANK stage's still to come
    void event_tank(bool ok, bool none);
    // The gauntlet.
    float gauntlet_flow_ = 0, bonus_ = 0, kite_flow_ = 0;
    Timer gauntlet_timer_, bonus_timer_;
    void step_gauntlet_bonus();
    bool kited() const;
    float progress_flow() const { return reached_ > 0 ? reached_ : 0.f; }
    // The stages of a script.
    void load(const ScriptDef* s, Options* layer);  // a script's options, fires and timer reset
    void start_custom(const ScriptDef* s, Event e, float delay);
    void next_stage();
    void end_local_script();
    int stage_ = 0;               // 1-based; 0: before the first
    int ends_asked_ = 0;          // EndCustomScriptedStage came so often
    float stage_t_ = 0;
    std::vector<Stage> stages_;
    void step_scripts();          // our versions' own code (gauntlet, generators)
    void generator_pressed();
    // v0.57.1 [Bin] the survival round's state (server.dll's at director+0x640), cvar defaults
    // from its ConVars.
    struct Survival {
        bool on = false;
        float clock = 0;               // round time
        float horde_t = 0;             // next STAGE_MEGA_MOB
        float tank_t = 0;              // next Tank
        float special_stage_t = 0;     // next rise of the special limits
        float lull_t = -1;             // a lull's time left; < 0 none
        // smoker, boomer, hunter, charger, spitter, jockey, all specials
        int limit[7] = {1, 1, 1, 1, 1, 1, 3};
        int max_tank_stages = 3;
        float horde_interval = 60.f;   // survival_horde_stage_interval
        float tank_interval = 80.f;    // survival_tank_stage_interval
        float special_interval = 20.f; // survival_special_spawn_interval
        float lull_time = 15.f;        // survival_lull_time
        int wave = 1;
        int tanks_this_stage = 1;
        int tanks_spawned = 0;
        int tank_stages_per_lull = 1;
        int tank_stages_done = 0;
        int stage = 0;
        bool tank_pending = false;     // a Tank asked for, not yet placed
    };
    Survival sv_;
    bool survival_mode_ = false, sv_started_now_ = false;
    void step_survival(float dt);
    void survival_tank_placed();
    // Script options.
    std::string map_;
    Options base_, stage_opts_, finale_opts_, local_opts_, mutation_;
    Options vm_local_, vm_map_;  // v0.53
    Options vm_challenge_, vm_dir_;  // v0.56.1
    bool has_vm_challenge_ = false, vm_scripts_ = false, finale_changed_ = false;
    const ScriptDef* finale_override_ = nullptr;
    bool has_vm_local_ = false;
    const ScriptDef* local_ = nullptr;      // BeginScript (or a scripted stage's script)
    const ScriptDef* finale_def_ = nullptr; // the finale's script
    const ScriptDef* custom_ = nullptr;     // whose stages are running (a finale or a scripted panic)
    std::vector<Fire> fires_;
    uint32_t out_ = 0;
    bool warning_ = false;
    // v0.59.1 [Bin] specials: each class's own timer (started 30..60 s on leaving the start
    // area), the time since each class last died (< 0: never), the chapter's progress.
    void step_specials(float dt, const Events& ev, Orders* o);
    int max_specials() const;
    float special_respawn() const;
    // The threat deck.
    Threat deck_[3] = {Threat::Witch, Threat::Tank, Threat::Nothing};
    int card_ = 0;
    bool threat_tank_ = false;    // one has come
    void shuffle_deck(Threat last);
    bool class_started_ = false, teams_ = false, no_bots_ = false;
    float class_t_[special::kClassCount] = {};
    float since_death_[special::kClassCount] = {};
    int progress_ = 0;
    // v0.50.1 [Bin] the special slots: at least 3; a slot is held while its special lives and
    // counts down SpecialRespawnInterval after it dies. kSlotHeld marks a held slot.
    static constexpr int kMaxSlots = 8;
    static constexpr float kSlotHeld = 1e30f;
    float slot_t_[kMaxSlots] = {};
    float lost_t_ = 0;
    uint32_t special_rng_ = 0x2545F491u;  // their own random numbers: the mobs' draws stay as they were
    // c7m3_port_finale's generator state ([Data] its ButtonPressCount, QueuedDelayAdvances, ...).
    int gen_presses_ = 1, gen_queued_ = 0, gen_last_vo_stage_ = 0;
    // v0.51.5 [Data] the scavenge finale scripts' counters (GasCansTouched, GasCansPoured,
    // DelayTouchedOrPoured, DelayPoured; the last two reset when c1m4_delay loads).
    int gas_touched_ = 0, gas_poured_ = 0, delay_top_ = 0, delay_poured_ = 0;
    // v0.51 bosses: the planned Tank [0] and Witch [1] (fraction of max_flow_), a survival round's
    // Tanks still to place, those alive.
    bool boss_on_[2] = {false, false};
    float boss_frac_[2] = {0, 0};
    bool kept_on_[2] = {false, false};  // v1.1.0 (same_bosses)
    float kept_frac_[2] = {0, 0};
    float max_flow_ = 0;
    float boss_retry_t_ = 0;
    int tanks_left_ = 0;
    int tanks_alive_ = 0;
    int tanks_awake_ = 0;
    float tank_woke_flow_ = 0;    // v0.66.0 [Bin] the furthest survivor when the first of them woke
    bool tank_bypassed() const { return flow_ > tank_woke_flow_ + tune.tank_bypass_travel; }
    void step_bosses(float dt, const Events& ev, Orders* o);
};

}  // namespace director

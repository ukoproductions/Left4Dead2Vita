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
// Map events (the map's info_director and trigger_finale inputs, given by the app):
// - [Bin] panic events run the stage machine named in server.dll's log text: MEGA_MOB ->
//   WAIT_FOR_COMBAT_TO_END -> PAUSE (director_panic_wave_pause_min/max) -> MEGA_MOB ... -> DONE.
//   A wave is z_mega_mob_size infected. A finale runs FINALE_HORDE_ATTACK_1, HALFTIME_BOSS,
//   HORDE_ATTACK_2, FINAL_BOSS, HORDE_ESCAPE with director_finale_panic_waves waves per horde
//   stage and director_finale_stage_delay between stages (a finale with no script of its own);
//   type 1 is a gauntlet (director_gauntlet until GauntletStopPanic).
// - Director scripts (game/director_scripts.h, clean-room versions of the game's VScripts):
//   DirectorOptions come in layers, the BeginScript script over the finale's script over the
//   finale stage's options over director_base over the cvars ([Data] c4m5's finale deletes a key
//   from LocalScript to let its own through; [Ours] the stage layer's place). A finale script's
//   A_CustomFinale stages run in order (FINALE_CUSTOM_PANIC / TANK / DELAY / SCRIPTED, [Data]
//   director_base's stage names), then the escape. Tanks and Witches do not exist yet: tank
//   stages end at once.
//
// Platform-independent and host-tested; the app turns its orders into spawns
// (InfectedCrowd::spawn_mob / spawn_away). Specials and bosses are not here.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "director_scripts.h"
#include "special_class.h"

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
    // [Ours, Vita] a hard cap on living commons over every layer (cvar, scripts, finale stages):
    // the PS Vita's budget. Mobs are no bigger than this either; a panic wave (z_mega_mob_size)
    // still totals its size, arriving in batches as slots free up.
    int vita_common_cap = 25;
    int background_limit = 20;               // z_background_limit: wanderers
    // Panic events and finales.
    int mega_mob_size = 50;                  // z_mega_mob_size: one panic wave
    float panic_pause_min = 5.f, panic_pause_max = 7.f;     // director_panic_wave_pause_min/max
    int finale_panic_waves = 2;              // director_finale_panic_waves
    float finale_stage_delay = 5.f;          // director_finale_stage_delay
    float horde_batch_interval = 1.f;        // [Ours] a wave arrives in batches this often
    int horde_batch = 10;                    // [Ours] ...of at most this many
    // v0.50: special infected (coop).
    int max_specials = 3;                    // z_minion_limit: living specials at once
    int class_limit = 1;                     // z_smoker_limit .. z_charger_limit (all 1)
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

// [Bin] stage names (server.dll's director log text).
enum class PanicStage : uint8_t { None, MegaMob, WaitForCombatToEnd, Pause };
enum class FinaleStage : uint8_t {
    None, HordeAttack1, HalftimeBoss, HordeAttack2, FinalBoss, HordeEscape, Gauntlet, Scavenge, Won,
    CustomPanic, CustomTank, CustomDelay, CustomScripted,
};
const char* panic_stage_name(PanicStage s);
const char* finale_stage_name(FinaleStage s);

// Outputs the app fires on the map's entities (Orders::out bits).
enum Out : uint32_t {
    kPanicEventFinished = 1,        // info_director OnPanicEventFinished
    kCustomPanicStageFinished = 2,  // info_director OnCustomPanicStageFinished (a scripted wave ended)
    kFinalePause = 4,               // trigger_finale FinalePause (between finale stages)
    kFinaleEscapeStarted = 8,       // trigger_finale FinaleEscapeStarted
    kEscapeVehicleLeaving = 16,     // trigger_finale EscapeVehicleLeaving
    kFinaleWon = 32,                // trigger_finale FinaleWon: the campaign is over
    kUserDefinedScriptEvent1 = 64,  // info_director OnUserDefinedScriptEvent1 (Director.UserDefinedEvent1)
};

enum class Phase : uint8_t { BuildUp, SustainPeak, PeakFade, Relax };
const char* phase_name(Phase p);

// What happened to the survivor this step.
// v0.62.4 the survivors the director watches at most (4, and the L4D1 set beside them).
constexpr int kMaxTeam = 8;

// v0.62.4 [Bin] one survivor's part of a step: each survivor has its own intensity
// (CTerrorPlayer's m_flIntensity, the bots' too: sb_force_max_intensity), and the director goes
// by the highest ("tempo: PEAK_FADE (%3.2f max intensity)"; director_intensity_relax_threshold:
// "All survivors must be below this intensity before a Peak is allowed to switch to Relax").
struct SurvivorEvents {
    float damage = 0;
    bool incapacitated = false;
    float kill_dist[32];
    int kills = 0;
    bool threat_near = false;
};

struct Events {
    // v0.62.4 every survivor, by a fixed slot each (the same survivor in the same slot every
    // step). With team_n 0, the single survivor's fields below stand for slot 0.
    SurvivorEvents team[kMaxTeam];
    int team_n = 0;
    float damage = 0;           // health lost
    bool incapacitated = false; // went down this step
    // Infected killed this step, by distance from the survivor.
    float kill_dist[32];
    int kills = 0;
    bool threat_near = false;   // a living infected is chasing or attacking within decay_threat_range
    float flow = -1;            // the survivor's flow (nav distance from the start), -1 unknown
    float speed = 0;            // the survivor's horizontal speed (units/s)
    // v0.43.2: the survivor has not left the starting safe area yet ([Bin] server.dll's
    // "survivors have left the starting safe area" and its player_left_start_area event):
    // the pacing and the mob timer wait until then.
    bool in_start_area = false;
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
// - Any: the areas around the survivors (EnforceFinaleNavSpawnRules 0).
enum class MobAreas : uint8_t { Normal, NearFinale, FinaleList, FinaleListOrNormal, Any };

struct Orders {
    int mob = 0;                // mob infected to place now (they rush); report with mob_placed
    bool mob_behind = true;     // from behind (lower flow) or ahead
    int wanderers = 0;          // at most this many wandering infected around (0: none spawn now)
    int horde = 0;              // panic / finale infected to place now (they rush); report with horde_placed
    bool horde_behind = true;
    MobAreas mob_areas = MobAreas::Normal;  // v0.59.1: for both mob and horde
    int common_limit = 30;      // CommonLimit: never more commons than this
    float spawn_range = 1500;   // ZombieSpawnRange: how far away infected appear
    int reserved_wanderers = 0; // NumReservedWanderers: wanderers a mob may not take
    bool mega_mob_warning = false;  // a script played the mega mob warning
    uint32_t out = 0;           // Out bits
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

    // v0.62.4 the highest of the survivors' intensities.
    float intensity() const;
    float intensity_of(int slot) const { return slot >= 0 && slot < kMaxTeam ? intensity_[slot] : 0.f; }
    Phase phase() const { return phase_; }
    float phase_time() const { return phase_t_; }
    float mob_timer() const { return mob_timer_; }
    float mob_charge() const { return mob_charge_; }

    // Map events.
    void set_map(const char* map) { map_ = map ? map : ""; }  // finds "<map>_finale"
    void panic_event(bool forced);            // PanicEvent (ignored while one runs) / ForcePanicEvent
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
    void scripted_panic(const char* name);    // ScriptedPanicEvent: the script's stages
    // v0.56.1: a ScriptedPanicEvent whose stages the game's script gave (main.cpp reads them from
    // the VM); null or no stages: a plain panic event.
    void scripted_panic_def(const ScriptDef* s);
    // v0.56.1 [Bin] the game's own scripts run in the VM and are the only source of scripts:
    // options and stages come from them (set_script_options, set_finale_override,
    // scripted_panic_def), a scripted stage's script is loaded by on_scripted_stage, and none of
    // our hand-written versions (director_scripts.cpp: options, fires, special code) is used.
    void set_vm_scripts(bool on) { vm_scripts_ = on; }
    // v0.56.1: true once after the finale state was set (a stage began or the finale moved on),
    // for the game's finale music rule (main.cpp; [Bin] server.dll 0x1028a3b0 runs on every set).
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
    // v0.53: DirectorOptions read from the game's own scripts in the VM (game/vscript.h).
    // `local`: the running script's (LocalScript); replaces our version's options while set.
    // `map`: the map script's (MapScript), under the local and finale ones, over director_base.
    void set_script_options(const Options* local, const Options* map);
    // v0.56.1 [Bin] all four layers, as director_base's GetDirectorOptions() stacks them:
    // ChallengeScript over LocalScript over MapScript over DirectorScript (director_base).
    void set_script_options(const Options* challenge, const Options* local, const Options* map, const Options* dir);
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
    void horde_placed(int n);                 // how many of Orders::horde were placed
    void mob_placed(int n);                   // how many of Orders::mob were placed
    // v0.50: Orders::special was placed (false: no room found; asked again later).
    void special_placed(special::Class c, bool ok);
    // v0.51 [Bin] the boss plan, once per map: whether this map gets a Tank and a Witch and where
    // along its flow (versus_boss_* and versus_tank/witch_chance*, read by co-op too). `kind`:
    // 0 the campaign's first map, 1 a middle one, 2 its finale. max_flow: the nav mesh's.
    void plan_bosses(int kind, float max_flow);
    // Orders::boss was placed (false: no hidden spot there; tried again further on). `none`: the
    // class cannot be placed at all (no model): given up.
    void boss_placed(special::Class c, bool ok, bool none = false);
    float tank_flow() const { return boss_on_[0] ? boss_frac_[0] * max_flow_ : -1.f; }  // -1: none planned
    float witch_flow() const { return boss_on_[1] ? boss_frac_[1] * max_flow_ : -1.f; }
    int tanks_wanted() const { return tanks_left_; }
    // v0.50 [Obs] a survivor vomited on by a Boomer calls a mob ([Ours] the largest mob size the
    // scripts allow, within the Vita cap), from any side, at once.
    void vomit_mob();
    // v0.59.1: the soonest a special class's own timer runs out (< 0 before they start).
    float special_timer() const;
    // v0.59.1 [Bin] the chapter's place in its campaign, for MaxSpecials' default: index 0-based,
    // count the campaign's chapters (0: not in a campaign).
    void set_progress(int chapter_index, int chapter_count);
    int max_specials_now() const { return max_specials(); }
    float special_respawn_now() const { return special_respawn(); }
    // EntFire calls the scripts made since the last call.
    void take_fires(std::vector<Fire>* out) { out->insert(out->end(), fires_.begin(), fires_.end()); fires_.clear(); }

    PanicStage panic_stage() const { return panic_; }
    FinaleStage finale_stage() const { return finale_; }
    const char* script_name() const { return local_ ? local_->name : ""; }
    const char* finale_script_name() const { return finale_def_ ? finale_def_->name : ""; }
    int finale_stage_number() const { return custom_ ? stage_ + 1 : 0; }  // 1-based; 0: none
    int horde_left() const { return horde_left_; }
    int mob_pending() const { return mob_left_; }
    // A DirectorOptions value as the director sees it now (every layer).
    float option(Key k, float def) const;
    int common_limit() const;
    Tuning tune;

private:
    float rand01();
    float rand_range(float a, float b) { return a + (b - a) * rand01(); }
    void enter(Phase p);
    int difficulty_ = 1;
    uint32_t rng_ = 0x9E3779B9u;
    float intensity_[kMaxTeam] = {};      // v0.62.4 by survivor
    float since_threat_[kMaxTeam] = {1e9f, 1e9f, 1e9f, 1e9f, 1e9f, 1e9f, 1e9f, 1e9f};
    float since_any_threat_ = 1e9f;         // since a threat was near any survivor
    Phase phase_ = Phase::BuildUp;
    float phase_t_ = 0, phase_len_ = 0;
    float relax_flow_ = -1;
    float flow_ = -1;
    float mob_timer_ = 0;
    float mob_charge_ = 0;
    // Map events.
    void start_panic(int waves);  // waves < 0: until stopped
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
    void plain_panic(bool forced);  // a panic wave (not survival's start)
    void next_finale_stage();
    void step_events(float dt, int living);
    void clamp_mob_timer();
    void load(const ScriptDef* s, Options* layer);  // a script's options, fires and timer reset
    void start_custom(const ScriptDef* s, bool finale);
    void begin_stage(int i);
    void end_stage();
    void start_escape();
    void step_scripts(float dt, int living);  // the scripts' own code (gauntlet, generators)
    void generator_pressed();
    std::string map_;
    Options base_, stage_opts_, finale_opts_, local_opts_;
    Options vm_local_, vm_map_;  // v0.53
    Options vm_challenge_, vm_dir_;  // v0.56.1
    bool has_vm_challenge_ = false, vm_scripts_ = false, finale_changed_ = false;
    void set_finale(FinaleStage s) {
        finale_ = s;
        finale_changed_ = true;
    }
    const ScriptDef* finale_override_ = nullptr;
    bool has_vm_local_ = false;
    const ScriptDef* local_ = nullptr;      // BeginScript (or a scripted stage's script)
    const ScriptDef* finale_def_ = nullptr; // the finale's script
    const ScriptDef* custom_ = nullptr;     // whose stages are running (a finale or a scripted panic)
    bool custom_finale_ = false;
    std::vector<Stage> stages_;
    int stage_ = -1;
    float stage_t_ = 0, stage_len_ = 0;
    bool stage_end_asked_ = false;          // EndCustomScriptedStage came
    std::vector<Fire> fires_;
    uint32_t out_ = 0;
    PanicStage panic_ = PanicStage::None;
    int waves_left_ = 0;          // < 0: endless
    int horde_left_ = 0;          // still to place in this wave
    int pending_horde_ = 0;       // this step's batch
    bool pending_horde_behind_ = true;
    int mob_left_ = 0;            // mob infected still to place (MobMaxPending)
    float mob_retry_t_ = 0;
    bool mob_behind_ = true;
    float panic_t_ = 0, pause_len_ = 0, batch_t_ = 0;
    FinaleStage finale_ = FinaleStage::None;
    float finale_delay_ = -1;     // > 0: pausing before the next finale stage
    float since_threat_for_events_ = 0;
    bool warning_ = false;
    float speed_avg_ = 0;
    // v0.59.1 [Bin] specials: each class's own timer (started 30..60 s on leaving the start
    // area), the time since each class last died (< 0: never), the chapter's progress.
    void step_specials(float dt, const Events& ev, Orders* o);
    int max_specials() const;
    float special_respawn() const;
    int event_kind() const;  // [Bin] the finale controller's event type: 0..4 finales (1 gauntlet), 3 scripted panic, 5 none
    bool class_started_ = false;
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
    bool gen_pending_ = true;
    // v0.51 bosses: the planned Tank [0] and Witch [1] (fraction of max_flow_), the finale's Tanks
    // still to place, those alive, and the wait for the halftime / final Tank to die.
    bool boss_on_[2] = {false, false};
    float boss_frac_[2] = {0, 0};
    float max_flow_ = 0;
    float boss_retry_t_ = 0;
    int tanks_left_ = 0;
    int tanks_alive_ = 0;
    bool boss_stage_wait_ = false;
    void step_bosses(float dt, const Events& ev, Orders* o);
};

}  // namespace director

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Clean-room versions of the game's director scripts (the VScripts the campaign maps load with
// info_director BeginScript / ScriptedPanicEvent, the "<map>_finale" script a trigger_finale
// loads, and director_gauntlet for gauntlet finales).
//
// Sources:
// - [Data] what each script sets and does was read from the game's own scripts (scripts/
//   vscripts/*.nuc in the user's pak01 VPKs, decrypted locally for reading; nothing from them
//   is shipped or copied). Every value below is a fact read there; the code that applies them
//   is ours (game/director.cpp).
// - [Bin] the option names exist in server.dll; "%s_finale" is how a finale script is named.
// - Where a script branches on game mode, platform or difficulty, the PC coop branch is taken
//   ([Ours]: this port plays the PC game's coop campaign).
// - Valve map scripts call each other by name; a name that does not exist (c1m2's
//   "C1M2_reserved_wanderers", c9m2's "c9m2_nobosses") loads nothing in the game, and here.
#pragma once

#include <stdint.h>

#include <vector>

namespace director {

// The DirectorOptions keys this port reads or keeps ([Bin] names).
enum Key : uint8_t {
    kCommonLimit, kMegaMobSize, kMobSpawnMinTime, kMobSpawnMaxTime, kMobMinSize, kMobMaxSize, kMobSpawnSize,
    kMobMaxPending, kMobRechargeRate, kZombieSpawnRange, kZombieSpawnInFog, kPreferredMobDirection,
    kSustainPeakMinTime, kSustainPeakMaxTime, kIntensityRelaxThreshold, kRelaxMinInterval, kRelaxMaxInterval,
    kRelaxMaxFlowTravel, kLockTempo, kAlwaysAllowWanderers, kNumReservedWanderers, kPanicForever,
    kPausePanicWhenRelaxing, kHordeEscapeCommonLimit, kMinimumStageTime,
    // The special infected and bosses.
    kProhibitBosses, kSpecialRespawnInterval, kMaxSpecials, kTankLimit, kWitchLimit, kBoomerLimit, kSmokerLimit,
    kHunterLimit, kSpitterLimit, kJockeyLimit, kChargerLimit, kEscapeSpawnTanks, kCustomTankKiteDistance,
    // v0.59.1 [Bin] the special infected's own timers (CDirector's special spawn update).
    kSpecialInitialSpawnDelayMin, kSpecialInitialSpawnDelayMax, kDominatorLimit,
    // v0.59.1 [Bin] the mob spawn areas' finale rules (ZombieManager's spawn area filter).
    kEnforceFinaleNavSpawnRules,
    // v0.66.0 [Bin] the tempo, mobs, panic waves and gauntlets as the game reads them.
    kIntensityThreshold, kIntensityRelaxAllowWanderersThreshold, kBuildUpMinInterval,
    kPanicWavePauseMin, kPanicWavePauseMax, kShouldAllowMobsWithTank, kBileMobSize, kZombieDiscardRange,
    kSpawnBehindSurvivorsDistance, kShouldConstrainLargeVolumeSpawn, kShouldIgnoreClearStateForSpawn,
    kGauntletMovementThreshold, kGauntletMovementTimerLength, kGauntletMovementBonus, kGauntletMovementBonusMax,
    // v0.66.0 [Bin] where infected come from, and the threats.
    kZombieDontClear, kWanderingZombieDensityModifier, kPreferredSpecialDirection, kDisallowThreatType,
    // v0.66.0 [Bin] a special infected's slot after its death, and how many of a class at most when
    // no <Class>Limit says.
    kSpecialSlotCountdown, kBaseSpecialLimit,
    // v1.0.6 [Bin] no mobs by the clock (0x1026cd11), specials in the calm and with a Tank about (0x10264c02), a Tank's
    // health (0x1026636f). (PreTankMobMax is read for a stage only that no finale of the game ever enters.)
    kNoMobSpawns, kShouldAllowSpecialsWithTank, kZombieTankHealth,
    kAggressiveSpecials, kSpecialsRetreat,  // [Bin] 0x10275aff, 0x10275b2f (game/lurk.h)
    // v1.1.0 [Bin] the modes' rounds (game/scavenge_round.h, survival's and versus survival's start), the Tank run, [Data] Hard Rain's cans.
    kScavengeInitialTime, kScavengeBonusTime, kSingleScavengeCluster, kSurvivalSetupTime, kTankRun, kTankRunSpawnDelay, kGasCansOnBacks,
    kKeyCount
};
static_assert(kKeyCount <= 128, "Options keeps one bit a key in 128");
const char* key_name(Key k);
// v0.66.0 [Bin] (0x10275700 on) some keys have a second name, with "cm_" before it, for a mutation: set in
// any of the scripts it comes before the plain one, a survival round's and an event's own number. Null: none.
const char* mutation_key_name(Key k);

// PreferredMobDirection values (the game's SPAWN_* constants; [Obs] numbering as documented
// for L4D2 scripting, c6m2_minifinale writes 7 for in front). v0.66.0 [Bin] what each accepts:
// game/mob_areas.h.
enum MobDirection : int {
    kSpawnNoPreference = -1, kSpawnAnywhere = 0, kSpawnBehind = 1, kSpawnNearItVictim = 2, kSpawnSpecialsInFront = 3,
    kSpawnSpecialsAnywhere = 4, kSpawnFarAway = 5, kSpawnAbove = 6, kSpawnInFront = 7, kSpawnVersusFinale = 8,
    kSpawnLargeVolume = 9, kSpawnNearPosition = 10,
};

struct Opt {
    Key key;
    float value;
};

// One layer of DirectorOptions.
class Options {
public:
    void clear() { set_[0] = set_[1] = 0; }
    void set(Key k, float v) { v_[k] = v; set_[k >> 6] |= 1ull << (k & 63); }
    void erase(Key k) { set_[k >> 6] &= ~(1ull << (k & 63)); }
    void apply(const std::vector<Opt>& o) { for (const Opt& x : o) set(x.key, x.value); }
    bool has(Key k) const { return (set_[k >> 6] >> (k & 63)) & 1; }
    float get(Key k, float def) const { return has(k) ? v_[k] : def; }

private:
    float v_[kKeyCount] = {};
    uint64_t set_[2] = {};
};

// A custom finale stage (A_CustomFinale<n> / A_CustomFinaleValue<n>).
enum class StageType : uint8_t { Panic = 0, Tank = 1, Delay = 2, Scripted = 3 };
const char* stage_type_name(StageType t);

struct Stage {
    StageType type;
    float value = 0;      // Panic: waves; Tank: tanks; Delay: seconds
    float value_max = 0;  // Delay: > value: random in [value, value_max]
    const char* script = "";  // Scripted: the script it loads ("" none)
    bool coin_swap = false;   // 50%: this stage and the next swap (c7m3's random order)
};

// An EntFire the script makes.
struct Fire {
    const char* target;
    const char* input;
    const char* param;
    float delay;
};

// A per-stage EntFire (OnBeginCustomFinaleStage): when stage `stage` begins (0: the last).
struct StageFire {
    int stage;
    Fire fire;
};

// Behaviour a script carries in code, implemented in director.cpp.
enum ScriptCode : uint8_t {
    kCodeNone = 0,
    kCodeGauntlet,       // director_gauntlet: mob size and limit follow progress and speed
    kCodeScavengeDelay,  // c1m4_delay: the stage ends on EndDelay() (the map's timer)
    kCodeGenerator,      // c7m3_port_finale: generator buttons advance the stages
    kCodeGeneratorStart, // c7m3_port: the first generator button starts the finale
};

struct ScriptDef {
    const char* name;
    std::vector<Opt> options;            // DirectorOptions (a finale: its shared options)
    bool reset_mob_timer = false;        // Director.ResetMobTimer(): a mob as soon as building up
    bool mega_mob_warning = false;       // Director.PlayMegaMobWarningSounds()
    std::vector<Fire> fires;             // EntFire on load
    // Finales and scripted panics.
    std::vector<Stage> stages;           // normal / easy difficulty
    std::vector<Stage> stages_hard;      // advanced / expert, when different
    std::vector<Opt> first_stage, panic_stage, tank_stage;  // OnBeginCustomFinaleStage option sets
    bool stage_options = false;          // those sets replace the stage-time options each stage
    int mega_min = 0, mega_max = 0;      // a panic stage's MegaMobSize: random in [min, max)
    std::vector<StageFire> stage_fires;
    ScriptCode code = kCodeNone;
    // v0.51.5 [Data] scavenge finales: NumCansNeeded (single player) for GasCanPoured().
    int cans_needed = 0;
};

// The script by name (case-insensitive, ".nut" ignored); nullptr: none.
const ScriptDef* find_script(const char* name);
// The finale script of a map ("<map>_finale"), the gauntlet script for type 1.
const ScriptDef* finale_script(const char* map, int finale_type);
// director_base's options, under every script ([Data] MaxSpecials 2).
const std::vector<Opt>& base_options();

}  // namespace director

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "director_scripts.h"

#include <ctype.h>
#include <string.h>

#include <string>

namespace director {

const char* key_name(Key k) {
    static const char* const kNames[kKeyCount] = {
        "CommonLimit", "MegaMobSize", "MobSpawnMinTime", "MobSpawnMaxTime", "MobMinSize", "MobMaxSize", "MobSpawnSize",
        "MobMaxPending", "MobRechargeRate", "ZombieSpawnRange", "ZombieSpawnInFog", "PreferredMobDirection",
        "SustainPeakMinTime", "SustainPeakMaxTime", "IntensityRelaxThreshold", "RelaxMinInterval", "RelaxMaxInterval",
        "RelaxMaxFlowTravel", "LockTempo", "AlwaysAllowWanderers", "NumReservedWanderers", "PanicForever",
        "PausePanicWhenRelaxing", "HordeEscapeCommonLimit", "MinimumStageTime", "ProhibitBosses",
        "SpecialRespawnInterval", "MaxSpecials", "TankLimit", "WitchLimit", "BoomerLimit", "SmokerLimit", "HunterLimit",
        "SpitterLimit", "JockeyLimit", "ChargerLimit", "EscapeSpawnTanks", "CustomTankKiteDistance",
        "SpecialInitialSpawnDelayMin", "SpecialInitialSpawnDelayMax", "DominatorLimit", "EnforceFinaleNavSpawnRules",
        "IntensityThreshold", "IntensityRelaxAllowWanderersThreshold", "BuildUpMinInterval", "PanicWavePauseMin",
        "PanicWavePauseMax", "ShouldAllowMobsWithTank", "BileMobSize", "ZombieDiscardRange", "SpawnBehindSurvivorsDistance",
        "ShouldConstrainLargeVolumeSpawn", "ShouldIgnoreClearStateForSpawn", "GauntletMovementThreshold",
        "GauntletMovementTimerLength", "GauntletMovementBonus", "GauntletMovementBonusMax",
        "ZombieDontClear", "WanderingZombieDensityModifier", "PreferredSpecialDirection", "DisallowThreatType",
        "GetSpecialSlotCountdownTime",  // [Bin] the game reads it by this name
        "cm_BaseSpecialLimit",
        "NoMobSpawns", "ShouldAllowSpecialsWithTank", "ZombieTankHealth",
        "cm_AggressiveSpecials", "cm_SpecialsRetreatToCover",
        "ScavengeRoundInitialTime", "ScavengeScoreBonusTime", "cm_SingleScavengeCluster", "SurvivalSetupTime", "cm_TankRun", "TankRunSpawnDelay", "GasCansOnBacks",
    };
    return k < kKeyCount ? kNames[k] : "?";
}

const char* mutation_key_name(Key k) {
    switch (k) {
        case kCommonLimit: return "cm_CommonLimit";
        case kMaxSpecials: return "cm_MaxSpecials";
        case kBaseSpecialLimit: return "cm_BaseSpecialLimit";
        case kTankLimit: return "cm_TankLimit";
        case kWitchLimit: return "cm_WitchLimit";
        case kProhibitBosses: return "cm_ProhibitBosses";
        case kSpecialRespawnInterval: return "cm_SpecialRespawnInterval";
        case kSpecialSlotCountdown: return "cm_SpecialSlotCountdownTime";
        case kWanderingZombieDensityModifier: return "cm_WanderingZombieDensityModifier";
        default: return nullptr;
    }
}

const char* stage_type_name(StageType t) {
    switch (t) {
        case StageType::Panic: return "PANIC";
        case StageType::Tank: return "TANK";
        case StageType::Delay: return "DELAY";
        case StageType::Scripted: return "SCRIPTED";
    }
    return "?";
}

namespace {

using O = std::vector<Opt>;

Stage P(float waves) { return {StageType::Panic, waves}; }
Stage T(float tanks) { return {StageType::Tank, tanks}; }
Stage D(float s, float s_max = 0) { return {StageType::Delay, s, s_max}; }
Stage S(const char* script) { return {StageType::Scripted, 0, 0, script}; }
Stage Coin(Stage s) { s.coin_swap = true; return s; }

// Shared pieces (each list is one script's own values; scripts that hold the same values are
// listed once and named after what they are).
const O kNoBosses = {{kProhibitBosses, 1}};
const O kQuiet = {{kProhibitBosses, 1}, {kSpecialRespawnInterval, 999999}, {kCommonLimit, 0}};
// The tempo the campaign onslaughts share (c10m4, c11m4, c12m3, c12m4 differ only in size and pending).
O front_onslaught(float min_size, float max_size, float pending) {
    return {{kProhibitBosses, 1}, {kPreferredMobDirection, kSpawnInFront}, {kMobSpawnMinTime, 1}, {kMobSpawnMaxTime, 2},
            {kMobMaxPending, pending}, {kMobMinSize, min_size}, {kMobMaxSize, max_size}, {kSustainPeakMinTime, 1},
            {kSustainPeakMaxTime, 3}, {kIntensityRelaxThreshold, 0.90f}, {kRelaxMinInterval, 1}, {kRelaxMaxInterval, 5},
            {kRelaxMaxFlowTravel, 200}};
}
// The five standard radio finales (c8m5, c9m2, c10m5, c11m5, c12m5): coop StageDelay and PreEscapeDelay 5.
const std::vector<Stage> kRadioStages = {P(2), D(5), T(1), D(5), P(2), D(5), T(1), D(5)};
const O kRadioOptions = {{kTankLimit, 1}, {kWitchLimit, 0}, {kCommonLimit, 20}, {kHordeEscapeCommonLimit, 15}, {kEscapeSpawnTanks, 0}};
// The scavenge finales' stage-time option sets (c1m4_atrium_finale, c6m3_port_finale).
const O kScavengeInitial = {{kLockTempo, 0}, {kIntensityRelaxThreshold, 1.1f}, {kRelaxMinInterval, 2}, {kRelaxMaxInterval, 4},
                            {kSustainPeakMinTime, 25}, {kSustainPeakMaxTime, 30}, {kMobSpawnMinTime, 4}, {kMobSpawnMaxTime, 8},
                            {kMobMinSize, 2}, {kMobMaxSize, 6}, {kCommonLimit, 5}, {kSpecialRespawnInterval, 100}};
// Scavenge finales: an onslaught stage between every panic or tank stage, waiting on the gas cans.
std::vector<Stage> scavenge_stages(const std::vector<Stage>& between) {
    std::vector<Stage> s = {S("")};
    for (const Stage& b : between) {
        s.push_back(b);
        s.push_back(S("c1m4_delay"));
    }
    return s;
}
// [Data] the timers c1m4_delay drives (PC values; DelayMin/Max, AbortDelayMin/Max).
const std::vector<Fire> kScavengeTimers = {{"timer_delay_end", "LowerRandomBound", "10", 0},
                                           {"timer_delay_end", "UpperRandomBound", "20", 0},
                                           {"timer_delay_abort", "LowerRandomBound", "1", 0},
                                           {"timer_delay_abort", "UpperRandomBound", "3", 0}};

std::vector<ScriptDef> build() {
    std::vector<ScriptDef> v;
    auto add = [&](const char* name, O opts) -> ScriptDef& {
        v.push_back(ScriptDef());
        v.back().name = name;
        v.back().options = std::move(opts);
        return v.back();
    };

    // ---- settings only -----------------------------------------------------------------
    for (const char* n : {"c2m1_no_bosses", "c3m1_nothreat", "c3m4_nothreat", "c5m1_nothreat", "cs_nobosses", "c10m1_no_bosses",
                          "c11m1_no_bosses", "c12m1_no_bosses", "c9m1_nobosses", "c8m5_rooftop"})
        add(n, kNoBosses);
    for (const char* n : {"director_quiet", "c1_gunshop_quiet"}) add(n, kQuiet);
    add("c6m3_quiet", kQuiet).fires = {{"progress_display", "SetTotalItems", "10", 0}};  // single player: 10 cans
    add("c1m1_reserved_wanderers", {{kAlwaysAllowWanderers, 1}, {kNumReservedWanderers, 5}, {kProhibitBosses, 1}});
    add("reserved_wanderers", {{kAlwaysAllowWanderers, 1}, {kNumReservedWanderers, 10}});
    add("c12m4_reserved_wanderers", {{kAlwaysAllowWanderers, 1}, {kNumReservedWanderers, 10}});
    add("c2m1_reserved_wanderers", {{kAlwaysAllowWanderers, 1}, {kNumReservedWanderers, 15}});
    add("c11m4_reserved_wanderers", {{kAlwaysAllowWanderers, 1}, {kNumReservedWanderers, 15}});
    add("c1_streets_ambush", {{kProhibitBosses, 0}, {kBoomerLimit, 0}, {kSmokerLimit, 0}, {kHunterLimit, 0}, {kChargerLimit, 1},
                              {kSpitterLimit, 0}, {kJockeyLimit, 0}});
    add("c2_highway_ambush", {{kProhibitBosses, 0}, {kBoomerLimit, 0}, {kSmokerLimit, 3}, {kHunterLimit, 1}, {kChargerLimit, 1},
                              {kSpitterLimit, 0}, {kJockeyLimit, 1}});
    add("c3m1_barge", {{kProhibitBosses, 1}, {kSpecialRespawnInterval, 999999}, {kMobMaxPending, 0}, {kCommonLimit, 30},
                       {kSpitterLimit, 0}});
    add("c3m1_fog_spawn", {{kZombieSpawnRange, 3200}});
    add("c3m1_swamp_fog_spawn", {{kZombieSpawnInFog, 1}, {kZombieSpawnRange, 2200}});
    add("c3m2_fog_spawn", {{kZombieSpawnInFog, 1}, {kZombieSpawnRange, 2700}});
    add("c3m2_mob_from_front", {{kPreferredMobDirection, kSpawnInFront}, {kAlwaysAllowWanderers, 1}, {kZombieSpawnInFog, 1},
                                {kNumReservedWanderers, 10}, {kZombieSpawnRange, 2700}});
    add("c5m2_mob_from_front", {{kPreferredMobDirection, kSpawnInFront}, {kAlwaysAllowWanderers, 1}, {kNumReservedWanderers, 10},
                                {kZombieSpawnRange, 2000}});
    add("c6m1_riverbank", {{kZombieSpawnInFog, 1}, {kZombieSpawnRange, 3000}, {kMaxSpecials, 2}});  // and no Witch
    add("c7m1_docks", {{kProhibitBosses, 1}, {kCommonLimit, 25}, {kMegaMobSize, 30}});  // PC limit; coop mega mob
    add("c7m2_barge", {{kCommonLimit, 25}});
    add("c8m1_apartment", {});  // no Tank
    add("c8m3_sewers", {{kZombieSpawnRange, 3000}});
    add("c13m4_tankdistance", {{kCustomTankKiteDistance, 2100}});
    add("director_c4_storm", {{kZombieSpawnInFog, 1}, {kZombieSpawnRange, 3000}, {kMobRechargeRate, 0.001f}});
    add("c1m4_atrium", {{kCommonLimit, 15}}).fires = {{"progress_display", "SetTotalItems", "8", 0}};  // single player: 8 cans
    add("c6m3_port", {{kCommonLimit, 30}}).fires = {{"progress_display", "SetTotalItems", "10", 0}};
    add("c7m3_port", {{kTankLimit, 0}, {kWitchLimit, 0}, {kProhibitBosses, 1}}).code = kCodeGeneratorStart;
    // c10m3_church starts the church's panic event and, 90 s on, the zombie loop.
    add("c10m3_church", {}).fires = {{"@director", "PanicEvent", "", 0}, {"relay_enable_chuch_zombie_loop", "trigger", "", 90}};

    // ---- onslaughts (crescendos): mobs on a short timer -------------------------------------
    {
        ScriptDef& s = add("director_onslaught", {{kProhibitBosses, 1}, {kMobSpawnMinTime, 8}, {kMobSpawnMaxTime, 8}, {kMobMinSize, 20},
                                                  {kMobMaxSize, 30}, {kSustainPeakMinTime, 1}, {kSustainPeakMaxTime, 3},
                                                  {kIntensityRelaxThreshold, 0.90f}, {kRelaxMinInterval, 5}, {kRelaxMaxInterval, 5},
                                                  {kRelaxMaxFlowTravel, 600}});
        s.reset_mob_timer = true;
    }
    {
        ScriptDef& s = add("c1_gunshop_onslaught", {{kProhibitBosses, 1}, {kPreferredMobDirection, kSpawnBehind}, {kMobSpawnMinTime, 1},
                                                    {kMobSpawnMaxTime, 2}, {kMobMaxPending, 10}, {kMobMinSize, 10}, {kMobMaxSize, 20},
                                                    {kSustainPeakMinTime, 1}, {kSustainPeakMaxTime, 3},
                                                    {kIntensityRelaxThreshold, 0.90f}, {kRelaxMinInterval, 5}, {kRelaxMaxInterval, 10},
                                                    {kRelaxMaxFlowTravel, 200}});
        s.reset_mob_timer = s.mega_mob_warning = true;
    }
    {
        ScriptDef& s = add("c2_coaster_onslaught", {{kProhibitBosses, 1}, {kMobSpawnMinTime, 1}, {kMobSpawnMaxTime, 1}, {kMobMinSize, 5},
                                                    {kMobMaxSize, 8}, {kMobMaxPending, 30}, {kSustainPeakMinTime, 5},
                                                    {kSustainPeakMaxTime, 10}, {kIntensityRelaxThreshold, 0.99f},
                                                    {kRelaxMinInterval, 5}, {kRelaxMaxInterval, 15}, {kRelaxMaxFlowTravel, 200},
                                                    {kBoomerLimit, 0}, {kSmokerLimit, 3}, {kHunterLimit, 2},
                                                    {kSpecialRespawnInterval, 5}, {kPreferredMobDirection, kSpawnAbove},
                                                    {kZombieSpawnRange, 1000}});
        s.reset_mob_timer = s.mega_mob_warning = true;
    }
    {
        ScriptDef& s = add("c2_fairgrounds_onslaught", {{kProhibitBosses, 1}, {kMobSpawnMinTime, 1}, {kMobSpawnMaxTime, 2},
                                                        {kMobMaxPending, 30}, {kMobMinSize, 20}, {kMobMaxSize, 30},
                                                        {kSustainPeakMinTime, 1}, {kSustainPeakMaxTime, 3},
                                                        {kIntensityRelaxThreshold, 0.90f}, {kRelaxMinInterval, 1},
                                                        {kRelaxMaxInterval, 5}, {kRelaxMaxFlowTravel, 200}});
        s.reset_mob_timer = s.mega_mob_warning = true;
    }
    {
        O barns = {{kProhibitBosses, 0}, {kMobSpawnMinTime, 1}, {kMobSpawnMaxTime, 1}, {kMobMinSize, 30}, {kMobMaxSize, 30},
                   {kMobMaxPending, 30}, {kSustainPeakMinTime, 5}, {kSustainPeakMaxTime, 10}, {kIntensityRelaxThreshold, 0.99f},
                   {kRelaxMinInterval, 1}, {kRelaxMaxInterval, 5}, {kRelaxMaxFlowTravel, 50}, {kSpecialRespawnInterval, 1},
                   {kSmokerLimit, 2}, {kJockeyLimit, 0}, {kBoomerLimit, 0}, {kHunterLimit, 2}, {kChargerLimit, 1},
                   {kPreferredMobDirection, kSpawnNoPreference}, {kZombieSpawnRange, 2000}};
        ScriptDef& a = add("c2m4_barns_onslaught", barns);
        a.reset_mob_timer = a.mega_mob_warning = true;
        barns[1].value = 3;   // MobSpawnMinTime
        barns[2].value = 7;   // MobSpawnMaxTime
        barns[18].value = kSpawnInFront;
        add("c2m4_barns_onslaught2", barns).reset_mob_timer = true;
    }
    {
        ScriptDef& a = add("c10m4_onslaught", front_onslaught(17, 25, 30));
        a.reset_mob_timer = a.mega_mob_warning = true;
        ScriptDef& b = add("c11m4_onslaught", front_onslaught(17, 25, 30));
        b.reset_mob_timer = b.mega_mob_warning = true;
        ScriptDef& c = add("c12m3_onslaught", front_onslaught(18, 27, 0));
        c.reset_mob_timer = c.mega_mob_warning = true;
        add("c12m4_onslaught", front_onslaught(20, 28, 30)).reset_mob_timer = true;
    }
    {
        ScriptDef& s = add("c11m4_minifinale", {{kProhibitBosses, 1}, {kMobSpawnMinTime, 1}, {kMobSpawnMaxTime, 1}, {kMobMinSize, 30},
                                                {kMobMaxSize, 30}, {kMobMaxPending, 30}, {kSustainPeakMinTime, 5},
                                                {kSustainPeakMaxTime, 10}, {kIntensityRelaxThreshold, 0.99f}, {kRelaxMinInterval, 1},
                                                {kRelaxMaxInterval, 5}, {kRelaxMaxFlowTravel, 50}, {kSpecialRespawnInterval, 1},
                                                {kPreferredMobDirection, kSpawnNoPreference}, {kZombieSpawnRange, 1000}});
        s.reset_mob_timer = s.mega_mob_warning = true;
    }
    {
        ScriptDef& s = add("c12m5_panic", {{kMobSpawnMinTime, 3}, {kMobSpawnMaxTime, 7}, {kMobMinSize, 15}, {kMobMaxSize, 15},
                                           {kMobMaxPending, 30}, {kSustainPeakMinTime, 5}, {kSustainPeakMaxTime, 10},
                                           {kIntensityRelaxThreshold, 0.99f}, {kRelaxMinInterval, 1}, {kRelaxMaxInterval, 5},
                                           {kRelaxMaxFlowTravel, 50}, {kSpecialRespawnInterval, 1},
                                           {kPreferredMobDirection, kSpawnAnywhere}, {kZombieSpawnRange, 2000}});
        s.reset_mob_timer = s.mega_mob_warning = true;
    }
    add("event_alarme", {{kProhibitBosses, 1}, {kMobSpawnMinTime, 3}, {kMobSpawnMaxTime, 6}, {kMobMinSize, 11}, {kMobMaxSize, 17},
                         {kMobMaxPending, 30}, {kSustainPeakMinTime, 4}, {kSustainPeakMaxTime, 10}, {kIntensityRelaxThreshold, 0.99f},
                         {kRelaxMinInterval, 1}, {kRelaxMaxInterval, 5}, {kRelaxMaxFlowTravel, 50}, {kSpecialRespawnInterval, 1},
                         {kPreferredMobDirection, kSpawnInFront}, {kZombieSpawnRange, 2000}})
        .reset_mob_timer = true;
    add("c6m2_minifinale", {{kProhibitBosses, 1}, {kMobSpawnMinTime, 2}, {kMobSpawnMaxTime, 4}, {kMobMinSize, 25}, {kMobMaxSize, 25},
                            {kSustainPeakMinTime, 1}, {kSustainPeakMaxTime, 3}, {kIntensityRelaxThreshold, 1.0f},
                            {kRelaxMinInterval, 5}, {kRelaxMaxInterval, 5}, {kRelaxMaxFlowTravel, 600}, {kMobMaxPending, 15},
                            {kPreferredMobDirection, kSpawnInFront}, {kZombieSpawnRange, 3000}})
        .reset_mob_timer = true;

    // ---- scripted panic events (ScriptedPanicEvent): two waves, then a 1 s delay ------------
    add("c3m1_minifinale", {}).stages = {P(2), D(1)};
    add("c9m1_minifinale", {}).stages = {P(2), D(1)};

    // ---- finale stage scripts ----------------------------------------------------------------
    {
        ScriptDef& s = add("c1m4_delay", {{kMobMinSize, 2}, {kMobMaxSize, 3}, {kBoomerLimit, 0}, {kSmokerLimit, 0}, {kHunterLimit, 0},
                                          {kSpitterLimit, 0}, {kJockeyLimit, 0}, {kChargerLimit, 0}, {kMinimumStageTime, 15},
                                          {kCommonLimit, 5}});
        s.reset_mob_timer = true;
        s.fires = {{"timer_delay_end", "enable", "", 0}};
        s.code = kCodeScavengeDelay;
    }
    {
        ScriptDef& s = add("c14m2_gauntlet", {{kCommonLimit, 7}, {kMobSpawnMinTime, 8}, {kMobSpawnMaxTime, 16}, {kMobSpawnSize, 4},
                                              {kMobMaxPending, 10}, {kIntensityRelaxThreshold, 1.1f}, {kRelaxMinInterval, 6},
                                              {kRelaxMaxInterval, 10}, {kSustainPeakMinTime, 10}, {kSustainPeakMaxTime, 15},
                                              {kSpecialRespawnInterval, 40}, {kLockTempo, 0},
                                              {kPreferredMobDirection, kSpawnAnywhere}, {kPanicForever, 1}});
        s.reset_mob_timer = true;
    }
    {
        // Gauntlet finales (c5m5, c13m4). Its RecalculateLimits() lives in director.cpp.
        ScriptDef& s = add("director_gauntlet", {{kPanicForever, 1}, {kPausePanicWhenRelaxing, 1}, {kIntensityRelaxThreshold, 0.99f},
                                                 {kRelaxMinInterval, 25}, {kRelaxMaxInterval, 35}, {kRelaxMaxFlowTravel, 400},
                                                 {kLockTempo, 0}, {kSpecialRespawnInterval, 20}, {kZombieSpawnRange, 3000},
                                                 {kZombieSpawnInFog, 1}, {kMobSpawnSize, 5}, {kCommonLimit, 5},
                                                 {kMobSpawnMinTime, 5}, {kMobSpawnMaxTime, 5}});
        s.code = kCodeGauntlet;
    }

    // ---- finales -----------------------------------------------------------------------------
    for (const char* n : {"c8m5_rooftop_finale", "c9m2_lots_finale", "c10m5_houseboat_finale", "c11m5_runway_finale",
                          "c12m5_cornfield_finale"}) {
        ScriptDef& s = add(n, kRadioOptions);
        s.stages = kRadioStages;
    }
    add("c3m4_plantation_finale", {{kSpecialRespawnInterval, 55}}).stages = {P(2), D(12), T(1), D(12), P(2), D(15), T(2), D(10)};
    add("c4m5_milltown_escape_finale", {{kHordeEscapeCommonLimit, 15}, {kCommonLimit, 20}, {kSpecialRespawnInterval, 80}}).stages =
        {P(1), D(10), T(1), D(10), P(1), D(10), T(1), D(15)};
    {
        ScriptDef& s = add("c2m5_concert_finale", {{kPreferredMobDirection, kSpawnLargeVolume}, {kZombieSpawnRange, 3000},
                                                   {kSpecialRespawnInterval, 20}});
        s.stages = {P(1), P(1), D(15), T(1), D(15), P(2), D(10), T(1), D(5, 10)};
        s.stage_options = true;
        s.panic_stage = {{kCommonLimit, 25}};
        s.tank_stage = {{kSpecialRespawnInterval, 30}};
    }
    {
        ScriptDef& s = add("c7m3_port_finale", {{kTankLimit, 4}, {kWitchLimit, 0}, {kCommonLimit, 20}, {kHordeEscapeCommonLimit, 15},
                                                {kEscapeSpawnTanks, 0}});
        // Stages 1-2 and 4-5 are a panic and a tank in random order; the 9999 s delays wait
        // for the generators.
        s.stages = {Coin(P(1)), T(1), D(9999), Coin(P(1)), T(1), D(9999), T(1), D(5)};
        s.code = kCodeGenerator;
    }
    {
        ScriptDef& s = add("c14m2_lighthouse_finale", {{kProhibitBosses, 1}, {kHordeEscapeCommonLimit, 20}, {kEscapeSpawnTanks, 0},
                                                       {kSpecialRespawnInterval, 25}});
        s.stages = {P(2), D(15), T(1), D(15), S("c14m2_gauntlet"), D(15), T(2), D(10)};
        s.stages_hard = {P(2), D(15), T(1), D(15), S("c14m2_gauntlet"), D(15), T(1), D(15), P(2), D(15), T(2), D(10)};
        s.stage_fires = {{4, {"relay_boat_coming2", "Trigger", "", 0}},
                         {4, {"lighthouse_light", "SetPattern", "mmamammmmammamamaaamammma", 7.0f}},
                         {4, {"lighthouse_light", "SetPattern", "", 9.5f}},
                         {4, {"lighthouse_light", "TurnOff", "", 10}},
                         {4, {"spotlight_beams", "LightOff", "", 7.0f}},
                         {4, {"spotlight_glow", "HideSprite", "", 7.0f}},
                         {4, {"brush_light", "Enable", "", 7.0f}},
                         {4, {"spotlight_beams", "LightOn", "", 7.5f}},
                         {4, {"spotlight_glow", "ShowSprite", "", 7.5f}},
                         {4, {"brush_light", "Disable", "", 7.5f}},
                         {4, {"spotlight_beams", "LightOff", "", 8.0f}},
                         {4, {"spotlight_glow", "HideSprite", "", 8.0f}},
                         {4, {"brush_light", "Enable", "", 8.0f}},
                         {4, {"spotlight_beams", "LightOn", "", 8.5f}},
                         {4, {"spotlight_glow", "ShowSprite", "", 8.5f}},
                         {4, {"brush_light", "Disable", "", 8.5f}},
                         {5, {"relay_lighthouse_off", "Trigger", "", 0}},
                         {0, {"relay_start_boat", "Trigger", "", 0}}};
    }
    {
        // Scavenge finales: the options OnBeginCustomFinaleStage sets per stage.
        ScriptDef& s = add("c1m4_atrium_finale", {{kPreferredMobDirection, kSpawnLargeVolume}, {kProhibitBosses, 1},
                                                  {kZombieSpawnRange, 3000}, {kMobRechargeRate, 0.5f}, {kHordeEscapeCommonLimit, 15}});
        s.stages = scavenge_stages({P(1), P(1), T(1), P(1), P(1), P(1), T(1), P(1), P(1), P(1), T(1), P(1), P(1), P(1), P(1)});
        s.stage_options = true;
        s.first_stage = kScavengeInitial;
        s.panic_stage = {{kCommonLimit, 15}, {kSpecialRespawnInterval, 40}};
        s.tank_stage = {{kMobSpawnMinTime, 10}, {kMobSpawnMaxTime, 20}, {kMobMinSize, 3}, {kMobMaxSize, 5}, {kCommonLimit, 7},
                        {kSpecialRespawnInterval, 60}};
        s.mega_min = 20;
        s.mega_max = 40;
        s.reset_mob_timer = true;
        s.fires = kScavengeTimers;
        s.cans_needed = 8;  // [Data] NumCansNeeded, single player (13 otherwise)
    }
    {
        ScriptDef& s = add("c6m3_port_finale", {{kPreferredMobDirection, kSpawnLargeVolume}, {kProhibitBosses, 1},
                                                {kZombieSpawnRange, 3000}, {kMobRechargeRate, 0.5f}, {kHordeEscapeCommonLimit, 15},
                                                {kSpecialRespawnInterval, 20}});
        s.stages = scavenge_stages({P(1), P(1), T(1), P(1), P(1), P(1), T(2), P(1), P(1), P(1), T(1), P(1), P(1), P(1), P(1), T(2),
                                    P(1), P(1), P(1), P(1), T(1), P(1), P(1), P(1), P(1)});
        s.stage_options = true;
        s.first_stage = kScavengeInitial;
        s.panic_stage = {{kMaxSpecials, 5}, {kBoomerLimit, 1}, {kSmokerLimit, 2}, {kHunterLimit, 2}, {kSpitterLimit, 1},
                         {kJockeyLimit, 1}, {kChargerLimit, 1}, {kCommonLimit, 25}, {kSpecialRespawnInterval, 25}};
        s.tank_stage = {{kMobSpawnMinTime, 20}, {kMobSpawnMaxTime, 40}, {kMobMinSize, 3}, {kMobMaxSize, 5}, {kMaxSpecials, 3},
                        {kCommonLimit, 5}, {kSpecialRespawnInterval, 50}};
        s.mega_min = 20;
        s.mega_max = 40;
        s.reset_mob_timer = true;
        s.fires = kScavengeTimers;
        s.cans_needed = 10;  // [Data] NumCansNeeded, single player (16 otherwise)
    }
    return v;
}

bool name_eq(const char* a, const char* b) {
    // Case-insensitive; a trailing ".nut" on a is ignored.
    size_t n = strlen(a);
    if (n > 4 && (strcmp(a + n - 4, ".nut") == 0 || strcmp(a + n - 4, ".NUT") == 0)) n -= 4;
    if (strlen(b) != n) return false;
    for (size_t i = 0; i < n; ++i)
        if (tolower(static_cast<unsigned char>(a[i])) != tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}

}  // namespace

const ScriptDef* find_script(const char* name) {
    static const std::vector<ScriptDef> kScripts = build();
    if (!name || !*name) return nullptr;
    for (const ScriptDef& s : kScripts)
        if (name_eq(name, s.name)) return &s;
    return nullptr;
}

const ScriptDef* finale_script(const char* map, int finale_type) {
    // [Bin] gauntlet finales run director_gauntlet; every other finale "<map>_finale".
    if (finale_type == 1) return find_script("director_gauntlet");
    if (!map) return nullptr;
    return find_script((std::string(map) + "_finale").c_str());
}

const std::vector<Opt>& base_options() {
    static const std::vector<Opt> kBase = {{kMaxSpecials, 2}};
    return kBase;
}

}  // namespace director

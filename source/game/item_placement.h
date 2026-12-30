// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.62.8: which of a map's item spawns a round uses, and where they rest.
//
// [Bin] server.dll's scavenge item manager (on round_start_post_nav), re-written from its rules:
//  - weapon_item_spawn turns into ONE spawn of a random kind its "itemN" keys allow (N indexes
//    item_spawn_class's table; a melee_weapon key adds weapon_melee_spawn), resting on what lies
//    up to 120 units below it.
//  - Every class of spawn is then thinned by itself: spawns of one class within 50 units of the
//    first are one cluster, and int(density x walkable area / 100 yards square) clusters stay,
//    spread along the map's flow; the rest of the map's spawns of that class are removed.
//    Densities: info_map_parameters, else the director_*_density convars.
//  - Left out of the thinning (always there): spawns that "must exist" (spawnflags 2) and spawns
//    in the start area or a saferoom (nav PLAYER_START | CHECKPOINT).
//  - In a finale area, molotovs, pipe bombs, bile jars and the explosive props share
//    FinaleItemClusterCount clusters; the other kinds stay as they are.
//  - Chainsaws, grenade launchers and M60s share one number (ChainsawDensity).
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "navmesh.h"

namespace place {

// weapon_item_spawn's "itemN": the class (or the prop's model) it stands for, "" for none.
const char* item_spawn_class(int n);

enum Pool {
    kPills, kMolotov, kAmmo, kPipeBomb, kPistol, kMagnum, kGasCan, kOxygen, kPropane, kMelee, kAdrenaline, kDefib, kVomitJar,
    kUpgrade, kUpgradePack, kChainsaw, kGrenadeLauncher, kM60, kWeapon, kPoolCount, kNoPool = -1
};
// The pool of a spawn class ("weapon_molotov_spawn") or an explosive prop's model.
Pool pool_of(const std::string& cls_or_model);

// [Bin] the convars' defaults; info_map_parameters' keys replace them.
struct Params {
    float density[kPoolCount];  // items per 100 yards square; < 0: all of them (weapons, magnums)
    float super_density = 6.48f;  // "ChainsawDensity": chainsaw + grenade launcher + M60
    float weapon_cluster_range = 100.f;  // "ConfigurableWeaponClusterRange"
    int finale_clusters = 3;             // "FinaleItemClusterCount"
    Params();
    void set(const std::string& key, float v);  // an info_map_parameters key; others are ignored
    // v1.0.6 [Bin] 0x102aa020: with director_scavenge_item_override the convars count in place of the map's keys.
    // `of(name, the default)` is what a convar is set to.
    template <class Of> void from_convars(const Of& of) {
        static const struct {
            const char* name;
            Pool pool;
        } kAll[] = {{"director_pain_pill_density", kPills}, {"director_molotov_density", kMolotov}, {"director_ammo_density", kAmmo},
                    {"director_pipe_bomb_density", kPipeBomb}, {"director_pistol_density", kPistol}, {"director_gas_can_density", kGasCan},
                    {"director_oxygen_tank_density", kOxygen}, {"director_propane_tank_density", kPropane},
                    {"director_melee_weapon_density", kMelee}, {"director_adrenaline_density", kAdrenaline},
                    {"director_defibrillator_density", kDefib}, {"director_vomitjar_density", kVomitJar},
                    {"director_upgradepack_density", kUpgradePack}, {"director_configurable_weapon_spawn_density", kWeapon},
                    {"director_magnum_spawn_density", kMagnum}};
        for (const auto& k : kAll) density[k.pool] = of(k.name, density[k.pool]);
        super_density = of("director_super_weapon_density", super_density);
    }
};

struct Spawn {
    Pool pool = kNoPool;
    float pos[3] = {0, 0, 0};
    bool must_exist = false;  // spawnflags & 2
    bool prop = false;        // a prop_physics: thinned even where spawns would not be
    bool removed = false;     // out: not in this round
};

// Marks the spawns this round does not use. `rng` is xorshift32 state.
void thin(std::vector<Spawn>& spawns, const navm::NavMesh* nav, const Params& p, uint32_t* rng);

// The clusters of `pos` ([Bin]: a spawn and every later, still free one within `range` of it),
// each as a list of indices. Used for the weapon_spawns, whose cluster shares a tier.
std::vector<std::vector<int>> clusters(const std::vector<const float*>& pos, float range);

}  // namespace place

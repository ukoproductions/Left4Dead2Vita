// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "item_placement.h"

#include <math.h>
#include <string.h>
#include <strings.h>

#include <algorithm>

namespace place {
namespace {

uint32_t next(uint32_t* s) {
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}
int pick(uint32_t* s, int n) { return n > 0 ? static_cast<int>(next(s) % static_cast<uint32_t>(n)) : 0; }
float between(uint32_t* s, float a, float b) { return a + (b - a) * (static_cast<float>(next(s) & 0xFFFFFFu) / 16777216.f); }

using Cluster = std::vector<int>;

struct Thinner {
    std::vector<Spawn>& sp;
    const navm::NavMesh* nav;
    uint32_t* rng;

    void remove(const Cluster& c) {
        for (int i : c) sp[static_cast<size_t>(i)].removed = true;
    }
    // The flow where the cluster's first spawn is ([Bin] the nearest area within 10000), < 0: none.
    float flow(const Cluster& c) const {
        if (!nav || !nav->ok()) return -1.f;
        return nav->flow(nav->find_area(sp[static_cast<size_t>(c[0])].pos, 10000.f));
    }

    // [Bin] method 0: any `want` of them, at random.
    void keep_random(std::vector<Cluster>& all, int want) {
        for (size_t i = 0; i + 1 < all.size(); ++i) std::swap(all[i], all[static_cast<size_t>(pick(rng, static_cast<int>(all.size())))]);
        for (size_t i = static_cast<size_t>(std::max(want, 0)); i < all.size(); ++i) remove(all[i]);
    }

    // [Bin] director_item_placement_method 1: `want` of them spread over the map's flow. With
    // `spacing` = the flow they span / want, the next one is drawn at random and kept if none
    // kept before is nearer than (1 - loose .. 1) x spacing and one is nearer than
    // (1 .. 1 + loose) x spacing (the latter waived after 10 misses in a row). `loose` starts at
    // 0.5 and grows 0.1 for every 50 misses; after 100 x want tries the rest is filled as it comes.
    // Spawns off the mesh are neither counted nor removed.
    void keep_spread(std::vector<Cluster>& all, int want) {
        if (want <= 0) {
            for (const Cluster& c : all) remove(c);
            return;
        }
        want = std::min(want, static_cast<int>(all.size()));
        for (size_t i = 0; i + 1 < all.size(); ++i) std::swap(all[i], all[static_cast<size_t>(pick(rng, static_cast<int>(all.size())))]);
        struct Open {
            Cluster c;
            float flow;
        };
        std::vector<Open> open;
        float lo = 1e30f, hi = 0.f;
        for (const Cluster& c : all) {
            const float f = flow(c);
            if (f < 0) continue;
            open.push_back({c, f});
            if (f > 0) {
                lo = std::min(lo, f);
                hi = std::max(hi, f);
            }
        }
        if (open.empty()) return;
        const float range = hi > lo ? hi - lo : 0.f;
        std::vector<float> kept{open[0].flow};
        open.erase(open.begin());
        const float spacing = range / static_cast<float>(want);
        float loose = 0.5f;
        int misses = 0, tries = 0;
        while (static_cast<int>(kept.size()) < want && !open.empty()) {
            ++tries;
            const float near_min = between(rng, 1.f - std::min(loose, 1.f), 1.f) * spacing;
            const float far_max = between(rng, 1.f, 1.f + loose) * spacing;
            const size_t k = static_cast<size_t>(pick(rng, static_cast<int>(open.size())));
            bool crowded = false, near = false;
            for (float f : kept) {
                const float d = fabsf(open[k].flow - f);
                if (near_min > d) {
                    crowded = true;
                    break;
                }
                if (far_max > d) near = true;
            }
            if (!crowded && (near || misses > 10)) {
                kept.push_back(open[k].flow);
                open.erase(open.begin() + static_cast<long>(k));
                misses = 0;
                continue;
            }
            if (++misses > 50) {
                loose += 0.1f;
                misses = 0;
            }
            if (tries > want * 100) {
                while (static_cast<int>(kept.size()) < want && !open.empty()) {
                    kept.push_back(open[0].flow);
                    open.erase(open.begin());
                }
            }
        }
        for (const Open& o : open) remove(o.c);
    }
};

}  // namespace

const char* item_spawn_class(int n) {
    // [Bin] the table weapon_item_spawn's itemN keys index.
    static const char* const kTable[] = {"", "weapon_ammo_spawn", "weapon_first_aid_kit_spawn", "weapon_molotov_spawn",
                                         "weapon_pain_pills_spawn", "weapon_pipe_bomb_spawn", "models/props_equipment/oxygentank01.mdl",
                                         "models/props_junk/propanecanister001a.mdl", "models/props_junk/gascan001a.mdl", "", "",
                                         "weapon_adrenaline_spawn", "weapon_defibrillator_spawn", "weapon_vomitjar_spawn", "", "",
                                         "weapon_chainsaw_spawn", "weapon_grenade_launcher_spawn", "weapon_rifle_m60_spawn"};
    return n >= 0 && n < static_cast<int>(sizeof kTable / sizeof kTable[0]) ? kTable[n] : "";
}

Pool pool_of(const std::string& c) {
    static const struct {
        const char* name;
        Pool pool;
    } kNames[] = {{"weapon_pain_pills_spawn", kPills}, {"weapon_molotov_spawn", kMolotov}, {"weapon_ammo_spawn", kAmmo},
                  {"weapon_pipe_bomb_spawn", kPipeBomb}, {"weapon_pistol_spawn", kPistol}, {"weapon_pistol_magnum_spawn", kMagnum},
                  {"models/props_junk/gascan001a.mdl", kGasCan}, {"models/props_equipment/oxygentank01.mdl", kOxygen},
                  {"models/props_junk/propanecanister001a.mdl", kPropane}, {"weapon_melee_spawn", kMelee},
                  {"weapon_adrenaline_spawn", kAdrenaline}, {"weapon_defibrillator_spawn", kDefib}, {"weapon_vomitjar_spawn", kVomitJar},
                  {"upgrade_laser_sight", kUpgrade}, {"weapon_upgradepack_incendiary_spawn", kUpgradePack},
                  {"weapon_upgradepack_explosive_spawn", kUpgradePack}, {"weapon_chainsaw_spawn", kChainsaw},
                  {"weapon_grenade_launcher_spawn", kGrenadeLauncher}, {"weapon_rifle_m60_spawn", kM60}, {"weapon_spawn", kWeapon}};
    for (const auto& n : kNames)
        if (strcasecmp(n.name, c.c_str()) == 0) return n.pool;
    return kNoPool;
}

Params::Params() {
    for (float& d : density) d = 6.48f;  // [Bin] the director_*_density convars
    density[kPistol] = 4.f;
    density[kMagnum] = density[kWeapon] = -1.f;
}

void Params::set(const std::string& key, float v) {
    static const struct {
        const char* key;
        Pool pool;
    } kKeys[] = {{"PainPillDensity", kPills}, {"MolotovDensity", kMolotov}, {"AmmoDensity", kAmmo}, {"PipeBombDensity", kPipeBomb},
                 {"PistolDensity", kPistol}, {"GasCanDensity", kGasCan}, {"PropaneTankDensity", kPropane}, {"OxygenTankDensity", kOxygen},
                 {"MeleeWeaponDensity", kMelee}, {"AdrenalineDensity", kAdrenaline}, {"DefibrillatorDensity", kDefib},
                 {"VomitJarDensity", kVomitJar}, {"UpgradepackDensity", kUpgradePack}, {"ConfigurableWeaponDensity", kWeapon},
                 {"MagnumDensity", kMagnum}};
    for (const auto& k : kKeys)
        if (strcasecmp(k.key, key.c_str()) == 0) density[k.pool] = v;
    if (strcasecmp(key.c_str(), "ChainsawDensity") == 0) super_density = v;
    if (strcasecmp(key.c_str(), "ConfigurableWeaponClusterRange") == 0) weapon_cluster_range = v;
    if (strcasecmp(key.c_str(), "FinaleItemClusterCount") == 0) finale_clusters = static_cast<int>(v);
}

std::vector<std::vector<int>> clusters(const std::vector<const float*>& pos, float range) {
    std::vector<std::vector<int>> out;
    std::vector<bool> in(pos.size(), false);
    for (size_t i = 0; i < pos.size(); ++i) {
        if (in[i]) continue;
        out.push_back({static_cast<int>(i)});
        for (size_t j = i + 1; j < pos.size(); ++j) {
            if (in[j]) continue;
            const float d[3] = {pos[i][0] - pos[j][0], pos[i][1] - pos[j][1], pos[i][2] - pos[j][2]};
            if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] >= range * range) continue;
            in[j] = true;
            out.back().push_back(static_cast<int>(j));
        }
    }
    return out;
}

void thin(std::vector<Spawn>& sp, const navm::NavMesh* nav, const Params& p, uint32_t* rng) {
    Thinner t{sp, nav, rng};
    const bool mesh = nav && nav->ok();
    // [Bin] the walkable area: every area with a flow that is no finale area, in units of 100
    // yards (3600 units) square; a map with none counts as one.
    float scale = 0;
    if (mesh)
        for (uint32_t a = 0; a < nav->area_count(); ++a) {
            const int ai = static_cast<int>(a);
            if (nav->flow(ai) < 0 || (nav->spawn_attr(ai) & navm::kNavFinale)) continue;
            const vnavfmt::VnavArea& na = nav->area(ai);
            scale += (na.x1 - na.x0) * (na.y1 - na.y0) / (3600.f * 3600.f);
        }
    if (scale <= 0) scale = 1.f;

    std::vector<Cluster> finale;
    std::vector<Cluster> pool[kPoolCount];
    for (int k = 0; k < kPoolCount; ++k) {
        std::vector<int> idx;
        std::vector<const float*> pos;
        std::vector<bool> in_finale;
        for (size_t i = 0; i < sp.size(); ++i) {
            if (sp[i].pool != k || sp[i].removed) continue;
            if (!sp[i].prop && sp[i].must_exist) continue;
            // [Bin] the weapon_spawns are gathered by themselves, with no look at the mesh.
            const int area = mesh && k != kWeapon ? nav->find_area(sp[i].pos, 500.f) : -1;
            if (!sp[i].prop && area >= 0 && (nav->spawn_attr(area) & (navm::kNavPlayerStart | navm::kNavCheckpoint))) continue;
            idx.push_back(static_cast<int>(i));
            pos.push_back(sp[i].pos);
            in_finale.push_back(area >= 0 && (nav->spawn_attr(area) & navm::kNavFinale));
        }
        // [Bin] these are not clustered, and a finale area makes no difference to them.
        const bool single = k == kAmmo || k == kUpgrade || k == kUpgradePack || k == kChainsaw || k == kGrenadeLauncher || k == kM60;
        const bool shares_finale = k == kMolotov || k == kPipeBomb || k == kVomitJar || k == kGasCan || k == kOxygen || k == kPropane;
        for (const Cluster& c : clusters(pos, single ? 0.f : k == kWeapon ? p.weapon_cluster_range : 50.f)) {
            Cluster real;
            for (int m : c) real.push_back(idx[static_cast<size_t>(m)]);
            if (!single && in_finale[static_cast<size_t>(c[0])]) {
                if (shares_finale) finale.push_back(real);
                continue;  // the others stay as the map has them
            }
            pool[k].push_back(real);
        }
    }
    for (int k = 0; k < kPoolCount; ++k) {
        if (k == kUpgrade || k == kChainsaw || k == kGrenadeLauncher || k == kM60) continue;
        if (p.density[k] < 0) continue;  // all of them
        t.keep_spread(pool[k], static_cast<int>(p.density[k] * scale));
    }
    // [Bin] the chainsaws, grenade launchers and M60s: one number dealt round the three from a
    // random one; below one, its fraction is the chance of one.
    const float sf = p.super_density * scale;
    int supers = static_cast<int>(sf);
    if (sf > 0 && sf < 1.f && sf > between(rng, 0.f, 1.f)) supers = 1;
    const int have[3] = {static_cast<int>(pool[kChainsaw].size()), static_cast<int>(pool[kGrenadeLauncher].size()),
                         static_cast<int>(pool[kM60].size())};
    int give[3] = {0, 0, 0};
    supers = std::min(supers, have[0] + have[1] + have[2]);
    for (int k = pick(rng, 3); supers > 0; k = (k + 1) % 3)
        if (give[k] < have[k]) {
            ++give[k];
            --supers;
        }
    t.keep_random(pool[kChainsaw], give[0]);
    t.keep_random(pool[kGrenadeLauncher], give[1]);
    t.keep_random(pool[kM60], give[2]);
    // [Bin] director_per_map_weapon_upgrade_chance 0.25: one laser sight box, or none.
    t.keep_random(pool[kUpgrade], between(rng, 0.f, 1.f) < 0.25f ? 1 : 0);
    t.keep_random(finale, p.finale_clusters);
}

}  // namespace place

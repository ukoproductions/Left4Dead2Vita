// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mutation.h"

#include <string.h>

#include <utility>
#include <vector>

#include "navmesh.h"

namespace mutation {
namespace {

uint32_t next(uint32_t* s) {
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return *s = x;
}
float upto(uint32_t* s, float most) { return static_cast<float>(next(s) >> 8) / 16777216.f * most; }

}  // namespace

Things things(const Ask& ask) {
    // [Bin] the weapons' classes by their numbers (server.dll 0x107a3f50); "ammo" a pile of it, "upgrade_item" the laser sights.
    static const char* const kThings[] = {
        "weapon_pistol", "weapon_smg", "weapon_pumpshotgun", "weapon_autoshotgun", "weapon_rifle", "weapon_hunting_rifle", "weapon_smg_silenced",
        "weapon_shotgun_chrome", "weapon_rifle_desert", "weapon_sniper_military", "weapon_shotgun_spas", "weapon_first_aid_kit", "weapon_molotov",
        "weapon_pipe_bomb", "weapon_pain_pills", "weapon_gascan", "weapon_propanetank", "weapon_oxygentank", "weapon_melee", "weapon_chainsaw",
        "weapon_grenade_launcher", "weapon_adrenaline", "weapon_defibrillator", "weapon_vomitjar", "weapon_rifle_ak47", "weapon_gnome",
        "weapon_cola_bottles", "weapon_fireworkcrate", "weapon_upgradepack_incendiary", "weapon_upgradepack_explosive", "weapon_pistol_magnum",
        "weapon_smg_mp5", "weapon_rifle_sg552", "weapon_sniper_awp", "weapon_sniper_scout", "weapon_rifle_m60", "ammo", "upgrade_item"};
    Things t;
    float n = 0;
    std::string s;
    for (const char* cls : kThings) {
        if (ask("AllowWeaponSpawn", cls, 0, &n, &s) == 1 && n == 0.f) t.refused.push_back(cls);
        if (ask("ConvertWeaponSpawn", cls, 0, &n, &s) == 2) {
            if (s.size() > 6 && s.compare(s.size() - 6, 6, "_spawn") == 0) s.resize(s.size() - 6);
            if (s != cls) t.becomes.push_back({cls, s});
        }
        if (ask("ShouldAvoidItem", cls, 0, &n, &s) == 1 && n != 0.f) t.avoided.push_back(cls);
        if (ask("AllowFallenSurvivorItem", cls, 0, &n, &s) == 1 && n == 0.f) t.not_on_fallen.push_back(cls);
    }
    for (int c = 1; c < 9; ++c)
        if (ask("ConvertZombieClass", nullptr, c, &n, &s) == 1 && n >= 1.f && n < 9.f) t.zombie[c] = static_cast<uint8_t>(n);
    for (int i = 0; i < 16 && ask("GetDefaultItem", nullptr, i, &n, &s) == 2; ++i) t.first.push_back(s);
    return t;
}

bool gnome_spot(const navm::NavMesh& nav, const float at[3], const std::function<bool(const float p[3])>& free, uint32_t* rng, float out[3]) {
    const int from = nav.nearest_area(at, 10000.f);
    if (from < 0) return false;
    std::vector<int> areas;
    nav.search_around(from, at, 1000.f, true, [&](int a) {
        if (nav.spawn_attr(a) & navm::kNavCheckpoint) areas.push_back(a);
        return true;
    });
    for (size_t i = areas.size(); i > 0; --i) {
        std::swap(areas[i - 1], areas[next(rng) % i]);
        const int a = areas[i - 1];
        const vnavfmt::VnavArea& r = nav.area(a);
        float p[3] = {r.x0 + upto(rng, r.x1 - r.x0), r.y0 + upto(rng, r.y1 - r.y0), 0};
        p[2] = nav.height(a, p[0], p[1]);
        if (!free(p)) continue;
        memcpy(out, p, sizeof p);
        return true;
    }
    return false;
}

}  // namespace mutation

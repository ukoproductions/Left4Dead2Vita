// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 [Bin] the uncommon infected: what the game's own maps' commons are apart from the others. Told by the
// body's type (server.dll 0x10402520, Infected::Spawn), which is one per model.
//
// v1.0.6 [Bin] what they carry, which is settled when they come into being (0x10402a9a to 0x10402e2c) and falls when
// they die (0x10403d50), and how much they take:
//   a hazmat suit      a bile jar, one in ten (sv_infected_ceda_vomitjar_probability)
//   the riot police    their baton, 15 of a hundred (sv_infected_riot_control_tonfa_probability)
//   a policeman        his, 3 of a hundred (sv_infected_police_tonfa_probability)
//   a fallen survivor  a molotov; a pipe bomb, pills and a kit each by the map's own density of pipe bombs and of
//                      pills out of 3; twenty times a common's health, no fire, no beep that calls him. One of them
//                      at a time (z_fallen_max_count), and none for 300 s once one is killed. Hurt or touched, he runs
//                      (common_mind.h).
//   Jimmy Gibbs Jr.    from Normal on twenty times the health; no fire, no beep. He comes in the mall's finale alone:
//                      60 to 240 s after it began, the next common is him, one time in three (0x103ffbdf, 0x1035a710).
//
// Platform-independent (host tests and the Vita).
#pragma once

#include <stdint.h>
#include <string.h>

namespace uncommon {

enum Trait : uint8_t {
    kFireproof = 2,   // the hazmat suits: 0x103fe070 no flame takes on them
    kMudman = 4,
    kDeaf = 8,        // the road crew's ear protectors
    kFallen = 16,     // the fallen survivor
    kArmoured = 32,   // the riot police
    kJimmyGibbs = 64,
};

// The traits of a common by its model's name ("common_male_ceda").
inline uint8_t traits_of(const char* model) {
    if (!model) return 0;
    if (strstr(model, "ceda")) return kFireproof;
    if (strstr(model, "mud")) return kMudman;
    if (strstr(model, "roadcrew")) return kDeaf;
    if (strstr(model, "fallen")) return kFallen | kFireproof | kDeaf;  // v1.0.6 0x10402c26
    if (strstr(model, "jimmy")) return kFireproof | kDeaf | kJimmyGibbs;  // v1.0.6 0x10402bcd
    if (strstr(model, "riot")) return kArmoured;
    return 0;
}

constexpr const char* kJimmy = "common_male_jimmy";
constexpr float kJimmyFrom = 60.f, kJimmyTo = 240.f, kJimmyChance = 33.f;
constexpr float kTough = 20.f;               // sv_fallen_survivor_health_multiplier, and Jimmy's own
constexpr int kMostFallen = 1;               // z_fallen_max_count
constexpr float kNoFallenFor = 300.f;        // z_fallen_kill_suppress_time

// How many times a common's health it has.
inline float toughness(const char* model, bool easy) {
    if (!model) return 1.f;
    if (strstr(model, "fallen")) return kTough;
    return strstr(model, "jimmy") && !easy ? kTough : 1.f;
}

// v1.0.6 [Bin] server.dll 0x10406104 to 0x104061e8: what a round of this gun takes from a common with `most` health when
// it is new, where `amount` is what it takes by its distance and the difficulty. A heavy round is the end of it. So is the
// Magnum's, and outside Realism a hunting or a sniper rifle's, wherever it lands but in the head, where only `amount`
// counts (what a hit there does by itself: common_mind.h, dies_by_the_head); of a fallen survivor's health they take half.
struct Round {
    bool heavy = false, magnum = false, sniper = false;
};
inline float round_takes(float amount, float most, bool head, const Round& r, bool fallen, bool realism) {
    if (r.heavy) return 10000.f;
    if (head || !(r.magnum || (r.sniper && !realism))) return amount;
    return fallen ? most * 0.5f : amount > most ? amount : most;
}

// What it has on it.
enum Load : uint8_t { kJar = 1, kBaton = 2, kMolotov = 4, kPipeBomb = 8, kPills = 16, kKit = 32 };
constexpr int kLoads = 6;
constexpr const char* kLoadClass[kLoads] = {"weapon_vomitjar", "tonfa", "weapon_molotov", "weapon_pipe_bomb", "weapon_pain_pills", "weapon_first_aid_kit"};

struct Odds {
    float jar = 0.1f, riot = 0.15f, police = 0.03f;
    float pipe_bombs = 6.48f, pills = 6.48f;     // the round's densities (item_placement.h)
    uint8_t none = 0;                            // Load: what the mode does not let a fallen survivor carry
};

// `random01()`: 0 to 1.
template <class Random>
uint8_t load_of(const char* model, const Odds& o, Random random01) {
    if (!model) return 0;
    if (strstr(model, "ceda")) return random01() < o.jar ? kJar : 0;
    if (strstr(model, "riot")) return random01() < o.riot ? kBaton : 0;
    if (strstr(model, "police")) return random01() < o.police ? kBaton : 0;
    if (!strstr(model, "fallen")) return 0;
    uint8_t l = kMolotov;
    if (3.f * random01() < o.pipe_bombs) l |= kPipeBomb;
    if (3.f * random01() < o.pills) l |= kPills;
    if (3.f * random01() < o.pills) l |= kKit;
    return static_cast<uint8_t>(l & ~o.none);
}

}  // namespace uncommon

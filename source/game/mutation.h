// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 What the script of a mutation changes in the game's rules.
//
// [Data] The options that begin with "cm_" in the DirectorOptions of scripts/vscripts/mutation*.nut and community*.nut.
// [Bin] server.dll asks for each by its name where its rule takes hold; the first of the scripts' tables that has it
// counts (ChallengeScript, LocalScript, MapScript, DirectorScript). Those of the director (how many commons, which
// specials) are in director.h. The rules:
//
// - kClaw: what a common's claw takes before the difficulty (0x1025e28c): 1.
// - kHeadshots (0x10404f6f): bullets, buckshot and clubs do nothing to a common unless they hit its head, but it notices
//   who did it. Fire and blasts work. No shove kills it (0x104006d0), and the bots aim at its eyes (0x103fe130).
// - kFuel (0x103cabec): a chainsaw burns no fuel.
// - kGetsUp (0x1032f499): who goes down while a Hunter, Smoker, Jockey or Charger holds them is let go and stands up at
//   once, as if helped; for 5 seconds no Charger goes for them.
// - kHurry (0x1039e370): the bots always hurry.
// - kFades (0x10275be0): who comes to life has all health as temporary health, and 1 besides (0x1031d100). Pills make the
//   times somebody was down forgotten (0x103dd83d).
// - kHealingGnome (0x10275d60): who comes to life gets 100 more temporary health, as far as there is room, and has never
//   been down (0x102589bd); the gnome in the hands gives 1.5 a second (sv_healing_gnome_replenish_rate, 0x10315970).
// - kVip (0x10275cd0): the infected go for who has the gnome in the hands as for one covered in bile (0x103256d0).
// - Either of the two: the chapter the session starts with (0x1025bf30) has a gnome near the team (0x1027b940), it glows
//   (0x103cec21); no chapter ends (0x10275d90) and no rescue leaves (0x10276a72) unless a survivor there has it in the hands.
// - kFirstOut (0x1027ad80): the rescue leaves with the first one in it.
// - kPills (0x10275a00): off: medicine never becomes what the team needs (pill_change.h).
// - kRescue (0x102759d0): off: the dead do not wait in closets (rescue.h).
// - kNoBots (0x1025d580): no bots. ([Data] the modes that say so are for one player anyway.)
// - kDecay (0x10266480): how fast temporary health goes, in place of the convar pain_pills_decay_rate.
// - kMostDown (0x10303aa3): how often one may go down before the next time kills, in place of the convar
//   survivor_max_incapacitated_count (2).
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace navm {
class NavMesh;
}

namespace mutation {

enum Option : int {
    kClaw, kHeadshots, kFuel, kGetsUp, kHurry, kFades, kHealingGnome, kVip, kFirstOut, kPills, kRescue, kNoBots, kDecay, kMostDown, kOptions
};
inline const char* const* names() {
    static const char* const k[kOptions] = {"cm_BaseCommonAttackDamage", "cm_HeadshotOnly", "cm_InfiniteFuel", "cm_AutoReviveFromSpecialIncap", "cm_ShouldHurry",
                                            "cm_TempHealthOnly", "cm_HealingGnome", "cm_VIPTarget", "cm_FirstManOut", "cm_AllowPillConversion", "cm_AllowSurvivorRescue",
                                            "cm_NoSurvivorBots", "TempHealthDecayRate", "SurvivorMaxIncapacitatedCount"};
    return k;
}

struct Rules {
    float v[kOptions] = {};
    bool has[kOptions] = {};
    // The next of the scripts' tables: what an earlier one says stays.
    void add(const float* value, const bool* there) {
        for (int k = 0; k < kOptions; ++k)
            if (there[k] && !has[k]) has[k] = true, v[k] = value[k];
    }
    bool on(Option o, bool otherwise = false) const { return has[o] ? v[o] != 0.f : otherwise; }
    float claw() const { return has[kClaw] ? v[kClaw] : 1.f; }
    bool gnome() const { return on(kHealingGnome) || on(kVip); }
};

// What the functions in the mode's script say of the things that lie about and of what a survivor carries. [Data] Those of
// the shipped modes answer from fixed lists by the thing's class, so each is asked once a round.
// - AllowWeaponSpawn (0x10279e40): asked for each gun a weapon_spawn may become (0x102a098a), of every weapon spawn as it
//   comes to life (0x102a248d; refused, it goes) and for what a health cabinet holds (0x102c1b6d).
// - ConvertWeaponSpawn (0x10279fa0): the class of the spawn that takes its place (0x102a0526), with its count.
// - ShouldAvoidItem (0x1027a2c0): what the bots leave alone (0x103a4886).
// - AllowFallenSurvivorItem (0x10279ee0): what a fallen survivor may carry (0x10402cdf).
// - GetDefaultItem (0x1027a120): what a survivor comes to life with in place of the pistol, one thing after another.
// - ConvertZombieClass (0x1027a060): what a special infected comes to life as (0x10328791), by the game's numbers: 1 Smoker,
//   2 Boomer, 3 Hunter, 4 Spitter, 5 Jockey, 6 Charger, 8 Tank ([Data] "Riding My Survivor": all 5; "Taaannnk!!": all 8).
struct Things {
    std::vector<std::string> refused, avoided, not_on_fallen, first;
    std::vector<std::pair<std::string, std::string>> becomes;  // "weapon_pipe_bomb", "weapon_molotov"
    uint8_t zombie[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
    static bool in(const std::vector<std::string>& list, const std::string& cls) {
        for (const std::string& s : list)
            if (s == cls) return true;
        return false;
    }
    bool allows(const std::string& cls) const { return !in(refused, cls); }
    bool avoids(const std::string& cls) const { return in(avoided, cls); }
    bool on_fallen(const std::string& cls) const { return allows(cls) && !in(not_on_fallen, cls); }
    const std::string& turned(const std::string& cls) const {  // itself: it stays what it is
        for (const auto& b : becomes)
            if (b.first == cls) return b.second;
        return cls;
    }
    // What a spawn of that class is once it has come to life; "" nothing. (The spawn that takes its place is asked about too.)
    std::string spawned(std::string cls) const {
        for (int n = 0; n < 8 && allows(cls); ++n) {
            const std::string to = turned(cls);
            if (to == cls) return cls;
            cls = to;
        }
        return allows(cls) ? cls : std::string();
    }
};
// ask(function, a class or null, a number, the number it says, the text it says): 0 nothing, 1 a number, 2 a text.
using Ask = std::function<int(const char* fn, const char* about, int number, float* value, std::string* text)>;
Things things(const Ask& ask);

constexpr float kGnomeRate = 1.5f;     // temporary health a second
constexpr float kGnomeGift = 100.f;    // ... to who comes to life
constexpr float kSpared = 5.f;         // seconds in which no Charger goes for who got up by themselves

// [Bin] 0x1027b4b0 where the campaign's gnome is put, near `at` (a pile of ammunition or a kit by the start, else the start
// itself): somewhere in a CHECKPOINT area within 1000 units, each asked once, where a box 16 wide and 72 high is `free`.
// False: nowhere, so at `at`. (Near a melee weapon it is put at that one's middle.) It falls from 32 above.
bool gnome_spot(const navm::NavMesh& nav, const float at[3], const std::function<bool(const float p[3])>& free, uint32_t* rng, float out[3]);
constexpr float kGnomeNear = 600.f, kGnomeUp = 32.f;

}  // namespace mutation

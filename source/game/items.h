// v0.44: the survivor's weapons and items. What each weapon and item is comes from the game's
// own scripts (scripts/weapon_*.txt and scripts/melee/*.txt, copied by chrconv --weapons view):
// [Data] "bucket" (the inventory slot), "WeaponType", "playermodel" (lying in the world),
// "viewmodel" and the CharacterViewmodelAddon arms, "primary_ammo", "clip_size", and the gun
// fields weapon::parse_script reads.
//
// Sources for the rest:
// - [Bin] server.dll's weapon ID table (weapon_none = 0, weapon_pistol = 1, ...). A
//   weapon_item_spawn's "itemN" key enables weapon ID N ([Ours] reading; it matches c1m2's gun
//   store racks).
// - [Bin] the ammo types' maximums (ammo_*_max): assault rifle 360, SMG 650, shotgun 72,
//   auto shotgun 90, hunting rifle 150, sniper rifle 180, grenade launcher 30, M60 0 (its clip
//   only), pistol -2 (never runs out).
// - [Obs] the weapon_spawn "weapon_selection" groups (tier1_any, any_rifle, ...), as the game
//   hands them out. [Ours] the Counter-Strike weapons are left out of them ([Bin] the spawns'
//   "no_cs_weapons").
//
// Platform-independent and host-tested.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "weapon.h"

namespace items {

// [Data] "bucket": the inventory slot.
enum Slot : int { kPrimary = 0, kSecondary = 1, kThrowable = 2, kKit = 3, kPills = 4, kCarried = 5, kSlots = 6 };

struct Kind {
    std::string cls;          // "weapon_rifle"; melee: "weapon_melee" with `melee` set
    std::string melee;        // "fireaxe" for a melee weapon, else ""
    // v0.62.8 its name on the network: a melee weapon's own (every one's class is weapon_melee).
    const std::string& wire() const { return melee.empty() ? cls : melee; }
    std::string print;        // "printname"
    int slot = kPrimary;
    std::string type;         // "WeaponType" (rifle, shotgun, pistol, melee, carried_prop, ...)
    std::string world;        // the world model's stem ("w_rifle_m16a2"); drawn from pickups/
    std::string view;         // the viewmodel's stem ("v_rifle"); from weapons/
    std::string view_dual;    // "viewmodel_dual" (two pistols)
    std::string snd_shot;     // SoundData "single_shot" (a gun's shot, PainPills.Use)
    std::string snd_hit, snd_miss;  // SoundData "melee_hit" / "melee_miss"
    float damage = 0;         // melee: "damage"
    // [Data] TextureData "weapon" (melee: "sprite_active"): the HUD icon's texture and rectangle
    // in texels (w/h 0: the whole texture).
    std::string icon;
    int icon_x = 0, icon_y = 0, icon_w = 0, icon_h = 0;
    std::string ammo;         // "primary_ammo" ("AMMO_TYPE_ASSAULTRIFLE")
    std::vector<std::pair<std::string, std::string>> arms;  // talker name -> arms stem
    weapon::Script gun;       // the gun fields (clip, damage, spread, cycle, ...)
    float refire = 0.8f;      // melee: "refire_delay"
    // v0.47: a melee weapon's swings ([Data] "primaryattacks": each its viewmodel "activity",
    // "duration", and the hit window "starttime".."endtime" in seconds from the swing's start),
    // in the script's order.
    struct Swing {
        std::string activity;
        float duration = 0, start = 0, end = 0;
    };
    std::vector<Swing> swings;
    // v0.45: "PlayerAnimationExtension" (the third-person animation set: "m4", "mp5", "xm1014",
    // "pistol", ...) and "Tier" (0 none, 1 or 2 for the guns).
    std::string anim_ext;
    // v0.62.8 [Data] a melee script's third-person activities ("activity_idle" ... "activity_jump"):
    // what a survivor holding it plays. Empty for other weapons.
    struct MeleeActs {
        std::string idle, run, crouchidle, crouchrun, idleinjured, runinjured, jump;
    } melee_acts;
    int tier = 0;
    int weight = 0;           // v0.62.8 [Data] "weight": a heavier pickup goes in hand
    // v0.45: the survivors' third-person activity suffix for this item ("RIFLE", "SMG",
    // "PUMPSHOTGUN", "SHOTGUN", "SNIPER", "PISTOL"): the anim_ext mapped to the activity names
    // the survivors' animation libraries use ([Data] anim_*.mdl: ACT_RELOAD_M4 sits with the
    // RIFLE set, ACT_PRIMARYATTACK_XM1014 with SHOTGUN, M3S90 with PUMPSHOTGUN).
    const char* survivor_suffix(bool dual = false) const;
    bool gun_like() const { return slot == kPrimary || (slot == kSecondary && melee.empty() && cls != "weapon_chainsaw"); }
};

// [Bin] reserve ammo for a primary_ammo type: the most it can hold; -2 = unlimited, -1 = none.
int ammo_max(const std::string& ammo_type);
// [Bin] the class of weapon ID `id` ("weapon_pistol" for 1), or "" if out of range.
const char* weapon_by_id(int id);

class Catalog {
public:
    // One script: `name` as listed in scripts/weapons.txt ("weapon_rifle", "melee/fireaxe").
    bool add(const std::string& name, const char* text, size_t size);
    size_t size() const { return kinds_.size(); }
    const Kind* find(const std::string& cls, const std::string& melee = std::string()) const;
    const Kind& at(size_t i) const { return kinds_[i]; }
    // The weapons a weapon_spawn's "weapon_selection" may hand out (a weapon class works too).
    std::vector<const Kind*> selection(const std::string& group) const;
    std::vector<const Kind*> melee_all() const;
    // The carried prop whose world model is `model` ("models/w_models/weapons/w_cola.mdl"), or null.
    const Kind* carryable_by_model(const std::string& model) const;

private:
    std::vector<Kind> kinds_;
};

struct Held {
    const Kind* kind = nullptr;
    weapon::State state;      // clip, reserve ammo (-2: unlimited), dual pistols, timers
};

class Inventory {
public:
    // A new round: one pistol ([Obs] every survivor starts with one).
    void reset(const Catalog& cat);
    Held& slot(int s) { return slots_[s]; }
    const Held& slot(int s) const { return slots_[s]; }
    int active() const { return active_; }
    Held& current() { return slots_[active_]; }
    // Takes `k`: into its slot. What was there before is returned in *dropped (kind null if
    // nothing). A second pistol makes dual pistols; the same primary again gives its reserve
    // ammo (v0.62.8 [Bin] CWeaponSpawn's use: only when the reserve is not full, and not the clip).
    // Returns false if nothing changed (a full kit slot picking up the same kit, ...).
    // v0.62.8 [Bin] the rules' FShouldSwitchWeapon: the new one goes in hand if it is a carried
    // prop, nothing is in hand (it replaced what was), or its script "weight" is higher (a gun
    // 20-25, pistols and melee 5, items 2).
    bool take(const Kind* k, Held* dropped);
    // v0.62.8: would take() change anything? (Asked before a request to the host.)
    bool can_take(const Kind* k) const;
    // Makes slot `s` active if it holds something; carrying a prop drops it first (*dropped).
    bool select(int s, Held* dropped);
    // The next / previous filled slot (not the carried one), as the weapon wheel steps.
    int next_filled(int from, int dir) const;
    // Ammo pile: the primary's reserve to its maximum. False if nothing to refill.
    bool refill();
    // The active slot's item is used up (pills taken, kit applied, prop delivered).
    void consume();

private:
    Held slots_[kSlots];
    int active_ = kSecondary;
    int last_weapon_ = kSecondary;
};

}  // namespace items

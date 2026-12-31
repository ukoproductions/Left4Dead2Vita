// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "items.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "kv_text.h"

namespace items {

namespace {
// [Bin] the sets the weapon classes' activity tables name, and where they leave their own name.
struct StanceSet {
    const char* name;     // ACT_IDLE_<name> and so on
    const char* injured;  // ACT_*_INJURED_<name>
    const char* calm_idle, *calm_move;  // ACT_IDLE_CALM_, ACT_WALK_CALM_ / ACT_RUN_CALM_; "" the plain one
    const char* jump;     // ACT_JUMP_<name>
    bool walk_injured;    // false: the injured walk is the plain one
};
constexpr StanceSet kRifle = {"RIFLE", "RIFLE", "RIFLE", "RIFLE", "RIFLE", true};
constexpr StanceSet kSmg = {"SMG", "SMG", "SMG", "SMG", "SMG", true};
constexpr StanceSet kPump = {"PUMPSHOTGUN", "PUMPSHOTGUN", "PUMPSHOTGUN", "PUMPSHOTGUN", "SHOTGUN", true};
constexpr StanceSet kAuto = {"SHOTGUN", "PUMPSHOTGUN", "SHOTGUN", "PUMPSHOTGUN", "SHOTGUN", true};
constexpr StanceSet kSniper = {"SNIPER", "SNIPER", "SNIPER", "SNIPER", "RIFLE", true};
constexpr StanceSet kMilitary = {"SNIPER_MILITARY", "SNIPER_MILITARY", "SNIPER_MILITARY", "SNIPER_MILITARY", "RIFLE", true};
constexpr StanceSet kPistol = {"PISTOL", "PISTOL", "PISTOL", "PISTOL", "PISTOL", true};
constexpr StanceSet kElites = {"ELITES", "ELITES", "ELITES", "ELITES", "DUAL_PISTOL", true};
constexpr StanceSet kPaddles = {"ELITES", "ELITES", "ELITES", "ELITES", "ITEM", true};
constexpr StanceSet kChainsaw = {"CHAINSAW", "CHAINSAW", "", "", "CHAINSAW", true};
constexpr StanceSet kGrenade = {"GREN", "GREN", "", "", "ITEM", true};
constexpr StanceSet kKitSet = {"FIRSTAIDKIT", "FIRSTAIDKIT", "", "", "ITEM", true};
constexpr StanceSet kGasCan = {"GASCAN", "GASCAN", "GASCAN", "", "GASCAN", false};
constexpr StanceSet kOxygen = {"O2", "O2", "O2", "", "O2", false};
constexpr StanceSet kGnome = {"GNOME", "GNOME", "GNOME", "GNOME", "GNOME", true};

const StanceSet& set_of(const std::string& cls, bool dual) {
    static const struct { const char* cls; const StanceSet* set; } kSets[] = {
        {"weapon_rifle", &kRifle}, {"weapon_rifle_ak47", &kRifle}, {"weapon_rifle_desert", &kRifle}, {"weapon_rifle_sg552", &kRifle}, {"weapon_smg_mp5", &kRifle},
        {"weapon_smg", &kSmg}, {"weapon_smg_silenced", &kSmg},
        {"weapon_pumpshotgun", &kPump}, {"weapon_shotgun_chrome", &kPump}, {"weapon_grenade_launcher", &kPump},
        {"weapon_autoshotgun", &kAuto}, {"weapon_shotgun_spas", &kAuto},
        {"weapon_hunting_rifle", &kSniper}, {"weapon_sniper_awp", &kSniper}, {"weapon_sniper_scout", &kSniper},
        {"weapon_sniper_military", &kMilitary}, {"weapon_rifle_m60", &kMilitary},
        {"weapon_chainsaw", &kChainsaw}, {"weapon_defibrillator", &kPaddles},
        {"weapon_molotov", &kGrenade}, {"weapon_pipe_bomb", &kGrenade}, {"weapon_vomitjar", &kGrenade}, {"weapon_pain_pills", &kGrenade}, {"weapon_adrenaline", &kGrenade},
        {"weapon_first_aid_kit", &kKitSet}, {"weapon_cola_bottles", &kKitSet}, {"weapon_upgradepack_incendiary", &kKitSet}, {"weapon_upgradepack_explosive", &kKitSet},
        {"weapon_gascan", &kGasCan}, {"weapon_propanetank", &kGasCan}, {"weapon_fireworkcrate", &kGasCan}, {"weapon_oxygentank", &kOxygen}, {"weapon_gnome", &kGnome},
    };
    for (const auto& s : kSets)
        if (cls == s.cls) return *s.set;
    return cls == "weapon_pistol" && dual ? kElites : kPistol;
}
}  // namespace

void Kind::stance(Stance s, bool dual, char* out, size_t n) const {
    if (!melee_stance[static_cast<int>(s)].empty()) {
        snprintf(out, n, "%s", melee_stance[static_cast<int>(s)].c_str());
        return;
    }
    const StanceSet& t = set_of(cls, dual);
    const char* act = "IDLE";
    const char* set = t.name;
    switch (s) {
        case Stance::Idle: break;
        case Stance::CrouchIdle: act = "CROUCHIDLE"; break;
        case Stance::RunCrouch: act = "RUN_CROUCH"; break;
        case Stance::Walk: act = "WALK"; break;
        case Stance::Run: act = "RUN"; break;
        case Stance::IdleInjured: act = "IDLE_INJURED", set = t.injured; break;
        case Stance::WalkInjured: act = t.walk_injured ? "WALK_INJURED" : "WALK", set = t.injured; break;
        case Stance::RunInjured: act = "RUN_INJURED", set = t.injured; break;
        case Stance::IdleCalm:
            if (t.calm_idle[0]) act = "IDLE_CALM", set = t.calm_idle;
            break;
        case Stance::WalkCalm:
            act = t.calm_move[0] ? "WALK_CALM" : "WALK";
            if (t.calm_move[0]) set = t.calm_move;
            break;
        case Stance::RunCalm:
            act = t.calm_move[0] ? "RUN_CALM" : "RUN";
            if (t.calm_move[0]) set = t.calm_move;
            break;
        case Stance::Jump: act = "JUMP", set = t.jump; break;
    }
    snprintf(out, n, "ACT_%s_%s", act, set);
}

const char* Kind::stance_set(bool dual) const { return set_of(cls, dual).name; }

const char* Kind::stumble_set() const {
    constexpr size_t kPlain = sizeof "ACT_TERROR_SHOVED_FORWARD" - 1;
    if (!melee.empty()) return melee_shove.size() > kPlain ? melee_shove.c_str() + kPlain : "_MELEE";
    return cls == "weapon_chainsaw" ? "_CHAINSAW" : cls == "weapon_pistol" || cls == "weapon_pistol_magnum" ? "_MELEE" : "";
}

const char* Kind::fire_act(bool dual, bool left) const {
    const StanceSet* s = &set_of(cls, dual);
    if (s == &kElites) return left ? "ACT_PRIMARYATTACK_ELITES_L" : "ACT_PRIMARYATTACK_ELITES_R";
    if (s == &kSmg || cls == "weapon_smg_mp5") return "ACT_PRIMARYATTACK_SMG";
    if (s == &kAuto || cls == "weapon_grenade_launcher") return "ACT_PRIMARYATTACK_XM1014";
    if (s == &kPump) return "ACT_PRIMARYATTACK_PUMPSHOTGUN";
    if (s == &kRifle || s == &kSniper || s == &kMilitary) return "ACT_PRIMARYATTACK_RIFLE";
    return "ACT_PRIMARYATTACK_PISTOL";
}

const char* Kind::reload_act(bool dual) const {
    const StanceSet* s = &set_of(cls, dual);
    if (s == &kElites) return "ACT_RELOAD_ELITES";
    if (s == &kSmg) return "ACT_RELOAD_SMG";
    if (cls == "weapon_grenade_launcher") return "ACT_RELOAD_GRENADE_LAUNCHER";
    if (s == &kAuto) return "ACT_RELOAD_SHOTGUN";
    if (s == &kPump) return "ACT_RELOAD_PUMPSHOTGUN";
    if (s == &kSniper || cls == "weapon_sniper_military" || cls == "weapon_rifle_sg552" || cls == "weapon_smg_mp5") return "ACT_RELOAD_RIFLE";
    if (s == &kRifle || cls == "weapon_rifle_m60") return "ACT_RELOAD_M4";
    return "ACT_RELOAD_PISTOL";
}

namespace {

// [Bin] the weapon ID table, in order (index = ID).
const char* const kWeaponIds[] = {
    "weapon_none", "weapon_pistol", "weapon_smg", "weapon_pumpshotgun", "weapon_autoshotgun", "weapon_rifle",
    "weapon_hunting_rifle", "weapon_smg_silenced", "weapon_shotgun_chrome", "weapon_rifle_desert", "weapon_sniper_military",
    "weapon_shotgun_spas", "weapon_first_aid_kit", "weapon_molotov", "weapon_pipe_bomb", "weapon_pain_pills", "weapon_gascan",
    "weapon_propanetank", "weapon_oxygentank", "weapon_melee", "weapon_chainsaw", "weapon_grenade_launcher", "weapon_ammo_pack",
    "weapon_adrenaline", "weapon_defibrillator", "weapon_vomitjar", "weapon_rifle_ak47", "weapon_gnome", "weapon_cola_bottles",
    "weapon_fireworkcrate", "weapon_upgradepack_incendiary", "weapon_upgradepack_explosive", "weapon_pistol_magnum",
    "weapon_smg_mp5", "weapon_rifle_sg552", "weapon_sniper_awp", "weapon_sniper_scout", "weapon_rifle_m60",
};

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return s;
}

// "models/w_models/weapons/w_rifle_m16a2.mdl" -> "w_rifle_m16a2" (lower case, as chrconv names files).
std::string stem(const std::string& path) {
    std::string p = lower(path);
    for (char& c : p)
        if (c == '\\') c = '/';
    const size_t s = p.rfind('/');
    if (s != std::string::npos) p = p.substr(s + 1);
    if (p.size() > 4 && p.compare(p.size() - 4, 4, ".mdl") == 0) p.resize(p.size() - 4);
    return p;
}

}  // namespace

const char* weapon_by_id(int id) {
    if (id < 0 || id >= static_cast<int>(sizeof kWeaponIds / sizeof kWeaponIds[0])) return "";
    return kWeaponIds[id];
}

int ammo_max(const std::string& t) {
    struct A {
        const char* type;
        int max;
    };
    static const A kAmmo[] = {
        {"AMMO_TYPE_ASSAULTRIFLE", 360}, {"AMMO_TYPE_SMG", 650},          {"AMMO_TYPE_SHOTGUN", 72},
        {"AMMO_TYPE_AUTOSHOTGUN", 90},   {"AMMO_TYPE_HUNTINGRIFLE", 150}, {"AMMO_TYPE_SNIPERRIFLE", 180},
        {"AMMO_TYPE_GRENADELAUNCHER", 30}, {"AMMO_TYPE_M60", 0},          {"AMMO_TYPE_PISTOL", -2},
        {"AMMO_TYPE_PISTOL_MAGNUM", -2},
    };
    for (const A& a : kAmmo)
        if (strcasecmp(a.type, t.c_str()) == 0) return a.max;
    return -1;
}

bool Catalog::add(const std::string& name, const char* text, size_t size) {
    std::vector<kvt::Node> root;
    kvt::KvLexer lx(text, text + size);
    kvt::parse_block(lx, root, 0);
    const bool melee = name.rfind("melee/", 0) == 0;
    const kvt::Node* wd = nullptr;
    for (const kvt::Node& n : root)
        if (n.block && (strcasecmp(n.key.c_str(), melee ? "MeleeWeaponData" : "WeaponData") == 0)) wd = &n;
    if (!wd) return false;
    Kind k;
    if (melee) {
        k.cls = "weapon_melee";
        k.melee = lower(name.substr(6));
        k.slot = kSecondary;
        k.type = "melee";
        k.weight = 5;  // [Data] scripts/weapon_melee.txt "weight" (their class's script)
    } else {
        k.cls = lower(name);
        weapon::parse_script(text, size, &k.gun);
        // v0.50.1 [Bin] CRifle_Desert (weapon_rifle_desert) fires 3-round bursts.
        if (k.cls == "weapon_rifle_desert") k.gun.burst = 3;
    }
    for (const kvt::Node& n : wd->kids) {
        const char* key = n.key.c_str();
        if (n.block) {
            if (!strcasecmp(key, "CharacterViewmodelAddon"))
                for (const kvt::Node& a : n.kids)
                    if (!a.block) k.arms.emplace_back(a.key, stem(a.value));
            if (!strcasecmp(key, "TextureData"))
                for (const kvt::Node& t : n.kids) {
                    if (!t.block || (strcasecmp(t.key.c_str(), "weapon") != 0 && strcasecmp(t.key.c_str(), "sprite_active") != 0)) continue;
                    for (const kvt::Node& f : t.kids) {
                        const char* fk = f.key.c_str();
                        if (!strcasecmp(fk, "file")) k.icon = lower(f.value);
                        else if (!strcasecmp(fk, "x")) k.icon_x = atoi(f.value.c_str());
                        else if (!strcasecmp(fk, "y")) k.icon_y = atoi(f.value.c_str());
                        else if (!strcasecmp(fk, "width")) k.icon_w = atoi(f.value.c_str());
                        else if (!strcasecmp(fk, "height")) k.icon_h = atoi(f.value.c_str());
                    }
                    if (k.icon.rfind("vgui/hud/icon_", 0) != 0) k.icon.clear();  // a shared sheet we do not convert
                }
            if (!strcasecmp(key, "primaryattacks"))
                for (const kvt::Node& a : n.kids) {
                    if (!a.block) continue;
                    Kind::Swing sw;
                    for (const kvt::Node& f : a.kids) {
                        const char* fk = f.key.c_str();
                        const float v = static_cast<float>(atof(f.value.c_str()));
                        if (!strcasecmp(fk, "activity")) sw.activity = f.value;
                        else if (!strcasecmp(fk, "player_activity")) sw.body = f.value;
                        else if (!strcasecmp(fk, "player_activity_idle")) sw.body_still = f.value;
                        else if (!strcasecmp(fk, "duration")) sw.duration = v;
                        else if (!strcasecmp(fk, "starttime")) sw.start = v;
                        else if (!strcasecmp(fk, "endtime")) sw.end = v;
                        else if (!strcasecmp(fk, "startdir")) sw.from = swing::side(f.value.c_str());
                        else if (!strcasecmp(fk, "enddir")) sw.to = swing::side(f.value.c_str());
                        else if (!strcasecmp(fk, "force_dir")) sscanf(f.value.c_str(), "%f %f %f", &sw.force[0], &sw.force[1], &sw.force[2]);
                    }
                    if (!sw.activity.empty()) k.swings.push_back(sw);
                }
            if (!strcasecmp(key, "SoundData"))
                for (const kvt::Node& a : n.kids) {
                    if (a.block) continue;
                    if (!strcasecmp(a.key.c_str(), "single_shot")) k.snd_shot = a.value;
                    else if (!strcasecmp(a.key.c_str(), "melee_hit")) k.snd_hit = a.value;
                    else if (!strcasecmp(a.key.c_str(), "melee_miss")) k.snd_miss = a.value;
                }
            continue;
        }
        if (!strcasecmp(key, "bucket") && !melee) k.slot = atoi(n.value.c_str());
        else if (!strcasecmp(key, "WeaponType")) k.type = lower(n.value);
        else if (!strcasecmp(key, "playermodel")) k.world = stem(n.value), k.model = lower(n.value);
        else if (!strcasecmp(key, "viewmodel")) k.view = stem(n.value);
        else if (!strcasecmp(key, "viewmodel_dual")) k.view_dual = stem(n.value);
        else if (!strcasecmp(key, "damage") && melee) k.damage = static_cast<float>(atof(n.value.c_str()));
        else if (!strcasecmp(key, "damage_flags") && melee) {  // v1.1.0 "4", "128" or "128 | 4": DMG_SLASH, DMG_CLUB
            int flags = 0;
            for (const char* c = n.value.c_str(); *c;) {
                if (*c >= '0' && *c <= '9') {
                    char* e = nullptr;
                    flags |= static_cast<int>(strtol(c, &e, 10));
                    c = e;
                } else ++c;
            }
            k.slashes = (flags & 4) != 0, k.clubs = (flags & 128) != 0;
        } else if (!strcasecmp(key, "decapitates") && melee) k.decapitates = atoi(n.value.c_str()) != 0;
        else if (!strcasecmp(key, "primary_ammo")) k.ammo = n.value;
        else if (!strcasecmp(key, "printname")) k.print = n.value;
        else if (!strcasecmp(key, "refire_delay")) k.refire = static_cast<float>(atof(n.value.c_str()));
        else if (!strcasecmp(key, "PlayerAnimationExtension")) k.anim_ext = lower(n.value);
        else if (!strcasecmp(key, "Tier")) k.tier = atoi(n.value.c_str());
        else if (!strcasecmp(key, "weight")) k.weight = atoi(n.value.c_str());
        else if (melee && !strcasecmp(key, "activity_shove")) k.melee_shove = n.value;  // v0.66.1
        else if (melee && !strncasecmp(key, "activity_", 9)) {
            static const char* const kNames[Kind::kStances] = {"idle", "crouchidle", "crouchrun", "walk", "run", "idleinjured",
                                                               "walkinjured", "runinjured", "idlecalm", "walkcalm", "runcalm", "jump"};
            for (int a = 0; a < Kind::kStances; ++a)
                if (!strcasecmp(key + 9, kNames[a])) k.melee_stance[a] = n.value;
        }
    }
    if (k.slot < 0 || k.slot >= kSlots) return false;
    if (melee && k.print.empty()) k.print = k.melee;
    // Melee scripts name no arms: the survivors' arms are the same for every weapon ([Data] the
    // weapon scripts all list the same ones); filled in by the caller from any weapon.
    for (Kind& o : kinds_)
        if (o.cls == k.cls && o.melee == k.melee) {
            o = k;
            return true;
        }
    kinds_.push_back(k);
    // Whichever comes first, every kind without arms gets the ones a weapon lists.
    const std::vector<std::pair<std::string, std::string>>* arms = nullptr;
    for (const Kind& o : kinds_)
        if (!o.arms.empty()) arms = &o.arms;
    if (arms) {
        const auto copy = *arms;
        for (Kind& o : kinds_)
            if (o.arms.empty()) o.arms = copy;
    }
    return true;
}

const Kind* Catalog::find(const std::string& cls, const std::string& melee) const {
    const std::string c = lower(cls), m = lower(melee);
    for (const Kind& k : kinds_)
        if (k.cls == c && (m.empty() || k.melee == m)) return &k;
    return nullptr;
}

std::vector<const Kind*> Catalog::selection(const std::string& group) const {
    const std::string g = lower(group);
    std::vector<const char*> names;
    static const char* const kTier1[] = {"weapon_smg", "weapon_smg_silenced", "weapon_pumpshotgun", "weapon_shotgun_chrome"};
    static const char* const kTier2[] = {"weapon_rifle", "weapon_rifle_ak47", "weapon_rifle_desert", "weapon_autoshotgun",
                                         "weapon_shotgun_spas", "weapon_hunting_rifle", "weapon_sniper_military"};
    if (g == "tier1_any" || g == "any_primary") names.insert(names.end(), std::begin(kTier1), std::end(kTier1));
    if (g == "tier2_any" || g == "any_primary") names.insert(names.end(), std::begin(kTier2), std::end(kTier2));
    if (g == "tier1_shotgun") names = {"weapon_pumpshotgun", "weapon_shotgun_chrome"};
    if (g == "tier2_shotgun") names = {"weapon_autoshotgun", "weapon_shotgun_spas"};
    if (g == "any_shotgun") names = {"weapon_pumpshotgun", "weapon_shotgun_chrome", "weapon_autoshotgun", "weapon_shotgun_spas"};
    if (g == "any_smg") names = {"weapon_smg", "weapon_smg_silenced"};
    if (g == "any_rifle") names = {"weapon_rifle", "weapon_rifle_ak47", "weapon_rifle_desert"};
    if (g == "any_sniper_rifle") names = {"weapon_hunting_rifle", "weapon_sniper_military"};
    if (g == "any_pistol") names = {"weapon_pistol", "weapon_pistol_magnum"};
    std::vector<const Kind*> out;
    for (const char* n : names)
        if (const Kind* k = find(n)) out.push_back(k);
    if (names.empty())
        if (const Kind* k = find(g)) out.push_back(k);  // a weapon class
    return out;
}

std::vector<const Kind*> Catalog::melee_all() const {
    std::vector<const Kind*> out;
    for (const Kind& k : kinds_)
        if (!k.melee.empty() && k.melee != "knife" && k.melee != "riotshield") out.push_back(&k);  // [Ours] CS-only and unused ones
    return out;
}

const Kind* Catalog::carryable_by_model(const std::string& model) const {
    const std::string s = stem(model);
    for (const Kind& k : kinds_)
        if (k.slot == kCarried && k.world == s) return &k;
    return nullptr;
}

// ---- inventory --------------------------------------------------------------------------

Held fresh(const Kind* k) {
    Held h;
    h.kind = k;
    h.state.clip = k->gun.clip_size > 0 ? k->gun.clip_size : 1;
    const int m = ammo_max(k->ammo);
    h.state.reserve = m == -2 ? -2 : m < 0 ? 0 : m;
    return h;
}

const Kind* Catalog::named(const std::string& name) const {
    if (const Kind* k = find(name)) return k;
    if (const Kind* k = find("weapon_" + name)) return k;
    return find("weapon_melee", name);
}

void Inventory::reset(const Catalog& cat) {
    for (Held& h : slots_) h = Held();
    hidden_ = Held();
    down_ = false;
    had_ = nullptr;
    had_rounds_ = 0;
    active_ = last_weapon_ = kSecondary;
    Held none;
    int drawn = kSecondary;
    for (const std::string& name : cat.first) {
        const Kind* k = cat.named(name);
        if (!k) continue;
        // [Est] of two for the same place the first stays (Chainsaw Massacre names the chainsaw, then the pistol; in the
        // game's words it is played "with only a chainsaw"); a second pistol goes with the first.
        const Kind* there = slots_[k->slot].kind;
        if (there && !(there == k && k->cls == "weapon_pistol")) continue;
        take(k, &none);
        if (k->slot == kPrimary || k->slot == kSecondary) drawn = k->slot;  // [Bin] 0x1030624b the last weapon given
    }
    if (cat.first.empty()) {
        const Kind* p = cat.find("weapon_pistol");
        if (p) slots_[kSecondary] = fresh(p);
        if (p && cat.rich) take(p, &none);
        for (const char* more : {"weapon_first_aid_kit", "weapon_pain_pills"})
            if (const Kind* k = cat.rich ? cat.find(more) : nullptr) take(k, &none);
    }
    active_ = last_weapon_ = drawn;
}

bool Inventory::take(const Kind* k, Held* dropped) {
    *dropped = Held();
    if (!k) return false;
    Held& h = slots_[k->slot];
    if (h.kind == k && k->slot == kSecondary && k->cls == "weapon_pistol" && !h.state.dual && !down_) {
        h.state.dual = true;  // [Obs] a second pistol: two of them, twice the clip
        h.state.clip = weapon::clip_cap(h.state, k->gun);
        return true;
    }
    if (!can_take(k)) return false;
    if (h.kind == k && k->slot == kPrimary) {
        h.state.reserve = ammo_max(k->ammo);
        return true;
    }
    if (h.kind) *dropped = h;
    if (k->slot == kCarried && active_ != kCarried) last_weapon_ = active_;
    h = fresh(k);
    const Kind* in_hand = k->slot == active_ ? nullptr : slots_[active_].kind;  // (dropped: not in hand)
    if (!down_ && (k->slot == kCarried || !in_hand || k->weight > in_hand->weight)) {
        active_ = k->slot;
        if (k->slot != kCarried) last_weapon_ = k->slot;
    }
    return true;
}

bool Inventory::can_take(const Kind* k) const {
    if (!k || (down_ && (k->slot == kSecondary || k->slot == kCarried))) return false;
    const Held& h = slots_[k->slot];
    if (h.kind != k) return true;
    if (k->slot == kSecondary) return k->cls == "weapon_pistol" && !h.state.dual;
    if (k->slot != kPrimary) return false;  // already have one
    const int m = ammo_max(k->ammo);
    return m > 0 && h.state.reserve < m;
}

bool Inventory::select(int s, Held* dropped) {
    *dropped = Held();
    if (s < 0 || s >= kSlots || !slots_[s].kind) return false;
    if (s == active_ || down_) return false;
    if (active_ == kCarried && slots_[kCarried].kind) {
        *dropped = slots_[kCarried];  // [Obs] switching weapons puts the carried prop down
        slots_[kCarried] = Held();
    }
    active_ = s;
    if (s != kCarried) last_weapon_ = s;
    return true;
}

bool Inventory::loaded(int s) const {
    const Held& h = slots_[s];
    return h.kind && (!h.kind->gun_like() || h.state.clip > 0 || h.state.reserve != 0);  // (-2: never runs out)
}

int Inventory::last() const {
    int list[2], n = 0, at = 0;
    for (int s : {kPrimary, kSecondary}) {
        if (!loaded(s)) continue;
        if (s == active_) at = n;
        list[n++] = s;
    }
    return n ? list[(at + n - 1) % n] : active_;
}

bool Inventory::refill() {
    Held& p = slots_[kPrimary];
    if (!p.kind) return false;
    const int m = ammo_max(p.kind->ammo);
    if (m <= 0 || p.state.reserve >= m) return false;
    p.state.reserve = m;
    return true;
}

void Inventory::consume() {
    const bool prop = active_ == kCarried && slots_[last_weapon_].kind;
    slots_[active_] = Held();
    active_ = last_weapon_ = prop ? last_weapon_ : loaded(kPrimary) ? kPrimary : kSecondary;
}

bool Inventory::go_down(const Catalog& cat, Held* dropped) {
    *dropped = Held();
    if (down_) return false;
    down_ = true;
    bool other = active_ != kSecondary;
    Held& side = slots_[kSecondary];
    const Kind* pistol = cat.find("weapon_pistol");
    if (pistol && (!side.kind || side.kind->type != "pistol")) {
        hidden_ = side;
        side = fresh(pistol);
        other = true;
    }
    if (active_ == kCarried) {
        *dropped = slots_[kCarried];
        slots_[kCarried] = Held();
    }
    active_ = last_weapon_ = kSecondary;
    return other;
}

bool Inventory::get_up() {
    down_ = false;
    if (!hidden_.kind) return false;  // (one lent to somebody without a sidearm stays)
    slots_[kSecondary] = hidden_;
    hidden_ = Held();
    active_ = last_weapon_ = kSecondary;
    return true;
}

void Inventory::die(const Catalog& cat, std::vector<Held>* fall) {
    get_up();
    const Held& first = slots_[kPrimary];
    had_ = first.kind;
    had_rounds_ = 0;
    if (had_) {
        const int most = ammo_max(had_->ammo);
        for (int n : {first.state.clip, first.state.reserve}) had_rounds_ += n > 0 ? n : 0;
        if (had_rounds_ > most) had_rounds_ = most > 0 ? most : 0;
    }
    for (int s = 0; s < kSlots; ++s) {
        Held& h = slots_[s];
        if (s == kSecondary || !h.kind) continue;
        fall->push_back(h);
        h = Held();
    }
    Held& second = slots_[kSecondary];
    if (!second.kind || second.kind->cls == "weapon_pistol") {
        const Kind* p = cat.find("weapon_pistol");
        second = p ? fresh(p) : Held();
    }
    active_ = last_weapon_ = kSecondary;
}

Inventory::Whole Inventory::whole() const {
    Whole w;
    for (int s = 0; s < kSlots; ++s) w.slot[s] = slots_[s];
    if (hidden_.kind) w.slot[kSecondary] = hidden_;
    w.active = active_;
    w.had = had_;
    w.had_rounds = had_rounds_;
    return w;
}

void Inventory::set_whole(const Whole& w) {
    for (int s = 0; s < kSlots; ++s) slots_[s] = w.slot[s];
    hidden_ = Held();
    down_ = false;
    had_ = w.had;
    had_rounds_ = w.had_rounds;
    active_ = w.active >= 0 && w.active < kSlots && slots_[w.active].kind ? w.active : slots_[kSecondary].kind || !slots_[kPrimary].kind ? kSecondary : kPrimary;
    last_weapon_ = active_ == kCarried ? kSecondary : active_;
}

void Inventory::rescued(const Catalog& cat, bool bare) {
    const Kind* had = had_;
    const int rounds = had_rounds_;
    reset(cat);
    if (bare || !had) return;
    const char* other = had->type == "grenade_launcher" ? "weapon_pumpshotgun"
                        : had->tier != 2                ? nullptr
                        : had->type == "shotgun"        ? "weapon_pumpshotgun"
                        : had->type == "rifle" || had->type == "sniper_rifle" ? "weapon_smg" : nullptr;
    const Kind* k = other ? cat.find(other) : had;
    Held none;
    if (!k || !take(k, &none)) return;
    if (!other && slots_[kPrimary].state.reserve >= 0) slots_[kPrimary].state.reserve = rounds;
}

}  // namespace items

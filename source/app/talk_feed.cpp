// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "talk_feed.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "../game/special_class.h"

namespace demo {

using special::Class;

namespace {
float dist2(const float* a, const float* b) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}
// [Bin] the zombie class names the rules know ("SubjectIsA", "SpecialType").
const char* class_name(Class c) {
    switch (c) {
        case Class::Smoker: return "Smoker";
        case Class::Boomer: return "Boomer";
        case Class::Hunter: return "Hunter";
        case Class::Spitter: return "Spitter";
        case Class::Jockey: return "Jockey";
        case Class::Charger: return "Charger";
        case Class::Witch: return "Witch";
        case Class::Tank: return "Tank";
        default: return "Common";
    }
}
std::string num(double v, const char* fmt = "%.1f") {
    char b[32];
    snprintf(b, sizeof b, fmt, v);
    return b;
}
int class_index(Class c) { return static_cast<int>(c) < 0 || static_cast<int>(c) >= special::kClassCount ? special::kClassCount : static_cast<int>(c); }

// [Bin] the DLL's settings, by name.
constexpr float kRemarkMaxDist = 1500.f;     // rr_remarkable_maxdist; each once (rr_remarkable_world_entities_replay_limit 1)
constexpr float kWarnStill = 0.01f;          // shout_view_motion_threshold
constexpr float kWarnAim = 0.01f;            // shout_view_target_threahold
constexpr float kWarnRange = 2000.f;         // shout_max_warn_range
constexpr float kWarnAgain = 5.f;            // shout_min_special_warn_interval
constexpr float kGoingToDie = 20.f;          // shout_going_to_die_interval
constexpr float kFieldOfView = 0.766f;       // [SDK] CBasePlayer's m_flFieldOfView
// v1.0.6
constexpr float kFogStops = 0.23f;           // shout_max_fog..: "the percent of the fog end distance that stops vocalizations"
constexpr float kThreatRange = 500.f;        // shout_threat_range
constexpr double kThreatAgain = 10.0;        // shout_threat_interval
constexpr double kMakeWay = 2.0;             // shout_make_way_interval
constexpr double kStare = 1.0;               // client.dll: survivor_autolook_voc_delay
constexpr float kUseRadius = 96.f;           // player_use_radius
constexpr float kCryRange = 2048.f;          // [Bin] 0x10347764: the danger sound a special infected's voice makes
}  // namespace

std::string TalkFeed::item_name(const items::Kind* k) {
    if (!k) return "";
    static const char* const kNames[][2] = {{"first_aid_kit", "FirstAidKit"},   {"pain_pills", "PainPills"},     {"pipe_bomb", "PipeBomb"},
                                            {"vomitjar", "VomitJar"},           {"grenade_launcher", "GrenadeLauncher"}, {"hunting_rifle", "HuntingRifle"},
                                            {"cola_bottles", "ColaBottles"},    {"pistol_magnum", "Magnum"},     {"rifle_m60", "m60"}};
    std::string n = k->wire();
    if (n.compare(0, 7, "weapon_") == 0) n = n.substr(7);
    for (const auto& x : kNames)
        if (n == x[0]) return x[1];
    return n;
}

float TalkFeed::frand() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return static_cast<float>(rng_ >> 8) / 16777216.f;
}

int TalkFeed::count() const {
    const int b = f_.bots ? f_.bots->count() : 0;
    return 1 + (b > 3 ? 3 : b);
}

const player::Player* TalkFeed::body(int id) const {
    if (id == ent::kPlayerEntity) return f_.self;
    if (id <= kOther) {
        const int i = kOther - id;
        return f_.others && i < f_.others->count() && f_.others->shown(i) ? &f_.others->body(i) : nullptr;
    }
    const int i = kBot - id;
    return id <= kBot && f_.bots && i < f_.bots->count() && f_.bots->shown(i) ? &f_.bots->body(i) : nullptr;
}

const items::Inventory* TalkFeed::inventory(int id) const {
    if (!body(id)) return nullptr;
    return id == ent::kPlayerEntity ? f_.inv : id <= kOther ? &f_.others->inventory(kOther - id) : &f_.bots->inventory(kBot - id);
}

bool TalkFeed::eye(int id, float at[3], float fwd[3]) {
    if (!body(id)) return false;
    if (id == ent::kPlayerEntity) {
        memcpy(at, f_.eye, 12);
        memcpy(fwd, f_.fwd, 12);
        return true;
    }
    SurvivorBots* t = id <= kOther ? f_.others : f_.bots;
    const int i = (id <= kOther ? kOther : kBot) - id;
    t->eye(i, at);
    t->forward(i, fwd);
    return true;
}

// ---- the speakers -------------------------------------------------------------------------------

void TalkFeed::speakers(std::vector<int>* ids) {
    for (int s = 0; s < count(); ++s)
        if (body(id_of(s))) ids->push_back(id_of(s));
    for (int i = 0; f_.others && i < f_.others->count(); ++i)
        if (f_.others->shown(i)) ids->push_back(kOther - i);
}

int TalkFeed::find(const std::string& n) {
    if (n.empty()) return talker::kNobody;
    if (strcasecmp(n.c_str(), f_.self_name.c_str()) == 0) return ent::kPlayerEntity;
    for (int i = 0; f_.bots && i < f_.bots->count(); ++i)
        if (strcasecmp(n.c_str(), f_.bots->name(i)) == 0) return kBot - i;
    for (int i = 0; f_.others && i < f_.others->count(); ++i)
        if (f_.others->shown(i) && strcasecmp(n.c_str(), f_.others->name(i)) == 0) return kOther - i;
    const int e = f_.ents ? f_.ents->find(n.c_str()) : -1;
    return e >= 0 ? e : talker::kNobody;
}

std::string TalkFeed::name(int id) {
    if (id == ent::kPlayerEntity) return f_.self_name;
    if (id <= kOther) return f_.others && kOther - id < f_.others->count() ? f_.others->name(kOther - id) : "";
    if (id <= kBot) return f_.bots && kBot - id < f_.bots->count() ? f_.bots->name(kBot - id) : "";
    if (id < 0 || !f_.ents) return "";
    char b[96];
    f_.ents->targetname(id, b, sizeof b);
    return b;
}

bool TalkFeed::alive(int id) {
    if (id >= 0) return f_.ents && static_cast<uint32_t>(id) < f_.ents->count();
    const player::Player* p = body(id);
    return p && p->life != player::Life::Dead;
}

bool TalkFeed::position(int id, float out[3]) {
    if (id >= 0) {
        if (!f_.ents || static_cast<uint32_t>(id) >= f_.ents->count()) return false;
        f_.ents->position(id, out);
        return true;
    }
    const player::Player* p = body(id);
    if (p) memcpy(out, p->mv.pos, 12);
    return p != nullptr;
}

bool TalkFeed::sees(const float from[3], const float to[3]) const {
    return f_.world->clear(from, to, vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE);
}

uint32_t TalkFeed::attr(const float at[3]) const {
    const int a = f_.nav ? f_.nav->find_area(at) : -1;
    return a >= 0 ? f_.nav->spawn_attr(a) : 0u;
}

// [Bin] server.dll 0x10308ae0: in combat while infected were about within 3 s and the survivor
// fired within 6 (3 for the stricter question), or was struck within 3 (1.5).
bool TalkFeed::in_combat(const State& s, bool tight) const {
    return (now_ - s.seen < (tight ? 1.5 : 3.0) && now_ - s.shot < (tight ? 3.0 : 6.0)) || now_ - s.hit < (tight ? 1.5 : 3.0);
}

// [Bin] 0x10308c40.
float TalkFeed::since_combat(const State& s) const {
    const double a = now_ - (s.seen < s.shot ? s.seen : s.shot), b = now_ - s.hit;
    return static_cast<float>(a < b ? a : b);
}

// [Bin] CTerrorPlayer::ModifyOrAppendCriteria (0x10345000..), by its names.
void TalkFeed::facts(int id, talker::Facts* f) {
    const std::string who = name(id);
    auto put = [&](const char* k, const std::string& v) { f->push_back({k, v}); };
    auto yes = [&](const char* k, bool v) { f->push_back({k, v ? "1" : "0"}); };
    put("Who", who);
    put("name", who);
    put("map", f_.map);
    put("gamemode", f_.mode);
    put("Campaign", "l4d2_" + std::to_string(f_.map.size() > 1 ? atoi(f_.map.c_str() + 1) : 0));
    put("Chapter", std::to_string(f_.chapter + 1));
    put("campaignrandomnum", std::to_string(campaign_random_));
    const player::Player* p = body(id);
    if (!p) {
        if (id >= 0 && f_.ents) {
            char cn[64];
            f_.ents->classname(id, cn, sizeof cn);
            put("classname", cn);
        }
        return;
    }
    put("classname", "player");
    put("Team", id <= kOther ? "L4D1_Survivor" : "Survivor");
    const bool down = p->life == player::Life::Incapacitated;
    yes("Incapacitated", down);
    yes("IsIncapacitated", down);
    yes("OnThirdStrike", player::last_life(*p));
    put("IncapacitatedCount", std::to_string(p->incap_count + (down ? 1 : 0)));
    const float total = player::total_health(*p);
    put("CurrentHealth", num(p->health, "%.0f"));
    put("CurrentTemporaryHealth", num(p->temp_health, "%.0f"));
    put("health", num(down ? p->incap_health : total, "%.0f"));
    put("HealthFrac", num(total / 100.f, "%.2f"));
    put("playerhealth", num(total, "%.0f"));
    put("playerhealthfrac", num(total / 100.f, "%.2f"));
    put("MovementSpeed", num(sqrtf(p->mv.vel[0] * p->mv.vel[0] + p->mv.vel[1] * p->mv.vel[1]), "%.0f"));
    // [Ours] nobody coughs here yet or burns for long.
    yes("Coughing", false);
    yes("HangingFromLedge", p->hang.on);  // v0.65.0
    yes("OnFire", false);
    InfectedCrowd::PinInfo pin;
    const int s = slot(id);
    const bool held = s >= 0 && f_.crowd && f_.crowd->pin_of(s - 1, &pin);
    yes("PounceVictim", held && pin.pin == infected::Pin::Pounce);
    yes("HangingFromTongue", held && (pin.pin == infected::Pin::Tongue || pin.pin == infected::Pin::Choke));
    yes("BeingJockeyed", held && pin.pin == infected::Pin::Ride);
    bool healed = false;
    for (int b = 0; f_.bots && b < f_.bots->count(); ++b)
        healed = healed || (f_.bots->action(b) == net::BodyAction::HealFriend && s >= 0 && f_.bots->helping(b) == s - 1 && b != s - 1);
    yes("BeingHealed", healed);
    if (const items::Inventory* inv = inventory(id)) {
        auto has = [&](const char* cls) {
            for (int k = 0; k < items::kSlots; ++k)
                if (inv->slot(k).kind && inv->slot(k).kind->cls == cls) return true;
            return false;
        };
        yes("HasFirstAidKit", has("weapon_first_aid_kit"));
        yes("HasPainPills", has("weapon_pain_pills"));
        yes("HasGrenade", has("weapon_pipe_bomb"));
        yes("HasMolotov", has("weapon_molotov"));
        const items::Kind* k = inv->slot(inv->active()).kind;
        if (k) put("ActiveWeapon", !k->melee.empty() ? "Melee" : item_name(k));
    }
    const uint32_t here = attr(p->mv.pos);
    yes("InStartArea", (here & navm::kNavPlayerStart) != 0);
    yes("InCheckpoint", (here & navm::kNavCheckpoint) != 0);
    yes("InSafeSpot", (here & (navm::kNavPlayerStart | navm::kNavCheckpoint)) != 0);
    yes("InBattlefield", (here & navm::kNavBattlefield) != 0);
    yes("InRescueVehicle", (here & navm::kNavRescueVehicle) != 0);
    // The team: who lives, how far each is.
    std::vector<int> team;
    speakers(&team);
    int up = 0, downed = 0, dead = 0, in_safe = 0, out_safe = 0;
    float nearest = 1e6f, group = 1e5f;
    std::string closest;
    for (const int o : team) {
        const player::Player* q = body(o);
        const std::string n = name(o);
        const bool lives = q->life != player::Life::Dead;
        yes(("Is" + n + "Alive").c_str(), lives);
        const float d = sqrtf(dist2(q->mv.pos, p->mv.pos));
        put(("DistTo" + n).c_str(), num(d));
        if (o > kOther) {
            (lives ? up : dead) += 1;
            if (q->life == player::Life::Incapacitated) ++downed;
            if (lives) ((attr(q->mv.pos) & (navm::kNavPlayerStart | navm::kNavCheckpoint)) ? in_safe : out_safe) += 1;
            const float t = since_combat(st_[slot(o)]);
            if (t < group) group = t;
        }
        if (o != id && lives && d < nearest) nearest = d, closest = n;
    }
    put("NumberOfTeamAlive", std::to_string(up));
    put("NumberOfTeamIncapacitated", std::to_string(downed));
    put("NumberOfTeamDead", std::to_string(dead));
    put("NumberInSafeSpot", std::to_string(in_safe));
    put("NumberOutsideSafeSpot", std::to_string(out_safe));
    if (!closest.empty()) put("ClosestSurvivor", closest);
    put("DistToClosestSurvivor", num(nearest));
    put("TimeSinceGroupInCombat", num(group));
    if (s >= 0 && s < 5) {
        yes("InCombat", in_combat(st_[s], false));
        yes("InCombatMusic", in_combat(st_[s], true));
        put("TimeSinceCombat", num(since_combat(st_[s])));
        put("Intensity", num(f_.intensity[s], "%.2f"));
    } else {
        yes("InCombat", false);
        put("TimeSinceCombat", num(1e5));
        put("Intensity", "0.00");
    }
    bool tank = false, present[special::kClassCount + 1] = {};
    for (int i = 0; f_.crowd && i < f_.crowd->count(); ++i) {
        const infected::Agent& a = f_.crowd->agent(i);
        if (!infected::alive(&a)) continue;
        present[class_index(a.cls)] = true;
        tank = tank || a.cls == Class::Tank;
    }
    yes("TankActive", tank);
    for (const Class c : {Class::Smoker, Class::Boomer, Class::Hunter, Class::Charger, Class::Witch, Class::Tank})
        if (present[class_index(c)]) yes((std::string("ZombiePresent") + class_name(c)).c_str(), true);
}

// ---- the game's events --------------------------------------------------------------------------

void TalkFeed::start() {
    speech.clear();
    for (State& s : st_) s = State();
    now_ = 0;
    think_at_ = near_at_ = 0;
    near_said_ = false;
    spots_.clear();
    spots_read_ = false;
    cries_.clear();
    stare_ = stared_ = instr::kNull;
    stare_since_ = 0;
    look_said_ = -10;
    blocked_since_ = -1;
    blocked_ok_ = 0;
    door_at_ = -1;
    doors_at_ = 0;
    paces_.clear();
    paces_at_ = -1;
}

void TalkFeed::spot(const float at[3], const std::string& about) { spots_.push_back({-1, {at[0], at[1], at[2]}, about, false}); }

void TalkFeed::say(int id, const char* concept, const talker::Facts& extra) {
    if (id == talker::kNobody) return;
    if (f_.remote && survivor(id)) {
        if (id == ent::kPlayerEntity && on_ask) on_ask(concept, extra);
        return;
    }
    speech.say(id, concept, extra, talker::priority(concept));
}

void TalkFeed::killed(uint32_t uid, Class cls, int by) {
    // [Bin] KilledZombie: the special infected (a survivor's kill), the Witch with how she died.
    if (f_.remote || cls == Class::None || by < -1) return;
    const int id = by < 0 ? ent::kPlayerEntity : kBot - by;
    const player::Player* p = body(id);
    if (!p || !f_.crowd) return;
    talker::Facts x = {{"SubjectIsA", class_name(cls)}};
    for (int i = 0; i < f_.crowd->count(); ++i)
        if (f_.crowd->uid(i) == uid) x.push_back({"Distance", num(sqrtf(dist2(f_.crowd->agent(i).pos, p->mv.pos)))});
    say(id, "KilledZombie", x);
}

void TalkFeed::hurt(int who, Class cls) {
    const int s = who + 1;
    if (s < 0 || s > 3) return;
    st_[s].hit_by = cls;
    st_[s].hit_by_at = now_;
}

void TalkFeed::fired(int who) {
    if (who >= -1 && who < 4) st_[who + 1].shot = now_;
}

void TalkFeed::heard(const instr::Event& ev) {
    if (f_.remote && ev.name != "pills_used" && ev.name != "adrenaline_used" && ev.name != "upgrade_pack_begin") return;
    auto field = [&](const char* k) {
        const instr::Event::Field* f = ev.find(k);
        return f ? static_cast<int>(f->n) : instr::kNull;
    };
    const int user = id_of_handle(field("userid")), victim = id_of_handle(field("victim")), subject = id_of_handle(field("subject"));
    const std::string& n = ev.name;
    auto who = [&](int id) { return id == talker::kNobody ? std::string() : name(id); };
    if (n == "lunge_pounce") {
        speech.any("SurvivorWasPounced", {{"Subject", who(victim)}}, victim);
    } else if (n == "jockey_ride") {
        say(victim, "SurvivorJockeyed");
    } else if (n == "tongue_grab") {
        say(victim, "PlayerGrabbedByTongue");
    } else if (n == "choke_start") {
        say(victim, "PlayerChoke");
    } else if (n == "charger_pummel_start") {
        say(victim, "chargerpound");
    } else if (n == "heal_begin" && user != talker::kNobody) {
        if (subject == user || subject == talker::kNobody) say(user, "PlayerHealing");
        else say(user, "PlayerHealingOther", {{"Subject", who(subject)}});
    } else if (n == "heal_success" && user != talker::kNobody) {
        if (subject == user || subject == talker::kNobody) say(user, "RelaxedSigh");
        else say(subject, "HealedByFriend", {{"Subject", who(user)}});
    } else if (n == "revive_begin" && subject != talker::kNobody) {
        const player::Player* p = body(subject);
        // [Bin] 0x1031f01c: one whose next time down kills is "critical" (v0.65.0 so from a count of
        // survivor_max_incapacitated_count - 1 on; one who is down now is already counted here).
        const bool hangs = p && p->hang.on;
        const bool critical = p && p->incap_count - (hangs ? 0 : 1) >= p->tune.max_incapacitated_count - 1;
        if (hangs) say(user, critical ? "PlayerLedgeSaveCritical" : "PlayerLedgeSave", {{"Subject", who(subject)}});
        else say(user, critical ? "PlayerReviveFriendCritical" : "PlayerReviveFriend", {{"Subject", who(subject)}});
    } else if (n == "revive_success" && subject != talker::kNobody) {
        say(subject, "RevivedByFriend", {{"Subject", who(user)}, {"ReviveType", field("ledge_hang") > 0 ? "Ledge" : "Incap"}});
    } else if (n == "revive_end" && subject != talker::kNobody) {
        // v1.0.6 [Bin] 0x1031f49e: a helper who gives up on them hears of it a moment later.
        speech.after(subject, "ReviveMeInterrupted", {{"LedgeHang", field("ledge_hang") > 0 ? "1" : "0"}, {"Subject", who(user)}}, 0.2f);
    } else if (n == "defibrillator_begin") {
        say(user, "PlayerUsingDefibrillator");  // v1.0.6 [Bin] 0x103d30c0
    } else if (n == "defibrillator_used" && subject != talker::kNobody) {
        say(subject, "RevivedByDefibrillator");  // v1.0.6 [Bin] 0x1031f646, 0x1031f693
        speech.after(subject, "RevivedByDefibrillatorDelayed", {{"Subject", who(user)}}, 1.f);
    } else if (n == "player_no_longer_it") {
        say(user, "PlayerVomitExpired");  // v1.0.6 [Bin] 0x103082c7
    } else if (n == "entered_spit") {
        say(user, "GooedBySpitter");  // v1.0.6 [Bin] 0x10302117
    } else if (n == "upgrade_pack_begin") {
        say(user, "PlayerDeployingUpgradeAmmo");  // v1.0.6 [Bin] 0x103d262d
    } else if (n == "player_now_it") {
        say(user, "PlayerVomitInFace");
    } else if (n == "item_pickup" && user != talker::kNobody) {
        const instr::Event::Field* it = ev.find("kind");
        items::Kind k;
        k.cls = it ? it->s : "";
        if (!k.cls.empty()) say(user, "PlayerPickup", {{"ItemPickedUp", k.cls == "weapon_pistol" ? "SecondPistol" : item_name(&k)}});
    } else if (n == "ammo_pickup") {
        say(user, "PlayerPickup", {{"ItemPickedUp", "Ammo"}});
    } else if (n == "receive_upgrade") {
        const instr::Event::Field* u = ev.find("upgrade");
        const std::string up = u ? u->s : "";
        say(user, "PlayerPickup", {{"ItemPickedUp", !strcasecmp(up.c_str(), "LASER_SIGHT") ? "LaserSight"
                                                    : !strcasecmp(up.c_str(), "EXPLOSIVE_AMMO") ? "ExplosiveAmmo" : "IncendiaryAmmo"}});
    } else if (n == "weapon_given") {
        say(user, "PlayerGivenItem");
    } else if (n == "adrenaline_used") {
        say(user, "UseAdrenaline");
    } else if (n == "pills_used") {
        say(user, "EatPills");
    } else if (n == "witch_harasser_set") {
        speech.any("WitchStartAttack", {{"witch_aggro_on", who(user)}, {"subject", who(user)}}, user);
    } else if (n == "finale_start" || n == "gauntlet_finale_start") {
        say(ent::kPlayerEntity, "FinaleTriggered", {{"TriggeredBy", f_.self_name}});
    } else if (n == "triggered_car_alarm") {
        speech.any("PanicEvent", {{"Subject", who(user)}, {"PanicType", "CarAlarm"}}, talker::kNobody);
    } else if (n == "weapon_fire") {
        fired(field("userid") - instr::kSurvivor - 1);
    }
}

// ---- what they come up with themselves -----------------------------------------------------------

// [Bin] 0x1034a1b0: the nearest first in the map's order, within 1500 units, in the view cone and
// in sight; one that gets no answer is tried again, one that does is done with.
bool TalkFeed::remark(int id) {
    float at[3], fwd[3], to[3];
    if (!f_.ents || !f_.world || !eye(id, at, fwd)) return false;
    for (Spot& e : spots_) {
        if (e.done || (e.entity >= 0 && !f_.ents->alive(e.entity))) continue;
        if (e.entity >= 0) f_.ents->position(e.entity, to);
        else memcpy(to, e.at, sizeof to);
        const float d2 = dist2(at, to);
        if (d2 > kRemarkMaxDist * kRemarkMaxDist || d2 < 1.f) continue;
        const float d = sqrtf(d2);
        if (((to[0] - at[0]) * fwd[0] + (to[1] - at[1]) * fwd[1] + (to[2] - at[2]) * fwd[2]) / d < kFieldOfView) continue;
        if (!sees(at, to)) continue;
        if (speech.say(id, "TLK_REMARK", {{"Subject", e.about}, {"Distance", num(d)}}, 0)) {
            e.done = true;
            return true;
        }
    }
    return false;
}

// [Bin] 0x1034b4e0: one of the four every quarter second: a remark, else idle talk every 8 to 12 s.
void TalkFeed::think(int s) {
    const int id = id_of(s);
    if (s >= count() || !body(id) || !alive(id)) return;
    if (remark(id)) return;
    if (speech.speaking(id) || now_ <= st_[s].idle_ok) return;
    speech.say(id, "TLK_IDLE", {}, 0);
    st_[s].idle_ok = now_ + 8.0 + 4.0 * static_cast<double>(frand());
}

// v1.0.6 [Bin] CBaseCombatCharacter::GetFogObscuredRatio: how much of something that far off the fog hides.
float TalkFeed::in_fog(float dist) const {
    if (!f_.fog || dist <= f_.fog_start) return 0.f;
    if (dist >= f_.fog_end) return 1.f;
    const float r = (dist - f_.fog_start) / (f_.fog_end - f_.fog_start);
    return r < f_.fog_density ? r : f_.fog_density;
}

// [Bin] 0x103580b0: a look held still on a special infected is called out, "also" by one who
// sees the special another survivor has called.
bool TalkFeed::warn(int s, const float at[3], const float fwd[3]) {
    State& w = st_[s];
    const int id = id_of(s);
    int best = -1;
    float bd = kWarnRange * kWarnRange;
    for (int i = 0; i < f_.crowd->count(); ++i) {
        const infected::Agent& a = f_.crowd->agent(i);
        if (a.cls == Class::None || !infected::alive(&a)) continue;
        const float to[3] = {a.pos[0], a.pos[1], a.pos[2] + 48.f};
        const float d2 = dist2(at, to);
        if (d2 >= bd || d2 < 1.f) continue;
        if (((to[0] - at[0]) * fwd[0] + (to[1] - at[1]) * fwd[1] + (to[2] - at[2]) * fwd[2]) / sqrtf(d2) < 1.f - kWarnAim) continue;
        if (!sees(at, to)) continue;
        best = i;
        bd = d2;
    }
    if (best < 0 || in_fog(sqrtf(bd)) > kFogStops) return false;  // v1.0.6 [Bin] 0x103585dc: not through fog
    const Class c = f_.crowd->agent(best).cls;
    const int k = class_index(c);
    const uint32_t uid = f_.crowd->uid(best);
    if (w.warned[k] == uid || (w.warned[k] && now_ - w.warned_at[k] < static_cast<double>(kWarnAgain))) return false;
    bool also = false;
    for (int o = 0; o < 5; ++o) also = also || (o != s && st_[o].warned[k] == uid);
    if (!speech.say(id, also ? "PlayerAlsoWarnSpecial" : "PlayerWarnSpecial", {{"SpecialType", class_name(c)}})) return false;
    w.warned[k] = uid;
    w.warned_at[k] = now_;
    return true;
}

// Every 0.2 s, from the way each has come since.
void TalkFeed::track() {
    if (!f_.crowd || (paces_at_ >= 0 && now_ < paces_at_ + 0.2)) return;
    const float back = paces_at_ >= 0 ? 1.f / static_cast<float>(now_ - paces_at_) : 0.f;
    paces_at_ = now_;
    paces_next_.clear();
    for (int i = 0; i < f_.crowd->count(); ++i) {
        const infected::Agent& a = f_.crowd->agent(i);
        if (!infected::alive(&a)) continue;
        const uint32_t uid = f_.crowd->uid(i);
        Pace n = {uid, {a.pos[0], a.pos[1], a.pos[2]}, {0, 0, 0}};
        for (const Pace& p : paces_)
            if (p.uid == uid) {
                for (int k = 0; k < 3; ++k) n.vel[k] = (a.pos[k] - p.at[k]) * back;
                break;
            }
        paces_next_.push_back(n);
    }
    paces_.swap(paces_next_);
}

const float* TalkFeed::pace(uint32_t uid) const {
    static const float kNone[3] = {0, 0, 0};
    for (const Pace& p : paces_)
        if (p.uid == uid) return p.vel;
    return kNone;
}

// v1.0.6 [Bin] 0x103586a9, 0x103576c0: the look rests on a friend at whose back an infected comes running.
bool TalkFeed::look_out(int s, const float at[3], const float fwd[3]) {
    State& w = st_[s];
    if (now_ < w.look_out_ok) return false;
    int mate = -1;
    float bd = kWarnRange * kWarnRange;
    for (int o = 0; o < count(); ++o) {
        const player::Player* q = o == s ? nullptr : body(id_of(o));
        if (!q || q->life == player::Life::Dead) continue;
        const float to[3] = {q->mv.pos[0], q->mv.pos[1], q->mv.pos[2] + 48.f};
        const float d2 = dist2(at, to);
        if (d2 >= bd || d2 < 1.f) continue;
        if (((to[0] - at[0]) * fwd[0] + (to[1] - at[1]) * fwd[1] + (to[2] - at[2]) * fwd[2]) / sqrtf(d2) < 1.f - kWarnAim || !sees(at, to)) continue;
        mate = o;
        bd = d2;
    }
    if (mate < 0) return false;
    const player::Player* q = body(id_of(mate));
    float eye_at[3], face[3];
    if (!eye(id_of(mate), eye_at, face)) return false;
    bool behind = false;
    float near2 = kThreatRange * kThreatRange;
    for (int i = 0; i < f_.crowd->count(); ++i) {
        const infected::Agent& a = f_.crowd->agent(i);
        if (!infected::alive(&a)) continue;
        const float d[3] = {q->mv.pos[0] - a.pos[0], q->mv.pos[1] - a.pos[1], q->mv.pos[2] - a.pos[2]};
        const float* vel = pace(f_.crowd->uid(i));
        const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], v2 = vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2];
        if (d2 > near2 || d2 < 1.f || v2 <= 75.f * 75.f) continue;
        if ((vel[0] * d[0] + vel[1] * d[1] + vel[2] * d[2]) <= 0.7071f * sqrtf(v2) * sqrtf(d2)) continue;
        const float chest[3] = {a.pos[0], a.pos[1], a.pos[2] + 48.f};
        if (!sees(at, chest)) continue;
        near2 = d2;
        behind = face[0] * d[0] + face[1] * d[1] + face[2] * d[2] > 0.f;  // (they look the way it runs)
    }
    if (!behind || !speech.say(id_of(s), "PlayerLookOut", {})) return false;
    w.look_out_ok = now_ + kThreatAgain;
    return true;
}

// v1.0.6 [Bin] 0x1035876c: every 10 s an ear for the special infected: the nearest one whose voice carries this far.
void TalkFeed::listen(int s) {
    State& w = st_[s];
    if (now_ < w.ears_ok) return;
    w.ears_ok = now_ + 10.0;
    const player::Player* p = body(id_of(s));
    const Cry* best = nullptr;
    float bd = kCryRange * kCryRange;
    for (const Cry& c : cries_) {
        const float d2 = dist2(c.at, p->mv.pos);
        if (c.until <= now_ || d2 > bd) continue;
        best = &c;
        bd = d2;
    }
    if (best && best->uid != w.heard && speech.say(id_of(s), "PlayerWarnHearZombie", {{"zombieclass", class_name(best->cls)}})) w.heard = best->uid;
}

void TalkFeed::cried(uint32_t uid, Class cls, const float at[3]) {
    if (f_.remote || cls == Class::None) return;
    for (size_t i = cries_.size(); i-- > 0;)
        if (cries_[i].until <= now_ || cries_[i].uid == uid) {
            cries_[i] = cries_.back();
            cries_.pop_back();
        }
    // [Ours] as long as such a cry lasts, about.
    cries_.push_back({uid, cls, {at[0], at[1], at[2]}, now_ + 2.0});
}

// v1.0.6 [Bin] 0x10366b78: the survivor nearest to the Spitter, if there is nothing between them.
void TalkFeed::spits(const float at[3]) {
    if (f_.remote || !f_.world) return;
    int best = -1;
    float bd = 1e16f, e[3], fwd[3];
    const float from[3] = {at[0], at[1], at[2] + 48.f};
    for (int s = 0; s < count(); ++s) {
        if (!alive(id_of(s)) || !eye(id_of(s), e, fwd)) continue;
        const float d2 = dist2(e, from);
        if (d2 < bd) bd = d2, best = s;
    }
    if (best >= 0 && eye(id_of(best), e, fwd) && sees(from, e)) say(id_of(best), "WarnSpitterIncoming");
}

// v1.0.6 [Bin] 0x10312210, "vocalize smartlook": what this player's look is about. By hand the talk button, by itself
// a second's look at one thing within twice the use radius (client.dll 0x1025a66c), each thing once in a row.
void TalkFeed::look(bool by_hand) {
    if (now_ < look_said_ + 2.0 || !f_.self || f_.self->life == player::Life::Dead) return;
    look_said_ = now_;
    talker::Facts x = {{"smartlooktype", by_hand ? "manual" : "auto"}};
    const char* concept = "PlayerLook";
    if (!f_.looked_item.empty() && f_.looked_dist <= 2.f * kUseRadius) {
        x.push_back({"weaponname", f_.looked_item});
        say(ent::kPlayerEntity, "PlayerSpotWeapon", x);
        return;
    }
    const float reach = f_.fog ? kFogStops * f_.fog_end : 8192.f;
    int best = -1;
    float bd = reach * reach;
    for (int i = 0; f_.crowd && f_.world && i < f_.crowd->count(); ++i) {
        const infected::Agent& a = f_.crowd->agent(i);
        if (!infected::alive(&a)) continue;
        const float to[3] = {a.pos[0], a.pos[1], a.pos[2] + 48.f};
        const float d2 = dist2(f_.eye, to);
        if (d2 >= bd || d2 < 1.f) continue;
        if (((to[0] - f_.eye[0]) * f_.fwd[0] + (to[1] - f_.eye[1]) * f_.fwd[1] + (to[2] - f_.eye[2]) * f_.fwd[2]) / sqrtf(d2) < 0.7f) continue;
        if (!sees(f_.eye, to)) continue;
        best = i;
        bd = d2;
    }
    if (best >= 0) {
        const infected::Agent& a = f_.crowd->agent(best);
        const float* vel = pace(f_.crowd->uid(best));
        const float v2 = vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2];
        if (a.cls != Class::None) {
            x.push_back({"SpecialType", class_name(a.cls)});
            concept = "PlayerWarnSpecial";
        } else if (v2 >= 20000.f && vel[0] * f_.fwd[0] + vel[1] * f_.fwd[1] + vel[2] * f_.fwd[2] < 0.f) {
            concept = "PlayerIncoming";
        }
    }
    if (!strcmp(concept, "PlayerLook") && f_.world) {
        const float to[3] = {f_.eye[0] + f_.fwd[0] * 1024.f, f_.eye[1] + f_.fwd[1] * 1024.f, f_.eye[2] + f_.fwd[2] * 1024.f}, zero[3] = {0, 0, 0};
        coll::Trace t;
        f_.world->trace(f_.eye, to, zero, zero, vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE, &t);
        const int e = f_.ents ? f_.ents->model_entity(t.model) : -1;
        char cn[64] = "";
        if (e >= 0) f_.ents->classname(e, cn, sizeof cn);
        if (!strncasecmp(cn, "func_door", 9) || !strncasecmp(cn, "prop_door", 9)) concept = "PlayerLockTheDoor";  // (no rule answers)
        else if (t.fraction < 0.2f) concept = "PlayerLookHere";
    }
    say(ent::kPlayerEntity, concept, x);
}

void TalkFeed::looks() {
    if (f_.looked_at != stare_) {
        stare_ = f_.looked_at;
        stare_since_ = now_;
    }
    if (f_.speak) {
        look(true);
        return;
    }
    if (stare_ == instr::kNull || stare_ == stared_ || f_.looked_dist > 2.f * kUseRadius || now_ - stare_since_ <= kStare) return;
    stared_ = stare_;
    look(false);
}

// v1.0.6 [Bin] 0x10358291: a friend stands in this player's way for half a second.
void TalkFeed::blocked() {
    const player::Player* p = f_.self;
    bool in_way = false;
    if (f_.moves && p->life == player::Life::Alive && p->mv.vel[0] * p->mv.vel[0] + p->mv.vel[1] * p->mv.vel[1] + p->mv.vel[2] * p->mv.vel[2] < 900.f)
        for (int o = 1; o < count() && !in_way; ++o) {
            const player::Player* q = body(id_of(o));
            if (!q || q->life == player::Life::Dead) continue;
            const float d[3] = {q->mv.pos[0] - p->mv.pos[0], q->mv.pos[1] - p->mv.pos[1], q->mv.pos[2] - p->mv.pos[2]};
            in_way = fabsf(d[0]) < 34.f && fabsf(d[1]) < 34.f && fabsf(d[2]) < 73.f;  // their boxes touch
        }
    if (!in_way) blocked_since_ = -1;
    else if (blocked_since_ < 0) blocked_since_ = now_;
    if (blocked_since_ < 0 || now_ - blocked_since_ <= 0.5 || now_ < blocked_ok_) return;
    const char* concept = f_.back ? "PlayerBackUp" : "PlayerEmphaticGo";
    if (f_.remote) say(ent::kPlayerEntity, concept);  // (the host is asked)
    else if (!speech.say(ent::kPlayerEntity, concept, {})) return;
    blocked_ok_ = now_ + kMakeWay;
}

// v1.0.6 [Bin] 0x102566b0: in the end saferoom one of those inside calls the ones outside, or for the door to be locked;
// after 3 s, then every 5 to 8.
void TalkFeed::door_talk() {
    if (now_ < doors_at_) return;
    doors_at_ = now_ + 0.25;
    int in[5], out[5], n_in = 0, n_out = 0;
    for (int s = 0; s < count(); ++s) {
        const player::Player* p = body(id_of(s));
        if (!p || p->life == player::Life::Dead) continue;
        const uint32_t here = attr(p->mv.pos);
        if ((here & navm::kNavCheckpoint) && !(here & navm::kNavPlayerStart) && st_[s].left_checkpoint) in[n_in++] = s;
        else out[n_out++] = s;
    }
    if (n_in == 0) {
        door_at_ = -1;
        return;
    }
    if (door_at_ < 0) door_at_ = now_ + 3.0;
    if (now_ < door_at_) return;
    door_at_ = now_ + 5.0 + static_cast<double>(static_cast<int>(frand() * 4.f));
    const int s = in[static_cast<int>(frand() * static_cast<float>(n_in)) % n_in];
    if (n_out == 0) {
        say(id_of(s), "PlayerLockTheDoorCheckPoint");
        return;
    }
    int near_one = out[0];
    float bd = 1e16f;
    for (int k = 0; k < n_out; ++k) {
        const float d2 = dist2(body(id_of(out[k]))->mv.pos, body(id_of(s))->mv.pos);
        if (d2 < bd) bd = d2, near_one = out[k];
    }
    say(id_of(s), "PlayerGetInsideCheckPoint", {{"Subject", name(id_of(near_one))}, {"Distance", num(sqrtf(bd))}});
}

void TalkFeed::watch(int s) {
    State& w = st_[s];
    const int id = id_of(s);
    const player::Player* p = body(id);
    if (!p) {
        w.known = false;
        return;
    }
    const float health = player::total_health(*p);
    const float lost = p->life == w.life ? (p->life == player::Life::Incapacitated ? w.incap - p->incap_health - p->drained : w.health - health) : 0.f;
    const bool hung = w.hangs;
    const float strength = w.incap / p->tune.ledge_health, strength_now = p->incap_health / p->tune.ledge_health;
    w.hangs = p->hang.on;
    const bool known = w.known;
    const player::Life was = w.life;
    w.known = true;
    w.health = health;
    w.incap = p->incap_health;
    w.life = p->life;
    if (f_.crowd && f_.crowd->threat_near(p->mv.pos, 750.f)) w.seen = now_;
    InfectedCrowd::PinInfo pin;
    const bool held = f_.crowd && f_.crowd->pin_of(s - 1, &pin);
    if (!known) return;
    const Class by = held ? pin.cls : now_ - w.hit_by_at < 0.5 ? w.hit_by : Class::None;
    if (was != p->life) {
        talker::Facts about = {{"SubjectIsA", class_name(by)}};
        if (p->hang.on) {  // v0.65.0 [Bin] 0x10320830
            say(id, "PlayerLedgeHangStart");
            speech.any("SurvivorGrabbedLedge", {{"HangingCharacter", name(id)}}, id);
            w.help_ok = now_ + 5.0;
        } else if (p->life == player::Life::Incapacitated) {
            w.help_ok = now_ + 5.0;
            say(id, "PlayerIncapacitated");
            about.push_back({"IncapacitatedCharacter", name(id)});
            speech.any("SurvivorIncapacitated", about, id);
        } else if (p->life == player::Life::Dead) {
            speech.last_words(id, "PlayerDeath", about);
            about.push_back({"DeadCharacter", name(id)});
            speech.any("SurvivorDied", about, id);
        }
        return;
    }
    if (p->life == player::Life::Dead) return;
    const bool pounced = held && pin.pin == infected::Pin::Pounce;
    if (p->life == player::Life::Incapacitated) {
        // v0.65.0 [Bin] (0x10340150) as the strength of the hands goes; and a call for help every 5 to
        // 10 s while nobody lifts them (0x1034a417).
        if (p->hang.on && hung && strength >= 2.f / 3.f && strength_now < 2.f / 3.f) say(id, "PlayerLedgeHangMiddle");
        else if (p->hang.on && hung && strength >= 1.f / 3.f && strength_now < 1.f / 3.f) say(id, "PlayerLedgeHangEnd");
        else if (now_ >= w.help_ok && !(f_.bots && f_.bots->lifted(s - 1))) {
            w.help_ok = now_ + 5.0 + 5.0 * static_cast<double>(frand());
            say(id, "PlayerHelp");
        }
    }
    if (lost > 0.9f) {
        w.hit = now_;
        if (pounced) {
            // [Bin] 0x103064b7: under a Hunter, a pained cry and a scream by turns, 2 s apart.
            if (now_ >= w.scream_ok) {
                if (w.scream) say(id, "ScreamWhilePounced");
                else say(id, "Pain", {{"PainLevel", "Incapacitated"}, {"SubjectIsA", "Hunter"}});
                w.scream = !w.scream;
                w.scream_ok = now_ + 2.0;
            }
        } else if (p->life == player::Life::Incapacitated && by == Class::Tank) {
            say(id, "PlayerGroundPoundedByTank");
        } else if (now_ >= w.pain_ok) {
            // [Bin] 0x10306607: by the share of the health left that the blow took.
            const float share = lost / (health > 1.f ? health : 1.f);
            const char* level = p->life == player::Life::Incapacitated ? "Incapacitated" : share < 0.2f ? "Minor" : share < 0.5f ? "Major" : "Critical";
            if (speech.say(id, "Pain", {{"PainLevel", level}, {"SubjectIsA", class_name(by)}})) w.pain_ok = now_ + 1.5;
        }
    }
    if (now_ >= w.dead_ok) {
        // [Bin] CheckFriendSightings: a dead friend within 80 units, once each.
        w.dead_ok = now_ + 0.5;
        for (int o = 0; o < count(); ++o) {
            const player::Player* q = body(id_of(o));
            if (o == s || !q) continue;
            if (q->life != player::Life::Dead) {
                w.saw_dead = static_cast<uint8_t>(w.saw_dead & ~(1u << o));
                continue;
            }
            const float d2 = dist2(q->mv.pos, p->mv.pos);
            if ((w.saw_dead & (1u << o)) || d2 >= 6400.f) continue;
            if (speech.say(id, "PlayerSeeDeadPlayer", {{"DeadCharacter", name(id_of(o))}, {"Distance", num(sqrtf(d2), "%.0f")}}))
                w.saw_dead = static_cast<uint8_t>(w.saw_dead | (1u << o));
        }
    }
    if (now_ >= w.look_ok) {
        w.look_ok = now_ + 0.2;
        {   // [Bin] a view held still: a special infected in it, else what runs at a friend's back (v1.0.6).
            float at[3], fwd[3];
            if (f_.crowd && f_.world && p->life == player::Life::Alive && !held && eye(id, at, fwd)) {
                const float still = fwd[0] * w.view[0] + fwd[1] * w.view[1] + fwd[2] * w.view[2];
                memcpy(w.view, fwd, 12);
                if (still <= 1.f - kWarnStill) w.still_since = now_;
                else if (w.still_since >= 0 && now_ - w.still_since >= 0.2 && !speech.speaking(id) && !warn(s, at, fwd)) look_out(s, at, fwd);
            }
        }
        if (p->life == player::Life::Alive) listen(s);
        // v1.0.6 [Bin] 0x10358a16: the rescue waits, and this one is not down.
        if (f_.rescue_here && p->life == player::Life::Alive && now_ >= w.rescue_ok && speech.say(id, "PlayerGetToRescueVehicle", {})) w.rescue_ok = now_ + 5.0;
        // [Bin] 0x102fc5d0: out of a saferoom for the first time; "initial" in a later chapter.
        const int area = f_.nav ? f_.nav->find_area(p->mv.pos) : -1;
        if (area >= 0) {
            const bool in = (f_.nav->spawn_attr(area) & navm::kNavCheckpoint) != 0;
            if (!in && w.was_checkpoint && !w.left_checkpoint) {
                w.left_checkpoint = true;
                say(id, f_.chapter > 0 ? "SurvivorLeavingInitialCheckpoint" : "SurvivorLeavingCheckpoint");
            }
            w.was_checkpoint = in;
        }
        // [Bin] 0x103588a0: on the last life, quiet for 5 s.
        if (now_ >= w.doomed_ok && player::last_life(*p) && p->life == player::Life::Alive && now_ - w.hit > 5.0 && !in_combat(w, false) &&
            !speech.speaking(id) && speech.say(id, "PlayerGoingToDie", {}))
            w.doomed_ok = now_ + static_cast<double>(kGoingToDie);
    }
}

void TalkFeed::update(float dt, const Frame& f) {
    f_ = f;
    if (dt <= 0) return;
    now_ += static_cast<double>(dt);
    if (!spots_read_ && f_.ents) {
        spots_read_ = true;
        char b[64];
        for (uint32_t e = 0; e < f_.ents->count(); ++e)
            if (!strcasecmp(f_.ents->classname(static_cast<int>(e), b, sizeof b), "info_remarkable"))
                spots_.push_back({static_cast<int>(e), {0, 0, 0}, f_.ents->value(static_cast<int>(e), "contextsubject"), false});
    }
    if (f_.talk) track();
    if (f_.self && f_.talk) {  // v1.0.6 (a joined player's too: the host is asked)
        looks();
        blocked();
    }
    if (f_.self && f_.talk && !f_.remote) {
        door_talk();
        for (int s = 0; s < count(); ++s) watch(s);
        if (now_ >= think_at_) {
            think_at_ = now_ + 0.25;
            think(think_);
            think_ = (think_ + 1) % 4;
        }
        // [Bin] 0x10357e20: the end saferoom or the finale in sight, once a map.
        if (!near_said_ && f_.nav && f_.world && now_ >= near_at_) {
            near_at_ = now_ + 1.0;
            for (int s = 0; s < count() && !near_said_; ++s) {
                const int id = id_of(s);
                float at[3], fwd[3];
                if (!alive(id) || !eye(id, at, fwd)) continue;
                const float flow = f_.nav->flow(f_.nav->find_area(body(id)->mv.pos));
                if (flow <= navm::NavMesh::kNoFlow || st_[s].was_checkpoint) continue;
                for (uint32_t a = 0; a < f_.nav->area_count(); ++a) {
                    const uint32_t k = f_.nav->spawn_attr(static_cast<int>(a));
                    if (!(k & (navm::kNavCheckpoint | navm::kNavFinale)) || (k & navm::kNavPlayerStart)) continue;
                    const float af = f_.nav->flow(static_cast<int>(a));
                    if (af <= 1000.f || af > flow + 1000.f) continue;
                    const vnavfmt::VnavArea& v = f_.nav->area(static_cast<int>(a));
                    const float c[3] = {(v.x0 + v.x1) * 0.5f, (v.y0 + v.y1) * 0.5f, (v.z_nw + v.z_se) * 0.5f + 36.f};
                    if (!sees(at, c)) continue;
                    near_said_ = speech.say(id, (k & navm::kNavFinale) ? "PlayerNearFinale" : "PlayerNearCheckpoint", {}, 3);
                    break;
                }
            }
        }
    }
    speech.update(now_);
}

}  // namespace demo

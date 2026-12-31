// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "hint_feed.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "../game/collision.h"
#include "../game/navmesh.h"
#include "game_feed.h"
#include "infected_crowd.h"
#include "pickups.h"
#include "survivor_bots.h"

namespace demo {

namespace {
// [Bin] server.dll's visibility monitor and each class's range when it is added to it.
constexpr double kLookEvery = 0.5;
constexpr int kLookTraces = 12;
constexpr float kSeeItem = 400.f, kSeeAmmo = 360.f, kSeeDoor = 1200.f, kSeeProp = 400.f, kSeeUpgrade = 360.f, kSeeGun = 360.f,
                kSeeBody = 400.f, kSeeBoomer = 180.f;  // z_boomer_near_dist

float dist2(const float a[3], const float b[3]) {
    return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
}

const char* upgrade_class(int box) {
    return box == 1 ? "upgrade_ammo_incendiary" : box == 2 ? "upgrade_ammo_explosive" : "upgrade_laser_sight";
}

std::string short_name(const items::Kind* k) {  // "weapon_rifle" -> "rifle"
    return k->cls.rfind("weapon_", 0) == 0 ? k->cls.substr(7) : k->cls;
}
}  // namespace

void HintFeed::start(const ent::System& ents) {
    for (Was& w : was_) w = Was();
    seen_.clear();
    watch_.clear();
    doors_.clear();
    tanks_.clear();
    witches_.clear();
    pools_.clear();
    for (Blow& b : blows_) b = Blow();
    use_ = potential_ = instr::kNull;
    told_ = -2;
    was_reloading_ = was_on_gun_ = in_checkpoint_ = false;
    was_clip_ = shots_ = 0;
    char b[96];
    for (uint32_t i = 0; i < ents.count(); ++i) {
        const int e = static_cast<int>(i);
        const char* c = ents.classname(e, b, sizeof b);
        const bool checkpoint = !strcasecmp(c, "prop_door_rotating_checkpoint");
        if (checkpoint) doors_.push_back(e);
        if (checkpoint || !strcasecmp(c, "prop_door_rotating") || !strncasecmp(c, "prop_minigun", 12) ||
            !strcasecmp(c, "prop_mounted_machine_gun") ||
            (!strcasecmp(c, "info_game_event_proxy") && (atoi(ents.value(e, "spawnflags").c_str()) & 1)))
            watch_.push_back(e);
    }
    ins_.start();
    ins_.event(instr::Event("round_start"), *this);
}

// ---- what the lessons ask -----------------------------------------------------------------------

player::Player* HintFeed::body(int h) {
    const int k = h - instr::kSurvivor;
    if (k == 0) return f_.self;
    return instr::is_survivor(h) && f_.bots && k - 1 < f_.bots->count() ? &f_.bots->body(k - 1) : nullptr;
}

const items::Inventory* HintFeed::inventory(int h) {
    const int k = h - instr::kSurvivor;
    if (k == 0) return f_.inv;
    return instr::is_survivor(h) && f_.bots && k - 1 < f_.bots->count() ? &f_.bots->inventory(k - 1) : nullptr;
}

int HintFeed::agent_of(int h) {
    if (!f_.crowd || !instr::is_infected(h)) return -1;
    for (int i = 0; i < f_.crowd->count(); ++i)
        if (special_handle(f_.crowd->uid(i)) == h) return infected::alive(&f_.crowd->agent(i)) ? i : -1;
    return -1;
}

bool HintFeed::exists(int h) {
    if (h == instr::kNull) return false;
    if (instr::is_map_entity(h)) return f_.ents && static_cast<uint32_t>(h) < f_.ents->count() && f_.ents->alive(h);
    if (instr::is_survivor(h)) return body(h) != nullptr;
    if (instr::is_item(h)) {
        float p[3];
        return f_.pickups && f_.ents && f_.pickups->position(h - instr::kItem, *f_.ents, p);
    }
    if (instr::is_infected(h)) return agent_of(h) >= 0;
    if (instr::is_pool(h)) return pools_.count(static_cast<uint32_t>(h - instr::kPool)) != 0;
    return true;
}

bool HintFeed::drawn(int h) {
    if (!instr::is_map_entity(h) || !f_.ents) return true;
    char b[96];
    const char* c = f_.ents->classname(h, b, sizeof b);
    // Points have no model to hide; the lessons that use them say so (allow_nodraw_target).
    if (!strncasecmp(c, "info_", 5)) return true;
    return f_.ents->drawn(h);
}

bool HintFeed::is_player(int h) {
    if (instr::is_survivor(h)) return body(h) != nullptr;
    const int i = agent_of(h);
    return i >= 0 && f_.crowd->agent(i).cls != special::Class::None && f_.crowd->agent(i).cls != special::Class::Witch;
}

bool HintFeed::alive(int h) {
    if (const player::Player* p = body(h)) return (h != instr::kLocalPlayer || f_.walking) && p->life != player::Life::Dead;
    return exists(h);
}

float HintFeed::health(int h) {
    if (const player::Player* p = body(h)) return p->life == player::Life::Incapacitated ? p->incap_health : p->life == player::Life::Dead ? 0.f : p->health;
    const int i = agent_of(h);
    return i >= 0 ? f_.crowd->agent(i).health : 0.f;
}

int HintFeed::team(int h) {
    if (h == instr::kLocalPlayer || instr::is_survivor(h)) return 2;
    return instr::is_infected(h) ? 3 : 0;
}

void HintFeed::eye(int h, float out[3]) {
    out[0] = out[1] = out[2] = 0;
    if (h == instr::kLocalPlayer) {
        memcpy(out, f_.eye, 12);
    } else if (instr::is_survivor(h) && f_.bots) {
        f_.bots->eye(h - instr::kSurvivor - 1, out);
    } else if (const int i = agent_of(h); i >= 0) {
        memcpy(out, f_.crowd->agent(i).pos, 12);
        out[2] += 64.f;
    } else if (instr::is_item(h)) {
        if (f_.pickups && f_.ents) f_.pickups->position(h - instr::kItem, *f_.ents, out);
    } else if (instr::is_pool(h)) {
        float at[8][3];
        uint32_t ids[8];
        const int n = f_.crowd ? f_.crowd->acid_pools(at, 8, ids) : 0;
        for (int k = 0; k < n; ++k)
            if (static_cast<int>(ids[k]) == h - instr::kPool) memcpy(out, at[k], 12);
    } else if (instr::is_map_entity(h) && f_.ents) {
        f_.ents->position(h, out);
    }
}

void HintFeed::center(int h, float out[3]) {
    if (const player::Player* p = body(h)) {
        memcpy(out, p->mv.pos, 12);
        out[2] += p->life == player::Life::Alive ? 36.f : 12.f;
        return;
    }
    eye(h, out);
    if (instr::is_infected(h)) out[2] -= 28.f;
    if (instr::is_map_entity(h) && f_.ents && f_.world) {
        const int m = f_.ents->model_of(h);
        if (m >= 0) {
            float mn[3], mx[3];
            f_.world->model_bounds(static_cast<uint32_t>(m), mn, mx);
            for (int k = 0; k < 3; ++k) out[k] = (mn[k] + mx[k]) * 0.5f;
        }
    }
}

void HintFeed::forward(int h, float out[3]) {
    if (h == instr::kLocalPlayer) memcpy(out, f_.fwd, 12);
    else if (instr::is_survivor(h) && f_.bots) f_.bots->forward(h - instr::kSurvivor - 1, out);
    else out[0] = 1, out[1] = out[2] = 0;
}

std::string HintFeed::classname(int h) {
    if (h == instr::kLocalPlayer) return "player";
    if (instr::is_survivor(h)) return "class C_SurvivorBot";
    if (const int i = agent_of(h); i >= 0) {
        switch (f_.crowd->agent(i).cls) {
            case special::Class::None: return "class C_Infected";
            case special::Class::Witch: return "class C_Witch";
            default: return "player";
        }
    }
    char b[96];
    if (instr::is_map_entity(h) && f_.ents) return f_.ents->classname(h, b, sizeof b);
    if (instr::is_item(h) && f_.pickups)
        if (const items::Kind* k = f_.pickups->kind(h - instr::kItem)) return k->cls;
    return "";
}

std::string HintFeed::model(int h) {
    if (instr::is_map_entity(h) && f_.ents) return f_.ents->value(h, "model");
    if (instr::is_item(h) && f_.pickups)
        if (const items::Kind* k = f_.pickups->kind(h - instr::kItem)) return "w_models\\Weapons\\" + k->world + ".mdl";
    return "";
}

std::string HintFeed::player_name(int h) {
    if (h == instr::kLocalPlayer) return survivor_shown_name(f_.self_name);
    if (instr::is_survivor(h) && body(h)) return survivor_shown_name(f_.bots->name(h - instr::kSurvivor - 1));
    const int i = agent_of(h);
    return i >= 0 ? special::model_name(f_.crowd->agent(i).cls) : "";
}

bool HintFeed::has_weapon(int h, const std::string& cls) {
    const items::Inventory* v = inventory(h);
    for (int s = 0; v && s < items::kSlots; ++s)
        if (v->slot(s).kind && v->slot(s).kind->cls == cls) return true;
    return false;
}

std::string HintFeed::active_weapon(int h) {
    if (const items::Inventory* v = inventory(h))
        if (const items::Kind* k = v->slot(v->active()).kind) return k->cls;
    if (const int i = agent_of(h); i >= 0) {  // [Data] a special's is its claw (scripts/weapon_hunter_claw.txt)
        const special::Class c = f_.crowd->agent(i).cls;
        if (c == special::Class::Tank) return "weapon_tank_claw";
        if (c != special::Class::None && c != special::Class::Witch) return std::string("weapon_") + special::model_name(c) + "_claw";
    }
    return "";
}

int HintFeed::weapon_handle(int h) {
    const items::Inventory* v = inventory(h);
    if (!v || !v->slot(v->active()).kind) return instr::kNull;
    return instr::kWeapon + ((h - instr::kSurvivor) << 20) +
           static_cast<int>((reinterpret_cast<uintptr_t>(v->slot(v->active()).kind) >> 3) & 0xFFFFFu);
}

bool HintFeed::slot_filled(int h, int slot) {
    const items::Inventory* v = inventory(h);
    return v && slot >= 0 && slot < items::kSlots && v->slot(slot).kind;
}

float HintFeed::ammo_percent(int h, int slot) {
    const items::Inventory* v = inventory(h);
    if (!v || slot < 0 || slot >= items::kSlots || !v->slot(slot).kind) return -1.f;
    const items::Held& g = v->slot(slot);
    if (items::ammo_max(g.kind->ammo) <= 0) return 100.f;  // no limit, or nothing to run out of
    const bool in_hand = h == instr::kLocalPlayer && v->active() == slot;
    const int have = in_hand ? f_.reserve : g.state.reserve;
    return 100.f * static_cast<float>(have > 0 ? have : 0) / static_cast<float>(items::ammo_max(g.kind->ammo));
}

float HintFeed::clip_percent(int h) {
    if (h == instr::kLocalPlayer) return f_.clip_size > 0 ? 100.f * static_cast<float>(f_.clip) / static_cast<float>(f_.clip_size) : 100.f;
    return 100.f;
}

std::string HintFeed::convar(const std::string& name) { return name == "mp_gamemode" ? f_.mode : ""; }

bool HintFeed::occluded(const float from[3], const float at[3], int) {
    if (!f_.world) return false;
    // [SDK] CalculateOcclusion: from the target to the eye, the world and moving brushes only.
    return !f_.world->clear(at, from, vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE);
}

bool HintFeed::sight(const float from[3], const float to[3], int own_model) {
    if (!f_.world) return true;
    const float zero[3] = {0, 0, 0};
    coll::Trace t;
    f_.world->trace(from, to, zero, zero, vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE, &t);
    return t.fraction >= 1.f || (own_model >= 0 && t.model == own_model);
}

// ---- what happened ------------------------------------------------------------------------------

void HintFeed::infected_hurt(uint32_t uid, special::Class cls, int by, float amount, int group, bool died) {
    const int h = special_handle(uid), from = by >= -1 ? who(by) : instr::kNull;
    if (cls != special::Class::None) {
        blows_[blow_next_] = {uid, by, false, now_};
        blow_next_ = (blow_next_ + 1) % 8;
    }
    if (cls == special::Class::None || cls == special::Class::Witch) {
        instr::Event e("infected_hurt");
        e.set("attacker", from).set("entityid", h).set("hitgroup", group).set("amount", static_cast<double>(amount)).set("type", static_cast<int>(dmg::kBullet));
        fire(e);
    } else {
        instr::Event e("player_hurt");
        e.set("userid", h).set("attacker", from).set("attackerentid", from).set("type", static_cast<int>(dmg::kBullet)).set("dmg_health", static_cast<double>(amount));
        fire(e);
    }
    if (!died) return;
    instr::Event e("player_death");
    e.set("userid", cls == special::Class::None || cls == special::Class::Witch ? instr::kNull : h).set("entityid", h).set("attacker", from);
    e.set("attackerentid", from).set("victim", h);
    fire(e);
}

void HintFeed::infected_shoved(uint32_t uid, special::Class cls, int by) {
    const int h = special_handle(uid);
    if (cls != special::Class::None) {
        blows_[blow_next_] = {uid, by, true, now_};
        blow_next_ = (blow_next_ + 1) % 8;
    }
    if (cls != special::Class::None && cls != special::Class::Witch) fire(instr::Event("player_shoved").set("userid", h).set("attacker", who(by)));
    else fire(instr::Event("entity_shoved").set("entityid", h).set("attacker", who(by)));
}

int HintFeed::agent_near(const float from[3], special::Class cls, float within) {
    int best = -1;
    float bd = within * within;
    for (int i = 0; f_.crowd && i < f_.crowd->count(); ++i) {
        const infected::Agent& a = f_.crowd->agent(i);
        if (a.cls != cls || !infected::alive(&a)) continue;
        const float d = dist2(a.pos, from);
        if (d < bd) bd = d, best = i;
    }
    return best;
}

void HintFeed::survivor_hurt(int s, const float from[3], special::Class cls, int type, float amount) {
    if (s + 1 < 0 || s + 1 > 3) return;
    was_[s + 1].hurt = true;
    const int i = from ? agent_near(from, cls, 64.f) : -1;
    const int by = i >= 0 ? special_handle(f_.crowd->uid(i)) : instr::kNull;
    const player::Player* p = body(who(s));
    if (!p) return;
    instr::Event e("player_hurt_concise");
    e.set("userid", who(s)).set("attackerentid", by).set("type", type).set("dmg_health", static_cast<double>(amount));
    fire(e);
}

void HintFeed::act_changed(int s, Was& w, net::BodyAction now, int on) {
    using A = net::BodyAction;
    if (now == w.action && on == w.on) return;  // v1.0.6: it said "begins" every frame, and the helper looked for a line each time
    const int me = instr::kSurvivor + s;
    auto healing = [](A a) { return a == A::HealSelf || a == A::HealFriend; };
    if (healing(w.action) && (!healing(now) || on != w.on))
        if (!lately(healed_, w.on)) fire(instr::Event("heal_interrupted").set("userid", me).set("subject", w.on));
    if (w.action == A::Revive && (now != A::Revive || on != w.on) && !lately(revived_, w.on))
        fire(instr::Event("revive_end").set("userid", me).set("subject", w.on).set("ledge_hang", body(w.on) && body(w.on)->hang.on));
    if (on != instr::kNull) {
        if (healing(now)) fire(instr::Event("heal_begin").set("userid", me).set("subject", on));
        if (now == A::Revive) {
            const player::Player* p = body(on);
            if (p && p->life == player::Life::Dead) fire(instr::Event("defibrillator_begin").set("userid", me).set("subject", on));
            else fire(instr::Event("revive_begin").set("userid", me).set("subject", on));
        }
    }
    w.action = now;
    w.on = on;
}

void HintFeed::watch_survivor(int s) {
    if (s < 0 || s > 3) return;
    Was& w = was_[s];
    const int me = instr::kSurvivor + s;
    const player::Player* p = body(me);
    if (!p) {
        w = Was();
        return;
    }
    const bool first = !w.known;
    w.known = true;
    // Held by a special.
    InfectedCrowd::PinInfo pin;
    const bool held = f_.crowd && f_.crowd->pin_of(s - 1, &pin);
    const uint8_t kind = held ? static_cast<uint8_t>(pin.pin) : 0;
    const uint32_t by = held && pin.agent >= 0 ? f_.crowd->uid(pin.agent) : 0;
    if (kind != w.pin || by != w.pinner) {
        using P = infected::Pin;
        const P old = static_cast<P>(w.pin), now = static_cast<P>(kind);
        const int was_by = special_handle(w.pinner), is_by = special_handle(by);
        if (w.pin) {
            int rescuer = instr::kNull;
            bool shoved = false;
            for (const Blow& b : blows_)
                if (b.uid == w.pinner && now_ - b.at < 1.0 && b.by >= -1) rescuer = who(b.by), shoved = b.shove;
            const bool freed = kind == 0 && rescuer != instr::kNull && p->life != player::Life::Dead;
            auto ended = [&](const char* name) { return instr::Event(name).set("userid", freed ? rescuer : was_by).set("victim", me); };
            if (old == P::Pounce) {
                fire(ended("pounce_end"));
                if (freed) fire(ended("pounce_stopped"));
            } else if (old == P::Ride) {
                fire(instr::Event("jockey_ride_end").set("userid", was_by).set("victim", me).set("rescuer", freed ? rescuer : instr::kNull));
            } else if (old == P::Pound) {
                fire(instr::Event("charger_pummel_end").set("userid", was_by).set("victim", me).set("rescuer", freed ? rescuer : instr::kNull));
            } else if (old == P::Tongue || old == P::Choke) {
                // release_type [Data] the lessons: 2 the Smoker was shoved, 4 its tongue was shot.
                auto stopped = [&](const char* name) { return ended(name).set("smoker", was_by).set("release_type", shoved ? 2 : 4); };
                if (old == P::Choke && now != P::Choke) {
                    fire(instr::Event("choke_end").set("userid", was_by).set("victim", me));
                    if (freed) fire(stopped("choke_stopped"));
                }
                if (kind == 0) {
                    fire(instr::Event("tongue_release").set("userid", was_by).set("victim", me));
                    if (freed && old == P::Tongue) fire(stopped("tongue_pull_stopped"));
                }
            }
        }
        const char* begin = now == P::Pounce ? "lunge_pounce" : now == P::Tongue ? "tongue_grab" : now == P::Choke ? "choke_start"
                          : now == P::Ride ? "jockey_ride" : now == P::Carry ? "charger_carry_start" : now == P::Pound ? "charger_pummel_start" : nullptr;
        if (begin) fire(instr::Event(begin).set("userid", is_by).set("victim", me));
        w.pin = kind;
        w.pinner = by;
    }
    // Down, dead, back up.
    if (!first && p->life != w.life) {
        const int by_h = w.pinner ? special_handle(w.pinner) : [&] {
            int best = -1;
            float bd = 96.f * 96.f;
            for (int i = 0; f_.crowd && i < f_.crowd->count(); ++i) {
                const infected::Agent& a = f_.crowd->agent(i);
                const float d = dist2(a.pos, p->mv.pos);
                if (infected::alive(&a) && a.state == infected::State::Attack && d < bd) bd = d, best = i;
            }
            return best >= 0 ? special_handle(f_.crowd->uid(best)) : instr::kNull;
        }();
        if (p->hang.on)  // v0.65.0
            fire(instr::Event("player_ledge_grab").set("userid", me).set("causer", by_h));
        else if (p->life == player::Life::Incapacitated)
            fire(instr::Event("player_incapacitated").set("userid", me).set("attackerentid", by_h).set("type", 0));
        else if (p->life == player::Life::Dead)
            fire(instr::Event("player_death").set("userid", me).set("entityid", me).set("victim", me).set("attackerentid", by_h));
        else if (w.life == player::Life::Dead && !lately(revived_, me))
            fire(instr::Event("player_spawn").set("userid", me));
        else if (w.hangs && !lately(revived_, me))
            fire(instr::Event("player_ledge_release").set("userid", me));
    }
    w.hangs = p->hang.on;
    w.life = p->life;
    // A client's survivor is hurt on the host: whoever strikes at it here did it.
    const float total = player::total_health(*p);
    if (s == 0 && !first && !w.hurt && f_.crowd && f_.crowd->puppet() && total < w.health - 0.9f && p->life == player::Life::Alive) {
        const int i = agent_near(p->mv.pos, special::Class::None, 90.f);
        if (i >= 0) survivor_hurt(-1, f_.crowd->agent(i).pos, special::Class::None, dmg::kSlash | dmg::kClub, w.health - total);
    }
    w.hurt = false;
    w.health = total;
    // A Boomer's bile; the Spitter's acid.
    const bool biled = f_.crowd && f_.crowd->bile_left(s - 1) > 0;
    if (biled != w.biled) {
        if (biled) fire(instr::Event("player_now_it").set("userid", me).set("exploded", 0).set("infected", 1).set("by_boomer", 1));
        else fire(instr::Event("player_no_longer_it").set("userid", me));
        w.biled = biled;
    }
    const bool acid = f_.crowd && f_.crowd->in_acid(s - 1);
    if (acid && !w.acid) fire(instr::Event("entered_spit").set("userid", me));
    w.acid = acid;
    // Healing, reviving.
    if (s == 0) act_changed(s, w, f_.action, f_.action_on >= -1 ? who(f_.action_on) : instr::kNull);
    else act_changed(s, w, f_.bots->action(s - 1), f_.bots->helping(s - 1) > -2 ? who(f_.bots->helping(s - 1)) : instr::kNull);
    // What it carries.
    if (const items::Inventory* v = inventory(me)) {
        for (int k = 0; k < items::kSlots; ++k) {
            const items::Held& g = v->slot(k);
            const bool dual = k == items::kSecondary && g.kind && g.state.dual;
            if (!first && g.kind && (g.kind != w.slot[k] || (dual && !w.dual))) {
                fire(instr::Event("item_pickup").set("userid", me).set("item", short_name(g.kind)).set("kind", g.kind->wire()));
                fire(instr::Event("spawner_give_item").set("userid", me).set("item", g.kind->cls));
            }
            if (!first && k == items::kCarried && w.slot[k] && !g.kind)
                fire(instr::Event("weapon_drop").set("userid", me).set("item", short_name(w.slot[k])).set("propid", instr::kNull));
            if (k == items::kPrimary) {
                const int have = s == 0 && v->active() == k ? f_.reserve : g.state.reserve;
                if (!first && g.kind && g.kind == w.slot[k] && have > w.reserve) fire(instr::Event("ammo_pickup").set("userid", me));
                w.reserve = have;
            }
            if (k == items::kSecondary) w.dual = dual;
            w.slot[k] = g.kind;
        }
    }
}

void HintFeed::watch_infected() {
    if (!f_.crowd) return;
    for (int i = 0; i < f_.crowd->count(); ++i) {
        const infected::Agent& a = f_.crowd->agent(i);
        if (!infected::alive(&a)) continue;
        const uint32_t uid = f_.crowd->uid(i);
        const int h = special_handle(uid);
        if (a.cls == special::Class::Tank && tanks_.insert(uid).second) fire(instr::Event("tank_spawn").set("userid", h).set("tankid", h));
        if (a.cls == special::Class::Witch && a.startled && witches_.insert(uid).second)
            fire(instr::Event("witch_harasser_set").set("userid", a.victim >= -1 ? who(a.victim) : instr::kNull).set("witchid", h).set("first", 1));
    }
    float at[8][3];
    uint32_t ids[8];
    const int n = f_.crowd->acid_pools(at, 8, ids);
    std::unordered_set<uint32_t> now;
    for (int k = 0; k < n; ++k) {
        now.insert(ids[k]);
        if (pools_.insert(ids[k]).second) fire(instr::Event("spit_burst").set("subject", instr::kPool + static_cast<int>(ids[k])));
    }
    if (pools_.size() != now.size()) pools_.swap(now);
}

void HintFeed::watch_self() {
    const int me = instr::kLocalPlayer;
    if (f_.reloading && !was_reloading_) fire(instr::Event("weapon_reload").set("userid", me).set("manual", f_.clip > 0));
    was_reloading_ = f_.reloading;
    if (f_.on_gun && !was_on_gun_) fire(instr::Event("mounted_gun_start").set("userid", me));
    was_on_gun_ = f_.on_gun;
    // [Data] weapon_fire_at_40 "count: number of bullets": one for every forty.
    if (f_.clip < was_clip_ && !f_.reloading && f_.clip >= 0) {
        fire(instr::Event("weapon_fire").set("userid", me));
        if ((shots_ += was_clip_ - f_.clip) >= 40) {
            shots_ -= 40;
            fire(instr::Event("weapon_fire_at_40").set("userid", me).set("count", 40));
        }
    }
    was_clip_ = f_.clip;
    // [Data] player_entered_checkpoint, "door" the checkpoint door it came in by.
    if (f_.nav && f_.self) {
        const int area = f_.nav->find_area(f_.self->mv.pos);
        if (area >= 0) {
            const bool in = (f_.nav->spawn_attr(area) & navm::kNavCheckpoint) != 0;
            if (in && !in_checkpoint_) {
                int door = -1;
                float bd = 1e30f, p[3];
                for (int e : doors_) {
                    f_.ents->position(e, p);
                    const float d = dist2(p, f_.self->mv.pos);
                    if (d < bd) bd = d, door = e;
                }
                if (door >= 0 && now_ > 2.0)
                    fire(instr::Event("player_entered_checkpoint").set("userid", me).set("door", door).set("doorname", f_.ents->value(door, "targetname")));
            }
            in_checkpoint_ = in;
        }
    }
}

// v0.66.0 [Bin] client.dll 0x1030fcc0: whether the survivor has any use for it. Not for ammo with nothing
// to fill up, the gun they have (full), or one of a lower tier than theirs.
bool HintFeed::worth_taking(int item) const {
    if (!f_.inv || !f_.pickups) return true;
    const items::Held& gun = f_.inv->slot(items::kPrimary);
    if (f_.pickups->is_ammo(item)) return gun.kind && f_.inv->can_take(gun.kind) && gun.kind->cls != "weapon_grenade_launcher" && gun.kind->cls != "weapon_rifle_m60";
    const items::Kind* k = f_.pickups->kind(item);
    if (!k) return true;
    const items::Held& h = f_.inv->slot(k->slot);
    if (!h.kind) return true;
    if (h.kind == k) return k->slot == items::kSecondary && k->cls != "weapon_pistol" ? true : f_.inv->can_take(k);
    return k->slot != items::kPrimary || h.kind->tier <= k->tier;
}

// v0.66.0 [Bin] client.dll 0x1025a220: "use_target" goes out when what lies within reach changes, or is
// nothing any more (targetid 0, the world). "isprop": a physics prop with its spawnflag 0x8000.
void HintFeed::find_targets() {
    use_ = f_.use;
    potential_ = f_.looked_at;
    if (instr::is_item(use_) && !worth_taking(use_ - instr::kItem)) use_ = instr::kNull;
    if (use_ == told_) return;
    told_ = use_;
    const bool prop = instr::is_item(use_) && f_.pickups->carried_prop(use_ - instr::kItem);
    const std::string cls = use_ == instr::kNull ? "" : instr::is_survivor(use_) ? "C_SurvivorBot" : prop ? "C_PhysicsProp" : classname(use_);
    fire(instr::Event("use_target").set("targetid", use_ == instr::kNull ? 0 : use_).set("classname", cls).set("isprop", prop && potential_ == use_));
}

void HintFeed::look() {
    if (now_ < look_at_ || !f_.self || f_.self->life == player::Life::Dead || !f_.ents) return;
    look_at_ = now_ + kLookEvery;
    struct Cand {
        int h;
        float range;
        int model;
    };
    static std::vector<Cand> c;
    c.clear();
    const float* me = f_.self->mv.pos;
    auto add = [&](int h, float range, int model) {
        float p[3];
        if (seen_.count(h)) return;
        if (instr::is_survivor(h)) memcpy(p, body(h)->mv.pos, 12);
        else eye(h, p);
        if (dist2(p, me) <= range * range) c.push_back({h, range, model});
    };
    char b[96];
    for (int e : watch_) {
        if (seen_.count(e) || !f_.ents->alive(e)) continue;
        const char* cls = f_.ents->classname(e, b, sizeof b);
        if (!strcasecmp(cls, "info_game_event_proxy")) {
            add(e, static_cast<float>(atof(f_.ents->value(e, "range").c_str())) * 12.f, -1);  // [Bin] its range is in feet
        } else if (!strncasecmp(cls, "prop_door", 9)) {
            // [Bin] the exit door only until it has been opened.
            if (f_.ents->value(e, "targetname") == "checkpoint_exit" && f_.ents->door_angle(e) != 0) continue;
            add(e, kSeeDoor, f_.ents->model_of(e));
        } else {
            add(e, kSeeGun, f_.ents->model_of(e));
        }
    }
    const items::Inventory* v = f_.inv;
    for (int i = 0; f_.pickups && v && i < f_.pickups->count(); ++i) {
        const int h = instr::kItem + i;
        if (seen_.count(h)) continue;
        const items::Kind* k = f_.pickups->kind(i);
        const bool gun = v->slot(items::kPrimary).kind != nullptr;
        if (f_.pickups->box_type(i)) {
            if (gun) add(h, kSeeUpgrade, -1);
        } else if (f_.pickups->is_ammo(i)) {
            add(h, kSeeAmmo, -1);
        } else if (k && f_.pickups->carried_prop(i)) {
            add(h, kSeeProp, f_.ents->model_of(f_.pickups->entity(i)));
        } else if (k) {
            // [Bin] one the survivor does not have, or a second pistol.
            const items::Held& has = v->slot(k->slot);
            if (has.kind != k || (k->cls == "weapon_pistol" && !has.state.dual)) add(h, kSeeItem, -1);
        }
    }
    for (int i = 0; f_.crowd && i < f_.crowd->count(); ++i)
        if (f_.crowd->agent(i).cls == special::Class::Boomer && infected::alive(&f_.crowd->agent(i)))
            add(special_handle(f_.crowd->uid(i)), kSeeBoomer, -1);
    for (int s = 0; f_.bots && s < f_.bots->count(); ++s)
        if (f_.bots->body(s).life == player::Life::Dead) add(who(s), kSeeBody, -1);
        else seen_.erase(who(s));
    if (c.empty()) return;
    int traces = kLookTraces;
    for (size_t n = 0; n < c.size() && traces > 0; ++n, --traces) {
        const Cand& x = c[(look_next_ + n) % c.size()];
        float p[3];
        center(x.h, p);
        if (instr::is_item(x.h)) p[2] += 4.f;  // [Ours] the item, not the floor its origin is on
        if (!sight(f_.eye, p, x.model)) continue;
        seen_.insert(x.h);
        const int me_h = instr::kLocalPlayer;
        if (instr::is_map_entity(x.h)) {
            const std::string cls = f_.ents->classname(x.h, b, sizeof b);
            if (cls == "info_game_event_proxy") {
                fire(instr::Event(f_.ents->value(x.h, "event_name").c_str()).set("userid", me_h).set("subject", x.h));
            } else {
                fire(instr::Event("entity_visible").set("userid", me_h).set("subject", x.h).set("classname", cls).set("entityname", f_.ents->value(x.h, "targetname")));
            }
        } else if (instr::is_item(x.h)) {
            const int i = x.h - instr::kItem;
            const items::Kind* k = f_.pickups->kind(i);
            if (f_.pickups->box_type(i) || f_.pickups->carried_prop(i)) {
                const int e = f_.pickups->entity(i);
                const bool prop = f_.pickups->carried_prop(i);
                fire(instr::Event("entity_visible").set("userid", me_h).set("subject", x.h)
                         .set("classname", prop ? "prop_physics" : upgrade_class(f_.pickups->box_type(i)))
                         .set("entityname", e >= 0 ? f_.ents->value(e, "targetname") : std::string()));
            } else {
                fire(instr::Event("weapon_spawn_visible").set("userid", me_h).set("subject", x.h)
                         .set("weaponname", f_.pickups->is_ammo(i) ? "ammo" : k ? short_name(k) : "").set("subtype", k ? k->melee : ""));
            }
        } else if (instr::is_infected(x.h)) {
            fire(instr::Event("boomer_near").set("userid", x.h).set("victim", me_h));
        } else {
            fire(instr::Event("dead_survivor_visible").set("userid", me_h).set("subject", x.h).set("deadplayer", x.h));
        }
    }
    look_next_ += kLookTraces;
}

void HintFeed::update(float dt, const Frame& f, bool show) {
    f_ = f;
    now_ += static_cast<double>(dt);
    if (f_.ents) {
        for (const ent::GameEvent& ev : f_.ents->events()) {
            instr::Event e(ev.name.c_str());
            e.set("userid", ev.userid == 1 ? instr::kLocalPlayer : instr::kNull);
            if (ev.hint) {
                auto v = [&](const char* k) { return f_.ents->value(ev.subject, k); };
                auto n = [&](const char* k) { return atof(v(k).c_str()); };
                const bool fixed = n("hint_static") != 0;
                int r = 255, g = 255, b = 255;
                char color[32];
                sscanf(v("hint_color").c_str(), "%d %d %d", &r, &g, &b);
                snprintf(color, sizeof color, "%.3d,%.3d,%.3d", r, g, b);
                auto option = [&](const char* k, int base) { const int o = static_cast<int>(n(k)); return o > 0 ? base << (o - 1) : 0; };
                const int flags = option("hint_pulseoption", 1) | option("hint_alphaoption", 8) | option("hint_shakeoption", 64) | (fixed ? 256 : 0);
                e.set("hint_name", v("targetname")).set("hint_entindex", ev.subject);
                e.set("hint_target", ev.targetid >= 0 ? ev.targetid : !fixed && ev.userid == 1 ? instr::kLocalPlayer : instr::kWorldspawn);
                e.set("hint_timeout", n("hint_timeout")).set("hint_display_limit", n("hint_display_limit")).set("hint_instance_type", n("hint_instance_type"));
                e.set("hint_icon_onscreen", v("hint_icon_onscreen")).set("hint_icon_offscreen", v("hint_icon_offscreen"));
                e.set("hint_caption", v("hint_caption")).set("hint_color", color).set("hint_icon_offset", n("hint_icon_offset"));
                e.set("hint_range", n("hint_range")).set("hint_flags", flags).set("hint_binding", v("hint_binding"));
                e.set("hint_allow_nodraw_target", n("hint_allow_nodraw_target")).set("hint_nooffscreen", n("hint_nooffscreen"));
                e.set("hint_forcecaption", n("hint_forcecaption")).set("hint_suppress_rest", n("hint_suppress_rest"));
            } else {
                e.set("subject", ev.subject).set("targetid", ev.targetid).set("classname", ev.classname).set("entityname", ev.entityname);
                if (!ev.name.compare(0, 7, "finale_")) e.set("campaign", f_.campaign);
            }
            fire(e);
        }
        f_.ents->events().clear();
    }
    auto part = [&](const char* n) {
        if (lap) lap(n);
    };
    part("hint events");
    if (f_.walking) {
        const int n = 1 + (f_.bots ? f_.bots->count() : 0);
        for (int s = 0; s < n && s < 5; ++s) watch_survivor(s);
        watch_infected();
        watch_self();
        part("hint watch");
        find_targets();
        part("hint use");
        look();
        part("hint look");
    }
    ins_.update(dt, *this, show && f_.walking);
    part("lessons");
}

}  // namespace demo

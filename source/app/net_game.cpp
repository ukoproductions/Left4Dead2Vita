// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// [Ours] See net_game.h.
#include "net_game.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <strings.h>

#include "../game/asks.h"
#include "../game/campaign_stats.h"
#include "../game/entities.h"
#include "../game/items.h"
#include "../game/player.h"
#include "../platform/log.h"
#include "game_music.h"
#include "infected_crowd.h"
#include "physics_feed.h"
#include "pickups.h"
#include "survivor_bots.h"

namespace demo {

namespace {

// [Ours] rates: the survivors and infected 20 times a second (each snapshot replaces the last;
// a lost one is not sent again); the client's movement 30 times a second.
// v0.62.5 [SDK, from memory] 30 a second each way, as Source's cl_updaterate / cl_cmdrate
// defaults; kept on a steady beat (the next one due a fixed step after the last, not after
// the frame that sent it, which at 30-40 frames a second sent about one frame in two).
constexpr double kSnapEvery = 1.0 / 30.0;
constexpr double kCmdEvery = 1.0 / 30.0;
// The next due time on a steady beat: a step on from the last, or now if that fell behind.
double next_beat(double due, double step, double now) {
    due += step;
    return due < now - step ? now : due;
}
uint32_t stamp_ms(double now) { return static_cast<uint32_t>(static_cast<int64_t>(now * 1000.0)); }
constexpr double kStatsEvery = 2.0;
constexpr double kReadyWait = 60.0;  // [Ours] = net::kGameTimeout
// [Ours] a client's reliable queue is kept at most three quarters full by the stream of
// inputs, items and lines, so the map and the replies still find room.
constexpr size_t kInputQueueRoom = 48;
// v1.0.6 [Ours] what a map has been through is kept up to this size: hours of a map, as a rule. The survivors' things are
// looked over five times a second; ammunition that is all that changed goes out every other second.
constexpr size_t kMaxPast = 1024 * 1024, kPastGrows = 64 * 1024;
constexpr double kCarryEvery = 0.2, kRoundsEvery = 2.0;

template <class M>
bool send_host(net::Host* h, int slot, net::GameMsg t, const M& m, bool reliable) {
    uint8_t buf[net::kMaxMessage];
    net::Writer w(buf, sizeof buf);
    if (!net::write(w, m)) return false;
    return h->send_game(slot, static_cast<uint8_t>(t), buf, w.size(), reliable);
}
template <class M>
bool send_client(net::Client* c, net::GameMsg t, const M& m, bool reliable) {
    uint8_t buf[net::kMaxMessage];
    net::Writer w(buf, sizeof buf);
    if (!net::write(w, m)) return false;
    return c->send_game(static_cast<uint8_t>(t), buf, w.size(), reliable);
}
template <class M>
bool decode(const net::GameMessage& g, M* m) {
    net::Reader r(g.body.data(), g.body.size());
    return net::read(r, m);
}

void copy(char* dst, size_t n, const char* src) { snprintf(dst, n, "%s", src ? src : ""); }

int16_t clamp16(int v, int lo, int hi) { return static_cast<int16_t>(v < lo ? lo : v > hi ? hi : v); }

// A held item's kind and state onto the network, and back (a kind not in this Vita's own
// catalog comes back empty).
// v0.62.8 a weapon's name on the wire: its class, or a melee weapon's own script name ("fireaxe":
// they are all weapon_melee, so the class alone gave every one the first kind listed).
const char* wire_name(const items::Kind* k) { return k ? k->wire().c_str() : ""; }
const items::Kind* kind_of_wire(const items::Catalog* cat, const char* name) {
    if (!cat || !name || !name[0]) return nullptr;
    const items::Kind* k = cat->find(name);
    return k ? k : cat->find("weapon_melee", name);
}
void held_out(const items::Held& h, net::NetItem* o) {
    copy(o->cls, sizeof o->cls, wire_name(h.kind));
    o->clip = clamp16(h.state.clip, -1, 1000);
    o->reserve = clamp16(h.state.reserve, -2, 2000);
    if (h.state.dual) o->flags |= net::NetItem::kDual;
    if (h.state.laser) o->flags |= net::NetItem::kLaser;
    if (h.glows) o->flags |= net::NetItem::kGlows;  // v0.66.0
    if (h.spawner >= 0 && h.spawner <= 0x7FFF) o->entity = static_cast<int16_t>(h.spawner);  // v0.67.0
    o->upgrade = static_cast<uint8_t>(h.state.upgrade < 0 ? 0 : h.state.upgrade > 2 ? 2 : h.state.upgrade);
    o->upgrade_left = static_cast<uint16_t>(h.state.upgrade_left < 0 ? 0 : h.state.upgrade_left > 1000 ? 1000 : h.state.upgrade_left);
}
items::Held held_in(const net::NetItem& it, const items::Catalog* cat) {
    items::Held h;
    if (!cat || !it.cls[0]) return h;
    h.kind = kind_of_wire(cat, it.cls);
    if (!h.kind) {
        // A melee weapon's class is weapon_melee with its own name ([Data] melee scripts).
        return h;
    }
    h.state.clip = it.clip;
    h.state.reserve = it.reserve;
    h.state.dual = (it.flags & net::NetItem::kDual) != 0;
    h.state.laser = (it.flags & net::NetItem::kLaser) != 0;
    h.glows = (it.flags & net::NetItem::kGlows) != 0;
    h.spawner = it.entity;  // v0.67.0
    h.state.upgrade = it.upgrade;
    h.state.upgrade_left = it.upgrade_left;
    return h;
}
void vec_clamp(const float in[3], float out[3], float most) {
    for (int k = 0; k < 3; ++k) out[k] = fmaxf(-most, fminf(most, in[k]));
}

// v1.0.6 all that a survivor has, onto the network and back.
static_assert(net::kNetSlots == items::kSlots, "the inventory's slots");
void carry_out(const char* who, const items::Inventory& inv, net::CarryMsg* m) {
    const items::Inventory::Whole w = inv.whole();
    copy(m->who, sizeof m->who, who);
    m->active = static_cast<uint8_t>(w.active);
    for (int s = 0; s < items::kSlots; ++s) {
        if (!w.slot[s].kind) continue;
        net::NetItem& it = m->item[m->count++];
        it.index = static_cast<uint16_t>(s);
        held_out(w.slot[s], &it);
    }
    if (!w.had) return;
    net::NetItem& it = m->item[m->count++];
    it.index = net::kNetSlots;
    copy(it.cls, sizeof it.cls, wire_name(w.had));
    it.reserve = clamp16(w.had_rounds, -2, 2000);
}
items::Inventory::Whole carry_in(const net::CarryMsg& m, const items::Catalog* cat) {
    items::Inventory::Whole w;
    w.active = m.active;
    for (int k = 0; k < m.count; ++k) {
        const items::Held h = held_in(m.item[k], cat);
        if (!h.kind) continue;  // not in this Vita's own lists
        if (m.item[k].index == net::kNetSlots) {
            w.had = h.kind;
            w.had_rounds = h.state.reserve;
        } else if (h.kind->slot == m.item[k].index) {
            w.slot[m.item[k].index] = h;
        }
    }
    return w;
}

}  // namespace

void NetGame::begin_host(net::Host* h, const Hooks& hooks, const int character_of_slot[net::kMaxPlayers]) {
    end();
    role_ = Role::Host;
    host_ = h;
    hooks_ = hooks;
    for (int s = 0; s < net::kMaxPlayers; ++s) {
        slot_char_[s] = character_of_slot[s];
        seat_[s] = s > 0 && slot_char_[s] >= 0 && h->connected(s) ? Seat::In : Seat::None;  // v1.0.6
    }
    LOGI("net game: hosting");
}

void NetGame::begin_client(net::Client* c, const Hooks& hooks) {
    end();
    role_ = Role::Client;
    client_ = c;
    hooks_ = hooks;
    LOGI("net game: joined");
}

void NetGame::end() {
    if (role_ != Role::Off) LOGI("net game: over");
    if (w_.crowd) {
        w_.crowd->net_damage = nullptr;
        w_.crowd->on_bleed = nullptr;
        w_.crowd->net_shove = nullptr;
    }
    role_ = Role::Off;
    host_ = nullptr;
    client_ = nullptr;
    map_.clear();
    sent_uids_.clear();
    sent_spits_.clear();
    sent_pools_.clear();
    sent_rocks_.clear();
    for (auto& p : pending_) p.clear();
    for (int s = 0; s < net::kMaxPlayers; ++s) {  // v1.0.6
        seat_[s] = Seat::None;
        caught_[s] = owes_[s] = due_[s] = false;
        past_at_[s] = 0;
    }
    std::vector<uint8_t>().swap(past_);
    past_lost_ = late_ = came_late_ = false;
    for (Told& t : told_) t = Told();
    for (bool& r : ready_) r = false;
    for (bool& v : vote_) v = false;
    for (int k = 0; k < 4; ++k) shots_[k] = seen_shots_[k] = 0;
    skip_ = false;
    hits_.count = 0;
    shoves_.clear();
    use_ = item_ = -1;
    loaded_ = false;
    self_held_ = false;
    forget_holds();  // v1.0.7
    host_clock_.reset();  // v0.62.5
    for (auto& c : slot_clock_) c.reset();
}

bool NetGame::chapter_stats(const char* character, int32_t out[net::kNetChapterStats]) const {
    for (const net::NetStatRow& r : chapter_)
        if (r.character[0] && strcmp(r.character, character) == 0) {
            memcpy(out, r.chapter, sizeof r.chapter);
            return true;
        }
    return false;
}

void NetGame::host_map(const char* map, bool next_chapter, bool brought, uint32_t seed, double now) {
    if (role_ != Role::Host) return;
    map_ = map;
    sent_uids_.clear();
    sent_spits_.clear();
    sent_pools_.clear();
    sent_rocks_.clear();
    for (auto& p : pending_) p.clear();
    for (bool& v : vote_) v = false;
    skip_ = false;
    if (w_.ents) w_.ents->recorded().clear();
    if (w_.pickups) w_.pickups->recorded().clear();
    if (w_.bots) w_.bots->clear_net();  // v0.62.5 the last map's places
    past_.clear();  // v1.0.6
    past_lost_ = false;
    ++round_;
    seed_ = seed;
    brought_ = brought;
    for (Told& t : told_) t = Told();
    wait_until_ = now + kReadyWait;
    net::MapMsg m;
    copy(m.map, sizeof m.map, map);
    m.next_chapter = next_chapter;
    m.seed = seed;
    m.round = round_;
    m.brought = brought;
    m.infected = pz_places();
    for (int s = 1; s < net::kMaxPlayers; ++s) {
        ready_[s] = caught_[s] = false;
        if (seat_[s] == Seat::None || !host_->connected(s)) continue;
        // v1.0.6 who came in while the last map was on begins this one with everybody else. The things it has are known to
        // the host alone: its Vita did not play that map to its end, or not from its start.
        if (seat_[s] == Seat::In && next_chapter) owes_[s] = false;
        due_[s] = owes_[s];
        seat_[s] = Seat::In;
        send_host(host_, s, net::GameMsg::Map, m, true);
        host_->flush(s, now);
    }
    LOGI("net game: map %s sent (%s, round %u)", map, next_chapter ? "next chapter" : "new game", static_cast<unsigned>(round_));
}

// ---- v1.0.6 somebody comes in, somebody leaves ----

bool NetGame::in(int slot) const { return seat_[slot] == Seat::In && host_->connected(slot); }

uint32_t NetGame::map_ms() const { return static_cast<uint32_t>(static_cast<double>(w_.ents ? w_.ents->now() : 0.f) * 1000.0); }

void NetGame::join(int slot, int character, bool open) {
    if (role_ != Role::Host || slot <= 0 || slot >= net::kMaxPlayers || character < 0 || character > 3) return;
    if (seat_[slot] != Seat::None) gone(slot);  // somebody else had this place a moment ago
    slot_char_[slot] = character;
    owes_[slot] = true;
    if (!open || past_lost_ || map_.empty()) {
        seat_[slot] = Seat::Later;
        LOGI("net game: slot %d waits for the next map%s", slot, past_lost_ ? " (this one's past is too long)" : "");
        return;
    }
    seat_[slot] = Seat::Loading;
    net::MapMsg m;
    copy(m.map, sizeof m.map, map_.c_str());
    m.seed = seed_;
    m.round = round_;
    m.late = true;
    m.brought = brought_;
    m.infected = pz_places();
    send_host(host_, slot, net::GameMsg::Map, m, true);
    LOGI("net game: slot %d comes in, %.0f s after the start of %s", slot, map_ms() / 1000.0, map_.c_str());
}

void NetGame::gone(int slot) {
    const int b = seat_[slot] == Seat::In ? bot_of_slot(slot) : -1;
    LOGI("net game: slot %d is gone%s%s", slot, b >= 0 ? ", a bot plays " : "", b >= 0 ? w_.bots->name(b) : "");
    seat_[slot] = Seat::None;
    slot_char_[slot] = -1;
    ready_[slot] = caught_[slot] = owes_[slot] = due_[slot] = vote_[slot] = false;
    pending_[slot].clear();
    slot_clock_[slot].reset();
    if (b < 0) return;
    w_.bots->changes_hands(b);
    if (hooks_.left) hooks_.left(b);
}

// It is as far as everybody else: from now on it is told what they are told.
void NetGame::take_seat(int slot) {
    seat_[slot] = Seat::In;
    ready_[slot] = true;
    caught_[slot] = false;
    slot_clock_[slot].reset();
    sent_uids_.clear();  // it knows none of the infected yet, nor what they have thrown
    sent_spits_.clear();
    sent_pools_.clear();
    sent_rocks_.clear();
    const int b = bot_of_slot(slot);
    if (b >= 0) w_.bots->changes_hands(b);
    LOGI("net game: slot %d is in the game as %s", slot, b >= 0 ? w_.bots->name(b) : "nobody");
    if (hooks_.seated) hooks_.seated(slot);
    if (w_.physics && w_.physics->props.on()) {  // v1.1.0 what lies elsewhere by now
        std::vector<net::PropsMsg> all;
        w_.physics->tell(&all, nullptr, map_ms(), true);
        for (const net::PropsMsg& m : all) queue_all(net::GameMsg::Props, m, slot);
    }
}

void NetGame::remember(net::GameMsg what, const uint8_t* body, size_t size) {
    if (past_lost_) return;
    const size_t need = past_.size() + net::kPastHead + size;
    if (need > kMaxPast) {
        LOGI("net game: this map has been through too much: who comes in now waits for the next one");
        past_lost_ = true;
        std::vector<uint8_t>().swap(past_);
        for (int s = 1; s < net::kMaxPlayers; ++s)
            if (seat_[s] == Seat::Loading || seat_[s] == Seat::Asked || seat_[s] == Seat::Past) seat_[s] = Seat::Later;
        return;
    }
    if (need > past_.capacity()) past_.reserve(need + kPastGrows);
    uint8_t head[net::kPastHead];
    net::Writer w(head, sizeof head);
    w.u32(map_ms());
    w.u8(static_cast<uint8_t>(what));
    w.u16(static_cast<uint16_t>(size));
    past_.insert(past_.end(), head, head + sizeof head);
    past_.insert(past_.end(), body, body + size);
}

// What it has not heard of yet. `last`: how that ends (More: just that; the others are said even when there is nothing).
void NetGame::send_past(int slot, net::PastStep last) {
    if (last == net::PastStep::More && past_at_[slot] >= past_.size()) return;
    net::PastMsg m;
    auto put = [&](net::PastStep step, uint32_t until) {
        m.step = step;
        m.now = until;
        queue_all(net::GameMsg::Past, m, slot);
        m.size = 0;
    };
    net::PastEntry e;
    while (net::past_next(past_.data(), past_.size(), &past_at_[slot], &e)) {
        if (net::past_add(&m, e)) continue;
        put(net::PastStep::More, e.ms);
        if (net::past_add(&m, e)) continue;
        Queued q;  // too long to be in one with anything else: by itself, now that it is time for it
        q.type = static_cast<uint8_t>(e.what);
        q.body.assign(e.body, e.body + e.size);
        pending_[slot].push_back(q);
    }
    put(last, map_ms());
}

// Whether it is to be told. What changed besides ammunition is, at once.
bool NetGame::changed(int character, const net::CarryMsg& m) {
    Told& t = told_[character];
    bool things = !t.any || t.m.count != m.count || t.m.active != m.active, rounds = false;
    for (int k = 0; k < m.count && !things; ++k) {
        const net::NetItem &a = t.m.item[k], &b = m.item[k];
        things = a.index != b.index || strcmp(a.cls, b.cls) != 0 || a.flags != b.flags || a.upgrade != b.upgrade || a.entity != b.entity;
        rounds |= a.clip != b.clip || a.reserve != b.reserve || a.upgrade_left != b.upgrade_left;
    }
    if (!things && (!rounds || now_ - t.at < kRoundsEvery)) return false;
    t.m = m;
    t.any = true;
    t.at = now_;
    return true;
}

// The host: what each survivor has, to everybody but who plays them. `only`: all of it, to that slot; its own comes first.
void NetGame::host_carry(int only) {
    if (!w_.bots || !w_.self_inv) return;
    auto tell = [&](const char* who, const items::Inventory& inv, bool own) {
        const int c = character_index(who);
        if (c < 0) return;
        net::CarryMsg m;
        carry_out(who, inv, &m);
        if (only) {
            if (own == (slot_char_[only] == c)) queue_all(net::GameMsg::Carry, m, only);
            return;
        }
        if (!changed(c, m)) return;
        for (int s = 1; s < net::kMaxPlayers; ++s)
            if (in(s) && slot_char_[s] != c) queue_all(net::GameMsg::Carry, m, s);
    };
    for (int own = only ? 1 : 0; own >= 0; --own) {
        if (w_.self_name[0]) tell(w_.self_name, *w_.self_inv, own != 0);
        for (int i = 0; i < w_.bots->count(); ++i) tell(w_.bots->name(i), w_.bots->inventory(i), own != 0);
    }
}

void NetGame::client_carry() {
    if (!w_.self_inv || !w_.self_name[0] || now_ < carry_at_) return;
    carry_at_ = now_ + kCarryEvery;
    const int c = character_index(w_.self_name);
    net::CarryMsg m;
    carry_out(w_.self_name, *w_.self_inv, &m);
    if (c >= 0 && changed(c, m)) send_client(client_, net::GameMsg::Carry, m, true);
}

void NetGame::client_ready(const char* map) {
    if (role_ != Role::Client) return;
    loaded_ = true;
    map_ = map;
    net::ReadyMsg r;
    copy(r.map, sizeof r.map, map);
    r.round = round_;
    send_client(client_, net::GameMsg::Ready, r, true);
    LOGI("net game: %s loaded, ready", map);
}

bool NetGame::waiting(double now) const {
    // v0.62.2 a client also waits for the host's first snapshot after loading: until then the
    // host is still loading or waiting for the others, and the client's clock ran ahead.
    if (role_ == Role::Client) return !loaded_ || !synced_;
    if (role_ != Role::Host || now >= wait_until_) return false;
    for (int s = 1; s < net::kMaxPlayers; ++s)
        if (in(s) && !ready_[s]) return true;  // v1.0.6 not for those who come in later
    return false;
}

void NetGame::client_use(int entity) {
    if (role_ == Role::Client && entity >= 0) use_ = entity;
}
void NetGame::client_item(net::ItemUse item) {
    if (role_ == Role::Client) item_ = static_cast<int>(item);
}

const items::Kind* NetGame::weapon_kind(const char* cls) const {
    return kind_of_wire(w_.catalog, cls);
}

int NetGame::bot_of_slot(int slot) const {
    if (!w_.bots || !w_.who) return -1;
    if (slot > 0 && slot < net::kMaxPlayers && pz_slot_[slot]) return -1;  // v1.1.0
    const int c = character_of(slot);
    if (c < 0 || c > 3) return -1;
    for (int i = 0; i < w_.bots->count(); ++i)
        if (strcasecmp(w_.bots->name(i), w_.who[c]) == 0) return i;
    return -1;
}

void NetGame::update(double now, float dt) {
    (void)dt;  // the clocks time their own frames (net/interp.h)
    now_ = now;
    if (role_ == Role::Host) {
        for (int s = 1; s < net::kMaxPlayers; ++s)  // v1.0.6
            if (seat_[s] != Seat::None && !host_->connected(s)) gone(s);
        // The bots the clients play follow them; the rest think for themselves.
        if (w_.bots)
            for (int i = 0; i < w_.bots->count(); ++i) w_.bots->set_control(i, SurvivorBots::Control::Brain);
        for (int s = 1; s < net::kMaxPlayers; ++s) {
            const int b = in(s) ? bot_of_slot(s) : -1;
            if (b < 0) continue;
            w_.bots->set_control(b, SurvivorBots::Control::Remote);
            if (w_.bots->body(b).life != player::Life::Dead) may_fall_[s] = items::kSlots - 1;  // v1.0.6
        }
        host_receive(now);
        // v0.62.5 each player's survivor shown where that player had it a moment ago, between
        // two of its commands (net/interp.h), on that player's clock.
        for (int s = 1; s < net::kMaxPlayers; ++s) {
            const int b = in(s) ? bot_of_slot(s) : -1;
            if (b >= 0 && slot_clock_[s].ready()) w_.bots->set_net_time(b, slot_clock_[s].advance(now));
        }
        host_send(now);
        host_drain();
        log_traffic(now);
        for (int s = 1; s < net::kMaxPlayers; ++s)
            if (host_->connected(s)) host_->flush(s, now);
    } else if (role_ == Role::Client) {
        if (client_->state() != net::Client::State::Connected) {
            // v1.0.0 [Data] the link was lost, or the host left.
            const bool lost = client_->disconnect_reason() == net::DisconnectReason::TimedOut;
            if (hooks_.ended) hooks_.ended(lost ? "#L4D360UI_MsgBx_DisconnectedFromServer" : "#L4D360UI_MsgBx_DisconnectedFromSession");
            end();
            return;
        }
        if (w_.bots)
            for (int i = 0; i < w_.bots->count(); ++i) w_.bots->set_control(i, SurvivorBots::Control::Puppet);
        if (w_.crowd && !w_.crowd->net_damage) {
            // This Vita's hits and shoves on the infected go to the host.
            w_.crowd->net_damage = [this](uint32_t uid, float amount, bool headshot, const float from[3], int group, uint8_t round, const blow::Blow* blow) {
                if (role_ != Role::Client) return;
                if (hits_.count == net::kNetMaxHits) {
                    send_client(client_, net::GameMsg::Hits, hits_, true);
                    hits_.count = 0;
                }
                net::HitMsg& h = hits_.h[hits_.count++];
                h.uid = uid;
                h.amount = fminf(amount, net::kMaxDamage);
                h.headshot = headshot;
                h.round = round;
                h.group = static_cast<uint8_t>(group < 0 ? 0 : group > 15 ? 15 : group);
                for (int k = 0; k < 3; ++k) h.from[k] = fmaxf(-net::kMaxCoord, fminf(net::kMaxCoord, from[k]));
                h.blow = blow ? *blow : blow::Blow();  // v1.1.0
                bool on_map = h.blow.hitbox <= blow::kMaxHitbox;
                for (float c : h.blow.at) on_map = on_map && fabsf(c) <= net::kMaxCoord;
                if (!on_map) h.blow = blow::Blow();
            };
            w_.crowd->net_shove = [this](const float eye[3], const float fwd[3]) {
                if (role_ != Role::Client || shoves_.size() >= 4) return;
                net::ShoveMsg m;
                memcpy(m.eye, eye, sizeof m.eye);
                const float l = sqrtf(fwd[0] * fwd[0] + fwd[1] * fwd[1] + fwd[2] * fwd[2]);
                if (!(l > 0.5f)) return;
                for (int k = 0; k < 3; ++k) m.fwd[k] = fwd[k] / l;
                shoves_.push_back(m);
            };
        }
        client_receive(now);
        if (role_ != Role::Client) return;
        // v0.62.5 the host's survivors and infected shown as the host had them a moment ago.
        if (host_clock_.ready()) {
            const double show = host_clock_.advance(now);
            if (w_.bots)
                for (int i = 0; i < w_.bots->count(); ++i) w_.bots->set_net_time(i, show);
            if (w_.crowd) w_.crowd->set_puppet_time(show);
            if (loaded_ && synced_) {  // v1.0.7
                show_holds(show);
                show_self(show);
            }
        }
        log_traffic(now);
        if (now >= cmd_at_) {
            cmd_at_ = next_beat(cmd_at_, kCmdEvery, now);
            client_send();
        }
        client_->flush(now);
    }
}

// ---- the host ---------------------------------------------------------------------------

void NetGame::host_receive(double now) {
    (void)now;
    net::GameMessage g;
    while (host_->poll_game(&g)) {
        ++got_[g.type & 63];
        const int s = g.slot;
        if (s <= 0 || s >= net::kMaxPlayers || seat_[s] == Seat::None) continue;
        // v0.67.0 what a client sent before it had this map is about the last one. Its movement above all: the host put
        // its survivor where it had stood there, and the client then went to that place, outside the new map.
        if (!ready_[s] && static_cast<net::GameMsg>(g.type) != net::GameMsg::Ready) continue;
        const int b = bot_of_slot(s);
        switch (static_cast<net::GameMsg>(g.type)) {
            case net::GameMsg::Ready: {
                net::ReadyMsg m;
                if (!decode(g, &m)) break;
                // A ready for an earlier map (one sent before this map's) does not count. v1.0.6 Nor for this one's last
                // round. Who came in late has first to go through what it has been through.
                if (strcasecmp(m.map, map_.c_str()) == 0 && m.round == round_) {
                    if (seat_[s] == Seat::Past) caught_[s] = m.caught_up;
                    if (seat_[s] == Seat::Loading) {
                        seat_[s] = Seat::Asked;
                        LOGI("net game: slot %d has %s loaded, and is to go through %u bytes of its past", s, m.map, static_cast<unsigned>(past_.size()));
                    }
                    if (seat_[s] != Seat::In) break;
                    ready_[s] = true;
                    sent_uids_.clear();  // v1.0.6 nor what the infected look like: it passes over all that comes while it loads
                    sent_spits_.clear();  // v0.66.2 it knows of none yet
                    sent_pools_.clear();
                    sent_rocks_.clear();
                    LOGI("net game: slot %d has %s loaded", s, m.map);
                }
                break;
            }
            case net::GameMsg::Cmd: {
                net::CmdMsg m;
                if (!decode(g, &m)) break;
                if (pz_slot_[s]) {  // v1.1.0 it is an infected's
                    const double t = slot_clock_[s].unwrap(m.time_ms);
                    slot_clock_[s].sample(t, now);
                    if (hooks_.pz_moves) hooks_.pz_moves(s, m, t);
                    break;
                }
                if (b < 0) break;
                SurvivorBots::NetState n;
                n.t = slot_clock_[s].unwrap(m.time_ms);  // v0.62.5 on the client's clock
                slot_clock_[s].sample(n.t, now);
                memcpy(n.pos, m.pos, sizeof n.pos);
                memcpy(n.vel, m.vel, sizeof n.vel);
                n.yaw = m.yaw;
                n.pitch = m.pitch;
                n.ducked = m.ducked;
                n.on_ground = m.on_ground;
                n.weapon = weapon_kind(m.weapon);
                n.action = m.action;
                n.laser = m.laser;
                n.upgrade = m.upgrade;
                w_.bots->set_net_state(b, n);
                {  // v0.62.0 its gunfire, heard here
                    float at[3] = {m.pos[0], m.pos[1], m.pos[2] + 56.f};
                    hear_shots(w_.bots->name(b), m.shots, at, n.weapon);
                    const int ci = character_index(w_.bots->name(b));
                    if (ci >= 0) shots_[ci] = m.shots;  // passed on to the others as theirs
                }
                break;
            }
            case net::GameMsg::Hits: {
                net::HitsMsg m;
                if (!decode(g, &m) || !w_.crowd || b < 0) break;
                const player::Player& bp = w_.bots->body(b);
                if (bp.life != player::Life::Alive) break;
                // v0.62.0 the kills and hits are that survivor's (its bot's tally, as a bot's own).
                const int was = w_.crowd->attacker();
                w_.crowd->set_attacker(b);
                for (int k = 0; k < m.count; ++k) {
                    if (m.h[k].round & InfectedCrowd::kBurst) {  // v1.1.0 no farther than a gun reaches
                        const float d[3] = {m.h[k].from[0] - bp.mv.pos[0], m.h[k].from[1] - bp.mv.pos[1], m.h[k].from[2] - bp.mv.pos[2]};
                        if (hooks_.round_burst && d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= 8300.f * 8300.f)
                            hooks_.round_burst(m.h[k].from, fminf(m.h[k].amount, 1000.f), m.h[k].group == 1, m.h[k].uid, b);
                        continue;
                    }
                    w_.crowd->set_round(m.h[k].round);
                    if (m.h[k].blow.kind != blow::Kind::None) w_.crowd->set_blow(&m.h[k].blow);  // v1.1.0
                    w_.crowd->damage_uid(m.h[k].uid, m.h[k].amount, m.h[k].headshot, m.h[k].from, m.h[k].group);
                    w_.crowd->set_blow(nullptr);
                }
                w_.crowd->set_round(0);
                w_.crowd->set_attacker(was);
                break;
            }
            case net::GameMsg::Shove: {
                net::ShoveMsg m;
                if (!decode(g, &m) || !w_.crowd || b < 0) break;
                // [Ours] from the survivor's own eye as the host has it (the client's is only
                // trusted for the direction).
                const player::Player& bp = w_.bots->body(b);
                if (bp.life != player::Life::Alive) break;
                float eye[3];
                w_.bots->eye(b, eye);
                // [Bin] z_gun_range 70 (the shove's reach), cone cos(30 degrees): as the player's.
                w_.crowd->set_attacker(b);
                w_.crowd->shove(eye, m.fwd, 70.f, 0.866f);
                w_.crowd->set_attacker(-2);
                break;
            }
            case net::GameMsg::Use: {
                net::UseMsg m;
                if (!decode(g, &m) || !w_.ents || b < 0) break;
                if (m.entity >= w_.ents->entity_count()) break;
                const player::Player& bp = w_.bots->body(b);
                if (bp.life != player::Life::Alive) break;
                float e[3];
                w_.ents->position(m.entity, e);
                // [Ours] within reach of the survivor (the player's use range 96, and the
                // largest door's half width): a client cannot press what it isn't at.
                const float dx = e[0] - bp.mv.pos[0], dy = e[1] - bp.mv.pos[1], dz = e[2] - bp.mv.pos[2];
                if (dx * dx + dy * dy + dz * dz > 256.f * 256.f) break;
                if (w_.ents->use_entity(m.entity, bp.mv.pos, ent::mate_entity(b))) LOGI("net game: slot %d uses entity %d", s, m.entity);
                break;
            }
            case net::GameMsg::Item: {
                net::ItemMsg m;
                if (!decode(g, &m) || b < 0) break;
                if (hooks_.item_used) hooks_.item_used(w_.bots->body(b), w_.bots->name(b), m.item);
                break;
            }
            case net::GameMsg::ItemReq: {
                net::ItemReqMsg m;
                if (!decode(g, &m) || b < 0 || !w_.pickups || !w_.ents) break;
                const player::Player& bp = w_.bots->body(b);
                net::NetItem& it = m.item;
                // v1.0.6 what the dead had falls beside them (items::Inventory::die), once each; they do nothing else.
                if (bp.life == player::Life::Dead && (it.op != net::ItemOp::Throw || (it.flags & net::NetItem::kLive) || --may_fall_[s] < 0)) break;
                const char* who = w_.bots->name(b);
                // [Ours] near the survivor as the host has it: what it takes, drops or throws
                // is within 256 units of it.
                auto near = [&](const float p[3]) {
                    const float dx = p[0] - bp.mv.pos[0], dy = p[1] - bp.mv.pos[1], dz = p[2] - bp.mv.pos[2];
                    return dx * dx + dy * dy + dz * dz <= 256.f * 256.f;
                };
                const render::TexFilter tf = render::TexFilter::Bilinear;
                switch (it.op) {
                    case net::ItemOp::Take: {
                        float at[3];
                        if (!w_.pickups->position(it.index, *w_.ents, at) || !near(at)) break;
                        items::Held got;
                        bool ammo = false;
                        int box = 0;
                        // v0.62.8 a request that names the item's own gun wants ammo for it.
                        const items::Held has = held_in(it, w_.catalog);
                        const items::Kind* ik = w_.pickups->kind(it.index);
                        const bool same = has.kind && has.kind == ik && ik->slot == items::kPrimary;
                        if (!w_.pickups->take_for(it.index, has, same, *w_.ents, w_.data_dir, tf, &got, &ammo, &box, b + 1)) break;
                        net::TakeOkMsg ok;
                        ok.item.op = net::ItemOp::Take;
                        ok.item.index = it.index;
                        held_out(got, &ok.item);
                        if (ammo) ok.item.flags |= net::NetItem::kAmmo;
                        ok.item.box = static_cast<uint8_t>(box);
                        uint8_t buf[net::kMaxMessage];
                        net::Writer w(buf, sizeof buf);
                        if (net::write(w, ok)) {
                            Queued qd;
                            qd.type = static_cast<uint8_t>(net::GameMsg::TakeOk);
                            qd.body.assign(buf, buf + w.size());
                            pending_[s].push_back(qd);  // after the item changes it caused
                        }
                        if (hooks_.item_done) hooks_.item_done(who, ok.item);
                        break;
                    }
                    case net::ItemOp::Drop: {
                        const items::Held h = held_in(it, w_.catalog);
                        if (!h.kind || !near(it.pos)) break;
                        w_.pickups->drop(h, it.pos, it.vec[1], w_.data_dir, tf);
                        if (hooks_.item_done) hooks_.item_done(who, it);
                        break;
                    }
                    case net::ItemOp::Throw: {
                        const items::Held h = held_in(it, w_.catalog);
                        if (!h.kind || !near(it.pos)) break;
                        float v[3];
                        vec_clamp(it.vec, v, 2000.f);  // [Ours] well above any throw
                        const int thrown = w_.pickups->throw_item(h, it.pos, v, (it.flags & net::NetItem::kLive) != 0, w_.data_dir, tf);
                        if (b >= 0) w_.pickups->set_owner(thrown, b);  // v0.66.0 its blast is that player's
                        if (hooks_.item_done) hooks_.item_done(who, it);
                        break;
                    }
                    case net::ItemOp::Deploy:
                        if (it.box < 1 || it.box > 2 || !near(it.pos)) break;
                        w_.pickups->deploy_box(it.box, it.pos, it.vec[1], w_.data_dir, tf);
                        if (hooks_.item_done) hooks_.item_done(who, it);
                        break;
                    case net::ItemOp::Destroy: {
                        float at[3];
                        if (!w_.pickups->kind(it.index) || !w_.pickups->position(it.index, *w_.ents, at)) break;
                        // [Ours] a shot reaches further than a hand: 4096 units.
                        const float dx = at[0] - bp.mv.pos[0], dy = at[1] - bp.mv.pos[1], dz = at[2] - bp.mv.pos[2];
                        if (dx * dx + dy * dy + dz * dz > 4096.f * 4096.f) break;
                        if (b >= 0) w_.pickups->set_owner(it.index, b);
                        if (hooks_.shoot_item) hooks_.shoot_item(it.index);  // as the host's own shot
                        break;
                    }
                    default: break;
                }
                break;
            }
            case net::GameMsg::EntDamage: {
                net::EntDamageMsg m;
                if (!decode(g, &m) || !w_.ents || b < 0 || m.entity >= w_.ents->entity_count()) break;
                w_.ents->set_attacker(ent::mate_entity(b));
                w_.ents->damage(m.entity, m.amount, ent::System::kDmgAny);  // its filter was asked there
                w_.ents->set_attacker(ent::kPlayerEntity);
                break;
            }
            case net::GameMsg::PropPush: {  // v1.1.0
                net::PropPushMsg m;
                if (!decode(g, &m) || !w_.physics || !w_.ents || b < 0 || m.entity >= w_.ents->entity_count()) break;
                w_.physics->props.push(m.entity, m.impulse, m.middle ? nullptr : m.at, ent::mate_entity(b));
                break;
            }
            case net::GameMsg::EntOutput: {
                net::EntOutputMsg m;
                if (!decode(g, &m) || !w_.ents || b < 0 || m.entity >= w_.ents->entity_count()) break;
                static const char* const kNames[] = {"OnUseStarted", "OnUseFinished", "OnUseCancelled", "OnTeamScored", "OnFireStart", "OnFireStop", "OnTouchedActiveWeapon"};
                w_.ents->fire_output(m.entity, kNames[static_cast<int>(m.output)]);
                break;
            }
            case net::GameMsg::Help: {
                net::HelpMsg m;
                if (!decode(g, &m) || b < 0) break;
                if (w_.bots->body(b).life != player::Life::Alive) break;
                if (hooks_.help) hooks_.help(w_.bots->name(b), m.kind, m.target);
                break;
            }
            case net::GameMsg::Speak: {  // v0.63.0 its survivor's news, by the names a client may send
                net::SpeakMsg m;
                if (!decode(g, &m) || b < 0) break;
                std::string concept;
                talker::Facts facts;
                if (hooks_.ask && asks::read(m.sound, &concept, &facts)) hooks_.ask(w_.bots->name(b), concept.c_str(), facts);
                break;
            }
            case net::GameMsg::Carry: {  // v1.0.6 what its survivor has: the bot goes on with that when the player leaves
                net::CarryMsg m;
                if (!decode(g, &m) || b < 0 || strcasecmp(m.who, w_.bots->name(b)) != 0) break;
                w_.bots->set_things(b, carry_in(m, w_.catalog));
                break;
            }
            case net::GameMsg::RoundAsk: {  // v1.1.0
                net::RoundAskMsg m;
                if (decode(g, &m) && hooks_.round_ask) hooks_.round_ask(s, m);
                break;
            }
            case net::GameMsg::PzAct: {
                net::PzActMsg m;
                if (decode(g, &m) && pz_slot_[s] && hooks_.pz_act) hooks_.pz_act(s, m);
                break;
            }
            case net::GameMsg::Vote: {
                net::VoteMsg m;
                if (!decode(g, &m)) break;
                vote_[s] = m.skip;
                LOGI("net game: slot %d votes to skip the outro", s);
                break;
            }
            default: break;  // a host-to-client type from a client: ignored
        }
    }
}

template <class M>
void NetGame::queue_all(net::GameMsg t, const M& m, int only) {
    uint8_t buf[net::kMaxMessage];
    net::Writer w(buf, sizeof buf);
    if (!net::write(w, m)) {
        LOGI("net game: a message of type %d did not fit; not sent", static_cast<int>(t));
        return;
    }
    if (t == net::GameMsg::Inputs || t == net::GameMsg::EntSpawn) remember(t, buf, w.size());  // v1.0.6
    Queued q;
    q.type = static_cast<uint8_t>(t);
    q.body.assign(buf, buf + w.size());
    for (int s = 1; s < net::kMaxPlayers; ++s) {
        if (!host_->connected(s) || (only && s != only)) continue;
        // v1.0.6 who goes through the past yet hears of the items as they change, and gets the inputs with their times.
        if (seat_[s] == Seat::In || (seat_[s] == Seat::Past && (only || t == net::GameMsg::ItemOps))) pending_[s].push_back(q);
    }
}

void NetGame::host_drain() {
    for (int s = 1; s < net::kMaxPlayers; ++s) {
        if (!host_->connected(s)) {
            pending_[s].clear();
            continue;
        }
        auto& q = pending_[s];
        size_t at = 0;
        while (at < q.size() && host_->reliable_queued(s) < kInputQueueRoom) {
            if (!host_->send_game(s, q[at].type, q[at].body.data(), q[at].body.size(), true)) break;
            ++at;
        }
        q.erase(q.begin(), q.begin() + static_cast<long>(at));
        // [Ours] a client so far behind it can't catch up: it has lost the game's thread.
        if (q.size() > 20000) {
            LOGI("net game: slot %d is %u messages behind; dropped", s, static_cast<unsigned>(q.size()));
            q.clear();
        }
    }
}

void NetGame::host_send(double now) {
    // The map's entity inputs and run-time spawns, then the items' changes, in order, to
    // every client (those that wait for room keep theirs).
    if (w_.ents) {
        auto& rec = w_.ents->recorded();
        net::InputsMsg batch;
        size_t bytes = 1;
        auto flush_batch = [&]() {
            if (batch.count) queue_all(net::GameMsg::Inputs, batch);
            batch.count = 0;
            bytes = 1;
        };
        std::vector<std::pair<std::string, std::string>> keys;
        for (const ent::System::NetRecord& r : rec) {
            if (r.entity > 0xFFFF) continue;
            if (r.input == "_spawn") {
                // v0.62.0 an entity the scripts made: its class and keys, for the client to make
                // the same (at the same index).
                flush_batch();
                w_.ents->keys_of(r.entity, &keys);
                net::EntSpawnMsg sp;
                sp.entity = static_cast<uint16_t>(r.entity);
                bool fits = true;
                for (const auto& kv : keys) {
                    if (kv.first == "classname") {
                        copy(sp.cls, sizeof sp.cls, kv.second.c_str());
                        continue;
                    }
                    if (sp.count == net::kNetMaxKeys || kv.first.size() > net::kKeyMax || kv.second.size() > net::kValueMax ||
                        kv.first.empty() || kv.first.find('"') != std::string::npos || kv.second.find('"') != std::string::npos) {
                        fits = false;
                        continue;
                    }
                    copy(sp.key[sp.count], sizeof sp.key[0], kv.first.c_str());
                    copy(sp.value[sp.count], sizeof sp.value[0], kv.second.c_str());
                    ++sp.count;
                }
                if (!fits) LOGI("net game: entity %d (%s): some keys not sent (too many or too long)", r.entity, sp.cls);
                if (sp.cls[0]) queue_all(net::GameMsg::EntSpawn, sp);
                continue;
            }
            if (r.input.size() > net::kInputMax || r.param.size() > net::kParamMax) {
                LOGI("net game: entity %d input %s not sent (too long)", r.entity, r.input.c_str());
                continue;
            }
            net::NetInput in;
            in.entity = static_cast<uint16_t>(r.entity);
            copy(in.input, sizeof in.input, r.input.c_str());
            copy(in.param, sizeof in.param, r.param.c_str());
            const size_t n = net::input_size(in);
            if (batch.count == net::kNetMaxInputs || bytes + n > net::kMaxMessage) flush_batch();
            batch.in[batch.count++] = in;
            bytes += n;
        }
        flush_batch();
        rec.clear();
    }
    for (int s = 1; s < net::kMaxPlayers; ++s)  // v1.0.6 before the items: some lie at entities that were just made
        if (seat_[s] == Seat::Past) send_past(s, net::PastStep::More);
    auto send_ops = [&](const std::vector<Pickups::Op>& rec, int only) {
        net::ItemOpsMsg ops;
        for (const Pickups::Op& o : rec) {
            if (o.index < 0 || o.index > 0xFFFF) continue;
            net::NetItem& it = ops.op[ops.count++];
            it = net::NetItem();
            it.index = static_cast<uint16_t>(o.index);
            switch (o.type) {
                case Pickups::OpType::Add: it.op = net::ItemOp::Add; break;
                case Pickups::OpType::AddRuntime: it.op = net::ItemOp::AddRuntime; break;
                case Pickups::OpType::Gone: it.op = net::ItemOp::Gone; break;
                case Pickups::OpType::Count: it.op = net::ItemOp::Count; break;
                case Pickups::OpType::Turn: it.op = net::ItemOp::Turn; copy(it.cls, sizeof it.cls, wire_name(o.kind)); break;
                case Pickups::OpType::Blank: it.op = net::ItemOp::Blank; break;
            }
            it.entity = static_cast<int16_t>(o.entity < -1 || o.entity > 0x7FFF ? -1 : o.entity);
            if (o.has_held) held_out(o.held, &it);
            vec_clamp(o.pos, it.pos, net::kMaxCoord);
            vec_clamp(o.vec, it.vec, 4096.f);
            if (o.flying) it.flags |= net::NetItem::kFlying;
            if (o.live) it.flags |= net::NetItem::kLive;
            if (o.has_held) it.flags |= net::NetItem::kHasHeld;
            it.box = static_cast<uint8_t>(o.box < 0 || o.box > 2 ? 0 : o.box);
            if (o.left) {  // v1.0.6
                if (o.kind) copy(it.cls, sizeof it.cls, wire_name(o.kind));
                it.flags |= net::NetItem::kLeft;
                it.entity = static_cast<int16_t>(o.flags & 15);
                it.box = static_cast<uint8_t>(o.pile & 3);
            }
            it.count = static_cast<uint16_t>(o.count < 0 ? 0 : o.count > 1000 ? 1000 : o.count);
            if (ops.count == net::kNetMaxItemOps) {
                queue_all(net::GameMsg::ItemOps, ops, only);
                ops.count = 0;
            }
        }
        if (ops.count) queue_all(net::GameMsg::ItemOps, ops, only);
    };
    if (w_.pickups) {
        send_ops(w_.pickups->recorded(), 0);
        w_.pickups->recorded().clear();
    }
    // v1.0.6 who came in late: all that the map has been through, then the items as they lie now. When they say that they
    // are through that: what came since, what everybody has, and they are in.
    for (int s = 1; s < net::kMaxPlayers; ++s) {
        if (!host_->connected(s)) continue;
        if (seat_[s] == Seat::Asked && w_.ents && w_.pickups) {
            seat_[s] = Seat::Past;
            past_at_[s] = 0;
            send_past(s, net::PastStep::Answer);
            std::vector<Pickups::Op> there;
            w_.pickups->past(*w_.ents, &there);
            send_ops(there, s);
            LOGI("net game: slot %d is sent the past until %.1f s, and %u items", s, map_ms() / 1000.0, static_cast<unsigned>(there.size()));
        } else if (seat_[s] == Seat::Past && caught_[s]) {
            host_carry(s);
            send_past(s, net::PastStep::Here);
            take_seat(s);
        }
    }
    // ... and who begins the map with everybody else, but has nothing of its own from before.
    for (int s = 1; s < net::kMaxPlayers; ++s) {
        if (!due_[s] || !in(s)) continue;
        due_[s] = false;
        host_carry(s);
    }
    if (now >= carry_at_) {
        carry_at_ = now + kCarryEvery;
        host_carry(0);
    }
    if (now < snap_at_) return;
    // v0.62.2 no snapshots while the host waits for its players: the first one tells each
    // client that the game is on (net::Client waits for it).
    if (waiting(now)) return;
    snap_at_ = next_beat(snap_at_, kSnapEvery, now);
    ++tick_;
    if (w_.physics && w_.physics->props.on()) {  // v1.1.0 the physics props that move
        static std::vector<net::PropsMsg> sure, once;
        sure.clear(), once.clear();
        w_.physics->tell(&sure, &once, map_ms(), false);
        for (const net::PropsMsg& m : sure) queue_all(net::GameMsg::Props, m);
        for (const net::PropsMsg& m : once)
            for (int s = 1; s < net::kMaxPlayers; ++s)
                if (in(s)) send_host(host_, s, net::GameMsg::Props, m, false);
    }

    // New infected's appearance, before the snapshot that first has them.
    if (w_.crowd) {
        static InfectedCrowd::NetAgent agents[net::kNetMaxInfected];
        const int n = w_.crowd->export_net(agents, net::kNetMaxInfected);
        net::SpawnMsg sp;
        for (int i = 0; i < n; ++i) {
            bool known = false;
            for (uint32_t u : sent_uids_) known = known || u == agents[i].uid;
            if (known) continue;
            const char* model = "";
            uint8_t cls = 0, variant = 0;
            uint32_t body = 0;
            w_.crowd->net_look(agents[i].uid, &model, &cls, &variant, &body);
#ifdef L4D2VITA_ONLINE_TEST
            LOGI("look: %u is %s, class %u", static_cast<unsigned>(agents[i].uid), model, cls);
#endif
            net::NetSpawn& o = sp.s[sp.count++];
            o.uid = agents[i].uid;
            o.cls = cls;
            copy(o.model, sizeof o.model, model);
            o.variant = variant;
            o.body = body;
            sent_uids_.push_back(agents[i].uid);
            if (sp.count == net::kNetMaxSpawns) {
                queue_all(net::GameMsg::Spawn, sp);
                sp.count = 0;
            }
        }
        if (sp.count) queue_all(net::GameMsg::Spawn, sp);
        // Forget those gone, so the list stays the crowd's size.
        for (size_t k = 0; k < sent_uids_.size();) {
            bool here = false;
            for (int i = 0; i < n && !here; ++i) here = agents[i].uid == sent_uids_[k];
            if (!here) sent_uids_.erase(sent_uids_.begin() + static_cast<long>(k));
            else ++k;
        }
        net::InfectedMsg im;
        im.tick = tick_;
        im.time_ms = stamp_ms(now);
        for (int i = 0; i < n; ++i) {
            const InfectedCrowd::NetAgent& a = agents[i];
            net::NetInfected& o = im.a[im.count++];
            o.uid = a.uid;
            for (int k = 0; k < 3; ++k) o.pos[k] = fmaxf(-net::kMaxCoord, fminf(net::kMaxCoord, a.pos[k]));
            o.yaw = a.yaw;
            o.lib = a.cur.lib;
            o.seq = a.cur.seq;
            o.cycle = a.cycle;
            o.rate = fmaxf(0.f, fminf(3.98f, a.rate));
            o.glib = a.gest.lib;
            o.gseq = a.gest.seq;
            o.gcycle = a.gcycle;
            o.dead = a.dead;
            o.burning = a.burning;
            o.mood = static_cast<uint8_t>(a.mood);  // v0.66.0
            o.sees = a.sees;
            o.fallen = a.fallen;
            o.head_shot = a.head_shot;
            o.tongue = a.tongue;  // v1.0.1
            for (int k = 0; k < 3; ++k) o.tip[k] = fmaxf(-net::kMaxCoord, fminf(net::kMaxCoord, a.tip[k]));
        }
        for (int s = 1; s < net::kMaxPlayers; ++s)
            if (in(s)) send_host(host_, s, net::GameMsg::Infected, im, false);
        host_spits();
        host_rocks();
        host_gore();
    }

    // The four survivors.
    if (w_.self && w_.bots) {
        host_hurts();
        net::SurvivorsMsg sm;
        sm.tick = tick_;
        sm.time_ms = stamp_ms(now);
        auto fill = [&](int who, const player::Player& p, const char* character, uint8_t owner, const items::Kind* weapon, bool held, net::BodyAction action, bool laser, int upgrade) {
            net::NetSurvivor& o = sm.s[sm.count++];
            copy(o.character, sizeof o.character, character);
            o.owner = owner;
            for (int k = 0; k < 3; ++k) {
                o.pos[k] = fmaxf(-net::kMaxCoord, fminf(net::kMaxCoord, p.mv.pos[k]));
                o.vel[k] = fmaxf(-4096.f, fminf(4096.f, p.mv.vel[k]));
            }
            o.yaw = p.yaw;
            o.pitch = fmaxf(-89.f, fminf(89.f, p.pitch));
            o.life = static_cast<uint8_t>(p.life);
            o.ducked = p.mv.ducked;
            o.on_ground = p.mv.on_ground;
            o.pinned = held || !player::controlled(p);  // the host moves it (held, flung, getting up)
            o.health = static_cast<uint16_t>(fmaxf(0.f, fminf(1000.f, ceilf(p.health))));
            o.temp_health = static_cast<uint16_t>(fmaxf(0.f, fminf(1000.f, ceilf(p.temp_health))));
            o.incap_health = static_cast<uint16_t>(fmaxf(0.f, fminf(1000.f, ceilf(p.incap_health))));
            o.incap_count = static_cast<uint8_t>(p.third ? 10 : p.incap_count < 0 ? 0 : p.incap_count > 9 ? 9 : p.incap_count);  // v1.0.6 10: the last life
            if (weapon) copy(o.weapon, sizeof o.weapon, wire_name(weapon));
            const int ci = character_index(character);
            o.shots = static_cast<uint8_t>(ci >= 0 ? shots_[ci] : 0);
            o.action = action;
            o.laser = laser;
            o.upgrade = static_cast<uint8_t>(upgrade);
            // v0.65.0 from an edge: the body faces the wall, whichever way it looks.
            o.hanging = p.hang.on;
            if (o.hanging) o.yaw = player::hang_yaw(p);
            // v0.66.0 for the music on their Vitas.
            static_assert(net::kMaxHeld + 1 == music::Fate::kHolds, "what holds a survivor");
            if (w_.crowd) {
                const music::Fate f = GameMusic::fate_of(*w_.crowd, who, p);
                o.held = f.held;
                o.biled = f.biled;
                o.burned = f.burned;
            }
            o.falling = p.life == player::Life::Alive && p.hang.falling && !p.mv.on_ground;
        };
        const items::Kind* mine = w_.self_inv ? w_.self_inv->current().kind : nullptr;
        if (w_.self_name[0]) {  // v1.1.0 (else this Vita's player plays the infected)
            fill(-1, *w_.self, w_.self_name, 0, mine, false, w_.self_action, w_.self_laser, w_.self_upgrade);
            sm.s[sm.count - 1].helped = w_.bots->lifted(-1);
        }
        for (int i = 0; i < w_.bots->count() && sm.count < net::kMaxPlayers; ++i) {
            uint8_t owner = 255;
            for (int s = 1; s < net::kMaxPlayers; ++s)
                if (in(s) && bot_of_slot(s) == i) owner = static_cast<uint8_t>(s);
            fill(i, w_.bots->body(i), w_.bots->name(i), owner, w_.bots->weapon(i), w_.bots->held(i), w_.bots->action(i), w_.bots->has_laser(i), w_.bots->rounds_of(i));
            sm.s[sm.count - 1].helped = w_.bots->lifted(i);
        }
        for (int s = 1; s < net::kMaxPlayers; ++s)
            if (in(s)) send_host(host_, s, net::GameMsg::Survivors, sm, false);
        host_holds(sm.time_ms, now);
    }

    // The campaign's statistics.
    if (w_.stats && now >= stats_at_) {
        stats_at_ = now + kStatsEvery;
        net::StatsMsg st;
        st.mission_time = fmaxf(0.f, w_.stats->mission_time);
        st.restarts = static_cast<uint16_t>(w_.stats->restarts < 0 ? 0 : w_.stats->restarts);
        for (const cstats::Survivor& sv : w_.stats->survivors) {
            if (st.count == net::kMaxPlayers || sv.character.empty()) continue;
            net::NetStatRow& r = st.row[st.count++];
            copy(r.character, sizeof r.character, sv.character.c_str());
            for (int k = 0; k < net::kNetStatCount && k < cstats::kStats; ++k) r.v[k] = sv.v[k] < 0 ? 0 : sv.v[k];
            if (w_.chapter) w_.chapter(r.character, r.chapter);
            for (int32_t& c : r.chapter) c = c < 0 ? 0 : c;
        }
        queue_all(net::GameMsg::Stats, st);
    }
}

// v1.0.7 [Ours] how long the host goes on saying that there is nothing any more, and after how long without a word a client
// takes it as said.
constexpr double kHoldsAfter = 1.0, kHoldsFor = 0.5;

void NetGame::host_holds(uint32_t time_ms, double now) {
    static_assert(static_cast<int>(held::Pin::Slam) == net::kMaxPin && static_cast<int>(held::Pound::North) == net::kMaxPound &&
                      static_cast<int>(held::Rise::HitByRock) == net::kMaxRise, "net::NetHold's numbers");
    if (!w_.crowd) return;
    auto time = [](float s) { return s > 0.f ? fminf(s, net::kMaxHoldTime) : 0.f; };
    auto angle = [](float a) { return isfinite(a) ? fmodf(a, 360.f) : 0.f; };
    net::HoldsMsg m;
    m.time_ms = time_ms;
    for (int c = 0; c < 4; ++c) {  // by character, as the message wants them
        int who = -2;
        if (character_index(w_.self_name) == c) who = -1;
        for (int i = 0; i < w_.bots->count() && who == -2; ++i)
            if (character_index(w_.bots->name(i)) == c) who = i;
        if (who == -2) continue;
        const player::Player& p = who < 0 ? *w_.self : w_.bots->body(who);
        if (p.life == player::Life::Dead) continue;
        net::NetHold h;
        h.who = static_cast<uint8_t>(c);
        bool any = false;
        InfectedCrowd::PinInfo pin;
        if (w_.crowd->pin_of(who, &pin)) {
            any = true;
            h.pin = static_cast<uint8_t>(pin.pin);
            h.by = w_.crowd->uid(pin.agent);
            h.pound = static_cast<uint8_t>(pin.pound);
            h.carried = pin.carried;
            h.since = time(pin.since);
        }
        if (!player::controlled(p) && p.rise != held::Rise::None) {
            any = true;
            h.rise = static_cast<uint8_t>(p.rise);
            h.flung = p.flung;
            h.getup = time(p.getup);
            h.rise_t = time(p.rise_t);
            h.body_held = p.body_held;
            h.body_yaw = angle(p.body_yaw);
        }
        if (p.seen_from_outside > 0) {
            any = true;
            h.outside = time(p.seen_from_outside);
        }
        float dir[2];
        if (p.life == player::Life::Alive && w_.crowd->staggered(who, dir)) {
            any = true;
            h.stumble = time(w_.crowd->stagger_left(who));
            h.stumble_yaw = angle(atan2f(dir[1], dir[0]) * 180.f / 3.14159265f);
        }
        if (any) m.h[m.count++] = h;
    }
    if (m.count) holds_until_ = now + kHoldsAfter;
    if (now >= holds_until_) return;
    for (int s = 1; s < net::kMaxPlayers; ++s)
        if (in(s)) send_host(host_, s, net::GameMsg::Holds, m, false);
}

// A client, every frame once the time shown is known.
void NetGame::show_holds(double show) {
    if (!w_.crowd || !w_.bots || !w_.self) return;
    int a, z;
    float f;
    holds_.around(show, &a, &z, &f);
    const HoldsAt* const now = a >= 0 && holds_.at(a).t <= show && show - holds_.at(a).t < kHoldsFor ? &holds_.at(a) : nullptr;
    const float ago = now ? static_cast<float>(show - now->t) : 0.f;
    for (int c = 0; c < 4; ++c) {
        int who = -2;
        if (character_index(w_.self_name) == c) who = -1;
        for (int i = 0; i < w_.bots->count() && who == -2; ++i)
            if (character_index(w_.bots->name(i)) == c) who = i;
        if (who == -2) continue;
        net::NetHold h;
        for (int k = 0; now && k < now->m.count; ++k)
            if (now->m.h[k].who == c) h = now->m.h[k];
        w_.crowd->puppet_hold(who, h.by, static_cast<infected::Pin>(h.pin), h.since + ago, static_cast<held::Pound>(h.pound), h.carried);
        player::Player& p = who < 0 ? *w_.self : w_.bots->body(who);
        const bool rises = h.rise && (h.flung || h.getup > ago);
        if (rises) {
            p.flung = h.flung;
            p.getup = h.flung ? h.getup : h.getup - ago;
            p.rise = static_cast<held::Rise>(h.rise);
            p.rise_t = h.rise_t + ago;
            p.body_held = h.body_held;
            p.body_yaw = h.body_yaw;
        } else if (told_rise_[c]) {
            p.flung = p.body_held = false;
            p.getup = 0;
            p.rise = held::Rise::None;
        }
        told_rise_[c] = rises;
        if (h.outside > ago) p.seen_from_outside = h.outside - ago;
        // A stumble is begun once: the survivor's own clip carries it on, and ends it where the ground does.
        const float left = h.stumble > ago ? h.stumble - ago : 0.f;
        if (left > 0 && (told_stumble_[c] <= 0 || left > told_stumble_[c] + 0.1f)) {
            const float r = h.stumble_yaw * 3.14159265f / 180.f, dir[2] = {cosf(r), sinf(r)};
            w_.crowd->puppet_stumble(who, dir, left);
        }
        told_stumble_[c] = left;
    }
}

void NetGame::show_self(double show) {
    int a, z;
    float f;
    selves_.around(show, &a, &z, &f);
    if (a < 0) {
        self_at_.moved = false;
        return;
    }
    const SelfAt& s = selves_.at(a);
    const SelfAt& n = selves_.at(z);
    self_at_ = s;
    if (!s.moved) return;
    if (a != z) {
        if (n.moved)
            for (int k = 0; k < 3; ++k) self_at_.pos[k] = s.pos[k] + (n.pos[k] - s.pos[k]) * f;
    } else if (show > s.t) {  // a snapshot is late: on by its speed, 0.1 s at most, as the other survivors (SurvivorBots::net_at)
        const float ahead = static_cast<float>(show - s.t < 0.1 ? show - s.t : 0.1);
        for (int k = 0; k < 3; ++k) self_at_.pos[k] += s.vel[k] * ahead;
    }
}

bool NetGame::place_self(player::Player* p) const {
    if (role_ != Role::Client || !self_at_.moved || p->life == player::Life::Dead || p->hang.on) return false;
    memcpy(p->mv.pos, self_at_.pos, sizeof p->mv.pos);
    memcpy(p->mv.vel, self_at_.vel, sizeof p->mv.vel);
    p->mv.ducked = self_at_.ducked;
    p->mv.on_ground = self_at_.on_ground;
    p->mv.ladder = -1;
    return true;
}

void NetGame::forget_holds() {
    holds_.clear();
    selves_.clear();
    self_at_ = SelfAt();
    holds_until_ = 0;
    for (int c = 0; c < 4; ++c) told_rise_[c] = false, told_stumble_[c] = 0;
}

// v1.0.3 who hurt each player's survivor since the last frame, told to that player alone.
void NetGame::host_hurts() {
    static_assert(static_cast<int>(dmg::By::Kind::kCount) == 4, "net::HurtMsg's kinds");
    for (int s = 1; s < net::kMaxPlayers; ++s) {
        const int b = in(s) ? bot_of_slot(s) : -1;
        if (b < 0) continue;
        player::Player::Struck& hit = w_.bots->body(b).struck;
        if (hit.amount <= 0) continue;
        net::HurtMsg m;
        m.amount = static_cast<uint8_t>(fmaxf(1.f, fminf(100.f, hit.amount)));
        m.kind = static_cast<uint8_t>(hit.by.kind);
        if (hit.by.kind == dmg::By::Kind::Infected) m.id = static_cast<uint32_t>(hit.by.id);
        if (hit.by.kind == dmg::By::Kind::Survivor) {
            const int c = character_index(hit.by.id < 0 ? w_.self_name : hit.by.id < w_.bots->count() ? w_.bots->name(hit.by.id) : "");
            if (c < 0) m.kind = static_cast<uint8_t>(dmg::By::Kind::Unknown);
            else m.id = static_cast<uint32_t>(c);
        }
        hit = {};
        queue_all(net::GameMsg::Hurt, m, s);
    }
}

// v0.66.2 what the Spitters have in the air and on the ground, as it changes.
void NetGame::host_spits() {
    const InfectedCrowd& c = *w_.crowd;
    auto near_map = [](const float at[3]) { return fabsf(at[0]) <= net::kMaxCoord && fabsf(at[1]) <= net::kMaxCoord && fabsf(at[2]) <= net::kMaxCoord; };
    auto known = [](std::vector<SentSpit>& list, uint32_t id) {
        SentSpit* found = nullptr;
        for (SentSpit& s : list)
            if (s.id == id) found = &s;
        return found;
    };
    for (int k = 0; k < c.spit_count(); ++k) {
        const spit::Blob& b = c.spit(k);
        if (known(sent_spits_, b.id) || !near_map(b.pos)) continue;
        net::SpitMsg m;
        m.id = b.id;
        m.age = fminf(b.age, net::kMaxSpitAge);
        memcpy(m.pos, b.pos, sizeof m.pos);
        for (int a = 0; a < 3; ++a) m.vel[a] = fmaxf(-4096.f, fminf(4096.f, b.vel[a]));
        m.turn[0] = b.turn[0];
        m.turn[1] = b.turn[1];
        m.falls = b.falls;
        m.slowed = b.slowed;
        queue_all(net::GameMsg::Spit, m);
        sent_spits_.push_back({b.id, 0});
    }
    for (size_t k = 0; k < sent_spits_.size();) {
        bool here = false;
        for (int j = 0; j < c.spit_count(); ++j) here |= c.spit(j).id == sent_spits_[k].id;
        if (here) {
            ++k;
            continue;
        }
        net::SpitMsg m;
        m.what = net::SpitWhat::Burst;
        m.id = sent_spits_[k].id;
        queue_all(net::GameMsg::Spit, m);
        sent_spits_.erase(sent_spits_.begin() + static_cast<long>(k));
    }
    static_assert(fire::kAcid.most == net::kNetMaxPieces, "a pool's pieces");
    for (int k = 0; k < c.acid_count(); ++k) {
        uint32_t id = 0;
        const fire::Inferno& p = c.acid(k, &id);
        SentSpit* was = known(sent_pools_, id);
        if (was && was->pieces == p.count()) continue;
        net::SpitMsg m;
        m.what = net::SpitWhat::Pool;
        m.id = id;
        m.age = p.age();
        for (int i = 0; i < p.count() && m.count < net::kNetMaxPieces && near_map(p.flame(i).pos); ++i) memcpy(m.at[m.count++], p.flame(i).pos, sizeof m.at[0]);
        if (!m.count) continue;
        queue_all(net::GameMsg::Spit, m);
        if (was) was->pieces = p.count();
        else sent_pools_.push_back({id, p.count()});
    }
    for (size_t k = 0; k < sent_pools_.size();) {
        bool here = false;
        for (int j = 0; j < c.acid_count(); ++j) {
            uint32_t id = 0;
            c.acid(j, &id);
            here |= id == sent_pools_[k].id;
        }
        if (here) ++k;
        else sent_pools_.erase(sent_pools_.begin() + static_cast<long>(k));  // it ends by its age there too
    }
}

// v1.1.0 the blood of a frame's hits. What leaves a wound is said for certain, after what came before it; the rest once,
// and only what a frame's message holds.
void NetGame::host_gore() {
    auto near_map = [](const float at[3]) { return fabsf(at[0]) <= net::kMaxCoord && fabsf(at[1]) <= net::kMaxCoord && fabsf(at[2]) <= net::kMaxCoord; };
    if (!w_.crowd->on_bleed)
        w_.crowd->on_bleed = [this](const blow::Bleed& b) {
            if (role_ == Role::Host && gore_.size() < 64) gore_.push_back(b);
        };
    net::GoreMsg sure, once;
    for (blow::Bleed& b : gore_) {
        int who = b.by == -1 ? 0 : -2;
        for (int s = 1; s < net::kMaxPlayers && b.by >= 0; ++s)
            if (in(s) && bot_of_slot(s) == b.by) who = s;
        b.by = who;
        if (!near_map(b.at) || b.wound > net::kMaxWound) continue;
        if (b.group > 15) b.group = 0;
        net::GoreMsg& m = b.wound >= 0 || b.burst ? sure : once;
        if (m.count == net::kNetMaxBleeds) {
            if (&m == &once) continue;
            queue_all(net::GameMsg::Gore, sure);
            sure.count = 0;
        }
        m.b[m.count++] = b;
    }
    gore_.clear();
    if (sure.count) queue_all(net::GameMsg::Gore, sure);
    for (int s = 1; s < net::kMaxPlayers && once.count; ++s)
        if (in(s)) send_host(host_, s, net::GameMsg::Gore, once, false);
}

// v1.0.6 the Tanks' rocks: each once as it is thrown, and where it ended.
void NetGame::host_rocks() {
    const InfectedCrowd& c = *w_.crowd;
    static_assert(static_cast<int>(rock::Kind::kCount) == 2, "net::RockMsg's kinds");
    auto near_map = [](const float at[3]) { return fabsf(at[0]) <= net::kMaxCoord && fabsf(at[1]) <= net::kMaxCoord && fabsf(at[2]) <= net::kMaxCoord; };
    for (int k = 0; k < c.rocks(); ++k) {
        const rock::Rock& r = c.rock(k);
        if (std::find(sent_rocks_.begin(), sent_rocks_.end(), r.id) != sent_rocks_.end() || !near_map(r.pos)) continue;
        net::RockMsg m;
        m.id = r.id;
        m.by = r.by;
        m.kind = static_cast<uint8_t>(r.kind);
        m.age = fminf(r.age, net::kMaxRockAge);
        memcpy(m.pos, r.pos, sizeof m.pos);
        for (int a = 0; a < 3; ++a) m.vel[a] = fmaxf(-4096.f, fminf(4096.f, r.vel[a])), m.ang[a] = r.ang[a];
        m.turn[0] = r.turn[0];
        m.turn[1] = r.turn[1];
        queue_all(net::GameMsg::Rock, m);
        sent_rocks_.push_back(r.id);
    }
    for (size_t k = 0; k < sent_rocks_.size();) {
        bool here = false;
        for (int j = 0; j < c.rocks(); ++j) here = here || c.rock(j).id == sent_rocks_[k];
        if (here) {
            ++k;
            continue;
        }
        net::RockMsg m;
        m.burst = true;
        m.id = sent_rocks_[k];
        if (c.rock_end(m.id, m.pos) && near_map(m.pos)) queue_all(net::GameMsg::Rock, m);
        sent_rocks_.erase(sent_rocks_.begin() + static_cast<long>(k));
    }
}

// ---- a client ---------------------------------------------------------------------------

void NetGame::client_receive(double now) {
    (void)now;
    // v0.62.2 what came for this map while it was still loading, first, in order (before, it
    // was dropped: an infected whose look was lost never showed, and the map's inputs were lost).
    if (loaded_ && !held_.empty()) {
        std::deque<net::GameMessage> held;
        held.swap(held_);
        while (!held.empty()) {
            net::GameMessage h = std::move(held.front());
            held.pop_front();
            if (!client_handle(h)) {
                for (auto& r : held) held_.push_back(std::move(r));
                return;
            }
        }
    }
    net::GameMessage g;
    while (client_->poll_game(&g)) {
        ++got_[g.type & 63];
        // v0.62.2 still loading: the host's reliable messages for the new map wait (a snapshot
        // is out of date by then and goes); [Ours] at most 2048 of them.
        if (!loaded_ && g.reliable && g.type != static_cast<uint8_t>(net::GameMsg::Map)) {
            if (held_.size() < 2048) held_.push_back(std::move(g));
            continue;
        }
        if (!client_handle(g)) return;
    }
}

// One message from the host. False: stop for this frame (a new map, or the game ended).
bool NetGame::client_handle(net::GameMessage& g) {
    switch (static_cast<net::GameMsg>(g.type)) {
        case net::GameMsg::Map: {
            net::MapMsg m;
            if (!decode(g, &m)) break;
            loaded_ = false;
            self_placed_ = false;
            synced_ = false;
            late_ = came_late_ = m.late;  // v1.0.6
            round_ = m.round;
            for (Told& t : told_) t = Told();
            held_.clear();  // the last map's
            if (w_.bots) w_.bots->clear_net();  // v0.62.5 the last map's places
            if (w_.crowd) w_.crowd->clear_puppet_snaps();
            forget_holds();  // v1.0.7
            LOGI("net game: the host %s %s", m.late ? "is on" : "loads", m.map);
            for (int k = 0; k < 4; ++k) seen_shots_[k] = shots_[k] = 0;
            skip_ = false;
            if (!hooks_.load_map || !hooks_.load_map(m)) {
                LOGI("net game: %s is not on this Vita", m.map);
                if (hooks_.ended) hooks_.ended("#L4D360UI_Lobby_MissingContent_Message");
                end();
                return false;
            }
            // The rest waits for the next frame: the world it applies to is the new one.
            return false;
        }
        case net::GameMsg::Past: {  // v1.0.6 what the map has been through, each thing at its time
            net::PastMsg m;
            if (!decode(g, &m) || !loaded_ || !late_ || !hooks_.run_ahead) break;
            net::PastEntry e;
            for (size_t at = 0; net::past_next(m.data, m.size, &at, &e);) {
                hooks_.run_ahead(e.ms / 1000.0);
                net::GameMessage one;
                one.type = static_cast<uint8_t>(e.what);  // Inputs or EntSpawn, by its reader
                one.body.assign(e.body, e.body + e.size);
                client_handle(one);
            }
            hooks_.run_ahead(m.now / 1000.0);
            if (m.step == net::PastStep::Answer) {
                net::ReadyMsg r;
                copy(r.map, sizeof r.map, map_.c_str());
                r.round = round_;
                r.caught_up = true;
                send_client(client_, net::GameMsg::Ready, r, true);
                LOGI("net game: this Vita is %.1f s into the map now", m.now / 1000.0);
            } else if (m.step == net::PastStep::Here) {
                late_ = false;
                if (hooks_.arrived) hooks_.arrived();
                LOGI("net game: this Vita goes on with the others, from %.1f s", m.now / 1000.0);
            }
            break;
        }
        case net::GameMsg::Carry: {  // v1.0.6
            net::CarryMsg m;
            if (!decode(g, &m) || !loaded_ || !w_.bots) break;
            const items::Inventory::Whole has = carry_in(m, w_.catalog);
            if (strcasecmp(m.who, w_.self_name) == 0) {
                if (hooks_.carries) hooks_.carries(has);
                break;
            }
            for (int i = 0; i < w_.bots->count(); ++i)
                if (strcasecmp(w_.bots->name(i), m.who) == 0) w_.bots->set_things(i, has);
            break;
        }
        case net::GameMsg::Inputs: {
            net::InputsMsg m;
            if (!decode(g, &m) || !w_.ents || !loaded_) break;
            for (int k = 0; k < m.count; ++k)
                if (!w_.ents->apply_net(m.in[k].entity, m.in[k].input, m.in[k].param) && (unapplied_++ % 100) == 0)
                    LOGI("net game: input %s on entity %d not applied (%u so far; entities the host's scripts made "
                         "are not on this Vita)", m.in[k].input, m.in[k].entity, unapplied_);
            break;
        }
        case net::GameMsg::Spawn: {
            net::SpawnMsg m;
            if (!decode(g, &m) || !w_.crowd || !loaded_) break;
            for (int k = 0; k < m.count; ++k) {
                if (!w_.crowd->puppet_spawn(m.s[k].uid, m.s[k].model, m.s[k].cls, m.s[k].variant, m.s[k].body))
                    LOGI("net game: infected model %s not on this Vita", m.s[k].model);
#ifdef L4D2VITA_ONLINE_TEST
                LOGI("look: %u is %s, class %u", static_cast<unsigned>(m.s[k].uid), m.s[k].model, m.s[k].cls);
#endif
            }
            break;
        }
        case net::GameMsg::Infected: {
            net::InfectedMsg m;
            if (!decode(g, &m) || !w_.crowd || !loaded_ || late_) break;
            static InfectedCrowd::NetAgent agents[net::kNetMaxInfected];
            for (int k = 0; k < m.count; ++k) {
                const net::NetInfected& a = m.a[k];
                InfectedCrowd::NetAgent& o = agents[k];
                o.uid = a.uid;
                memcpy(o.pos, a.pos, sizeof o.pos);
                o.yaw = a.yaw;
                o.cur.lib = a.lib;
                o.cur.seq = a.seq;
                o.cycle = a.cycle;
                o.rate = a.rate;
                o.gest.lib = a.glib;
                o.gest.seq = a.gseq;
                o.gcycle = a.gcycle;
                o.dead = a.dead;
                o.burning = a.burning;
                static_assert(net::kMaxMood + 1 == static_cast<int>(infected::Mood::kCount), "the moods' numbers");
                o.mood = static_cast<infected::Mood>(a.mood);  // v0.66.0
                o.sees = a.sees;
                o.fallen = a.fallen;
                o.head_shot = a.head_shot;
                o.tongue = a.tongue;
                memcpy(o.tip, a.tip, sizeof o.tip);
            }
            // v0.62.5 kept, and shown when its time comes (update_puppets).
            const double t = host_clock_.unwrap(m.time_ms);
            host_clock_.sample(t, now_);
            w_.crowd->puppet_push(t, agents, m.count);
            break;
        }
        case net::GameMsg::Survivors: {
            net::SurvivorsMsg m;
            if (!decode(g, &m) || !w_.bots || !w_.self || !loaded_ || late_) break;
            if (!synced_) LOGI("net game: the host's game is on; this Vita starts too");
            const double snap_t = host_clock_.unwrap(m.time_ms);  // v0.62.5
            host_clock_.sample(snap_t, now_);
            synced_ = true;
            for (int k = 0; k < m.count; ++k) {
                const net::NetSurvivor& s = m.s[k];
                const player::Life life = static_cast<player::Life>(s.life);
                if (const int ci = character_index(s.character); ci >= 0) plight_[ci] = {s.held, s.biled, s.burned, s.falling};  // v0.66.0
                if (strcasecmp(s.character, w_.self_name) == 0) {
                    // This Vita's own survivor: the host has its health and life; where it
                    // is, only while it isn't the one moving it (down, dead, pinned).
                    player::Player& p = *w_.self;
                    if (life != player::Life::Dead) self_back_until_ = 0;
                    else if (now_ < self_back_until_) continue;  // v1.0.6 from before it was free
                    p.life = life;
                    p.health = s.health;
                    p.temp_health = s.temp_health;
                    p.incap_health = s.incap_health;
                    p.incap_count = s.incap_count;
                    self_held_ = s.pinned && life == player::Life::Alive;
                    // v0.65.0 the host finds the edges and says who lifts whom; where it stands after one
                    // is the host's place too.
                    const bool hung = p.hang.on;
                    SurvivorBots::hang_as_told(p, s.hanging, s.pos, s.yaw);
                    w_.bots->set_net_lifted(-1, s.helped);
                    if (hung && !s.hanging) {
                        memcpy(p.mv.pos, s.pos, sizeof p.mv.pos);
                        memcpy(p.mv.vel, s.vel, sizeof p.mv.vel);
                        p.mv.ducked = s.ducked;
                    }
                    // v0.62.1 where the host has it at the start of a map (both Vitas
                    // placed it on their own), and whenever the two are more than 256
                    // units apart: the host's place counts.
                    const float dx = s.pos[0] - p.mv.pos[0], dy = s.pos[1] - p.mv.pos[1], dz = s.pos[2] - p.mv.pos[2];
                    const bool apart = !s.pinned && dx * dx + dy * dy + dz * dz > 256.f * 256.f;  // v1.0.7 (held: place_self)
                    if (!self_placed_ || apart) {
                        LOGI("net game: placed where the host has %s (%.0f %.0f %.0f)%s", s.character, s.pos[0], s.pos[1], s.pos[2],
                             self_placed_ ? ", too far apart" : "");
                        memcpy(p.mv.pos, s.pos, sizeof p.mv.pos);
                        p.mv.vel[0] = p.mv.vel[1] = p.mv.vel[2] = 0;
                        p.yaw = s.yaw;
                        self_placed_ = true;
                    }
                    // v1.0.7 held, thrown or getting up: in its place every frame, with the infected (place_self). It
                    // jumped from one snapshot's place to the next before.
                    SelfAt at;
                    at.t = snap_t;
                    at.moved = s.pinned && life != player::Life::Dead;
                    memcpy(at.pos, s.pos, sizeof at.pos);
                    memcpy(at.vel, s.vel, sizeof at.vel);
                    at.ducked = s.ducked;
                    at.on_ground = s.on_ground;
                    if (selves_.size() > 0 && snap_t + 1.0 < selves_.newest().t) selves_.clear();  // the host started over
                    selves_.push(at);
                    if (life != player::Life::Alive && !at.moved && !self_at_.moved) {
                        memcpy(p.mv.pos, s.pos, sizeof p.mv.pos);
                        memcpy(p.mv.vel, s.vel, sizeof p.mv.vel);
                    }
                    continue;
                }
                for (int i = 0; i < w_.bots->count(); ++i) {
                    if (strcasecmp(w_.bots->name(i), s.character) != 0) continue;
                    SurvivorBots::NetState n;
                    n.t = snap_t;
                    memcpy(n.pos, s.pos, sizeof n.pos);
                    memcpy(n.vel, s.vel, sizeof n.vel);
                    n.yaw = s.yaw;
                    n.pitch = s.pitch;
                    n.ducked = s.ducked;
                    n.on_ground = s.on_ground;
                    n.weapon = weapon_kind(s.weapon);
                    n.action = s.action;
                    n.laser = s.laser;
                    n.upgrade = s.upgrade;
                    n.life = life;
                    n.health = s.health;
                    n.temp_health = s.temp_health;
                    n.incap_health = s.incap_health;
                    n.incap_count = s.incap_count;
                    n.hanging = s.hanging;  // v0.65.0
                    n.helped = s.helped;
                    w_.bots->set_net_state(i, n);
                    const float at[3] = {s.pos[0], s.pos[1], s.pos[2] + 56.f};
                    hear_shots(s.character, s.shots, at, n.weapon);
                }
            }
            break;
        }
        case net::GameMsg::Round: {  // v1.1.0
            net::RoundMsg m;
            if (decode(g, &m) && loaded_ && hooks_.round) hooks_.round(m);
            break;
        }
        case net::GameMsg::PzSelf: {
            net::PzSelfMsg m;
            if (decode(g, &m) && loaded_ && hooks_.pz_self) hooks_.pz_self(m);
            break;
        }
        case net::GameMsg::Ghosts: {
            net::GhostsMsg m;
            if (decode(g, &m) && loaded_ && hooks_.ghosts) hooks_.ghosts(m);
            break;
        }
        case net::GameMsg::Board: {
            net::BoardMsg m;
            if (decode(g, &m) && loaded_ && hooks_.board) hooks_.board(m);
            break;
        }
        case net::GameMsg::Holds: {  // v1.0.7
            HoldsAt h;
            if (!decode(g, &h.m) || !loaded_ || late_) break;
            h.t = host_clock_.unwrap(h.m.time_ms);
            if (holds_.size() > 0 && h.t + 1.0 < holds_.newest().t) holds_.clear();  // the host started over
            holds_.push(h);
            break;
        }
        case net::GameMsg::ItemOps: {
            net::ItemOpsMsg m;
            if (!decode(g, &m) || !w_.pickups || !w_.ents || !w_.catalog || !loaded_) break;
            for (int k = 0; k < m.count; ++k) {
                const net::NetItem& it = m.op[k];
                Pickups::Op o;
                o.index = it.index;
                o.entity = it.entity;
                switch (it.op) {
                    case net::ItemOp::Add: o.type = Pickups::OpType::Add; break;
                    case net::ItemOp::AddRuntime: o.type = Pickups::OpType::AddRuntime; break;
                    case net::ItemOp::Gone: o.type = Pickups::OpType::Gone; break;
                    case net::ItemOp::Count: o.type = Pickups::OpType::Count; break;
                    case net::ItemOp::Turn: o.type = Pickups::OpType::Turn; break;
                    case net::ItemOp::Blank: o.type = Pickups::OpType::Blank; break;
                    case net::ItemOp::GoOff:
                        if (hooks_.go_off) hooks_.go_off(weapon_kind(it.cls), it.pos);
                        continue;
                    default: continue;
                }
                if (o.type == Pickups::OpType::AddRuntime && (it.entity < 0 || it.entity >= w_.ents->entity_count())) {
                    LOGI("net game: item %d's entity %d is not on this Vita", it.index, it.entity);
                    continue;
                }
                o.held = held_in(it, w_.catalog);
                o.kind = o.held.kind;
                o.has_held = (it.flags & net::NetItem::kHasHeld) != 0;
                o.flying = (it.flags & net::NetItem::kFlying) != 0;
                o.live = (it.flags & net::NetItem::kLive) != 0;
                memcpy(o.pos, it.pos, sizeof o.pos);
                memcpy(o.vec, it.vec, sizeof o.vec);
                o.box = it.box;
                o.count = it.count;
                if (it.flags & net::NetItem::kLeft) {  // v1.0.6
                    o.left = true;
                    o.flags = it.entity;
                    o.pile = it.box;
                    o.box = 0;
                    o.entity = o.held.spawner = -1;
                }
                w_.pickups->apply(o, *w_.ents, *w_.catalog, w_.data_dir, render::TexFilter::Bilinear);
            }
            break;
        }
        case net::GameMsg::TakeOk: {
            net::TakeOkMsg m;
            if (!decode(g, &m) || !loaded_) break;
            const items::Held h = held_in(m.item, w_.catalog);
            if (hooks_.took) hooks_.took(m.item, h.kind);
            break;
        }
        case net::GameMsg::EntSpawn: {
            net::EntSpawnMsg m;
            if (!decode(g, &m) || !w_.ents || !loaded_) break;
            if (m.entity != w_.ents->entity_count()) {
                LOGI("net game: the host's entity %d (%s) would be %d here (the lists differ); not made", m.entity, m.cls,
                     w_.ents->entity_count());
                break;
            }
            std::string kv;
            for (int k = 0; k < m.count; ++k) {
                kv += '"';
                kv += m.key[k];
                kv += "\" \"";
                kv += m.value[k];
                kv += "\"\n";
            }
            w_.ents->spawn(m.cls, kv.c_str());
            break;
        }
        case net::GameMsg::Speak: {
            net::SpeakMsg m;
            if (!decode(g, &m) || !loaded_) break;
            if (hooks_.speak) hooks_.speak(m.character, m.sound);
            break;
        }
        case net::GameMsg::Feed: {
            net::FeedMsg m;
            if (!decode(g, &m) || !loaded_) break;
            if (hooks_.feed) hooks_.feed(m.cls, m.by);
            break;
        }
        case net::GameMsg::Music: {  // v0.66.0
            net::MusicMsg m;
            if (!decode(g, &m) || !loaded_) break;
            if (hooks_.music) hooks_.music(m);
            break;
        }
        case net::GameMsg::Hurt: {  // v1.0.3
            net::HurtMsg m;
            if (!decode(g, &m) || !hooks_.hurt || !w_.bots || !loaded_) break;
            dmg::By by;
            by.kind = static_cast<dmg::By::Kind>(m.kind);
            if (by.kind == dmg::By::Kind::Infected) by.id = static_cast<int32_t>(m.id);
            if (by.kind == dmg::By::Kind::Survivor) {
                by.id = -1;  // its own, unless one of the others has that name
                for (int b = 0; b < w_.bots->count(); ++b)
                    if (character_index(w_.bots->name(b)) == static_cast<int>(m.id)) by.id = b;
            }
            hooks_.hurt(static_cast<float>(m.amount), by);
            break;
        }
        case net::GameMsg::Closet: {  // v1.0.6
            net::ClosetMsg m;
            if (decode(g, &m) && loaded_ && hooks_.closet) hooks_.closet(m);
            break;
        }
        case net::GameMsg::Props: {  // v1.1.0
            net::PropsMsg m;
            if (decode(g, &m) && w_.physics && loaded_) w_.physics->told(m);
            break;
        }
        case net::GameMsg::Gore: {  // v1.1.0
            net::GoreMsg m;
            if (!decode(g, &m) || !w_.crowd || !loaded_) break;
            for (int k = 0; k < m.count; ++k) {
                m.b[k].own = m.b[k].by == client_->slot();
                m.b[k].by = -2;
                w_.crowd->puppet_bleed(m.b[k]);
            }
            break;
        }
        case net::GameMsg::Rock: {  // v1.0.6
            net::RockMsg m;
            if (!decode(g, &m) || !w_.crowd || !loaded_) break;
            if (m.burst) {
                w_.crowd->puppet_rock_gone(m.id, m.pos);
                break;
            }
            rock::Rock r;
            r.id = m.id;
            r.by = m.by;
            r.kind = static_cast<rock::Kind>(m.kind);
            r.age = m.age;
            memcpy(r.pos, m.pos, sizeof r.pos);
            memcpy(r.vel, m.vel, sizeof r.vel);
            memcpy(r.ang, m.ang, sizeof r.ang);
            r.turn[0] = m.turn[0];
            r.turn[1] = m.turn[1];
            w_.crowd->puppet_rock(r);
            break;
        }
        case net::GameMsg::Spit: {  // v0.66.2
            net::SpitMsg m;
            if (!decode(g, &m) || !w_.crowd || !loaded_) break;
            if (m.what == net::SpitWhat::Flies) {
                spit::Blob b;
                b.id = m.id;
                b.age = m.age;
                memcpy(b.pos, m.pos, sizeof b.pos);
                memcpy(b.vel, m.vel, sizeof b.vel);
                b.ang[1] = atan2f(m.vel[1], m.vel[0]) * 57.29578f;
                b.turn[0] = m.turn[0];
                b.turn[1] = m.turn[1];
                b.falls = m.falls;
                b.slowed = m.slowed;
                w_.crowd->puppet_spit(b);
            } else if (m.what == net::SpitWhat::Burst) {
                w_.crowd->puppet_spit_gone(m.id);
            } else {
                w_.crowd->puppet_pool(m.id, m.age, m.at, m.count);
            }
            break;
        }
        case net::GameMsg::Skip: {
            net::SkipMsg m;
            if (!decode(g, &m)) break;
            skip_ = m.skip;
            break;
        }
        case net::GameMsg::Stats: {
            net::StatsMsg m;
            if (!decode(g, &m) || !w_.stats) break;
            w_.stats->mission_time = m.mission_time;
            w_.stats->restarts = m.restarts;
            for (int k = 0; k < m.count; ++k) {
                cstats::Survivor& sv = w_.stats->at(m.row[k].character);
                for (int s = 0; s < net::kNetStatCount && s < cstats::kStats; ++s) sv.v[s] = m.row[k].v[s];
                int at = -1;
                for (int s = 0; s < net::kMaxPlayers && at < 0; ++s)
                    if (!chapter_[s].character[0] || strcmp(chapter_[s].character, m.row[k].character) == 0) at = s;
                if (at >= 0) chapter_[at] = m.row[k];
            }
            break;
        }
        default: break;  // a client-to-host type from the host: ignored
    }

    return true;
}

void NetGame::client_send() {
    if (!loaded_ || !w_.self) return;
    if (pz_on_) {  // v1.1.0 it plays the infected: only where that is
        net::CmdMsg c = pz_cmd_;
        c.seq = ++cmd_seq_;
        c.time_ms = stamp_ms(now_);
        send_client(client_, net::GameMsg::Cmd, c, false);
        hits_.count = 0;
        shoves_.clear();
        use_ = item_ = -1;
        if (w_.ents) w_.ents->follower_damage().clear(), w_.ents->follower_outputs().clear();
        return;
    }
    if (!self_placed_) return;  // v0.67.0 it stands wherever this Vita put it until the host has said where
    const player::Player& p = *w_.self;
    net::CmdMsg c;
    c.seq = ++cmd_seq_;
    c.time_ms = stamp_ms(now_);  // v0.62.5
    for (int k = 0; k < 3; ++k) {
        c.pos[k] = fmaxf(-net::kMaxCoord, fminf(net::kMaxCoord, p.mv.pos[k]));
        c.vel[k] = fmaxf(-4096.f, fminf(4096.f, p.mv.vel[k]));
    }
    c.yaw = p.yaw;
    c.pitch = fmaxf(-89.f, fminf(89.f, p.pitch));
    c.ducked = p.mv.ducked;
    c.on_ground = p.mv.on_ground;
    const items::Kind* k = w_.self_inv ? w_.self_inv->current().kind : nullptr;
    if (k) copy(c.weapon, sizeof c.weapon, wire_name(k));
    {
        const int ci = character_index(w_.self_name);
        c.shots = static_cast<uint8_t>(ci >= 0 ? shots_[ci] : 0);
    }
    c.action = w_.self_action;
    c.laser = w_.self_laser;
    c.upgrade = w_.self_upgrade;
    send_client(client_, net::GameMsg::Cmd, c, false);
    client_carry();  // v1.0.6
    if (hits_.count) {
        send_client(client_, net::GameMsg::Hits, hits_, true);
        hits_.count = 0;
    }
    for (const net::ShoveMsg& s : shoves_) send_client(client_, net::GameMsg::Shove, s, true);
    shoves_.clear();
    if (use_ >= 0 && use_ <= 0xFFFF) {
        net::UseMsg u;
        u.entity = static_cast<uint16_t>(use_);
        send_client(client_, net::GameMsg::Use, u, true);
    }
    use_ = -1;
    if (item_ >= 0) {
        net::ItemMsg it;
        it.item = static_cast<net::ItemUse>(item_);
        send_client(client_, net::GameMsg::Item, it, true);
    }
    item_ = -1;
    // v0.62.0 its damage to the map's doors and breakables, and the outputs it fired.
    if (w_.ents) {
        for (const ent::System::NetDamage& d : w_.ents->follower_damage()) {
            if (d.entity < 0 || d.entity > 0xFFFF || !(d.amount > 0)) continue;
            net::EntDamageMsg m;
            m.entity = static_cast<uint16_t>(d.entity);
            m.amount = fminf(d.amount, net::kMaxDamage);
            send_client(client_, net::GameMsg::EntDamage, m, true);
        }
        w_.ents->follower_damage().clear();
        if (w_.physics) {  // v1.1.0
            for (const phys::Props::Asked& a : w_.physics->props.asked()) {
                net::PropPushMsg m;
                if (a.entity < 0 || a.entity > 0xFFFF) continue;
                m.entity = static_cast<uint16_t>(a.entity);
                m.middle = a.middle;
                for (int k = 0; k < 3; ++k) m.impulse[k] = fminf(fmaxf(a.impulse[k], -net::kMaxPush), net::kMaxPush), m.at[k] = a.at[k];
                send_client(client_, net::GameMsg::PropPush, m, true);
            }
            w_.physics->props.asked().clear();
        }
        static const char* const kNames[] = {"OnUseStarted", "OnUseFinished", "OnUseCancelled", "OnTeamScored", "OnFireStart", "OnFireStop", "OnTouchedActiveWeapon"};
        for (const ent::System::NetOutput& o : w_.ents->follower_outputs()) {
            if (o.entity < 0 || o.entity > 0xFFFF) continue;
            for (int n = 0; n < static_cast<int>(net::EntOutputName::kCount); ++n)
                if (strcasecmp(o.output.c_str(), kNames[n]) == 0) {
                    net::EntOutputMsg m;
                    m.entity = static_cast<uint16_t>(o.entity);
                    m.output = static_cast<net::EntOutputName>(n);
                    send_client(client_, net::GameMsg::EntOutput, m, true);
                }
        }
        w_.ents->follower_outputs().clear();
    }
}

// ---- v0.62.0 ------------------------------------------------------------------------------

void NetGame::log_traffic(double now) {
    if (now < log_at_) return;
    const bool first = log_at_ == 0;
    log_at_ = now + 5.0;
    if (first) return;
    char line[512];
    int n = snprintf(line, sizeof line, "net game: %s, got", role_ == Role::Host ? "host" : "client");
    for (int t = 16; t < 64 && n < static_cast<int>(sizeof line) - 16; ++t)
        if (got_[t]) n += snprintf(line + n, sizeof line - n, " %d:%u", t, got_[t]);
    LOGI("%s", line);
    for (unsigned& g : got_) g = 0;
    if (w_.bots) {  // v0.62.6 how the other players' survivors moved on screen
        const SurvivorBots::NetMotion m = w_.bots->take_net_motion();
        LOGI("net game: the others' survivors over %u frames: %u uneven steps, %u steps back (worst %.1f units), %u up-down flips "
             "(worst %.1f), %u turn flips (worst %.1f deg), %u animation changes, %u cycles back, %u shot gestures",
             m.frames, m.uneven, m.back_steps, static_cast<double>(m.worst_back), m.z_flips, static_cast<double>(m.worst_z), m.yaw_flips,
             static_cast<double>(m.worst_yaw), m.act_changes, m.cycle_back, m.gestures);
        if (m.changes) {  // v0.62.7 the last few activity changes
            char line2[512];
            int o = snprintf(line2, sizeof line2, "net game: last animation changes:");
            for (int k = 0; k < m.changes && o < static_cast<int>(sizeof line2) - 96; ++k)
                o += snprintf(line2 + o, sizeof line2 - o, " [%s %.2f %s>%s]", w_.bots->name(m.change[k].bot), static_cast<double>(m.change[k].t),
                              m.change[k].from, m.change[k].to);
            LOGI("%s", line2);
        }
    }
    if (role_ == Role::Host) {
        for (int s = 1; s < net::kMaxPlayers; ++s)
            if (host_->connected(s))
                LOGI("net game: slot %d rtt %.0f ms, %u reliable in flight, %u waiting, seat %d, ready %d, bot %d", s,
                     static_cast<double>(host_->rtt(s) * 1000.f), static_cast<unsigned>(host_->reliable_queued(s)),
                     static_cast<unsigned>(pending_[s].size()), static_cast<int>(seat_[s]), ready_[s] ? 1 : 0, bot_of_slot(s));  // (no %zu on the Vita)
    } else {
        LOGI("net game: rtt %.0f ms, %u reliable in flight, loaded %d, in step %d, placed %d, infected shown %d, %u inputs not applied, "
             "%u held",
             static_cast<double>(client_->rtt() * 1000.f), static_cast<unsigned>(client_->reliable_queued()), loaded_ ? 1 : 0,
             synced_ ? 1 : 0, self_placed_ ? 1 : 0, w_.crowd ? w_.crowd->count() : -1, unapplied_, static_cast<unsigned>(held_.size()));
    }
}

bool NetGame::plight(const char* character, Plight* out) const {
    const int ci = character_index(character);
    if (ci < 0 || role_ != Role::Client || !synced_) return false;
    *out = plight_[ci];
    return true;
}

int NetGame::character_index(const char* name) const {
    if (!w_.who || !name) return -1;
    for (int k = 0; k < 4; ++k)
        if (w_.who[k] && strcasecmp(w_.who[k], name) == 0) return k;
    return -1;
}

player::Player* NetGame::body_named(const char* name) {
    if (!name) return nullptr;
    if (w_.self && strcasecmp(name, w_.self_name) == 0) return w_.self;
    if (w_.bots)
        for (int i = 0; i < w_.bots->count(); ++i)
            if (strcasecmp(w_.bots->name(i), name) == 0) return &w_.bots->body(i);
    return nullptr;
}

void NetGame::hear_shots(const char* character, uint8_t count, const float pos[3], const items::Kind* weapon) {
    const int ci = character_index(character);
    if (ci < 0 || (w_.self_name && strcasecmp(character, w_.self_name) == 0)) return;
    // [Ours] at most 3 shots' sounds per snapshot (a fast gun between two snapshots).
    int n = static_cast<uint8_t>(count - static_cast<uint8_t>(seen_shots_[ci]));
    seen_shots_[ci] = count;
    if (n > 32) n = 0;  // a counter seen for the first time, or a lost stretch
    if (n > 3) n = 3;
    for (int k = 0; k < n; ++k)
        if (hooks_.gunfire) hooks_.gunfire(character, weapon, pos);
    // v0.62.4 and the shooter's body fires too (its survivor here is one of the bots).
    if (n > 0 && w_.bots)
        for (int i = 0; i < w_.bots->count(); ++i)
            if (strcasecmp(w_.bots->name(i), character) == 0) w_.bots->play_shot(i);
}

void NetGame::note_shot(const char* character) {
    const int ci = character_index(character);
    if (ci >= 0) shots_[ci] = static_cast<uint8_t>(shots_[ci] + 1);
}

void NetGame::client_item_req(const net::NetItem& req) {
    if (role_ != Role::Client || !loaded_) return;
    net::ItemReqMsg m;
    m.item = req;
    vec_clamp(req.pos, m.item.pos, net::kMaxCoord);
    vec_clamp(req.vec, m.item.vec, 4096.f);
    send_client(client_, net::GameMsg::ItemReq, m, true);
}

void NetGame::client_help(net::HelpKind kind, const char* target) {
    if (role_ != Role::Client || !loaded_ || !target || !target[0]) return;
    net::HelpMsg m;
    m.kind = kind;
    copy(m.target, sizeof m.target, target);
    send_client(client_, net::GameMsg::Help, m, true);
}

void NetGame::closet(const net::ClosetMsg& m, int only) {
    if (role_ == Role::Host) queue_all(net::GameMsg::Closet, m, only);
}

void NetGame::client_throw(const items::Held& what, const float from[3], const float vel[3]) {
    net::NetItem it;
    held_out(what, &it);
    it.op = net::ItemOp::Throw;
    memcpy(it.pos, from, sizeof it.pos);
    memcpy(it.vec, vel, sizeof it.vec);
    client_item_req(it);
}

void NetGame::self_back() {
    self_placed_ = true;
    self_back_until_ = now_ + 2.0;
}

void NetGame::speak(const char* character, const char* sound) {
    if (role_ != Role::Host || !character || !sound || !sound[0] || strlen(sound) > net::kSoundMax) return;
    net::SpeakMsg m;
    copy(m.character, sizeof m.character, character);
    copy(m.sound, sizeof m.sound, sound);
    queue_all(net::GameMsg::Speak, m);
}

void NetGame::client_ask(const std::string& concept, const talker::Facts& facts) {
    if (role_ != Role::Client || !client_) return;
    const std::string text = asks::write(concept, facts);
    if (text.empty() || text.size() > net::kSoundMax) return;
    net::SpeakMsg m;
    copy(m.character, sizeof m.character, w_.self_name);
    copy(m.sound, sizeof m.sound, text.c_str());
    send_client(client_, net::GameMsg::Speak, m, true);
}

void NetGame::music(const net::MusicMsg& m, int only) {
    if (role_ == Role::Host) queue_all(net::GameMsg::Music, m, only);
}

// v1.1.0
void NetGame::round(const net::RoundMsg& m, double now) {
    if (role_ != Role::Host) return;
    const net::RoundMsg& w = round_told_;
    const bool same = w.kind == m.kind && w.phase == m.phase && w.second == m.second && w.survivors == m.survivors && w.round == m.round && w.left == m.left &&
                      !memcmp(w.team, m.team, sizeof w.team);
    if (m.kind == net::RoundKind::None && same) return;
    if (same && now < round_at_ + 0.5 && now >= round_at_) return;
    round_told_ = m;
    round_at_ = now;
    for (int s = 1; s < net::kMaxPlayers; ++s)
        if (in(s)) send_host(host_, s, net::GameMsg::Round, m, false);
}
void NetGame::pz_self(int slot, const net::PzSelfMsg& m) {
    if (role_ == Role::Host && slot > 0 && slot < net::kMaxPlayers && in(slot)) send_host(host_, slot, net::GameMsg::PzSelf, m, false);
}
void NetGame::ghosts(int slot, const net::GhostsMsg& m) {
    if (role_ == Role::Host && slot > 0 && slot < net::kMaxPlayers && in(slot)) send_host(host_, slot, net::GameMsg::Ghosts, m, false);
}
void NetGame::board(net::BoardMsg m) {
    if (role_ != Role::Host) return;
    for (int s = 1; s < net::kMaxPlayers; ++s) m.who[s].ping = static_cast<uint16_t>(fminf(9999.f, (host_ ? host_->rtt(s) : 0.f) * 1000.f));
    for (int s = 1; s < net::kMaxPlayers; ++s)
        if (in(s)) send_host(host_, s, net::GameMsg::Board, m, false);
    if (hooks_.board) hooks_.board(m);
}
void NetGame::round_ask(const net::RoundAskMsg& m) {
    if (role_ == Role::Client) send_client(client_, net::GameMsg::RoundAsk, m, true);
}
void NetGame::pz_act(const net::PzActMsg& m) {
    if (role_ == Role::Client) send_client(client_, net::GameMsg::PzAct, m, true);
}

void NetGame::feed(int cls, const char* by) {
    if (role_ != Role::Host || cls < 0 || cls > 15 || !by || !by[0]) return;
    net::FeedMsg m;
    m.cls = static_cast<uint8_t>(cls);
    copy(m.by, sizeof m.by, by);
    queue_all(net::GameMsg::Feed, m);
}

void NetGame::go_off(const items::Kind* kind, const float pos[3]) {
    if (role_ != Role::Host || !kind) return;
    net::ItemOpsMsg m;
    m.count = 1;
    m.op[0].op = net::ItemOp::GoOff;
    copy(m.op[0].cls, sizeof m.op[0].cls, wire_name(kind));
    vec_clamp(pos, m.op[0].pos, net::kMaxCoord);
    queue_all(net::GameMsg::ItemOps, m);
}

int NetGame::players_in_game() const {
    if (role_ != Role::Host) return 1;
    int n = 1;
    for (int s = 1; s < net::kMaxPlayers; ++s) n += in(s) ? 1 : 0;
    return n;
}

void NetGame::vote_skip() {
    if (role_ == Role::Host) {
        vote_[0] = true;
    } else if (role_ == Role::Client) {
        net::VoteMsg m;
        send_client(client_, net::GameMsg::Vote, m, true);
    }
}

bool NetGame::skip_now() {
    if (role_ == Role::Client) return skip_;
    if (role_ != Role::Host) return false;
    if (skip_) return true;
    // [Bin] COuttroStats (server.dll 0x100c65f0): the players counted (connected, not bots)
    // and those who skipped; it ends when the skips reach the players.
    int players = 0, skips = 0;
    for (int s = 0; s < net::kMaxPlayers; ++s) {
        if (s > 0 && !in(s)) continue;
        ++players;
        skips += vote_[s] ? 1 : 0;
    }
    if (skips < players) return false;
    LOGI("net game: %d players, %d skips: the outro ends", players, skips);
    skip_ = true;
    net::SkipMsg m;
    queue_all(net::GameMsg::Skip, m);
    return true;
}

}  // namespace demo

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "play_infected.h"

#include "entities.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include "../platform/log.h"

namespace demo {

using net::PzState;
using special::Class;

namespace {

constexpr float kPressFor = 0.25f;     // [Ours] a press still counts for so long (the infected may be busy for a moment)
constexpr float kTankIn = 4.f;         // [Bin] 0x1026c670 director_tank_lottery_selection_time
constexpr float kSpawnAhead = 300.f;   // z_ghost_spawn_distance
constexpr float kCrouched = 112.f;     // a crouched player's speed (game/lurk.h)
constexpr float kLine = 1000.f;        // z_ghost_line_of_scrimmage_near: who died that far off waits the shortest time
constexpr uint32_t kNotThere = navm::kNavRescueVehicle | navm::kNavRescueCloset;  // [Bin] 0x18000

const char* class_word(Class c) {
    static const char* const k[] = {"", "smoker", "boomer", "hunter", "spitter", "jockey", "charger", "tank", ""};
    const int i = static_cast<int>(c);
    return i >= 0 && i < static_cast<int>(sizeof k / sizeof k[0]) ? k[i] : "";
}
float dist2(const float a[3], const float b[3]) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
}

}  // namespace

float PlayInfected::frand() {
    rng_ = rng_ * 1664525u + 1013904223u;
    return static_cast<float>(rng_ >> 8) / 16777216.f;
}

// --- The host ---------------------------------------------------------------------------------

void PlayInfected::begin() {
    for (One& o : one_) {
        const bool on = o.on;
        const uint8_t placed = o.placed;
        const float did = o.did;
        o = One();
        o.on = on;
        o.placed = placed;
        o.did = did;
    }
    tank_ = 0;
    passes_ = 0;
    memset(had_, 0, sizeof had_);
    if (!one_[self_ >= 0 && self_ < kSlots ? self_ : 0].on) me_ = net::PzSelfMsg();
}

void PlayInfected::set_player(int slot, bool on) {
    if (slot < 0 || slot >= kSlots || one_[slot].on == on) return;
    const uint8_t placed = one_[slot].placed;
    const float did = one_[slot].did;
    one_[slot] = One();
    one_[slot].on = on;
    one_[slot].placed = placed;
    one_[slot].did = did;
    rng_ ^= static_cast<uint32_t>(slot + 1) * 2654435761u;
    if (!on && h_.tell) h_.tell(slot, net::PzSelfMsg());
    if (!on && slot == self_) me_ = net::PzSelfMsg();
}

int PlayInfected::players() const {
    int n = 0;
    for (const One& o : one_) n += o.on;
    return n;
}

int PlayInfected::slot_of(uint32_t uid) const {
    for (int s = 0; s < kSlots; ++s)
        if (one_[s].on && one_[s].state == PzState::Alive && one_[s].uid == uid) return s;
    return -1;
}

void PlayInfected::add_waiting(int about[special::kClassCount]) const {
    for (const One& o : one_)
        if (o.on && o.state != PzState::Alive) ++about[static_cast<int>(o.cls == Class::None ? (o.last == Class::None ? Class::Hunter : o.last) : o.cls)];
}

void PlayInfected::moves(int slot, const net::CmdMsg& m) {
    if (slot < 0 || slot >= kSlots || !one_[slot].on) return;
    One& o = one_[slot];
    o.d.yaw = m.yaw;
    o.d.pitch = m.pitch;
    // Where an ability or this Vita put them they first have to come to: what they sent before that is old.
    if (o.settle > 0 && dist2(m.pos, o.put) > 96.f * 96.f) return;
    o.settle = 0;
    memcpy(o.d.pos, m.pos, sizeof o.d.pos);
    memcpy(o.d.vel, m.vel, sizeof o.d.vel);
    o.d.on_ground = m.on_ground;
    o.d.low = m.ducked;
    o.d.on_ladder = false;
}

void PlayInfected::acts(int slot, const net::PzActMsg& m) {
    if (slot < 0 || slot >= kSlots || !one_[slot].on) return;
    One& o = one_[slot];
    o.d.yaw = m.yaw;
    o.d.pitch = m.pitch;
    switch (m.what) {
        case net::PzDo::Spawn:
        case net::PzDo::Attack: o.attack = kPressFor; break;
        case net::PzDo::Claw: o.claw = kPressFor; break;
        case net::PzDo::Release: o.let_go = kPressFor; break;
        case net::PzDo::Closer: if (o.state == PzState::Ghost) o.look_in = -100.f; break;
        default: break;
    }
}

void PlayInfected::hatch(int slot, Class c) {
    if (slot < 0 || slot >= kSlots || !one_[slot].on) return;
    One& o = one_[slot];
    if (o.state == PzState::Alive) return;
    LOGI("infected: slot %d is to be a %s now", slot, class_word(c));
    o.cls = c;
    o.forced = true;
    if (o.state != PzState::Ghost) o.wait = 0;
}

// [Bin] 0x10321b90: a ghost begins near the survivor who is furthest along, a little ahead of them, looking at them.
bool PlayInfected::put_near(One* o, const Place& w, const Survivor* team, int n, float behind) {
    int lead = -1;
    for (int s = 0; s < n; ++s)
        if (team[s].alive && (lead < 0 || (behind > 0 ? team[s].flow < team[lead].flow : team[s].flow > team[lead].flow))) lead = s;
    if (lead < 0) return false;
    const Survivor& at = team[lead];
    const float along = behind > 0 ? -behind : kSpawnAhead, about = behind > 0 ? behind : kSpawnAhead;
    auto seen = [&](const float p[3]) {
        const float zero[3] = {0, 0, 0}, to[3] = {p[0], p[1], p[2] + 60.f};
        for (int s = 0; s < n; ++s) {
            if (!team[s].alive) continue;
            coll::Trace tr;
            w.solid->trace(team[s].eye, to, zero, zero, vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE, &tr);
            if (tr.fraction >= 0.999f) return true;
        }
        return false;
    };
    float best = 1e30f, to[3] = {at.feet[0], at.feet[1], at.feet[2] + 4.f};
    if (w.nav && w.nav->ok())
        for (uint32_t a = 0; a < w.nav->area_count(); ++a) {
            const int i = static_cast<int>(a);
            const vnavfmt::VnavArea& ar = w.nav->area(i);
            float c[3] = {(ar.x0 + ar.x1) * 0.5f, (ar.y0 + ar.y1) * 0.5f, 0};
            c[2] = w.nav->height(i, c[0], c[1]);
            const float d = sqrtf(dist2(c, at.feet));
            if (d > 2500.f + behind || !w.nav->has_flow(i) || (w.nav->spawn_attr(i) & kNotThere)) continue;
            // As near as may be to that much further along, and to them.
            const float off = fabsf(w.nav->flow(i) - fmaxf(at.flow + along, 0.f)) + fabsf(d - about) * 0.5f;
            const float up[3] = {c[0], c[1], c[2] + 2.f};
            if (off >= best || (w.solid && (!InfectedCrowd::fits(*w.solid, up, 16.f, 71.f) || (behind > 0 && seen(up))))) continue;
            best = off;
            memcpy(to, up, sizeof to);
        }
    memcpy(o->put, to, sizeof to);
    o->put_yaw = atan2f(at.feet[1] - to[1], at.feet[0] - to[0]) * 180.f / 3.14159265f;
    memcpy(o->d.pos, to, sizeof to);
    memset(o->d.vel, 0, sizeof o->d.vel);
    o->d.yaw = o->put_yaw;
    o->d.pitch = 0;
    ++o->placed;
    o->settle = 1.f;
    return best < 1e30f;
}

// [Bin] 0x10321b90: with each press beside the next survivor who can be heard; with none of them near the first of them.
void PlayInfected::put_beside(One* o, const Place& w, const Survivor* team, int n) {
    for (int k = 0; k < n; ++k) {
        o->beside = (o->beside + 1) % n;
        const Survivor& s = team[o->beside];
        const float up[3] = {s.feet[0], s.feet[1], s.feet[2] + 2.f};
        if (!s.alive || !s.loud || (w.solid && !InfectedCrowd::fits(*w.solid, up, 16.f, 71.f))) continue;
        memcpy(o->put, up, sizeof o->put);
        memcpy(o->d.pos, up, sizeof o->d.pos);
        memset(o->d.vel, 0, sizeof o->d.vel);
        o->put_yaw = o->d.yaw;  // they look where they looked
        ++o->placed;
        o->settle = 1.f;
        return;
    }
    put_near(o, w, team, n);
}

pz::Ghost PlayInfected::look(const One& o, const Rules& r, const Place& w, const Survivor* team, int n) const {
    pz::Ghost g;
    g.disabled = r.disabled || !r.running;
    g.left_start = r.left_start;
    g.begun = r.begun;
    g.tank = r.tank_battle;
    g.escaped = r.escaped;
    const float* p = o.d.pos;
    const int area = w.nav && w.nav->ok() ? w.nav->nearest_area(p, 200.f) : -1;
    const uint32_t attr = area >= 0 ? w.nav->spawn_attr(area) : 0u;
    g.restricted = (attr & kNotThere) != 0 || (!r.left_start && (attr & (navm::kNavPlayerStart | navm::kNavCheckpoint)));
    const float up[3] = {p[0], p[1], p[2] + 1.f};
    g.inside = w.solid && !InfectedCrowd::fits(*w.solid, up, 16.f, 70.f);
    const float zero[3] = {0, 0, 0};
    for (int s = 0; s < n; ++s) {
        if (!team[s].alive) continue;
        const float dx = team[s].feet[0] - p[0], dy = team[s].feet[1] - p[1], flat = sqrtf(dx * dx + dy * dy), high = fabsf(team[s].feet[2] - p[2]);
        if (flat < g.flat || (flat < r.n.safety && high < g.up)) g.flat = flat, g.up = high;
        if (flat < r.n.safety && high < 2.f * r.n.safety) {
            // On foot: along the mesh, if that is no more than the distance from which it is no matter.
            navm::Path way;
            float len = 1e9f;
            if (w.nav && w.nav->ok() && w.nav->find_path(p, team[s].feet, 64.f, 16.f, &way, 0.f, false, navm::NavMesh::kInfected)) {
                const float* from = p;
                len = 0;
                for (int k = 0; k < way.count; ++k) len += sqrtf(dist2(from, way.pts[k])), from = way.pts[k];
            }
            g.walk = fminf(g.walk, len);
        }
        for (float z : {64.f, 35.f, 4.f}) {  // [Bin] 0x1028fcc0 its head, its middle, its feet
            const float to[3] = {p[0], p[1], p[2] + z};
            coll::Trace tr;
            w.solid->trace(team[s].eye, to, zero, zero, vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE, &tr);
            if (tr.fraction >= 0.999f) g.seen = true;
        }
    }
    return g;
}

// [Bin] the director's Tank goes to a player: by the damage each has done, after 4 s; whoever loses it hands it on, twice at most.
void PlayInfected::offer_tank(float dt, const Rules& r, const Place& w) {
    if (!r.tanks_too || !w.crowd) return;
    for (int s = 0; s < kSlots; ++s) {
        One& o = one_[s];
        if (!o.on || o.tank_in < 0) continue;
        if (!w.crowd->alive_uid(o.tank)) {
            o.tank_in = -1;
            continue;
        }
        if ((o.tank_in -= dt) > 0) return;
        o.tank_in = -1;
        w.crowd->take_back(s);  // what they were goes on without them
        if (!w.crowd->give(o.tank, s)) return;
        o.uid = o.tank;
        o.cls = Class::Tank;
        o.state = PzState::Alive;
        o.hold.begin(r.n);
        if (passes_ > 0) o.hold.wait = 0;
        const infected::Agent* a = w.crowd->driven(s);
        if (a) memcpy(o.put, a->pos, sizeof o.put), memcpy(o.d.pos, a->pos, sizeof o.d.pos), o.put_yaw = o.d.yaw = a->yaw_deg;
        ++o.placed;
        o.settle = 1.f;
        had_[s] = true;
        if (h_.born) h_.born(s, Class::Tank, o.uid);
        LOGI("infected: slot %d is the Tank", s);
        return;
    }
    // One that nobody has.
    uint32_t uid = 0;
    for (int i = 0; i < w.crowd->count() && !uid; ++i) {
        const uint32_t u = w.crowd->uid(i);
        if (w.crowd->class_of_uid(u) == Class::Tank && w.crowd->alive_uid(u) && slot_of(u) < 0) uid = u;
    }
    if (!uid) return;
    if (uid != tank_) {
        tank_ = uid;
        passes_ = 0;
        memset(had_, 0, sizeof had_);
    } else if (passes_ > pz::kPasses || passes_ == 0) {
        return;  // it has been the director's from the start, or all have had it
    }
    float tickets[4];
    bool may[4];
    for (int s = 0; s < 4; ++s) {
        tickets[s] = one_[s].tickets;
        may[s] = one_[s].on && !had_[s] && one_[s].cls != Class::Tank;
    }
    const int s = pz::lottery(tickets, may, frand());
    if (s < 0) {
        passes_ = pz::kPasses + 1;
        return;
    }
    ++passes_;
    one_[s].tank = uid;
    one_[s].tank_in = kTankIn;
    one_[s].tickets = 0;
    if (h_.tank) h_.tank(s);
}

void PlayInfected::tell(int slot, const Place& w, const pz::Numbers& n) {
    const One& o = one_[slot];
    net::PzSelfMsg m;
    m.state = o.state;
    m.cls = static_cast<uint8_t>(o.tank_in >= 0 ? Class::Tank : o.cls);
    m.wait = o.tank_in >= 0 && o.state != PzState::Alive ? o.tank_in : o.wait > 0 ? fminf(o.wait, 600.f) : 0.f;
    m.blocks = o.blocks;
    m.placed = o.placed;
    memcpy(m.pos, o.put, sizeof m.pos);
    m.yaw = o.put_yaw;
    if (o.state == PzState::Alive) {
        m.uid = o.uid;
        m.control = static_cast<uint8_t>(fmaxf(0.f, fminf(100.f, o.hold.control)));
        if (const infected::Agent* a = w.crowd ? w.crowd->driven(slot) : nullptr) {
            const infected::Tuning& t = w.crowd->tuning();
            const int c = static_cast<int>(o.cls);
            const float full = t.sp.health[c] * (o.cls == Class::Tank ? t.sp.tank_health_scale : 1.f);
            m.health = static_cast<uint16_t>(fmaxf(0.f, fminf(65535.f, ceilf(a->health))));
            m.max_health = static_cast<uint16_t>(fmaxf(1.f, fminf(65535.f, full)));
            if (m.health > m.max_health) m.max_health = m.health;
            m.busy = static_cast<uint8_t>((infected::drives_itself(*a) ? net::PzSelfMsg::kMoves : 0) | (infected::rooted(*a) ? net::PzSelfMsg::kStands : 0) |
                                          (a->pin != infected::Pin::None || a->state == infected::State::Shoved || a->phase == infected::Phase::Throw ? net::PzSelfMsg::kOutside : 0));
            m.ready = fmaxf(0.f, fminf(60.f, a->cooldown));
            if (o.cls == Class::Hunter && a->low_for > 0 && a->low_for < t.sp.pounce_crouch) m.ready = t.sp.pounce_crouch - a->low_for;
            memcpy(m.pos, a->pos, sizeof m.pos);
            m.yaw = a->yaw_deg;
        }
    }
    (void)n;
    if (slot == self_) heard(m);
    else if (h_.tell) h_.tell(slot, m);
}

void PlayInfected::host_frame(float dt, const Rules& r, const Place& w, const Survivor* team, int n) {
    if (!w.crowd || !w.solid) return;
    for (int s = 0; s < kSlots; ++s)
        if (!one_[s].on && w.crowd->driven(s)) w.crowd->take_back(s);  // who left or changed sides: what they were goes on by itself
    if (!players()) return;
    const int playing = players();
    if (r.running) offer_tank(dt, r, w);
    for (int s = 0; s < kSlots; ++s) {
        One& o = one_[s];
        if (!o.on) continue;
        o.attack = fmaxf(o.attack - dt, 0.f), o.claw = fmaxf(o.claw - dt, 0.f), o.let_go = fmaxf(o.let_go - dt, 0.f);
        if (o.settle > 0) o.settle -= dt;
        switch (o.state) {
            case PzState::None:
                o.state = PzState::Waiting;
                o.wait = r.run ? r.run_delay : r.left_start ? pz::ghost_delay(r.n, true, kLine, kLine, playing, 4, pz::Runner()) : 0.f;
                break;
            case PzState::Waiting: {
                o.blocks = r.disabled ? pz::kDisabled : r.escaped ? pz::kEscaped : r.run && !r.left_start ? pz::kStart : 0;
                if (!r.running || (r.run && !r.left_start && !o.forced) || (o.wait -= dt) > 0) break;  // [Bin] 0x1032134f nobody before they set off
                int about[special::kClassCount] = {}, now[special::kClassCount] = {};
                w.crowd->specials_alive(now);
                for (int c = 0; c < special::kClassCount; ++c) about[c] = now[c];
                for (const One& x : one_)
                    if (x.on && x.state == PzState::Ghost) ++about[static_cast<int>(x.cls)];
                const Class c = o.forced ? o.cls : r.run ? Class::Tank : pz::next_class(about, r.limit, o.last, frand());
                if (c == Class::None) break;  // every place is taken for now
                if (r.run && !o.forced && !put_near(&o, w, team, n, r.run_behind)) {  // [Bin] cm_AutoSpawnInfectedGhosts: a place of the director's
                    o.wait = 1.f;
                    break;
                }
                o.cls = c;
                o.state = PzState::Ghost;
                o.look_in = 0;
                o.attack = 0;
                if (r.run) o.forced = true;  // [Bin] 0x10330100: at once
                else put_near(&o, w, team, n);
                LOGI("infected: slot %d is a ghost, a %s", s, class_word(c));
                break;
            }
            case PzState::Ghost: {
                if (w.ents && (o.look_in <= 0 || o.attack > 0) && w.ents->hurts_ghost(o.d.pos, mp_.hull_mins, mp_.hull_maxs)) {  // [Bin] 0x103335cc
                    o.state = PzState::Waiting;
                    o.wait = pz::ghost_delay(r.n, r.left_start, kLine, kLine, playing, 4, pz::Runner());
                    o.cls = Class::None;
                    LOGI("infected: slot %d died as a ghost, one again in %.1f s", s, static_cast<double>(o.wait));
                    break;
                }
                if (o.look_in < -50.f) put_beside(&o, w, team, n), o.look_in = 0;  // PzDo::Closer
                const bool pressed = o.attack > 0 || o.forced;
                if ((o.look_in -= dt) <= 0 || pressed) {
                    o.look_in = 0.25f;  // [Bin] 0x10334f40
                    o.blocks = pz::blocks(r.n, look(o, r, w, team, n));
                }
                if (!pressed) break;
                o.attack = 0;
                if (o.blocks && !o.forced) break;
                o.forced = false;
                const float at[3] = {o.d.pos[0], o.d.pos[1], o.d.pos[2] + 1.f};
                if (!w.crowd->place_special(o.cls, at, o.d.yaw)) break;
                o.uid = w.crowd->newest();
                if (!w.crowd->give(o.uid, s)) break;
                const Class came = w.crowd->class_of_uid(o.uid);  // a mode may make another of it
                o.cls = came;
                o.state = PzState::Alive;
                o.hold.begin(r.n);
                memcpy(o.put, at, sizeof o.put);
                LOGI("infected: slot %d comes to life as a %s at (%.0f %.0f %.0f)", s, class_word(came), at[0], at[1], at[2]);
                if (h_.born) h_.born(s, came, o.uid);
                break;
            }
            case PzState::Alive: {
                uint32_t uid = 0;
                const infected::Agent* a = w.crowd->driven(s, &uid);
                if (!a || uid != o.uid) {  // it died
                    float near = 1e9f;
                    int lead = -1, second = -1;
                    for (int k = 0; k < n; ++k) {
                        if (!team[k].alive) continue;
                        near = fminf(near, sqrtf(dist2(team[k].feet, o.d.pos)));
                        if (lead < 0 || team[k].flow > team[lead].flow) second = lead, lead = k;
                        else if (second < 0 || team[k].flow > team[second].flow) second = k;
                    }
                    pz::Runner run;
                    if (lead >= 0 && second >= 0) {
                        run.free = team[lead].up && !r.tank_battle;
                        run.ahead = team[lead].flow - team[second].flow;
                        run.away = sqrtf(dist2(team[lead].feet, team[second].feet));
                    }
                    o.last = o.cls;
                    o.cls = Class::None;
                    o.uid = 0;
                    o.state = PzState::Waiting;
                    o.wait = r.run ? r.run_delay : pz::ghost_delay(r.n, r.left_start, near, kLine, playing, 4, run);
                    LOGI("infected: slot %d is dead, a ghost again in %.1f s", s, static_cast<double>(o.wait));
                    break;
                }
                infected::Drive d = o.d;
                d.attack = o.attack > 0;
                d.attack2 = o.claw > 0;
                d.let_go = o.let_go > 0;
                if (infected::drives_itself(*a)) {  // the player follows it, and is believed again once they are there
                    memcpy(o.put, a->pos, sizeof o.put);
                    memcpy(o.d.pos, a->pos, sizeof o.d.pos);
                    o.settle = 1.f;
                } else if (o.settle > 0) {
                    memcpy(d.pos, a->pos, sizeof d.pos);
                    memset(d.vel, 0, sizeof d.vel);
                }
                if (a->state == infected::State::Ability && !(a->cls == Class::Tank && a->phase == infected::Phase::Punch)) o.attack = 0;
                w.crowd->set_drive(s, d);
                if (o.cls == Class::Tank && r.running) {
                    bool sight = false;
                    const float zero[3] = {0, 0, 0}, eye[3] = {a->pos[0], a->pos[1], a->pos[2] + 64.f};
                    for (int k = 0; k < n && !sight; ++k) {
                        if (!team[k].alive) continue;
                        coll::Trace tr;
                        w.solid->trace(eye, team[k].eye, zero, zero, vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE, &tr);
                        sight = tr.fraction >= 0.999f;
                    }
                    if (o.hold.update(r.n, dt, sight, r.left_start && a->state != infected::State::Ability)) {
                        LOGI("infected: slot %d has lost the Tank", s);
                        w.crowd->take_back(s);
                        tank_ = o.uid;
                        o.last = Class::None;
                        o.cls = Class::None;
                        o.uid = 0;
                        o.state = PzState::Waiting;
                        o.wait = pz::ghost_delay(r.n, true, kLine, kLine, playing, 4, pz::Runner());
                    }
                }
                break;
            }
            default: break;
        }
        tell(s, w, r.n);
    }
    show_others(dt);
}

net::GhostsMsg PlayInfected::ghosts_but(int slot) const {
    net::GhostsMsg m;
    for (int s = 0; s < kSlots && m.n < net::kMaxPlayers - 1; ++s) {
        const One& o = one_[s];
        if (s == slot || !o.on || o.state != PzState::Ghost || o.cls == Class::None || o.cls > Class::Tank) continue;
        net::GhostsMsg::One& g = m.who[m.n++];
        g.slot = static_cast<uint8_t>(s);
        g.cls = static_cast<uint8_t>(o.cls);
        g.on_ground = o.d.on_ground, g.low = o.d.low;
        memcpy(g.pos, o.d.pos, sizeof g.pos);
        for (int k = 0; k < 3; ++k) g.vel[k] = fmaxf(-4000.f, fminf(4000.f, o.d.vel[k]));
        g.yaw = remainderf(o.d.yaw, 360.f);
    }
    return m;
}

// [Ours] fifteen times a second; the table once a second.
void PlayInfected::show_others(float dt) {
    if ((tell_in_ -= dt) <= 0) {
        tell_in_ = 1.f / 15.f;
        for (int s = 0; s < kSlots; ++s) {
            if (!one_[s].on) continue;
            if (s == self_) heard(ghosts_but(s));
            else if (h_.tell_ghosts) h_.tell_ghosts(s, ghosts_but(s));
        }
    }
    if ((board_in_ -= dt) <= 0) {
        board_in_ = 1.f;
        net::BoardMsg b;
        for (int s = 0; s < kSlots; ++s) {
            b.who[s].state = one_[s].on ? one_[s].state : PzState::None;
            b.who[s].cls = static_cast<uint8_t>(one_[s].cls);
            b.who[s].score = static_cast<uint32_t>(fmaxf(0.f, one_[s].did));
        }
        if (h_.tell_board) h_.tell_board(b);
    }
}

int PlayInfected::ghosts(float dt, InfectedCrowd::Ghost out[InfectedCrowd::kGhosts]) {
    ghosts_age_ += dt;
    if (!on() || ghosts_age_ > 2.f) return 0;  // nobody's word any more
    const float ahead = fminf(ghosts_age_, 0.25f);
    int n = 0;
    for (int k = 0; k < ghosts_.n && n < InfectedCrowd::kGhosts; ++k) {
        const net::GhostsMsg::One& g = ghosts_.who[k];
        InfectedCrowd::Ghost& o = out[n++];
        o.slot = g.slot;
        o.cls = static_cast<Class>(g.cls);
        for (int c = 0; c < 3; ++c) o.d.pos[c] = g.pos[c] + (c == 2 && !g.on_ground ? 0.f : g.vel[c] * ahead), o.d.vel[c] = g.vel[c];
        o.d.yaw = g.yaw;
        o.d.on_ground = g.on_ground, o.d.low = g.low;
    }
    return n;
}

// --- This Vita's player -----------------------------------------------------------------------

void PlayInfected::heard(const net::PzSelfMsg& m) {
    const PzState was = me_.state;
    const uint16_t blocks = me_.blocks;
    me_ = m;
    if (m.state == PzState::Ghost && h_.sound && (was != PzState::Ghost || (blocks && !m.blocks))) {
        if (!m.blocks) h_.sound("PZ.Hud.Action");  // [Bin] client 0x102be9f0
    }
    if (m.state == PzState::Alive && was == PzState::Ghost && h_.sound) h_.sound("PlayerZombie.BecomeReal");
}

float PlayInfected::eye_height() const { return move::eye_height(mv_, mp_); }

void PlayInfected::self_frame(float dt, const Input& in, const Place& w, bool host) {
    in_ = in;
    if (bad_ > 0) bad_ -= dt;
    if (!on() || !out() || !w.solid) {
        third_ = 0;
        set_down_ = false;
        return;
    }
    const Class c = cls();
    const infected::Tuning* t = w.crowd ? &w.crowd->tuning() : nullptr;
    const float full = ghost() ? pz::Numbers().ghost_speed : t ? t->sp.speed[static_cast<int>(c)] : 250.f;
    mp_.infected = true;
    mp_.mask = vmapfmt::MASK_PLAYERSOLID | vmapfmt::CONTENTS_TEAM1 | vmapfmt::CONTENTS_TEAM2;
    mp_.max_speed = mv_.ducked && !ghost() ? kCrouched : full;
    mp_.friction = ghost() ? 1.5f : 4.f;     // z_ghost_friction
    mp_.climb_speed = ghost() ? 200.f : 100.f;  // [Bin] 0x102d25d0
    if (!set_down_ || placed_ != me_.placed) {
        set_down_ = true;
        placed_ = me_.placed;
        turned_ = true;
        mv_ = move::State();
        move::spawn(mv_, me_.pos, *w.solid, mp_);
    }
    // What it does by itself the player follows.
    const infected::Agent* mine = nullptr;
    if (alive() && w.crowd && host) mine = w.crowd->driven(self_);
    const uint8_t busy = alive() ? me_.busy : 0;
    const bool moved = mine ? infected::drives_itself(*mine) : (busy & net::PzSelfMsg::kMoves) != 0;
    const bool held = mine ? infected::rooted(*mine) : (busy & net::PzSelfMsg::kStands) != 0;
    const bool behind = (busy & net::PzSelfMsg::kOutside) != 0;
    third_ = behind ? 0.3f : fmaxf(third_ - dt, 0.f);
    if (moved) {
        const float* at = mine ? mine->pos : me_.pos;
        const float k = mine ? 1.f : 1.f - expf(-18.f * dt);  // a joined Vita: between the host's words
        for (int i = 0; i < 3; ++i) {
            const float to = mv_.pos[i] + (at[i] - mv_.pos[i]) * k;
            mv_.vel[i] = dt > 0 ? (to - mv_.pos[i]) / dt : 0.f;
            mv_.pos[i] = to;
        }
        mv_.on_ground = mine ? mine->on_ground : false;
    } else {
        move::Input mi;
        mi.yaw_deg = in.yaw;
        mi.pitch_deg = in.pitch;
        if (!held) mi.forward = in.forward, mi.right = in.right, mi.jump = in.jump;
        mi.duck = in.duck;
        mi.ladders = w.ladders;
        mi.ladder_count = w.ladder_count;
        move::update(mv_, mi, dt, *w.solid, mp_);
    }
    // What the buttons mean.
    auto act = [&](net::PzDo what) {
        net::PzActMsg m;
        m.what = what;
        m.yaw = in.yaw;
        m.pitch = in.pitch;
        if (host) acts(self_, m);
        else if (h_.ask) h_.ask(m);
    };
    if (ghost()) {
        if (in.attack) {
            act(net::PzDo::Spawn);
            if (me_.blocks && h_.sound) h_.sound("PZ.Hud.BadPlace");
            if (me_.blocks) bad_ = 2.f;
        }
        if (in.use) act(net::PzDo::Closer);
    } else {
        const bool pulls = c == Class::Smoker && behind;
        if (in.attack) act(net::PzDo::Attack);
        if (in.claw) act(net::PzDo::Claw), ++swings_;
        if (in.attack && c == Class::Tank) ++swings_;
        if ((moved || held) && !was_moved_ && c != Class::Tank) ++used_;
        was_moved_ = moved || held;
        if (pulls && in.jump) act(net::PzDo::Release);
    }
    if (host && !moved) {
        One& o = one_[self_];
        memcpy(o.d.pos, mv_.pos, sizeof o.d.pos);
        memcpy(o.d.vel, mv_.vel, sizeof o.d.vel);
        o.settle = 0;
    }
    if (host) {
        One& o = one_[self_];
        o.d.yaw = in.yaw;
        o.d.pitch = in.pitch;
        o.d.on_ground = mv_.on_ground;
        o.d.low = mv_.ducked;
        o.d.on_ladder = mv_.ladder >= 0;
    }
}

net::CmdMsg PlayInfected::cmd(const Input& in) const {
    net::CmdMsg c;
    for (int k = 0; k < 3; ++k) {
        c.pos[k] = fmaxf(-net::kMaxCoord, fminf(net::kMaxCoord, mv_.pos[k]));
        c.vel[k] = fmaxf(-4096.f, fminf(4096.f, mv_.vel[k]));
    }
    c.yaw = in.yaw;
    c.pitch = fmaxf(-89.f, fminf(89.f, in.pitch));
    c.ducked = mv_.ducked;
    c.on_ground = mv_.on_ground;
    return c;
}

// --- Its panels -------------------------------------------------------------------------------

void PlayInfected::draw(int w, int h) {
    if (!on()) return;
    auto say = [&](const std::string& t, const char* a = nullptr) { return h_.text ? h_.text(t.c_str(), a) : t; };
    const float s = static_cast<float>(h) / 480.f, mid = static_cast<float>(w) * 0.5f;
    const bool tank_next = !alive() && cls() == Class::Tank;
    if (tank_next) {
        const std::string l = say("#L4D_tank_take_control");
        if (const render::HudFont* f = ui::panel_font("FrameTitle"))
            render::hud_text(*f, mid - f->width(l.c_str()) * 0.5f, static_cast<float>(h) * 0.25f, 0xE7E7E7FFu, l.c_str(), true);
        return;
    }
    if (me_.state == PzState::Waiting) {  // [Bin] client 0x102ccd00 (CTerrorSpectatorGUI); [Data] resource/ui/spectatorinfected.res
        const float wide = static_cast<float>(w) / s;
        if (!dead_.tried()) dead_.load("resource/ui/spectatorinfected.res", wide, 480.f);
        const uint16_t b = me_.blocks;
        const int left = static_cast<int>(ceilf(me_.wait));
        const std::string l = b & pz::kDisabled ? say("#L4D_Zombie_UI_Spawn_Disabled")
                              : b & pz::kTank   ? say("#L4D_pz_tank_battle")
                              : b & pz::kFinale ? say("#L4D_pz_finale_setup")
                              : b & pz::kEscaped ? say("#L4D_pz_survivors_escaped")
                              : b & pz::kStart  ? say("#L4D_pz_waiting_for_survivors")
                              : left > 1        ? say("#L4D_pz_spawn_countdown", std::to_string(left).c_str())
                              : left == 1       ? say("#L4D_pz_spawn_countdown_single")
                                                : say("#L4D_pz_spawn_spawning");
        if (dead_.ok()) {
            dead_.text("InfectedState", l).draw(0, 0, h);
        } else if (const render::HudFont* f = ui::panel_font("FrameTitle")) {
            render::hud_text(*f, mid - f->width(l.c_str()) * 0.5f, 14.f * s, 0xE7E7E7FFu, l.c_str(), true);
        }
        return;
    }
    if (ghost()) {  // [Bin] client 0x102be9f0; [Data] hudlayout.res HudGhostPanel c-180, c10
        if (!ghost_.tried()) ghost_.load("resource/ui/hudghostpanel.res", 400.f, 155.f);
        const std::string c = class_word(cls());
        std::string up = c;
        for (char& k : up) k = static_cast<char>(k >= 'a' && k <= 'z' ? k - 32 : k);
        const char* ready = "#L4D_Zombie_UI_Action";
        const char* why = nullptr;
        const uint16_t b = me_.blocks;
        if (b) {
            ready = "#L4D_Zombie_UI_BadPlace";
            if (b & pz::kDisabled) ready = "#L4D_Zombie_UI_Spawn_Disabled";
            else if (b & pz::kStart) ready = "#L4D_Zombie_UI_Wait_For_Safe_Area";
            else if (b & pz::kFinale) ready = "#L4D_Zombie_UI_Wait_For_Finale";
            else if (b & pz::kTank) ready = "#L4D_Zombie_UI_Wait_For_Tank";
            else if (b & pz::kEscaped) ready = "#L4D_Zombie_UI_Survivor_Escaped";
            else if (b & pz::kTimeOut) ready = "#L4D_Zombie_UI_Director_TimeOut";
            else if (b & pz::kStampede) ready = "#L4D_Zombie_UI_Wait_For_Stampede";
            else if (b & pz::kSeen) why = "#L4D_spawn_select_mode_in_sight";
            else if (b & pz::kClose) why = "#L4D_spawn_select_mode_too_close";
            else if (b & pz::kRestricted) why = "#L4D_spawn_select_mode_restricted_area";
            else if (b & pz::kInside) why = "#L4D_spawn_select_mode_inside_entity";
        }
        if (ghost_.ok()) {
            ghost_.icon("ClassImage", ("tip_" + c).c_str());
            ghost_.text("ClassName", say("#L4D_spawn_select_mode_class_" + up));
            ghost_.text("Ready", say(ready)).tint("Ready", b ? 0xFF4040FFu : 0x00FF00FFu);
            ghost_.text("Info", why ? say(why) : std::string());
            ghost_.draw(mid - 180.f * s, static_cast<float>(h) * 0.5f + 10.f * s, h);
            if (h_.key) h_.key("+attack", mid + (113.f - 180.f) * s, static_cast<float>(h) * 0.5f + (10.f + 122.5f) * s, 18.f * s);  // [Data] its SpawnBind
        } else if (const render::HudFont* f = ui::panel_font("FrameTitle")) {
            const std::string l = say("#L4D_spawn_select_mode_class_" + up) + ": " + say(why ? why : ready);
            render::hud_text(*f, mid - f->width(l.c_str()) * 0.5f, static_cast<float>(h) * 0.6f, 0xE7E7E7FFu, l.c_str(), true);
        }
        return;
    }
    // Its health, in the lower right corner ([Bin] client 0x102d2970: a panel of its own for the later ones).
    const Class c = cls();
    if (health_of_ != static_cast<int>(c)) {
        health_of_ = static_cast<int>(c);
        const char* res = c == Class::Charger ? "resource/ui/hud/chargerhealth.res"
                          : c == Class::Spitter ? "resource/ui/hud/spitterhealth.res"
                          : c == Class::Jockey  ? "resource/ui/hud/jockeyhealth.res"
                          : c == Class::Tank    ? "resource/ui/hud/tankhealth.res"
                          : c == Class::Boomer  ? "resource/ui/hud/zombiehealthleft_small.res"
                                                : "resource/ui/hud/zombiehealthleft_large.res";
        health_ = ui::ResPanel();
        health_.load(res, 410.f, 100.f);
    }
    const float part = me_.max_health ? static_cast<float>(me_.health) / static_cast<float>(me_.max_health) : 0.f;
    const std::string left = std::to_string(static_cast<int>(me_.health));
    if (health_.ok()) {
        const bool wide = c == Class::Charger || c == Class::Spitter || c == Class::Jockey || c == Class::Tank;
        health_.bar("Health", part).text("HealthNumber", left).show("DuckingIcon", mv_.ducked);
        health_.draw(static_cast<float>(w) - (wide ? 400.f : 145.f) * s, static_cast<float>(h) - 95.f * s, h);
    } else if (const render::HudFont* f = ui::panel_font("MenuTitle")) {
        render::hud_text(*f, static_cast<float>(w) - 60.f * s, static_cast<float>(h) - 40.f * s, 0xE7E7E7FFu, left.c_str(), true);
    }
    if (c == Class::Tank && me_.control < 100) {  // [Data] HudFrustrationMeter 10, c0
        if (!meter_.tried()) meter_.load("resource/ui/hud/frustrationmeter.res", 300.f, 84.f);
        if (meter_.ok()) meter_.draw(10.f * s, static_cast<float>(h) * 0.5f, h);
        const float x = 10.f * s, y = static_cast<float>(h) * 0.5f + 53.f * s;
        render::hud_rect(x, y, 150.f * s, 8.f * s, 0x000000A0u);
        render::hud_rect(x, y, 150.f * s * static_cast<float>(me_.control) / 100.f, 8.f * s, me_.control < 30 ? 0xFF3020FFu : 0xE0A020FFu);
    }
    // Until the ability is there again: how much of it is.
    if (const render::HudFont* f = me_.ready > 0.05f ? ui::panel_font("Default") : nullptr) {
        char t[16];
        snprintf(t, sizeof t, "%.0f", static_cast<double>(ceilf(me_.ready)));
        render::hud_text(*f, mid - f->width(t) * 0.5f, static_cast<float>(h) * 0.56f, 0xC0C0C0FFu, t, true);
    }
}

}  // namespace demo

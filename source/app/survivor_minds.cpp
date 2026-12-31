// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.65.0: the survivor bots' minds: what each has noticed of the infected, whom it fights, whom it
// helps, what it picks up and where it looks. The rules are game/survivor_brain's, game/retreat's
// and game/survivor_legs', facts read from server.dll ([Bin], docs/SPEC_survivor_bots.md); this
// file feeds them from the world and carries out what they say.
#include "survivor_bots.h"

#include <math.h>
#include <string.h>

#include <algorithm>

#include "../game/inferno.h"
#include "../game/retreat.h"
#include "../platform/log.h"
#include "game_feed.h"
#include "infected_crowd.h"
#include "pickups.h"
#include "vmap_format.h"

namespace {

constexpr float kDeg = 3.14159265f / 180.f;
constexpr float kNever = 1e9f;
// [SDK] MASK_BLOCKLOS: what a survivor cannot see through (glass and fences do not count).
constexpr uint32_t kMaskLos = vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE | 0x40u;
constexpr float kLook = 0.2f;    // [Ours] seconds between a bot's looks over the infected
constexpr int kTraces = 10;      // [Ours] lines of sight traced in one look
constexpr float kClimb = 48.f;   // [Ours] the highest step of a way out of a fire or back from a threat
constexpr uint32_t kTeammate = 0x80000000u;  // a look's subject: a survivor (its place in team_), not an infected's uid
constexpr float kHalfHeight = 32.f;  // [SDK] WorldSpaceCenter of an infected (infected::Tuning::hull_height / 2)

float frand(uint32_t* s) {  // 0..1, xorshift32
    *s ^= *s << 13;
    *s ^= *s >> 17;
    *s ^= *s << 5;
    return static_cast<float>(*s & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
}
float between(uint32_t* s, float a, float b) { return a + (b - a) * frand(s); }

float dist3(const float a[3], const float b[3]) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}
float dist2(const float a[3], const float b[3]) { return hypotf(a[0] - b[0], a[1] - b[1]); }

// The cosine between a unit direction and the way to a point.
float dot_to(const float from[3], const float fwd[3], const float to[3]) {
    const float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    return l < 1.f ? 1.f : (d[0] * fwd[0] + d[1] * fwd[1] + d[2] * fwd[2]) / l;
}

sbot::Foe foe_of(const infected::Agent& a) {
    using C = special::Class;
    using P = infected::Phase;
    using F = sbot::Foe;
    F f;
    f.cls = a.cls;
    memcpy(f.pos, a.pos, sizeof f.pos);
    f.yaw = a.yaw_deg;
    f.mood = infected::is_calm(a.state) ? F::Calm : a.state == infected::State::React ? F::Alert : F::Angry;
    if (a.cls == C::Witch) f.mood = a.startled ? F::Angry : a.anger > 0 ? F::Alert : F::Calm;
    f.ready = a.cooldown <= 0 || a.phase == P::Windup || a.phase == P::Fly;
    f.busy = a.state == infected::State::Shoved;
    f.fragile = infected::almost_shoved_dead(a);  // v1.0.6
    f.lunging = a.cls == C::Hunter && (a.phase == P::Windup || a.phase == P::Fly);
    f.throwing = a.phase == P::Throw;
    f.holds = a.pin != infected::Pin::None ? a.victim : sbot::kNobody;
    return f;
}

// Where a bot aims at it.
void aim_point(const demo::InfectedCrowd& crowd, const infected::Agent& a, float at[3]) {
    const int pose = a.cls != special::Class::None ? 0 : a.state == infected::State::Lie ? 2 : a.state == infected::State::Sit ? 1 : 0;
    at[0] = a.pos[0], at[1] = a.pos[1];
    at[2] = a.pos[2] + (crowd.tuning().hull_height + 8.f) * sbot::aim_height(foe_of(a), pose, crowd.headshots_only());
}

sbot::GunType gun_type(const items::Kind* k) {
    if (k && k->type == "shotgun") return sbot::GunType::Shotgun;
    return k && k->type == "sniper_rifle" ? sbot::GunType::Sniper : sbot::GunType::Other;
}

}  // namespace

const char* SurvivorBots::act_name(Act a) {
    static const char* const k[] = {"nothing", "helping", "healing a friend", "giving pills", "healing itself", "ambushing a Boomer", "collecting", "leaving a fire", "leaving spit",
                                   "freeing a friend", "pressing a button"};
    return k[static_cast<int>(a)];
}

bool SurvivorBots::clear_line(const Context& c, const float from[3], const float to[3]) const {
    return c.world->clear(from, to, kMaskLos, true);
}

const player::Player& SurvivorBots::who_is(int id, const Context& c) const { return id < 0 ? *c.human : bots_[id].p; }

sbot::Subject SurvivorBots::subject(int id) const {
    const Survivor& t = team_[id + 1];
    sbot::Subject s;
    s.id = id;
    memcpy(s.feet, t.feet, sizeof s.feet);
    s.rescuer = clock_ < t.rescuer_until;
    s.helpless = t.down || t.by != special::Class::None;
    return s;
}

// The closest standing or downed human to `at`, or kNobody.
int SurvivorBots::closest_human(const float at[3]) const {
    int best = sbot::kNobody;
    float bd = kNever;
    for (int s = 0; s <= count_; ++s) {
        if (!team_[s].here || !team_[s].human) continue;
        const float d = dist3(team_[s].feet, at);
        if (d < bd) bd = d, best = s - 1;
    }
    return best;
}

// ---- the team, once a frame ----

void SurvivorBots::watch_team(const Context& c, float dt) {
    int alive[special::kClassCount] = {};
    if (c.crowd) c.crowd->specials_alive(alive);
    sit_.tanks = alive[static_cast<int>(special::Class::Tank)];
    sit_.witches = alive[static_cast<int>(special::Class::Witch)];
    // v1.0.6 what the mode has them take, and how many melee weapons the team has.
    mode_.saws = c.saws;
    mode_.fades = c.fades;
    mode_.blades = c.blades;
    mode_.words = c.words;
    blades_ = c.human_inv && c.human_inv->slot(items::kSecondary).kind && !c.human_inv->slot(items::kSecondary).kind->melee.empty();
    for (int k = 0; k < count_; ++k) {
        const items::Kind* held = bots_[k].control == Control::Brain ? bots_[k].inv.slot(items::kSecondary).kind : bots_[k].net_held.kind;
        blades_ += bots_[k].ok && held && !held->melee.empty();
    }
    for (int s = 0; s <= kMax; ++s) {
        Survivor& t = team_[s];
        const int id = s - 1;
        const bool was_here = t.here;
        t.here = s <= count_ && (s == 0 || (bots_[id].ok && bots_[id].shown)) && who_is(id, c).life != player::Life::Dead;
        if (!t.here) {
            t.by = special::Class::None;
            t.trouble = false;
            t.lifted_by = sbot::kNobody;
            continue;
        }
        const player::Player& p = who_is(id, c);
        // A stationed team (the L4D1 survivors) is not the crowd's: only the player is.
        const bool crowd = c.crowd && (s == 0 || !c.stationed);
        t.human = s == 0 || bots_[id].control == Control::Remote || (bots_[id].control == Control::Puppet && demo::survivor_has_player(bots_[id].name));
        t.down = p.life == player::Life::Incapacitated;
        t.hanging = p.hang.on;
        // v0.65.0 [Bin] one that hangs is reached by way of the edge's own area: where it will stand.
        memcpy(t.feet, p.hang.on ? p.hang.hold.stand : p.mv.pos, sizeof t.feet);
        memcpy(t.eye, p.mv.pos, sizeof t.eye);
        t.eye[2] += player::eye_height(p);
        if (s == 0 && c.human_fwd) memcpy(t.fwd, c.human_fwd, sizeof t.fwd);
        else if (s > 0) forward(id, t.fwd);
        t.biled = crowd && c.crowd->bile_left(id) > 0;
        if (c.nav && c.nav->ok() && (!was_here || t.area < 0 || dist3(t.feet, t.area_at) > 8.f)) {
            const int a = c.nav->find_area(t.feet);
            if (a >= 0 || !was_here) t.area = a;  // v0.66.3 [SDK] GetLastKnownArea: off the mesh the last one stays
            t.flow = c.nav->flow(t.area);
            memcpy(t.area_at, t.feet, sizeof t.area_at);
        }
        // v0.66.3 [Bin] 0x102fc0b0: the lift or train under its feet. Another player's body is only shown where the
        // sender has it: what it stands on is looked for.
        t.platform = -1;
        if (c.ents && !p.hang.on) {
            int on = p.mv.on_ground ? p.mv.ground_model : -1;
            if (s > 0 && bots_[id].control != Control::Brain) {
                const float lo[3] = {-16.f, -16.f, 0.f}, hi[3] = {16.f, 16.f, 1.f};
                const float a[3] = {t.feet[0], t.feet[1], t.feet[2] + 2.f}, z[3] = {t.feet[0], t.feet[1], t.feet[2] - 4.f};
                coll::Trace tr;
                c.world->trace(a, z, lo, hi, vmapfmt::MASK_PLAYERSOLID, &tr);
                on = tr.fraction < 1.f ? tr.model : -1;
            }
            t.platform = on >= 0 ? c.ents->platform(on) : -1;
        }
        t.combat.hurt_at = clock_ - p.attacked_ago;
        if (s > 0 && bots_[id].control == Control::Puppet) {
            const float hp = p.life == player::Life::Incapacitated ? p.incap_health : p.health;
            if (was_here && hp < t.hp_was && !(t.down && t.hp_was - hp <= 12.f)) {  // not the loss of being down
                t.hp_lost = clock_;
                flinch(id);  // v0.65.0
            }
            t.hp_was = hp;
            t.combat.hurt_at = t.hp_lost;
        }
        t.intensity = c.intensity ? c.intensity[s] : 0.f;
        if (s == 0) t.combat.fired_at = clock_ - c.human_fired_ago;
        demo::InfectedCrowd::PinInfo pin;
        const bool held = crowd && c.crowd->pin_of(id, &pin);
        const special::Class by = held ? pin.cls : special::Class::None;
        if (by != t.by) t.held_since = clock_;
        t.by = by;
        t.by_agent = held ? pin.agent : -1;
        t.lifted_by = sbot::kNobody;
        // [Bin] a human's enemies in view, looked for ten times a second ([Ours] the two nearest).
        if ((t.human || (s > 0 && bots_[id].control == Control::Puppet)) && c.crowd && clock_ >= t.sight_next) {
            t.sight_next = clock_ + 0.1f;
            int near[2] = {-1, -1};
            float nd[2] = {sbot::kSightedRange, sbot::kSightedRange};
            for (int k = 0; k < c.crowd->count(); ++k) {
                const infected::Agent& a = c.crowd->agent(k);
                const float at[3] = {a.pos[0], a.pos[1], a.pos[2] + kHalfHeight};
                const float d = dist3(t.eye, at);
                if (!infected::alive(&a) || d >= nd[1] || dot_to(t.eye, t.fwd, at) <= sbot::kSightedDot) continue;
                const int q = d < nd[0] ? 0 : 1;
                if (q == 0) nd[1] = nd[0], near[1] = near[0];
                nd[q] = d;
                near[q] = k;
            }
            for (int q = 0; q < 2 && near[q] >= 0; ++q) {
                const float* f = c.crowd->agent(near[q]).pos;
                const float at[3] = {f[0], f[1], f[2] + kHalfHeight};
                if (!clear_line(c, t.eye, at)) continue;
                t.combat.sighted_at = clock_;
                break;
            }
        }
    }
    humans_ = 0;  // v0.66.3
    for (int s = 0; s <= count_; ++s)
        if (team_[s].here && team_[s].human) humans_ = static_cast<uint8_t>(humans_ | 1u << s);
    // [Bin] 0x103a5b30: a living teammate within 1500 flow of the end saferoom (a finale has none).
    near_exit_ = false;
    if (c.nav && c.nav->ok()) {
        if (goal_nav_ != c.nav) find_goal(*c.nav);
        for (int s = 0; s <= count_ && exit_area_ >= 0; ++s)
            near_exit_ = near_exit_ || (team_[s].here && team_[s].flow > navm::NavMesh::kNoFlow && c.nav->flow(exit_area_) - team_[s].flow < tune_.move_on_flow);
    }
    standing_ = 0;
    for (int s = 0; s <= count_; ++s) standing_ += team_[s].here && !team_[s].down ? 1 : 0;
    if (c.human_reviving >= 0 && c.human_reviving < count_) team_[c.human_reviving + 1].lifted_by = -1;
    // v0.65.0 a player on another Vita who is lifting somebody: whom, from where they look.
    for (int k = 0; k < count_; ++k) {
        Bot& b = bots_[k];
        if (b.control == Control::Brain) continue;
        const bool lifts = team_[k + 1].here && !team_[k + 1].down && b.net.action == net::BodyAction::Revive;
        if (!lifts) b.help_who = -2, b.help_for = 0;
        else if (b.help_who == -2) b.help_who = down_in_use(team_[k + 1].eye, team_[k + 1].fwd, k, *c.world, c.human), b.help_for = 0;
        if (lifts && b.help_who != -2) b.help_for += fmaxf(dt, 1e-4f);
    }
    for (int k = 0; k < count_; ++k)
        if (team_[k + 1].here && bots_[k].help_who != -2 && bots_[k].help_for > 0) team_[bots_[k].help_who + 1].lifted_by = k;
    // [Bin] when a survivor goes down or is taken, the nearest bot that is free, within 1800, is
    // the one designated to rescue it for 20 s; for a bot in trouble only while no human is.
    bool human_trouble = false;
    for (int s = 0; s <= count_; ++s) human_trouble = human_trouble || (team_[s].here && team_[s].human && (team_[s].down || team_[s].by != special::Class::None));
    for (int s = 0; s <= count_; ++s) {
        Survivor& t = team_[s];
        const bool now = t.here && (t.down || t.by != special::Class::None);
        const bool began = now && !t.trouble;
        t.trouble = now;
        if (!began || (!t.human && human_trouble)) continue;
        int best = -1;
        float bd = 1800.f;
        for (int k = 1; k <= count_; ++k) {
            const Survivor& o = team_[k];
            if (k == s || !o.here || o.human || o.down || o.by != special::Class::None || o.biled) continue;
            const float d = dist3(o.feet, t.feet);
            if (d < bd) bd = d, best = k;
        }
        if (best >= 0) team_[best].rescuer_until = clock_ + 20.f;
    }
}

// ---- noticing ----

SurvivorBots::Known* SurvivorBots::Mind::find(uint32_t uid) {
    for (int k = 0; k < n; ++k)
        if (known[k].uid == uid) return &known[k];
    return nullptr;
}

// A sound an infected made: [Bin] each bot notices it by how far off it is, a moment later.
void SurvivorBots::hear(uint32_t uid, const float at[3]) {
    for (int i = 0; i < count_; ++i) {
        Bot& b = bots_[i];
        if (!team_[i + 1].here || b.control != Control::Brain) continue;
        const float chance = sbot::hear_chance(dist3(team_[i + 1].feet, at));
        if (chance <= 0 || frand(&b.rng) >= chance) continue;
        Known* r = b.mind.find(uid);
        if (!r) continue;
        r->last = clock_;
        if (r->from >= kNever) r->from = clock_ + between(&b.rng, 0.3f, 1.f);
    }
}

// Whoever stands at `at` just hurt bot i: known at once.
void SurvivorBots::hurt_by(int i, const float at[3]) {
    Mind& m = bots_[i].mind;
    Known* best = nullptr;
    for (int k = 0; k < m.n; ++k)
        if (dist3(m.known[k].pos, at) < (best ? dist3(best->pos, at) : 96.f)) best = &m.known[k];
    if (!best) return;
    best->last = clock_;
    if (best->from > clock_) best->from = clock_;
    // [Bin] UseObject's OnInjured: a look at the attacker.
    if (m.act != Act::None) {
        const float to[3] = {at[0], at[1], at[2] + kHalfHeight};
        m.head.look(to, sbot::Head::Important, 2.f, clock_);
    }
}

void SurvivorBots::notice(int i, const Context& c, float dt) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    const Survivor& me = team_[i + 1];
    m.near = 0;
    if (!c.crowd) {
        m.n = 0;
        m.primary = m.target = -1;
        return;
    }
    demo::InfectedCrowd& cr = *c.crowd;
    // One record for every living infected; the ones known to the bot have `from` in the past.
    for (int k = 0; k < m.n; ++k) m.known[k].index = -1;
    const uint32_t primary = m.primary >= 0 ? m.known[m.primary].uid : 0, target = m.target >= 0 ? m.known[m.target].uid : 0;
    for (int a = 0; a < cr.count(); ++a) {
        if (!infected::alive(&cr.agent(a))) continue;
        Known* r = m.find(cr.uid(a));
        if (!r && m.n < kKnown) {
            r = &m.known[m.n++];
            *r = Known();
            r->uid = cr.uid(a);
        }
        if (r) r->index = a;
    }
    for (int k = m.n - 1; k >= 0; --k)
        if (m.known[k].index < 0) m.known[k] = m.known[--m.n];
    m.primary = m.target = -1;
    for (int k = 0; k < m.n; ++k) {
        if (m.known[k].uid == primary) m.primary = k;
        if (m.known[k].uid == target) m.target = k;
    }
    // Whatever holds a teammate is known at once ([Bin]).
    for (int s = 0; s <= count_; ++s)
        if (team_[s].here && team_[s].by_agent >= 0)
            for (int k = 0; k < m.n; ++k)
                if (m.known[k].index == team_[s].by_agent) {
                    if (m.known[k].from > clock_) m.known[k].from = clock_;
                    m.known[k].last = clock_;
                }

    float fwd[3];
    m.head.forward(fwd);
    m.look_in -= dt;
    const bool look = m.look_in <= 0 || (target && m.target < 0);
    if (look) {
        m.look_in = m.look_in < -10.f ? 0.067f * static_cast<float>(i % 3) + 0.01f : kLook;
        // [Bin] 1500 units, 750 from an OBSCURED area; one standing in such an area is not seen
        // beyond 400.
        const bool obscured = me.area >= 0 && c.nav && (c.nav->spawn_attr(me.area) & navm::kNavObscured);
        const float range = obscured ? sbot::kVisionRangeObscured : sbot::kVisionRange;
        const float half = cosf(sbot::kFieldOfView * 0.5f * kDeg);
        struct Cand {
            float key;
            int k;
        } cand[kKnown];
        int nc = 0;
        for (int k = 0; k < m.n; ++k) {
            Known& r = m.known[k];
            const infected::Agent& a = cr.agent(r.index);
            const float at[3] = {a.pos[0], a.pos[1], a.pos[2] + kHalfHeight};
            const float d = dist3(me.eye, at);
            r.dist = dist3(me.feet, a.pos);
            r.in_view = d <= range && dot_to(me.eye, fwd, at) > half;
            const bool knows = r.from <= clock_;
            if (!knows && !r.in_view) {
                r.clear = false;
                continue;
            }
            // The order the lines of sight are traced in [Ours]: the one it fights and the
            // specials, then the angry, then the calm near a survivor, then the rest; the
            // longest unseen first, the near ones sooner.
            const bool calm = infected::is_calm(a.state);
            float rank = k == m.target || a.pin != infected::Pin::None ? 0.f : a.cls != special::Class::None ? 1.f : !calm ? 2.f : d < tune_.threat_far ? 3.f : 4.f;
            cand[nc++] = {rank * 1e5f + (r.looked_at < 0 ? 0.f : 100.f - (clock_ - r.looked_at)) + r.dist * 0.0005f, k};
        }
        std::sort(cand, cand + nc, [](const Cand& x, const Cand& y) { return x.key < y.key; });
        for (int q = 0; q < nc && q < kTraces; ++q) {
            Known& r = m.known[cand[q].k];
            const infected::Agent& a = cr.agent(r.index);
            // [SDK] IsLineOfSightClearToEntity: its middle, else its eyes, else its feet ([Ours] one
            // of them a look, the one that was clear kept).
            static const float kSpot[3] = {kHalfHeight, 60.f, 4.f};
            const float at[3] = {a.pos[0], a.pos[1], a.pos[2] + kSpot[r.spot]};
            r.clear = clear_line(c, me.eye, at);
            r.looked_at = clock_;
            if (!r.clear) r.spot = static_cast<uint8_t>((r.spot + 1) % 3);
        }
        for (int k = 0; k < m.n; ++k) {
            Known& r = m.known[k];
            const infected::Agent& a = cr.agent(r.index);
            r.in_view = r.in_view && r.clear;
            if (r.in_view && r.dist > 400.f && c.nav && c.nav->ok()) {
                const int ar = c.nav->find_area(a.pos);
                if (ar >= 0 && (c.nav->spawn_attr(ar) & navm::kNavObscured)) r.in_view = false;
            }
            if (r.in_view) {
                r.last = r.seen = clock_;
                if (r.from >= kNever) r.from = clock_ + between(&b.rng, 0.2f, 0.3f);
                if (r.dist < sbot::kSightedRange) {
                    const float at[3] = {a.pos[0], a.pos[1], a.pos[2] + kHalfHeight};
                    if (dot_to(me.eye, fwd, at) > sbot::kSightedDot) team_[i + 1].combat.sighted_at = clock_;
                }
            }
            if (r.from <= clock_ && clock_ - r.last > sbot::kForgetAfter) r.from = kNever;
        }
    }
    // What it makes of the ones it knows.
    const sbot::Subject self = subject(i);
    const Known* first = nullptr;
    const Known* close = nullptr;
    const Known* seen = nullptr;
    float aim = -2.f;
    m.enemies = 0;
    auto ranked = [&](const Known& r) { return sbot::Ranked{r.now, r.worth, cr.agent(r.index).cls, r.dist}; };
    for (int k = 0; k < m.n; ++k) {
        Known& r = m.known[k];
        const infected::Agent& a = cr.agent(r.index);
        if (r.clear || r.from > clock_) memcpy(r.pos, a.pos, sizeof r.pos);
        if (r.from > clock_) continue;
        r.dist = dist3(me.feet, a.pos);
        ++m.enemies;
        if (r.clear && r.dist < tune_.common_danger_crowd_range) ++m.near;
        const sbot::Foe f = foe_of(a);
        if (look) {
            const sbot::Verdict v = sbot::dangerous_now(self, f, sit_);
            r.now = v == sbot::Verdict::Yes || (v == sbot::Verdict::IfSeen && r.clear);
            r.crowd = 0;
            if (f.cls == special::Class::None && f.mood == sbot::Foe::Calm)
                for (int o = 0; o < m.n && r.crowd < sbot::kThreatCrowd; ++o)
                    if (o != k && m.known[o].from <= clock_ && dist3(m.known[o].pos, a.pos) < sbot::kThreatCrowdRange) ++r.crowd;
            const sbot::Verdict w = sbot::worth_firing(self, f, sit_, r.crowd, tune_);
            r.worth = w == sbot::Verdict::Yes || (w == sbot::Verdict::IfSeen && r.clear);
        }
        if (!first || sbot::more_dangerous(ranked(r), ranked(*first))) first = &r;
        if (!r.clear) continue;
        // [Bin] the one to fight: of those within sb_close_threat_range (200) the one nearest the
        // aim across the ground, else the most dangerous in sight.
        if (r.dist < 200.f) {
            const float yr = m.head.yaw * kDeg, dx = a.pos[0] - me.feet[0], dy = a.pos[1] - me.feet[1];
            const float l = hypotf(dx, dy), dot = l < 1.f ? 1.f : (cosf(yr) * dx + sinf(yr) * dy) / l;
            if (dot > aim) aim = dot, close = &r;
        }
        if (!seen || sbot::more_dangerous(ranked(r), ranked(*seen))) seen = &r;
    }
    m.primary = first ? static_cast<int>(first - m.known) : -1;
    if (look || m.target < 0) {
        const Known* t = c.hold ? nullptr : close ? close : seen;
        m.target = t ? static_cast<int>(t - m.known) : -1;
        // [Bin] it fires only at what is worth a shot for its own sake or a teammate's.
        m.worth = false;
        if (t) {
            m.worth = t->worth;
            const sbot::Foe f = foe_of(cr.agent(t->index));
            const float at[3] = {f.pos[0], f.pos[1], f.pos[2] + kHalfHeight};
            for (int s = 0; s <= count_ && !m.worth; ++s) {
                if (s == i + 1 || !team_[s].here) continue;
                const sbot::Verdict w = sbot::worth_firing(subject(s - 1), f, sit_, t->crowd, tune_);
                m.worth = w == sbot::Verdict::Yes || (w == sbot::Verdict::IfSeen && clear_line(c, team_[s].eye, at));
            }
        }
    }
    if (m.target >= 0 && (m.known[m.target].index < 0 || !m.known[m.target].clear)) m.target = -1;
    b.target = m.target >= 0 ? m.known[m.target].index : -1;
}

// ---- deciding ----

bool SurvivorBots::able_to_act(int i) const {
    const Bot& b = bots_[i];
    return b.p.life == player::Life::Alive && team_[i + 1].by == special::Class::None && b.heal_left < 0 && b.help_for <= 0;
}

bool SurvivorBots::free_to_help(int i) const {
    const Mind& m = bots_[i].mind;
    if (clock_ - team_[i + 1].combat.hurt_at < 1.f && clock_ >= team_[i + 1].rescuer_until) return false;
    if (m.primary >= 0 && m.known[m.primary].now) return false;
    return able_to_act(i);
}

// [Bin] CanReachFriend: the friend within 100 of its nav area across the ground, and a way there
// ([Ours] the answer kept 3 s, sb_reachability_cache_lifetime, for each teammate).
bool SurvivorBots::can_reach(int i, int who, const Context& c) {
    Bot& b = bots_[i];
    if (!c.nav || !c.nav->ok()) return true;
    if (clock_ < b.mind.reach_until[who + 1]) return b.mind.reach[who + 1];
    b.mind.reach_until[who + 1] = clock_ + tune_.reachability_cache_lifetime;
    const Survivor& t = team_[who + 1];
    bool ok = t.area >= 0 && team_[i + 1].area >= 0;
    if (ok) {
        const vnavfmt::VnavArea& r = c.nav->area(t.area);
        const float dx = t.feet[0] - fminf(fmaxf(t.feet[0], r.x0), r.x1), dy = t.feet[1] - fminf(fmaxf(t.feet[1], r.y0), r.y1);
        ok = dx * dx + dy * dy < 100.f * 100.f && c.nav->reachable(team_[i + 1].area, t.area, t.feet, cost_of(i), navm::NavMesh::kSurvivors);
    }
    return b.mind.reach[who + 1] = ok;
}

void SurvivorBots::log_state() const {
    for (int i = 0; i < count_; ++i) {
        const Bot& b = bots_[i];
        if (!b.ok || !b.shown) continue;
        const Survivor& t = team_[i + 1];
        const Mind& m = b.mind;
        LOGI("state: %s at (%.0f %.0f %.0f), %.0f from the player, health %.0f+%.0f, %s, legs %s%s, speed %.0f, aim %.0f %.0f feet %.0f blend %.2f %.2f, %s%s, knows %d (%d near)%s",
             b.name, b.p.mv.pos[0], b.p.mv.pos[1], b.p.mv.pos[2], dist3(t.feet, team_[0].feet), b.p.health, b.p.temp_health, act_name(m.act),
             sbot::legs_name(b.legs.current()), b.order.way.go ? b.order.walk ? " (walks)" : " (runs)" : b.order.way.paused ? " (waits)" : "", hypotf(b.p.mv.vel[0], b.p.mv.vel[1]), b.aim_yaw, b.aim_pitch,
             b.body.feet, b.body.move_x, b.body.move_y, b.act, b.reload_left >= 0 ? ", reloads" : "", m.n, m.near, t.combat.in(clock_) ? ", in combat" : "");
    }
}

void SurvivorBots::say(int i, const char* concept_name, std::vector<Event>* ev) {
    if (!concept_name) return;
    Event e;
    e.type = Event::Speak;
    e.bot = i;
    e.speech = concept_name;
    memcpy(e.pos, bots_[i].p.mv.pos, 12);
    ev->push_back(e);
}

void SurvivorBots::begin(int i, Act a, int who, const char* why) {
    Mind& m = bots_[i].mind;
    m.act = a;
    m.who = who;
    m.act_at = clock_;
    m.there = false;
    LOGI("bots: %s starts %s%s%s%s", bots_[i].name, act_name(a), who == sbot::kNobody ? "" : who < 0 ? " (the player)" : " (", who >= 0 ? bots_[who].name : "",
         who >= 0 ? ")" : "");
    if (why) LOGI("bots: %s: %s", bots_[i].name, why);
}

// v0.50 [Ours] a pickup out of its reach: not tried again for 30 s.
void SurvivorBots::give_up_on(Bot& b, int pickup) {
    int slot = 0;
    for (int k = 1; k < 4; ++k)
        if (b.given_up_until[k] < b.given_up_until[slot]) slot = k;
    b.given_up[slot] = pickup;
    b.given_up_until[slot] = clock_ + 30.f;
}

void SurvivorBots::finish(int i, const char* why) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    if (m.act != Act::None && why) LOGI("bots: %s stops %s: %s", b.name, act_name(m.act), why);
    m.act = Act::None;
    m.who = sbot::kNobody;
    m.there = false;
    b.help_who = -2;
    b.help_for = 0;
    b.heal_left = -1;
    b.heal_who = -2;
    b.fetch = -1;
    b.moving = false;
}

// v1.1.0 [Bin] 0x103a45ed (sb_use_upgrades 1): a box of special rounds, as a pile of ammunition; once each.
bool SurvivorBots::wants_box(int i, const Context& c, int item) const {
    const int box = c.pickups->box_type(item);
    const items::Held& pr = bots_[i].inv.slot(items::kPrimary);
    return (box == 1 || box == 2) && pr.kind && pr.kind->gun.clip_size > 0 && !c.pickups->box_had(item, i + 1);
}

// What the bot wants of the things lying about ([Bin] the test its scavenging makes).
bool SurvivorBots::wants(const Bot& b, const items::Kind* kd, bool ammo) const {
    const items::Held& pr = b.inv.slot(items::kPrimary);
    if (mode_.words && (ammo || kd) && mode_.words->avoids(ammo ? "ammo" : kd->cls)) return false;  // v1.0.6
    if (ammo) {
        const int most = pr.kind ? items::ammo_max(pr.kind->ammo) : -1;
        return most > 0 && static_cast<float>(pr.state.reserve) <= 0.8f * static_cast<float>(most);
    }
    if (!kd || kd->type == "carried_prop") return false;
    // v1.0.6 [Bin] 0x103a4a7c, 0x103a4ba9: a melee weapon while the team has fewer than sb_max_team_melee_weapons (0: none); a
    // chainsaw only in Chainsaw Massacre. (0x103a4e00) A pistol does not take a melee weapon's place unless there are too many.
    const items::Kind* side = b.inv.slot(items::kSecondary).kind;
    if (kd->blade()) return !(side && side->blade()) && (kd->melee.empty() ? mode_.saws : blades_ < mode_.blades);
    if (kd->slot == items::kSecondary && side && !side->melee.empty() && blades_ <= mode_.blades) return false;
    if (kd->cls == "weapon_first_aid_kit") return !b.inv.slot(items::kKit).kind || b.inv.slot(items::kKit).kind->cls != kd->cls;
    if (kd->cls == "weapon_pain_pills" || kd->cls == "weapon_adrenaline") return !b.inv.slot(items::kPills).kind;
    const items::Held& se = b.inv.slot(items::kSecondary);
    if (kd->cls == "weapon_pistol_magnum")  // not Coach, Ellis, Zoey or Francis
        return b.character != 2 && b.character != 3 && b.character != 5 && b.character != 6 && !(se.kind && se.kind->cls == kd->cls);
    if (kd->cls == "weapon_pistol") return !se.kind || (se.kind->cls == kd->cls && !se.state.dual);
    if (kd->slot != items::kPrimary || !kd->gun_like() || kd->tier < 1 || kd->tier > 2) return false;
    if (!pr.kind) return true;
    const bool dry = pr.state.clip <= 0 && pr.state.reserve == 0;
    if (dry) return true;
    if (pr.kind->cls == kd->cls || kd->tier == 1) return false;
    if (pr.kind->tier < 2) return true;
    // Among the second tier each has a favourite: shotguns for Coach and Francis, sniper rifles
    // for Ellis and Zoey, rifles for the rest.
    const char* fav = b.character == 2 || b.character == 6 ? "shotgun" : b.character == 3 || b.character == 5 ? "sniper_rifle" : "rifle";
    return kd->type == fav && pr.kind->type != fav;
}

// [Bin] Scavenge: the nearest wanted thing within 420. Away from a saferoom only when it was not
// hurt for 2 s, nobody is within 1500 of the end one, the thing lies no more than 250 ahead of
// the bot along the map nor 750 behind, and within 750 of the closest human.
void SurvivorBots::scavenge(int i, const Context& c) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    if (!c.pickups || !c.ents || !cat_ || clock_ < b.fetch_look) return;
    b.fetch_look = clock_ + between(&b.rng, 0.5f, 1.f);
    const Survivor& me = team_[i + 1];
    const bool nav = c.nav && c.nav->ok();
    auto room = [&](int a) { return nav && a >= 0 && (c.nav->spawn_attr(a) & navm::kNavCheckpoint); };
    const bool home = room(me.area);
    if (!home) {
        if (clock_ - me.combat.hurt_at < 2.f || near_exit_) return;
        // [Bin] CollectObject gives up at once in these cases.
        if (sit_.tanks > 0) return;
        for (int s = 0; s <= count_; ++s)
            if (team_[s].here && (team_[s].down || team_[s].by != special::Class::None)) return;
    }
    // [Bin] CheckpointLeaving: a kit is left alone until every human has one and at least 75 health
    // ([Ours] what another player's survivor carries is not known here: theirs count as without).
    bool kits = !home || c.left_safe;
    if (!kits) {
        kits = true;
        for (int s = 0; s <= count_ && kits; ++s) {
            if (!team_[s].here || !team_[s].human) continue;
            kits = s == 0 && c.human->health >= 75.f && c.human_inv && c.human_inv->slot(items::kKit).kind && c.human_inv->slot(items::kKit).kind->cls == "weapon_first_aid_kit";
        }
    }
    const int human = closest_human(me.feet);
    const float eye[3] = {me.eye[0], me.eye[1], me.eye[2]};
    float best = 420.f;
    int pick = -1;
    for (int k = 0; k < c.pickups->count(); ++k) {
        float at[3];
        const bool box = wants_box(i, c, k);
        bool skip = c.pickups->box_type(k) != 0 && !box;
        for (int g = 0; g < 4 && !skip; ++g) skip = b.given_up[g] == k && clock_ < b.given_up_until[g];
        for (int o = 0; o < count_ && !skip; ++o) skip = o != i && bots_[o].fetch == k;  // [Ours] one bot for each
        if (skip || (!box && !wants(b, c.pickups->kind(k), c.pickups->is_ammo(k))) || !c.pickups->position(k, *c.ents, at, true)) continue;
        const float d = dist3(me.feet, at);
        if (d >= best) continue;
        const int ar = nav ? c.nav->find_area(at) : -1;
        if (home != room(ar) && (home || c.left_safe)) continue;  // in a saferoom only its own things, and none of it from outside
        if (!home) {
            if (human != sbot::kNobody && dist3(team_[human + 1].feet, at) > tune_.max_range_from_human) continue;
            constexpr float kNone = navm::NavMesh::kNoFlow;
            const float f = nav ? c.nav->flow(ar) : kNone;
            if (f > kNone && me.flow > kNone && (f > me.flow + 250.f || f < me.flow - 750.f)) continue;
            // [Ours] a kit is left to a human without one (the game asks its item manager who gets it).
            if (human == -1 && c.human_inv && !c.human_inv->slot(items::kKit).kind && c.pickups->kind(k) && c.pickups->kind(k)->cls == "weapon_first_aid_kit") continue;
        } else if ((c.left_safe || !kits) && c.pickups->kind(k) && c.pickups->kind(k)->cls == "weapon_first_aid_kit") {
            continue;  // [Bin] CheckpointReached: no kits taken in the end saferoom
        }
        float up[3] = {at[0], at[1], at[2] + 8.f}, see[3];
        if (c.pickups->sight_point(k, *c.ents, see) && dist3(see, at) > 1.f) memcpy(up, see, sizeof up);  // v0.66.0 in a cabinet
        if (!clear_line(c, eye, up)) continue;
        best = d;
        pick = k;
    }
    if (pick < 0) return;
    begin(i, Act::Fetch, sbot::kNobody, nullptr);
    b.fetch = pick;
    b.fetch_for = 0;
    (void)m;
}

// [Bin] SurvivorBehavior: a friend in immediate trouble at every update; every 1 to 2 s who needs
// healing, who needs lifting, and what lies about.
void SurvivorBots::decide(int i, const Context& c, std::vector<Event>* ev, bool collects) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    const Survivor& me = team_[i + 1];
    if (!free_to_help(i)) return;
    sbot::Mate mate[kMax + 1];
    int n = 0;
    for (int s = 0; s <= count_; ++s) {
        const Survivor& t = team_[s];
        if (s == i + 1 || !t.here) continue;
        sbot::Mate& o = mate[n];
        o = sbot::Mate();
        o.id = s - 1;
        o.human = t.human;
        o.down = t.down;
        o.held_by = t.by;
        o.held_for = clock_ - t.held_since;
        if (!o.down && o.held_by == special::Class::None) continue;
        o.dist = dist3(me.feet, t.feet);
        o.hurt_ago = clock_ - t.combat.hurt_at;
        o.reachable = can_reach(i, s - 1, c);
        o.being_revived = t.lifted_by != sbot::kNobody && t.lifted_by != i;
        if (sit_.witches > 0 && c.crowd)
            for (int k = 0; k < c.crowd->count(); ++k) {
                const infected::Agent& a = c.crowd->agent(k);
                if (a.cls == special::Class::Witch && infected::alive(&a) && a.startled && dist3(a.pos, t.feet) < 180.f) o.witch = true;
            }
        for (int q = 1; q <= count_; ++q)
            if (q != i + 1 && q != s && team_[q].here && !team_[q].human && !team_[q].down && team_[q].by == special::Class::None &&
                dist3(team_[q].feet, t.feet) < o.dist)
                o.nearest = false;
        ++n;
    }
    sbot::Helper h;
    h.rescuer = clock_ < me.rescuer_until;
    h.difficulty = static_cast<int>(c.difficulty);
    h.tanks = sit_.tanks;
    sbot::SaveOrder o = n ? sbot::save_in_trouble(mate, n, h) : sbot::SaveOrder();
    const bool calm = clock_ >= m.calm_next || b.leaving == 1;
    if (calm) m.calm_next = clock_ + between(&b.rng, 1.f, 2.f);
    if (o.what == sbot::Save::None && calm) {
        sbot::Healer s;
        s.health = b.p.health;
        s.temp = b.p.temp_health;
        s.in_combat = me.combat.in(clock_);
        s.near_exit = near_exit_;
        s.tanks = sit_.tanks;
        const items::Held& kit = b.inv.slot(items::kKit);
        const items::Held& pills = b.inv.slot(items::kPills);
        s.kit = kit.kind && kit.kind->cls == "weapon_first_aid_kit";
        s.pills = pills.kind && pills.kind->cls == "weapon_pain_pills";
        s.adrenaline = pills.kind && pills.kind->cls == "weapon_adrenaline";
        s.hurt_ago = clock_ - me.combat.hurt_at;
        const int human = closest_human(me.feet);
        s.human_dist = human == sbot::kNobody ? 0.f : dist3(team_[human + 1].feet, me.feet);
        // The weakest human, else the weakest friend.
        sbot::Patient p;
        float worst = 1000.f;
        for (int k = 0; k <= count_; ++k) {
            const Survivor& t = team_[k];
            if (k == i + 1 || !t.here || t.down || t.by != special::Class::None) continue;
            const player::Player& q = who_is(k - 1, c);
            const float hp = q.health + q.temp_health * tune_.temp_health_consider + (t.human ? 0.f : 200.f);
            if (hp >= worst) continue;
            worst = hp;
            p.id = k - 1;
            p.health = q.health;
            p.temp = q.temp_health;
            p.dist = dist3(t.feet, me.feet);
            p.in_combat = t.combat.in(clock_) || (k == 0 && c.human_healing) || healing_whom(k - 1);
            // [Ours] only the player's own pockets and the bots' are known here.
            p.pills_slot_free = k == 0 ? c.human_inv && !c.human_inv->slot(items::kPills).kind
                                       : !t.human && !bots_[k - 1].inv.slot(items::kPills).kind;
            p.nearest = true;
            for (int q2 = 1; q2 <= count_; ++q2) {
                const items::Held& ok = bots_[q2 - 1].inv.slot(items::kKit);
                if (q2 != i + 1 && q2 != k && team_[q2].here && !team_[q2].human && !team_[q2].down && ok.kind && ok.kind->cls == "weapon_first_aid_kit" &&
                    dist3(team_[q2].feet, t.feet) < p.dist)
                    p.nearest = false;
            }
        }
        const sbot::HealChoice hc = sbot::choose_heal(s, p.id != sbot::kNobody && can_reach(i, p.id, c) ? &p : nullptr, tune_);
        switch (hc.what) {
            case sbot::Heal::HealFriend: begin(i, Act::HealFriend, hc.who, nullptr); return;
            case sbot::Heal::GivePills: begin(i, Act::GivePills, hc.who, nullptr); return;
            case sbot::Heal::HealSelf: begin(i, Act::HealSelf, sbot::kNobody, nullptr); return;
            case sbot::Heal::TakePills: take_pills(i, ev); return;
            default: break;
        }
        if (n) o = sbot::rescue_friend(mate, n, h);
        if (o.what == sbot::Save::None && to_closet(i, c, ev)) return;  // v1.0.6
        if (o.what == sbot::Save::None && collects) scavenge(i, c);
    }
    if (o.what == sbot::Save::None) return;
    begin(i, Act::Help, o.who, o.speak);
    m.save = o.what;
    say(i, o.speak, ev);
}

bool SurvivorBots::healing_whom(int who) const {
    for (int k = 0; k < count_; ++k)
        if (bots_[k].ok && bots_[k].heal_left >= 0 && (bots_[k].heal_who == -3 ? k : bots_[k].heal_who) == who) return true;
    return false;
}

void SurvivorBots::take_pills(int i, std::vector<Event>* ev) {
    Bot& b = bots_[i];
    items::Held& pills = b.inv.slot(items::kPills);
    if (!pills.kind) return;
    const bool adrenaline = pills.kind->cls == "weapon_adrenaline";
    player::use_pills(b.p, adrenaline);
    if (mode_.fades && !adrenaline) b.p.incap_count = 0;  // v1.0.6 [Bin] 0x103dd83d
    Event e;
    e.type = Event::Pills;
    e.kind = pills.kind;
    pills = items::Held();
    e.bot = i;
    memcpy(e.pos, b.p.mv.pos, 12);
    ev->push_back(e);
}

// ---- doing ----

// [Bin] SurvivorUseObject: walks up; with its eye or its feet within `range` of `at` it looks there
// (Mandatory, 1 s), and once its view is within cos 0.7 it uses it: true.
bool SurvivorBots::use_at(int i, const float at[3], float range, Order* o, int whom, int area) {
    Bot& b = bots_[i];
    const Survivor& me = team_[i + 1];
    if (fminf(dist3(me.eye, at), dist3(me.feet, at)) > range) {
        o->go_to(at, whom, area);
        return false;
    }
    b.mind.head.look(at, sbot::Head::Mandatory, 1.f, clock_);
    float f[3];
    b.mind.head.forward(f);
    return dot_to(me.eye, f, at) > 0.7f;
}

// [SDK] PlayerBody::Upkeep: a look at something that moves follows it, every frame.
void SurvivorBots::track(int i, const Context& c, float dt) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    const uint32_t id = m.head.subject();
    if (!id || dt <= 0) return;
    float at[3], from[3];
    if (id & kTeammate) {
        const uint32_t s = id & 0xFFu;
        if (s > static_cast<uint32_t>(count_) || !team_[s].here) return;
        memcpy(at, team_[s].eye, sizeof at);
        memcpy(from, team_[s].feet, sizeof from);
    } else {
        Known* r = m.find(id);
        if (!r || !c.crowd) return;
        // The crowd's order may have changed since the last thought.
        if (r->index < 0 || r->index >= c.crowd->count() || c.crowd->uid(r->index) != id) {
            r->index = -1;
            for (int k = 0; k < c.crowd->count() && r->index < 0; ++k)
                if (c.crowd->uid(k) == id) r->index = k;
            if (r->index < 0) return;
        }
        const infected::Agent& a = c.crowd->agent(r->index);
        memcpy(from, a.pos, sizeof from);
        aim_point(*c.crowd, a, at);
    }
    float vel[3] = {0, 0, 0};
    if (m.aim_uid == id)
        for (int k = 0; k < 3; ++k) vel[k] = (from[k] - m.aim_was[k]) / dt;
    m.aim_uid = id;
    memcpy(m.aim_was, from, sizeof m.aim_was);
    m.head.follow(id, at, vel);
}

void SurvivorBots::act_help(int i, float dt, const Context& c, std::vector<Event>* ev, Order* o) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    player::Player& p = b.p;
    const Survivor& me = team_[i + 1];
    const Survivor& f = team_[m.who + 1];
    const bool held = f.by != special::Class::None;
    const float d = dist3(me.feet, f.feet);
    if (!f.here) {
        if (m.save == sbot::Save::Revive) say(i, "SurvivorBotMovingToReviveFriendWhoDied", ev);
        return finish(i, "the friend is dead");
    }
    const Known* foe = m.primary >= 0 ? &m.known[m.primary] : nullptr;
    if (!m.there) {  // [Bin] SurvivorLiberateBesiegedFriend
        if (!can_reach(i, m.who, c)) return finish(i, "no way to the friend");
        if (p.health + p.temp_health < 50.f && clock_ - me.combat.hurt_at < dt * 1.5f) return finish(i, "Ouch! I have to defend myself!");
        const float reach = sbot::reach_of_friend(false, held, f.down, false, me.feet[2] - f.feet[2]);
        // [SDK] arrived: over it, or beside it on the same floor.
        const bool arrived = dist2(me.feet, f.feet) <= reach && fabsf(me.feet[2] - f.feet[2]) < 72.f;
        bool see = false;
        if (d < 300.f || arrived) {
            const float mid[3] = {f.feet[0], f.feet[1], f.feet[2] + 36.f};
            see = clear_line(c, me.eye, mid);
        }
        if (arrived) {
            if (f.by == special::Class::Smoker) {
                if (clock_ >= m.shove_free) {
                    m.shove_free = clock_ + between(&b.rng, 1.f, 2.f);
                    o->shove = true;
                }
                return;
            }
            if (!f.human && clock_ - f.combat.hurt_at < 1.5f) return;  // keep fighting first
            if (see) m.there = true;
        } else {
            o->go_to(f.feet, whom(m.who), f.area);
            o->walk = f.down && d < 150.f;  // [Bin] it walks the last 150 to one it lifts
            if (f.by == special::Class::Smoker && f.by_agent >= 0 && sit_.tanks + sit_.witches == 0 && clock_ < me.rescuer_until) {
                const infected::Agent& a = c.crowd->agent(f.by_agent);
                if (fabsf(a.pos[2] - me.feet[2]) > 60.f && dist3(a.pos, me.feet) < 600.f) {
                    const float at[3] = {a.pos[0], a.pos[1], a.pos[2] + kHalfHeight * 1.7f};
                    if (clear_line(c, me.eye, at)) m.head.look(at, sbot::Head::Critical, 0.5f, clock_);
                    o->pause();  // it stands and shoots the Smoker
                    return;
                }
            }
            if (d < 300.f && see) {
                if (foe && foe->clear) {
                    const float at[3] = {foe->pos[0], foe->pos[1], foe->pos[2] + kHalfHeight};
                    m.head.look(at, sbot::Head::Important, 0.5f, clock_);
                    if (clock_ - me.combat.fired_at < 1.f && clock_ >= me.rescuer_until) {
                        o->pause();  // it stands and shoots
                        return;
                    }
                }
                // Nothing dangerous to either of them, and the friend not hurt for 1.5 s.
                bool danger = foe && foe->now;
                const sbot::Subject him = subject(m.who);
                for (int k = 0; k < m.n && !danger; ++k)
                    if (m.known[k].from <= clock_) {
                        const sbot::Verdict v = sbot::dangerous_now(him, foe_of(c.crowd->agent(m.known[k].index)), sit_);
                        danger = v == sbot::Verdict::Yes || (v == sbot::Verdict::IfSeen && m.known[k].clear);
                    }
                if (!danger && clock_ - f.combat.hurt_at > 1.5f) m.there = true;
            }
        }
        if (m.there) m.act_at = clock_;
        if (!m.there) return;
    }
    if (m.save == sbot::Save::Revive) {  // [Bin] SurvivorReviveFriend
        if (!f.down) return finish(i, "the friend is up");
        if (held) return finish(i, "the friend was taken");
        if (f.lifted_by != sbot::kNobody && f.lifted_by != i) {
            say(i, "SurvivorBotSomeoneElseReviveFriend", ev);
            return finish(i, "someone else lifts the friend");
        }
        // [Bin] hurt before the half of it: it lets go, unless it lifts a human near death.
        if (b.help_for > 0 && b.help_for < tune_.revive_duration * 0.5f && clock_ - me.combat.hurt_at < dt * 1.5f &&
            !(f.human && who_is(m.who, c).incap_health < 50.f)) {
            say(i, "SurvivorBotAbandonedReviveDueToAttack", ev);
            return finish(i, "Attacked while reviving friend");
        }
        // v0.65.0 it looks at the friend's middle, or at the hands of one that hangs.
        float at[3] = {f.feet[0], f.feet[1], f.feet[2] + 12.f};
        if (f.hanging) lift_point(who_is(m.who, c), at);
        if (!use_at(i, at, tune_.revive_friend_distance, o, whom(m.who), f.area)) return;
        o->busy = o->crouch = true;
        if (b.help_for <= 0) {
            Event e;
            e.type = Event::ReviveStart;
            e.bot = i;
            e.target = m.who;
            memcpy(e.pos, p.mv.pos, 12);
            ev->push_back(e);
        }
        b.help_who = m.who;
        b.help_for += dt;
        if (b.help_for < tune_.revive_duration) return;
        player::Player& t = m.who < 0 ? *c.human : bots_[m.who].p;
        if (m.who < 0) player::revive(t, c.world, c.nav);
        else revive(m.who, *c.world, c.nav);
        Event e;
        e.type = Event::Revived;
        e.bot = i;
        e.target = m.who;
        memcpy(e.pos, t.mv.pos, 12);
        ev->push_back(e);
        return finish(i, nullptr);
    }
    if (m.save == sbot::Save::Dislodge) {  // [Bin] SurvivorDislodgeVictim: at the victim, shove what holds it
        if (!held || f.by_agent < 0) return finish(i, "the friend is free");
        const infected::Agent& a = c.crowd->agent(f.by_agent);
        // The Smoker is not at its victim: the shove at the victim itself breaks the tongue.
        const float* q = f.by == special::Class::Smoker ? f.feet : a.pos;
        const float at[3] = {q[0], q[1], q[2] + kHalfHeight};
        if (use_at(i, at, 75.f, o, f.by == special::Class::Smoker ? whom(m.who) : whom_infected(c.crowd->uid(f.by_agent)))) o->shove = true;
        return;
    }
    // [Bin] SurvivorDispatchEnemy: aims at the one on the friend and pulls the trigger, 8 s at most.
    if (clock_ - m.act_at > 8.f) return finish(i, "out of time");
    int agent = f.by_agent;
    if (agent < 0 && f.down && c.crowd)
        for (int k = 0; k < c.crowd->count(); ++k) {
            const infected::Agent& a = c.crowd->agent(k);
            if (a.cls == special::Class::Witch && infected::alive(&a) && a.startled && dist3(a.pos, f.feet) < 180.f) agent = k;
        }
    if (agent < 0 || me.biled) return finish(i, "nobody to shoot");
    const infected::Agent& a = c.crowd->agent(agent);
    const float at[3] = {a.pos[0], a.pos[1], a.pos[2] + kHalfHeight};
    m.head.look(at, sbot::Head::Critical, 1.5f, clock_, c.crowd->uid(agent));
    o->trigger = true;
}

void SurvivorBots::act_heal(int i, float dt, const Context& c, std::vector<Event>* ev, Order* o) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    const Survivor& me = team_[i + 1];
    const bool self = m.act == Act::HealSelf;
    const int who = self ? i : m.who;
    const Survivor& t = team_[who + 1];
    player::Player& q = who < 0 ? *c.human : bots_[who].p;
    const items::Held& kit = b.inv.slot(items::kKit);
    if (!kit.kind || kit.kind->cls != "weapon_first_aid_kit") return finish(i, "no kit");
    if (!t.here || t.down || t.by != special::Class::None) return finish(i, "cannot be healed now");
    if (t.biled || clock_ - t.combat.hurt_at < 3.f) return finish(i, self ? "Injured while healing myself" : "the friend is under attack");
    if (q.health > (self ? 75.f : 70.f)) return finish(i, "no longer needed");
    if (!self) {
        if ((who < 0 && c.human_healing) || (healing_whom(who) && b.heal_left < 0)) return finish(i, "someone else heals the friend");
        // [Bin] attacked before the half of it.
        if (b.heal_left > 2.5f && clock_ - me.combat.hurt_at < dt * 1.5f) {
            say(i, "SurvivorBotAttackedWhileHealingFriend", ev);
            return finish(i, "Attacked while healing friend");
        }
        const float at[3] = {t.feet[0], t.feet[1], t.feet[2] + 40.f};
        if (!use_at(i, at, 96.f * 0.8f, o, whom(who), t.area) && b.heal_left < 0) return;  // [Bin] player_use_radius x 0.8
        if (o->way.go) return finish(i, "the friend walked off");
    }
    o->busy = true;
    if (b.heal_left < 0) {
        b.heal_left = 5.f;  // [Bin] first_aid_kit_use_duration
        b.heal_who = self ? -3 : who;
    }
    if ((b.heal_left -= dt) >= 0) return;
    player::use_kit(q);
    b.inv.slot(items::kKit) = items::Held();
    Event e;
    e.type = Event::Healed;
    e.bot = i;
    e.target = who;
    memcpy(e.pos, q.mv.pos, 12);
    ev->push_back(e);
    finish(i, nullptr);
}

void SurvivorBots::act_give(int i, const Context& c, std::vector<Event>* ev, Order* o) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    const Survivor& t = team_[m.who + 1];
    items::Held& pills = b.inv.slot(items::kPills);
    items::Inventory* inv = m.who < 0 ? c.human_inv : &bots_[m.who].inv;
    if (!pills.kind || !inv || inv->slot(items::kPills).kind) return finish(i, "nothing to give");
    const player::Player& q = who_is(m.who, c);
    if (!t.here || t.down || t.by != special::Class::None || t.combat.in(clock_) || q.health + q.temp_health > 70.f)
        return finish(i, "no longer needed");
    const float at[3] = {t.feet[0], t.feet[1], t.feet[2] + 48.f};
    if (!use_at(i, at, 75.f, o, whom(m.who), t.area)) return;
    inv->slot(items::kPills) = pills;
    pills = items::Held();
    if (m.who < 0) {
        Event e;
        e.type = Event::GavePills;
        e.bot = i;
        memcpy(e.pos, t.feet, 12);
        ev->push_back(e);
    }
    finish(i, nullptr);
}

void SurvivorBots::act_fetch(int i, float dt, const Context& c, std::vector<Event>* ev, Order* o) {
    Bot& b = bots_[i];
    const Survivor& me = team_[i + 1];
    if (!c.pickups || !c.ents || b.fetch < 0) return finish(i, nullptr);
    const bool ammo = c.pickups->is_ammo(b.fetch);
    const items::Kind* kd = c.pickups->kind(b.fetch);
    float at[3];
    const bool box = wants_box(i, c, b.fetch);
    if (!c.pickups->position(b.fetch, *c.ents, at, true) || (!box && !wants(b, kd, ammo))) return finish(i, "gone, or no longer wanted");
    // [Bin] a friend in need, a Tank or a wound within 2 s: later, unless it is an ammo pile and
    // the bot has under 40 % left.
    const items::Held& pr = b.inv.slot(items::kPrimary);
    const int most = pr.kind ? items::ammo_max(pr.kind->ammo) : -1;
    if (!(ammo && most > 0 && static_cast<float>(pr.state.reserve) < 0.4f * static_cast<float>(most))) {
        bool need = sit_.tanks > 0 || clock_ - me.combat.hurt_at < 2.f;
        for (int s = 0; s <= count_ && !need; ++s) need = s != i + 1 && team_[s].here && (team_[s].down || team_[s].by != special::Class::None);
        if (need) return finish(i, "a more pressing matter");
    }
    b.fetch_for += dt;
    if (b.fetch_for > tune_.enforce_proximity_timeout) {
        give_up_on(b, b.fetch);
        return finish(i, "out of reach");
    }
    if (!use_at(i, at, 75.f, o)) return;
    // v0.66.0 [Bin] (server.dll 0x1029dda0) what is in a cabinet: the bot opens it as it takes it.
    const int cab = c.pickups->cabinet(b.fetch);
    if (cab >= 0 && !c.ents->cabinet_open(cab)) c.ents->use_entity(cab, me.feet);
    if (box) {  // v1.1.0
        items::Held& g = b.inv.slot(items::kPrimary);
        const items::Kind* gk = g.kind;
        if (g.state.clip < 0) g.state.clip = weapon::clip_cap(g.state, gk->gun);
        weapon::take_upgrade(&g.state, c.pickups->box_type(b.fetch), gk->gun.clip_size, items::ammo_max(gk->ammo), gk->cls == "weapon_rifle_m60");
        c.pickups->box_used(b.fetch, i + 1);
        b.reload_left = -1;
        Event e;
        e.type = Event::Took;
        e.bot = i;
        e.sound = "Player.AwardUpgrade";
        memcpy(e.pos, at, 12);
        ev->push_back(e);
    } else if (c.pickups->take(b.fetch, b.inv, *c.ents, c.data_dir, c.filter)) {
        items::Held& g = gun(b);
        if (g.kind && g.state.clip < 0) g.state.clip = weapon::clip_cap(g.state, g.kind->gun);
        b.reload_left = -1;
        Event e;
        e.type = Event::Took;
        e.bot = i;
        e.kind = ammo ? nullptr : kd;
        memcpy(e.pos, at, 12);
        ev->push_back(e);
    }
    finish(i, nullptr);
}

// ---- v1.1.0 a team of nothing but bots, and the map's buttons ----

namespace {
constexpr float kNoWayFor = 8.f, kAgainAfter = 45.f, kTeamAt = 350.f, kWaitForTeam = 20.f, kPressFrom = 75.f, kFurther = 60.f, kNear = 3500.f;
}

// [Ours] Where a team of bots goes while there is no way to the map's end (a lift that waits for its button, a door the map
// opens later): the last place along the main route that can be reached. The way's own answer, the reachable place nearest
// to the end as the crow flies, was a room 5000 units below it.
int SurvivorBots::as_far_as(int i, const Context& c) {
    Bot& b = bots_[i];
    const int here = team_[i + 1].area;
    if (here < 0) return b.far_end >= 0 ? b.far_end : goal_area_;
    if (clock_ < b.far_end_look) return b.far_end >= 0 ? b.far_end : goal_area_;
    b.far_end_look = clock_ + 0.5f;
    b.far_end = goal_area_;
    float at[3];
    auto can = [&](int area) {
        c.nav->middle(area, at);
        return c.nav->reachable(here, area, at, cost_of(i), navm::NavMesh::kSurvivors);
    };
    if (can(goal_area_)) return goal_area_;
    const std::vector<int>& route = c.nav->route();
    for (size_t k = route.size(); k-- > 0;)
        if (can(route[k])) return b.far_end = route[k];
    return goal_area_;
}

void SurvivorBots::press_on(int i, const Context& c) {
    if (!c.bots_only || c.stationed || c.survival || c.scavenge || c.escaping || !c.ents || !c.nav || !c.nav->ok() || clock_ < press_look_) return;
    press_look_ = clock_ + 0.5f;
    constexpr float kNone = navm::NavMesh::kNoFlow;
    float far = kNone;
    for (int s = 1; s <= count_; ++s) {
        if (!team_[s].here) continue;
        if (bots_[s - 1].mind.act == Act::Press || team_[s].down || team_[s].by != special::Class::None) return;  // somebody does, or needs help first
        if (team_[s].flow > kNone && (far <= kNone || team_[s].flow > far)) far = team_[s].flow;
    }
    if (far <= kNone) return;
    if (!c.left_safe || far_flow_ <= kNone || far > far_flow_ + kFurther) {
        far_flow_ = far, far_at_ = clock_;
        return;
    }
    if (far < far_flow_ - 1500.f) far_flow_ = far;  // another way round
    if (clock_ - far_at_ < kNoWayFor || sit_.tanks > 0) return;
    static std::vector<ent::System::Press> all;
    all.clear();
    c.ents->list_presses(&all);
    const Survivor& me = team_[i + 1];
    int pick = -1;
    float best = kNear;
    for (size_t k = 0; k < all.size(); ++k) {
        bool again = false;
        for (const Tried& t : tried_) again = again || (t.entity == all[k].entity && clock_ - t.at < kAgainAfter);
        const int area = again ? -1 : c.nav->nearest_area(all[k].at, 160.f);
        if (area < 0) continue;
        const float f = c.nav->flow(area), off = f > kNone ? fabsf(f - far) : dist3(me.feet, all[k].at);
        if (off >= best || !c.nav->reachable(me.area, area, all[k].at, cost_of(i), navm::NavMesh::kSurvivors)) continue;
        best = off, pick = static_cast<int>(k);
    }
    if (pick < 0) return;
    Bot& b = bots_[i];
    begin(i, Act::Press, sbot::kNobody, nullptr);
    b.button = all[static_cast<size_t>(pick)].entity;
    memcpy(b.button_at, all[static_cast<size_t>(pick)].at, sizeof b.button_at);
    b.button_for = -1;
    b.button_held = false;
    int slot = 0;
    for (int k = 1; k < 12; ++k)
        if (tried_[k].at < tried_[slot].at) slot = k;
    for (int k = 0; k < 12; ++k)
        if (tried_[k].entity == b.button) slot = k;
    tried_[slot] = {b.button, clock_};
    LOGI("bots: the team gets no further than flow %.0f: %s goes to the button %d", far, b.name, b.button);
}

void SurvivorBots::act_press(int i, const Context& c, Order* o) {
    Bot& b = bots_[i];
    const Survivor& me = team_[i + 1];
    auto over = [&](const char* why) {
        for (Tried& t : tried_)
            if (t.entity == b.button) t.at = clock_;
        far_at_ = clock_;
        b.button = -1;
        b.button_held = false;
        finish(i, why);
    };
    if (!c.ents || !c.bots_only || b.button < 0) return over("not its business");
    for (int s = 1; s <= count_; ++s)
        if (s != i + 1 && team_[s].here && (team_[s].down || team_[s].by != special::Class::None)) return over("a more pressing matter");
    if (b.button_held) {
        if (c.ents->held_button(ent::mate_entity(i), nullptr) != b.button) return over("done with the button");
        b.mind.head.look(b.button_at, sbot::Head::Mandatory, 1.f, clock_);
        return;
    }
    if (clock_ - b.mind.act_at > 60.f) return over("out of reach");
    if (!use_at(i, b.button_at, kPressFrom, o)) return;
    if (b.button_for < 0) b.button_for = clock_;
    // For the others, as a lift leaves without them.
    for (int s = 1; s <= count_; ++s)
        if (s != i + 1 && team_[s].here && !team_[s].down && dist3(team_[s].feet, me.feet) > kTeamAt && clock_ - b.button_for < kWaitForTeam) return;
    std::vector<ent::System::Press> now;
    c.ents->list_presses(&now);
    bool there = false, timed = false;
    for (const ent::System::Press& p : now)
        if (p.entity == b.button) there = true, timed = p.timed;
    if (!there || !c.ents->use_entity(b.button, me.feet, ent::mate_entity(i))) return over("no longer to be pressed");
    LOGI("bots: %s presses the button %d", b.name, b.button);
    if (timed) b.button_held = true;
    else over(nullptr);
}

// ---- v1.0.6 a friend in a rescue closet ----

bool SurvivorBots::gets_to(int s, const Context::Trapped& t, const Context& c) {
    if (t.area < 0 || team_[s].area < 0 || !c.nav || !c.nav->ok()) return false;
    return c.nav->reachable(team_[s].area, t.area, t.at, cost_of(s > 0 ? s - 1 : 0), navm::NavMesh::kSurvivors);
}

// [Bin] 0x1039bb09: of the survivors who can get there the one nearest to the place, as the crow flies, goes.
bool SurvivorBots::to_closet(int i, const Context& c, std::vector<Event>* ev) {
    for (int k = 0; k < c.trapped_count; ++k) {
        const Context::Trapped& t = c.trapped[k];
        bool no_way[kMax + 1] = {};
        int first = -1;
        while (true) {
            first = -1;
            float near = 0;
            for (int s = 0; s <= count_; ++s) {
                if (!team_[s].here || no_way[s]) continue;
                const float d = dist3(team_[s].feet, t.at);
                if (first < 0 || d < near) near = d, first = s;
            }
            if (first < 0 || gets_to(first, t, c)) break;
            no_way[first] = true;
        }
        if (first != i + 1) continue;
        begin(i, Act::Closet, t.who, nullptr);
        bots_[i].mind.way_check = clock_ + between(&bots_[i].rng, 1.f, 2.f);
        say(i, "SurvivorBotMoveToRescueFriendFromCloset", ev);
        ev->back().subject = t.who;
        return true;
    }
    return false;
}

// [Bin] SurvivorRescueBarricadedFriend (0x103ad1f0, 0x103ad270, 0x103b2750): it walks to the place until the friend is
// free, and opens the doors on its way as any. Not with a danger close by, nor when the way is gone.
void SurvivorBots::act_closet(int i, const Context& c, Order* o) {
    Mind& m = bots_[i].mind;
    const Context::Trapped* t = nullptr;
    for (int k = 0; k < c.trapped_count; ++k)
        if (c.trapped[k].who == m.who) t = &c.trapped[k];
    if (!t) return finish(i, "no longer needed");
    if (m.primary >= 0 && m.known[m.primary].now) return finish(i, "a danger close by");
    if (clock_ >= m.way_check) {
        m.way_check = clock_ + between(&bots_[i].rng, 1.f, 2.f);
        if (!gets_to(i + 1, *t, c)) return finish(i, "out of reach");
    }
    o->go_to(t->at, 0, t->area);
}

// [Bin] SurvivorAmbushBoomer: up to a Boomer close by that is not vomiting, and a shove.
void SurvivorBots::act_ambush(int i, const Context& c, Order* o) {
    Mind& m = bots_[i].mind;
    const Known* r = m.find(m.prey);
    if (!r || r->index < 0) return finish(i, "the Boomer is gone");
    const infected::Agent& a = c.crowd->agent(r->index);
    if (foe_of(a).busy || foe_of(a).fragile || r->dist > 240.f || clock_ - m.act_at > 5.f) return finish(i, "no longer an ambush");
    const float at[3] = {a.pos[0], a.pos[1], a.pos[2] + kHalfHeight};
    if (!use_at(i, at, 75.f, o, whom_infected(r->uid))) return;
    o->shove = true;
    finish(i, nullptr);
}

// ---- fire and spit ----

// [Bin] SurvivorEscapeFlames / SurvivorEscapeSpit: to the nearest nav area that does not hurt,
// within 1000 units of walking, chosen anew every second; there it waits 3 s (fire) or 6 s
// (spit) before it goes on with what it did.
bool SurvivorBots::escape(int i, const Context& c, Order* o) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    const Survivor& me = team_[i + 1];
    // v0.66.2 where a fire or the acid reaches somebody standing at `at`.
    auto in_it = [&](const float at[3], float pad) {
        const float r = 16.f + pad, mn[3] = {at[0] - r, at[1] - r, at[2]}, mx[3] = {at[0] + r, at[1] + r, at[2] + 72.f};
        for (int k = 0; k < c.fire_count; ++k)
            if (c.fires[k].touches(mn, mx)) return 1;
        return c.crowd && !c.stationed && c.crowd->near_acid(at, pad) ? 2 : 0;
    };
    const int hurts = in_it(me.feet, 0.f);
    if (hurts) b.burnt_at = clock_;  // v0.66.3
    if (hurts && m.flee == 0) {
        m.flee = hurts;
        m.flee_next = 0;
        LOGI("bots: %s starts %s", b.name, act_name(hurts == 1 ? Act::Flames : Act::Spit));
        b.heal_left = -1;
        b.help_for = 0;
    }
    if (m.flee == 0) return false;
    if (hurts) {
        m.flee_until = clock_ + (m.flee == 1 ? 3.f : 6.f);
        if (clock_ >= m.flee_next) {
            m.flee_next = clock_ + 1.f;
            m.flee_ok = c.nav && c.nav->ok() &&
                        sbot::nearest_area(*c.nav, me.feet, 1000.f, kClimb, [&](int a) {
                            const vnavfmt::VnavArea& r = c.nav->area(a);
                            const float at[3] = {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f, 0};
                            const float p[3] = {at[0], at[1], c.nav->height(a, at[0], at[1])};
                            return in_it(p, 24.f) == 0;
                        }, m.flee_to);
        }
        if (m.flee_ok) {
            o->go_to(m.flee_to);
        } else {  // nowhere: back out of it
            float f[3];
            m.head.forward(f);
            const float back[3] = {me.feet[0] - f[0] * 100.f, me.feet[1] - f[1] * 100.f, me.feet[2]};
            o->go_to(back);
        }
        return true;
    }
    if (clock_ >= m.flee_until) {
        m.flee = 0;
        return false;
    }
    return true;  // it waits where it is
}

// ---- looking, aiming, firing, shoving ----

// [Bin] its idle looks: every 3 to 5 s, a third of the time at a random teammate seen a moment
// ago, else at a point 300 units off to one side, if the way there is clear.
void SurvivorBots::look_around(int i, const Context& c) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    const Survivor& me = team_[i + 1];
    if (clock_ < b.look_next) return;
    b.look_next = clock_ + between(&b.rng, 3.f, 5.f);
    const float stay = b.look_next - clock_;
    if (frand(&b.rng) < 0.33f) {
        int seen[kMax + 1], n = 0;
        for (int s = 0; s <= count_; ++s)
            if (s != i + 1 && team_[s].here && clear_line(c, me.eye, team_[s].eye)) seen[n++] = s;
        if (n) {
            const int s = seen[static_cast<int>(frand(&b.rng) * 0.999f * static_cast<float>(n))];
            m.head.look(team_[s].eye, sbot::Head::Boring, stay, clock_, kTeammate | static_cast<uint32_t>(s));
            return;
        }
    }
    float f[3];
    m.head.forward(f);
    const float l = fmaxf(hypotf(f[0], f[1]), 1e-3f), x = f[0] / l, y = f[1] / l;
    const float side = between(&b.rng, 0.5f, 2.f) * (frand(&b.rng) < 0.5f ? 1.f : -1.f), up = between(&b.rng, -0.5f, 0.5f);
    float d[3] = {x - y * side, y + x * side, up};
    const float dl = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    const float at[3] = {me.eye[0] + d[0] / dl * 300.f, me.eye[1] + d[1] / dl * 300.f, me.eye[2] + d[2] / dl * 300.f};
    if (clear_line(c, me.eye, at)) m.head.look(at, sbot::Head::Boring, stay, clock_);
}

// [Bin] SurvivorAttack: which gun, where to aim, whether to shoot and whether to shove.
// [Bin] "Aiming at selected target": 3 s, more pressing when it is dangerous now. v0.67.0 The behaviour that fights
// (SurvivorAttack) lies inside the one the bot follows and thinks before it ([SDK] Action::InvokeUpdate), so where
// both look with the same priority that one has the last word: at the door it shuts, at the place it strolls to.
// Before, the infected had it, and a bot stood pushing at an open door for 5 s because it never looked at it.
void SurvivorBots::aim(int i, const Context& c) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    if (m.target < 0 || !c.crowd || b.p.mv.ladder >= 0) return;
    if (team_[i + 1].biled && !c.stationed && c.crowd->tuning().sp.bile_time - c.crowd->bile_left(i) < c.blind) return;  // blind (below)
    const Known& t = m.known[m.target];
    float at[3];
    aim_point(*c.crowd, c.crowd->agent(t.index), at);
    m.head.look(at, t.now ? sbot::Head::Important : sbot::Head::Interesting, 3.f, clock_, t.uid);
}

void SurvivorBots::fight(int i, const Context& c, std::vector<Event>* ev, Order* o) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    const Survivor& me = team_[i + 1];
    const bool down = me.down;
    if (b.p.mv.ladder >= 0) return;
    // [Bin] sb_vomit_blind_time: for 5 s after a Boomer's bile it cannot see: it shoves about it.
    if (me.biled && !c.stationed && c.crowd && c.crowd->tuning().sp.bile_time - c.crowd->bile_left(i) < c.blind) {
        if (clock_ >= m.shove_free) {
            m.shove_free = clock_ + between(&b.rng, 0.5f, 1.f);
            o->shove = !down;
            look_around(i, c);
        }
        return;
    }
    const Known* t = m.target >= 0 ? &m.known[m.target] : nullptr;
    const infected::Agent* a = t ? &c.crowd->agent(t->index) : nullptr;
    const sbot::Foe f = a ? foe_of(*a) : sbot::Foe();
    float at[3] = {0, 0, 0};
    float range = 0;
    if (a) {
        aim_point(*c.crowd, *a, at);
        range = dist3(me.eye, at);
    }
    // The gun in hand.
    const items::Held& pr = b.inv.slot(items::kPrimary);
    const bool ammo = pr.kind && pr.kind->gun_like() && (pr.state.clip != 0 || pr.state.reserve != 0);
    const items::Kind* side = b.inv.slot(items::kSecondary).kind;
    const sbot::Hand hand = sbot::best_gun(gun_type(pr.kind), ammo, side != nullptr, !m.pistol, b.reload_left >= 0,
                                           a != nullptr, a ? a->cls : special::Class::None, t ? t->dist : 0.f, side && side->blade(), c.event);
    const bool pistol = hand == sbot::Hand::Pistol || (hand == sbot::Hand::Keep && m.pistol);
    if (pistol != m.pistol && !down) {
        m.pistol = pistol;
        b.reload_left = -1;
        b.shells = 0;
        const items::Held& drawn = gun(b);
        b.next_shot = fmaxf(b.next_shot, clock_ + (drawn.kind ? drawn.kind->gun.deploy : 0.5f));  // [Data] DeployDuration
    }
    if (!a) return;
    const uint32_t uid = t->uid;
    if (o->busy || c.hold) return;
    const bool blade = !down && gun(b).kind && gun(b).kind->blade();
    // v1.0.6 [Bin] 0x103b5ebb: ... its legs take it there (SurvivorLegsApproach) for as long as it has someone to fight.
    if (blade && c.approach && m.act == Act::None && b.leaving != 1 && b.closing < 0) o->go_to(a->pos, whom_infected(uid));
    if (!m.worth && !o->trigger) return;
    // [Bin] a Boomer close by that is neither vomiting nor reeling is ambushed.
    if (a->cls == special::Class::Boomer && !f.busy && !f.fragile && t->dist < 160.f && m.act == Act::None && !down && !blade) {
        begin(i, Act::Ambush, sbot::kNobody, nullptr);
        m.prey = uid;
    }
    float fwd[3];
    m.head.forward(fwd);
    const bool in_view = dot_to(me.eye, fwd, at) > cosf(sbot::kFieldOfView * 0.5f * kDeg);
    const float hull = fmaxf(0.f, dist2(me.feet, a->pos) - 16.f - (c.crowd->tuning().hull_radius + 3.f));
    if (!down && in_view && hull <= sbot::kShoveRange && fabsf(a->pos[2] - me.feet[2]) < 72.f && clock_ >= m.roll_next) {
        m.roll_next = clock_ + 0.1f;  // [Ours] the chance is drawn ten times a second at any frame rate
        if (sbot::want_shove(f, clock_ >= m.shove_free, b.reload_left >= 0, frand(&b.rng) * 100.f)) {
            if (blade && a->cls != special::Class::Boomer) o->trigger = true;  // v1.0.6 [Bin] 0x103b6341 a blow with it instead
            else o->shove = true;
            m.head.look(at, sbot::Head::Critical, 0.5f, clock_, uid);
            m.shove_free = clock_ + between(&b.rng, 1.f, 2.f);
            if (clock_ - me.combat.hurt_at < 1.f && m.enemies > 3 && m.near > 3 && clock_ >= m.cry_next) {
                m.cry_next = clock_ + 5.f;  // [Ours] the concept's own rules pace it in the game
                say(i, "SurvivorBotHelpOverwhelmed", ev);
            }
        }
    }
    // [Bin] SurvivorAttack::FireWeapon.
    if (b.hide_gun || o->trigger) return;
    if (a->cls == special::Class::Witch && f.mood != sbot::Foe::Angry) return;
    if (a->cls != special::Class::Witch && sit_.witches > 0)  // not beside a Witch who is not after them
        for (int k = 0; k < c.crowd->count(); ++k) {
            const infected::Agent& w = c.crowd->agent(k);
            if (w.cls == special::Class::Witch && infected::alive(&w) && !w.startled && dist3(w.pos, me.feet) < 96.f) return;
        }
    if (blade && range > sbot::kBladeReach) return;  // v1.0.6
    const bool point_blank = range < 150.f && in_view;
    if (!point_blank) {
        if (!m.head.on_target() || m.head.steady_for(clock_) < sbot::steady_time(range)) return;
        if (dot_to(me.eye, fwd, at) < cosf(atan2f(c.crowd->tuning().hull_radius + 3.f, range))) return;
    }
    if (!down) {
        // [Bin] not towards a car with an alarm within 825 of it that it could see.
        float car[3];
        if (c.ents && c.ents->alarm_car_ahead(me.eye, fwd, 825.f, gun_type(gun(b).kind) == sbot::GunType::Shotgun ? 0.5f : 0.8f, car)) {
            const float zero[3] = {0, 0, 0};
            coll::Trace tr;
            c.world->trace(me.eye, car, zero, zero, kMaskLos, &tr);
            if (tr.fraction * dist3(me.eye, car) > dist3(me.eye, car) - 128.f) return;  // [Ours] the car itself may be what stops the line
        }
        // Not at a Boomer that would burst over a teammate.
        if (!me.biled)
            for (int k = 0; k < m.n; ++k) {
                const Known& r = m.known[k];
                const infected::Agent& q = c.crowd->agent(r.index);
                if (r.from > clock_ || q.cls != special::Class::Boomer || !r.clear) continue;
                const float mid[3] = {q.pos[0], q.pos[1], q.pos[2] + kHalfHeight};
                if (dot_to(me.eye, fwd, mid) < 0.98f) continue;
                for (int s = 0; s <= count_; ++s)
                    if (team_[s].here && dist3(team_[s].feet, q.pos) < 220.f) return;
            }
    }
    if (!t->clear) return;
    o->trigger = true;
}

// ---- the first saferoom, the last one, doors ----

bool SurvivorBots::in_end_room(const Context& c, int area) const {
    if (!c.nav || !c.nav->ok() || area < 0) return false;
    const uint32_t f = c.nav->spawn_attr(area);
    return (f & navm::kNavCheckpoint) && !(f & navm::kNavPlayerStart);
}

// [Bin] SurvivorCheckpointLeaving (0x103b3760): until anyone leaves the starting safe area the bots walk about in
// it. Its own legs lie on top of the ordinary ones meanwhile (pushed when it begins, 0x103b3640, taken off when it
// ends, 0x103b3d50): nothing keeps them close to a human, and nothing calls them back.
void SurvivorBots::start_room(int i, const Context& c, Order* o) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    const Survivor& me = team_[i + 1];
    o->walk = true;
    if (!c.nav || !c.nav->ok()) return;
    // The closest teammate within 50 and in view: it stands, and waits 1 to 3 s more.
    int near = -1;
    float nd = 50.f;
    for (int s = 0; s <= count_; ++s) {
        if (s == i + 1 || !team_[s].here) continue;
        const float d = dist3(team_[s].feet, me.feet);
        if (d < nd) nd = d, near = s;
    }
    float f[3];
    m.head.forward(f);
    if (near >= 0 && dot_to(me.feet, f, team_[near].feet) > 0.5f) {
        b.room_turn = b.room_walk = false;
        b.room_next = clock_ + between(&b.rng, 1.f, 3.f);
        return;
    }
    if (b.room_walk) {
        if (!b.room_turn && dist3(b.room_goal, me.feet) < 20.f) b.room_walk = false;
        else o->go_to(b.room_goal), o->stuck = Order::PutOn;  // [Bin] 0x103b8fe0
    }
    if (!b.room_turn) {
        if (clock_ < b.room_next || me.area < 0) return;
        // A random neighbour of its area on a random side: in the saferoom, without a door, and at
        // about the same height (half a step).
        const vnavfmt::VnavArea& ar = c.nav->area(me.area);
        const uint32_t side = static_cast<uint32_t>(frand(&b.rng) * 3.999f);
        int next[16], n = 0;
        const vnavfmt::VnavConnection* links = c.nav->links(me.area);
        for (uint32_t k = 0; k < ar.conn_count && n < 16; ++k)
            if (links[k].dir == side) next[n++] = static_cast<int>(links[k].area);
        if (!n) return;
        const int a = next[static_cast<int>(frand(&b.rng) * 0.999f * static_cast<float>(n))];
        const vnavfmt::VnavArea& r = c.nav->area(a);
        if (!(c.nav->spawn_attr(a) & navm::kNavCheckpoint) || c.nav->blocked(a, navm::NavMesh::kSurvivors)) return;
        if (c.ents && c.ents->door_in(r.x0, r.y0, r.x1, r.y1, c.nav->height(a, (r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f)) >= 0) return;
        const float ex = fminf(fmaxf(me.feet[0], r.x0), r.x1), ey = fminf(fmaxf(me.feet[1], r.y0), r.y1);
        if (c.nav->height(a, ex, ey) - c.nav->height(me.area, ex, ey) > b.p.mp.step_height * 0.5f) return;
        b.room_goal[0] = between(&b.rng, r.x0, r.x1);
        b.room_goal[1] = between(&b.rng, r.y0, r.y1);
        b.room_goal[2] = c.nav->height(a, b.room_goal[0], b.room_goal[1]);
        b.room_turn = true;
    }
    // It looks there first, then walks.
    const float at[3] = {b.room_goal[0], b.room_goal[1], me.eye[2]};
    m.head.look(at, sbot::Head::Interesting, 1.f, clock_);
    if (!m.head.on_target()) return;
    b.room_turn = false;
    b.room_walk = true;
    b.room_next = clock_ + between(&b.rng, 3.f, 20.f);
    o->go_to(b.room_goal);
    o->stuck = Order::PutOn;
}

// [Bin] SurvivorCheckpointReached: true while the bot is in the end saferoom and stays there.
bool SurvivorBots::end_room(int i, const Context& c, std::vector<Event>* ev, Order* o) {
    Bot& b = bots_[i];
    const Survivor& me = team_[i + 1];
    bool inside = exit_area_ >= 0 && in_end_room(c, me.area);
    if (inside) {
        // It goes back out while a human is outside and a Tank is alive, or someone is held or
        // covered in bile.
        bool humans_in = true, trouble = sit_.tanks > 0;
        for (int s = 0; s <= count_; ++s) {
            const Survivor& t = team_[s];
            if (!t.here) continue;
            if (t.human && !(t.area >= 0 && (c.nav->spawn_attr(t.area) & navm::kNavCheckpoint))) humans_in = false;
            trouble = trouble || t.by != special::Class::None || t.biled;
        }
        inside = humans_in || !trouble;
    }
    if (!inside) {
        b.room_walk = false;
        b.room_next = 0;
        return false;
    }
    if (b.room_next == 0) {  // just come in
        say(i, "SurvivorBotReachedCheckpoint", ev);
        b.door_next = clock_ + 2.f;  // sb_close_checkpoint_door_interval
    }
    if (clock_ >= b.room_next) {
        b.room_next = clock_ + between(&b.rng, 1.f, 2.f);
        float at[3];
        const int door = c.ents ? c.ents->open_checkpoint_door(exit_pos_, 2000.f, at) : -1;
        if (door >= 0) {
            c.ents->position(door, at);
            if (clock_ >= b.door_next) {
                // Shut only when no human is on their feet, everyone living is in the room, and
                // this bot is the nearest one to the door that is not lifting anyone.
                b.door_next = clock_ + 2.f;
                bool all_in = true, standing = false;
                int nearest = -1;
                float nd = kNever;
                for (int s = 0; s <= count_; ++s) {
                    const Survivor& t = team_[s];
                    if (!t.here) continue;
                    if (!in_end_room(c, t.area)) all_in = false;
                    if (t.human) {
                        standing = standing || !t.down;
                        continue;
                    }
                    if (bots_[s - 1].help_who != -2) continue;
                    const float d = dist3(t.feet, at);
                    if (d < nd) nd = d, nearest = s - 1;
                }
                if (all_in && !standing && nearest == i) {
                    say(i, "SurvivorBotMovingToCloseCheckpointDoor", ev);
                    b.mind.head.look(at, sbot::Head::Critical, 5.f, clock_);
                    b.closing = door;
                    b.closing_room = true;
                    b.closing_until = kNever;
                    return true;
                }
            }
            // Within 150 of the open door it walks to a random point of the area farthest from it.
            b.room_walk = false;
            if (dist3(me.feet, at) < 150.f) {
                int best = -1;
                float bd = 0;
                for (uint32_t a = 0; a < c.nav->area_count(); ++a) {
                    if (!in_end_room(c, static_cast<int>(a))) continue;
                    const vnavfmt::VnavArea& r = c.nav->area(static_cast<int>(a));
                    const float mid[3] = {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f, at[2]};
                    const float d = dist3(mid, at);
                    if (d > bd && d < 2000.f) bd = d, best = static_cast<int>(a);
                }
                if (best >= 0) {
                    const vnavfmt::VnavArea& r = c.nav->area(best);
                    b.room_goal[0] = between(&b.rng, r.x0, r.x1);
                    b.room_goal[1] = between(&b.rng, r.y0, r.y1);
                    b.room_goal[2] = c.nav->height(best, b.room_goal[0], b.room_goal[1]);
                    b.room_walk = true;
                }
            }
        }
    }
    if (b.room_walk && dist2(b.room_goal, me.feet) < 24.f) b.room_walk = false;
    if (b.room_walk) o->go_to(b.room_goal);
    return true;
}

// [Bin] shutting a door: SurvivorCloseDoor behind the team (within 200 it looks at it, within 100 and
// facing it uses it, 5 s at most), and SurvivorUseObject on the end room's (75 units).
bool SurvivorBots::close_door(int i, const Context& c, std::vector<Event>* ev, Order* o) {
    Bot& b = bots_[i];
    if (b.closing < 0) return false;
    const Survivor& me = team_[i + 1];
    if (!c.ents || !c.ents->door_open(b.closing) || clock_ > b.closing_until) {
        b.closing = -1;
        return false;
    }
    float at[3];
    c.ents->position(b.closing, at);
    bool use;
    if (b.closing_room) {
        use = use_at(i, at, 75.f, o);
        o->stuck = Order::GiveUp;
    } else {
        const float d = dist3(me.feet, at);
        o->go_to(at);
        if (d < 200.f) b.mind.head.look(at, sbot::Head::Interesting, 1.f, clock_);
        float f[3];
        b.mind.head.forward(f);
        use = d < 100.f && dot_to(me.eye, f, at) > 0.7f;
    }
    if (!use) return true;
    Event e;
    e.type = Event::CloseDoor;
    e.bot = i;
    e.target = b.closing;
    memcpy(e.pos, me.feet, 12);
    ev->push_back(e);
    if (!b.closing_room) say(i, "SurvivorBotClosingDoorBehindUs", ev);
    LOGI("bots: %s shuts %s", b.name, b.closing_room ? "the saferoom's door" : "the door behind the team");
    b.closing = -1;
    return true;
}

// ---- the legs (game/survivor_legs) ----

void SurvivorBots::move_legs(int i, const Context& c, std::vector<Event>* ev, Order* o) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    player::Player& p = b.p;
    const Survivor& me = team_[i + 1];
    const bool nav = c.nav && c.nav->ok();
    sbot::LegsSense s;
    s.now = clock_;
    memcpy(s.self_pos, me.feet, sizeof s.self_pos);
    s.self = i + 1;  // (its mates go by their place in team_ here)
    s.character = b.character;
    s.down = p.life != player::Life::Alive;
    s.in_combat = me.fighting(clock_);
    s.free = free_to_help(i);
    // [Bin] SurvivorIntention::ShouldHurry (0x1039e370).
    s.hurries = c.escaping || sit_.tanks > 0 || c.panic || near_exit_ || clock_ < me.rescuer_until || c.hurry;
    s.fired_ago = clock_ - me.combat.fired_at;
    s.flow = me.flow;
    s.platform = me.platform;
    s.off_ground = !p.mv.on_ground || p.mv.ladder >= 0;  // v0.66.1
    s.on_ladder = p.mv.ladder >= 0;
    // Teammates in sight, looked for five times a second ([Ours] the period).
    if (clock_ >= b.mate_look) {
        b.mate_look = clock_ + 0.2f;
        b.mates_seen = 0;
        for (int k = 0; k <= count_; ++k)
            if (k != i + 1 && team_[k].here && clear_line(c, me.eye, team_[k].eye)) b.mates_seen = static_cast<uint8_t>(b.mates_seen | 1u << k);
        if (b.mates_seen) b.seen_mate_at = clock_;
    }
    s.teammate_seen_ago = clock_ - b.seen_mate_at;
    // [Bin] 0x103a6100: who is farthest on, by the way's flow and then by character; the leader is the first human
    // if no bot is ahead of them, else the first bot.
    auto lead_of = [&](int k) { return (team_[k].flow > 0 ? team_[k].flow : 1.f) + static_cast<float>(k ? bots_[k - 1].character : c.human_character); };
    float first_human = -1.f, first_bot = lead_of(i + 1), nearest = kNever;
    int lead_bot = -1;
    for (int k = 0; k <= count_; ++k) {
        const Survivor& t = team_[k];
        if (k == i + 1 || !t.here || s.mates == sbot::LegsSense::kMates) continue;
        sbot::LegsMate& q = s.mate[s.mates];
        q.id = k;
        q.human = t.human;
        q.down = t.down;
        memcpy(q.pos, t.feet, sizeof q.pos);
        q.dist = dist3(me.feet, t.feet);
        q.flow = t.flow;
        q.area = t.area;
        q.in_combat = t.fighting(clock_);
        q.strained = clock_ - t.combat.fired_at < 2.f || clock_ - t.combat.hurt_at < 2.f;
        q.in_sight = (b.mates_seen >> k) & 1u;
        q.platform = t.platform;
        const float lead = lead_of(k);
        if (t.human) {
            if (lead > first_human) first_human = lead, s.lead_human = s.mates;
            if (q.dist < nearest) nearest = q.dist, s.human = s.mates;
            s.human_in_room = s.human_in_room || (nav && t.area >= 0 && (c.nav->spawn_attr(t.area) & navm::kNavCheckpoint));
            // [Bin] 0x1038ca30
            if (nav && ((t.area >= 0 && (c.nav->spawn_attr(t.area) & navm::kNavRescueVehicle)) || (rescue_area_ >= 0 && dist3(t.feet, rescue_pos_) < 480.f)))
                ++s.humans_at_vehicle;
        } else if (lead > first_bot) {
            first_bot = lead, lead_bot = s.mates;
        }
        ++s.mates;
    }
    s.leader = s.lead_human >= 0 && first_human >= first_bot ? s.lead_human : lead_bot;
    struct Reach {
        SurvivorBots* bots;
        const Context* c;
        int i;
    } reach = {this, &c, i};
    s.reach = [](void* ctx, int id) {
        const Reach* r = static_cast<Reach*>(ctx);
        return r->bots->can_reach(r->i, id - 1, *r->c);
    };
    s.reach_ctx = &reach;
    s.begun = s.left_start = c.left_safe;
    s.near_exit = near_exit_;
    s.scavenge = c.scavenge;
    s.versus = c.versus;
    s.bots_only = c.bots_only;  // v1.1.0
    s.tank = sit_.tanks > 0;
    s.escorting = s.lead_human >= 0 && (c.event || c.versus);
    s.vehicle_comes = c.vehicle_comes;
    s.escaping = c.escaping;
    if (nav && goal_area_ >= 0) {
        s.goal = true;
        s.goal_area = goal_area_;
        memcpy(s.goal_pos, goal_pos_, sizeof s.goal_pos);
        if (c.bots_only && !c.escaping) {
            const int to = as_far_as(i, c);
            if (to != goal_area_ && to >= 0) s.goal_area = to, c.nav->middle(to, s.goal_pos);
        }
    }
    if (nav && rescue_area_ >= 0) {
        s.rescue = true;
        s.in_rescue = me.area == rescue_area_;
        s.rescue_area = rescue_area_;
        memcpy(s.rescue_pos, rescue_pos_, sizeof s.rescue_pos);
        s.meet_area = meet_area_ >= 0 ? meet_area_ : rescue_area_;
        memcpy(s.meet_pos, meet_area_ >= 0 ? meet_pos_ : rescue_pos_, sizeof s.meet_pos);
    }
    if (m.primary >= 0) {
        const Known& r = m.known[m.primary];
        const sbot::Foe f = foe_of(c.crowd->agent(r.index));
        s.threat = true;
        s.threat_id = static_cast<int>(r.uid);
        memcpy(s.threat_pos, r.pos, sizeof s.threat_pos);
        s.threat_dist = r.dist;
        s.threat_visible = r.clear;
        s.threat_unseen = clock_ - r.seen;
        s.threat_dangerous = r.now;
        s.threat_common = f.cls == special::Class::None;
        s.threat_calm_witch = f.cls == special::Class::Witch && f.mood != sbot::Foe::Angry;
        float ahead[3];
        m.head.forward(ahead);
        const float mid[3] = {r.pos[0], r.pos[1], r.pos[2] + kHalfHeight};
        s.danger_range = sbot::danger_range(f, b.reload_left >= 0, m.near, tune_, r.dist, r.clear && dot_to(me.eye, ahead, mid) > cosf(sbot::kFieldOfView * 0.5f * kDeg));
    }
    if (c.pipe_bomb) {
        s.bomb = true;
        memcpy(s.bomb_pos, c.pipe_bomb, sizeof s.bomb_pos);
        s.bomb_dist = dist3(me.feet, c.pipe_bomb);
    }
    // v0.48 battle stations and orphans.
    if (nav) {
        const uint32_t arena = navm::kNavFinale | navm::kNavBattlefield;
        s.off_mesh = me.area < 0;
        s.in_battlefield = me.area >= 0 && (c.nav->spawn_attr(me.area) & arena);
        const bool stations = b.legs.current() == sbot::Legs::BattleStations;
        if (stations || (s.in_battlefield && b.station < 0)) {
            if (clock_ >= b.station_next && s.human >= 0) {
                pick_station(i, *c.nav, s.mate[s.human].pos);
                // [Bin] looked at every 0.5 to 2 s while it stands there, every 5 to 10 s on the way.
                b.station_next = clock_ + (me.area == b.station ? between(&b.rng, 0.5f, 2.f) : between(&b.rng, 5.f, 10.f));
            }
        } else {
            b.station = -1;
        }
        if (b.station >= 0) {
            s.station = true;
            s.station_area = b.station;
            c.nav->middle(b.station, s.station_pos);
            s.at_station = me.area == b.station;
            s.station_reachable = !stations || !b.feet.no_way();
        }
    }
    if (orphan_of_[i] != -2) {
        const Survivor& t = team_[orphan_of_[i] + 1];
        s.orphan = true;
        s.orphan_id = orphan_of_[i] + 1;
        s.orphan_human = t.human;
        s.orphan_for = t.alone_since < 0 ? 0.f : clock_ - t.alone_since;
        memcpy(s.orphan_pos, t.feet, sizeof s.orphan_pos);
        s.orphan_dist = dist3(me.feet, t.feet);
        s.orphan_alive = t.here;
        s.orphan_reachable = can_reach(i, orphan_of_[i], c);
        s.orphan_seen = s.orphan_dist < tune_.neighbor_range && clear_line(c, me.eye, t.eye);
    } else if (b.legs.current() == sbot::Legs::CoverOrphan) {
        s.orphan = true;  // still covering: was it reunited or did it stop being one?
        s.orphan_id = -3;
        s.orphan_still = false;
    }
    sbot::LegsOut lo;
    b.legs.update(s, tune_, &b.rng, &lo);
    if (b.legs.current() != b.legs_was) {
        LOGI("bots: %s legs %s -> %s (%s)", b.name, sbot::legs_name(b.legs_was), sbot::legs_name(b.legs.current()), lo.reason ? lo.reason : "");
        b.legs_was = b.legs.current();
    }
    say(i, lo.speak, ev);
    if (lo.move != sbot::LegsOut::Away) b.backing = false;
    if (lo.move == sbot::LegsOut::To) {
        o->go_to(lo.to, lo.whom == sbot::LegsOut::kPlace ? 0 : whom(lo.whom - 1), lo.area);
        o->way.again_lo = lo.again_lo;
        o->way.again_hi = lo.again_hi;
        o->stuck = Order::PutOn;
    } else if (lo.move == sbot::LegsOut::Away) {
        // [Bin] to the area farthest from it, chosen again once it is there or the threat has moved more than 50;
        // with nowhere to go, straight off.
        if (!b.backing || b.feet.want.arrived || b.feet.want.lost || dist3(b.backed_from, lo.to) > 50.f) {
            static navm::Path away;
            memcpy(b.backed_from, lo.to, sizeof b.backed_from);
            if (nav && sbot::retreat_path(*c.nav, me.feet, lo.to, lo.range, p.mp.step_height, kClimb, &away)) {
                memcpy(b.back_to, away.pts[away.count - 1], sizeof b.back_to);
                b.back_area = away.goal_area;
            } else {
                float dx = me.feet[0] - lo.to[0], dy = me.feet[1] - lo.to[1];
                const float l = hypotf(dx, dy);
                dx = l > 1.f ? dx / l : 1.f;
                dy = l > 1.f ? dy / l : 0.f;
                b.back_to[0] = me.feet[0] + dx * 100.f;
                b.back_to[1] = me.feet[1] + dy * 100.f;
                b.back_to[2] = me.feet[2];
                b.back_area = -1;
            }
            b.backing = true;
        }
        o->go_to(b.back_to, 0, b.back_area);
    } else {
        o->way.paused = lo.paused;
    }
    // [Bin] who looks ahead along the way (0x103bd150, 0x103bdf30, 0x103be6a0, 0x103be9c0, 0x103bef00). Every other
    // errand goes from one point to the next.
    switch (b.legs.current()) {
        case sbot::Legs::Retreat:
        case sbot::Legs::MoveOn:
        case sbot::Legs::Regroup:
        case sbot::Legs::CoverOrphan:
        case sbot::Legs::CoverFriendInCombat: o->way.ahead = tune_.path_lookahead; break;
        case sbot::Legs::StayClose:
            if (c.bots_only) o->way.ahead = tune_.path_lookahead;
            break;
        default: break;
    }
}

// [Bin] "Looking at friend who is looking at me": a human within 500 whose view is within cos 0.98 of
// the bot's eyes, seen by it, for sb_min_attention_notice_time (0.5 s): it says so and looks back for
// a second. Looked for every second, ten times a second while someone does; not in combat, nor for
// 3 s after a teammate fires.
void SurvivorBots::stared_at(int i, const Context& c, std::vector<Event>* ev) {
    Bot& b = bots_[i];
    const Survivor& me = team_[i + 1];
    if (clock_ < b.stare_next) return;
    for (int s = 0; s <= count_; ++s)
        if (team_[s].here && clock_ - team_[s].combat.fired_at < 3.5f) return;
    int who = sbot::kNobody;
    float nd = 500.f;
    for (int s = 0; s <= count_; ++s) {
        const Survivor& t = team_[s];
        if (s == i + 1 || !t.here || !t.human || t.down || t.by != special::Class::None) continue;
        const float d = dist3(t.eye, me.eye);
        if (d < nd && dot_to(t.eye, t.fwd, me.eye) > 0.98f && clear_line(c, me.eye, t.eye)) nd = d, who = s - 1;
    }
    if (who == sbot::kNobody) {
        b.stare_who = sbot::kNobody;
        b.stare_next = clock_ + 1.f;
        return;
    }
    b.stare_next = clock_ + 0.1f;
    if (who != b.stare_who) {
        b.stare_who = who;
        b.stare_since = clock_;
    } else if (clock_ - b.stare_since > tune_.notice_time) {
        say(i, me.down ? "SurvivorBotNoteHumanAttentionNeedHelp" : "SurvivorBotNoteHumanAttention", ev);
        b.mind.head.look(team_[who + 1].eye, sbot::Head::Important, 1.f, clock_, kTeammate | static_cast<uint32_t>(who + 1));
        b.stare_next = clock_ + 1.f;
    }
}

// ---- a thought ----

// [Bin] every bot thinks 10 times a second (nb_update_frequency 0.1): `dt` is the time since the last
// one. The body carries the order out until the next (think()).
void SurvivorBots::decide_all(int i, float dt, const Context& c, std::vector<Event>* ev) {
    Bot& b = bots_[i];
    Mind& m = b.mind;
    const Survivor& me = team_[i + 1];
    Order o;
    phase(kPhaseTargets);
    notice(i, c, dt);
    aim(i, c);
    phase(kPhaseGoals);
    const bool up = b.p.life == player::Life::Alive;
    // [Bin] a door it has come through, with the whole team past it, is shut 0.5 to 0.7 s later.
    if (me.area != b.last_area) {
        if (b.last_area >= 0 && c.nav && c.nav->ok() && c.ents && !c.stationed && static_cast<uint32_t>(b.last_area) < c.nav->area_count()) {
            const vnavfmt::VnavArea& r = c.nav->area(b.last_area);
            const int door = c.ents->door_in(r.x0, r.y0, r.x1, r.y1, c.nav->height(b.last_area, (r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f));
            float rear = kNever;
            for (int s = 0; s <= count_; ++s)
                if (team_[s].here) rear = fminf(rear, team_[s].flow);
            if (door >= 0 && rear >= c.nav->flow(b.last_area)) {
                b.behind = door;
                b.behind_at = clock_ + between(&b.rng, 0.5f, 0.7f);
            }
        }
        b.last_area = me.area;
    }
    if (up && !c.stationed && !escape(i, c, &o)) {
        if (b.leaving == 0) {  // [Bin] once, before anyone has left
            b.leaving = c.left_safe ? 2 : 1;
            b.calm_from = clock_ + between(&b.rng, 2.f, 4.f);
            b.room_next = 0;
        }
        if (b.leaving == 1) {
            const bool in_room = c.nav && c.nav->ok() && me.area >= 0 && (c.nav->spawn_attr(me.area) & (navm::kNavCheckpoint | navm::kNavPlayerStart));
            if (c.left_safe) say(i, "SurvivorBotLeavingCheckpoint", ev);
            if (c.left_safe || !in_room) {
                b.leaving = 2;
                b.room_walk = b.room_turn = false;
                b.room_next = 0;
            }
        }
        const bool waiting = b.leaving == 1 && clock_ < b.calm_from;
        // v0.66.3 [Bin] on a lift or a train (0x103abf70, SurvivorElevatorRide): one thought goes to getting on it, one to
        // finding that it stands still; while it moves the legs wait, and all it does is help. Whatever it is doing it
        // finishes first, and the two saferooms have their own rules.
        bool minds = true, walks = true;
        if (m.act == Act::None && b.closing < 0 && b.leaving != 1 && !(exit_area_ >= 0 && in_end_room(c, me.area))) {
            const bool on = me.platform >= 0, moves = on && c.ents && c.ents->under_way(me.platform);
            if (!b.riding && on) b.riding = true, minds = walks = false;
            else if (b.riding && moves) walks = false;
            else if (b.riding) b.riding = false, minds = false;
        }
        if (m.act == Act::None && b.closing < 0 && !waiting && minds) {
            decide(i, c, ev, !b.riding);
            if (m.act == Act::None && !b.riding && free_to_help(i)) press_on(i, c);  // v1.1.0
            // [Bin] before leaving, below 75 health and not on Expert, it heals itself.
            const items::Held& kit = b.inv.slot(items::kKit);
            if (m.act == Act::None && b.leaving == 1 && b.p.health < 75.f && c.difficulty != tune::Difficulty::Impossible && kit.kind &&
                kit.kind->cls == "weapon_first_aid_kit" && free_to_help(i))
                begin(i, Act::HealSelf, sbot::kNobody, nullptr);
        }
        switch (m.act) {
            case Act::Help: act_help(i, dt, c, ev, &o), o.stuck = Order::PutOn; break;
            case Act::HealFriend:
            case Act::HealSelf: act_heal(i, dt, c, ev, &o), o.stuck = Order::GiveUp; break;
            case Act::GivePills: act_give(i, c, ev, &o); break;
            case Act::Ambush: act_ambush(i, c, &o); break;
            case Act::Fetch: act_fetch(i, dt, c, ev, &o), o.stuck = Order::GiveUp; break;
            case Act::Closet: act_closet(i, c, &o), o.stuck = Order::GiveUp; break;
            case Act::Press: act_press(i, c, &o), o.stuck = Order::GiveUp; break;
            default: break;
        }
        if (m.act == Act::None && !waiting && !close_door(i, c, ev, &o)) {
            if (b.leaving == 1) {
                start_room(i, c, &o);
            } else if (!(c.left_safe && end_room(i, c, ev, &o))) {
                if (walks) move_legs(i, c, ev, &o);
                else o.way.paused = true;
                // [Bin] the door behind: not in combat, nor with the closest human farther than 750.
                const int h = closest_human(me.feet);
                if (me.fighting(clock_) || (h != sbot::kNobody && dist3(team_[h + 1].feet, me.feet) > 750.f)) b.behind = -1;
                if (b.behind >= 0 && clock_ >= b.behind_at) {
                    if (c.ents && c.ents->door_open(b.behind)) {
                        b.closing = b.behind;
                        b.closing_room = false;
                        b.closing_until = clock_ + 5.f;
                        say(i, "SurvivorBotMovingToCloseDoorBehindUs", ev);
                    }
                    b.behind = -1;
                }
            }
        }
    }
    fight(i, c, ev, &o);
    // Nothing else to look at.
    if (m.target < 0) {
        if (b.look_set) {  // v0.57.1
            m.head.look(b.look_at, sbot::Head::Interesting, 0.5f, clock_);
        } else {
            look_around(i, c);
        }
    }
    if (!me.fighting(clock_)) stared_at(i, c, ev);
    b.order = o;
}

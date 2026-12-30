// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rescue.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace rescue {

namespace {

float apart(const float a[3], const float b[3]) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

}  // namespace

float Cost::cost(int from, int to, const navm::NavMesh::LadderLink* ladder, float up) const {
    if (nav->mesh_attr(to) & (navm::kMeshCrouch | navm::kMeshTankOnly | navm::kMeshMobOnly)) return -1.f;
    if (ladder) return 2.f * ladder->length;
    float a[3], b[3];
    nav->middle(from, a);
    nav->middle(to, b);
    float way = apart(a, b);
    if (up > 57.f || up < -200.f) return -1.f;
    if (up > 18.f) way *= 2.f;
    else if (up < -18.f) way *= 1.f + (-up - 18.f) / 82.f;
    return way;
}

void Closets::clear() {
    spots_.clear();
    areas_.clear();
    ways_.clear();
    look_in_ = 0;
    turn_ = -1;
}

void Closets::add(int entity, const float pos[3], float yaw, navm::NavMesh* nav, const std::function<int(const float lo[3], const float hi[3])>& door_in,
                  const std::function<Door(int door)>& door) {
    Spot s;
    s.entity = entity;
    memcpy(s.pos, pos, sizeof s.pos);
    s.yaw = yaw;
    s.area = nav && nav->ok() ? nav->nearest_area(pos, kCloset) : -1;
    if (s.area >= 0 && nav->flow(s.area) < 0) s.area = -1;
    if (s.area >= 0) {
        s.finale = (nav->spawn_attr(s.area) & (navm::kNavFinale | navm::kNavBattlefield)) != 0;
        float mid[3];
        nav->middle(s.area, mid);
        nav->search_around(s.area, mid, kCloset, false, [&](int a) {
            s.areas.push_back(a);
            const vnavfmt::VnavArea& v = nav->area(a);
            const float lo[3] = {v.x0, v.y0, std::min(std::min(v.z_nw, v.z_ne), std::min(v.z_se, v.z_sw))};
            const float hi[3] = {v.x1, v.y1, std::max(std::max(v.z_nw, v.z_ne), std::max(v.z_se, v.z_sw)) + 71.f};
            const int d = door_in(lo, hi);
            if (d < 0) return true;
            if (door(d) == Door::Shut && std::find(s.doors.begin(), s.doors.end(), d) == s.doors.end()) s.doors.push_back(d);
            return false;
        });
        for (int a : s.areas) nav->set_spawn_attr(a, navm::kNavRescueCloset, true);
    }
    areas_.push_back(s.area);
    spots_.push_back(std::move(s));
}

int Closets::waiting(int who) const {
    for (size_t k = 0; k < spots_.size(); ++k)
        if (who != kNobody && spots_[k].who == who) return static_cast<int>(k);
    return -1;
}

void Closets::free(size_t spot, int by, int door, std::vector<Event>* out) {
    Spot& s = spots_[spot];
    if (s.who == kNobody) return;
    Event e;
    e.type = Event::Free;
    e.spot = static_cast<int>(spot);
    e.who = s.who;
    e.by = by;
    e.door = door;
    out->push_back(e);
    ++s.used;
    s.who = kNobody;
}

void Closets::opened(int door, int by, std::vector<Event>* out) {
    for (size_t k = 0; k < spots_.size(); ++k) {
        Spot& s = spots_[k];
        if (std::find(s.doors.begin(), s.doors.end(), door) == s.doors.end()) continue;
        if (s.who != kNobody) free(k, by, door, out);
        else if (s.used == 0) s.used = 1;
    }
}

void Closets::measure(const Scene& s, const Mate& t) {
    if (!t.here || !t.alive || t.area < 0) return;
    Cost cost;
    cost.nav = s.nav;
    ways_.emplace_back();
    Ways& w = ways_.back();
    w.area = t.area;
    memcpy(w.from, t.pos, sizeof w.from);
    if (near_) s.nav->ways_from(t.area, cost, navm::NavMesh::kSurvivors, kRange + kFurther, areas_, &w.to[0]);
    if (far_) s.nav->ways_from(t.area, cost, navm::NavMesh::kSurvivors, kFinaleRange + kFurther, areas_, &w.to[1]);
}

// [Bin] 0x102ceeb0: the way from the living survivor nearest to the place, -1: there is none. From middle to middle,
// but for the first area, where it begins at the survivor, and the last one, where it ends 18 over the place.
float Closets::way(size_t spot, bool far) const {
    const Spot& s = spots_[spot];
    if (s.area < 0) return -1.f;
    const float end[3] = {s.pos[0], s.pos[1], s.pos[2] + 18.f};
    float best = -1.f;
    for (const Ways& w : ways_) {
        if (w.to[far].empty() || w.to[far][spot].length < 0) continue;
        const navm::NavMesh::Way& t = w.to[far][spot];
        float d;
        if (t.before < 0) {
            d = apart(w.from, end);
        } else {
            float a[3], b[3];
            nav_->middle(w.area, a);
            nav_->middle(t.before, b);
            d = apart(w.from, a) + t.so_far + apart(b, end);
        }
        if (best < 0 || d < best) best = d;
    }
    return best;
}

// Everybody who lives stands in a finale's area (`any_time`), or before its event in one of a finale's or an arena's.
bool Closets::finale(const Scene& s, bool* any_time) const {
    bool in_finale = true, in_arena = !s.arena_done, lives = false;
    for (int m = 0; m < s.count; ++m) {
        const Mate& t = s.team[m];
        if (!t.here || !t.alive) continue;
        lives = true;
        const uint32_t f = t.area >= 0 ? s.nav->spawn_attr(t.area) : 0u;
        in_finale = in_finale && (f & navm::kNavFinale);
        in_arena = in_arena && (f & (navm::kNavFinale | navm::kNavBattlefield));
    }
    *any_time = in_finale;
    return lives && (in_finale || in_arena);
}

int Closets::dead(const Scene& s, bool finale, bool any_time) const {
    int best = kNobody;
    for (int m = 0; m < s.count; ++m) {
        const Mate& t = s.team[m];
        if (!t.here || t.alive || waiting(m) >= 0 || (t.dead_for < kMinDead && !any_time)) continue;
        if (finale) return m;
        if (best != kNobody) {
            const Mate& b = s.team[best];
            // A player before a bot, else the one dead longer.
            if (t.human != b.human ? !t.human : t.dead_for <= b.dead_for) continue;
        }
        best = m;
    }
    return best;
}

bool Closets::put(const Scene& s, bool finale, int who, std::vector<Event>* out) {
    int best = -1, best_used = 0;
    bool best_shut = false;
    float best_way = 0;
    for (size_t k = 0; k < spots_.size(); ++k) {
        const Spot& p = spots_[k];
        if (p.who != kNobody || (finale ? !p.finale : p.used != 0)) continue;
        bool taken = false;  // somebody stands in a closet's area near it
        for (int m = 0; m < s.count && !taken; ++m) {
            const Mate& t = s.team[m];
            taken = t.here && t.alive && t.area >= 0 && (s.nav->spawn_attr(t.area) & navm::kNavRescueCloset) && apart(t.pos, p.pos) < kInTheWay;
        }
        if (taken) continue;
        bool shut = false;
        for (int d : p.doors) shut = shut || s.door(d) == Door::Shut;
        if (!shut && s.watched(p.pos, p.area)) continue;
        if (best >= 0 && (p.used > best_used || (best_shut && !shut))) continue;
        const float d = way(k, finale);
        if (d < 0 || d > (finale ? kFinaleRange : kRange)) continue;
        if (best >= 0 && best_shut == shut && p.used == best_used && d >= best_way) continue;
        best = static_cast<int>(k);
        best_shut = shut;
        best_used = p.used;
        best_way = d;
    }
    if (best < 0) return false;
    Spot& p = spots_[static_cast<size_t>(best)];
    Event e;
    e.spot = best;
    e.type = Event::ShutDoor;
    bool open = false;
    for (int d : p.doors) {
        if (s.door(d) != Door::Open) continue;
        e.door = d;
        out->push_back(e);
        open = true;
    }
    if (open) return false;
    p.who = who;
    p.call_in = kCallFirst;
    p.see_in = kSeenFirst;
    e.type = Event::Waits;
    e.door = -1;
    e.who = who;
    out->push_back(e);
    return true;
}

void Closets::abandon(std::vector<Event>* out) {
    for (size_t k = 0; k < spots_.size(); ++k) {
        Spot& p = spots_[k];
        if (p.who == kNobody || way(k, p.finale) >= 0) continue;
        Event e;
        e.type = Event::Abandoned;
        e.spot = static_cast<int>(k);
        e.who = p.who;
        out->push_back(e);
        p.who = kNobody;
    }
}

void Closets::update(float dt, const Scene& s, std::vector<Event>* out) {
    if (!s.nav || !s.nav->ok() || spots_.empty()) return;
    nav_ = s.nav;
    for (size_t k = 0; k < spots_.size(); ++k) {
        Spot& p = spots_[k];
        if (p.who == kNobody) continue;
        if (p.who < 0 || p.who >= s.count || !s.team[p.who].here || s.team[p.who].alive) {  // lives again, or is gone
            p.who = kNobody;
            continue;
        }
        if ((p.call_in -= dt) <= 0) {
            p.call_in += kCallEvery;
            Event e;
            e.type = Event::Calls;
            e.spot = static_cast<int>(k);
            e.who = p.who;
            out->push_back(e);
        }
        if ((p.see_in -= dt) > 0) continue;
        p.see_in += kSeenEvery;
        const float at[3] = {p.pos[0], p.pos[1], p.pos[2] + kSeenUp};
        int by = kNobody;
        float nearest = kSeenRange;
        for (int m = 0; m < s.count; ++m) {
            const Mate& t = s.team[m];
            if (!t.here || !t.alive || !t.able) continue;
            const float d = apart(t.middle, at);
            if (d >= nearest || !s.clear(at, t.middle)) continue;
            nearest = d;
            by = m;
        }
        if (by != kNobody) free(k, by, -1, out);
    }
    look_in_ -= dt;
    bool waits = false;
    for (const Spot& p : spots_) waits = waits || p.who != kNobody;
    bool any_time = false, leads = false;
    if (turn_ < 0) {  // the look begins
        if (look_in_ > 0 || !s.allowed || !s.left_start) return;
        look_in_ = kLookEvery;
        if (s.event) {
            for (size_t k = 0; k < spots_.size(); ++k) free(k, kNobody, -1, out);
            return;
        }
        const bool last = finale(s, &any_time);
        const bool wanted = !s.arena && dead(s, last, any_time) != kNobody;
        if (!waits && !wanted) return;
        near_ = wanted && !last;
        far_ = wanted && last;
        for (const Spot& p : spots_) (p.finale ? far_ : near_) |= p.who != kNobody;
        ways_.clear();
        turn_ = 0;
    }
    if (turn_ < s.count) {
        measure(s, s.team[turn_]);
        while (++turn_ < s.count && !(s.team[turn_].here && s.team[turn_].alive)) {}
        if (turn_ < s.count) return;
    }
    turn_ = -1;
    if (s.event) return;
    if (waits) abandon(out);
    if (s.arena) return;
    for (int m = 0; m < s.count; ++m) {
        const Mate& t = s.team[m];
        leads = leads || (t.here && t.alive && t.able && s.nav->has_flow(t.area));
    }
    const bool last = finale(s, &any_time);
    if ((!last && !leads) || !(last ? far_ : near_)) return;
    const int who = dead(s, last, any_time);
    if (who != kNobody && put(s, last, who, out)) look_in_ = kLookSoon;
}

}  // namespace rescue

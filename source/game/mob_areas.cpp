// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 See mob_areas.h.
#include "mob_areas.h"

#include <math.h>

#include <algorithm>

namespace mobarea {

using namespace navm;

namespace {

constexpr float kFar = 3.4e38f;

float distance(const float a[3], const float b[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

// What a direction measures against: the survivors' flows and heights.
struct Marks {
    float last = kFar, first = NavMesh::kNoFlow, biled = NavMesh::kNoFlow, top = -kFar;
};

Marks marks_of(const NavMesh& nav, const areas::Team& team) {
    Marks m;
    for (int i = 0; i < team.n; ++i) {
        const areas::Survivor& s = team.s[i];
        if (!s.alive) continue;
        const float f = nav.flow(s.area);
        if (f != NavMesh::kNoFlow) m.last = std::min(m.last, f), m.first = std::max(m.first, f);
        if (i == team.biled) m.biled = f;
        m.top = std::max(m.top, s.pos[2]);
    }
    if (m.last == kFar) m.last = NavMesh::kNoFlow;
    return m;
}

bool on_side(const NavMesh& nav, const areas::Team& team, const Ask& ask, const Marks& m, int direction, int a) {
    const float f = nav.flow(a);
    float c[3];
    switch (direction) {
        case kBehind: return f <= std::max(0.f, m.last - ask.behind);  // (one no flow reaches counts as behind)
        case kNearItVictim: return f >= m.biled - 1000.f && f <= m.biled + 2000.f;
        case kSpecialsInFront:
        case kInFront: return nav.has_flow(a) && f >= m.first;
        case kAbove: nav.middle(a, c); return c[2] >= m.top + 100.f;
        case kVersusFinale: {  // z_finale_spawn_mob_safety_range 600, and no more than twice that
            nav.middle(a, c);
            float d;
            return team.nearest(c, &d) && d >= 600.f && d <= 1200.f;
        }
        case kLargeVolume:
            nav.middle(a, c);
            for (int i = 0; i < team.n; ++i) {
                const float* p = team.s[i].pos;
                const float dx = p[0] - c[0], dy = p[1] - c[1];
                if (team.s[i].alive && (!ask.constrain_large || dx * dx + dy * dy < kOpenFarXY * kOpenFarXY) && fabsf(p[2] - c[2]) < kOpenFarZ) return true;
            }
            return false;
        default: return true;  // [Ours] SPAWN_NEAR_POSITION too: its place is given by scripts we do not run
    }
}

}  // namespace

void hull_of(special::Class c, float* half, float* height) {
    // [Bin] the widths the director tests: a Witch 26, a Tank 32; the others a player's hull.
    *half = c == special::Class::Witch ? 13.f : 16.f;
    *height = 72.f;
}

void Places::reset() {
    for (List& l : lists_) l.areas.clear(), l.until = -1;
    count_ = 0;
    recent_n_ = 0;
    rechoose_at_ = -1.f;
}

void Places::collect(const NavMesh& nav, const areas::State& st, const areas::Team& team, const Ask& ask, int direction, std::vector<int>* out) {
    out->clear();
    const Marks m = marks_of(nav, team);
    const bool counts_clear = (ask.event || direction == kSpecialsInFront || direction == kSpecialsAnywhere || direction == kNearPosition) && !ask.ignore_clear;
    uint32_t wanted = 0;  // whole-map lists: the areas with this
    bool finale = ask.rule == Rule::NearFinale || ask.rule == Rule::FinaleList, no_finale = ask.rule == Rule::Normal || ask.rule == Rule::Battlefield;
    if (ask.rule == Rule::Battlefield) wanted = kNavBattlefield;
    if (ask.rule == Rule::FinaleList) wanted = kNavFinale;
    if (ask.rule == Rule::FinaleListOrNormal) {
        wanted = kNavBattlefield;
        for (uint32_t a = 0; a < nav.area_count() && wanted != kNavFinale; ++a)
            if (nav.spawn_attr(static_cast<int>(a)) & kNavFinale) wanted = kNavFinale, finale = true;
    }
    auto fits = [&](int a, int dir) {
        if (nav.mesh_attr(a) & (kMeshCrouch | kMeshJump | kMeshTankOnly | kMeshMobOnly)) return false;
        const uint32_t f = nav.spawn_attr(a);
        if (f & (kNavPlayerStart | kNavRescueVehicle | kNavRescueCloset)) return false;
        if ((f & kNavNoMobs) && dir != kSpecialsInFront && dir != kSpecialsAnywhere && dir != kAbove) return false;
        if ((f & kNavCheckpoint) && nav.max_flow_outside() > nav.flow(a)) return false;
        if (nav.blocked(a, NavMesh::kInfected) || st.beyond_border(a)) return false;
        if (dir != kNearItVictim && ((finale && !(f & kNavFinale)) || (no_finale && (f & kNavFinale)))) return false;
        if (counts_clear && !st.uncleared(a)) return false;
        if (st.completely_visible(a)) {
            float c[3];
            nav.middle(a, c);
            if (!ask.in_fog || !team.beyond_fog(c)) return false;
        }
        return on_side(nav, team, ask, m, dir, a);
    };
    if (wanted) {
        // [Bin] the whole map's, on open ground if that is asked for and there is some.
        for (int dir : {direction == kLargeVolume ? kLargeVolume : kAnywhere, kAnywhere}) {
            for (uint32_t a = 0; a < nav.area_count(); ++a)
                if ((nav.spawn_attr(static_cast<int>(a)) & wanted) && fits(static_cast<int>(a), dir)) out->push_back(static_cast<int>(a));
            if (!out->empty() || dir == kAnywhere) break;
        }
        if (!out->empty() || ask.rule != Rule::FinaleListOrNormal) return;
        direction = kAnywhere;
    }
    taken_.assign(nav.area_count(), 0);
    for (int i = 0; i < team.n; ++i) {
        if (!team.s[i].alive) continue;
        for (int a : st.active_set(i)) {
            if (taken_[static_cast<size_t>(a)]) continue;
            taken_[static_cast<size_t>(a)] = 1;
            if (fits(a, direction)) out->push_back(a);
        }
    }
}

const std::vector<int>& Places::list(const NavMesh& nav, const areas::State& st, const areas::Team& team, const Ask& ask, int direction,
                                     float now) {
    List& l = lists_[direction < 0 || direction >= kDirections ? kAnywhere : direction];
    if (now >= l.until || l.rule != ask.rule) {
        collect(nav, st, team, ask, direction, &l.areas);
        l.until = now + kListTime;
        l.rule = ask.rule;
    }
    return l.areas;
}

void Places::used(int area) {
    if (recent_n_ == kRecent) {
        for (int r = 1; r < kRecent; ++r) recent_[r - 1] = recent_[r];
        --recent_n_;
    }
    recent_[recent_n_++] = area;
}

void Places::choose(const NavMesh& nav, const areas::Team& team, const std::vector<int>& cand, int direction, float now, uint32_t* rng) {
    count_ = 0;
    const bool open = direction == kLargeVolume;
    rechoose_at_ = now + areas::random_range(rng, kRechooseMin, open ? kRechooseMaxOpen : kRechooseMax);
    float top = 0;  // [Bin] (survivors below 0 do not lower it)
    for (int i = 0; i < team.n; ++i)
        if (team.s[i].alive) top = std::max(top, team.s[i].pos[2]);
    weight_.resize(cand.size());
    float left = 0;
    for (size_t k = 0; k < cand.size(); ++k) {
        float w = nav.floor_area(cand[k]);
        if (open) {
            // Nearer ground is up to five times as likely, five times again around a survivor who is
            // on its own, and again on the highest one's level.
            float c[3], d = 0;
            nav.middle(cand[k], c);
            const areas::Survivor* s = team.nearest(c, &d);
            w *= 5.f - 4.f * std::min(std::max(d, 0.1f), kOpenFarXY) / kOpenFarXY;
            float other = kFar, other_z = 0;
            for (int i = 0; s && i < team.n; ++i) {
                const areas::Survivor& o = team.s[i];
                if (&o == s || !o.alive) continue;
                const float dx = o.pos[0] - s->pos[0], dy = o.pos[1] - s->pos[1], e = sqrtf(dx * dx + dy * dy);
                if (e < other) other = e, other_z = fabsf(o.pos[2] - s->pos[2]);
            }
            if (s && (other > 1000.f || other_z > 120.f)) w *= 5.f;
            if (fabsf(c[2] - top) < 120.f) w *= 5.f;
        }
        left += weight_[k] = w;
    }
    for (int most = open ? 4 : 2; count_ < most && left > 0;) {
        const float r = areas::random_range(rng, 0, left);
        float sum = 0;
        size_t pick = cand.size();
        for (size_t k = 0; k < cand.size(); ++k) {
            if (weight_[k] <= 0) continue;
            pick = k;  // (rounding: the last one left will do)
            if ((sum += weight_[k]) >= r) break;
        }
        if (pick == cand.size()) break;
        left -= weight_[pick];
        weight_[pick] = 0;
        areas_[count_].area = cand[pick];
        areas_[count_++].population = static_cast<int>(nav.floor_area(cand[pick]) * kPopulationDensity);
        used(cand[pick]);
    }
}

int Places::adjacent(const NavMesh& nav, int full, const std::vector<int>& cand) {
    float from[3];
    nav.middle(full, from);
    int best = -1;
    float best_d = kFar;
    for (int a : cand) {
        if (a == full || std::find(recent_, recent_ + recent_n_, a) != recent_ + recent_n_) continue;
        float c[3];
        nav.middle(a, c);
        const float d = distance(c, from);
        if (d < best_d) best_d = d, best = a;
    }
    return best;
}

int Places::mob(const NavMesh& nav, const areas::State& st, const areas::Team& team, const Ask& ask, int pending, int room, float now,
                uint32_t* rng, const areas::Host& host) {
    if (pending <= 0 || room <= 0 || !nav.ok()) return 0;
    const std::vector<int>& cand = list(nav, st, team, ask, ask.direction, now);
    if (count_ == 0 || now >= rechoose_at_) choose(nav, team, cand, ask.direction, now, rng);
    const int tries = std::min(pending, std::max(4, 2 * count_));
    int made = 0;
    for (int t = 0; count_ > 0 && t < tries && made < room; ++t) {
        Chosen& from = areas_[t % count_];
        if (from.area < 0) break;
        float p[3];
        areas::random_point(nav, from.area, rng, p);
        const float head[3] = {p[0], p[1], p[2] + kHeadHeight};
        const bool open = (areas::seen(nav, team, host, p, from.area, true) || areas::seen(nav, team, host, head, from.area, true)) &&
                          !(ask.in_fog && team.beyond_fog(p));
        if (open || !host.place(host.ctx, p, from.area)) {
            rechoose_at_ -= kSeenPenalty;
            continue;
        }
        ++made;
        if (--from.population > 0) continue;
        from.area = adjacent(nav, from.area, cand);
        if (from.area < 0) break;
        from.population = static_cast<int>(nav.floor_area(from.area) * kPopulationDensity);
        used(from.area);
    }
    return made;
}

bool special_fits(const NavMesh& nav, areas::State* st, const areas::Team& team, const Ask& ask, special::Class c, const float p[3], int area,
                  const areas::Host& host) {
    if (area < 0 || (nav.mesh_attr(area) & kMeshCrouch)) return false;
    float half, height;
    hull_of(c, &half, &height);
    if (!host.fits(host.ctx, p, half, height)) return false;
    const uint32_t f = nav.spawn_attr(area);
    if ((f & kNavCheckpoint) && !ask.left_start) return false;
    if (f & kNavPlayerStart) return false;
    if (nav.blocked(area, NavMesh::kInfected) || st->beyond_border(area)) return false;
    float d;
    const areas::Survivor* s = team.nearest(p, &d);
    if (!s) return false;
    if (f & kNavObscured) {
        if (d < areas::kObscureRange) return false;
    } else {
        for (float up : {56.8f, 35.5f, 1.f}) {
            const float q[3] = {p[0], p[1], p[2] + up};
            if (!areas::seen(nav, team, host, q, area, false)) continue;
            if (ask.in_fog && team.beyond_fog(p)) break;
            st->clear(area);
            return false;
        }
    }
    const float safe = kSpecialSafety - fabsf(s->pos[2] - p[2]);
    return safe * safe <= d * d;
}

bool Places::special(const NavMesh& nav, areas::State* st, const areas::Team& team, const Ask& ask, special::Class c, int tries, float now,
                     uint32_t* rng, const areas::Host& host, float at[3], int* area) {
    const bool gauntlet_tank = c == special::Class::Tank && ask.gauntlet;
    int dir = ask.event && !gauntlet_tank ? kSpecialsAnywhere : kSpecialsInFront;
    if (ask.gauntlet_escape) dir = kSpecialsAnywhere;
    if (c == special::Class::Smoker) dir = kAbove;
    else if (c == special::Class::Charger && areas::random_int(rng, 100) < 10) dir = kBehind;
    if (ask.special_direction >= 0) dir = ask.special_direction;
    const std::vector<int>* from = &list(nav, *st, team, ask, dir, now);
    if (from->empty()) from = &list(nav, *st, team, ask, kSpecialsAnywhere, now);
    if (gauntlet_tank) tries += 5;
    for (int t = 0; t < tries && !from->empty(); ++t) {
        if (t > tries / 2 && !gauntlet_tank) {  // half of them in vain: anywhere, then
            from = &list(nav, *st, team, ask, kSpecialsAnywhere, now);
            if (from->empty()) return false;
        }
        const int a = (*from)[static_cast<size_t>(areas::random_int(rng, static_cast<int>(from->size())))];
        areas::random_point(nav, a, rng, at);
        *area = a;
        if (special_fits(nav, st, team, ask, c, at, a, host)) return true;
        at[2] += 18.f;
        if (special_fits(nav, st, team, ask, c, at, a, host)) return true;
    }
    return false;
}

}  // namespace mobarea

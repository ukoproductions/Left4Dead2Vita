// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "lurk.h"

#include <math.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include "area_state.h"

namespace lurk {
namespace {

float dist2(const float a[3], const float b[3]) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
}

int bits(uint8_t b) {
    int n = 0;
    for (; b; b = static_cast<uint8_t>(b & (b - 1))) ++n;
    return n;
}

float upto(uint32_t* rng, float lo, float hi) { return lo + (hi - lo) * areas::random01(rng); }

// A special infected can walk there ([Bin] IsAreaTraversable, as in infected_way.cpp).
bool open_to(const navm::NavMesh& nav, int a, special::Class cls) {
    const uint32_t m = nav.mesh_attr(a);
    return !(m & navm::kMeshCrouch) && !((m & navm::kMeshTankOnly) && cls != special::Class::Tank);
}

void act(Mind* m, Act a, const char* why) {
    if (m->act != a) m->fresh = m->there = m->lost = false;
    m->act = a;
    m->why = why;
    m->strikes = a == Act::Fight || a == Act::Height;
}

void head_for(Mind* m, const Facts& f, int area, Act a, const char* why) {
    act(m, a, why);
    m->goal = area;
    m->fresh = true;
    m->there = m->lost = false;
    f.nav->middle(area, m->to);
}

// 0x10425ee0
bool should_retreat(const Scene& s) { return s.retreat || (!s.finale && s.calm); }

float nearest(const Facts& f) {
    float d = 1e30f;
    for (int k = 0; k < f.team_n; ++k) d = fminf(d, dist2(f.at, f.team[k]));
    return sqrtf(d);
}

int hiding_place(const Mind& m, const Facts& f, float range, bool unseen) {
    int watchers = 0;
    const int a = cover(*f.nav, *f.areas, f.cls, m.area, f.at, range, f.team, f.team_n, f.clear, &watchers);
    return a >= 0 && unseen && watchers > 0 ? -1 : a;
}

// It is out of everybody's sight and the next stretch of its way is not: let them come.
bool at_a_corner(const Mind& m, const Facts& f, float own) {
    if (f.range <= 30.f || f.trouble || f.scene.finale || f.scene.event || f.scene.aggressive || passed(own, f.victim_flow) || m.in_view) return false;
    if (f.next < 0 || f.next == m.area) return false;
    if (f.cls == special::Class::Boomer) return !f.areas->completely_visible(m.area) && f.areas->completely_visible(f.next);
    return !f.areas->seen_by(m.area) && f.areas->seen_by(f.next);
}

void hunter(Mind* m, const Facts& f, float own) {
    const float close = nearest(f);
    if (m->flee || f.spared || f.scene.retreat) {
        m->flee = false;
        if (m->retry_in <= 0 && close < kGiveUp && (close > kCommitted || f.spared)) {
            const int a = hiding_place(*m, f, kLungeFrom, true);
            m->retry_in = 1.f;  // [Ours]
            if (a >= 0) return head_for(m, f, a, Act::Leap, "away into cover");
        }
    }
    m->crouched = false;
    if (!m->in_view && !f.scene.aggressive && !f.burning && far_ahead(own, f.victim_flow)) {
        act(m, Act::Still, "far ahead of them");
        return;
    }
    m->crouched = (f.near_free < kReady && (own == navm::NavMesh::kNoFlow || own + kPassed >= f.victim_flow)) || (f.range < kLungeFrom && f.sees);
    if (!f.burning && at_a_corner(*m, f, own)) {
        act(m, Act::Still, "in ambush");
        m->strikes = true;
        return;
    }
    act(m, Act::Fight, "");
}

void boomer(Mind* m, const Facts& f, float own) {
    const bool calm = should_retreat(f.scene);
    if (m->in_view || calm) m->exposed = m->exposed < 0 ? 0.f : m->exposed + kEvery;
    else m->exposed = -1.f;
    if (m->act == Act::Hide) {
        m->left -= kEvery;
        if (!m->in_open && (m->left > 0 || calm)) return;
        act(m, Act::Fight, "");
    } else if (m->act == Act::Cover) {
        if (!m->in_view) {
            act(m, Act::Hide, "out of sight");
            m->left = upto(f.rng, 4.f, 6.f);
            return;
        }
        const bool can = !calm && f.range < kVomit && f.ready && f.sees;
        if (!m->lost && !m->there && f.stuck <= 3.f && !can) return;
        act(m, Act::Fight, "");
    }
    if (!m->in_view && !f.scene.aggressive && far_ahead(own, f.victim_flow)) return act(m, Act::Still, "far ahead of them");
    if (!f.ready && !m->in_view) return act(m, Act::Still, "nothing left to throw up");
    if (m->in_view && !f.trouble && m->retry_in <= 0 && !(f.ready && f.sees && f.range < kVomit) &&
        ((m->exposed > kExposed && f.range > kVomit + kBeyondReach && !f.scene.finale) || (!f.ready && !f.biled) || calm)) {
        const int a = hiding_place(*m, f, 1.5f * f.range, true);
        if (a >= 0) return head_for(m, f, a, Act::Cover, "seen: into cover");
        m->retry_in = 1.f;
    }
    if (at_a_corner(*m, f, own)) {
        act(m, Act::Still, "in ambush");
        m->strikes = true;
        return;
    }
    act(m, Act::Fight, "");
}

void smoker(Mind* m, const Facts& f, float own) {
    if (m->act == Act::Cover) {
        const bool can = f.ready && f.sees && f.range < kTongue;
        if (!m->lost && !m->there && f.stuck <= 3.f && !can) return;
        act(m, Act::Fight, "");
    }
    if (!m->in_view && !f.scene.aggressive && far_ahead(own, f.victim_flow)) return act(m, Act::Still, "far ahead of them");
    if (f.ready) {
        // 0x1045e570
        m->left -= kEvery;
        if (m->act == Act::Height && m->there && m->left > 0) return;
        if (m->left > 0 && !m->lost && (m->act == Act::Height || m->act == Act::Fight)) return;
        const int a = height(*f.nav, *f.areas, m->area, f.at, kTongue, f.victim, f.their, f.slot, f.rng);
        if (a >= 0 && !(m->lost && a == m->goal)) {
            m->left = 3.f;
            if (m->act == Act::Height && a == m->goal) return;
            return head_for(m, f, a, Act::Height, "to a place above");
        }
        m->left = 2.f;
        return act(m, Act::Fight, "");
    }
    m->left = 0;
    if (m->in_open && m->retry_in <= 0) {
        const int a = hiding_place(*m, f, kSmokerEscape, false);
        if (a >= 0) return head_for(m, f, a, Act::Cover, "seen: into cover");
        m->retry_in = 1.f;  // [Ours]
    }
    act(m, Act::Still, "his tongue is not back");
}

void charger(Mind* m, const Facts& f, float own) {
    if (m->act == Act::Cover) {
        if (!m->in_open) {
            m->waits = true;
        } else if (!m->lost && !m->there && f.stuck <= 3.f) {
            return;
        }
        act(m, Act::Fight, "");
    }
    if (m->waits && !f.scene.retreat) {
        if (f.burning || f.scene.finale || f.scene.event || m->in_view || f.scene.aggressive || f.scene.mob_in < 2.f || passed(own, f.victim_flow)) m->waits = false;
        else return act(m, Act::Still, "waiting for them");
    }
    const float dx = f.victim[0] - f.at[0], dy = f.victim[1] - f.at[1];
    const bool under = f.victim[2] - f.at[2] > 36.f && dx * dx + dy * dy < 120.f * 120.f;
    if ((f.spared || f.scene.retreat || under) && m->retry_in <= 0) {
        const int a = hiding_place(*m, f, kChargerEscape, true);
        if (a >= 0) return head_for(m, f, a, Act::Cover, under ? "out from under them" : "away");
        m->retry_in = 1.f;  // [Ours]
    }
    act(m, Act::Fight, "");
}

void spitter(Mind* m, const Facts& f, float own) {
    const bool now = f.scene.finale || f.scene.aggressive;
    if (!m->begun) {  // 0x104682e0 that is what she begins with
        m->begun = true;
        act(m, Act::Perch, "");
        m->goal = -1;
    }
    if (m->act == Act::Perch) {
        if (now && f.ready) return act(m, Act::Fight, "");
        if (m->goal >= 0 && m->there) {
            act(m, Act::Ambush, "at her ambush");
            m->left = kSpitterWait;
            return;
        }
        if (m->goal >= 0 && !m->lost && f.stuck <= 3.f) return;
        if (m->retry_in <= 0 || m->goal >= 0) {
            const int was = m->goal;
            const int a = ambush(*f.nav, *f.areas, m->area, f.at, 1.5f * kSpit, f.first, f.first_flow, f.rng);
            m->retry_in = 1.f;  // [Ours] the game looks again at once
            m->goal = -1;
            if (a >= 0 && a != was) return head_for(m, f, a, Act::Perch, "to an ambush");
        }
        if (m->in_view) return act(m, Act::Fight, "");
        m->why = "waiting where she is";
        return;
    }
    if (m->act == Act::Ambush) {
        m->left -= kEvery;
        const char* why = nullptr;
        if (m->left <= 0) why = "waited too long";
        else if (own != navm::NavMesh::kNoFlow && f.first_flow > own) why = "they went past";
        else if (m->in_view && f.ready) why = "seen";
        else if (nearest(f) < kSpringAt && f.ready) why = "springs her ambush";
        else if (m->hurt && f.ready) why = "hurt";
        else if (now && f.ready) why = "no more waiting";
        if (why) return act(m, Act::Fight, why);
        if (m->in_view) {  // she cannot spit yet: elsewhere
            act(m, Act::Perch, "");
            m->goal = -1, m->retry_in = 0;
        }
        return;
    }
    act(m, Act::Fight, "");
}

}  // namespace

const char* act_name(Act a) {
    static const char* const kNames[] = {"fight", "still", "leap", "cover", "hide", "height", "perch", "ambush"};
    return kNames[static_cast<int>(a)];
}

int cover(const navm::NavMesh& nav, const areas::State& st, special::Class cls, int from, const float at[3], float range, const float (*team)[3],
          int team_n, const Clear& clear, int* watchers) {
    int best = -1, fewest = 1 << 30;
    float far = -1.f;
    nav.search_around(from, at, range, false, [&](int a) {
        if (a == from) return true;
        if (!open_to(nav, a, cls)) return false;
        const int n = bits(st.seen_by(a));
        if (n > fewest) return true;
        float c[3], d = 1e30f;
        nav.middle(a, c);
        for (int k = 0; k < team_n; ++k) d = fminf(d, dist2(c, team[k]));
        if (n == fewest && d <= far) return true;
        const float eye[3] = {c[0], c[1], c[2] + 36.f};
        if (clear && !clear(eye)) return true;
        best = a, fewest = n, far = d;
        return true;
    });
    if (watchers) *watchers = best >= 0 ? fewest : 0;
    return best;
}

int height(const navm::NavMesh& nav, const areas::State& st, int from, const float at[3], float reach, const float victim[3], int their, int slot,
           uint32_t* rng) {
    if (their < 0 || slot < 0 || slot >= areas::kMaxSlots) return -1;
    std::vector<std::pair<int, float>> found;
    float total = 0;
    nav.search_around(from, at, 1.25f * reach, false, [&](int a) {
        if (!open_to(nav, a, special::Class::Smoker)) return false;
        if (!(st.whole_by(a) & (1u << slot))) return true;
        float c[3];
        nav.middle(a, c);
        const float up = c[2] - victim[2];
        if (up <= 18.f) return true;
        // From the nearest points of the two areas.
        const vnavfmt::VnavArea &r = nav.area(a), &v = nav.area(their);
        const float dx = fmaxf(0.f, fmaxf(r.x0 - v.x1, v.x0 - r.x1)), dy = fmaxf(0.f, fmaxf(r.y0 - v.y1, v.y0 - r.y1));
        if (dx * dx + dy * dy + up * up > 0.81f * reach * reach) return true;
        found.push_back({a, up});
        total += up;
        return true;
    });
    if (found.empty()) return -1;
    float at_ = areas::random01(rng) * total;
    for (const auto& p : found)
        if ((at_ -= p.second) <= 0) return p.first;
    return found.back().first;
}

int ambush(const navm::NavMesh& nav, const areas::State& st, int from, const float at[3], float range, int first, float flow, uint32_t* rng) {
    if (first < 0 || first >= areas::kMaxSlots) return -1;
    std::vector<int> found;
    const std::vector<int>& route = nav.route();
    nav.search_around(from, at, range, false, [&](int a) {
        if (!open_to(nav, a, special::Class::Spitter)) return false;
        const vnavfmt::VnavArea& r = nav.area(a);
        if (nav.has_flow(a) && nav.flow(a) > flow && !(st.whole_by(a) & (1u << first)) && r.x1 - r.x0 >= 30.f && r.y1 - r.y0 >= 30.f &&
            !(nav.spawn_attr(a) & navm::kNavCheckpoint) && std::find(route.begin(), route.end(), a) != route.end())
            found.push_back(a);
        return true;
    });
    if (found.empty()) return -1;
    if (1 + areas::random_int(rng, 100) <= kHighChance) {
        int best = found[0];
        for (int a : found)
            if (nav.area(a).z_nw + nav.area(a).z_se > nav.area(best).z_nw + nav.area(best).z_se) best = a;
        return best;
    }
    return found[static_cast<size_t>(areas::random_int(rng, static_cast<int>(found.size())))];
}

void think(Mind* m, const Facts& f) {
    if (m->retry_in > 0) m->retry_in -= kEvery;
    if (m->act == Act::Leap) return;  // until he has landed
    if (m->area < 0) return act(m, Act::Fight, "");
    const float own = f.nav->flow(m->area);
    switch (f.cls) {
        case special::Class::Hunter: return hunter(m, f, own);
        case special::Class::Boomer: return boomer(m, f, own);
        case special::Class::Smoker: return smoker(m, f, own);
        case special::Class::Charger: return charger(m, f, own);
        case special::Class::Spitter: return spitter(m, f, own);
        default: return act(m, Act::Fight, "");
    }
}

void spat(Mind* m, uint32_t* rng) {
    m->begun = true;
    if (areas::random_int(rng, 101) >= 50) return;
    act(m, Act::Perch, "");
    m->goal = -1;
    m->retry_in = 0;
}

}  // namespace lurk

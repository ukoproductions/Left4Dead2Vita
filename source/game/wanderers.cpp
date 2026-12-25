// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 See wanderers.h.
#include "wanderers.h"

#include <math.h>

#include <algorithm>

namespace wander {

using namespace navm;

namespace {

constexpr uint32_t kNoBody = kNavEmpty | kNavPlayerStart | kNavCheckpoint | kNavRescueCloset;

float distance(const NavMesh& nav, int a, int b) {
    float p[3], q[3];
    nav.middle(a, p);
    nav.middle(b, q);
    const float x = p[0] - q[0], y = p[1] - q[1], z = p[2] - q[2];
    return sqrtf(x * x + y * y + z * z);
}

bool big_enough(const NavMesh& nav, int a) {
    const vnavfmt::VnavArea& r = nav.area(a);
    return r.x1 - r.x0 >= 24.f && r.y1 - r.y0 >= 24.f;
}

}  // namespace

bool valid(const NavMesh& nav, int a) {
    return !(nav.mesh_attr(a) & (kMeshCrouch | kMeshJump | kMeshTankOnly | kMeshMobOnly)) && !(nav.spawn_attr(a) & kNoBody) && !nav.blocked(a) &&
           nav.from_start(a) >= 0;
}

int Population::place(const NavMesh& nav, areas::State* st, float density, uint32_t* rng) {
    total_ = turn_ = 0;
    entered_at_ = sweep_at_ = 0;
    work_.clear();
    if (!nav.ok() || nav.area_count() == 0) return 0;
    const int want = static_cast<int>(nav.route_length() * density + 0.5f);
    for (int misses = 0; total_ < want && misses < 1000;) {
        const int a = areas::random_int(rng, static_cast<int>(nav.area_count()));
        if (!valid(nav, a)) {
            ++misses;
            continue;
        }
        misses = 0;
        st->add_population(a, 1);
        ++total_;
    }
    return total_;
}

int Population::left(const areas::State& st, const NavMesh& nav) const {
    int n = 0;
    for (uint32_t a = 0; a < nav.area_count(); ++a) n += st.population(static_cast<int>(a));
    return n;
}

int Population::pass(int most, const NavMesh& nav, areas::State* st, const areas::Team& team, int room, bool in_fog, uint32_t* rng,
                     const areas::Host& host) {
    int made = 0;
    for (int n = 0; at_ < work_.size() && made < room && n < most && worked_ < kMostAreas; ++at_) {
        const int a = work_[at_];
        if (!st->population(a) || !st->active(a) || st->potentially_visible(a) || !st->uncleared(a)) continue;
        ++worked_;
        ++n;
        while (st->population(a) > 0 && made < room) {
            float p[3];
            areas::random_point(nav, a, rng, p);
            bool open = false;
            for (float up : {1.f, 35.5f, 56.8f}) {
                const float q[3] = {p[0], p[1], p[2] + up};
                open = open || areas::seen(nav, team, host, q, a, true);
            }
            if (open && !(in_fog && team.beyond_fog(p))) {
                st->clear(a);
                break;
            }
            if (host.place(host.ctx, p, a)) {
                st->add_population(a, -1);
                ++made;
                continue;
            }
            // No room there: one of them goes next door.
            int next = -1;
            const uint32_t links = nav.area(a).conn_count;
            if (links) next = nav.neighbour(a, static_cast<uint32_t>(areas::random_int(rng, static_cast<int>(links))));
            if (next >= 0 && valid(nav, next)) st->add_population(a, -1), st->add_population(next, 1);
            break;
        }
    }
    return made;
}

int Population::step(const NavMesh& nav, areas::State* st, const areas::Team& team, bool on, int room, bool in_fog, float now, uint32_t* rng,
                     const areas::Host& host, bool all) {
    std::vector<int>& entered = st->entered();
    if (!on) {
        entered.clear();
        work_.clear();
        return 0;
    }
    if (room <= 0) {
        if (now - entered_at_ > 20.f) entered.clear();
        work_.clear();
        return 0;
    }
    if (work_.empty()) {
        if (!all && !entered.empty() && now >= entered_at_) {
            work_.swap(entered);
            entered.clear();
        } else if (all || now >= sweep_at_) {
            const int slots = std::max(4, std::min(team.n, areas::kMaxSlots));
            turn_ = (turn_ + 1) % slots;
            work_ = st->active_set(turn_);
        } else {
            return 0;
        }
        at_ = 0;
        worked_ = 0;
        entered_at_ = now + kEnteredEvery;
        sweep_at_ = now + kSweepEvery;
    }
    const int made = pass(all ? kMostAreas : kAreasAFrame, nav, st, team, room, in_fog, rng, host);
    if (at_ >= work_.size() || made >= room || worked_ >= kMostAreas) work_.clear();
    return made;
}

// ---- threats ---------------------------------------------------------------------------------

int mark_threats(NavMesh* nav, bool coop, float spawn_range, uint32_t* rng) {
    for (uint32_t a = 0; a < nav->area_count(); ++a) nav->set_spawn_attr(static_cast<int>(a), kNavThreat, false);
    const std::vector<int>& route = nav->route();
    if (route.size() < 2) return 0;
    float lo = 5000.f, hi = 5000.f;  // director_threat_min_separation, _max_separation
    if (nav->route_length() / lo > 4.f) lo = hi = nav->route_length() / 4.f;  // director_max_threat_areas
    if (coop) {
        lo *= areas::random_range(rng, 0.8f, 1.f);
        hi *= areas::random_range(rng, 1.f, 1.2f);
    }
    float next = 2.f * spawn_range + areas::random01(rng) * lo, gone = 0;
    int marked = 0;
    std::vector<int> near;
    for (size_t k = 1; k < route.size(); ++k) {
        gone += distance(*nav, route[k - 1], route[k]);
        if (gone < next) continue;
        near.clear();
        float c[3];
        nav->middle(route[k], c);
        nav->search_around(route[k], c, 240.f, false, [&](int a) {
            near.push_back(a);
            return true;
        });
        int pick = -1;
        while (!near.empty() && pick < 0) {
            const size_t i = static_cast<size_t>(areas::random_int(rng, static_cast<int>(near.size())));
            if (!(nav->spawn_attr(near[i]) & kNavNoThreat) && big_enough(*nav, near[i])) pick = near[i];
            near[i] = near.back();
            near.pop_back();
        }
        if (pick < 0) continue;  // the next area of the route, then
        nav->set_spawn_attr(pick, kNavThreat, true);
        ++marked;
        gone = 0;
        next = areas::random_range(rng, lo, hi);
    }
    return marked;
}

bool threat_place(const NavMesh& nav, areas::State* st, const areas::Team& team, const mobarea::Ask& ask, mobarea::Places* places,
                  special::Class c, int from, float now, uint32_t* rng, const areas::Host& host, float at[3], int* area) {
    const float width = c == special::Class::Witch ? 26.f : 32.f;
    int spot = -1, a = from;
    bool good = true;  // (the threat's own area was found good when it was marked)
    for (int k = 0; k < 100 && spot < 0; ++k) {
        float m[3];
        nav.middle(a, m);
        if (good && !areas::box_seen(nav, team, host, m, width, 72.f, a)) {
            spot = a;
            break;
        }
        // The next area on the way: of those a survivor can go on to, the one farthest along.
        a = nav.onward(a);
        if (a < 0 || a == nav.goal() || st->beyond_border(a)) break;
        good = !(nav.spawn_attr(a) & kNavNoThreat) && big_enough(nav, a);
    }
    for (int k = 0; spot < 0 && k < 5; ++k) {
        float p[3];
        int b;
        if (!places->special(nav, st, team, ask, special::Class::Tank, 5, now, rng, host, p, &b)) continue;
        if (!(nav.spawn_attr(b) & (kNoBody | kNavNoThreat)) && !st->beyond_border(b)) spot = b;
    }
    if (spot < 0) return false;
    *area = spot;
    float half, height;
    mobarea::hull_of(c, &half, &height);
    for (int t = 0; t < 10; ++t) {
        if (t == 0) nav.middle(spot, at), at[2] = nav.height(spot, at[0], at[1]);
        else areas::random_point(nav, spot, rng, at);
        if (host.fits(host.ctx, at, half, height)) return true;
    }
    return c == special::Class::Tank && places->special(nav, st, team, ask, c, 10, now, rng, host, at, area);
}

void clear_around(const NavMesh& nav, areas::State* st, int area, const float at[3], float radius) {
    nav.search_around(area, at, radius, false, [&](int a) {
        st->clear(a);
        return true;
    });
}

}  // namespace wander

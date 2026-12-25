// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bot_feet.h"

#include <math.h>
#include <string.h>

#include "bot_ladder.h"

namespace bpath {

namespace {

constexpr float kAgain = 0.5f;        // [SDK] no more than two ways a second to the same place or person
constexpr float kOff = 0.33f;         // [SDK] IsRepathNeeded: they may be this share of the distance from its end
constexpr float kFail = 0.005f;       // [SDK] no way there: tried again after this many seconds a unit
constexpr float kLongClimb = 15.f;    // [Ours] on a ladder longer than this it gives the way up

float apart(const float a[3], const float b[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

float between(uint32_t* rng, float lo, float hi) {
    uint32_t x = *rng ? *rng : 1u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    *rng = x;
    return lo + (hi - lo) * static_cast<float>(x & 0xFFFFFF) / 16777215.f;
}

}  // namespace

void Feet::stop() {
    walker.drop();
    want = Want();
    keys_ = Keys();
    link_ = -1;
    climb_for_ = 0;
    going_ = false;
    fresh_ = true;
}

void Feet::put(const float feet[3]) {
    walker.reset(feet);  // the keys stay pressed: otherwise it would stand on the very point it walks to, with no way to go
    link_ = -1;
    climb_for_ = 0;
}

bool Feet::plan_to(const World& w, const Shape& s, const Cost& cost, const Errand& e, int area, const move::State& mv) {
    Route r;
    bool whole = true;
    ++planned_;
    if (w.nav && w.nav->ok()) whole = plan(w, s, cost, mv.pos, area, e.to, e.area, &r, !e.whom);  // (to a person: all the way or not at all)
    else straight(w, mv.pos, e.to, &r);  // [Ours] a map without a nav mesh
    walker.set(static_cast<Route&&>(r));
    no_way_ = !whole || !walker.has_route();
    return !no_way_;
}

void Feet::renew(const World& w, const Shape& s, const Cost& cost, const Errand& e, int area, float dt, uint32_t* rng, const move::State& mv) {
    again_in_ -= dt;
    fail_in_ -= dt;
    renew_in_ -= dt;
    const bool other = fresh_ || e.whom != whom_ || (!e.whom && apart(e.to, to_) > 1.f);
    if (other) {
        walker.drop();
        again_in_ = 0;
        no_way_ = false;
        if (e.whom != whom_) fail_in_ = 0;  // [Ours] who could not be reached a moment ago is not tried again at once
        whom_ = e.whom;
        fresh_ = false;
        renew_in_ = e.again_hi > 0 ? between(rng, e.again_lo, e.again_hi) : 0;
    }
    memcpy(to_, e.to, sizeof to_);
    if (e.whom) {
        if (fail_in_ > 0) return;
        if (walker.has_route() && (again_in_ > 0 || apart(e.to, walker.route.end()) <= kOff * apart(e.to, mv.pos))) return;
        if (plan_to(w, s, cost, e, area, mv)) {
            again_in_ = kAgain;
        } else {
            walker.drop();
            fail_in_ = kFail * apart(e.to, mv.pos);
        }
        return;
    }
    if (e.again_hi > 0 && renew_in_ <= 0) {
        renew_in_ = between(rng, e.again_lo, e.again_hi);
        // [Bin] 0x1039cb30: not while the point it walks to is in its own area.
        if (walker.has_route() && walker.route.seg[static_cast<size_t>(walker.goal)].area != area) walker.drop(), again_in_ = 0;
    }
    if (walker.has_route() || again_in_ > 0) return;
    again_in_ = kAgain;
    plan_to(w, s, cost, e, area, mv);  // what leads part of the way is followed as well
}

void Feet::think(const World& w, const Shape& s, const Cost& cost, const Errand& e, int area, bool edge_of_fire, float yaw, float dt, uint32_t* rng,
                 move::State* mv) {
    going_ = e.go;
    keys_ = Keys();
    if (link_ >= 0 && mv->ladder >= 0) {  // no other way while it is on a ladder, nor for a second after
        want = Want();
        walker.free(mv->pos);
        again_in_ = 1.f;
        return;
    }
    if (e.go) {
        walker.look_ahead = e.ahead;
        renew(w, s, cost, e, area, dt, rng, *mv);
    } else if (!e.paused) {
        walker.drop();
        fresh_ = true;
    }
    Here h;
    h.dt = dt;
    memcpy(h.feet, mv->pos, sizeof h.feet);
    memcpy(h.vel, mv->vel, sizeof h.vel);
    if (mv->on_ground) memcpy(h.floor, mv->ground_normal, sizeof h.floor);
    h.on_ground = mv->on_ground;
    h.on_ladder = mv->ladder >= 0;
    h.ducked = mv->ducked;
    h.area = area;
    h.edge_of_fire = edge_of_fire;
    walker.step(w, s, h, rng, &want, e.go);
    link_ = -1;
    if (want.ladder >= 0) {
        const Segment& g = walker.route.seg[static_cast<size_t>(want.ladder)];
        link_ = g.link;
        up_ = g.kind == Kind::LadderUp;
    }
    if (want.go) keys(want.dir, yaw, &keys_.forward, &keys_.right);
    keys_.jump = want.jump;
    if (want.leap) {
        mv->vel[0] = want.dir[0] * s.run;
        mv->vel[1] = want.dir[1] * s.run;
    }
}

Keys Feet::press(const navm::NavMesh* nav, const move::State& mv, float yaw, float dt) {
    if (link_ < 0 || !nav || static_cast<size_t>(link_) >= nav->ladder_links().size()) {
        climb_for_ = 0;
        return keys_;
    }
    const navm::NavMesh::LadderLink& l = nav->ladder_links()[static_cast<size_t>(link_)];
    const float* to = up_ ? l.head : l.foot;
    const float dx = to[0] - mv.pos[0], dy = to[1] - mv.pos[1];
    climb_for_ += dt;
    if (mv.on_ground && fabsf(to[2] - mv.pos[2]) < 24.f && dx * dx + dy * dy < 24.f * 24.f) {  // off it, at the other end
        walker.climbed();
        link_ = -1;
        return Keys();
    }
    if (climb_for_ > kLongClimb) {
        walker.drop();
        link_ = -1;
        return Keys();
    }
    const sbot::LadderStep st = sbot::ladder_step(l, to, mv);
    Keys k;
    k.jump = st.jump;
    k.climbing = st.climbing;
    k.yaw = st.yaw;
    k.pitch = st.pitch;
    if (st.climbing) {
        k.forward = 1.f;
    } else {
        const float y = yaw * 0.017453293f;
        k.forward = st.dir[0] * cosf(y) + st.dir[1] * sinf(y);
        k.right = st.dir[0] * sinf(y) - st.dir[1] * cosf(y);
    }
    return k;
}

}  // namespace bpath

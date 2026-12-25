// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bot_path.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace bpath {

using navm::NavMesh;

namespace {

constexpr float kLadderAlign = 50.f;   // [Bin] nb_ladder_align_range
constexpr float kInfluence = 100.f;    // [Bin] nb_path_segment_influence_radius
constexpr float kStuckRadius = 100.f;  // [Bin] 0x104af7f0
constexpr float kFlat = 0.7f;          // [SDK] steeper ground is not stood on
constexpr float kDir[4][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};  // north, east, south, west

float sq(float v) { return v * v; }
float level2(const float a[3], const float b[3]) { return sq(a[0] - b[0]) + sq(a[1] - b[1]); }
float apart2(const float a[3], const float b[3]) { return level2(a, b) + sq(a[2] - b[2]); }

float unit(float* v, int n) {
    float l = 0;
    for (int i = 0; i < n; ++i) l += v[i] * v[i];
    l = sqrtf(l);
    if (l > 1e-6f)
        for (int i = 0; i < n; ++i) v[i] /= l;
    return l;
}

bool clear_of(const coll::Trace& t) { return t.fraction >= 1.f && !t.start_solid; }

// [SDK] CNavMesh::GetGroundHeight: the floor below a point, from half a person above it.
bool floor_under(const World& w, const float at[3], float* z) {
    const float from[3] = {at[0], at[1], at[2] + 35.5f}, to[3] = {at[0], at[1], at[2] - 10000.f}, none[3] = {0, 0, 0};
    coll::Trace t;
    w.solid->trace(from, to, none, none, w.mask, &t);
    if (t.start_solid || t.fraction >= 1.f) return false;
    *z = t.end[2];
    return true;
}

// [SDK] CNavArea::GetClosestPointOnArea.
void closest(const NavMesh& nav, int a, const float p[3], float out[3]) {
    const vnavfmt::VnavArea& r = nav.area(a);
    out[0] = fminf(fmaxf(p[0], r.x0), r.x1);
    out[1] = fminf(fmaxf(p[1], r.y0), r.y1);
    out[2] = nav.height(a, out[0], out[1]);
}

bool holds(const vnavfmt::VnavArea& r, const float p[3]) { return p[0] >= r.x0 && p[0] <= r.x1 && p[1] >= r.y0 && p[1] <= r.y1; }

// The part of the border towards `dir` that both areas share, `margin` clear of the sides of either that
// lead nowhere. [Bin] 0x104788d0: too narrow for that, it is the middle of what is left.
void doorway(const NavMesh& nav, int from, int to, int dir, float margin, float* lo, float* hi) {
    const vnavfmt::VnavArea& a = nav.area(from);
    const vnavfmt::VnavArea& b = nav.area(to);
    const bool ns = dir == vnavfmt::NAV_NORTH || dir == vnavfmt::NAV_SOUTH;
    const uint32_t low = ns ? vnavfmt::NAV_WEST : vnavfmt::NAV_NORTH, high = ns ? vnavfmt::NAV_EAST : vnavfmt::NAV_SOUTH;
    const float alo = (ns ? a.x0 : a.y0) + (nav.edge(from, low) ? margin : 0.f), ahi = (ns ? a.x1 : a.y1) - (nav.edge(from, high) ? margin : 0.f);
    const float blo = (ns ? b.x0 : b.y0) + (nav.edge(to, low) ? margin : 0.f), bhi = (ns ? b.x1 : b.y1) - (nav.edge(to, high) ? margin : 0.f);
    *lo = fmaxf(alo, blo);
    *hi = fminf(ahi, bhi);
    if (*lo > *hi) *lo = *hi = 0.5f * (*lo + *hi);
}

float border(const vnavfmt::VnavArea& a, int dir) {
    return dir == vnavfmt::NAV_NORTH ? a.y0 : dir == vnavfmt::NAV_SOUTH ? a.y1 : dir == vnavfmt::NAV_WEST ? a.x0 : a.x1;
}

float depth(const vnavfmt::VnavArea& a, int dir) { return (dir & 1) ? a.x1 - a.x0 : a.y1 - a.y0; }

// [Bin] 0x104b2690: where the way crosses into the next area: the nearest point of the border it can pass,
// then up to half its width into that area, so that it does not run along the edge.
void cross(const NavMesh& nav, const Shape& s, int from, const float at[3], int to, int dir, float out[3]) {
    float lo, hi;
    doorway(nav, from, to, dir, 0.5f * s.width + 5.f, &lo, &hi);
    const int along = (dir & 1) ? 1 : 0;  // the axis the border runs along
    out[along] = fminf(fmaxf(at[along], lo), hi);
    out[1 - along] = border(nav.area(from), dir);
    const float in = fminf(0.4f * depth(nav.area(to), dir), 0.5f * s.width);
    out[0] += kDir[dir][0] * in;
    out[1] += kDir[dir][1] * in;
}

// v0.66.6 [SDK] CNavArea::ComputePortal: the middle of the border two areas share. [Bin] 0x104116b0: a chaser
// keeps to a place of its own along it, up to 37 units from there, unless the way in is a narrow lane.
void portal(const NavMesh& nav, int from, int to, int dir, bool spread, int who, float out[3]) {
    float lo, hi;
    doorway(nav, from, to, dir, 0.f, &lo, &hi);
    const int along = (dir & 1) ? 1 : 0;
    out[along] = 0.5f * (lo + hi);
    out[1 - along] = border(nav.area(from), dir);
    if (!spread || nav.lane(to)) return;
    const float taste = fmodf(static_cast<float>(nav.area(from).nav_id) + static_cast<float>(nav.area(to).nav_id) + static_cast<float>(who), 6.2831853f);
    out[along] += cosf(taste) * fmaxf(fminf(0.5f * (hi - lo), 50.f) - 13.f, 0.f);
}

// [Bin] 0x10478b10: does the straight line from a to b stay within the doorway, half a hull before and
// behind the border?
bool fits(const NavMesh& nav, int from, int to, int dir, const float a[3], const float b[3], float half) {
    float lo, hi;
    doorway(nav, from, to, dir, half, &lo, &hi);
    const int along = (dir & 1) ? 1 : 0, over = 1 - along;
    const float d = b[over] - a[over];
    if (fabsf(d) < 0.01f) return false;
    const float edge = border(nav.area(from), dir);
    for (const float side : {half, -half}) {
        const float p = a[along] + (b[along] - a[along]) * (edge + side - a[over]) / d;
        if (p < lo || p > hi) return false;
    }
    return true;
}

// [SDK] Path::PostProcess.
void finish(Route* r) {
    std::vector<Segment>& seg = r->seg;
    const size_t n = seg.size();
    for (size_t i = 0; i + 1 < n; ++i) {
        for (int k = 0; k < 3; ++k) seg[i].forward[k] = seg[i + 1].pos[k] - seg[i].pos[k];
        seg[i].length = unit(seg[i].forward, 3);
        seg[i].curvature = 0;
    }
    for (size_t i = 1; i + 1 < n; ++i) {
        if (seg[i].kind != Kind::Ground) continue;
        float a[2] = {seg[i - 1].forward[0], seg[i - 1].forward[1]}, b[2] = {seg[i].forward[0], seg[i].forward[1]};
        unit(a, 2);
        unit(b, 2);
        const float c = 0.5f * (1.f - (a[0] * b[0] + a[1] * b[1]));
        seg[i].curvature = b[0] * -a[1] + b[1] * a[0] < 0 ? -c : c;
    }
    if (n >= 2) memcpy(seg[n - 1].forward, seg[n - 2].forward, sizeof seg[0].forward);
    if (n) seg[n - 1].length = seg[n - 1].curvature = 0;
}

}  // namespace

void sweep(const World& w, const float a[3], const float b[3], const float lo[3], const float hi[3], bool later, coll::Trace* tr) {
    int through[coll::World::kMaxSkip], n = 0;
    for (;;) {
        w.solid->trace(a, b, lo, hi, w.mask, tr);
        if (!w.thing || tr->model < 0 || (tr->fraction >= 1.f && !tr->start_solid) || n == coll::World::kMaxSkip) break;
        const Thing t = w.thing(tr->model);
        if (!t.open && !(later && t.breaks)) break;
        through[n++] = tr->model;
        w.solid->skip(through, n);
    }
    if (n) w.solid->skip(nullptr, 0);
}

constexpr uint32_t kNever = navm::kMeshTankOnly | navm::kMeshMobOnly | navm::kMeshPlayerClip;

// v0.67.0 the same rules as `cost` has.
bool Cost::can(NavMesh::Can* out) const {
    if (!hurry) return false;  // not through fire then: that comes and goes
    out->up = shape.step + shape.jump;
    out->down = shape.drop;
    out->shut = kNever;
    return true;
}

float Cost::taste_of(int who, uint32_t nav_id) { return cosf(fmodf(static_cast<float>(who) * static_cast<float>(nav_id), 6.2831853f)); }

float Cost::cost(int from, int to, const NavMesh::LadderLink* ladder, float up) const {
    if (nav->mesh_attr(to) & kNever) return -1.f;
    const bool fire = burns && burns(to);
    if (fire && !hurry) return -1.f;
    if (ladder) return 2.f * ladder->length;
    float a[3], b[3];
    nav->middle(from, a);
    nav->middle(to, b);
    float len = sqrtf(apart2(a, b));
    if (up > shape.step + shape.jump || -up > shape.drop) return -1.f;
    if (up > shape.jump) len *= 100.f;
    else if (up > shape.step) len *= 2.f;
    else if (-up > shape.step) len *= 1.f + (-up - shape.step) / (100.f - shape.step);
    float worst = 1.f;
    if (light) {
        const float l = light[to] / 255.f;
        if (l < 0.4f) worst = 1.f + (0.4f - l) * 5.f;
    }
    if (fire) worst = 100.f;
    if (water) {
        const float d = water(to);
        if (d > shape.step) worst = fmaxf(worst, d >= shape.jump ? 100.f : 10.f + 10.f * (d - shape.step) / (shape.jump - shape.step));
    }
    if (seen && !seen(to)) worst = fmaxf(worst, 10.f);
    return len * (worst + 10.f * (1.f + (taste ? taste[to] : taste_of(who, nav->area(to).nav_id))));
}

void straight(const World& w, const float feet[3], const float goal[3], Route* out) {
    out->clear();
    Segment a, b;
    memcpy(a.pos, feet, sizeof a.pos);
    memcpy(b.pos, goal, sizeof b.pos);
    if (w.nav && w.nav->ok()) {
        a.area = w.nav->nearest_area(feet, 10000.f);
        b.area = w.nav->nearest_area(goal, 10000.f);
        if (a.area >= 0) a.pos[2] = w.nav->height(a.area, feet[0], feet[1]);
        if (b.area >= 0) b.pos[2] = w.nav->height(b.area, goal[0], goal[1]);
    }
    out->seg = {a, b};
    out->whole = true;
    finish(out);
}

void lay(const World& w, const Shape& s, const std::vector<NavMesh::Step>& way, const float feet[3], const float goal[3], Route* out) {
    out->clear();
    if (way.empty()) return;
    const NavMesh& nav = *w.nav;
    std::vector<Segment>& seg = out->seg;
    const float hull = s.width + 5.f, half = 0.5f * hull;  // [SDK] a little wider than it is, to be safe
    for (const NavMesh::Step& st : way) {
        if (seg.size() + 1 >= static_cast<size_t>(kMaxSegments)) break;
        Segment g;
        g.area = st.area;
        g.how = st.how;
        g.link = st.link;
        seg.push_back(g);
    }
    Segment last;
    last.area = seg.back().area;
    memcpy(last.pos, goal, sizeof last.pos);
    seg.push_back(last);
    auto insert = [&](size_t at, const Segment& g) {
        if (seg.size() < static_cast<size_t>(kMaxSegments)) seg.insert(seg.begin() + static_cast<long>(at), g);
    };

    seg[0].how = NavMesh::kNoWay;
    seg[0].link = -1;
    if (holds(nav.area(seg[0].area), feet)) memcpy(seg[0].pos, feet, sizeof seg[0].pos);
    else nav.middle(seg[0].area, seg[0].pos);

    for (size_t i = 1; i < seg.size(); ++i) {
        const Segment& from = seg[i - 1];
        Segment& to = seg[i];
        if (to.how <= 3) {
            const int dir = to.how;
            if (w.cross == Cross::Near) cross(nav, s, from.area, from.pos, to.area, dir, to.pos);
            else portal(nav, from.area, to.area, dir, w.cross == Cross::Spread, w.who, to.pos);
            to.pos[2] = nav.height(from.area, to.pos[0], to.pos[1]);  // it walks out of that one
            const float drop = nav.height(from.area, from.pos[0], from.pos[1]) - nav.height(to.area, to.pos[0], to.pos[1]);
            if (drop <= s.step) continue;
            // Down a ledge: out from it until nothing is under its hull any more.
            const float lo[3] = {-half, -half, 0.f}, hi[3] = {half, half, s.crouch};
            float push = 0;
            for (; push <= 75.f; push += 0.25f * hull) {
                const float at[3] = {to.pos[0] + kDir[dir][0] * push, to.pos[1] + kDir[dir][1] * push, to.pos[2]};
                const float low[3] = {at[0], at[1], at[2] - s.step};
                coll::Trace t;
                w.solid->trace(at, low, lo, hi, vmapfmt::MASK_NPCSOLID, &t);  // for either team
                if (clear_of(t)) break;
            }
            const float top[3] = {to.pos[0] + kDir[dir][0] * push, to.pos[1] + kDir[dir][1] * push, to.pos[2]};
            float floor = 0;
            if (!floor_under(w, top, &floor) || top[2] <= floor + s.step) continue;
            if (i + 1 < seg.size()) {  // deeper than where it goes on: a chasm lies in between
                float m[3];
                nav.middle(seg[i + 1].area, m);
                if (floor + s.step <= m[2]) continue;
            }
            memcpy(to.pos, top, sizeof to.pos);
            to.kind = Kind::DropDown;
            Segment foot = to;
            foot.pos[2] = floor;
            foot.kind = Kind::Ground;
            insert(++i, foot);
        } else if (to.how == NavMesh::kLadderUp || to.how == NavMesh::kLadderDown) {
            const NavMesh::LadderLink& l = nav.ladder_links()[static_cast<size_t>(to.link)];
            const bool up = to.how == NavMesh::kLadderUp;
            memcpy(to.pos, up ? l.foot : l.head, sizeof to.pos);
            to.kind = up ? Kind::LadderUp : Kind::LadderDown;
        }
    }

    for (size_t i = 0; i + 1 < seg.size(); ++i) {
        const Segment a = seg[i];
        Segment& b = seg[i + 1];
        if (a.how != NavMesh::kNoWay && a.how > 3) continue;
        if (b.how > 3 || b.kind != Kind::Ground) continue;
        float to[3], from[3];
        closest(nav, b.area, a.pos, to);
        closest(nav, a.area, to, from);
        const float away = level2(to, from);
        if (away > sq(47.5f) && away > sq(0.5f * (to[2] - from[2]))) {
            // Areas that do not touch: a jump, from the nearest point of the one to the nearest of the other.
            float land[3], launch[3];
            closest(nav, b.area, b.pos, land);
            closest(nav, a.area, land, launch);
            float f[3] = {land[0] - launch[0], land[1] - launch[1], land[2] - launch[2]};
            unit(f, 3);
            Segment g = a;
            for (int k = 0; k < 3; ++k) b.pos[k] = land[k] + f[k] * half, g.pos[k] = launch[k] - f[k] * half;
            g.kind = Kind::Gap;
            insert(++i, g);
        } else if (to[2] - from[2] > s.step) {
            // A ledge: up to its foot, then on to the middle of what is above it.
            nav.middle(b.area, b.pos);
            Segment g = a;
            closest(nav, a.area, b.pos, g.pos);
            g.kind = Kind::ClimbUp;
            insert(++i, g);
        } else if (a.kind == Kind::Ground && !fits(nav, a.area, b.area, b.how, a.pos, b.pos, half)) {
            // [Bin] it would cut the corner: first to a point straight in front of the border.
            Segment g = a;
            const int dir = b.how;
            const float in = fminf(0.4f * depth(nav.area(a.area), dir), half);
            const vnavfmt::VnavArea& r = nav.area(b.area);
            memcpy(g.pos, b.pos, sizeof g.pos);
            const int over = (dir & 1) ? 0 : 1;
            const float near_side = dir == vnavfmt::NAV_NORTH ? r.y1 : dir == vnavfmt::NAV_SOUTH ? r.y0 : dir == vnavfmt::NAV_EAST ? r.x0 : r.x1;
            g.pos[over] = near_side - kDir[dir][over] * in;
            insert(++i, g);
        }
    }
    finish(out);
}

bool plan(const World& w, const Shape& s, const NavMesh::Toll& toll, const float feet[3], int start, const float goal[3], int goal_area,
          Route* out, bool part) {
    out->clear();
    if (!w.nav || !w.nav->ok()) {  // [Ours] a map without a mesh
        straight(w, feet, goal, out);
        return true;
    }
    const NavMesh& nav = *w.nav;
    if (start < 0) start = nav.nearest_area(feet, 10000.f);
    if (start < 0) return false;
    const int end = goal_area >= 0 ? goal_area : nav.nearest_area(goal, 200.f);
    if (start == end) {
        straight(w, feet, goal, out);
        return true;
    }
    if (!part && !nav.reachable(start, end, goal, toll, w.team)) return false;
    float to[3] = {goal[0], goal[1], goal[2]};
    if (end >= 0) to[2] = nav.height(end, goal[0], goal[1]);
    else floor_under(w, goal, &to[2]);
    std::vector<NavMesh::Step> way;
    const bool there = nav.search(start, end, goal, toll, w.team, &way);
    if (way.size() < 2) straight(w, feet, goal, out);
    else lay(w, s, way, feet, to, out);
    out->whole = there;
    return there;
}

bool passable(const World& w, const Shape& s, const float from[3], const float to[3], bool later, float* part) {
    if (part) *part = 0;
    if (to[2] - from[2] > s.jump + 0.1f) return false;
    const float r = 0.25f * s.width, lo[3] = {-r, -r, s.step}, hi[3] = {r, r, s.crouch};
    coll::Trace t;
    sweep(w, from, to, lo, hi, later, &t);
    if (part) *part = t.start_solid ? 0.f : t.fraction;
    return clear_of(t);
}

bool gap(const World& w, const Shape& s, const float at[3]) {
    const float a[3] = {at[0], at[1], at[2] + s.step}, b[3] = {at[0], at[1], at[2] - s.jump}, lo[3] = {-1, -1, 0}, hi[3] = {1, 1, 1};
    coll::Trace t;
    w.solid->trace(a, b, lo, hi, w.mask, &t);
    return clear_of(t);
}

namespace {

// [SDK] HasPotentialGap: on the way there, as far as it can be walked.
bool gap_between(const World& w, const Shape& s, const float from[3], const float to[3]) {
    float part = 0;
    passable(w, s, from, to, false, &part);
    float f[3] = {(to[0] - from[0]) * part, (to[1] - from[1]) * part, (to[2] - from[2]) * part};
    const float len = unit(f, 3), stride = 0.5f * s.width;
    for (float t = 0; t < len + stride; t += stride) {
        const float at[3] = {from[0] + f[0] * t, from[1] + f[1] * t, from[2] + f[2] * t};
        if (gap(w, s, at)) return true;
    }
    return false;
}

}  // namespace

void Walker::set(Route&& r) {
    route = std::move(r);
    goal = route.ok() ? 0 : -1;
    age_ = 0;
}

void Walker::drop() {
    route.clear();
    goal = -1;
}

void Walker::climbed() {
    if (goal >= 0 && goal + 1 < route.size()) ++goal;
}

void Walker::free(const float feet[3]) {
    stuck_ = false;
    stuck_since_ = anchored_ = tell_in_ = 0;
    memcpy(anchor_, feet, sizeof anchor_);
}

void Walker::reset(const float feet[3]) {
    jumping_ = landing_ = gap_ = left_ground_ = false;
    wait_in_ = avoid_in_ = skip_in_ = hold_in_ = 0;
    free(feet);
}

// [SDK] IsDiscontinuityAhead(CLIMB_UP): it is on a climb, or one comes within `range` of the way.
bool Walker::climb_ahead(const Here& h, float range) const {
    if (goal < 0) return false;
    if (goal > 0 && route.seg[static_cast<size_t>(goal - 1)].kind == Kind::ClimbUp) return true;
    float d = sqrtf(apart2(route.seg[static_cast<size_t>(goal)].pos, h.feet));
    for (int i = goal; i < route.size() && d < range; ++i) {
        if (route.seg[static_cast<size_t>(i)].kind == Kind::ClimbUp) return true;
        d += route.seg[static_cast<size_t>(i)].length;
    }
    return false;
}

bool Walker::ahead(Kind k) const {
    if (goal < 0) return false;
    if (goal > 0 && route.seg[static_cast<size_t>(goal - 1)].kind == k) return true;
    for (int i = goal; i < route.size(); ++i)
        if (route.seg[static_cast<size_t>(i)].kind == k) return true;
    return false;
}

// [SDK] MoveCursorToClosestPosition, GetCursorData: how sharply the way turns where it is, 0 to 1.
float Walker::curvature(const float feet[3]) const {
    float best = 1e30f, at = 0;
    int on = 0;
    for (int i = 0; i + 1 < route.size(); ++i) {
        const Segment& g = route.seg[static_cast<size_t>(i)];
        float t = 0;
        for (int k = 0; k < 3; ++k) t += (feet[k] - g.pos[k]) * g.forward[k];
        t = fminf(fmaxf(t, 0.f), g.length);
        const float p[3] = {g.pos[0] + g.forward[0] * t, g.pos[1] + g.forward[1] * t, g.pos[2] + g.forward[2] * t};
        const float d = apart2(p, feet);
        if (d < best) best = d, at = t, on = i;
    }
    if (route.size() < 2) return 0;
    const Segment& g = route.seg[static_cast<size_t>(on)];
    const float left = g.length - at, end = route.seg[static_cast<size_t>(on + 1)].curvature;
    const bool near_start = at < kInfluence, near_end = left < kInfluence;
    const float a = near_start ? g.curvature * (1.f - at / kInfluence) : 0.f, b = near_end ? end * (1.f - left / kInfluence) : 0.f;
    return near_start && near_end ? 0.5f * (a + b) : a + b;
}

// [Bin] 0x104b4fb0, PathFollower::IsAtGoal: is it done with the point it walks to?
bool Walker::at_goal(const World& w, const Shape& s, const Here& h) const {
    if (goal == 0) return true;
    const Segment& g = route.seg[static_cast<size_t>(goal)];
    const Segment& before = route.seg[static_cast<size_t>(goal - 1)];
    const Segment* n = next(goal);
    if (g.kind == Kind::DropDown) return !n || h.feet[2] - n->pos[2] < s.step;
    if (g.kind == Kind::ClimbUp) return !n || h.feet[2] > g.pos[2] + s.step;
    const float to[3] = {g.pos[0] - h.feet[0], g.pos[1] - h.feet[1], g.pos[2] - h.feet[2]};
    if (n) {  // past it, whether it touched it or not
        const bool off_ladder = before.kind == Kind::LadderUp || before.kind == Kind::LadderDown;
        const float px = g.forward[0] + (off_ladder ? 0.f : before.forward[0]), py = g.forward[1] + (off_ladder ? 0.f : before.forward[1]);
        if (to[0] * px + to[1] * py < 0.0001f && fabsf(to[2]) < s.stand) {
            if (to[2] < s.step) return true;
            if (passable(w, s, h.feet, n->pos, true) && !gap_between(w, s, h.feet, n->pos)) return true;
        }
    }
    return fabsf(to[0]) < 0.5f * s.width && fabsf(to[1]) < 0.5f * s.width;
}

// [Bin] 0x104b65c0, PathFollower::CheckProgress. False: the route has ended.
bool Walker::progress(const World& w, const Shape& s, const Here& h, Want* out) {
    // Points close by it can do without, ten times a second. Only for who looks ahead: by default nobody does.
    if (look_ahead > 0 && skip_in_ <= 0) {
        const int first = goal;
        int at = goal;
        float sum = 0;
        for (int k = 0; k < 3; ++k) {
            const Segment& g = route.seg[static_cast<size_t>(at)];
            if (g.kind != Kind::Ground || !h.on_ground) break;
            const float d2 = apart2(g.pos, h.feet);
            if (d2 >= sq(look_ahead)) break;
            const Segment* n = next(at);
            if (!n || n->kind != Kind::Ground) break;
            if (moving_[0] * n->forward[0] + moving_[1] * n->forward[1] <= 0.1f) break;  // no sharp turns
            if (goal != first && apart2(route.seg[static_cast<size_t>(goal)].pos, n->pos) < 576.f) {
                ++at;
                continue;
            }
            sum += sqrtf(d2);
            if (sum > 1.25f * look_ahead) break;
            skip_in_ = 0.1f;
            if (!passable(w, s, h.feet, n->pos, true) || gap_between(w, s, h.feet, n->pos)) break;
            goal = ++at;
        }
    }
    if (!at_goal(w, s, h)) return true;
    if (goal + 1 < route.size()) {
        ++goal;
        return true;
    }
    if (!h.on_ground) return true;
    out->arrived = true;
    drop();
    return false;
}

// [Bin] 0x104b56e0, PathFollower::LadderUpdate. True: the caller climbs.
bool Walker::ladder(const World& w, const Shape& s, const Here& h, Want* out) {
    const Segment& g = route.seg[static_cast<size_t>(goal)];
    const bool up = g.kind == Kind::LadderUp;
    if (!up && g.kind != Kind::LadderDown) return false;
    if (!h.on_ladder) {
        // At its other end already: on.
        const NavMesh::LadderLink& l = w.nav->ladder_links()[static_cast<size_t>(g.link)];
        if (up ? h.feet[2] > l.head[2] - s.step : h.feet[2] < l.foot[2] + s.step) {
            climbed();
            return false;
        }
        if (level2(g.pos, h.feet) >= sq(kLadderAlign)) return false;
    }
    out->ladder = goal;
    return true;
}

// [Bin] 0x104b73e0, PathFollower::Climbing: is something in the way that it can get onto? It looks for the
// lowest ledge, half a step at a time, and jumps for it. True: it has jumped.
bool Walker::climb(const World& w, const Shape& s, const Here& h, const float forward[3], Want* out) {
    if (jumping_ || h.busy || !h.on_ground || h.on_ladder) return false;
    const Segment& g = route.seg[static_cast<size_t>(goal)];
    const Segment* n = next(goal);
    float dir[2] = {forward[0], forward[1]};
    unit(dir, 2);
    float rise = -1.f;  // how high the ledge of a planned climb is
    if (g.kind == Kind::ClimbUp && n && n->area >= 0) {
        float at[3];
        closest(*w.nav, n->area, h.feet, at);
        dir[0] = at[0] - h.feet[0];
        dir[1] = at[1] - h.feet[1];
        rise = at[2] - h.feet[2];
        unit(dir, 2);
    }
    if (w.nav && ((g.area >= 0 && (w.nav->mesh_attr(g.area) & navm::kMeshStairs)) || (h.area >= 0 && (w.nav->mesh_attr(h.area) & navm::kMeshStairs)))) return false;
    if (goal == 0) return false;
    // Nothing between here and the point it walks to: it does not climb what it can walk under.
    float to[3] = {g.pos[0] - h.feet[0], g.pos[1] - h.feet[1], g.pos[2] - h.feet[2]};
    const float flat = sqrtf(sq(to[0]) + sq(to[1])), whole = unit(to, 3);
    const float part = flat > 0 ? fmaxf(flat - 0.25f * s.width, 0.f) / flat * whole : 0.f;
    if (to[2] < s.slope && !stuck_ && g.kind != Kind::ClimbUp) {
        const float end[3] = {h.feet[0] + to[0] * part, h.feet[1] + to[1] * part, h.feet[2] + to[2] * part};
        if (passable(w, s, h.feet, end, false)) return false;
    }
    bool planned = false;  // a climb on the way within 150
    for (int i = goal - 1; i < route.size() && !planned; ++i) {
        if (i >= goal && level2(route.seg[static_cast<size_t>(i)].pos, h.feet) > 22500.f) break;
        planned = route.seg[static_cast<size_t>(i)].kind == Kind::ClimbUp;
    }

    const float half = 0.5f * s.width, reach = s.width;
    const float over[3] = {-half, -half, s.step + 0.1f}, body[3] = {half, half, s.crouch + 0.1f};
    const float lo[3] = {-half, -half, 0.f}, hi[3] = {half, half, s.crouch};
    coll::Trace t;
    float feet[3] = {h.feet[0], h.feet[1], h.feet[2]};
    // How high it could rise here; under a lip, from a quarter of its width farther back.
    const float up[3] = {feet[0], feet[1], feet[2] + s.jump};
    sweep(w, feet, up, over, body, false, &t);
    float room = t.start_solid ? 0.f : t.fraction;
    if (!clear_of(t)) {
        const float back[3] = {feet[0] - dir[0] * 0.25f * s.width, feet[1] - dir[1] * 0.25f * s.width, feet[2]};
        const float top[3] = {back[0], back[1], back[2] + s.jump};
        sweep(w, back, top, over, body, false, &t);
        if (!t.start_solid && t.fraction > room) {
            room = t.fraction;
            memcpy(feet, back, sizeof feet);
        }
    }
    const float highest = room * s.jump;
    if (highest <= s.step) return false;
    const float front[3] = {feet[0] + dir[0] * reach, feet[1] + dir[1] * reach, feet[2]};
    const float tall[3] = {half, half, highest};
    sweep(w, feet, front, over, tall, false, &t);
    if (t.fraction >= 1.f || t.start_solid) return false;
    const int obstacle = t.model;
    Thing thing = obstacle >= 0 && w.thing ? w.thing(obstacle) : Thing();
    if (obstacle < 0) thing.loose = w.solid->loose_prop(t.brush);
    if (obstacle >= 0 && !thing.climb) return false;

    float deep = half;  // so much of it must fit on top
    if (g.kind == Kind::ClimbUp && n && n->area >= 0) {
        const vnavfmt::VnavArea& r = w.nav->area(n->area);
        const float dx = fminf(fabsf(dir[0]) * half, r.x1 - r.x0), dy = fminf(fabsf(dir[1]) * half, r.y1 - r.y0);
        deep = fminf(deep, sqrtf(dx * dx + dy * dy));
    }
    const float rung = 0.5f * s.step;
    float height = s.step + 0.1f, far = reach, wall = 0, ledge[3] = {0, 0, 0};
    bool slope = true, walled = false, last = false;
    for (;;) {
        const float a[3] = {feet[0], feet[1], feet[2] + height}, b[3] = {feet[0] + dir[0] * far, feet[1] + dir[1] * far, feet[2] + height};
        sweep(w, a, b, lo, hi, false, &t);
        const bool hit = t.start_solid || t.fraction < 1.f;
        if (slope && hit && (t.start_solid || t.normal[2] < kFlat)) slope = false;  // a wall, not a ramp
        if (!t.start_solid) {
            const float in = far * t.fraction;
            if (!walled && !hit) {
                if (height > s.crouch && !planned) return false;  // over its head: it can go under
            } else {
                if (walled && in - wall >= deep) {
                    // Room for it past the wall below: is there a floor under it?
                    const float at[3] = {t.end[0], t.end[1], t.end[2]}, down[3] = {at[0], at[1], at[2] - rung};
                    sweep(w, at, down, lo, hi, false, &t);
                    const bool stands = !t.all_solid && t.fraction < 1.f && t.normal[2] >= kFlat;
                    const bool wrong = rise > 0 && t.model < 0 && fabsf(t.end[2] - feet[2] - rise) > s.crouch;  // another ledge than the planned one
                    if (stands && !wrong) {
                        memcpy(ledge, t.end, sizeof ledge);
                        break;
                    }
                }
                walled = true;
                wall = in;
                far = fmaxf(reach, deep + 0.1f + in);
            }
        }
        if (last) return false;
        height += rung;
        if (height >= highest) {
            height = highest;
            last = true;
        }
    }
    if (slope) return false;
    // Its very edge: back until the floor ends, then half its width on.
    const float good[3] = {ledge[0], ledge[1], ledge[2]};
    float at[3] = {ledge[0], ledge[1], ledge[2]};
    for (float back = 4.f; back < s.width; back += 4.f) {
        at[0] -= 4.f * dir[0];
        at[1] -= 4.f * dir[1];
        const float down[3] = {at[0], at[1], at[2] - rung};
        sweep(w, at, down, lo, hi, false, &t);
        if (t.fraction >= 1.f || t.start_solid || t.normal[2] < kFlat) break;
        memcpy(ledge, t.end, sizeof ledge);
    }
    ledge[0] += dir[0] * half;
    ledge[1] += dir[1] * half;
    sweep(w, good, ledge, lo, hi, false, &t);
    memcpy(ledge, t.end, sizeof ledge);
    const float above[3] = {ledge[0], ledge[1], ledge[2] + 18.f};
    sweep(w, above, ledge, lo, hi, false, &t);
    if (!t.start_solid) memcpy(ledge, t.end, sizeof ledge);

    if (s.climber) {  // [Bin] 0x103fb020: whenever there is one
        out->climb = true;
        memcpy(out->up, dir, sizeof out->up);
        memcpy(out->spot, ledge, sizeof out->spot);
        return true;
    }
    // [Bin] 0x104bc030: not without need: a climb on the way within 75, a loose thing, or it is stuck.
    if (!climb_ahead(h, 75.f) && !thing.loose && !stuck_) return false;
    memcpy(land_at_, ledge, sizeof land_at_);
    landing_ = true;
    gap_ = left_ground_ = false;
    jumping_ = true;
    jump_for_ = 0.5f;
    out->jump = true;
    return true;
}

// [SDK] PathFollower::JumpOverGaps.
bool Walker::leap(const World& w, const Shape& s, const Here& h, float range, Want* out) {
    if (jumping_ || h.busy || h.on_ladder || !h.on_ground || h.ducked || goal <= 0) return false;
    int at = -1;
    if (route.seg[static_cast<size_t>(goal - 1)].kind == Kind::Gap) at = goal - 1;
    for (int i = goal; at < 0 && i < route.size() && range <= 2.f * s.width; ++i) {
        if (route.seg[static_cast<size_t>(i)].kind == Kind::Gap) at = i;
        range += route.seg[static_cast<size_t>(i)].length;
    }
    if (at < 0 || !next(at)) return false;
    const Segment& g = route.seg[static_cast<size_t>(at)];
    const float edge[3] = {h.feet[0] + g.forward[0] * 0.5f * s.width, h.feet[1] + g.forward[1] * 0.5f * s.width, h.feet[2] + g.forward[2] * 0.5f * s.width};
    if (!gap(w, s, edge)) return false;
    goal = at + 1;
    if (s.climber) {
        out->leap = true;
        memcpy(out->spot, route.seg[static_cast<size_t>(goal)].pos, sizeof out->spot);
        return true;
    }
    memcpy(land_at_, route.seg[static_cast<size_t>(goal)].pos, sizeof land_at_);
    landing_ = gap_ = true;
    left_ground_ = false;
    jumping_ = true;
    jump_for_ = 0.5f;
    out->jump = out->leap = true;
    return true;
}

// [Bin] 0x104b6a30, PathFollower::Avoid: two feelers a quarter of its width to either side; what they meet it
// steps round.
void Walker::avoid(const World& w, const Shape& s, const Here& h, bool busy, const float forward[3], const float left[3], float to[3]) {
    if (avoid_in_ > 0) return;
    avoid_in_ = 0.5f;
    if (busy || !h.on_ground) return;
    if (w.nav && h.area >= 0 && (w.nav->mesh_attr(h.area) & navm::kMeshPrecise)) return;
    const float size = 0.25f * s.width, offset = size + 2.f, range = 50.f;
    const float lo[3] = {-size, -size, s.step + 0.1f}, hi[3] = {size, size, s.crouch};
    float met[2];
    Thing leaf;
    for (int k = 0; k < 2; ++k) {
        const float side = k == 0 ? offset : -offset;
        const float a[3] = {h.feet[0] + left[0] * side, h.feet[1] + left[1] * side, h.feet[2] + left[2] * side};
        const float b[3] = {a[0] + forward[0] * range, a[1] + forward[1] * range, a[2] + forward[2] * range};
        coll::Trace t;
        sweep(w, a, b, lo, hi, true, &t);  // what it breaks it walks at
        met[k] = t.start_solid ? 1.f : 1.f - t.fraction;
        if (met[k] > 0 && !leaf.leaf && t.model >= 0 && w.thing) {
            const Thing th = w.thing(t.model);
            if (th.leaf) leaf = th;
        }
    }
    if (met[0] <= 0 && met[1] <= 0) return;
    if (leaf.leaf && met[0] > 0 && met[1] > 0) {
        to[0] = leaf.round[0];
        to[1] = leaf.round[1];
        avoid_in_ = 0;  // looked at again next time
        return;
    }
    float turn;  // to the right is less than 0
    if (met[0] <= 0) turn = -met[1];
    else if (met[1] <= 0) turn = met[0];
    else if (fabsf(met[1] - met[0]) < 0.01f) return;
    else turn = met[1] > met[0] ? -met[1] : met[0];
    avoid_in_ = 0;
    float d[3];
    for (int k = 0; k < 3; ++k) d[k] = 0.5f * forward[k] - left[k] * turn;
    unit(d, 3);
    for (int k = 0; k < 3; ++k) to[k] = h.feet[k] + 100.f * d[k];
}

// [Bin] 0x104b9180, PathFollower::Update.
void Walker::follow(const World& w, const Shape& s, const Here& h, uint32_t* rng, Want* out, float sum[2], int* asks) {
    (void)rng;
    if (!has_route() || wait_in_ > 0) return;
    if (ladder(w, s, h, out)) return;
    const Segment* g = &route.seg[static_cast<size_t>(goal)];
    speed_ = !h.on_ground || g->kind == Kind::Gap ? s.run : s.run + fabsf(curvature(h.feet)) * (s.walk - s.run);
    if (!progress(w, s, h, out)) return;
    auto lose = [&](const char* why) {
        out->lost = why;
        drop();
    };
    g = &route.seg[static_cast<size_t>(goal)];
    const Segment* n = next(goal);
    const float* aim = g->kind == Kind::ClimbUp && n ? n->pos : g->pos;
    float forward[3] = {aim[0] - h.feet[0], aim[1] - h.feet[1], 0.f};
    float range = unit(forward, 2);
    if (range <= 1e-6f) return lose("it stands on the spot");
    // Along the floor.
    const float side[3] = {-forward[1], forward[0], 0.f};
    const float* up = h.floor;
    forward[0] = side[1] * up[2];
    forward[1] = -side[0] * up[2];
    forward[2] = side[0] * up[1] - side[1] * up[0];
    if (!climb(w, s, h, forward, out)) leap(w, s, h, range, out);
    const bool busy = jumping_ || h.busy || out->climb || out->leap;

    g = &route.seg[static_cast<size_t>(goal)];
    n = next(goal);
    const bool stairs = w.nav && h.area >= 0 && (w.nav->mesh_attr(h.area) & navm::kMeshStairs);
    const bool on_foot = g->kind != Kind::LadderUp && g->kind != Kind::LadderDown;
    if (on_foot && !busy && !stairs && g->pos[2] > h.feet[2] + s.jump && (stuck_ || level2(g->pos, h.feet) < 625.f)) {
        // Far above it: it fell off, unless the point after that can be walked to.
        if (stuck_ || !n || n->pos[2] - h.feet[2] > s.jump || !passable(w, s, h.feet, n->pos, true)) return lose("it fell off");
    }
    float to[3] = {g->pos[0], g->pos[1], g->pos[2]};
    float f[3] = {to[0] - h.feet[0], to[1] - h.feet[1], 0.f};
    range = unit(f, 2);
    const float left[3] = {-f[1], f[0], 0.f};
    if (n && (range > 50.f || g->kind != Kind::ClimbUp)) avoid(w, s, h, busy, f, left, to);
    if (h.on_ground) {
        out->look = true;
        out->at[0] = to[0];
        out->at[1] = to[1];
    }
    out->ask = true;
    memcpy(out->to, to, sizeof out->to);
    float d[2] = {to[0] - h.feet[0], to[1] - h.feet[1]};
    unit(d, 2);
    sum[0] += d[0];
    sum[1] += d[1];
    ++*asks;
}

// [Bin] 0x104af7f0, ILocomotion::StuckMonitor.
void Walker::watch(const float feet[3], float dt, bool asked, bool* stuck_now) {
    idle_ = asked ? 0.f : idle_ + dt;
    if (idle_ > 0.25f) {  // it does not want to move
        memcpy(anchor_, feet, sizeof anchor_);
        anchored_ = 0;
        return;
    }
    const bool away = apart2(feet, anchor_) > sq(kStuckRadius);
    if (stuck_) {
        stuck_since_ += dt;
        if (away) return free(feet);
        if ((tell_in_ -= dt) <= 0) tell_in_ = 1.f, *stuck_now = true;
        return;
    }
    anchored_ += dt;
    if (away) {
        memcpy(anchor_, feet, sizeof anchor_);
        anchored_ = 0;
    } else if (anchored_ > kStuckRadius / (0.1f * speed_ + 0.1f)) {
        stuck_ = *stuck_now = true;
        stuck_since_ = 0;
        tell_in_ = 1.f;
    }
}

void Walker::step(const World& w, const Shape& s, const Here& h, uint32_t* rng, Want* out, bool walk) {
    *out = Want();
    age_ += h.dt;
    for (float* t : {&avoid_in_, &wait_in_, &skip_in_, &jump_for_, &hold_in_}) *t = fmaxf(*t - h.dt, 0.f);
    float moved[2] = {h.vel[0], h.vel[1]};
    if (h.motion) memcpy(moving_, h.motion, sizeof moving_);
    else if (unit(moved, 2) > 10.f) memcpy(moving_, moved, sizeof moving_);
    if (jumping_ && jump_for_ <= 0 && h.on_ground) jumping_ = false;

    float sum[2] = {0, 0};
    int asks = 0;
    if (walk) follow(w, s, h, rng, out, sum, &asks);
    out->speed = speed_;
    if (out->ladder >= 0) {
        free(h.feet);
        return;
    }
    if (landing_) {  // on its way through the air
        if (left_ground_) {
            if (h.on_ground) landing_ = gap_ = false;
        } else {
            if (!jumping_) jumping_ = out->jump = true, jump_for_ = 0.5f;
            if (!h.on_ground) left_ground_ = true;
            if (gap_) out->leap = true;
        }
        float d[2] = {land_at_[0] - h.feet[0], land_at_[1] - h.feet[1]};
        if (landing_ && unit(d, 2) > 1e-3f) {
            sum[0] += d[0];
            sum[1] += d[1];
            ++asks;
            if (out->leap) memcpy(out->dir, d, sizeof d);
        }
    }
    // [Bin] SurvivorLocomotion::Update: it does not step into fire or acid it has just been burnt by, but
    // waits two or three seconds and looks again.
    if (h.edge_of_fire && asks && hold_in_ <= 0) {
        uint32_t x = *rng ? *rng : 1u;
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        *rng = x;
        hold_in_ = 2.f + static_cast<float>(x & 0xFFFF) / 65535.f;
    }
    if (hold_in_ > 0 && h.on_ground) {
        out->jump = out->leap = false;
        free(h.feet);
        return;
    }
    if (asks) {
        out->go = unit(sum, 2) > 1e-4f;
        if (!out->leap) memcpy(out->dir, sum, sizeof out->dir);
    }
    if (!s.climber) watch(h.feet, h.dt, asks > 0, &out->stuck);
}

void Walker::rest(const Here& h) {
    age_ += h.dt;
    for (float* t : {&avoid_in_, &wait_in_, &skip_in_, &jump_for_, &hold_in_}) *t = fmaxf(*t - h.dt, 0.f);
    if (h.motion) memcpy(moving_, h.motion, sizeof moving_);
}

void keys(const float dir[2], float yaw_deg, float* forward, float* right) {
    const float y = yaw_deg * 0.017453293f, c = cosf(y), n = sinf(y);
    const float ahead = dir[0] * c + dir[1] * n, side = dir[0] * n - dir[1] * c;
    *forward = ahead > 0.25f ? 1.f : ahead < -0.25f ? -1.f : 0.f;
    *right = side >= 0.25f ? 1.f : side <= -0.25f ? -1.f : 0.f;
}

bool unstick(const World& w, const Shape& s, const Walker& me, const float feet[3], const Mate* mates, int n, uint32_t* rng, float out[3],
             bool* along) {
    const float r = 0.5f * s.width, lo[3] = {-r, -r, 0.f}, hi[3] = {r, r, s.stand};
    auto room = [&](const float at[3]) {
        coll::Trace t;
        w.solid->trace(at, at, lo, hi, w.mask, &t);
        return !t.start_solid;
    };
    if (along) *along = false;
    if (me.has_route())
        for (int i = me.goal, k = 0; i < me.route.size() && k < 3; ++i, ++k) {
            const float* p = me.route.seg[static_cast<size_t>(i)].pos;
            if (apart2(p, feet) < sq(50.f)) continue;
            const float at[3] = {p[0], p[1], p[2] + 18.f};
            if (!room(at)) continue;
            memcpy(out, at, sizeof at);
            if (along) *along = true;
            return true;
        }
    int order[16];
    n = n > 16 ? 16 : n;
    for (int i = 0; i < n; ++i) order[i] = i;
    for (int i = n - 1; i > 0; --i) {
        uint32_t x = *rng ? *rng : 1u;
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        *rng = x;
        std::swap(order[i], order[x % static_cast<uint32_t>(i + 1)]);
    }
    for (int i = 0; i < n; ++i) {
        const Mate& m = mates[order[i]];
        if (!room(m.feet)) continue;
        memcpy(out, m.feet, sizeof m.feet);
        if (!m.hanging) {
            const float y = m.yaw * 0.017453293f;
            out[0] -= 10.f * cosf(y);
            out[1] -= 10.f * sinf(y);
        }
        return true;
    }
    return false;
}

}  // namespace bpath

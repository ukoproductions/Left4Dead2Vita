// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "zombie_loco.h"

#include <math.h>
#include <string.h>

namespace zloco {

namespace {

constexpr float kRad = 0.017453293f;

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

float unit(float* v, int n) {
    float l = 0;
    for (int i = 0; i < n; ++i) l += v[i] * v[i];
    l = sqrtf(l);
    if (l > 1e-6f)
        for (int i = 0; i < n; ++i) v[i] /= l;
    else
        for (int i = 0; i < n; ++i) v[i] = 0;
    return l;
}

float apart2(const float a[3], const float b[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

float yaw_of(float x, float y) { return x == 0 && y == 0 ? 0.f : atan2f(y, x) / kRad; }

float wrap180(float a) {
    a = fmodf(a + 180.f, 360.f);
    return a < 0 ? a + 180.f : a - 180.f;
}

// A box swept past another that stands still. [SDK] the engine keeps 1/32 of a unit off what it meets.
bool sweep_box(const float a[3], const float b[3], const float lo[3], const float hi[3], const Body& o, float* fraction, float normal[3], bool* inside) {
    float enter = -1.f, leave = 1.f;
    int axis = -1;
    bool out = false;
    for (int k = 0; k < 3; ++k) {
        const float mn = o.mins[k] - hi[k], mx = o.maxs[k] - lo[k], d = b[k] - a[k];
        if (a[k] <= mn || a[k] >= mx) out = true;
        if (fabsf(d) < 1e-6f) {
            if (a[k] <= mn || a[k] >= mx) return false;
            continue;
        }
        const float from = d > 0 ? mn - a[k] : a[k] - mx, len = fabsf(d);  // how far off its near side is
        const float e = (from - 0.03125f) / len, l = ((d > 0 ? mx - a[k] : a[k] - mn)) / len;
        if (from >= 0 && e > enter) enter = e, axis = k;
        if (l < leave) leave = l;
        if (from < 0 && l <= 0) return false;
    }
    if (!out) {
        *inside = true;
        *fraction = 0;
        return true;
    }
    if (axis < 0 || enter >= 1.f || enter > leave) return false;
    *inside = false;
    *fraction = enter < 0 ? 0 : enter;
    normal[0] = normal[1] = normal[2] = 0;
    normal[axis] = b[axis] > a[axis] ? -1.f : 1.f;
    return true;
}

}  // namespace

struct Legs::Hit {
    float fraction = 1.f, end[3] = {0, 0, 0}, normal[3] = {0, 0, 0};
    bool start_solid = false, loose = false;
    int model = -1, who = -1;
};

float Legs::height() const { return posture == Posture::Crouch ? kCrouch : posture == Posture::Lie ? kLie : kStand; }

void Legs::reset(const float at[3], float yaw_deg, float run_speed) {
    *this = Legs();
    memcpy(feet, at, sizeof feet);
    memcpy(last_ok_, at, sizeof last_ok_);
    yaw = wrap180(yaw_deg);
    run = want = run_speed;
}

void Legs::shift(const float by[3]) {
    for (int k = 0; k < 3; ++k) feet[k] += by[k], last_ok_[k] += by[k], ledge_[k] += by[k];
}

void Legs::approach(const float goal[3], float weight) {
    for (int k = 0; k < 3; ++k) sum_[k] += (goal[k] - feet[k]) * weight;
    weight_ += weight;
    pose_again_ = true;
    asked_ = true;
}

void Legs::face(const float at[2]) {
    const float d = wrap180(yaw_of(at[0] - feet[0], at[1] - feet[1]) - yaw), most = yaw_rate * kStep;
    yaw = wrap180(yaw + (d > most ? most : d < -most ? -most : d));
}

void Legs::face_now(float yaw_deg) { yaw = wrap180(yaw_deg); }

void Legs::note(const Hit& h, const float a[3], const float b[3]) {
    for (int i = 0; i < touch_n; ++i)
        if (touch[i].model == h.model && touch[i].who == h.who && (h.model >= 0 || h.who >= 0 || dot(touch[i].normal, h.normal) > 0.99f)) return;
    if (touch_n >= 4) return;
    Touch& t = touch[touch_n++];
    t = Touch();
    t.model = h.model;
    t.who = h.who;
    t.start_solid = h.start_solid;
    memcpy(t.normal, h.normal, sizeof t.normal);
    t.dir[0] = b[0] - a[0];
    t.dir[1] = b[1] - a[1];
    unit(t.dir, 2);
}

// [Bin] 0x103f94e0, DetectCollision: what is in the way, the survivors among it. What is next to nothing
// breaks, and it runs on through it.
bool Legs::meet(const Scene& w, const float a[3], const float b[3], const float lo[3], const float hi[3], Hit* h) {
    int skip[1 + 4], n = 0;
    if (through_for_ > 0 && through_ >= 0) skip[n++] = through_;
    for (int i = 0; i < burst_n; ++i) skip[n++] = burst[i];
    const coll::World& c = *w.way->solid;
    coll::Trace t;
    for (;;) {
        if (n) c.skip(skip, n);
        c.trace(a, b, lo, hi, w.way->mask, &t);
        if (t.model < 0 || !w.way->thing || (t.fraction >= 1.f && !t.start_solid) || burst_n >= 4 || n >= 5) break;
        const bpath::Thing thing = w.way->thing(t.model);
        if (!thing.thin || (thing.guarded && w.calm)) break;
        burst[burst_n++] = skip[n++] = t.model;
    }
    if (n) c.skip(nullptr, 0);
    *h = Hit();
    h->fraction = t.start_solid ? 0.f : t.fraction;
    h->start_solid = t.start_solid;
    memcpy(h->end, t.start_solid ? a : t.end, sizeof h->end);
    memcpy(h->normal, t.normal, sizeof h->normal);
    if (h->start_solid || h->fraction < 1.f) h->model = t.model;
    h->loose = h->model < 0 && c.loose_prop(t.brush);
    for (int i = 0; i < w.body_n; ++i) {
        float f, nrm[3] = {0, 0, 0};
        bool inside = false;
        if (!sweep_box(a, b, lo, hi, w.bodies[i], &f, nrm, &inside) || h->start_solid || (!inside && f >= h->fraction)) continue;
        h->fraction = f;
        h->start_solid = inside;
        for (int k = 0; k < 3; ++k) h->end[k] = a[k] + (b[k] - a[k]) * f;
        memcpy(h->normal, nrm, sizeof h->normal);
        h->model = -1;
        h->loose = false;
        h->who = w.bodies[i].who;
    }
    if (h->fraction >= 1.f && !h->start_solid) return false;
    note(*h, a, b);
    return true;
}

// Could it go that way, but for the survivors and what it can go through?
bool Legs::free_way(const Scene& w, const float a[3], const float b[3], const float lo[3], const float hi[3]) const {
    coll::Trace t;
    bpath::sweep(*w.way, a, b, lo, hi, false, &t);
    return t.fraction >= 1.f && !t.start_solid;
}

// [Bin] 0x103f9850, ResolveCollision: from where it is towards `goal`, sliding along what it meets; it ducks
// under what it can duck under, and stands up again when there is room.
void Legs::slide(const Scene& w, const float goal[3], float out[3]) {
    const float half = 0.5f * kWidth;
    if (pose_again_ && posture != Posture::Stand && posture != Posture::Crouch) pose_again_ = false;
    const bool down_ladder = ladder >= 0 && !ladder_up;
    float lo[3] = {-half, -half, falling || down_ladder ? 0.f : kStepUp};
    float hi[3] = {half, half, pose_again_ ? kStand : height()};
    if (lo[2] >= hi[2]) lo[2] = hi[2] - 2.f;
    bool tall = pose_again_;
    Posture pose = Posture::Stand;
    float to[3] = {goal[0], goal[1], goal[2]};
    int tries = 3;
    Hit h;
    for (;;) {
        if (!meet(w, feet, to, lo, hi, &h)) {
            h.start_solid = false;
            memcpy(out, to, 3 * sizeof(float));
            break;
        }
        if (!h.start_solid && apart2(to, h.end) < 1.f) {
            memcpy(out, h.end, 3 * sizeof(float));
            break;
        }
        if (tall) {
            tall = false;
            pose = wanted;
            bool duck = pose == Posture::Crouch;
            if (h.who < 0) {
                const float low[3] = {half, half, kCrouch};
                if (!duck && free_way(w, feet, to, lo, low)) duck = true;
            } else if (duck && free_way(w, feet, to, lo, hi)) {
                duck = false;
                pose = Posture::Stand;
            }
            if (duck) {
                pose = Posture::Crouch;
                hi[2] = kCrouch;
                if (lo[2] >= hi[2]) lo[2] = hi[2] - 2.f;
                continue;
            }
        }
        if (h.start_solid) {
            if (h.model >= 0 && w.way->thing && w.way->thing(h.model).loose) {
                through_ = h.model;
                through_for_ = 1.f;
            }
            memcpy(out, last_ok_, 3 * sizeof(float));
            break;
        }
        if (--tries <= 0) {
            memcpy(out, h.end, 3 * sizeof(float));
            break;
        }
        float n[3] = {h.normal[0], h.normal[1], h.normal[2]};
        if (n[2] < 0) {
            n[2] = 0;
            unit(n, 3);
        }
        float move[3], rest[3];
        for (int k = 0; k < 3; ++k) {
            move[k] = to[k] - feet[k];
            rest[k] = move[k] * (1.f - h.fraction);
        }
        if (!clip_z_ && n[2] < kSlope && move[2] > 0) {  // not up a wall
            move[2] = n[2] = 0;
            unit(n, 3);
        }
        const float into = dot(rest, n);
        float next[3];
        for (int k = 0; k < 3; ++k) next[k] = feet[k] + move[k] - n[k] * into;
        if (apart2(next, h.end) < 1.f) {
            memcpy(out, h.end, 3 * sizeof(float));
            break;
        }
        memcpy(to, next, sizeof to);
    }
    if (!h.start_solid) memcpy(last_ok_, out, sizeof last_ok_);
    if (pose_again_) {
        pose_again_ = false;
        if (posture != pose) posture = wanted = pose;
    }
}

// [Bin] 0x103fa630, UpdatePosition, with 0x103fa320 in front: those it runs in each other push it aside.
void Legs::place(const Scene& w, const float to[3]) {
    float goal[3] = {to[0], to[1], to[2]};
    if (ladder < 0 && !busy && on_ground && trying()) {
        float sum[2] = {0, 0}, weight = 0;
        for (int i = 0; i < w.near_n; ++i) {
            float d[2] = {w.near[i][0] - feet[0], w.near[i][1] - feet[1]};
            const float r = unit(d, 2);
            if (r >= kWidth) continue;
            bool known = met_n >= 4;
            for (int q = 0; q < met_n; ++q) known = known || met[q] == i;
            if (!known) met[met_n++] = i;
            const float k = 1.f + 2.f * (kWidth - r) / kWidth;
            sum[0] -= d[0] * k;
            sum[1] -= d[1] * k;
            weight += k;
        }
        if (weight > 0) {
            goal[0] += sum[0] / weight * 3.f;
            goal[1] += sum[1] / weight * 3.f;
        }
    }
    float at[3];
    slide(w, goal, at);
    memcpy(feet, at, sizeof feet);
}

int Legs::climb_up(const Scene& w, const float ledge[3], const float dir[2]) {
    if (!on_ground || climbing) return 0;
    const float h = ledge[2] - feet[2];
    int clip = 24;
    while (clip < 168 && h >= static_cast<float>(clip) + 6.f) clip += 12;
    // The wall: from above it back towards it until that is outside, then on into it.
    const float a = kStepUp + 0.1f, lo[3] = {-1.f, -1.f, fminf(a, h)}, hi[3] = {1.f, 1.f, fmaxf(a, h)};
    const float beyond[3] = {feet[0] + dir[0] * 10.f * kWidth, feet[1] + dir[1] * 10.f * kWidth, feet[2]};
    coll::Trace t;
    bool found = false;
    for (float back = 0; back < 3.f * kWidth && !found; back += 0.5f * kWidth) {
        const float from[3] = {ledge[0] - dir[0] * back, ledge[1] - dir[1] * back, feet[2]};
        bpath::sweep(*w.way, from, beyond, lo, hi, false, &t);
        found = !t.start_solid && t.fraction < 1.f;
    }
    if (!found) {
        halt();
        return 0;
    }
    float n[2] = {t.normal[0], t.normal[1]};
    unit(n, 2);
    // Out from it until there is room for the whole body to rise.
    const float half = 0.5f * kWidth, blo[3] = {-half, -half, kStepUp + 0.1f}, bhi[3] = {half, half, height()};
    float base[3] = {ledge[0], ledge[1], feet[2]};
    for (float off = 0; off <= 3.f * kWidth; off += 0.25f * kWidth) {
        const float low[3] = {ledge[0] + n[0] * off, ledge[1] + n[1] * off, feet[2]}, top[3] = {low[0], low[1], ledge[2]};
        bpath::sweep(*w.way, low, top, blo, bhi, false, &t);
        if (t.start_solid || t.fraction < 1.f) continue;
        base[0] = low[0];
        base[1] = low[1];
        break;
    }
    yaw = yaw_of(-n[0], -n[1]);
    // The clip goes up its own height, no more and no less: it starts as much higher or lower.
    base[2] += h - static_cast<float>(clip);
    pose_again_ = asked_ = true;
    place(w, base);
    return clip;
}

void Legs::climbs(const float ledge[3]) {
    busy = climbing = true;
    over_gap = false;
    memcpy(ledge_, ledge, sizeof ledge_);
    if (posture == Posture::Stand) posture = wanted = Posture::Crouch;
    on_ground = false;
    ground = -1;
    left_ground = true;
}

void Legs::jump_gap(const float land[3]) {
    if (!on_ground) return;
    float d[3] = {land[0] - feet[0], land[1] - feet[1], 0.f};
    const float far = unit(d, 3);
    const float up = fminf(land[2] - feet[2], 0.9f * far);
    const float speed = 1.41423f * far / sqrtf(fmaxf(2.f * (far - up) / kGravity, 1e-6f));
    d[2] = 1.f;
    unit(d, 3);
    for (int k = 0; k < 3; ++k) vel[k] = d[k] * speed, acc[k] = 0;
    busy = over_gap = true;
    climbing = false;
    on_ground = false;
    ground = -1;
    left_ground = true;
}

void Legs::take_ladder(const Scene& w, int link, bool up) {
    if (ladder == link && ladder_up == up) return;
    ladder = link;
    ladder_up = up;
    dismounting = false;
    const navm::NavMesh::LadderLink& l = w.way->nav->ladder_links()[static_cast<size_t>(link)];
    const float off = 0.75f * kWidth, at[3] = {l.middle[0] + l.normal[0] * off, l.middle[1] + l.normal[1] * off, feet[2]};
    place(w, at);
    yaw = yaw_of(-l.normal[0], -l.normal[1]);
}

// [Bin] 0x103f9020: what it was asked to go for, all together.
void Legs::apply(bool mobile, float dt) {
    float d[2] = {0, 0};
    if (weight_ > 0) {
        float g[3] = {sum_[0] / weight_, sum_[1] / weight_, sum_[2] / weight_};
        const float far = unit(g, 3), step = fminf(far, run * dt);
        d[0] = g[0] * step;
        d[1] = g[1] * step;
        sum_[0] = sum_[1] = sum_[2] = weight_ = 0;
    }
    if (!mobile) return;
    unit(d, 2);
    motion[0] = d[0];
    motion[1] = d[1];
    motion[2] = 0;
    if ((busy && vel[2] > 0) || !on_ground) return;
    climbing = false;
    const float along[3] = {normal[2] * d[0], normal[2] * d[1], -normal[1] * d[1] - normal[0] * d[0]};
    memcpy(motion, along, sizeof motion);
    unit(motion, 3);
    const float most = fminf(want, speed_limit()), going = dot(vel, motion);
    if (most <= going) return;
    const float part = going <= 0 ? 0.f : going / most;
    float a = accel * (1.f - part * part * part * part);
    if (a * dt + going > most) a = (most - going) / dt;
    for (int k = 0; k < 3; ++k) acc[k] += motion[k] * a;
}

// [Bin] 0x103fa770: the ground under it, a step up or down; without it, it falls.
void Legs::ground_rule(const Scene& w) {
    const float half = 0.5f * kWidth, lo[3] = {-half, -half, 0.f}, hi[3] = {half, half, kStepUp};
    const float a[3] = {feet[0], feet[1], feet[2] + kStepUp + 0.001f}, b[3] = {feet[0], feet[1], feet[2] - kStepUp - 0.01f};
    coll::Trace t;
    const bool through = through_for_ > 0 && through_ >= 0;
    if (through) w.way->solid->skip(&through_, 1);
    w.way->solid->trace(a, b, lo, hi, w.way->mask, &t);
    if (through) w.way->solid->skip(nullptr, 0);
    if (t.start_solid) return;
    if (t.fraction >= 1.f) {
        if (!on_ground) return;
        on_ground = false;
        ground = -1;
        left_ground = true;
        if (!climbing && !over_gap) {
            falling = true;
            acc[2] -= kGravity;
        }
        return;
    }
    memcpy(normal, t.normal, sizeof normal);
    falling = false;
    const float into = dot(vel, normal);
    for (int k = 0; k < 3; ++k) vel[k] -= normal[k] * into;
    Hit h;
    h.model = t.model;
    memcpy(h.normal, t.normal, sizeof h.normal);
    if (normal[2] < kSlope) {  // too steep to stand on: down along it
        if (vel[0] * normal[0] + vel[1] * normal[1] <= 0) note(h, a, b);
        const float push = dot(acc, normal);
        for (int k = 0; k < 3; ++k) acc[k] -= normal[k] * push;
        vel[2] = fminf(vel[2], 0.f);
        acc[2] = fminf(acc[2], 0.f);
        return;
    }
    if (t.model >= 0) note(h, a, b);
    memcpy(feet, t.end, sizeof feet);
    if (on_ground && ground == t.model) return;
    landed = landed || !on_ground;
    ground = t.model;
    on_ground = true;
    busy = over_gap = false;
}

// [Bin] 0x103fc260. False: it is on no ladder (any more).
bool Legs::rung(const Scene& w, Rung* r) {
    if (ladder < 0) return false;
    const navm::NavMesh& nav = *w.way->nav;
    const navm::NavMesh::LadderLink& l = nav.ladder_links()[static_cast<size_t>(ladder)];
    if (!dismounting) {
        const float off = 0.75f * kWidth, at[3] = {l.middle[0] + l.normal[0] * off, l.middle[1] + l.normal[1] * off, feet[2]};
        place(w, at);
        yaw = yaw_of(-l.normal[0], -l.normal[1]);
    }
    if (ladder_up) {
        const vnavfmt::VnavArea& a = nav.area(l.top);
        const float x = fminf(fmaxf(l.middle[0], a.x0), a.x1), y = fminf(fmaxf(l.middle[1], a.y0), a.y1);
        if (fmaxf(nav.height(l.top, x, y), l.top_z) - feet[2] < kStand) {
            if (!dismounting) *r = Rung::Dismount, dismounting = true;
            float m[3];
            nav.middle(l.top, m);
            face(m);
        } else {
            *r = Rung::Climb;
        }
    } else {
        float m[3];
        nav.middle(l.bottom, m);
        if (feet[2] <= m[2] + kStepUp) {
            leave_ladder();
            return false;
        }
        *r = Rung::Climb;
    }
    halt();
    return true;
}

void Legs::carried(const Scene& w, const Clip& c, float dt) {
    clip_z_ = c.z;
    memcpy(clip_vel_, vel, sizeof clip_vel_);
    if (!c.xy && !c.z) return;
    const float r = yaw * kRad, co = cosf(r), si = sinf(r);
    const float d[3] = {co * c.delta[0] - si * c.delta[1], si * c.delta[0] + co * c.delta[1], c.delta[2]};
    for (int k = 0; k < 3; ++k) clip_vel_[k] = (k < 2 ? c.xy : c.z) ? d[k] / dt : vel[k];
    yaw = wrap180(yaw + c.turn);
    if (fabsf(clip_vel_[0]) <= 0.01f && fabsf(clip_vel_[1]) <= 0.01f && fabsf(clip_vel_[2]) <= 0.01f) return;
    const float to[3] = {feet[0] + d[0], feet[1] + d[1], feet[2] + d[2]};
    pose_again_ = asked_ = true;  // [Bin] 0x103fcda0, DriveTo
    idle_ = 0;
    place(w, to);
}

Legs::Rung Legs::step(const Scene& w, const Clip& c, bool mobile, bpath::Walker* walker, bool* stuck_now, float dt) {
    Rung r = Rung::None;
    carried(w, c, dt);
    // v0.66.6 from here on the clip counts that is running now: the one that carried it may have ended.
    const bool xy = c.then_xy < 0 ? c.xy : c.then_xy > 0, z = c.then_z < 0 ? c.z : c.then_z > 0;
    clip_z_ = z;
    bool stuck = false;
    if (walker) walker->watch(feet, dt, asked_, &stuck);
    if (stuck_now) *stuck_now = stuck;
    idle_ = asked_ ? 0.f : idle_ + dt;
    asked_ = false;
    through_for_ = fmaxf(through_for_ - dt, 0.f);
    const float came[2] = {vel[2], sqrtf(vel[0] * vel[0] + vel[1] * vel[1])};
    apply(mobile, dt);
    const float from[3] = {feet[0], feet[1], feet[2]};
    if (rung(w, &r)) return r;
    if (!mobile) acc[0] = acc[1] = vel[0] = vel[1] = 0;
    const bool was = on_ground;
    if (!z) {
        const float az = acc[2];
        if (!on_ground) acc[2] -= kGravity;
        if (!busy || vel[2] <= 0) ground_rule(w);
        if (on_ground) acc[2] = az;
    }
    float to[3] = {feet[0], feet[1], feet[2]};
    const float side[2] = {motion[1], -motion[0]};
    if (on_ground) {
        const float s = vel[0] * side[0] + vel[1] * side[1];
        acc[0] -= side[0] * s * kSideFriction;
        acc[1] -= side[1] * s * kSideFriction;
    }
    for (int k = 0; k < 3; ++k) {
        if (k < 2 ? xy : z) {
            acc[k] = 0;
            vel[k] = clip_vel_[k];
        } else {
            vel[k] += acc[k] * dt;
            to[k] += vel[k] * dt;
        }
    }
    place(w, to);
    for (int k = 0; k < 3; ++k)
        if (!(k < 2 ? xy : z)) vel[k] = (feet[k] - from[k]) / dt;
    float way[2] = {vel[0], vel[1]};
    ground_speed = unit(way, 2);
    if (on_ground) {
        if (ground_speed > run) {
            ground_speed = run;
            vel[0] = way[0] * run;
            vel[1] = way[1] * run;
        }
        if (!was) {
            vel[2] = acc[2] = 0;
            fell = came[0];
            ran = came[1];
        }
    } else if (dot(vel, vel) < 1.f) {
        for (int k = 0; k < 3; ++k) vel[k] = motion[k] * run;
    }
    const float turning = (side[0] * acc[0] + side[1] * acc[1]) / kAccel;
    lean += (-(kLeanMax * ground_speed / run) * turning - lean) * kLeanRate * dt;
    acc[0] = acc[1] = acc[2] = 0;
    return r;
}

bool Legs::room(const bpath::World& w, const float at[3], float half, float low, float high) {
    const float lo[3] = {-half, -half, low}, hi[3] = {half, half, high};
    coll::Trace t;
    w.solid->trace(at, at, lo, hi, w.mask, &t);
    return !t.start_solid;
}

}  // namespace zloco

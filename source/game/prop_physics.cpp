// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "prop_physics.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <unordered_map>

#include <algorithm>

namespace phys {

const ImpactTable kThings = {5, {22500, 62500, 122500, 250000, 1000000, 0}, {5, 10, 50, 100, 500, 0}, 576, 2, 5, 1296, 5, 500, 4, 5, 0};
const ImpactTable kGlass = {5, {625, 2500, 10000, 40000, 250000, 0}, {10, 20, 50, 75, 500, 0}, 64, 2, 1, 1296, 10, 50, 4, 5, 0};
const ImpactTable kPlayers = {6, {30625, 62500, 202500, 302500, 490000, 1000000}, {5, 10, 20, 50, 100, 500}, 576, 2, 5, 1296, 5, 500, 1, 2, 320};

float impact_damage(const ImpactTable& t, float own_mass, float own_dv2, float other_mass, float other_dv2, float other_speed2, float falling, float scale) {
    if (other_mass < t.min_mass || other_speed2 < t.min_speed2 || own_mass <= 0) return 0;
    if (other_mass < t.small_mass && other_speed2 < t.small_speed2) return 0;
    float k = other_mass >= t.large_mass ? t.large_scale : 1.f;
    k *= 1.f + falling * (t.falling_scale - 1.f);
    const float energy = (own_dv2 * own_mass + other_dv2 * other_mass * k) / own_mass * scale;
    float d = 0;
    for (int i = 0; i < t.steps && energy >= t.speed2[i]; ++i) d = t.damage[i];
    return other_mass < t.small_mass ? std::min(d, t.small_most) : d;
}

float crush_damage(float mass, float speed) {
    const float m = std::min(std::max(mass, 20.f), 1000.f), s = std::min(std::max(speed, 0.f), 100.f), b = m <= 100.f ? 0.f : 0.5f;
    return 100.f * (1.f - (1000.f - m) / 980.f) * (s / 100.f * (1.f - b) + b);
}

namespace {
float len2(const float* v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; }
float some(float a, float b) { return a + (b - a) * static_cast<float>(rand()) / static_cast<float>(RAND_MAX); }
}  // namespace

bool Props::init(const vphysfmt::View* v, const vsurffmt::View* surf, const vmapfmt::VmapView& map, ent::System* ents, coll::World* world) {
    clear();
    if (!v || !v->body_count || !ents || !world) return false;
    ents_ = ents;
    world_ = world;
    inst_ = map.prop_instances;
    params_.mask = vmapfmt::MASK_SOLID;
    sim_.init(v);
    // [Data] a brush is made of what its first side with a material is of.
    materials_.assign(world->brush_count(), 0);
    for (uint32_t b = 0; surf && surf->ok() && surf->version >= 2 && b < world->brush_count(); ++b) {
        const vmapfmt::CollisionBrush& br = world->brush(b);
        for (uint32_t k = 0; k < br.plane_count && !materials_[b]; ++k)
            if (br.first_plane + k < surf->plane_count) materials_[b] = surf->planes[br.first_plane + k];
    }
    sim_.set_materials([](const void* c, uint32_t b) {
        const std::vector<uint8_t>& m = *static_cast<const std::vector<uint8_t>*>(c);
        return b < m.size() ? m[b] : uint8_t(0);
    }, &materials_);
    by_entity_.assign(ents->entity_count(), -1);
    by_inst_.assign(map.header->prop_instances.count, -1);
    for (uint32_t k = 0; k < v->body_count; ++k) {
        const vphysfmt::Body& b = v->bodies[k];
        const bool piece = b.flags & vphysfmt::kPiece, brush = b.flags & vphysfmt::kBrush;
        if (!brush && b.instance >= by_inst_.size()) continue;
        if (b.entity < 0 || static_cast<size_t>(b.entity) >= by_entity_.size()) continue;
        if (!piece && by_entity_[static_cast<size_t>(b.entity)] >= 0) continue;
        One o;
        o.entity = piece ? -1 : b.entity;
        o.inst = b.instance;
        o.shape = b.shape;
        o.piece = piece;
        o.there = false;
        if (!piece) {
            o.model = ents->model_of(b.entity);
            o.spawnflags = ents->spawnflags(b.entity);
            o.enable_force = ents->number(b.entity, "forcetoenablemotion", 0);
            o.enable_damage = ents->number(b.entity, "damagetoenablemotion", 0);
            o.glass = !brush && (inst_[b.instance].flags & vmapfmt::PROP_DAMAGE_GLASS);
            o.scale = ents->number(b.entity, "physdamagescale", 0.1f);
            by_entity_[static_cast<size_t>(b.entity)] = static_cast<int>(ones_.size());
        } else {
            by_inst_[b.instance] = static_cast<int>(ones_.size());
        }
        ones_.push_back(o);
        if (!piece && ents->alive(b.entity) && ents->carrier(b.entity) < 0) enter(ones_.back());  // what hangs on something goes with it
    }
    ents->physics = this;
    families();
    join_up(by_entity_);
    world->set_before_change([](void* p) { static_cast<Props*>(p)->hold(); }, this);
    return true;
}

void Props::clear() {
    hold();
    if (ents_ && ents_->physics == this) ents_->physics = nullptr;
    if (world_) world_->set_before_change(nullptr, nullptr);
    ents_ = nullptr;
    world_ = nullptr;
    sim_.clear();
    ones_.clear(), by_entity_.clear(), by_inst_.clear(), one_of_body_.clear(), pushes_.clear(), wakes_.clear(), wake_boxes_.clear(), crushed_.clear();
    lifts_.clear(), asked_.clear(), joint_entity_.clear();
    clanks_.clear(), hit_.clear(), materials_.clear();
    awake_ = 0, steps_ = 0;
    stepped_ = false;
    poses_.clear(), free_poses_.clear();
    dt_ = owed_ = time_ = walk_at_ = 0;
    follower_ = false;
}

// The body comes into the world where the entity is.
void Props::enter(One& o) {
    static const float kHere[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    float xf[12];
    ents_->body_place(o.entity, o.inst == vphysfmt::kNone ? kHere : inst_[o.inst].xform, xf);
    uint32_t f = (o.spawnflags & 8u) || follower_ ? uint32_t(rigid::kFixed) : 0u;
    if (o.spawnflags & 4u) f |= rigid::kDebris;
    const float weight = ents_->number(o.entity, "massScale", 0);
    o.body = sim_.add(o.shape, xf, f, static_cast<int>(&o - ones_.data()), weight > 0 ? weight : 1.f);
    if (o.body < 0) return;
    o.there = true;
    sim_.set_model(o.body, o.model);
    if (static_cast<size_t>(o.body) >= one_of_body_.size()) one_of_body_.resize(static_cast<size_t>(o.body) + 1, -1);
    one_of_body_[static_cast<size_t>(o.body)] = static_cast<int>(&o - ones_.data());
}

void Props::hold() {
    if (!running_) return;
    if (wait) wait();
    running_ = false;
}

void Props::step_job(void* self) {
    Props& p = *static_cast<Props*>(self);
    p.sim_.step(p.dt_, *p.world_, p.params_);
}

void Props::publish(const One& o) {
    float xf[12];
    sim_.pose(o.body, xf);
    static const float kHere[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    ents_->set_body(o.entity, xf, o.inst == vphysfmt::kNone ? kHere : inst_[o.inst].xform);
}

void Props::collect() {
    if (!on() || (running_ && done && !done())) return;
    hold();
    if (!stepped_) return;
    stepped_ = false;
    ++steps_;
    for (int b : sim_.moved()) {
        One& o = ones_[static_cast<size_t>(one_of_body_[static_cast<size_t>(b)])];
        if (!o.there) continue;
        if (o.piece) {
            sim_.pose(b, poses_[static_cast<size_t>(o.pose)].xf);
            continue;
        }
        publish(o);
        o.moved = true;
        o.told = false;
        // [Bin] 0x101a9300: one with that flag stands still for good once it has come to rest.
        if (sim_.body(b).asleep && (o.spawnflags & 0x10000u)) sim_.set_fixed(b, true);
    }
    for (int j : sim_.gave_way())
        if (static_cast<size_t>(j) < joint_entity_.size()) ents_->fire_output(joint_entity_[static_cast<size_t>(j)], "OnBreak");
    take_impacts();
    awake_ = sim_.awake();
}

void Props::sounds(const One& o, uint32_t own, uint32_t other, float speed, const float at[3]) {
    if (speed < kSoundFrom || time_ - o.heard < kSoundEvery || clanks_.size() >= 24) return;
    const vphysfmt::View& v = *sim_.view();
    if (own >= v.material_count || other >= v.material_count) return;
    const vphysfmt::Material &m = v.materials[own], &h = v.materials[other];
    Clank c;
    c.sound = v.text(h.hardness >= m.hard_threshold && speed >= m.hard_speed && m.hard ? m.hard : m.soft);
    if (!*c.sound) return;
    c.volume = std::min(1.f, speed * speed / (kSoundFull * kSoundFull));
    memcpy(c.at, at, 12);
    clanks_.push_back(c);
}

void Props::take_impacts() {
    for (const rigid::Impact& im : sim_.impacts()) {
        const int ia = one_of_body_[static_cast<size_t>(im.a)], ib = im.b >= 0 ? one_of_body_[static_cast<size_t>(im.b)] : -1;
        for (int side = 0; side < 2; ++side) {
            const int me = side ? ib : ia, they = side ? ia : ib;
            if (me < 0) continue;
            One& o = ones_[static_cast<size_t>(me)];
            const rigid::Body& b = sim_.body(o.body);
            sounds(o, side ? im.mat_b : im.mat_a, side ? im.mat_a : im.mat_b, im.speed, im.at);
            if (im.speed >= kSoundFrom) o.heard = time_;
            if (they >= 0) {  // whose push it was goes on with what it hits
                const One& t = ones_[static_cast<size_t>(they)];
                if (t.by != -1 && time_ < t.by_until && time_ >= o.by_until) o.by = t.by, o.by_until = t.by_until;
            }
            // [Bin] 0x101a94f0 "forcetoenablemotion": something of that much mass times speed frees it.
            if (!o.piece && !follower_ && o.enable_force > 0 && (o.spawnflags & 8u) && they >= 0 && sim_.body(side ? im.a : im.b).mass * im.speed >= o.enable_force) {
                enable(o);
                sim_.wake(o.body);
                ents_->fire_output(o.entity, "OnMotionEnabled");
            }
            if (o.piece || follower_ || (o.spawnflags & 2u) || !ents_->alive(o.entity)) continue;
            // [Bin] 0x101a94f0 it takes harm from the blow itself.
            const float *v0 = side ? im.vb0 : im.va0, *v1 = side ? im.vb1 : im.va1, *u0 = side ? im.va0 : im.vb0, *u1 = side ? im.va1 : im.vb1;
            const float dv[3] = {v1[0] - v0[0], v1[1] - v0[1], v1[2] - v0[2]}, du[3] = {u1[0] - u0[0], u1[1] - u0[1], u1[2] - u0[2]};
            const float other = im.b < 0 ? 1e6f : sim_.body(side ? im.a : im.b).mass;
            const float speed2 = std::max(im.speed * im.speed, len2(u0)), down = len2(du) > 1.f ? fabsf(du[2]) / sqrtf(len2(du)) : 0.f;
            const float hurt = impact_damage(o.glass ? kGlass : kThings, b.mass, len2(dv), im.b < 0 ? kThings.min_mass : other, im.b < 0 ? 0.f : len2(du), speed2, down, o.scale);
            if (hurt > 0) ents_->crash(o.entity, hurt, time_ < o.by_until ? o.by : -1);
        }
    }
}

void Props::enable(One& o) {
    o.spawnflags &= ~8u;
    o.enable_damage = o.enable_force = 0;
    if (o.there && !follower_) sim_.set_fixed(o.body, false);
}

void Props::struck(int e, const float impulse[3], const float* at, int by) {
    One* o = of(e);
    if (!o || !o->there || pushes_.size() >= 256) return;
    if (follower_) {
        if (o->spawnflags & 8u) return;
        for (Asked& a : asked_)
            if (a.entity == e) {  // (a shotgun's pellets are one)
                for (int k = 0; k < 3; ++k) a.impulse[k] += impulse[k];
                return;
            }
        if (asked_.size() >= 16) return;
        Asked a{};
        a.entity = e, a.middle = !at;
        memcpy(a.impulse, impulse, 12);
        if (at) memcpy(a.at, at, 12);
        asked_.push_back(a);
        return;
    }
    if (by != -1) o->by = by, o->by_until = time_ + 10.f;  // [Bin] a physics attacker for ten seconds
    if (o->spawnflags & 8u) return;
    Push p{};
    p.one = static_cast<int>(o - ones_.data());
    memcpy(p.impulse, impulse, 12);
    p.centre = !at;
    if (at) memcpy(p.at, at, 12);
    pushes_.push_back(p);
}

// [Bin] 0x101e96e0: a blast pushes by the damage it does there, away from it. [SDK] RadiusDamage: less with the distance; what
// stands in between keeps it off.
void Props::blast(const float at[3], float radius, float amount, int by) {
    if (!on() || radius <= 0) return;
    hold();
    static const float zero[3] = {0, 0, 0};
    for (One& o : ones_) {
        if (!o.there) continue;
        const rigid::Body& b = sim_.body(o.body);
        const float d[3] = {b.x[0] - at[0], b.x[1] - at[1], b.x[2] - at[2]}, l = sqrtf(len2(d)), hurt = amount * (1.f - l / radius);
        if (hurt <= 0) continue;
        coll::Trace t;
        const float from[3] = {at[0], at[1], at[2] + 1.f};
        world_->trace(from, b.x, zero, zero, vmapfmt::MASK_SOLID & ~uint32_t(vmapfmt::CONTENTS_GRATE), &t);
        if (t.fraction < 1.f && (t.model < 0 || t.model != o.model)) continue;
        const float f = std::min(hurt * kForceBlast, kForceBlastMost) * some(0.85f, 1.15f) / std::max(l, 1.f);
        const float j[3] = {d[0] * f, d[1] * f, d[2] * f};
        if (o.piece) {
            if (!follower_ || o.piece) {
                Push p{};
                p.one = static_cast<int>(&o - ones_.data());
                memcpy(p.impulse, j, 12);
                p.centre = true;
                if (pushes_.size() < 256) pushes_.push_back(p);
            }
        } else {
            const float where[3] = {b.x[0] + (at[0] - b.x[0]) * 0.1f, b.x[1] + (at[1] - b.x[1]) * 0.1f, b.x[2] + (at[2] - b.x[2]) * 0.1f};
            damaged(o.entity, hurt);
            if (!follower_) push(o.entity, j, where, by);  // (the host's own blast does it)
        }
    }
}

// [Bin] a blade or a club: 300 by its damage (0x101e97f0), along the look. The shove (0x103eebec): the same by its own, and 25
// units/s more. [Ours] what lies within its reach and cone, by the nearest place of its box, and nothing in between.
void Props::swing(const float eye[3], const float fwd[3], float range, float cone_cos, float damage, bool shove, int by) {
    if (!on()) return;
    hold();
    static const float zero[3] = {0, 0, 0};
    for (const One& o : ones_) {
        if (o.piece || !o.there || (o.spawnflags & 8u)) continue;
        const rigid::Body& b = sim_.body(o.body);
        float at[3], d2 = 0;
        for (int a = 0; a < 3; ++a) {
            const float mid = eye[a] + fwd[a] * range * 0.5f;  // near the look, not only near the eye
            at[a] = std::min(std::max(mid, b.mn[a]), b.mx[a]);
            d2 += (at[a] - eye[a]) * (at[a] - eye[a]);
        }
        if (d2 > range * range) continue;
        const float d = sqrtf(d2);
        if (d > 1.f && ((at[0] - eye[0]) * fwd[0] + (at[1] - eye[1]) * fwd[1] + (at[2] - eye[2]) * fwd[2]) / d < cone_cos) continue;
        coll::Trace t;
        world_->trace(eye, at, zero, zero, vmapfmt::MASK_SOLID & ~uint32_t(vmapfmt::CONTENTS_GRATE), &t);
        if (t.fraction < 1.f && (t.model < 0 || t.model != o.model)) continue;
        const float f = damage * kForceBlow + (shove ? kForceShove * b.mass : 0.f);
        const float j[3] = {fwd[0] * f, fwd[1] * f, fwd[2] * f};
        struck(o.entity, j, at, by);
    }
}

// [SDK] CPhysExplosion::Explode: what is within the radius gets the magnitude, 0.4 of the distance less, as a blast's damage
// would push it. 8: only what it sees.
void Props::explosion(const float at[3], float radius, float magnitude, uint32_t flags, int only) {
    if (!on() || follower_) return;
    hold();
    if (radius <= 0) radius = magnitude * 2.5f;
    static const float zero[3] = {0, 0, 0};
    for (const One& o : ones_) {
        if (o.piece || !o.there || (o.spawnflags & 8u) || (only >= 0 && o.entity != only)) continue;
        const rigid::Body& b = sim_.body(o.body);
        const float d[3] = {b.x[0] - at[0], b.x[1] - at[1], b.x[2] - at[2]}, l = sqrtf(len2(d));
        const float f = magnitude - 0.4f * l;
        if (l > radius || f < 1.f || l < 1e-3f) continue;
        if (flags & 8u) {
            coll::Trace t;
            world_->trace(at, b.x, zero, zero, vmapfmt::MASK_SOLID, &t);
            if (t.fraction < 1.f && (t.model < 0 || t.model != o.model)) continue;
        }
        const float k = std::min(f * kForceBlast, kForceBlastMost) * some(0.85f, 1.15f) / l, j[3] = {d[0] * k, d[1] * k, d[2] * k};
        struck(o.entity, j, nullptr, -1);
    }
}

// [SDK] CPhysImpact::InputImpact: along its look, `distance` far (spawnflag 2: without end); less with the distance (not with
// 1), times the mass (4), along its look (8) or into the surface it meets.
void Props::impact(const float a[3], const float b[3], float magnitude, uint32_t flags) {
    if (!on() || follower_) return;
    hold();
    float t = 1.f, n[3] = {0, 0, 1}, d[3];
    int hit = -1;
    for (const One& o : ones_)
        if (!o.piece && o.there && sim_.line_one(o.body, a, b, &t, n)) hit = static_cast<int>(&o - ones_.data());
    if (hit < 0) return;
    const One& o = ones_[static_cast<size_t>(hit)];
    static const float zero[3] = {0, 0, 0};
    float at[3];
    for (int k = 0; k < 3; ++k) d[k] = b[k] - a[k], at[k] = a[k] + d[k] * t;
    coll::Trace w;
    world_->trace(a, at, zero, zero, vmapfmt::MASK_SOLID, &w);
    if (w.fraction < 0.99f && (w.model < 0 || w.model != o.model)) return;
    float f = magnitude * (flags & 1u ? 1.f : 1.f - t);
    if (flags & 4u) f *= sim_.body(o.body).mass;
    const float l = std::max(sqrtf(len2(d)), 1e-3f);
    const float j[3] = {(flags & 8u ? d[0] / l : -n[0]) * f, (flags & 8u ? d[1] / l : -n[1]) * f, (flags & 8u ? d[2] / l : -n[2]) * f};
    struck(o.entity, j, at, -1);
}

int Props::small_on(const float a[3], const float b[3], float* t) const {
    if (!on()) return -1;
    const_cast<Props*>(this)->hold();
    int hit = -1;
    // (One after the other: few are near.)
    float n[3], best = *t;
    float lo[3], hi[3];
    for (int k = 0; k < 3; ++k) lo[k] = std::min(a[k], b[k]), hi[k] = std::max(a[k], b[k]);
    for (const One& o : ones_) {
        if (o.piece || !o.there || o.model >= 0) continue;
        const rigid::Body& u = sim_.body(o.body);
        if (u.mn[0] > hi[0] || u.mx[0] < lo[0] || u.mn[1] > hi[1] || u.mx[1] < lo[1] || u.mn[2] > hi[2] || u.mx[2] < lo[2]) continue;
        if (sim_.line_one(o.body, a, b, &best, n)) hit = o.entity;
    }
    if (hit >= 0) *t = best;
    return hit;
}

float Props::mass(int e) const {
    const One* o = of(e);
    return o && o->there ? sim_.body(o->body).mass : 0.f;
}
bool Props::moves(int e) const {
    const One* o = of(e);
    return o && o->there && !(o->spawnflags & 8u);
}
void Props::velocity(int e, float v[3]) const {
    v[0] = v[1] = v[2] = 0;
    const One* o = of(e);
    if (!o || !o->there) return;
    const_cast<Props*>(this)->hold();
    memcpy(v, sim_.body(o->body).v, 12);
}

// [Bin] 0x1012adb0, every 0.05 s for each player: what stands within 3 units of them is pushed along, away from them, the
// harder the nearer its origin is (as an impulse at the player's own origin). A joined player's host does it for them.
void Props::walk_into(const std::vector<Person>& people) {
    if (time_ < walk_at_) return;
    walk_at_ = time_ + kPushEvery;
    for (const Person& p : people) {
        if (!p.player) continue;
        const float r = p.radius + kPushWithin;
        const float lo[3] = {p.feet[0] - r, p.feet[1] - r, p.feet[2] - kPushWithin}, hi[3] = {p.feet[0] + r, p.feet[1] + r, p.feet[2] + p.height + kPushWithin};
        for (One& o : ones_) {
            const bool held = o.spawnflags & 8u, frees = held && o.enable_force > 0 && (o.spawnflags & 0x400u);  // [Bin] a player's touch may free it
            if (o.piece || !o.there || (o.spawnflags & 4u) || (held && !frees)) continue;
            const rigid::Body& b = sim_.body(o.body);
            if (b.mn[0] > hi[0] || b.mx[0] < lo[0] || b.mn[1] > hi[1] || b.mx[1] < lo[1] || b.mn[2] > hi[2] || b.mx[2] < lo[2]) continue;
            if (!sim_.in_box(o.body, lo, hi)) continue;
            if (frees) {
                if (85.f * sqrtf(len2(p.vel)) < o.enable_force) continue;
                enable(o);
                sim_.wake(o.body);
                ents_->fire_output(o.entity, "OnMotionEnabled");
            }
            float xf[12];
            sim_.pose(o.body, xf);
            const float d[2] = {xf[3] - p.feet[0], xf[7] - p.feet[1]}, l = sqrtf(d[0] * d[0] + d[1] * d[1]);
            if (l < 1e-3f) continue;
            const float f = std::min(kPushForce / std::max(1.f, l), kPushMost);
            const float j[3] = {d[0] / l * f, d[1] / l * f, 0};
            if (sqrtf(b.v[0] * b.v[0] + b.v[1] * b.v[1]) * b.mass > kPushMost * 4.f && b.mass <= 20.f) continue;  // [Ours] a can kicked along is not kicked faster and faster
            sim_.push(o.body, j, p.feet);
        }
    }
}

// What is awake and reaches into somebody. [Bin] players: 0x102dd370; whoever is no player: [SDK] its shadow is hit
// (0x10043e00) and the table says what that does.
void Props::run_into(const std::vector<Person>& people) {
    for (const Person& p : people) {
        const float lo[3] = {p.feet[0] - p.radius, p.feet[1] - p.radius, p.feet[2] + 1.f}, hi[3] = {p.feet[0] + p.radius, p.feet[1] + p.radius, p.feet[2] + p.height};
        for (int i = 0; i < sim_.count(); ++i) {
            const rigid::Body& b = sim_.body(i);
            if (!b.used || b.asleep || (b.flags & (rigid::kFixed | rigid::kLight | rigid::kDebris))) continue;
            if (b.mn[0] > hi[0] || b.mx[0] < lo[0] || b.mn[1] > hi[1] || b.mx[1] < lo[1] || b.mn[2] > hi[2] || b.mx[2] < lo[2]) continue;
            One& o = ones_[static_cast<size_t>(one_of_body_[static_cast<size_t>(i)])];
            const float speed = sqrtf(len2(b.v));
            const float rel[3] = {b.v[0] - p.vel[0], b.v[1] - p.vel[1], b.v[2] - p.vel[2]};
            const float s = std::min(speed, sqrtf(len2(rel)));
            if (s < 1.f || !sim_.in_box(i, lo, hi)) continue;
            // Which way it comes: only what comes nearer does anything.
            const float to[3] = {p.feet[0] - b.x[0], p.feet[1] - b.x[1], p.feet[2] + p.height * 0.5f - b.x[2]};
            const float nearer = to[0] * rel[0] + to[1] * rel[1] + to[2] * rel[2];
            const int by = o.by_until > time_ ? o.by : -1;
            auto told = [&](float damage) {
                float& last = [&]() -> float& {
                    for (auto& h : hit_)
                        if (h.first == p.id) return h.second;
                    hit_.push_back({p.id, -10.f});
                    return hit_.back().second;
                }();
                if (time_ - last < 0.5f || crushed_.size() >= 32) return;  // [Ours] one blow, not one a tick
                last = time_;
                Crushed c;
                c.id = p.id, c.damage = damage, c.by = by, c.entity = o.entity;
                const float l = std::max(sqrtf(len2(rel)), 1.f);
                for (int a = 0; a < 3; ++a) {
                    c.force[a] = rel[a] / l * damage * kForceBlow;
                    c.at[a] = std::min(std::max(b.x[a], lo[a]), hi[a]);
                }
                crushed_.push_back(c);
            };
            if (p.player) {
                const bool light = b.mass <= 20.f || (b.mass <= 100.f && by != -1 && p.survivor);
                if (!light && speed >= 50.f && nearer > 0) told(crush_damage(b.mass, s));
                // It doesn't go on through whoever stands there.
                if (nearer > 0) {
                    const float l2 = std::max(len2(to), 1.f), k = -nearer / l2 * (b.mass <= 100.f ? 1.f : 0.5f);
                    const float dv[3] = {to[0] * k, to[1] * k, to[2] * k};
                    sim_.add_velocity(i, dv);
                }
            } else if (nearer > 0) {
                const float l = std::max(sqrtf(len2(to)), 1.f), closing = nearer / l;
                constexpr float kCommon = 85.f;  // [SDK] the mass of a body's shadow
                const float down = rel[2] < 0 ? -rel[2] / std::max(sqrtf(len2(rel)), 1.f) : 0.f;
                const float hurt = impact_damage(kThings, kCommon, 0, b.mass, closing * closing, len2(rel), down, 1.f);
                if (hurt > 0) told(hurt);
                const float share = kCommon / (kCommon + b.mass), dv[3] = {-to[0] / l * closing * share, -to[1] / l * closing * share, -to[2] / l * closing * share};
                sim_.add_velocity(i, dv);
            }
        }
    }
}

// [Bin] 0x102dd370, 0x102dd120: a prop and somebody in one place. A light one is put where there is room beside them and stands
// still; upon a heavy one that hardly moves they are lifted.
void Props::make_room(const std::vector<Person>& people) {
    static const float zero[3] = {0, 0, 0};
    for (const Person& p : people) {
        if (!p.player || p.down) continue;
        const float lo[3] = {p.feet[0] - p.radius + 0.5f, p.feet[1] - p.radius + 0.5f, p.feet[2] + 1.f};
        const float hi[3] = {p.feet[0] + p.radius - 0.5f, p.feet[1] + p.radius - 0.5f, p.feet[2] + p.height - 1.f};
        for (One& o : ones_) {
            if (o.piece || !o.there || o.model < 0 || (o.spawnflags & 4u) || !o.moved) continue;
            const rigid::Body& b = sim_.body(o.body);
            if (b.mn[0] > hi[0] || b.mx[0] < lo[0] || b.mn[1] > hi[1] || b.mx[1] < lo[1] || b.mn[2] > hi[2] || b.mx[2] < lo[2]) continue;
            if (!sim_.in_box(o.body, lo, hi)) continue;
            if (!follower_ && b.mass <= 100.f) {
                float xf[12], from[3];
                sim_.pose(o.body, xf);
                memcpy(from, b.x, 12);
                float to[2] = {b.x[0] - p.feet[0], b.x[1] - p.feet[1]};
                const float l = sqrtf(to[0] * to[0] + to[1] * to[1]);
                if (l < 1.f) to[0] = 1, to[1] = 0;
                else to[0] /= l, to[1] /= l;
                const float far = std::max(b.mx[0] - b.mn[0], b.mx[1] - b.mn[1]) * 0.75f + p.radius * 1.5f + 1.f;
                bool done = false;
                for (int k = 0; k < 8 && !done; ++k) {
                    const float an = 0.7853982f * static_cast<float>(k & 1 ? (k + 1) / 2 : -k / 2), c = cosf(an), s = sinf(an);
                    const float d[2] = {to[0] * c - to[1] * s, to[0] * s + to[1] * c};
                    const float there[3] = {p.feet[0] + d[0] * far, p.feet[1] + d[1] * far, from[2]}, half[3] = {(b.mx[0] - b.mn[0]) * 0.5f, (b.mx[1] - b.mn[1]) * 0.5f, (b.mx[2] - b.mn[2]) * 0.5f};
                    const float mn[3] = {-half[0], -half[1], -half[2] + 1.f};
                    const float mid[3] = {p.feet[0], p.feet[1], p.feet[2] + p.height * 0.5f};
                    coll::Trace t;
                    world_->trace(mid, there, zero, zero, vmapfmt::MASK_SOLID, &t);
                    if (t.fraction < 1.f && t.model != o.model) continue;
                    if (!world_->clear(there, there, vmapfmt::MASK_SOLID, false)) continue;
                    (void)mn;
                    xf[3] += there[0] - from[0], xf[7] += there[1] - from[1];
                    sim_.place(o.body, xf);
                    sim_.wake(o.body);
                    publish(o);
                    o.told = false;
                    done = true;
                }
                if (done) continue;
            }
            if (sqrtf(len2(b.v)) < 50.f && lifts_.size() < 8) {
                Lift up;
                up.id = p.id;
                up.feet[0] = p.feet[0], up.feet[1] = p.feet[1], up.feet[2] = b.mx[2] + 1.f;
                const float mn[3] = {-p.radius, -p.radius, 0}, mx[3] = {p.radius, p.radius, p.height};
                coll::Trace t;
                world_->trace(up.feet, up.feet, mn, mx, vmapfmt::MASK_PLAYERSOLID, &t);
                if (!t.start_solid && up.feet[2] - p.feet[2] < 80.f) lifts_.push_back(up);
            }
        }
    }
}

// The map's joints: phys_ballsocket, phys_hinge, phys_constraint, phys_ragdollconstraint between "attach1" and "attach2" (one of
// them may be the world). [SDK] physconstraint.cpp.
void Props::join_up(const std::vector<int>& of_entity) {
    for (int e = 0; e < static_cast<int>(ents_->count()); ++e) {
        char cn[48];
        ents_->classname(e, cn, sizeof cn);
        if (strncmp(cn, "phys_", 5)) continue;
        const bool hinge = !strcmp(cn, "phys_hinge"), ball = !strcmp(cn, "phys_ballsocket") || !strcmp(cn, "phys_ragdollconstraint"), weld = !strcmp(cn, "phys_constraint");
        if (!hinge && !ball && !weld) continue;
        int who[2] = {-1, -1};
        for (int k = 0; k < 2; ++k) {
            const std::string name = ents_->value(e, k ? "attach2" : "attach1");
            if (name.empty()) continue;
            const int t = ents_->find(name.c_str());
            if (t >= 0 && static_cast<size_t>(t) < of_entity.size() && of_entity[static_cast<size_t>(t)] >= 0) who[k] = ones_[static_cast<size_t>(of_entity[static_cast<size_t>(t)])].body;
        }
        if (who[0] < 0) std::swap(who[0], who[1]);
        if (who[0] < 0 || who[0] == who[1]) continue;
        rigid::Joint j;
        j.friction = ents_->number(e, "hingefriction", 0);
        j.kind = hinge ? rigid::Joint::Hinge : ball ? rigid::Joint::Ball : rigid::Joint::Weld;
        j.a = who[0], j.b = who[1];
        j.breaks_at = ents_->number(e, "forcelimit", 0);
        float at[3], ax[3] = {0, 0, 1};
        ents_->position(e, at);
        if (hinge) {  // [Data] "hingeaxis": a point on it
            float p[3];
            if (sscanf(ents_->value(e, "hingeaxis").c_str(), "%f %f %f", &p[0], &p[1], &p[2]) == 3) {
                const float d[3] = {p[0] - at[0], p[1] - at[1], p[2] - at[2]}, l = sqrtf(len2(d));
                if (l > 1e-3f) ax[0] = d[0] / l, ax[1] = d[1] / l, ax[2] = d[2] / l;
            }
        }
        if (sim_.join_at(j, at, ax) >= 0) joint_entity_.push_back(e);
    }
}

void Props::launch(float dt, const std::vector<Person>& people) {
    if (!on() || dt <= 0) return;
    time_ += dt;
    owed_ = std::min(owed_ + dt, 0.1f);
    if (running_ && done && !done()) return;
    collect();
    for (const Push& p : pushes_) {
        const One& o = ones_[static_cast<size_t>(p.one)];
        if (!o.there) continue;
        if (p.speed) sim_.add_velocity(o.body, p.impulse);
        else sim_.push(o.body, p.impulse, p.centre ? nullptr : p.at);
    }
    pushes_.clear();
    for (int i : wakes_)
        if (ones_[static_cast<size_t>(i)].there) sim_.wake(ones_[static_cast<size_t>(i)].body);
    wakes_.clear();
    for (size_t k = 0; k + 6 <= wake_boxes_.size(); k += 6) sim_.wake_box(&wake_boxes_[k], &wake_boxes_[k + 3]);
    wake_boxes_.clear();
    if (!follower_) {
        walk_into(people);
        run_into(people);
    }
    make_room(people);
    if (!pushes_.empty()) pushes_.clear();
    if (!sim_.awake()) {
        awake_ = 0;
        owed_ = 0;
        return;
    }
    dt_ = owed_, owed_ = 0;
    running_ = stepped_ = true;
    if (post) post(step_job, this);
    else step_job(this);
}

// ---- what the entities tell -----------------------------------------------------------------------------------------

void Props::input(int e, What what) {
    One* o = of(e);
    if (!o || follower_) return;
    hold();
    switch (what) {
        case What::EnableMotion:
            enable(*o);
            if (o->there) sim_.wake(o->body);
            break;
        case What::DisableMotion:
            o->spawnflags |= 8u;
            if (o->there) sim_.set_fixed(o->body, true);
            break;
        case What::Wake: wakes_.push_back(static_cast<int>(o - ones_.data())); break;
        case What::Sleep: break;
    }
}

// [SDK] CPhysicsProp::OnTakeDamage: enough of it lets one go that was held.
void Props::damaged(int e, float amount) {
    One* o = of(e);
    if (!o || follower_ || o->enable_damage <= 0 || !(o->spawnflags & 8u)) return;
    o->enable_damage -= amount;
    if (o->enable_damage > 0) return;
    hold();
    enable(*o);
    ents_->fire_output(e, "OnMotionEnabled");
}

void Props::gone(int e, const float lo[3], const float hi[3]) {
    if (!on()) return;
    if (One* o = of(e); o && o->there) {
        hold();
        const rigid::Body& b = sim_.body(o->body);
        memcpy(o->last_v, b.v, 12), memcpy(o->last_w, b.w, 12);
        sim_.remove(o->body);
        o->there = false;
        return;
    }
    if (lo[0] <= hi[0]) mover(lo, hi);  // what lay on it
}

void Props::speed(int e, float v[3], float w[3]) const {
    for (int a = 0; a < 3; ++a) v[a] = w[a] = 0;
    const One* o = of(e);
    if (!o) return;
    if (!o->there) {
        memcpy(v, o->last_v, 12), memcpy(w, o->last_w, 12);
        return;
    }
    const_cast<Props*>(this)->hold();
    memcpy(v, sim_.body(o->body).v, 12), memcpy(w, sim_.body(o->body).w, 12);
}

void Props::back(int e) {
    One* o = of(e);
    if (!o || o->there || ents_->carrier(e) >= 0) return;
    hold();
    enter(*o);
    families();
    if (o->there && !(o->spawnflags & (1u | 8u))) wakes_.push_back(static_cast<int>(o - ones_.data()));
}

// v1.1.0 What was given to something goes with it and is no body of its own until it is let go.
void Props::tied(int e) {
    if (!on()) return;
    if (One* o = of(e)) {
        hold();
        if (ents_->carrier(e) >= 0) {
            if (o->there) sim_.remove(o->body), o->there = false;
        } else if (!o->there && ents_->alive(e)) {
            enter(*o);
            if (o->there && !(o->spawnflags & 8u)) wakes_.push_back(static_cast<int>(o - ones_.data()));
        }
    }
    families();
}

// [SDK] physics.cpp, CCollisionEvent::ShouldCollide: "don't let siblings/parents collide". [Data] a car's glass and its lamps are
// props of their own that have the car for a parent, in the middle of it.
void Props::families() {
    hold();
    std::unordered_map<int, std::vector<int>> of_root;
    for (int e = 0; e < static_cast<int>(ents_->count()); ++e) {
        int root = e, steps = 0;
        for (int up = ents_->carrier(e); up >= 0 && steps < 16; up = ents_->carrier(up), ++steps) root = up;
        const int m = root == e ? -1 : ents_->model_of(e);
        if (m >= 0) of_root[root].push_back(m);
    }
    for (const One& o : ones_)
        if (!o.piece && o.there) {
            const auto it = of_root.find(o.entity);
            sim_.set_with(o.body, it == of_root.end() ? std::vector<int>() : it->second);
        }
}

void Props::mover(const float lo[3], const float hi[3]) {
    if (!on() || wake_boxes_.size() >= 6 * 32) return;
    wake_boxes_.insert(wake_boxes_.end(), lo, lo + 3);
    wake_boxes_.insert(wake_boxes_.end(), hi, hi + 3);
}

bool Props::piece(uint32_t inst, const float xf[12], const float v[3], const float w[3], bool still) {
    if (!on() || inst >= by_inst_.size() || by_inst_[inst] < 0) return false;
    hold();
    One& o = ones_[static_cast<size_t>(by_inst_[inst])];
    if (o.there) sim_.remove(o.body);
    o.body = sim_.add(o.shape, xf, rigid::kDebris | rigid::kLight | (still ? uint32_t(rigid::kFixed) : 0u), by_inst_[inst]);
    o.there = o.body >= 0;
    if (!o.there) return false;
    if (o.pose < 0) {
        if (free_poses_.empty()) free_poses_.push_back(static_cast<int>(poses_.size())), poses_.emplace_back();
        o.pose = free_poses_.back(), free_poses_.pop_back();
    }
    memcpy(poses_[static_cast<size_t>(o.pose)].xf, xf, 48);
    if (static_cast<size_t>(o.body) >= one_of_body_.size()) one_of_body_.resize(static_cast<size_t>(o.body) + 1, -1);
    one_of_body_[static_cast<size_t>(o.body)] = by_inst_[inst];
    if (!still) sim_.set_velocity(o.body, v, w);
    return true;
}

bool Props::piece_now(uint32_t inst, float xf[12]) {
    if (!on() || inst >= by_inst_.size() || by_inst_[inst] < 0) return false;
    const One& o = ones_[static_cast<size_t>(by_inst_[inst])];
    if (!o.there || o.pose < 0) return false;
    memcpy(xf, poses_[static_cast<size_t>(o.pose)].xf, 48);
    return true;
}

void Props::piece_gone(uint32_t inst) {
    if (!on() || inst >= by_inst_.size() || by_inst_[inst] < 0) return;
    One& o = ones_[static_cast<size_t>(by_inst_[inst])];
    if (o.pose >= 0) free_poses_.push_back(o.pose), o.pose = -1;
    if (!o.there) return;
    hold();
    sim_.remove(o.body);
    o.there = false;
}

// ---- the multiplayer --------------------------------------------------------------------------------------------------

void Props::set_follower(bool f) {
    if (follower_ == f) return;
    hold();
    follower_ = f;
    pushes_.clear();
    for (One& o : ones_)
        if (o.there && !o.piece) sim_.set_fixed(o.body, f || (o.spawnflags & 8u));
}

void Props::take_moved(std::vector<Moved>* out) {
    hold();
    for (One& o : ones_) {
        if (o.piece || !o.there || o.told) continue;
        const rigid::Body& b = sim_.body(o.body);
        Moved m;
        m.entity = o.entity;
        m.asleep = b.asleep;
        sim_.pose(o.body, m.xf);
        out->push_back(m);
        o.told = true;
    }
}

void Props::all_moved(std::vector<Moved>* out) const {
    const_cast<Props*>(this)->hold();
    for (const One& o : ones_) {
        if (o.piece || !o.there || !o.moved) continue;
        Moved m;
        m.entity = o.entity;
        m.asleep = sim_.body(o.body).asleep;
        sim_.pose(o.body, m.xf);
        out->push_back(m);
    }
}

bool Props::stands(int e, float xf[12]) const {
    const One* o = of(e);
    if (!o || !o->there) return false;
    const_cast<Props*>(this)->hold();
    sim_.pose(o->body, xf);
    return true;
}

void Props::place(int e, const float xf[12]) {
    One* o = of(e);
    if (!o || !o->there) return;
    hold();
    const rigid::Body& b = sim_.body(o->body);
    float lo[3], hi[3];
    memcpy(lo, b.mn, 12), memcpy(hi, b.mx, 12);
    sim_.place(o->body, xf);
    publish(*o);
    o->moved = true;
    mover(lo, hi);  // pieces that lay on it
}

}  // namespace phys

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "physics_feed.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

#include "../platform/jobs.h"
#include "../platform/log.h"

namespace demo {

PhysicsFeed::PhysicsFeed() {
    props.post = [this](void (*fn)(void*), void* ctx) {
        thread_.post([fn, ctx] {
            plat::claim_physics_slot();  // its own scratch in the coll::World (game/thread_slot.h)
            fn(ctx);
        });
    };
    props.wait = [this] { thread_.drain(); };
    props.done = [this] { return thread_.idle(); };
}

bool PhysicsFeed::start(const char* data_dir, const char* map, const vmapfmt::VmapView& view, const vsurffmt::View* surf, ent::System& ents, coll::World& world) {
    stop();
    char path[256];
    snprintf(path, sizeof path, "%s/maps/%s.vphys", data_dir, map);
    if (!plat::read_file(path, &file_)) {
        LOGI("physics: %s has no .vphys: its props stand still (convert it again)", map);
        return false;
    }
    if (!vphysfmt::parse(static_cast<const uint8_t*>(file_.data), file_.size, &view_) || !props.init(&view_, surf, view, &ents, &world)) {
        LOGI("physics: maps/%s.vphys is not one of this version's", map);
        file_.release();
        return false;
    }
    LOGI("physics: %d bodies, %u KB", props.bodies(), static_cast<unsigned>(file_.size / 1024));
    return true;
}

void PhysicsFeed::stop() {
    props.clear();
    tracks_.clear();
    file_.release();
}

void PhysicsFeed::write(const Stand& s, float m[12]) {
    const float x = s.q[0], y = s.q[1], z = s.q[2], w = s.q[3];
    const float r[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 2 * (x * y + z * w), 1 - 2 * (x * x + z * z),
                        2 * (y * z - x * w),     2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)};
    for (int a = 0; a < 3; ++a) {
        for (int k = 0; k < 3; ++k) m[a * 4 + k] = r[a * 3 + k];
        m[a * 4 + 3] = s.pos[a];
    }
}

void PhysicsFeed::read(const float m[12], Stand* s) {
    for (int a = 0; a < 3; ++a) s->pos[a] = m[a * 4 + 3];
    float* q = s->q;
    const float tr = m[0] + m[5] + m[10];
    if (tr > 0) {
        const float k = sqrtf(tr + 1.f) * 2.f;
        q[3] = 0.25f * k, q[0] = (m[9] - m[6]) / k, q[1] = (m[2] - m[8]) / k, q[2] = (m[4] - m[1]) / k;
    } else if (m[0] > m[5] && m[0] > m[10]) {
        const float k = sqrtf(1.f + m[0] - m[5] - m[10]) * 2.f;
        q[3] = (m[9] - m[6]) / k, q[0] = 0.25f * k, q[1] = (m[1] + m[4]) / k, q[2] = (m[2] + m[8]) / k;
    } else if (m[5] > m[10]) {
        const float k = sqrtf(1.f + m[5] - m[0] - m[10]) * 2.f;
        q[3] = (m[2] - m[8]) / k, q[0] = (m[1] + m[4]) / k, q[1] = 0.25f * k, q[2] = (m[6] + m[9]) / k;
    } else {
        const float k = sqrtf(1.f + m[10] - m[0] - m[5]) * 2.f;
        q[3] = (m[4] - m[1]) / k, q[0] = (m[2] + m[8]) / k, q[1] = (m[6] + m[9]) / k, q[2] = 0.25f * k;
    }
    const float l = 1.f / fmaxf(sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]), 1e-6f);
    for (int k = 0; k < 4; ++k) q[k] *= l;
}

void PhysicsFeed::begin(float dt) {
    if (!props.on()) return;
    props.collect();
    for (Track& t : tracks_) {
        if (t.t >= 1.f) continue;
        t.t = fminf(1.f, t.t + dt / t.span);
        const float side = t.from.q[0] * t.to.q[0] + t.from.q[1] * t.to.q[1] + t.from.q[2] * t.to.q[2] + t.from.q[3] * t.to.q[3] < 0 ? -1.f : 1.f;
        float l = 0;
        for (int k = 0; k < 3; ++k) t.now.pos[k] = t.from.pos[k] + (t.to.pos[k] - t.from.pos[k]) * t.t;
        for (int k = 0; k < 4; ++k) t.now.q[k] = t.from.q[k] + (side * t.to.q[k] - t.from.q[k]) * t.t, l += t.now.q[k] * t.now.q[k];
        l = l > 1e-9f ? 1.f / sqrtf(l) : 1.f;
        for (float& c : t.now.q) c *= l;
        float xf[12];
        write(t.now, xf);
        props.place(t.entity, xf);
    }
}

void PhysicsFeed::tell(std::vector<net::PropsMsg>* sure, std::vector<net::PropsMsg>* once, uint32_t now_ms, bool all) {
    moved_.clear();
    if (all) props.all_moved(&moved_);
    else props.take_moved(&moved_);
    for (const phys::Props::Moved& m : moved_) {
        if (m.entity < 0 || m.entity > 0xFFFF) continue;
        std::vector<net::PropsMsg>* const to = all || m.asleep || !once ? sure : once;
        if (to->empty() || to->back().count == net::kNetMaxProps) {
            to->emplace_back();
            to->back().time_ms = now_ms;
        }
        Stand s;
        read(m.xf, &s);
        bool there = true;
        for (float c : s.pos) there = there && fabsf(c) < net::kMaxCoord;
        if (!there) continue;
        net::PropsMsg::One& o = to->back().p[to->back().count++];
        o.entity = static_cast<uint16_t>(m.entity);
        o.rests = m.asleep;
        memcpy(o.pos, s.pos, sizeof o.pos);
        memcpy(o.q, s.q, sizeof o.q);
    }
    for (auto* v : {sure, once})
        if (v && !v->empty() && !v->back().count) v->pop_back();
}

void PhysicsFeed::told(const net::PropsMsg& m) {
    if (!props.on() || !props.follower()) return;
    for (int i = 0; i < m.count; ++i) {
        const net::PropsMsg::One& o = m.p[i];
        float xf[12];
        if (!props.stands(o.entity, xf)) continue;
        Stand to;
        memcpy(to.pos, o.pos, sizeof to.pos);
        memcpy(to.q, o.q, sizeof to.q);
        Track* t = nullptr;
        for (Track& k : tracks_)
            if (k.entity == o.entity) t = &k;
        if (!t) {
            tracks_.emplace_back();
            t = &tracks_.back();
            t->entity = o.entity;
            t->time_ms = m.time_ms - 50;
            read(xf, &t->now);
            t->t = 1.f;
        }
        const int32_t since = static_cast<int32_t>(m.time_ms - t->time_ms);
        if (since <= 0) continue;  // an older one that took longer
        t->time_ms = m.time_ms;
        t->from = t->now;
        t->to = to;
        t->t = 0;
        t->span = fminf(fmaxf(static_cast<float>(since) / 1000.f, 0.034f), 0.15f);
    }
}

}  // namespace demo

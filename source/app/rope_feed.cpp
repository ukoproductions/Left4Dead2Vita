// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rope_feed.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../platform/jobs.h"
#include "../platform/log.h"

namespace demo {

void RopeFeed::finish(plat::Aside& thread) {
    if (busy_.load(std::memory_order_acquire)) thread.drain();
}

void RopeFeed::clear(plat::Aside& thread) {
    finish(thread);
    ropes_.clear();
    draw_.clear();
    winds_.clear();
    tied_.clear();
}

void RopeFeed::setup(const char* data_dir, ent::System& ents, const coll::World& world, plat::Jobs* jobs, plat::Aside& thread) {
    clear(thread);
    if (!ready_) return;
    for (int e = 0; e < ents.count(); ++e) {
        if (!ents.alive(e)) continue;
        if (ents.is_class(e, "env_wind")) {
            auto num = [&](const char* k, float none) {
                const std::string t = ents.value(e, k);
                return t.empty() ? none : static_cast<float>(atof(t.c_str()));
            };
            wind::Keys k;
            k.min_wind = static_cast<int>(num("minwind", 0)), k.max_wind = static_cast<int>(num("maxwind", 0));
            k.min_gust = static_cast<int>(num("mingust", 0)), k.max_gust = static_cast<int>(num("maxgust", 0));
            k.min_gust_delay = num("mingustdelay", 0), k.max_gust_delay = num("maxgustdelay", 0), k.gust_for = num("gustduration", 0);
            k.turn = static_cast<int>(num("gustdirchange", 0));
            k.radius = num("windradius", -1);
            float pitch = 0;
            sscanf(ents.value(e, "angles").c_str(), "%f %f", &pitch, &k.yaw);
            ents.position(e, k.pos);
            winds_.emplace_back();
            winds_.back().entity = e;
            winds_.back().init(k, static_cast<uint32_t>(e));
            continue;
        }
        if (!ents.is_class(e, "keyframe_rope") && !ents.is_class(e, "move_rope")) continue;
        const rope::Def d = rope::def_of([&](const char* k) { return ents.value(e, k); }, static_cast<uint32_t>(atoi(ents.value(e, "spawnflags").c_str())));
        const std::string next = ents.value(e, "NextKey");
        const int to = next.empty() ? -1 : ents.find_name_from(-1, next.c_str());
        float a[3], b[3];
        ents.position(e, a);
        if (to >= 0) ents.position(to, b);
        else if (!d.dangling) continue;  // [SDK] the last of a row
        ropes_.add(d, e, to, a, to >= 0 ? b : nullptr);
        tied_.push_back(!ents.value(e, "parentname").empty() || (to >= 0 && !ents.value(to, "parentname").empty()));
    }
    if (!ropes_.count()) return;
    struct Hang {
        rope::Ropes* r;
        const coll::World* w;
    } h{&ropes_, &world};
    const auto some = [](void* c, int begin, int end) {
        const Hang& x = *static_cast<const Hang*>(c);
        for (int i = begin; i < end; ++i) x.r->hang(i, x.w);
    };
    if (jobs) jobs->parallel_for(ropes_.count(), some, &h);
    else some(&h, 0, ropes_.count());
    draw_.load(data_dir, ropes_);
}

void RopeFeed::draw(const render::DecalView& v, const float eye[3], bool (*sees)(void*, const float*, const float*), void* ctx, plat::Aside& thread) {
    if (!ropes_.count()) return;
    finish(thread);
    draw_.draw(v, eye, ropes_, sees, ctx);
}

void RopeFeed::update(float dt, const float eye[3], ent::System& ents, const coll::World& world, plat::Aside& thread) {
    const size_t n = static_cast<size_t>(ropes_.count());
    if (!n || dt <= 0) return;
    finish(thread);
    for (wind::Wind& w : winds_)
        if (w.entity >= 0 && !ents.alive(w.entity)) w.entity = -1;
    turn_ = (turn_ + 1) % 16;
    for (size_t i = 0; i < n; ++i) {
        const int k = static_cast<int>(i);
        rope::Rope& r = ropes_.edit(k);
        if (!r.lives) continue;
        if (!ents.alive(r.ends[0])) {
            r.lives = false;
            continue;
        }
        // [SDK] InputBreak: this one's start, and the end of whatever goes to it.
        if (r.held[0] && ents.rope_cut(r.ends[0])) ropes_.let_go(k, 0);
        if (r.held[1] && r.ends[1] >= 0 && ents.rope_cut(r.ends[1])) ropes_.let_go(k, 1);
        if (!tied_[i] && i % 16 != turn_) continue;
        for (int e = 0; e < 2; ++e) {
            if (r.ends[e] < 0 || !ents.alive(r.ends[e])) continue;
            float p[3];
            ents.position(r.ends[e], p);
            ropes_.end_at(k, e, p);
        }
    }
    dt_ = dt;
    memcpy(eye_[0], eye, sizeof eye_[0]);
    for (wind::Wind& w : winds_) w.step(dt);
    ropes_.update(dt, eye_, 1, winds_.data(), static_cast<int>(winds_.size()), &world, rope::Ropes::Which::Colliding);
    busy_.store(true, std::memory_order_relaxed);
    thread.post([this] {
        ropes_.update(dt_, eye_, 1, winds_.data(), static_cast<int>(winds_.size()), nullptr, rope::Ropes::Which::Free);
        busy_.store(false, std::memory_order_release);
    });
}

}  // namespace demo

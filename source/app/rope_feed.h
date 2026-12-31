// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 The maps' ropes and cables in the app (game/rope.h, render/rope_renderer.h): made from the entities, tied to them,
// moved beside the frame. They are for the eye alone: each Vita has its own, only what breaks one comes from the host.
#pragma once

#include <atomic>
#include <vector>

#include "../game/entities.h"
#include "../game/rope.h"
#include "../platform/aside.h"
#include "../render/rope_renderer.h"

namespace plat {
class Jobs;
}

namespace demo {

class RopeFeed {
public:
    bool init(int screen_w) { return ready_ = draw_.init(screen_w); }
    // When a round begins, after the map's lights. Every rope hangs for five seconds first, on all the cores of `jobs`.
    void setup(const char* data_dir, ent::System& ents, const coll::World& world, plat::Jobs* jobs, plat::Aside& thread);
    void clear(plat::Aside& thread);
    void draw(const render::DecalView& v, const float eye[3], bool (*sees)(void*, const float*, const float*), void* ctx, plat::Aside& thread);
    // After draw: where their ends are now; then they go on on `thread` until the next picture.
    void update(float dt, const float eye[3], ent::System& ents, const coll::World& world, plat::Aside& thread);
    int count() const { return ropes_.count(); }
    int drawn() const { return draw_.drawn(); }
    int moving() const { return ropes_.moving(); }

private:
    void finish(plat::Aside& thread);
    rope::Ropes ropes_;
    render::RopeRenderer draw_;
    std::vector<wind::Wind> winds_;
    std::vector<uint8_t> tied_;  // to something that may move: looked at every frame, the rest in turn
    size_t turn_ = 0;
    std::atomic<bool> busy_{false};
    float dt_ = 0, eye_[1][3] = {};
    bool ready_ = false;
};

}  // namespace demo

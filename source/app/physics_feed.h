// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 The physics props (game/prop_physics.h) in the app: the map's file, the thread the steps run on, and on a joined
// player's Vita the way from one word of the host to the next.
#pragma once

#include <vector>

#include "../game/prop_physics.h"
#include "../net/game_msgs.h"
#include "../platform/aside.h"
#include "../platform/file.h"

namespace demo {

class PhysicsFeed {
public:
    phys::Props props;

    PhysicsFeed();
    ~PhysicsFeed() { stop(); }
    // After ent::System::init of the same map; `surf` may be null. False: the map was converted before v1.1.0: its props stand
    // where they are, as before.
    bool start(const char* data_dir, const char* map, const vmapfmt::VmapView& view, const vsurffmt::View* surf, ent::System& ents, coll::World& world);
    void stop();  // before the entities or the coll::World go
    plat::Aside& thread() { return thread_; }  // for what else may be done beside a frame (app/rope_feed.h)

    void begin(float dt);  // before ent::System::update
    void end(float dt, const std::vector<phys::Person>& people) { props.launch(dt, people); }

    // The multiplayer. `all`: whatever has moved since the map began (for who comes in), else what has moved since the last
    // call; several messages when it is more than one holds.
    void tell(std::vector<net::PropsMsg>* sure, std::vector<net::PropsMsg>* once, uint32_t now_ms, bool all);
    void told(const net::PropsMsg& m);

private:
    struct Stand { float pos[3], q[4]; };
    struct Track {
        int entity;
        uint32_t time_ms;
        Stand from, to, now;
        float t, span;
    };
    static void write(const Stand& s, float xf[12]);
    static void read(const float xf[12], Stand* s);

    plat::FileData file_;
    vphysfmt::View view_;
    plat::Aside thread_{"physics"};
    std::vector<Track> tracks_;
    std::vector<phys::Props::Moved> moved_;
};

}  // namespace demo

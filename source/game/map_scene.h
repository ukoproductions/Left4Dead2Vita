// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0: a scene a map plays itself (logic_choreographed_scene): its spoken lines, and the points in
// it that set off the map's outputs. [Bin] server.dll CSceneEntity (vtable 0x1063dcfc), facts only:
//
// - Start is refused while it plays, when the game's scene file has no such scene (nothing at all then:
//   no OnStart), and when a survivor with a part in it is dead (one named "Gambler", or the only actor,
//   even without an event);
// - its time runs with the game's; what is due starts. An event belongs to an actor: when nobody of that
//   name is there it is left out, the map's outputs (type FIRETRIGGER, parameter N: OnTriggerN) as well;
// - past the end of its last event it stops: OnCompletion. Cancel, while it plays: OnCanceled instead;
// - the marks "active" and "inactive" in the file mean nothing: no channel is ever left out.
//
// Who plays a part: "!target1".."!target8", the entity its key target1..8 names; else an entity of that
// name; else the survivor. What a scene holds comes from sndconv's scenes/lines.txt (talker::Scenes).
#pragma once

#include <string.h>
#include <strings.h>

#include <string>
#include <utility>
#include <vector>

namespace mapscene {

struct Event {
    float at = 0;            // seconds into the scene
    int output = 0;          // N of OnTriggerN; 0: a sound
    std::string actor;       // empty: nobody's
    std::string sound;
};

struct Info {
    bool missing = false;    // the game has no such scene
    float seconds = 0;       // to the end of its last event
    std::vector<Event> events;       // by time
    std::vector<std::string> cast;   // whose death keeps it from starting
};

class Run {
public:
    bool on = false, paused = false;
    int activator = -1;

    void start(Info info, int who) {
        info_ = std::move(info);
        t_ = 0;
        next_ = 0;
        on = true;
        paused = false;
        activator = who;
    }
    void stop() { on = paused = false; }
    float time() const { return t_; }
    const Info& info() const { return info_; }

    // What comes due goes to `play(const Event&)`. True: the scene is over.
    template <class F>
    bool step(float dt, F play) {
        if (!on || paused) return false;
        while (on && next_ < info_.events.size() && info_.events[next_].at <= t_) play(info_.events[next_++]);
        if (!on) return false;  // something it set off ended it
        t_ += dt;
        if (t_ <= info_.seconds) return false;
        // What falls between the last look and the end.
        while (on && next_ < info_.events.size()) play(info_.events[next_++]);
        if (!on) return false;
        on = false;
        return true;
    }

private:
    Info info_;
    float t_ = 0;
    size_t next_ = 0;
};

// [Bin] 0x10351080: the names a scene may call a survivor by, to the talker's (talk_feed.h). Null: none
// of them.
inline const char* survivor_name(const char* role) {
    static const char* const kNames[][2] = {
        {"Gambler", "Gambler"}, {"Nick", "Gambler"},     {"Producer", "Producer"}, {"Rochelle", "Producer"}, {"Coach", "Coach"},
        {"Mechanic", "Mechanic"}, {"Ellis", "Mechanic"}, {"NamVet", "NamVet"},     {"Bill", "NamVet"},       {"TeenGirl", "TeenGirl"},
        {"Zoey", "TeenGirl"}, {"TeenAngst", "TeenGirl"}, {"Biker", "Biker"},       {"Francis", "Biker"},     {"Manager", "Manager"},
        {"Louis", "Manager"}};
    for (const auto& n : kNames)
        if (strcasecmp(n[0], role) == 0) return n[1];
    return nullptr;
}

}  // namespace mapscene

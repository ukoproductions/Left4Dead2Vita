// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 how the dead come back: the rescue closets. A clean-room version of server.dll's CSurvivorRescue
// (0x102cc7d0 to 0x102cf920) and the director's look for somebody to bring back (0x102722d0, 0x1026eb10,
// 0x10266390, 0x1026e9e0). [Bin] unless marked:
//
// - A map has places for it (info_survivor_rescue). Those a way leads to have their closet: the nav areas
//   within 350 of the nearest one, not on from one with a door in it. The doors that are shut then are rescue
//   doors: nothing can break them, until somebody opens them or a finale starts.
// - Every 2.5 s, once somebody has left the start, the director puts one dead survivor in one of them: dead for
//   60 s, a player before a bot, else the one dead longest. Not while an event, a finale's fight or a panic in
//   an arena goes on.
// - The place: nobody waits there, nobody was brought back there yet, no survivor stands in the closet; without
//   a shut door it is out of the survivors' sight. The way to the nearest survivor is 2000 at most. One with a
//   shut door comes first, then the nearest. If a door of it stands open it is shut, and that was all for this
//   look.
// - With every survivor in a finale's area, or (before its event) an arena's: also places used before, in the
//   finale's or an arena's areas, up to 4000 away, and the first of the dead in the team's order; in a finale's
//   however short ago they died.
// - Whoever waits calls after 1 s and every 6 s. They are free when somebody opens a rescue door of the closet,
//   or when nothing is between the place and the middle of a survivor on their feet within 1000 (from 1.5 s on,
//   twice a second). When no survivor is within 2500 (4500) any more, the place is given up and the next look
//   finds another one. When an event begins whoever waits is back at once.
// - A closet whose rescue door is opened while nobody waits in it is used up. A rescue door that has been opened
//   is a door like any other from then on, shut again or not.
//
// The waiting one stays a dead player who watches the others; the others see them stand in the closet. (The DLL
// has a state in which a camera looks at them from outside; nothing in it puts a player into that state.)
//
// Platform-independent and host-tested.
#pragma once

#include <stdint.h>

#include <functional>
#include <vector>

#include "navmesh.h"

namespace rescue {

constexpr float kLookEvery = 2.5f, kLookSoon = 0.1f;            // rescue_interval; after one was put somewhere
constexpr float kMinDead = 60.f;                                // rescue_min_dead_time
constexpr float kRange = 2000.f, kFinaleRange = 4000.f;         // rescue_spawn_range, rescue_ignore_distance; rescue_finale_...
constexpr float kFurther = 500.f;                               // a way that much longer still counts as one
constexpr float kCloset = 350.f;                                // from the place to its area, and how far a closet reaches
constexpr float kInTheWay = 350.f;                              // a survivor in a closet's area so near spoils it
constexpr float kSeenRange = 1000.f, kSeenUp = 35.5f;           // rescue_range; the point looked at, over the place
constexpr float kSeenFirst = 1.5f, kSeenEvery = 0.5f;
constexpr float kCallFirst = 1.f, kCallEvery = 6.f;             // rescue_yell_delay, rescue_yell_interval
constexpr float kHealth = 50.f;                                 // z_survivor_respawn_health
constexpr int kNobody = -1000;

// What a way there costs ([Bin] 0x102d1e30): as far as it is, twice that for a step up of more than 18, more for a
// drop; no crawling, nothing higher than 57 or deeper than 200, a ladder twice its length.
struct Cost : navm::NavMesh::Toll {
    const navm::NavMesh* nav = nullptr;
    float cost(int from, int to, const navm::NavMesh::LadderLink* ladder, float up) const override;
};

// One of the team. Its number is its place in the list: 0 the player, 1 + k the bot k.
struct Mate {
    bool here = false;       // there is such a survivor
    bool human = false;
    bool alive = false;
    bool able = false;       // on its feet, held by nothing
    float dead_for = 0;      // seconds
    int area = -1;           // the nav area it stands in, or stood in last
    float pos[3] = {0, 0, 0};
    float middle[3] = {0, 0, 0};  // of its body
};

enum class Door : uint8_t { Gone, Shut, Open };  // Open: anything but shut and still

// How things stand, and what the rule asks of the map.
struct Scene {
    const navm::NavMesh* nav = nullptr;
    const Mate* team = nullptr;
    int count = 0;
    bool allowed = true;     // the mode has rescues (modes based on co-op), and sv_rescue_disabled is 0
    bool left_start = false; // somebody has left the start
    bool event = false;      // the director's event is not "none"
    bool arena = false;      // a panic that began in an arena goes on
    bool arena_done = false; // one has begun in this round
    std::function<Door(int door)> door;
    std::function<bool(const float from[3], const float to[3])> clear;  // nothing between them
    std::function<bool(const float at[3], int area)> watched;           // a survivor sees the place
};

struct Event {
    enum Type : uint8_t {
        Waits,      // `who` waits at `spot` from now on
        Calls,      // ... calls for help
        Free,       // ... is back: put them there. `by` freed them (kNobody: nobody did), `door` or -1
        Abandoned,  // ... waits there no more
        ShutDoor,   // `door` is to be shut
    };
    Type type = Waits;
    int spot = -1, who = kNobody, by = kNobody, door = -1;
};

struct Spot {
    int entity = -1;
    float pos[3] = {0, 0, 0}, yaw = 0;
    int area = -1;               // -1: no nav area near, or one no way leads to: it has no closet
    bool finale = false;         // its area is a finale's or an arena's
    std::vector<int> areas;      // the closet
    std::vector<int> doors;
    int used = 0;
    int who = kNobody;           // waits there
    float call_in = 0, see_in = 0;
};

class Closets {
public:
    void clear();
    // The map's places as a round begins. `door_in` tells the prop door whose box reaches into this one, -1 none;
    // it is the closet's when it is shut. Marks the areas in the mesh.
    void add(int entity, const float pos[3], float yaw, navm::NavMesh* nav, const std::function<int(const float lo[3], const float hi[3])>& door_in,
             const std::function<Door(int door)>& door);
    const std::vector<Spot>& spots() const { return spots_; }
    // Where `who` waits, -1 nowhere.
    int waiting(int who) const;

    // Every frame. (The ways to the closets are measured from one survivor a frame.)
    void update(float dt, const Scene& s, std::vector<Event>* out);
    // Somebody opens a rescue door.
    void opened(int door, int by, std::vector<Event>* out);
    // The director's next look comes then (a test's round is short).
    void look_in(float seconds) { look_in_ = seconds; }

private:
    bool finale(const Scene& s, bool* any_time) const;
    int dead(const Scene& s, bool finale, bool any_time) const;
    void measure(const Scene& s, const Mate& t);
    float way(size_t spot, bool far) const;
    void abandon(std::vector<Event>* out);
    bool put(const Scene& s, bool finale, int who, std::vector<Event>* out);
    void free(size_t spot, int by, int door, std::vector<Event>* out);

    std::vector<Spot> spots_;
    std::vector<int> areas_;     // the spots', for the search
    float look_in_ = 0;
    int turn_ = -1;              // whose ways are measured next; -1: no look goes on
    bool near_ = false, far_ = false;
    struct Ways {                // from where a survivor stands to every spot, [0] as far as usual, [1] as in a finale
        int area = -1;
        float from[3] = {0, 0, 0};
        std::vector<navm::NavMesh::Way> to[2];
    };
    std::vector<Ways> ways_;
    const navm::NavMesh* nav_ = nullptr;
};

}  // namespace rescue

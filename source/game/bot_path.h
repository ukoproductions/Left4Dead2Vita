// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.3: how a survivor bot finds its way over the nav mesh and walks it: what a way costs it, the
// points it walks to, following them, climbing over and stepping round what is in between, and what
// happens when it gets stuck. [SDK] the public NextBot code (Path, PathFollower, ChasePath,
// PlayerLocomotion, ILocomotion's stuck monitor), with what server.dll's own version does otherwise
// ([Bin]; docs/SPEC_survivor_bots.md section 12). Platform-independent; host-tested (bot_path_test).
#pragma once

#include <stdint.h>

#include <functional>
#include <vector>

#include "collision.h"
#include "navmesh.h"

namespace bpath {

// The walker's measures: [Bin] SurvivorLocomotion's, and its hull.
struct Shape {
    float width = 32.f, stand = 71.f, crouch = 36.f;
    float step = 18.f, jump = 57.f, drop = 200.f;
    float run = 230.f, walk = 100.f;
    float slope = 0.6f;  // steeper than this it does not count as walking there
    // v0.66.6 [Bin] a common or a Witch (ZombieBotLocomotion): onto a ledge it climbs with a clip, whenever one
    // is in its way, and over a gap it jumps; Want says where to, and its legs do it. A player jumps.
    bool climber = false;
};

// What a brush model that stands in its way is to it.
struct Thing {
    bool open = false;    // [Bin] 0x104ae900: nothing to go round: a door that is not open, a brush that comes and goes
    bool breaks = false;  // it can break it, and go on then
    bool climb = true;    // [SDK] IsAbleToClimbOnto: no door, nothing its data keeps bots off
    bool thin = false;    // v0.66.6 [Bin] 0x10351d30: next to no health: a common or the Witch runs straight through
    bool guarded = false; // v1.0.6 obst::Only: not while it wanders about calmly
    bool loose = false;   // [Bin] 0x104bc030: a thing that moves, or a breakable prop: climbed over at any time
    bool leaf = false;    // a prop_door standing open, and where to go to pass it by:
    float round[2] = {0, 0};
};

// v0.66.6 where a way crosses from one area into the next.
enum class Cross : uint8_t {
    Near,    // [Bin] 0x104b2690, a survivor's: the nearest point it can pass
    Middle,  // [Bin] 0x10475b30: the middle of the border
    Spread,  // [Bin] 0x104116b0, a chasing common's: each its own place along it, so that a mob fills the passage
};

struct World {
    const coll::World* solid = nullptr;
    const navm::NavMesh* nav = nullptr;
    std::function<Thing(int model)> thing;  // null: everything is in the way
    // v0.66.6 whose way it is: what is solid to it, which team's blocked areas it keeps out of.
    uint32_t mask = vmapfmt::MASK_PLAYERSOLID;
    int team = navm::NavMesh::kSurvivors;
    Cross cross = Cross::Near;
    int who = 0;               // its entity index (Spread)
};

// [Bin] SurvivorBotPathCost (0x1038e000).
struct Cost : navm::NavMesh::Toll {
    const navm::NavMesh* nav = nullptr;
    Shape shape;
    int who = 2;                             // its entity index: no two bots like the same way best
    // It goes through fire when there is no other way. [Bin] false only while it takes its time with something
    // (ShouldHurry says no: lifting a friend who has 50 health left), and it plans no ways then.
    bool hurry = true;
    const uint8_t* light = nullptr;          // each area's brightness, 255 = 1 (null: not known)
    const float* taste = nullptr;            // v0.67.0 taste_of(who, ...) of each area (null: worked out)
    static float taste_of(int who, uint32_t nav_id);
    std::function<float(int area)> water;    // how deep it is there, units
    std::function<bool(int area)> burns;     // fire or acid lies there
    std::function<bool(int area)> seen;      // a living human sees it (null: not known)
    float cost(int from, int to, const navm::NavMesh::LadderLink* ladder, float up) const override;
    float cost(int from, int to, const navm::NavMesh::LadderLink* ladder) const { return cost(from, to, ladder, ladder ? 0.f : nav->step_up(from, to)); }
    bool can(navm::NavMesh::Can* out) const override;
};

enum class Kind : uint8_t { Ground, DropDown, ClimbUp, Gap, LadderUp, LadderDown };

struct Segment {
    int area = -1;
    uint8_t how = navm::NavMesh::kNoWay;
    Kind kind = Kind::Ground;
    int16_t link = -1;           // the ladder, in NavMesh::ladder_links()
    float pos[3] = {0, 0, 0};
    float forward[3] = {0, 0, 0};  // from here to the next one
    float length = 0, curvature = 0;
};

constexpr int kMaxSegments = 256;  // [SDK] MAX_PATH_SEGMENTS

struct Route {
    std::vector<Segment> seg;
    bool whole = false;  // it leads all the way there
    bool ok() const { return !seg.empty(); }
    int size() const { return static_cast<int>(seg.size()); }
    void clear() { seg.clear(), whole = false; }
    const float* end() const { return seg.back().pos; }
};

// [SDK] Path::Compute: from `feet` (whose area is, or was last, `start`) to `goal` (in area `goal_area`,
// -1: looked for). False when there is no way; the route then goes as near as it can.
// v0.67.0 `part` false: it wants none that ends short of it.
bool plan(const World& w, const Shape& s, const navm::NavMesh::Toll& toll, const float feet[3], int start, const float goal[3],
          int goal_area, Route* out, bool part = true);
// [SDK] ComputePathDetails and PostProcess: the points of a way over these areas.
void lay(const World& w, const Shape& s, const std::vector<navm::NavMesh::Step>& way, const float feet[3], const float goal[3], Route* out);
// [SDK] BuildTrivialPath: straight there.
void straight(const World& w, const float feet[3], const float goal[3], Route* out);

// v0.66.6 a sweep that goes through whatever does not count as in its way ([Bin] NextBotTraversableTraceFilter).
void sweep(const World& w, const float a[3], const float b[3], const float lo[3], const float hi[3], bool later, coll::Trace* tr);

// Can it walk from one place to the other ([Bin] 0x104aed90)? A narrow hull above step height finds nothing
// in the way, and the other place is no higher than it jumps. `later`: what it can open or break does not
// count. `part`: how far it got.
bool passable(const World& w, const Shape& s, const float from[3], const float to[3], bool later, float* part = nullptr);
// [SDK] IsGap: no floor within a jump's height below.
bool gap(const World& w, const Shape& s, const float at[3]);

// What it knows of itself, ten times a second ([Bin] nb_update_frequency).
struct Here {
    float dt = 0.1f;
    float feet[3] = {0, 0, 0}, vel[3] = {0, 0, 0};
    float floor[3] = {0, 0, 1};  // the ground's normal
    bool on_ground = true, ducked = false, on_ladder = false;
    int area = -1;               // where it stands, or stood last
    bool edge_of_fire = false;   // [Bin] what hurts lies one step ahead, not where it stands, and it was burnt lately
    bool busy = false;           // v0.66.6 a climber: on its way up or over a gap
    const float* motion = nullptr;  // ... the level way it has been going, as its legs know it (null: by `vel`)
};

// What its legs are to do until the next time.
struct Want {
    bool go = false;
    float dir[2] = {0, 0};     // the level way to press
    bool jump = false;
    bool leap = false;         // over a gap: at once at full speed that way
    bool look = false;         // where it looks when nothing else wants its eyes
    float at[2] = {0, 0};
    int ladder = -1;           // the segment of a ladder to get onto: the caller climbs it, then calls climbed()
    const char* lost = nullptr;  // the route was dropped: why
    bool arrived = false;
    bool stuck = false;        // [SDK] OnStuck: now, and every second while it lasts
    // v0.66.6 a climber's.
    bool climb = false;        // onto `spot`, that way
    float up[2] = {0, 0};
    float spot[3] = {0, 0, 0};  // the ledge; with `leap`: where it lands beyond the gap
    float speed = 0;           // [SDK] AdjustSpeed: how fast it wants to go: slower where the way turns
    bool ask = false;          // [SDK] Approach: towards `to`
    float to[3] = {0, 0, 0};
};

class Walker {
public:
    Route route;
    int goal = -1;             // the segment it walks to
    float look_ahead = 0;      // [Bin] SetMinLookAheadDistance: so far along its way it looks for a point it can walk straight to; 0: from one to the next

    void set(Route&& r);       // [SDK] OnPathChanged: from its first point
    void drop();
    bool has_route() const { return route.ok() && goal >= 0; }
    // `walk` false: it stays where it is, its way kept.
    void step(const World& w, const Shape& s, const Here& h, uint32_t* rng, Want* out, bool walk = true);
    void climbed();            // it is off the ladder: on to the next point
    bool stuck() const { return stuck_; }
    float stuck_for() const { return stuck_ ? stuck_since_ : 0.f; }
    void free(const float feet[3]);  // [SDK] ClearStuckStatus
    void reset(const float feet[3]);  // [SDK] ILocomotion::Reset: put somewhere else
    bool in_the_air() const { return jumping_ || landing_; }
    const float* heading() const { return moving_; }  // [SDK] GetGroundMotionVector: the level way it has been going, 0 0 at rest
    // v0.66.6 for a climber, whose legs move by themselves after this: `step` leaves the stuck monitor to them
    // (its feet, whether it was asked to go anywhere, how fast it wants to), and `rest` is for a step it goes
    // without its way (straight at somebody).
    void rest(const Here& h);
    void pace(float speed) { speed_ = speed; }
    void watch(const float feet[3], float dt, bool asked, bool* stuck_now);
    bool trying() const { return idle_ <= 0.25f; }  // [SDK] IsAttemptingToMove
    // [SDK] IsDiscontinuityAhead: it is on such a stretch, or one lies anywhere on the rest of the way.
    bool ahead(Kind k) const;

private:
    const Segment* next(int i) const { return i + 1 < route.size() ? &route.seg[static_cast<size_t>(i + 1)] : nullptr; }
    void follow(const World& w, const Shape& s, const Here& h, uint32_t* rng, Want* out, float sum[2], int* asks);
    bool progress(const World& w, const Shape& s, const Here& h, Want* out);
    bool at_goal(const World& w, const Shape& s, const Here& h) const;
    bool ladder(const World& w, const Shape& s, const Here& h, Want* out);
    bool climb(const World& w, const Shape& s, const Here& h, const float forward[3], Want* out);
    bool leap(const World& w, const Shape& s, const Here& h, float range, Want* out);
    void avoid(const World& w, const Shape& s, const Here& h, bool busy, const float forward[3], const float left[3], float to[3]);
    bool climb_ahead(const Here& h, float range) const;
    float curvature(const float feet[3]) const;

    float avoid_in_ = 0, wait_in_ = 0, skip_in_ = 0, hold_in_ = 0, age_ = 0;
    float moving_[2] = {0, 0};  // [SDK] GetGroundMotionVector: the way it has been going
    // Its jump ([SDK] PlayerLocomotion).
    bool jumping_ = false, landing_ = false, gap_ = false, left_ground_ = false;
    float jump_for_ = 0, land_at_[3] = {0, 0, 0};
    // [SDK] ILocomotion::StuckMonitor.
    bool stuck_ = false;
    float anchor_[3] = {0, 0, 0}, anchored_ = 0, idle_ = 1.f, stuck_since_ = 0, tell_in_ = 0, speed_ = 230.f;
};

// [SDK] PlayerLocomotion::Approach: the four movement keys, each pressed when more than a quarter of the
// way lies its way, so it goes in one of eight directions from where it looks. -1, 0 or 1 each.
void keys(const float dir[2], float yaw_deg, float* forward, float* right);

// [Bin] ResolveStuckSituation (0x1038cdb0): where a bot that is stuck is put: at the first of its next three
// points that is more than 50 units off and has room for it, else behind a teammate ([0, n), tried in any
// order) whose place has room for it. False: nowhere.
struct Mate {
    float feet[3] = {0, 0, 0};
    float yaw = 0;
    bool hanging = false;  // `feet` is where it will stand
};
bool unstick(const World& w, const Shape& s, const Walker& me, const float feet[3], const Mate* mates, int n, uint32_t* rng, float out[3],
             bool* along);

}  // namespace bpath

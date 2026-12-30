// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 14e: navigation-mesh queries and pathfinding over a .vnav (the game's own .nav areas,
// cropped to the region). Platform-independent; host-tested. See
// docs/SPEC_infected_behaviour.md section 2.
#pragma once

#include "thread_slot.h"

#include <functional>
#include <memory>
#include <mutex>
#include <stdint.h>
#include <string.h>

#include <utility>
#include <vector>

#include "vnav_reader.h"
#include "../platform/mutex.h"

namespace navm {

constexpr int kMaxPathPoints = 48;

// L4D spawn attributes, the extra 4 bytes per area in L4D2's .nav (VnavArea::l4d2_flags). Bit
// values [Data]: checked on c1m1 (PLAYER_START covers the start room, CHECKPOINT both
// saferooms); names and meaning from Valve's L4D nav-editing documentation.
enum SpawnAttr : uint32_t {
    kNavEmpty = 0x2,          // no wandering infected here
    kNavStopScan = 0x4,       // v0.66.0 [Bin] a survivor's active areas end here
    kNavBattlestation = 0x20, // v0.48: where survivors make a stand
    kNavFinale = 0x40,        // v0.48: a finale's arena ([Bin] the bots' battle-station test reads 0x40 as FINALE)
    kNavPlayerStart = 0x80,   // the survivors' start
    kNavBattlefield = 0x100,  // v0.48: a crescendo event's arena ([Bin] the same test, 0x100)
    kNavNotClearable = 0x400, // v0.66.0 [Bin] never counts as cleared
    kNavCheckpoint = 0x800,   // a saferoom
    kNavObscured = 0x1000,    // v0.65.0 [Bin] survivors see half as far from here
    kNavNoMobs = 0x2000,      // no mobs spawn here
    kNavThreat = 0x4000,      // where the director may place a threat (Witch, Tank)
    kNavRescueVehicle = 0x8000,  // v0.48: where a finale's rescue arrives
    kNavRescueCloset = 0x10000,  // v0.66.0 [Bin] around an info_survivor_rescue
    kNavNoThreat = 0x80000,   // v0.51.3 [Bin] NOTHREAT (server.dll's attribute name table)
    kNavLyingDown = 0x100000,  // v0.66.6 [Bin] LYINGDOWN: half of the calm infected that begin here lie down
};

// v0.66.0 the mesh's own attributes the director's rules read (VnavArea::attributes): [SDK] nav.h's
// NAV_MESH_CROUCH, _JUMP and _PRECISE, [Bin] the names of L4D2's own bits (0x102e6e40).
enum MeshAttr : uint32_t {
    kMeshCrouch = 0x1, kMeshJump = 0x2, kMeshPrecise = 0x4, kMeshStairs = 0x1000,
    kMeshTankOnly = 0x10000, kMeshMobOnly = 0x20000,
    kMeshPlayerClip = 0x40000,  // survivors cannot get in
    kMeshBreakableWall = 0x80000,  // v0.66.6 a wall stands there that has to be broken down
};

struct Path {
    float pts[kMaxPathPoints][3];  // waypoints, the last one the goal
    uint8_t climb[kMaxPathPoints] = {};  // 1: reaching this waypoint needs a climb up
    int16_t ladder[kMaxPathPoints] = {}; // v0.62.8: 1 + the ladder climbed (up or down) to reach it, 0 = none
    int count = 0;
    int goal_area = -1;
};

class NavMesh {
public:
    // Keeps pointers into the view; the buffer must outlive the mesh.
    void init(const vnavfmt::VnavView& v);
    void clear();
    bool ok() const { return view_.header != nullptr; }
    uint32_t area_count() const { return view_.area_count(); }
    const vnavfmt::VnavArea& area(int i) const { return view_.areas[i]; }
    uint32_t spawn_attr(int i) const {
        return spawn_[static_cast<size_t>(i)] | (static_cast<size_t>(i) < start_room_.size() && start_room_[static_cast<size_t>(i)] ? kNavPlayerStart : 0u);
    }
    // v0.66.0 the mesh's own attributes; both kinds start as the file has them, and the map's
    // volumes and the director change them.
    uint32_t mesh_attr(int i) const { return mesh_[static_cast<size_t>(i)]; }
    void set_spawn_attr(int i, uint32_t bits, bool on) {
        uint32_t& f = spawn_[static_cast<size_t>(i)];
        f = on ? f | bits : f & ~bits;
    }
    // v0.66.0 [Bin] func_nav_attribute_region (server.dll 0x102e6e40): every area whose box (its
    // corners' extent, one unit higher) reaches into the volume gets these bits, or loses them.
    // `box` is the volume's own box, `touches` whether a box reaches into it. How many areas it was.
    int apply_region(const float mins[3], const float maxs[3], uint32_t spawn, uint32_t mesh, bool remove,
                     const std::function<bool(const float mins[3], const float maxs[3])>& touches);
    // Back to what the file says (a new round).
    void reset_attributes();
    // v0.43: the area's place name ("" if none or an older file) and the mesh's region name
    // (the .nav's L4D2 header string, e.g. "c1streets"). Population sets go by these.
    const char* place(int i) const {
        if (!view_.area_places || i < 0 || static_cast<uint32_t>(i) >= area_count()) return "";
        return name_at(view_.area_places[i]);
    }
    const char* region() const { return view_.place_names ? view_.place_names : ""; }
    const char* name_at(uint32_t k) const {
        if (!view_.place_names || k == 0) return "";
        uint32_t o = 0;
        for (uint32_t n = 0; n < k && o < view_.place_names_size; ++n) o += static_cast<uint32_t>(strlen(view_.place_names + o)) + 1;
        return o < view_.place_names_size ? view_.place_names + o : "";
    }

    // Height of area `a`'s surface at (x, y) (bilinear over its corners; clamped inside).
    float height(int a, float x, float y) const;
    // The area under `p` (feet): contains p in XY with surface within 64 below to 32 above p;
    // if none, the nearest area within `max_dist` (XY distance to its rectangle, plus height
    // difference). -1 if none.
    int find_area(const float p[3], float max_dist = 128.f) const;
    // v0.65.0 [SDK] CNavMesh::GetNearestNavArea: the area under `p` if its surface is within 120
    // below it, else the one whose surface comes nearest to `p`, straight, within `max_dist`. -1 if none.
    int nearest_area(const float p[3], float max_dist) const;
    // Area index for a random walk target: an area reachable from `from` within about
    // `radius` units of graph distance. `rng` is xorshift32 state.
    int random_reachable(int from, float radius, uint32_t* rng, int team = kAnyTeam) const;

    // A* from `from` (feet) to `to`. Connections whose step up is more than `max_step` are climbs:
    // used up to `max_climb` (costing extra), and their waypoints are flagged. Returns false if
    // unreachable. A path through more than kMaxPathPoints areas ends at its last portal short of
    // the goal (the caller paths again from there).
    // v0.62.8 `ladders`: the ladders given to set_ladders may be climbed too.
    bool find_path(const float from[3], const float to[3], float max_step, float hull_radius, Path* out,
                   float max_climb = 0.f, bool ladders = false, int team = kAnyTeam) const;
    // v0.66.3 [SDK] NavAreaBuildPath, as the game's bots use it: from area `start` to area `goal` (none: to
    // the one that holds `goal_at`), over the links and ladders `toll` lets it take. `out`: the areas passed,
    // `start` first, and how each was got to. When there is no way there it is the way to the area that came
    // nearest to `goal_at`, and the answer is false.
    struct Step {
        int area = -1;
        uint8_t how = kNoWay;  // the link's direction (vnavfmt::NAV_*), kLadderUp or kLadderDown
        int16_t link = -1;     // the ladder, in ladder_links()
    };
    static constexpr uint8_t kLadderUp = 4, kLadderDown = 5, kNoWay = 9;
    struct LadderLink;
    // v0.67.0 which links a toll takes at all, whatever they cost.
    struct Can {
        float up = 0, down = 1e9f;           // step_up() from one area to the next, at most
        uint32_t shut = 0, shut_walk = 0;    // the marks (kMesh...) of areas it never enters; ... but by a ladder
        bool operator==(const Can& o) const { return up == o.up && down == o.down && shut == o.shut && shut_walk == o.shut_walk; }
    };
    struct Toll {
        virtual ~Toll() = default;
        // What going on from one area into the next costs; below 0: it cannot go there. v0.67.0 `up`: step_up(from, to)
        // (0 for a ladder), which the mesh keeps for every link.
        virtual float cost(int from, int to, const LadderLink* ladder, float up) const = 0;
        // v0.67.0 `cost` is below 0 for just the links that `out` rules out. False: it cannot say so beforehand.
        virtual bool can(Can* out) const { (void)out; return false; }
    };
    // v0.67.0 is there a way at all: what `search` answers, without going over the mesh for it.
    bool reachable(int start, int goal, const float goal_at[3], const Toll& toll, int team) const;
    bool search(int start, int goal, const float goal_at[3], const Toll& toll, int team, std::vector<Step>* out) const;
    // v1.0.6 the cheapest ways from one area to several others at once ([SDK] NavAreaBuildPath with a maxPathLength).
    struct Way {
        float length = -1;    // from middle to middle; below 0: none, or one longer than `limit`
        float so_far = 0;     // ... of it as far as the area before the last
        int before = -1;      // that area; -1: it begins there
    };
    void ways_from(int start, const Toll& toll, int team, float limit, const std::vector<int>& goals, std::vector<Way>* out) const;
    // v0.66.3 [SDK] CNavArea::IsEdge: no neighbour on that side that also leads back.
    bool edge(int a, uint32_t dir) const;
    // v0.66.6 [Bin] 0x102e3650: a narrow lane: it leads on only to two opposite sides, and is less than 52.5
    // units across.
    bool lane(int a) const;
    // How much higher `to` is than `from` where they come closest ([Bin] 0x10476bb0).
    float step_up(int from, int to) const;
    // v0.62.8 a ladder a survivor can climb: its volume and outward normal. set_ladders joins the
    // area at its foot with the one it leads up to (a ladder with neither leads nowhere). Call it
    // before compute_flow, which follows them.
    struct Ladder {
        float mn[3], mx[3], normal[3];
        bool usable = true;
    };
    struct LadderLink {
        int ladder = -1;             // index as given; v0.66.0 -1: only in the .nav file
        int bottom = -1, top = -1;   // areas
        float foot[3] = {}, head[3] = {};  // where it is got onto below, and stepped off above
        float normal[2] = {1, 0};          // the way its face looks (level)
        float top_z = 0;                   // of its volume
        float middle[2] = {0, 0};
        float length = 0;                  // v0.66.0
    };
    // `clear` (optional): can a survivor's hull rise from one point to the other? It settles which
    // side of a ladder whose normal points up is the one to climb.
    void set_ladders(const Ladder* l, int n, const std::function<bool(const float from[3], const float to[3])>& clear = nullptr);
    const std::vector<LadderLink>& ladder_links() const { return links_; }
    // v0.62.9 [SDK] CNavArea::ConnectElevators: the areas in a lift's shaft (its box, within 30
    // units of a floor's height) lead to the largest one on each other floor. Flow and the opening
    // room follow them; find_path does not ([Ours] the bots ride one only when it is there).
    struct Lift {
        float mn[3], mx[3];
        std::vector<float> floors;
    };
    void set_lifts(const std::vector<Lift>& lifts);
    uint32_t view_ladders() const { return view_.ladder_count; }
    size_t lift_links() const { return lift_links_.size(); }

    // v0.66.0 the director's measure of progress, "flow" ([Bin] TerrorNavMesh::ComputeFlowDistances,
    // server.dll 0x102f2170, its search 0x102ee100): how much nearer to the map's goal than the start
    // an area is, walking. The shortest ways are spread out from the goal, against the links'
    // direction, over areas a survivor can walk between (it climbs 66 units and drops 240 at most),
    // their survivor ladders and lifts; an area's flow is the start's distance to the goal less its
    // own. So the start has 0, the goal the whole way, a dead end less than the branch it leaves, and
    // what lies behind the start less than 0. kNoFlow: the goal cannot be reached from there.
    // [Ours] with no goal, or one the start does not lead to (the game then has no flow at all), it
    // is the walking distance from the start instead.
    // Call once per map, after set_ladders, set_lifts and the map's attribute volumes.
    static constexpr float kNoFlow = -9999.f;
    static constexpr float kFlowClimb = 66.f, kFlowDrop = 240.f;  // nav_flow_max_survivor_climb/drop_height
    void compute_flow(int start, int goal = -1);
    int goal() const { return goal_; }            // the area it is measured back from; -1 none
    // [Bin] how far an area is from the start, over the links in either direction and of any height
    // (the game's second flow); -1: not joined to it.
    float from_start(int a) const { return a >= 0 && static_cast<size_t>(a) < from_start_.size() ? from_start_[static_cast<size_t>(a)] : -1.f; }
    // v0.66.0 [Bin] where the survivors are going (0x102e9e70): the first of these that is there.
    struct GoalHints {
        const float* target = nullptr;            // the entity named nav_flow_target
        std::vector<float> exits;                 // the middles of the level changes out of the map, 3 floats each
        std::vector<float> finales;               // the trigger_finales' places
        std::vector<float> cabinets;              // the prop_health_cabinets'
        const float* cordon = nullptr;            // the entity named nav_cordon_flow_target
        bool c4m4 = false;                        // c4m4_milltown_b: its area 0x8140e is in no saferoom
    };
    int goal_area(const GoalHints& h) const;
    // v0.67.0 [Bin] ExitCheckpoint (0x10257b00): the largest area of the first saferoom with a way out of the map; -1: the
    // map has none (a finale), or it is the one it begins in. find_exit is asked after compute_flow.
    void find_exit(const GoalHints& h);
    int exit() const { return exit_; }
    // [Bin] the map's saferooms (0x1025a510): the CHECKPOINT areas in the file's order, joined through
    // their links. `exit`: a level change out of the map is nearer than the room's box is long.
    struct Saferoom {
        std::vector<int> areas;
        float mn[3], mx[3];
        bool exit = false;
    };
    std::vector<Saferoom> saferooms(const GoalHints* h = nullptr) const;
    // v0.66.0 [Bin] the map's main route, from the start to the goal (0x1035caa0, its costs
    // 0x103592e0), and its length from middle to middle. Climbs of more than 18 count twice, drops of
    // more than 18 more the deeper, dark areas up to three times. `light`: each area's brightness
    // (255 = 1), or null.
    const std::vector<int>& route() const { return route_; }
    float route_length() const { return route_length_; }
    void compute_route(const uint8_t* light);
    // v0.66.0 [Bin] 0x102eafb0: the next area on the way from there: of those a survivor can go on
    // to, the one farthest along. -1: none.
    int onward(int a) const;
    // v0.66.0 [SDK] SearchSurroundingAreas: from `start` over the links (and with `incoming` over
    // those that lead only here), the ladders and lifts, first come first served, over the areas that
    // come within `range` of `pos` on the level and are at most 1.5 times as far along the way.
    // `take` is asked once for each; false: the search does not go on from it.
    void search_around(int start, const float pos[3], float range, bool incoming, const std::function<bool(int area)>& take) const;
    // v0.66.3 where a finale's rescue is boarded ([Bin] 0x102f2650): of the areas marked for it (kNavRescueVehicle)
    // the one deepest among them, the first of equals; and (0x103bc6c0) the first area found from there that is not
    // marked, within 2000 units: where to wait for it. -1: none.
    int rescue_area() const;
    int rescue_wait(int rescue) const;
    void middle(int a, float out[3]) const {      // [SDK] CNavArea::GetCenter
        const vnavfmt::VnavArea& r = view_.areas[a];
        out[0] = 0.5f * (r.x0 + r.x1), out[1] = 0.5f * (r.y0 + r.y1), out[2] = 0.5f * (r.z_nw + r.z_se);
    }
    float floor_area(int a) const { return (view_.areas[a].x1 - view_.areas[a].x0) * (view_.areas[a].y1 - view_.areas[a].y0); }
    // The areas that lead to `a` without a way back.
    const std::vector<uint32_t>& one_way_first() const { return in_first_; }
    const std::vector<uint32_t>& one_way() const { return in_; }
    // v0.62.9 the saferoom the chapter opens in (the CHECKPOINT areas joined to `start`) counts as
    // PLAYER_START from now on. [Data] the files give both saferooms CHECKPOINT alone, and only a
    // campaign's first map has PLAYER_START; without this the opening room passed for the end one.
    // compute_flow calls it.
    void mark_start_room(int start);
    // v0.66.0 [Bin] server.dll 0x102579f0, 0x102c1870: does the box, grown by `margin` each way,
    // reach into the box around a saferoom (its joined CHECKPOINT areas)?
    bool near_saferoom(const float mins[3], const float maxs[3], float margin) const;
    float flow(int a) const { return a >= 0 && static_cast<size_t>(a) < flow_.size() ? flow_[static_cast<size_t>(a)] : kNoFlow; }
    bool has_flow(int a) const { return flow(a) != kNoFlow; }  // v0.66.0 it can be below 0
    float max_flow() const { return max_flow_; }
    // v0.66.0 [Bin] the largest flow of an area outside the saferooms: an end saferoom lies past it.
    float max_flow_outside() const { return max_flow_outside_; }
    // v0.62.8 [SDK] func_nav_blocker: the areas touching these boxes (8 floats each: mins, maxs, the team
    // it is for or kAnyTeam, v0.67.0 whether it "affectsFlow") are closed to every search; the others are open again.
    // True: the way to the map's end is to be measured anew (remeasure), kRemeasure seconds from now.
    bool set_blockers(const std::vector<float>& boxes);
    static constexpr float kRemeasure = 3.f;  // [Bin] TerrorNavMesh::OnAreaBlocked, OnAreaUnblocked (0x102e64a0, 0x102e6550)
    // v0.67.0 [Bin] compute_flow and compute_route again (0x102f4e50), from and to where they were asked for last.
    void remeasure(const uint8_t* light);
    // v0.66.0 [SDK] CNavArea::IsBlocked: closed to that team; kAnyTeam: to either of them.
    static constexpr int kAnyTeam = -1, kSurvivors = 2, kInfected = 3;
    static constexpr uint8_t team_bits(int team) { return team == kSurvivors ? 1 : team == kInfected ? 2 : 3; }
    bool blocked(int a, int team = kAnyTeam) const { return a >= 0 && static_cast<size_t>(a) < blocked_.size() && (blocked_[static_cast<size_t>(a)] & team_bits(team)); }
    // v0.59.1: area `a`'s neighbour `k` (0 .. area(a).conn_count - 1).
    int neighbour(int a, uint32_t k) const { return static_cast<int>(view_.connections[view_.areas[a].conn_first + k].area); }
    const vnavfmt::VnavConnection* links(int a) const { return &view_.connections[view_.areas[a].conn_first]; }  // v0.65.0 its conn_count links

    // Stats of the last find_path (for the overlay / tests).
    uint32_t last_expanded() const { return scratch_[par::slot()].last_expanded; }
    // v0.67.0 all threads' searches since the last call (when none runs).
    struct Work {
        uint32_t searches = 0, vain = 0, areas = 0, most = 0;  // `most`: areas looked at by one of them
        uint32_t joins = 0;                                    // how often it was worked out anew what is joined to what
    };
    Work take_work() const;

private:
    // Shared edge between areas a and b (b lies in direction `dir` from a): segment endpoints.
    bool portal(int a, int b, uint32_t dir, float p0[3], float p1[3]) const;
    vnavfmt::VnavView view_;
    // Uniform XY grid of area lists for find_area.
    float cell_ = 128.f, gx0_ = 0, gy0_ = 0;
    int gw_ = 0, gh_ = 0;
    std::vector<uint32_t> grid_start_, grid_items_;
    // v0.66.5 every area that reaches within `r` of p, seen from above (some come more than once).
    template <class F>
    void around(const float p[3], float r, F&& f) const;
    int exit_area(const GoalHints& h) const;
    std::vector<uint8_t> start_room_;
    std::vector<uint32_t> spawn_, mesh_;       // v0.66.0 the areas' attributes now
    std::vector<uint32_t> in_first_, in_;      // v0.66.0 one-way links by the area they lead to
    bool linked(int from, int to) const;
    // v0.66.0 [Bin] can a survivor step from one area to the next (0x10476bb0)?
    bool walkable(int from, int to) const;
    enum class Spread : uint8_t { ToGoal, EitherWay, Onward };
    void spread(int from, Spread how, std::vector<float>* dist) const;
    // A* scratch, sized to the area count. v0.49: one set per thread slot (thread_slot.h), so
    // workers can search at the same time.
    struct Scratch {
        std::vector<float> g, f;
        std::vector<int32_t> parent;
        std::vector<int16_t> via;  // v0.62.8 the ladder link used to get there, + 1
        std::vector<uint32_t> stamp;
        std::vector<int32_t> heap;
        std::vector<int> chain;
        std::vector<uint8_t> how;                       // v0.66.3 search(): how each area was got to
        std::vector<std::pair<float, int32_t>> open;    // ... and its open list
        uint32_t search = 0;
        uint32_t last_expanded = 0;
        Work work;
        void done(bool found) {
            ++work.searches;
            work.vain += !found;
            work.areas += last_expanded;
            if (last_expanded > work.most) work.most = last_expanded;
        }
    };
    mutable Scratch scratch_[par::kSlots];
    // v0.67.0 What is joined to what for one who can go so far (Can), team by team: the areas that lead to each other and back
    // are one part, and the parts lead on to others. Worked out when first asked for, and again once something opens or shuts.
    // [Ours] A search for a place that cannot be got to went over every area it could reach before it knew: 5,000 of them,
    // several frames of a Vita, for each bot and each infected again and again.
    struct Reach {
        Can can;
        int team = 0;
        bool walk = false;                    // find_path's links: by the step where they meet, without ladders
        uint32_t epoch = 0, used = 0;
        std::vector<int32_t> part;            // by area
        std::vector<uint32_t> first, next;    // by part: those it leads on to
        struct From {
            int part = -1;
            uint32_t used = 0;
            std::vector<uint32_t> to;         // a bit for each part that can be got to from there
        };
        From from[8];
    };
    struct Reaches {
        plat::Mutex lock;  // the infected ask on every core (v1.0.1 it does lock now)
        Reach r[8];
        uint32_t used = 0;
    };
    std::unique_ptr<Reaches> reaches_ = std::make_unique<Reaches>();
    const Reach::From& reach(const Can& can, int team, bool walk, int start, const Reach** of) const;  // (locked)
    void join(Reach* r) const;
    std::vector<float> up_, up_at_;  // v0.67.0 by link: step_up, and the step where the two areas meet (find_path)
    bool takes(const Reach& r, int from, uint32_t link) const;
    // Of the areas `start` leads to the one nearest to `at`, or `goal` if that is one of them.
    int nearest_reached(const Can& can, int team, int start, int goal, const float at[3]) const;
    std::vector<float> flow_, from_start_;
    std::vector<int> route_;
    float route_length_ = 0;
    int start_ = -1, goal_ = -1;
    int asked_ = -1;                           // v0.67.0 the goal compute_flow was asked for, reached or not
    int exit_ = -1;                            // v0.67.0 (exit)
    std::vector<uint8_t> blocked_;             // team_bits
    std::vector<uint8_t> flow_shut_;           // v0.67.0 [Bin] IsBlocked(survivors, affects flow) (0x10477fb0): by area, or empty
    std::vector<LadderLink> links_;
    std::vector<std::pair<int, int>> lift_links_;  // from, to
    std::vector<uint8_t> joint_;  // v0.66.0 areas a ladder or lift starts or ends at
    void mark_joints();
    uint32_t epoch_ = 1;                       // v0.67.0 changes whenever what is open to somebody does
    // Calls f(area, ladder or null) for every area a ladder or lift leads to from `a`.
    template <class F>
    void beyond(int a, F&& f) const {
        if (joint_.empty() || !joint_[static_cast<size_t>(a)]) return;
        for (const LadderLink& L : links_)
            if (L.bottom == a || L.top == a) f(L.bottom == a ? L.top : L.bottom, &L);
        for (const auto& l : lift_links_)
            if (l.first == a) f(l.second, static_cast<const LadderLink*>(nullptr));
    }
    float max_flow_ = 0, max_flow_outside_ = 0;
};

}  // namespace navm

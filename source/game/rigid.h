// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 Solid bodies that fall, slide, tip over, hit each other and come to rest: the props of a map, what they break
// into, what somebody lets go of. [Ours] the game's physics engine (VPhysics) is not ours to copy; this is our own solver
// with the game's numbers: shapes, weights and damping of each model ([Data] its .phy), friction and bounce of each surface
// ([Data] surfaceproperties: of two that touch the product counts), gravity 800 ([SDK] sv_gravity).
//
// A step: the convex pieces near each other are compared along the directions of their sides; the one with the least
// overlap gives the direction they push each other in, and what of one piece's edges lies in the other the places (four at
// the most). Impulses at those places are then worked out one after another, several times in short sub-steps, beginning
// with those of the step before; places a body will only reach within the step count as well, so nothing goes through a wall.
// What lies still for half a second with all it touches sleeps, and costs nothing until something touches it.
//
// Platform-independent. step() may run on a worker: until it is over nobody else may use the Sim or change the coll::World.
#pragma once

#include <stdint.h>

#include <memory>
#include <unordered_map>
#include <vector>

#include "collision.h"
#include "four.h"
#include "vphys_format.h"

namespace rigid {

constexpr float kGravity = 800.f;
constexpr int kMaxAwake = 96;

struct Params {
    float gravity = kGravity;
    int substeps = 3;
    int passes = 2;             // over the contacts, a sub-step
    float longest = 1.f / 60.f; // a step is cut into parts no longer than this
    uint32_t mask = 0;          // what of the coll::World is solid to bodies (set by the caller)
};

enum Flags : uint32_t {
    kFixed = 1,    // it doesn't move (motion disabled)
    kDebris = 2,   // others of the kind pass through it ([SDK] COLLISION_GROUP_DEBRIS)
    kLight = 4,    // it moves nothing that is not debris itself: the pieces of what broke
};

// Two joined bodies, or one and the world (b = -1).
struct Joint {
    enum Kind : uint8_t { Ball, Hinge, Weld } kind = Ball;
    int a = -1, b = -1;
    float at_a[3] = {0, 0, 0}, at_b[3] = {0, 0, 0};    // about each one's com, its own axes; the world's: where it is
    float axis_a[3] = {0, 0, 1}, axis_b[3] = {0, 0, 1};
    float friction = 0;         // torque that a hinge turns against
    float rel[4] = {0, 0, 0, 1};// Weld: a as b sees it
    // Ball: how far a may lean and turn from where it is held (radians about b's axes); lo > hi: as far as it likes.
    float lo[3] = {1, 1, 1}, hi[3] = {-1, -1, -1};
    float breaks_at = 0;        // force it gives way to; 0: none
    bool on = true, touch = false;  // touch: the two collide with each other
    float j[3] = {0, 0, 0}, ja[3] = {0, 0, 0};
};

// Two things met.
struct Impact {
    int a = -1, b = -1;                 // bodies; b -1: the world
    int model = -1;                     // of the coll::World, when it was a brush model
    float at[3] = {0, 0, 0}, n[3] = {0, 0, 1};  // from b to a
    float speed = 0;                    // towards each other
    float va0[3], va1[3], vb0[3], vb1[3];       // a's and b's velocity before and after
    uint8_t mat_a = 0, mat_b = 0;       // materials (vphysfmt::Material)
};

struct Body {
    int shape = -1;
    uint32_t flags = 0;
    bool used = false, asleep = true;
    int tag = -1;                       // the owner's own number for it
    float x[3] = {0, 0, 0};             // the middle of its weight
    float q[4] = {0, 0, 0, 1};
    float R[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float v[3] = {0, 0, 0}, w[3] = {0, 0, 0};
    float mass = 1, inv_mass = 1;
    float inv_i[6] = {1, 1, 1, 0, 0, 0};  // in its own axes
    float iw[9] = {};                     // the same in the world's, now
    float mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0};
    float still = 0;                    // seconds
    float at[3] = {0, 0, 0}, at_q[4] = {0, 0, 0, 1}, at_for = 0;  // where it was a while ago: what only trembles sleeps too
    float awake_for = 0;
    float dx[3] = {0, 0, 0}, dr[3] = {0, 0, 0};  // how far it has gone and turned in this step
    float slept_mn[3] = {0, 0, 0}, slept_mx[3] = {0, 0, 0};
    bool left = false;                  // ... and it has moved away from there
    float gravity = 1.f;
    float wet = 0;                      // how much of it is under water
    float thin = 1;                     // its smallest size
    bool fresh = true;                  // it still is where the map has it
};

class Sim {
public:
    // The shapes; the view must outlive the Sim. Bodies are gone.
    void init(const vphysfmt::View* v);
    // [Data] the material of a brush of the coll::World (.vsurf), by the materials' numbers; without it: the first.
    void set_materials(uint8_t (*of)(const void* ctx, uint32_t brush), const void* ctx) { material_ = of, material_ctx_ = ctx; }
    void clear();
    bool ready() const { return view_ != nullptr; }
    const vphysfmt::View* view() const { return view_; }

    // A body of that shape whose model stands at `xf` ({R | t} rows). `weight`: times its mass.
    int add(uint32_t shape, const float xf[12], uint32_t flags, int tag, float weight = 1.f);
    void remove(int i);
    int count() const { return static_cast<int>(bodies_.size()); }
    const Body& body(int i) const { return bodies_[static_cast<size_t>(i)]; }
    void place(int i, const float xf[12]);          // where its model stands now; it lies still
    void pose(int i, float xf[12]) const;           // where its model stands
    void set_fixed(int i, bool on);
    void set_flags(int i, uint32_t flags);
    void set_velocity(int i, const float v[3], const float w[3]);
    void set_model(int i, int model);               // the coll::World's model that is this body's own: never in its way
    // Models of the map that go with this one ([SDK] physics.cpp: what has the same root parent never collides).
    void set_with(int i, std::vector<int> models);

    // [SDK] IPhysicsObject::ApplyForceOffset / ApplyForceCenter: an impulse (kg in/s), at a place of the world or its middle.
    void push(int i, const float impulse[3], const float* at);
    void add_velocity(int i, const float v[3]);     // [SDK] AddVelocity
    void wake(int i);
    void wake_box(const float lo[3], const float hi[3]);
    void velocity_at(int i, const float p[3], float out[3]) const;
    // The first body a line meets, or -1: what has no hull of its own in the coll::World can be shot this way.
    int line(const float a[3], const float b[3], float* t, float n[3], bool only_debris) const;
    bool line_one(int i, const float a[3], const float b[3], float* t, float n[3]) const;  // meets it before *t: then *t is where
    // Do its pieces reach into a box?
    bool in_box(int i, const float lo[3], const float hi[3]) const;

    int join(const Joint& j);
    int join_at(Joint j, const float at[3], const float axis[3]);     // held where they are now, about that place and axis of the world
    Joint& joint(int i) { return joints_[static_cast<size_t>(i)]; }
    int joints() const { return static_cast<int>(joints_.size()); }

    void step(float dt, const coll::World& w, const Params& p);
    int awake() const { return awake_n_; }
    const std::vector<int>& moved() const { return moved_; }          // by the last step; those that fell asleep in it too
    const std::vector<Impact>& impacts() const { return impacts_; }   // of the last step
    const std::vector<int>& gave_way() const { return broken_; }      // joints, in the last step
    uint32_t contacts() const { return contact_n_; }

private:
    struct Hull {  // a convex piece in the world
        const float* planes = nullptr;   // nx ny nz d
        const float* points = nullptr;
        const float* lanes = nullptr;    // the points once more: four x, four y, four z, and so on
        const vphysfmt::Edge* edges = nullptr;
        const float* sides = nullptr;    // a triangle's three edges, as planes
        int plane_n = 0, point_n = 0, edge_n = 0, side_n = 0;
        float mn[3], mx[3];
        bool triangle = false;
    };
    struct Poly {  // a brush of the map, worked out once
        std::vector<float> planes, points, sides, lanes;
        std::vector<vphysfmt::Edge> edges;
        float mn[3], mx[3];
        bool triangle = false, ok = false;
        uint32_t used = 0;
    };
    struct Place {
        float la[3], lb[3];     // in a's and b's own axes about their middles; the world's: where it is
        float gap = 0;          // when found
        float at[3];            // ... on a
        float jn = 0, jt[2] = {0, 0}, most = 0;
        float mn = 0, mt[2] = {0, 0};
        float vn0 = 0;
        // The three directions (n, t): what turning each body does to them (r x d), and the same through its inertia.
        float ra[3][3], ia[3][3], rb[3][3], ib[3][3];
    };
    struct Contact {
        int a = -1, b = -1;
        int model = -1;
        float n[3], t[2][3], vs[3] = {0, 0, 0};  // vs: what b moves with there, if it is a mover of the map
        float friction = 0, bounce = 0;
        int count = 0;
        Place p[4];
        float with[3] = {0, 0, 0};  // vs along n and t
        bool pa = true, pb = false; // which of the two it moves
        uint8_t mat_b = 0;
    };
    struct Beside {
        float mn[3], mx[3];
        uint32_t id;
        const Poly* poly;
        int model;
    };
    struct Near {
        coll::World::Near near;
        std::vector<Beside> brushes;
        uint32_t polys = 0;     // polys_'s age when it was made
        bool valid = false;
    };

    float* room(size_t floats);
    uint8_t brush_material(uint32_t b) const { return material_ ? material_(material_ctx_, b) : 0; }
    const Hull* hulls_of(int body);
    const Poly* poly_of(uint32_t brush, const coll::World& w);
    void merge(size_t from);
    void keep_up(int i);
    void meet(const Hull& p, int a, int piece, const Hull& c, int b, uint32_t other, float reach, float friction, float bounce, uint8_t mat_b, int model,
              const float* xf_now, const float* xf_before, float dt);
    void part(float dt, const coll::World& w, const Params& p);
    void find(float dt, const coll::World& w, const Params& p);
    void solve(float h, const Params& p, bool bias);
    void solve_joints(float h, bool bias);
    void turn(Body& b);
    void bounds(int i);
    void rouse(int i);
    void doze(float dt);
    void water(float dt, const coll::World& w);

    const vphysfmt::View* view_ = nullptr;
    uint8_t (*material_)(const void*, uint32_t) = nullptr;
    const void* material_ctx_ = nullptr;
    std::vector<Body> bodies_;
    std::vector<int> free_, awake_, moved_, model_of_;
    std::vector<Near> near_;                 // per body
    std::vector<Joint> joints_;
    std::vector<Contact> contacts_, before_;
    std::vector<Impact> impacts_;
    std::vector<int> broken_;
    std::vector<int> root_;
    std::vector<float> was_;
    std::vector<bool> joined_, done_;
    int awake_n_ = 0;
    uint32_t contact_n_ = 0;
    std::unordered_map<uint32_t, Poly> polys_;
    std::unordered_map<int, int> body_of_model_;
    std::vector<std::vector<int>> with_;      // per body
    std::vector<std::vector<uint32_t>> grown_;  // per body: brushes the map has it standing in
    struct Mover { float now[12], before[12]; };
    std::unordered_map<int, Mover> movers_;   // models of the map seen near a body: where they were a step ago
    uint32_t clock_ = 0, polys_age_ = 0;
    struct Range { uint32_t first = 0, count = 0; };
    std::vector<Range> had_;                  // per body: before_
    std::vector<four::Boxes> boxes_;          // the bodies' bounds, four at a time (bits: 1 there is one)
    struct Axis { uint32_t of = 0; uint16_t axis = 0; };
    std::vector<Axis> apart_;                 // two pieces and the side that was between them
    std::vector<std::unique_ptr<float[]>> blocks_;
    size_t block_ = 0, used_ = 0;
    std::vector<const Hull*> hull_at_;       // per body, this step; null: not worked out
    std::vector<std::unique_ptr<Hull[]>> hull_blocks_;
    size_t hull_block_ = 0, hull_used_ = 0;
};

}  // namespace rigid

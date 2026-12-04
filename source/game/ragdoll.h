// Task 19b: ragdolls for dead infected. The bodies, masses, damping, joint limits and collision
// hulls are the model's own ([Data] its .phy, converted into VchrRagdollBody by chrconv); the
// game simulates them with its physics engine (client-side ragdolls, [Bin] client.dll
// C_ClientRagdoll, gravity cl_ragdoll_gravity 386). That engine is not ours to copy, so the
// motion here is our own solver [Ours]: rigid bodies stepped with position-based dynamics
// (Mueller et al. 2020, "Detailed Rigid Body Simulation with Extended Position Based
// Dynamics"): ball joints at each child bone's origin, the .phy's angle limits about the child's
// axes measured from the model's "ragdoll" sequence pose ([SDK] the reference pose of the
// constraints), and the hull points kept out of the world with friction. A body at rest goes
// to sleep and costs nothing.
//
// Platform-independent (host tests and the Vita).
#pragma once

#include <stdint.h>

#include "collision.h"
#include "pose.h"
#include "vchr_reader.h"

namespace ragdoll {

constexpr int kMaxBodies = 32;

struct Params {
    float gravity = 386.f;      // [Bin] client.dll cl_ragdoll_gravity default
    float friction = 0.8f;      // [Ours] flesh against the world
    int substeps = 8;           // [Ours]
    float sleep_speed = 3.f;    // [Ours] units/s: every body slower than this ...
    float sleep_spin = 0.2f;    // [Ours] rad/s
    float sleep_time = 0.6f;    // [Ours] ... for this long, and the ragdoll sleeps
    float max_time = 10.f;      // [Ours] simulated at most this long
    uint32_t mask = 0;          // what it collides with (set by the caller)
};

struct Body {
    float x[3], q[4];           // centre of mass (world), orientation (bone axes, x y z w)
    float v[3], w[3];
    float px[3], pq[4];         // at the start of the substep
    float com[3];               // centre of mass in bone space: bone origin = x - R com
    float inv_mass, inv_i[3];   // inverse inertia, bone axes
    float anchor[3];            // joint: this bone's origin in the parent body's frame (from its COM)
    float ref[4];               // reference rotation parent^-1 * child (the "ragdoll" pose)
    float lo[3], hi[3];         // hull bounds around the COM, bone axes
    uint32_t contact;           // bit k: hull point k has a contact plane this frame
    float cn[vchrfmt::kRagdollMaxPoints][3], cd[vchrfmt::kRagdollMaxPoints];  // dot(cn, p) >= cd
};

struct Ragdoll {
    int count = 0;
    Body b[kMaxBodies];
    int8_t body_of[anim::kMaxBones];  // bone -> body, -1 for bones that follow
    uint8_t follow[anim::kMaxBones];  // 1: parent * rel, 2: root body * rel
    float rel[anim::kMaxBones * 12];
    uint16_t bones = 0;
    bool asleep = false;
    float still = 0, age = 0;
};

// Reference rotations for `body`'s ragdoll bodies, from the bone matrices (3x4 per bone, any
// common space) of its "ragdoll" pose: out[body] = parent^-1 * child. False without a ragdoll.
bool reference(const vchrfmt::VchrView& body, const float* bone_world, float (*out)[4]);

// Starts a ragdoll from the body's bones now (`world`, 3x4 per bone) and `dt` seconds later
// (`world_next`: the velocities), with the reference rotations from reference().
bool start(Ragdoll* r, const vchrfmt::VchrView& body, const float* world, const float* world_next, float dt, const float (*ref)[4]);

// One frame. Does nothing once asleep.
void step(Ragdoll* r, const vchrfmt::VchrView& body, float dt, const coll::World& world, const Params& p);

// The skeleton's world matrices (3x4 per bone) from the bodies.
void bones(const Ragdoll& r, const vchrfmt::VchrView& body, float* world);

// The root body's bone origin.
void root_origin(const Ragdoll& r, float out[3]);

}  // namespace ragdoll

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 19b: ragdolls for dead infected. The bodies, masses, damping, joint limits and collision
// hulls are the model's own ([Data] its .phy, converted into VchrRagdollBody by chrconv); the
// game simulates them with its physics engine (client-side ragdolls, [Bin] client.dll
// C_ClientRagdoll, gravity cl_ragdoll_gravity 386). That engine is not ours to copy, so the
// motion here is our own solver [Ours]: rigid bodies stepped with position-based dynamics
// (Mueller et al. 2020, "Detailed Rigid Body Simulation with Extended Position Based
// Dynamics"): ball joints at each child bone's origin, the .phy's angle limits about the child's
// axes measured from the bind pose ([SDK] ragdoll_shared.cpp RagdollAddConstraint: the child is
// the constraint's reference object, constraintToReference the identity, constraintToAttached
// Studio_CalcBoneToBoneTransform from the bones' poseToBone; the common infected's "ragdoll"
// sequence is that same pose), and the hull points kept out of the world with friction. A body
// at rest goes to sleep and costs nothing.
//
// v0.63.5, so a dead body drops instead of being thrown: the start motion is the bones' over the
// last 0.1 s ([SDK] C_BaseAnimating::BecomeRagdollOnClient boneDt 0.1, the entity's own movement
// included); errors already in the start pose (the clips end outside the .phy's limits, e.g. a
// knee bent 134 degrees against 120) and deep penetrations are taken out of the positions without
// becoming speed; contacts take the surface a hull point would cross on its own way; and the
// method's velocity pass leaves a point pushed out of the world no speed along the push.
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
    float friction = 0.8f;      // [Data] surfaceproperties: "flesh" (from "default") and most world materials 0.8
    int substeps = 8;           // [Ours] in a 30th of a second, and at most in one step
    float sleep_speed = 3.f;    // [Ours] units/s: every body slower than this ...
    float sleep_spin = 0.2f;    // [Ours] rad/s
    float sleep_time = 0.6f;    // [Ours] ... for this long, and the ragdoll sleeps
    float max_time = 10.f;      // [Ours] simulated at most this long
    float settle_time = 5.f;    // [Bin] client.dll ragdoll_sleepaftertime: the root body still this long ...
    float settle_move = 1.f;    // [SDK] ragdoll.cpp RAGDOLL_SLEEP_TOLERANCE: ... moving no more per update on any axis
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
    bool fresh = true;          // the start pose is put right on the first step
    float still = 0, age = 0;
    float settle = 0;           // seconds the root body has kept within settle_move a step
    float last_root[3] = {0, 0, 0};
};

// Reference rotations for `body`'s ragdoll bodies from bone matrices (3x4 per bone, any common
// space) of a pose: out[body] = parent^-1 * child. False without a ragdoll.
bool reference(const vchrfmt::VchrView& body, const float* bone_world, float (*out)[4]);
// The joints' reference as the game has it: reference() of the bind pose (the bones' poseToBone).
bool bind_reference(const vchrfmt::VchrView& body, float (*out)[4]);

// Starts a ragdoll from the body's bones `world` (3x4 per bone), moving as they moved from
// `world_prev` over the `dt` seconds before ([SDK] 0.1 s), with the reference rotations from
// bind_reference().
bool start(Ragdoll* r, const vchrfmt::VchrView& body, const float* world_prev, const float* world, float dt, const float (*ref)[4]);

// One frame. Does nothing once asleep.
void step(Ragdoll* r, const vchrfmt::VchrView& body, float dt, const coll::World& world, const Params& p);

// The skeleton's world matrices (3x4 per bone) from the bodies.
// v1.1.0 `swing`: bones that swing by themselves go on doing that on what has fallen (anim/jiggle.h).
void bones(const Ragdoll& r, const vchrfmt::VchrView& body, float* world, jiggle::Body* swing = nullptr);

// v1.1.0 The first of its bodies that the line from a to b meets (their hulls' bounds), and where (0..1); -1: none.
int line(const Ragdoll& r, const float a[3], const float b[3], float* t);
// An impulse (kg in/s) on body `i` at a point of the world, or on all of them, shared out by their mass. It wakes.
void push(Ragdoll* r, int i, const float j[3], const float at[3]);
void push_all(Ragdoll* r, const float j[3]);

// The root body's bone origin.
void root_origin(const Ragdoll& r, float out[3]);

}  // namespace ragdoll

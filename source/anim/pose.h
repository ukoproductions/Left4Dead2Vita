// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Character posing (task 14b): samples .vanm animations onto a .vchr body skeleton and builds
// the skinning matrices the GPU uses. Platform-independent (no GL, no allocation): used by
// the Vita runtime and unit-tested on the host against the converter's own decoding.
//
// Conventions: quaternions x y z w; 3x4 row-major matrices (rotation | translation), Source
// units, Z-up. A body binds to an animation library by bone name, as the engine's virtual
// model does; body bones the library does not animate keep their bind transform.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "vchr_reader.h"

namespace jiggle {
struct Body;
}

namespace anim {

constexpr uint32_t kMaxBones = 128;  // body or library skeleton

struct PoseScratch;  // per-thread working memory (below)

// map[body_bone] = library bone or -1. Returns the number of bound bones.
uint32_t bind(const vchrfmt::VchrView& body, const vchrfmt::VanmView& lib, int16_t* map);

// Local pose of the body: rot (4 floats per bone) and pos (3 per bone).
struct Pose {
    float rot[kMaxBones * 4];
    float pos[kMaxBones * 3];
};

// The body's bind pose.
void bind_pose(const vchrfmt::VchrView& body, Pose* out);

// Overwrites the bound bones of `out` with animation `a` at `cycle` (0..1 over the animation;
// looping animations wrap, others clamp), interpolating between the two nearest frames
// (normalised quaternion lerp, linear translation), as the engine does for one animation.
void sample(const vchrfmt::VanmView& lib, const vchrfmt::VanmAnim& a, float cycle, bool loop, const int16_t* map,
            uint32_t body_bones, Pose* out);

// ---- Sequence composition (task 14b fix; the engine's CBoneSetup::AccumulatePose) ----
//
// A sequence is more than one animation: a blend grid of animations indexed by up to two pose
// parameters, per-bone weights, and auto layers (other sequences played on top, weighted by
// the cycle or by a pose parameter, e.g. the hunter's crouch idles, whose own animation is
// empty and whose motion is entirely in layers). Additive (STUDIO_DELTA) sequences are
// applied onto what is already accumulated (STUDIO_POST: in the bone's local frame).

constexpr uint32_t kMaxPoseParams = 32;

// A library's pose parameters, in the parameter's own units (e.g. degrees, -1..1).
// Defaults: 0 clamped into each parameter's range.
void default_params(const vchrfmt::VanmView& lib, float* values);
// Sets a parameter by name; false if the library has none of that name.
bool set_param(const vchrfmt::VanmView& lib, float* values, const char* name, float value);

// Cycles per second of sequence `seq` at these pose parameters (the grid cells' rates
// fps / (frames - 1), weighted as the grid blend weights them; single-frame cells add 0).
float cycle_rate(const vchrfmt::VanmView& lib, int seq, const float* params);

// The (up to) four blend-grid cells around the pose parameters and their weights
// (Studio_SeqAnims); unused cells have weight 0.
void grid_cells(const vchrfmt::VanmView& lib, int seq, const float* params, uint16_t anim[4], float weight[4]);

// Blends sequence `seq` at `cycle` with `weight` (0..1) into `pose`, including its layers.
// Start each frame from bind_pose(). Bones the library does not animate are left alone.
void accumulate(const vchrfmt::VanmView& lib, int seq, float cycle, float weight, const float* params, const int16_t* map,
                uint32_t body_bones, Pose* pose, PoseScratch* scratch = nullptr);

// World-space skinning matrices: model (3x4: the character's placement) * forward
// kinematics of `pose` * the bone's poseToBone. out: 12 floats per body bone.
// v1.1.0 `swing`: what its bones that swing by themselves do (anim/jiggle.h), a step further to swing->now; null: they stay as posed.
void skin_matrices(const vchrfmt::VchrView& body, const Pose& pose, const float model[12], float* out, PoseScratch* scratch = nullptr,
                   jiggle::Body* swing = nullptr);

// Work done by the posing functions (task 14d profiling; cheap counters).
struct PoseCounters {
    uint32_t frames_decoded = 0;   // frame decodes (each decodes every library bone)
    uint32_t sequences = 0;        // sequences accumulated, layers included
    uint32_t bone_copies = 0, bone_slerps = 0, bone_deltas = 0;
};

// Working memory for posing. One per thread that poses (task 14d: infected are posed on
// several cores); functions given none use a shared default, for single-threaded callers.
constexpr int kMaxLayerDepth = 4;  // layers of layers
struct PoseScratch {
    struct LibPose {
        float rot[kMaxBones * 4];
        float pos[kMaxBones * 3];
    };
    LibPose cell[kMaxLayerDepth][3];   // one sequence's grid cells, per layer depth
    LibPose next;                      // the following frame, for interpolation
    float world[kMaxBones * 12];       // skin_matrices' forward kinematics
    PoseCounters counters;
};
PoseScratch& default_scratch();

// Helpers (exposed for tests).
void quat_to_matrix(const float q[4], const float t[3], float out[12]);
void mul34(const float a[12], const float b[12], float out[12]);  // a * b
// v0.63.3: compares the NEON bone blends and products with the scalar code on made-up data and
// uses NEON only if every bit matches. Call once at start-up; `report` gets a line for the log.
bool check_simd(char* report, size_t n);
// For benchmarks: NEON on (if it passed the check) or off; returns the previous setting. Not
// while poses are being made on other threads.
bool set_simd(bool on);
bool simd_on();
void nlerp(const float a[4], const float b[4], float s, float out[4]);
void slerp(const float a[4], const float b[4], float s, float out[4]);

}  // namespace anim

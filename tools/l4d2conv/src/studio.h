// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Source studio model animation data (task 14): sequences, animations, events, pose
// parameters, attachments and include models, decoded from .mdl v49 (+ its .ani animation
// blocks). Layouts follow the public Source SDK studio.h; everything is bounds-checked.
//
// Animations are decoded to per-frame, per-bone local transforms (parent space), exactly as
// the engine's CalcBoneQuaternion / CalcBonePosition do for a single frame: raw Quaternion48
// / Quaternion64 / Vector48 values, or run-length-encoded value streams (scaled by the bone's
// rot/pos scale, added to the bind RadianEuler / position unless the animation is a delta).
// Long animations are split into sections, each possibly in an .ani block.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "gamefs.h"
#include "mdl.h"

namespace studio {

using Quat = std::array<float, 4>;  // x y z w

struct Event {
    float cycle = 0;
    int id = 0;            // old-style numeric event (e.g. 5004 = sound); 0 for named events
    std::string name;      // e.g. "AE_FOOTSTEP_LEFT" (empty for old-style events)
    std::string options;   // e.g. a sound name
};

struct PoseParam {
    std::string name;
    float start = 0, end = 1, loop = 0;
};

struct Attachment {
    std::string name;
    int bone = -1;              // index in the owning model's skeleton
    float local[3][4] = {};     // bone space
};

// [SDK] mstudiobbox_t of hitbox set 0: a box in its bone's space, with the hit group the
// damage rules read (1 head, 2 chest, 3 stomach, 4/5 left/right arm, 6/7 left/right leg).
struct Hitbox {
    int bone = -1;
    int group = 0;
    float mins[3] = {0, 0, 0}, maxs[3] = {0, 0, 0};
};

struct Movement {
    int end_frame = 0;
    uint32_t flags = 0;
    float v0 = 0, v1 = 0, angle = 0;
    mdl::Vec3 vector, position;
};

// One decoded animation, in the skeleton of the model it came from (`Library::bones`).
struct Animation {
    std::string name;
    float fps = 30;
    uint32_t flags = 0;  // STUDIO_* (0x4 = delta, 0x1 = looping as stored)
    int frames = 0;
    bool delta() const { return (flags & 0x4) != 0; }
    // frames * bones entries: local rotation and translation per frame, parent space.
    std::vector<Quat> rot;
    std::vector<mdl::Vec3> pos;
    std::vector<Movement> movements;
};

struct Sequence {
    std::string label, activity;
    int activity_weight = 0;
    uint32_t flags = 0;  // STUDIO_LOOPING 0x1, STUDIO_DELTA 0x4, STUDIO_AUTOPLAY 0x8, ...
    bool looping() const { return (flags & 0x1) != 0; }
    float fade_in = 0.2f, fade_out = 0.2f;
    int group[2] = {1, 1};        // blend grid size
    int param[2] = {-1, -1};      // pose parameter per grid axis (index in Library::pose_params)
    float param_start[2] = {0, 0}, param_end[2] = {0, 0};
    std::vector<int> anims;       // group[0] * group[1] indices into Library::anims (x fastest)
    std::vector<Event> events;
    std::vector<float> bone_weights;  // per bone of Library::bones (empty = all 1)
    int cycle_pose = -1;          // STUDIO_CYCLEPOSE: pose parameter driving the cycle
    // Pose parameter value of each grid column (group[0]) then row (group[1]): the model's
    // posekeys when it has them, else uniform from param_start to param_end.
    std::vector<float> pose_keys;
    // Auto layers (e.g. aim matrices played on top): sequence index and flags.
    struct Layer {
        int sequence = -1;
        int pose = -1;
        uint32_t flags = 0;
        float start = 0, peak = 0, tail = 0, end = 0;
    };
    std::vector<Layer> layers;
};

// Animation data of one .mdl (the model itself or an included animation model).
struct Library {
    std::string path;
    std::vector<mdl::Bone> bones;  // this file's skeleton (animations are in these bones)
    std::vector<Animation> anims;
    std::vector<Sequence> sequences;
    std::vector<PoseParam> pose_params;
    std::vector<Attachment> attachments;
    std::vector<Hitbox> hitboxes;  // set 0
    std::vector<std::string> includes;  // $includemodel paths, in file order
    size_t ani_bytes = 0;               // .ani file size (0 if none)
};

// Reads sequences and decodes every animation of `mdl_path` (and its .ani, if the model has
// animation blocks). Returns false with *err on malformed data. `decode = false` reads only
// the metadata (sequences, events, pose parameters, attachments, includes).
bool load(const gamefs::GameFS& fs, const std::string& mdl_path, Library* out, std::string* err, bool decode = true);
bool parse(const std::vector<uint8_t>& mdl, const std::vector<uint8_t>& ani, Library* out, std::string* err, bool decode = true);

// 3x4 bone matrix (rotation | translation), Source convention: column 3 is the origin.
struct Mat34 {
    float m[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
};
Mat34 quat_matrix(const Quat& q, const mdl::Vec3& pos);
Mat34 concat(const Mat34& a, const Mat34& b);  // a * b
mdl::Vec3 transform(const Mat34& m, const mdl::Vec3& p);
// Model-space bone matrices from local (parent-space) rotations/translations, one per bone.
// Bones are ordered parents-first (guaranteed by mdl::parse_bones).
void pose_to_model(const std::vector<mdl::Bone>& bones, const Quat* rot, const mdl::Vec3* pos, std::vector<Mat34>* out);
// Skinning matrices: model-space pose * the bone's bind inverse (poseToBone).
Mat34 skin_matrix(const Mat34& model_pose, const mdl::Bone& bone);

// Exposed for tests.
Quat quat48(const uint8_t* p);
Quat quat64(const uint8_t* p);
Quat quat48s(const uint8_t* p);
// Encodes a unit quaternion as Quaternion48S (inverse of quat48s, error < 1/23168 per component).
void encode_quat48s(const Quat& q, uint8_t out[6]);
mdl::Vec3 vector48(const uint8_t* p);
float half_to_float(uint16_t h);
Quat angle_quat(const mdl::Vec3& radian_euler);

}  // namespace studio

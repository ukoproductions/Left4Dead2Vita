// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Character runtime formats (task 14), shared by the host converter (tools/l4d2conv) and the
// Vita runtime. Same conventions as vmap_format.h: little-endian POD structs, absolute section
// offsets aligned to 16 bytes, loaded with one read and used in place. Source units, Z-up.
//
// .vchr : one skinned character model (a chosen sub-model per body part, LOD0): skeleton,
//         GPU-skinning vertices (up to 3 bone weights), triangle lists per material, the
//         material's baked texture variants, attachments, and the animation libraries
//         ($includemodel) it plays.
// .vanm : one animation library (an .mdl's sequences and animations, e.g. anim_common):
//         its own skeleton, every animation at its stored frame rate (rotations as
//         Quaternion48S, translations as floats, constant channels stored once), sequences with
//         activities, blend grids, pose parameters, events, fades, auto-layers and movement.
//         Bodies bind to a library by bone name at load time (as the engine's virtual model).
//
// Strings are offsets into the file's string table (NUL-terminated).
// No STL, no exceptions: this header must compile with arm-vita-eabi-g++ as well.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "vmap_format.h"  // Section, kSectionAlign, kNone

namespace vchrfmt {

using vmapfmt::Section;
constexpr uint32_t kNone = vmapfmt::kNone;

// ---------------------------------------------------------------------------------------
// .vchr
// ---------------------------------------------------------------------------------------
constexpr char     kVchrMagic[4] = {'V', 'C', 'H', 'R'};
constexpr uint32_t kVchrVersion  = 1;
constexpr uint32_t kMaxWeights   = 3;  // .vvd stores up to 3 bone weights per vertex

struct VchrHeader {
    char     magic[4];        // "VCHR"
    uint32_t version;         // kVchrVersion
    uint32_t file_size;
    uint32_t jiggles;         // v1.1.0 offset of a VchrJiggles, 0: none (before: reserved, 0)
    uint32_t name;            // string: source model path, e.g. "models/infected/common_male_tshirt_cargos.mdl"
    uint32_t variant_count;   // texture variants per material (>= 1)
    float    bounds_min[3];   // bind-pose mesh bounds
    float    bounds_max[3];
    Section  strings;         // bytes
    Section  bones;           // VchrBone, parents first
    Section  vertices;        // VchrVertex
    Section  indices;         // uint16_t, 3 per triangle, CCW front faces
    Section  meshes;          // VchrMesh
    Section  materials;       // VchrMaterial
    Section  attachments;     // VchrAttachment
    Section  anim_libs;       // uint32_t string offsets: library names ("anim_common"), file order
    Section  hitboxes;        // VchrHitbox (task 18; empty in older files, where this was reserved)
    Section  ragdoll;         // VchrRagdollBody (task 19b; empty in older files, where this was reserved)
};

struct VchrBone {
    uint32_t name;
    int32_t  parent;           // -1 for roots
    float    pos[3];           // bind translation (parent space)
    float    quat[4];          // bind rotation x y z w (parent space)
    float    pose_to_bone[12]; // 3x4 row-major: model space -> bone space at bind
};

struct VchrVertex {
    float   pos[3];            // bind pose, model space
    float   normal[3];
    float   uv[2];             // (0,0) top-left
    uint8_t bone[4];           // skeleton indices; [3] unused
    uint8_t weight[4];         // /255, sums to 255 over the used entries; [3] = 0
};

struct VchrMesh {
    uint32_t index_start;      // into indices
    uint32_t index_count;
    uint32_t material;         // into materials
    // Most bone weights any of its vertices uses (1..3; 0 = up to 3, files from before task
    // 14d): every vertex's weights past this slot are 0. The converter writes 3; a split by
    // bone count with smaller programs was measured in task 14d and saved nothing.
    // v0.50.2: bits 0-7 the bone count above; bits 8-15 the body part + 1 and bits 16-23 the
    // sub-model of a mesh that belongs to one of several sub-models of its part (0: always drawn).
    uint32_t bones;
};
inline uint32_t mesh_bones(const VchrMesh& m) { return m.bones & 0xffu; }
inline int mesh_body_part(const VchrMesh& m) { return static_cast<int>((m.bones >> 8) & 0xffu) - 1; }
inline int mesh_submodel(const VchrMesh& m) { return static_cast<int>((m.bones >> 16) & 0xffu); }

// Material textures are "textures/<texture>_v<k>.vtex" for variant k in [0, variant_count)
// when VCHRM_VARIANTS is set, otherwise "textures/<texture>.vtex" for every variant.
enum VchrMaterialFlags : uint32_t {
    VCHRM_VARIANTS    = 1u << 0,  // baked Infected-shader colour variants
    VCHRM_ALPHATEST   = 1u << 1,
    VCHRM_TRANSLUCENT = 1u << 2,
    // v0.43.1: not drawn. Its material has no base texture: an unnamed material (the game's
    // invisible helper models, e.g. models/ghostanim's camera rigs) or a shader with none
    // (e.g. "black" on c1_chargerexit/car_camjoint, a camera joint).
    VCHRM_NODRAW      = 1u << 3,
    // v0.49: coloured by the GPU (source/shared/infected_tint.h): `texture` is the tint base
    // ("textures/<texture>.vtex", DXT5: mask in RGB, luminance in alpha) shared by every
    // variant, VchrMaterial::reserved the string offset of the palette texture's name, and
    // variant k uses tintfmt::variant_rows(k, ...). Older files keep VCHRM_VARIANTS.
    VCHRM_TINTED      = 1u << 4,
    // v0.66.6 VCHRM_SIDES: the file says which materials show from both sides (VCHRM_NOCULL, $nocull). In one that
    // does not, see-through parts do and solid ones do not. VCHRM_ADDS: $additive.
    VCHRM_NOCULL      = 1u << 5,
    VCHRM_SIDES       = 1u << 6,
    VCHRM_ADDS        = 1u << 7,
};

struct VchrMaterial {
    uint32_t name;             // string: source material, e.g. "models/infected/common/l4d2/cim_tshirt_cargos"
    uint32_t texture;          // string: texture base name (see above)
    uint32_t flags;            // VchrMaterialFlags
    uint32_t reserved;         // VCHRM_TINTED: string, the palette texture's name; else 0
};

struct VchrAttachment {
    uint32_t name;
    int32_t  bone;
    float    local[12];        // 3x4 row-major, bone space
};

// [SDK] hitbox set 0: a box in bone space with its hit group (1 head, 2 chest, 3 stomach,
// 4/5 arms, 6/7 legs).
struct VchrHitbox {
    int32_t bone;
    int32_t group;
    float   mins[3];
    float   maxs[3];
};

// Task 19b: the model's ragdoll, from its .phy ([Data]: the collision model's solids, one per
// physics bone, and the key-value section after them: "solid" mass / damping / rotdamping /
// inertia, "ragdollconstraint" limits, "collisionrules" pairs). Bodies in .phy order; a body's
// joint ties it to its parent body at its bone's origin.
constexpr uint32_t kRagdollMaxPoints = 24;
struct VchrRagdollBody {
    int32_t  bone;             // skeleton index
    int32_t  parent;           // parent body, -1 for the root
    float    mass;
    float    damping, rotdamping;  // [Data] per second
    float    inertia;          // [Data] scale on the computed inertia
    float    limit_min[3];     // [Data] ragdollconstraint x/y/z min, degrees (child relative to parent)
    float    limit_max[3];
    float    friction[3];      // [Data] x/y/z friction
    uint32_t collide;          // bit k: collides with body k ([Data] collisionpair)
    uint32_t point_count;      // convex hull points, bone space (inches)
    float    points[kRagdollMaxPoints][3];
};

// v1.1.0 [Data] a bone that swings by itself (hair, a belly, a strap): mstudiojigglebone_t of public/studio.h, its fields and
// their order. What they do: source/anim/jiggle.h.
enum JiggleFlags : uint32_t {
    JIGGLE_FLEXIBLE = 0x01, JIGGLE_RIGID = 0x02, JIGGLE_YAW = 0x04, JIGGLE_PITCH = 0x08, JIGGLE_ANGLE = 0x10, JIGGLE_LENGTH = 0x20, JIGGLE_BASE = 0x40,
};
struct VchrJiggle {
    int32_t  bone;            // ascending in the file
    uint32_t flags;
    float    length, tip_mass;
    float    yaw_stiffness, yaw_damping, pitch_stiffness, pitch_damping, along_stiffness, along_damping;
    float    angle_limit;     // radians
    float    min_yaw, max_yaw, yaw_friction, yaw_bounce;
    float    min_pitch, max_pitch, pitch_friction, pitch_bounce;
    float    base_mass, base_stiffness, base_damping;
    float    base_min_left, base_max_left, base_left_friction;
    float    base_min_up, base_max_up, base_up_friction;
    float    base_min_forward, base_max_forward, base_forward_friction;
};
static_assert(sizeof(VchrJiggle) == 31 * 4, "one int more than the game's thirty fields");
struct VchrJiggles {
    uint32_t count;
    VchrJiggle bones[1];
};

// ---------------------------------------------------------------------------------------
// .vanm
// ---------------------------------------------------------------------------------------
constexpr char     kVanmMagic[4] = {'V', 'A', 'N', 'M'};
constexpr uint32_t kVanmVersion  = 2;  // 2: VanmSequence.cycle_pose, pose_keys

struct VanmHeader {
    char     magic[4];        // "VANM"
    uint32_t version;         // kVanmVersion
    uint32_t file_size;
    uint32_t flags;           // reserved, 0
    uint32_t name;            // string: source path, e.g. "models/infected/anim_common.mdl"
    uint32_t reserved0;
    Section  strings;         // bytes
    Section  bones;           // VanmBone (this library's skeleton)
    Section  anims;           // VanmAnim
    Section  sequences;       // VanmSequence
    Section  pose_params;     // VanmPoseParam
    Section  events;          // VanmEvent (pool; sequences reference ranges)
    Section  movements;       // VanmMovement (pool; animations reference ranges)
    Section  layers;          // VanmLayer (pool; sequences reference ranges)
    Section  blob;            // bytes: animation channel data, blend grids, bone weight lists
    uint32_t reserved[4];
};

struct VanmBone {
    uint32_t name;
    int32_t  parent;
    float    pos[3];           // bind (used for channels an animation does not store)
    float    quat[4];
};

// Per-bone channel flags of an animation (one byte per bone at channel_flags).
enum VanmChannel : uint8_t {
    VANM_ROT_ANIMATED = 1u << 0,  // rotation in every frame record; else one constant
    VANM_POS_ANIMATED = 1u << 1,  // translation in every frame record; else one constant
};

// Animation data in the blob:
//   channel_flags: bone_count bytes (padded to 4).
//   constants:     for each bone without VANM_POS_ANIMATED a float[3] translation (bone
//                  order), then for each bone without VANM_ROT_ANIMATED a Quaternion48S
//                  (6 bytes, bone order); padded to 4.
//   frames:        `frames` records of frame_stride bytes: float[3] per pos-animated bone
//                  (bone order), then Quaternion48S per rot-animated bone (bone order).
// Quaternion48S: see studio::quat48s (three 15-bit components + offset/sign bits).
// Delta animations (VANM_DELTA) store differences to apply on top of another pose.
enum VanmAnimFlags : uint32_t {
    VANM_LOOPING = 0x1,   // STUDIO_LOOPING as stored on the animation
    VANM_DELTA   = 0x4,   // STUDIO_DELTA
};

struct VanmAnim {
    uint32_t name;
    float    fps;
    uint32_t flags;           // VanmAnimFlags (raw studio flags, other bits kept)
    uint32_t frames;
    uint32_t channel_flags;   // blob offset
    uint32_t constants;       // blob offset
    uint32_t frame_data;      // blob offset
    uint32_t frame_stride;    // bytes per frame record (multiple of 2)
    uint32_t movement_first;  // into movements
    uint32_t movement_count;
};

enum VanmSequenceFlags : uint32_t {
    VANMS_LOOPING  = 0x1,     // STUDIO_LOOPING
    VANMS_DELTA    = 0x4,     // STUDIO_DELTA (a layer, applied additively)
    VANMS_AUTOPLAY = 0x8,
    VANMS_POST     = 0x10,
    VANMS_CYCLEPOSE = 0x80,   // cycle comes from pose parameter cycle_pose, not time
};

// VanmLayer.flags (studio autolayer flags).
enum VanmLayerFlags : uint32_t {
    VANML_SPLINE  = 0x40,     // ease the weight ramp
    VANML_XFADE   = 0x80,     // cross-fade on the tail
    VANML_NOBLEND = 0x200,    // weight is the ramp alone
    VANML_LOCAL   = 0x1000,   // applied after the sequence, only for STUDIO_LOCAL sequences
    VANML_POSE    = 0x4000,   // ramp index is pose parameter `pose`, not the cycle
};

struct VanmSequence {
    uint32_t label;
    uint32_t activity;        // string ("" when none), e.g. "ACT_TERROR_WALK_NEUTRAL"
    int32_t  activity_weight;
    uint32_t flags;           // raw studio sequence flags
    float    fade_in, fade_out;
    uint32_t group[2];        // blend grid size (x, y)
    int32_t  param[2];        // pose parameter per axis (-1 = none)
    float    param_start[2], param_end[2];
    uint32_t grid;            // blob offset: group[0]*group[1] uint16 animation indices, x fastest
    uint32_t event_first, event_count;
    uint32_t layer_first, layer_count;
    uint32_t bone_weights;    // blob offset of bone_count floats, or kNone (all 1)
    int32_t  cycle_pose;      // STUDIO_CYCLEPOSE: pose parameter that sets the cycle (-1 = none)
    uint32_t pose_keys;       // blob offset: group[0] + group[1] floats, the pose parameter value
                              // of each grid column then row (uniform from param_start..param_end
                              // unless the model gives explicit keys)
};

struct VanmPoseParam {
    uint32_t name;
    float    start, end, loop;
};

struct VanmEvent {
    float    cycle;           // 0..1 within the sequence
    int32_t  id;              // numeric event (old style), 0 when named
    uint32_t name;            // string, e.g. "AE_FOOTSTEP_LEFT"
    uint32_t options;         // string
};

struct VanmMovement {
    int32_t  end_frame;
    uint32_t flags;           // STUDIO_X / STUDIO_LX ... motion flags
    float    v0, v1, angle;
    float    vector[3];
    float    position[3];
};

struct VanmLayer {
    int32_t  sequence;
    int32_t  pose;
    uint32_t flags;
    float    start, peak, tail, end;
    uint32_t reserved;
};

static_assert(sizeof(VchrHeader) == 128, "layout");
static_assert(sizeof(VchrBone) == 84, "layout");
static_assert(sizeof(VchrVertex) == 40, "layout");
static_assert(sizeof(VchrMesh) == 16, "layout");
static_assert(sizeof(VchrMaterial) == 16, "layout");
static_assert(sizeof(VchrAttachment) == 56, "layout");
static_assert(sizeof(VanmHeader) == 112, "layout");
static_assert(sizeof(VanmBone) == 36, "layout");
static_assert(sizeof(VanmAnim) == 40, "layout");
static_assert(sizeof(VanmSequence) == 88, "layout");
static_assert(sizeof(VanmPoseParam) == 16, "layout");
static_assert(sizeof(VanmEvent) == 16, "layout");
static_assert(sizeof(VanmMovement) == 44, "layout");
static_assert(sizeof(VanmLayer) == 32, "layout");

}  // namespace vchrfmt

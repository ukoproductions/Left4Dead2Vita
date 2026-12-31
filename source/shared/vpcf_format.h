// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 25: particle systems. The game's .pcf particle system definitions (binary DMX), converted
// by tools/l4d2conv pcfconv into one .vpcf file for the Vita: the systems, their children,
// their operators (emitters, initializers, operators, renderers) with every parameter resolved
// (the file's value, else the operator's default), and the SpriteCard materials with their
// sprite sheets (the VTF "sheet" resource). Same conventions as vmap_format.h.
//
// No STL, no exceptions: this header must compile with arm-vita-eabi-g++ as well.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "sprite_shape.h"
#include "vmap_format.h"  // Section, kNone

namespace vpcf {

using vmapfmt::Section;
constexpr uint32_t kNone = vmapfmt::kNone;
constexpr char kMagic[4] = {'V', 'P', 'C', 'F'};
// 5 (0.55.11): the renderers' visibility inputs. 6 (0.66.2): forces and constraints, the parent's
// particles, the ground, sharp-edged and refracting materials (MaterialLook), initial particles.
// 7 (1.0.6): the second row of pictures, the fog and $ignorez of a material (MaterialMore), the shapes.
constexpr uint32_t kVersion = 7;
constexpr int kMaxControlPoints = 64;  // [SDK] (0.66.2; 16 before): a spreading fire has one a flame
constexpr int kMaxParams = 24;

struct Header {
    char magic[4];
    uint32_t version;
    uint32_t file_size;
    uint32_t looks;     // v0.66.2 (6) file offset of a MaterialLook per material, 0: none; v1.0.6 (7) a
                        // MaterialMore per material straight after them
    Section strings;    // bytes
    Section systems;    // System
    Section children;   // Child
    Section ops;        // Op
    Section materials;  // Material
    Section sequences;  // Sequence
    Section frames;     // Frame
};

struct System {
    uint32_t name;             // string
    uint32_t material;         // into materials, kNone: draws nothing
    uint32_t max_particles;
    uint32_t op_first, op_count;
    uint32_t child_first, child_count;
    uint32_t flags;            // SystemFlags
    float    radius, alpha;    // [SDK] defaults for particles: "radius" (5), "color" alpha
    float    color[3];         // [SDK] "color" (255 255 255) / 255
    float    max_dt;           // "maximum sim tick rate": longest simulation step (0: none)
    uint32_t min_frames;       // "minimum rendered frames": drawn at least this often before ending
    float    draw_dist;        // "maximum draw distance" (100000): not drawn farther than this
    float    sleep_time;       // "time to sleep when not drawn" (8): not simulated after this long unseen
    float    min_step;         // "minimum simulation time step" (0): simulated in steps at least this long
};
enum SystemFlags : uint32_t {
    SYS_VIEW_MODEL = 1u << 0,  // "view model effect": drawn with the viewmodel
    SYS_SORT = 1u << 1,        // "Sort particles" ([SDK] default on): drawn back to front
    // v0.66.2 the upper 16 bits: "initial_particles", there from the first moment.
};
inline uint32_t initial_particles(const System& s) { return s.flags >> 16; }

struct Child {
    uint32_t system;           // into systems
    float    delay;            // seconds after the parent starts
};

// Operator kinds and types; params per type are listed in pcf_ops (tools) and particles.cpp.
enum Kind : uint16_t { KIND_EMITTER, KIND_INIT, KIND_OP, KIND_RENDER, KIND_FORCE, KIND_CONSTRAINT };
enum OpType : uint16_t {
    // emitters
    EMIT_INSTANT, EMIT_CONTINUOUS,
    // initializers
    INIT_SPHERE, INIT_LIFETIME, INIT_COLOR, INIT_ALPHA, INIT_RADIUS, INIT_ROTATION, INIT_SEQUENCE,
    INIT_TRAIL_LENGTH, INIT_VELOCITY_NOISE, INIT_PREAGE, INIT_OFFSET, INIT_WARP, INIT_NOISE_SCALAR,
    INIT_REMAP_SCALAR, INIT_REMAP_VECTOR, INIT_VELOCITY_CP, INIT_LIFETIME_SEQUENCE, INIT_SEQUENCE2,
    INIT_YAW_FLIP, INIT_VELOCITY_RANDOM, INIT_BOX, INIT_REMAP_DISTANCE,
    // operators
    OP_MOVE, OP_DECAY, OP_ALPHA_FADE_DECAY, OP_ALPHA_FADE_OUT, OP_COLOR_FADE, OP_RADIUS_SCALE,
    OP_CULL_RANDOM, OP_LOCK_CP, OP_SPIN, OP_OSCILLATE, OP_FADE_IN, OP_OSCILLATE_VECTOR,
    // renderers (RENDER_SCREEN_VEL_ROTATE only sets the roll of the sprites drawn)
    RENDER_SPRITES, RENDER_TRAIL, RENDER_SCREEN_VEL_ROTATE,
    // v0.62.8, after the others so files already converted keep their numbers
    INIT_PATH, OP_PATH, OP_NOISE_SCALAR, OP_REMAP_DISTANCE, OP_REMAP_CP_DISTANCE, RENDER_ROPE,
    // v0.66.2
    INIT_PARENT, INIT_GROUND, OP_REMAP_SPEED, OP_MATCH_VELOCITY, OP_MAX_VELOCITY,
    FORCE_RANDOM, FORCE_PULL, CONSTRAINT_PLANE,
    // v1.0.1 the Smoker's tongue
    OP_DAMPEN, CONSTRAINT_TRACE,
    // v1.1.0 the blood on the screen, the chainsaw's
    OP_CHILD_CPS, FORCE_TWIST,
    // and what a pipe bomb's sparks fly by, a cloud's turning, points that go with the player or the particles
    INIT_REPULSE, INIT_ROTATION_SPEED, INIT_YAW, INIT_INHERIT, OP_ROTATE, OP_SET_CPS, OP_CP_PLAYER, OP_CP_CENTER,
    // a tracer's flight, what is kept near a point
    INIT_BETWEEN, CONSTRAINT_DISTANCE, INIT_PATH_RANDOM,
    OP_TYPE_COUNT
};

// [Bin] client.dll (its DMX unpack table and 0x103c1200): render_animated_sprites and
// render_sprite_trail fade and scale their particles by how visible a control point is. The
// attributes sit in the renderer op's params from slot kVisFirst (after each renderer's own
// four), in this order; their defaults are the binary's: input 0..1, alpha scale 0..1, radius
// scale 1..1, proxy radius 1, distance and dot 0..0, control point -1 (no visibility).
constexpr int kVisFirst = 4;
enum VisParam {
    VIS_INPUT_MIN, VIS_INPUT_MAX,      // "Visibility input minimum/maximum": the pixel input
    VIS_ALPHA_MIN, VIS_ALPHA_MAX,      // "Visibility Alpha Scale minimum/maximum"
    VIS_RADIUS_MIN, VIS_RADIUS_MAX,    // "Visibility Radius Scale minimum/maximum"
    VIS_PROXY_RADIUS,                  // "Visibility Proxy Radius"
    VIS_DIST_MIN, VIS_DIST_MAX,        // "Visibility input distance minimum/maximum"
    VIS_DOT_MIN, VIS_DOT_MAX,          // "Visibility input dot minimum/maximum"
    VIS_CP,                            // "Visibility Proxy Input Control Point Number"
    VIS_COUNT
};
// v0.66.2 render_animated_sprites, after them: "orientation control point" (-1: the world).
constexpr int kOrientCp = kVisFirst + VIS_COUNT;
// v1.0.6 and "second sequence animation rate" (0). [Bin] client.dll 0x103c5060
constexpr int kRate2 = kOrientCp + 1;

struct Op {
    uint16_t kind;             // Kind
    uint16_t type;             // OpType
    float    p[kMaxParams];
    // [Bin] client.dll: every operator's strength over the system's time. It runs only while
    // the strength is above 0 (emitters scale their rate by it, oscillators their rate).
    float    fade[5];          // "operator start fadein", "end fadein", "start fadeout", "end fadeout", "fade oscillate"
    float    time_offset[2];   // "operator time offset min/max": used only with a seed
    float    time_scale[2];    // "operator time scale min/max": used only with a seed
    float    strength[2];      // "operator strength random scale min/max": used only with a seed
    uint32_t seed[3];          // "operator time offset seed", "time scale seed", "strength scale seed"
};

enum Blend : uint32_t { BLEND_ALPHA, BLEND_ADDITIVE, BLEND_ADDSELF, BLEND_MOD2X };  // MOD2X v0.66.2: brightens what is behind
struct Material {
    uint32_t name;             // string: the .vmt
    uint32_t texture;          // string: textures/<texture>.vtex
    uint32_t blend;            // Blend
    float    overbright;       // $overbrightfactor (1)
    float    addself;          // $addself (0)
    float    maxsize;          // $maxsize (20: no limit)
    float    startfadesize, endfadesize;  // (10, 20: no fade)
    float    minsize;          // $minsize (0)
    float    crop[2];          // $cropfactor ([1 1]): the sprite's width and height share, and
                               // the centred share of the frame it shows
    uint32_t blendframes;      // $blendframes (1)
    uint32_t seq_first, seq_count;  // sheet sequences (0: the whole texture)
};
// v0.66.2 (version 6) what a material needs besides: [Bin] spritecard_ps20b's distance alpha and
// outline, and the Refract shader with $spitternoisetexture (the goo of the Spitter's acid).
// v1.0.1 the Cable shader (the Smoker's tongue): [Bin] cable_ps20b.
enum Look : uint32_t { LOOK_CARD, LOOK_CUT, LOOK_REFRACT, LOOK_CABLE };
struct MaterialLook {
    uint32_t look;
    uint32_t outline;          // LOOK_CUT: $outline
    float    outline_color[4]; // $outlinecolor (as shown), $outlinealpha
    float    outline_at[4];    // $outlinestart0, $outlinestart1, $outlineend0, $outlineend1
    uint32_t outline_own;      // $perparticleoutline: times the particle's own outline colour
    uint32_t noise;            // LOOK_REFRACT: string, textures/<noise>.vtex
    float    refract;          // $refractamount
    uint32_t tall;             // v1.0.1 LOOK_CABLE: the whole texture's height, which a rope repeats it by
};
// v1.0.6 (version 7) [Bin] spritecard_ps20b, spritecard_vs20, stdshader_dx9.dll 0x10033a53.
struct MaterialMore {
    uint32_t dual;             // $dualsequence: 0, or 1 + $sequence_blend_mode; 2: the colour from the
                               // particle's second sequence, the alpha from its first
    float    zoom;             // $zoomanimateseq2: the second sequence grows by this much a frame (1: not)
    float    fog;              // $vertexfogamount: how much of the fog its alpha loses (0: none)
    uint32_t noz;              // $ignorez: drawn whatever is before it
    uint16_t size[2];          // the texture's width and height as converted (0: not known)
    uint32_t grey;             // the texture has no colour
};
struct Sequence {
    uint32_t frame_first, frame_count;
    uint32_t clamp;            // hold the last frame instead of looping
    float    total;            // sum of frame durations
};
struct Frame {
    float duration;
    float uv[4];               // u0 v0 u1 v1
};

struct View {
    const Header* header = nullptr;
    const System* systems = nullptr;
    const Child* children = nullptr;
    const Op* ops = nullptr;
    const Material* materials = nullptr;
    const MaterialLook* looks = nullptr;  // null: every material a plain card
    const MaterialMore* more = nullptr;   // null: a file from before version 7
    // v1.0.6 what of a picture there is to see (sprite_shape.h), and null with it: one for each of `frames`,
    // then one for each material's whole texture; and one solid for each material (only the goo's has one).
    const sprite::Shape* shapes = nullptr;
    const sprite::Solid* solids = nullptr;
    const Sequence* sequences = nullptr;
    const Frame* frames = nullptr;
    const char* strings = nullptr;
    uint32_t strings_size = 0;
    const char* str(uint32_t o) const { return o < strings_size ? strings + o : ""; }
    // The renderers carry their visibility inputs (version 5 on; kVisFirst).
    bool has_visibility() const { return header && header->version >= 5; }
    // v0.66.2 The parameters version 6 added are there (else they are 0, whatever their default).
    bool v6() const { return header && header->version >= 6; }
    bool v7() const { return header && header->version >= 7; }
    // System by name, or -1.
    int find(const char* name) const {
        for (uint32_t i = 0; header && i < header->systems.count; ++i)
            if (strcmp(str(systems[i].name), name) == 0) return static_cast<int>(i);
        // [Obs] the game finds effects whatever their case (c3m*: "Fireflies_Cornfield").
        for (uint32_t i = 0; header && i < header->systems.count; ++i) {
            const char* a = str(systems[i].name);
            const char* b = name;
            while (*a && *b && (*a | 32) == (*b | 32)) ++a, ++b;
            if (!*a && !*b) return static_cast<int>(i);
        }
        return -1;
    }
};

namespace detail {
template <class T>
inline bool sec(const uint8_t* base, size_t size, const Section& s, const T** out) {
    if (s.count == 0) {
        *out = nullptr;
        return true;
    }
    if (s.offset > size || s.count > (size - s.offset) / sizeof(T)) return false;
    *out = reinterpret_cast<const T*>(base + s.offset);
    return true;
}
}  // namespace detail

inline bool parse(const void* data, size_t size, View* v, const char** err) {
    static const char* dummy;
    if (!err) err = &dummy;
    *v = View();
    const uint8_t* b = static_cast<const uint8_t*>(data);
    if (size < sizeof(Header)) return (*err = "vpcf: too small", false);
    const Header* h = reinterpret_cast<const Header*>(b);
    if (memcmp(h->magic, kMagic, 4) != 0) return (*err = "vpcf: bad magic", false);
    // Versions 4 to 6 are the same file without the newer parameters (has_visibility, v6, v7). [Ours]
    if (h->version < 4 || h->version > kVersion) return (*err = "vpcf: unsupported version (reconvert with pcfconv)", false);
    if (h->file_size != size) return (*err = "vpcf: size mismatch", false);
    const char* sp = nullptr;
    if (!detail::sec(b, size, h->strings, &sp) || !detail::sec(b, size, h->systems, &v->systems) ||
        !detail::sec(b, size, h->children, &v->children) || !detail::sec(b, size, h->ops, &v->ops) ||
        !detail::sec(b, size, h->materials, &v->materials) || !detail::sec(b, size, h->sequences, &v->sequences) ||
        !detail::sec(b, size, h->frames, &v->frames))
        return (*err = "vpcf: section out of range", false);
    if (h->strings.count == 0 || sp[h->strings.count - 1] != 0) return (*err = "vpcf: strings not terminated", false);
    if (h->version >= 6 && h->looks) {
        const Section ls{h->looks, h->materials.count};
        if (h->looks % 4 || !detail::sec(b, size, ls, &v->looks)) return (*err = "vpcf: section out of range", false);
        for (uint32_t i = 0; i < h->materials.count; ++i)
            if (v->looks[i].look > LOOK_CABLE || v->looks[i].noise >= h->strings.count) return (*err = "vpcf: bad material", false);
        if (h->version >= 7) {
            const uint64_t at = h->looks + static_cast<uint64_t>(h->materials.count) * sizeof(MaterialLook);
            const Section ms{static_cast<uint32_t>(at), h->materials.count};
            if (at > size || !detail::sec(b, size, ms, &v->more)) return (*err = "vpcf: section out of range", false);
            if (h->materials.count) {
                const uint64_t shapes = at + static_cast<uint64_t>(h->materials.count) * sizeof(MaterialMore), n = static_cast<uint64_t>(h->frames.count) + h->materials.count;
                const uint64_t solids = shapes + n * sizeof(sprite::Shape);
                if (solids > size || !detail::sec(b, size, Section{static_cast<uint32_t>(shapes), static_cast<uint32_t>(n)}, &v->shapes) ||
                    !detail::sec(b, size, Section{static_cast<uint32_t>(solids), h->materials.count}, &v->solids))
                    return (*err = "vpcf: section out of range", false);
            }
        }
    }
    v->header = h;
    v->strings = sp;
    v->strings_size = h->strings.count;
    for (uint32_t i = 0; i < h->systems.count; ++i) {
        const System& s = v->systems[i];
        if (s.op_first > h->ops.count || s.op_count > h->ops.count - s.op_first || s.child_first > h->children.count ||
            s.child_count > h->children.count - s.child_first || (s.material != kNone && s.material >= h->materials.count) ||
            s.name >= v->strings_size || s.max_particles > 4096)
            return (*err = "vpcf: bad system", false);
    }
    for (uint32_t i = 0; i < h->children.count; ++i)
        if (v->children[i].system >= h->systems.count) return (*err = "vpcf: bad child", false);
    for (uint32_t i = 0; i < h->ops.count; ++i)
        if (v->ops[i].type >= OP_TYPE_COUNT || v->ops[i].kind > KIND_CONSTRAINT) return (*err = "vpcf: bad op", false);
    for (uint32_t i = 0; i < h->materials.count; ++i) {
        const Material& m = v->materials[i];
        if (m.texture >= v->strings_size || m.seq_first > h->sequences.count || m.seq_count > h->sequences.count - m.seq_first)
            return (*err = "vpcf: bad material", false);
    }
    for (uint32_t i = 0; i < h->sequences.count; ++i) {
        const Sequence& q = v->sequences[i];
        if (q.frame_first > h->frames.count || q.frame_count > h->frames.count - q.frame_first || q.frame_count == 0)
            return (*err = "vpcf: bad sequence", false);
    }
    return true;
}

}  // namespace vpcf

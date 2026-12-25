// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.63.0 Faces. Little-endian, 4-byte aligned, absolute offsets.
//
// .vface (faces/<model>.vface): a character model's flex controllers, flex rules, eyelids and
// the vertices each flex moves ([SDK] studio.h mstudioflexcontroller_t, mstudioflexrule_t,
// mstudioeyeball_t, mstudioflex_t, mstudiovertanim_t), on the vertices of its .vchr.
//
// scenes/faces.vfsc: what faces do in the scenes the talker rules play: the expressions and
// visemes' controller settings ([Data] expressions/*.txt), and per scene its expression, gesture
// and speak events with the spoken wave's phonemes ([Data] scenes/scenes.image, "VDAT" chunks).
#pragma once

#include <stdint.h>

#include "vmap_format.h"  // vmapfmt::Section

namespace vfacefmt {

using vmapfmt::Section;

constexpr char kFaceMagic[4] = {'V', 'F', 'C', 'E'};
constexpr char kSceneMagic[4] = {'V', 'F', 'S', 'C'};
constexpr uint32_t kVersion = 1;

struct FaceHeader {
    char magic[4];
    uint32_t version, file_size;
    uint32_t vertex_count;  // of the .vchr it was made with
    uint32_t desc_count;    // flex descriptors (the rules' results)
    Section strings;        // bytes
    Section controllers;    // FaceController
    Section rules;          // FaceRule, in order
    Section ops;            // FaceOp
    Section lids;           // FaceLid
    Section flexes;         // FaceFlex
    Section deltas;         // FaceDelta, grouped per flex
};
struct FaceController {
    uint32_t name;
    float min, max;
};
struct FaceRule {
    uint16_t desc, op_count;
    uint32_t op_first;
};
// [SDK] STUDIO_CONST .. STUDIO_2WAY_1 by their own numbers.
enum Op : uint32_t { OP_CONST = 1, OP_FETCH1, OP_FETCH2, OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_NEG, OP_MAX = 13, OP_MIN, OP_2WAY_0, OP_2WAY_1 };
struct FaceOp {
    uint32_t op;
    union {
        float value;
        int32_t index;
    };
};
// An eyelid: descriptor `to` is the lid's angle, the sum of the three `from` results by their
// angles ([SDK] mstudioeyeball_t upperflexdesc / uppertarget / upperlidflexdesc).
struct FaceLid {
    int16_t from[3], to;
    float target[3];
};
struct FaceFlex {
    int16_t desc, pair;  // pair: the other side's descriptor, or -1
    float target[4];     // ramps in over 0-1, out over 2-3
    float pos_scale, normal_scale;
    uint32_t first, count;
};
struct FaceDelta {
    uint16_t vertex;      // in the .vchr
    uint8_t speed, side;  // [SDK] "255/max_length_in_flex", "255/left_right"
    int16_t pos[3], normal[3];
};

struct SceneHeader {
    char magic[4];
    uint32_t version, file_size;
    uint32_t tables_size;    // bytes from the start to keep in memory (the blobs follow)
    Section strings;         // bytes
    Section controllers;     // uint32_t: names
    Section settings;        // FaceSetting: expressions, then visemes
    Section weights;         // FaceWeight
    Section visemes;         // FaceViseme, by code
    Section scenes;          // SceneRef, by crc
    Section sounds;          // SoundRef, by crc
};
struct FaceSetting {
    uint32_t first, count;   // weights
};
struct FaceWeight {
    uint32_t controller;
    float weight, influence;
};
struct FaceViseme {
    uint32_t code;
    int32_t setting[3];      // phonemes, phonemes_strong, phonemes_weak; -1 none
};
struct SceneRef {
    uint32_t crc;            // of the lower-case name with '/'
    uint32_t offset, size;   // its events
};
struct SoundRef {            // a spoken sound: the (first) scene it is in
    uint32_t crc, scene;
};
// A scene's events, unaligned: u8 actors, each a string (u8 length, bytes); u16 events, each:
// u8 kind, u8 actor, f32 start, f32 end, then
//   Expression: u32 setting; ramp
//   Gesture:    string sequence; ramp; u8 tags, each f32 playback, f32 original, u8 linear
//   Speak:      string sound; f32 length; u16 emphasis samples (f32 time, f32 value);
//               u16 phonemes (u16 viseme, f32 start, f32 end)
// ramp: u8 samples (f32 time, f32 value).
enum EventKind : uint8_t { EV_EXPRESSION = 1, EV_GESTURE = 2, EV_SPEAK = 3 };

static_assert(sizeof(FaceFlex) == 36 && sizeof(FaceDelta) == 16 && sizeof(FaceLid) == 20, "layout");

inline uint32_t crc32(const char* s, size_t n) {  // of lower case, '\\' as '/'
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        uint8_t b = static_cast<uint8_t>(s[i]);
        if (b >= 'A' && b <= 'Z') b = static_cast<uint8_t>(b + 32);
        if (b == '\\') b = '/';
        c ^= b;
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

}  // namespace vfacefmt

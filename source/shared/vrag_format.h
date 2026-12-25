// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 maps/<name>.vrag: a map's dead bodies (prop_ragdoll) as they lie once they have dropped and come
// to rest. The game drops them as the map starts, with its physics; here the converter does it once
// (tools/l4d2conv/src/bodies.*), so every console has them the same and none spends time on it.
//
//   Header, Body[body_count], float[matrix_count][12] (3x4 row-major, a bone each: bone to world)
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace vragfmt {

constexpr char     kMagic[4] = {'V', 'R', 'A', 'G'};
constexpr uint32_t kVersion  = 1;
constexpr uint32_t kMaxFile  = 4u << 20;

struct Header {
    char     magic[4];
    uint32_t version;
    uint32_t body_count;
    uint32_t matrix_count;
};
struct Body {
    uint32_t entity;        // index in the map's entity lump
    uint32_t bone_count;    // of its model
    uint32_t first_matrix;
    float    mins[3];       // world box of its limbs
    float    maxs[3];
};

struct View {
    const Header* header = nullptr;
    const Body* bodies = nullptr;
    const float* matrices = nullptr;
};

// `data` 4-byte aligned. False if anything in it does not fit.
inline bool parse(const void* data, size_t size, View* v) {
    if (size < sizeof(Header)) return false;
    const Header* h = static_cast<const Header*>(data);
    if (memcmp(h->magic, kMagic, 4) != 0 || h->version != kVersion || h->body_count > 4096 || h->matrix_count > 65536) return false;
    if (size != sizeof(Header) + h->body_count * sizeof(Body) + h->matrix_count * 48u) return false;
    const Body* b = reinterpret_cast<const Body*>(h + 1);
    for (uint32_t i = 0; i < h->body_count; ++i)
        if (b[i].bone_count == 0 || b[i].bone_count > 256 || b[i].first_matrix > h->matrix_count || b[i].bone_count > h->matrix_count - b[i].first_matrix) return false;
    v->header = h;
    v->bodies = b;
    v->matrices = reinterpret_cast<const float*>(b + h->body_count);
    return true;
}

}  // namespace vragfmt

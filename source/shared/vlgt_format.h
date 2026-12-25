// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.50: model lighting, maps/<name>.vlgt beside the .vmap.
//
// [SDK] The engine lights models (characters, animated and physics props) from the map's own
// compiled lighting at the model's position: the leaf's ambient light samples
// (LUMP_LEAF_AMBIENT_LIGHTING(_HDR), a light cube of six colours per sample) plus the compiled
// world lights the model can see, which its light cache folds into that cube (a light adds to
// each cube face by the cosine between the face's axis and the light's direction).
//
// The converter does that folding once per sample (the light's falloff, cone, line of sight
// and the map's exposure all applied), so the runtime only looks up the leaf of a point in the
// .vmap's BSP tree, blends the leaf's samples by distance and weights the six colours by the
// squared normal ([SDK] the ambient cube's weighting).
//
// Layout: Header, then Leaf[leaf_count] (indexed like the .vmap's vis_leaves), then
// Sample[sample_count]. Colours are as the props' baked colours: gamma 2.2, half brightness
// (multiply by 2 when used).
#pragma once

#include <stdint.h>
#include <string.h>

namespace vlgtfmt {

constexpr char kMagic[4] = {'V', 'L', 'G', 'T'};
constexpr uint32_t kVersion = 2;  // v0.66.4: the second cube; version 1 is still read (its cube serves both)

struct Header {
    char magic[4];
    uint32_t version;
    uint32_t leaf_count;
    uint32_t sample_count;
};

struct Leaf {
    uint32_t first;  // into the samples
    uint32_t count;  // 0: no samples (the runtime keeps the last cube it had)
};

struct Sample {
    int16_t pos[3];      // world position, rounded
    uint8_t cube[6][3];  // +x -x +y -y +z -z, RGB
    // v0.66.4 [Bin] engine.dll 0x100d7c80, r_ambientboost: the cube of a model with
    // STUDIOHDR_FLAGS_AMBIENT_BOOST (the survivors and the special infected): raised where lamps swamp it.
    uint8_t boosted[6][3];
};
static_assert(sizeof(Sample) == 42, "Sample is 42 bytes");
constexpr uint32_t kSampleV1 = 24;  // without `boosted`

struct View {
    const Header* header = nullptr;
    const Leaf* leaves = nullptr;
    const uint8_t* samples = nullptr;
    uint32_t stride = sizeof(Sample);
    const Sample& sample(uint32_t i) const { return *reinterpret_cast<const Sample*>(samples + size_t(i) * stride); }
    bool has_boosted() const { return stride == sizeof(Sample); }
};

inline bool parse(const void* data, size_t size, View* v, const char** err) {
    static const char* dummy;
    if (!err) err = &dummy;
    *v = View();
    if (!data || size < sizeof(Header)) { *err = "file too small"; return false; }
    if (reinterpret_cast<uintptr_t>(data) % 4) { *err = "buffer not 4-byte aligned"; return false; }
    const Header* h = static_cast<const Header*>(data);
    if (memcmp(h->magic, kMagic, 4) != 0) { *err = "bad magic"; return false; }
    if (h->version != kVersion && h->version != 1) { *err = "unsupported version"; return false; }
    const uint32_t stride = h->version == 1 ? kSampleV1 : uint32_t(sizeof(Sample));
    const uint64_t need = sizeof(Header) + uint64_t(h->leaf_count) * sizeof(Leaf) + uint64_t(h->sample_count) * stride;
    if (need != size) { *err = "size mismatch"; return false; }
    const uint8_t* b = static_cast<const uint8_t*>(data);
    v->header = h;
    v->leaves = reinterpret_cast<const Leaf*>(b + sizeof(Header));
    v->samples = b + sizeof(Header) + h->leaf_count * sizeof(Leaf);
    v->stride = stride;
    for (uint32_t i = 0; i < h->leaf_count; ++i)
        if (uint64_t(v->leaves[i].first) + v->leaves[i].count > h->sample_count) { *err = "leaf samples out of range"; return false; }
    return true;
}

// The cube at point p for leaf `leaf`, blended over the leaf's samples by inverse squared
// distance ([Ours], as the converter's prop lighting), in shader units (linear in the stored
// bytes: byte / 255 * 2). False when the leaf has no samples.
inline bool cube_at(const View& v, int leaf, const float p[3], float out[6][3], bool boosted = false) {
    if (!v.header || leaf < 0 || uint32_t(leaf) >= v.header->leaf_count) return false;
    const Leaf& l = v.leaves[leaf];
    if (!l.count) return false;
    float acc[6][3] = {}, wsum = 0;
    for (uint32_t k = 0; k < l.count; ++k) {
        const Sample& s = v.sample(l.first + k);
        const uint8_t (*cube)[3] = boosted && v.has_boosted() ? s.boosted : s.cube;
        const float dx = s.pos[0] - p[0], dy = s.pos[1] - p[1], dz = s.pos[2] - p[2];
        const float w = 1.f / (dx * dx + dy * dy + dz * dz + 1.f);
        for (int f = 0; f < 6; ++f)
            for (int c = 0; c < 3; ++c) acc[f][c] += w * cube[f][c];
        wsum += w;
    }
    const float k = 2.f / (255.f * wsum);
    for (int f = 0; f < 6; ++f)
        for (int c = 0; c < 3; ++c) out[f][c] = acc[f][c] * k;
    return true;
}

}  // namespace vlgtfmt

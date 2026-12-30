// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 a model's body with fewer triangles, for what is seen of it only as an outline from some distance. [Ours] Of the
// vertices in one cube of `cell` units that the same bone moves most, the first stands for all; triangles with two equal
// corners fall away, and so does every second one of the same three corners. No new vertices: the model's own buffer serves.
#pragma once

#include <math.h>
#include <stdint.h>

#include <algorithm>
#include <vector>

#include "vchr_reader.h"

namespace vchrfmt {

// The meshes that are drawn of a body in its first form (sub-model 0 of each part), as one list of corners.
inline std::vector<uint16_t> vchr_shell(const VchrView& v, float cell) {
    std::vector<uint16_t> out;
    if (!v.header || !v.vertices || !v.indices || cell <= 0) return out;
    const VchrHeader& h = *v.header;
    struct Key {
        uint64_t cube;
        uint32_t vertex;
        bool operator<(const Key& o) const { return cube != o.cube ? cube < o.cube : vertex < o.vertex; }
    };
    std::vector<Key> keys(h.vertices.count);
    const auto part = [&](float x) { return static_cast<uint64_t>(static_cast<int64_t>(floorf(x / cell)) + 32768) & 0xffffu; };
    for (uint32_t i = 0; i < h.vertices.count; ++i) {
        const VchrVertex& q = v.vertices[i];
        int most = 0;
        for (int k = 1; k < 3; ++k)
            if (q.weight[k] > q.weight[most]) most = k;
        keys[i] = {part(q.pos[0]) << 48 | part(q.pos[1]) << 32 | part(q.pos[2]) << 16 | q.bone[most], i};
    }
    std::sort(keys.begin(), keys.end());
    std::vector<uint16_t> stands(h.vertices.count);
    for (size_t i = 0, first = 0; i < keys.size(); ++i) {
        if (keys[i].cube != keys[first].cube) first = i;
        stands[keys[i].vertex] = static_cast<uint16_t>(keys[first].vertex);
    }
    struct Tri {
        uint16_t a, b, c;
        bool operator<(const Tri& o) const { return a != o.a ? a < o.a : b != o.b ? b < o.b : c < o.c; }
        bool operator==(const Tri& o) const { return a == o.a && b == o.b && c == o.c; }
    };
    std::vector<Tri> tris;
    for (uint32_t m = 0; m < h.meshes.count; ++m) {
        const VchrMesh& me = v.meshes[m];
        if (me.material < h.materials.count && (v.materials[me.material].flags & VCHRM_NODRAW)) continue;
        if (mesh_body_part(me) >= 0 && mesh_submodel(me) != 0) continue;
        for (uint32_t k = 0; k + 2 < me.index_count; k += 3) {
            Tri t = {stands[v.indices[me.index_start + k]], stands[v.indices[me.index_start + k + 1]], stands[v.indices[me.index_start + k + 2]]};
            if (t.a == t.b || t.b == t.c || t.a == t.c) continue;
            while (t.a > t.b || t.a > t.c) t = {t.b, t.c, t.a};  // the smallest first, the way round kept
            tris.push_back(t);
        }
    }
    std::sort(tris.begin(), tris.end());
    tris.erase(std::unique(tris.begin(), tris.end()), tris.end());
    out.reserve(tris.size() * 3);
    for (const Tri& t : tris) out.insert(out.end(), {t.a, t.b, t.c});
    return out;
}

}  // namespace vchrfmt

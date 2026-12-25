// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Triangle reordering for the GPU's post-transform vertex reuse (task 14d). Same triangles, same
// winding, new order, so the picture is identical. It is a greedy pass after Tom Forsyth's
// published "Linear-Speed Vertex Cache Optimisation" (2006): each vertex is scored by its
// position in a simulated LRU cache and by how many of its triangles are still undrawn. Each
// step draws the best-scoring triangle that touches the cache. Our own implementation; header
// only, so both the converter and the Vita build can use it. [Ours]
#pragma once

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace vcache {

constexpr int kCacheSize = 32;

// Misses per triangle of a FIFO cache of `size` entries (size <= 64): a measure, not a model of
// any particular GPU.
inline float fifo_acmr(const uint16_t* idx, uint32_t count, int size) {
    if (count < 3) return 0.f;
    int q[64];
    int n = 0, head = 0;
    uint32_t miss = 0;
    for (uint32_t i = 0; i < count; ++i) {
        bool hit = false;
        for (int k = 0; k < n; ++k) hit = hit || q[k] == idx[i];
        if (hit) continue;
        ++miss;
        if (n < size) q[n++] = idx[i];
        else { q[head] = idx[i]; head = (head + 1) % size; }
    }
    return static_cast<float>(miss) / static_cast<float>(count / 3);
}

// Reorders `count` indices (whole triangles) from `in` into `out` (may not alias). Every index
// must be < vertex_count. Returns false (out untouched) if memory runs out.
inline bool optimize(const uint16_t* in, uint32_t count, uint32_t vertex_count, uint16_t* out) {
    const uint32_t ntri = count / 3;
    if (ntri == 0) return true;
    // Triangles of each vertex (compressed adjacency).
    uint32_t* start = static_cast<uint32_t*>(calloc(vertex_count + 1, sizeof(uint32_t)));
    uint32_t* adj = static_cast<uint32_t*>(malloc(sizeof(uint32_t) * ntri * 3));
    uint32_t* fill = static_cast<uint32_t*>(calloc(vertex_count, sizeof(uint32_t)));
    int* remaining = static_cast<int*>(calloc(vertex_count, sizeof(int)));
    int* cache_pos = static_cast<int*>(malloc(sizeof(int) * vertex_count));
    float* vscore = static_cast<float*>(malloc(sizeof(float) * vertex_count));
    float* tscore = static_cast<float*>(malloc(sizeof(float) * ntri));
    uint8_t* done = static_cast<uint8_t*>(calloc(ntri, 1));
    bool ok = start && adj && fill && remaining && cache_pos && vscore && tscore && done;
    if (ok) {
        for (uint32_t i = 0; i < ntri * 3; ++i) ++remaining[in[i]];
        for (uint32_t v = 0; v < vertex_count; ++v) start[v + 1] = start[v] + static_cast<uint32_t>(remaining[v]);
        for (uint32_t t = 0; t < ntri; ++t)
            for (int k = 0; k < 3; ++k) {
                const uint32_t v = in[3 * t + k];
                adj[start[v] + fill[v]++] = t;
            }
        auto score = [&](uint32_t v) -> float {
            if (remaining[v] == 0) return -1.f;
            float s = 0.f;
            const int p = cache_pos[v];
            if (p >= 0) s = p < 3 ? 0.75f : powf(1.f - static_cast<float>(p - 3) / static_cast<float>(kCacheSize - 3), 1.5f);
            return s + 2.f / sqrtf(static_cast<float>(remaining[v]));
        };
        for (uint32_t v = 0; v < vertex_count; ++v) {
            cache_pos[v] = -1;
            vscore[v] = score(v);
        }
        for (uint32_t t = 0; t < ntri; ++t) tscore[t] = vscore[in[3 * t]] + vscore[in[3 * t + 1]] + vscore[in[3 * t + 2]];

        int cache[kCacheSize + 3];
        int cache_n = 0;
        uint32_t scan = 0;  // lowest triangle that may still be undrawn (fallback search)
        for (uint32_t n = 0; n < ntri; ++n) {
            int best = -1;
            float best_score = -1e30f;
            for (int c = 0; c < cache_n; ++c) {
                const uint32_t v = static_cast<uint32_t>(cache[c]);
                for (uint32_t a = start[v]; a < start[v + 1]; ++a) {
                    const uint32_t t = adj[a];
                    if (!done[t] && tscore[t] > best_score) { best_score = tscore[t]; best = static_cast<int>(t); }
                }
            }
            if (best < 0) {  // nothing in the cache: the best undrawn triangle anywhere
                while (scan < ntri && done[scan]) ++scan;
                for (uint32_t t = scan; t < ntri; ++t)
                    if (!done[t] && tscore[t] > best_score) { best_score = tscore[t]; best = static_cast<int>(t); }
            }
            const uint32_t bt = static_cast<uint32_t>(best);
            done[bt] = 1;
            memcpy(out + 3 * n, in + 3 * bt, 3 * sizeof(uint16_t));
            // New cache: the triangle's vertices first, then the old entries in order.
            int nc[kCacheSize + 3];
            int nn = 0;
            for (int k = 0; k < 3; ++k) {
                const int v = in[3 * bt + k];
                --remaining[v];
                bool dup = false;
                for (int j = 0; j < nn; ++j) dup = dup || nc[j] == v;
                if (!dup) nc[nn++] = v;
            }
            for (int c = 0; c < cache_n; ++c) {
                bool dup = false;
                for (int j = 0; j < nn; ++j) dup = dup || nc[j] == cache[c];
                if (!dup) nc[nn++] = cache[c];
            }
            // Entries pushed out leave the cache; everything touched is rescored.
            for (int j = 0; j < nn; ++j) cache_pos[nc[j]] = j < kCacheSize ? j : -1;
            for (int j = 0; j < nn; ++j) {
                const uint32_t v = static_cast<uint32_t>(nc[j]);
                vscore[v] = score(v);
            }
            for (int j = 0; j < nn; ++j) {
                const uint32_t v = static_cast<uint32_t>(nc[j]);
                for (uint32_t a = start[v]; a < start[v + 1]; ++a) {
                    const uint32_t t = adj[a];
                    if (!done[t]) tscore[t] = vscore[in[3 * t]] + vscore[in[3 * t + 1]] + vscore[in[3 * t + 2]];
                }
            }
            cache_n = nn < kCacheSize ? nn : kCacheSize;
            memcpy(cache, nc, sizeof(int) * static_cast<size_t>(cache_n));
        }
    }
    free(start);
    free(adj);
    free(fill);
    free(remaining);
    free(cache_pos);
    free(vscore);
    free(tscore);
    free(done);
    return ok;
}

}  // namespace vcache

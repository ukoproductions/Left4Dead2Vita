// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.49: the plan for reading a .vmap without its GPU-only sections (see parse_vmap's
// gpu_streamed). The runtime reads the kept byte ranges back to back into one buffer, writes
// the rewritten header over its start, and streams the GPU sections from their file offsets.
#pragma once

#include <stdint.h>

#include "vmap_reader.h"

namespace vmapfmt {

struct CompactPlan {
    int spans = 0;
    uint32_t span_a[5] = {}, span_b[5] = {};  // removed byte ranges [a, b), by offset
    uint32_t gpu_off[5] = {};                 // the GPU sections' file offsets (gpu_sections order)
    uint32_t size = 0;                        // the compact buffer's bytes
    VmapHeader header{};                      // with the kept offsets moved up, the GPU ones 0
};

// False when a GPU section does not fit before the next section (a bad file).
inline bool plan_compact(const VmapHeader& in, CompactPlan* p) {
    *p = CompactPlan();
    p->header = in;
    VmapHeader& h = p->header;
    Section* all[32];
    Section* gpu[5];
    uint32_t esz[5];
    const int n = all_sections(&h, all);
    gpu_sections(&h, gpu);
    gpu_section_sizes(esz, in.version);
    for (int g = 0; g < 5; ++g) {
        p->gpu_off[g] = gpu[g]->offset;
        if (!gpu[g]->count) continue;
        // The span runs to the next section's start (keeping the 16-byte section alignment).
        uint32_t end = h.file_size;
        for (int i = 0; i < n; ++i)
            if (all[i]->count && all[i]->offset > gpu[g]->offset && all[i]->offset < end) end = all[i]->offset;
        if (gpu[g]->offset < sizeof(VmapHeader) || uint64_t(gpu[g]->offset) + uint64_t(gpu[g]->count) * esz[g] > end) return false;
        p->span_a[p->spans] = gpu[g]->offset;
        p->span_b[p->spans] = end;
        ++p->spans;
    }
    for (int i = 0; i < p->spans; ++i)
        for (int j = i + 1; j < p->spans; ++j)
            if (p->span_a[j] < p->span_a[i]) {
                uint32_t t = p->span_a[i]; p->span_a[i] = p->span_a[j]; p->span_a[j] = t;
                t = p->span_b[i]; p->span_b[i] = p->span_b[j]; p->span_b[j] = t;
            }
    uint32_t removed = 0;
    for (int i = 0; i < p->spans; ++i) removed += p->span_b[i] - p->span_a[i];
    p->size = h.file_size - removed;
    for (int i = 0; i < n; ++i) {
        bool streamed = false;
        for (int g = 0; g < 5; ++g) streamed = streamed || all[i] == gpu[g];
        if (streamed) {
            all[i]->offset = 0;
            continue;
        }
        if (!all[i]->count) continue;
        uint32_t before = 0;
        for (int k = 0; k < p->spans; ++k)
            if (p->span_b[k] <= all[i]->offset) before += p->span_b[k] - p->span_a[k];
        all[i]->offset -= before;
    }
    return true;
}

// The kept ranges in file order: calls copy(file_offset, bytes) for each, in order; their
// concatenation is the compact buffer (whose first bytes the caller then overwrites with
// plan.header).
template <class F>
inline bool for_each_kept(const CompactPlan& p, uint32_t file_size, F copy) {
    uint32_t src = 0;
    for (int i = 0; i <= p.spans; ++i) {
        const uint32_t to = i < p.spans ? p.span_a[i] : file_size;
        if (to > src && !copy(src, to - src)) return false;
        if (i < p.spans) src = p.span_b[i];
    }
    return true;
}

}  // namespace vmapfmt

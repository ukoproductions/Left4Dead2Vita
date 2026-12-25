// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Zero-copy validating readers for .vmap / .vtex buffers. Header-only, no allocation,
// no STL, no exceptions: used by the Vita viewer and by host round-trip tests.
//
// The caller owns the buffer; views point into it. The buffer must be 4-byte aligned
// (malloc / memalign / std::vector<uint8_t> all qualify).
#pragma once

#include <string.h>

#include "vmap_format.h"

namespace vmapfmt {

struct VmapView {
    const VmapHeader* header = nullptr;
    const Vertex* vertices = nullptr;
    const uint16_t* indices = nullptr;
    const Draw* draws = nullptr;
    const Chunk* chunks = nullptr;
    const Material* materials = nullptr;
    const TextureRef* textures = nullptr;
    const CollisionBrush* coll_brushes = nullptr;
    const Plane* coll_planes = nullptr;
    const uint32_t* ladder_sides = nullptr;  // v0.66.0
    const char* strings = nullptr;
    uint32_t strings_size = 0;
    // v8 visibility (all null when the map has none)
    const VisNode* vis_nodes = nullptr;
    const int16_t* vis_leaves = nullptr;
    const uint8_t* pvs = nullptr;
    const uint16_t* chunk_clusters = nullptr;
    // v9 instanced props (null when the map has none)
    const PropVertex* prop_vertices = nullptr;
    const uint16_t* prop_indices = nullptr;
    const Draw* prop_draws = nullptr;
    const PropModel* prop_models = nullptr;
    const PropInstance* prop_instances = nullptr;
    const uint8_t* prop_colors = nullptr;  // 4 bytes per entry
    // v10 map scripting (null / 0 when the map has none)
    const char* entities = nullptr;  // entity lump text, NUL-terminated
    uint32_t entities_size = 0;      // bytes including the NUL
    const BrushModel* brush_models = nullptr;
    const PropBreak* prop_breaks = nullptr;  // v11

    // Returns "" for invalid offsets (validated at parse time for all stored offsets).
    const char* str(uint32_t off) const { return off < strings_size ? strings + off : ""; }
};

struct VtexView {
    const VtexHeader* header = nullptr;
    const uint8_t* data = nullptr;  // mip 0
    // Offset (from data) and size of mip `level`, or false if out of range.
    bool mip(uint32_t level, uint32_t* offset, uint32_t* size, uint32_t* w, uint32_t* h) const {
        if (!header || level >= header->mip_count) return false;
        uint32_t off = 0, mw = header->width, mh = header->height;
        for (uint32_t l = 0; l < level; ++l) {
            off += tex_mip_size(header->format, mw, mh);
            mw = mw > 1 ? mw / 2 : 1;
            mh = mh > 1 ? mh / 2 : 1;
        }
        *offset = off;
        *size = tex_mip_size(header->format, mw, mh);
        *w = mw;
        *h = mh;
        return true;
    }
};

namespace detail {

template <class T>
inline bool section(const uint8_t* base, size_t size, const Section& s, const T** out, const char** err,
                    const char* what) {
    if (s.count == 0) { *out = nullptr; return true; }
    const uint64_t bytes = uint64_t(s.count) * sizeof(T);
    if (s.offset % 4 != 0 || uint64_t(s.offset) + bytes > size) {
        *err = what;
        return false;
    }
    *out = reinterpret_cast<const T*>(base + s.offset);
    return true;
}

inline bool str_ok(uint32_t off, uint32_t size, const char* s) {
    if (off >= size) return false;
    return memchr(s + off, 0, size - off) != nullptr;
}

}  // namespace detail

// Validates every section bound and every cross-reference (material/texture indices,
// string offsets, draw ranges, chunk-relative indices, plane ranges). On failure returns
// false and sets *err to a static message.
// v0.49 `gpu_streamed`: the buffer holds the file without its GPU-only sections (vertices,
// indices, prop_vertices, prop_indices, prop_colors: offsets 0, counts kept), which the
// loader streams to the GPU from the file; their pointers stay null, the checks that read
// them are left to that loader, and file_size is the original file's.
inline bool parse_vmap(const void* data, size_t size, VmapView* v, const char** err, bool gpu_streamed = false) {
    static const char* dummy;
    if (!err) err = &dummy;
    *v = VmapView();
    const uint8_t* base = static_cast<const uint8_t*>(data);
    if (!data || size < sizeof(VmapHeader)) { *err = "file too small"; return false; }
    if (reinterpret_cast<uintptr_t>(data) % 4 != 0) { *err = "buffer not 4-byte aligned"; return false; }
    const VmapHeader* h = static_cast<const VmapHeader*>(data);
    if (memcmp(h->magic, kVmapMagic, 4) != 0) { *err = "bad magic"; return false; }
    if (h->version < kVmapOldestVersion || h->version > kVmapVersion) { *err = "unsupported version"; return false; }
    if (!gpu_streamed && h->file_size != size) { *err = "file_size mismatch"; return false; }
    v->header = h;
    using namespace detail;
    if (!gpu_streamed && !section(base, size, h->vertices, &v->vertices, err, "vertices out of range")) return false;
    if (!gpu_streamed && !section(base, size, h->indices, &v->indices, err, "indices out of range")) return false;
    if (!section(base, size, h->draws, &v->draws, err, "draws out of range")) return false;
    if (!section(base, size, h->chunks, &v->chunks, err, "chunks out of range")) return false;
    if (!section(base, size, h->materials, &v->materials, err, "materials out of range")) return false;
    if (!section(base, size, h->textures, &v->textures, err, "textures out of range")) return false;
    if (!section(base, size, h->coll_brushes, &v->coll_brushes, err, "collision brushes out of range")) return false;
    if (!section(base, size, h->coll_planes, &v->coll_planes, err, "collision planes out of range")) return false;
    if (h->flags & VMAP_LADDER_SIDES) {  // v0.66.0
        if (!section(base, size, h->ladder_sides, &v->ladder_sides, err, "ladder sides out of range")) return false;
        for (uint32_t i = 0; i < h->ladder_sides.count; ++i)
            if (v->ladder_sides[i] >= h->coll_planes.count) { *err = "ladder side out of range"; return false; }
    }
    const char* strings = nullptr;
    if (h->strings.count) {
        if (uint64_t(h->strings.offset) + h->strings.count > size) { *err = "strings out of range"; return false; }
        strings = reinterpret_cast<const char*>(base + h->strings.offset);
        if (strings[h->strings.count - 1] != 0) { *err = "string table not terminated"; return false; }
    }
    v->strings = strings;
    v->strings_size = h->strings.count;

    if (h->source_name != kNone && !str_ok(h->source_name, v->strings_size, strings)) { *err = "bad source name"; return false; }
    if (h->sky_texture != kNone && (h->sky_texture > h->textures.count || h->textures.count - h->sky_texture < kSkyFaces)) {
        *err = "sky textures out of range";
        return false;
    }
    for (uint32_t i = 0; i < h->textures.count; ++i)
        if (!str_ok(v->textures[i].name, v->strings_size, strings)) { *err = "bad texture name"; return false; }
    for (uint32_t i = 0; i < h->materials.count; ++i) {
        const Material& m = v->materials[i];
        if (!str_ok(m.name, v->strings_size, strings)) { *err = "bad material name"; return false; }
        if (m.texture != kNone && m.texture >= h->textures.count) { *err = "material texture index out of range"; return false; }
        if (m.texture2 != kNone && m.texture2 >= h->textures.count) { *err = "material texture2 index out of range"; return false; }
    }
    for (uint32_t i = 0; i < h->draws.count; ++i) {
        const Draw& d = v->draws[i];
        if (d.material >= h->materials.count) { *err = "draw material out of range"; return false; }
        if (d.lightmap != kNone && d.lightmap != kVertexColor && d.lightmap >= h->textures.count) {
            *err = "draw lightmap out of range";
            return false;
        }
        if (d.index_count % 3 != 0) { *err = "draw index count not a multiple of 3"; return false; }
        if (uint64_t(d.first_index) + d.index_count > h->indices.count) { *err = "draw indices out of range"; return false; }
    }
    if (!section(base, size, h->prop_breaks, &v->prop_breaks, err, "prop breaks out of range")) return false;
    for (uint32_t i = 0; i < h->prop_breaks.count; ++i) {
        const PropBreak& b = v->prop_breaks[i];
        if (b.parent >= h->prop_instances.count || b.piece >= h->prop_instances.count) { *err = "prop break out of range"; return false; }
        if (b.break_sound[sizeof b.break_sound - 1] != 0) { *err = "prop break sound not terminated"; return false; }
    }
    for (uint32_t c = 0; c < h->chunks.count; ++c) {
        const Chunk& ch = v->chunks[c];
        if (uint64_t(ch.first_vertex) + ch.vertex_count > h->vertices.count || ch.vertex_count > 65536) {
            *err = "chunk vertices out of range";
            return false;
        }
        if (uint64_t(ch.first_draw) + ch.draw_count > h->draws.count) { *err = "chunk draws out of range"; return false; }
        for (uint32_t k = 0; k < ch.draw_count && v->indices; ++k) {
            const Draw& d = v->draws[ch.first_draw + k];
            for (uint32_t i = 0; i < d.index_count; ++i)
                if (v->indices[d.first_index + i] >= ch.vertex_count) { *err = "index outside its chunk"; return false; }
        }
    }
    for (uint32_t i = 0; i < h->coll_brushes.count; ++i) {
        const CollisionBrush& b = v->coll_brushes[i];
        if (b.plane_count < 4 || uint64_t(b.first_plane) + b.plane_count > h->coll_planes.count) {
            *err = "collision brush planes out of range";
            return false;
        }
    }
    // ---- visibility (v8) ----
    if (!section(base, size, h->vis_nodes, &v->vis_nodes, err, "vis nodes out of range")) return false;
    if (h->vis_leaves.count) {  // int16 elements: 2-byte aligned is enough
        if (h->vis_leaves.offset % 2 || uint64_t(h->vis_leaves.offset) + uint64_t(h->vis_leaves.count) * 2 > size) {
            *err = "vis leaves out of range";
            return false;
        }
        v->vis_leaves = reinterpret_cast<const int16_t*>(base + h->vis_leaves.offset);
    }
    if (h->pvs.count) {
        if (uint64_t(h->pvs.offset) + h->pvs.count > size) { *err = "pvs out of range"; return false; }
        v->pvs = base + h->pvs.offset;
    }
    if (h->chunk_clusters.count) {
        if (h->chunk_clusters.offset % 2 || uint64_t(h->chunk_clusters.offset) + uint64_t(h->chunk_clusters.count) * 2 > size) {
            *err = "chunk clusters out of range";
            return false;
        }
        v->chunk_clusters = reinterpret_cast<const uint16_t*>(base + h->chunk_clusters.offset);
    }
    const bool has_vis = h->vis_nodes.count != 0;
    if (has_vis) {
        if (!h->vis_leaves.count || h->pvs.count < 4 || h->cluster_count == 0) { *err = "incomplete visibility"; return false; }
        int32_t nc;
        memcpy(&nc, v->pvs, 4);
        if (nc < 0 || uint32_t(nc) != h->cluster_count || 4 + uint64_t(h->cluster_count) * 8 > h->pvs.count) {
            *err = "pvs cluster count mismatch";
            return false;
        }
        for (uint32_t c = 0; c < h->cluster_count; ++c) {
            int32_t off;
            memcpy(&off, v->pvs + 4 + c * 8, 4);
            if (off < 0 || uint32_t(off) >= h->pvs.count) { *err = "pvs row out of range"; return false; }
        }
        auto child_ok = [&](int32_t c) {
            return c >= 0 ? uint32_t(c) < h->vis_nodes.count : uint64_t(-(int64_t)c - 1) < h->vis_leaves.count;
        };
        if (!child_ok(h->vis_root)) { *err = "vis root out of range"; return false; }
        for (uint32_t i = 0; i < h->vis_nodes.count; ++i)
            if (!child_ok(v->vis_nodes[i].child[0]) || !child_ok(v->vis_nodes[i].child[1])) { *err = "vis node child out of range"; return false; }
        for (uint32_t i = 0; i < h->vis_leaves.count; ++i)
            if (v->vis_leaves[i] >= int32_t(h->cluster_count)) { *err = "leaf cluster out of range"; return false; }
        for (uint32_t i = 0; i < h->chunk_clusters.count; ++i)
            if (v->chunk_clusters[i] >= h->cluster_count) { *err = "chunk cluster out of range"; return false; }
    }
    // ---- instanced props (v9) ----
    if (!gpu_streamed && h->prop_vertices.count) {  // v12: the size depends on the version
        const uint64_t bytes = uint64_t(h->prop_vertices.count) * prop_vertex_size(h->version);
        if (h->prop_vertices.offset % 4 != 0 || uint64_t(h->prop_vertices.offset) + bytes > size) {
            *err = "prop vertices out of range";
            return false;
        }
        v->prop_vertices = reinterpret_cast<const PropVertex*>(base + h->prop_vertices.offset);  // read with prop_vertex_size
    }
    if (h->prop_indices.count && !gpu_streamed) {
        if (h->prop_indices.offset % 2 || uint64_t(h->prop_indices.offset) + uint64_t(h->prop_indices.count) * 2 > size) {
            *err = "prop indices out of range";
            return false;
        }
        v->prop_indices = reinterpret_cast<const uint16_t*>(base + h->prop_indices.offset);
    }
    if (!section(base, size, h->prop_draws, &v->prop_draws, err, "prop draws out of range")) return false;
    if (!section(base, size, h->prop_models, &v->prop_models, err, "prop models out of range")) return false;
    if (!section(base, size, h->prop_instances, &v->prop_instances, err, "prop instances out of range")) return false;
    if (h->prop_colors.count && !gpu_streamed) {
        if (uint64_t(h->prop_colors.offset) + uint64_t(h->prop_colors.count) * 4 > size) { *err = "prop colours out of range"; return false; }
        v->prop_colors = base + h->prop_colors.offset;
    }
    for (uint32_t i = 0; i < h->prop_draws.count; ++i) {
        const Draw& d = v->prop_draws[i];
        if (d.material >= h->materials.count) { *err = "prop draw material out of range"; return false; }
        if (d.lightmap != kVertexColor) { *err = "prop draw not vertex-coloured"; return false; }
        if (d.index_count % 3 != 0 || uint64_t(d.first_index) + d.index_count > h->prop_indices.count) {
            *err = "prop draw indices out of range";
            return false;
        }
    }
    for (uint32_t m = 0; m < h->prop_models.count; ++m) {
        const PropModel& pm = v->prop_models[m];
        if (uint64_t(pm.first_vertex) + pm.vertex_count > h->prop_vertices.count || pm.vertex_count > 65536) {
            *err = "prop model vertices out of range";
            return false;
        }
        if (uint64_t(pm.first_draw) + pm.draw_count > h->prop_draws.count) { *err = "prop model draws out of range"; return false; }
        for (uint32_t k = 0; k < pm.draw_count && v->prop_indices; ++k) {
            const Draw& d = v->prop_draws[pm.first_draw + k];
            for (uint32_t i = 0; i < d.index_count; ++i)
                if (v->prop_indices[d.first_index + i] >= pm.vertex_count) { *err = "prop index outside its model"; return false; }
        }
    }
    for (uint32_t i = 0; i < h->prop_instances.count; ++i) {
        const PropInstance& pi = v->prop_instances[i];
        if (pi.model >= h->prop_models.count) { *err = "prop instance model out of range"; return false; }
        if (uint64_t(pi.first_color) + v->prop_models[pi.model].vertex_count > h->prop_colors.count) {
            *err = "prop instance colours out of range";
            return false;
        }
        if (pi.cluster_count && (!has_vis || uint64_t(pi.first_cluster) + pi.cluster_count > h->chunk_clusters.count)) {
            *err = "prop instance cluster list out of range";
            return false;
        }
    }
    if (h->entities.count) {
        if (uint64_t(h->entities.offset) + h->entities.count > size) { *err = "entities out of range"; return false; }
        v->entities = reinterpret_cast<const char*>(base + h->entities.offset);
        if (v->entities[h->entities.count - 1] != 0) { *err = "entities not terminated"; return false; }
        v->entities_size = h->entities.count;
    }
    if (!section(base, size, h->brush_models, &v->brush_models, err, "brush models out of range")) return false;
    for (uint32_t i = 0; i < h->brush_models.count; ++i) {
        const BrushModel& b = v->brush_models[i];
        if (uint64_t(b.first_chunk) + b.chunk_count > h->chunks.count) { *err = "brush model chunks out of range"; return false; }
        if (uint64_t(b.first_brush) + b.brush_count > h->coll_brushes.count) { *err = "brush model brushes out of range"; return false; }
    }
    for (uint32_t c = 0; c < h->chunks.count; ++c) {
        const Chunk& ch = v->chunks[c];
        if (ch.cluster_count && (!has_vis || uint64_t(ch.first_cluster) + ch.cluster_count > h->chunk_clusters.count)) {
            *err = "chunk cluster list out of range";
            return false;
        }
    }
    return true;
}

// v0.49: the GPU-only sections, in the header order the loader streams them (see parse_vmap).
inline void gpu_sections(VmapHeader* h, Section** out5) {
    out5[0] = &h->vertices;
    out5[1] = &h->indices;
    out5[2] = &h->prop_vertices;
    out5[3] = &h->prop_indices;
    out5[4] = &h->prop_colors;
}
inline void gpu_section_sizes(uint32_t out5[5], uint32_t version = kVmapVersion) {
    out5[0] = sizeof(Vertex);
    out5[1] = sizeof(uint16_t);
    out5[2] = prop_vertex_size(version);
    out5[3] = sizeof(uint16_t);
    out5[4] = 4;
}
// Every section of the header, for offset rewriting. v0.66.3 ladder_sides was left out before: every map
// with such a side was refused by the game (15 of the 62), so the count is checked against the header.
inline int all_sections(VmapHeader* h, Section** out) {
    Section* l[] = {&h->vertices, &h->indices, &h->draws, &h->chunks, &h->materials, &h->textures, &h->coll_brushes,
                    &h->coll_planes, &h->strings, &h->ladder_sides, &h->vis_nodes, &h->vis_leaves, &h->pvs, &h->chunk_clusters,
                    &h->prop_vertices, &h->prop_indices, &h->prop_draws, &h->prop_models, &h->prop_instances,
                    &h->prop_colors, &h->entities, &h->brush_models, &h->prop_breaks};
    const int n = static_cast<int>(sizeof l / sizeof l[0]);
    // What is no section: magic to spawn_yaw_deg, source_name, sky_texture, fog, vis_root, cluster_count.
    static_assert(sizeof(VmapHeader) == sizeof l / sizeof l[0] * sizeof(Section) + 56 + 8 + sizeof(Fog) + 8, "a section is missing here");
    for (int i = 0; i < n; ++i) out[i] = l[i];
    return n;
}

// ---- visibility queries over a parsed .vmap (v8) ----

// The leaf holding point p, or -1 (no visibility). Walks at most vis_nodes.count + 1 steps,
// so a cyclic tree cannot hang.
inline int vis_find_leaf(const VmapView& v, const float p[3]) {
    if (!v.vis_nodes) return -1;
    int32_t node = v.header->vis_root;
    for (uint32_t guard = 0; node >= 0 && guard <= v.header->vis_nodes.count; ++guard) {
        const VisNode& n = v.vis_nodes[node];
        const float d = n.n[0] * p[0] + n.n[1] * p[1] + n.n[2] * p[2] - n.d;
        node = n.child[d >= 0.f ? 0 : 1];
    }
    return node < 0 ? int(-(int64_t)node - 1) : -1;
}

// The cluster of point p, or -1 (no visibility, or p in solid / outside the world).
inline int vis_cluster(const VmapView& v, const float p[3]) {
    const int leaf = vis_find_leaf(v, p);
    return leaf >= 0 ? v.vis_leaves[leaf] : -1;
}

// Decompresses cluster c's PVS row into `bits` ((cluster_count + 7) / 8 bytes, bit k set =
// cluster k visible). False (bits untouched) if c is not a cluster. [SDK] the zero-run
// encoding of public/bspfile.h: a zero byte is followed by the number of zero bytes it stands for.
inline bool vis_pvs_row(const VmapView& v, int c, uint8_t* bits) {
    if (!v.pvs || c < 0 || uint32_t(c) >= v.header->cluster_count) return false;
    const uint32_t row = (v.header->cluster_count + 7) / 8, size = v.header->pvs.count;
    int32_t off;
    memcpy(&off, v.pvs + 4 + uint32_t(c) * 8, 4);
    uint32_t p = uint32_t(off), k = 0;
    while (k < row && p < size) {
        const uint8_t b = v.pvs[p++];
        if (b) { bits[k++] = b; continue; }
        if (p >= size) break;
        uint32_t run = v.pvs[p++];
        while (run-- && k < row) bits[k++] = 0;
    }
    while (k < row) bits[k++] = 0;
    return true;
}

// v0.66.6 Is cluster `to` in the PAS of cluster `from` (what could be heard there)? [SDK] the second offset of each
// cluster. True when either is no cluster or the map has none.
inline bool vis_heard(const VmapView& v, int from, int to) {
    if (!v.pvs || !v.vis_nodes || from < 0 || to < 0 || uint32_t(from) >= v.header->cluster_count || uint32_t(to) >= v.header->cluster_count) return true;
    const uint32_t size = v.header->pvs.count, want = uint32_t(to) >> 3;
    int32_t off;
    if (8u + uint32_t(from) * 8 + 4 > size) return true;
    memcpy(&off, v.pvs + 8 + uint32_t(from) * 8, 4);
    for (uint32_t p = uint32_t(off), k = 0; p < size;) {
        const uint8_t b = v.pvs[p++];
        if (b) {
            if (k++ == want) return (b >> (to & 7)) & 1;
            continue;
        }
        if (p >= size) break;
        k += v.pvs[p++];
        if (want < k) return false;
    }
    return true;
}

// True if the box [mn, mx] touches a leaf whose cluster is set in the PVS row `bits`
// (nullptr = everything visible). [SDK] an entity is in the PVS when any leaf its bounds touch
// is: the tree is walked down both sides of every plane the box straddles. Leaves in solid
// (cluster -1) do not count; a box touching only those counts as visible.
inline bool vis_box_visible(const VmapView& v, const float mn[3], const float mx[3], const uint8_t* bits) {
    if (!bits || !v.vis_nodes) return true;
    int32_t stack[64];
    int sp = 0;
    stack[sp++] = v.header->vis_root;
    bool any_leaf = false;
    uint32_t guard = 0;
    while (sp > 0 && guard++ <= v.header->vis_nodes.count * 2 + 64) {
        const int32_t node = stack[--sp];
        if (node < 0) {
            const int c = v.vis_leaves[-(int64_t)node - 1];
            if (c < 0) continue;
            any_leaf = true;
            if (bits[c >> 3] & (1u << (c & 7))) return true;
            continue;
        }
        const VisNode& n = v.vis_nodes[node];
        // The box's extreme points along the plane normal.
        float lo = -n.d, hi = -n.d;
        for (int k = 0; k < 3; ++k) {
            const float a = n.n[k] * mn[k], b = n.n[k] * mx[k];
            lo += a < b ? a : b;
            hi += a < b ? b : a;
        }
        if (hi >= 0.f && sp < 64) stack[sp++] = n.child[0];
        if (lo < 0.f && sp < 64) stack[sp++] = n.child[1];
    }
    return !any_leaf;
}

// True if any of the clusters chunk_clusters[first .. first + count) is set in the PVS row
// `bits` (nullptr = everything visible; count 0 = always drawn).
inline bool vis_clusters_visible(const VmapView& v, uint32_t first, uint32_t count, const uint8_t* bits) {
    if (!bits || count == 0) return true;
    const uint16_t* cl = v.chunk_clusters + first;
    for (uint32_t i = 0; i < count; ++i)
        if (bits[cl[i] >> 3] & (1u << (cl[i] & 7))) return true;
    return false;
}
inline bool vis_chunk_visible(const VmapView& v, const Chunk& c, const uint8_t* bits) {
    return vis_clusters_visible(v, c.first_cluster, c.cluster_count, bits);
}

inline bool parse_vtex(const void* data, size_t size, VtexView* v, const char** err) {
    static const char* dummy;
    if (!err) err = &dummy;
    *v = VtexView();
    if (!data || size < sizeof(VtexHeader)) { *err = "file too small"; return false; }
    if (reinterpret_cast<uintptr_t>(data) % 4 != 0) { *err = "buffer not 4-byte aligned"; return false; }
    const VtexHeader* h = static_cast<const VtexHeader*>(data);
    if (memcmp(h->magic, kVtexMagic, 4) != 0) { *err = "bad magic"; return false; }
    if (h->version != kVtexVersion) { *err = "unsupported version"; return false; }
    if (h->file_size != size) { *err = "file_size mismatch"; return false; }
    if (tex_mip_size(h->format, 1, 1) == 0) { *err = "unknown texture format"; return false; }
    if (h->width == 0 || h->height == 0 || h->mip_count == 0 || h->mip_count > 16) { *err = "bad dimensions"; return false; }
    uint32_t total = 0, w = h->width, hh = h->height;
    for (uint32_t l = 0; l < h->mip_count; ++l) {
        total += tex_mip_size(h->format, w, hh);
        w = w > 1 ? w / 2 : 1;
        hh = hh > 1 ? hh / 2 : 1;
    }
    if (total != h->data_size) { *err = "data_size does not match mip chain"; return false; }
    if (uint64_t(h->data_offset) + h->data_size > size || h->data_offset % 4 != 0) { *err = "data out of range"; return false; }
    v->header = h;
    v->data = static_cast<const uint8_t*>(data) + h->data_offset;
    return true;
}

}  // namespace vmapfmt

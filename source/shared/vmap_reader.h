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
    const char* strings = nullptr;
    uint32_t strings_size = 0;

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
inline bool parse_vmap(const void* data, size_t size, VmapView* v, const char** err) {
    static const char* dummy;
    if (!err) err = &dummy;
    *v = VmapView();
    const uint8_t* base = static_cast<const uint8_t*>(data);
    if (!data || size < sizeof(VmapHeader)) { *err = "file too small"; return false; }
    if (reinterpret_cast<uintptr_t>(data) % 4 != 0) { *err = "buffer not 4-byte aligned"; return false; }
    const VmapHeader* h = static_cast<const VmapHeader*>(data);
    if (memcmp(h->magic, kVmapMagic, 4) != 0) { *err = "bad magic"; return false; }
    if (h->version != kVmapVersion) { *err = "unsupported version"; return false; }
    if (h->file_size != size) { *err = "file_size mismatch"; return false; }
    v->header = h;
    using namespace detail;
    if (!section(base, size, h->vertices, &v->vertices, err, "vertices out of range")) return false;
    if (!section(base, size, h->indices, &v->indices, err, "indices out of range")) return false;
    if (!section(base, size, h->draws, &v->draws, err, "draws out of range")) return false;
    if (!section(base, size, h->chunks, &v->chunks, err, "chunks out of range")) return false;
    if (!section(base, size, h->materials, &v->materials, err, "materials out of range")) return false;
    if (!section(base, size, h->textures, &v->textures, err, "textures out of range")) return false;
    if (!section(base, size, h->coll_brushes, &v->coll_brushes, err, "collision brushes out of range")) return false;
    if (!section(base, size, h->coll_planes, &v->coll_planes, err, "collision planes out of range")) return false;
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
    for (uint32_t c = 0; c < h->chunks.count; ++c) {
        const Chunk& ch = v->chunks[c];
        if (uint64_t(ch.first_vertex) + ch.vertex_count > h->vertices.count || ch.vertex_count > 65536) {
            *err = "chunk vertices out of range";
            return false;
        }
        if (uint64_t(ch.first_draw) + ch.draw_count > h->draws.count) { *err = "chunk draws out of range"; return false; }
        for (uint32_t k = 0; k < ch.draw_count; ++k) {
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
    return true;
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

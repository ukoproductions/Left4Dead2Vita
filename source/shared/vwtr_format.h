// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// .vwtr (v0.65.0): a map's water surfaces, maps/<name>.vwtr beside its .vmap.
//
// [Data] the materials with shader "Water" (their VMT settings), one Body per material and
// surface height; the sky's six sides as a cube for the reflection; and per body a map across the
// water: the light on it (the BSP's lightmap at half brightness, as the .vmap's pages; 128 unlit)
// in r, g and b, and its depth below the surface (depth / depth_max) in a. The textures (normal,
// flow, noise) are ordinary "textures/<name>.vtex".
//
// Layout (little-endian): Header, Body[body_count], Range[range_count], Vertex[vertex_count] (three
// a triangle, in each range's order), strings, sky faces (6 x sky_size^2 RGB bytes,
// cube face order +X -X +Y -Y +Z -Z, sampled by world direction), body maps (RGBA8 texels).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace vwtrfmt {

constexpr char kMagic[4] = {'V', 'W', 'T', 'R'};
constexpr uint32_t kVersion = 1;

enum Flags : uint32_t {
    WATER_LIGHTMAP_FOG = 1,  // $lightmapwaterfog: the water's fog colour times the lightmap
    WATER_FLOW = 2,          // $flowmap
    WATER_BENEATH = 4,       // $abovewater 0: the surface seen from below
};

struct Header {
    char magic[4];
    uint32_t version, file_size, body_count;
    uint32_t strings_offset, strings_size;
    uint32_t sky_offset, sky_size;  // sky_size 0: no reflection cube
    uint32_t ranges_offset, range_count, vertices_offset, vertex_count;
};

struct Range {  // a run of one body's triangles with one lightmap page
    uint32_t body, first, count;
    float mn[3], mx[3];
};

struct Vertex {
    float pos[3];
    float uv[2];  // the base texture's
};

struct Body {
    uint32_t material;            // .vmap material index
    uint32_t flags;
    float surface_z;
    uint32_t normal, flow, noise;  // offsets into the strings ("" none)
    float flow_uv_scale, normal_uv_scale, bump_strength, time_scale;  // [Bin] g_vFlowParams1
    float interval, scroll_dist, noise_scale;                          // [Bin] g_vFlowParams2
    float bump_scroll[2];          // TextureScroll on $bumptransform, u and v a second (no flow map)
    float reflect_tint[3], reflect_amount;   // tints and colours in 0..1, gamma space
    float refract_tint[3], refract_amount;
    float fog_color[3], fog_start, fog_end;
    float depth_min[2], depth_scale[2];      // world x, y -> 0..1 across the depth map
    uint32_t map_w, map_h, map_offset;  // RGBA8
    float depth_max;
};

struct View {
    const Range* ranges = nullptr;
    const Vertex* vertices = nullptr;
    const Header* h = nullptr;
    const Body* bodies = nullptr;
    const char* strings = nullptr;
    const uint8_t* data = nullptr;
    const char* str(uint32_t o) const { return h && o < h->strings_size ? strings + o : ""; }
    const uint8_t* sky_face(int f) const { return data + h->sky_offset + static_cast<size_t>(f) * h->sky_size * h->sky_size * 3; }
    const uint8_t* map(const Body& b) const { return data + b.map_offset; }
};

inline bool parse(const uint8_t* data, size_t size, View* v) {
    *v = View();
    if (!data || size < sizeof(Header)) return false;
    const Header* h = reinterpret_cast<const Header*>(data);
    if (std::memcmp(h->magic, kMagic, 4) != 0 || h->version != kVersion || h->file_size != size) return false;
    if (sizeof(Header) + size_t(h->body_count) * sizeof(Body) > size) return false;
    if (size_t(h->strings_offset) + h->strings_size > size || !h->strings_size || data[h->strings_offset + h->strings_size - 1] != 0) return false;
    if (h->sky_size > 1024 || size_t(h->sky_offset) + size_t(h->sky_size) * h->sky_size * 18 > size) return false;
    const Body* b = reinterpret_cast<const Body*>(data + sizeof(Header));
    for (uint32_t i = 0; i < h->body_count; ++i)
        if (b[i].map_w > 1024 || b[i].map_h > 1024 || size_t(b[i].map_offset) + size_t(b[i].map_w) * b[i].map_h * 4 > size) return false;
    if (h->ranges_offset % 4 || h->vertices_offset % 4 || size_t(h->ranges_offset) + size_t(h->range_count) * sizeof(Range) > size ||
        size_t(h->vertices_offset) + size_t(h->vertex_count) * sizeof(Vertex) > size)
        return false;
    const Range* r = reinterpret_cast<const Range*>(data + h->ranges_offset);
    for (uint32_t i = 0; i < h->range_count; ++i)
        if (r[i].body >= h->body_count || r[i].count % 3 || r[i].first > h->vertex_count || r[i].count > h->vertex_count - r[i].first) return false;
    v->ranges = r;
    v->vertices = reinterpret_cast<const Vertex*>(data + h->vertices_offset);
    v->h = h;
    v->bodies = b;
    v->strings = reinterpret_cast<const char*>(data + h->strings_offset);
    v->data = data;
    return true;
}

}  // namespace vwtrfmt

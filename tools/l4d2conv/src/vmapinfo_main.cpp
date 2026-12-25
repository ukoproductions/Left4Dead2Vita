// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// vmapinfo: validate and summarize a .vmap using the same reader as the Vita viewer, and
// check that every referenced .vtex exists and validates.
//
//   vmapinfo <file.vmap> [--textures-dir DIR] [--materials]
//
// Default textures dir: <vmap dir>/../textures. Exit codes: 0 ok, 1 usage, 2 invalid.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "vmap_reader.h"

namespace fs = std::filesystem;
using namespace vmapfmt;

namespace {

bool read_aligned(const fs::path& p, std::vector<uint32_t>& storage, size_t& size) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return false;
    size = static_cast<size_t>(f.tellg());
    storage.assign((size + 3) / 4, 0);  // uint32 storage => 4-byte aligned
    f.seekg(0);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(storage.data()), static_cast<std::streamsize>(size)));
}

const char* fmt_name(uint32_t f) {
    switch (f) {
        case TEX_DXT1: return "DXT1";
        case TEX_DXT3: return "DXT3";
        case TEX_DXT5: return "DXT5";
        case TEX_RGBA8: return "RGBA8";
        default: return "?";
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::string path, tex_dir;
    bool list_materials = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--textures-dir" && i + 1 < argc) tex_dir = argv[++i];
        else if (a == "--materials") list_materials = true;
        else if (path.empty() && a[0] != '-') path = a;
        else { std::fprintf(stderr, "usage: vmapinfo <file.vmap> [--textures-dir DIR] [--materials]\n"); return 1; }
    }
    if (path.empty()) { std::fprintf(stderr, "usage: vmapinfo <file.vmap> [--textures-dir DIR] [--materials]\n"); return 1; }
    if (tex_dir.empty()) tex_dir = (fs::path(path).parent_path() / ".." / "textures").lexically_normal().string();

    std::vector<uint32_t> buf;
    size_t size = 0;
    if (!read_aligned(path, buf, size)) { std::fprintf(stderr, "cannot read %s\n", path.c_str()); return 2; }
    VmapView v;
    const char* err = nullptr;
    if (!parse_vmap(buf.data(), size, &v, &err)) { std::fprintf(stderr, "%s: INVALID: %s\n", path.c_str(), err); return 2; }
    const VmapHeader& h = *v.header;
    std::printf("file            %s (%zu bytes, version %u) OK\n", path.c_str(), size, h.version);
    std::printf("source          %s\n", h.source_name == kNone ? "-" : v.str(h.source_name));
    std::printf("bounds          (%.0f %.0f %.0f) .. (%.0f %.0f %.0f)\n", h.bounds_min[0], h.bounds_min[1], h.bounds_min[2],
                h.bounds_max[0], h.bounds_max[1], h.bounds_max[2]);
    std::printf("spawn           (%.0f %.0f %.0f) yaw %.1f\n", h.spawn_origin[0], h.spawn_origin[1], h.spawn_origin[2], h.spawn_yaw_deg);
    std::printf("render          %u vertices, %u indices (%u triangles), %u draws, %u chunks\n", h.vertices.count,
                h.indices.count, h.indices.count / 3, h.draws.count, h.chunks.count);
    uint32_t max_chunk_verts = 0;
    for (uint32_t c = 0; c < h.chunks.count; ++c) max_chunk_verts = std::max(max_chunk_verts, v.chunks[c].vertex_count);
    std::printf("                largest chunk %u vertices\n", max_chunk_verts);
    std::printf("materials       %u, textures %u\n", h.materials.count, h.textures.count);
    std::printf("collision       %u brushes, %u planes\n", h.coll_brushes.count, h.coll_planes.count);

    size_t ok = 0, bad = 0, bytes = 0;
    for (uint32_t i = 0; i < h.textures.count; ++i) {
        const fs::path tp = fs::path(tex_dir) / (std::string(v.str(v.textures[i].name)) + ".vtex");
        std::vector<uint32_t> tb;
        size_t ts = 0;
        VtexView tv;
        if (!read_aligned(tp, tb, ts)) { std::printf("  MISSING %s\n", tp.string().c_str()); ++bad; continue; }
        if (!parse_vtex(tb.data(), ts, &tv, &err)) { std::printf("  INVALID %s: %s\n", tp.string().c_str(), err); ++bad; continue; }
        if (tv.header->full_width != v.textures[i].full_width || tv.header->full_height != v.textures[i].full_height) {
            std::printf("  SIZE MISMATCH %s\n", tp.string().c_str());
            ++bad;
            continue;
        }
        ++ok;
        bytes += ts;
        if (list_materials)
            std::printf("  tex %-48s %4ux%-4u %s %u mips (orig %ux%u)\n", v.str(v.textures[i].name), tv.header->width,
                        tv.header->height, fmt_name(tv.header->format), tv.header->mip_count, tv.header->full_width, tv.header->full_height);
    }
    std::printf("vtex files      %zu ok, %zu missing/invalid (%.2f MB) in %s\n", ok, bad, bytes / 1048576.0, tex_dir.c_str());
    if (list_materials)
        for (uint32_t i = 0; i < h.materials.count; ++i) {
            const Material& m = v.materials[i];
            std::printf("  mat %-48s tex %-4d flags 0x%02x\n", v.str(m.name), m.texture == kNone ? -1 : static_cast<int>(m.texture), m.flags);
        }
    return bad ? 2 : 0;
}

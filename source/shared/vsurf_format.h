// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// .vsurf: what each collision plane of a map is made of. maps/<name>.vsurf beside
// maps/<name>.vmap: a header, version 2's table of surfaces and their strings, then one byte per
// collision plane (VmapHeader::coll_planes order).
//
// Version 1 (v0.50.1, impact decals): the byte is the game material ([Data] the VMT's
// $surfaceprop's "gamematerial" in scripts/surfaceproperties*.txt, a letter such as 'C' concrete,
// 'M' metal, 'W' wood), 0 when unknown.
// Version 2 (v0.65.0, footsteps too): the byte is an index into the table, 0 when unknown (bevels,
// clip brushes). Each surface has its game material and its footstep sounds ([Data] "walkleft",
// "walkright", "runleft", "runright", with "base" and "default" filled in). A prop's planes have
// its .phy's surfaceprop. [Ours] a two-material displacement keeps its first $surfaceprop
// everywhere (the BSP's per-triangle choice between the two is not read).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace vsurffmt {

constexpr char kMagic[4] = {'V', 'S', 'R', 'F'};
constexpr uint32_t kVersion = 2;

struct Header {
    char magic[4];
    uint32_t version;
    uint32_t plane_count;
    uint32_t surface_count;  // version 2 (0 in version 1), entry 0 = "unknown"
};

struct Surface {
    uint32_t name;                                    // offsets into the strings
    uint32_t walk_left, walk_right, run_left, run_right;  // sound script names without the class ("concrete.RunLeft")
    uint8_t material;                                 // game material letter
    uint8_t pad[3];
};
static_assert(sizeof(Surface) == 24, "vsurf surface layout");

struct View {
    uint32_t version = 0, plane_count = 0, surface_count = 0, strings_size = 0;
    const uint8_t* planes = nullptr;
    const Surface* surfaces = nullptr;
    const char* strings = nullptr;

    bool ok() const { return planes != nullptr; }
    const char* str(uint32_t o) const { return strings && o < strings_size ? strings + o : ""; }
    // The surface of a collision plane, or null (unknown, or a version 1 file).
    const Surface* surface(int plane) const {
        if (version < 2 || plane < 0 || static_cast<uint32_t>(plane) >= plane_count) return nullptr;
        const uint32_t i = planes[plane];
        return i > 0 && i < surface_count ? &surfaces[i] : nullptr;
    }
    // The game material letter of a plane (0 unknown).
    uint8_t material(int plane) const {
        if (!planes || plane < 0 || static_cast<uint32_t>(plane) >= plane_count) return 0;
        if (version < 2) return planes[plane];
        const Surface* s = surface(plane);
        return s ? s->material : 0;
    }
};

inline bool parse(const uint8_t* data, size_t size, View* v) {
    *v = View();
    if (!data || size < sizeof(Header)) return false;
    Header h;
    std::memcpy(&h, data, sizeof h);
    if (std::memcmp(h.magic, kMagic, 4) != 0) return false;
    if (h.version == 1) {
        if (size < sizeof(Header) + h.plane_count) return false;
        v->version = 1;
        v->plane_count = h.plane_count;
        v->planes = data + sizeof(Header);
        return true;
    }
    if (h.version != kVersion) return false;
    // Header, surfaces, u32 strings size, strings (NUL-ended, padded to 4), planes.
    const size_t surf = size_t(h.surface_count) * sizeof(Surface);
    if (h.surface_count > 256 || size < sizeof(Header) + surf + 4) return false;
    uint32_t ss = 0;
    std::memcpy(&ss, data + sizeof(Header) + surf, 4);
    const size_t at = sizeof(Header) + surf + 4 + ss;
    if (ss > size || at > size || size - at < h.plane_count || (ss && data[at - 1] != 0)) return false;
    v->version = 2;
    v->surface_count = h.surface_count;
    v->surfaces = reinterpret_cast<const Surface*>(data + sizeof(Header));
    v->strings = reinterpret_cast<const char*>(data + sizeof(Header) + surf + 4);
    v->strings_size = ss;
    v->plane_count = h.plane_count;
    v->planes = data + at;
    return true;
}

}  // namespace vsurffmt

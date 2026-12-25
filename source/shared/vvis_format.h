// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 .vvis: which nav areas can be seen from which, as Valve's .nav files carry it for the AI
// Director ([SDK] CNavArea's potentially visible areas; [Data] the layout, docs/SPEC_maps.md), and how
// bright each area is. Beside the .vnav it was made with; both name areas by the same indices.
// Little-endian. Written by mapconv, read a list at a time (game/area_state.h).
//
// An area's list: LEB128 numbers in ascending order of area, each (the step from the last area) << 2 |
// what is seen of it, the first step counted from -1. The area itself is left out: it always sees all
// of itself.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace vvisfmt {

constexpr char kMagic[4] = {'V', 'V', 'I', 'S'};
constexpr uint32_t kVersion = 1;

struct Header {
    char magic[4];
    uint32_t version;
    uint32_t file_size;
    uint32_t nav_size;  // the .vnav's file_size: another one does not go with it
    uint32_t areas;
    uint32_t offsets;   // uint32[areas + 1], from `data`: where each area's list starts
    uint32_t light;     // uint8[areas], 255 = full brightness
    uint32_t data;
    uint32_t longest;   // the longest list, in bytes
};
static_assert(sizeof(Header) == 36, "layout");

// [SDK] what is seen of an area from another.
constexpr uint8_t kPotentially = 1, kCompletely = 2;

inline bool header_ok(const Header& h, size_t size, uint32_t nav_size, uint32_t areas) {
    if (memcmp(h.magic, kMagic, 4) != 0 || h.version != kVersion || h.file_size != size || h.nav_size != nav_size || h.areas != areas) return false;
    if (h.offsets < sizeof h || (h.offsets & 3) || h.offsets > size || size - h.offsets < (static_cast<uint64_t>(areas) + 1) * 4) return false;
    return h.light <= size && size - h.light >= areas && h.data <= size && h.longest <= size - h.data;
}

// Calls f(area, attributes) for a list's entries. False: broken (what came before it was given).
template <class F>
bool decode(const uint8_t* p, size_t n, uint32_t areas, F&& f) {
    int64_t at = -1;
    for (size_t k = 0; k < n;) {
        uint32_t v = 0;
        int shift = 0;
        for (;; ++k) {
            if (k >= n || shift > 28) return false;
            v |= static_cast<uint32_t>(p[k] & 0x7F) << shift;
            shift += 7;
            if (!(p[k] & 0x80)) break;
        }
        ++k;
        if (v < 4) return false;  // no step
        at += v >> 2;
        if (at >= areas) return false;
        f(static_cast<uint32_t>(at), static_cast<uint8_t>(v & 3));
    }
    return true;
}

}  // namespace vvisfmt

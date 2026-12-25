// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Zero-copy validating reader for .vnav (vnav_format.h). Header-only, no allocation.
#pragma once

#include <string.h>

#include "vmap_reader.h"
#include "vnav_format.h"

namespace vnavfmt {

struct VnavView {
    const VnavHeader* header = nullptr;
    const VnavArea* areas = nullptr;
    const VnavConnection* connections = nullptr;
    const uint16_t* area_places = nullptr;  // v0.43; null in older files
    const char* place_names = nullptr;
    uint32_t place_names_size = 0;
    const VnavLadder* ladders = nullptr;  // v0.62.9; null in older files
    uint32_t ladder_count = 0;
    uint32_t area_count() const { return header ? header->areas.count : 0; }
};

inline bool parse_vnav(const void* data, size_t size, VnavView* v, const char** err) {
    *v = VnavView();
    const uint8_t* base = static_cast<const uint8_t*>(data);
    if (size < sizeof(VnavHeader) || reinterpret_cast<uintptr_t>(data) % 4 != 0) return (*err = "vnav: too small or unaligned", false);
    const VnavHeader* h = static_cast<const VnavHeader*>(data);
    if (memcmp(h->magic, kVnavMagic, 4) != 0) return (*err = "vnav: bad magic", false);
    if (h->version != kVnavVersion) return (*err = "vnav: unsupported version (reconvert with vmfconv)", false);
    if (h->file_size != size) return (*err = "vnav: size mismatch", false);
    if (!vmapfmt::detail::section(base, size, h->areas, &v->areas, err, "vnav: areas out of range") ||
        !vmapfmt::detail::section(base, size, h->connections, &v->connections, err, "vnav: connections out of range"))
        return false;
    const uint32_t na = h->areas.count, nc = h->connections.count;
    for (uint32_t i = 0; i < na; ++i) {
        const VnavArea& a = v->areas[i];
        if (!(a.x0 <= a.x1 && a.y0 <= a.y1)) return (*err = "vnav: bad area rectangle", false);
        if (a.conn_first > nc || a.conn_count > nc - a.conn_first) return (*err = "vnav: bad connection range", false);
    }
    for (uint32_t i = 0; i < nc; ++i)
        if (v->connections[i].area >= na || v->connections[i].dir > 3) return (*err = "vnav: bad connection", false);
    // v0.43 places (absent in older files).
    if (h->area_places.count == na && na > 0 && h->place_names.count > 0 && uint64_t(h->area_places.offset) + na * 2ull <= size &&
        uint64_t(h->place_names.offset) + h->place_names.count <= size && base[h->place_names.offset + h->place_names.count - 1] == 0) {
        v->area_places = reinterpret_cast<const uint16_t*>(base + h->area_places.offset);
        v->place_names = reinterpret_cast<const char*>(base + h->place_names.offset);
        v->place_names_size = h->place_names.count;
        const size_t o = (static_cast<size_t>(h->place_names.offset) + h->place_names.count + 3) & ~static_cast<size_t>(3);
        if (o + 8 <= size) {
            uint32_t tag[2];
            memcpy(tag, base + o, 8);
            if (tag[0] == kVnavLadders && tag[1] <= (size - o - 8) / sizeof(VnavLadder)) {
                v->ladders = reinterpret_cast<const VnavLadder*>(base + o + 8);
                v->ladder_count = tag[1];
                for (uint32_t i = 0; i < tag[1]; ++i) {
                    const VnavLadder& L = v->ladders[i];
                    bool bad = L.dir > 3 || L.bottom_area < -1 || L.bottom_area >= static_cast<int32_t>(na);
                    for (int32_t t : L.top_area) bad = bad || t < -1 || t >= static_cast<int32_t>(na);
                    if (bad) return (*err = "vnav: bad ladder", false);
                }
            }
        }
    }
    v->header = h;
    return true;
}

}  // namespace vnavfmt

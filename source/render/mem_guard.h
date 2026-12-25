// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// A test aid (only in builds with L4D2VITA_GUARD): static buffers the GPU reads, compared every frame with what was
// loaded into them. It tells memory that something in the program writes over from pictures that are wrong for
// another reason.
#pragma once
#ifdef L4D2VITA_GUARD
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#include "../platform/log.h"

namespace render {
namespace guard {

struct Watch {
    const char* what;
    int n;
    const uint8_t* at;
    uint8_t* was;
    size_t bytes;
};
inline std::vector<Watch>& watches() {
    static std::vector<Watch> w;
    return w;
}
inline void clear() {
    for (Watch& w : watches()) free(w.was);
    watches().clear();
}
// `at`: the buffer's memory (glMapBuffer), filled.
inline void watch(const char* what, int n, const void* at, size_t bytes) {
    if (!at || !bytes) return;
    uint8_t* was = static_cast<uint8_t*>(malloc(bytes));
    if (!was) return;
    memcpy(was, at, bytes);
    watches().push_back({what, n, static_cast<const uint8_t*>(at), was, bytes});
}
// Returns how many of them differ; says so for the first few.
inline int check(const char* when) {
    static int told = 0;
    int bad = 0;
    for (const Watch& w : watches()) {
        if (memcmp(w.at, w.was, w.bytes) == 0) continue;
        ++bad;
        if (told >= 40) continue;
        ++told;
        size_t a = 0, b = w.bytes;
        while (a < w.bytes && w.at[a] == w.was[a]) ++a;
        while (b > a && w.at[b - 1] == w.was[b - 1]) --b;
        uint32_t is[4] = {}, had[4] = {};
        const size_t from = a & ~size_t(3), n = w.bytes - from < 16 ? w.bytes - from : 16;
        memcpy(is, w.at + from, n);
        memcpy(had, w.was + from, n);
        LOGI("guard (%s): %s %d of %u bytes at %p: +%u..%u changed: %08X %08X %08X %08X, was %08X %08X %08X %08X", when, w.what, w.n,
             static_cast<unsigned>(w.bytes), static_cast<const void*>(w.at), static_cast<unsigned>(a), static_cast<unsigned>(b), is[0], is[1], is[2], is[3],
             had[0], had[1], had[2], had[3]);
    }
    return bad;
}

}  // namespace guard
}  // namespace render
#endif

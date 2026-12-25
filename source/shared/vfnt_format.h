// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// .vfnt: a HUD font rasterised by the converter (tools/l4d2conv hudconv) from the game's own
// font files, for one pixel size. The glyph images are in a texture atlas (.vtex, white with
// coverage in alpha) named by `texture`. Little-endian POD, shared by host and Vita.
#pragma once

#include <stdint.h>

namespace vfnt {

constexpr uint32_t kMagic = 0x544E4656u;  // "VFNT"
constexpr uint32_t kVersion = 1;

struct Header {
    uint32_t magic, version;
    float cell;          // ascent + descent, pixels
    float ascent;        // baseline below the cell top, pixels
    uint32_t glyph_count;
    uint32_t atlas_w, atlas_h;
    char texture[64];    // .vtex name under textures/ (no extension)
    char face[64];       // the font's own name
};

struct Glyph {
    uint32_t codepoint;
    uint16_t x, y, w, h;  // in the atlas
    int16_t left, top;    // bitmap offset from the pen (top: pixels above the baseline)
    float advance;
};

static_assert(sizeof(Header) == 156, "vfnt header layout");
static_assert(sizeof(Glyph) == 20, "vfnt glyph layout");

}  // namespace vfnt

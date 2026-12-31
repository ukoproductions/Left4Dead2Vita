// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// HUD drawing (task 24b): screen-space textured quads from the game's own HUD art (icon sheets
// named in scripts/mod_textures.txt) and text in the game's own fonts (fonts/*.vfnt, rasterised
// by tools/l4d2conv hudconv). Batched per texture; drawn with vitaGL's fixed function in
// 960x544 pixel space, origin top-left.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "vfnt_format.h"

namespace render {

struct HudFont {
    unsigned tex = 0;
    vfnt::Header h{};
    std::vector<vfnt::Glyph> glyphs;
    bool ok() const { return tex != 0 && !glyphs.empty(); }
    const vfnt::Glyph* find(uint32_t cp) const;
    float width(const char* utf8) const;
};
bool hud_load_font(const char* data_dir, const char* name, HudFont* out);

struct HudIcon {
    unsigned tex = 0;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    float w = 0, h = 0;  // rectangle size in the sheet (pixels)
};

// The icon table of scripts/mod_textures.txt; sheets are loaded on first use from
// textures/<file>.vtex.
class HudIcons {
public:
    bool load(const char* data_dir);
    bool find(const char* name, HudIcon* out);
    size_t count() const { return entries_.size(); }

private:
    struct Entry {
        std::string name, file;
        float x, y, w, h;
    };
    struct Sheet {
        std::string file;
        unsigned tex;
        float w, h;
    };
    std::vector<Entry> entries_;
    std::vector<Sheet> sheets_;
    std::string dir_;
};

void hud_begin(int screen_w, int screen_h);
// A textured quad, turned by `angle` (radians, clockwise on screen) about its centre.
void hud_image(unsigned tex, float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t rgba, float angle = 0);
// v1.0.3 the same, added to what is there ($additive): by its alpha.
void hud_image_added(unsigned tex, float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t rgba, float angle = 0);
// v1.0.6 the same, but what is there is multiplied by it, twice over: grey leaves it, black hides it (a scope's glass, $refracttinttexture).
void hud_image_glass(unsigned tex, float x, float y, float w, float h, float u0, float v0, float u1, float v1);
// v1.0.6 for hud_take_cover: all but the circle around (cx, cy) is covered.
void hud_cover_around(float cx, float cy, float radius);
// A flat rectangle of colour `rgba` (vgui FillRect).
void hud_rect(float x, float y, float w, float h, uint32_t rgba);
// v0.59.2 [SDK] vgui DrawFilledRectFade: colour `rgb` (0xRRGGBB00), its alpha going from a0 to
// a1 (0-255) left to right (horizontal) or top to bottom.
void hud_rect_fade(float x, float y, float w, float h, uint32_t rgb, int a0, int a1, bool horizontal);
// v0.50: a solid line from (x0, y0) to (x1, y1), `width` pixels wide.
void hud_line(float x0, float y0, float x1, float y1, float width, uint32_t rgba);
// v1.1.0 [SDK] CircularProgressBar: the part of the picture that a clock's hand has passed, from the top to the right.
void hud_pie(unsigned tex, float x, float y, float w, float h, float part, uint32_t rgba);
void hud_icon(const HudIcon& ic, float x, float y, float w, float h, uint32_t rgba, float angle = 0);
// Text with its cell top at y; a 1-pixel drop shadow when `shadow` (vgui "dropshadow").
// Returns the pen x after the text.
float hud_text(const HudFont& f, float x, float y, uint32_t rgba, const char* utf8, bool shadow);
void hud_end();
// v0.66.4 the squares of 16 pixels drawn over since the last call (render/exposure_meter.h's rows, a bit each).
void hud_take_cover(uint64_t rows[34]);

}  // namespace render

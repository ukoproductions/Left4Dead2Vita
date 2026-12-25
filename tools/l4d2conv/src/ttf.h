// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// TrueType fonts for the HUD (task 24b): Valve's .vfont wrapper, the glyph outlines (glyf,
// quadratic contours, compound glyphs), metrics (hhea, hmtx) and the character map (cmap
// format 4 or 12), and an anti-aliased rasteriser (non-zero winding, exact horizontal coverage
// on 16 sub-rows per pixel). No hinting. Written for the game's own fonts; malformed data gives
// an error, not a crash.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ttf {

// .vfont: a TrueType file, obfuscated, followed by a salt and "VFONT1". [Obs] from the files
// (known plaintext: every TrueType file starts 00 01 00 00): the byte before the magic is the
// length of the salt, which ends with that byte; the data before the salt is XORed with a key byte, and each key byte is the
// previous stored byte plus 0xA7 (checked on Futurot, HalfLife2, TG and TGB: the table
// directories decode to valid values). The first key byte is found from the first byte (0x00). Returns false if the file is not a .vfont or does not decode to TrueType.
bool decode_vfont(const std::vector<uint8_t>& in, std::vector<uint8_t>* out);

struct Glyph {
    int w = 0, h = 0;          // bitmap size (pixels)
    int left = 0, top = 0;     // bitmap origin relative to the pen (top = pixels above the baseline)
    float advance = 0;         // pen advance (pixels)
    std::vector<uint8_t> alpha;  // w * h coverage, rows top first
};

class Font {
public:
    bool load(const std::vector<uint8_t>& ttf, std::string* err);
    // Pixel scale for a cell height of `px` pixels: the Windows cell (OS/2 usWinAscent +
    // usWinDescent) when the font has one, else hhea ascender - descender.
    float scale_for_cell(float px) const;
    float ascent(float scale) const { return (win_ascent_ + win_descent_ > 0 ? win_ascent_ : ascender_) * scale; }
    float descent(float scale) const { return (win_ascent_ + win_descent_ > 0 ? win_descent_ : -descender_) * scale; }  // positive
    int glyph_index(uint32_t codepoint) const;
    bool render(uint32_t codepoint, float scale, Glyph* out) const;
    // 'name' table entry (Windows Unicode or Mac Roman), e.g. 4 = full name; "" if none.
    std::string name(int id) const;
    // Kerning ('kern' table format 0), pixels; 0 if none.
    float kerning(uint32_t left, uint32_t right, float scale) const;

private:
    struct Pt {
        float x, y;
        bool on;
    };
    bool outline(int glyph, std::vector<std::vector<Pt>>* contours, int depth) const;
    uint16_t u16(size_t o) const;
    int16_t s16(size_t o) const { return static_cast<int16_t>(u16(o)); }
    uint32_t u32(size_t o) const;

    std::vector<uint8_t> d_;
    size_t glyf_ = 0, loca_ = 0, hmtx_ = 0, cmap_ = 0, kern_ = 0, name_ = 0;
    uint32_t glyf_len_ = 0, kern_len_ = 0;
    int units_per_em_ = 1000, loca_long_ = 0, num_glyphs_ = 0, num_hmetrics_ = 0;
    int ascender_ = 0, descender_ = 0;
    int win_ascent_ = 0, win_descent_ = 0;  // OS/2
};

}  // namespace ttf

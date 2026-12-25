// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Tiny 3x5 pixel bitmap font for the debug overlay. Original glyph designs for this project.
// Pure data, no GL: shared by the Vita renderer and host tests.
//
// Each glyph is 5 rows of 3 bits, top row first; bit 2 = left column. Lower-case letters
// map to upper case; unknown characters render as '?'.
#pragma once

#include <stdint.h>

namespace font3x5 {

struct Glyph {
    char ch;
    uint8_t rows[5];
};

// clang-format off
constexpr Glyph kGlyphs[] = {
    {' ', {0b000, 0b000, 0b000, 0b000, 0b000}},
    {'0', {0b111, 0b101, 0b101, 0b101, 0b111}}, {'1', {0b010, 0b110, 0b010, 0b010, 0b111}},
    {'2', {0b111, 0b001, 0b111, 0b100, 0b111}}, {'3', {0b111, 0b001, 0b111, 0b001, 0b111}},
    {'4', {0b101, 0b101, 0b111, 0b001, 0b001}}, {'5', {0b111, 0b100, 0b111, 0b001, 0b111}},
    {'6', {0b111, 0b100, 0b111, 0b101, 0b111}}, {'7', {0b111, 0b001, 0b001, 0b001, 0b001}},
    {'8', {0b111, 0b101, 0b111, 0b101, 0b111}}, {'9', {0b111, 0b101, 0b111, 0b001, 0b111}},
    {'A', {0b010, 0b101, 0b111, 0b101, 0b101}}, {'B', {0b110, 0b101, 0b110, 0b101, 0b110}},
    {'C', {0b011, 0b100, 0b100, 0b100, 0b011}}, {'D', {0b110, 0b101, 0b101, 0b101, 0b110}},
    {'E', {0b111, 0b100, 0b110, 0b100, 0b111}}, {'F', {0b111, 0b100, 0b110, 0b100, 0b100}},
    {'G', {0b011, 0b100, 0b101, 0b101, 0b011}}, {'H', {0b101, 0b101, 0b111, 0b101, 0b101}},
    {'I', {0b111, 0b010, 0b010, 0b010, 0b111}}, {'J', {0b001, 0b001, 0b001, 0b101, 0b010}},
    {'K', {0b101, 0b101, 0b110, 0b101, 0b101}}, {'L', {0b100, 0b100, 0b100, 0b100, 0b111}},
    {'M', {0b101, 0b111, 0b111, 0b101, 0b101}}, {'N', {0b110, 0b101, 0b101, 0b101, 0b101}},
    {'O', {0b010, 0b101, 0b101, 0b101, 0b010}}, {'P', {0b110, 0b101, 0b110, 0b100, 0b100}},
    {'Q', {0b010, 0b101, 0b101, 0b110, 0b011}}, {'R', {0b110, 0b101, 0b110, 0b101, 0b101}},
    {'S', {0b011, 0b100, 0b010, 0b001, 0b110}}, {'T', {0b111, 0b010, 0b010, 0b010, 0b010}},
    {'U', {0b101, 0b101, 0b101, 0b101, 0b111}}, {'V', {0b101, 0b101, 0b101, 0b101, 0b010}},
    {'W', {0b101, 0b101, 0b111, 0b111, 0b101}}, {'X', {0b101, 0b101, 0b010, 0b101, 0b101}},
    {'Y', {0b101, 0b101, 0b010, 0b010, 0b010}}, {'Z', {0b111, 0b001, 0b010, 0b100, 0b111}},
    {'.', {0b000, 0b000, 0b000, 0b000, 0b010}}, {',', {0b000, 0b000, 0b000, 0b010, 0b100}},
    {':', {0b000, 0b010, 0b000, 0b010, 0b000}}, {'-', {0b000, 0b000, 0b111, 0b000, 0b000}},
    {'+', {0b000, 0b010, 0b111, 0b010, 0b000}}, {'/', {0b001, 0b001, 0b010, 0b100, 0b100}},
    {'(', {0b001, 0b010, 0b010, 0b010, 0b001}}, {')', {0b100, 0b010, 0b010, 0b010, 0b100}},
    {'%', {0b101, 0b001, 0b010, 0b100, 0b101}}, {'=', {0b000, 0b111, 0b000, 0b111, 0b000}},
    {'_', {0b000, 0b000, 0b000, 0b000, 0b111}}, {'[', {0b011, 0b010, 0b010, 0b010, 0b011}},
    {']', {0b110, 0b010, 0b010, 0b010, 0b110}}, {'>', {0b100, 0b010, 0b001, 0b010, 0b100}},
    {'<', {0b001, 0b010, 0b100, 0b010, 0b001}}, {'!', {0b010, 0b010, 0b010, 0b000, 0b010}},
    {'?', {0b111, 0b001, 0b010, 0b000, 0b010}}, {'#', {0b101, 0b111, 0b101, 0b111, 0b101}},
    {'*', {0b000, 0b101, 0b010, 0b101, 0b000}}, {'\'', {0b010, 0b010, 0b000, 0b000, 0b000}},
};
// clang-format on

constexpr int kGlyphCount = sizeof(kGlyphs) / sizeof(kGlyphs[0]);
constexpr int kWidth = 3, kHeight = 5;
constexpr int kAdvance = 4;      // columns per character including spacing
constexpr int kLineHeight = 7;   // rows per line including spacing

inline const Glyph& glyph(char c) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    for (int i = 0; i < kGlyphCount; ++i)
        if (kGlyphs[i].ch == c) return kGlyphs[i];
    for (int i = 0; i < kGlyphCount; ++i)
        if (kGlyphs[i].ch == '?') return kGlyphs[i];
    return kGlyphs[0];
}

// True if pixel (x, y) of glyph g is set (x 0..2 left to right, y 0..4 top to bottom).
inline bool pixel(const Glyph& g, int x, int y) { return (g.rows[y] >> (2 - x)) & 1; }

}  // namespace font3x5

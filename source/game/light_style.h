// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4: light styles ([SDK] "lightstyles"): a string of letters says how bright a lamp is, one letter
// each tenth of a second, 'a' dark, 'm' normal, 'z' about double. A lamp with a name has a style of its
// own (32 and up) that its inputs change; the first ones are the game's flickers.
#pragma once

#include <stddef.h>

namespace lightstyle {

constexpr int kStyles = 64;     // [SDK] MAX_LIGHTSTYLES
constexpr int kSwitchable = 32;  // from here on: lamps with a name

// [Bin] server.dll 0x107a24c0 ([SDK] world.cpp): what every map starts with; "" for the rest.
inline const char* standard(int style) {
    static const char* const k[13] = {
        "m",
        "mmnmmommommnonmmonqnmmo",
        "abcdefghijklmnopqrstuvwxyzyxwvutsrqponmlkjihgfedcba",
        "mmmmmaaaaammmmmaaaaaabcdefgabcdefg",
        "mamamamamama",
        "jklmnopqrstuvwxyzyxwvutsrqponmlkj",
        "nmonqnmomnmomomno",
        "mmmaaaabcdefgmmmmaaaammmaamm",
        "mmmaaammmaaammmabcdefaaaammmmabcdefmmmaaaa",
        "aaaaaaaazzzzzzzz",
        "mmamammmmammamamaaamammma",
        "abcdefghijklmnopqrrqponmlkjihgfedcba",
        "mmnnmmnnnmmnn",
    };
    return style >= 0 && style < 13 ? k[style] : style == 63 ? "a" : "";
}

// [Bin] engine.dll: (letter - 'a') x 22 / 264 of the lamp's compiled light: 'm' is 1. The letter is the
// whole tenths of a second; nothing in between.
inline float letter(char c) {
    const float v = static_cast<float>(c - 'a') / 12.f;
    return v > 0.f ? v : 0.f;  // [Ours] a fade that starts below 'a' is dark, not negative
}
inline float strength(const char* s, size_t n, float time) { return n ? letter(s[static_cast<size_t>(time * 10.f) % n]) : 1.f; }

}  // namespace lightstyle

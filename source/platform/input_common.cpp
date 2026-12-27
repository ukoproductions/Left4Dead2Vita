// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Platform-independent parts of input.h (also compiled into host tests).
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "input.h"

namespace plat {

void stick_normalize(uint8_t raw_x, uint8_t raw_y, float dead_zone, float* out_x, float* out_y) {
    // 128 is centre; the range is 0..255, so scale the negative side by 128 and the positive by 127.
    float x = raw_x >= 128 ? (raw_x - 128) / 127.f : (raw_x - 128) / 128.f;
    float y = raw_y >= 128 ? (raw_y - 128) / 127.f : (raw_y - 128) / 128.f;
    const float mag = sqrtf(x * x + y * y);
    if (mag <= dead_zone || mag <= 0.f) {
        *out_x = *out_y = 0.f;
        return;
    }
    const float clamped = mag > 1.f ? 1.f : mag;
    const float scaled = (clamped - dead_zone) / (1.f - dead_zone);
    *out_x = x / mag * scaled;
    *out_y = y / mag * scaled;
}

uint32_t touch_button(float x, float y, bool rear, bool tv) {
    if (!(x >= 0.f && x <= 1.f && y >= 0.f && y <= 1.f)) return 0;
    if (rear) return y >= 0.5f ? 0 : x < 0.5f ? kTouchLB : kTouchRB;
    if (x >= 0.25f && x <= 0.75f) return 0;
    if (y < 0.5f) return !tv ? 0 : x < 0.5f ? kTouchLB : kTouchRB;
    return x < 0.5f ? kTouchLS : kTouchRS;
}

void buttons_to_string(uint32_t held, char* buf, int size) {
    // Bit values from psp2common/ctrl.h (SCE_CTRL_*), kept local so this file builds on the host.
    static const struct { uint32_t bit; const char* name; } names[] = {
        {0x00000001, "SELECT"}, {0x00000008, "START"},  {0x00000010, "UP"},    {0x00000020, "RIGHT"},
        {0x00000040, "DOWN"},   {0x00000080, "LEFT"},   {0x00000100, "L"},     {0x00000200, "R"},
        {0x00001000, "TRIANGLE"}, {0x00002000, "CIRCLE"}, {0x00004000, "CROSS"}, {0x00008000, "SQUARE"},
        {kTouchLB, "LB"},       {kTouchRB, "RB"},       {kTouchLS, "LS"},      {kTouchRS, "RS"},
    };
    int n = 0;
    buf[0] = 0;
    for (const auto& b : names) {
        if (!(held & b.bit)) continue;
        const int w = snprintf(buf + n, size - n, "%s%s", n ? " " : "", b.name);
        if (w < 0 || n + w >= size) break;
        n += w;
    }
    if (n == 0) snprintf(buf, size, "-");
}

}  // namespace plat

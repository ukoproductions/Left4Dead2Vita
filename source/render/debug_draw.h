// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Screen-space debug drawing (text and rectangles) on top of the frame. Quads are queued in
// a client-side vertex array and drawn with one glDrawArrays (vitaGL fixed function).
#pragma once

#include <stdint.h>

namespace render {

// Sets up a 960x544 pixel-space orthographic projection (origin top-left) and GL state for
// overlay drawing. Call once per frame before the draw calls below.
void debug_begin(int screen_w, int screen_h);
void debug_rect(float x, float y, float w, float h, uint32_t rgba);
// Draws text with `scale` screen pixels per font pixel; returns the pen x after the text.
float debug_text(float x, float y, float scale, uint32_t rgba, const char* text);
float debug_textf(float x, float y, float scale, uint32_t rgba, const char* fmt, ...) __attribute__((format(printf, 5, 6)));
// Flushes everything queued since debug_begin() in one draw call.
void debug_end();
int debug_vertex_count();  // vertices queued this frame (for the overlay's own stats)

constexpr uint32_t rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (uint32_t(r) << 24) | (uint32_t(g) << 16) | (uint32_t(b) << 8) | a;
}

}  // namespace render

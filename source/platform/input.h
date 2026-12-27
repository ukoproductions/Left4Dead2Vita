// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Controller input: buttons with edge detection and analog sticks normalized to [-1, 1]
// with a radial dead zone. Touching a corner of the screen is a button as well.
#pragma once

#include <stdint.h>

namespace plat {

// v1.0.0 the buttons the Vita does not have, by touch (touch_button; bits no SCE_CTRL_* uses).
constexpr uint32_t kTouchLB = 1u << 24, kTouchRB = 1u << 25, kTouchLS = 1u << 26, kTouchRS = 1u << 27;

struct InputState {
    uint32_t held = 0;      // SCE_CTRL_* and kTouch* bits currently down
    uint32_t pressed = 0;   // went down this frame
    uint32_t released = 0;  // went up this frame
    float lx = 0, ly = 0;   // left stick, +x right, +y down (screen convention)
    float rx = 0, ry = 0;   // right stick
    uint8_t raw_lx = 128, raw_ly = 128, raw_rx = 128, raw_ry = 128;
};

void input_init();
void input_update(InputState& s);

// Maps a raw 0..255 stick pair to [-1, 1] with a radial dead zone and rescaling, so the
// output ramps from 0 at the dead-zone edge to 1 at full deflection. Pure; host-testable.
void stick_normalize(uint8_t raw_x, uint8_t raw_y, float dead_zone, float* out_x, float* out_y);

// Which button a finger at (x, y) presses, both 0..1 from the upper left as the player sees it: a kTouch* bit, or 0. v1.0.3 by
// request the bumpers are the upper left and upper right quarter of the `rear` pad; the pressed sticks are the lower corners
// of the screen, each a quarter of its width and half its height. A PS TV (`tv`) has no rear pad: there the bumpers stay in
// the screen's upper corners. Pure; host-testable.
uint32_t touch_button(float x, float y, bool rear, bool tv);

// Short names of held buttons, e.g. "CROSS L R", written into buf.
void buttons_to_string(uint32_t held, char* buf, int size);

}  // namespace plat

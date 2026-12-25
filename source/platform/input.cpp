// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "input.h"

#include <psp2/ctrl.h>
#include <psp2/touch.h>

namespace plat {

namespace {
uint32_t g_prev = 0;
SceTouchPanelInfo g_panel{};
constexpr float kDeadZone = 0.15f;
}  // namespace

void input_init() {
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    if (sceTouchGetPanelInfo(SCE_TOUCH_PORT_FRONT, &g_panel) < 0) g_panel = SceTouchPanelInfo{};
    g_prev = 0;
}

void input_update(InputState& s) {
    SceCtrlData pad{};
    sceCtrlPeekBufferPositive(0, &pad, 1);
    uint32_t held = pad.buttons;
    // v1.0.0 a finger counts where it came down: one that slides into a corner presses nothing.
    static struct { uint8_t id; uint32_t bit; } down[SCE_TOUCH_MAX_REPORT];
    static int down_count = 0;
    SceTouchData touch{};
    if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1) < 0) touch.reportNum = 0;
    const float w = g_panel.maxAaX > 0 ? g_panel.maxAaX : 1919.f, h = g_panel.maxAaY > 0 ? g_panel.maxAaY : 1087.f;
    decltype(+down) before = down;
    uint32_t bits[SCE_TOUCH_MAX_REPORT];
    const int fingers = touch.reportNum < SCE_TOUCH_MAX_REPORT ? static_cast<int>(touch.reportNum) : SCE_TOUCH_MAX_REPORT;
    for (int i = 0; i < fingers; ++i) {
        const SceTouchReport& r = touch.report[i];
        int was = -1;
        for (int k = 0; k < down_count && was < 0; ++k)
            if (before[k].id == r.id) was = k;
        bits[i] = was >= 0 ? before[was].bit : touch_button(r.x / w, r.y / h);
        held |= bits[i];
    }
    for (int i = 0; i < fingers; ++i) down[i] = {touch.report[i].id, bits[i]};
    down_count = fingers;
    s.held = held;
    s.pressed = held & ~g_prev;
    s.released = ~held & g_prev;
    g_prev = held;
    s.raw_lx = pad.lx;
    s.raw_ly = pad.ly;
    s.raw_rx = pad.rx;
    s.raw_ry = pad.ry;
    stick_normalize(pad.lx, pad.ly, kDeadZone, &s.lx, &s.ly);
    stick_normalize(pad.rx, pad.ry, kDeadZone, &s.rx, &s.ry);
}

}  // namespace plat

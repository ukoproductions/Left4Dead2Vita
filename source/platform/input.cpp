// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "input.h"

#include <initializer_list>

#include <psp2/ctrl.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/touch.h>

namespace plat {

namespace {
uint32_t g_prev = 0;
constexpr float kDeadZone = 0.15f;
bool g_tv = false;

struct Pad {  // the screen's touch surface, or the rear one
    SceTouchPanelInfo panel;
    struct {
        uint8_t id;
        uint32_t bit;
    } down[SCE_TOUCH_MAX_REPORT];
    int count;
    bool seen;
};
Pad g_pads[2];

// v1.0.0 a finger counts where it came down: one that slides into a corner presses nothing. v1.0.3 each one that comes
// down presses, also beside another that rests there, as fingers do on the rear pad; what lies there when the game starts
// presses nothing.
void fingers(Pad& pad, SceTouchPortType port, uint32_t* held, uint32_t* fresh) {
    SceTouchData touch{};
    if (sceTouchPeek(port, &touch, 1) < 0) touch.reportNum = 0;
    const SceTouchPanelInfo& a = pad.panel;
    const bool rear = port == SCE_TOUCH_PORT_BACK, known = a.maxAaX > a.minAaX && a.maxAaY > a.minAaY;
    const float x0 = known ? a.minAaX : 0.f, y0 = known ? a.minAaY : rear ? 108.f : 0.f;
    const float x1 = known ? a.maxAaX : 1919.f, y1 = known ? a.maxAaY : rear ? 889.f : 1087.f;
    uint32_t bits[SCE_TOUCH_MAX_REPORT];
    const int n = touch.reportNum < SCE_TOUCH_MAX_REPORT ? static_cast<int>(touch.reportNum) : SCE_TOUCH_MAX_REPORT;
    for (int i = 0; i < n; ++i) {
        const SceTouchReport& r = touch.report[i];
        int was = -1;
        for (int k = 0; k < pad.count && was < 0; ++k)
            if (pad.down[k].id == r.id) was = k;
        bits[i] = was >= 0 ? pad.down[was].bit : !pad.seen ? 0 : touch_button((r.x - x0) / (x1 - x0), (r.y - y0) / (y1 - y0), rear, g_tv);
        *held |= bits[i];
        if (was < 0) *fresh |= bits[i];
    }
    for (int i = 0; i < n; ++i) pad.down[i] = {touch.report[i].id, bits[i]};
    pad.count = n;
    pad.seen = true;
}
}  // namespace

void input_init() {
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    g_tv = sceKernelIsPSVitaTV() > 0;
    for (SceTouchPortType port : {SCE_TOUCH_PORT_FRONT, SCE_TOUCH_PORT_BACK}) {
        sceTouchSetSamplingState(port, SCE_TOUCH_SAMPLING_STATE_START);
        Pad& pad = g_pads[port == SCE_TOUCH_PORT_BACK];
        pad = Pad{};
        if (sceTouchGetPanelInfo(port, &pad.panel) < 0) pad.panel = SceTouchPanelInfo{};
    }
    g_prev = 0;
}

void input_update(InputState& s) {
    SceCtrlData pad{};
    sceCtrlPeekBufferPositive(0, &pad, 1);
    uint32_t held = pad.buttons;
    uint32_t fresh = 0;
    fingers(g_pads[0], SCE_TOUCH_PORT_FRONT, &held, &fresh);
    fingers(g_pads[1], SCE_TOUCH_PORT_BACK, &held, &fresh);
    s.held = held;
    s.pressed = (held & ~g_prev) | fresh;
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

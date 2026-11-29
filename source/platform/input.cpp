#include "input.h"

#include <psp2/ctrl.h>

namespace plat {

namespace {
uint32_t g_prev = 0;
constexpr float kDeadZone = 0.15f;
}  // namespace

void input_init() {
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    g_prev = 0;
}

void input_update(InputState& s) {
    SceCtrlData pad{};
    sceCtrlPeekBufferPositive(0, &pad, 1);
    s.held = pad.buttons;
    s.pressed = pad.buttons & ~g_prev;
    s.released = ~pad.buttons & g_prev;
    g_prev = pad.buttons;
    s.raw_lx = pad.lx;
    s.raw_ly = pad.ly;
    s.raw_rx = pad.rx;
    s.raw_ry = pad.ry;
    stick_normalize(pad.lx, pad.ly, kDeadZone, &s.lx, &s.ly);
    stick_normalize(pad.rx, pad.ry, kDeadZone, &s.rx, &s.ry);
}

}  // namespace plat

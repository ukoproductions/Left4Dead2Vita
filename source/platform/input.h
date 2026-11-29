// Controller input: buttons with edge detection and analog sticks normalized to [-1, 1]
// with a radial dead zone. (Touch comes later.)
#pragma once

#include <stdint.h>

namespace plat {

struct InputState {
    uint32_t held = 0;      // SCE_CTRL_* bits currently down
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

// Short names of held buttons, e.g. "CROSS L R", written into buf.
void buttons_to_string(uint32_t held, char* buf, int size);

}  // namespace plat

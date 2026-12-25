// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Decoding one frame of a .vanm animation into per-bone local transforms (parent space).
// Header-only, no allocation; shared by the Vita runtime and host tests.
#pragma once

#include <math.h>
#include <string.h>

#include "vchr_reader.h"

namespace vchrfmt {

// Quaternion48S (see studio::quat48s): three 15-bit components from slot `offset` (mod 4),
// the largest rebuilt at offset+3; word 0/1 top bits = offset, word 2 top bit = its sign.
inline void decode_q48s(const uint8_t* p, float q[4]) {
    uint16_t w[3];
    memcpy(w, p, 6);
    const int offset = ((w[0] >> 15) << 1) | (w[1] >> 15);
    const float k = 1.0f / 23168.0f;
    float sum = 0;
    for (int i = 0; i < 3; ++i) {
        const float v = float(int(w[i] & 0x7fff) - 16384) * k;
        q[(offset + i) & 3] = v;
        sum += v * v;
    }
    const float l = sum < 1.0f ? sqrtf(1.0f - sum) : 0.0f;
    q[(offset + 3) & 3] = (w[2] >> 15) ? -l : l;
}

// Local rotation (x y z w) and translation of every library bone at integer frame `f`
// (clamped). rot: bone_count * 4 floats, pos: bone_count * 3 floats.
inline void sample_frame(const VanmView& v, const VanmAnim& a, uint32_t f, float* rot, float* pos) {
    const uint32_t nb = v.bone_count();
    if (f >= a.frames) f = a.frames - 1;
    if (v.used) v.used[&a - v.anims] = 1;  // v0.54.7: which animations are ever used
    const uint8_t* flags = v.anim_base(a);  // v0.55: read on first use when the library is split
    if (!flags) {
        // Unreadable (a read error): the library's bind pose.
        for (uint32_t b = 0; b < nb; ++b) {
            memcpy(pos + b * 3, v.bones[b].pos, 12);
            memcpy(rot + b * 4, v.bones[b].quat, 16);
        }
        return;
    }
    const uint8_t* c = flags + (a.constants - a.channel_flags);
    const uint8_t* r = flags + (a.frame_data - a.channel_flags) + f * a.frame_stride;
    for (uint32_t b = 0; b < nb; ++b) {
        if (flags[b] & VANM_POS_ANIMATED) {
            memcpy(pos + b * 3, r, 12);
            r += 12;
        } else {
            memcpy(pos + b * 3, c, 12);
            c += 12;
        }
    }
    for (uint32_t b = 0; b < nb; ++b) {
        if (flags[b] & VANM_ROT_ANIMATED) {
            decode_q48s(r, rot + b * 4);
            r += 6;
        } else {
            decode_q48s(c, rot + b * 4);
            c += 6;
        }
    }
}

}  // namespace vchrfmt

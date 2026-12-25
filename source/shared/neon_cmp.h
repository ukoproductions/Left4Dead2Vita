// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.64.1 NEON float tests done on the bits.
//
// Without -ffast-math, GCC 15 turns the NEON float compare intrinsics (vcltq_f32 and the rest)
// into one VFP compare per lane, each moving its flags to the ARM side (seen in the disassembly
// of the props' quick look). On the Cortex-A9 such a move waits until all NEON work in flight is
// done, four times per compare. These give the same answer as the IEEE compare for every value
// that is not a NaN, in NEON integer instructions.
#pragma once

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>

namespace neoncmp {

// All ones in lanes where v < 0: the sign bit set and not -0 (-0 < 0 is false).
inline uint32x4_t lt_zero(float32x4_t v) {
    const int32x4_t i = vreinterpretq_s32_f32(v);
    return vandq_u32(vreinterpretq_u32_s32(vshrq_n_s32(i, 31)), vtstq_s32(i, vdupq_n_s32(0x7FFFFFFF)));
}

// All ones in lanes where v > 0, for v that cannot be below zero (a sum of squares): any bit set
// but the sign's.
inline uint32x4_t gt_zero_nonneg(float32x4_t v) {
    const int32x4_t i = vreinterpretq_s32_f32(v);
    return vtstq_s32(i, vdupq_n_s32(0x7FFFFFFF));
}

}  // namespace neoncmp
#endif

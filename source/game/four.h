// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 four numbers at a time for the collision tests: NEON on the Vita, SSE on the PC, so that the PC's tests go
// through the same code. Comparisons are made on the bits (see shared/neon_cmp.h for why).
#pragma once

#include <stdint.h>

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define L4D2VITA_FOUR 1
#elif defined(__SSE2__)
#include <emmintrin.h>
#define L4D2VITA_FOUR 1
#endif

#ifdef L4D2VITA_FOUR
namespace four {

// Four boxes, with bits that say what each is made of.
struct Boxes {
    float mn[3][4], mx[3][4];
    uint32_t bits[4], id[4];
};

#if defined(__ARM_NEON__) || defined(__ARM_NEON)

using V = float32x4_t;
constexpr uint32_t kLane = 8;  // so many bits a lane has in an answer
inline V all(float f) { return vdupq_n_f32(f); }
inline void store(float* p, V v) { vst1q_f32(p, v); }
inline V load(const float* p) { return vld1q_f32(p); }
inline V lower(V a, V b) { return vminq_f32(a, b); }
inline float least(V v) {
    const float32x2_t m = vpmin_f32(vget_low_f32(v), vget_high_f32(v));
    return vget_lane_f32(vpmin_f32(m, m), 0);
}
inline V mul(V a, V b) { return vmulq_f32(a, b); }
inline V add_mul(V a, V b, V c) { return vmlaq_f32(a, b, c); }  // (two roundings, as one after the other)
inline V sub(V a, V b) { return vsubq_f32(a, b); }
inline V by_sign(V s, V neg, V pos) { return vbslq_f32(vreinterpretq_u32_s32(vshrq_n_s32(vreinterpretq_s32_f32(s), 31)), neg, pos); }
// Four planes, x y z d each.
inline void planes(const float* p, V n[3], V* d) {
    const float32x4x4_t v = vld4q_f32(p);
    n[0] = v.val[0];
    n[1] = v.val[1];
    n[2] = v.val[2];
    *d = v.val[3];
}
// The lanes of a and those of b that are above 0.
inline void above(V a, V b, uint32_t* pa, uint32_t* pb) {
    const uint16x4_t x = vmovn_u32(vcgtq_s32(vreinterpretq_s32_f32(a), vdupq_n_s32(0)));
    const uint16x4_t y = vmovn_u32(vcgtq_s32(vreinterpretq_s32_f32(b), vdupq_n_s32(0)));
    const uint32x2_t r = vreinterpret_u32_u8(vmovn_u16(vcombine_u16(x, y)));
    *pa = vget_lane_u32(r, 0);
    *pb = vget_lane_u32(r, 1);
}
// The boxes that are not apart from lo..hi and have one of the bits of `mask`.
inline uint32_t touching(const Boxes& b, const V lo[3], const V hi[3], uint32_t mask) {
    const auto bits = [](V v) { return vreinterpretq_u32_f32(v); };
    uint32x4_t apart = vorrq_u32(bits(vsubq_f32(vld1q_f32(b.mx[0]), lo[0])), bits(vsubq_f32(hi[0], vld1q_f32(b.mn[0]))));
    apart = vorrq_u32(apart, vorrq_u32(bits(vsubq_f32(vld1q_f32(b.mx[1]), lo[1])), bits(vsubq_f32(hi[1], vld1q_f32(b.mn[1])))));
    apart = vorrq_u32(apart, vorrq_u32(bits(vsubq_f32(vld1q_f32(b.mx[2]), lo[2])), bits(vsubq_f32(hi[2], vld1q_f32(b.mn[2])))));
    const uint32x4_t at = vcgeq_s32(vreinterpretq_s32_u32(apart), vdupq_n_s32(0));
    const uint16x4_t r = vmovn_u32(vandq_u32(at, vtstq_u32(vld1q_u32(b.bits), vdupq_n_u32(mask))));
    return vget_lane_u32(vreinterpret_u32_u8(vmovn_u16(vcombine_u16(r, r))), 0);
}

#else

using V = __m128;
constexpr uint32_t kLane = 1;
inline V all(float f) { return _mm_set1_ps(f); }
inline void store(float* p, V v) { _mm_storeu_ps(p, v); }
inline V load(const float* p) { return _mm_loadu_ps(p); }
inline V lower(V a, V b) { return _mm_min_ps(a, b); }
inline float least(V v) {
    const V m = _mm_min_ps(v, _mm_movehl_ps(v, v));
    return _mm_cvtss_f32(_mm_min_ss(m, _mm_shuffle_ps(m, m, 1)));
}
inline V mul(V a, V b) { return _mm_mul_ps(a, b); }
inline V add_mul(V a, V b, V c) { return _mm_add_ps(a, _mm_mul_ps(b, c)); }
inline V sub(V a, V b) { return _mm_sub_ps(a, b); }
inline V by_sign(V s, V neg, V pos) {
    const V m = _mm_castsi128_ps(_mm_srai_epi32(_mm_castps_si128(s), 31));
    return _mm_or_ps(_mm_and_ps(m, neg), _mm_andnot_ps(m, pos));
}
inline void planes(const float* p, V n[3], V* d) {
    V a = _mm_loadu_ps(p), b = _mm_loadu_ps(p + 4), c = _mm_loadu_ps(p + 8), e = _mm_loadu_ps(p + 12);
    _MM_TRANSPOSE4_PS(a, b, c, e);
    n[0] = a;
    n[1] = b;
    n[2] = c;
    *d = e;
}
inline void above(V a, V b, uint32_t* pa, uint32_t* pb) {
    const auto gt = [](V v) { return static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(_mm_castps_si128(v), _mm_setzero_si128())))); };
    *pa = gt(a);
    *pb = gt(b);
}
inline uint32_t touching(const Boxes& b, const V lo[3], const V hi[3], uint32_t mask) {
    V apart = _mm_or_ps(_mm_sub_ps(_mm_loadu_ps(b.mx[0]), lo[0]), _mm_sub_ps(hi[0], _mm_loadu_ps(b.mn[0])));
    apart = _mm_or_ps(apart, _mm_or_ps(_mm_sub_ps(_mm_loadu_ps(b.mx[1]), lo[1]), _mm_sub_ps(hi[1], _mm_loadu_ps(b.mn[1]))));
    apart = _mm_or_ps(apart, _mm_or_ps(_mm_sub_ps(_mm_loadu_ps(b.mx[2]), lo[2]), _mm_sub_ps(hi[2], _mm_loadu_ps(b.mn[2]))));
    const __m128i none = _mm_cmpeq_epi32(_mm_and_si128(_mm_loadu_si128(reinterpret_cast<const __m128i*>(b.bits)), _mm_set1_epi32(static_cast<int>(mask))), _mm_setzero_si128());
    return 15u & ~static_cast<uint32_t>(_mm_movemask_ps(_mm_or_ps(apart, _mm_castsi128_ps(none))));
}

#endif

}  // namespace four
#endif

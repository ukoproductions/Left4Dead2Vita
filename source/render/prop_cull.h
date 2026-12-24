// v0.63.3: a quick first look at the prop instances against the view frustum, four at a time
// (NEON on the Vita, plain floats elsewhere), so the full per-instance test only runs on those that
// may be in view. It only ever says "outside" for a box that is outside every way of rounding: a
// plane has to leave the box's nearest corner more than `margin` units behind it, and the full
// test (rmath::aabb_outside, the same sums one at a time) then decides for every other box.
// Rounding of these sums is about 1/250 of a unit at 30,000 units out; the margin is 1 unit.
// The Cortex-A9 has no fused multiply-add (VFPv3), so both sides round each product.
#pragma once

#include <stdint.h>

#include "mat4.h"

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#include "../shared/neon_cmp.h"
#define PROP_CULL_NEON 1
#else
#define PROP_CULL_NEON 0
#endif

namespace render {

struct Box4 {  // four instance boxes, a coordinate at a time (no alignment promised: malloc'd, read with vld1q)
    float mnx[4], mny[4], mnz[4], mxx[4], mxy[4], mxz[4];
};

constexpr float kPreCullMargin = 1.f;

// v0.64.1 the frustum made ready once a frame for the quick look: each plane's coefficients and,
// for a, b and c, whether it is >= 0 as a lane mask. Before, each block of four boxes compared
// the 18 coefficients itself, and on the Cortex-A9 a float compare whose flags go to the ARM side
// waits until all NEON work in flight is done: 18 such waits a block, 846 blocks a frame on c1m1.
// The sums are the same products and additions in the same order, so the result is too.
struct Frustum4 {
    float a[6], b[6], c[6], d[6];  // d with kPreCullMargin added
    uint32_t sa[6], sb[6], sc[6];  // ~0u when the coefficient is >= 0
    float d0[6];                   // the plane's own d (box_outside)
};

inline Frustum4 prepare4(const rmath::Frustum& f) {
    Frustum4 r;
    for (int i = 0; i < 6; ++i) {
        const rmath::Plane& pl = f.p[i];
        r.a[i] = pl.a, r.b[i] = pl.b, r.c[i] = pl.c, r.d[i] = pl.d + kPreCullMargin;
        r.sa[i] = pl.a >= 0 ? ~0u : 0u, r.sb[i] = pl.b >= 0 ? ~0u : 0u, r.sc[i] = pl.c >= 0 ? ~0u : 0u;
        r.d0[i] = pl.d;
    }
    return r;
}

// v0.64.1 rmath::aabb_outside with the corner picked from the prepared signs: the same products
// and sums in the same order (so the same answer), one float compare a plane instead of four.
inline bool box_outside(const Frustum4& f, const float mn[3], const float mx[3]) {
    for (int i = 0; i < 6; ++i) {
        const float x = f.sa[i] ? mx[0] : mn[0];
        const float y = f.sb[i] ? mx[1] : mn[1];
        const float z = f.sc[i] ? mx[2] : mn[2];
        if (f.a[i] * x + f.b[i] * y + f.c[i] * z + f.d0[i] < 0) return true;
    }
    return false;
}

#if PROP_CULL_NEON
// Lane k all ones: box k is wholly behind one of the planes by more than kPreCullMargin.
inline uint32x4_t outside4_lanes(const Box4& b, const Frustum4& f) {
    const float32x4_t mnx = vld1q_f32(b.mnx), mny = vld1q_f32(b.mny), mnz = vld1q_f32(b.mnz);
    const float32x4_t mxx = vld1q_f32(b.mxx), mxy = vld1q_f32(b.mxy), mxz = vld1q_f32(b.mxz);
    uint32x4_t out = vdupq_n_u32(0);
    for (int i = 0; i < 6; ++i) {
        float32x4_t dot = vmulq_n_f32(vbslq_f32(vdupq_n_u32(f.sa[i]), mxx, mnx), f.a[i]);
        dot = vmlaq_n_f32(dot, vbslq_f32(vdupq_n_u32(f.sb[i]), mxy, mny), f.b[i]);
        dot = vmlaq_n_f32(dot, vbslq_f32(vdupq_n_u32(f.sc[i]), mxz, mnz), f.c[i]);
        dot = vaddq_f32(dot, vdupq_n_f32(f.d[i]));
        out = vorrq_u32(out, neoncmp::lt_zero(dot));  // dot < 0, in NEON (neon_cmp.h)
    }
    return out;
}
#endif

// Bit k set: box k is wholly behind one of the frustum's planes by more than kPreCullMargin.
inline uint32_t outside4(const Box4& b, const Frustum4& f) {
#if PROP_CULL_NEON
    static const uint32_t kBit[4] = {1u, 2u, 4u, 8u};
    const uint32x4_t m = vandq_u32(outside4_lanes(b, f), vld1q_u32(kBit));
    const uint32x2_t h = vorr_u32(vget_low_u32(m), vget_high_u32(m));
    return vget_lane_u32(h, 0) | vget_lane_u32(h, 1);
#else
    uint32_t out = 0;
    for (int k = 0; k < 4; ++k)
        for (int i = 0; i < 6; ++i) {
            const float x = f.sa[i] ? b.mxx[k] : b.mnx[k];
            const float y = f.sb[i] ? b.mxy[k] : b.mny[k];
            const float z = f.sc[i] ? b.mxz[k] : b.mnz[k];
            if (f.a[i] * x + f.b[i] * y + f.c[i] * z + f.d[i] < 0) {
                out |= 1u << k;
                break;
            }
        }
    return out;
#endif
}

inline uint32_t outside4(const Box4& b, const rmath::Frustum& f) { return outside4(b, prepare4(f)); }

// v0.64.1 up to 8 blocks (32 boxes): bit 4 x block + k for box k of each block, gathered in NEON
// and moved to the ARM side once (it was twice a block).
inline uint32_t outside32(const Box4* b, uint32_t blocks, const Frustum4& f) {
#if PROP_CULL_NEON
    static const uint32_t kBit[4] = {1u, 2u, 4u, 8u};
    uint32x4_t bit = vld1q_u32(kBit), acc = vdupq_n_u32(0);
    for (uint32_t k = 0; k < blocks; ++k) {
        acc = vorrq_u32(acc, vandq_u32(outside4_lanes(b[k], f), bit));
        bit = vshlq_n_u32(bit, 4);
    }
    const uint32x2_t h = vorr_u32(vget_low_u32(acc), vget_high_u32(acc));
    return vget_lane_u32(h, 0) | vget_lane_u32(h, 1);
#else
    uint32_t out = 0;
    for (uint32_t k = 0; k < blocks; ++k) out |= outside4(b[k], f) << (4 * k);
    return out;
#endif
}

}  // namespace render

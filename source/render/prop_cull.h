// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.63.3: a quick first look at the prop instances against the view frustum, four at a time
// (NEON on the Vita, plain floats elsewhere), so the full per-instance test only runs on those that
// may be in view. It only ever says "outside" for a box that is outside every way of rounding: a
// plane has to leave the box's nearest corner more than `margin` units behind it, and the full
// test (rmath::aabb_outside, the same sums one at a time) then decides for every other box.
// Rounding of these sums is about 1/250 of a unit at 30,000 units out; the margin is 1 unit.
// The Cortex-A9 has no fused multiply-add (VFPv3), so both sides round each product.
#pragma once

#include <stdint.h>
#include <string.h>

#include <algorithm>
#include <utility>
#include <vector>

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

// v0.67.0 all the boxes, neighbours side by side (in the order of a Morton curve through their middles), with a box
// round every 32: one look at that drops most of a map. Looking at each of 2,500 to 3,400 boxes took 0.8 to 1.3 ms of
// every frame on a Vita at 500 MHz (the logs of 0.66.0). A box round others leaves the frustum only when they all have
// (its nearest corner is at least as near as theirs, and the margin takes the rounding), so the answer is the same.
class BoxGroups {
public:
    bool ok() const { return !order_.empty(); }
    void clear() {
        order_.clear();
        box_.clear();
        group_.clear();
    }
    // `get(i, mn, mx)` gives box i.
    template <class Get>
    void make(uint32_t count, const Get& get) {
        clear();
        if (!count || count > 65535) return;
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, mn[3], mx[3];
        for (uint32_t i = 0; i < count; ++i) {
            get(i, mn, mx);
            for (int a = 0; a < 3; ++a) {
                const float m = (mn[a] + mx[a]) * 0.5f;
                lo[a] = m < lo[a] ? m : lo[a];
                hi[a] = m > hi[a] ? m : hi[a];
            }
        }
        const float most = std::max(std::max(hi[0] - lo[0], hi[1] - lo[1]), std::max(hi[2] - lo[2], 1.f));
        std::vector<std::pair<uint32_t, uint16_t>> key(count);
        for (uint32_t i = 0; i < count; ++i) {
            get(i, mn, mx);
            uint32_t code = 0;
            for (int a = 0; a < 3; ++a) {
                uint32_t q = static_cast<uint32_t>(((mn[a] + mx[a]) * 0.5f - lo[a]) / most * 1023.f) & 1023u;
                for (int bit = 0; bit < 10; ++bit) code |= (q >> bit & 1u) << (bit * 3 + a);
            }
            key[i] = {code, static_cast<uint16_t>(i)};
        }
        std::sort(key.begin(), key.end());
        const uint32_t words = (count + 31) / 32;
        order_.resize(count);
        box_.assign((count + 3) / 4, Box4());
        group_.assign((words + 3) / 4, Box4());
        for (uint32_t g = 0; g < words; ++g) {
            Box4& out = group_[g / 4];
            const uint32_t lane = g % 4;
            out.mnx[lane] = out.mny[lane] = out.mnz[lane] = 1e30f;
            out.mxx[lane] = out.mxy[lane] = out.mxz[lane] = -1e30f;
            for (uint32_t at = g * 32; at < count && at < g * 32 + 32; ++at) {
                order_[at] = key[at].second;
                get(key[at].second, mn, mx);
                put(&box_[at / 4], at % 4, mn, mx);
                out.mnx[lane] = std::min(out.mnx[lane], mn[0]), out.mxx[lane] = std::max(out.mxx[lane], mx[0]);
                out.mny[lane] = std::min(out.mny[lane], mn[1]), out.mxy[lane] = std::max(out.mxy[lane], mx[1]);
                out.mnz[lane] = std::min(out.mnz[lane], mn[2]), out.mxz[lane] = std::max(out.mxz[lane], mx[2]);
            }
        }
    }
    // A bit for each box, in the boxes' own order: set where it may be in view.
    void look(const Frustum4& f, uint32_t* keep) const {
        const uint32_t count = static_cast<uint32_t>(order_.size()), words = (count + 31) / 32;
        memset(keep, 0, words * sizeof *keep);
        for (uint32_t first = 0; first < words; first += 32) {
            uint32_t in = kept(&group_[first / 4], words - first, f);
            for (; in; in &= in - 1) {
                const uint32_t w = first + static_cast<uint32_t>(__builtin_ctz(in));
                for (uint32_t k = kept(&box_[w * 8], count - w * 32, f); k; k &= k - 1) {
                    const uint32_t i = order_[w * 32 + static_cast<uint32_t>(__builtin_ctz(k))];
                    keep[i / 32] |= 1u << (i % 32);
                }
            }
        }
    }

private:
    static void put(Box4* b, uint32_t k, const float mn[3], const float mx[3]) {
        b->mnx[k] = mn[0], b->mny[k] = mn[1], b->mnz[k] = mn[2];
        b->mxx[k] = mx[0], b->mxy[k] = mx[1], b->mxz[k] = mx[2];
    }
    // Which of the next `left` boxes (32 at most) may be in view.
    static uint32_t kept(const Box4* b, uint32_t left, const Frustum4& f) {
        const uint32_t n = left < 32 ? left : 32;
        return ~outside32(b, (n + 3) / 4, f) & (n == 32 ? ~0u : (1u << n) - 1u);
    }
    std::vector<uint16_t> order_;
    std::vector<Box4> box_, group_;
};

}  // namespace render

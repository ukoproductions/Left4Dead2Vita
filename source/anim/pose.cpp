// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pose.h"

#include "jiggle.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "vanm_sample.h"

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#include "../shared/neon_cmp.h"
#define POSE_NEON 1
#else
#define POSE_NEON 0
#endif

namespace anim {

// v0.63.3: NEON for the bone blends and the 3x4 products. Each lane is one bone (or one column),
// and does the scalar code's sums in the scalar code's order; square roots and divisions stay
// scalar. The Vita's VFP runs with flush-to-zero and default NaN (fpscr 0x03000000 bits, read
// at start-up), which is how NEON always runs, and the Cortex-A9 has no fused multiply-add, so
// the results are the same bits. check_simd() tests that at start-up and turns this off if not.
namespace {
bool g_neon = POSE_NEON != 0;     // in use
bool g_neon_ok = POSE_NEON != 0;  // passed check_simd
}

PoseScratch& default_scratch() {
    static PoseScratch s;
    return s;
}

uint32_t bind(const vchrfmt::VchrView& body, const vchrfmt::VanmView& lib, int16_t* map) {
    uint32_t bound = 0;
    const uint32_t nb = body.header->bones.count, nl = lib.bone_count();
    for (uint32_t b = 0; b < nb; ++b) {
        map[b] = -1;
        const char* name = body.str(body.bones[b].name);
        for (uint32_t k = 0; k < nl; ++k)
            if (strcmp(name, lib.str(lib.bones[k].name)) == 0) {
                map[b] = static_cast<int16_t>(k);
                ++bound;
                break;
            }
    }
    return bound;
}

void bind_pose(const vchrfmt::VchrView& body, Pose* out) {
    const uint32_t nb = body.header->bones.count;
    for (uint32_t b = 0; b < nb && b < kMaxBones; ++b) {
        memcpy(out->rot + b * 4, body.bones[b].quat, 16);
        memcpy(out->pos + b * 3, body.bones[b].pos, 12);
    }
}

void nlerp(const float a[4], const float b[4], float s, float out[4]) {
    const float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    const float sb = d < 0 ? -s : s, sa = 1.0f - s;
    float l = 0;
    for (int k = 0; k < 4; ++k) {
        out[k] = a[k] * sa + b[k] * sb;
        l += out[k] * out[k];
    }
    l = l > 0 ? 1.0f / sqrtf(l) : 1.0f;
    for (int k = 0; k < 4; ++k) out[k] *= l;
}

void sample(const vchrfmt::VanmView& lib, const vchrfmt::VanmAnim& a, float cycle, bool loop, const int16_t* map,
            uint32_t body_bones, Pose* out) {
    const uint32_t nl = lib.bone_count();
    if (nl > kMaxBones) return;
    if (loop) cycle -= floorf(cycle);
    else cycle = cycle < 0 ? 0 : cycle > 1 ? 1 : cycle;
    // Source maps cycle 0..1 onto frames 0..numframes-1 (the last frame repeats the first in
    // looping animations).
    const float f = cycle * static_cast<float>(a.frames > 1 ? a.frames - 1 : 0);
    uint32_t f0 = static_cast<uint32_t>(f);
    if (f0 >= a.frames) f0 = a.frames - 1;
    const uint32_t f1 = f0 + 1 < a.frames ? f0 + 1 : f0;
    const float s = f - static_cast<float>(f0);
    static float r0[kMaxBones * 4], p0[kMaxBones * 3], r1[kMaxBones * 4], p1[kMaxBones * 3];
    vchrfmt::sample_frame(lib, a, f0, r0, p0);
    if (f1 != f0 && s > 0) vchrfmt::sample_frame(lib, a, f1, r1, p1);
    for (uint32_t b = 0; b < body_bones && b < kMaxBones; ++b) {
        const int k = map[b];
        if (k < 0) continue;
        float* R = out->rot + b * 4;
        float* P = out->pos + b * 3;
        if (f1 != f0 && s > 0) {
            nlerp(r0 + k * 4, r1 + k * 4, s, R);
            for (int c = 0; c < 3; ++c) P[c] = p0[k * 3 + c] + (p1[k * 3 + c] - p0[k * 3 + c]) * s;
        } else {
            memcpy(R, r0 + k * 4, 16);
            memcpy(P, p0 + k * 3, 12);
        }
    }
}

void quat_to_matrix(const float q[4], const float t[3], float m[12]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    m[0] = 1 - 2 * y * y - 2 * z * z;
    m[1] = 2 * x * y - 2 * w * z;
    m[2] = 2 * x * z + 2 * w * y;
    m[3] = t[0];
    m[4] = 2 * x * y + 2 * w * z;
    m[5] = 1 - 2 * x * x - 2 * z * z;
    m[6] = 2 * y * z - 2 * w * x;
    m[7] = t[1];
    m[8] = 2 * x * z - 2 * w * y;
    m[9] = 2 * y * z + 2 * w * x;
    m[10] = 1 - 2 * x * x - 2 * y * y;
    m[11] = t[2];
}

namespace {
void mul34_scalar(const float a[12], const float b[12], float o[12]) {
    for (int r = 0; r < 3; ++r) {
        const float* A = a + r * 4;
        for (int c = 0; c < 4; ++c) o[r * 4 + c] = A[0] * b[c] + A[1] * b[4 + c] + A[2] * b[8 + c];
        o[r * 4 + 3] += A[3];
    }
}

#if POSE_NEON
// A row of o is a row of a times b: the columns in the four lanes. The scalar code adds A[3] to
// the last column only; here every lane gets an add, the others of -0, which leaves any value
// as it is (-0 included), so the bits match without moving lane 3 out of NEON and back.
void mul34_neon(const float a[12], const float b[12], float o[12]) {
    const float32x4_t b0 = vld1q_f32(b), b1 = vld1q_f32(b + 4), b2 = vld1q_f32(b + 8);
    const uint32x4_t last = vsetq_lane_u32(0xFFFFFFFFu, vdupq_n_u32(0), 3);
    const float32x4_t minus_zero = vdupq_n_f32(-0.0f);
    for (int r = 0; r < 3; ++r) {
        const float32x4_t A = vld1q_f32(a + r * 4);
        const float32x2_t lo = vget_low_f32(A), hi = vget_high_f32(A);
        float32x4_t row = vmulq_lane_f32(b0, lo, 0);
        row = vmlaq_lane_f32(row, b1, lo, 1);
        row = vmlaq_lane_f32(row, b2, hi, 0);
        row = vaddq_f32(row, vbslq_f32(last, A, minus_zero));
        vst1q_f32(o + r * 4, row);
    }
}
#endif

#if POSE_NEON
// v0.64.1 the VFP's square root (IEEE, as sqrtf's), without the errno test sqrtf has for a
// value below zero (a compare and a flag move per call).
inline float vfp_sqrt(float x) {
    float r;
    __asm__("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x));
    return r;
}
#endif

// nl bones of a pose: rotations a = nlerp(a, b, s), positions a += (b - a) * s.
void lerp_bones(float* arot, float* apos, const float* brot, const float* bpos, float s, uint32_t nl, bool neon) {
    uint32_t k = 0;
#if POSE_NEON
    if (neon) {
        const float sa = 1.0f - s;
        const float32x4_t vs = vdupq_n_f32(s), vns = vdupq_n_f32(-s);
        for (; k + 4 <= nl; k += 4) {
            const float32x4x4_t A = vld4q_f32(arot + k * 4), B = vld4q_f32(brot + k * 4);  // x y z w of 4 bones
            float32x4_t d = vmulq_f32(A.val[0], B.val[0]);
            d = vmlaq_f32(d, A.val[1], B.val[1]);
            d = vmlaq_f32(d, A.val[2], B.val[2]);
            d = vmlaq_f32(d, A.val[3], B.val[3]);
            // v0.64.1 d < 0 on the bits (neon_cmp.h): vcltq_f32 compiled to four VFP compares.
            const float32x4_t sb = vbslq_f32(neoncmp::lt_zero(d), vns, vs);
            float32x4x4_t O;
            for (int c = 0; c < 4; ++c) O.val[c] = vmlaq_f32(vmulq_n_f32(A.val[c], sa), B.val[c], sb);
            float32x4_t l = vmulq_f32(O.val[0], O.val[0]);
            l = vmlaq_f32(l, O.val[1], O.val[1]);
            l = vmlaq_f32(l, O.val[2], O.val[2]);
            l = vmlaq_f32(l, O.val[3], O.val[3]);
            // v0.64.1 the scalar code's l > 0 ? 1 / sqrt(l) : 1 without a compare per lane: l is a
            // sum of squares, so l > 0 is any bit but the sign's (neon_cmp.h); 1 / sqrt(l) is the
            // same two VFP instructions (sqrt(0) gives 1 / 0, replaced by 1).
            const uint32x4_t lpos = neoncmp::gt_zero_nonneg(l);
            float lv[4];
            vst1q_f32(lv, l);
            for (int j = 0; j < 4; ++j) lv[j] = 1.0f / vfp_sqrt(lv[j]);
            const float32x4_t li = vbslq_f32(lpos, vld1q_f32(lv), vdupq_n_f32(1.0f));
            for (int c = 0; c < 4; ++c) O.val[c] = vmulq_f32(O.val[c], li);
            vst4q_f32(arot + k * 4, O);
            float32x4x3_t P = vld3q_f32(apos + k * 3);
            const float32x4x3_t Q = vld3q_f32(bpos + k * 3);
            for (int c = 0; c < 3; ++c) P.val[c] = vmlaq_f32(P.val[c], vsubq_f32(Q.val[c], P.val[c]), vs);
            vst3q_f32(apos + k * 3, P);
        }
    }
#else
    (void)neon;
#endif
    for (; k < nl; ++k) {
        nlerp(arot + k * 4, brot + k * 4, s, arot + k * 4);
        for (int c = 0; c < 3; ++c) apos[k * 3 + c] += (bpos[k * 3 + c] - apos[k * 3 + c]) * s;
    }
}
}  // namespace

bool check_simd(char* report, size_t n) {
#if POSE_NEON
    // Quaternions of every sign and size, blend weights across 0..1, matrices of every scale.
    uint32_t r = 0x2545F491u;
    auto u = [&]() {
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        return static_cast<float>(r >> 8) / 16777216.f * 2.f - 1.f;
    };
    static float a[kMaxBones * 4], ap[kMaxBones * 3], b[kMaxBones * 4], bp[kMaxBones * 3], c[kMaxBones * 4], cp[kMaxBones * 3];
    uint32_t lerps = 0, products = 0, differ = 0;
    // Products and sums below the smallest normal float: equal only if the VFP flushes them to
    // zero as NEON does (the Vita's fpscr has FZ and DN set).
    {
        const float x[12] = {1e-20f, 3e-19f, -2e-20f, 1e-30f, 0.5f, 1e-21f, 1, 0, -1e-19f, 1e-20f, 1e-25f, -1e-37f};
        const float y[12] = {1e-20f, -1e-19f, 4e-20f, 2e-38f, 1e-19f, 2e-20f, 1e-21f, 1e-37f, 1, -1e-20f, 3e-19f, 1};
        // and sums that come out as -0 (a -0 must stay -0)
        const float nx[12] = {-1, 1, 1, -0.0f, 1, -1, 0, 0, 0, 0, -1, -0.0f};
        const float ny[12] = {0, 0, 0, 0, -0.0f, -0.0f, 0, -0.0f, -0.0f, 0, -0.0f, -0.0f};
        float n1[12], n2[12];
        mul34_neon(nx, ny, n1);
        mul34_scalar(nx, ny, n2);
        differ += memcmp(n1, n2, sizeof n1) != 0;
        ++products;
        float o1[12], o2[12];
        mul34_neon(x, y, o1);
        mul34_scalar(x, y, o2);
        differ += memcmp(o1, o2, sizeof o1) != 0;
        ++products;
        float qa[8] = {1e-20f, 2e-20f, 1, 3e-21f, 0.7f, 1e-19f, 0.7f, -1e-20f}, qb[8] = {1e-20f, -1e-19f, 1, 1e-20f, 0.7f, 1e-20f, 0.7f, 2e-20f};
        float qc[8], pa[6] = {1e-20f, 1e-37f, 2, 0, 1e-38f, -1e-38f}, pb[6] = {2e-20f, 3e-37f, 2, 1e-38f, 0, 1e-38f}, pc[6];
        memcpy(qc, qa, sizeof qa);
        memcpy(pc, pa, sizeof pa);
        lerp_bones(qa, pa, qb, pb, 1e-19f, 2, true);
        lerp_bones(qc, pc, qb, pb, 1e-19f, 2, false);
        differ += memcmp(qa, qc, sizeof qa) != 0 || memcmp(pa, pc, sizeof pa) != 0;
        lerps += 2;
    }
    for (int round = 0; round < 64; ++round) {
        const uint32_t nl = 1 + static_cast<uint32_t>(round * 7) % kMaxBones;
        for (uint32_t k = 0; k < nl * 4; ++k) a[k] = u(), b[k] = u() * (round % 3 ? 1.f : 1e-3f);
        for (uint32_t k = 0; k < nl * 3; ++k) ap[k] = u() * 500.f, bp[k] = u() * 500.f;
        const float s = round % 5 == 0 ? 1.f : (u() + 1.f) * 0.5f;
        memcpy(c, a, nl * 16);
        memcpy(cp, ap, nl * 12);
        lerp_bones(a, ap, b, bp, s, nl, true);
        lerp_bones(c, cp, b, bp, s, nl, false);
        differ += memcmp(a, c, nl * 16) != 0 || memcmp(ap, cp, nl * 12) != 0;
        lerps += nl;
        for (int m = 0; m < 16; ++m) {
            float x[12], y[12], o1[12], o2[12];
            for (int k = 0; k < 12; ++k) x[k] = u() * (k % 4 == 3 ? 900.f : 1.f), y[k] = u() * (k % 4 == 3 ? 40.f : 1.f);
            mul34_neon(x, y, o1);
            mul34_scalar(x, y, o2);
            differ += memcmp(o1, o2, sizeof o1) != 0;
            ++products;
        }
    }
    uint32_t fpscr = 0;
#if defined(__arm__)
    asm volatile("vmrs %0, fpscr" : "=r"(fpscr));
#endif
    g_neon = g_neon_ok = differ == 0;
    snprintf(report, n, "anim: NEON bone blends and matrix products %s the scalar code (%u bones, %u products, fpscr %08x)%s",
             differ ? "DIFFER from" : "match", lerps, products, static_cast<unsigned>(fpscr), differ ? ": scalar used" : ", bit for bit");
    return differ == 0;
#else
    snprintf(report, n, "anim: no NEON in this build (scalar bone blends)");
    return true;
#endif
}

bool set_simd(bool on) {
    const bool was = g_neon;
    g_neon = on && g_neon_ok;
    return was;
}

bool simd_on() { return g_neon; }

void mul34(const float a[12], const float b[12], float o[12]) {
#if POSE_NEON
    if (g_neon) {
        mul34_neon(a, b, o);
        return;
    }
#endif
    for (int r = 0; r < 3; ++r) {
        const float* A = a + r * 4;
        for (int c = 0; c < 4; ++c) o[r * 4 + c] = A[0] * b[c] + A[1] * b[4 + c] + A[2] * b[8 + c];
        o[r * 4 + 3] += A[3];
    }
}

void skin_matrices(const vchrfmt::VchrView& body, const Pose& pose, const float model[12], float* out, PoseScratch* scratch, jiggle::Body* swing) {
    const uint32_t nb = body.header->bones.count;
    float* world = (scratch ? scratch : &default_scratch())->world;
    float local[12];
    const uint32_t swinging = !swing ? 0 : body.jiggle_count < jiggle::Body::kMax ? body.jiggle_count : jiggle::Body::kMax;
    uint32_t next = 0;
    for (uint32_t b = 0; b < nb && b < kMaxBones; ++b) {
        quat_to_matrix(pose.rot + b * 4, pose.pos + b * 3, local);
        const int p = body.bones[b].parent;
        mul34(p >= 0 ? world + p * 12 : model, local, world + b * 12);
        if (next < swinging && static_cast<uint32_t>(body.jiggles[next].bone) == b) {
            memcpy(local, world + b * 12, sizeof local);
            jiggle::step(body.jiggles[next], swing->s[next], swing->now, local, world + b * 12);
            ++next;
        }
        mul34(world + b * 12, body.bones[b].pose_to_bone, out + b * 12);
    }
}

}  // namespace anim

// ---------------------------------------------------------------------------------------
// Sequence composition. Follows the engine's bone setup (bone_setup.cpp: AccumulatePose,
// AddSequenceLayers, CalcPoseSingle, SlerpBones, Studio_LocalPoseParameter, Studio_CPS).

namespace anim {
namespace {

constexpr int kMaxDepth = kMaxLayerDepth;
using LibPose = PoseScratch::LibPose;
constexpr uint32_t kStudioDelta = 0x4, kStudioPost = 0x10, kStudioCyclePose = 0x80;
constexpr uint32_t kAlSpline = 0x40, kAlXFade = 0x80, kAlNoBlend = 0x200, kAlLocal = 0x1000, kAlPose = 0x4000;


// One animation at `cycle` in library bone space, frames interpolated as sample() does.
void sample_lib(const vchrfmt::VanmView& lib, const vchrfmt::VanmAnim& a, float cycle, bool loop, LibPose* out, PoseScratch& sc) {
    if (loop) cycle -= floorf(cycle);
    else cycle = cycle < 0 ? 0 : cycle > 1 ? 1 : cycle;
    const float f = cycle * static_cast<float>(a.frames > 1 ? a.frames - 1 : 0);
    uint32_t f0 = static_cast<uint32_t>(f);
    if (f0 >= a.frames) f0 = a.frames - 1;
    const uint32_t f1 = f0 + 1 < a.frames ? f0 + 1 : f0;
    const float s = f - static_cast<float>(f0);
    vchrfmt::sample_frame(lib, a, f0, out->rot, out->pos);
    ++sc.counters.frames_decoded;
    if (f1 == f0 || s <= 0) return;
    ++sc.counters.frames_decoded;
    float* r1 = sc.next.rot;
    float* p1 = sc.next.pos;
    vchrfmt::sample_frame(lib, a, f1, r1, p1);
    lerp_bones(out->rot, out->pos, r1, p1, s, lib.bone_count(), g_neon);
}

void blend_lib(LibPose* a, const LibPose& b, float s, uint32_t nl) {  // a = lerp(a, b, s)
    if (s <= 0) return;
    lerp_bones(a->rot, a->pos, b.rot, b.pos, s, nl, g_neon);
}

// Grid cell index and fraction along one axis (Studio_LocalPoseParameter). Pose keys hold the
// parameter value of each column / row; looping parameters (angles) wrap first.
void axis(const vchrfmt::VanmView& lib, const vchrfmt::VanmSequence& s, int k, const float* params, uint32_t* index, float* frac) {
    *index = 0;
    *frac = 0;
    const uint32_t n = s.group[k];
    if (n < 2 || s.param[k] < 0) return;
    const vchrfmt::VanmPoseParam& pp = lib.pose_params[s.param[k]];
    float v = params[s.param[k]];
    if (pp.loop != 0) {
        const float wrap = (pp.start + pp.end) * 0.5f + pp.loop * 0.5f, shift = pp.loop - wrap;
        v -= pp.loop * floorf((v + shift) / pp.loop);
    }
    const float* key = lib.pose_keys(s) + (k ? s.group[0] : 0);
    for (uint32_t i = 0; i + 1 < n; ++i) {
        const float d = key[i + 1] - key[i];
        float f = d != 0 ? (v - key[i]) / d : 0.f;
        if (f <= 1.f || i + 2 == n) {
            *index = i;
            *frac = f < 0 ? 0 : f > 1 ? 1 : f;
            return;
        }
    }
}

// The four grid cells around the parameters and their weights (Studio_SeqAnims).
void cells(const vchrfmt::VanmView& lib, const vchrfmt::VanmSequence& s, const float* params, uint16_t anim[4], float w[4],
           float* s0, float* s1) {
    uint32_t i0, i1;
    axis(lib, s, 0, params, &i0, s0);
    axis(lib, s, 1, params, &i1, s1);
    const uint16_t* g = lib.grid(s);
    const uint32_t gx = s.group[0], x1 = i0 + 1 < gx ? i0 + 1 : i0, y1 = i1 + 1 < s.group[1] ? i1 + 1 : i1;
    anim[0] = g[i1 * gx + i0];
    anim[1] = g[i1 * gx + x1];
    anim[2] = g[y1 * gx + i0];
    anim[3] = g[y1 * gx + x1];
    w[0] = (1 - *s0) * (1 - *s1);
    w[1] = *s0 * (1 - *s1);
    w[2] = (1 - *s0) * *s1;
    w[3] = *s0 * *s1;
}

// Sequence `seq` without its layers, in library space (CalcPoseSingle).
void sequence_pose(const vchrfmt::VanmView& lib, const vchrfmt::VanmSequence& s, float cycle, const float* params, int depth,
                   PoseScratch& sc) {
    uint16_t an[4];
    float w[4], s0, s1;
    cells(lib, s, params, an, w, &s0, &s1);
    const bool loop = (s.flags & vchrfmt::VANMS_LOOPING) != 0;
    const uint32_t nl = lib.bone_count();
    LibPose* out = &sc.cell[depth][0];
    sample_lib(lib, lib.anims[an[0]], cycle, loop, out, sc);
    if (s0 > 0) {
        sample_lib(lib, lib.anims[an[1]], cycle, loop, &sc.cell[depth][1], sc);
        blend_lib(out, sc.cell[depth][1], s0, nl);
    }
    if (s1 > 0) {
        LibPose* row = &sc.cell[depth][1];
        sample_lib(lib, lib.anims[an[2]], cycle, loop, row, sc);
        if (s0 > 0) {
            sample_lib(lib, lib.anims[an[3]], cycle, loop, &sc.cell[depth][2], sc);
            blend_lib(row, sc.cell[depth][2], s0, nl);
        }
        blend_lib(out, *row, s1, nl);
    }
}

float normalized(const vchrfmt::VanmView& lib, int p, const float* params) {
    const vchrfmt::VanmPoseParam& pp = lib.pose_params[p];
    return pp.end != pp.start ? (params[p] - pp.start) / (pp.end - pp.start) : 0.f;
}

// Hamilton product p * q (x y z w), q first aligned to p (QuaternionMult).
void qmul(const float p[4], const float qin[4], float out[4]) {
    float q[4] = {qin[0], qin[1], qin[2], qin[3]};
    if (p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3] < 0)
        for (float& c : q) c = -c;
    const float r[4] = {p[0] * q[3] + p[3] * q[0] + p[1] * q[2] - p[2] * q[1], p[1] * q[3] + p[3] * q[1] + p[2] * q[0] - p[0] * q[2],
                        p[2] * q[3] + p[3] * q[2] + p[0] * q[1] - p[1] * q[0], p[3] * q[3] - p[0] * q[0] - p[1] * q[1] - p[2] * q[2]};
    memcpy(out, r, 16);
}

// q raised to the power s, for s in 0..1 (QuaternionScale).
void qscale(const float p[4], float s, float out[4]) {
    float sinom = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
    if (sinom > 1.f) sinom = 1.f;
    const float sinsom = sinf(asinf(sinom) * s), t = sinsom / (sinom + 1.1920929e-7f);
    out[0] = p[0] * t;
    out[1] = p[1] * t;
    out[2] = p[2] * t;
    float r = 1.f - sinsom * sinsom;
    r = r < 0 ? 0 : sqrtf(r);
    out[3] = p[3] < 0 ? -r : r;
}

void accumulate_at(const vchrfmt::VanmView& lib, int seq, float cycle, float weight, const float* params, const int16_t* map,
                   uint32_t body_bones, Pose* pose, int depth, PoseScratch& sc);

// Auto layers (AddSequenceLayers / AddLocalLayers).
void add_layers(const vchrfmt::VanmView& lib, const vchrfmt::VanmSequence& s, float cycle, float weight, const float* params,
                const int16_t* map, uint32_t body_bones, Pose* pose, int depth, bool local, PoseScratch& sc) {
    for (uint32_t i = 0; i < s.layer_count; ++i) {
        const vchrfmt::VanmLayer& L = lib.layers[s.layer_first + i];
        if (((L.flags & kAlLocal) != 0) != local || L.sequence < 0) continue;
        float lcycle = cycle, lweight = weight;
        // v0.66.6 [Data] in a sequence of one frame the ramp is 0 / 0, not a number (the rescue tug's): it is on all the time.
        if (L.start != L.end && L.start == L.start && L.end == L.end) {
            const float index = (L.flags & kAlPose) ? (L.pose >= 0 ? params[L.pose] : 0.f) : cycle;
            if (index < L.start || index >= L.end) continue;
            float w = 1.f;
            if (index < L.peak && L.start != L.peak) w = (index - L.start) / (L.peak - L.start);
            else if (index > L.tail && L.end != L.tail) w = (L.end - index) / (L.end - L.tail);
            if (L.flags & kAlSpline) w = w * w * (3.f - 2.f * w);
            if ((L.flags & kAlXFade) && index > L.tail) lweight = (w * weight) / (1 - weight + w * weight);
            else if (L.flags & kAlNoBlend) lweight = w;
            else lweight = weight * w;
            if (!(L.flags & kAlPose)) lcycle = (cycle - L.start) / (L.end - L.start);
        }
        accumulate_at(lib, L.sequence, lcycle, lweight, params, map, body_bones, pose, depth + 1, sc);
    }
}

void accumulate_at(const vchrfmt::VanmView& lib, int seq, float cycle, float weight, const float* params, const int16_t* map,
                   uint32_t body_bones, Pose* pose, int depth, PoseScratch& sc) {
    if (weight <= 0 || depth >= kMaxDepth || seq < 0 || static_cast<uint32_t>(seq) >= lib.header->sequences.count ||
        lib.bone_count() > kMaxBones || lib.header->pose_params.count > kMaxPoseParams)
        return;
    const vchrfmt::VanmSequence& s = lib.sequences[seq];
    ++sc.counters.sequences;
    if (weight > 1) weight = 1;
    float c = cycle;
    if ((s.flags & kStudioCyclePose) && s.cycle_pose >= 0) c = normalized(lib, s.cycle_pose, params);
    sequence_pose(lib, s, c, params, depth, sc);
    const LibPose& src = sc.cell[depth][0];
    const float* bw = lib.bone_weights(s);
    const bool delta = (s.flags & kStudioDelta) != 0, post = (s.flags & kStudioPost) != 0;
    for (uint32_t b = 0; b < body_bones && b < kMaxBones; ++b) {
        const int k = map[b];
        if (k < 0) continue;
        const float s2 = weight * (bw ? bw[k] : 1.f);
        if (s2 <= 0) continue;
        float* R = pose->rot + b * 4;
        float* P = pose->pos + b * 3;
        const float* r2 = src.rot + k * 4;
        const float* p2 = src.pos + k * 3;
        if (delta) {  // SlerpBones, additive
            ++sc.counters.bone_deltas;
            float d[4];
            qscale(r2, s2, d);
            if (post) qmul(R, d, R);   // QuaternionMA: q1 * delta^s
            else qmul(d, R, R);        // QuaternionSM: delta^s * q1
            const float l = 1.f / sqrtf(R[0] * R[0] + R[1] * R[1] + R[2] * R[2] + R[3] * R[3]);
            for (int j = 0; j < 4; ++j) R[j] *= l;
            for (int j = 0; j < 3; ++j) P[j] += p2[j] * s2;
        } else if (s2 >= 1) {
            ++sc.counters.bone_copies;
            memcpy(R, r2, 16);
            memcpy(P, p2, 12);
        } else {
            ++sc.counters.bone_slerps;
            slerp(R, r2, s2, R);
            for (int j = 0; j < 3; ++j) P[j] += (p2[j] - P[j]) * s2;
        }
    }
    // Layers go on top of the sequence's own pose (AccumulatePose: SlerpBones, then
    // AddSequenceLayers). E.g. common Sitting01 is a still pose whose breathing is the additive
    // SittingIdlenoise layer; applying layers first would let the base pose overwrite them.
    add_layers(lib, s, cycle, weight, params, map, body_bones, pose, depth, false, sc);
    add_layers(lib, s, cycle, weight, params, map, body_bones, pose, depth, true, sc);
}

}  // namespace

void slerp(const float a[4], const float bin[4], float s, float out[4]) {
    float b[4] = {bin[0], bin[1], bin[2], bin[3]};
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    if (d < 0) {
        d = -d;
        for (float& c : b) c = -c;
    }
    float sa = 1 - s, sb = s;
    if (d < 0.9995f) {
        const float om = acosf(d), so = sinf(om);
        sa = sinf((1 - s) * om) / so;
        sb = sinf(s * om) / so;
    }
    float r[4], l = 0;
    for (int k = 0; k < 4; ++k) {
        r[k] = a[k] * sa + b[k] * sb;
        l += r[k] * r[k];
    }
    l = l > 0 ? 1.f / sqrtf(l) : 1.f;
    for (int k = 0; k < 4; ++k) out[k] = r[k] * l;
}

void default_params(const vchrfmt::VanmView& lib, float* values) {
    for (uint32_t p = 0; p < lib.header->pose_params.count && p < kMaxPoseParams; ++p) {
        const vchrfmt::VanmPoseParam& pp = lib.pose_params[p];
        const float lo = pp.start < pp.end ? pp.start : pp.end, hi = pp.start < pp.end ? pp.end : pp.start;
        values[p] = 0 < lo ? lo : 0 > hi ? hi : 0;
    }
}

bool set_param(const vchrfmt::VanmView& lib, float* values, const char* name, float value) {
    for (uint32_t p = 0; p < lib.header->pose_params.count && p < kMaxPoseParams; ++p)
        if (strcmp(lib.str(lib.pose_params[p].name), name) == 0) {
            values[p] = value;
            return true;
        }
    return false;
}

void grid_cells(const vchrfmt::VanmView& lib, int seq, const float* params, uint16_t anim[4], float weight[4]) {
    float s0, s1;
    cells(lib, lib.sequences[seq], params, anim, weight, &s0, &s1);
}

float cycle_rate(const vchrfmt::VanmView& lib, int seq, const float* params) {
    const vchrfmt::VanmSequence& s = lib.sequences[seq];
    uint16_t an[4];
    float w[4], s0, s1, rate = 0;
    cells(lib, s, params, an, w, &s0, &s1);
    for (int i = 0; i < 4; ++i) {
        const vchrfmt::VanmAnim& a = lib.anims[an[i]];
        if (w[i] > 0 && a.frames > 1) rate += w[i] * a.fps / static_cast<float>(a.frames - 1);
    }
    return rate;
}

void accumulate(const vchrfmt::VanmView& lib, int seq, float cycle, float weight, const float* params, const int16_t* map,
                uint32_t body_bones, Pose* pose, PoseScratch* scratch) {
    accumulate_at(lib, seq, cycle, weight, params, map, body_bones, pose, 0, scratch ? *scratch : default_scratch());
}

}  // namespace anim

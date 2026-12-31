// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ragdoll.h"

#include "jiggle.h"

#include <math.h>
#include <string.h>

namespace ragdoll {

namespace {

// v0.63.4 the solver's small helpers are always inlined (before, qmul, qrot, inv_inertia, turn
// and push were calls: about 4,000 qrot and 2,300 qmul calls per ragdoll frame, each passing
// its numbers through memory). The same operations in the same order: the motion is unchanged
// (no fused multiply-add on the Vita's VFPv3 or the host build, so inlining cannot change a
// rounding).
#define RAG_INLINE inline __attribute__((always_inline))

RAG_INLINE float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
RAG_INLINE void cross(const float a[3], const float b[3], float o[3]) {
    const float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x, o[1] = y, o[2] = z;
}

RAG_INLINE void qmul(const float a[4], const float b[4], float o[4]) {
    const float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    const float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    const float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    const float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    o[0] = x, o[1] = y, o[2] = z, o[3] = w;
}
RAG_INLINE void qconj(const float a[4], float o[4]) { o[0] = -a[0], o[1] = -a[1], o[2] = -a[2], o[3] = a[3]; }
RAG_INLINE void qnorm(float q[4]) {
    const float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    const float s = l > 1e-12f ? 1.f / l : 0.f;
    for (int k = 0; k < 4; ++k) q[k] *= s;
    if (s == 0.f) q[3] = 1.f;
}
// v rotated by q.
RAG_INLINE void qrot(const float q[4], const float v[3], float o[3]) {
    const float u[3] = {q[0], q[1], q[2]};
    float t[3], c[3];
    cross(u, v, t);
    for (int k = 0; k < 3; ++k) t[k] *= 2.f;
    cross(u, t, c);
    for (int k = 0; k < 3; ++k) o[k] = v[k] + q[3] * t[k] + c[k];
}
RAG_INLINE void qrot_inv(const float q[4], const float v[3], float o[3]) {
    float c[4];
    qconj(q, c);
    qrot(c, v, o);
}
// Rotation vector (axis * angle) of q, shortest way.
RAG_INLINE void qlog(const float q[4], float o[3]) {
    float s = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
    float w = q[3], sg = 1.f;
    if (w < 0) w = -w, sg = -1.f;
    if (s < 1e-9f) {
        for (int k = 0; k < 3; ++k) o[k] = 2.f * q[k] * sg;
        return;
    }
    const float a = 2.f * atan2f(s, w) / s * sg;
    for (int k = 0; k < 3; ++k) o[k] = q[k] * a;
}
RAG_INLINE void qexp(const float r[3], float q[4]) {
    const float a = sqrtf(dot(r, r));
    if (a < 1e-9f) {
        q[0] = r[0] * 0.5f, q[1] = r[1] * 0.5f, q[2] = r[2] * 0.5f, q[3] = 1.f;
        qnorm(q);
        return;
    }
    const float s = sinf(a * 0.5f) / a;
    q[0] = r[0] * s, q[1] = r[1] * s, q[2] = r[2] * s, q[3] = cosf(a * 0.5f);
}
// 3x4 row-major rotation -> quaternion.
void m2q(const float m[12], float q[4]) {
    const float t = m[0] + m[5] + m[10];
    if (t > 0) {
        const float s = sqrtf(t + 1.f) * 2.f;
        q[3] = 0.25f * s, q[0] = (m[9] - m[6]) / s, q[1] = (m[2] - m[8]) / s, q[2] = (m[4] - m[1]) / s;
    } else if (m[0] > m[5] && m[0] > m[10]) {
        const float s = sqrtf(1.f + m[0] - m[5] - m[10]) * 2.f;
        q[3] = (m[9] - m[6]) / s, q[0] = 0.25f * s, q[1] = (m[1] + m[4]) / s, q[2] = (m[2] + m[8]) / s;
    } else if (m[5] > m[10]) {
        const float s = sqrtf(1.f + m[5] - m[0] - m[10]) * 2.f;
        q[3] = (m[2] - m[8]) / s, q[0] = (m[1] + m[4]) / s, q[1] = 0.25f * s, q[2] = (m[6] + m[9]) / s;
    } else {
        const float s = sqrtf(1.f + m[10] - m[0] - m[5]) * 2.f;
        q[3] = (m[4] - m[1]) / s, q[0] = (m[2] + m[8]) / s, q[1] = (m[6] + m[9]) / s, q[2] = 0.25f * s;
    }
    qnorm(q);
}
void q2m(const float q[4], const float t[3], float m[12]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    m[0] = 1 - 2 * (y * y + z * z), m[1] = 2 * (x * y - w * z), m[2] = 2 * (x * z + w * y), m[3] = t[0];
    m[4] = 2 * (x * y + w * z), m[5] = 1 - 2 * (x * x + z * z), m[6] = 2 * (y * z - w * x), m[7] = t[1];
    m[8] = 2 * (x * z - w * y), m[9] = 2 * (y * z + w * x), m[10] = 1 - 2 * (x * x + y * y), m[11] = t[2];
}
void mul34(const float* a, const float* b, float* o) {
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) o[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c];
        o[r * 4 + 3] = a[r * 4] * b[3] + a[r * 4 + 1] * b[7] + a[r * 4 + 2] * b[11] + a[r * 4 + 3];
    }
}
// Inverse of a rigid 3x4.
void inv34(const float* a, float* o) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) o[r * 4 + c] = a[c * 4 + r];
    for (int r = 0; r < 3; ++r) o[r * 4 + 3] = -(o[r * 4] * a[3] + o[r * 4 + 1] * a[7] + o[r * 4 + 2] * a[11]);
}

// Inverse inertia (world) times v.
RAG_INLINE void inv_inertia(const Body& b, const float v[3], float o[3]) {
    float l[3];
    qrot_inv(b.q, v, l);
    for (int k = 0; k < 3; ++k) l[k] *= b.inv_i[k];
    qrot(b.q, l, o);
}
// Generalised inverse mass of a point at r (from the COM, world) along unit n; and `t`, how a push of one along
// n there turns the body. v0.67.0 push() takes that: it worked the same turn out again, for a push of p = n * l is
// turned by t * l. (The arithmetic of this version is the same as before but for the last bits.)
RAG_INLINE float gen_w(const Body& b, const float r[3], const float n[3], float t[3]) {
    float rn[3];
    cross(r, n, rn);
    inv_inertia(b, rn, t);
    return b.inv_mass + dot(rn, t);
}
// q += s * 0.5 * [d, 0] * q
RAG_INLINE void turn(float q[4], const float d[3], float s) {
    const float dq[4] = {d[0] * s, d[1] * s, d[2] * s, 0.f};
    float t[4];
    qmul(dq, q, t);
    for (int k = 0; k < 4; ++k) q[k] += 0.5f * t[k];
    // v0.67.0 as long as it is nearly of length one, its length's reciprocal needs neither root nor division.
    const float l2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    if (fabsf(l2 - 1.f) < 0.001f) {
        const float f = 1.5f - 0.5f * l2;
        for (int k = 0; k < 4; ++k) q[k] *= f;
    } else {
        qnorm(q);
    }
}
// A positional correction by l along n; t from gen_w().
RAG_INLINE void push(Body& b, const float n[3], const float t[3], float l) {
    for (int k = 0; k < 3; ++k) b.x[k] += n[k] * l * b.inv_mass;
    turn(b.q, t, l);
}
// q as a matrix, for turning several points by it.
struct Rot {
    float m[9];
    RAG_INLINE void of(const float q[4]) {
        const float x = q[0], y = q[1], z = q[2], w = q[3];
        const float xx = 2 * x * x, yy = 2 * y * y, zz = 2 * z * z, xy = 2 * x * y, xz = 2 * x * z, yz = 2 * y * z, wx = 2 * w * x, wy = 2 * w * y, wz = 2 * w * z;
        m[0] = 1 - yy - zz, m[1] = xy - wz, m[2] = xz + wy;
        m[3] = xy + wz, m[4] = 1 - xx - zz, m[5] = yz - wx;
        m[6] = xz - wy, m[7] = yz + wx, m[8] = 1 - xx - yy;
    }
    RAG_INLINE void turn(const float v[3], float o[3]) const {
        o[0] = m[0] * v[0] + m[1] * v[1] + m[2] * v[2];
        o[1] = m[3] * v[0] + m[4] * v[1] + m[5] * v[2];
        o[2] = m[6] * v[0] + m[7] * v[1] + m[8] * v[2];
    }
};
// Brings point a (body A, r_a from its COM) and point b (body B) together.
RAG_INLINE void join(Body& A, const float ra[3], const float pa[3], Body& B, const float rb[3], const float pb[3]) {
    float d[3] = {pa[0] - pb[0], pa[1] - pb[1], pa[2] - pb[2]};
    const float c = sqrtf(dot(d, d));
    if (c < 1e-6f) return;
    for (int k = 0; k < 3; ++k) d[k] /= c;
    float ta[3], tb[3];
    const float wa = gen_w(A, ra, d, ta), w = wa + gen_w(B, rb, d, tb);
    if (w <= 0) return;
    const float l = c / w;
    push(A, d, ta, -l);
    push(B, d, tb, l);
}
// Turns B by the world rotation vector th relative to A (shared by their inertia).
RAG_INLINE void twist(Body& A, Body& B, const float th[3]) {
    const float a = sqrtf(dot(th, th));
    if (a < 1e-7f) return;
    const float n[3] = {th[0] / a, th[1] / a, th[2] / a};
    float ia[3], ib[3];
    inv_inertia(A, n, ia);
    inv_inertia(B, n, ib);
    const float w = dot(n, ia) + dot(n, ib);
    if (w <= 0) return;
    const float l = a / w;
    turn(A.q, ia, -l);
    turn(B.q, ib, l);
}

// Where body b's bone origin is (world) and its offset from the COM.
RAG_INLINE void bone_origin(const Body& b, float r[3], float p[3]) {
    const float c[3] = {-b.com[0], -b.com[1], -b.com[2]};
    qrot(b.q, c, r);
    for (int k = 0; k < 3; ++k) p[k] = b.x[k] + r[k];
}

// One pass over the joints: each child's bone origin onto its parent's anchor, then its turn
// from the reference kept inside the .phy's limits.
// v1.0.1 `back`: from the last joint to the first. A substep's second pass goes that way: the speeds come from the
// moves, and two passes the same way round gave a light body that carries several heavier ones (what is left of a
// Boomer: the pelvis 4 kg, six parts of 10 to 19 on it) more speed in every step, without end. There and back again
// only ever takes speed away (a symmetric sweep's errors shrink; a one-way sweep's can turn and grow).
void solve_joints(Ragdoll* r, const vchrfmt::VchrView& body, bool back = false) {
    const int n = r->count;
    for (int j = 1; j < n; ++j) {
        const int i = back ? n - j : j;
        const vchrfmt::VchrRagdollBody& rb = body.ragdoll[i];
        if (rb.parent < 0) continue;
        Body& C = r->b[i];
        Body& P = r->b[rb.parent];
        float rp[3], pp[3], rc[3], pc[3];
        qrot(P.q, C.anchor, rp);
        for (int a = 0; a < 3; ++a) pp[a] = P.x[a] + rp[a];
        bone_origin(C, rc, pc);
        join(P, rp, pp, C, rc, pc);
        // The child's turn from its reference, in its own axes, kept inside the limits.
        float ip[4], rel[4], iref[4], e[4];
        qconj(P.q, ip);
        qmul(ip, C.q, rel);
        qconj(C.ref, iref);
        qmul(iref, rel, e);
        // v0.67.0 A turn by the angle a about an axis is that axis * a, and e holds the axis * sin(a / 2): so each part
        // of the turn lies between 2 and pi times e's. Within the limits at both, nothing needs the exact angle.
        const float sg = e[3] < 0 ? -1.f : 1.f;
        bool inside = true;
        for (int a = 0; a < 3 && inside; ++a) {
            const float lo = rb.limit_min[a] * 0.0174532925f, hi = rb.limit_max[a] * 0.0174532925f, near = 1.999f * sg * e[a], most = 3.1416f * sg * e[a];
            inside = near >= lo && near <= hi && most >= lo && most <= hi;
        }
        if (inside) continue;
        float rv[3], cl[3];
        qlog(e, rv);
        bool out = false;
        for (int a = 0; a < 3; ++a) {
            const float lo = rb.limit_min[a] * 0.0174532925f, hi = rb.limit_max[a] * 0.0174532925f;
            cl[a] = rv[a] < lo ? lo : rv[a] > hi ? hi : rv[a];
            out |= cl[a] != rv[a];
        }
        if (!out) continue;
        float ec[4], t1[4], target[4], ic[4], dq[4], th[3];
        qexp(cl, ec);
        qmul(P.q, C.ref, t1);
        qmul(t1, ec, target);
        qconj(C.q, ic);
        qmul(target, ic, dq);
        qlog(dq, th);
        twist(P, C, th);
    }
}

// Hull points with a contact plane pushed out of the world (positions only, no friction).
void solve_contacts(Ragdoll* r, const vchrfmt::VchrView& body) {
    for (int i = 0; i < r->count; ++i) {
        Body& B = r->b[i];
        if (!B.contact) continue;
        const vchrfmt::VchrRagdollBody& rb = body.ragdoll[i];
        Rot rot;
        rot.of(B.q);
        for (uint32_t k = 0; k < rb.point_count; ++k) {
            if (!(B.contact & (1u << k))) continue;
            const float* cn = B.cn[k];
            const float lp[3] = {rb.points[k][0] - B.com[0], rb.points[k][1] - B.com[1], rb.points[k][2] - B.com[2]};
            float rw[3], t[3];
            rot.turn(lp, rw);
            const float c = cn[0] * (B.x[0] + rw[0]) + cn[1] * (B.x[1] + rw[1]) + cn[2] * (B.x[2] + rw[2]) - B.cd[k];
            if (c >= 0) continue;
            const float w = gen_w(B, rw, cn, t);
            if (w <= 0) continue;
            push(B, cn, t, -c / w);
            rot.of(B.q);
        }
    }
}

// v0.63.5 [Ours] errors already in the positions before a frame's motion (the death clip's last
// pose outside the .phy's limits or in the world, a hull point left deep in the world) are taken
// out of the positions alone: the bodies move, their speed is untouched, so getting back into the
// limits or out of a wall never throws the body. (The solver's velocities are the moves divided
// by the substep, so before this a 70 degree limit error became 300 rad/s in one substep.)
void settle_positions(Ragdoll* r, const vchrfmt::VchrView& body, int passes) {
    for (int k = 0; k < passes; ++k) {
        solve_joints(r, body);
        solve_contacts(r, body);
    }
}

// The deepest any hull point is behind its contact plane (0 when none is).
float deepest(const Ragdoll& r, const vchrfmt::VchrView& body) {
    float d = 0;
    for (int i = 0; i < r.count; ++i) {
        const Body& B = r.b[i];
        if (!B.contact) continue;
        const vchrfmt::VchrRagdollBody& rb = body.ragdoll[i];
        for (uint32_t k = 0; k < rb.point_count; ++k) {
            if (!(B.contact & (1u << k))) continue;
            const float lp[3] = {rb.points[k][0] - B.com[0], rb.points[k][1] - B.com[1], rb.points[k][2] - B.com[2]};
            float rw[3];
            qrot(B.q, lp, rw);
            const float pw[3] = {B.x[0] + rw[0], B.x[1] + rw[1], B.x[2] + rw[2]};
            const float c = dot(B.cn[k], pw) - B.cd[k];
            if (c < d) d = c;
        }
    }
    return d;
}

}  // namespace

bool reference(const vchrfmt::VchrView& body, const float* bone_world, float (*out)[4]) {
    const uint32_t n = body.header->ragdoll.count;
    if (n == 0) return false;
    for (uint32_t i = 0; i < n; ++i) {
        const vchrfmt::VchrRagdollBody& rb = body.ragdoll[i];
        float qc[4];
        m2q(bone_world + rb.bone * 12, qc);
        if (rb.parent < 0) {
            out[i][0] = out[i][1] = out[i][2] = 0, out[i][3] = 1;
            continue;
        }
        float qp[4], ip[4];
        m2q(bone_world + body.ragdoll[rb.parent].bone * 12, qp);
        qconj(qp, ip);
        qmul(ip, qc, out[i]);
    }
    return true;
}

bool bind_reference(const vchrfmt::VchrView& body, float (*out)[4]) {
    // Bone-to-model at bind = inverse(pose_to_bone); only the rotations are needed.
    static float bind[anim::kMaxBones * 12];
    const uint32_t nb = body.header->bones.count;
    if (nb > anim::kMaxBones) return false;
    for (uint32_t b = 0; b < nb; ++b) inv34(body.bones[b].pose_to_bone, bind + b * 12);
    return reference(body, bind, out);
}

bool start(Ragdoll* r, const vchrfmt::VchrView& body, const float* world_prev, const float* world, float dt, const float (*ref)[4]) {
    const uint32_t n = body.header->ragdoll.count, nb = body.header->bones.count;
    if (n == 0 || n > static_cast<uint32_t>(kMaxBodies) || nb > anim::kMaxBones) return false;
    r->count = static_cast<int>(n);
    r->bones = static_cast<uint16_t>(nb);
    r->asleep = false;
    r->fresh = true;
    r->still = r->age = r->settle = 0;
    for (uint32_t b = 0; b < nb; ++b) r->body_of[b] = -1;
    for (uint32_t i = 0; i < n; ++i) {
        const vchrfmt::VchrRagdollBody& rb = body.ragdoll[i];
        Body& B = r->b[i];
        r->body_of[rb.bone] = static_cast<int8_t>(i);
        // Centre of mass: the hull points' centroid; inertia: their bounds as a box, scaled by
        // the .phy's "inertia" [Ours: the engine computes it from the convex hull].
        float c[3] = {0, 0, 0};
        for (uint32_t k = 0; k < rb.point_count; ++k)
            for (int a = 0; a < 3; ++a) c[a] += rb.points[k][a];
        for (int a = 0; a < 3; ++a) B.com[a] = rb.point_count ? c[a] / static_cast<float>(rb.point_count) : 0.f;
        for (int a = 0; a < 3; ++a) B.lo[a] = 1e9f, B.hi[a] = -1e9f;
        for (uint32_t k = 0; k < rb.point_count; ++k)
            for (int a = 0; a < 3; ++a) {
                const float v = rb.points[k][a] - B.com[a];
                if (v < B.lo[a]) B.lo[a] = v;
                if (v > B.hi[a]) B.hi[a] = v;
            }
        if (rb.point_count == 0)
            for (int a = 0; a < 3; ++a) B.lo[a] = -1.f, B.hi[a] = 1.f;
        const float d[3] = {B.hi[0] - B.lo[0], B.hi[1] - B.lo[1], B.hi[2] - B.lo[2]};
        const float m = rb.mass, s = rb.inertia > 0 ? rb.inertia : 1.f;
        const float I[3] = {m / 12.f * (d[1] * d[1] + d[2] * d[2]) * s, m / 12.f * (d[0] * d[0] + d[2] * d[2]) * s,
                            m / 12.f * (d[0] * d[0] + d[1] * d[1]) * s};
        B.inv_mass = 1.f / m;
        for (int a = 0; a < 3; ++a) B.inv_i[a] = I[a] > 1e-6f ? 1.f / I[a] : 0.f;
        // Pose now, and the motion since world_prev: the centre of mass's velocity and the turn
        // per second (world axes).
        const float* M = world + rb.bone * 12;
        const float* Mp = world_prev + rb.bone * 12;
        m2q(M, B.q);
        float qp[4];
        m2q(Mp, qp);
        if (B.q[0] * qp[0] + B.q[1] * qp[1] + B.q[2] * qp[2] + B.q[3] * qp[3] < 0)
            for (int k = 0; k < 4; ++k) qp[k] = -qp[k];
        float rc[3], rcp[3];
        qrot(B.q, B.com, rc);
        qrot(qp, B.com, rcp);
        const float t[3] = {M[3], M[7], M[11]}, tp[3] = {Mp[3], Mp[7], Mp[11]};
        for (int a = 0; a < 3; ++a) {
            B.x[a] = t[a] + rc[a];
            B.v[a] = dt > 0 ? (B.x[a] - tp[a] - rcp[a]) / dt : 0.f;
        }
        float iq[4], dq[4];
        qconj(qp, iq);
        qmul(B.q, iq, dq);
        float rv[3];
        qlog(dq, rv);
        for (int a = 0; a < 3; ++a) B.w[a] = dt > 0 ? rv[a] / dt : 0.f;
        memcpy(B.ref, ref[i], sizeof B.ref);
        B.contact = 0;
    }
    // Joint anchors: each child's bone origin in its parent body's frame.
    for (uint32_t i = 0; i < n; ++i) {
        const vchrfmt::VchrRagdollBody& rb = body.ragdoll[i];
        Body& B = r->b[i];
        B.anchor[0] = B.anchor[1] = B.anchor[2] = 0;
        if (rb.parent < 0) continue;
        const Body& P = r->b[rb.parent];
        const float* M = world + rb.bone * 12;
        const float d[3] = {M[3] - P.x[0], M[7] - P.x[1], M[11] - P.x[2]};
        qrot_inv(P.q, d, B.anchor);
    }
    // Bones without a body: those under a body follow their parent as they were; the others
    // (above the root, e.g. the skeleton's root) move with the root body.
    const int root_bone = body.ragdoll[0].bone;
    float root_inv[12];
    inv34(world + root_bone * 12, root_inv);
    bool under[anim::kMaxBones] = {};
    for (uint32_t b = 0; b < nb; ++b) {
        const int p = body.bones[b].parent;
        under[b] = p >= 0 && (r->body_of[p] >= 0 || under[p]);
        if (r->body_of[b] >= 0) continue;
        if (under[b]) {
            float pi[12];
            inv34(world + p * 12, pi);
            mul34(pi, world + b * 12, r->rel + b * 12);
            r->follow[b] = 1;
        } else {
            mul34(root_inv, world + b * 12, r->rel + b * 12);
            r->follow[b] = 2;
        }
    }
    memcpy(r->last_root, r->b[0].x, sizeof r->last_root);
    return true;
}

void step(Ragdoll* r, const vchrfmt::VchrView& body, float dt, const coll::World& world, const Params& p) {
    if (r->asleep || r->count == 0 || dt <= 0) return;
    if (dt > 0.1f) dt = 0.1f;
    r->age += dt;
    const int n = r->count;
    // Contacts [Ours]: each body's hull bounds swept along its motion this frame (and 1 unit
    // down, so a body at rest keeps its floor); where that touches the world, each hull point
    // looks along its own motion this frame for the surface it would cross. v0.63.5: the ray runs
    // from 1 unit inside the point to 1 unit past where it is going (along the line from the
    // body's centre of mass, so a point resting on a wall still finds the wall). Before, the ray
    // ran from the centre of mass, and at a step's edge it met the riser for a point standing
    // over the tread: the point was pushed back off the step and the body thrown. A point that
    // starts inside the world still takes the surface between it and its centre of mass.
    // v0.67.0 what stands round the whole ragdoll is looked up once, and what stands round each body picked from
    // that; the lines are the same as before. Each looked through the map by itself, up to 200 a ragdoll in every
    // frame: frames with seven falling infected took up to 85 ms on a Vita (the logs of 0.66.0).
    static coll::World::Near around_[par::kSlots], here_[par::kSlots];
    coll::World::Near &around = around_[par::slot()], &here = here_[par::slot()];
    float all_lo[3] = {1e30f, 1e30f, 1e30f}, all_hi[3] = {-1e30f, -1e30f, -1e30f}, box[kMaxBodies][6];
    for (int i = 0; i < n; ++i) {  // where a body and the lines from its corners stay in this frame
        const Body& B = r->b[i];
        float far2 = 0;
        for (int a = 0; a < 3; ++a) {
            const float most = fmaxf(fabsf(B.lo[a]), fabsf(B.hi[a]));
            far2 += most * most;
        }
        const float reach = sqrtf(far2), round = reach + sqrtf(dot(B.w, B.w)) * reach * dt + 2.f;
        for (int a = 0; a < 3; ++a) {
            const float by = B.v[a] * dt;
            box[i][a] = B.x[a] - round + (by < 0 ? by : 0.f) - (a == 2 ? 1.f : 0.f);
            box[i][3 + a] = B.x[a] + round + (by > 0 ? by : 0.f);
            all_lo[a] = fminf(all_lo[a], box[i][a]);
            all_hi[a] = fmaxf(all_hi[a], box[i][3 + a]);
        }
    }
    world.gather(all_lo, all_hi, p.mask, &around);
    for (int i = 0; i < n; ++i) {
        Body& B = r->b[i];
        B.contact = 0;
        if (around.empty()) continue;
        world.narrow(around, box[i], box[i] + 3, &here);
        if (here.empty()) continue;
        const vchrfmt::VchrRagdollBody& rb = body.ragdoll[i];
        float mid[3], hl[3], c[3];
        for (int a = 0; a < 3; ++a) mid[a] = (B.lo[a] + B.hi[a]) * 0.5f, hl[a] = (B.hi[a] - B.lo[a]) * 0.5f;
        qrot(B.q, mid, c);
        float R[12];
        const float z[3] = {0, 0, 0};
        q2m(B.q, z, R);
        float mn[3], mx[3];
        for (int a = 0; a < 3; ++a) {
            const float e = fabsf(R[a * 4]) * hl[0] + fabsf(R[a * 4 + 1]) * hl[1] + fabsf(R[a * 4 + 2]) * hl[2];
            mn[a] = c[a] - e, mx[a] = c[a] + e;
        }
        const float end[3] = {B.x[0] + B.v[0] * dt, B.x[1] + B.v[1] * dt, B.x[2] + B.v[2] * dt - 1.f};
        coll::Trace tr;
        world.trace_near(here, B.x, end, mn, mx, p.mask, &tr);
        if (!tr.start_solid && tr.fraction >= 1.f) continue;
        for (uint32_t k = 0; k < rb.point_count; ++k) {
            const float lp[3] = {rb.points[k][0] - B.com[0], rb.points[k][1] - B.com[1], rb.points[k][2] - B.com[2]};
            float rw[3], pv[3];
            qrot(B.q, lp, rw);
            cross(B.w, rw, pv);
            const float pe[3] = {B.x[0] + rw[0] + (B.v[0] + pv[0]) * dt, B.x[1] + rw[1] + (B.v[1] + pv[1]) * dt,
                                 B.x[2] + rw[2] + (B.v[2] + pv[2]) * dt - 1.f};
            const float rl = sqrtf(dot(rw, rw));
            const float u[3] = {rl > 1e-6f ? rw[0] / rl : 0.f, rl > 1e-6f ? rw[1] / rl : 0.f, rl > 1e-6f ? rw[2] / rl : 0.f};
            const float ps[3] = {B.x[0] + rw[0] - u[0], B.x[1] + rw[1] - u[1], B.x[2] + rw[2] - u[2]};
            const float pf[3] = {pe[0] + u[0], pe[1] + u[1], pe[2] + u[2]};
            coll::Trace pt;
            world.trace_near(here, ps, pf, p.mask, &pt);
            if (pt.start_solid) world.trace_near(here, B.x, pe, p.mask, &pt);
            if (pt.start_solid || pt.fraction >= 1.f) continue;
            B.contact |= 1u << k;
            for (int a = 0; a < 3; ++a) B.cn[k][a] = pt.normal[a];
            B.cd[k] = dot(pt.normal, pt.end);
        }
    }
    // Where the bodies are at the start of the frame (for the net motion, to sleep).
    float fx[kMaxBodies][3], fq[kMaxBodies][4];
    for (int i = 0; i < n; ++i) {
        memcpy(fx[i], r->b[i].x, sizeof fx[i]);
        memcpy(fq[i], r->b[i].q, sizeof fq[i]);
    }
    // v0.63.5 the start pose, and later any hull point left deeper than half a unit in the world,
    // put right by moving the bodies without speed (settle_positions) [Ours: passes].
    if (r->fresh) {
        settle_positions(r, body, 32);
        r->fresh = false;
    } else if (deepest(*r, body) < -0.5f) {
        settle_positions(r, body, 4);
    }
    // v0.67.0 so many for a frame of a 30th of a second, fewer for a shorter one: a second of falling is worked out in
    // equal steps at 30 and at 60 frames a second (it took twice the work at 60, for the same fall).
    int ns = static_cast<int>(ceilf(dt * 30.f * static_cast<float>(p.substeps) - 0.01f));
    ns = ns < 1 ? 1 : ns > p.substeps && p.substeps > 0 ? p.substeps : ns;
    const float h = dt / static_cast<float>(ns);
    for (int s = 0; s < ns; ++s) {
        for (int i = 0; i < n; ++i) {
            Body& B = r->b[i];
            memcpy(B.px, B.x, sizeof B.px);
            memcpy(B.pq, B.q, sizeof B.pq);
            B.v[2] -= p.gravity * h;
            for (int a = 0; a < 3; ++a) B.x[a] += B.v[a] * h;
            turn(B.q, B.w, h);
        }
        // Joints: positions, then angle limits (two passes).
        for (int pass = 0; pass < 2; ++pass) solve_joints(r, body, pass & 1);
        // The world.
        uint32_t hit[kMaxBodies];
        for (int i = 0; i < n; ++i) {
            Body& B = r->b[i];
            hit[i] = 0;
            if (!B.contact) continue;
            const vchrfmt::VchrRagdollBody& rb = body.ragdoll[i];
            Rot rot, was = {};
            rot.of(B.q);
            for (uint32_t k = 0; k < rb.point_count; ++k) {
                if (!(B.contact & (1u << k))) continue;
                const float* cn = B.cn[k];
                const float lp[3] = {rb.points[k][0] - B.com[0], rb.points[k][1] - B.com[1], rb.points[k][2] - B.com[2]};
                float rw[3], pw[3], tn[3];
                rot.turn(lp, rw);
                for (int a = 0; a < 3; ++a) pw[a] = B.x[a] + rw[a];
                const float c = dot(cn, pw) - B.cd[k];
                if (c >= 0) continue;
                const float w = gen_w(B, rw, cn, tn);
                if (w <= 0) continue;
                if (!hit[i]) was.of(B.pq);
                hit[i] |= 1u << k;
                const float ln = -c / w;
                push(B, cn, tn, ln);
                rot.of(B.q);
                // Friction: undo the point's sliding this substep, up to friction * the push.
                float rp[3], pp[3];
                rot.turn(lp, rw);
                was.turn(lp, rp);
                for (int a = 0; a < 3; ++a) pw[a] = B.x[a] + rw[a], pp[a] = B.px[a] + rp[a];
                float dp[3] = {pw[0] - pp[0], pw[1] - pp[1], pw[2] - pp[2]};
                const float dn = dot(dp, cn);
                for (int a = 0; a < 3; ++a) dp[a] -= cn[a] * dn;
                const float L = sqrtf(dot(dp, dp));
                if (L < 1e-6f) continue;
                const float t[3] = {dp[0] / L, dp[1] / L, dp[2] / L};
                float tt[3];
                const float wt = gen_w(B, rw, t, tt);
                if (wt <= 0) continue;
                float lt = L / wt;
                if (lt > p.friction * ln) lt = p.friction * ln;
                push(B, t, tt, -lt);
                rot.of(B.q);
            }
        }
        // Velocities from the moves, with the .phy's damping.
        for (int i = 0; i < n; ++i) {
            Body& B = r->b[i];
            const vchrfmt::VchrRagdollBody& rb = body.ragdoll[i];
            for (int a = 0; a < 3; ++a) B.v[a] = (B.x[a] - B.px[a]) / h;
            float ip[4], dq[4];
            qconj(B.pq, ip);
            qmul(B.q, ip, dq);
            const float sg = dq[3] < 0 ? -1.f : 1.f;
            for (int a = 0; a < 3; ++a) B.w[a] = 2.f * dq[a] * sg / h;
            const float lv = 1.f / (1.f + rb.damping * h), av = 1.f / (1.f + rb.rotdamping * h);
            for (int a = 0; a < 3; ++a) B.v[a] *= lv, B.w[a] *= av;
            // v0.63.5 the method's velocity pass (Mueller et al. 2020, sec. 3.6, with no
            // restitution): a hull point pushed out of the world this substep keeps no speed along
            // the push, so it neither bounces nor flies off from getting out of a penetration.
            for (uint32_t k = 0; hit[i] && k < rb.point_count; ++k) {
                if (!(hit[i] & (1u << k))) continue;
                const float* cn = B.cn[k];
                const float lp[3] = {rb.points[k][0] - B.com[0], rb.points[k][1] - B.com[1], rb.points[k][2] - B.com[2]};
                float rw[3], pv[3];
                qrot(B.q, lp, rw);
                cross(B.w, rw, pv);
                const float vn = cn[0] * (B.v[0] + pv[0]) + cn[1] * (B.v[1] + pv[1]) + cn[2] * (B.v[2] + pv[2]);
                float t[3];
                const float w = gen_w(B, rw, cn, t);
                if (w <= 0) continue;
                const float j = -vn / w;
                for (int a = 0; a < 3; ++a) B.v[a] += cn[a] * j * B.inv_mass, B.w[a] += t[a] * j;
            }
        }
    }
    // Sleep on the net motion over the frame (the solver's corrections jitter the per-substep
    // velocities of a body lying still).
    float vmax = 0, wmax = 0;
    for (int i = 0; i < n; ++i) {
        float d[3], iq[4], dq[4], rv[3];
        for (int a = 0; a < 3; ++a) d[a] = (r->b[i].x[a] - fx[i][a]) / dt;
        qconj(fq[i], iq);
        qmul(r->b[i].q, iq, dq);
        qlog(dq, rv);
        const float v = dot(d, d), w = dot(rv, rv) / (dt * dt);
        if (v > vmax) vmax = v;
        if (w > wmax) wmax = w;
    }
    if (vmax < p.sleep_speed * p.sleep_speed && wmax < p.sleep_spin * p.sleep_spin) r->still += dt;
    else r->still = 0;
    // v0.63.5 [SDK] CRagdoll::CheckSettleStationaryRagdoll: the root body not moving more than
    // RAGDOLL_SLEEP_TOLERANCE on any axis from one update to the next for ragdoll_sleepaftertime
    // seconds puts the ragdoll to sleep, however its limbs still twitch.
    bool moved = false;
    for (int a = 0; a < 3; ++a) moved |= fabsf(r->b[0].x[a] - r->last_root[a]) > p.settle_move;
    memcpy(r->last_root, r->b[0].x, sizeof r->last_root);
    r->settle = moved ? 0.f : r->settle + dt;
    if (r->still >= p.sleep_time || r->settle >= p.settle_time || r->age >= p.max_time) r->asleep = true;
}

void bones(const Ragdoll& r, const vchrfmt::VchrView& body, float* world, jiggle::Body* swing) {
    uint32_t next = 0;
    const uint32_t swinging = !swing ? 0 : body.jiggle_count < jiggle::Body::kMax ? body.jiggle_count : jiggle::Body::kMax;
    const uint32_t nb = r.bones;
    const int root_bone = r.count ? body.ragdoll[0].bone : 0;
    float root[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    if (r.count) {
        float rc[3], o[3];
        bone_origin(r.b[0], rc, o);
        q2m(r.b[0].q, o, root);
    }
    (void)root_bone;
    for (uint32_t b = 0; b < nb; ++b) {
        const int i = r.body_of[b];
        if (i >= 0) {
            float rc[3], o[3];
            bone_origin(r.b[i], rc, o);
            q2m(r.b[i].q, o, world + b * 12);
        } else if (r.follow[b] == 1) {
            mul34(world + body.bones[b].parent * 12, r.rel + b * 12, world + b * 12);
        } else {
            mul34(root, r.rel + b * 12, world + b * 12);
        }
        if (next < swinging && static_cast<uint32_t>(body.jiggles[next].bone) == b) {
            if (i < 0) {
                float goal[12];
                memcpy(goal, world + b * 12, sizeof goal);
                jiggle::step(body.jiggles[next], swing->s[next], swing->now, goal, world + b * 12);
            }
            ++next;
        }
    }
}

int line(const Ragdoll& r, const float a[3], const float b[3], float* t) {
    int which = -1;
    float best = 1.f;
    const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    for (int i = 0; i < r.count; ++i) {
        const Body& B = r.b[i];
        const float rel[3] = {a[0] - B.x[0], a[1] - B.x[1], a[2] - B.x[2]};
        float o[3], v[3], in = 0.f, out = 1.f;
        qrot_inv(B.q, rel, o);
        qrot_inv(B.q, d, v);
        for (int k = 0; k < 3 && in <= out; ++k) {
            if (fabsf(v[k]) < 1e-6f) {
                if (o[k] < B.lo[k] || o[k] > B.hi[k]) in = 2.f;
                continue;
            }
            const float x = (B.lo[k] - o[k]) / v[k], y = (B.hi[k] - o[k]) / v[k];
            in = fmaxf(in, fminf(x, y));
            out = fminf(out, fmaxf(x, y));
        }
        if (in <= out && in < best) best = in, which = i;
    }
    if (which >= 0 && t) *t = best;
    return which;
}

static void rouse(Ragdoll* r) {
    r->asleep = false;
    r->still = r->settle = r->age = 0;
}

void push(Ragdoll* r, int i, const float j[3], const float at[3]) {
    if (i < 0 || i >= r->count) return;
    Body& B = r->b[i];
    const float arm[3] = {at[0] - B.x[0], at[1] - B.x[1], at[2] - B.x[2]};
    float turned[3], w[3];
    cross(arm, j, turned);
    inv_inertia(B, turned, w);
    for (int a = 0; a < 3; ++a) B.v[a] += j[a] * B.inv_mass, B.w[a] += w[a];
    // [Bin] phys2_ragdoll_clamp_linear_velocity 600, phys2_ragdoll_clamp_angular_velocity 30.
    const float v2 = dot(B.v, B.v), w2 = dot(B.w, B.w);
    if (v2 > 600.f * 600.f)
        for (int a = 0; a < 3; ++a) B.v[a] *= 600.f / sqrtf(v2);
    if (w2 > 30.f * 30.f)
        for (int a = 0; a < 3; ++a) B.w[a] *= 30.f / sqrtf(w2);
    rouse(r);
}

void push_all(Ragdoll* r, const float j[3]) {
    float mass = 0;
    for (int i = 0; i < r->count; ++i) mass += 1.f / r->b[i].inv_mass;
    if (mass <= 0) return;
    for (int i = 0; i < r->count; ++i) {
        float* v = r->b[i].v;
        for (int a = 0; a < 3; ++a) v[a] += j[a] / mass;
        const float v2 = dot(v, v);
        if (v2 > 600.f * 600.f)
            for (int a = 0; a < 3; ++a) v[a] *= 600.f / sqrtf(v2);
    }
    rouse(r);
}

void root_origin(const Ragdoll& r, float out[3]) {
    if (!r.count) {
        out[0] = out[1] = out[2] = 0;
        return;
    }
    float rc[3];
    bone_origin(r.b[0], rc, out);
}

}  // namespace ragdoll

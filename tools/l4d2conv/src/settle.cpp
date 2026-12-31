// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "settle.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace settle {
namespace {

using vmf::Vec3;
Vec3 add(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 mul(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double len(const Vec3& a) { return std::sqrt(dot(a, a)); }
Vec3 apply(const double m[3][3], const Vec3& v) {
    return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
            m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
}
Vec3 apply_t(const double m[3][3], const Vec3& v) {
    return {m[0][0] * v.x + m[1][0] * v.y + m[2][0] * v.z, m[0][1] * v.x + m[1][1] * v.y + m[2][1] * v.z,
            m[0][2] * v.x + m[1][2] * v.y + m[2][2] * v.z};
}
bool invert(const double a[3][3], double o[3][3]) {
    const double c0 = a[1][1] * a[2][2] - a[1][2] * a[2][1], c1 = a[1][2] * a[2][0] - a[1][0] * a[2][2],
                 c2 = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    const double d = a[0][0] * c0 + a[0][1] * c1 + a[0][2] * c2;
    if (std::fabs(d) < 1e-12) return false;
    const double i = 1 / d;
    o[0][0] = c0 * i;
    o[1][0] = c1 * i;
    o[2][0] = c2 * i;
    o[0][1] = (a[0][2] * a[2][1] - a[0][1] * a[2][2]) * i;
    o[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) * i;
    o[2][1] = (a[0][1] * a[2][0] - a[0][0] * a[2][1]) * i;
    o[0][2] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) * i;
    o[1][2] = (a[0][2] * a[1][0] - a[0][0] * a[1][2]) * i;
    o[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) * i;
    return true;
}

std::vector<Vec3> corners_of(const std::vector<phy::Plane>& pl) {
    std::vector<Vec3> out;
    for (size_t i = 0; i < pl.size(); ++i)
        for (size_t j = i + 1; j < pl.size(); ++j) {
            const Vec3 c = cross(pl[i].n, pl[j].n);
            if (dot(c, c) < 1e-8) continue;
            for (size_t k = j + 1; k < pl.size(); ++k) {
                const double d = dot(c, pl[k].n);
                if (std::fabs(d) < 1e-6) continue;
                const Vec3 p = mul(add(add(mul(cross(pl[j].n, pl[k].n), pl[i].d), mul(cross(pl[k].n, pl[i].n), pl[j].d)), mul(c, pl[k].d)), 1 / d);
                bool in = true;
                for (const phy::Plane& q : pl)
                    if (dot(q.n, p) > q.d + 0.01) {
                        in = false;
                        break;
                    }
                if (!in) continue;
                bool dup = false;
                for (const Vec3& o : out) dup = dup || len(sub(o, p)) < 0.05;
                if (!dup) out.push_back(p);
            }
        }
    return out;
}

struct Contact {
    Vec3 r, n;
    double depth = 0, jn = 0, jt[2] = {0, 0};
    Vec3 t[2];
    double kn = 0, kt[2] = {0, 0};
};

bool overlap(const vmf::Bounds& a, const vmf::Bounds& b, double pad) {
    return a.lo.x <= b.hi.x + pad && a.hi.x >= b.lo.x - pad && a.lo.y <= b.hi.y + pad && a.hi.y >= b.lo.y - pad && a.lo.z <= b.hi.z + pad &&
           a.hi.z >= b.lo.z - pad;
}

constexpr double kTouch = 0.05;  // surfaces this near touch
constexpr double kDeep = 24, kNear = 40;

}  // namespace

void World::add(std::vector<phy::Plane> planes, bool debris, const std::vector<vmf::Vec3>* corners) {
    Convex c;
    c.debris = debris;
    c.corners = corners ? *corners : corners_of(planes);
    if (c.corners.size() < 4) return;
    for (const Vec3& p : c.corners) c.bounds.add(p);
    c.planes = std::move(planes);
    convex.push_back(std::move(c));
}

bool make_body(const phy::Collision& c, Body* out) {
    *out = Body();
    double vol = 0;
    Vec3 first;
    double cov[3][3] = {};
    for (const phy::Hull& h : c.hulls) {
        Body::Piece pc;
        if (h.points.size() < 4 || !phy::hull_planes(h.points, h.tris, pc.planes)) continue;
        pc.points = h.points;
        for (const auto& t : h.tris)
            for (int k = 0; k < 3; ++k) {  // points along the edges (each once), for what they lie across
                const int a = t[static_cast<size_t>(k)], b = t[static_cast<size_t>((k + 1) % 3)];
                if (a > b) continue;
                const Vec3 &p = h.points[static_cast<size_t>(a)], &q = h.points[static_cast<size_t>(b)];
                const int n = std::min(8, static_cast<int>(len(sub(q, p)) / 6.0));
                for (int i = 1; i <= n; ++i) pc.points.push_back(add(p, mul(sub(q, p), i / (n + 1.0))));
            }
        Vec3 mid;
        for (const Vec3& p : h.points) mid = add(mid, mul(p, 1.0 / static_cast<double>(h.points.size())));
        for (const auto& t : h.tris) {  // tetrahedra about the middle
            const Vec3 a = sub(h.points[static_cast<size_t>(t[0])], mid), b = sub(h.points[static_cast<size_t>(t[1])], mid),
                       d = sub(h.points[static_cast<size_t>(t[2])], mid);
            const double v = std::fabs(dot(a, cross(b, d))) / 6;
            const Vec3 pa = add(a, mid), pb = add(b, mid), pd = add(d, mid);
            const Vec3 s = add(add(pa, pb), add(pd, mid));
            vol += v;
            first = add(first, mul(s, v / 4));
            const double sv[3] = {s.x, s.y, s.z};
            for (const Vec3* q : {&pa, &pb, &pd, static_cast<const Vec3*>(&mid)}) {
                const double qv[3] = {q->x, q->y, q->z};
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j) cov[i][j] += v / 20 * qv[i] * qv[j];
            }
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) cov[i][j] += v / 20 * sv[i] * sv[j];
        }
        out->pieces.push_back(std::move(pc));
    }
    if (out->pieces.empty() || vol < 1e-6) return false;
    out->center = mul(first, 1 / vol);
    const double cv[3] = {out->center.x, out->center.y, out->center.z};
    double tr = 0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) cov[i][j] = cov[i][j] / vol - cv[i] * cv[j];
    for (int i = 0; i < 3; ++i) tr += cov[i][i];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out->inertia[i][j] = (i == j ? tr + 0.05 : 0) - cov[i][j];
    for (const Body::Piece& p : out->pieces)
        for (const Vec3& q : p.points) out->radius = std::max(out->radius, len(sub(q, out->center)));
    return true;
}

Result settle(const World& w, const Body& b, bool debris, double rot[3][3], Vec3* origin) {
    double R[3][3];
    std::memcpy(R, rot, sizeof R);
    Vec3 x = add(*origin, apply(R, b.center)), v, om;
    const Vec3 x0 = x;
    constexpr double kGravity = 800, kFriction = 0.6, kMaxFall = 2048;
    std::vector<const Convex*> near;
    std::vector<const Tri*> near_t;
    Vec3 gathered{1e30, 0, 0};
    const double reach = b.radius + 32;
    auto gather = [&]() {
        near.clear();
        near_t.clear();
        gathered = x;
        vmf::Bounds q;
        q.add({x.x - reach, x.y - reach, x.z - reach});
        q.add({x.x + reach, x.y + reach, x.z + reach});
        for (const Convex& c : w.convex)
            if (!(debris && c.debris) && overlap(c.bounds, q, 0)) near.push_back(&c);
        for (const Tri& t : w.tris) {
            vmf::Bounds tb;
            for (const Vec3& p : t.p) tb.add(p);
            if (overlap(tb, q, 0)) near_t.push_back(&t);
        }
    };
    std::vector<Contact> cs;
    auto collide = [&]() {
        cs.clear();
        for (const Body::Piece& pc : b.pieces) {
            static thread_local std::vector<Vec3> wp;
            wp.clear();
            vmf::Bounds wb;
            for (const Vec3& p : pc.points) {
                wp.push_back(add(x, apply(R, sub(p, b.center))));
                wb.add(wp.back());
            }
            for (const Convex* c : near) {
                if (!overlap(wb, c->bounds, kTouch)) continue;
                for (const Vec3& p : wp) {
                    double best = 1e30;
                    const phy::Plane* bp = nullptr;
                    for (const phy::Plane& q : c->planes) {
                        const double d = q.d - dot(q.n, p);
                        if (d < best) {
                            best = d;
                            bp = &q;
                            if (d < -kTouch) break;
                        }
                    }
                    if (!bp || best < -kTouch) continue;
                    Contact k;
                    k.r = sub(p, x);
                    k.n = bp->n;
                    k.depth = best;
                    cs.push_back(k);
                }
                // Its corners in the prop's piece.
                for (const Vec3& p : c->corners) {
                    if (p.x < wb.lo.x || p.x > wb.hi.x || p.y < wb.lo.y || p.y > wb.hi.y || p.z < wb.lo.z || p.z > wb.hi.z) continue;
                    const Vec3 l = add(apply_t(R, sub(p, x)), b.center);
                    double best = 1e30;
                    const phy::Plane* bp = nullptr;
                    for (const phy::Plane& q : pc.planes) {
                        const double d = q.d - dot(q.n, l);
                        if (d < best) {
                            best = d;
                            bp = &q;
                            if (d < 0) break;
                        }
                    }
                    if (!bp || best < 0) continue;
                    Contact k;
                    k.r = sub(p, x);
                    k.n = mul(apply(R, bp->n), -1);
                    k.depth = best;
                    cs.push_back(k);
                }
            }
            for (const Tri* t : near_t) {
                Vec3 n = cross(sub(t->p[1], t->p[0]), sub(t->p[2], t->p[0]));
                const double l = len(n);
                if (l < 1e-9) continue;
                n = mul(n, (n.z < 0 ? -1 : 1) / l);  // terrain faces up
                for (const Vec3& p : wp) {
                    const double d = dot(n, sub(t->p[0], p));
                    if (d < -kTouch || d > 12) continue;
                    bool in = true;  // over the triangle
                    double side = 0;
                    for (int k = 0; k < 3 && in; ++k) {
                        const Vec3 &a = t->p[k], &e = t->p[(k + 1) % 3];
                        const double s = dot(cross(sub(e, a), sub(p, a)), n);
                        if (s * side < 0) in = false;
                        if (s != 0) side = s;
                    }
                    if (!in) continue;
                    Contact k;
                    k.r = sub(p, x);
                    k.n = n;
                    k.depth = d;
                    cs.push_back(k);
                }
            }
        }
    };
    gather();
    collide();
    // v1.1.0 placed a little inside something it is pushed out, as the game's physics does; [Ours] that counts only if it
    // then lies still close by, and what sits deeper than kDeep stays where it is.
    double worst = 0;
    for (const Contact& c : cs) worst = std::max(worst, c.depth);
    if (worst > kDeep) return Result::Embedded;
    int still = 0;
    double t = 0;
    while (t < 12) {
        const double speed = len(v) + len(om) * b.radius;
        double dt = 1.0 / 120;
        if (speed * dt > 1) dt = 1 / speed;  // at most a unit a step: nothing thin is jumped over
        t += dt;
        v.z -= kGravity * dt;
        v = mul(v, 1 - 0.1 * dt);
        om = mul(om, 1 - 1.5 * dt);
        if (len(sub(x, gathered)) > 24) gather();
        collide();
        double Rt[3][3], tmp[3][3], Iw[3][3], Ii[3][3];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) Rt[i][j] = R[j][i];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) tmp[i][j] = R[i][0] * b.inertia[0][j] + R[i][1] * b.inertia[1][j] + R[i][2] * b.inertia[2][j];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) Iw[i][j] = tmp[i][0] * Rt[0][j] + tmp[i][1] * Rt[1][j] + tmp[i][2] * Rt[2][j];
        if (!invert(Iw, Ii)) return Result::Embedded;
        auto k_of = [&](const Vec3& r, const Vec3& d) { return 1 + dot(cross(apply(Ii, cross(r, d)), r), d); };
        for (Contact& c : cs) {
            c.t[0] = std::fabs(c.n.x) > 0.7 ? cross(c.n, {0, 1, 0}) : cross(c.n, {1, 0, 0});
            c.t[0] = mul(c.t[0], 1 / len(c.t[0]));
            c.t[1] = cross(c.n, c.t[0]);
            c.kn = k_of(c.r, c.n);
            for (int k = 0; k < 2; ++k) c.kt[k] = k_of(c.r, c.t[k]);
        }
        for (int it = 0; it < 20 && !cs.empty(); ++it)
            for (Contact& c : cs) {
                const Vec3 u = add(v, cross(om, c.r));
                const double push = std::min(0.2 / dt * std::max(c.depth - kTouch, 0.0), 40.0);
                double j = (push - dot(u, c.n)) / c.kn;
                const double was = c.jn;
                c.jn = std::max(0.0, was + j);
                j = c.jn - was;
                v = add(v, mul(c.n, j));
                om = add(om, apply(Ii, cross(c.r, mul(c.n, j))));
                for (int k = 0; k < 2; ++k) {
                    const Vec3 u2 = add(v, cross(om, c.r));
                    const double lim = kFriction * c.jn, w0 = c.jt[k];
                    c.jt[k] = std::max(-lim, std::min(lim, w0 - dot(u2, c.t[k]) / c.kt[k]));
                    const double f = c.jt[k] - w0;
                    v = add(v, mul(c.t[k], f));
                    om = add(om, apply(Ii, cross(c.r, mul(c.t[k], f))));
                }
            }
        x = add(x, mul(v, dt));
        const double a = len(om) * dt;
        if (a > 1e-9) {  // turn by om dt
            const Vec3 ax = mul(om, 1 / len(om));
            const double s = std::sin(a), c1 = 1 - std::cos(a);
            for (int j = 0; j < 3; ++j) {
                const Vec3 col{R[0][j], R[1][j], R[2][j]};
                const Vec3 q = cross(ax, col), q2 = cross(ax, q);
                const Vec3 r = add(col, add(mul(q, s), mul(q2, c1)));
                R[0][j] = r.x;
                R[1][j] = r.y;
                R[2][j] = r.z;
            }
            // Kept square.
            Vec3 f{R[0][0], R[1][0], R[2][0]}, l{R[0][1], R[1][1], R[2][1]};
            f = mul(f, 1 / len(f));
            l = sub(l, mul(f, dot(f, l)));
            l = mul(l, 1 / len(l));
            const Vec3 up = cross(f, l);
            const Vec3* cols[3] = {&f, &l, &up};
            for (int j = 0; j < 3; ++j) {
                R[0][j] = cols[j]->x;
                R[1][j] = cols[j]->y;
                R[2][j] = cols[j]->z;
            }
        }
        if (x.z < x0.z - kMaxFall) return worst > 4 ? Result::Embedded : Result::Fell;
        if (worst > 4 && (std::hypot(x.x - x0.x, x.y - x0.y) > kNear || x.z > x0.z + kNear)) return Result::Embedded;
        still = !cs.empty() && len(v) < 2 && len(om) * b.radius < 2 ? still + 1 : 0;
        if (still >= 40) break;
    }
    if (worst > 4 && std::getenv("PROPS_DEBUG"))
        std::printf("  pushed out: %.1f deep, radius %.0f, moved %.1f %.1f %.1f, %s\n", worst, b.radius, x.x - x0.x, x.y - x0.y, x.z - x0.z, still >= 40 ? "rests" : "restless");
    if (worst > 4 && still < 40) return Result::Embedded;
    std::memcpy(rot, R, sizeof R);
    *origin = sub(x, apply(R, b.center));
    return still >= 40 ? Result::Rested : Result::Restless;
}

}  // namespace settle

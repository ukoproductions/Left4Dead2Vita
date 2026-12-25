// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "geom.h"

#include <cmath>

namespace geom {

double length(const Vec3& v) { return std::sqrt(dot(v, v)); }

Vec3 normalize(const Vec3& v) {
    const double l = length(v);
    return l > 0 ? v * (1.0 / l) : Vec3{};
}

bool plane_from_points(const std::array<Vec3, 3>& p, Plane& out) {
    const Vec3 c = cross(p[2] - p[0], p[1] - p[0]);
    const double l = length(c);
    if (l < 1e-9) return false;
    out.n = c * (1.0 / l);
    // Snap almost-axial normals exactly; keeps axial faces perfectly flat.
    double* comps[3] = {&out.n.x, &out.n.y, &out.n.z};
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(std::fabs(*comps[i]) - 1.0) < 1e-12) {
            const double sign = *comps[i] > 0 ? 1.0 : -1.0;
            out.n = {0, 0, 0};
            *comps[i] = sign;
            break;
        }
    }
    out.d = dot(out.n, p[0]);
    return true;
}

Winding base_winding(const Plane& p, double extent) {
    // Pick a reference "up" that is not parallel to the normal.
    const double ax = std::fabs(p.n.x), ay = std::fabs(p.n.y), az = std::fabs(p.n.z);
    Vec3 up = (az >= ax && az >= ay) ? Vec3{1, 0, 0} : Vec3{0, 0, 1};
    up = normalize(up - p.n * dot(up, p.n));
    const Vec3 right = cross(up, p.n);  // right x up == n, so (right, up) is CCW around n
    const Vec3 org = p.n * p.d;
    const Vec3 r = right * extent, u = up * extent;
    Winding w = {org - r - u, org + r - u, org + r + u, org - r + u};
    return w;
}

void clip_winding(Winding& w, const Plane& p, double eps) {
    if (w.empty()) return;
    const size_t n = w.size();
    std::vector<double> dist(n);
    bool any_front = false, any_back = false;
    for (size_t i = 0; i < n; ++i) {
        dist[i] = p.distance(w[i]);
        if (dist[i] > eps) any_front = true;
        else if (dist[i] < -eps) any_back = true;
    }
    if (!any_front) return;            // entirely behind/on: keep all
    if (!any_back) { w.clear(); return; }  // entirely in front: remove

    Winding out;
    out.reserve(n + 2);
    for (size_t i = 0; i < n; ++i) {
        const Vec3& a = w[i];
        const Vec3& b = w[(i + 1) % n];
        const double da = dist[i], db = dist[(i + 1) % n];
        const bool a_front = da > eps;
        const bool b_front = db > eps;
        const bool a_back = da < -eps;
        const bool b_back = db < -eps;
        if (!a_front) out.push_back(a);
        // Edge crosses strictly from one side to the other: emit the intersection.
        if ((a_front && b_back) || (a_back && b_front)) {
            const double t = da / (da - db);
            Vec3 m = a + (b - a) * t;
            // Exact coordinates on axial planes avoid drift.
            if (p.n.x == 1 || p.n.x == -1) m.x = p.d * p.n.x;
            if (p.n.y == 1 || p.n.y == -1) m.y = p.d * p.n.y;
            if (p.n.z == 1 || p.n.z == -1) m.z = p.d * p.n.z;
            out.push_back(m);
        }
    }
    w.swap(out);
}

void clean_winding(Winding& w, double eps) {
    if (w.empty()) return;
    Winding out;
    out.reserve(w.size());
    for (const Vec3& v : w)
        if (out.empty() || length(v - out.back()) > eps) out.push_back(v);
    while (out.size() > 1 && length(out.front() - out.back()) <= eps) out.pop_back();
    if (out.size() < 3) out.clear();
    w.swap(out);
}

Vec3 polygon_normal(const Winding& w) {
    Vec3 n;
    for (size_t i = 0; i < w.size(); ++i) {
        const Vec3& a = w[i];
        const Vec3& b = w[(i + 1) % w.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return normalize(n);
}

double polygon_area(const Winding& w) {
    if (w.size() < 3) return 0;
    Vec3 sum;
    for (size_t i = 1; i + 1 < w.size(); ++i) sum = sum + cross(w[i] - w[0], w[i + 1] - w[0]);
    return 0.5 * length(sum);
}

double brush_volume(const BrushPolys& b) {
    double v = 0;
    for (const Face& f : b.faces)
        for (size_t i = 1; i + 1 < f.verts.size(); ++i)
            v += dot(f.verts[0], cross(f.verts[i], f.verts[i + 1]));
    return v / 6.0;
}

size_t count_open_edges(const BrushPolys& b, double tol) {
    struct Edge { Vec3 a, b; size_t face; };
    std::vector<Edge> edges;
    for (size_t fi = 0; fi < b.faces.size(); ++fi) {
        const Winding& w = b.faces[fi].verts;
        for (size_t i = 0; i < w.size(); ++i) edges.push_back({w[i], w[(i + 1) % w.size()], fi});
    }
    // An edge is closed when the reversed edge lies along it on another face. Convex brushes
    // can have a long edge on one face matched by several collinear pieces on the other
    // (after redundant-vertex differences), so match by containment, not exact endpoints.
    auto on_segment = [&](const Vec3& p, const Vec3& s0, const Vec3& s1) {
        const Vec3 d = s1 - s0;
        const double len2 = dot(d, d);
        if (len2 <= 0) return false;
        double t = dot(p - s0, d) / len2;
        if (t < -1e-9 || t > 1 + 1e-9) {
            // allow tolerance at the ends
            const Vec3 q = t < 0 ? s0 : s1;
            return length(p - q) <= tol;
        }
        return length(p - (s0 + d * t)) <= tol;
    };
    size_t open = 0;
    for (const Edge& e : edges) {
        bool matched = false;
        for (const Edge& o : edges) {
            if (o.face == e.face) continue;
            // o must run opposite to e and overlap it fully: both endpoints of e lie on o
            // or both endpoints of o lie on e.
            const Vec3 de = e.b - e.a, dob = o.b - o.a;
            if (dot(de, dob) >= 0) continue;
            if ((on_segment(e.a, o.a, o.b) && on_segment(e.b, o.a, o.b)) ||
                (on_segment(o.a, e.a, e.b) && on_segment(o.b, e.a, e.b))) {
                matched = true;
                break;
            }
        }
        if (!matched) ++open;
    }
    return open;
}

BrushPolys build_convex(const std::vector<Plane>& planes, const BuildOptions& opt) {
    BrushPolys out;
    for (size_t i = 0; i < planes.size(); ++i) {
        Winding w = base_winding(planes[i], opt.extent);
        for (size_t j = 0; j < planes.size() && !w.empty(); ++j) {
            if (j == i) continue;
            // A second copy of the same plane would not clip anything; let the first
            // occurrence own the face and drop the duplicate entirely.
            if (dot(planes[i].n, planes[j].n) > 1 - 1e-9 && std::fabs(planes[i].d - planes[j].d) < opt.clip_epsilon) {
                if (j < i) w.clear();
                continue;
            }
            clip_winding(w, planes[j], opt.clip_epsilon);
        }
        clean_winding(w, opt.weld_epsilon);
        if (w.empty() || polygon_area(w) < 1e-6) {
            ++out.redundant_sides;
            continue;
        }
        Face f;
        f.side_index = static_cast<int>(i);
        f.plane = planes[i];
        f.verts = std::move(w);
        out.faces.push_back(std::move(f));
    }

    if (out.faces.size() < 4) {
        out.error = "only " + std::to_string(out.faces.size()) + " faces";
        return out;
    }
    const double vol = brush_volume(out);
    if (!(vol > 1e-6)) {
        out.error = "non-positive volume " + std::to_string(vol);
        return out;
    }
    const size_t open = count_open_edges(out, opt.closure_tolerance);
    if (open) {
        out.error = std::to_string(open) + " open edges";
        return out;
    }
    out.ok = true;
    return out;
}

BrushPolys build_brush(const vmf::Solid& s, const BuildOptions& opt) {
    std::vector<Plane> planes;
    std::vector<int> index;  // planes[k] comes from s.sides[index[k]]
    int degenerate = 0;
    for (size_t i = 0; i < s.sides.size(); ++i) {
        Plane p;
        if (plane_from_points(s.sides[i].plane, p)) {
            planes.push_back(p);
            index.push_back(static_cast<int>(i));
        } else {
            ++degenerate;
        }
    }
    BrushPolys out = build_convex(planes, opt);
    out.degenerate_planes = degenerate;
    for (Face& f : out.faces) f.side_index = index[static_cast<size_t>(f.side_index)];
    return out;
}

}  // namespace geom

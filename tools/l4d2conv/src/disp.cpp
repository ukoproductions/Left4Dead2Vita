// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "disp.h"

#include <algorithm>
#include <cmath>

namespace disp {

using geom::cross;
using geom::dot;
using geom::length;
using geom::normalize;

namespace {
Vec3 lerp(const Vec3& a, const Vec3& b, double t) { return a + (b - a) * t; }
}  // namespace

namespace {

// Shared by both sources: fills flat/pos/alpha through `sample(i, j, flat, &pos, &alpha)`, then
// the checkerboard triangles and smooth normals.
template <class Sample>
void fill(DispMesh& m, const Vec3 c[4], int n, const Vec3& face_n, Sample sample) {
    m.size = n;
    m.face_normal = face_n;
    m.pos.assign(static_cast<size_t>(n * n), Vec3{});
    m.flat.assign(static_cast<size_t>(n * n), Vec3{});
    m.alpha.assign(static_cast<size_t>(n * n), 0.f);
    const double inv = 1.0 / (n - 1);
    for (int i = 0; i < n; ++i) {
        const Vec3 left = lerp(c[0], c[1], i * inv);
        const Vec3 right = lerp(c[3], c[2], i * inv);
        for (int j = 0; j < n; ++j) {
            const size_t k = static_cast<size_t>(i * n + j);  // our grid index
            const Vec3 flat = lerp(left, right, j * inv);
            m.flat[k] = flat;
            sample(i, j, flat, &m.pos[k], &m.alpha[k]);
        }
    }

    // Two triangles per cell, alternating the diagonal in a checkerboard (as Source does), and
    // wound so each triangle faces the same side as the base face.
    m.tris.clear();
    auto emit = [&](uint32_t a, uint32_t b, uint32_t c2) {
        const Vec3 nrm = cross(m.flat[b] - m.flat[a], m.flat[c2] - m.flat[a]);  // flat grid decides winding
        if (dot(nrm, face_n) >= 0) { m.tris.push_back(a); m.tris.push_back(b); m.tris.push_back(c2); }
        else { m.tris.push_back(a); m.tris.push_back(c2); m.tris.push_back(b); }
    };
    for (int i = 0; i + 1 < n; ++i)
        for (int j = 0; j + 1 < n; ++j) {
            const uint32_t v00 = static_cast<uint32_t>(i * n + j), v01 = v00 + 1;
            const uint32_t v10 = static_cast<uint32_t>((i + 1) * n + j), v11 = v10 + 1;
            if ((i + j) % 2 == 0) { emit(v00, v10, v11); emit(v00, v11, v01); }
            else { emit(v00, v10, v01); emit(v01, v10, v11); }
        }

    // Smooth normals: area-weighted sum of adjacent triangle normals of the displaced surface.
    m.normal.assign(m.pos.size(), Vec3{});
    for (size_t t = 0; t + 2 < m.tris.size(); t += 3) {
        const uint32_t a = m.tris[t], b = m.tris[t + 1], c2 = m.tris[t + 2];
        const Vec3 fn = cross(m.pos[b] - m.pos[a], m.pos[c2] - m.pos[a]);
        m.normal[a] = m.normal[a] + fn;
        m.normal[b] = m.normal[b] + fn;
        m.normal[c2] = m.normal[c2] + fn;
    }
    for (Vec3& v : m.normal) {
        v = normalize(v);
        if (length(v) < 0.5) v = face_n;  // degenerate (fully collapsed) area
    }
}

// Corners in the given winding, starting at the one nearest `start`.
void corners_from(const std::vector<Vec3>& poly, const Vec3& start, Vec3 c[4]) {
    int s = 0;
    double best = 1e300;
    for (int k = 0; k < 4; ++k) {
        const double dd = length(poly[static_cast<size_t>(k)] - start);
        if (dd < best) { best = dd; s = k; }
    }
    for (int k = 0; k < 4; ++k) c[k] = poly[static_cast<size_t>((s + k) % 4)];
}

}  // namespace

bool build(const vmf::Side& side, const geom::Face& base, DispMesh& m, std::string* err) {
    if (!side.disp) { if (err) *err = "side has no dispinfo"; return false; }
    const vmf::DispInfo& d = *side.disp;
    if (base.verts.size() != 4) {
        if (err) *err = "displacement base face has " + std::to_string(base.verts.size()) + " corners (need 4)";
        return false;
    }
    const int n = d.grid_size();
    if (static_cast<int>(d.distances.size()) != n * n || static_cast<int>(d.normals.size()) != n * n) {
        if (err) *err = "dispinfo arrays do not match power";
        return false;
    }
    Vec3 c[4];
    corners_from(base.verts, d.start_position, c);
    fill(m, c, n, base.plane.n, [&](int i, int j, const Vec3& flat, Vec3* pos, float* alpha) {
        const size_t src = static_cast<size_t>(j * n + i);  // VMF [row j][column i]
        *pos = flat + d.normals[src] * d.distances[src] + base.plane.n * d.elevation;
        *alpha = d.alphas.size() == static_cast<size_t>(n * n) ? d.alphas[src] : 0.f;
    });
    return true;
}

bool build_bsp(const bsp::Map& bm, int disp_index, DispMesh& m, std::string* err) {
    if (disp_index < 0 || static_cast<size_t>(disp_index) >= bm.disps.size()) {
        if (err) *err = "no such dispinfo";
        return false;
    }
    const bsp::Map::DispInfo& d = bm.disps[static_cast<size_t>(disp_index)];
    const bsp::Face& f = bm.faces[static_cast<size_t>(d.map_face)];
    std::vector<Vec3> poly = bsp::face_polygon(bm, f);
    if (poly.size() != 4) {
        if (err) *err = "displacement base face has " + std::to_string(poly.size()) + " corners (need 4)";
        return false;
    }
    // vbsp windings are clockwise seen from the front (bspmesh.cpp): reverse to our CCW.
    std::reverse(poly.begin(), poly.end());
    Vec3 pn{0, 0, 0};
    for (size_t i = 1; i + 1 < poly.size(); ++i) pn = pn + cross(poly[i] - poly[0], poly[i + 1] - poly[0]);
    if (length(pn) < 1e-9) {
        if (err) *err = "degenerate displacement base face";
        return false;
    }
    const Vec3 face_n = normalize(pn);
    const int n = d.grid();
    Vec3 c[4];
    corners_from(poly, d.start, c);
    fill(m, c, n, face_n, [&](int i, int j, const Vec3& flat, Vec3* pos, float* alpha) {
        const bsp::Map::DispVert& v = bm.disp_verts[static_cast<size_t>(d.vert_start + j * n + i)];
        *pos = flat + v.vec * v.dist;  // vbsp folds Hammer's offsets and elevation into vec/dist
        *alpha = v.alpha;
    });
    return true;
}

}  // namespace disp

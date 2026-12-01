#include "disp.h"

#include <cmath>

namespace disp {

using geom::cross;
using geom::dot;
using geom::length;
using geom::normalize;

namespace {
Vec3 lerp(const Vec3& a, const Vec3& b, double t) { return a + (b - a) * t; }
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

    // Corner order: start at the corner nearest startposition, keep the face winding.
    int start = 0;
    double best = 1e300;
    for (int k = 0; k < 4; ++k) {
        const double dd = length(base.verts[static_cast<size_t>(k)] - d.start_position);
        if (dd < best) { best = dd; start = k; }
    }
    Vec3 c[4];
    for (int k = 0; k < 4; ++k) c[k] = base.verts[static_cast<size_t>((start + k) % 4)];

    m.size = n;
    m.face_normal = base.plane.n;
    m.pos.assign(static_cast<size_t>(n * n), Vec3{});
    m.flat.assign(static_cast<size_t>(n * n), Vec3{});
    m.alpha.assign(static_cast<size_t>(n * n), 0.f);
    const double inv = 1.0 / (n - 1);
    for (int i = 0; i < n; ++i) {
        const Vec3 left = lerp(c[0], c[1], i * inv);
        const Vec3 right = lerp(c[3], c[2], i * inv);
        for (int j = 0; j < n; ++j) {
            const size_t k = static_cast<size_t>(i * n + j);       // our grid index
            const size_t src = static_cast<size_t>(j * n + i);     // VMF [row j][column i]
            const Vec3 flat = lerp(left, right, j * inv);
            m.flat[k] = flat;
            m.pos[k] = flat + d.normals[src] * d.distances[src] + base.plane.n * d.elevation;
            m.alpha[k] = d.alphas.size() == m.alpha.size() ? d.alphas[src] : 0.f;
        }
    }

    // Two triangles per cell, alternating the diagonal in a checkerboard (as Source does), and
    // wound so each triangle faces the same side as the base face.
    m.tris.clear();
    auto emit = [&](uint32_t a, uint32_t b, uint32_t c2) {
        const Vec3 nrm = cross(m.flat[b] - m.flat[a], m.flat[c2] - m.flat[a]);  // flat grid decides winding
        if (dot(nrm, base.plane.n) >= 0) { m.tris.push_back(a); m.tris.push_back(b); m.tris.push_back(c2); }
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
        if (length(v) < 0.5) v = base.plane.n;  // degenerate (fully collapsed) area
    }
    return true;
}

}  // namespace disp

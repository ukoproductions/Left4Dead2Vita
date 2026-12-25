// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "phy.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

#include "geom.h"
#include "vmf_stats.h"

namespace phy {

namespace {

template <class T>
bool rd(const std::vector<uint8_t>& b, size_t off, T* v) {
    if (off > b.size() || b.size() - off < sizeof(T)) return false;
    std::memcpy(v, b.data() + off, sizeof(T));
    return true;
}

constexpr double kInchesPerMetre = 39.3700787;
constexpr size_t kVphyHeader = 28;     // swapcompactsurfaceheader_t
constexpr size_t kSurfaceHeader = 48;  // IVP_Compact_Surface
constexpr size_t kLedgeHeader = 16;    // IVP_Compact_Ledge
constexpr size_t kTriangle = 16;       // IVP_Compact_Triangle (4 + 3 edges x 4)
constexpr size_t kPoint = 16;          // IVP_U_Float_Point (x, y, z, hesse)

}  // namespace

bool parse(const std::vector<uint8_t>& b, Collision* out, std::string* err) {
    auto fail = [&](const char* why) {
        if (err) *err = why;
        return false;
    };
    *out = Collision();
    int32_t hdr_size = 0, solids = 0;
    if (!rd(b, 0, &hdr_size) || !rd(b, 8, &solids) || hdr_size != 16) return fail("bad .phy header");
    if (solids < 1 || solids > 128) return fail("bad solid count");
    out->solid_count = solids;
    size_t pos = 16;
    for (int s = 0; s < solids; ++s) {
        int32_t solid_size = 0;
        if (!rd(b, pos, &solid_size) || solid_size <= 0 || pos + 4 + static_cast<size_t>(solid_size) > b.size())
            return fail("solid out of range");
        const size_t solid = pos + 4, solid_end = solid + static_cast<size_t>(solid_size);
        pos = solid_end;
        if (std::memcmp(b.data() + solid, "VPHY", 4) != 0) return fail("not a VPHY solid (old .phy format)");
        const size_t surf = solid + kVphyHeader;
        int32_t root = 0;
        if (!rd(b, surf + 32, &root) || root <= 0 || surf + static_cast<size_t>(root) > solid_end) return fail("bad ledge tree offset");
        if (std::memcmp(b.data() + surf + 44, "IVPS", 4) != 0) return fail("missing IVPS surface");
        const size_t ledges_end = surf + static_cast<size_t>(root);

        // Ledges are packed back to back (header + triangles); all of them share one point
        // pool that ends at the ledge tree.
        size_t led = surf + kSurfaceHeader, pool = 0;
        while (led < ledges_end && (pool == 0 || led < pool)) {
            int32_t point_off = 0;
            uint32_t flags = 0;
            int16_t ntri = 0;
            if (!rd(b, led, &point_off) || !rd(b, led + 8, &flags) || !rd(b, led + 12, &ntri) || ntri <= 0) return fail("bad ledge");
            // has_children_flag (bits 0-1): a ledge-tree node's convex wrapper around its
            // children, used by IVP for broadphase only. Not a collision piece: treating it as
            // one made every multi-piece prop a solid convex block (door frames closed the door).
            const bool wrapper = (flags & 3u) != 0;
            const long long p = static_cast<long long>(led) + point_off;
            if (p <= static_cast<long long>(led) || p > static_cast<long long>(ledges_end)) return fail("ledge points out of range");
            if (pool == 0) pool = static_cast<size_t>(p);
            if (led + kLedgeHeader + static_cast<size_t>(ntri) * kTriangle > ledges_end) return fail("ledge triangles out of range");
            if (wrapper) {
                led += kLedgeHeader + static_cast<size_t>(ntri) * kTriangle;
                continue;
            }
            Hull h;
            h.solid = s;
            std::map<int, int> local;  // pool index -> hull point
            for (int t = 0; t < ntri; ++t) {
                std::array<int, 3> tri{};
                for (int e = 0; e < 3; ++e) {
                    uint32_t edge = 0;
                    rd(b, led + kLedgeHeader + static_cast<size_t>(t) * kTriangle + 4 + static_cast<size_t>(e) * 4, &edge);
                    const int pi = static_cast<int>(edge & 0xFFFF);
                    auto it = local.find(pi);
                    if (it == local.end()) {
                        float q[3];
                        const size_t po = static_cast<size_t>(p) + static_cast<size_t>(pi) * kPoint;
                        if (po + 12 > ledges_end || !rd(b, po, &q)) return fail("point out of range");
                        h.points.push_back({q[0] * kInchesPerMetre, q[2] * kInchesPerMetre, -q[1] * kInchesPerMetre});
                        it = local.emplace(pi, static_cast<int>(h.points.size()) - 1).first;
                    }
                    tri[static_cast<size_t>(e)] = it->second;
                }
                h.tris.push_back(tri);
            }
            out->hulls.push_back(std::move(h));
            led += kLedgeHeader + static_cast<size_t>(ntri) * kTriangle;
        }
    }
    if (out->hulls.empty()) return fail("no convex pieces");
    if (pos < b.size()) {
        size_t end = pos;
        while (end < b.size() && b[end] != 0) ++end;
        out->text.assign(reinterpret_cast<const char*>(b.data() + pos), end - pos);
    }
    return true;
}

bool load(const gamefs::GameFS& fs, const std::string& mdl_path, Collision* out, std::string* err) {
    std::string p = mdl_path;
    std::transform(p.begin(), p.end(), p.begin(), [](unsigned char c) { return static_cast<char>(c == '\\' ? '/' : std::tolower(c)); });
    if (p.size() < 4) { if (err) *err = "bad path"; return false; }
    p = p.substr(0, p.size() - 4) + ".phy";
    std::vector<uint8_t> bytes;
    if (!fs.read(p, bytes)) { if (err) *err = "no .phy"; return false; }
    return parse(bytes, out, err);
}

bool hull_planes(const std::vector<Vec3>& pts, const std::vector<std::array<int, 3>>& tris, std::vector<Plane>& out) {
    out.clear();
    if (pts.size() < 4) return false;
    Vec3 c{0, 0, 0};
    vmf::Bounds bb;
    for (const Vec3& p : pts) { c = c + p; bb.add(p); }
    c = c * (1.0 / static_cast<double>(pts.size()));
    auto add = [&](Vec3 n, double d) {
        for (const Plane& q : out)
            if (geom::dot(q.n, n) > 0.9999 && std::fabs(q.d - d) < 0.01) return;
        out.push_back({n, d});
    };
    for (const auto& t : tris) {
        const Vec3 &a = pts[static_cast<size_t>(t[0])], &b2 = pts[static_cast<size_t>(t[1])], &c2 = pts[static_cast<size_t>(t[2])];
        Vec3 n = geom::cross(b2 - a, c2 - a);
        const double len = geom::length(n);
        if (len < 1e-9) continue;
        n = n * (1.0 / len);
        double d = geom::dot(n, a);
        if (geom::dot(n, c) > d) { n = n * -1.0; d = -d; }  // face away from the centroid
        add(n, d);
    }
    const size_t faces = out.size();
    if (faces < 4) return false;
    // Hull is convex: every point must be inside every plane (small tolerance for float data).
    for (const Plane& q : out)
        for (const Vec3& p : pts)
            if (geom::dot(q.n, p) > q.d + 0.5) return false;
    add({1, 0, 0}, bb.hi.x); add({-1, 0, 0}, -bb.lo.x);
    add({0, 1, 0}, bb.hi.y); add({0, -1, 0}, -bb.lo.y);
    add({0, 0, 1}, bb.hi.z); add({0, 0, -1}, -bb.lo.z);
    // Edge bevels (task 11c): a box swept against a convex hull collides with the Minkowski
    // sum of the two, whose faces are the hull's faces, the box's (axial) faces and planes
    // spanned by a hull edge and a box edge (an axis). Without the last group the expanded
    // planes stick out past slanted edges and corners ("phantom" collision: snagging, blocked
    // gaps). Add every such plane that supports the hull, i.e. has all points behind it.
    std::vector<std::pair<int, int>> edges;
    for (const auto& t : tris)
        for (int e = 0; e < 3; ++e) {
            int i0 = t[static_cast<size_t>(e)], i1 = t[static_cast<size_t>((e + 1) % 3)];
            if (i0 > i1) std::swap(i0, i1);
            if (i0 != i1) edges.push_back({i0, i1});
        }
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    const Vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (const auto& [i0, i1] : edges) {
        const Vec3& p0 = pts[static_cast<size_t>(i0)];
        const Vec3 dir = pts[static_cast<size_t>(i1)] - p0;
        if (geom::length(dir) < 1e-6) continue;
        for (const Vec3& ax : axes)
            for (double sgn : {1.0, -1.0}) {
                Vec3 n = geom::cross(dir, ax * sgn);
                const double len = geom::length(n);
                if (len < 1e-6 * geom::length(dir)) continue;  // edge parallel to the axis
                n = n * (1.0 / len);
                const double d = geom::dot(n, p0);
                bool supports = true;
                for (const Vec3& p : pts)
                    if (geom::dot(n, p) > d + 0.01) { supports = false; break; }
                if (supports) add(n, d);
            }
    }
    return bb.hi.x > bb.lo.x && bb.hi.y > bb.lo.y && bb.hi.z > bb.lo.z;
}

}  // namespace phy

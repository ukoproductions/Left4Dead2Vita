// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "physconv.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "settle.h"

namespace physconv {
namespace {

using vmf::Vec3;
double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

struct Strings {
    std::string all = std::string(1, '\0');  // 0: the empty one
    std::map<std::string, uint32_t> at;
    uint32_t add(const std::string& s) {
        if (s.empty()) return 0;
        const auto it = at.find(s);
        if (it != at.end()) return it->second;
        const uint32_t o = static_cast<uint32_t>(all.size());
        all += s;
        all += '\0';
        return at[s] = o;
    }
};

}  // namespace

void Bodies::add(int entity, uint32_t instance, const std::string& model, const phy::Collision& c, uint32_t flags) {
    if (c.solid_count != 1 || c.hulls.empty()) return;
    shapes.emplace(model, c);
    One o;
    o.entity = entity, o.instance = instance, o.shape = model, o.flags = flags;
    list.push_back(std::move(o));
}

bool hull_of(const std::vector<phy::Plane>& pl, phy::Hull* out) {
    *out = phy::Hull();
    auto cross = [](const Vec3& a, const Vec3& b) { return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    std::vector<Vec3>& pts = out->points;
    for (size_t i = 0; i < pl.size(); ++i)
        for (size_t j = i + 1; j < pl.size(); ++j)
            for (size_t k = j + 1; k < pl.size(); ++k) {
                const Vec3 a = cross(pl[j].n, pl[k].n), b = cross(pl[k].n, pl[i].n), c = cross(pl[i].n, pl[j].n);
                const double d = dot(pl[i].n, a);
                if (std::fabs(d) < 1e-6) continue;
                const Vec3 p{(a.x * pl[i].d + b.x * pl[j].d + c.x * pl[k].d) / d, (a.y * pl[i].d + b.y * pl[j].d + c.y * pl[k].d) / d,
                             (a.z * pl[i].d + b.z * pl[j].d + c.z * pl[k].d) / d};
                bool ok = true;
                for (const phy::Plane& q : pl) ok = ok && dot(q.n, p) <= q.d + 0.01;
                for (const Vec3& o : pts) ok = ok && std::fabs(o.x - p.x) + std::fabs(o.y - p.y) + std::fabs(o.z - p.z) > 0.05;
                if (ok) pts.push_back(p);
            }
    if (pts.size() < 4) return false;
    for (const phy::Plane& q : pl) {  // each side's corners, around it
        std::vector<int> on;
        Vec3 mid{0, 0, 0};
        for (size_t i = 0; i < pts.size(); ++i)
            if (std::fabs(dot(q.n, pts[i]) - q.d) < 0.05) on.push_back(int(i)), mid = {mid.x + pts[i].x, mid.y + pts[i].y, mid.z + pts[i].z};
        if (on.size() < 3) continue;
        const double n = double(on.size());
        mid = {mid.x / n, mid.y / n, mid.z / n};
        const Vec3 u = std::fabs(q.n.x) > 0.7 ? cross(q.n, Vec3{0, 1, 0}) : cross(q.n, Vec3{1, 0, 0}), v = cross(q.n, u);
        auto angle = [&](int i) {
            const Vec3 r{pts[size_t(i)].x - mid.x, pts[size_t(i)].y - mid.y, pts[size_t(i)].z - mid.z};
            return std::atan2(dot(r, v), dot(r, u));
        };
        std::sort(on.begin(), on.end(), [&](int a, int b) { return angle(a) < angle(b); });
        for (size_t i = 1; i + 1 < on.size(); ++i) out->tris.push_back({on[0], on[i], on[i + 1]});
    }
    return out->tris.size() >= 4;
}

double volume_of(const phy::Hull& h) {
    double v = 0;
    Vec3 m{0, 0, 0};
    for (const Vec3& p : h.points) m = {m.x + p.x / double(h.points.size()), m.y + p.y / double(h.points.size()), m.z + p.z / double(h.points.size())};
    for (const auto& t : h.tris) {
        Vec3 e[3];
        for (size_t k = 0; k < 3; ++k) {
            const Vec3& p = h.points[size_t(t[k])];
            e[k] = {p.x - m.x, p.y - m.y, p.z - m.z};
        }
        v += std::fabs(e[0].x * (e[1].y * e[2].z - e[1].z * e[2].y) + e[0].y * (e[1].z * e[2].x - e[1].x * e[2].z) + e[0].z * (e[1].x * e[2].y - e[1].y * e[2].x)) / 6;
    }
    return v;
}

float solid_number(const phy::Collision& c, const char* key, float def) {
    const std::string v = breakmodels::solid_key(c, key);
    return v.empty() ? def : static_cast<float>(std::atof(v.c_str()));
}

std::vector<uint8_t> write(const Bodies& b, const breakmodels::Surfaces& surfaces, breakmodels::SurfaceTable& table, Stats* st) {
    Strings text;
    std::vector<vphysfmt::Shape> shapes;
    std::vector<vphysfmt::Piece> pieces;
    std::vector<float> points;
    std::vector<vphysfmt::Plane> planes;
    std::vector<vphysfmt::Edge> edges;
    std::vector<vphysfmt::Body> bodies;
    std::map<std::string, uint32_t> index;
    for (const auto& [model, c] : b.shapes) {
        settle::Body body;
        if (!settle::make_body(c, &body)) continue;
        vphysfmt::Shape s{};
        s.mass = std::max(solid_number(c, "mass", 1.f), 0.1f);
        s.damping = solid_number(c, "damping", 0.f);
        s.rotdamping = solid_number(c, "rotdamping", 0.f);
        s.drag = solid_number(c, "drag", -1.f);
        const double heavy = double(s.mass) * std::max(solid_number(c, "inertia", 1.f), 0.01f);
        s.com[0] = float(body.center.x), s.com[1] = float(body.center.y), s.com[2] = float(body.center.z);
        const int at[6][2] = {{0, 0}, {1, 1}, {2, 2}, {0, 1}, {0, 2}, {1, 2}};
        for (int k = 0; k < 6; ++k) s.inertia[k] = float(body.inertia[at[k][0]][at[k][1]] * heavy);
        s.radius = float(body.radius) + 0.01f;
        s.material = table.id(breakmodels::surfaceprop(c));
        s.first_piece = static_cast<uint32_t>(pieces.size());
        for (const phy::Hull& h : c.hulls) {
            std::vector<phy::Plane> all;
            if (h.points.size() < 4 || !phy::hull_planes(h.points, h.tris, all)) continue;
            if (h.points.size() > vphysfmt::kMaxPiecePoints) { ++st->left_out; continue; }
            vphysfmt::Piece p{};
            for (int k = 0; k < 3; ++k) p.mn[k] = 1e30f, p.mx[k] = -1e30f;
            p.first_point = static_cast<uint32_t>(points.size() / 3);
            p.point_count = static_cast<uint32_t>(h.points.size());
            for (const Vec3& q : h.points) {
                const float f[3] = {float(q.x), float(q.y), float(q.z)};
                for (int k = 0; k < 3; ++k) p.mn[k] = std::min(p.mn[k], f[k]), p.mx[k] = std::max(p.mx[k], f[k]), points.push_back(f[k]);
            }
            p.first_plane = static_cast<uint32_t>(planes.size());
            for (const phy::Plane& q : all) {  // its own sides; not those hull_planes adds along the axes
                int on = 0;
                for (const Vec3& v : h.points) on += std::fabs(dot(q.n, v) - q.d) < 0.03;
                if (on >= 3) planes.push_back({{float(q.n.x), float(q.n.y), float(q.n.z)}, float(q.d)});
            }
            p.plane_count = static_cast<uint32_t>(planes.size()) - p.first_plane;
            // The edges between two sides that lie in different planes.
            std::map<std::pair<int, int>, std::vector<Vec3>> sides;
            for (const auto& t : h.tris) {
                const Vec3 &q0 = h.points[size_t(t[0])], &q1 = h.points[size_t(t[1])], &q2 = h.points[size_t(t[2])];
                const Vec3 u{q1.x - q0.x, q1.y - q0.y, q1.z - q0.z}, v{q2.x - q0.x, q2.y - q0.y, q2.z - q0.z};
                Vec3 n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
                const double l = std::sqrt(dot(n, n));
                if (l < 1e-9) continue;
                n = {n.x / l, n.y / l, n.z / l};
                for (int k = 0; k < 3; ++k) {
                    const int i = t[size_t(k)], j = t[size_t((k + 1) % 3)];
                    sides[{std::min(i, j), std::max(i, j)}].push_back(n);
                }
            }
            p.first_edge = static_cast<uint32_t>(edges.size());
            for (const auto& [e, n] : sides)
                if ((n.size() < 2 || dot(n[0], n[1]) < 0.999) && edges.size() - p.first_edge < 3 * vphysfmt::kMaxPiecePoints)
                    edges.push_back({uint8_t(e.first), uint8_t(e.second)});
            p.edge_count = static_cast<uint32_t>(edges.size()) - p.first_edge;
            if (p.plane_count < 4 || p.plane_count > 2 * vphysfmt::kMaxPiecePoints) {
                points.resize(size_t(p.first_point) * 3);
                planes.resize(p.first_plane);
                edges.resize(p.first_edge);
                ++st->left_out;
                continue;
            }
            pieces.push_back(p);
        }
        s.piece_count = static_cast<uint32_t>(pieces.size()) - s.first_piece;
        if (!s.piece_count) continue;
        index[model] = static_cast<uint32_t>(shapes.size());
        shapes.push_back(s);
    }
    for (const Bodies::One& o : b.list) {
        const auto it = index.find(o.shape);
        if (it == index.end()) { ++st->left_out; continue; }
        bodies.push_back({o.entity, o.instance, it->second, o.flags});
        if (o.flags & vphysfmt::kPiece) ++st->pieces_of_broken;
        else ++st->bodies;
    }
    std::vector<vphysfmt::Material> materials;
    for (size_t k = 0; k <= table.size(); ++k) {
        const breakmodels::Surface s = surfaces.get(table.name(static_cast<uint8_t>(k)));
        vphysfmt::Material m{};
        m.friction = s.friction, m.elasticity = s.elasticity, m.density = s.density, m.hardness = s.hardness;
        m.hard_threshold = s.hard_threshold, m.hard_speed = s.hard_speed;
        m.soft = text.add(s.impact_soft), m.hard = text.add(s.impact_hard), m.scrape = text.add(s.scrape);
        materials.push_back(m);
    }
    vphysfmt::Header h{};
    std::memcpy(h.magic, vphysfmt::kMagic, 4);
    h.version = vphysfmt::kVersion;
    h.material_count = static_cast<uint32_t>(materials.size());
    h.shape_count = static_cast<uint32_t>(shapes.size());
    h.piece_count = static_cast<uint32_t>(pieces.size());
    h.point_count = static_cast<uint32_t>(points.size() / 3);
    h.plane_count = static_cast<uint32_t>(planes.size());
    h.edge_count = static_cast<uint32_t>(edges.size());
    h.body_count = static_cast<uint32_t>(bodies.size());
    h.string_size = static_cast<uint32_t>(text.all.size());
    std::vector<uint8_t> out;
    auto put = [&](const void* p, size_t n) {
        const uint8_t* q = static_cast<const uint8_t*>(p);
        if (n) out.insert(out.end(), q, q + n);
    };
    put(&h, sizeof h);
    put(materials.data(), materials.size() * sizeof materials[0]);
    put(shapes.data(), shapes.size() * sizeof shapes[0]);
    put(pieces.data(), pieces.size() * sizeof pieces[0]);
    put(points.data(), points.size() * 4);
    put(planes.data(), planes.size() * sizeof planes[0]);
    put(bodies.data(), bodies.size() * sizeof bodies[0]);
    put(edges.data(), edges.size() * sizeof edges[0]);
    put(text.all.data(), text.all.size());
    st->shapes = shapes.size();
    st->pieces = pieces.size();
    st->points = points.size() / 3;
    st->bytes = out.size();
    return out;
}

}  // namespace physconv

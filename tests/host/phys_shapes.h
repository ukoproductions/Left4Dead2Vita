// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Shapes for the tests of the physics: a .vphys made of boxes.
#pragma once

#include <cstring>
#include <string>
#include <vector>

#include "vphys_format.h"

struct PhysShapes {
    std::vector<vphysfmt::Material> materials;
    std::vector<vphysfmt::Shape> shapes;
    std::vector<vphysfmt::Piece> pieces;
    std::vector<float> points;
    std::vector<vphysfmt::Plane> planes;
    std::vector<vphysfmt::Edge> edges;
    std::vector<vphysfmt::Body> bodies;
    std::string strings = std::string(1, '\0');
    std::vector<uint8_t> file;
    vphysfmt::View v;

    PhysShapes() { material(0.8f, 0.25f, 2000.f); }
    uint32_t text(const char* s) {
        const uint32_t at = static_cast<uint32_t>(strings.size());
        strings += s;
        strings += '\0';
        return at;
    }
    uint32_t material(float friction, float elasticity, float density, const char* soft = "", const char* hard = "") {
        vphysfmt::Material m{};
        m.friction = friction, m.elasticity = elasticity, m.density = density, m.hardness = 1, m.hard_threshold = 0.5f;
        m.soft = *soft ? text(soft) : 0, m.hard = *hard ? text(hard) : 0;
        materials.push_back(m);
        return static_cast<uint32_t>(materials.size() - 1);
    }
    void piece(const float lo[3], const float hi[3]) {
        vphysfmt::Piece p{};
        std::memcpy(p.mn, lo, 12), std::memcpy(p.mx, hi, 12);
        p.first_point = static_cast<uint32_t>(points.size() / 3), p.point_count = 8;
        for (int c = 0; c < 8; ++c)
            for (int a = 0; a < 3; ++a) points.push_back((c >> a & 1) ? hi[a] : lo[a]);
        p.first_plane = static_cast<uint32_t>(planes.size()), p.plane_count = 6;
        for (int a = 0; a < 3; ++a) {
            vphysfmt::Plane q{{0, 0, 0}, hi[a]}, r{{0, 0, 0}, -lo[a]};
            q.n[a] = 1, r.n[a] = -1;
            planes.push_back(q), planes.push_back(r);
        }
        p.first_edge = static_cast<uint32_t>(edges.size()), p.edge_count = 12;
        for (int c = 0; c < 8; ++c)
            for (int a = 0; a < 3; ++a)
                if (!(c >> a & 1)) edges.push_back({static_cast<uint8_t>(c), static_cast<uint8_t>(c | 1 << a)});
        pieces.push_back(p);
    }
    // A box of that size about the model's origin.
    uint32_t box(float x, float y, float z, float mass, uint32_t mat = 0) {
        const float lo[3] = {-x / 2, -y / 2, -z / 2}, hi[3] = {x / 2, y / 2, z / 2};
        vphysfmt::Shape s{};
        s.mass = mass;
        s.inertia[0] = mass * (y * y + z * z) / 12, s.inertia[1] = mass * (x * x + z * z) / 12, s.inertia[2] = mass * (x * x + y * y) / 12;
        s.radius = 0.5f * std::sqrt(x * x + y * y + z * z);
        s.material = mat;
        s.first_piece = static_cast<uint32_t>(pieces.size()), s.piece_count = 1;
        piece(lo, hi);
        shapes.push_back(s);
        return static_cast<uint32_t>(shapes.size() - 1);
    }
    void body(int entity, uint32_t instance, uint32_t shape, uint32_t flags = 0) { bodies.push_back({entity, instance, shape, flags}); }
    const std::vector<uint8_t>& bytes() {
        vphysfmt::Header h{};
        std::memcpy(h.magic, vphysfmt::kMagic, 4);
        h.version = vphysfmt::kVersion;
        h.material_count = static_cast<uint32_t>(materials.size()), h.shape_count = static_cast<uint32_t>(shapes.size()), h.piece_count = static_cast<uint32_t>(pieces.size());
        h.point_count = static_cast<uint32_t>(points.size() / 3), h.plane_count = static_cast<uint32_t>(planes.size()), h.edge_count = static_cast<uint32_t>(edges.size());
        h.body_count = static_cast<uint32_t>(bodies.size()), h.string_size = static_cast<uint32_t>(strings.size());
        file.clear();
        auto put = [&](const void* p, size_t n) {
            const uint8_t* b = static_cast<const uint8_t*>(p);
            if (n) file.insert(file.end(), b, b + n);
        };
        put(&h, sizeof h), put(materials.data(), materials.size() * sizeof materials[0]), put(shapes.data(), shapes.size() * sizeof shapes[0]);
        put(pieces.data(), pieces.size() * sizeof pieces[0]), put(points.data(), points.size() * 4), put(planes.data(), planes.size() * sizeof planes[0]);
        put(bodies.data(), bodies.size() * sizeof bodies[0]), put(edges.data(), edges.size() * 2), put(strings.data(), strings.size());
        return file;
    }
    const vphysfmt::View* view() {
        bytes();
        return vphysfmt::parse(file.data(), file.size(), &v) ? &v : nullptr;
    }
};

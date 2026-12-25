// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// A map made of boxes, for the tests of what moves, triggers and buttons: a static world, brush models
// that belong to entities, and the entity lump, as a converted map would have them (no drawing, no props).
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "vmap_reader.h"

struct BoxMap {
    vmapfmt::VmapHeader h{};
    vmapfmt::VmapView v;
    std::vector<vmapfmt::CollisionBrush> brushes;
    std::vector<vmapfmt::Plane> planes;
    std::vector<vmapfmt::BrushModel> models;
    std::vector<uint32_t> ladder_sides;  // planes of climbable brushes that only the infected climb
    std::string text = "{\n\"classname\" \"worldspawn\"\n}\n";
    uint32_t entities = 1;

    static vmapfmt::CollisionBrush make(std::vector<vmapfmt::Plane>& planes, const float lo[3], const float hi[3], uint32_t contents) {
        vmapfmt::CollisionBrush b{};
        std::memcpy(b.bounds_min, lo, 12);
        std::memcpy(b.bounds_max, hi, 12);
        b.first_plane = static_cast<uint32_t>(planes.size());
        b.plane_count = 6;
        b.contents = contents;
        for (int a = 0; a < 3; ++a) {
            vmapfmt::Plane p{{0, 0, 0}, hi[a]}, q{{0, 0, 0}, -lo[a]};
            p.n[a] = 1;
            q.n[a] = -1;
            planes.push_back(p);
            planes.push_back(q);
        }
        return b;
    }
    // The static world's come first.
    void box(float x0, float y0, float z0, float x1, float y1, float z1, uint32_t contents = vmapfmt::CONTENTS_SOLID) {
        const float lo[3] = {x0, y0, z0}, hi[3] = {x1, y1, z1};
        brushes.push_back(make(planes, lo, hi, contents));
    }
    // An entity; with `lo` and `hi` it gets a brush model of that box. Returns its index.
    int entity(const std::string& kv, const float* lo = nullptr, const float* hi = nullptr, bool trigger = false) {
        text += "{\n" + kv + "}\n";
        const int e = static_cast<int>(entities++);
        if (!lo) return e;
        vmapfmt::BrushModel m{};
        m.entity = static_cast<uint32_t>(e);
        m.bsp_model = static_cast<uint32_t>(models.size() + 1);
        const size_t at = kv.find("\"origin\" \"");
        if (at != std::string::npos) std::sscanf(kv.c_str() + at + 10, "%f %f %f", &m.origin[0], &m.origin[1], &m.origin[2]);
        std::memcpy(m.bounds_min, lo, 12);
        std::memcpy(m.bounds_max, hi, 12);
        m.first_brush = static_cast<uint32_t>(brushes.size());
        m.brush_count = 1;
        m.flags = trigger ? static_cast<uint32_t>(vmapfmt::BM_TRIGGER) : 0u;
        models.push_back(m);
        brushes.push_back(make(planes, lo, hi, vmapfmt::CONTENTS_SOLID));
        return e;
    }
    const vmapfmt::VmapView& view() {
        h.coll_brushes.count = static_cast<uint32_t>(brushes.size());
        h.coll_planes.count = static_cast<uint32_t>(planes.size());
        h.brush_models.count = static_cast<uint32_t>(models.size());
        h.flags = vmapfmt::VMAP_LADDER_SIDES;
        h.ladder_sides.count = static_cast<uint32_t>(ladder_sides.size());
        v.ladder_sides = ladder_sides.data();
        v.header = &h;
        v.coll_brushes = brushes.data();
        v.coll_planes = planes.data();
        v.brush_models = models.data();
        v.entities = text.c_str();
        v.entities_size = static_cast<uint32_t>(text.size() + 1);
        return v;
    }
};

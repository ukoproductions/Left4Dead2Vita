// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 a made-up nav mesh for the tests, built the way the converter builds one.
#pragma once

#include <string.h>

#include <optional>
#include <string>
#include <vector>

#include "area_state.h"
#include "nav.h"
#include "navmesh.h"
#include "vnav_reader.h"

struct NavMaker {
    nav::Mesh m;
    std::vector<uint32_t> buf;       // the .vnav, 4-byte aligned
    std::vector<uint8_t> vvis;
    vnavfmt::VnavView view;
    navm::NavMesh mesh;
    areas::Sights sights;

    NavMaker() { m.version = 16, m.sub_version = 14; }
    // Returns its index; `z` its floor.
    int area(float x0, float y0, float x1, float y1, float z = 0, uint32_t flags = 0, uint32_t attributes = 0) {
        nav::Area a;
        a.id = static_cast<uint32_t>(m.areas.size()) + 1;
        a.x0 = x0, a.y0 = y0, a.x1 = x1, a.y1 = y1;
        a.z_nw = a.z_ne = a.z_se = a.z_sw = z;
        a.l4d2_flags = flags;
        a.attributes = attributes;
        a.light = 1.f;
        m.areas.push_back(a);
        return static_cast<int>(m.areas.size()) - 1;
    }
    // A link from a to b; `both`: and back.
    void link(int a, int b, bool both = true) {
        const nav::Area &p = m.areas[static_cast<size_t>(a)], &q = m.areas[static_cast<size_t>(b)];
        const int dir = q.x0 >= p.x1 ? vnavfmt::NAV_EAST : q.x1 <= p.x0 ? vnavfmt::NAV_WEST : q.y0 >= p.y1 ? vnavfmt::NAV_SOUTH : vnavfmt::NAV_NORTH;
        m.areas[static_cast<size_t>(a)].conn[dir].push_back(q.id);
        if (both) link(b, a, false);
    }
    void sees(int a, int b, uint8_t what) { m.areas[static_cast<size_t>(a)].sees.push_back(static_cast<uint32_t>(b) << 2 | what); }
    // Every area of a row or grid sees the others so much.
    void all_see(uint8_t what) {
        for (size_t a = 0; a < m.areas.size(); ++a)
            for (size_t b = 0; b < m.areas.size(); ++b)
                if (a != b) sees(static_cast<int>(a), static_cast<int>(b), what);
    }
    bool build() {
        std::string err;
        std::vector<uint8_t> v;
        if (!nav::build_vnav(m, std::nullopt, 0, v, nullptr, &err)) return false;
        buf.assign((v.size() + 3) / 4, 0);
        memcpy(buf.data(), v.data(), v.size());
        const char* perr = nullptr;
        if (!vnavfmt::parse_vnav(buf.data(), v.size(), &view, &perr)) return false;
        mesh.init(view);
        if (!nav::build_vvis(m, std::nullopt, 0, static_cast<uint32_t>(v.size()), vvis, nullptr, &err)) return false;
        return sights.open(read, &vvis, static_cast<uint32_t>(vvis.size()), static_cast<uint32_t>(v.size()), mesh.area_count());
    }
    static bool read(void* ctx, uint32_t at, void* out, uint32_t n) {
        const std::vector<uint8_t>& f = *static_cast<std::vector<uint8_t>*>(ctx);
        if (at > f.size() || f.size() - at < n) return false;
        memcpy(out, f.data() + at, n);
        return true;
    }
};

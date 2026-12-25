// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fog.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <strings.h>

namespace fog {

namespace {

double num(const vmf::Entity& e, const char* key, double dflt) {
    const std::string v(e.get(key));
    if (v.empty()) return dflt;
    char* end = nullptr;
    const double d = std::strtod(v.c_str(), &end);
    return end == v.c_str() ? dflt : d;
}

vmapfmt::Fog from_controller(const vmf::Entity& e) {
    vmapfmt::Fog f{};
    int r = 0, g = 0, b = 0;
    if (std::sscanf(std::string(e.get("fogcolor")).c_str(), "%d %d %d", &r, &g, &b) != 3) r = g = b = 0;
    // v1.0.0 [Bin] client 0x101cd5a0: with HDR the colour's numbers times "HDRColorScale", then / 255 (before it
    // becomes linear light). No Mercy, Crash Course, Death Toll and Dead Air have 0.4 to 0.6.
    const double hdr = num(e, "HDRColorScale", 1);
    f.color[0] = static_cast<float>(r * hdr / 255.0);
    f.color[1] = static_cast<float>(g * hdr / 255.0);
    f.color[2] = static_cast<float>(b * hdr / 255.0);
    f.start = static_cast<float>(num(e, "fogstart", 0));
    f.end = static_cast<float>(num(e, "fogend", 0));
    f.max_density = static_cast<float>(num(e, "fogmaxdensity", 1));
    f.far_z = static_cast<float>(num(e, "farz", -1));
    if (f.far_z <= 0) f.far_z = 0;
    f.enabled = num(e, "fogenable", 0) != 0 && f.end > f.start && f.max_density > 0 ? 1u : 0u;
    return f;
}

// Bounds of a brush entity from its side plane points (Hammer writes face corners).
std::optional<vmf::Bounds> brush_bounds(const vmf::Entity& e) {
    vmf::Bounds b;
    bool any = false;
    for (const vmf::Solid& s : e.solids)
        for (const vmf::Side& sd : s.sides)
            for (const vmf::Vec3& p : sd.plane) {
                if (!any) { b.lo = b.hi = p; any = true; continue; }
                b.lo = {std::min(b.lo.x, p.x), std::min(b.lo.y, p.y), std::min(b.lo.z, p.z)};
                b.hi = {std::max(b.hi.x, p.x), std::max(b.hi.y, p.y), std::max(b.hi.z, p.z)};
            }
    if (!any && e.model_bounds) {  // compiled map: the brush model's box
        b.lo = (*e.model_bounds)[0];
        b.hi = (*e.model_bounds)[1];
        any = true;
    }
    if (!any) return std::nullopt;
    return b;
}

}  // namespace

std::optional<Choice> pick(const vmf::Map& map, const std::optional<vmf::Bounds>& region) {
    const vmf::Entity* master = nullptr;
    const vmf::Entity* first = nullptr;
    for (const vmf::Entity& e : map.entities) {
        if (e.classname != "env_fog_controller") continue;
        if (!first) first = &e;
        if (!master && (static_cast<long>(num(e, "spawnflags", 0)) & 1)) master = &e;
    }
    if (!first) return std::nullopt;

    // Smallest enabled fog_volume containing the region centre, with a known controller.
    const vmf::Entity* by_volume = nullptr;
    if (region) {
        const vmf::Vec3 c{(region->lo.x + region->hi.x) * 0.5, (region->lo.y + region->hi.y) * 0.5, (region->lo.z + region->hi.z) * 0.5};
        double best = std::numeric_limits<double>::infinity();
        for (const vmf::Entity& v : map.entities) {
            if (v.classname != "fog_volume" || num(v, "StartDisabled", 0) != 0) continue;
            const std::string name(v.get("FogName"));
            if (name.empty()) continue;
            const std::optional<vmf::Bounds> b = brush_bounds(v);
            if (!b || !b->contains(c)) continue;
            const double vol = (b->hi.x - b->lo.x) * (b->hi.y - b->lo.y) * (b->hi.z - b->lo.z);
            if (vol >= best) continue;
            for (const vmf::Entity& e : map.entities)
                if (e.classname == "env_fog_controller" && strcasecmp(std::string(e.get("targetname")).c_str(), name.c_str()) == 0) {
                    by_volume = &e;
                    best = vol;
                    break;
                }
        }
    }
    const vmf::Entity* e = by_volume ? by_volume : (master ? master : first);
    Choice ch;
    ch.fog = from_controller(*e);
    ch.controller = std::string(e->get("targetname"));
    ch.reason = by_volume ? "fog_volume" : (master ? "master" : "first controller");
    return ch;
}

}  // namespace fog

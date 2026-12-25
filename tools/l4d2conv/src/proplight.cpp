// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "proplight.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "bspmesh.h"
#include "props.h"

namespace proplight {

namespace {

std::tuple<std::string, long, long, long> key(const std::string& model, const vmf::Vec3& o) {
    return {model, std::lround(o.x), std::lround(o.y), std::lround(o.z)};
}

uint32_t u32(const std::vector<uint8_t>& d, size_t o) {
    uint32_t v = 0;
    if (o + 4 <= d.size()) std::memcpy(&v, d.data() + o, 4);
    return v;
}

}  // namespace

float vertex_light_linear(uint8_t byte) {
    static const std::array<float, 256> table = [] {
        std::array<float, 256> t{};
        for (size_t i = 0; i < t.size(); ++i) t[i] = static_cast<float>(std::pow(2.0 * double(i) / 255.0, 2.2));
        return t;
    }();
    return table[byte];
}

// [Ours] The file keeps light in steps of 1/1024, so in the dark the hue of (1, 0, 0) steps is rounding
// alone. The game's exposure leaves that black; ours, fixed for the map and higher, would show it as red.
// `like`, the engine's rule for the same spot, gives the hue; every channel stays within the file's rounding.
void unround(const std::array<float, 3>& like, std::array<float, 3>& c) {
    double step[3], top = 0, most = 0;
    for (size_t i = 0; i < 3; ++i) {
        step[i] = std::round(double(c[i]) * 1024.0);
        top = std::max(top, step[i]);
        most = std::max(most, double(like[i]) * 1024.0);
    }
    if (top >= 16 || most <= 0) return;
    double h[3], sh = 0, hh = 0;
    for (size_t i = 0; i < 3; ++i) {
        h[i] = double(like[i]) * 1024.0 / most;
        sh += step[i] * h[i];
        hh += h[i] * h[i];
    }
    const double k = top > 0 ? sh / hh : std::min(most, 0.5);
    for (size_t i = 0; i < 3; ++i) c[i] = static_cast<float>(std::clamp(k * h[i], std::max(0.0, step[i] - 0.5), step[i] + 0.5) / 1024.0);
}

double cube_mean(const float cube[6][3]) {
    double s = 0;
    for (int k = 0; k < 6; ++k) s += (cube[k][0] + cube[k][1] + cube[k][2]) / 3.0;
    return s / 6.0;
}

std::array<float, 3> cube_light(const float cube[6][3], const vmf::Vec3& n) {
    const double w[3] = {n.x * n.x, n.y * n.y, n.z * n.z};
    const int side[3] = {n.x >= 0 ? 0 : 1, n.y >= 0 ? 2 : 3, n.z >= 0 ? 4 : 5};
    std::array<float, 3> c{0, 0, 0};
    for (int a = 0; a < 3; ++a)
        for (int ch = 0; ch < 3; ++ch) c[static_cast<size_t>(ch)] += static_cast<float>(w[a] * cube[side[a]][ch]);
    return c;
}

static double percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0;
    const size_t k = static_cast<size_t>(p * double(v.size() - 1));
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(k), v.end());
    return v[k];
}

Lighting::Lighting(const bsp::Map& bm, const gamefs::GameFS& fs, const std::optional<vmf::Bounds>& region) : bm_(bm), fs_(fs) {
    for (size_t i = 0; i < bm.static_props.size(); ++i) statics_[key(bm.static_props[i].model, bm.static_props[i].origin)] = static_cast<int>(i);
    for (const bsp::Map::WorldLight& L : bm.worldlights) has_styles_ = has_styles_ || L.style != 0;
    check_baked(region);
    check_engine_light(region);
}

// A check, nothing is scaled by it: the median ratio of lit ground (90th percentile luxel of the
// up-facing faces within 500 units) to a baked prop's lit top (90th percentile of its up-facing
// corners). Near 1 when both are decoded as the game does (before v0.66.4 the baked bytes were
// taken as linear, came out 2.75 times too bright in open moonlight and more in the dark, and
// were scaled down by this ratio).
void Lighting::check_baked(const std::optional<vmf::Bounds>& region) {
    struct Ground {
        vmf::Vec3 c;
        std::vector<double> v;
    };
    std::vector<Ground> ground;
    const double margin = 600;
    for (const bsp::Face& f : bm_.faces) {
        if (f.light_ofs < 0 || f.styles[0] != 0) continue;
        vmf::Vec3 n = bm_.planes[f.plane].n;
        if (f.side) n = {-n.x, -n.y, -n.z};
        if (f.dispinfo < 0 && n.z < 0.95) continue;
        const std::vector<vmf::Vec3> poly = bsp::face_polygon(bm_, f);
        if (poly.empty()) continue;
        vmf::Vec3 c{0, 0, 0};
        for (const vmf::Vec3& p : poly) c = {c.x + p.x, c.y + p.y, c.z + p.z};
        const double k = double(poly.size());
        c = {c.x / k, c.y / k, c.z / k};
        if (region && (c.x < region->lo.x - margin || c.x > region->hi.x + margin || c.y < region->lo.y - margin ||
                       c.y > region->hi.y + margin || c.z < region->lo.z - margin || c.z > region->hi.z + margin))
            continue;
        Ground g{c, {}};
        const size_t ns = size_t(f.lm_size[0] + 1) * size_t(f.lm_size[1] + 1);
        if (size_t(f.light_ofs) + ns * 4 > bm_.lighting.size()) continue;
        for (size_t i = 0; i < ns; ++i) {
            const uint8_t* q = &bm_.lighting[size_t(f.light_ofs) + i * 4];
            const int8_t e = static_cast<int8_t>(q[3]);
            g.v.push_back((bspmesh::luxel_linear(q[0], e) + bspmesh::luxel_linear(q[1], e) + bspmesh::luxel_linear(q[2], e)) / 3.0);
        }
        ground.push_back(std::move(g));
    }
    std::vector<double> ratios;
    for (size_t i = 0; i < bm_.static_props.size(); ++i) {
        const auto& sp = bm_.static_props[i];
        if (region && !region->contains(sp.origin)) continue;
        mdl::Model md;
        std::string err;
        if (!mdl::load(fs_, sp.model, &md, &err)) continue;
        std::vector<std::vector<std::array<float, 3>>> col;
        if (!vhv(static_cast<int>(i), md, col)) continue;
        double m[3][3];
        props::angle_matrix(sp.angles.x, sp.angles.y, sp.angles.z, m);
        std::vector<double> top;
        for (size_t mi = 0; mi < md.meshes.size(); ++mi)
            for (size_t k = 0; k < md.meshes[mi].tris.size(); ++k) {
                const vmf::Vec3& n = md.verts[md.meshes[mi].tris[k]].normal;
                if (m[2][0] * n.x + m[2][1] * n.y + m[2][2] * n.z < 0.95) continue;
                top.push_back((col[mi][k][0] + col[mi][k][1] + col[mi][k][2]) / 3.0);
            }
        if (top.size() < 20) continue;
        std::vector<double> g;
        for (const Ground& gr : ground)
            if (std::hypot(gr.c.x - sp.origin.x, gr.c.y - sp.origin.y) < 500 && std::fabs(gr.c.z - sp.origin.z) < 120)
                g.insert(g.end(), gr.v.begin(), gr.v.end());
        if (g.size() < 200) continue;
        const double pt = percentile(std::move(top), 0.9), pg = percentile(std::move(g), 0.9);
        if (pt > 5 / 255.0 && pg > 3 / 255.0) ratios.push_back(pg / pt);
    }
    ground_check_props = ratios.size();
    if (!ratios.empty()) ground_check_ratio = percentile(ratios, 0.5);
}

int Lighting::static_index(const std::string& model, const vmf::Vec3& origin) const {
    auto it = statics_.find(key(model, origin));
    if (it != statics_.end()) return it->second;
    // Decompiled origins can differ from the compiled ones by rounding: search +/- 1 unit.
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dz = -1; dz <= 1; ++dz) {
                auto it2 = statics_.find(key(model, {origin.x + dx, origin.y + dy, origin.z + dz}));
                if (it2 != statics_.end()) return it2->second;
            }
    return -1;
}

// .vhv: header (version, checksum, vertexFlags, vertexSize, vertexCount, numMeshes, 4 unused)
// = 40 bytes; then numMeshes x {lod, vertexCount, offset, 4 unused} (28 bytes); colours are 4
// bytes per vertex at `offset`, in Direct3D colour order B G R A (read as RGB, the moonlit
// c2m1 props came out orange against the blue-lit ground). LOD 0 entries follow the model's
// mesh order.
bool Lighting::vhv(int index, const mdl::Model& md, std::vector<std::vector<std::array<float, 3>>>& out) const {
    std::vector<uint8_t> d;
    if (index < 0 || !fs_.read("sp_hdr_" + std::to_string(index) + ".vhv", d) || d.size() < 40) return false;
    if (u32(d, 0) != 2 || u32(d, 12) != 4) return false;
    const uint32_t nmeshes = u32(d, 20);
    std::vector<std::pair<uint32_t, uint32_t>> lod0;  // (vertex count, offset) per mesh ordinal
    for (uint32_t k = 0; k < nmeshes; ++k) {
        const size_t h = 40 + static_cast<size_t>(k) * 28;
        if (h + 28 > d.size()) return false;
        if (u32(d, h) == 0) lod0.push_back({u32(d, h + 4), u32(d, h + 8)});
    }
    if (lod0.size() != md.mesh_vertex_counts.size()) return false;
    for (const auto& e : lod0)
        if (e.second + static_cast<size_t>(e.first) * 4 > d.size()) return false;
    // The colours are a stream for each mesh's hardware vertex buffer (VTX strip-group order),
    // so they are looked up per triangle corner (Mesh::tri_hw). Checked: corners sharing
    // position and normal get identical colours this way (0.0000 mean difference), but differ
    // like random pairs when indexed by model vertex.
    out.assign(md.meshes.size(), {});
    for (size_t mi = 0; mi < md.meshes.size(); ++mi) {
        const mdl::Mesh& me = md.meshes[mi];
        if (me.ordinal < 0 || static_cast<size_t>(me.ordinal) >= lod0.size() || me.tri_hw.size() != me.tris.size()) return false;
        const auto& e = lod0[static_cast<size_t>(me.ordinal)];
        out[mi].resize(me.tris.size());
        for (size_t k = 0; k < me.tris.size(); ++k) {
            if (me.tri_hw[k] >= e.first) return false;
            const uint8_t* c = &d[e.second + static_cast<size_t>(me.tri_hw[k]) * 4];
            out[mi][k] = {vertex_light_linear(c[2]), vertex_light_linear(c[1]), vertex_light_linear(c[0])};  // stored B G R A (Direct3D colour order)
        }
    }
    return true;
}

bool Lighting::vertex_light(const std::string& classname, const std::string& model, const vmf::Vec3& origin, const double rot[3][3],
                            const vmf::Vec3& centre, const mdl::Model& md, std::vector<std::vector<std::array<float, 3>>>& out, Styled* styled,
                            const vmf::Vec3* lit_at) {
    const int index = classname == "prop_static" ? static_index(model, origin) : -1;
    const bool from_file = index >= 0 && vhv(index, md, out);
    // [SDK] a model is lit from its illumination point; a static prop with STATIC_PROP_USE_LIGHTING_ORIGIN
    // (0x2) from the lump's. [Ours] where that point is inside something solid, from the middle of its box.
    vmf::Vec3 at{origin.x + rot[0][0] * md.illum.x + rot[0][1] * md.illum.y + rot[0][2] * md.illum.z,
                 origin.y + rot[1][0] * md.illum.x + rot[1][1] * md.illum.y + rot[1][2] * md.illum.z,
                 origin.z + rot[2][0] * md.illum.x + rot[2][1] * md.illum.y + rot[2][2] * md.illum.z};
    if (index >= 0 && (bm_.static_props[static_cast<size_t>(index)].flags & 0x2)) at = bm_.static_props[static_cast<size_t>(index)].lighting_origin;
    if (lit_at) at = *lit_at;
    float cube[6][3];
    if (!bsp::ambient_cube(bm_, at, cube)) at = centre;
    if (!from_file && !bsp::ambient_cube(bm_, at, cube)) {
        ++unlit;
        return false;
    }
    std::vector<vmf::Vec3> pos(md.verts.size()), nrm(md.verts.size());
    for (size_t i = 0; i < md.verts.size(); ++i) {
        const vmf::Vec3& p = md.verts[i].pos;
        const vmf::Vec3& n = md.verts[i].normal;
        pos[i] = {origin.x + rot[0][0] * p.x + rot[0][1] * p.y + rot[0][2] * p.z, origin.y + rot[1][0] * p.x + rot[1][1] * p.y + rot[1][2] * p.z,
                  origin.z + rot[2][0] * p.x + rot[2][1] * p.y + rot[2][2] * p.z};
        const vmf::Vec3 wn{rot[0][0] * n.x + rot[0][1] * n.y + rot[0][2] * n.z, rot[1][0] * n.x + rot[1][1] * n.y + rot[1][2] * n.z,
                           rot[2][0] * n.x + rot[2][1] * n.y + rot[2][2] * n.z};
        const double len = std::sqrt(wn.x * wn.x + wn.y * wn.y + wn.z * wn.z);
        nrm[i] = len > 1e-9 ? vmf::Vec3{wn.x / len, wn.y / len, wn.z / len} : vmf::Vec3{0, 0, 1};
    }
    const auto corners = [&](const Points& per_vertex, Corners& to) {
        to.assign(md.meshes.size(), {});
        for (size_t mi = 0; mi < md.meshes.size(); ++mi)
            for (uint32_t vi : md.meshes[mi].tris) to[mi].push_back(per_vertex[vi]);
    };
    Points per_vertex;
    engine_light(at, pos, nrm, per_vertex, nullptr);
    if (from_file) {
        for (size_t mi = 0; mi < md.meshes.size(); ++mi)
            for (size_t k = 0; k < md.meshes[mi].tris.size(); ++k) unround(per_vertex[md.meshes[mi].tris[k]], out[mi][k]);
    } else {
        corners(per_vertex, out);
    }
    if (styled && has_styles_) {
        std::map<int, Points> by;
        styled_light(at, pos, nrm, by);
        for (const auto& [style, pts] : by) corners(pts, (*styled)[style]);
    }
    ++(from_file ? baked : ambient);
    return true;
}

bool Lighting::light_cube(const vmf::Vec3& p, float cube[6][3], float boosted[6][3]) {
    float probe[6][3];
    if (!bsp::ambient_cube(bm_, p, probe)) return false;
    static const vmf::Vec3 axes[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const std::vector<vmf::Vec3> pos(6, p), nrm(axes, axes + 6);
    Points plain, lifted;
    engine_light(p, pos, nrm, plain, boosted ? &lifted : nullptr);
    for (int f = 0; f < 6; ++f)
        for (int c = 0; c < 3; ++c) {
            cube[f][c] = plain[static_cast<size_t>(f)][static_cast<size_t>(c)];
            if (boosted) boosted[f][c] = lifted[static_cast<size_t>(f)][static_cast<size_t>(c)];
        }
    return true;
}

namespace {

// [Bin] engine.dll's light weights (0x104320e0): red 0.3, green 0.59, blue 0.11.
double luminance(double r, double g, double b) { return 0.3 * r + 0.59 * g + 0.11 * b; }

// [Bin] 0x100d55d0: how much of a lamp arrives `d2` (squared) away. `range`: nothing beyond its radius.
double falloff(const bsp::Map::WorldLight& L, double d2, bool range) {
    const double d = std::sqrt(d2);
    switch (L.type) {
        case 0:  // a shining surface
            if (L.radius != 0 && d2 > double(L.radius) * L.radius) return 0;
            return d2 < 1 ? 1 : 1 / d2;
        case 4: return std::max(0.0, double(L.linear) - d);
        case 1:
        case 2:
            if (range && L.radius != 0 && d > L.radius) return 0;
            {
                const double den = L.constant + L.linear * d + L.quadratic * d2;
                return den > 1e-9 ? 1 / den : 0;
            }
        default: return 1;  // the sun
    }
}

// [Bin] 0x100d57b0 without the lit surface's own cosine: a surface's emitting cosine, a spot's cone.
// `dir` points from the lit point to the lamp.
double cone(const bsp::Map::WorldLight& L, const double dir[3]) {
    const double c = -(dir[0] * L.normal.x + dir[1] * L.normal.y + dir[2] * L.normal.z);
    if (L.type == 0) return c > 0.01 ? c : 0;
    if (L.type != 2) return 1;
    if (c <= L.stopdot2) return 0;
    if (c >= L.stopdot) return 1;
    const double f = (c - L.stopdot2) / std::max(1e-9, double(L.stopdot) - L.stopdot2);
    return L.exponent != 0 && L.exponent != 1 ? std::pow(f, double(L.exponent)) : f;
}

constexpr double kLightMin = 0.0002;   // [Bin] r_worldlightmin
constexpr size_t kLocalLights = 3;     // [Bin] r_worldlights
constexpr uint32_t kLightMask = 0x4481;  // [Bin] 0x101a5da0: solid, opaque, moveable, light-blocking

}  // namespace

void Lighting::seen_lamps(const vmf::Vec3& p, bool styled, std::vector<Seen>& out) {
    out.clear();
    const int leaf = bsp::find_leaf(bm_, p);
    const int cl = leaf >= 0 && static_cast<size_t>(leaf) < bm_.leaf_cluster.size() ? bm_.leaf_cluster[static_cast<size_t>(leaf)] : -1;
    const bool sky = leaf >= 0 && static_cast<size_t>(leaf) < bm_.leaf_flags.size() && (bm_.leaf_flags[static_cast<size_t>(leaf)] & 0x1);
    const std::vector<uint8_t>* pvs = nullptr;
    if (cl >= 0) {
        auto it = pvs_.find(cl);
        if (it == pvs_.end()) {
            std::vector<uint8_t> row;
            if (!bsp::pvs_row(bm_, cl, row)) row.clear();
            it = pvs_.emplace(cl, std::move(row)).first;
        }
        if (!it->second.empty()) pvs = &it->second;
    }
    for (const bsp::Map::WorldLight& L : bm_.worldlights) {
        if (L.type == 5 || (L.style != 0) != styled) continue;  // 5: the sky's ambient, in the cubes already
        Seen s;
        s.lamp = &L;
        if (L.type == 3) {
            s.dir[0] = -L.normal.x; s.dir[1] = -L.normal.y; s.dir[2] = -L.normal.z;
            s.ratio = 1;
            if (!sky || !bsp::sees_sky(bm_, p, {s.dir[0], s.dir[1], s.dir[2]})) continue;
        } else {
            if (pvs && (L.cluster < 0 || static_cast<size_t>(L.cluster) >= pvs->size() || !(*pvs)[static_cast<size_t>(L.cluster)])) continue;
            const double d[3] = {L.origin.x - p.x, L.origin.y - p.y, L.origin.z - p.z};
            const double d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], len = std::sqrt(d2);
            s.ratio = falloff(L, d2, true);
            // Styled lamps count at full strength ('z' is 2.08 times 'm'): what is too weak then never shows.
            const double most = std::max({L.intensity.x, L.intensity.y, L.intensity.z}) * s.ratio * (styled ? 25 * 22 / 264.0 : 1.0);
            if (s.ratio <= 0 || (L.type != 0 && most < kLightMin)) continue;
            // Blocked when the line stops more than 8 units before the lamp.
            const double h = bsp::line_hit(bm_, p, L.origin, kLightMask);
            if ((1.0 - h) * len > 8.0) continue;
            for (int a = 0; a < 3; ++a) s.dir[a] = len > 1e-6 ? d[a] / len : (a == 2);
        }
        s.ratio *= cone(L, s.dir);
        s.strength = luminance(L.intensity.x, L.intensity.y, L.intensity.z) * s.ratio;
        if (s.strength > 0) out.push_back(s);
    }
}

void Lighting::lamp_light(const bsp::Map::WorldLight& L, const std::vector<vmf::Vec3>& pos, const std::vector<vmf::Vec3>& nrm, Points& out) const {
    for (size_t i = 0; i < pos.size(); ++i) {
        double dir[3], ratio = 1;
        if (L.type == 3) {
            dir[0] = -L.normal.x; dir[1] = -L.normal.y; dir[2] = -L.normal.z;
        } else {
            const double d[3] = {L.origin.x - pos[i].x, L.origin.y - pos[i].y, L.origin.z - pos[i].z};
            const double d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], len = std::sqrt(std::max(d2, 1e-12));
            for (int a = 0; a < 3; ++a) dir[a] = d[a] / len;
            ratio = falloff(L, d2, false);  // the range was tested once, for the whole model
        }
        const double ndl = nrm[i].x * dir[0] + nrm[i].y * dir[1] + nrm[i].z * dir[2];
        if (ndl <= 0) continue;
        ratio *= ndl * cone(L, dir);
        if (ratio <= 0) continue;
        out[i][0] += static_cast<float>(L.intensity.x * ratio);
        out[i][1] += static_cast<float>(L.intensity.y * ratio);
        out[i][2] += static_cast<float>(L.intensity.z * ratio);
    }
}

void Lighting::styled_light(const vmf::Vec3& p, const std::vector<vmf::Vec3>& pos, const std::vector<vmf::Vec3>& nrm, std::map<int, Points>& out) {
    seen_lamps(p, true, seen_);
    for (const Seen& s : seen_) {
        Points& pts = out[s.lamp->style];
        if (pts.empty()) pts.assign(pos.size(), {0, 0, 0});
        lamp_light(*s.lamp, pos, nrm, pts);
    }
}

// [Bin] 0x101a6b60: the strongest lamps (three) light each vertex by themselves; one that is dimmer than those,
// or below r_worldlightmin, goes into the cube, each side by its cosine to the lamp (0x101a4980).
void Lighting::engine_light(const vmf::Vec3& p, const std::vector<vmf::Vec3>& pos, const std::vector<vmf::Vec3>& nrm, Points& out, Points* boosted) {
    out.assign(pos.size(), {0, 0, 0});
    float cube[6][3] = {};
    bsp::ambient_cube(bm_, p, cube);  // (without the lightmaps' /255; see there)
    seen_lamps(p, false, seen_);
    std::stable_sort(seen_.begin(), seen_.end(), [](const Seen& a, const Seen& b) { return a.strength > b.strength; });
    std::vector<const bsp::Map::WorldLight*> local;
    double direct = 0;  // what arrives of the local lamps, for the boost
    for (const Seen& s : seen_) {
        const bsp::Map::WorldLight& L = *s.lamp;
        if (local.size() < kLocalLights && s.strength >= kLightMin) {
            local.push_back(&L);
            const double d[3] = {L.origin.x - p.x, L.origin.y - p.y, L.origin.z - p.z};
            direct += luminance(L.intensity.x, L.intensity.y, L.intensity.z) * falloff(L, d[0] * d[0] + d[1] * d[1] + d[2] * d[2], false);
            continue;
        }
        const double side[6] = {s.dir[0], -s.dir[0], s.dir[1], -s.dir[1], s.dir[2], -s.dir[2]};
        for (int f = 0; f < 6; ++f) {
            if (side[f] <= 0) continue;
            cube[f][0] += static_cast<float>(L.intensity.x * s.ratio * side[f]);
            cube[f][1] += static_cast<float>(L.intensity.y * s.ratio * side[f]);
            cube[f][2] += static_cast<float>(L.intensity.z * s.ratio * side[f]);
        }
    }
    lights_used += seen_.size();
    Points lamps(pos.size(), {0, 0, 0});
    for (const bsp::Map::WorldLight* L : local) lamp_light(*L, pos, nrm, lamps);
    for (size_t i = 0; i < pos.size(); ++i) {
        const std::array<float, 3> a = cube_light(cube, nrm[i]);
        for (size_t c = 0; c < 3; ++c) out[i][c] = a[c] + lamps[i][c];
    }
    if (!boosted) return;
    // [Bin] 0x100d7c80, for models with STUDIOHDR_FLAGS_AMBIENT_BOOST: a cube the lamps swamp is raised.
    // r_ambientmin 0.3, r_ambientfraction 0.2, r_ambientfactor 5.
    double mean = 0, most = 0;
    for (const auto& q : cube) {
        const double l = luminance(q[0], q[1], q[2]);
        mean += l / 6;
        most = std::max(most, l);
    }
    const double share = 0.2 * direct, k = mean < 0.3 && share > mean && most > 0 ? std::min(5.0, share / most) : 1.0;
    boosted->assign(pos.size(), {0, 0, 0});
    for (size_t i = 0; i < pos.size(); ++i) {
        const std::array<float, 3> a = cube_light(cube, nrm[i]);
        for (size_t c = 0; c < 3; ++c) (*boosted)[i][c] = static_cast<float>(a[c] * k) + lamps[i][c];
    }
}

// A check, nothing is scaled by it: baked light against the engine's rule for the same props.
void Lighting::check_engine_light(const std::optional<vmf::Bounds>& region) {
    std::vector<double> ratios;
    for (size_t i = 0; i < bm_.static_props.size(); ++i) {
        const auto& sp = bm_.static_props[i];
        if (region && !region->contains(sp.origin)) continue;
        mdl::Model md;
        std::string err;
        if (!mdl::load(fs_, sp.model, &md, &err)) continue;
        std::vector<std::vector<std::array<float, 3>>> col;
        if (!vhv(static_cast<int>(i), md, col)) continue;
        double baked = 0;
        size_t nb = 0;
        for (const auto& mc : col)
            for (const auto& c : mc) { baked += (c[0] + c[1] + c[2]) / 3.0; ++nb; }  
        double m[3][3];
        props::angle_matrix(sp.angles.x, sp.angles.y, sp.angles.z, m);
        std::vector<vmf::Vec3> pos, nrm;
        vmf::Vec3 c{0, 0, 0};
        for (const mdl::Vertex& v : md.verts) {
            const vmf::Vec3 p{sp.origin.x + m[0][0] * v.pos.x + m[0][1] * v.pos.y + m[0][2] * v.pos.z,
                              sp.origin.y + m[1][0] * v.pos.x + m[1][1] * v.pos.y + m[1][2] * v.pos.z,
                              sp.origin.z + m[2][0] * v.pos.x + m[2][1] * v.pos.y + m[2][2] * v.pos.z};
            pos.push_back(p);
            nrm.push_back({m[0][0] * v.normal.x + m[0][1] * v.normal.y + m[0][2] * v.normal.z, m[1][0] * v.normal.x + m[1][1] * v.normal.y + m[1][2] * v.normal.z,
                           m[2][0] * v.normal.x + m[2][1] * v.normal.y + m[2][2] * v.normal.z});
            c = {c.x + p.x, c.y + p.y, c.z + p.z};
        }
        if (pos.empty() || !nb) continue;
        c = {c.x / pos.size(), c.y / pos.size(), c.z / pos.size()};
        std::vector<std::array<float, 3>> el;
        const size_t lu = lights_used;
        engine_light(c, pos, nrm, el, nullptr);
        lights_used = lu;
        double comp = 0;
        for (const auto& q : el) comp += (q[0] + q[1] + q[2]) / 3.0;
        comp /= el.size();
        if (comp > 1e-6 && baked > 1e-6) {
            ratios.push_back((baked / nb) / comp);
        }
        if (std::getenv("PROPLIGHT_DEBUG") && ratios.size() % 40 == 1) {
            float cube[6][3];
            double am = 0;
            if (bsp::ambient_cube(bm_, c, cube)) am = cube_mean(cube);
            std::printf("  dbg %s at (%.0f %.0f %.0f): baked %.4f, computed %.4f (ambient %.5f)\n", sp.model.c_str(), c.x, c.y, c.z, baked / nb, comp, am);
        }
    }
    engine_check_props = ratios.size();
    if (!ratios.empty()) engine_check_ratio = percentile(ratios, 0.5);
}

}  // namespace proplight

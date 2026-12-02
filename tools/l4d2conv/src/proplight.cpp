#include "proplight.h"

#include <algorithm>
#include <cmath>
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
    calibrate_baked(region);
    // Calibration: .vhv mean vs ambient cube mean for static props in the region with both.
    std::vector<double> ratios;
    for (size_t i = 0; i < bm.static_props.size(); ++i) {
        const auto& sp = bm.static_props[i];
        if (region && !region->contains(sp.origin)) continue;
        std::vector<uint8_t> d;
        if (!fs.read("sp_hdr_" + std::to_string(i) + ".vhv", d) || d.size() < 68) continue;
        const uint32_t vcount = u32(d, 40 + 4), ofs = u32(d, 40 + 8);
        if (!vcount || ofs + static_cast<size_t>(vcount) * 4 > d.size()) continue;
        double vm = 0;
        for (uint32_t k = 0; k < vcount; ++k) vm += (d[ofs + k * 4] + d[ofs + k * 4 + 1] + d[ofs + k * 4 + 2]) / 3.0 / 255.0;
        vm = vm / vcount * baked_scale_;
        float cube[6][3];
        vmf::Vec3 p = sp.origin;
        p.z += 16;
        if (!bsp::ambient_cube(bm, p, cube)) continue;
        const double am = cube_mean(cube);
        if (am > 1e-6 && vm > 1e-6) ratios.push_back(vm / am);
    }
    calibration_props_ = ratios.size();
    if (ratios.size() >= 5) {
        std::nth_element(ratios.begin(), ratios.begin() + static_cast<std::ptrdiff_t>(ratios.size() / 2), ratios.end());
        ambient_scale_ = std::clamp(ratios[ratios.size() / 2], 1.0, 30.0);
    }
}

// Baked prop colours come out brighter than the lightmaps around them: in open c2m1 moonlight,
// up-facing prop corners are 2.75x the up-facing ground next to them (median of 39 props, spread
// 2.0-2.9), while the same light reaches both. The reason is not known (the bytes are linear:
// decoding them as gamma makes props 5-15x too dark). So the baked colours are scaled per region
// by the median ratio of lit ground (90th percentile luxel of up-facing faces within 500 units)
// to the prop's lit top (90th percentile of up-facing corners), clamped 0.25..1; 1 with fewer
// than 5 measurable props.
void Lighting::calibrate_baked(const std::optional<vmf::Bounds>& region) {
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
    baked_calibration_props_ = ratios.size();
    if (ratios.size() >= 5) baked_scale_ = std::clamp(percentile(ratios, 0.5), 0.25, 1.0);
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
            out[mi][k] = {c[2] / 255.f, c[1] / 255.f, c[0] / 255.f};  // stored B G R A (Direct3D colour order)
        }
    }
    // Dark colours are coarsely quantised per channel (a moonlit c2m1 trailer: 0, 5, 7, 9 of 255,
    // neighbours like 5,5,0 and 0,5,5), and exposure turns one-step channel differences into
    // cyan / pink / yellow blotches. Below ~24/255 a vertex keeps its own brightness but takes
    // the prop's average hue, blending back to its own hue by 40/255 where steps are < 3%.
    double sum[3] = {0, 0, 0};
    for (const auto& m : out)
        for (const auto& c : m)
            for (int ch = 0; ch < 3; ++ch) sum[ch] += c[static_cast<size_t>(ch)];
    const double sum_lum = (sum[0] + sum[1] + sum[2]) / 3.0;
    if (sum_lum > 0)
        for (auto& m : out)
            for (auto& c : m) {
                const double lum = (c[0] + c[1] + c[2]) / 3.0, peak = std::max({c[0], c[1], c[2]}) * 255.0;
                const double w = std::clamp((40.0 - peak) / 16.0, 0.0, 1.0);  // 1 at <= 24, 0 at >= 40
                for (int ch = 0; ch < 3; ++ch) {
                    const size_t i = static_cast<size_t>(ch);
                    c[i] = static_cast<float>(c[i] * (1 - w) + w * lum * sum[ch] / sum_lum);
                }
            }
    for (auto& m : out)
        for (auto& c : m)
            for (float& x : c) x = static_cast<float>(x * baked_scale_);
    return true;
}

bool Lighting::vertex_light(const std::string& classname, const std::string& model, const vmf::Vec3& origin, const double rot[3][3],
                            const vmf::Vec3& centre, const mdl::Model& md, std::vector<std::vector<std::array<float, 3>>>& out) {
    if (classname == "prop_static" && vhv(static_index(model, origin), md, out)) {
        ++baked;
        return true;
    }
    float cube[6][3];
    if (!bsp::ambient_cube(bm_, centre, cube)) {
        ++unlit;
        return false;
    }
    std::vector<std::array<float, 3>> per_vertex(md.verts.size());
    for (size_t i = 0; i < md.verts.size(); ++i) {
        const vmf::Vec3& n = md.verts[i].normal;
        const vmf::Vec3 wn{rot[0][0] * n.x + rot[0][1] * n.y + rot[0][2] * n.z, rot[1][0] * n.x + rot[1][1] * n.y + rot[1][2] * n.z,
                           rot[2][0] * n.x + rot[2][1] * n.y + rot[2][2] * n.z};
        const double len = std::sqrt(wn.x * wn.x + wn.y * wn.y + wn.z * wn.z);
        std::array<float, 3> c = cube_light(cube, len > 1e-9 ? vmf::Vec3{wn.x / len, wn.y / len, wn.z / len} : vmf::Vec3{0, 0, 1});
        for (float& x : c) x = static_cast<float>(x * ambient_scale_);
        per_vertex[i] = c;
    }
    out.assign(md.meshes.size(), {});
    for (size_t mi = 0; mi < md.meshes.size(); ++mi)
        for (uint32_t vi : md.meshes[mi].tris) out[mi].push_back(per_vertex[vi]);
    ++ambient;
    return true;
}

}  // namespace proplight

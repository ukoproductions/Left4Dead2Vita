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
    check_engine_light(region);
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
    std::vector<std::array<float, 3>> per_vertex;
    engine_light(centre, pos, nrm, per_vertex);
    const float k = static_cast<float>(match_scale(centre));
    for (auto& c : per_vertex)
        for (float& x : c) x *= k;
    out.assign(md.meshes.size(), {});
    for (size_t mi = 0; mi < md.meshes.size(); ++mi)
        for (uint32_t vi : md.meshes[mi].tris) out[mi].push_back(per_vertex[vi]);
    ++ambient;
    return true;
}

bool Lighting::light_cube(const vmf::Vec3& p, float cube[6][3]) {
    float probe[6][3];
    if (!bsp::ambient_cube(bm_, p, probe)) return false;
    static const vmf::Vec3 axes[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const std::vector<vmf::Vec3> pos(6, p), nrm(axes, axes + 6);
    std::vector<std::array<float, 3>> out;
    engine_light(p, pos, nrm, out);
    const float k = static_cast<float>(match_scale(p));
    for (int f = 0; f < 6; ++f)
        for (int c = 0; c < 3; ++c) cube[f][c] = out[static_cast<size_t>(f)][static_cast<size_t>(c)] * k;
    return true;
}

void Lighting::engine_light(const vmf::Vec3& centre, const std::vector<vmf::Vec3>& pos, const std::vector<vmf::Vec3>& nrm,
                            std::vector<std::array<float, 3>>& out) {
    out.assign(pos.size(), {0, 0, 0});
    float cube[6][3];
    // The cube as bsp::ambient_cube decodes it (without the lightmaps' /255; see there).
    if (bsp::ambient_cube(bm_, centre, cube))
        for (size_t i = 0; i < pos.size(); ++i) out[i] = cube_light(cube, nrm[i]);
    const int leaf = bsp::find_leaf(bm_, centre);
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
        if (L.type == 5) continue;  // sky ambient: already in the cubes
        if (L.type == 3) {  // [SDK] skylight: only where a ray towards the sun reaches the sky
            if (!sky || !bsp::sees_sky(bm_, {centre.x, centre.y, centre.z + 4}, {-L.normal.x, -L.normal.y, -L.normal.z})) continue;
        } else if (pvs && (L.cluster < 0 || static_cast<size_t>(L.cluster) >= pvs->size() || !(*pvs)[static_cast<size_t>(L.cluster)])) {
            continue;
        }
        // [SDK] the light cache tests each world light's line of sight to the lit point. One
        // test per prop, from its centre to the light, as the cache samples points, not
        // vertices. Lights sit in their fixtures, so a hit within 16 units of the light counts
        // as clear [Ours]. Skylights: the leaf's sky flag above.
        if (L.type != 3) {
            const vmf::Vec3 from{centre.x, centre.y, centre.z + 4};
            const double dx = L.origin.x - from.x, dy = L.origin.y - from.y, dz = L.origin.z - from.z;
            const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
            const double h = bsp::line_hit(bm_, from, L.origin, 0x1);  // CONTENTS_SOLID
            if (h < 1.0 && (1.0 - h) * len > 16.0) continue;
        }
        bool used = false;
        for (size_t i = 0; i < pos.size(); ++i) {
            double dir[3], ratio;
            if (L.type == 3) {  // skylight: parallel, from -normal
                dir[0] = -L.normal.x; dir[1] = -L.normal.y; dir[2] = -L.normal.z;
                ratio = 1;
            } else {
                const double d[3] = {L.origin.x - pos[i].x, L.origin.y - pos[i].y, L.origin.z - pos[i].z};
                const double dist2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
                const double dist = std::sqrt(std::max(dist2, 1e-6));
                if (L.radius > 0 && dist > L.radius) continue;
                for (int a = 0; a < 3; ++a) dir[a] = d[a] / dist;
                if (L.type == 0) {  // emitting surface: cosine at the emitter, inverse square
                    const double c = -(dir[0] * L.normal.x + dir[1] * L.normal.y + dir[2] * L.normal.z);
                    if (c <= 0) continue;
                    ratio = c / std::max(dist2, 1.0);
                } else {  // point, spot, quake: [SDK] 1 / (constant + linear d + quadratic d^2)
                    const double den = L.constant + L.linear * dist + L.quadratic * dist2;
                    ratio = den > 1e-9 ? 1.0 / den : 0.0;
                    if (L.type == 2) {
                        const double c = -(dir[0] * L.normal.x + dir[1] * L.normal.y + dir[2] * L.normal.z);
                        if (c <= L.stopdot2) continue;
                        if (c < L.stopdot) {
                            double f = (c - L.stopdot2) / std::max(1e-6, double(L.stopdot - L.stopdot2));
                            if (L.exponent != 0 && L.exponent != 1) f = std::pow(f, double(L.exponent));
                            ratio *= f;
                        }
                    }
                }
            }
            const double ndl = nrm[i].x * dir[0] + nrm[i].y * dir[1] + nrm[i].z * dir[2];
            if (ndl <= 0 || ratio <= 0) continue;
            out[i][0] += static_cast<float>(L.intensity.x * ratio * ndl);
            out[i][1] += static_cast<float>(L.intensity.y * ratio * ndl);
            out[i][2] += static_cast<float>(L.intensity.z * ratio * ndl);
            used = true;
        }
        lights_used += used;
    }
}

// Engine-lit props are drawn beside baked ones, and the two disagree indoors (c1m1's hotel:
// baked / engine-style median 2.8, with outdoor regions near 1: bounce light the cubes undersample
// is the likely reason, not established). So an engine-lit prop takes the median ratio of the
// baked static props within 400 units (at least 3), else the map's median (if measured on at
// least 20 props; else 1), clamped 0.5..4 [Ours]:
// a door then matches the furniture around it.
double Lighting::match_scale(const vmf::Vec3& centre) {
    std::vector<double> near;
    for (const CheckSample& s : check_)
        if (std::hypot(s.centre.x - centre.x, s.centre.y - centre.y) < 400 && std::fabs(s.centre.z - centre.z) < 160) near.push_back(s.ratio);
    double r = engine_check_props >= 20 ? engine_check_ratio : 1.0;
    if (near.size() >= 3) {
        r = percentile(std::move(near), 0.5);
        ++matched_local;
    }
    return std::clamp(r, 0.5, 4.0);
}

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
            for (const auto& c : mc) { baked += (c[0] + c[1] + c[2]) / 3.0; ++nb; }  // as drawn (after baked_scale_)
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
        engine_light(c, pos, nrm, el);
        lights_used = lu;
        double comp = 0;
        for (const auto& q : el) comp += (q[0] + q[1] + q[2]) / 3.0;
        comp /= el.size();
        if (comp > 1e-6 && baked > 1e-6) {
            ratios.push_back((baked / nb) / comp);
            check_.push_back({c, ratios.back()});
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

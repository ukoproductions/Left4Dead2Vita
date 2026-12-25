// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See water.h.
#include "water.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

#include "../../../source/game/collision.h"
#include "vmap_writer.h"
#include "vmt.h"
#include "vwtr_format.h"

namespace water {

namespace {

// "{ r g b }" (0..255), "[r g b]" (0..1) or bare numbers, as a colour in 0..1 (gamma space).
std::vector<float> numbers(const std::string& s) {
    std::vector<float> out;
    const char* p = s.c_str();
    while (*p) {
        if ((*p >= '0' && *p <= '9') || *p == '-' || *p == '.' || *p == '+') {
            char* e = nullptr;
            out.push_back(std::strtof(p, &e));
            if (e == p) break;
            p = e;
        } else {
            ++p;
        }
    }
    return out;
}

struct Params {
    const vmt::Material& m;
    // [SDK] the "360?" / "!360?" prefixes: the PC's value.
    const std::string* find(const char* key) const {
        auto it = m.params.find(std::string("!360?") + key);
        if (it == m.params.end()) it = m.params.find(key);
        return it == m.params.end() ? nullptr : &it->second;
    }
    float num(const char* key, float def) const {
        const std::string* v = find(key);
        const auto n = v ? numbers(*v) : std::vector<float>();
        return n.empty() ? def : n[0];
    }
    void color(const char* key, float out[3], float def) const {
        out[0] = out[1] = out[2] = def;
        const std::string* v = find(key);
        if (!v) return;
        const auto n = numbers(*v);
        const float scale = v->find('{') != std::string::npos ? 1.f / 255.f : 1.f;
        for (size_t k = 0; k < 3 && k < n.size(); ++k) out[k] = n[k] * scale;
        if (n.size() == 1) out[1] = out[2] = out[0];
    }
    std::string texture(const char* key) const {
        const std::string* v = find(key);
        return v ? vmt::normalize_texture(*v) : std::string();
    }
};

// A side as the eye gets it: display values.
void sky_shown(const SkySide& s, std::vector<uint8_t>& px) {
    for (size_t i = 0; i + 3 < px.size(); i += 4)
        for (size_t k = 0; k < 3; ++k) {
            const float v = float(px[i + k]) / 255.f;
            const float l = (s.hdr ? v * float(px[i + 3]) / 255.f : std::pow(v, 2.2f)) * s.light[k];
            px[i + k] = uint8_t(std::min(255.f, 255.f * std::pow(l, 1.f / 2.2f) + 0.5f));
        }
}

// The sky's colour along a direction (mapconv's side order; the sides hold the upper half when
// they are half as tall as wide), 0..255.
void sky_color(const std::vector<SkySide>& sky, const std::vector<std::vector<uint8_t>>& px, const float d[3], float out[3]) {
    const float ax = std::fabs(d[0]), ay = std::fabs(d[1]), az = std::fabs(d[2]);
    int f = 0;
    float s = 0, t = 0;
    if (ax >= ay && ax >= az) {
        f = d[0] > 0 ? 0 : 1;
        s = (d[0] > 0 ? -d[1] : d[1]) / ax;
        t = d[2] / ax;
    } else if (ay >= az) {
        f = d[1] > 0 ? 2 : 3;
        s = (d[1] > 0 ? d[0] : -d[0]) / ay;
        t = d[2] / ay;
    } else {
        f = d[2] > 0 ? 4 : 5;
        s = -d[1] / az;
        t = (d[2] > 0 ? -d[0] : d[0]) / az;
    }
    const vtf::Texture& v = *sky[static_cast<size_t>(f)].vtf;
    const std::vector<uint8_t>& p = px[static_cast<size_t>(f)];
    float u = (s + 1.f) * 0.5f, w = (1.f - t) * 0.5f;
    if (f < 4 && v.height * 2 <= v.width) w = std::min(w * 2.f, 1.f);  // the upper half only
    const int W = v.width, H = v.height;
    const float fx = u * float(W) - 0.5f, fy = w * float(H) - 0.5f;
    const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
    const float tx = fx - float(x0), ty = fy - float(y0);
    out[0] = out[1] = out[2] = 0;
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) {
            const int x = std::clamp(x0 + i, 0, W - 1), y = std::clamp(y0 + j, 0, H - 1);
            const float k = (i ? tx : 1.f - tx) * (j ? ty : 1.f - ty);
            const uint8_t* q = &p[(size_t(y) * size_t(W) + size_t(x)) * 4];
            for (int c = 0; c < 3; ++c) out[c] += k * float(q[c]);
        }
}

}  // namespace

bool build(const gamefs::GameFS& fs, const vmapfmt::VmapView& v, const std::vector<SkySide>& sky, const std::vector<LightPage>& light,
           std::vector<uint8_t>& out, Stats* st, std::string* err) {
    std::map<uint32_t, const LightPage*> pages;  // by .vmap texture index
    for (const LightPage& p : light)
        for (uint32_t i = 0; i < v.header->textures.count; ++i)
            if (p.texture == v.strings + v.textures[i].name) pages[i] = &p;
    out.clear();
    const vmapfmt::VmapHeader& h = *v.header;
    // The Water materials the map draws, and each surface height they appear at.
    struct Tri {
        const vmapfmt::Vertex* a[3];
        uint32_t lightmap;  // .vmap texture index of its lightmap page, or kNone
    };
    std::map<std::pair<uint32_t, int>, std::vector<Tri>> tris;  // (material, height rounded)
    std::map<uint32_t, vmt::Material> mats;
    std::set<uint32_t> water_mats, not_water;
    vmt::Loader loader;
    loader.fs = &fs;
    for (uint32_t c = 0; c < h.chunks.count; ++c) {
        const vmapfmt::Chunk& ch = v.chunks[c];
        for (uint32_t k = 0; k < ch.draw_count; ++k) {
            const vmapfmt::Draw& d = v.draws[ch.first_draw + k];
            if (d.material >= h.materials.count || not_water.count(d.material)) continue;
            if (!water_mats.count(d.material)) {
                const vmt::Material m = loader.load(v.strings + v.materials[d.material].name);
                if (!m.found || m.shader != "water") {
                    not_water.insert(d.material);
                    continue;
                }
                water_mats.insert(d.material);
                mats.emplace(d.material, m);
            }
            for (uint32_t i = 0; i + 2 < d.index_count; i += 3) {
                Tri t;
                t.lightmap = d.lightmap;
                for (int j = 0; j < 3; ++j) t.a[j] = &v.vertices[ch.first_vertex + v.indices[d.first_index + i + static_cast<uint32_t>(j)]];
                const float zc = (t.a[0]->pos[2] + t.a[1]->pos[2] + t.a[2]->pos[2]) / 3.f;
                tris[{d.material, static_cast<int>(std::lround(zc))}].push_back(t);
                ++st->triangles;
            }
        }
    }
    if (tris.empty()) return false;

    // The bottom below each surface, from the map's own collision.
    coll::World world;
    world.init(v);
    std::vector<char> strings(1, '\0');
    std::map<std::string, uint32_t> str_at;
    std::set<std::string> texs;
    auto put = [&](const std::string& t) -> uint32_t {
        if (t.empty()) return 0;
        texs.insert(t);
        auto it = str_at.find(t);
        if (it != str_at.end()) return it->second;
        const uint32_t o = static_cast<uint32_t>(strings.size());
        strings.insert(strings.end(), t.begin(), t.end());
        strings.push_back('\0');
        str_at.emplace(t, o);
        return o;
    };
    std::vector<vwtrfmt::Body> bodies;
    std::vector<vwtrfmt::Range> ranges;
    std::vector<vwtrfmt::Vertex> verts;
    std::vector<std::vector<uint8_t>> depth_maps;
    for (const auto& [key, list] : tris) {
        const vmt::Material& m = mats.at(key.first);
        const Params p{m};
        vwtrfmt::Body b{};
        b.material = key.first;
        b.surface_z = static_cast<float>(key.second);
        if (p.num("$lightmapwaterfog", 0) != 0) b.flags |= vwtrfmt::WATER_LIGHTMAP_FOG;
        if (p.num("$abovewater", 1) == 0) b.flags |= vwtrfmt::WATER_BENEATH;
        const std::string flow = p.texture("$flowmap");
        if (!flow.empty()) b.flags |= vwtrfmt::WATER_FLOW;
        b.normal = put(p.texture("$normalmap"));
        b.flow = put(flow);
        b.noise = put(p.texture("$flow_noise_texture"));
        b.flow_uv_scale = p.num("$flow_worlduvscale", 1.f);
        const float nuv = p.num("$flow_normaluvscale", 1.f);
        b.normal_uv_scale = nuv != 0 ? 1.f / nuv : 0.f;  // [Bin] the shader multiplies world units by its inverse
        b.bump_strength = p.num("$flow_bumpstrength", 1.f);
        b.time_scale = p.num("$flow_timescale", 1.f);
        b.interval = p.num("$flow_timeintervalinseconds", 0.4f);
        b.scroll_dist = p.num("$flow_uvscrolldistance", 0.2f);
        b.noise_scale = p.num("$flow_noise_scale", 0.0002f);
        for (const auto& px : m.proxies) {
            if (px.name != "texturescroll") continue;
            auto var = px.keys.find("texturescrollvar");
            if (var == px.keys.end() || (var->second != "$bumptransform" && var->second != "$BumpTransform")) continue;
            auto kv = [&](const char* k) {
                auto it = px.keys.find(k);
                return it == px.keys.end() ? 0.f : static_cast<float>(std::atof(it->second.c_str()));
            };
            const float rate = kv("texturescrollrate"), ang = kv("texturescrollangle") * 3.14159265f / 180.f;
            b.bump_scroll[0] = rate * std::cos(ang);
            b.bump_scroll[1] = rate * std::sin(ang);
        }
        p.color("$reflecttint", b.reflect_tint, 1.f);
        p.color("$refracttint", b.refract_tint, 1.f);
        p.color("$fogcolor", b.fog_color, 0.f);
        b.reflect_amount = p.num("$reflectamount", 0.8f);
        b.refract_amount = p.num("$refractamount", 0.f);
        b.fog_start = p.num("$fogstart", 0.f);
        b.fog_end = p.num("$fogend", 1000.f);
        // The depth map: straight down from the surface, a texel every 16 units at most 256 a side.
        float mn[2] = {1e30f, 1e30f}, mx[2] = {-1e30f, -1e30f};
        for (const Tri& t : list)
            for (const vmapfmt::Vertex* a : t.a)
                for (int k = 0; k < 2; ++k) mn[k] = std::min(mn[k], a->pos[k]), mx[k] = std::max(mx[k], a->pos[k]);
        for (int k = 0; k < 2; ++k) mn[k] -= 32.f, mx[k] += 32.f;
        const int W = std::clamp(int((mx[0] - mn[0]) / 16.f), 4, 256), H = std::clamp(int((mx[1] - mn[1]) / 16.f), 4, 256);
        b.map_w = uint32_t(W);
        b.map_h = uint32_t(H);
        b.depth_min[0] = mn[0], b.depth_min[1] = mn[1];
        b.depth_scale[0] = 1.f / (mx[0] - mn[0]), b.depth_scale[1] = 1.f / (mx[1] - mn[1]);
        b.depth_max = std::clamp((b.fog_end - b.fog_start) * 1.2f, 96.f, 1024.f);
        std::vector<int> d(size_t(W) * size_t(H), -1);
        const float o[3] = {0, 0, 0};
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const float px = mn[0] + (float(x) + 0.5f) * (mx[0] - mn[0]) / float(W), py = mn[1] + (float(y) + 0.5f) * (mx[1] - mn[1]) / float(H);
                const float s0[3] = {px, py, b.surface_z - 0.5f}, e0[3] = {px, py, b.surface_z - b.depth_max};
                coll::Trace t;
                world.trace(s0, e0, o, o, vmapfmt::MASK_SOLID, &t);
                int& r = d[size_t(y) * size_t(W) + size_t(x)];
                if (!t.start_solid) {
                    r = int(std::lround((t.fraction < 1.f ? 0.5f + t.fraction * (b.depth_max - 0.5f) : b.depth_max) / b.depth_max * 255.f));
                    continue;
                }
                // In solid: a shore (ground near the surface) has no depth; the inside of a wall
                // takes its neighbours' below.
                const float up[3] = {px, py, b.surface_z + 24.f}, dn[3] = {px, py, b.surface_z - 0.5f};
                coll::Trace g;
                world.trace(up, dn, o, o, vmapfmt::MASK_SOLID, &g);
                r = !g.start_solid && g.fraction < 1.f ? 0 : -1;
            }
        for (int pass = 0; pass < W + H; ++pass) {  // the inside of walls: from the texels beside them
            bool any = false;
            std::vector<int> e = d;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    if (d[size_t(y) * size_t(W) + size_t(x)] >= 0) continue;
                    int sum = 0, n = 0;
                    for (int j = -1; j <= 1; ++j)
                        for (int i = -1; i <= 1; ++i) {
                            const int xx = x + i, yy = y + j;
                            if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                            const int q = d[size_t(yy) * size_t(W) + size_t(xx)];
                            if (q >= 0) sum += q, ++n;
                        }
                    if (n) e[size_t(y) * size_t(W) + size_t(x)] = sum / n, any = true;
                }
            d.swap(e);
            if (!any) break;
        }
        // The light: each texel under a lit triangle takes its lightmap page's texel there; the
        // rest spread out from those (or stay at 128 when nothing is lit).
        std::vector<int> lit(d.size() * 3, -1);
        for (const Tri& t : list) {
            const auto pg = pages.find(t.lightmap);
            if (pg == pages.end()) continue;
            const LightPage& L = *pg->second;
            const float *A = t.a[0]->pos, *B = t.a[1]->pos, *C = t.a[2]->pos;
            const float area = (B[0] - A[0]) * (C[1] - A[1]) - (C[0] - A[0]) * (B[1] - A[1]);
            if (std::fabs(area) < 1e-3f) continue;
            const float sx = b.depth_scale[0] * float(W), sy = b.depth_scale[1] * float(H);
            const int x0 = std::clamp(int((std::min({A[0], B[0], C[0]}) - mn[0]) * sx) - 1, 0, W - 1);
            const int x1 = std::clamp(int((std::max({A[0], B[0], C[0]}) - mn[0]) * sx) + 1, 0, W - 1);
            const int y0 = std::clamp(int((std::min({A[1], B[1], C[1]}) - mn[1]) * sy) - 1, 0, H - 1);
            const int y1 = std::clamp(int((std::max({A[1], B[1], C[1]}) - mn[1]) * sy) + 1, 0, H - 1);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const float px = mn[0] + (float(x) + 0.5f) / sx, py = mn[1] + (float(y) + 0.5f) / sy;
                    const float w1 = ((px - A[0]) * (C[1] - A[1]) - (C[0] - A[0]) * (py - A[1])) / area;
                    const float w2 = ((B[0] - A[0]) * (py - A[1]) - (px - A[0]) * (B[1] - A[1])) / area;
                    const float w0 = 1.f - w1 - w2;
                    if (w0 < -0.02f || w1 < -0.02f || w2 < -0.02f) continue;
                    auto lm = [&](int k) { return (w0 * float(t.a[0]->lm[k]) + w1 * float(t.a[1]->lm[k]) + w2 * float(t.a[2]->lm[k])) / 65535.f * float(L.size) - 0.5f; };
                    const int ix = std::clamp(int(std::lround(lm(0))), 0, L.size - 1), iy = std::clamp(int(std::lround(lm(1))), 0, L.size - 1);
                    const uint8_t* q = L.rgba + (size_t(iy) * size_t(L.size) + size_t(ix)) * 4;
                    for (size_t c = 0; c < 3; ++c) lit[(size_t(y) * size_t(W) + size_t(x)) * 3 + c] = q[c];
                }
        }
        for (int pass = 0; pass < W + H; ++pass) {
            bool any = false;
            std::vector<int> e = lit;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const size_t o3 = (size_t(y) * size_t(W) + size_t(x)) * 3;
                    if (lit[o3] >= 0) continue;
                    int sum[3] = {0, 0, 0}, n = 0;
                    for (int j = -1; j <= 1; ++j)
                        for (int i = -1; i <= 1; ++i) {
                            const int xx = x + i, yy = y + j;
                            if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                            const size_t q = (size_t(yy) * size_t(W) + size_t(xx)) * 3;
                            if (lit[q] < 0) continue;
                            for (size_t c = 0; c < 3; ++c) sum[c] += lit[q + c];
                            ++n;
                        }
                    if (!n) continue;
                    for (size_t c = 0; c < 3; ++c) e[o3 + c] = sum[c] / n;
                    any = true;
                }
            lit.swap(e);
            if (!any) break;
        }
        std::vector<uint8_t> dm(d.size() * 4);
        for (size_t i = 0; i < d.size(); ++i) {
            for (size_t c = 0; c < 3; ++c) dm[i * 4 + c] = uint8_t(lit[i * 3 + c] < 0 ? 128 : lit[i * 3 + c]);
            dm[i * 4 + 3] = uint8_t(d[i] < 0 ? 255 : std::min(d[i], 255));
        }
        // Its triangles, a run for each neighbourhood the size of a chunk (for culling).
        std::vector<Tri> sorted = list;
        auto cell = [](const Tri& t) { return std::pair<int, int>(int(std::floor(t.a[0]->pos[0] / 1024.f)), int(std::floor(t.a[0]->pos[1] / 1024.f))); };
        std::stable_sort(sorted.begin(), sorted.end(), [&](const Tri& x, const Tri& y) { return cell(x) < cell(y); });
        for (size_t i = 0; i < sorted.size(); ++i) {
            const Tri& t = sorted[i];
            if (i == 0 || cell(t) != cell(sorted[i - 1])) {
                vwtrfmt::Range r{};
                r.body = uint32_t(bodies.size());
                r.first = uint32_t(verts.size());
                for (int k = 0; k < 3; ++k) r.mn[k] = 1e30f, r.mx[k] = -1e30f;
                ranges.push_back(r);
            }
            vwtrfmt::Range& r = ranges.back();
            for (const vmapfmt::Vertex* a : t.a) {
                vwtrfmt::Vertex o;
                std::memcpy(o.pos, a->pos, sizeof o.pos);
                std::memcpy(o.uv, a->uv, sizeof o.uv);
                for (int k = 0; k < 3; ++k) r.mn[k] = std::min(r.mn[k], o.pos[k]), r.mx[k] = std::max(r.mx[k], o.pos[k]);
                verts.push_back(o);
            }
            r.count += 3;
        }
        st->depth_bytes += dm.size();
        depth_maps.push_back(std::move(dm));
        bodies.push_back(b);
    }

    // The sky as a cube, sampled by world direction (GL face order and texel directions).
    std::vector<uint8_t> cube;
    uint32_t cube_size = 0;
    if (sky.size() == 6) {
        std::vector<std::vector<uint8_t>> px(6);
        bool ok = true;
        for (size_t f = 0; f < 6 && ok; ++f) {
            std::string e;
            ok = vtf::decode_mip(*sky[f].vtf, 0, px[f], &e);
            if (ok) sky_shown(sky[f], px[f]);
        }
        if (ok) {
            cube_size = 128;
            cube.resize(size_t(cube_size) * cube_size * 3 * 6);
            for (int f = 0; f < 6; ++f)
                for (uint32_t y = 0; y < cube_size; ++y)
                    for (uint32_t x = 0; x < cube_size; ++x) {
                        const float s = (float(x) + 0.5f) * 2.f / float(cube_size) - 1.f, t = (float(y) + 0.5f) * 2.f / float(cube_size) - 1.f;
                        const float dirs[6][3] = {{1, -t, -s}, {-1, -t, s}, {s, 1, t}, {s, -1, -t}, {s, -t, 1}, {-s, -t, -1}};
                        float col[3];
                        // [Ours] below the horizon the upper sky's mirror image (the sky has no ground).
                        const float dd[3] = {dirs[f][0], dirs[f][1], std::fabs(dirs[f][2])};
                        sky_color(sky, px, dd, col);
                        uint8_t* q = &cube[(size_t(f) * cube_size * cube_size + size_t(y) * cube_size + x) * 3];
                        for (int c = 0; c < 3; ++c) q[c] = uint8_t(std::clamp(col[c] + 0.5f, 0.f, 255.f));
                    }
        } else {
            st->warnings.push_back("sky sides could not be decoded: water without reflection");
        }
    } else {
        st->warnings.push_back("no sky: water without reflection");
    }

    // The file.
    while (strings.size() % 4) strings.push_back('\0');
    vwtrfmt::Header hd{};
    std::memcpy(hd.magic, vwtrfmt::kMagic, 4);
    hd.version = vwtrfmt::kVersion;
    hd.body_count = uint32_t(bodies.size());
    hd.ranges_offset = uint32_t(sizeof hd + bodies.size() * sizeof(vwtrfmt::Body));
    hd.range_count = uint32_t(ranges.size());
    hd.vertices_offset = uint32_t(hd.ranges_offset + ranges.size() * sizeof(vwtrfmt::Range));
    hd.vertex_count = uint32_t(verts.size());
    hd.strings_offset = uint32_t(hd.vertices_offset + verts.size() * sizeof(vwtrfmt::Vertex));
    hd.strings_size = uint32_t(strings.size());
    hd.sky_offset = hd.strings_offset + hd.strings_size;
    hd.sky_size = cube_size;
    size_t off = hd.sky_offset + cube.size();
    for (size_t i = 0; i < bodies.size(); ++i) {
        bodies[i].map_offset = uint32_t(off);
        off += depth_maps[i].size();
    }
    hd.file_size = uint32_t(off);
    out.resize(off);
    std::memcpy(out.data(), &hd, sizeof hd);
    std::memcpy(out.data() + sizeof hd, bodies.data(), bodies.size() * sizeof(vwtrfmt::Body));
    if (!ranges.empty()) std::memcpy(out.data() + hd.ranges_offset, ranges.data(), ranges.size() * sizeof(vwtrfmt::Range));
    if (!verts.empty()) std::memcpy(out.data() + hd.vertices_offset, verts.data(), verts.size() * sizeof(vwtrfmt::Vertex));
    std::memcpy(out.data() + hd.strings_offset, strings.data(), strings.size());
    if (!cube.empty()) std::memcpy(out.data() + hd.sky_offset, cube.data(), cube.size());
    for (size_t i = 0; i < bodies.size(); ++i) std::memcpy(out.data() + bodies[i].map_offset, depth_maps[i].data(), depth_maps[i].size());
    vwtrfmt::View vv;
    if (!vwtrfmt::parse(out.data(), out.size(), &vv)) {
        if (err) *err = "internal error: the water file does not read back";
        out.clear();
        return false;
    }
    st->bodies = bodies.size();
    st->textures.assign(texs.begin(), texs.end());
    return true;
}

}  // namespace water

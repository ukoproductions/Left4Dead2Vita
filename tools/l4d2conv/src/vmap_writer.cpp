// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "vmap_writer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>

#include "bspmesh.h"
#include "disp.h"
#include "geom.h"
#include "vertex_cache.h"
#include "vmap_format.h"

namespace vmapw {

using namespace vmapfmt;

namespace {

// ---- byte buffer with aligned sections ------------------------------------------------
struct Out {
    std::vector<uint8_t> b;
    void align() { while (b.size() % kSectionAlign) b.push_back(0); }
    template <class T>
    Section put(const std::vector<T>& v) {
        Section s{0, 0};
        if (v.empty()) return s;
        align();
        s.offset = static_cast<uint32_t>(b.size());
        s.count = static_cast<uint32_t>(v.size());
        const uint8_t* p = reinterpret_cast<const uint8_t*>(v.data());
        b.insert(b.end(), p, p + v.size() * sizeof(T));
        return s;
    }
};

struct Strings {
    std::vector<char> data;
    std::unordered_map<std::string, uint32_t> index;
    uint32_t add(const std::string& s) {
        auto it = index.find(s);
        if (it != index.end()) return it->second;
        const uint32_t off = static_cast<uint32_t>(data.size());
        data.insert(data.end(), s.begin(), s.end());
        data.push_back(0);
        index.emplace(s, off);
        return off;
    }
};

int8_t snorm8(double v) { return static_cast<int8_t>(std::lround(std::clamp(v, -1.0, 1.0) * 127.0)); }

struct VKey {
    float p[5];
    uint16_t lm[2];
    int8_t n[4];
    bool operator==(const VKey& o) const { return std::memcmp(this, &o, sizeof(VKey)) == 0; }
};
struct VKeyHash {
    size_t operator()(const VKey& k) const {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&k);
        uint64_t h = 1469598103934665603ull;
        for (size_t i = 0; i < sizeof(VKey); ++i) { h ^= p[i]; h *= 1099511628211ull; }
        return static_cast<size_t>(h);
    }
};

// Draw order class: opaque 0, alphatest 1, translucent 2.
int draw_class(uint32_t flags) {
    if (flags & MAT_TRANSLUCENT) return 2;
    if (flags & MAT_ALPHATEST) return 1;
    return 0;
}

bool is_any(const std::string& m, std::initializer_list<const char*> names) {
    for (const char* n : names) if (m == n) return true;
    return false;
}

}  // namespace

uint32_t brush_contents(const vmf::Solid& s) {
    bool all_nonsolid = true, all_playerclip = true;
    for (const vmf::Side& sd : s.sides) {
        const std::string m = vmf::to_lower(sd.material);
        if (!is_any(m, {"tools/toolshint", "tools/toolsskip", "tools/toolstrigger", "tools/toolsareaportal",
                        "tools/toolsoccluder", "tools/toolsblocklight", "tools/toolsinvisibleladder"}))
            all_nonsolid = false;
        if (m != "tools/toolsplayerclip") all_playerclip = false;
    }
    if (all_nonsolid) return 0;
    if (all_playerclip) return CONTENTS_PLAYERCLIP;
    return CONTENTS_SOLID;  // (toolsclip brushes are PLAYERCLIP|MONSTERCLIP in the BSP; the VMF path can't tell)
}

bool build_vmap(const Input& in, const Options& opt, std::vector<uint8_t>& out_bytes, Stats* stats, std::string* err) {
    if (!in.mesh) { if (err) *err = "no mesh"; return false; }
    const mesh::Mesh& m = *in.mesh;
    Stats st;
    Strings strings;

    // ---- textures & materials --------------------------------------------------------
    std::vector<TextureRef> textures;
    std::map<int, uint32_t> tex_remap;  // library texture index -> file texture index
    auto tex_index = [&](int lib_tex) -> uint32_t {
        if (!in.lib || lib_tex < 0) return kNone;
        const assets::TextureImage& t = in.lib->textures[static_cast<size_t>(lib_tex)];
        if (!t.ok) return kNone;
        auto it = tex_remap.find(lib_tex);
        if (it != tex_remap.end()) return it->second;
        TextureRef r;
        r.name = strings.add(t.name);
        r.full_width = static_cast<uint16_t>(t.full_w);
        r.full_height = static_cast<uint16_t>(t.full_h);
        const uint32_t idx = static_cast<uint32_t>(textures.size());
        textures.push_back(r);
        tex_remap.emplace(lib_tex, idx);
        return idx;
    };
    std::vector<Material> materials(m.materials.size());
    for (size_t i = 0; i < m.materials.size(); ++i) {
        Material& mat = materials[i];
        mat.name = strings.add(m.materials[i]);
        mat.texture = mat.texture2 = kNone;
        mat.flags = 0;
        double c[3];
        mesh::material_color(m.materials[i], c);
        for (int k = 0; k < 3; ++k) mat.color[k] = static_cast<uint8_t>(c[k] * 255);
        mat.color[3] = 255;
        if (in.lib && i < in.lib->materials.size()) {
            const assets::MaterialEntry& e = in.lib->materials[i];
            mat.texture = tex_index(e.texture);
            // v0.66.4 by the engine's rule (look.h): what is cut out is not blended as well, and an alpha
            // that is a mask is not looked through.
            const look::Alpha use = look::alpha_use(e.vmt, e.picture);
            if (use == look::Alpha::Test) mat.flags |= MAT_ALPHATEST;
            if (use == look::Alpha::Blend) mat.flags |= MAT_TRANSLUCENT;
            if (e.vmt.base_alpha_is_mask()) mat.flags |= MAT_ALPHA_MASK;
            if (e.vmt.shader == "worldvertextransition") mat.flags |= MAT_BLEND2;
            if (e.vmt.shader == "unlitgeneric" || e.vmt.shader == "unlittwotexture") mat.flags |= MAT_UNLIT;  // v0.64.1 (no flashlight)
            if (e.vmt.shader == "decalmodulate" && e.texture >= 0) mat.flags = MAT_MOD2X | MAT_TRANSLUCENT | MAT_UNLIT;  // v0.66.6
            if (e.texture >= 0) {
                const assets::TextureImage& t = in.lib->textures[static_cast<size_t>(e.texture)];
                if (!t.rgba.empty()) {  // average colour of the decoded mip as flat fallback
                    uint64_t sum[3] = {0, 0, 0};
                    const size_t n = t.rgba.size() / 4;
                    for (size_t p = 0; p < n; ++p) for (int k = 0; k < 3; ++k) sum[k] += t.rgba[p * 4 + k];
                    for (int k = 0; k < 3; ++k) mat.color[k] = static_cast<uint8_t>(sum[k] / std::max<size_t>(1, n));
                }
            }
            if (e.vmt.shader == "black") { mat.color[0] = mat.color[1] = mat.color[2] = 0; }
        }
        if (vmf::to_lower(m.materials[i]) == "tools/toolsskybox") mat.flags |= MAT_SKY;
        if (mat.texture == kNone) mat.flags |= MAT_NO_TEXTURE;
    }
    // Second layer of WorldVertexTransition materials.
    if (in.lib)
        for (size_t i = 0; i < materials.size() && i < in.lib->materials.size(); ++i)
            if (materials[i].flags & MAT_BLEND2) materials[i].texture2 = tex_index(in.lib->materials[i].texture2);
    // v0.66.4 what the materials' own keys do.
    if (in.lib)
        for (size_t i = 0; i < materials.size() && i < in.lib->materials.size(); ++i) {
            const assets::MaterialEntry& e = in.lib->materials[i];
            if (!e.has_look || materials[i].texture == kNone) continue;
            vlampfmt::Look l = e.look;
            l.material = static_cast<uint32_t>(i);
            if (l.flags & (vlampfmt::kGlowMask | vlampfmt::kTwoPictures)) {
                materials[i].texture2 = tex_index(e.texture2);
                if (materials[i].texture2 == kNone) l.flags &= ~uint32_t(vlampfmt::kGlowMask | vlampfmt::kTwoPictures | (l.flags & vlampfmt::kGlowMask ? vlampfmt::kSelfLit | vlampfmt::kPulse : 0u));
            }
            if (l.flags & vlampfmt::kFrames) {
                // One after the other in the table: added here, not shared with another material's.
                l.first_frame = static_cast<uint32_t>(textures.size());
                for (int f : e.frames) {
                    const assets::TextureImage& t = in.lib->textures[static_cast<size_t>(f)];
                    if (!t.ok) break;
                    TextureRef r;
                    r.name = strings.add(t.name);
                    r.full_width = static_cast<uint16_t>(t.full_w);
                    r.full_height = static_cast<uint16_t>(t.full_h);
                    textures.push_back(r);
                }
                l.frame_count = static_cast<uint32_t>(textures.size()) - l.first_frame + 1;
                if (l.frame_count < 2) l.flags &= ~uint32_t(vlampfmt::kFrames);
            }
            st.lamp_light.looks.push_back(l);
        }
    // v0.49: Infected-shader materials: texture2 is the palette, color[0..1] the rows.
    if (in.lib)
        for (size_t i = 0; i < materials.size() && i < in.lib->materials.size(); ++i) {
            const assets::MaterialEntry& e = in.lib->materials[i];
            if (e.palette < 0 || materials[i].texture == kNone) continue;
            const uint32_t pt = tex_index(e.palette);
            if (pt == kNone) continue;
            materials[i].flags |= MAT_TINTED;
            materials[i].flags &= ~static_cast<uint32_t>(MAT_BLEND2);
            materials[i].texture2 = pt;
            materials[i].color[0] = static_cast<uint8_t>(e.tint_skin);
            materials[i].color[1] = static_cast<uint8_t>(e.tint_cloth);
            materials[i].color[2] = 0;
            materials[i].color[3] = 255;
        }

    // ---- lightmap atlas --------------------------------------------------------------
    // Each face lightmap gets a 1-texel border (copied edge) so bilinear filtering at its edge
    // never reads a neighbour. Shelf packing into kPage x kPage pages; page 0 starts with a
    // 4x4 white block used by fullbright faces.
    constexpr int kPage = 512;
    struct Place { int page = -1, x = 0, y = 0; };
    std::vector<Place> place(m.lightmaps.size());
    std::vector<std::vector<uint8_t>> pages;
    bool any_lit = false;
    for (const mesh::Face& f : m.faces) any_lit = any_lit || (f.lightmap != mesh::Face::kFakeLit && f.lightmap != mesh::Face::kVertexLit);
    if (any_lit) {
        std::vector<size_t> order(m.lightmaps.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return m.lightmaps[a].h > m.lightmaps[b].h; });
        int cx = 4, cy = 0, shelf = 4;  // page 0: white block at (0,0)-(4,4)
        pages.emplace_back(static_cast<size_t>(kPage) * kPage * 4, 0);
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x) {
                uint8_t* t = &pages[0][(static_cast<size_t>(y) * kPage + x) * 4];
                std::memset(t, bspmesh::tonemap(in.exposure), 3);
                t[3] = 255;
            }
        for (size_t i : order) {
            const mesh::Lightmap& lm = m.lightmaps[i];
            const int w = lm.w + 2, h = lm.h + 2;
            if (w > kPage || h > kPage) { if (err) *err = "lightmap larger than an atlas page"; return false; }
            if (cx + w > kPage) { cx = 0; cy += shelf; shelf = 0; }
            if (cy + h > kPage) { pages.emplace_back(static_cast<size_t>(kPage) * kPage * 4, 0); cx = cy = shelf = 0; }
            place[i] = {static_cast<int>(pages.size()) - 1, cx, cy};
            std::vector<uint8_t>& pg = pages.back();
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const int sx = std::clamp(x - 1, 0, lm.w - 1), sy = std::clamp(y - 1, 0, lm.h - 1);
                    std::memcpy(&pg[(static_cast<size_t>(cy + y) * kPage + cx + x) * 4], &lm.rgba[(static_cast<size_t>(sy) * lm.w + sx) * 4], 4);
                }
            cx += w;
            shelf = std::max(shelf, h);
            ++st.lightmaps_packed;
        }
    }
    std::vector<uint32_t> page_tex(pages.size());
    for (size_t p = 0; p < pages.size(); ++p) {
        TextureRef r;
        const std::string name = "lightmaps/" + (in.source_name.empty() ? std::string("map") : in.source_name) + "_" + std::to_string(p);
        r.name = strings.add(name);
        r.full_width = r.full_height = static_cast<uint16_t>(kPage);
        page_tex[p] = static_cast<uint32_t>(textures.size());
        textures.push_back(r);
        st.lightmap_pages.push_back({name, kPage, std::move(pages[p])});
    }
    // Per face: lightmap texture (kNone = fake-lit) and a function giving a corner's coordinates.
    auto face_page = [&](const mesh::Face& f) -> uint32_t {
        if (f.lightmap == mesh::Face::kVertexLit) return kVertexColor;
        if (f.lightmap == mesh::Face::kFakeLit || page_tex.empty()) return kNone;
        if (f.lightmap == mesh::Face::kFullbright) return page_tex[0];
        return page_tex[static_cast<size_t>(place[static_cast<size_t>(f.lightmap)].page)];
    };
    // Displacement corners use their flat grid position (lightmaps are mapped over the base face).
    auto corner_lm = [&](const mesh::Face& f, const vmf::Vec3& p, uint16_t out_lm[2]) {
        double u = 0, v = 0;
        if (f.lightmap == mesh::Face::kFullbright) {
            u = v = 2.0 / kPage;
        } else if (f.lightmap >= 0) {
            const Place& pl = place[static_cast<size_t>(f.lightmap)];
            const double s = geom::dot(p, f.lm_s.axis) + f.lm_s.offset, t = geom::dot(p, f.lm_t.axis) + f.lm_t.offset;
            u = (pl.x + 1 + s + 0.5) / kPage;  // luxel i is the centre of texel x0 + 1 + i
            v = (pl.y + 1 + t + 0.5) / kPage;
        }
        out_lm[0] = static_cast<uint16_t>(std::lround(std::clamp(u, 0.0, 1.0) * 65535.0));
        out_lm[1] = static_cast<uint16_t>(std::lround(std::clamp(v, 0.0, 1.0) * 65535.0));
    };

    // ---- chunks: bucket faces by grid cell of their centroid ------------------------
    // Task 24: keyed by brush model first (0 = static world), so each separate brush entity's
    // chunks are contiguous and never mix with the world's.
    using Cell = std::tuple<int, int, int, int>;
    std::map<Cell, std::vector<size_t>> cells;
    vmf::Bounds all;
    for (size_t fi = 0; fi < m.faces.size(); ++fi) {
        const mesh::Face& f = m.faces[fi];
        vmf::Vec3 c;
        for (uint32_t i : f.idx) { c = c + m.verts[i]; all.add(m.verts[i]); }
        c = c * (1.0 / static_cast<double>(f.idx.size()));
        const double s = opt.chunk_size > 0 ? opt.chunk_size : 512;
        cells[{f.brush_model, static_cast<int>(std::floor(c.x / s)), static_cast<int>(std::floor(c.y / s)), static_cast<int>(std::floor(c.z / s))}].push_back(fi);
    }

    std::vector<Vertex> verts;
    std::vector<uint16_t> indices;
    std::vector<Draw> draws;
    std::vector<Chunk> chunks;
    std::vector<uint16_t> chunk_clusters;
    std::vector<int> chunk_model;  // brush model of each chunk (0 = world)
    std::map<int, std::set<uint32_t>> lamp_chunks;  // v0.66.4 lightmap lit by a lamp with a style -> the chunks that show it
    for (auto& [cell, faces] : cells) {
        // Sort faces by (draw class, material) so each material is one contiguous draw.
        std::stable_sort(faces.begin(), faces.end(), [&](size_t a, size_t b) {
            const uint32_t ma = m.faces[a].material, mb = m.faces[b].material;
            const int ca = draw_class(materials[ma].flags), cb = draw_class(materials[mb].flags);
            if (ca != cb) return ca < cb;
            if (ma != mb) return ma < mb;
            return face_page(m.faces[a]) < face_page(m.faces[b]);
        });
        size_t k = 0;
        while (k < faces.size()) {
            // Start a chunk; it ends at the cell end or when the 16-bit index space fills up.
            Chunk ch{};
            vmf::Bounds cb;
            ch.first_vertex = static_cast<uint32_t>(verts.size());
            ch.first_draw = static_cast<uint32_t>(draws.size());
            std::unordered_map<VKey, uint16_t, VKeyHash> vmap;
            uint32_t cur_mat = kNone, cur_lm = kNone;
            bool first_draw = true;
            // Visibility: the union of the faces' clusters; one face drawn always (no cluster
            // information) makes the whole chunk drawn always.
            std::set<uint16_t> ch_clusters;
            bool always = false;
            for (; k < faces.size(); ++k) {
                const mesh::Face& f = m.faces[faces[k]];
                if (vmap.size() + f.idx.size() > std::min<size_t>(opt.max_chunk_vertices, 65536)) break;
                const uint32_t lm_tex = face_page(f);
                if (f.cluster_set < 0 || static_cast<size_t>(f.cluster_set) >= m.cluster_sets.size())
                    always = true;
                else
                    ch_clusters.insert(m.cluster_sets[static_cast<size_t>(f.cluster_set)].begin(), m.cluster_sets[static_cast<size_t>(f.cluster_set)].end());
                if (first_draw || f.material != cur_mat || lm_tex != cur_lm) {
                    draws.push_back({f.material, lm_tex, static_cast<uint32_t>(indices.size()), 0});
                    cur_mat = f.material;
                    cur_lm = lm_tex;
                    first_draw = false;
                }
                if (f.lightmap >= 0 && !m.lightmaps[static_cast<size_t>(f.lightmap)].styles.empty()) lamp_chunks[f.lightmap].insert(static_cast<uint32_t>(chunks.size()));
                std::vector<uint16_t> local(f.idx.size());
                for (size_t c = 0; c < f.idx.size(); ++c) {
                    const vmf::Vec3& p = m.verts[f.idx[c]];
                    cb.add(p);
                    VKey key{};
                    key.p[0] = static_cast<float>(p.x);
                    key.p[1] = static_cast<float>(p.y);
                    key.p[2] = static_cast<float>(p.z);
                    key.p[3] = f.uv.size() == f.idx.size() ? f.uv[c][0] : 0.f;
                    key.p[4] = f.uv.size() == f.idx.size() ? f.uv[c][1] : 0.f;
                    if (f.lightmap == mesh::Face::kVertexLit && f.corner_rgba.size() == f.idx.size())
                        std::memcpy(key.lm, f.corner_rgba[c].data(), 4);  // R G B A bytes
                    else
                        corner_lm(f, f.uv_pos.size() == f.idx.size() ? f.uv_pos[c] : p, key.lm);
                    // Smooth corner normals on displacements, the face normal elsewhere.
                    const vmf::Vec3& nn = f.corner_normals.size() == f.idx.size() ? f.corner_normals[c] : f.normal;
                    key.n[0] = snorm8(nn.x);
                    key.n[1] = snorm8(nn.y);
                    key.n[2] = snorm8(nn.z);
                    key.n[3] = f.blend.size() == f.idx.size() ? snorm8(f.blend[c]) : 0;
                    auto it = vmap.find(key);
                    if (it == vmap.end()) {
                        const uint16_t li = static_cast<uint16_t>(vmap.size());
                        vmap.emplace(key, li);
                        Vertex v{};
                        std::memcpy(v.pos, key.p, sizeof v.pos);
                        std::memcpy(v.uv, key.p + 3, sizeof v.uv);
                        std::memcpy(v.lm, key.lm, sizeof v.lm);
                        std::memcpy(v.normal, key.n, sizeof v.normal);
                        verts.push_back(v);
                        local[c] = li;
                    } else {
                        local[c] = it->second;
                    }
                }
                for (size_t c = 1; c + 1 < local.size(); ++c) {  // convex fan, CCW preserved
                    indices.push_back(local[0]);
                    indices.push_back(local[c]);
                    indices.push_back(local[c + 1]);
                    draws.back().index_count += 3;
                }
            }
            ch.vertex_count = static_cast<uint32_t>(verts.size()) - ch.first_vertex;
            ch.draw_count = static_cast<uint32_t>(draws.size()) - ch.first_draw;
            for (int a = 0; a < 3; ++a) {
                ch.bounds_min[a] = static_cast<float>(a == 0 ? cb.lo.x : a == 1 ? cb.lo.y : cb.lo.z);
                ch.bounds_max[a] = static_cast<float>(a == 0 ? cb.hi.x : a == 1 ? cb.hi.y : cb.hi.z);
            }
            if (!always && in.bsp && !ch_clusters.empty()) {
                ch.first_cluster = static_cast<uint32_t>(chunk_clusters.size());
                ch.cluster_count = static_cast<uint32_t>(ch_clusters.size());
                chunk_clusters.insert(chunk_clusters.end(), ch_clusters.begin(), ch_clusters.end());
            }
            if (ch.vertex_count) {
                chunks.push_back(ch);
                chunk_model.push_back(std::get<0>(cell));
            }
        }
    }

    // ---- lamps with a style (v0.66.4) ------------------------------------------------
    // Only the rectangle of each lightmap that its styles light.
    for (const auto& [li, refs] : lamp_chunks) {
        const mesh::Lightmap& lm = m.lightmaps[static_cast<size_t>(li)];
        const Place& pl = place[static_cast<size_t>(li)];
        int x0 = lm.w, y0 = lm.h, x1 = -1, y1 = -1;
        std::vector<const mesh::Lightmap::StyleLight*> lit;
        for (const mesh::Lightmap::StyleLight& sl : lm.styles) {
            if (sl.rgb.size() != static_cast<size_t>(lm.w) * static_cast<size_t>(lm.h) * 3 || lit.size() >= vlampfmt::kMaxStyles) continue;
            bool any = false;
            for (int y = 0; y < lm.h; ++y)
                for (int x = 0; x < lm.w; ++x) {
                    const uint8_t* c = &sl.rgb[(static_cast<size_t>(y) * static_cast<size_t>(lm.w) + static_cast<size_t>(x)) * 3];
                    if (!(c[0] | c[1] | c[2])) continue;
                    x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
                    any = true;
                }
            if (any) lit.push_back(&sl);
        }
        if (lit.empty()) continue;
        vlampfmt::Patch p{};
        p.page = static_cast<uint32_t>(pl.page);
        p.x = static_cast<uint16_t>(pl.x + 1 + x0);
        p.y = static_cast<uint16_t>(pl.y + 1 + y0);
        p.w = static_cast<uint16_t>(x1 - x0 + 1);
        p.h = static_cast<uint16_t>(y1 - y0 + 1);
        p.edges = static_cast<uint8_t>((x0 == 0 ? vlampfmt::kLeft : 0) | (x1 == lm.w - 1 ? vlampfmt::kRight : 0) | (y0 == 0 ? vlampfmt::kTop : 0) |
                                       (y1 == lm.h - 1 ? vlampfmt::kBottom : 0));
        p.first_light = static_cast<uint32_t>(st.lamp_light.light.size());
        p.first_chunk = static_cast<uint32_t>(st.lamp_light.chunk_refs.size());
        p.chunk_count = static_cast<uint32_t>(refs.size());
        st.lamp_light.chunk_refs.insert(st.lamp_light.chunk_refs.end(), refs.begin(), refs.end());
        for (const mesh::Lightmap::StyleLight* sl : lit) {
            p.styles[p.style_count++] = static_cast<uint8_t>(sl->style);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const uint8_t* c = &sl->rgb[(static_cast<size_t>(y) * static_cast<size_t>(lm.w) + static_cast<size_t>(x)) * 3];
                    st.lamp_light.light.push_back({c[0], c[1], c[2]});
                }
        }
        st.lamp_light.patches.push_back(p);
    }

    // ---- collision ----------------------------------------------------------------
    std::vector<CollisionBrush> cbrushes;
    std::vector<Plane> cplanes;
    // Region clipping (same rule as the render mesh): brushes reaching past the region box get
    // the box's planes, so there is no collision beyond the drawn edge.
    auto clip_to_region = [&](vmf::Bounds& bb, std::vector<Plane>& planes) {
        if (!in.bbox || !opt.clip_overlapping) return;
        const vmf::Bounds& r = *in.bbox;
        if (bb.hi.x > r.hi.x) { planes.push_back({{1, 0, 0}, float(r.hi.x)}); bb.hi.x = r.hi.x; }
        if (bb.lo.x < r.lo.x) { planes.push_back({{-1, 0, 0}, float(-r.lo.x)}); bb.lo.x = r.lo.x; }
        if (bb.hi.y > r.hi.y) { planes.push_back({{0, 1, 0}, float(r.hi.y)}); bb.hi.y = r.hi.y; }
        if (bb.lo.y < r.lo.y) { planes.push_back({{0, -1, 0}, float(-r.lo.y)}); bb.lo.y = r.lo.y; }
        if (bb.hi.z > r.hi.z) { planes.push_back({{0, 0, 1}, float(r.hi.z)}); bb.hi.z = r.hi.z; }
        if (bb.lo.z < r.lo.z) { planes.push_back({{0, 0, -1}, float(-r.lo.z)}); bb.lo.z = r.lo.z; }
    };
    std::vector<uint8_t> pmats;  // v0.50.1: parallel to cplanes
    std::vector<uint8_t> pm;     // the brush being built: its sides' game materials
    // v0.66.0 [Bin] 0x102d2f00: no survivor climbs a side textured so.
    std::vector<uint32_t> ladder_sides;
    std::vector<uint8_t> pi;     // the brush being built: its sides that are
    auto side_infected = [&](int texinfo) -> uint8_t {
        if (texinfo < 0 || !in.bsp || static_cast<size_t>(texinfo) >= in.bsp->texinfo_material.size()) return 0;
        const std::string& m = in.bsp->texinfo_material[static_cast<size_t>(texinfo)];
        return m == "tools/climb_versus" || m == "noclimb";
    };
    auto side_mat = [&](int texinfo) -> uint8_t {
        const std::vector<uint8_t>* t = in.texinfo_gamematerial;
        return t && texinfo >= 0 && static_cast<size_t>(texinfo) < t->size() ? (*t)[static_cast<size_t>(texinfo)] : uint8_t(0);
    };
    auto push_brush = [&](const vmf::Bounds& bb, uint32_t contents, const std::vector<Plane>& planes) {
        for (size_t k = 0; k < planes.size(); ++k) pmats.push_back(k < pm.size() ? pm[k] : uint8_t(0));
        pm.clear();
        if (contents & CONTENTS_LADDER)
            for (size_t k = 0; k < planes.size() && k < pi.size(); ++k)
                if (pi[k]) ladder_sides.push_back(static_cast<uint32_t>(cplanes.size() + k));
        pi.clear();
        CollisionBrush b{};
        b.bounds_min[0] = static_cast<float>(bb.lo.x); b.bounds_min[1] = static_cast<float>(bb.lo.y); b.bounds_min[2] = static_cast<float>(bb.lo.z);
        b.bounds_max[0] = static_cast<float>(bb.hi.x); b.bounds_max[1] = static_cast<float>(bb.hi.y); b.bounds_max[2] = static_cast<float>(bb.hi.z);
        b.first_plane = static_cast<uint32_t>(cplanes.size());
        cplanes.insert(cplanes.end(), planes.begin(), planes.end());
        b.plane_count = static_cast<uint32_t>(planes.size());
        b.contents = contents;
        cbrushes.push_back(b);
    };
    // A brush of a brush entity where the entity stands (v0.66.0: turned by its angles too).
    auto entity_brush = [&](const bspmesh::BrushEntity& be, int brush, std::vector<Plane>& planes, vmf::Bounds* box) {
        bspmesh::PlacedBrush pb;
        pm.clear();
        pi.clear();
        if (!bspmesh::place_brush(*in.bsp, brush, be, &pb)) return false;
        for (size_t k = 0; k < pb.planes.size(); ++k) {
            const geom::Plane& p = pb.planes[k];
            planes.push_back({{static_cast<float>(p.n.x), static_cast<float>(p.n.y), static_cast<float>(p.n.z)}, static_cast<float>(p.d)});
            pm.push_back(pb.texinfo[k] >= 0 ? side_mat(pb.texinfo[k]) : uint8_t(0));
            pi.push_back(be.classname == "func_simpleladder" ? uint8_t(0) : side_infected(pb.texinfo[k]));
        }
        *box = pb.box;
        return true;
    };
    if (opt.collision && in.bsp) {
        // Exact compiled brushes of the world model (includes merged func_detail and all clip
        // brushes), with vbsp's bevel planes. Every L4D2 world brush carries its 6 axial planes
        // (checked on Dead Center + c2m1), so the AABB comes straight from them.
        st.coll_source = "bsp";
        const bsp::Map& bm = *in.bsp;
        for (int bi : bm.world_brushes()) {
            const bsp::Brush& br = bm.brushes[static_cast<size_t>(bi)];
            const uint32_t contents = br.contents & kCollisionContents;
            if (!contents) { ++st.coll_skipped; continue; }
            vmf::Bounds bb;
            bb.lo = {-1e30, -1e30, -1e30};
            bb.hi = {1e30, 1e30, 1e30};
            int axial = 0;
            size_t bevels = 0;
            std::vector<Plane> planes;
            pm.clear();
            pi.clear();
            for (int k = 0; k < br.num_sides; ++k) {
                const bsp::BrushSide& sd = bm.sides[static_cast<size_t>(br.first_side + k)];
                const bsp::Plane& p = bm.planes[sd.plane];
                planes.push_back({{static_cast<float>(p.n.x), static_cast<float>(p.n.y), static_cast<float>(p.n.z)}, p.d});
                pm.push_back(side_mat(sd.texinfo));
                pi.push_back(side_infected(sd.texinfo));
                if (sd.bevel) ++bevels;
                if (p.n.x == 1) { bb.hi.x = p.d; ++axial; } else if (p.n.x == -1) { bb.lo.x = -p.d; ++axial; }
                if (p.n.y == 1) { bb.hi.y = p.d; ++axial; } else if (p.n.y == -1) { bb.lo.y = -p.d; ++axial; }
                if (p.n.z == 1) { bb.hi.z = p.d; ++axial; } else if (p.n.z == -1) { bb.lo.z = -p.d; ++axial; }
            }
            if (axial < 6 || bb.lo.x > bb.hi.x || bb.lo.y > bb.hi.y || bb.lo.z > bb.hi.z) { ++st.coll_skipped; continue; }
            if (in.bbox) {  // keep brushes that overlap the region (floors spanning its edge stay)
                const vmf::Bounds& r = *in.bbox;
                if (bb.hi.x < r.lo.x || bb.lo.x > r.hi.x || bb.hi.y < r.lo.y || bb.lo.y > r.hi.y || bb.hi.z < r.lo.z || bb.lo.z > r.hi.z) continue;
            }
            clip_to_region(bb, planes);
            if (bb.lo.x >= bb.hi.x || bb.lo.y >= bb.hi.y || bb.lo.z >= bb.hi.z) continue;  // only touches the box
            push_brush(bb, contents, planes);
            st.coll_bevel_planes += bevels;
        }
        // v0.43: merged (unnamed, static) brush entities are drawn with the world but their
        // brushes live in their own BSP model, not model 0: their collision comes from here,
        // when the class is solid to survivors (bspmesh::BrushEntity::solid). Brush models are
        // relative to the entity's origin [SDK].
        for (const bspmesh::BrushEntity& be : bspmesh::brush_entities(bm)) {
            if (!be.merged || !be.solid) continue;
            for (int bi : bm.model_brushes(be.model)) {
                const uint32_t contents = bm.brushes[static_cast<size_t>(bi)].contents & kCollisionContents;
                if (!contents) { ++st.coll_skipped; continue; }
                std::vector<Plane> planes;
                vmf::Bounds bb;
                if (!entity_brush(be, bi, planes, &bb)) { ++st.coll_skipped; continue; }
                if (in.bbox) {
                    const vmf::Bounds& r = *in.bbox;
                    if (bb.hi.x < r.lo.x || bb.lo.x > r.hi.x || bb.hi.y < r.lo.y || bb.lo.y > r.hi.y || bb.hi.z < r.lo.z || bb.lo.z > r.hi.z) continue;
                }
                clip_to_region(bb, planes);
                if (bb.lo.x >= bb.hi.x || bb.lo.y >= bb.hi.y || bb.lo.z >= bb.hi.z) continue;
                push_brush(bb, contents, planes);
                ++st.coll_entity_brushes;
            }
        }
    } else if (opt.collision && in.map) {
        // Fallback: VMF brushes with contents guessed from materials, no bevel planes.
        st.coll_source = "vmf";
        auto add = [&](const vmf::Solid& s, bool entity_is_solid) {
            if (in.bbox && !opt.clip_overlapping && !in.bbox->contains(vmf::solid_centroid(s))) return;
            uint32_t contents = brush_contents(s);
            if (!entity_is_solid) contents = 0;
            if (!contents) { ++st.coll_skipped; return; }
            geom::BrushPolys bp = geom::build_brush(s);
            if (!bp.ok) { ++st.coll_skipped; return; }
            vmf::Bounds bb;
            for (const geom::Face& f : bp.faces) for (const vmf::Vec3& v : f.verts) bb.add(v);
            std::vector<Plane> planes;
            pm.clear();
            for (const geom::Face& f : bp.faces)
                planes.push_back({{static_cast<float>(f.plane.n.x), static_cast<float>(f.plane.n.y), static_cast<float>(f.plane.n.z)},
                                  static_cast<float>(f.plane.d)});
            if (in.bbox && opt.clip_overlapping) {
                const vmf::Bounds& r = *in.bbox;
                if (bb.hi.x <= r.lo.x || bb.lo.x >= r.hi.x || bb.hi.y <= r.lo.y || bb.lo.y >= r.hi.y || bb.hi.z <= r.lo.z || bb.lo.z >= r.hi.z)
                    return;
                clip_to_region(bb, planes);
            }
            push_brush(bb, contents, planes);
        };
        for (const vmf::Solid& s : in.map->world_solids) add(s, true);
        if (opt.include_entities)
            for (const vmf::Entity& e : in.map->entities)
                if (vmf::is_static_brush_class(e.classname))
                    for (const vmf::Solid& s : e.solids) add(s, !kv::iequals(e.classname, "func_illusionary"));
    }

    // Displacements collide as their triangles (Source does the same: displacement collision is
    // not part of the brush lump). Each triangle becomes a thin convex prism so the same box
    // trace handles it: surface plane, back plane kDispThickness below, three edge planes and
    // the prism's six axial bevel planes. Hammer's "no hull collision" flag (0x4) is honoured.
    if (opt.collision && opt.disp_collision && (in.bsp || in.map)) {
        constexpr double kDispThickness = 4.0;
        uint8_t disp_mat = 0;  // v0.50.1: the displacement's face's game material
        auto add_tris = [&](const disp::DispMesh& dm) {
            for (size_t t = 0; t + 2 < dm.tris.size(); t += 3) {
                const vmf::Vec3 a = dm.pos[dm.tris[t]], b = dm.pos[dm.tris[t + 1]], c = dm.pos[dm.tris[t + 2]];
                vmf::Vec3 n = geom::cross(b - a, c - a);
                if (geom::length(n) < 1e-6) continue;
                n = geom::normalize(n);
                std::vector<vmf::Vec3> pts = {a, b, c, a - n * kDispThickness, b - n * kDispThickness, c - n * kDispThickness};
                std::vector<Plane> planes;
                pm.clear();
                auto add_plane = [&](const vmf::Vec3& pn, const vmf::Vec3& on) {
                    planes.push_back({{static_cast<float>(pn.x), static_cast<float>(pn.y), static_cast<float>(pn.z)},
                                      static_cast<float>(geom::dot(pn, on))});
                };
                add_plane(n, a);
                pm.push_back(disp_mat);
                add_plane(n * -1.0, a - n * kDispThickness);
                const vmf::Vec3 tri[3] = {a, b, c};
                for (int e = 0; e < 3; ++e) {  // edge planes, facing out of the triangle (CCW)
                    const vmf::Vec3 en = geom::normalize(geom::cross(tri[(e + 1) % 3] - tri[e], n));
                    add_plane(en, tri[e]);
                }
                vmf::Bounds bb;
                for (const vmf::Vec3& p : pts) bb.add(p);
                add_plane({1, 0, 0}, bb.hi); add_plane({-1, 0, 0}, bb.lo);
                add_plane({0, 1, 0}, bb.hi); add_plane({0, -1, 0}, bb.lo);
                add_plane({0, 0, 1}, bb.hi); add_plane({0, 0, -1}, bb.lo);
                push_brush(bb, CONTENTS_SOLID, planes);
                ++st.coll_disp_tris;
            }
        };
        auto outside = [&](const vmf::Bounds& bb) {
            if (!in.bbox) return false;
            const vmf::Bounds& r = *in.bbox;
            return bb.hi.x <= r.lo.x || bb.lo.x >= r.hi.x || bb.hi.y <= r.lo.y || bb.lo.y >= r.hi.y || bb.hi.z <= r.lo.z || bb.lo.z >= r.hi.z;
        };
        if (in.bsp) {
            // Compiled displacements (task 16b), with the flags Hammer stored in the dispinfo.
            const bsp::Map& bm = *in.bsp;
            for (size_t di = 0; di < bm.disps.size(); ++di) {
                if (bm.disps[di].flags & 0x4) { ++st.coll_disp_skipped; continue; }  // no hull collision
                disp::DispMesh dm;
                if (!disp::build_bsp(bm, static_cast<int>(di), dm, nullptr)) continue;
                vmf::Bounds bb;
                for (const vmf::Vec3& p : dm.pos) bb.add(p);
                if (outside(bb)) continue;
                const int mf = bm.disps[di].map_face;
                disp_mat = mf >= 0 && static_cast<size_t>(mf) < bm.faces.size() ? side_mat(bm.faces[static_cast<size_t>(mf)].texinfo) : uint8_t(0);
                add_tris(dm);
                disp_mat = 0;
            }
        } else {
            auto add_disp = [&](const vmf::Solid& s) {
                bool any = false;
                for (const vmf::Side& sd : s.sides) any = any || sd.disp.has_value();
                if (!any) return;
                geom::BrushPolys bp = geom::build_brush(s);
                if (!bp.ok) return;
                // Same region rule as the render mesh: centroid inside, or (with clipping) overlapping.
                if (in.bbox && !in.bbox->contains(vmf::solid_centroid(s))) {
                    if (!opt.clip_overlapping) return;
                    vmf::Bounds bb;
                    for (const geom::Face& f : bp.faces)
                        for (const vmf::Vec3& v : f.verts) bb.add(v);
                    if (outside(bb)) return;
                }
                for (const geom::Face& gf : bp.faces) {
                    const vmf::Side& sd = s.sides[static_cast<size_t>(gf.side_index)];
                    if (!sd.disp) continue;
                    if (sd.disp->flags & 0x4) { ++st.coll_disp_skipped; continue; }  // no hull collision
                    disp::DispMesh dm;
                    if (disp::build(sd, gf, dm, nullptr)) add_tris(dm);
                }
            };
            for (const vmf::Solid& s : in.map->world_solids) add_disp(s);
            for (const vmf::Entity& e : in.map->entities)
                if (vmf::is_static_brush_class(e.classname))
                    for (const vmf::Solid& s : e.solids) add_disp(s);
        }
    }

    // Prop collision: convex .phy pieces placed in world space by props::add_props.
    if (opt.collision && in.prop_hulls)
        for (const props::CollisionHull& h : *in.prop_hulls) {
            if (h.entity >= 0) continue;  // entity props: brush models below
            std::vector<Plane> planes;
            pm.clear();
            for (const phy::Plane& q : h.planes)
                planes.push_back({{static_cast<float>(q.n.x), static_cast<float>(q.n.y), static_cast<float>(q.n.z)}, static_cast<float>(q.d)});
            pm.assign(planes.size(), h.surface);  // v0.65.0
            push_brush(h.bounds, CONTENTS_SOLID, planes);
            ++st.coll_prop_hulls;
        }

    // ---- brush models (v10, task 24) -------------------------------------------------
    // Each separate brush entity: its chunks (bucketed apart above) and every brush of its BSP
    // model, with the brush's own contents, moved to world space at the entity's spawn origin
    // (a model's brushes are relative to its origin [SDK]). They come after all static
    // collision, so the runtime can keep them out of its static grid.
    std::vector<BrushModel> bmodels;
    if (in.bsp) {
        const bsp::Map& bm = *in.bsp;
        for (const bspmesh::BrushEntity& be : bspmesh::brush_entities(bm)) {
            if (!be.separate) continue;
            BrushModel r{};
            r.entity = static_cast<uint32_t>(be.entity);
            r.bsp_model = static_cast<uint32_t>(be.model);
            r.origin[0] = static_cast<float>(be.origin.x); r.origin[1] = static_cast<float>(be.origin.y); r.origin[2] = static_cast<float>(be.origin.z);
            r.flags = (be.trigger ? BM_TRIGGER : 0u) | (be.mover ? BM_MOVER : 0u);
            vmf::Bounds mb;
            r.first_chunk = static_cast<uint32_t>(chunks.size());
            for (size_t c = 0; c < chunks.size(); ++c) {
                if (chunk_model[c] != be.model) continue;
                if (r.chunk_count == 0) r.first_chunk = static_cast<uint32_t>(c);
                ++r.chunk_count;
                mb.add({chunks[c].bounds_min[0], chunks[c].bounds_min[1], chunks[c].bounds_min[2]});
                mb.add({chunks[c].bounds_max[0], chunks[c].bounds_max[1], chunks[c].bounds_max[2]});
            }
            r.first_brush = static_cast<uint32_t>(cbrushes.size());
            if (opt.collision) {
                bool in_region = !in.bbox;
                const size_t first = cbrushes.size(), first_plane = cplanes.size();
                for (int bi : bm.model_brushes(be.model)) {
                    const bsp::Brush& br = bm.brushes[static_cast<size_t>(bi)];
                    std::vector<Plane> planes;
                    vmf::Bounds bb;
                    if (!entity_brush(be, bi, planes, &bb)) { ++st.coll_skipped; continue; }
                    if (in.bbox) {
                        const vmf::Bounds& q = *in.bbox;
                        in_region = in_region || !(bb.hi.x < q.lo.x || bb.lo.x > q.hi.x || bb.hi.y < q.lo.y || bb.lo.y > q.hi.y ||
                                                   bb.hi.z < q.lo.z || bb.lo.z > q.hi.z);
                    }
                    push_brush(bb, br.contents, planes);
                    mb.add(bb.lo);
                    mb.add(bb.hi);
                }
                if (!in_region && r.chunk_count == 0) {  // wholly outside the region: dropped
                    cbrushes.resize(first);
                    cplanes.resize(first_plane);
                    while (!ladder_sides.empty() && ladder_sides.back() >= first_plane) ladder_sides.pop_back();
                    continue;
                }
            }
            r.brush_count = static_cast<uint32_t>(cbrushes.size()) - r.first_brush;
            if (r.chunk_count == 0 && r.brush_count == 0) continue;
            if (mb.valid()) {
                r.bounds_min[0] = static_cast<float>(mb.lo.x); r.bounds_min[1] = static_cast<float>(mb.lo.y); r.bounds_min[2] = static_cast<float>(mb.lo.z);
                r.bounds_max[0] = static_cast<float>(mb.hi.x); r.bounds_max[1] = static_cast<float>(mb.hi.y); r.bounds_max[2] = static_cast<float>(mb.hi.z);
            }
            st.model_brushes += r.brush_count;
            st.model_chunks += r.chunk_count;
            st.triggers += (r.flags & BM_TRIGGER) != 0;
            bmodels.push_back(r);
        }
    }
    // Entity props' hulls (task 24b): one collision-only model per entity, so they turn, move
    // and vanish with it (doors, parented props, killed props).
    if (opt.collision && in.prop_hulls) {
        std::map<std::pair<int, int>, std::vector<const props::CollisionHull*>> by_entity;  // and door stage
        for (const props::CollisionHull& h : *in.prop_hulls)
            if (h.entity >= 0) by_entity[{h.entity, h.stage}].push_back(&h);
        for (const auto& [who, hulls] : by_entity) {
            const int ent = who.first;
            BrushModel r{};
            r.entity = static_cast<uint32_t>(ent);
            r.bsp_model = kNone;
            r.origin[0] = static_cast<float>(hulls[0]->origin.x);
            r.origin[1] = static_cast<float>(hulls[0]->origin.y);
            r.origin[2] = static_cast<float>(hulls[0]->origin.z);
            r.flags = BM_PROP | BM_MOVER | (static_cast<uint32_t>(who.second) << BM_STAGE_SHIFT);
            r.first_chunk = static_cast<uint32_t>(chunks.size());
            r.first_brush = static_cast<uint32_t>(cbrushes.size());
            vmf::Bounds mb;
            for (const props::CollisionHull* h : hulls) {
                std::vector<Plane> planes;
                pm.clear();
                for (const phy::Plane& q : h->planes)
                    planes.push_back({{static_cast<float>(q.n.x), static_cast<float>(q.n.y), static_cast<float>(q.n.z)}, static_cast<float>(q.d)});
                pm.assign(planes.size(), h->surface);  // v0.65.0
                push_brush(h->bounds, CONTENTS_SOLID, planes);
                mb.add(h->bounds.lo);
                mb.add(h->bounds.hi);
                ++st.coll_prop_hulls;
            }
            r.brush_count = static_cast<uint32_t>(cbrushes.size()) - r.first_brush;
            r.bounds_min[0] = static_cast<float>(mb.lo.x); r.bounds_min[1] = static_cast<float>(mb.lo.y); r.bounds_min[2] = static_cast<float>(mb.lo.z);
            r.bounds_max[0] = static_cast<float>(mb.hi.x); r.bounds_max[1] = static_cast<float>(mb.hi.y); r.bounds_max[2] = static_cast<float>(mb.hi.z);
            st.model_brushes += r.brush_count;
            ++st.prop_models_coll;
            bmodels.push_back(r);
        }
    }
    st.brush_models = bmodels.size();

    // ---- spawn --------------------------------------------------------------------
    Spawn spawn;
    if (in.spawn) {
        spawn = *in.spawn;
        st.spawn_source = "override";
    } else {
        bool found = false;
        if (in.map) {
            for (const char* cls : {"info_survivor_position", "info_player_start"}) {
                for (const vmf::Entity& e : in.map->entities) {
                    if (e.classname != cls || !e.origin) continue;
                    if (in.bbox && !in.bbox->contains(*e.origin)) continue;
                    spawn.origin = *e.origin + vmf::Vec3{0, 0, 64};  // Source standing eye height
                    std::vector<double> ang;
                    if (vmf::parse_numbers(e.get("angles"), ang) && ang.size() == 3) spawn.yaw_deg = ang[1];
                    st.spawn_source = cls;
                    found = true;
                    break;
                }
                if (found) break;
            }
        }
        if (!found) {
            spawn.origin = all.valid() ? (all.lo + all.hi) * 0.5 : vmf::Vec3{};
            st.spawn_source = "bounds centre";
        }
    }

    // ---- assemble -----------------------------------------------------------------
    VmapHeader h{};
    std::memcpy(h.magic, kVmapMagic, 4);
    h.version = kVmapVersion;
    if (all.valid()) {
        h.bounds_min[0] = static_cast<float>(all.lo.x); h.bounds_min[1] = static_cast<float>(all.lo.y); h.bounds_min[2] = static_cast<float>(all.lo.z);
        h.bounds_max[0] = static_cast<float>(all.hi.x); h.bounds_max[1] = static_cast<float>(all.hi.y); h.bounds_max[2] = static_cast<float>(all.hi.z);
    }
    h.spawn_origin[0] = static_cast<float>(spawn.origin.x);
    h.spawn_origin[1] = static_cast<float>(spawn.origin.y);
    h.spawn_origin[2] = static_cast<float>(spawn.origin.z);
    h.spawn_yaw_deg = static_cast<float>(spawn.yaw_deg);
    h.source_name = in.source_name.empty() ? kNone : strings.add(in.source_name);
    h.sky_texture = kNone;
    if (in.sky.size() == kSkyFaces) {
        h.sky_texture = static_cast<uint32_t>(textures.size());
        for (const Input::SkyFace& f : in.sky) {
            TextureRef r;
            r.name = strings.add(f.texture);
            r.full_width = static_cast<uint16_t>(f.full_w);
            r.full_height = static_cast<uint16_t>(f.full_h);
            textures.push_back(r);
        }
    }
    if (in.fog) h.fog = *in.fog;

    // ---- visibility (v8) -----------------------------------------------------------
    std::vector<VisNode> vis_nodes;
    std::vector<int16_t> vis_leaves;
    std::vector<uint8_t> pvs;
    if (in.bsp && bsp::cluster_count(*in.bsp) > 0 && !in.bsp->models.empty()) {
        const bsp::Map& bm = *in.bsp;
        vis_nodes.reserve(bm.node_children.size());
        bool ok = true;
        for (size_t k = 0; k < bm.node_children.size(); ++k) {
            const int pi = bm.node_plane[k];
            if (pi < 0 || static_cast<size_t>(pi) >= bm.planes.size()) { ok = false; break; }
            const bsp::Plane& pl = bm.planes[static_cast<size_t>(pi)];
            VisNode vn{};
            vn.n[0] = static_cast<float>(pl.n.x);
            vn.n[1] = static_cast<float>(pl.n.y);
            vn.n[2] = static_cast<float>(pl.n.z);
            vn.d = pl.d;
            vn.child[0] = bm.node_children[k][0];
            vn.child[1] = bm.node_children[k][1];
            vis_nodes.push_back(vn);
        }
        if (ok) {
            vis_leaves = bm.leaf_cluster;
            pvs = bm.visibility;
            h.vis_root = bm.models[0].head_node;
            h.cluster_count = static_cast<uint32_t>(bsp::cluster_count(bm));
        } else {
            vis_nodes.clear();
        }
    }
    if (vis_nodes.empty()) {  // no visibility: every chunk drawn
        for (Chunk& c : chunks) c.first_cluster = c.cluster_count = 0;
        chunk_clusters.clear();
    }

    // ---- instanced props (v9) ------------------------------------------------------
    std::vector<PropVertex> pverts;
    std::vector<uint16_t> pindices;
    std::vector<Draw> pdraws;
    std::vector<PropModel> pmodels;
    std::vector<PropInstance> pinst;
    std::vector<PropBreak> pbreaks;
    std::vector<std::array<uint8_t, 4>> pcolors;  // one 4-byte entry per vertex per instance
    if (in.instances) {
        const props::Instances& I = *in.instances;
        std::vector<uint32_t> model_flags(I.models.size(), 0);
        for (size_t mi = 0; mi < I.models.size(); ++mi) {
            const props::InstModel& im = I.models[mi];
            PropModel pm{};
            pm.first_vertex = static_cast<uint32_t>(pverts.size());
            pm.vertex_count = static_cast<uint32_t>(im.pos.size());
            pm.first_draw = static_cast<uint32_t>(pdraws.size());
            for (size_t v = 0; v < im.pos.size(); ++v) {
                PropVertex pv{};
                pv.pos[0] = static_cast<float>(im.pos[v].x);
                pv.pos[1] = static_cast<float>(im.pos[v].y);
                pv.pos[2] = static_cast<float>(im.pos[v].z);
                pv.uv[0] = im.uv[v][0];
                pv.uv[1] = im.uv[v][1];
                if (v < im.normal.size()) {  // v12
                    pv.normal[0] = static_cast<float>(im.normal[v].x);
                    pv.normal[1] = static_cast<float>(im.normal[v].y);
                    pv.normal[2] = static_cast<float>(im.normal[v].z);
                }
                pverts.push_back(pv);
            }
            if (im.bounds.valid())
                for (int a = 0; a < 3; ++a) {
                    pm.bounds_min[a] = static_cast<float>(a == 0 ? im.bounds.lo.x : a == 1 ? im.bounds.lo.y : im.bounds.lo.z);
                    pm.bounds_max[a] = static_cast<float>(a == 0 ? im.bounds.hi.x : a == 1 ? im.bounds.hi.y : im.bounds.hi.z);
                }
            // One draw per part (merging parts of the same material), triangles in vertex-cache
            // order (task 14d: the GPU is geometry-bound; same triangles, same winding).
            std::map<uint32_t, std::vector<uint16_t>> by_mat;
            for (const props::InstModel::Part& part : im.parts)
                for (uint32_t i : part.idx) by_mat[part.material].push_back(static_cast<uint16_t>(i));
            for (auto& [mat, idx] : by_mat) {
                if (idx.empty()) continue;
                std::vector<uint16_t> opt_idx(idx.size());
                if (!vcache::optimize(idx.data(), static_cast<uint32_t>(idx.size()), pm.vertex_count, opt_idx.data())) opt_idx = idx;
                pdraws.push_back({mat, kVertexColor, static_cast<uint32_t>(pindices.size()), static_cast<uint32_t>(opt_idx.size())});
                pindices.insert(pindices.end(), opt_idx.begin(), opt_idx.end());
                if (mat < materials.size() && (materials[mat].flags & MAT_TRANSLUCENT)) model_flags[mi] |= PROP_TRANSLUCENT;
            }
            pm.draw_count = static_cast<uint32_t>(pdraws.size()) - pm.first_draw;
            pmodels.push_back(pm);
        }
        std::vector<uint32_t> written(I.list.size(), kNone);  // I.list index -> PropInstance index
        for (size_t li = 0; li < I.list.size(); ++li) {
            const props::Instance& pi = I.list[li];
            if (pi.model >= pmodels.size()) continue;
            written[li] = static_cast<uint32_t>(pinst.size());
            const PropModel& pm = pmodels[pi.model];
            PropInstance o{};
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) o.xform[r * 4 + c] = static_cast<float>(pi.rot[r][c]);
                o.xform[r * 4 + 3] = static_cast<float>(r == 0 ? pi.origin.x : r == 1 ? pi.origin.y : pi.origin.z);
            }
            o.bounds_min[0] = static_cast<float>(pi.bounds.lo.x); o.bounds_min[1] = static_cast<float>(pi.bounds.lo.y); o.bounds_min[2] = static_cast<float>(pi.bounds.lo.z);
            o.bounds_max[0] = static_cast<float>(pi.bounds.hi.x); o.bounds_max[1] = static_cast<float>(pi.bounds.hi.y); o.bounds_max[2] = static_cast<float>(pi.bounds.hi.z);
            o.model = pi.model;
            o.first_color = static_cast<uint32_t>(pcolors.size());
            for (uint32_t v = 0; v < pm.vertex_count; ++v)
                pcolors.push_back(v < pi.colors.size() ? pi.colors[v] : std::array<uint8_t, 4>{128, 128, 128, 255});
            if (!vis_nodes.empty() && !pi.clusters.empty()) {
                o.first_cluster = static_cast<uint32_t>(chunk_clusters.size());
                o.cluster_count = static_cast<uint32_t>(pi.clusters.size());
                chunk_clusters.insert(chunk_clusters.end(), pi.clusters.begin(), pi.clusters.end());
            } else {
                ++st.prop_instances_always;
            }
            o.fade_min = pi.fade_min;
            o.fade_max = pi.fade_max;
            o.fade_scale = pi.fade_scale;
            o.flags = model_flags[pi.model] | (pi.start_disabled ? PROP_START_DISABLED : 0u) |
                      (pi.damage_glass ? PROP_DAMAGE_GLASS : 0u) | (pi.break_piece ? PROP_BREAK_PIECE : 0u) |
                      (static_cast<uint32_t>(pi.stage) << PROP_STAGE_SHIFT) |
                      (static_cast<uint32_t>(pi.health < 0 ? 0 : pi.health > 65535 ? 65535 : pi.health) << PROP_HEALTH_SHIFT) |
                      (static_cast<uint32_t>(255 - pi.render_alpha) << PROP_ALPHA_SHIFT);
            o.entity = pi.entity >= 0 ? static_cast<uint32_t>(pi.entity) : kNone;
            st.prop_entities += pi.entity >= 0;
            for (uint32_t d = 0; d < pm.draw_count; ++d) st.prop_triangles += pdraws[pm.first_draw + d].index_count / 3;
            if (!pi.style_colors.empty()) {
                vlampfmt::PropPatch pp{};
                pp.instance = static_cast<uint32_t>(pinst.size());
                pp.vertex_count = pm.vertex_count;
                std::vector<const std::vector<std::array<uint8_t, 3>>*> lit;
                std::vector<bool> any(pm.vertex_count, false);
                for (const auto& [style, cols] : pi.style_colors) {
                    if (lit.size() >= vlampfmt::kMaxStyles || cols.size() != pm.vertex_count || pm.vertex_count > 65535) continue;
                    bool some = false;
                    for (size_t k = 0; k < cols.size(); ++k)
                        if (cols[k][0] | cols[k][1] | cols[k][2]) any[k] = some = true;
                    if (!some) continue;
                    pp.styles[pp.style_count++] = static_cast<uint8_t>(style);
                    lit.push_back(&cols);
                }
                if (!lit.empty()) {
                    // The vertices any of them lights, as runs; gaps of up to 4 are kept in one run.
                    std::vector<vlampfmt::Run> runs;
                    for (uint32_t k = 0; k < pm.vertex_count; ++k) {
                        if (!any[k]) continue;
                        if (!runs.empty() && k - (uint32_t(runs.back().first) + runs.back().count) <= 4)
                            runs.back().count = static_cast<uint16_t>(k + 1 - runs.back().first);
                        else
                            runs.push_back({static_cast<uint16_t>(k), 1});
                    }
                    pp.first_run = static_cast<uint32_t>(st.lamp_light.runs.size());
                    pp.run_count = static_cast<uint32_t>(runs.size());
                    pp.first_light = static_cast<uint32_t>(st.lamp_light.light.size());
                    for (const vlampfmt::Run& r : runs) pp.lit += r.count;
                    for (const auto* cols : lit)
                        for (const vlampfmt::Run& r : runs) st.lamp_light.light.insert(st.lamp_light.light.end(), cols->begin() + r.first, cols->begin() + r.first + r.count);
                    st.lamp_light.runs.insert(st.lamp_light.runs.end(), runs.begin(), runs.end());
                    st.lamp_light.props.push_back(pp);
                }
            }
            if (pi.paint != std::array<uint8_t, 3>{{255, 255, 255}})
                st.lamp_light.paints.push_back({static_cast<uint32_t>(pinst.size()), {pi.paint[0], pi.paint[1], pi.paint[2]}, 0});
            pinst.push_back(o);
            all.add(pi.bounds.lo);
            all.add(pi.bounds.hi);
        }
        for (const props::Break& b : I.breaks) {
            if (b.parent >= written.size() || b.piece >= written.size() || written[b.parent] == kNone || written[b.piece] == kNone) continue;
            PropBreak pb{};
            pb.parent = written[b.parent];
            pb.piece = written[b.piece];
            pb.fade_time = b.fade_time;
            pb.burst = b.burst;
            pb.elasticity = b.elasticity;
            pb.friction = b.friction;
            pb.flags = (b.motion_disabled ? BREAK_MOTION_DISABLED : 0u) | (b.fuel == 1 ? BREAK_FUEL_BASE : b.fuel == 2 ? BREAK_FUEL_PIECE : 0u);
            std::strncpy(pb.break_sound, b.break_sound.c_str(), sizeof pb.break_sound - 1);
            pbreaks.push_back(pb);
        }
        st.prop_models = pmodels.size();
        st.prop_instances = pinst.size();
        st.prop_vertices = pverts.size();
        st.prop_colors = pcolors.size();
    }
    st.chunk_clusters = chunk_clusters.size();
    if (all.valid()) {  // again: instanced props widen the bounds
        h.bounds_min[0] = static_cast<float>(all.lo.x); h.bounds_min[1] = static_cast<float>(all.lo.y); h.bounds_min[2] = static_cast<float>(all.lo.z);
        h.bounds_max[0] = static_cast<float>(all.hi.x); h.bounds_max[1] = static_cast<float>(all.hi.y); h.bounds_max[2] = static_cast<float>(all.hi.z);
    }
    st.vis_nodes = vis_nodes.size();
    st.vis_leaves = vis_leaves.size();
    st.clusters = h.cluster_count;
    for (const Chunk& c : chunks) st.chunks_always += c.cluster_count == 0;

    if (strings.data.empty()) strings.data.push_back(0);

    Out o;
    o.b.resize(sizeof(VmapHeader));
    h.vertices = o.put(verts);
    h.indices = o.put(indices);
    h.draws = o.put(draws);
    h.chunks = o.put(chunks);
    h.materials = o.put(materials);
    h.textures = o.put(textures);
    h.coll_brushes = o.put(cbrushes);
    h.coll_planes = o.put(cplanes);
    h.ladder_sides = o.put(ladder_sides);
    if (in.bsp) h.flags |= VMAP_LADDER_SIDES | VMAP_LAMPS_APART;
    h.strings = o.put(strings.data);
    h.vis_nodes = o.put(vis_nodes);
    h.vis_leaves = o.put(vis_leaves);
    h.pvs = o.put(pvs);
    h.chunk_clusters = o.put(chunk_clusters);
    h.prop_vertices = o.put(pverts);
    h.prop_indices = o.put(pindices);
    h.prop_draws = o.put(pdraws);
    h.prop_models = o.put(pmodels);
    h.prop_instances = o.put(pinst);
    h.prop_colors = o.put(pcolors);
    // The entity lump text, NUL-terminated, byte for byte but for the keys added to doors.
    std::vector<char> ents;
    if (in.bsp) {
        ents.assign(in.bsp->entities.begin(), in.bsp->entities.end());
        if (in.instances && !in.instances->entity_keys.empty()) {
            // v0.62.8 keys of ours at the end of their entity's block (a "{ ... }" each, in order).
            std::vector<char> with;
            with.reserve(ents.size() + 256 * in.instances->entity_keys.size());
            int block = -1;
            bool quoted = false;
            for (char c : ents) {
                if (c == '"') quoted = !quoted;
                if (!quoted && c == '{') ++block;
                if (!quoted && c == '}') {
                    const auto k = in.instances->entity_keys.find(block);
                    if (k != in.instances->entity_keys.end()) with.insert(with.end(), k->second.begin(), k->second.end());
                }
                with.push_back(c);
            }
            ents.swap(with);
        }
        ents.push_back(0);
    }
    st.entity_bytes = ents.size();
    h.entities = o.put(ents);
    h.brush_models = o.put(bmodels);
    h.prop_breaks = o.put(pbreaks);
    st.prop_breaks = pbreaks.size();
    o.align();
    h.file_size = static_cast<uint32_t>(o.b.size());
    std::memcpy(o.b.data(), &h, sizeof h);
    out_bytes.swap(o.b);

    st.vertices = verts.size();
    st.indices = indices.size();
    st.draws = draws.size();
    st.chunks = chunks.size();
    st.materials = materials.size();
    st.textures = textures.size();
    st.coll_brushes = cbrushes.size();
    st.coll_planes = cplanes.size();
    pmats.resize(cplanes.size(), 0);
    st.plane_materials = std::move(pmats);
    st.file_size = out_bytes.size();
    st.spawn = spawn;
    if (stats) *stats = st;
    return true;
}

bool build_vtex_rgba(int w, int h, const std::vector<uint8_t>& rgba, std::vector<uint8_t>& out) {
    if (w <= 0 || h <= 0 || rgba.size() != static_cast<size_t>(w) * static_cast<size_t>(h) * 4) return false;
    VtexHeader hd{};
    std::memcpy(hd.magic, kVtexMagic, 4);
    hd.version = kVtexVersion;
    hd.format = TEX_RGBA8;
    hd.width = hd.full_width = static_cast<uint16_t>(w);
    hd.height = hd.full_height = static_cast<uint16_t>(h);
    hd.mip_count = 1;
    hd.data_offset = sizeof(VtexHeader);
    hd.data_size = static_cast<uint32_t>(rgba.size());
    hd.file_size = static_cast<uint32_t>(sizeof(VtexHeader) + rgba.size());
    out.resize(sizeof hd);
    std::memcpy(out.data(), &hd, sizeof hd);
    out.insert(out.end(), rgba.begin(), rgba.end());
    return true;
}

SkyLight sky_light(const std::vector<uint8_t>& rgba) {
    // The brightest channel x alpha of each texel, 0..65025.
    std::vector<uint32_t> count(255 * 255 + 1, 0);
    size_t n = 0;
    for (size_t i = 0; i + 3 < rgba.size(); i += 4, ++n) ++count[static_cast<size_t>(std::max({rgba[i], rgba[i + 1], rgba[i + 2]})) * rgba[i + 3]];
    size_t top = 0, most = 0, above = 0;
    for (size_t v = count.size(); v-- > 0;) {
        if (!count[v]) continue;
        if (!top) top = v;
        above += count[v];
        if (above * 1000 > n) { most = v; break; }  // 99.9 % are no brighter
    }
    const float unit = kSkyLight / (255.f * 255.f);
    SkyLight l;
    l.white = static_cast<float>(top) * unit;
    if (most && top > 2 * most) {
        l.white = static_cast<float>(most) * unit;
        l.more = std::pow(static_cast<float>(top) / static_cast<float>(most), 1.f / 2.2f) - 1.f;
    }
    return l;
}

void sky_store(std::vector<uint8_t>& rgba, const SkyLight& l) {
    const auto byte = [](float v) { return static_cast<uint8_t>(v >= 1.f ? 255 : v <= 0.f ? 0 : v * 255.f + 0.5f); };
    const float unit = kSkyLight / (255.f * 255.f);
    for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
        float c[3], m = 0;
        for (int k = 0; k < 3; ++k) {
            const float light = static_cast<float>(rgba[i + static_cast<size_t>(k)]) * static_cast<float>(rgba[i + 3]) * unit;
            c[k] = l.white > 0.f ? std::pow(light / l.white, 1.f / 2.2f) : 0.f;
            m = std::max(m, c[k]);
        }
        // Brighter than white: the texel is taken down to it and the alpha brings it back.
        const uint8_t a = l.more > 0.f ? byte((std::max(m, 1.f) - 1.f) / l.more) : 255;
        const float f = l.more > 0.f ? 1.f + l.more * static_cast<float>(a) / 255.f : 1.f;
        for (int k = 0; k < 3; ++k) rgba[i + static_cast<size_t>(k)] = byte(c[k] / f);
        rgba[i + 3] = a;
    }
}

bool build_vtex(const vtf::Texture& t, int max_dim, std::vector<uint8_t>& out, std::string* err, const SkyLight* sky) {
    uint32_t fmt = 0;
    bool raw = true;
    if (sky) {  // decoded to RGBA8 below
        fmt = TEX_RGBA8;
        raw = false;
    } else switch (t.format) {
        case vtf::DXT1: case vtf::DXT1_ONEBITALPHA: fmt = TEX_DXT1; break;
        case vtf::DXT3: fmt = TEX_DXT3; break;
        case vtf::DXT5: fmt = TEX_DXT5; break;
        default: fmt = TEX_RGBA8; raw = false; break;
    }
    const int first = t.pick_mip(max_dim);
    // Stop the chain once the larger side drops below 4 (one DXT block). Mips below that are never needed for quality,
    // and some L4D2 foliage ("*_mip0") stores hand-made tiny mips that are opaque white: thin
    // distant branches sampled them and showed white specks on PS Vita (task 11c).
    int last = first;
    while (last + 1 < t.mip_count && std::max(t.mip_width(last + 1), t.mip_height(last + 1)) >= 4) ++last;
    VtexHeader h{};
    std::memcpy(h.magic, kVtexMagic, 4);
    h.version = kVtexVersion;
    h.format = fmt;
    h.width = static_cast<uint16_t>(t.mip_width(first));
    h.height = static_cast<uint16_t>(t.mip_height(first));
    h.full_width = static_cast<uint16_t>(t.width);
    h.full_height = static_cast<uint16_t>(t.height);
    h.mip_count = static_cast<uint32_t>(last - first + 1);
    const uint32_t onebit = 0x1000, eightbit = 0x2000;  // VTF flags
    if (sky ? sky->more > 0.f : (fmt != TEX_DXT1 || t.format == vtf::DXT1_ONEBITALPHA || (t.flags & (onebit | eightbit))))
        h.flags |= TEXF_HAS_ALPHA;
    h.data_offset = static_cast<uint32_t>(sizeof(VtexHeader));

    std::vector<uint8_t> data;
    for (int l = first; l <= last; ++l) {
        if (raw) {
            const size_t off = t.mip_offset(l), sz = t.mip_size(l);
            if (sz != tex_mip_size(fmt, static_cast<uint32_t>(t.mip_width(l)), static_cast<uint32_t>(t.mip_height(l)))) {
                if (err) *err = "mip size mismatch";
                return false;
            }
            data.insert(data.end(), t.bytes.begin() + static_cast<std::ptrdiff_t>(off), t.bytes.begin() + static_cast<std::ptrdiff_t>(off + sz));
        } else {
            std::vector<uint8_t> rgba;
            if (!vtf::decode_mip(t, l, rgba, err)) return false;
            if (sky) sky_store(rgba, *sky);
            data.insert(data.end(), rgba.begin(), rgba.end());
        }
    }
    h.data_size = static_cast<uint32_t>(data.size());
    h.file_size = static_cast<uint32_t>(sizeof(VtexHeader) + data.size());
    out.resize(sizeof(VtexHeader));
    std::memcpy(out.data(), &h, sizeof h);
    out.insert(out.end(), data.begin(), data.end());
    return true;
}

}  // namespace vmapw

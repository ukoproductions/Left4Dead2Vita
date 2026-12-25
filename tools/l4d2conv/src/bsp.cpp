// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bsp.h"
#include "geom.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>

namespace bsp {

namespace {

struct LumpRef {
    int version, ofs, len;
};

template <class T>
T rd(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof v);
    return v;
}

}  // namespace

bool parse_lump_file(const std::vector<uint8_t>& b, LumpFile* out, std::string* error) {
    if (b.size() < 20) {
        if (error) *error = "lump file shorter than its header";
        return false;
    }
    const int32_t ofs = rd<int32_t>(&b[0]), id = rd<int32_t>(&b[4]), ver = rd<int32_t>(&b[8]), len = rd<int32_t>(&b[12]);
    if (id < 0 || id >= 64 || ofs < 20 || len < 0 || static_cast<size_t>(ofs) + static_cast<size_t>(len) > b.size()) {
        if (error) *error = "bad lump file header (id " + std::to_string(id) + ")";
        return false;
    }
    out->id = id;
    out->version = ver;
    out->revision = rd<int32_t>(&b[16]);
    out->data.assign(b.begin() + ofs, b.begin() + ofs + len);
    return true;
}

Map load(const std::string& path, const std::vector<LumpFile>* patches) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return load_memory(bytes, path, patches);
}

Map load_memory(const std::vector<uint8_t>& bytes, const std::string& path, const std::vector<LumpFile>* patches) {
    std::istringstream f(std::string(bytes.begin(), bytes.end()), std::ios::binary);
    std::vector<uint8_t> hdr(1036);
    if (!f.read(reinterpret_cast<char*>(hdr.data()), static_cast<std::streamsize>(hdr.size())))
        throw std::runtime_error("truncated BSP header: " + path);
    if (std::memcmp(hdr.data(), "VBSP", 4) != 0) throw std::runtime_error("not a VBSP file: " + path);
    Map m;
    m.version = rd<int32_t>(&hdr[4]);
    if (m.version != 21) throw std::runtime_error("unsupported BSP version " + std::to_string(m.version) + " (L4D2 is 21)");
    m.map_revision = rd<int32_t>(&hdr[1032]);
    LumpRef lumps[64];
    for (int i = 0; i < 64; ++i) {
        const uint8_t* p = &hdr[8 + 16 * i];
        lumps[i] = {rd<int32_t>(p), rd<int32_t>(p + 4), rd<int32_t>(p + 8)};  // L4D2: version first
    }
    const LumpFile* patch[64] = {};
    if (patches)
        for (const LumpFile& lf : *patches)
            if (lf.id >= 0 && lf.id < 64 && lf.id != LUMP_GAME_LUMP) {
                patch[lf.id] = &lf;
                lumps[lf.id].version = lf.version;
            }
    auto read_lump = [&](int i, size_t elem, const char* name) {
        if (patch[i]) {
            if (elem && patch[i]->data.size() % elem != 0)
                throw std::runtime_error(std::string("lump file for ") + name + " has a bad length");
            return patch[i]->data;
        }
        const LumpRef& l = lumps[i];
        if (l.len < 0 || l.ofs < 0) throw std::runtime_error(std::string("bad lump ") + name);
        if (elem && l.len % static_cast<int>(elem) != 0)
            throw std::runtime_error(std::string("lump ") + name + " length " + std::to_string(l.len) + " is not a multiple of " +
                                     std::to_string(elem));
        std::vector<uint8_t> d(static_cast<size_t>(l.len));
        f.seekg(l.ofs);
        if (l.len && !f.read(reinterpret_cast<char*>(d.data()), l.len)) throw std::runtime_error(std::string("truncated lump ") + name);
        return d;
    };

    // dplane_t: normal[3], dist, type (20 bytes)
    auto planes = read_lump(LUMP_PLANES, 20, "PLANES");
    m.planes.resize(planes.size() / 20);
    for (size_t i = 0; i < m.planes.size(); ++i) {
        const uint8_t* p = &planes[i * 20];
        m.planes[i].n = {rd<float>(p), rd<float>(p + 4), rd<float>(p + 8)};
        m.planes[i].d = rd<float>(p + 12);
        m.planes[i].type = rd<int32_t>(p + 16);
    }
    // dbrush_t: firstside, numsides, contents (12 bytes)
    auto brushes = read_lump(LUMP_BRUSHES, 12, "BRUSHES");
    m.brushes.resize(brushes.size() / 12);
    for (size_t i = 0; i < m.brushes.size(); ++i) {
        const uint8_t* p = &brushes[i * 12];
        m.brushes[i] = {rd<int32_t>(p), rd<int32_t>(p + 4), rd<uint32_t>(p + 8)};
    }
    // dbrushside_t (L4D2): planenum u16, texinfo s16, dispinfo s16, bevel u8, thin u8 (8 bytes)
    auto sides = read_lump(LUMP_BRUSHSIDES, 8, "BRUSHSIDES");
    m.sides.resize(sides.size() / 8);
    for (size_t i = 0; i < m.sides.size(); ++i) {
        const uint8_t* p = &sides[i * 8];
        m.sides[i].plane = rd<uint16_t>(p);
        m.sides[i].texinfo = rd<int16_t>(p + 2);
        m.sides[i].bevel = p[6] != 0;
        m.sides[i].thin = p[7] != 0;
    }
    // dmodel_t: mins, maxs, origin, headnode, firstface, numfaces (48 bytes)
    auto models = read_lump(LUMP_MODELS, 48, "MODELS");
    m.models.resize(models.size() / 48);
    for (size_t i = 0; i < m.models.size(); ++i) {
        const uint8_t* p = &models[i * 48];
        Model& md = m.models[i];
        md.mins = {rd<float>(p), rd<float>(p + 4), rd<float>(p + 8)};
        md.maxs = {rd<float>(p + 12), rd<float>(p + 16), rd<float>(p + 20)};
        md.origin = {rd<float>(p + 24), rd<float>(p + 28), rd<float>(p + 32)};
        md.head_node = rd<int32_t>(p + 36);
        md.first_face = rd<int32_t>(p + 40);
        md.num_faces = rd<int32_t>(p + 44);
    }
    // dnode_t (32 bytes): planenum, children[2], mins/maxs (short), firstface, numfaces, area, pad
    auto nodes = read_lump(LUMP_NODES, 32, "NODES");
    m.node_children.resize(nodes.size() / 32);
    m.node_plane.resize(nodes.size() / 32);
    for (size_t i = 0; i < m.node_children.size(); ++i) {
        m.node_children[i] = {rd<int32_t>(&nodes[i * 32 + 4]), rd<int32_t>(&nodes[i * 32 + 8])};
        m.node_plane[i] = rd<int32_t>(&nodes[i * 32]);
    }
    // dleaf_t version 1 (32 bytes): contents, cluster, area/flags, mins[3], maxs[3] (short),
    // firstleafface, numleaffaces, firstleafbrush, numleafbrushes (u16), leafWaterDataID, pad
    if (lumps[LUMP_LEAFS].version != 1) throw std::runtime_error("unexpected leaf lump version " + std::to_string(lumps[LUMP_LEAFS].version));
    auto leafs = read_lump(LUMP_LEAFS, 32, "LEAFS");
    const size_t nleafs = leafs.size() / 32;
    m.leaf_first_brush.resize(nleafs);
    m.leaf_num_brushes.resize(nleafs);
    m.leaf_bounds.resize(nleafs);
    m.leaf_cluster.resize(nleafs);
    m.leaf_flags.resize(nleafs);
    m.leaf_contents.resize(nleafs);
    m.leaf_first_face.resize(nleafs);
    m.leaf_num_faces.resize(nleafs);
    for (size_t i = 0; i < nleafs; ++i) {
        m.leaf_cluster[i] = rd<int16_t>(&leafs[i * 32 + 4]);
        m.leaf_contents[i] = rd<int32_t>(&leafs[i * 32]);
        m.leaf_flags[i] = static_cast<uint8_t>(rd<uint16_t>(&leafs[i * 32 + 6]) >> 9);
        m.leaf_first_face[i] = rd<uint16_t>(&leafs[i * 32 + 20]);
        m.leaf_num_faces[i] = rd<uint16_t>(&leafs[i * 32 + 22]);
        m.leaf_first_brush[i] = rd<uint16_t>(&leafs[i * 32 + 24]);
        m.leaf_num_brushes[i] = rd<uint16_t>(&leafs[i * 32 + 26]);
        for (int k = 0; k < 6; ++k) m.leaf_bounds[i][static_cast<size_t>(k)] = rd<int16_t>(&leafs[i * 32 + 8 + static_cast<size_t>(k) * 2]);
    }
    // Leaf ambient lighting: index {u16 count, u16 first} per leaf; samples are
    // CompressedLightCube (6 x ColorRGBExp32) + u8 x, y, z (fraction of the leaf box) + pad (28 bytes).
    {
        const bool hdr = lumps[LUMP_LEAF_AMBIENT_LIGHTING_HDR].len > 0;
        auto idx = read_lump(hdr ? LUMP_LEAF_AMBIENT_INDEX_HDR : LUMP_LEAF_AMBIENT_INDEX, 4, "LEAF_AMBIENT_INDEX");
        auto amb = read_lump(hdr ? LUMP_LEAF_AMBIENT_LIGHTING_HDR : LUMP_LEAF_AMBIENT_LIGHTING, 28, "LEAF_AMBIENT_LIGHTING");
        if (idx.size() / 4 == nleafs) {
            m.leaf_ambient.resize(nleafs);
            for (size_t i = 0; i < nleafs; ++i) m.leaf_ambient[i] = {rd<uint16_t>(&idx[i * 4]), rd<uint16_t>(&idx[i * 4 + 2])};
            m.ambient_samples.resize(amb.size() / 28);
            std::vector<uint32_t> owner(m.ambient_samples.size(), 0xFFFFFFFFu);
            for (size_t i = 0; i < nleafs; ++i)
                for (uint32_t k = 0; k < m.leaf_ambient[i][0]; ++k)
                    if (m.leaf_ambient[i][1] + k < owner.size()) owner[m.leaf_ambient[i][1] + k] = static_cast<uint32_t>(i);
            for (size_t s = 0; s < m.ambient_samples.size(); ++s) {
                const uint8_t* p = &amb[s * 28];
                Map::AmbientSample& a = m.ambient_samples[s];
                for (int c = 0; c < 6; ++c)
                    for (int ch = 0; ch < 3; ++ch)
                        // c * 2^exp, without the lightmaps' /255: with it the cubes come out ~255x below
                        // the props' baked lighting at the same spots (c1m1: 0.0003 vs 0.22).
                        a.cube[c][ch] = static_cast<float>(p[c * 4 + ch] * std::ldexp(1.0, static_cast<int8_t>(p[c * 4 + 3])));
                if (owner[s] != 0xFFFFFFFFu) {
                    const auto& lb = m.leaf_bounds[owner[s]];
                    a.pos = {lb[0] + (lb[3] - lb[0]) * p[24] / 255.0, lb[1] + (lb[4] - lb[1]) * p[25] / 255.0, lb[2] + (lb[5] - lb[2]) * p[26] / 255.0};
                }
            }
        }
    }
    {
        const bool hdr = lumps[LUMP_WORLDLIGHTS_HDR].len > 0;
        const int id = hdr ? LUMP_WORLDLIGHTS_HDR : LUMP_WORLDLIGHTS;
        const size_t sz = lumps[id].version >= 1 ? 100 : 88;
        auto wl = read_lump(id, sz, "WORLDLIGHTS");
        const size_t sh = sz == 100 ? 12 : 0;  // shadow_cast_offset (version 1) after normal
        for (size_t i = 0; i + sz <= wl.size(); i += sz) {
            const uint8_t* p = &wl[i];
            Map::WorldLight w;
            w.origin = {rd<float>(p), rd<float>(p + 4), rd<float>(p + 8)};
            w.intensity = {rd<float>(p + 12), rd<float>(p + 16), rd<float>(p + 20)};
            w.normal = {rd<float>(p + 24), rd<float>(p + 28), rd<float>(p + 32)};
            p += sh;
            w.cluster = rd<int32_t>(p + 36);
            w.type = rd<int32_t>(p + 40);
            w.style = rd<int32_t>(p + 44);
            w.stopdot = rd<float>(p + 48);
            w.stopdot2 = rd<float>(p + 52);
            w.exponent = rd<float>(p + 56);
            w.radius = rd<float>(p + 60);
            w.constant = rd<float>(p + 64);
            w.linear = rd<float>(p + 68);
            w.quadratic = rd<float>(p + 72);
            w.flags = rd<int32_t>(p + 76);
            m.worldlights.push_back(w);
        }
    }
    auto lb = read_lump(LUMP_LEAFBRUSHES, 2, "LEAFBRUSHES");
    m.leafbrushes.resize(lb.size() / 2);
    std::memcpy(m.leafbrushes.data(), lb.data(), lb.size());

    // Materials per texinfo: texinfo(72).texdata -> texdata(32).nameStringTableID -> string table.
    auto sdata = read_lump(LUMP_TEXDATA_STRING_DATA, 0, "TEXDATA_STRING_DATA");
    auto stab = read_lump(LUMP_TEXDATA_STRING_TABLE, 4, "TEXDATA_STRING_TABLE");
    auto texdata = read_lump(LUMP_TEXDATA, 32, "TEXDATA");
    auto texinfo = read_lump(LUMP_TEXINFO, 72, "TEXINFO");
    m.texinfo_material.resize(texinfo.size() / 72);
    for (size_t i = 0; i < m.texinfo_material.size(); ++i) {
        const int td = rd<int32_t>(&texinfo[i * 72 + 68]);
        if (td < 0 || static_cast<size_t>(td) >= texdata.size() / 32) continue;
        const int sid = rd<int32_t>(&texdata[static_cast<size_t>(td) * 32 + 12]);
        if (sid < 0 || static_cast<size_t>(sid) >= stab.size() / 4) continue;
        const int off = rd<int32_t>(&stab[static_cast<size_t>(sid) * 4]);
        if (off < 0 || static_cast<size_t>(off) >= sdata.size()) continue;
        std::string s(reinterpret_cast<const char*>(&sdata[static_cast<size_t>(off)]));
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        m.texinfo_material[i] = s;
    }
    m.texinfo.resize(texinfo.size() / 72);
    for (size_t i = 0; i < m.texinfo.size(); ++i) {
        const uint8_t* p = &texinfo[i * 72];
        TexInfo& t = m.texinfo[i];
        std::memcpy(t.tex, p, 32);
        std::memcpy(t.lm, p + 32, 32);
        t.flags = rd<int32_t>(p + 64);
        t.texdata = rd<int32_t>(p + 68);
    }
    m.texdata.resize(texdata.size() / 32);
    for (size_t i = 0; i < m.texdata.size(); ++i) {
        m.texdata[i].width = rd<int32_t>(&texdata[i * 32 + 16]);
        m.texdata[i].height = rd<int32_t>(&texdata[i * 32 + 20]);
    }
    for (size_t i = 0; i < m.texinfo.size(); ++i) {
        const int td = m.texinfo[i].texdata;
        if (td >= 0 && static_cast<size_t>(td) < m.texdata.size()) m.texdata[static_cast<size_t>(td)].material = m.texinfo_material[i];
    }

    // Geometry for drawing: vertexes (12), edges (2 x u16), surfedges (s32), faces (56).
    auto verts = read_lump(LUMP_VERTEXES, 12, "VERTEXES");
    m.vertexes.resize(verts.size() / 12);
    for (size_t i = 0; i < m.vertexes.size(); ++i)
        m.vertexes[i] = {rd<float>(&verts[i * 12]), rd<float>(&verts[i * 12 + 4]), rd<float>(&verts[i * 12 + 8])};
    auto edges = read_lump(LUMP_EDGES, 4, "EDGES");
    m.edges.resize(edges.size() / 4);
    for (size_t i = 0; i < m.edges.size(); ++i) m.edges[i] = {rd<uint16_t>(&edges[i * 4]), rd<uint16_t>(&edges[i * 4 + 2])};
    auto se = read_lump(LUMP_SURFEDGES, 4, "SURFEDGES");
    m.surfedges.resize(se.size() / 4);
    std::memcpy(m.surfedges.data(), se.data(), se.size());
    m.lighting_hdr = lumps[LUMP_LIGHTING_HDR].len > 0;
    auto faces = read_lump(m.lighting_hdr ? LUMP_FACES_HDR : LUMP_FACES, 56, "FACES");
    if (faces.empty() && m.lighting_hdr) faces = read_lump(LUMP_FACES, 56, "FACES");
    m.faces.resize(faces.size() / 56);
    for (size_t i = 0; i < m.faces.size(); ++i) {
        const uint8_t* p = &faces[i * 56];
        Face& fc = m.faces[i];
        fc.plane = rd<uint16_t>(p);
        fc.side = p[2];
        fc.first_edge = rd<int32_t>(p + 4);
        fc.num_edges = rd<int16_t>(p + 8);
        fc.texinfo = rd<int16_t>(p + 10);
        fc.dispinfo = rd<int16_t>(p + 12);
        std::memcpy(fc.styles, p + 16, 4);
        fc.light_ofs = rd<int32_t>(p + 20);
        fc.lm_mins[0] = rd<int32_t>(p + 28);
        fc.lm_mins[1] = rd<int32_t>(p + 32);
        fc.lm_size[0] = rd<int32_t>(p + 36);
        fc.lm_size[1] = rd<int32_t>(p + 40);
        fc.orig_face = rd<int32_t>(p + 44);
    }
    auto fids = read_lump(LUMP_FACEIDS, 2, "FACEIDS");
    if (fids.size() / 2 == m.faces.size())
        for (size_t i = 0; i < m.faces.size(); ++i) m.faces[i].hammer_face = rd<uint16_t>(&fids[i * 2]);
    m.lighting = read_lump(m.lighting_hdr ? LUMP_LIGHTING_HDR : LUMP_LIGHTING, 0, "LIGHTING");
    m.pakfile = read_lump(LUMP_PAKFILE, 0, "PAKFILE");
    // Static props: game lump directory {count, {id, flags u16, version u16, fileofs, filelen}}
    // with absolute file offsets. sprp: dictionary (count, 128-byte names), leaf list (count,
    // u16), props (count, fixed-size records: origin, angles, u16 prop type, ..., int skin at 32).
    {
        auto gl = read_lump(LUMP_GAME_LUMP, 0, "GAME_LUMP");
        if (gl.size() >= 4) {
            const int32_t n = rd<int32_t>(gl.data());
            for (int32_t i = 0; i >= 0 && i < n && static_cast<size_t>(4 + (i + 1) * 16) <= gl.size(); ++i) {
                const uint8_t* e = &gl[4 + static_cast<size_t>(i) * 16];
                if (std::memcmp(e, "prps", 4) != 0) continue;  // "sprp" stored as a little-endian int
                const int version = rd<uint16_t>(e + 6), ofs = rd<int32_t>(e + 8), len = rd<int32_t>(e + 12);
                if (ofs < 0 || len < 12) break;
                std::vector<uint8_t> d(static_cast<size_t>(len));
                f.seekg(ofs);
                if (!f.read(reinterpret_cast<char*>(d.data()), len)) break;
                size_t p = 0;
                auto take32 = [&]() { int32_t v = p + 4 <= d.size() ? rd<int32_t>(&d[p]) : -1; p += 4; return v; };
                const int32_t ndict = take32();
                if (ndict < 0 || p + static_cast<size_t>(ndict) * 128 > d.size()) break;
                std::vector<std::string> names;
                for (int32_t k = 0; k < ndict; ++k, p += 128) {
                    std::string s(reinterpret_cast<const char*>(&d[p]), strnlen(reinterpret_cast<const char*>(&d[p]), 128));
                    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    names.push_back(s);
                }
                const int32_t nleaf = take32();
                if (nleaf < 0 || p + static_cast<size_t>(nleaf) * 2 > d.size()) break;
                m.static_prop_leaves.resize(static_cast<size_t>(nleaf));
                for (int32_t k = 0; k < nleaf; ++k) m.static_prop_leaves[static_cast<size_t>(k)] = rd<uint16_t>(&d[p + static_cast<size_t>(k) * 2]);
                p += static_cast<size_t>(nleaf) * 2;
                const int32_t nprops = take32();
                if (nprops <= 0 || p > d.size()) break;
                const size_t rec = (d.size() - p) / static_cast<size_t>(nprops);
                if (rec < 36 || p + rec * static_cast<size_t>(nprops) > d.size()) break;
                m.static_prop_version = version;
                for (int32_t k = 0; k < nprops; ++k) {
                    const uint8_t* r = &d[p + static_cast<size_t>(k) * rec];
                    Map::StaticProp sp;
                    sp.origin = {rd<float>(r), rd<float>(r + 4), rd<float>(r + 8)};
                    sp.angles = {rd<float>(r + 12), rd<float>(r + 16), rd<float>(r + 20)};
                    const uint16_t type = rd<uint16_t>(r + 24);
                    if (type < names.size()) sp.model = names[type];
                    sp.first_leaf = rd<uint16_t>(r + 26);  // [SDK] StaticPropLump_t: FirstLeaf, LeafCount
                    sp.leaf_count = rd<uint16_t>(r + 28);
                    sp.solid = r[30];
                    sp.flags = r[31];
                    sp.skin = rd<int32_t>(r + 32);
                    sp.fade_min = rd<float>(r + 36);
                    sp.fade_max = rd<float>(r + 40);
                    sp.lighting_origin = {rd<float>(r + 44), rd<float>(r + 48), rd<float>(r + 52)};
                    if (version >= 5 && rec >= 60) sp.fade_scale = rd<float>(r + 56);
                    if (version >= 8 && rec >= 64) {  // v8+: min/max CPU and GPU level (u8 each)
                        sp.min_cpu = r[60];
                        sp.max_cpu = r[61];
                        sp.min_gpu = r[62];
                        sp.max_gpu = r[63];
                    }
                    if (version >= 7 && rec >= 68) sp.diffuse = rd<uint32_t>(r + 64);
                    m.static_props.push_back(sp);
                }
            }
        }
    }
    {
        auto lf = read_lump(LUMP_LEAFFACES, 2, "LEAFFACES");
        m.leaffaces.resize(lf.size() / 2);
        if (!lf.empty()) std::memcpy(m.leaffaces.data(), lf.data(), m.leaffaces.size() * 2);
        m.visibility = read_lump(LUMP_VISIBILITY, 0, "VISIBILITY");
    }
    auto dinfo = read_lump(LUMP_DISPINFO, 176, "DISPINFO");
    m.disp_start.resize(dinfo.size() / 176);
    m.disps.resize(dinfo.size() / 176);
    // ddispinfo_t: startPosition (0), DispVertStart (12), DispTriStart (16), power (20),
    // minTess (24), smoothingAngle (28), contents (32), MapFace u16 (36), then neighbours.
    for (size_t i = 0; i < m.disps.size(); ++i) {
        const uint8_t* p = &dinfo[i * 176];
        Map::DispInfo& d = m.disps[i];
        d.start = {rd<float>(p), rd<float>(p + 4), rd<float>(p + 8)};
        d.vert_start = rd<int32_t>(p + 12);
        d.tri_start = rd<int32_t>(p + 16);
        d.power = rd<int32_t>(p + 20);
        const uint32_t min_tess = rd<uint32_t>(p + 24);
        d.flags = (min_tess & 0x80000000u) ? static_cast<int>(min_tess & 0x7FFFFFFFu) : 0;
        d.contents = rd<uint32_t>(p + 32);
        d.map_face = rd<uint16_t>(p + 36);
        m.disp_start[i] = d.start;
    }
    auto dverts = read_lump(LUMP_DISP_VERTS, 20, "DISP_VERTS");
    m.disp_verts.resize(dverts.size() / 20);
    for (size_t i = 0; i < m.disp_verts.size(); ++i) {
        const uint8_t* p = &dverts[i * 20];
        m.disp_verts[i] = {{rd<float>(p), rd<float>(p + 4), rd<float>(p + 8)}, rd<float>(p + 12), rd<float>(p + 16)};
    }
    auto dtris = read_lump(LUMP_DISP_TRIS, 2, "DISP_TRIS");
    m.disp_tris.resize(dtris.size() / 2);
    if (!dtris.empty()) std::memcpy(m.disp_tris.data(), dtris.data(), dtris.size());
    for (const Map::DispInfo& d : m.disps) {
        const int g = d.grid();
        if (d.power < 2 || d.power > 4 || d.vert_start < 0 || static_cast<size_t>(d.vert_start) + static_cast<size_t>(g * g) > m.disp_verts.size() ||
            d.map_face < 0 || static_cast<size_t>(d.map_face) >= m.faces.size())
            throw std::runtime_error("dispinfo out of range");
    }
    for (const Face& fc : m.faces) {
        if (fc.first_edge < 0 || fc.num_edges < 3 || static_cast<size_t>(fc.first_edge) + static_cast<size_t>(fc.num_edges) > m.surfedges.size())
            throw std::runtime_error("face edges out of range");
        if (fc.plane >= m.planes.size() || fc.texinfo >= static_cast<int>(m.texinfo.size())) throw std::runtime_error("face plane/texinfo out of range");
    }
    for (int32_t e : m.surfedges)
        if (static_cast<size_t>(e < 0 ? -static_cast<int64_t>(e) : e) >= m.edges.size()) throw std::runtime_error("surfedge out of range");
    for (const auto& e : m.edges)
        if (e[0] >= m.vertexes.size() || e[1] >= m.vertexes.size()) throw std::runtime_error("edge vertex out of range");

    auto ent = read_lump(LUMP_ENTITIES, 0, "ENTITIES");
    m.entities.assign(ent.begin(), ent.end());

    // Cross-reference validation.
    for (const Brush& b : m.brushes)
        if (b.first_side < 0 || b.num_sides < 0 || static_cast<size_t>(b.first_side + b.num_sides) > m.sides.size())
            throw std::runtime_error("brush sides out of range");
    for (const BrushSide& s : m.sides)
        if (s.plane >= m.planes.size()) throw std::runtime_error("brush side plane out of range");
    for (size_t i = 0; i < nleafs; ++i)
        if (static_cast<size_t>(m.leaf_first_brush[i]) + m.leaf_num_brushes[i] > m.leafbrushes.size())
            throw std::runtime_error("leaf brushes out of range");
    for (uint16_t b : m.leafbrushes)
        if (b >= m.brushes.size()) throw std::runtime_error("leafbrush index out of range");
    return m;
}

std::vector<int> Map::world_brushes() const { return model_brushes(0); }

std::vector<int> Map::model_brushes(int model) const {
    std::vector<char> seen(brushes.size(), 0);
    if (model < 0 || static_cast<size_t>(model) >= models.size()) return {};
    std::vector<int> stack = {models[static_cast<size_t>(model)].head_node};
    std::vector<char> node_seen(node_children.size(), 0);
    while (!stack.empty()) {
        const int n = stack.back();
        stack.pop_back();
        if (n < 0) {
            const size_t leaf = static_cast<size_t>(-n - 1);
            if (leaf >= leaf_first_brush.size()) continue;
            for (int k = 0; k < leaf_num_brushes[leaf]; ++k) seen[leafbrushes[leaf_first_brush[leaf] + static_cast<size_t>(k)]] = 1;
            continue;
        }
        if (static_cast<size_t>(n) >= node_children.size() || node_seen[static_cast<size_t>(n)]) continue;
        node_seen[static_cast<size_t>(n)] = 1;
        stack.push_back(node_children[static_cast<size_t>(n)][0]);
        stack.push_back(node_children[static_cast<size_t>(n)][1]);
    }
    std::vector<int> out;
    for (size_t i = 0; i < seen.size(); ++i)
        if (seen[i]) out.push_back(static_cast<int>(i));
    return out;
}

int find_leaf(const Map& m, const vmf::Vec3& p) {
    if (m.models.empty()) return -1;
    int node = m.models[0].head_node;
    for (int guard = 0; guard < 100000 && node >= 0; ++guard) {
        if (static_cast<size_t>(node) >= m.node_children.size()) return -1;
        const int pi = m.node_plane[static_cast<size_t>(node)];
        if (pi < 0 || static_cast<size_t>(pi) >= m.planes.size()) return -1;
        const Plane& pl = m.planes[static_cast<size_t>(pi)];
        const double d = pl.n.x * p.x + pl.n.y * p.y + pl.n.z * p.z - pl.d;
        node = m.node_children[static_cast<size_t>(node)][d >= 0 ? 0 : 1];
    }
    return node < 0 ? -node - 1 : -1;
}

namespace {
// Walks the segment [t0, t1] of a->b front to back; returns the first t in a matching leaf.
double line_hit_r(const Map& m, int node, const vmf::Vec3& a, const vmf::Vec3& d, double t0, double t1, uint32_t mask, int depth) {
    if (depth > 4096) return 1.0;
    if (node < 0) {
        const size_t l = static_cast<size_t>(-node - 1);
        return (l < m.leaf_contents.size() && (static_cast<uint32_t>(m.leaf_contents[l]) & mask)) ? t0 : 1.0;
    }
    if (static_cast<size_t>(node) >= m.node_children.size()) return 1.0;
    const Plane& pl = m.planes[static_cast<size_t>(m.node_plane[static_cast<size_t>(node)])];
    const double s0 = pl.n.x * (a.x + d.x * t0) + pl.n.y * (a.y + d.y * t0) + pl.n.z * (a.z + d.z * t0) - pl.d;
    const double s1 = pl.n.x * (a.x + d.x * t1) + pl.n.y * (a.y + d.y * t1) + pl.n.z * (a.z + d.z * t1) - pl.d;
    const auto& ch = m.node_children[static_cast<size_t>(node)];
    if (s0 >= 0 && s1 >= 0) return line_hit_r(m, ch[0], a, d, t0, t1, mask, depth + 1);
    if (s0 < 0 && s1 < 0) return line_hit_r(m, ch[1], a, d, t0, t1, mask, depth + 1);
    const double tm = t0 + (t1 - t0) * (s0 / (s0 - s1));
    const size_t near = s0 >= 0 ? 0 : 1;
    const double h = line_hit_r(m, ch[near], a, d, t0, tm, mask, depth + 1);
    if (h < 1.0) return h;
    return line_hit_r(m, ch[1 - near], a, d, tm, t1, mask, depth + 1);
}
}  // namespace

double line_hit(const Map& m, const vmf::Vec3& a, const vmf::Vec3& b, uint32_t mask) {
    if (m.models.empty()) return 1.0;
    const vmf::Vec3 d{b.x - a.x, b.y - a.y, b.z - a.z};
    return line_hit_r(m, m.models[0].head_node, a, d, 0.0, 1.0, mask, 0);
}

bool sees_sky(const Map& m, const vmf::Vec3& p, const vmf::Vec3& dir) {
    const double far = 32768;
    const vmf::Vec3 e{p.x + dir.x * far, p.y + dir.y * far, p.z + dir.z * far};
    const double h = line_hit(m, p, e, 0x1);
    if (h >= 1.0) return false;
    const double t = h * far + 1.0;  // just inside the solid
    const vmf::Vec3 q{p.x + dir.x * t, p.y + dir.y * t, p.z + dir.z * t};
    const int leaf = find_leaf(m, q);
    if (leaf < 0 || static_cast<size_t>(leaf) >= m.leaf_first_brush.size()) return false;
    for (uint32_t k = 0; k < m.leaf_num_brushes[static_cast<size_t>(leaf)]; ++k) {
        const size_t lb = m.leaf_first_brush[static_cast<size_t>(leaf)] + k;
        if (lb >= m.leafbrushes.size()) break;
        const Brush& b = m.brushes[m.leafbrushes[lb]];
        bool inside = true, sky = false;
        for (int s = 0; s < b.num_sides && inside; ++s) {
            const BrushSide& sd = m.sides[static_cast<size_t>(b.first_side + s)];
            const Plane& pl = m.planes[sd.plane];
            if (pl.n.x * q.x + pl.n.y * q.y + pl.n.z * q.z - pl.d > 0.5) inside = false;
            if (sd.texinfo >= 0 && static_cast<size_t>(sd.texinfo) < m.texinfo.size() && (m.texinfo[static_cast<size_t>(sd.texinfo)].flags & (SURF_SKY | SURF_SKY2D)))
                sky = true;
        }
        if (inside && sky) return true;
    }
    return false;
}

std::vector<int> leaves_in_box(const Map& m, const vmf::Bounds& b) {
    std::vector<int> out;
    if (m.models.empty()) return out;
    std::vector<int> stack = {m.models[0].head_node};
    while (!stack.empty()) {
        const int node = stack.back();
        stack.pop_back();
        if (node < 0) {
            out.push_back(-node - 1);
            continue;
        }
        if (static_cast<size_t>(node) >= m.node_children.size()) continue;
        const int pi = m.node_plane[static_cast<size_t>(node)];
        if (pi < 0 || static_cast<size_t>(pi) >= m.planes.size()) continue;
        const Plane& pl = m.planes[static_cast<size_t>(pi)];
        // Box extent along the plane normal.
        const vmf::Vec3 c = (b.lo + b.hi) * 0.5, h = (b.hi - b.lo) * 0.5;
        const double dist = pl.n.x * c.x + pl.n.y * c.y + pl.n.z * c.z - pl.d;
        const double r = std::fabs(pl.n.x) * h.x + std::fabs(pl.n.y) * h.y + std::fabs(pl.n.z) * h.z;
        const auto& ch = m.node_children[static_cast<size_t>(node)];
        if (dist >= -r) stack.push_back(ch[0]);
        if (dist < r) stack.push_back(ch[1]);
    }
    return out;
}

std::vector<uint16_t> leaf_clusters(const Map& m, const std::vector<int>& leaves) {
    std::vector<uint16_t> out;
    for (int l : leaves)
        if (l >= 0 && static_cast<size_t>(l) < m.leaf_cluster.size() && m.leaf_cluster[static_cast<size_t>(l)] >= 0)
            out.push_back(static_cast<uint16_t>(m.leaf_cluster[static_cast<size_t>(l)]));
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

int cluster_count(const Map& m) {
    if (m.visibility.size() < 4) return 0;
    const int32_t n = rd<int32_t>(m.visibility.data());
    return n > 0 && 4 + static_cast<size_t>(n) * 8 <= m.visibility.size() ? n : 0;
}

bool pvs_row(const Map& m, int c, std::vector<uint8_t>& out) {
    const int n = cluster_count(m);
    if (c < 0 || c >= n) return false;
    out.assign(static_cast<size_t>(n), 0);
    size_t p = static_cast<size_t>(rd<int32_t>(&m.visibility[4 + static_cast<size_t>(c) * 8]));
    int k = 0;
    while (k < n && p < m.visibility.size()) {
        const uint8_t b = m.visibility[p++];
        if (b == 0) {
            if (p >= m.visibility.size()) break;
            k += 8 * m.visibility[p++];
            continue;
        }
        for (int bit = 0; bit < 8 && k < n; ++bit, ++k)
            if (b & (1u << bit)) out[static_cast<size_t>(k)] = 1;
    }
    return true;
}

std::vector<std::vector<uint16_t>> face_clusters(const Map& m) {
    std::vector<std::vector<uint16_t>> out(m.faces.size());
    for (size_t l = 0; l < m.leaf_cluster.size(); ++l) {
        const int c = m.leaf_cluster[l];
        if (c < 0) continue;
        for (uint32_t k = 0; k < m.leaf_num_faces[l]; ++k) {
            const size_t i = static_cast<size_t>(m.leaf_first_face[l]) + k;
            if (i >= m.leaffaces.size() || m.leaffaces[i] >= out.size()) continue;
            std::vector<uint16_t>& v = out[m.leaffaces[i]];
            if (std::find(v.begin(), v.end(), static_cast<uint16_t>(c)) == v.end()) v.push_back(static_cast<uint16_t>(c));
        }
    }
    for (auto& v : out) std::sort(v.begin(), v.end());
    return out;
}

bool ambient_cube(const Map& m, const vmf::Vec3& p, float cube[6][3]) {
    const int leaf = find_leaf(m, p);
    if (leaf < 0 || static_cast<size_t>(leaf) >= m.leaf_ambient.size()) return false;
    const auto& ia = m.leaf_ambient[static_cast<size_t>(leaf)];
    // All the leaf's samples, weighted by inverse squared distance [Ours].
    double acc[6][3] = {}, wsum = 0;
    for (uint32_t k = 0; k < ia[0]; ++k) {
        if (ia[1] + k >= m.ambient_samples.size()) break;
        const Map::AmbientSample& a = m.ambient_samples[ia[1] + k];
        const double d = (a.pos.x - p.x) * (a.pos.x - p.x) + (a.pos.y - p.y) * (a.pos.y - p.y) + (a.pos.z - p.z) * (a.pos.z - p.z);
        const double w = 1.0 / (d + 1.0);
        for (int f = 0; f < 6; ++f)
            for (int ch = 0; ch < 3; ++ch) acc[f][ch] += w * a.cube[f][ch];
        wsum += w;
    }
    if (wsum <= 0) return false;
    for (int f = 0; f < 6; ++f)
        for (int ch = 0; ch < 3; ++ch) cube[f][ch] = static_cast<float>(acc[f][ch] / wsum);
    return true;
}

std::vector<vmf::Vec3> face_polygon(const Map& m, const Face& f) {
    std::vector<vmf::Vec3> out;
    out.reserve(static_cast<size_t>(f.num_edges));
    for (int i = 0; i < f.num_edges; ++i) {
        const int32_t e = m.surfedges[static_cast<size_t>(f.first_edge + i)];
        out.push_back(m.vertexes[e >= 0 ? m.edges[static_cast<size_t>(e)][0] : m.edges[static_cast<size_t>(-e)][1]]);
    }
    return out;
}

std::string side_material(const Map& m, const BrushSide& s) {
    if (s.texinfo < 0 || static_cast<size_t>(s.texinfo) >= m.texinfo_material.size()) return "";
    return m.texinfo_material[static_cast<size_t>(s.texinfo)];
}


std::vector<vmf::Entity> parse_entities(std::string_view t) {
    std::vector<vmf::Entity> out;
    size_t i = 0;
    auto skip_ws = [&]() {
        while (i < t.size() && (std::isspace(static_cast<unsigned char>(t[i])) || t[i] == '\0')) ++i;
    };
    auto quoted = [&](std::string* s) {
        skip_ws();
        if (i >= t.size() || t[i] != '"') return false;
        const size_t end = t.find('"', i + 1);
        if (end == std::string_view::npos) return false;
        s->assign(t.substr(i + 1, end - i - 1));
        i = end + 1;
        return true;
    };
    for (;;) {
        skip_ws();
        if (i >= t.size() || t[i] != '{') break;
        ++i;
        vmf::Entity e;
        for (;;) {
            skip_ws();
            if (i >= t.size()) return out;
            if (t[i] == '}') {
                ++i;
                break;
            }
            std::string k, v;
            if (!quoted(&k) || !quoted(&v)) return out;
            if (kv::iequals(k, "classname")) e.classname = v;
            else if (kv::iequals(k, "hammerid")) e.id = std::atoll(v.c_str());
            else if (kv::iequals(k, "origin")) {
                vmf::Vec3 o;
                if (vmf::parse_vec3(v, o)) e.origin = o;
            }
            e.keys.push_back({std::move(k), std::move(v)});
        }
        out.push_back(std::move(e));
    }
    return out;
}

vmf::Map entity_map(const Map& m) {
    vmf::Map out;
    size_t ent_index = 0;
    for (vmf::Entity& e : parse_entities(m.entities)) {
        // Task 24: the entity's position in the lump, the index the Vita runtime uses.
        e.keys.push_back({"_ent_index", std::to_string(ent_index++)});
        if (e.classname == "worldspawn") {
            out.world_keys = std::move(e.keys);
            continue;
        }
        // Brush entities name their compiled model "*N"; vbsp stores its box relative to the
        // entity's origin.
        const std::string_view model = e.get("model");
        if (model.size() > 1 && model[0] == '*') {
            const int mi = std::atoi(std::string(model.substr(1)).c_str());
            if (mi > 0 && static_cast<size_t>(mi) < m.models.size()) {
                const Model& md = m.models[static_cast<size_t>(mi)];
                const vmf::Vec3 o = e.origin.value_or(vmf::Vec3{});
                e.model_bounds = std::array<vmf::Vec3, 2>{md.mins + o, md.maxs + o};
            }
        }
        out.entities.push_back(std::move(e));
    }
    auto num = [](double v) {
        char b[32];
        std::snprintf(b, sizeof b, "%.9g", v);  // float precision: hull and plane maths depend on it
        return std::string(b);
    };
    auto vec = [&](const vmf::Vec3& v) { return num(v.x) + " " + num(v.y) + " " + num(v.z); };
    for (size_t spi = 0; spi < m.static_props.size(); ++spi) {
        const Map::StaticProp& sp = m.static_props[spi];
        // [Bin] engine CStaticProp::Init: the alpha property gets SetFade(scale, 0, 0), then
        // SetFade(scale, lump min, lump max) only when STATIC_PROP_FLAG_FADES (1) is set and
        // STATIC_PROP_SCREEN_SPACE_FADE (0x20) is not (that one only warns "obsolete"). The keys
        // below are those SetFade arguments.
        const bool fades = (sp.flags & 0x01) && !(sp.flags & 0x20);
        vmf::Entity e;
        e.classname = "prop_static";
        e.origin = sp.origin;
        e.keys = {{"classname", "prop_static"},
                  {"origin", vec(sp.origin)},
                  {"angles", vec(sp.angles)},
                  {"model", sp.model},
                  {"skin", std::to_string(sp.skin)},
                  {"solid", std::to_string(sp.solid)},
                  {"fademindist", num(fades ? sp.fade_min : 0.f)},
                  {"fademaxdist", num(fades ? sp.fade_max : 0.f)},
                  {"fadescale", num(sp.fade_scale)},
                  {"disableshadows", (sp.flags & 0x10) ? "1" : "0"},  // STATIC_PROP_NO_SHADOW
                  {"mincpulevel", std::to_string(sp.min_cpu)},
                  {"maxcpulevel", std::to_string(sp.max_cpu)},
                  {"mingpulevel", std::to_string(sp.min_gpu)},
                  {"maxgpulevel", std::to_string(sp.max_gpu)},
                  {"rendercolor", std::to_string(sp.diffuse & 0xFF) + " " + std::to_string((sp.diffuse >> 8) & 0xFF) + " " +
                                      std::to_string((sp.diffuse >> 16) & 0xFF)},
                  // [Bin] CStaticProp::Init: SetAlphaModulation(diffuse alpha), render mode 2.
                  {"renderamt", std::to_string((sp.diffuse >> 24) & 0xFF)},
                  {"_sprp_index", std::to_string(spi)}};
        out.entities.push_back(std::move(e));
    }
    return out;
}

}  // namespace bsp

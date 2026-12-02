#include "bsp.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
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

Map load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + path);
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
    auto read_lump = [&](int i, size_t elem, const char* name) {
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
    for (size_t i = 0; i < m.node_children.size(); ++i)
        m.node_children[i] = {rd<int32_t>(&nodes[i * 32 + 4]), rd<int32_t>(&nodes[i * 32 + 8])};
    // dleaf_t version 1 (32 bytes): contents, cluster, area/flags, mins[3], maxs[3] (short),
    // firstleafface, numleaffaces, firstleafbrush, numleafbrushes (u16), leafWaterDataID, pad
    if (lumps[LUMP_LEAFS].version != 1) throw std::runtime_error("unexpected leaf lump version " + std::to_string(lumps[LUMP_LEAFS].version));
    auto leafs = read_lump(LUMP_LEAFS, 32, "LEAFS");
    const size_t nleafs = leafs.size() / 32;
    m.leaf_first_brush.resize(nleafs);
    m.leaf_num_brushes.resize(nleafs);
    for (size_t i = 0; i < nleafs; ++i) {
        m.leaf_first_brush[i] = rd<uint16_t>(&leafs[i * 32 + 24]);
        m.leaf_num_brushes[i] = rd<uint16_t>(&leafs[i * 32 + 26]);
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
    auto dinfo = read_lump(LUMP_DISPINFO, 176, "DISPINFO");
    m.disp_start.resize(dinfo.size() / 176);
    for (size_t i = 0; i < m.disp_start.size(); ++i)
        m.disp_start[i] = {rd<float>(&dinfo[i * 176]), rd<float>(&dinfo[i * 176 + 4]), rd<float>(&dinfo[i * 176 + 8])};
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

std::vector<int> Map::world_brushes() const {
    std::vector<char> seen(brushes.size(), 0);
    if (models.empty()) return {};
    std::vector<int> stack = {models[0].head_node};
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

}  // namespace bsp

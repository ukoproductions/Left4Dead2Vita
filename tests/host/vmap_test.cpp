// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// .vmap / .vtex writer + reader round-trip tests (fixture and synthetic data; real-install
// checks live in vmf_realdata_test).
#include <algorithm>
#include <cstring>
#include <set>
#include <tuple>

#include "mesh.h"
#include "synth.h"
#include "test.h"
#include "vmap_reader.h"
#include "vlgt_format.h"
#include "vmap_writer.h"
#include "vmf.h"

#ifndef TEST_DATA_DIR
#error "TEST_DATA_DIR must be defined"
#endif

using namespace vmapfmt;

namespace {

struct Tri {
    float v[3][5];  // pos xyz + uv
    bool operator<(const Tri& o) const { return std::memcmp(v, o.v, sizeof v) < 0; }
    bool operator==(const Tri& o) const { return std::memcmp(v, o.v, sizeof v) == 0; }
};

// Rotate so the lexicographically smallest corner is first (keeps winding, removes the
// arbitrary starting corner).
Tri canon(Tri t) {
    int best = 0;
    for (int i = 1; i < 3; ++i)
        if (std::memcmp(t.v[i], t.v[best], sizeof t.v[0]) < 0) best = i;
    Tri r;
    for (int i = 0; i < 3; ++i) std::memcpy(r.v[i], t.v[(best + i) % 3], sizeof r.v[0]);
    return r;
}

std::vector<Tri> mesh_tris(const mesh::Mesh& m) {
    std::vector<Tri> out;
    for (const mesh::Face& f : m.faces)
        for (size_t c = 1; c + 1 < f.idx.size(); ++c) {
            Tri t;
            const size_t k[3] = {0, c, c + 1};
            for (int i = 0; i < 3; ++i) {
                const vmf::Vec3& p = m.verts[f.idx[k[i]]];
                t.v[i][0] = static_cast<float>(p.x);
                t.v[i][1] = static_cast<float>(p.y);
                t.v[i][2] = static_cast<float>(p.z);
                t.v[i][3] = f.uv[k[i]][0];
                t.v[i][4] = f.uv[k[i]][1];
            }
            out.push_back(canon(t));
        }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<Tri> file_tris(const VmapView& v) {
    std::vector<Tri> out;
    for (uint32_t c = 0; c < v.header->chunks.count; ++c) {
        const Chunk& ch = v.chunks[c];
        for (uint32_t d = 0; d < ch.draw_count; ++d) {
            const Draw& dr = v.draws[ch.first_draw + d];
            for (uint32_t i = 0; i < dr.index_count; i += 3) {
                Tri t;
                for (int k = 0; k < 3; ++k) {
                    const Vertex& vx = v.vertices[ch.first_vertex + v.indices[dr.first_index + i + k]];
                    std::memcpy(t.v[k], vx.pos, sizeof vx.pos);
                    std::memcpy(t.v[k] + 3, vx.uv, sizeof vx.uv);
                }
                out.push_back(canon(t));
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

struct Built {
    vmf::Map map;
    mesh::Mesh mesh;
    std::vector<uint8_t> bytes;
    vmapw::Stats stats;
};

Built build_fixture(double chunk = 512, bool with_sky = false, const vmapfmt::Fog* fog = nullptr) {
    Built b;
    b.map = vmf::load_file(std::string(TEST_DATA_DIR) + "/cube.vmf");
    mesh::BuildStats bs;
    b.mesh = mesh::build(b.map, {}, bs);
    mesh::compute_uvs(b.mesh, {});
    vmapw::Input in;
    in.mesh = &b.mesh;
    in.map = &b.map;
    in.source_name = "cube";
    if (with_sky)
        for (const char* f : {"rt", "lf", "bk", "ft", "up", "dn"}) in.sky.push_back({std::string("skybox/test") + f, 512, 256});
    if (fog) in.fog = *fog;
    vmapw::Options o;
    o.chunk_size = chunk;
    std::string err;
    CHECK(vmapw::build_vmap(in, o, b.bytes, &b.stats, &err));
    return b;
}

// Aligned copy for the reader (std::vector<uint8_t> data is malloc-aligned, but be explicit).
std::vector<uint32_t> aligned(const std::vector<uint8_t>& b) {
    std::vector<uint32_t> a((b.size() + 3) / 4, 0);
    std::memcpy(a.data(), b.data(), b.size());
    return a;
}

}  // namespace

TEST(fixture_roundtrip_geometry) {
    Built b = build_fixture();
    std::vector<uint32_t> a = aligned(b.bytes);
    VmapView v;
    const char* err = nullptr;
    CHECK(parse_vmap(a.data(), b.bytes.size(), &v, &err));
    if (err) std::printf("  %s\n", err);
    const VmapHeader& h = *v.header;
    CHECK_EQ(h.file_size, uint32_t(b.bytes.size()));
    CHECK_EQ(h.file_size % kSectionAlign, uint32_t(0));
    CHECK_EQ(h.materials.count, uint32_t(2));
    CHECK_EQ(h.textures.count, uint32_t(0));  // no library
    CHECK_EQ(h.sky_texture, kNone);
    CHECK_EQ(std::string(v.str(h.source_name)), std::string("cube"));
    CHECK_EQ(h.indices.count, uint32_t((5 * 2 + 32) * 3));  // 5 cube quads + 32 displacement triangles
    CHECK(mesh_tris(b.mesh) == file_tris(v));       // exact positions + UVs, winding preserved
    // Vertices are shared only when position, UV and normal match: 5 cube quads x 4 corners
    // (distinct face normals) + the 5x5 displacement grid (one smooth normal per grid point).
    CHECK_EQ(h.vertices.count, uint32_t(20 + 25));
    // Displacement vertices carry the blend factor in normal[3]: the centre has alpha 255.
    int max_blend = 0;
    for (uint32_t i = 0; i < h.vertices.count; ++i) max_blend = std::max(max_blend, int(v.vertices[i].normal[3]));
    CHECK_EQ(max_blend, 127);
    for (uint32_t i = 0; i < h.materials.count; ++i) CHECK(v.materials[i].flags & MAT_NO_TEXTURE);
    // Bounds cover the cube and the displacement brush.
    CHECK_NEAR(h.bounds_max[0], 576.0f, 1e-3f);
    CHECK_NEAR(h.bounds_min[2], 0.0f, 1e-3f);
    // Normals: the cube top face points +Z.
    bool saw_up = false;
    for (uint32_t i = 0; i < h.vertices.count; ++i)
        if (v.vertices[i].normal[2] == 127 && v.vertices[i].pos[2] == 128.0f) saw_up = true;
    CHECK(saw_up);
}

TEST(fixture_collision_and_spawn) {
    Built b = build_fixture();
    std::vector<uint32_t> a = aligned(b.bytes);
    VmapView v;
    CHECK(parse_vmap(a.data(), b.bytes.size(), &v, nullptr));
    const VmapHeader& h = *v.header;
    // cube + displacement brush; the unbounded func_detail is rejected.
    // cube + displacement brush + 32 displacement-triangle prisms (milestone 9)
    CHECK_EQ(h.coll_brushes.count, uint32_t(2 + 32));
    CHECK_EQ(b.stats.coll_disp_tris, size_t(32));
    CHECK_EQ(b.stats.coll_skipped, size_t(1));
    CHECK_EQ(h.coll_planes.count, uint32_t(12 + 32 * 11));  // prism: top, bottom, 3 edges, 6 axial bevels
    const CollisionBrush& cube = v.coll_brushes[0];
    CHECK_EQ(cube.contents, uint32_t(CONTENTS_SOLID));
    CHECK_NEAR(cube.bounds_max[2], 128.0f, 1e-4f);
    // Centre of the cube is inside every plane, a point above it is outside one.
    auto inside = [&](const CollisionBrush& br, float x, float y, float z) {
        for (uint32_t i = 0; i < br.plane_count; ++i) {
            const Plane& p = v.coll_planes[br.first_plane + i];
            if (p.n[0] * x + p.n[1] * y + p.n[2] * z - p.d > 0) return false;
        }
        return true;
    };
    CHECK(inside(cube, 64, 64, 64));
    CHECK(!inside(cube, 64, 64, 129));
    for (uint32_t i = 0; i < h.coll_planes.count; ++i) {
        const Plane& p = v.coll_planes[i];
        CHECK_NEAR(p.n[0] * p.n[0] + p.n[1] * p.n[1] + p.n[2] * p.n[2], 1.0f, 1e-5f);
    }
    // Spawn: info_player_start at (2000,2000,2000) + 64 eye height.
    CHECK_NEAR(h.spawn_origin[2], 2064.0f, 1e-3f);
}

TEST(brush_contents_rules) {
    auto solid = [](std::initializer_list<const char*> mats) {
        vmf::Solid s;
        for (const char* m : mats) { vmf::Side sd; sd.material = m; s.sides.push_back(sd); }
        return vmapw::brush_contents(s);
    };
    CHECK_EQ(solid({"tools/toolsnodraw", "dev/x", "dev/x", "dev/x"}), uint32_t(CONTENTS_SOLID));
    CHECK_EQ(solid({"TOOLS/TOOLSCLIP", "tools/toolsclip", "tools/toolsclip", "tools/toolsclip"}), uint32_t(CONTENTS_SOLID));
    CHECK_EQ(solid({"tools/toolsplayerclip", "tools/toolsplayerclip", "tools/toolsplayerclip", "tools/toolsplayerclip"}),
             uint32_t(CONTENTS_PLAYERCLIP));
    CHECK_EQ(solid({"tools/toolshint", "tools/toolsskip", "tools/toolsskip", "tools/toolsskip"}), uint32_t(0));
    CHECK_EQ(solid({"tools/toolstrigger", "tools/toolstrigger", "tools/toolstrigger", "tools/toolstrigger"}), uint32_t(0));
    CHECK_EQ(solid({"tools/toolsskybox", "tools/toolsskybox", "tools/toolsskybox", "tools/toolsskybox"}), uint32_t(CONTENTS_SOLID));
}

TEST(small_chunks_split_without_losing_triangles) {
    Built big = build_fixture(512);
    Built small = build_fixture(16);
    std::vector<uint32_t> a = aligned(big.bytes), c = aligned(small.bytes);
    VmapView va, vc;
    CHECK(parse_vmap(a.data(), big.bytes.size(), &va, nullptr));
    CHECK(parse_vmap(c.data(), small.bytes.size(), &vc, nullptr));
    CHECK(vc.header->chunks.count > va.header->chunks.count);
    CHECK(file_tris(va) == file_tris(vc));
    for (uint32_t i = 0; i < vc.header->chunks.count; ++i) {
        const Chunk& ch = vc.chunks[i];
        CHECK(ch.bounds_min[0] <= ch.bounds_max[0]);
    }
}

TEST(sixteen_bit_index_limit_splits_chunks) {
    // 70,000 distinct single-triangle faces in one cell (tiny triangles, unique UVs).
    mesh::Mesh m;
    m.material_index("dev/x");
    for (int i = 0; i < 70000 / 3 + 1; ++i) {
        mesh::Face f;
        const double x = (i % 300) * 0.5, y = (i / 300) * 0.5;
        f.idx = {m.add_vertex({x, y, 0}), m.add_vertex({x + 0.25, y, 0}), m.add_vertex({x, y + 0.25, 0})};
        f.normal = {0, 0, 1};
        f.uv = {{float(i), 0.f}, {float(i), 1.f}, {float(i), 2.f}};  // all corners unique
        m.faces.push_back(f);
    }
    vmapw::Input in;
    in.mesh = &m;
    std::vector<uint8_t> bytes;
    vmapw::Stats st;
    CHECK(vmapw::build_vmap(in, {}, bytes, &st, nullptr));
    std::vector<uint32_t> a = aligned(bytes);
    VmapView v;
    const char* err = nullptr;
    CHECK(parse_vmap(a.data(), bytes.size(), &v, &err));
    if (err) std::printf("  %s\n", err);
    CHECK(v.header->chunks.count >= 2);
    uint32_t tris = 0;
    for (uint32_t c = 0; c < v.header->chunks.count; ++c) CHECK(v.chunks[c].vertex_count <= 65536);
    for (uint32_t d = 0; d < v.header->draws.count; ++d) tris += v.draws[d].index_count / 3;
    CHECK_EQ(tris, uint32_t(m.faces.size()));
}

TEST(reader_rejects_corruption) {
    Built b = build_fixture();
    VmapView v;
    const char* err = nullptr;
    auto try_parse = [&](std::vector<uint8_t> bytes) {
        std::vector<uint32_t> a = aligned(bytes);
        return parse_vmap(a.data(), bytes.size(), &v, &err);
    };
    CHECK(try_parse(b.bytes));
    {
        auto x = b.bytes; x[0] = 'X';
        CHECK(!try_parse(x));
    }
    {
        auto x = b.bytes; x.resize(x.size() - 16);  // truncated
        CHECK(!try_parse(x));
        CHECK(std::string(err) == "file_size mismatch");
    }
    {
        auto x = b.bytes;
        VmapHeader h; std::memcpy(&h, x.data(), sizeof h);
        Draw d; std::memcpy(&d, x.data() + h.draws.offset, sizeof d);
        d.material = 99;
        std::memcpy(x.data() + h.draws.offset, &d, sizeof d);
        CHECK(!try_parse(x));
        CHECK(std::string(err) == "draw material out of range");
    }
    {
        auto x = b.bytes;
        VmapHeader h; std::memcpy(&h, x.data(), sizeof h);
        const uint16_t bad = 60000;
        std::memcpy(x.data() + h.indices.offset, &bad, 2);
        CHECK(!try_parse(x));
        CHECK(std::string(err) == "index outside its chunk");
    }
    {
        auto x = b.bytes;
        VmapHeader h; std::memcpy(&h, x.data(), sizeof h);
        h.vertices.count += 1000000;
        std::memcpy(x.data(), &h, sizeof h);
        CHECK(!try_parse(x));
        CHECK(std::string(err) == "vertices out of range");
    }
    {
        auto x = b.bytes;
        VmapHeader h; std::memcpy(&h, x.data(), sizeof h);
        x[h.strings.offset + h.strings.count - 1] = 'z';  // unterminated string table
        CHECK(!try_parse(x));
    }
}

// Task 16b-2: the PVS row decoder on a hand-made lump of 20 clusters (3 bytes per row).
// Row 0: bytes 0x05, then a zero run of 2 bytes. Row 1: one zero run of 3 (sees nothing),
// for a truncated-run check row 2 points at the last byte (a lone zero).
TEST(pvs_rows_decode_zero_runs) {
    std::vector<uint8_t> pvs(4 + 20 * 8, 0);
    auto put = [&](size_t at, int32_t x) { std::memcpy(pvs.data() + at, &x, 4); };
    put(0, 20);
    const int32_t row0 = static_cast<int32_t>(pvs.size());
    pvs.insert(pvs.end(), {0x05, 0x00, 0x02});
    const int32_t row1 = static_cast<int32_t>(pvs.size());
    pvs.insert(pvs.end(), {0x00, 0x03});
    const int32_t row2 = static_cast<int32_t>(pvs.size());
    pvs.push_back(0x00);
    for (int c = 0; c < 20; ++c) put(4 + size_t(c) * 8, c == 0 ? row0 : c == 1 ? row1 : row2);
    VmapHeader h{};
    h.cluster_count = 20;
    h.pvs.count = static_cast<uint32_t>(pvs.size());
    VmapView v;
    v.header = &h;
    v.pvs = pvs.data();
    uint8_t bits[3] = {9, 9, 9};
    CHECK(vis_pvs_row(v, 0, bits));
    CHECK(bits[0] == 0x05 && bits[1] == 0 && bits[2] == 0);
    CHECK(vis_pvs_row(v, 1, bits));
    CHECK(bits[0] == 0 && bits[1] == 0 && bits[2] == 0);
    bits[0] = 7;
    CHECK(vis_pvs_row(v, 2, bits));
    CHECK(bits[0] == 0 && bits[1] == 0 && bits[2] == 0);
    CHECK(!vis_pvs_row(v, 20, bits));
    CHECK(!vis_pvs_row(v, -1, bits));
    // Chunk test: clusters 0 and 2 are visible in row 0, cluster 1 is not.
    CHECK(vis_pvs_row(v, 0, bits));
    const uint16_t cc[3] = {1, 2, 19};
    v.chunk_clusters = cc;
    Chunk ch{};
    ch.first_cluster = 0;
    ch.cluster_count = 1;
    CHECK(!vis_chunk_visible(v, ch, bits));
    ch.cluster_count = 2;
    CHECK(vis_chunk_visible(v, ch, bits));
    ch.first_cluster = 2;
    ch.cluster_count = 1;
    CHECK(!vis_chunk_visible(v, ch, bits));
    ch.cluster_count = 0;  // always drawn
    CHECK(vis_chunk_visible(v, ch, bits));
    ch.cluster_count = 1;
    CHECK(vis_chunk_visible(v, ch, nullptr));  // no PVS: everything
}

// Task 16b-2 phase B: instanced props round-trip. One model (a quad, two parts of the same
// material merged into one draw) placed twice with different transforms and colours.
TEST(instanced_props_roundtrip) {
    Built b = build_fixture();
    props::Instances I;
    props::InstModel im;
    im.key = "models/test/quad.mdl#0";
    im.pos = {{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}};
    im.uv = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (const auto& p : im.pos) im.bounds.add(p);
    const uint32_t mat = b.mesh.material_index("models/test/quad");
    im.parts.push_back({mat, {0, 1, 2}});
    im.parts.push_back({mat, {0, 2, 3}});
    I.models.push_back(im);
    for (int k = 0; k < 2; ++k) {
        props::Instance in;
        in.model = 0;
        for (int a = 0; a < 3; ++a) in.rot[a][a] = 1;
        in.origin = {100.0 * k, 50, 25};
        in.bounds.add(in.origin);
        in.bounds.add(in.origin + vmf::Vec3{10, 10, 0});
        in.colors.assign(4, {uint8_t(10 + k), 20, 30, 255});
        in.fade_min = 500;
        in.fade_max = 1000 + k;
        I.list.push_back(in);
    }
    vmapw::Input in;
    in.mesh = &b.mesh;
    in.map = &b.map;
    in.source_name = "cube";
    in.instances = &I;
    std::vector<uint8_t> bytes;
    vmapw::Stats st;
    std::string err;
    CHECK(vmapw::build_vmap(in, {}, bytes, &st, &err));
    std::vector<uint32_t> a = aligned(bytes);
    VmapView v;
    const char* perr = nullptr;
    CHECK(parse_vmap(a.data(), bytes.size(), &v, &perr));
    if (perr) std::printf("  %s\n", perr);
    CHECK_EQ(v.header->prop_models.count, 1u);
    CHECK_EQ(v.header->prop_instances.count, 2u);
    CHECK_EQ(v.header->prop_vertices.count, 4u);
    CHECK_EQ(v.header->prop_draws.count, 1u);  // two parts, one material
    CHECK_EQ(v.prop_draws[0].index_count, 6u);
    CHECK_EQ(v.prop_draws[0].lightmap, kVertexColor);
    CHECK_EQ(v.header->prop_colors.count, 8u);
    CHECK_EQ(st.prop_triangles, size_t(4));
    // Same triangles (as sets of corner positions) after the vertex-cache reorder.
    std::multiset<std::vector<uint16_t>> tri;
    for (uint32_t i = 0; i < 6; i += 3) {
        std::vector<uint16_t> t = {v.prop_indices[i], v.prop_indices[i + 1], v.prop_indices[i + 2]};
        while (t[0] != std::min({t[0], t[1], t[2]})) std::rotate(t.begin(), t.begin() + 1, t.end());  // keep winding
        tri.insert(t);
    }
    CHECK(tri.count({0, 1, 2}) == 1 && tri.count({0, 2, 3}) == 1);
    const PropInstance& p1 = v.prop_instances[1];
    CHECK_EQ(p1.xform[3], 100.f);
    CHECK_EQ(p1.xform[7], 50.f);
    CHECK_EQ(p1.xform[11], 25.f);
    CHECK_EQ(p1.xform[0], 1.f);
    CHECK_EQ(p1.fade_max, 1001.f);
    CHECK_EQ(v.prop_colors[size_t(p1.first_color) * 4], 11);
    CHECK_EQ(p1.cluster_count, 0u);  // no BSP: always drawn
    CHECK(v.header->bounds_max[0] >= 110.f);
    // Corruption: an index past the model's vertices, a colour range past the end.
    {
        std::vector<uint32_t> x = aligned(bytes);
        reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(x.data()) + v.header->prop_indices.offset)[2] = 4;
        CHECK(!parse_vmap(x.data(), bytes.size(), &v, &perr));
        CHECK_EQ(std::string(perr), std::string("prop index outside its model"));
    }
    {
        std::vector<uint32_t> x = aligned(bytes);
        VmapView v2;
        CHECK(parse_vmap(x.data(), bytes.size(), &v2, &perr));
        const uint32_t off = v2.header->prop_instances.offset + sizeof(PropInstance) + offsetof(PropInstance, first_color);
        const uint32_t bad = 5;
        std::memcpy(reinterpret_cast<uint8_t*>(x.data()) + off, &bad, 4);
        CHECK(!parse_vmap(x.data(), bytes.size(), &v2, &perr));
        CHECK_EQ(std::string(perr), std::string("prop instance colours out of range"));
    }
}

// A file without a BSP has no visibility, and every chunk is drawn.
TEST(no_bsp_means_no_visibility) {
    const Built b = build_fixture();
    std::vector<uint32_t> a = aligned(b.bytes);
    VmapView v;
    CHECK(parse_vmap(a.data(), b.bytes.size(), &v, nullptr));
    CHECK(v.vis_nodes == nullptr);
    CHECK_EQ(v.header->cluster_count, 0u);
    const float p[3] = {0, 0, 0};
    CHECK_EQ(vis_cluster(v, p), -1);
    for (uint32_t c = 0; c < v.header->chunks.count; ++c) CHECK_EQ(v.chunks[c].cluster_count, 0u);
}

TEST(vtex_from_dxt1_keeps_blocks_and_mip_order) {
    vtf::Texture t;
    std::string e;
    CHECK(vtf::parse(synth::make_vtf(2), t, &e));
    std::vector<uint8_t> out;
    CHECK(vmapw::build_vtex(t, 0, out, &e));
    std::vector<uint32_t> a = aligned(out);
    VtexView v;
    const char* err = nullptr;
    CHECK(parse_vtex(a.data(), out.size(), &v, &err));
    CHECK_EQ(v.header->format, uint32_t(TEX_DXT1));
    CHECK_EQ(v.header->width, uint16_t(8));
    // 8x4 -> 4x2 -> 2x1 -> 1x1 in the VTF; the chain stops once the larger side is below 4
    // (task 11c: tiny hand-made foliage mips showed as white specks).
    CHECK_EQ(v.header->mip_count, uint32_t(2));
    CHECK_EQ(v.header->data_size, uint32_t(16 + 8));
    CHECK(!(v.header->flags & TEXF_HAS_ALPHA));
    // Largest first: mip0 blocks are red (0xF800), mip1 green (0x07E0); mip3 (white) is dropped.
    uint32_t off = 0, sz = 0, w = 0, h = 0;
    CHECK(v.mip(0, &off, &sz, &w, &h));
    CHECK_EQ(off, uint32_t(0)); CHECK_EQ(sz, uint32_t(16)); CHECK_EQ(w, uint32_t(8));
    uint16_t c0; std::memcpy(&c0, v.data + off, 2);
    CHECK_EQ(c0, uint16_t(0xF800));
    CHECK(v.mip(1, &off, &sz, &w, &h));
    std::memcpy(&c0, v.data + off, 2);
    CHECK_EQ(c0, uint16_t(0x07E0));
    CHECK_EQ(w, uint32_t(4));
    CHECK(!v.mip(2, &off, &sz, &w, &h));
    // Bytes are identical to the VTF's own mip data.
    CHECK(std::memcmp(v.data, t.bytes.data() + t.mip_offset(0), 16) == 0);

    // max_dim 4 drops mip 0.
    CHECK(vmapw::build_vtex(t, 4, out, &e));
    a = aligned(out);
    CHECK(parse_vtex(a.data(), out.size(), &v, &err));
    CHECK_EQ(v.header->width, uint16_t(4));
    CHECK_EQ(v.header->full_width, uint16_t(8));
    CHECK_EQ(v.header->mip_count, uint32_t(1));
    std::memcpy(&c0, v.data, 2);
    CHECK_EQ(c0, uint16_t(0x07E0));  // green = old mip 1
}

TEST(vtex_uncompressed_becomes_rgba8) {
    std::vector<uint8_t> raw = synth::make_vtf(2);
    std::vector<uint8_t> h(raw.begin(), raw.begin() + 80);
    h[16] = 2; h[17] = 0; h[18] = 1; h[19] = 0;  // 2x1
    h[52] = vtf::BGRA8888; h[53] = h[54] = h[55] = 0;
    h[56] = 1;
    h.insert(h.end(), {1, 2, 3, 4, 10, 20, 30, 40});
    vtf::Texture t;
    std::string e;
    CHECK(vtf::parse(h, t, &e));
    std::vector<uint8_t> out;
    CHECK(vmapw::build_vtex(t, 0, out, &e));
    std::vector<uint32_t> a = aligned(out);
    VtexView v;
    CHECK(parse_vtex(a.data(), out.size(), &v, nullptr));
    CHECK_EQ(v.header->format, uint32_t(TEX_RGBA8));
    CHECK(v.header->flags & TEXF_HAS_ALPHA);
    CHECK_EQ(int(v.data[0]), 3); CHECK_EQ(int(v.data[3]), 4); CHECK_EQ(int(v.data[6]), 10);
}

TEST(sky_faces_are_appended_in_order) {
    Built b = build_fixture(512, true);
    std::vector<uint32_t> a = aligned(b.bytes);
    VmapView v;
    CHECK(parse_vmap(a.data(), b.bytes.size(), &v, nullptr));
    const VmapHeader& h = *v.header;
    CHECK_EQ(h.textures.count, uint32_t(6));
    CHECK_EQ(h.sky_texture, uint32_t(0));
    CHECK_EQ(std::string(v.str(v.textures[0].name)), std::string("skybox/testrt"));
    CHECK_EQ(std::string(v.str(v.textures[5].name)), std::string("skybox/testdn"));
    CHECK_EQ(int(v.textures[2].full_width), 512);
    // A sky index that leaves fewer than six textures is rejected.
    VmapHeader* hp = reinterpret_cast<VmapHeader*>(a.data());
    hp->sky_texture = 1;
    const char* err = nullptr;
    CHECK(!parse_vmap(a.data(), b.bytes.size(), &v, &err));
}

// v7 (task 13a): the header carries the region's fog; without one it is all zero (off, no far clip).
TEST(fog_is_written_to_the_header) {
    {
        Built b = build_fixture();
        std::vector<uint32_t> a = aligned(b.bytes);
        VmapView v;
        CHECK(parse_vmap(a.data(), b.bytes.size(), &v, nullptr));
        CHECK_EQ(v.header->version, kVmapVersion);
        CHECK_EQ(v.header->fog.enabled, uint32_t(0));
        CHECK_EQ(v.header->fog.far_z, 0.f);
    }
    vmapfmt::Fog f{};
    f.color[0] = 18 / 255.f; f.color[1] = 29 / 255.f; f.color[2] = 33 / 255.f;
    f.start = 300; f.end = 3000; f.max_density = 1; f.far_z = 3000; f.enabled = 1;
    Built b = build_fixture(512, false, &f);
    std::vector<uint32_t> a = aligned(b.bytes);
    VmapView v;
    CHECK(parse_vmap(a.data(), b.bytes.size(), &v, nullptr));
    CHECK_EQ(std::memcmp(&v.header->fog, &f, sizeof f), 0);
}

// v0.66.4 [Bin] a sky's light is rgb x alpha x 8, linear; stored as display values of its share of the brightest.
TEST(a_skys_light_comes_back) {
    const auto light = [](const std::vector<uint8_t>& p, size_t i, int k) { return p[i * 4 + size_t(k)] / 255.0 * p[i * 4 + 3] / 255.0 * 8; };
    const auto shown = [](const std::vector<uint8_t>& p, size_t i, int k, const vmapw::SkyLight& l) {
        const double d = p[i * 4 + size_t(k)] / 255.0 * (1 + l.more * p[i * 4 + 3] / 255.0);
        return std::pow(d, 2.2) * l.white;
    };
    // A dim one, all of a kind: no alpha needed.
    std::vector<uint8_t> dim;
    for (int i = 0; i < 4000; ++i) dim.insert(dim.end(), {uint8_t(i % 200), uint8_t(i % 90), 40, uint8_t(1 + i % 3)});
    vmapw::SkyLight l = vmapw::sky_light(dim);
    CHECK_NEAR(l.white, 199 / 255.0 * 3 / 255.0 * 8, 2e-3);
    CHECK_NEAR(l.more, 0.f, 1e-9f);
    std::vector<uint8_t> out = dim;
    vmapw::sky_store(out, l);
    for (size_t i = 0; i < 4000; ++i) {
        CHECK_EQ(int(out[i * 4 + 3]), 255);
        for (int k = 0; k < 3; ++k) CHECK_NEAR(shown(out, i, k, l), light(dim, i, k), 0.0045 * l.white + 1e-6);
    }
    // The same with a moon: the others keep their steps, the moon comes back within a few percent.
    std::vector<uint8_t> moon = dim;
    for (int k = 0; k < 4; ++k) moon[size_t(k)] = 255;
    l = vmapw::sky_light(moon);
    CHECK_NEAR(l.white, 199 / 255.0 * 3 / 255.0 * 8, 2e-3);
    CHECK(l.more > 5.f);
    out = moon;
    vmapw::sky_store(out, l);
    CHECK_NEAR(shown(out, 0, 0, l), 8.0, 0.4);
    for (size_t i = 1; i < 4000; ++i)
        for (int k = 0; k < 3; ++k) CHECK_NEAR(shown(out, i, k, l), light(moon, i, k), 0.0045 * l.white + 1e-6);
    // A black side.
    std::vector<uint8_t> black(64, 0);
    l = vmapw::sky_light(black);
    vmapw::sky_store(black, l);
    CHECK_NEAR(l.white, 0.f, 1e-9f);
    CHECK_EQ(int(black[0]), 0);
}

// v0.66.4 each picture of an animated texture, with its mips.
TEST(frames_of_an_animated_texture) {
    // An RGBA8 texture 4 x 4, two mips, three frames: the smallest mip first, frames together in a mip.
    std::vector<uint8_t> f(80, 0);
    const auto put32 = [&](size_t o, uint32_t v) { std::memcpy(&f[o], &v, 4); };
    const auto put16 = [&](size_t o, uint16_t v) { std::memcpy(&f[o], &v, 2); };
    std::memcpy(&f[0], "VTF", 4);
    put32(4, 7);
    put32(8, 2);
    put32(12, 80);
    put16(16, 4);
    put16(18, 4);
    put16(24, 3);
    put32(52, 0);           // RGBA8888
    f[56] = 2;              // mips
    put32(57, 0xFFFFFFFF);  // no thumbnail
    put16(63, 1);           // depth
    for (int level = 1; level >= 0; --level)
        for (int frame = 0; frame < 3; ++frame) f.insert(f.end(), size_t(level ? 2 * 2 : 4 * 4) * 4, uint8_t(100 * level + 10 * frame + 1));
    vtf::Texture t;
    std::string e;
    CHECK(vtf::parse(f, t, &e));
    CHECK_EQ(t.frames, 3);
    for (int frame = 0; frame < 3; ++frame) {
        const vtf::Texture one = t.frame(frame);
        CHECK_EQ(one.frames, 1);
        for (int level = 0; level < 2; ++level) {
            std::vector<uint8_t> px;
            CHECK(vtf::decode_mip(one, level, px, &e));
            CHECK_EQ(px.size(), size_t(level ? 16 : 64));
            CHECK_EQ(int(px[0]), 100 * level + 10 * frame + 1);
        }
    }
}

TEST(vtex_reader_rejects_bad_chain) {
    vtf::Texture t;
    std::string e;
    CHECK(vtf::parse(synth::make_vtf(2), t, &e));
    std::vector<uint8_t> out;
    CHECK(vmapw::build_vtex(t, 0, out, &e));
    VtexHeader h; std::memcpy(&h, out.data(), sizeof h);
    h.mip_count = 5;  // claims more mips than data
    std::memcpy(out.data(), &h, sizeof h);
    std::vector<uint32_t> a = aligned(out);
    VtexView v;
    const char* err = nullptr;
    CHECK(!parse_vtex(a.data(), out.size(), &v, &err));
    CHECK(std::string(err) == "data_size does not match mip chain");
}

// Characters are culled by the PVS of the boxes they stand in ([SDK] the leaves an entity's
// bounds touch). On c1m1: a box around the eye is always visible; a box is visible whenever any
// point sampled inside it lies in a visible cluster (the walk finds every leaf the box touches);
// and from the hotel rooftop some boxes across the map are culled.
TEST(c1m1_boxes_follow_the_pvs) {
    const std::string path = std::string(L4D2VITA_ROOT) + "/assets/converted/maps/c1m1_hotel.vmap";
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { std::printf("  SKIP: no converted c1m1_hotel.vmap\n"); return; }
    std::fseek(f, 0, SEEK_END);
    const size_t n = static_cast<size_t>(std::ftell(f));
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint32_t> buf((n + 3) / 4);
    CHECK(std::fread(buf.data(), 1, n, f) == n);
    std::fclose(f);
    vmapfmt::VmapView v;
    const char* err = nullptr;
    CHECK(vmapfmt::parse_vmap(buf.data(), n, &v, &err));
    if (!v.vis_nodes) return;
    std::vector<uint8_t> bits((v.header->cluster_count + 7) / 8);
    uint32_t seed = 12345;
    auto rnd = [&](float lo, float hi) {
        seed = seed * 1664525u + 1013904223u;
        return lo + (hi - lo) * static_cast<float>(seed >> 8) / 16777216.f;
    };
    const float* bmn = v.header->bounds_min;
    const float* bmx = v.header->bounds_max;
    int eyes = 0, boxes = 0, culled = 0, unsound = 0, eye_hidden = 0;
    for (int e = 0; e < 400 && eyes < 60; ++e) {
        const float eye[3] = {rnd(bmn[0], bmx[0]), rnd(bmn[1], bmx[1]), rnd(bmn[2], bmx[2])};
        const int cl = vmapfmt::vis_cluster(v, eye);
        if (cl < 0 || !vmapfmt::vis_pvs_row(v, cl, bits.data())) continue;
        ++eyes;
        const float emn[3] = {eye[0] - 60, eye[1] - 60, eye[2] - 60}, emx[3] = {eye[0] + 60, eye[1] + 60, eye[2] + 60};
        eye_hidden += !vmapfmt::vis_box_visible(v, emn, emx, bits.data());
        for (int b = 0; b < 200; ++b) {
            const float c[3] = {rnd(bmn[0], bmx[0]), rnd(bmn[1], bmx[1]), rnd(bmn[2], bmx[2])};
            if (vmapfmt::vis_cluster(v, c) < 0) continue;  // in solid or outside: not a place to stand
            const float mn[3] = {c[0] - 60, c[1] - 60, c[2] - 60}, mx[3] = {c[0] + 60, c[1] + 60, c[2] + 60};
            const bool vis = vmapfmt::vis_box_visible(v, mn, mx, bits.data());
            ++boxes;
            culled += !vis;
            if (vis) continue;
            for (int k = 0; k < 27; ++k) {
                const float p[3] = {mn[0] + 60.f * (k % 3), mn[1] + 60.f * (k / 3 % 3), mn[2] + 60.f * (k / 9)};
                const int pc = vmapfmt::vis_cluster(v, p);
                if (pc >= 0 && (bits[pc >> 3] & (1u << (pc & 7)))) { ++unsound; break; }
            }
        }
    }
    std::printf("  %d eyes, %d boxes: %d culled (%.0f%%), %d culled with a visible point inside, %d eye boxes hidden\n", eyes, boxes,
                culled, boxes ? 100.0 * culled / boxes : 0.0, unsound, eye_hidden);
    CHECK(eyes >= 20);
    CHECK_EQ(eye_hidden, 0);
    CHECK_EQ(unsound, 0);
    CHECK(culled > boxes / 10);
}

TEST_MAIN()

// v0.50: the model lighting file. A point's cube is its leaf's samples blended by inverse
// squared distance, in shader units (byte / 255 x 2); a leaf without samples gives none, and a
// file whose leaf table points past its samples is refused.
TEST(model_light_cubes_blend_the_leaf_samples) {
    struct File {
        vlgtfmt::Header h;
        vlgtfmt::Leaf l[2];
        vlgtfmt::Sample s[2];
    } f{};
    memcpy(f.h.magic, vlgtfmt::kMagic, 4);
    f.h.version = vlgtfmt::kVersion;
    f.h.leaf_count = 2;
    f.h.sample_count = 2;
    f.l[0] = {0, 2};
    f.l[1] = {2, 0};
    f.s[0].pos[0] = 0;
    f.s[1].pos[0] = 100;
    for (int k = 0; k < 6; ++k)
        for (int c = 0; c < 3; ++c) {
            f.s[0].cube[k][c] = 51;   // 0.4
            f.s[1].cube[k][c] = 204;  // 1.6
        }
    vlgtfmt::View v;
    const char* err = nullptr;
    CHECK(vlgtfmt::parse(&f, sizeof f, &v, &err));
    float out[6][3];
    const float at0[3] = {0, 0, 0}, mid[3] = {50, 0, 0};
    CHECK(vlgtfmt::cube_at(v, 0, at0, out));
    CHECK_NEAR(out[0][0], 0.4f, 0.01f);  // the nearer sample weighs almost all
    CHECK(vlgtfmt::cube_at(v, 0, mid, out));
    CHECK_NEAR(out[4][1], 1.0f, 0.01f);  // halfway: the mean
    CHECK(!vlgtfmt::cube_at(v, 1, mid, out));
    CHECK(!vlgtfmt::cube_at(v, 2, mid, out));
    // v0.66.4 the second cube, for the models that ask for raised ambient light.
    memset(f.s[0].boosted, 102, sizeof f.s[0].boosted);
    CHECK(vlgtfmt::cube_at(v, 0, at0, out, true));
    CHECK_NEAR(out[0][0], 0.8f, 0.01f);
    CHECK(vlgtfmt::cube_at(v, 0, at0, out));
    CHECK_NEAR(out[0][0], 0.4f, 0.01f);
    f.l[1] = {2, 1};
    CHECK(!vlgtfmt::parse(&f, sizeof f, &v, &err));
    CHECK(!vlgtfmt::parse(&f, sizeof f - 1, &v, &err));
    // A file of version 1 has the one cube for everybody.
    struct Old {
        vlgtfmt::Header h;
        vlgtfmt::Leaf l[1];
        uint8_t s[2][vlgtfmt::kSampleV1];
    } g{};
    memcpy(g.h.magic, vlgtfmt::kMagic, 4);
    g.h.version = 1;
    g.h.leaf_count = 1;
    g.h.sample_count = 2;
    g.l[0] = {0, 2};
    const int16_t second[3] = {100, 0, 0};
    memcpy(g.s[1], second, sizeof second);
    memset(g.s[0] + 6, 51, 18);
    memset(g.s[1] + 6, 204, 18);
    CHECK(vlgtfmt::parse(&g, sizeof g, &v, &err));
    CHECK(vlgtfmt::cube_at(v, 0, mid, out, true));
    CHECK_NEAR(out[4][1], 1.0f, 0.01f);
}

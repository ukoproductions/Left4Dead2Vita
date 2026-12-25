// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Regression tests on the user's own compiled maps (task 16b). Everything the converter reads
// comes from the install at L4D2_GAME_DIR; nothing from Valve is in the repository. Cases print
// SKIP when the install is absent.
//
// Cross-check (2026-12-03, a scratch tool, not in the repository): on c1m1, c2m1 and c5m3 every
// displacement built from the .bsp matched the one BSPSource decompiled into a VMF (1,652
// surfaces, positions within 0.04 units, identical blend alphas and flags), and every static
// prop matched a prop_static (5,430, same model, origin, angles and shadow flag).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <set>
#include <map>

#include "assets.h"
#include "bsp.h"
#include "bspmesh.h"
#include "disp.h"
#include "fog.h"
#include "gamefs.h"
#include "geom.h"
#include "mesh.h"
#include "props.h"
#include "test.h"
#include "vmap_reader.h"
#include "vmap_writer.h"
#include "vtf.h"

#ifndef L4D2_GAME_DIR
#error "L4D2_GAME_DIR must be defined"
#endif

namespace fs = std::filesystem;

namespace {

bool have_game() { return fs::exists(std::string(L4D2_GAME_DIR) + "/left4dead2/gameinfo.txt"); }

gamefs::GameFS& game() {
    static gamefs::GameFS g;
    static bool mounted = false;
    if (!mounted) {
        std::string err;
        mounted = g.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err);
        if (!mounted) std::printf("  mount: %s\n", err.c_str());
    }
    return g;
}

// As mapconv loads a map: maps/<name>.bsp and its lump files through the search paths.
struct Loaded {
    bsp::Map bm;
    std::vector<bsp::LumpFile> patches;
};
bool load_map(const std::string& name, Loaded* out) {
    std::vector<uint8_t> bytes;
    if (!game().read("maps/" + name + ".bsp", bytes)) return false;
    for (int n = 0; n < 128; ++n) {
        std::vector<uint8_t> lb;
        if (!game().read("maps/" + name + "_l_" + std::to_string(n) + ".lmp", lb)) continue;
        bsp::LumpFile lf;
        std::string err;
        if (bsp::parse_lump_file(lb, &lf, &err)) out->patches.push_back(std::move(lf));
    }
    out->bm = bsp::load_memory(bytes, name, &out->patches);
    return true;
}

vmf::Bounds box(double x0, double y0, double z0, double x1, double y1, double z1) {
    vmf::Bounds b;
    b.lo = {x0, y0, z0};
    b.hi = {x1, y1, z1};
    return b;
}

const vmf::Bounds kRegionA = box(0, 5000, 2780, 1300, 6400, 3050);  // c1m1 rooftop

}  // namespace

// Every retail map loads with its lump files, every displacement tessellates, and the entity
// lump parses with a worldspawn.
TEST(all_retail_maps_load) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    std::vector<std::string> names;
    for (const auto& m : game().mounts()) {
        std::error_code ec;
        const fs::path dir = fs::path(m.dir) / "maps";
        if (!fs::is_directory(dir, ec)) continue;
        for (const auto& e : fs::directory_iterator(dir, ec))
            if (e.path().extension() == ".bsp") names.push_back(e.path().stem().string());
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    size_t disps = 0, disp_failed = 0, props = 0, entities = 0, patched = 0, no_sky = 0, unknown_flags = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (const std::string& n : names) {
        Loaded l;
        CHECK(load_map(n, &l));
        patched += l.patches.size();
        for (size_t i = 0; i < l.bm.disps.size(); ++i) {
            disp::DispMesh dm;
            if (!disp::build_bsp(l.bm, static_cast<int>(i), dm, nullptr)) ++disp_failed;
            if (l.bm.disps[i].flags & ~0xE) ++unknown_flags;
        }
        disps += l.bm.disps.size();
        props += l.bm.static_props.size();
        const vmf::Map em = bsp::entity_map(l.bm);
        entities += em.entities.size();
        if (em.world_get("skyname").empty()) ++no_sky;
    }
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  %zu maps in %.0f s: %zu displacements (%zu failed), %zu static props, %zu entities, %zu lump files\n", names.size(), s,
                disps, disp_failed, props, entities, patched);
    CHECK_EQ(names.size(), size_t(62));
    CHECK_EQ(disp_failed, size_t(0));
    CHECK_EQ(unknown_flags, size_t(0));  // only Hammer's no-physics / no-hull / no-ray bits
    CHECK_EQ(no_sky, size_t(0));
    CHECK_EQ(patched, size_t(58));  // 57 entity-lump files and one brush-lump file in update/maps
}

TEST(c1m1_facts) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    Loaded l;
    CHECK(load_map("c1m1_hotel", &l));
    const bsp::Map& bm = l.bm;
    CHECK_EQ(bm.version, 21);
    size_t p2 = 0, p3 = 0;
    for (const auto& d : bm.disps) (d.power == 2 ? p2 : p3) += 1;
    CHECK_EQ(bm.disps.size(), size_t(43));
    CHECK_EQ(p2, size_t(26));
    CHECK_EQ(p3, size_t(17));
    CHECK_EQ(bm.static_props.size(), size_t(1748));
    CHECK_EQ(bm.static_prop_version, 9);
    // The entity lump is update/maps/c1m1_hotel_l_0.lmp's, not the .bsp's own.
    CHECK_EQ(l.patches.size(), size_t(1));
    CHECK_EQ(l.patches[0].id, int(bsp::LUMP_ENTITIES));
    CHECK_EQ(bm.entities.size(), l.patches[0].data.size());
    const vmf::Map em = bsp::entity_map(bm);
    CHECK_EQ(em.world_get("skyname"), std::string_view("sky_l4d_c1_1_hdr"));
    size_t statics = 0;
    for (const auto& e : em.entities) statics += e.classname == "prop_static";
    CHECK_EQ(statics, size_t(1748));
}

// Neighbouring displacements are sewn: the edges they share coincide after tessellation.
TEST(displacement_seams_are_continuous) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    struct Exp { const char* map; size_t min_shared; double min_ratio; };
    const Exp exp[] = {{"c1m2_streets", 150, 0.99}, {"c1m1_hotel", 35, 0.95}, {"c2m1_highway", 300, 0.99}};
    for (const Exp& e : exp) {
        Loaded l;
        CHECK(load_map(e.map, &l));
        struct Edge { std::vector<vmf::Vec3> pts; size_t disp; };
        std::vector<Edge> edges;
        for (size_t i = 0; i < l.bm.disps.size(); ++i) {
            disp::DispMesh dm;
            if (!disp::build_bsp(l.bm, static_cast<int>(i), dm, nullptr)) continue;
            const int n = dm.size;
            Edge ed[4];
            for (int k = 0; k < n; ++k) {
                ed[0].pts.push_back(dm.pos[static_cast<size_t>(k)]);
                ed[1].pts.push_back(dm.pos[static_cast<size_t>((n - 1) * n + k)]);
                ed[2].pts.push_back(dm.pos[static_cast<size_t>(k * n)]);
                ed[3].pts.push_back(dm.pos[static_cast<size_t>(k * n + n - 1)]);
            }
            for (Edge& x : ed) { x.disp = i; edges.push_back(std::move(x)); }
        }
        size_t shared = 0, cont = 0;
        for (size_t i = 0; i < edges.size(); ++i)
            for (size_t j = i + 1; j < edges.size(); ++j) {
                const Edge &a = edges[i], &b = edges[j];
                if (a.disp == b.disp || a.pts.size() != b.pts.size()) continue;
                const size_t n = a.pts.size();
                const bool same = geom::length(a.pts[0] - b.pts[0]) < 0.5 && geom::length(a.pts[n - 1] - b.pts[n - 1]) < 0.5;
                const bool rev = geom::length(a.pts[0] - b.pts[n - 1]) < 0.5 && geom::length(a.pts[n - 1] - b.pts[0]) < 0.5;
                if (!same && !rev) continue;
                double mx = 0;
                for (size_t k = 0; k < n; ++k) mx = std::max(mx, geom::length(a.pts[k] - b.pts[same ? k : n - 1 - k]));
                ++shared;
                if (mx < 0.5) ++cont;
            }
        std::printf("  %s: %zu/%zu shared displacement edges continuous\n", e.map, cont, shared);
        CHECK(shared >= e.min_shared);
        CHECK(static_cast<double>(cont) >= e.min_ratio * static_cast<double>(shared));
    }
}

TEST(region_a_mesh_materials_and_vmap) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    Loaded l;
    CHECK(load_map("c1m1_hotel", &l));
    std::string err;
    gamefs::GameFS gfs;
    CHECK(gfs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err));
    CHECK(gfs.add_pakfile(l.bm.pakfile, "c1m1_hotel.bsp pakfile", &err));
    mesh::Mesh me;
    bspmesh::Options o;
    o.bbox = kRegionA;
    bspmesh::Stats st;
    bspmesh::add_faces(l.bm, o, me, st);
    std::printf("  %zu faces (%zu lit), %zu displacements (%zu lit), %zu materials\n", st.faces, st.lit, st.disp_surfaces, st.disp_lit,
                me.materials.size());
    CHECK_EQ(st.faces, size_t(755));
    CHECK_EQ(st.lit, size_t(755));
    CHECK_EQ(st.disp_surfaces, size_t(9));
    CHECK_EQ(st.disp_lit, size_t(9));
    CHECK_EQ(st.disp_unmatched, size_t(0));

    assets::Options ao;
    ao.max_dim = 64;
    ao.keep_vtf = true;
    assets::Library lib = assets::resolve(gfs, me.materials, ao);
    size_t found = 0, ok = 0, wvt = 0;
    for (const auto& e : lib.materials) {
        found += e.vmt.found;
        wvt += e.vmt.shader == "worldvertextransition";
        if (!e.vmt.found) std::printf("  missing %s\n", e.vmt.name.c_str());
    }
    for (const auto& t : lib.textures) ok += t.ok;
    std::printf("  %zu/%zu materials, %zu/%zu textures, %zu WorldVertexTransition\n", found, lib.materials.size(), ok, lib.textures.size(), wvt);
    CHECK_EQ(found, lib.materials.size());
    CHECK_EQ(ok, lib.textures.size());
    CHECK(wvt >= 1);  // the blended roof

    mesh::compute_uvs(me, lib.uv_sizes());
    const vmf::Map em = bsp::entity_map(l.bm);
    vmapw::Input in;
    in.mesh = &me;
    in.lib = &lib;
    in.map = &em;
    in.bsp = &l.bm;
    in.bbox = kRegionA;
    in.source_name = "c1m1_rooftop";
    std::vector<uint8_t> bytes;
    vmapw::Stats vs;
    CHECK(vmapw::build_vmap(in, {}, bytes, &vs, &err));
    vmapfmt::VmapView v;
    const char* perr = nullptr;
    CHECK(vmapfmt::parse_vmap(bytes.data(), bytes.size(), &v, &perr));
    std::printf("  vmap: %u indices, %u collision brushes (%zu displacement prisms), spawn from %s\n", v.header->indices.count,
                v.header->coll_brushes.count, vs.coll_disp_tris, vs.spawn_source.c_str());
    CHECK_EQ(vs.coll_source, std::string("bsp"));
    CHECK(vs.coll_disp_tris > 0);
    CHECK_EQ(vs.spawn_source, std::string("info_survivor_position"));
    for (uint32_t i = 0; i < v.header->materials.count; ++i) CHECK(v.materials[i].texture != vmapfmt::kNone);
    // .vtex: DXT data is a byte-exact copy of the VTF's mip chain, largest first.
    for (const auto& t : lib.textures) {
        std::vector<uint8_t> vt;
        CHECK(vmapw::build_vtex(t.vtf, 512, vt, &err));
        vmapfmt::VtexView tv;
        CHECK(vmapfmt::parse_vtex(vt.data(), vt.size(), &tv, &perr));
        const int first = t.vtf.pick_mip(512);
        for (uint32_t lv = 0; lv < tv.header->mip_count; ++lv) {
            uint32_t off = 0, sz = 0, w = 0, h = 0;
            CHECK(tv.mip(lv, &off, &sz, &w, &h));
            CHECK_EQ(sz, uint32_t(t.vtf.mip_size(first + static_cast<int>(lv))));
            CHECK(std::memcmp(tv.data + off, t.vtf.bytes.data() + t.vtf.mip_offset(first + static_cast<int>(lv)), sz) == 0);
        }
    }
    bool saw_blend = false;
    for (uint32_t i = 0; i < v.header->materials.count; ++i)
        if (v.materials[i].flags & vmapfmt::MAT_BLEND2) {
            saw_blend = true;
            CHECK(v.materials[i].texture2 != vmapfmt::kNone);
        }
    CHECK(saw_blend);

    // Task 16b-2: visibility. The file's tree, leaves and PVS are the map's; every chunk lists
    // clusters (world faces all sit in leaves), and the spawn point's cluster sees itself.
    std::printf("  visibility: %zu clusters, %zu nodes, %zu chunk cluster entries, %zu of %zu chunks always drawn\n", vs.clusters,
                vs.vis_nodes, vs.chunk_clusters, vs.chunks_always, vs.chunks);
    CHECK_EQ(v.header->cluster_count, uint32_t(bsp::cluster_count(l.bm)));
    CHECK_EQ(v.header->vis_nodes.count, uint32_t(l.bm.node_children.size()));
    CHECK_EQ(vs.chunks_always, size_t(0));
    const float sp[3] = {v.header->spawn_origin[0], v.header->spawn_origin[1], v.header->spawn_origin[2]};
    const int cl = vmapfmt::vis_cluster(v, sp);
    CHECK_EQ(vmapfmt::vis_find_leaf(v, sp), bsp::find_leaf(l.bm, {sp[0], sp[1], sp[2]}));
    CHECK(cl >= 0);
    std::vector<uint8_t> bits((v.header->cluster_count + 7) / 8), row;
    CHECK(vmapfmt::vis_pvs_row(v, cl, bits.data()));
    CHECK(bsp::pvs_row(l.bm, cl, row));
    for (uint32_t c = 0; c < v.header->cluster_count; ++c) CHECK_EQ(int(row[c]), int((bits[c >> 3] >> (c & 7)) & 1));
    CHECK(row[static_cast<size_t>(cl)]);
    size_t seen = 0;
    for (uint32_t c = 0; c < v.header->chunks.count; ++c) seen += vmapfmt::vis_chunk_visible(v, v.chunks[c], bits.data());
    std::printf("  from the spawn: %zu of %u chunks in the PVS\n", seen, v.header->chunks.count);
    CHECK(seen > 0);
}

// Task 16b-2: [SDK] PVS facts of c1m1_hotel (measured on the host, docs/SPEC_maps.md): every
// cluster sees itself, rows are symmetric for these two leaves' clusters (vvis), and each
// face's clusters are those of the leaves listing it.
TEST(c1m1_visibility) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    Loaded l;
    CHECK(load_map("c1m1_hotel", &l));
    const int n = bsp::cluster_count(l.bm);
    CHECK_EQ(n, 1812);
    std::vector<uint8_t> row;
    size_t total = 0;
    for (int c = 0; c < n; ++c) {
        CHECK(bsp::pvs_row(l.bm, c, row));
        CHECK(row[static_cast<size_t>(c)]);
        for (uint8_t b : row) total += b;
    }
    std::printf("  %d clusters, average PVS %.0f clusters (%.1f%%)\n", n, double(total) / n, 100.0 * double(total) / n / n);
    CHECK(!bsp::pvs_row(l.bm, n, row));
    const auto fc = bsp::face_clusters(l.bm);
    CHECK_EQ(fc.size(), l.bm.faces.size());
    size_t with = 0;
    for (const auto& v : fc) with += !v.empty();
    std::printf("  %zu of %zu faces in at least one cluster\n", with, fc.size());
    CHECK(with > fc.size() / 2);
    // Static props: their compiled leaf list gives clusters; leaves_in_box agrees on the leaf
    // holding the prop's origin.
    size_t sp_with = 0;
    for (const auto& sp : l.bm.static_props) sp_with += sp.leaf_count > 0;
    std::printf("  %zu of %zu static props list leaves\n", sp_with, l.bm.static_props.size());
    CHECK(sp_with > l.bm.static_props.size() / 2);
    vmf::Bounds b = box(100, 5600, 2900, 101, 5601, 2901);
    const auto lv = bsp::leaves_in_box(l.bm, b);
    const int fl = bsp::find_leaf(l.bm, {100.5, 5600.5, 2900.5});
    CHECK(std::find(lv.begin(), lv.end(), fl) != lv.end());
}

// Task 16b-2 phase B: instanced props are the same triangles as baked ones. The rooftop's
// props placed both ways; every instanced triangle, transformed to world space, matches a baked
// triangle (corners rounded to 1/8 unit, winding kept).
TEST(instanced_props_match_baked) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    Loaded l;
    CHECK(load_map("c1m1_hotel", &l));
    std::string err;
    gamefs::GameFS gfs;
    CHECK(gfs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err));
    CHECK(gfs.add_pakfile(l.bm.pakfile, "c1m1_hotel.bsp pakfile", &err));
    const vmf::Map em = bsp::entity_map(l.bm);
    props::Options po;
    po.bbox = kRegionA;
    po.collision = false;
    mesh::Mesh baked, inst_mesh;
    props::Stats sb, si;
    props::add_props(em, gfs, po, baked, sb);
    props::Instances I;
    po.instances = &I;
    props::add_props(em, gfs, po, inst_mesh, si);
    std::printf("  baked %zu props (%zu tris); instanced %zu props of %zu models (%zu tris)\n", sb.placed, sb.triangles, si.instanced,
                I.models.size(), si.triangles);
    // Task 24: entity props with StartDisabled 1 are instanced (hidden until Enable) where
    // baking drops them; the rest must match.
    size_t hidden = 0;
    for (const props::Instance& in : I.list) hidden += in.start_disabled;
    std::printf("  %zu instanced props start disabled\n", hidden);
    CHECK_EQ(sb.placed, si.placed - hidden);
    CHECK_EQ(si.instanced, si.placed);
    using Tri = std::array<long, 9>;
    auto key = [](const vmf::Vec3 c[3]) {
        std::array<long, 3> r[3];  // rounded corners, then rotated so the smallest leads (winding kept)
        for (int k = 0; k < 3; ++k) r[k] = {std::lround(c[k].x * 8), std::lround(c[k].y * 8), std::lround(c[k].z * 8)};
        int first = 0;
        for (int k = 1; k < 3; ++k) if (r[k] < r[first]) first = k;
        Tri t;
        for (int k = 0; k < 3; ++k)
            for (int a = 0; a < 3; ++a) t[k * 3 + a] = r[(first + k) % 3][a];
        return t;
    };
    std::multiset<Tri> want;
    for (const mesh::Face& f : baked.faces) {
        if (f.kind != mesh::FaceKind::Prop || f.idx.size() != 3) continue;
        const vmf::Vec3 c[3] = {baked.verts[f.idx[0]], baked.verts[f.idx[1]], baked.verts[f.idx[2]]};
        want.insert(key(c));
    }
    size_t total = 0, found = 0;
    std::vector<Tri> unmatched;
    for (const props::Instance& in : I.list) {
        // Hidden break pieces (v11 glass shatter) are only instanced: baking has no pieces.
        if (in.start_disabled || in.break_piece) continue;
        const props::InstModel& im = I.models[in.model];
        auto world = [&](uint32_t i) {
            const vmf::Vec3& p = im.pos[i];
            return vmf::Vec3{in.rot[0][0] * p.x + in.rot[0][1] * p.y + in.rot[0][2] * p.z + in.origin.x,
                             in.rot[1][0] * p.x + in.rot[1][1] * p.y + in.rot[1][2] * p.z + in.origin.y,
                             in.rot[2][0] * p.x + in.rot[2][1] * p.y + in.rot[2][2] * p.z + in.origin.z};
        };
        for (const props::InstModel::Part& part : im.parts)
            for (size_t t = 0; t + 2 < part.idx.size(); t += 3) {
                const vmf::Vec3 c[3] = {world(part.idx[t]), world(part.idx[t + 1]), world(part.idx[t + 2])};
                ++total;
                auto it = want.find(key(c));
                if (it != want.end()) { ++found; want.erase(it); }
                else unmatched.push_back(key(c));
            }
    }
    // Second pass: corners within 0.25 units (the mesh welds nearby vertices when baking, so a
    // corner can sit across a rounding boundary).
    size_t near = 0;
    for (const Tri& t : unmatched)
        for (auto it = want.begin(); it != want.end(); ++it) {
            bool close = true;
            for (int k = 0; k < 9 && close; ++k) close = std::labs((*it)[k] - t[k]) <= 2;
            if (close) { ++near; want.erase(it); break; }
        }
    std::printf("  %zu of %zu instanced triangles match a baked one exactly, %zu within 0.25 units; %zu baked left over\n", found, total,
                near, want.size());
    // Baking drops triangles that collapse when welded; allow that tiny difference.
    CHECK(found + near >= total - total / 1000);
    CHECK(want.size() <= sb.triangles / 1000 + 1);
}

// Task 11c, now on compiled faces: the c1m4 saferoom's hallway floor (one face from x -3936
// to -1760) reaches into the region and is kept, clipped to it.
TEST(faces_reaching_into_the_region_are_clipped_in) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    Loaded l;
    CHECK(load_map("c1m4_atrium", &l));
    mesh::Mesh me;
    bspmesh::Options o;
    o.bbox = box(-2400, -5000, 450, -1700, -4300, 800);
    bspmesh::Stats st;
    bspmesh::add_faces(l.bm, o, me, st);
    bool floor = false;
    for (const mesh::Face& f : me.faces) {
        if (f.normal.z < 0.99 || f.idx.size() < 3 || std::fabs(me.verts[f.idx[0]].z - 536) > 1) continue;
        double lx = 1e30, hx = -1e30, ly = 1e30, hy = -1e30;
        for (uint32_t i : f.idx) {
            lx = std::min(lx, me.verts[i].x); hx = std::max(hx, me.verts[i].x);
            ly = std::min(ly, me.verts[i].y); hy = std::max(hy, me.verts[i].y);
            CHECK(me.verts[i].x >= -2400 - 1e-3 && me.verts[i].x <= -1700 + 1e-3);
        }
        if (-1900 >= lx && -1900 <= hx && -4850 >= ly && -4850 <= hy) floor = true;
    }
    CHECK(floor);
}

// Task 13a: fog per test region. Rooftop and saferoom centres are inside fog_volumes (brush
// entities: their box is the compiled brush model's); the highway centre is only inside the
// disabled intro volume, so it gets the master controller.
TEST(region_fog_comes_from_the_right_controller) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    struct Case { const char* map; double b[6]; const char* controller; const char* reason; float end, far_z; int r; };
    const Case cases[] = {
        {"c1m1_hotel", {0, 5000, 2780, 1300, 6400, 3050}, "fog_rooftop", "fog_volume", 4500, 5000, 216},
        {"c1m4_atrium", {-2400, -5000, 450, -1700, -4300, 800}, "foginteriorcontroller", "fog_volume", 1500, 5000, 5},
        {"c2m1_highway", {8700, 5800, -1500, 12700, 9900, 1000}, "fog_master", "master", 3000, 3000, 18},
    };
    for (const Case& c : cases) {
        Loaded l;
        CHECK(load_map(c.map, &l));
        const vmf::Map map = bsp::entity_map(l.bm);
        const auto f = fog::pick(map, box(c.b[0], c.b[1], c.b[2], c.b[3], c.b[4], c.b[5]));
        CHECK(f.has_value());
        if (!f) continue;
        std::printf("  %s: fog %s (%s)\n", c.map, f->controller.c_str(), f->reason.c_str());
        CHECK_EQ(f->controller, std::string(c.controller));
        CHECK_EQ(f->reason, std::string(c.reason));
        CHECK_EQ(f->fog.enabled, uint32_t(1));
        CHECK_NEAR(f->fog.end, c.end, 1e-3);
        CHECK_NEAR(f->fog.far_z, c.far_z, 1e-3);
        CHECK_NEAR(f->fog.color[0] * 255, c.r, 1e-3);
    }
}

// v1.0.0 [Data] "HDRColorScale": the fog's colour is dimmed by it, as the game does with HDR.
TEST(fog_has_the_strength_the_map_gives_it) {
    if (!have_game()) { std::printf("  SKIP: no game install\n"); return; }
    struct Case { const char* map; const char* controller; double rgb[3]; };
    for (const Case& c : {Case{"c10m1_caves", "fogexteriorcontroller", {21 * .5, 60 * .5, 81 * .5}}, Case{"c9m1_alleys", "fog_master", {24 * .6, 54 * .6, 68 * .6}},
                          Case{"c2m1_highway", "fog_master", {18, 0, 0}}}) {
        Loaded l;
        CHECK(load_map(c.map, &l));
        const auto f = fog::pick(bsp::entity_map(l.bm), std::nullopt);
        CHECK(f.has_value());
        if (!f) continue;
        CHECK_EQ(f->controller, std::string(c.controller));
        for (int i = 0; i < 3; ++i)
            if (c.rgb[i] > 0) CHECK_NEAR(f->fog.color[i] * 255, c.rgb[i], 1e-3);
    }
}

TEST_MAIN()

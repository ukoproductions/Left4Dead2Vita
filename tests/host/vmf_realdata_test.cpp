// Regression test against the real decompiled Dead Center VMFs in
// third_party/left4dead2_decompiled_maps. Expected values were produced independently
// by the Python prototype analyzer used for docs/AUDIT_001_environment.md.
// Exits with 77 (ctest SKIP) when the submodule is not checked out.
#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>

#include "test.h"
#include <filesystem>

#include "assets.h"
#include "disp.h"
#include "fog.h"
#include "gamefs.h"
#include "mesh.h"
#include "vmap_reader.h"
#include "vmap_writer.h"
#include "vmf.h"
#include "vmf_stats.h"
#include <cmath>

#ifndef VMF_DIR
#error "VMF_DIR must be defined"
#endif

namespace {

struct Expected {
    const char* file;
    size_t world_solids, world_sides, world_disps, entity_solids, entities, models, materials, non_tool,
        tool_sides, total_sides;
};

const Expected kMaps[] = {
    {"c1m1_hotel_d.vmf", 2728, 16578, 43, 1161, 4074, 235, 100, 87, 8193, 23685},
    {"c1m2_streets_d.vmf", 1208, 7198, 169, 1148, 3957, 306, 114, 98, 8376, 14083},
    {"c1m3_mall_d.vmf", 1609, 9710, 38, 2632, 6514, 278, 87, 73, 12767, 25367},
    {"c1m4_atrium_d.vmf", 791, 4753, 19, 966, 2347, 173, 69, 56, 4928, 10498},
};

std::string path_of(const char* f) { return std::string(VMF_DIR) + "/" + f; }

bool have_data() { return std::ifstream(path_of(kMaps[0].file)).good(); }

vmf::Bounds box(double x0, double y0, double z0, double x1, double y1, double z1) {
    vmf::Bounds b;
    b.lo = {x0, y0, z0};
    b.hi = {x1, y1, z1};
    return b;
}

}  // namespace

TEST(dead_center_whole_map_counts) {
    for (const Expected& e : kMaps) {
        const auto t0 = std::chrono::steady_clock::now();
        vmf::Map m = vmf::load_file(path_of(e.file));
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("  %s: parsed+loaded in %.0f ms, %zu warnings\n", e.file, ms, m.warnings.size());
        vmf::MapStats s = vmf::compute_stats(m);
        size_t non_tool = 0;
        for (const auto& kvp : s.materials)
            if (!vmf::is_tool_material(kvp.first)) ++non_tool;
        CHECK_EQ(m.warnings.size(), size_t(0));
        CHECK_EQ(s.world_solids, e.world_solids);
        CHECK_EQ(s.world_sides, e.world_sides);
        CHECK_EQ(s.world_displacements, e.world_disps);
        CHECK_EQ(s.entity_solids, e.entity_solids);
        CHECK_EQ(s.entities, e.entities);
        CHECK_EQ(s.models.size(), e.models);
        CHECK_EQ(s.materials.size(), e.materials);
        CHECK_EQ(non_tool, e.non_tool);
        CHECK_EQ(s.tool_sides, e.tool_sides);
        CHECK_EQ(s.total_sides, e.total_sides);
    }
}

TEST(c1m1_disp_powers_and_bounds) {
    vmf::Map m = vmf::load_file(path_of("c1m1_hotel_d.vmf"));
    vmf::MapStats s = vmf::compute_stats(m);
    CHECK_EQ(s.world_disp_powers[2], size_t(26));
    CHECK_EQ(s.world_disp_powers[3], size_t(17));
    CHECK_NEAR(s.world_bounds.lo.x, -1168.0, 1e-9);
    CHECK_NEAR(s.world_bounds.hi.y, 16336.0, 1e-9);
    CHECK_EQ(m.world_get("skyname"), std::string_view("sky_l4d_c1_1_hdr"));
}

TEST(prototype_region_a_c1m1_intro_floor) {
    vmf::Map m = vmf::load_file(path_of("c1m1_hotel_d.vmf"));
    vmf::RegionStats r = vmf::compute_region(m, box(0, 5000, 2780, 1300, 6400, 3050));
    CHECK_EQ(r.solids, size_t(172));
    CHECK_EQ(r.solids_by_owner["world"], size_t(137));
    CHECK_EQ(r.solids_by_owner["func_detail"], size_t(35));
    CHECK_EQ(r.visible_sides, size_t(760));
    CHECK_EQ(r.displacement_sides, size_t(6));
    CHECK_EQ(r.materials.size(), size_t(27));
    CHECK_EQ(r.props, size_t(148));
    CHECK_EQ(r.prop_models.size(), size_t(57));
    CHECK_EQ(r.overlays, size_t(6));
}

TEST(prototype_region_b_c1m4_saferoom) {
    vmf::Map m = vmf::load_file(path_of("c1m4_atrium_d.vmf"));
    vmf::RegionStats r = vmf::compute_region(m, box(-2400, -5000, 450, -1700, -4300, 800));
    CHECK_EQ(r.solids, size_t(37));
    CHECK_EQ(r.solids_by_owner["world"], size_t(34));
    CHECK_EQ(r.solids_by_owner["func_detail"], size_t(3));
    CHECK_EQ(r.visible_sides, size_t(146));
    CHECK_EQ(r.displacement_sides, size_t(0));
    CHECK_EQ(r.materials.size(), size_t(10));
    CHECK_EQ(r.props, size_t(37));
    CHECK_EQ(r.prop_models.size(), size_t(22));
    CHECK_EQ(r.overlays, size_t(17));
}

// Every world + static-entity brush in Dead Center must polygonize into a closed solid.
// Expected brush/face counts were recorded from vmf2obj on 2026-11-28 (all 0 failures).
TEST(dead_center_brushes_all_polygonize) {
    // faces = brush faces + displacement triangles (the flat displacement bases are replaced).
    struct Exp { const char* file; size_t brushes, faces_with_tools, disps; };
    const Exp exp[] = {
        {"c1m1_hotel_d.vmf", 3661, 25279, 43},
        {"c1m2_streets_d.vmf", 2012, 18026, 169},
        {"c1m3_mall_d.vmf", 4114, 25879, 38},
        {"c1m4_atrium_d.vmf", 1689, 10675, 19},
    };
    for (const Exp& e : exp) {
        vmf::Map m = vmf::load_file(path_of(e.file));
        mesh::BuildOptions o;
        o.include_tools = true;
        mesh::BuildStats st;
        const auto t0 = std::chrono::steady_clock::now();
        mesh::Mesh me = mesh::build(m, o, st);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("  %s: %zu brushes, %zu faces, %zu verts in %.0f ms\n", e.file, st.brushes, st.faces, me.verts.size(), ms);
        for (const auto& f : st.failures) std::printf("    %s\n", f.c_str());
        CHECK_EQ(st.brushes, e.brushes);
        CHECK_EQ(st.brushes_failed, size_t(0));
        // Task 11c: non-displacement sides of displacement brushes are no longer emitted.
        CHECK_EQ(st.faces + st.disp_brush_sides_skipped, e.faces_with_tools);
        CHECK_EQ(st.redundant_sides, size_t(0));
        CHECK_EQ(st.displacement_faces, e.disps);
        CHECK_EQ(st.displacement_failed, size_t(0));
    }
}

TEST(prototype_region_a_mesh) {
    vmf::Map m = vmf::load_file(path_of("c1m1_hotel_d.vmf"));
    mesh::BuildOptions o;
    o.bbox = box(0, 5000, 2780, 1300, 6400, 3050);
    o.clip_overlapping = false;  // counts below are for the centroid rule (task 3)
    mesh::BuildStats st;
    mesh::Mesh me = mesh::build(m, o, st);
    CHECK_EQ(st.brushes, size_t(172));
    CHECK_EQ(st.brushes_failed, size_t(0));
    // Visible sides, with 6 flat bases -> 384 displacement tris; the displacement brushes' other
    // (non-tool) sides are not drawn since task 11c.
    CHECK_EQ(st.faces + st.disp_brush_sides_skipped, size_t(760 - 6 + 384));
    CHECK(st.disp_brush_sides_skipped > 0);
    CHECK_EQ(st.displacement_faces, size_t(6));
    CHECK_EQ(st.displacement_tris, size_t(384));
    CHECK_EQ(me.materials.size(), size_t(27));
}

// Neighbouring displacements in Valve maps are sewn: edges they share must coincide after
// tessellation. This pins down the VMF row/column -> grid mapping (with the transposed
// mapping only ~19% of c5m3's shared edges coincide).
static void seam_stats(const char* file, size_t& shared, size_t& continuous) {
    vmf::Map m = vmf::load_file(path_of(file));
    struct Edge { std::vector<vmf::Vec3> pts; int64_t side; };
    std::vector<Edge> edges;
    auto add = [&](const vmf::Solid& s) {
        geom::BrushPolys bp = geom::build_brush(s);
        if (!bp.ok) return;
        for (const geom::Face& f : bp.faces) {
            const vmf::Side& sd = s.sides[static_cast<size_t>(f.side_index)];
            if (!sd.disp) continue;
            disp::DispMesh dm;
            std::string err;
            if (!disp::build(sd, f, dm, &err)) continue;
            const int n = dm.size;
            Edge e[4];
            for (int k = 0; k < n; ++k) {
                e[0].pts.push_back(dm.pos[static_cast<size_t>(k)]);
                e[1].pts.push_back(dm.pos[static_cast<size_t>((n - 1) * n + k)]);
                e[2].pts.push_back(dm.pos[static_cast<size_t>(k * n)]);
                e[3].pts.push_back(dm.pos[static_cast<size_t>(k * n + n - 1)]);
            }
            for (Edge& x : e) { x.side = sd.id; edges.push_back(std::move(x)); }
        }
    };
    for (const vmf::Solid& s : m.world_solids) add(s);
    for (const vmf::Entity& e : m.entities) for (const vmf::Solid& s : e.solids) add(s);
    shared = continuous = 0;
    for (size_t i = 0; i < edges.size(); ++i)
        for (size_t j = i + 1; j < edges.size(); ++j) {
            const Edge &a = edges[i], &b = edges[j];
            if (a.side == b.side || a.pts.size() != b.pts.size()) continue;
            const size_t n = a.pts.size();
            const bool same = geom::length(a.pts[0] - b.pts[0]) < 0.5 && geom::length(a.pts[n - 1] - b.pts[n - 1]) < 0.5;
            const bool rev = geom::length(a.pts[0] - b.pts[n - 1]) < 0.5 && geom::length(a.pts[n - 1] - b.pts[0]) < 0.5;
            if (!same && !rev) continue;
            double mx = 0;
            for (size_t k = 0; k < n; ++k) mx = std::max(mx, geom::length(a.pts[k] - b.pts[same ? k : n - 1 - k]));
            ++shared;
            if (mx < 0.5) ++continuous;
        }
}

TEST(displacement_seams_are_continuous) {
    struct Exp { const char* file; size_t min_shared; double min_ratio; };
    const Exp exp[] = {{"c1m2_streets_d.vmf", 150, 0.99}, {"c1m1_hotel_d.vmf", 35, 0.95}, {"c2m1_highway_d.vmf", 300, 0.99}};
    for (const Exp& e : exp) {
        size_t shared = 0, cont = 0;
        seam_stats(e.file, shared, cont);
        std::printf("  %s: %zu/%zu shared displacement edges continuous\n", e.file, cont, shared);
        CHECK(shared >= e.min_shared);
        CHECK(static_cast<double>(cont) >= e.min_ratio * static_cast<double>(shared));
    }
}

// --- Against the local L4D2 install (L4D2_GAME_DIR); cases print SKIP if it is absent. ---
static bool have_game() {
    return std::filesystem::exists(std::string(L4D2_GAME_DIR) + "/left4dead2/gameinfo.txt");
}

TEST(region_a_materials_resolve_in_game_install) {
    if (!have_game()) { std::printf("  SKIP: no game install at %s\n", L4D2_GAME_DIR); return; }
    gamefs::GameFS gfs;
    std::string err;
    CHECK(gfs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err));
    vmf::Map m = vmf::load_file(path_of("c1m1_hotel_d.vmf"));
    mesh::BuildOptions o;
    o.bbox = box(0, 5000, 2780, 1300, 6400, 3050);
    o.clip_overlapping = false;  // counts below are for the centroid rule (task 3)
    mesh::BuildStats st;
    mesh::Mesh me = mesh::build(m, o, st);
    assets::Options ao;
    ao.max_dim = 64;
    assets::Library lib = assets::resolve(gfs, me.materials, ao);
    size_t found = 0, lmg = 0, wvt = 0;
    for (const auto& e : lib.materials) {
        found += e.vmt.found;
        lmg += e.vmt.shader == "lightmappedgeneric";
        wvt += e.vmt.shader == "worldvertextransition";
    }
    CHECK_EQ(found, size_t(27));
    CHECK_EQ(lmg, size_t(26));
    CHECK_EQ(wvt, size_t(1));
    CHECK_EQ(lib.textures.size(), size_t(27));  // 26 base textures + blend_roof_01's $basetexture2
    for (const auto& t : lib.textures) {
        CHECK(t.ok);
        if (!t.ok) std::printf("  %s: %s\n", t.name.c_str(), t.error.c_str());
    }
    bool saw_floor = false;
    for (const auto& t : lib.textures)
        if (t.name == "concrete/concrete_floor_10") {
            saw_floor = true;
            CHECK_EQ(t.full_w, 512);
            CHECK_EQ(t.full_h, 512);
            CHECK_EQ(t.format, int32_t(vtf::DXT1));
            CHECK_EQ(t.w, 64);  // decoded mip honours max_dim
        }
    CHECK(saw_floor);
}

TEST(dead_center_all_materials_resolve) {
    if (!have_game()) { std::printf("  SKIP: no game install at %s\n", L4D2_GAME_DIR); return; }
    gamefs::GameFS gfs;
    std::string err;
    CHECK(gfs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err));
    // Materials of world + static brush entities, tools included; base textures (headers only).
    struct Exp { const char* file; size_t materials, textures; };
    // textures = base textures + WorldVertexTransition $basetexture2 layers
    const Exp exp[] = {{"c1m1_hotel_d.vmf", 96, 96}, {"c1m2_streets_d.vmf", 109, 109},
                       {"c1m3_mall_d.vmf", 82, 73}, {"c1m4_atrium_d.vmf", 63, 62}};
    for (const Exp& e : exp) {
        vmf::Map m = vmf::load_file(path_of(e.file));
        mesh::BuildOptions o;
        o.include_tools = true;
        mesh::BuildStats st;
        mesh::Mesh me = mesh::build(m, o, st);
        assets::Options ao;
        ao.decode = false;
        assets::Library lib = assets::resolve(gfs, me.materials, ao);
        size_t found = 0, ok = 0;
        for (const auto& x : lib.materials) {
            found += x.vmt.found;
            if (!x.vmt.found) std::printf("  missing %s\n", x.vmt.name.c_str());
        }
        for (const auto& t : lib.textures) {
            ok += t.ok;
            if (!t.ok) std::printf("  %s: %s\n", t.name.c_str(), t.error.c_str());
        }
        std::printf("  %s: %zu/%zu materials, %zu/%zu base textures\n", e.file, found, lib.materials.size(), ok, lib.textures.size());
        CHECK_EQ(lib.materials.size(), e.materials);
        CHECK_EQ(found, e.materials);
        CHECK_EQ(lib.textures.size(), e.textures);
        CHECK_EQ(ok, e.textures);
    }
}

TEST(region_a_vmap_vtex_roundtrip) {
    if (!have_game()) { std::printf("  SKIP: no game install at %s\n", L4D2_GAME_DIR); return; }
    gamefs::GameFS gfs;
    std::string err;
    CHECK(gfs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err));
    vmf::Map m = vmf::load_file(path_of("c1m1_hotel_d.vmf"));
    mesh::BuildOptions o;
    o.bbox = box(0, 5000, 2780, 1300, 6400, 3050);
    o.clip_overlapping = false;  // counts below are for the centroid rule (task 3)
    mesh::BuildStats st;
    mesh::Mesh me = mesh::build(m, o, st);
    assets::Options ao;
    ao.max_dim = 64;
    ao.keep_vtf = true;
    assets::Library lib = assets::resolve(gfs, me.materials, ao);
    mesh::compute_uvs(me, lib.uv_sizes());
    vmapw::Input in;
    in.mesh = &me;
    in.lib = &lib;
    in.map = &m;
    in.bbox = o.bbox;
    in.source_name = "c1m1_rooftop";
    std::vector<uint8_t> bytes;
    vmapw::Stats vs;
    vmapw::Options vo;
    vo.clip_overlapping = false;  // same region rule as the mesh above
    CHECK(vmapw::build_vmap(in, vo, bytes, &vs, &err));
    vmapfmt::VmapView v;
    const char* perr = nullptr;
    CHECK(vmapfmt::parse_vmap(bytes.data(), bytes.size(), &v, &perr));
    // 1532 brush tris - 12 flat bases + 384 displacement tris, minus the displacement brushes'
    // other sides (not drawn since task 11c).
    CHECK_EQ(v.header->indices.count, uint32_t(1844 * 3));
    CHECK_EQ(v.header->materials.count, uint32_t(27));
    CHECK_EQ(v.header->textures.count, uint32_t(27));
    // VMF collision path (no BSP passed): 169 brushes + 384 displacement-triangle prisms.
    CHECK_EQ(v.header->coll_brushes.count, uint32_t(169 + 384));
    CHECK_EQ(vs.spawn_source, std::string("info_survivor_position"));
    // Every material with a resolved base texture references it.
    for (uint32_t i = 0; i < v.header->materials.count; ++i) CHECK(v.materials[i].texture != vmapfmt::kNone);
    // .vtex: DXT data is a byte-exact copy of the VTF's mip chain, largest first.
    size_t dxt = 0;
    for (const auto& t : lib.textures) {
        std::vector<uint8_t> vt;
        CHECK(vmapw::build_vtex(t.vtf, 512, vt, &err));
        vmapfmt::VtexView tv;
        CHECK(vmapfmt::parse_vtex(vt.data(), vt.size(), &tv, &perr));
        CHECK(tv.header->format == vmapfmt::TEX_DXT1 || tv.header->format == vmapfmt::TEX_DXT5);
        const int first = t.vtf.pick_mip(512);
        for (uint32_t l = 0; l < tv.header->mip_count; ++l) {
            uint32_t off = 0, sz = 0, w = 0, h = 0;
            CHECK(tv.mip(l, &off, &sz, &w, &h));
            CHECK_EQ(sz, uint32_t(t.vtf.mip_size(first + static_cast<int>(l))));
            CHECK(std::memcmp(tv.data + off, t.vtf.bytes.data() + t.vtf.mip_offset(first + static_cast<int>(l)), sz) == 0);
        }
        ++dxt;
    }
    CHECK_EQ(dxt, size_t(27));
    // The WVT material references both layers.
    bool saw_blend = false;
    for (uint32_t i = 0; i < v.header->materials.count; ++i)
        if (v.materials[i].flags & vmapfmt::MAT_BLEND2) {
            saw_blend = true;
            CHECK(v.materials[i].texture != vmapfmt::kNone);
            CHECK(v.materials[i].texture2 != vmapfmt::kNone);
        }
    CHECK(saw_blend);
}

// Task 11c: brushes centred outside the region but overlapping it are added clipped to the
// box. The c1m4 saferoom's hallway floor (one brush from x -3936 to -1760, centred at -2969)
// was missing from the render although the player stood on it (collision includes it).
TEST(overlapping_brushes_are_clipped_into_the_region) {
    const vmf::Map map = vmf::load_file(path_of("c1m4_atrium_d.vmf"));
    mesh::BuildOptions o;
    o.bbox = box(-2400, -5000, 450, -1700, -4300, 800);
    mesh::BuildStats st;
    const mesh::Mesh me = mesh::build(map, o, st);
    o.clip_overlapping = false;
    mesh::BuildStats st0;
    const mesh::Mesh me0 = mesh::build(map, o, st0);
    std::printf("  %zu brushes (%zu clipped in), centroid rule %zu\n", st.brushes, st.brushes_clipped, st0.brushes);
    CHECK_EQ(st.brushes, st0.brushes + st.brushes_clipped);
    CHECK(st.brushes_clipped > 0);
    // An upward-facing face covers the hallway floor point only with clipping.
    auto floor_at = [](const mesh::Mesh& m, double x, double y, double z) {
        for (const mesh::Face& f : m.faces) {
            if (f.normal.z < 0.99 || f.idx.size() < 3) continue;
            if (std::fabs(m.verts[f.idx[0]].z - z) > 1) continue;
            double lx = 1e30, hx = -1e30, ly = 1e30, hy = -1e30;
            for (uint32_t i : f.idx) {
                lx = std::min(lx, m.verts[i].x); hx = std::max(hx, m.verts[i].x);
                ly = std::min(ly, m.verts[i].y); hy = std::max(hy, m.verts[i].y);
            }
            if (x >= lx && x <= hx && y >= ly && y <= hy) return true;
        }
        return false;
    };
    CHECK(floor_at(me, -1900, -4850, 536));
    CHECK(!floor_at(me0, -1900, -4850, 536));
}

// Task 13a: fog per test region. Rooftop and saferoom centres are inside fog_volumes (the
// saferoom's names the interior controller); the highway centre is only inside the disabled
// intro volume, so it gets the master controller.
TEST(region_fog_comes_from_the_right_controller) {
    struct Case { const char* file; double b[6]; const char* controller; const char* reason; float end, far_z; int r; };
    const Case cases[] = {
        {"c1m1_hotel_d.vmf", {0, 5000, 2780, 1300, 6400, 3050}, "fog_rooftop", "fog_volume", 4500, 5000, 216},
        {"c1m4_atrium_d.vmf", {-2400, -5000, 450, -1700, -4300, 800}, "foginteriorcontroller", "fog_volume", 1500, 5000, 5},
        {"c2m1_highway_d.vmf", {8700, 5800, -1500, 12700, 9900, 1000}, "fog_master", "master", 3000, 3000, 18},
    };
    for (const Case& c : cases) {
        const vmf::Map map = vmf::load_file(path_of(c.file));
        vmf::Bounds b;
        b.lo = {c.b[0], c.b[1], c.b[2]};
        b.hi = {c.b[3], c.b[4], c.b[5]};
        const auto f = fog::pick(map, b);
        CHECK(f.has_value());
        if (!f) continue;
        std::printf("  %s: fog %s (%s)\n", c.file, f->controller.c_str(), f->reason.c_str());
        CHECK_EQ(f->controller, std::string(c.controller));
        CHECK_EQ(f->reason, std::string(c.reason));
        CHECK_EQ(f->fog.enabled, uint32_t(1));
        CHECK_NEAR(f->fog.end, c.end, 1e-3);
        CHECK_NEAR(f->fog.far_z, c.far_z, 1e-3);
        CHECK_NEAR(f->fog.color[0] * 255, c.r, 1e-3);
    }
}

int main() {
    if (!have_data()) {
        std::printf("SKIP: %s not found (git submodule update --init third_party/left4dead2_decompiled_maps)\n",
                    path_of(kMaps[0].file).c_str());
        return 77;
    }
    return t::run_all();
}

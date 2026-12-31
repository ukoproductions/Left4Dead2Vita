// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// mapconv: convert one of the game's compiled maps (or a region of it) into Vita runtime files.
//
//   mapconv <map name | path/to/map.bsp> [--bbox x0,y0,z0,x1,y1,z1] [--name NAME] [-o OUTDIR]
//           [--game-dir DIR] [--mod left4dead2] [--addons] [--tex-max N] [--chunk N]
//           [--spawn x,y,z,yaw] [--no-textures] [--no-collision] [--no-sky] [--no-props] ...
//
// Everything comes from the user's own .bsp (task 16b, docs/SPEC_maps.md): drawn faces and
// displacements with their lightmaps, collision brushes, entities, static props. A map name is
// found as maps/<name>.bsp through the game's search paths (and add-ons with --addons), and the
// map's lump files maps/<name>_l_<n>.lmp are applied as the engine does.
//
// Writes OUTDIR/maps/NAME.vmap, NAME.vnav and OUTDIR/textures/<texture>.vtex
// (default OUTDIR: <repo>/assets/converted, which is git-ignored).
// Exit codes: 0 ok, 1 usage, 2 input error, 3 write error.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "bodies.h"
#include "assets.h"
#include "envmap.h"
#include "bsp.h"
#include "bspmesh.h"
#include "gamefs.h"
#include "ice.h"
#include "game/vscript.h"
#include "mesh.h"
#include "props.h"
#include "rope.h"
#include "rope_texture.h"
#include "proplight.h"
#include <memory>
#include "vmap_reader.h"
#include "lampfile.h"
#include "vlgt_format.h"
#include "vsurf_format.h"
#include "vteam_format.h"
#include "water.h"
#include "breakmodels.h"
#include "fog.h"
#include "nav.h"
#include "spawnpick.h"
#include "vmap_writer.h"
#include "chr_writer.h"
#include "infected_material.h"
#include "vmf.h"
#include "vmt.h"
#include "vtf.h"

#ifndef L4D2CONV_DEFAULT_GAME_DIR
#define L4D2CONV_DEFAULT_GAME_DIR ""
#endif
#ifndef L4D2CONV_DEFAULT_OUT_DIR
#define L4D2CONV_DEFAULT_OUT_DIR "assets/converted"
#endif

namespace fs = std::filesystem;

namespace {

void usage() {
    std::fprintf(stderr,
                 "usage: mapconv <map name | path/to/map.bsp> [options]\n"
                 "  --bbox x0,y0,z0,x1,y1,z1  only this region (debugging; default: whole map)\n"
                 "  --light-only              only the model lighting file (maps/NAME.vlgt) for a map converted before\n"
                 "  --surf-only               only the surface and water files (maps/NAME.vsurf: impact decals and footsteps;\n"
                 "                            maps/NAME.vwtr and the water's textures); quick, the .vmap is not written\n"
                 "  --fog-only                only the fog of a map converted before, put right in its .vmap; quick\n"
                 "  --teams-only              only maps/NAME.vteam, the walls that stop the infected alone; quick\n"
                 "  --name NAME               output name (default: the map name)\n"
                 "  -o OUTDIR                 output root (default " L4D2CONV_DEFAULT_OUT_DIR ")\n"
                 "  --game-dir DIR            game root (default $L4D2_GAME_DIR or the build default)\n"
                 "  --mod NAME                default left4dead2\n"
                 "  --addons                  also search add-ons (addons/, addonlist.txt) for the map\n"
                 "  --tex-max N               largest texture side kept in .vtex (default 512)\n"
                 "  --chunk N                 render chunk size in Source units (default 512)\n"
                 "  --spawn x,y,z,yaw         camera start (eye position); default: survivor spawn in region\n"
                 "  --no-textures             skip game assets (flat colours, 512x512 UV space)\n"
                 "  --no-collision            omit collision brushes\n"
                 "  --list-maps               print the install's map names (maps/*.bsp) and exit\n"
                 "  --no-nav                  skip the navigation mesh (<name>.vnav)\n"
                 "  --no-sky                  omit the 2D skybox (worldspawn skyname)\n"
                 "  --no-fog                  omit distance fog and far clip (env_fog_controller)\n"
                 "  --no-lightmaps            no baked lighting\n"
                 "  --no-props                omit studio-model props (prop_static, prop_dynamic, ...)\n"
                 "  --baked-props             bake props into the world mesh (before task 16b-2 phase B)\n"
                 "                            instead of storing each model once with placed instances\n"
                 "  --no-lump-files           ignore maps/<name>_l_<n>.lmp\n"
                 "  --chunk-verts N           max vertices per render chunk (default 65536)\n");
}

bool parse_list(const std::string& s, std::vector<double>& v) {
    std::string t = s;
    std::replace(t.begin(), t.end(), ',', ' ');
    return vmf::parse_numbers(t, v);
}

bool write_file(const fs::path& p, const std::vector<uint8_t>& d, std::string* err) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary);
    if (!f.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()))) {
        if (err) *err = "cannot write " + p.string();
        return false;
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // the converter window shows each line as it comes
#endif
    std::string in, name, out_dir = L4D2CONV_DEFAULT_OUT_DIR, game_dir, mod = "left4dead2";
    if (const char* e = std::getenv("L4D2_GAME_DIR")) game_dir = e;
    if (game_dir.empty()) game_dir = L4D2CONV_DEFAULT_GAME_DIR;
    mesh::BuildOptions bopt;
    vmapw::Options vopt;
    vmapw::Input vin;
    int tex_max = 512;
    bool textures = true;
    bool sky = true;
    bool fog = true;
    bool with_props = true;
    bool baked_props = false;
    bool lightmaps = true;
    bool light_only = false;  // v0.50: only maps/<name>.vlgt
    bool surf_only = false;   // v0.50.1: only maps/<name>.vsurf
    bool fog_only = false;    // v1.0.0: only the fog in maps/<name>.vmap
    bool teams_only = false;  // v1.1.0: only maps/<name>.vteam
    bool use_nav = true;
    bool addons = false;
    bool lump_files = true;
    bool list_maps = false;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) { std::fprintf(stderr, "%s needs a value\n", a.c_str()); std::exit(1); }
            return argv[++i];
        };
        std::vector<double> v;
        if (a == "--bbox") {
            if (!parse_list(next(), v) || v.size() != 6) { std::fprintf(stderr, "bad --bbox\n"); return 1; }
            vmf::Bounds b;
            b.lo = {std::min(v[0], v[3]), std::min(v[1], v[4]), std::min(v[2], v[5])};
            b.hi = {std::max(v[0], v[3]), std::max(v[1], v[4]), std::max(v[2], v[5])};
            bopt.bbox = b;
        } else if (a == "--name") name = next();
        else if (a == "-o") out_dir = next();
        else if (a == "--game-dir") game_dir = next();
        else if (a == "--mod") mod = next();
        else if (a == "--tex-max") tex_max = std::atoi(next().c_str());
        else if (a == "--chunk") vopt.chunk_size = std::atof(next().c_str());
        else if (a == "--spawn") {
            if (!parse_list(next(), v) || v.size() != 4) { std::fprintf(stderr, "bad --spawn\n"); return 1; }
            vin.spawn = vmapw::Spawn{{v[0], v[1], v[2]}, v[3]};
        } else if (a == "--no-textures") textures = false;
        else if (a == "--no-sky") sky = false;
        else if (a == "--no-fog") fog = false;
        else if (a == "--no-lightmaps") lightmaps = false;
        else if (a == "--no-props") with_props = false;
        else if (a == "--light-only") light_only = true;
        else if (a == "--surf-only") surf_only = true;
        else if (a == "--fog-only") fog_only = true;
        else if (a == "--teams-only") teams_only = true;
        else if (a == "--baked-props") baked_props = true;
        else if (a == "--chunk-verts") vopt.max_chunk_vertices = static_cast<uint32_t>(std::atoi(next().c_str()));
        else if (a == "--no-collision") vopt.collision = false;
        else if (a == "--addons") addons = true;
        else if (a == "--no-lump-files") lump_files = false;
        else if (a == "--no-nav") use_nav = false;
        else if (a == "--list-maps") list_maps = true;
        else if (a == "-h" || a == "--help") { usage(); return 0; }
        else if (!a.empty() && a[0] == '-') { std::fprintf(stderr, "unknown option %s\n", a.c_str()); usage(); return 1; }
        else if (in.empty()) in = a;
        else { usage(); return 1; }
    }
    if (list_maps) {
        // One name a line, sorted.
        gamefs::GameFS gfs;
        std::string err;
        if (!gfs.mount_gameinfo(game_dir, mod, &err)) {
            std::fprintf(stderr, "game filesystem: %s\n", err.c_str());
            return 2;
        }
        for (const std::string& n : gfs.map_names()) std::printf("%s\n", n.c_str());
        return 0;
    }
    if (in.empty()) { usage(); return 1; }
    // "c1m1_hotel", "maps/c1m1_hotel.bsp" or a path: the map's base name.
    std::string base;
    {
        const auto u = fs::u8path(in).filename().u8string();
        base.assign(u.begin(), u.end());
    }
    if (base.size() > 4 && base.compare(base.size() - 4, 4, ".bsp") == 0) base.resize(base.size() - 4);
    if (name.empty()) name = base;

    using clock = std::chrono::steady_clock;
    auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    const auto t0 = clock::now();
    gamefs::GameFS gfs;
    bool gfs_ok = false;
    std::string gfs_err;
    if (!game_dir.empty()) {
        gfs_ok = gfs.mount_gameinfo(game_dir, mod, &gfs_err);
        int n_addons = 0;
        if (gfs_ok && addons && !gfs.mount_addons(game_dir, mod, &n_addons, &gfs_err)) {
            std::fprintf(stderr, "add-ons: %s\n", gfs_err.c_str());
            return 2;
        }
    }

    // The map: a file given by path, else maps/<name>.bsp through the search paths.
    std::vector<uint8_t> bsp_bytes;
    std::string bsp_source;
    std::error_code fec;
    const bool is_file = fs::is_regular_file(in, fec);
    if (is_file) {
        std::ifstream f(in, std::ios::binary);
        bsp_bytes.assign(std::istreambuf_iterator<char>(f), {});
        bsp_source = in;
    } else if (!gfs_ok || !gfs.read("maps/" + base + ".bsp", bsp_bytes, &bsp_source)) {
        std::fprintf(stderr, "%s: no such file, and maps/%s.bsp not found in the game%s\n", in.c_str(), base.c_str(),
                     gfs_ok ? "" : (" (" + (gfs_err.empty() ? std::string("no game dir") : gfs_err) + ")").c_str());
        return 2;
    }
    // Lump files ([SDK] "<map>_l_<n>.lmp"): looked up like the map, in index order; a later one
    // replaces an earlier one for the same lump.
    std::vector<bsp::LumpFile> patches;
    if (lump_files)
        for (int n = 0; n < 128; ++n) {
            const std::string rel = "maps/" + base + "_l_" + std::to_string(n) + ".lmp";
            std::vector<uint8_t> lb;
            std::string src;
            bool got = false;
            if (is_file) {
                const fs::path beside = fs::path(in).parent_path() / (base + "_l_" + std::to_string(n) + ".lmp");
                if (fs::is_regular_file(beside, fec)) {
                    std::ifstream f(beside, std::ios::binary);
                    lb.assign(std::istreambuf_iterator<char>(f), {});
                    src = beside.string();
                    got = true;
                }
            }
            if (!got && gfs_ok) got = gfs.read(rel, lb, &src);
            if (!got) continue;
            bsp::LumpFile lf;
            std::string lerr;
            if (!bsp::parse_lump_file(lb, &lf, &lerr)) {
                std::printf("lump file       %s: %s (ignored)\n", src.c_str(), lerr.c_str());
                continue;
            }
            std::printf("lump file       %s: lump %d, %zu bytes, revision %d\n", src.c_str(), lf.id, lf.data.size(), lf.revision);
            patches.push_back(std::move(lf));
        }
    bsp::Map bmap;
    try {
        bmap = bsp::load_memory(bsp_bytes, bsp_source, &patches);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s: %s\n", bsp_source.c_str(), e.what());
        return 2;
    }
    bsp_bytes.clear();
    bsp_bytes.shrink_to_fit();
    // v1.1.0 the walls that stand in the way of some only (maps/<name>.vteam); none: no file.
    auto write_teams = [&]() -> int {
        std::vector<vmapfmt::Plane> planes;
        std::vector<vteamfmt::Brush> brushes;
        std::vector<vteamfmt::Box> boxes;
        for (const bspmesh::BrushEntity& be : bspmesh::brush_entities(bmap)) {
            const bool clip = be.classname == "func_playerinfected_clip", charge = be.classname == "func_block_charge";
            if (!clip && !charge) continue;
            vmf::Bounds all;
            all.lo = {1e30, 1e30, 1e30};
            all.hi = {-1e30, -1e30, -1e30};
            for (int bi : bmap.model_brushes(be.model)) {
                bspmesh::PlacedBrush pb;
                if (!bspmesh::place_brush(bmap, bi, be, &pb)) continue;
                all.lo = {std::min(all.lo.x, pb.box.lo.x), std::min(all.lo.y, pb.box.lo.y), std::min(all.lo.z, pb.box.lo.z)};
                all.hi = {std::max(all.hi.x, pb.box.hi.x), std::max(all.hi.y, pb.box.hi.y), std::max(all.hi.z, pb.box.hi.z)};
                if (!clip) continue;
                vteamfmt::Brush b{};
                b.first_plane = static_cast<uint32_t>(planes.size());
                b.plane_count = static_cast<uint32_t>(pb.planes.size());
                b.entity = be.entity;
                for (int k = 0; k < 3; ++k) {
                    b.mn[k] = static_cast<float>(k == 0 ? pb.box.lo.x : k == 1 ? pb.box.lo.y : pb.box.lo.z);
                    b.mx[k] = static_cast<float>(k == 0 ? pb.box.hi.x : k == 1 ? pb.box.hi.y : pb.box.hi.z);
                }
                for (const geom::Plane& p : pb.planes)
                    planes.push_back({{static_cast<float>(p.n.x), static_cast<float>(p.n.y), static_cast<float>(p.n.z)}, static_cast<float>(p.d)});
                brushes.push_back(b);
            }
            if (charge && all.lo.x <= all.hi.x)
                boxes.push_back({{static_cast<float>(all.lo.x), static_cast<float>(all.lo.y), static_cast<float>(all.lo.z)},
                                 {static_cast<float>(all.hi.x), static_cast<float>(all.hi.y), static_cast<float>(all.hi.z)}});
        }
        // What the infected alone see on the walls.
        std::vector<vteamfmt::Mark> marks;
        std::vector<vteamfmt::Corner> corners;
        auto mark_faces = [&](const bspmesh::BrushEntity& be) {
            const bsp::Model& md = bmap.models[static_cast<size_t>(be.model)];
            for (int fi = md.first_face; fi < md.first_face + md.num_faces; ++fi) {
                const bsp::Face& f = bmap.faces[static_cast<size_t>(fi)];
                if (f.texinfo < 0 || static_cast<size_t>(f.texinfo) >= bmap.texinfo_material.size()) continue;
                const std::string& mat = bmap.texinfo_material[static_cast<size_t>(f.texinfo)];
                const uint32_t kind = mat == "tools/climb_versus" ? vteamfmt::kClimb : mat == "tools/climb_alpha" ? vteamfmt::kClimbAlpha : mat == "tools/wrongway" ? vteamfmt::kWrongWay
                                                                                                                                                                          : vteamfmt::kMarkKinds;
                if (kind == vteamfmt::kMarkKinds) continue;
                const bsp::TexInfo& ti = bmap.texinfo[static_cast<size_t>(f.texinfo)];
                if (ti.texdata < 0 || static_cast<size_t>(ti.texdata) >= bmap.texdata.size()) continue;
                const bsp::TexData& td = bmap.texdata[static_cast<size_t>(ti.texdata)];
                std::vector<vmf::Vec3> poly = bsp::face_polygon(bmap, f);
                if (poly.size() < 3 || poly.size() > 64 || td.width < 1 || td.height < 1) continue;
                std::reverse(poly.begin(), poly.end());  // counter-clockwise from the front, as the .vmap's faces
                marks.push_back({be.entity, kind, static_cast<uint32_t>(corners.size()), static_cast<uint32_t>(poly.size())});
                for (const vmf::Vec3& p : poly) {
                    const vmf::Vec3 w = be.place(p);
                    vteamfmt::Corner c{{static_cast<float>(w.x), static_cast<float>(w.y), static_cast<float>(w.z)}, {0, 0}};
                    for (int k = 0; k < 2; ++k)
                        c.uv[k] = static_cast<float>((p.x * ti.tex[k][0] + p.y * ti.tex[k][1] + p.z * ti.tex[k][2] + ti.tex[k][3]) / (k ? td.height : td.width));
                    corners.push_back(c);
                }
            }
        };
        mark_faces(bspmesh::BrushEntity());  // the world's own
        for (const bspmesh::BrushEntity& be : bspmesh::brush_entities(bmap))
            if (be.model > 0) mark_faces(be);
        const fs::path file = fs::path(out_dir) / "maps" / (name + ".vteam");
        std::error_code ec;
        if (brushes.empty() && boxes.empty() && marks.empty()) {
            fs::remove(file, ec);
            std::printf("team walls      none\n");
            return 0;
        }
        std::vector<uint8_t> b(sizeof(vteamfmt::Header) + planes.size() * sizeof planes[0] + brushes.size() * sizeof brushes[0] + boxes.size() * sizeof(vteamfmt::Box) +
                               marks.size() * sizeof marks[0] + corners.size() * sizeof corners[0]);
        vteamfmt::Header h{};
        std::memcpy(h.magic, vteamfmt::kMagic, 4);
        h.version = vteamfmt::kVersion;
        h.plane_count = static_cast<uint32_t>(planes.size());
        h.brush_count = static_cast<uint32_t>(brushes.size());
        h.box_count = static_cast<uint32_t>(boxes.size());
        h.mark_count = static_cast<uint32_t>(marks.size());
        h.corner_count = static_cast<uint32_t>(corners.size());
        uint8_t* to = b.data();
        auto put = [&](const void* from, size_t n) { if (n) std::memcpy(to, from, n); to += n; };
        put(&h, sizeof h);
        put(planes.data(), planes.size() * sizeof planes[0]);
        put(brushes.data(), brushes.size() * sizeof brushes[0]);
        put(boxes.data(), boxes.size() * sizeof(vteamfmt::Box));
        put(marks.data(), marks.size() * sizeof marks[0]);
        put(corners.data(), corners.size() * sizeof corners[0]);
        vteamfmt::View v;
        std::string err;
        if (!vteamfmt::parse(b.data(), b.size(), &v)) { std::fprintf(stderr, "internal error: written .vteam fails validation\n"); return 3; }
        if (!write_file(file, b, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
        std::printf("team walls      %zu brushes for the infected, %zu boxes against charges, %zu marks they see, %zu bytes\n", brushes.size(), boxes.size(), marks.size(), b.size());
        return 0;
    };
    if (!fog_only && !light_only && !surf_only)
        if (const int bad = write_teams(); bad || teams_only) return bad;
    // v1.0.0 a map converted before the fog's strength was read: its fog is put right in the file as it is. A file
    // that is right already is not touched, so that nobody copies it to the Vita again for nothing.
    if (fog_only) {
        const auto fc = fog::pick(bsp::entity_map(bmap), std::nullopt);
        const vmapfmt::Fog want = fc ? fc->fog : vmapfmt::Fog{};
        const fs::path file = fs::path(out_dir) / "maps" / (name + ".vmap");
        vmapfmt::VmapHeader h;
        std::fstream io(file, std::ios::in | std::ios::out | std::ios::binary);
        if (!io || !io.read(reinterpret_cast<char*>(&h), sizeof h) || std::memcmp(h.magic, vmapfmt::kVmapMagic, 4) != 0 || h.version != vmapfmt::kVmapVersion) {
            std::fprintf(stderr, "%s.vmap: missing, or made by another version: convert the map\n", name.c_str());
            return 2;
        }
        if (std::memcmp(&h.fog, &want, sizeof want) == 0) {
            std::printf("fog             %s: right already\n", name.c_str());
            return 0;
        }
        io.seekp(offsetof(vmapfmt::VmapHeader, fog));
        io.write(reinterpret_cast<const char*>(&want), sizeof want);
        io.close();
        if (!io) {
            std::fprintf(stderr, "%s.vmap: can't be written\n", name.c_str());
            return 2;
        }
        std::printf("fog             %s: colour %.0f %.0f %.0f -> %.0f %.0f %.0f\n", name.c_str(), h.fog.color[0] * 255, h.fog.color[1] * 255, h.fog.color[2] * 255,
                    want.color[0] * 255, want.color[1] * 255, want.color[2] * 255);
        return 0;
    }
    // v0.53.6 [Data] the Last Stand update's map fixes (mapspawn.nut -> anv_mapfixes.nut) spawn
    // props and decals when the round starts. The engine on the Vita makes no entities at run
    // time, so the same scripts run here and what they spawn is written into the map's entities
    // (the Vita still runs the scripts for their clips and triggers; its SpawnEntityFromTable
    // then leaves these classes alone).
    if (gfs_ok) {
        static gamefs::GameFS* s_gfs = nullptr;
        static std::string* s_ents = nullptr;
        static int s_props = 0, s_decals = 0;
        s_gfs = &gfs;
        s_ents = &bmap.entities;
        s_props = s_decals = 0;
        vscript::Host h;
        h.log = [](const char*) {};
        h.read_file = [](const char* rel, std::string* out) {
            std::vector<uint8_t> b;
            const std::string base = std::string("scripts/vscripts/") + rel;
            if (s_gfs->read(base, b)) {
                out->assign(b.begin(), b.end());
                return true;
            }
            if (base.size() > 4 && s_gfs->read(base.substr(0, base.size() - 4) + ".nuc", b)) {
                ice::decrypt_thin(b, ice::kNucKey);
                out->assign(b.begin(), b.end());
                return true;
            }
            return false;
        };
        h.spawn_entity = [](const char* cls, const char* kv) {
            const std::string c = cls;
            const bool prop = c.rfind("prop_", 0) == 0;
            if (!prop && c != "infodecal") return;
            *s_ents += std::string("{\n\"classname\" \"") + cls + "\"\n" + kv + "}\n";
            ++(prop ? s_props : s_decals);
        };
        if (h.init(nullptr)) {
            h.set_map(name.c_str(), 1);
            h.run_file("mapspawn", 0);
            h.run_file("anv_mapfixes", 0);  // mapspawn's EntFire("worldspawn", "RunScriptFile", ...)
            h.run_file_into(name.c_str(), "MapScript");
            h.fire_event("round_start");
            h.fire_event("round_start_post_nav");
            h.fire_event("player_connect_full", "{ userid = 1 }");
            if (s_props || s_decals) std::printf("map fixes       %d props, %d decals added (update's anv_mapfixes.nut)\n", s_props, s_decals);
        }
    }
    const vmf::Map map = bsp::entity_map(bmap);
    std::printf("input           %s (%s, revision %d) -> %s\n", in.c_str(), bsp_source.c_str(), bmap.map_revision, name.c_str());
    std::printf("entities        %zu (%zu static props)\n", map.entities.size(), bmap.static_props.size());

    // Drawn surfaces: faces and displacements with their lightmaps (tasks 12, 16b).
    mesh::Mesh m;
    double lm_exposure = 1.0;
    std::unique_ptr<proplight::Lighting> prop_lighting;
    {
        std::string perr;
        if (gfs_ok && !gfs.add_pakfile(bmap.pakfile, base + ".bsp pakfile", &perr)) std::printf("pakfile         %s\n", perr.c_str());
        bspmesh::Options lo;
        lo.bbox = bopt.bbox;
        lo.lightmaps = lightmaps;  // (surf_only too: the water is lit by them)
        lo.most = bspmesh::most_exposure(map);
        // 0.55.13: faces are left out only when their material is never seen by a survivor
        // ([Bin] L4D2's teams: 2 survivors, 3 infected; the proxies' PlayerTeam compares with it).
        std::map<std::string, bool> hidden_cache;
        if (gfs_ok)
            lo.hidden = [&](const std::string& mat) {
                const auto it = hidden_cache.find(mat);
                if (it != hidden_cache.end()) return it->second;
                const vmt::Loader loader{&gfs};
                const bool h = loader.load(mat).hidden_from(2);
                hidden_cache.emplace(mat, h);
                return h;
            };
        bspmesh::Stats ls;
        bspmesh::add_faces(bmap, lo, m, ls);
        std::printf("faces           %zu (%zu lit, %zu fullbright; %zu luxels; %zu brush entity models), skipped %zu flags (nodraw, sky, hint, skip, trigger), %zu never seen by a survivor, %zu degenerate or outside --bbox\n",
                    ls.faces, ls.lit, ls.fullbright, ls.luxels, ls.brush_models, ls.skipped_flags, ls.skipped_tool, ls.outside);
        std::printf("displacements   %zu (%zu lit, %zu failed)\n", ls.disp_surfaces, ls.disp_lit, ls.disp_unmatched);
        std::printf("no cluster      %zu world faces, %zu brush entity faces, %zu displacement triangles (always drawn)\n",
                    ls.no_cluster_world, ls.no_cluster_entity, ls.no_cluster_disp);
        if (lightmaps) std::printf("lighting        p90 %.3f, p99.9 %.3f linear; the map's exposure goes to %.1f, stored at %.2f\n", ls.p90, ls.p999, lo.most, ls.exposure);
        lm_exposure = ls.exposure;
        if (lightmaps && textures && gfs_ok && !surf_only) prop_lighting = std::make_unique<proplight::Lighting>(bmap, gfs, bopt.bbox);
    }
    // v0.50: model lighting (maps/<name>.vlgt): every leaf ambient sample with the world lights
    // folded in, at the map's exposure, for characters and animated props.
    // v0.50 --light-only writes just this file.
    auto write_vlgt = [&]() -> int {
        std::string err;
        const fs::path vlgt_path = fs::path(out_dir) / "maps" / (name + ".vlgt");
        const auto tl0 = std::chrono::steady_clock::now();
        std::vector<vlgtfmt::Leaf> leaves;
        std::vector<vlgtfmt::Sample> samples;
        size_t outside = 0;
        if (prop_lighting && bsp::cluster_count(bmap) > 0 && bmap.leaf_cluster.size() == bmap.leaf_ambient.size()) {
            leaves.resize(bmap.leaf_ambient.size());
            for (size_t li = 0; li < bmap.leaf_ambient.size(); ++li) {
                vlgtfmt::Leaf& L = leaves[li];
                L.first = static_cast<uint32_t>(samples.size());
                const auto& ia = bmap.leaf_ambient[li];
                for (uint32_t k = 0; k < ia[0] && ia[1] + k < bmap.ambient_samples.size(); ++k) {
                    const vmf::Vec3 p = bmap.ambient_samples[ia[1] + k].pos;
                    if (bopt.bbox && (p.x < bopt.bbox->lo.x - 256 || p.y < bopt.bbox->lo.y - 256 || p.z < bopt.bbox->lo.z - 256 ||
                                      p.x > bopt.bbox->hi.x + 256 || p.y > bopt.bbox->hi.y + 256 || p.z > bopt.bbox->hi.z + 256)) {
                        ++outside;
                        continue;
                    }
                    // The cube at the sample's own position (its leaf: the sample alone weighs
                    // most there) with the lights it sees.
                    float cube[6][3], boosted[6][3];
                    if (!prop_lighting->light_cube(p, cube, boosted)) continue;
                    vlgtfmt::Sample sm{};
                    sm.pos[0] = static_cast<int16_t>(std::lround(std::clamp(p.x, -32768.0, 32767.0)));
                    sm.pos[1] = static_cast<int16_t>(std::lround(std::clamp(p.y, -32768.0, 32767.0)));
                    sm.pos[2] = static_cast<int16_t>(std::lround(std::clamp(p.z, -32768.0, 32767.0)));
                    for (int f = 0; f < 6; ++f)
                        for (int c = 0; c < 3; ++c) {
                            sm.cube[f][c] = bspmesh::tonemap(cube[f][c] * lm_exposure);
                            sm.boosted[f][c] = bspmesh::tonemap(boosted[f][c] * lm_exposure);
                        }
                    samples.push_back(sm);
                }
                L.count = static_cast<uint32_t>(samples.size()) - L.first;
            }
        }
        if (samples.empty()) {
            fs::remove(vlgt_path, fec);
            std::printf("model lighting  none\n");
        } else {
            std::vector<uint8_t> b(sizeof(vlgtfmt::Header) + leaves.size() * sizeof(vlgtfmt::Leaf) + samples.size() * sizeof(vlgtfmt::Sample));
            vlgtfmt::Header hd{};
            std::memcpy(hd.magic, vlgtfmt::kMagic, 4);
            hd.version = vlgtfmt::kVersion;
            hd.leaf_count = static_cast<uint32_t>(leaves.size());
            hd.sample_count = static_cast<uint32_t>(samples.size());
            std::memcpy(b.data(), &hd, sizeof hd);
            std::memcpy(b.data() + sizeof hd, leaves.data(), leaves.size() * sizeof(vlgtfmt::Leaf));
            std::memcpy(b.data() + sizeof hd + leaves.size() * sizeof(vlgtfmt::Leaf), samples.data(), samples.size() * sizeof(vlgtfmt::Sample));
            vlgtfmt::View lv;
            const char* lerr = nullptr;
            if (!vlgtfmt::parse(b.data(), b.size(), &lv, &lerr)) {
                std::fprintf(stderr, "internal error: written .vlgt fails validation: %s\n", lerr);
                return 3;
            }
            if (!write_file(vlgt_path, b, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
            std::printf("model lighting  %zu light samples in %zu leaves (%zu outside the region), %zu bytes, %.1f s\n", samples.size(),
                        leaves.size(), outside, b.size(),
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - tl0).count());
        }
        return 0;
    };
    if (light_only) return write_vlgt();
    std::vector<props::CollisionHull> prop_hulls;
    props::Instances prop_instances;
    physconv::Bodies bodies;  // v1.1.0 maps/<name>.vphys
    // v0.65.0 the surfaces the map's collision planes are made of (maps/<name>.vsurf).
    breakmodels::Surfaces surfs;
    const bool surfs_ok = gfs_ok && surfs.load(gfs);
    breakmodels::SurfaceTable surf_table(surfs);
    for (const char* n : {"default", "water", "wade", "ladder"}) surf_table.id(n);  // the footsteps use these by name
    if (with_props && textures && gfs_ok) {
        props::Options po;
        po.surfaces = surfs_ok ? &surf_table : nullptr;
        po.bbox = bopt.bbox;
        po.lighting = prop_lighting.get();
        po.exposure = lm_exposure;
        // Visibility (task 16b-2): static props use their compiled leaf list (sprp), other
        // props the leaves their world bounds touch.
        po.clusters = [&bmap](const vmf::Entity& e, const vmf::Bounds& wb) {
            for (const auto& kv : e.keys)
                if (kv.key == "_sprp_index") {
                    const size_t i = static_cast<size_t>(std::strtoul(kv.value.c_str(), nullptr, 10));
                    if (i < bmap.static_props.size()) {
                        const bsp::Map::StaticProp& sp = bmap.static_props[i];
                        std::vector<int> leaves;
                        for (int k = 0; k < sp.leaf_count; ++k) {
                            const size_t li = static_cast<size_t>(sp.first_leaf + k);
                            if (li < bmap.static_prop_leaves.size()) leaves.push_back(bmap.static_prop_leaves[li]);
                        }
                        return bsp::leaf_clusters(bmap, leaves);
                    }
                }
            return wb.valid() ? bsp::leaf_clusters(bmap, bsp::leaves_in_box(bmap, wb)) : std::vector<uint16_t>{};
        };
        // Settling physics props needs the world's solid surfaces: the compiled brushes of the
        // world and of the solid brush entities, and the displacements' triangles.
        settle::World solids;
        auto add_brushes = [&](const std::vector<int>& list, const bspmesh::BrushEntity& at) {
            for (int bi : list) {
                const bsp::Brush& br = bmap.brushes[static_cast<size_t>(bi)];
                if (!(br.contents & (bsp::CONTENTS_SOLID | bsp::CONTENTS_WINDOW | bsp::CONTENTS_GRATE))) continue;
                std::vector<phy::Plane> planes;
                for (int k2 = 0; k2 < br.num_sides; ++k2) {
                    const bsp::Plane& pl = bmap.planes[bmap.sides[static_cast<size_t>(br.first_side + k2)].plane];
                    const vmf::Vec3 pn = at.turn(pl.n);
                    planes.push_back({pn, pl.d + geom::dot(pn, at.origin)});
                }
                solids.add(std::move(planes));
            }
        };
        add_brushes(bmap.world_brushes(), {});
        for (const vmf::Entity& e : map.entities) {
            static const std::set<std::string> kSolid = {"func_brush", "func_breakable", "func_breakable_surf", "func_wall", "func_wall_toggle",
                                                         "func_door", "func_door_rotating", "func_movelinear", "func_elevator", "func_button", "func_button_timed", "func_platrot",
                                                         "func_tracktrain", "func_tanktrain", "func_lod", "func_physbox"};
            const std::string mdl(e.get("model"));
            if (!kSolid.count(e.classname) || mdl.size() < 2 || mdl[0] != '*') continue;
            if (e.classname == "func_brush" && (e.get("Solidity") == "1" || (e.get("StartDisabled") == "1" && e.get("Solidity") != "2"))) continue;
            bspmesh::BrushEntity at;
            bspmesh::set_placement(&at, e);
            add_brushes(bmap.model_brushes(std::atoi(mdl.c_str() + 1)), at);
        }
        for (const mesh::Face& f : m.faces)
            if (f.kind == mesh::FaceKind::Displacement && f.idx.size() == 3)
                solids.tris.push_back({{m.verts[f.idx[0]], m.verts[f.idx[1]], m.verts[f.idx[2]]}});
        po.solids = &solids;
        props::Stats pst;
        const size_t faces_before = m.faces.size();
        if (!baked_props) po.instances = &prop_instances;
        if (!baked_props && surfs_ok) po.bodies = &bodies;
        props::add_props(map, gfs, po, m, pst, &prop_hulls);
        std::printf("prop collision  %zu hulls from %zu props (%zu without .phy, %zu doors/non-solid/ragdolls, %zu small debris, %zu bad hulls)\n",
                    pst.coll_hulls, pst.coll_props, pst.coll_no_phy, pst.coll_not_solid, pst.coll_debris, pst.coll_bad_hulls);
        std::printf("props           %zu placed (%zu triangles), %zu outside region, %zu start disabled, %zu failed, %zu meshes untextured\n",
                    pst.placed, pst.triangles, pst.outside, pst.disabled, pst.failed, pst.unresolved_materials);
        if (!baked_props)
            std::printf("                %zu instanced (%zu models), %zu baked (over 65536 vertices); %zu vertex colour conflicts\n", pst.instanced,
                        prop_instances.models.size(), pst.placed - pst.instanced, prop_instances.color_conflicts);
        std::vector<std::pair<size_t, std::string>> heavy;
        for (const auto& [mdl_name, n] : pst.tris_by_model) heavy.push_back({n, mdl_name});
        std::sort(heavy.rbegin(), heavy.rend());
        for (size_t i = 0; i < heavy.size() && i < 6; ++i) std::printf("                %7zu tris  %s\n", heavy[i].first, heavy[i].second.c_str());
        std::printf("                %zu awake physics props came to rest (%zu moved, %zu still moving), %zu left alone; %zu debris props without collision\n",
                    pst.settled, pst.settled_moved, pst.settle_restless, pst.settle_left, pst.coll_debris_flag);
        if (prop_lighting) {
            std::printf("prop lighting   %zu baked (.vhv), %zu engine-lit (ambient cube + world lights), %zu unlit\n", prop_lighting->baked,
                        prop_lighting->ambient, prop_lighting->unlit);
            std::printf("                %zu world lights; checks: ground / baked prop beside it %.2f (%zu props), baked / engine-lit %.2f (%zu props)\n",
                        bmap.worldlights.size(), prop_lighting->ground_check_ratio, prop_lighting->ground_check_props, prop_lighting->engine_check_ratio,
                        prop_lighting->engine_check_props);
        }
        std::printf("                %zu entity props breakable (health from prop_data or their key); %zu break pieces placed, %zu not placed\n",
                    pst.breakable, pst.break_pieces, pst.break_pieces_failed);
        if (pst.unseen || pst.lit_elsewhere)
            std::printf("                %zu never drawn (render mode), %zu lit from their \"lightingorigin\"\n", pst.unseen, pst.lit_elsewhere);
        for (const auto& [cls, n] : pst.by_class) std::printf("                %-30s %zu\n", cls.c_str(), n);
        for (const std::string& f : pst.failures) std::printf("  prop failed: %s\n", f.c_str());
        (void)faces_before;
        // v1.1.0 the brush entities that the physics moves, too. [SDK] vbsp's ConvertModelToPhysCollide: their weight is
        // that of their material.
        for (const vmf::Entity& e : map.entities) {
            const std::string mdl(e.get("model"));
            if (!po.bodies || e.classname.rfind("func_physbox", 0) != 0 || mdl.size() < 2 || mdl[0] != '*' || e.get("_ent_index").empty()) continue;
            bspmesh::BrushEntity at;
            bspmesh::set_placement(&at, e);
            phy::Collision c;
            c.solid_count = 1;
            double cubic = 0;
            std::string of;
            for (int bi : bmap.model_brushes(std::atoi(mdl.c_str() + 1))) {
                const bsp::Brush& br = bmap.brushes[static_cast<size_t>(bi)];
                std::vector<phy::Plane> planes;
                for (int k = 0; k < br.num_sides; ++k) {
                    const bsp::Plane& pl = bmap.planes[bmap.sides[static_cast<size_t>(br.first_side + k)].plane];
                    const vmf::Vec3 pn = at.turn(pl.n);
                    planes.push_back({pn, pl.d + geom::dot(pn, at.origin)});
                    const int ti = bmap.sides[static_cast<size_t>(br.first_side + k)].texinfo;
                    if (!of.empty() || ti < 0 || static_cast<size_t>(ti) >= bmap.texinfo_material.size()) continue;
                    const std::string& mn = bmap.texinfo_material[static_cast<size_t>(ti)];
                    if (mn.rfind("tools/", 0) == 0) continue;
                    vmt::Loader vl;
                    vl.fs = &gfs;
                    const vmt::Material mt = vl.load(mn);
                    const auto sp = mt.params.find("$surfaceprop");
                    if (sp != mt.params.end()) of = sp->second;
                }
                phy::Hull h;
                if (!physconv::hull_of(planes, &h)) continue;
                cubic += physconv::volume_of(h);
                c.hulls.push_back(std::move(h));
            }
            char text[160];
            std::snprintf(text, sizeof text, "solid {\n\"mass\" \"%f\"\n\"surfaceprop\" \"%s\"\n}\n", std::max(1.0, cubic * 1.6387064e-5 * surfs.get(of).density), of.c_str());
            c.text = text;
            bodies.add(std::atoi(std::string(e.get("_ent_index")).c_str()), vphysfmt::kNone, "*" + mdl, c, vphysfmt::kBrush);
        }
    }
    assets::Library lib;
    if (textures && !surf_only) {
        if (!gfs_ok) {
            std::fprintf(stderr, "game filesystem: %s (use --game-dir, or --no-textures)\n", gfs_err.empty() ? "no game dir" : gfs_err.c_str());
            return 2;
        }
        assets::Options ao;
        ao.max_dim = 64;  // decoded mip only feeds the flat-colour fallback
        ao.keep_vtf = true;
        lib = assets::resolve(gfs, m.materials, ao);
        size_t found = 0, ok = 0;
        for (const auto& e : lib.materials) {
            found += e.vmt.found;
            if (!e.vmt.found) std::printf("  missing material: %s\n", e.vmt.name.c_str());
        }
        for (const auto& t : lib.textures) {
            ok += t.ok;
            if (!t.ok) std::printf("  texture %s: %s\n", t.name.c_str(), t.error.c_str());
        }
        std::printf("materials       %zu/%zu resolved, %zu/%zu textures\n", found, lib.materials.size(), ok, lib.textures.size());
        vin.lib = &lib;
    }
    mesh::compute_uvs(m, lib.uv_sizes());

    // 2D skybox from worldspawn "skyname": materials/skybox/<name>{rt,lf,bk,ft,up,dn}.vmt.
    // L4D2's skies only have $hdrcompressedtexture (no LDR $basetexture). v0.66.4: written as
    // skylight/<name>.vtex, how bright they are in maps/<name>.vlamp (vmapw::sky_light).
    struct SkyTex { vtf::Texture vtf; bool hdr = false; float color[3] = {1, 1, 1}; vmapw::SkyLight light; std::string file, name; };
    std::vector<SkyTex> sky_tex;
    if (textures && sky) {  // (surf_only: the water reflects it)
        const std::string skyname = vmt::normalize_texture(map.world_get("skyname"));
        if (skyname.empty()) {
            std::printf("sky             none (no worldspawn skyname)\n");
        } else {
            static const char* kSuffix[6] = {"rt", "lf", "bk", "ft", "up", "dn"};
            vmt::Loader loader;
            loader.fs = &gfs;
            std::string why;
            for (const char* suf : kSuffix) {
                const vmt::Material mt = loader.load("skybox/" + skyname + suf);
                if (!mt.found) { why = "missing material skybox/" + skyname + suf; break; }
                SkyTex st;
                auto it = mt.params.find("$hdrcompressedtexture");
                if (it != mt.params.end()) st.hdr = true;
                else it = mt.params.find("$basetexture");
                if (it == mt.params.end()) { why = mt.name + ": no $hdrcompressedtexture or $basetexture"; break; }
                st.file = vmt::normalize_texture(it->second);
                mt.vector("$color", st.color, 3);
                std::vector<uint8_t> bytes, px;
                std::string e;
                if (!gfs.read("materials/" + st.file + ".vtf", bytes) || !vtf::parse(std::move(bytes), st.vtf, &e) || !vtf::decode_mip(st.vtf, 0, px, &e)) {
                    why = "cannot read " + st.file + ".vtf " + e;
                    break;
                }
                if (st.hdr) st.light = vmapw::sky_light(px);
                else st.light.white = 1.f;
                // Under a name of its own: maps converted before 0.66.4 share the old pictures.
                st.name = st.hdr ? "skylight/" + st.file.substr(st.file.rfind('/') + 1) : st.file;
                sky_tex.push_back(std::move(st));
            }
            if (sky_tex.size() == 6) {
                for (const SkyTex& st : sky_tex) vin.sky.push_back({st.name, st.vtf.width, st.vtf.height});
                std::printf("sky             %s (%dx%d sides, %s)\n", skyname.c_str(), sky_tex[0].vtf.width, sky_tex[0].vtf.height,
                            sky_tex[0].hdr ? "compressed HDR" : "LDR");
                for (const SkyTex& st : sky_tex)
                    if (st.hdr) std::printf("                %s: white is a light of %.3f, up to %.1f times that shown; $color %g %g %g\n", st.name.c_str(), st.light.white,
                                            1 + st.light.more, st.color[0], st.color[1], st.color[2]);
            } else {
                std::printf("sky             %s skipped: %s\n", skyname.c_str(), why.c_str());
                sky_tex.clear();
            }
        }
    }

    // Where the player starts: the game's start marks in the .nav, else the entities (see
    // spawnpick.h). Eye height 64 above the floor ([SDK] standing view offset).
    if (!vin.spawn && gfs_ok) {
        std::vector<uint8_t> nb;
        nav::Mesh snm;
        std::string serr;
        const bool have_nav = use_nav && gfs.read("maps/" + base + ".nav", nb) && nav::parse(nb, &snm, &serr);
        // The arrival landmark: the one the campaign's previous map changes level with.
        std::vector<std::string> arrival;
        const std::string prev = spawnpick::previous_map(gfs, base);
        if (!prev.empty()) {
            std::vector<uint8_t> pb;
            std::string psrc;
            if (gfs.read("maps/" + prev + ".bsp", pb, &psrc)) {
                std::vector<bsp::LumpFile> pp;  // its entity lump patches, as for this map
                for (int n = 0; n < 128; ++n) {
                    std::vector<uint8_t> lb;
                    bsp::LumpFile lf;
                    std::string lerr;
                    if (gfs.read("maps/" + prev + "_l_" + std::to_string(n) + ".lmp", lb) && bsp::parse_lump_file(lb, &lf, &lerr)) pp.push_back(std::move(lf));
                }
                try {
                    const bsp::Map pm = bsp::load_memory(pb, psrc, &pp);
                    arrival = spawnpick::changelevel_landmarks(bsp::entity_map(pm), prev);
                } catch (...) {
                }
            }
        }
        const spawnpick::Pick pk = spawnpick::pick_start(map, base, arrival, have_nav ? &snm : nullptr);
        if (!prev.empty()) std::printf("previous map    %s (%zu changelevel landmarks)\n", prev.c_str(), arrival.size());
        if (pk.ok && (!bopt.bbox || bopt.bbox->contains(pk.feet))) {
            vin.spawn = vmapw::Spawn{pk.feet + vmf::Vec3{0, 0, 64}, pk.yaw};
            std::printf("start           (%.0f %.0f %.0f) yaw %.0f: %s\n", pk.feet.x, pk.feet.y, pk.feet.z, pk.yaw, pk.source.c_str());
        }
    }
    vin.mesh = &m;
    vin.prop_hulls = &prop_hulls;
    if (!prop_instances.list.empty()) vin.instances = &prop_instances;
    vin.map = &map;
    vin.bsp = &bmap;
    vin.exposure = lm_exposure;
    vin.bbox = bopt.bbox;
    vin.source_name = name;
    if (fog) {
        if (const auto fc = fog::pick(map, bopt.bbox)) {
            vin.fog = fc->fog;
            const vmapfmt::Fog& f = fc->fog;
            std::printf("fog             %s (%s): %s, colour %.0f %.0f %.0f, %.0f-%.0f, max density %.2f, far clip %.0f\n",
                        fc->controller.c_str(), fc->reason.c_str(), f.enabled ? "on" : "off", f.color[0] * 255, f.color[1] * 255,
                        f.color[2] * 255, f.start, f.end, f.max_density, f.far_z);
        } else
            std::printf("fog             none (no env_fog_controller)\n");
    }
    vopt.include_entities = bopt.include_entities;
    vopt.clip_overlapping = bopt.clip_overlapping;
    // v0.50.1: each brush side's game material, for the impact decals (maps/<name>.vsurf);
    // v0.65.0: its surface (game material and footsteps), numbered by `surf_table`.
    std::vector<uint8_t> texinfo_gm;
    if (gfs_ok && surfs_ok) {
        vmt::Loader vl;
        vl.fs = &gfs;
        std::map<std::string, uint8_t> cache;
        texinfo_gm.resize(bmap.texinfo_material.size(), 0);
        for (size_t i = 0; i < bmap.texinfo_material.size(); ++i) {
            const std::string& mn = bmap.texinfo_material[i];
            auto it = cache.find(mn);
            if (it == cache.end()) {
                const vmt::Material mt = vl.load(mn);
                uint8_t g = 0;
                if (mt.found) {
                    auto sp = mt.params.find("$surfaceprop");
                    g = surf_table.id(sp == mt.params.end() ? std::string() : sp->second);
                }
                it = cache.emplace(mn, g).first;
            }
            texinfo_gm[i] = it->second;
        }
        vin.texinfo_gamematerial = &texinfo_gm;
    }
    std::vector<uint8_t> bytes;
    vmapw::Stats vst;
    std::string err;
    if (!vmapw::build_vmap(vin, vopt, bytes, &vst, &err)) { std::fprintf(stderr, "build: %s\n", err.c_str()); return 3; }
    {
        const fs::path vs_path = fs::path(out_dir) / "maps" / (name + ".vsurf");
        const std::vector<uint8_t> vb = surf_table.write(vst.plane_materials);
        size_t known = 0;
        for (uint8_t g : vst.plane_materials) known += g != 0;
        if (!write_file(vs_path, vb, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
        std::printf("surfaces        %zu surfaces; %zu of %zu collision planes with one, %zu bytes\n", surf_table.size(), known, vst.plane_materials.size(), vb.size());
    }

    if (!baked_props && surfs_ok) {  // v1.1.0 what the physics moves
        physconv::Stats ps;
        const std::vector<uint8_t> pb = physconv::write(bodies, surfs, surf_table, &ps);
        vphysfmt::View pv;
        if (!vphysfmt::parse(pb.data(), pb.size(), &pv)) { std::fprintf(stderr, "internal error: written .vphys fails validation\n"); return 3; }
        if (!write_file(fs::path(out_dir) / "maps" / (name + ".vphys"), pb, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
        std::printf("physics         %zu bodies, %zu pieces of what breaks, %zu shapes (%zu convex pieces, %zu corners), %zu left out, %zu bytes\n", ps.bodies,
                    ps.pieces_of_broken, ps.shapes, ps.pieces, ps.points, ps.left_out, ps.bytes);
    }

    // Self-check with the same reader the Vita uses.
    vmapfmt::VmapView view;
    const char* perr = nullptr;
    if (!vmapfmt::parse_vmap(bytes.data(), bytes.size(), &view, &perr)) {
        std::fprintf(stderr, "internal error: written .vmap fails validation: %s\n", perr);
        return 3;
    }
    // v0.65.0: the water (maps/<name>.vwtr) and its textures.
    if (textures && gfs_ok) {
        std::vector<water::SkySide> sides;
        for (const SkyTex& t : sky_tex) {
            water::SkySide s;
            s.vtf = &t.vtf;
            s.hdr = t.hdr;
            for (int k = 0; k < 3; ++k) s.light[k] = (t.hdr ? vmapw::kSkyLight : 1.f) * t.color[k] * static_cast<float>(lm_exposure);
            sides.push_back(s);
        }
        std::vector<water::LightPage> pages;
        for (const vmapw::Stats::LightmapPage& pg : vst.lightmap_pages) pages.push_back({pg.texture, pg.size, pg.rgba.data()});
        std::vector<uint8_t> wb;
        water::Stats ws;
        const fs::path wp = fs::path(out_dir) / "maps" / (name + ".vwtr");
        if (water::build(gfs, view, sides, pages, wb, &ws, &err)) {
            if (!write_file(wp, wb, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
            size_t made = 0;
            for (const std::string& tn : ws.textures) {
                std::vector<uint8_t> tb, vt;
                vtf::Texture tex;
                std::string e;
                if (!gfs.read("materials/" + tn + ".vtf", tb) || !vtf::parse(std::move(tb), tex, &e) || !vmapw::build_vtex(tex, tex_max, vt, &e) ||
                    !write_file(fs::path(out_dir) / "textures" / (tn + ".vtex"), vt, &e)) {
                    std::printf("warning         water texture %s: %s\n", tn.c_str(), e.c_str());
                    continue;
                }
                ++made;
            }
            std::printf("water           %zu surfaces, %zu triangles, %zu textures, %zu bytes of depth maps, %zu bytes\n", ws.bodies, ws.triangles,
                        made, ws.depth_bytes, wb.size());
            for (const std::string& w : ws.warnings) std::printf("warning         water: %s\n", w.c_str());
        } else {
            std::error_code ec;
            fs::remove(wp, ec);  // an old one from before the map's water changed
            if (!err.empty()) std::printf("warning         water: %s\n", err.c_str());
        }
    }
    if (surf_only) return 0;
    const fs::path vmap_path = fs::path(out_dir) / "maps" / (name + ".vmap");
    if (!write_file(vmap_path, bytes, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }

    // v0.66.0 the dead bodies the map lays out, as they come to rest: maps/<name>.vrag.
    if (gfs_ok) {
        std::vector<uint32_t> aligned((bytes.size() + 3) / 4);
        std::memcpy(aligned.data(), bytes.data(), bytes.size());
        std::vector<uint8_t> rb;
        bodies::Stats bs;
        const fs::path rag_path = fs::path(out_dir) / "maps" / (name + ".vrag");
        if (bodies::build(gfs, aligned.data(), bytes.size(), rb, &bs)) {
            if (!write_file(rag_path, rb, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
            size_t posed = 0, restless = 0, hanging = 0;
            for (const bodies::Laid& l : bs.laid) posed += l.own_angles, restless += !l.asleep, hanging += !l.ground;
            std::printf("dead bodies     %zu (%zu with the map's own pose), %zu still moving after 15 s, %zu with nothing under them, %zu bytes\n", bs.laid.size(), posed,
                        restless, hanging, rb.size());
        } else {
            std::error_code ec;
            fs::remove(rag_path, ec);
        }
        for (const std::string& w : bs.warnings) std::printf("warning         %s\n", w.c_str());
    }

    // v0.49: environment reflections (cubemaps from the pakfile), maps/<name>.venv.
    if (textures) {
        std::vector<const vmt::Material*> vm(lib.materials.size(), nullptr);
        for (size_t i = 0; i < lib.materials.size(); ++i) vm[i] = &lib.materials[i].vmt;
        std::vector<uint8_t> venv;
        envmap::Stats es;
        const fs::path venv_path = fs::path(out_dir) / "maps" / (name + ".venv");
        std::vector<envmap::MaskTexture> masks;
        envmap::build(gfs, vm, base, venv, &masks, &es, &err);
        for (const envmap::MaskTexture& mt : masks) {
            std::vector<uint8_t> vt;
            if (!vmapw::build_vtex(mt.vtf, tex_max, vt, &err) ||
                !write_file(fs::path(out_dir) / "textures" / (mt.name + ".vtex"), vt, &err)) {
                std::fprintf(stderr, "envmap mask %s: %s\n", mt.name.c_str(), err.c_str());
                return 3;
            }
        }
        if (venv.empty()) {
            fs::remove(venv_path, fec);
            std::printf("reflections     none\n");
        } else {
            if (!write_file(venv_path, venv, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
            std::printf("reflections     %zu materials, %zu cubemaps (%zu failed), %zu mask textures, %zu with a mask not carried, %zu bytes\n",
                        es.materials, es.cubes, es.cubes_failed, es.mask_textures, es.masks_unsupported, es.bytes);
        }
    }

    if (const int rc = write_vlgt()) return rc;

    if (textures && gfs_ok) {  // v1.1.0 what its ropes and cables are drawn with
        std::set<std::string> ropes;
        for (const vmf::Entity& e : map.entities)
            if (e.classname == "move_rope" || e.classname == "keyframe_rope")
                ropes.insert(rope::def_of([&](const char* k) { return std::string(e.get(k)); }, 0).material);
        for (const std::string& m : ropes) {
            std::vector<uint8_t> vt;
            std::string e;
            if (!ropetex::build(gfs, m, tex_max, vt, &e) || !write_file(fs::path(out_dir) / "textures" / "rope" / (m + ".vtex"), vt, &e))
                std::printf("warning         rope material %s: %s\n", m.c_str(), e.c_str());
        }
        if (!ropes.empty()) std::printf("ropes           %zu materials\n", ropes.size());
    }
    // v0.66.4: what lamps with a style add (switched and blinking ones), and the glows drawn over
    // lamps, as <name>.vlamp.
    {
        const fs::path lamp_path = fs::path(out_dir) / "maps" / (name + ".vlamp");
        std::vector<uint8_t> lb;
        lampfile::Sprites sprites;
        if (textures && gfs_ok) sprites = lampfile::sprites(map, gfs);
        for (const std::string& w : sprites.warnings) std::printf("warning         %s\n", w.c_str());
        for (const std::string& tn : sprites.textures) {
            std::vector<uint8_t> tb, vt;
            vtf::Texture tex;
            std::string e;
            if (!gfs.read("materials/" + tn + ".vtf", tb) || !vtf::parse(std::move(tb), tex, &e) || !vmapw::build_vtex(tex, tex_max, vt, &e) ||
                !write_file(fs::path(out_dir) / "textures" / (tn + ".vtex"), vt, &e))
                std::printf("warning         sprite texture %s: %s\n", tn.c_str(), e.c_str());
        }
        vlampfmt::SkySide sides[6] = {};
        for (size_t f = 0; f < 6 && sky_tex.size() == 6; ++f) {
            for (int k = 0; k < 3; ++k) sides[f].light[k] = sky_tex[f].color[k] * sky_tex[f].light.white;
            sides[f].more = sky_tex[f].light.more;
        }
        vmapw::Stats::LampLight ll = std::move(vst.lamp_light);
        if (!lightmaps) {
            vmapw::Stats::LampLight bare;
            bare.looks = std::move(ll.looks);
            bare.paints = std::move(ll.paints);
            ll = std::move(bare);
        }
        lb = lampfile::build(ll, sprites, sky_tex.size() == 6 ? sides : nullptr, bmap, lm_exposure, view.header->file_size,
                             vst.lightmap_pages.empty() ? 512 : vst.lightmap_pages[0].size);
        if (lb.empty()) {
            fs::remove(lamp_path, fec);
            std::printf("changing lamps  none, no sprites, sky, looks or paint\n");
        } else {
            std::vector<uint32_t> aligned((lb.size() + 3) / 4);
            std::memcpy(aligned.data(), lb.data(), lb.size());
            vlampfmt::View lv;
            const char* lerr = nullptr;
            if (!vlampfmt::parse(aligned.data(), lb.size(), &lv, &lerr)) {
                std::fprintf(stderr, "internal error: written .vlamp fails validation: %s\n", lerr);
                return 3;
            }
            if (!write_file(lamp_path, lb, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
            std::printf("changing lamps  %u lamps with a style, %u lightmaps and %u props they light; %u sprite materials; %zu bytes\n", lv.header->lamps.count,
                        lv.header->patches.count, lv.header->props.count, lv.header->sprites.count, lb.size());
            uint32_t glow = 0, masked = 0, moving = 0, adds = 0;
            for (uint32_t i = 0; i < lv.header->looks.count; ++i) {
                const uint32_t f = lv.looks[i].flags;
                glow += (f & vlampfmt::kSelfLit) != 0;
                masked += (f & vlampfmt::kPaintByAlpha) != 0;
                moving += (f & (vlampfmt::kMoves | vlampfmt::kFrames | vlampfmt::kPulse)) != 0;
                adds += (f & vlampfmt::kAdds) != 0;
            }
            std::printf("looks           %u materials with keys of their own (%u glow, %u take paint by a mask, %u move, %u add light), %u painted props\n", lv.header->looks.count,
                        glow, masked, moving, adds, lv.header->paints.count);
        }
    }

    // Task 14e: the map's navigation mesh, cropped to the region, as <name>.vnav.
    if (use_nav && gfs_ok) {
        // Like the map: beside a .bsp given by path, else maps/<name>.nav in the search paths.
        std::string nav_path;
        std::vector<uint8_t> nav_bytes;
        const fs::path beside = fs::path(in).parent_path() / (base + ".nav");
        if (is_file && fs::is_regular_file(beside, fec)) {
            std::ifstream f(beside, std::ios::binary);
            nav_bytes.assign(std::istreambuf_iterator<char>(f), {});
            nav_path = beside.string();
        } else if (!gfs.read("maps/" + base + ".nav", nav_bytes, &nav_path)) {
            nav_path.clear();
        }
        nav::Mesh nm;
        std::vector<uint8_t> vn;
        nav::VnavStats ns;
        std::string nerr;
        if (nav_path.empty()) {
            std::printf("navigation      none (no maps/%s.nav)\n", base.c_str());
        } else if (!nav::parse(nav_bytes, &nm, &nerr) || !nav::build_vnav(nm, bopt.bbox, 64.f, vn, &ns, &nerr)) {
            std::printf("navigation      %s: %s (skipped)\n", nav_path.c_str(), nerr.c_str());
        } else {
            if (!write_file(fs::path(out_dir) / "maps" / (name + ".vnav"), vn, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
            std::printf("navigation      %s: %zu of %zu areas, %zu connections (%zu leave the region), %zu bytes\n", nav_path.c_str(),
                        ns.areas_kept, ns.areas_in, ns.connections_kept, ns.connections_dropped, vn.size());
            // v0.66.0 what the director knows of who sees what.
            nav::VvisStats vs;
            std::vector<uint8_t> vv;
            if (!nav::build_vvis(nm, bopt.bbox, 64.f, static_cast<uint32_t>(vn.size()), vv, &vs, &nerr)) {
                std::printf("visibility      %s (skipped)\n", nerr.c_str());
            } else {
                if (!write_file(fs::path(out_dir) / "maps" / (name + ".vvis"), vv, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
                std::printf("visibility      %zu area pairs, longest list %zu bytes, %zu bytes\n", vs.entries, vs.longest, vv.size());
            }
        }
    }

    size_t tex_written = 0, tex_bytes = 0;
    for (const auto& t : lib.textures) {
        if (!t.ok) continue;
        std::vector<uint8_t> vt;
        if (!t.baked.empty() && t.bake_as == assets::TextureImage::Bake::Rgba8) {  // v0.49: an infected palette
            if (!vmapw::build_vtex_rgba(t.baked_w, t.baked_h, t.baked, vt)) { std::fprintf(stderr, "vtex %s: bad palette\n", t.name.c_str()); return 3; }
        } else if (!t.baked.empty()) {  // an Infected-shader texture prepared offline (assets.cpp)
            std::vector<infmat::Image> chain = infmat::mip_chain({t.baked_w, t.baked_h, t.baked});
            while (chain.size() > 1 && (chain[0].w > tex_max || chain[0].h > tex_max)) chain.erase(chain.begin());
            const bool ok = t.bake_as == assets::TextureImage::Bake::Dxt5 ? chrw::build_vtex_dxt5(chain, vt, &err) : chrw::build_vtex_dxt1(chain, vt, &err);
            if (!ok) { std::fprintf(stderr, "vtex %s: %s\n", t.name.c_str(), err.c_str()); return 3; }
        } else if (!vmapw::build_vtex(t.vtf, tex_max, vt, &err)) { std::fprintf(stderr, "vtex %s: %s\n", t.name.c_str(), err.c_str()); return 3; }
        vmapfmt::VtexView tv;
        if (!vmapfmt::parse_vtex(vt.data(), vt.size(), &tv, &perr)) {
            std::fprintf(stderr, "internal error: %s.vtex fails validation: %s\n", t.name.c_str(), perr);
            return 3;
        }
        if (!write_file(fs::path(out_dir) / "textures" / (t.name + ".vtex"), vt, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
        ++tex_written;
        tex_bytes += vt.size();
    }
    for (const vmapw::Stats::LightmapPage& pg : vst.lightmap_pages) {
        std::vector<uint8_t> vt;
        if (!vmapw::build_vtex_rgba(pg.size, pg.size, pg.rgba, vt) ||
            !write_file(fs::path(out_dir) / "textures" / (pg.texture + ".vtex"), vt, &err)) {
            std::fprintf(stderr, "lightmap page %s: %s\n", pg.texture.c_str(), err.c_str());
            return 3;
        }
        ++tex_written;
        tex_bytes += vt.size();
    }
    if (!vst.lightmap_pages.empty())
        std::printf("lightmaps       %zu packed into %zu page(s) of %dx%d\n", vst.lightmaps_packed, vst.lightmap_pages.size(), vst.lightmap_pages[0].size,
                    vst.lightmap_pages[0].size);
    for (const SkyTex& st : sky_tex) {
        std::vector<uint8_t> vt;
        if (!vmapw::build_vtex(st.vtf, tex_max, vt, &err, st.hdr ? &st.light : nullptr)) { std::fprintf(stderr, "vtex %s: %s\n", st.name.c_str(), err.c_str()); return 3; }
        vmapfmt::VtexView tv;
        if (!vmapfmt::parse_vtex(vt.data(), vt.size(), &tv, &perr)) {
            std::fprintf(stderr, "internal error: %s.vtex fails validation: %s\n", st.name.c_str(), perr);
            return 3;
        }
        if (!write_file(fs::path(out_dir) / "textures" / (st.name + ".vtex"), vt, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
        ++tex_written;
        tex_bytes += vt.size();
    }
    const auto t1 = clock::now();

    std::printf("render          %zu vertices, %zu indices (%zu triangles), %zu draws, %zu chunks\n", vst.vertices, vst.indices,
                vst.indices / 3, vst.draws, vst.chunks);
    std::printf("visibility      %zu clusters, %zu nodes, %zu leaves; %zu chunk cluster entries, %zu of %zu chunks drawn always\n",
                vst.clusters, vst.vis_nodes, vst.vis_leaves, vst.chunk_clusters, vst.chunks_always, vst.chunks);
    if (vst.prop_instances)
        std::printf("props (v9)      %zu models (%zu vertices), %zu instances (%zu triangles, %zu always drawn), %zu colours (%.1f MB)\n",
                    vst.prop_models, vst.prop_vertices, vst.prop_instances, vst.prop_triangles, vst.prop_instances_always, vst.prop_colors,
                    vst.prop_colors * 4 / 1048576.0);
    std::printf("entities (v10)  %zu bytes of entity lump; %zu brush models (%zu chunks, %zu brushes, %zu triggers, %zu entity prop hull sets); %zu prop instances are entities\n",
                vst.entity_bytes, vst.brush_models, vst.model_chunks, vst.model_brushes, vst.triggers, vst.prop_models_coll, vst.prop_entities);
    std::printf("collision       %zu brushes, %zu planes incl. %zu bevel (source: %s; %zu non-solid/invalid skipped)\n", vst.coll_brushes,
                vst.coll_planes, vst.coll_bevel_planes, vst.coll_source.c_str(), vst.coll_skipped);
    std::printf("                + %zu displacement triangles as prisms (%zu displacements without hull collision)\n", vst.coll_disp_tris,
                vst.coll_disp_skipped);
    std::printf("spawn           (%.0f %.0f %.0f) yaw %.1f from %s\n", vst.spawn.origin.x, vst.spawn.origin.y, vst.spawn.origin.z,
                vst.spawn.yaw_deg, vst.spawn_source.c_str());
    std::printf("wrote           %s (%zu bytes)\n", vmap_path.string().c_str(), vst.file_size);
    std::printf("wrote           %zu .vtex files (%.2f MB, max %d px) under %s\n", tex_written, tex_bytes / 1048576.0, tex_max,
                (fs::path(out_dir) / "textures").string().c_str());
    std::printf("time            %.0f ms\n", ms(t0, t1));
    return 0;
}

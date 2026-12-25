// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// vmf2obj: polygonize VMF brushes and export an untextured OBJ (+ .mtl with flat colours),
// optionally rendering a PNG preview with the built-in software rasterizer.
//
//   vmf2obj <in.vmf> [-o out.obj] [--bbox x0,y0,z0,x1,y1,z1] [--include-tools] [--world-only]
//           [--textures [--game-dir DIR] [--mod left4dead2] [--tex-max N]]
//           [--scale S] [--zup] [--recenter]
//           [--preview out.png [--view iso|top|camera] [--camera x,y,z,yaw,pitch[,fov]]
//                              [--cut-z Z] [--size WxH]]
//
// Exit codes: 0 ok, 1 usage, 2 read/parse error, 3 write error.
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "assets.h"
#include "gamefs.h"
#include "mesh.h"
#include "props.h"
#include "proplight.h"
#include <memory>
#include "bsp.h"
#include "bspmesh.h"
#include "fog.h"
#include "preview.h"
#include "vmf.h"

#ifndef L4D2CONV_DEFAULT_GAME_DIR
#define L4D2CONV_DEFAULT_GAME_DIR ""
#endif

namespace {

void usage() {
    std::fprintf(stderr,
                 "usage: vmf2obj <in.vmf> [options]\n"
                 "  -o FILE.obj              write OBJ + sibling .mtl\n"
                 "  --bbox x0,y0,z0,x1,y1,z1 only brushes whose centroid is inside (Source units)\n"
                 "  --include-tools          also export tools/* faces (nodraw, clip, ...)\n"
                 "  --world-only             skip brush entities (func_detail etc.)\n"
                 "  --scale S                OBJ units per Source unit (default 0.0254 = metres)\n"
                 "  --zup                    keep Source Z-up axes (default: Y-up, OBJ convention)\n"
                 "  --recenter               move the exported mesh centre to the origin\n"
                 "  --textures               resolve materials in the game install: UVs, texture PNGs\n"
                 "                           next to the OBJ (textures/...), textured preview\n"
                 "  --game-dir DIR           game root (default $L4D2_GAME_DIR or the build default)\n"
                 "  --mod NAME               folder with gameinfo.txt (default left4dead2)\n"
                 "  --tex-max N              largest texture side to decode/export (default 256)\n"
                 "  --preview FILE.png       render a software preview\n"
                 "  --view iso|top|camera    preview projection (default iso)\n"
                 "  --props                  add studio-model props (needs --textures for the game files)\n"
                 "  --camera x,y,z,yaw,pitch[,fov]  perspective camera (implies --view camera)\n"
                 "  --fog                    preview: apply the region's distance fog and far clip\n"
                 "  --cut-z Z                preview: drop geometry above Z (see inside rooms)\n"
                 "  --size WxH               preview size (default 1280x720)\n");
}

bool parse_list(const std::string& s, std::vector<double>& v) {
    std::string t = s;
    std::replace(t.begin(), t.end(), ',', ' ');
    return vmf::parse_numbers(t, v);
}

}  // namespace

int main(int argc, char** argv) {
    std::string in, out_obj, out_png;
    mesh::BuildOptions bopt;
    mesh::ObjOptions oopt;
    preview::Camera cam;
    int pw = 1280, ph = 720;
    bool textures = false;
    bool with_props = false;
    bool want_fog = false;     // --fog: preview with the region's fog and far clip (as vmfconv picks them)
    std::string lightmap_bsp;  // --lightmaps PATH.bsp: brush surfaces + lightmaps from the compiled map
    double exposure = 0;  // automatic
    std::string game_dir, mod = "left4dead2";
    assets::Options aopt;
    if (const char* e = std::getenv("L4D2_GAME_DIR")) game_dir = e;
    if (game_dir.empty()) game_dir = L4D2CONV_DEFAULT_GAME_DIR;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) { std::fprintf(stderr, "%s needs a value\n", a.c_str()); std::exit(1); }
            return argv[++i];
        };
        std::vector<double> v;
        if (a == "-o") out_obj = next();
        else if (a == "--bbox") {
            if (!parse_list(next(), v) || v.size() != 6) { std::fprintf(stderr, "bad --bbox\n"); return 1; }
            vmf::Bounds b;
            b.lo = {std::min(v[0], v[3]), std::min(v[1], v[4]), std::min(v[2], v[5])};
            b.hi = {std::max(v[0], v[3]), std::max(v[1], v[4]), std::max(v[2], v[5])};
            bopt.bbox = b;
        } else if (a == "--include-tools") bopt.include_tools = true;
        else if (a == "--world-only") bopt.include_entities = false;
        else if (a == "--scale") oopt.scale = std::atof(next().c_str());
        else if (a == "--zup") oopt.y_up = false;
        else if (a == "--recenter") oopt.recenter = true;
        else if (a == "--preview") out_png = next();
        else if (a == "--textures") textures = true;
        else if (a == "--props") with_props = true;
        else if (a == "--lightmaps") lightmap_bsp = next();
        else if (a == "--exposure") exposure = std::atof(next().c_str());
        else if (a == "--game-dir") game_dir = next();
        else if (a == "--mod") mod = next();
        else if (a == "--tex-max") aopt.max_dim = std::atoi(next().c_str());
        else if (a == "--view") {
            const std::string m = next();
            if (m == "iso") cam.mode = preview::Camera::Mode::Iso;
            else if (m == "top") cam.mode = preview::Camera::Mode::Top;
            else if (m == "camera") cam.mode = preview::Camera::Mode::Perspective;
            else { std::fprintf(stderr, "bad --view\n"); return 1; }
        } else if (a == "--camera") {
            if (!parse_list(next(), v) || (v.size() != 5 && v.size() != 6)) { std::fprintf(stderr, "bad --camera\n"); return 1; }
            cam.mode = preview::Camera::Mode::Perspective;
            cam.eye = {v[0], v[1], v[2]};
            cam.yaw_deg = v[3];
            cam.pitch_deg = v[4];
            if (v.size() == 6) cam.fov_deg = v[5];
        } else if (a == "--cut-z") cam.cut_above_z = std::atof(next().c_str());
        else if (a == "--fog") want_fog = true;
        else if (a == "--size") {
            const std::string s = next();
            if (std::sscanf(s.c_str(), "%dx%d", &pw, &ph) != 2 || pw < 16 || ph < 16 || pw > 8192 || ph > 8192) {
                std::fprintf(stderr, "bad --size\n");
                return 1;
            }
        } else if (a == "-h" || a == "--help") { usage(); return 0; }
        else if (!a.empty() && a[0] == '-') { std::fprintf(stderr, "unknown option %s\n", a.c_str()); usage(); return 1; }
        else if (in.empty()) in = a;
        else { usage(); return 1; }
    }
    if (in.empty() || (out_obj.empty() && out_png.empty())) { usage(); return 1; }

    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    vmf::Map map;
    try {
        map = vmf::load_file(in);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s: %s\n", in.c_str(), e.what());
        return 2;
    }
    const auto t1 = clock::now();
    mesh::BuildStats st;
    // With a compiled map, every drawn surface (displacements included) comes from it.
    mesh::Mesh m = lightmap_bsp.empty() ? mesh::build(map, bopt, st) : mesh::Mesh{};
    bsp::Map lbsp;
    double lexposure = 1.0;
    if (!lightmap_bsp.empty()) {
        lbsp = bsp::load(lightmap_bsp);
        bspmesh::Options lo;
        lo.bbox = bopt.bbox;
        lo.exposure = exposure;
        bspmesh::Stats ls;
        bspmesh::add_faces(lbsp, lo, m, ls);
        std::printf("compiled faces  %zu (%zu lit, %zu fullbright; %zu luxels), skipped %zu flags, %zu tools, %zu outside\n",
                    ls.faces, ls.lit, ls.fullbright, ls.luxels, ls.skipped_flags, ls.skipped_tool, ls.outside);
        std::printf("displacements   %zu (%zu lit, %zu failed); lighting p90 %.3f linear, exposure %.1fx\n", ls.disp_surfaces, ls.disp_lit,
                    ls.disp_unmatched, ls.p90, ls.exposure);
        lexposure = ls.exposure;
    }
    const auto t2 = clock::now();
    auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };

    size_t tris = 0;
    for (const mesh::Face& f : m.faces) tris += f.idx.size() - 2;
    std::printf("input           %s (load %.0f ms, polygonize %.0f ms)\n", in.c_str(), ms(t0, t1), ms(t1, t2));
    std::printf("brushes         %zu (%zu failed validation)\n", st.brushes, st.brushes_failed);
    std::printf("faces           %zu exported (%zu displacements -> %zu triangles, %zu failed), %zu tool faces skipped, %zu redundant sides\n",
                st.faces, st.displacement_faces, st.displacement_tris, st.displacement_failed, st.tool_faces_skipped, st.redundant_sides);
    std::printf("mesh            %zu vertices, %zu triangles (fan), %zu materials\n", m.verts.size(), tris, m.materials.size());
    for (const std::string& f : st.failures) std::printf("  invalid: %s\n", f.c_str());

    assets::Library lib;
    std::vector<preview::TexView> views;
    std::vector<std::string> map_kd;
    if (textures) {
        if (game_dir.empty()) { std::fprintf(stderr, "--textures needs --game-dir (or L4D2_GAME_DIR)\n"); return 1; }
        gamefs::GameFS gfs;
        std::string err;
        const auto t3 = clock::now();
        if (!gfs.mount_gameinfo(game_dir, mod, &err)) { std::fprintf(stderr, "game filesystem: %s\n", err.c_str()); return 2; }
        if (!lightmap_bsp.empty()) {
            std::string perr;
            if (!gfs.add_pakfile(lbsp.pakfile, "map pakfile", &perr)) std::fprintf(stderr, "pakfile: %s\n", perr.c_str());
        }
        std::unique_ptr<proplight::Lighting> plight;
        if (with_props && !lightmap_bsp.empty()) plight = std::make_unique<proplight::Lighting>(lbsp, gfs, bopt.bbox);
        if (with_props) {
            props::Options po;
            po.bbox = bopt.bbox;
            po.lighting = plight.get();
            po.exposure = lexposure;
            props::Stats ps;
            props::add_props(map, gfs, po, m, ps);
            std::printf("props           %zu placed (%zu triangles), %zu outside region, %zu failed\n", ps.placed, ps.triangles, ps.outside,
                        ps.failed);
        }
        lib = assets::resolve(gfs, m.materials, aopt);
        const auto t4 = clock::now();
        mesh::compute_uvs(m, lib.uv_sizes());
        size_t mat_found = 0, tex_ok = 0;
        for (const auto& e : lib.materials) mat_found += e.vmt.found;
        for (const auto& t : lib.textures) tex_ok += t.ok;
        std::printf("materials       %zu/%zu resolved, %zu/%zu base textures decoded (max %d px), %.0f ms\n", mat_found,
                    lib.materials.size(), tex_ok, lib.textures.size(), aopt.max_dim, ms(t3, t4));
        for (const auto& e : lib.materials) {
            if (!e.vmt.found) std::printf("  missing material: %s\n", e.vmt.name.c_str());
            else if (e.texture < 0) std::printf("  no $basetexture: %s (%s)\n", e.vmt.name.c_str(), e.vmt.shader.c_str());
            for (const auto& w : e.vmt.warnings) std::printf("  %s: %s\n", e.vmt.name.c_str(), w.c_str());
        }
        for (const auto& t : lib.textures)
            if (!t.ok) std::printf("  texture %s: %s\n", t.name.c_str(), t.error.c_str());

        views.resize(lib.materials.size());
        map_kd.resize(lib.materials.size());
        for (size_t i = 0; i < lib.materials.size(); ++i) {
            const auto& e = lib.materials[i];
            if (e.texture < 0) continue;
            const auto& t = lib.textures[static_cast<size_t>(e.texture)];
            if (!t.ok || t.rgba.empty()) continue;
            views[i] = {t.full_w, t.full_h, t.w, t.h, t.rgba.data(), e.vmt.alphatest(), e.vmt.translucent(), 0, 0, nullptr};
            if (e.texture2 >= 0) {
                const auto& t2 = lib.textures[static_cast<size_t>(e.texture2)];
                if (t2.ok && !t2.rgba.empty()) { views[i].w2 = t2.w; views[i].h2 = t2.h; views[i].rgba2 = t2.rgba.data(); }
            }
            map_kd[i] = "textures/" + t.name + ".png";
        }
    }

    if (!out_obj.empty()) {
        std::string err;
        if (!mesh::write_obj(m, out_obj, oopt, &err, textures ? &map_kd : nullptr)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
        std::printf("wrote           %s\n", out_obj.c_str());
        if (textures) {
            namespace fs = std::filesystem;
            const fs::path base = fs::path(out_obj).parent_path();
            size_t written = 0;
            for (const auto& t : lib.textures) {
                if (!t.ok || t.rgba.empty()) continue;
                const fs::path p = base / "textures" / (t.name + ".png");
                std::error_code ec;
                fs::create_directories(p.parent_path(), ec);
                preview::Image img;
                img.w = t.w;
                img.h = t.h;
                img.channels = 4;
                img.rgb = t.rgba;
                if (!preview::write_png(img, p.string(), &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
                ++written;
            }
            std::printf("wrote           %zu texture PNGs under %s\n", written, (base / "textures").string().c_str());
        }
    }
    if (!out_png.empty()) {
        if (cam.mode == preview::Camera::Mode::Perspective && cam.eye.x == 0 && cam.eye.y == 0 && cam.eye.z == 0)
            std::fprintf(stderr, "warning: perspective camera at the origin; pass --camera x,y,z,yaw,pitch\n");
        preview::RenderStats rs;
        const auto t3 = clock::now();
        if (textures) cam.outline = false;
        if (want_fog)
            if (const auto fc = fog::pick(map, bopt.bbox)) cam.fog = fc->fog;
        preview::Image img = preview::render(m, cam, pw, ph, &rs, textures ? &views : nullptr);
        const auto t4 = clock::now();
        std::string err;
        if (!preview::write_png(img, out_png, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
        std::printf("preview         %s (%dx%d, %zu faces drawn, %zu culled, %.0f ms)\n", out_png.c_str(), pw, ph,
                    rs.faces_drawn, rs.faces_culled, ms(t3, t4));
    }
    return 0;
}

// vmfconv: convert a VMF (or a region of it) into Vita runtime files.
//
//   vmfconv <in.vmf> [--bbox x0,y0,z0,x1,y1,z1] [--name NAME] [-o OUTDIR]
//           [--game-dir DIR] [--mod left4dead2] [--tex-max N] [--chunk N]
//           [--spawn x,y,z,yaw] [--no-textures] [--no-collision] [--bsp PATH | --no-bsp] [--no-sky] [--no-props]
//
// Collision comes from the compiled map (<search path>/maps/<vmf base name>.bsp, found through
// gameinfo.txt) when available: exact contents flags and vbsp bevel planes. Otherwise it falls
// back to the VMF brushes with contents guessed from materials.
//
// Writes OUTDIR/maps/NAME.vmap and OUTDIR/textures/<texture>.vtex
// (default OUTDIR: <repo>/assets/converted, which is git-ignored).
// Exit codes: 0 ok, 1 usage, 2 input error, 3 write error.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "assets.h"
#include "bsp.h"
#include "bspmesh.h"
#include "gamefs.h"
#include "mesh.h"
#include "props.h"
#include "proplight.h"
#include <memory>
#include "vmap_reader.h"
#include "fog.h"
#include "nav.h"
#include "vmap_writer.h"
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
                 "usage: vmfconv <in.vmf> [options]\n"
                 "  --bbox x0,y0,z0,x1,y1,z1  only brushes whose centroid is inside\n"
                 "  --name NAME               output name (default: VMF file name without _d.vmf/.vmf)\n"
                 "  -o OUTDIR                 output root (default " L4D2CONV_DEFAULT_OUT_DIR ")\n"
                 "  --game-dir DIR            game root (default $L4D2_GAME_DIR or the build default)\n"
                 "  --mod NAME                default left4dead2\n"
                 "  --tex-max N               largest texture side kept in .vtex (default 512)\n"
                 "  --chunk N                 render chunk size in Source units (default 512)\n"
                 "  --spawn x,y,z,yaw         camera start (eye position); default: survivor spawn in region\n"
                 "  --no-textures             skip game assets (flat colours, 512x512 UV space)\n"
                 "  --no-collision            omit collision brushes\n"
                 "  --bsp PATH                compiled map for collision (default: found via the game dir)\n"
                 "  --no-bsp                  use VMF brushes for collision (contents guessed)\n"
                 "  --no-nav                  skip the navigation mesh (<name>.vnav)\n"
                 "  --no-sky                  omit the 2D skybox (worldspawn skyname)\n"
                 "  --no-fog                  omit distance fog and far clip (env_fog_controller)\n"
                 "  --no-lightmaps            brush surfaces from the VMF, unlit (default: compiled faces + lightmaps)\n"
                 "  --no-props                omit studio-model props (prop_static, prop_dynamic, ...)\n"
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
    bool lightmaps = true;
    bool use_bsp = true;
    bool use_nav = true;
    std::string bsp_path;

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
        else if (a == "--chunk-verts") vopt.max_chunk_vertices = static_cast<uint32_t>(std::atoi(next().c_str()));
        else if (a == "--no-collision") vopt.collision = false;
        else if (a == "--bsp") bsp_path = next();
        else if (a == "--no-bsp") use_bsp = false;
        else if (a == "--no-nav") use_nav = false;
        else if (a == "-h" || a == "--help") { usage(); return 0; }
        else if (!a.empty() && a[0] == '-') { std::fprintf(stderr, "unknown option %s\n", a.c_str()); usage(); return 1; }
        else if (in.empty()) in = a;
        else { usage(); return 1; }
    }
    if (in.empty()) { usage(); return 1; }
    if (name.empty()) {
        name = fs::path(in).filename().string();
        for (const char* suf : {"_d.vmf", ".vmf"}) {
            const std::string s(suf);
            if (name.size() > s.size() && name.compare(name.size() - s.size(), s.size(), s) == 0) { name.resize(name.size() - s.size()); break; }
        }
    }

    using clock = std::chrono::steady_clock;
    auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    const auto t0 = clock::now();
    vmf::Map map;
    try {
        map = vmf::load_file(in);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s: %s\n", in.c_str(), e.what());
        return 2;
    }
    mesh::BuildStats bst;
    mesh::Mesh m = mesh::build(map, bopt, bst);
    std::printf("input           %s -> %s\n", in.c_str(), name.c_str());
    std::printf("brushes         %zu (%zu invalid, skipped; %zu outside-centred, clipped to the region), %zu render faces\n", bst.brushes,
                bst.brushes_failed, bst.brushes_clipped, bst.faces);

    // Base map name of the VMF: "c1m1_hotel_d.vmf" -> "c1m1_hotel".
    std::string base = fs::path(in).filename().string();
    for (const char* suf : {"_d.vmf", ".vmf"}) {
        const std::string s(suf);
        if (base.size() > s.size() && base.compare(base.size() - s.size(), s.size(), s) == 0) { base.resize(base.size() - s.size()); break; }
    }
    gamefs::GameFS gfs;
    bool gfs_ok = false;
    std::string gfs_err;
    if (!game_dir.empty()) gfs_ok = gfs.mount_gameinfo(game_dir, mod, &gfs_err);
    bsp::Map bmap;
    bool have_bsp = false;
    if (use_bsp && vopt.collision) {
        if (bsp_path.empty() && gfs_ok)
            for (const auto& mi : gfs.mounts()) {
                const fs::path p = fs::path(mi.dir) / "maps" / (base + ".bsp");
                std::error_code ec;
                if (fs::is_regular_file(p, ec)) { bsp_path = p.string(); break; }
            }
        if (!bsp_path.empty()) {
            try {
                bmap = bsp::load(bsp_path);
                have_bsp = true;
                std::printf("compiled map    %s (revision %d)\n", bsp_path.c_str(), bmap.map_revision);
            } catch (const std::exception& e) {
                std::fprintf(stderr, "bsp: %s (falling back to VMF collision)\n", e.what());
            }
        } else {
            std::printf("compiled map    %s.bsp not found; VMF collision fallback\n", base.c_str());
        }
    }

    // Lightmaps (task 12): brush surfaces come from the compiled map's faces, which carry the
    // lightmaps; the VMF still provides displacements (stage 1), props, collision fallback, spawn.
    double lm_exposure = 1.0;
    std::unique_ptr<proplight::Lighting> prop_lighting;
    if (lightmaps && have_bsp && textures && gfs_ok) {
        std::string perr;
        if (!gfs.add_pakfile(bmap.pakfile, base + ".bsp pakfile", &perr)) std::printf("pakfile         %s\n", perr.c_str());
        mesh::BuildOptions bo2 = bopt;
        bo2.brush_faces = false;
        mesh::BuildStats bst2;
        m = mesh::build(map, bo2, bst2);
        bspmesh::Options lo;
        lo.bbox = bopt.bbox;
        bspmesh::Stats ls;
        bspmesh::add_faces(bmap, lo, m, ls);
        std::printf("compiled faces  %zu (%zu lit, %zu fullbright; %zu luxels; %zu brush entity models), skipped %zu flags, %zu tools, %zu outside\n",
                    ls.faces, ls.lit, ls.fullbright, ls.luxels, ls.brush_models, ls.skipped_flags, ls.skipped_tool, ls.outside);
        std::printf("lighting        p90 %.3f linear, exposure %.1fx; %zu displacements lit, %zu unmatched\n", ls.p90, ls.exposure,
                    ls.disp_lit, ls.disp_unmatched);
        lm_exposure = ls.exposure;
        prop_lighting = std::make_unique<proplight::Lighting>(bmap, gfs, bopt.bbox);
    } else if (lightmaps) {
        std::printf("lighting        none (needs the compiled map and game textures)\n");
    }

    std::vector<props::CollisionHull> prop_hulls;
    if (with_props && textures && gfs_ok) {
        props::Options po;
        po.bbox = bopt.bbox;
        po.lighting = prop_lighting.get();
        po.exposure = lm_exposure;
        // Settling physics props needs the world's solid surfaces: compiled brushes (exact).
        struct GroundBrush { vmf::Bounds bb; std::vector<phy::Plane> planes; };
        std::vector<GroundBrush> ground;
        if (have_bsp)
            for (int bi : bmap.world_brushes()) {
                const bsp::Brush& br = bmap.brushes[static_cast<size_t>(bi)];
                if (!(br.contents & (bsp::CONTENTS_SOLID | bsp::CONTENTS_WINDOW | bsp::CONTENTS_GRATE))) continue;
                GroundBrush g;
                for (int k2 = 0; k2 < br.num_sides; ++k2) {
                    const bsp::Plane& pl = bmap.planes[bmap.sides[static_cast<size_t>(br.first_side + k2)].plane];
                    g.planes.push_back({pl.n, pl.d});
                    // axial planes give the bounds
                    if (pl.n.x == 1) g.bb.hi.x = pl.d;
                    if (pl.n.x == -1) g.bb.lo.x = -pl.d;
                    if (pl.n.y == 1) g.bb.hi.y = pl.d;
                    if (pl.n.y == -1) g.bb.lo.y = -pl.d;
                }
                ground.push_back(std::move(g));
            }
        // Displacement surfaces (terrain, the rooftop's blended roof) as triangles.
        struct GroundTri { vmf::Vec3 a, b, c; };
        std::vector<GroundTri> disp_tris;
        for (const mesh::Face& f : m.faces)
            if (f.kind == mesh::FaceKind::Displacement && f.idx.size() == 3)
                disp_tris.push_back({m.verts[f.idx[0]], m.verts[f.idx[1]], m.verts[f.idx[2]]});
        po.ground_below = [&ground, &disp_tris](double x, double y, double z) {
            double best = -1e300;
            for (const GroundTri& t : disp_tris) {  // vertical line vs triangle (barycentric in XY)
                const double d = (t.b.y - t.c.y) * (t.a.x - t.c.x) + (t.c.x - t.b.x) * (t.a.y - t.c.y);
                if (std::fabs(d) < 1e-9) continue;
                const double l1 = ((t.b.y - t.c.y) * (x - t.c.x) + (t.c.x - t.b.x) * (y - t.c.y)) / d;
                const double l2 = ((t.c.y - t.a.y) * (x - t.c.x) + (t.a.x - t.c.x) * (y - t.c.y)) / d;
                const double l3 = 1 - l1 - l2;
                if (l1 < 0 || l2 < 0 || l3 < 0) continue;
                const double tz = l1 * t.a.z + l2 * t.b.z + l3 * t.c.z;
                if (tz <= z && tz > best) best = tz;
            }
            for (const GroundBrush& g : ground) {
                if (x < g.bb.lo.x || x > g.bb.hi.x || y < g.bb.lo.y || y > g.bb.hi.y) continue;
                const double top = props::vertical_top(g.planes, x, y);
                if (top <= z && top > best) best = top;
            }
            return best;
        };
        props::Stats pst;
        const size_t faces_before = m.faces.size();
        props::add_props(map, gfs, po, m, pst, &prop_hulls);
        std::printf("prop collision  %zu hulls from %zu props (%zu without .phy, %zu doors/non-solid/ragdolls, %zu small debris, %zu bad hulls)\n",
                    pst.coll_hulls, pst.coll_props, pst.coll_no_phy, pst.coll_not_solid, pst.coll_debris, pst.coll_bad_hulls);
        std::printf("props           %zu placed (%zu triangles), %zu outside region, %zu start disabled, %zu failed, %zu meshes untextured\n",
                    pst.placed, pst.triangles, pst.outside, pst.disabled, pst.failed, pst.unresolved_materials);
        std::vector<std::pair<size_t, std::string>> heavy;
        for (const auto& [mdl_name, n] : pst.tris_by_model) heavy.push_back({n, mdl_name});
        std::sort(heavy.rbegin(), heavy.rend());
        for (size_t i = 0; i < heavy.size() && i < 6; ++i) std::printf("                %7zu tris  %s\n", heavy[i].first, heavy[i].second.c_str());
        std::printf("                %zu physics props settled onto the surface below (largest drop %.1f units)\n", pst.settled,
                    pst.settled_max);
        if (prop_lighting)
            std::printf("prop lighting   %zu baked (.vhv, scale %.2fx from %zu props), %zu ambient cube (scale %.1fx from %zu props), %zu unlit\n",
                        prop_lighting->baked, prop_lighting->baked_scale(), prop_lighting->baked_calibration_props(), prop_lighting->ambient,
                        prop_lighting->ambient_scale(), prop_lighting->calibration_props(), prop_lighting->unlit);
        for (const auto& [cls, n] : pst.by_class) std::printf("                %-30s %zu\n", cls.c_str(), n);
        for (const std::string& f : pst.failures) std::printf("  prop failed: %s\n", f.c_str());
        (void)faces_before;
    }
    assets::Library lib;
    if (textures) {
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
    // L4D2's skies only have $hdrcompressedtexture (no LDR $basetexture), which is decoded as
    // rgb * alpha * 16 (Source's compressed-HDR scale) and clamped to 8 bits.
    struct SkyTex { vtf::Texture vtf; float hdr_scale = 0; std::string name; };
    std::vector<SkyTex> sky_tex;
    if (textures && sky) {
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
                if (it != mt.params.end()) st.hdr_scale = 16.f;
                else it = mt.params.find("$basetexture");
                if (it == mt.params.end()) { why = mt.name + ": no $hdrcompressedtexture or $basetexture"; break; }
                st.name = vmt::normalize_texture(it->second);
                std::vector<uint8_t> bytes;
                std::string e;
                if (!gfs.read("materials/" + st.name + ".vtf", bytes) || !vtf::parse(std::move(bytes), st.vtf, &e)) {
                    why = "cannot read " + st.name + ".vtf " + e;
                    break;
                }
                sky_tex.push_back(std::move(st));
            }
            if (sky_tex.size() == 6) {
                for (const SkyTex& st : sky_tex) vin.sky.push_back({st.name, st.vtf.width, st.vtf.height});
                std::printf("sky             %s (%dx%d sides, %s)\n", skyname.c_str(), sky_tex[0].vtf.width, sky_tex[0].vtf.height,
                            sky_tex[0].hdr_scale > 0 ? "compressed HDR -> RGBA8" : "LDR");
            } else {
                std::printf("sky             %s skipped: %s\n", skyname.c_str(), why.c_str());
                sky_tex.clear();
            }
        }
    }

    vin.mesh = &m;
    vin.prop_hulls = &prop_hulls;
    vin.map = &map;
    if (have_bsp) vin.bsp = &bmap;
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
    std::vector<uint8_t> bytes;
    vmapw::Stats vst;
    std::string err;
    if (!vmapw::build_vmap(vin, vopt, bytes, &vst, &err)) { std::fprintf(stderr, "build: %s\n", err.c_str()); return 3; }

    // Self-check with the same reader the Vita uses.
    vmapfmt::VmapView view;
    const char* perr = nullptr;
    if (!vmapfmt::parse_vmap(bytes.data(), bytes.size(), &view, &perr)) {
        std::fprintf(stderr, "internal error: written .vmap fails validation: %s\n", perr);
        return 3;
    }
    const fs::path vmap_path = fs::path(out_dir) / "maps" / (name + ".vmap");
    if (!write_file(vmap_path, bytes, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }

    // Task 14e: the map's navigation mesh, cropped to the region, as <name>.vnav.
    if (use_nav && gfs_ok) {
        std::string nav_path;
        for (const auto& mi : gfs.mounts()) {
            const fs::path p = fs::path(mi.dir) / "maps" / (base + ".nav");
            std::error_code ec;
            if (fs::is_regular_file(p, ec)) { nav_path = p.string(); break; }
        }
        nav::Mesh nm;
        std::vector<uint8_t> vn;
        nav::VnavStats ns;
        std::string nerr;
        if (nav_path.empty()) {
            std::printf("navigation      none (no maps/%s.nav)\n", base.c_str());
        } else if (!nav::load(nav_path, &nm, &nerr) || !nav::build_vnav(nm, bopt.bbox, 64.f, vn, &ns, &nerr)) {
            std::printf("navigation      %s: %s (skipped)\n", nav_path.c_str(), nerr.c_str());
        } else {
            if (!write_file(fs::path(out_dir) / "maps" / (name + ".vnav"), vn, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 3; }
            std::printf("navigation      %s: %zu of %zu areas, %zu connections (%zu leave the region), %zu bytes\n", nav_path.c_str(),
                        ns.areas_kept, ns.areas_in, ns.connections_kept, ns.connections_dropped, vn.size());
        }
    }

    size_t tex_written = 0, tex_bytes = 0;
    for (const auto& t : lib.textures) {
        if (!t.ok) continue;
        std::vector<uint8_t> vt;
        if (!vmapw::build_vtex(t.vtf, tex_max, vt, &err)) { std::fprintf(stderr, "vtex %s: %s\n", t.name.c_str(), err.c_str()); return 3; }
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
        if (!vmapw::build_vtex(st.vtf, tex_max, vt, &err, st.hdr_scale)) { std::fprintf(stderr, "vtex %s: %s\n", st.name.c_str(), err.c_str()); return 3; }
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

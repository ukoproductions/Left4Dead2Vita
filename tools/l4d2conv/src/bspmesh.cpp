// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bspmesh.h"

#include "disp.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <sstream>

#include "geom.h"
#include "props.h"

namespace bspmesh {

double luxel_linear(uint8_t c, int8_t exponent) { return c * std::ldexp(1.0, exponent) / 255.0; }

uint8_t tonemap(double linear) {
    const double g = std::pow(std::max(0.0, linear), 1.0 / 2.2) * 0.5;  // half: shader doubles
    return static_cast<uint8_t>(std::lround(std::clamp(g, 0.0, 1.0) * 255.0));
}

double most_exposure(const vmf::Map& map) {
    const auto same = [](std::string_view a, std::string_view b) {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
    };
    std::vector<std::string> names;
    for (const vmf::Entity& e : map.entities)
        if (same(e.classname, "env_tonemap_controller")) names.emplace_back(e.get("targetname"));
    double most = 0;
    for (const vmf::Entity& e : map.entities)
        for (const vmf::KeyValue& kv : e.keys) {
            // An output: "target,input,parameter,delay,times", the separator 0x1b in newer maps.
            const std::string_view v = kv.value;
            const char sep = v.find('\x1b') != std::string_view::npos ? '\x1b' : ',';
            const size_t a = v.find(sep), b = a == std::string_view::npos ? a : v.find(sep, a + 1);
            if (b == std::string_view::npos || !same(v.substr(a + 1, b - a - 1), "SetAutoExposureMax")) continue;
            if (std::none_of(names.begin(), names.end(), [&](const std::string& n) { return same(n, v.substr(0, a)); })) continue;
            const double to = std::atof(std::string(v.substr(b + 1)).c_str());
            if (to < 20 && to > most) most = to;
        }
    return most > 0 ? most : 8;
}

namespace {

// Brush entities drawn: model N of "*N" and where it stands. `separate` (task 24): the faces are
// tagged with their model (Face::brush_model).
using BrushModelRef = BrushEntity;

}  // namespace

namespace {
// v0.66.4 [SDK] A face's light after its first style: one block a style, of 1 page or, for a bumped face,
// 4 (the flat one first). Blocks that are black everywhere are left out.
struct StyleLinear { int style = 0; std::vector<float> lin; };
std::vector<StyleLinear> styled_light(const bsp::Map& bm, const bsp::Face& f, uint32_t surf_flags, size_t samples) {
    std::vector<StyleLinear> out;
    const size_t block = samples * 4 * ((surf_flags & bsp::SURF_BUMPLIGHT) ? 4 : 1);
    for (size_t k = 1; k < 4 && f.styles[k] != 255; ++k) {
        const size_t at = static_cast<size_t>(f.light_ofs) + k * block;
        if (at + samples * 4 > bm.lighting.size()) break;
        StyleLinear s;
        s.style = f.styles[k];
        s.lin.resize(samples * 3);
        bool any = false;
        for (size_t i = 0; i < samples; ++i) {
            const uint8_t* src = &bm.lighting[at + i * 4];
            const int8_t e = static_cast<int8_t>(src[3]);
            for (size_t c = 0; c < 3; ++c) {
                s.lin[i * 3 + c] = static_cast<float>(luxel_linear(src[c], e));
                any = any || src[c];
            }
        }
        if (any && s.style != 0) out.push_back(std::move(s));
    }
    return out;
}
// [SDK] Whether a brush entity's brushes block a survivor when the map starts.
//  - func_brush: "Solidity" 0 = toggles with the entity (solid unless StartDisabled), 1 = never,
//    2 = always.
//  - func_wall, func_lod, func_detail, movers, breakables, buttons, physboxes: solid.
//  - func_illusionary, func_clip_vphysics (physics objects only), func_playerinfected_clip and
//    func_playerghostinfected_clip (the infected team only), func_block_charge (chargers only),
//    func_nav_* / func_detail_blocker / func_precipitation* / fog_volume / func_simpleladder and
//    every trigger: not solid.
//  - func_movelinear with spawnflag 8, func_rotating with spawnflag 64, func_tracktrain with
//    spawnflag 8: passable.
bool solid_to_survivors(const vmf::Entity& e) {
    const std::string& c = e.classname;
    auto sf = [&]() { return std::atoi(std::string(e.get("spawnflags")).c_str()); };
    if (c == "func_brush") {
        const int solidity = std::atoi(std::string(e.get("Solidity")).c_str());
        if (solidity == 1) return false;
        if (solidity == 2) return true;
        return std::atoi(std::string(e.get("StartDisabled")).c_str()) == 0;
    }
    if (c == "func_movelinear") return (sf() & 8) == 0;
    if (c == "func_rotating") return (sf() & 64) == 0;
    if (c == "func_tracktrain") return (sf() & 8) == 0;
    if (c == "func_wall_toggle") return (sf() & 1) == 0;
    static const char* const kSolid[] = {"func_wall", "func_lod", "func_detail", "func_door", "func_door_rotating", "func_button",
                                         "func_button_timed", "func_platrot",  // v0.66.0
                                         "func_rot_button", "momentary_rot_button", "func_breakable", "func_breakable_surf",
                                         "func_physbox", "func_physbox_multiplayer", "func_elevator", "func_monitor",
                                         "func_reflective_glass"};
    for (const char* k : kSolid)
        if (c == k) return true;
    return false;
}
}  // namespace

std::vector<BrushEntity> brush_entities(const bsp::Map& bm) {
    static const char* const kMovers[] = {"func_button", "func_movelinear", "func_door", "func_door_rotating", "func_elevator",
                                          "func_button_timed", "func_platrot",  // v0.66.0 the generators and train doors to hold USE on; c10m4's ramp
                                          "func_rotating", "func_tracktrain", "func_breakable", "func_breakable_surf",
                                          "func_physbox", "func_physbox_multiplayer", "func_wall_toggle", "func_rot_button",
                                          "momentary_rot_button"};
    std::vector<BrushEntity> out;
    const std::vector<vmf::Entity> ents = bsp::parse_entities(bm.entities);
    for (size_t i = 0; i < ents.size(); ++i) {
        const vmf::Entity& e = ents[i];
        const std::string_view model = e.get("model");
        if (model.size() < 2 || model[0] != '*') continue;
        BrushEntity b;
        b.entity = static_cast<int>(i);
        b.model = std::atoi(std::string(model.substr(1)).c_str());
        if (b.model <= 0 || static_cast<size_t>(b.model) >= bm.models.size()) continue;
        b.classname = e.classname;
        b.targetname = std::string(e.get("targetname"));
        set_placement(&b, e);
        for (const char* k : kMovers) b.mover = b.mover || e.classname == k;
        // [SDK] info_changelevel is a trigger too (CChangeLevel : CBaseTrigger): the end saferoom.
        // [Data] func_simpleladder is a non-solid volume the movement climbs: kept apart the same way.
        b.trigger = e.classname.rfind("trigger_", 0) == 0 || e.classname == "info_changelevel" || e.classname == "func_simpleladder" ||
                    e.classname == "func_nav_blocker" ||  // v0.62.8: the nav areas it closes are those in its box
                    e.classname == "func_nav_attribute_region";  // v0.66.0 the nav areas it marks
        // v0.66.0 the other volumes something happens in: fires go out, bots go round or do not cross,
        // bodies fade, it rains; and those that choose the fog, the colours and the exposure.
        static const char* const kVolumes[] = {"func_extinguisher", "func_nav_avoidance_obstacle", "func_nav_connection_blocker", "func_ragdoll_fader",
                                               "func_precipitation", "func_precipitation_blocker", "fog_volume", "color_correction_volume"};
        for (const char* k : kVolumes) b.trigger = b.trigger || e.classname == k;
        const bool named = !b.targetname.empty() || !e.get("parentname").empty();
        const bool static_class = vmf::is_static_brush_class(e.classname);
        b.separate = b.mover || b.trigger || (static_class && named);
        b.merged = static_class && !b.separate;
        b.solid = solid_to_survivors(e);
        out.push_back(std::move(b));
    }
    return out;
}

void set_placement(BrushEntity* b, const vmf::Entity& e) {
    b->origin = e.origin.value_or(vmf::Vec3{});
    double a[3] = {0, 0, 0};
    if (e.classname == "func_wall" || e.classname == "func_wall_toggle") return;
    if (std::sscanf(std::string(e.get("angles")).c_str(), "%lf %lf %lf", &a[0], &a[1], &a[2]) != 3) return;
    b->turned = a[0] != 0 || a[1] != 0 || a[2] != 0;
    if (!b->turned) return;
    props::angle_matrix(a[0], a[1], a[2], b->axes);
    for (auto& row : b->axes)
        for (double& v : row)  // a quarter turn is one exactly
            if (std::fabs(v - std::round(v)) < 1e-7) v = std::round(v);
}

bool place_brush(const bsp::Map& bm, int brush, const BrushEntity& be, PlacedBrush* out) {
    out->planes.clear();
    out->texinfo.clear();
    const bsp::Brush& br = bm.brushes[static_cast<size_t>(brush)];
    for (int k = 0; k < br.num_sides; ++k) {
        const bsp::BrushSide& sd = bm.sides[static_cast<size_t>(br.first_side + k)];
        const bsp::Plane& p = bm.planes[sd.plane];
        const vmf::Vec3 n = be.turn(p.n);
        out->planes.push_back({n, p.d + geom::dot(n, be.origin)});  // n.(R x + o) = d + n.o
        out->texinfo.push_back(sd.texinfo);
    }
    // Every compiled brush carries its six axial planes, so the box comes straight from them.
    auto box = [&]() {
        vmf::Bounds bb;
        bb.lo = {-1e30, -1e30, -1e30};
        bb.hi = {1e30, 1e30, 1e30};
        int axial = 0;
        for (const geom::Plane& p : out->planes) {
            if (p.n.x == 1) { bb.hi.x = p.d; ++axial; } else if (p.n.x == -1) { bb.lo.x = -p.d; ++axial; }
            if (p.n.y == 1) { bb.hi.y = p.d; ++axial; } else if (p.n.y == -1) { bb.lo.y = -p.d; ++axial; }
            if (p.n.z == 1) { bb.hi.z = p.d; ++axial; } else if (p.n.z == -1) { bb.lo.z = -p.d; ++axial; }
        }
        out->box = bb;
        return axial >= 6 && bb.lo.x <= bb.hi.x && bb.lo.y <= bb.hi.y && bb.lo.z <= bb.hi.z;
    };
    if (box()) return true;
    if (!be.turned) return false;
    // Only the extent is wanted, so a brush whose bevels run almost along a side (three of c1m3's panes)
    // counts too, though its faces do not close.
    const geom::BrushPolys polys = geom::build_convex(out->planes);
    if (polys.faces.size() < 4) return false;
    vmf::Bounds bb;
    for (const geom::Face& f : polys.faces)
        for (const vmf::Vec3& v : f.verts) bb.add(v);
    const geom::Plane sides[6] = {{{1, 0, 0}, bb.hi.x}, {{-1, 0, 0}, -bb.lo.x}, {{0, 1, 0}, bb.hi.y}, {{0, -1, 0}, -bb.lo.y}, {{0, 0, 1}, bb.hi.z}, {{0, 0, -1}, -bb.lo.z}};
    for (const geom::Plane& s : sides) {
        bool have = false;
        for (const geom::Plane& p : out->planes) have = have || (p.n.x == s.n.x && p.n.y == s.n.y && p.n.z == s.n.z);
        if (have) continue;
        out->planes.push_back(s);
        out->texinfo.push_back(-1);
    }
    return box();
}

void add_faces(const bsp::Map& bm, const Options& opt, mesh::Mesh& out, Stats& st) {
    // Linear samples are collected first (exposure needs the whole region), tone-mapped at the end.
    std::vector<std::vector<float>> linear;  // per new lightmap: (w*h*3) linear RGB
    std::vector<std::vector<StyleLinear>> styled;  // v0.66.4 beside it: the lamps with a style
    const size_t first_lightmap = out.lightmaps.size();
    std::vector<BrushModelRef> models(1);
    // Merged static brush entities and (task 24) separate ones, which keep their model number.
    for (const BrushEntity& be : brush_entities(bm)) {
        if (!be.merged && !(be.separate && !be.trigger)) continue;
        models.push_back(be);
        ++st.brush_models;
        if (be.separate) ++st.separate_models;
    }
    // Task 16b-2: the clusters of the leaves holding each face ([SDK] LUMP_LEAFFACES).
    const std::vector<std::vector<uint16_t>> face_cl = bsp::face_clusters(bm);
    constexpr int32_t kSkipFlags = bsp::SURF_NODRAW | bsp::SURF_SKY | bsp::SURF_SKY2D | bsp::SURF_HINT | bsp::SURF_SKIP | bsp::SURF_TRIGGER;

    for (const BrushModelRef& mr : models) {
        const bsp::Model& md = bm.models[static_cast<size_t>(mr.model)];
        // Brush entities (model > 0) are in no leaf's face list: the engine links an entity to
        // the leaves its bounds touch. Their faces take the clusters of those leaves. [SDK]
        int32_t model_set = -1;
        if (mr.model != 0) {
            vmf::Bounds mb;
            for (int fi = md.first_face; fi < md.first_face + md.num_faces; ++fi)
                for (const vmf::Vec3& p : bsp::face_polygon(bm, bm.faces[static_cast<size_t>(fi)])) mb.add(mr.place(p));
            if (mb.valid()) {
                mb.lo = mb.lo - vmf::Vec3{1, 1, 1};
                mb.hi = mb.hi + vmf::Vec3{1, 1, 1};
                model_set = out.cluster_set_index(bsp::leaf_clusters(bm, bsp::leaves_in_box(bm, mb)));
            }
        }
        for (int fi = md.first_face; fi < md.first_face + md.num_faces; ++fi) {
            const bsp::Face& f = bm.faces[static_cast<size_t>(fi)];
            if (f.texinfo < 0) { ++st.skipped_flags; continue; }
            const bsp::TexInfo& ti = bm.texinfo[static_cast<size_t>(f.texinfo)];
            if (ti.flags & kSkipFlags) { ++st.skipped_flags; continue; }
            if (f.dispinfo >= 0) continue;  // drawn as its displacement below
            const std::string& mat = bm.texinfo_material[static_cast<size_t>(f.texinfo)];
            if (opt.hidden ? opt.hidden(mat) : mat.rfind("tools/", 0) == 0) { ++st.skipped_tool; continue; }

            // Front side: vbsp emits face windings clockwise seen from the front (consistent on
            // every face). The dface side flag is not: on c1m4, 42% of model-0 faces have a
            // plane/side normal opposite to their winding, and checked cases (the saferoom
            // hallway wall) show the winding is right. So the normal comes from the winding and
            // the polygon is reversed to our CCW-from-front convention.
            std::vector<vmf::Vec3> poly = bsp::face_polygon(bm, f);
            for (vmf::Vec3& p : poly) p = mr.place(p);
            vmf::Vec3 pn{0, 0, 0};
            for (size_t i = 1; i + 1 < poly.size(); ++i) pn = pn + geom::cross(poly[i] - poly[0], poly[i + 1] - poly[0]);
            if (geom::length(pn) < 1e-9) { ++st.outside; continue; }
            const vmf::Vec3 n = pn * -1.0;
            std::reverse(poly.begin(), poly.end());
            if (opt.bbox) {
                const vmf::Bounds& r = *opt.bbox;
                const geom::Plane box[6] = {{{1, 0, 0}, r.hi.x}, {{-1, 0, 0}, -r.lo.x}, {{0, 1, 0}, r.hi.y},
                                            {{0, -1, 0}, -r.lo.y}, {{0, 0, 1}, r.hi.z}, {{0, 0, -1}, -r.lo.z}};
                for (const geom::Plane& p : box) geom::clip_winding(poly, p, 1e-6);
                geom::clean_winding(poly, 1e-4);
                if (poly.size() < 3) { ++st.outside; continue; }
            }

            mesh::Face mf;
            mf.kind = mesh::FaceKind::Brush;
            mf.material = out.material_index(mat);
            mf.solid_id = -fi - 1;  // compiled face (negative: not a VMF solid id)
            if (static_cast<size_t>(fi) < face_cl.size()) mf.cluster_set = out.cluster_set_index(face_cl[static_cast<size_t>(fi)]);
            if (mf.cluster_set < 0) mf.cluster_set = model_set;
            if (mr.separate) {
                mf.brush_model = mr.model;
                mf.cluster_set = -1;  // it can move: always drawn (frustum-culled)
            }
            mf.side_id = f.hammer_face;
            mf.normal = geom::normalize(n);
            // Texture projection: u = (dot(P, tex[0].xyz) + tex[0].w) / width (texels), as Hammer.
            mf.uaxis = {{ti.tex[0][0], ti.tex[0][1], ti.tex[0][2]}, ti.tex[0][3], 1.0};
            mf.vaxis = {{ti.tex[1][0], ti.tex[1][1], ti.tex[1][2]}, ti.tex[1][3], 1.0};
            for (const vmf::Vec3& p : poly) {
                const uint32_t i = out.add_vertex(p);
                if (mf.idx.empty() || mf.idx.back() != i) mf.idx.push_back(i);
            }
            if (mf.idx.size() > 1 && mf.idx.front() == mf.idx.back()) mf.idx.pop_back();
            if (mf.idx.size() < 3) { ++st.outside; continue; }

            // Lightmap: style 0, first page (bumped faces store 4 pages: flat + 3 bump bases).
            const int lw = f.lm_size[0] + 1, lh = f.lm_size[1] + 1;
            const size_t samples = static_cast<size_t>(lw) * static_cast<size_t>(lh);
            const bool has_lm = opt.lightmaps && !(ti.flags & bsp::SURF_NOLIGHT) && f.light_ofs >= 0 && f.styles[0] != 255 && lw > 0 && lh > 0 &&
                                static_cast<size_t>(f.light_ofs) + samples * 4 <= bm.lighting.size();
            if (has_lm) {
                mesh::Lightmap lm;
                lm.w = lw;
                lm.h = lh;
                const uint8_t* src = bm.lighting.data() + f.light_ofs;
                std::vector<float> lin(samples * 3);
                for (size_t k = 0; k < samples; ++k) {
                    const int8_t e = static_cast<int8_t>(src[k * 4 + 3]);
                    for (size_t c = 0; c < 3; ++c) lin[k * 3 + c] = static_cast<float>(luxel_linear(src[k * 4 + c], e));
                }
                styled.push_back(styled_light(bm, f, static_cast<uint32_t>(ti.flags), samples));
                linear.push_back(std::move(lin));
                mf.lightmap = static_cast<int>(out.lightmaps.size());
                out.lightmaps.push_back(std::move(lm));
                mf.lm_s = {{ti.lm[0][0], ti.lm[0][1], ti.lm[0][2]}, ti.lm[0][3] - f.lm_mins[0], 1.0};
                mf.lm_t = {{ti.lm[1][0], ti.lm[1][1], ti.lm[1][2]}, ti.lm[1][3] - f.lm_mins[1], 1.0};
                if (mr.model != 0) {  // projections were for the model's own space
                    mr.place(&mf.lm_s);
                    mr.place(&mf.lm_t);
                }
                ++st.lit;
                st.luxels += samples;
            } else if (opt.lightmaps) {
                mf.lightmap = mesh::Face::kFullbright;
                ++st.fullbright;
            }
            if (mr.model != 0) {
                mr.place(&mf.uaxis);
                mr.place(&mf.vaxis);
            }
            if (mf.cluster_set < 0) ++(mr.model == 0 ? st.no_cluster_world : st.no_cluster_entity);
            out.faces.push_back(std::move(mf));
            ++st.faces;
        }
    }

    // Displacements (task 16b): surfaces from the compiled map's dispinfo and dDispVert entries
    // (disp::build_bsp, identical to the VMF tessellation), each with its base face's lightmap.
    if (opt.displacements) {
        for (size_t di = 0; di < bm.disps.size(); ++di) {
            const bsp::Map::DispInfo& d = bm.disps[di];
            const bsp::Face& f = bm.faces[static_cast<size_t>(d.map_face)];
            if (f.texinfo < 0) continue;
            const bsp::TexInfo& ti = bm.texinfo[static_cast<size_t>(f.texinfo)];
            if (ti.flags & kSkipFlags) { ++st.skipped_flags; continue; }
            const std::string& mat = bm.texinfo_material[static_cast<size_t>(f.texinfo)];
            if (opt.hidden ? opt.hidden(mat) : mat.rfind("tools/", 0) == 0) { ++st.skipped_tool; continue; }
            disp::DispMesh dm;
            if (!disp::build_bsp(bm, static_cast<int>(di), dm, nullptr)) { ++st.disp_unmatched; continue; }
            if (opt.bbox) {  // kept whole when it reaches into the region (as mesh::build)
                vmf::Bounds db;
                for (const vmf::Vec3& p : dm.pos) db.add(p);
                const vmf::Bounds& r = *opt.bbox;
                if (db.hi.x <= r.lo.x || db.lo.x >= r.hi.x || db.hi.y <= r.lo.y || db.lo.y >= r.hi.y || db.hi.z <= r.lo.z ||
                    db.lo.z >= r.hi.z) {
                    ++st.outside;
                    continue;
                }
            }

            // Lightmap of the base face. Displacement lightmaps are laid out over the
            // displacement's own grid, not by the face's lightmap vectors: with c0 the base corner
            // nearest the dispinfo start position (corners in the file's winding), u along
            // c0->c1 and v along c0->c3 (0..1), luxel s = v * lm_size[0] and t = u * lm_size[1].
            // Found on c2m1 by lighting continuity across 250 corners shared by neighbouring
            // displacements: this variant differs by 4.4 of 255 on average, the planar vectors
            // (and their flips) by 12.9-18.9, the seven other grid variants by 11.4-24.9. The
            // base face is a parallelogram, so u and v are linear in the flat position and fit the
            // planar lm_s/lm_t representation.
            int lightmap = mesh::Face::kFakeLit;
            vmf::TexAxis lm_s, lm_t;
            const int lw = f.lm_size[0] + 1, lh = f.lm_size[1] + 1;
            const size_t samples = static_cast<size_t>(lw) * static_cast<size_t>(lh);
            const std::vector<vmf::Vec3> base = bsp::face_polygon(bm, f);
            if (!opt.lightmaps || (ti.flags & bsp::SURF_NOLIGHT)) {
                lightmap = opt.lightmaps ? mesh::Face::kFullbright : mesh::Face::kFakeLit;
            } else if (f.light_ofs >= 0 && f.styles[0] != 255 && static_cast<size_t>(f.light_ofs) + samples * 4 <= bm.lighting.size() &&
                       base.size() == 4) {
                int k0 = 0;
                for (int k = 1; k < 4; ++k)
                    if (geom::length(base[static_cast<size_t>(k)] - d.start) < geom::length(base[static_cast<size_t>(k0)] - d.start)) k0 = k;
                const vmf::Vec3 c0 = base[static_cast<size_t>(k0)];
                const vmf::Vec3 e1 = base[static_cast<size_t>((k0 + 1) % 4)] - c0, e3 = base[static_cast<size_t>((k0 + 3) % 4)] - c0;
                const double ga = geom::dot(e1, e1), gb = geom::dot(e1, e3), gc = geom::dot(e3, e3), den = ga * gc - gb * gb;
                if (std::fabs(den) > 1e-9) {
                    const vmf::Vec3 du = (e1 * gc - e3 * gb) * (1.0 / den);  // u = dot(p - c0, du)
                    const vmf::Vec3 dv = (e3 * ga - e1 * gb) * (1.0 / den);  // v = dot(p - c0, dv)
                    const vmf::Vec3 as = dv * static_cast<double>(f.lm_size[0]), at = du * static_cast<double>(f.lm_size[1]);
                    lm_s = {as, -geom::dot(as, c0), 1.0};
                    lm_t = {at, -geom::dot(at, c0), 1.0};
                    const uint8_t* src = bm.lighting.data() + f.light_ofs;
                    std::vector<float> lin(samples * 3);
                    for (size_t k = 0; k < samples; ++k) {
                        const int8_t e = static_cast<int8_t>(src[k * 4 + 3]);
                        for (size_t ch = 0; ch < 3; ++ch) lin[k * 3 + ch] = static_cast<float>(luxel_linear(src[k * 4 + ch], e));
                    }
                    mesh::Lightmap lm;
                    lm.w = lw;
                    lm.h = lh;
                    lightmap = static_cast<int>(out.lightmaps.size());
                    out.lightmaps.push_back(std::move(lm));
                    styled.push_back(styled_light(bm, f, static_cast<uint32_t>(ti.flags), samples));
                    linear.push_back(std::move(lin));
                    ++st.disp_lit;
                    st.luxels += samples;
                }
            }

            const uint32_t mi = out.material_index(mat);
            int32_t disp_set = -2;  // the whole displacement's clusters, for triangles in none (lazy)
            std::vector<uint32_t> vidx(dm.pos.size());
            for (size_t k = 0; k < dm.pos.size(); ++k) vidx[k] = out.add_vertex(dm.pos[k]);
            for (size_t t = 0; t + 2 < dm.tris.size(); t += 3) {
                const uint32_t a = dm.tris[t], b = dm.tris[t + 1], c2 = dm.tris[t + 2];
                if (vidx[a] == vidx[b] || vidx[b] == vidx[c2] || vidx[a] == vidx[c2]) continue;  // collapsed
                const vmf::Vec3 fn = geom::cross(dm.pos[b] - dm.pos[a], dm.pos[c2] - dm.pos[a]);
                if (geom::length(fn) < 1e-9) continue;
                mesh::Face mf;
                mf.kind = mesh::FaceKind::Displacement;
                mf.material = mi;
                mf.solid_id = -static_cast<int64_t>(d.map_face) - 1;
                // Visibility: a displacement's base face is in no leaf, so each triangle takes
                // the clusters of the leaves its bounds (grown by 1 unit, so a triangle lying on
                // a splitting plane counts on both sides) touch. Conservative. [Ours]
                {
                    vmf::Bounds tb;
                    for (uint32_t g : {a, b, c2}) tb.add(dm.pos[g]);
                    tb.lo = tb.lo - vmf::Vec3{1, 1, 1};
                    tb.hi = tb.hi + vmf::Vec3{1, 1, 1};
                    mf.cluster_set = out.cluster_set_index(bsp::leaf_clusters(bm, bsp::leaves_in_box(bm, tb)));
                    if (mf.cluster_set < 0) {  // wholly in solid: as the rest of its displacement
                        if (disp_set == -2) {
                            vmf::Bounds db;
                            for (const vmf::Vec3& p : dm.pos) db.add(p);
                            disp_set = out.cluster_set_index(bsp::leaf_clusters(bm, bsp::leaves_in_box(bm, db)));
                        }
                        mf.cluster_set = disp_set;
                    }
                }
                mf.side_id = f.hammer_face;
                mf.normal = geom::normalize(fn);
                mf.uaxis = {{ti.tex[0][0], ti.tex[0][1], ti.tex[0][2]}, ti.tex[0][3], 1.0};
                mf.vaxis = {{ti.tex[1][0], ti.tex[1][1], ti.tex[1][2]}, ti.tex[1][3], 1.0};
                mf.lightmap = lightmap;
                mf.lm_s = lm_s;
                mf.lm_t = lm_t;
                for (uint32_t g : {a, b, c2}) {
                    mf.idx.push_back(vidx[g]);
                    mf.uv_pos.push_back(dm.flat[g]);
                    mf.corner_normals.push_back(dm.normal[g]);
                    mf.blend.push_back(dm.alpha[g] / 255.f);
                }
                if (mf.cluster_set < 0) ++st.no_cluster_disp;
                out.faces.push_back(std::move(mf));
            }
            ++st.disp_surfaces;
        }
    }

    // Exposure and tone mapping.
    std::vector<float> lum, top;
    for (const auto& lin : linear)
        for (size_t k = 0; k + 2 < lin.size(); k += 3) {
            lum.push_back((lin[k] + lin[k + 1] + lin[k + 2]) / 3.0f);
            top.push_back(std::max({lin[k], lin[k + 1], lin[k + 2]}));
        }
    const auto part = [](std::vector<float>& v, double at) {
        if (v.empty()) return 0.0;
        const auto q = v.begin() + static_cast<std::ptrdiff_t>(static_cast<double>(v.size() - 1) * at);
        std::nth_element(v.begin(), q, v.end());
        return static_cast<double>(*q);
    };
    st.p90 = part(lum, .9);
    st.p999 = part(top, .999);
    const double fits = st.p999 > 0 ? std::pow(2.0, 2.2) / st.p999 : opt.most;  // tonemap's 255 is a light of 2^2.2
    st.exposure = opt.exposure > 0 ? opt.exposure : std::clamp(std::min(opt.most, fits), 1.0, 32.0);
    for (size_t i = 0; i < linear.size(); ++i) {
        mesh::Lightmap& lm = out.lightmaps[first_lightmap + i];
        lm.rgba.resize(static_cast<size_t>(lm.w) * static_cast<size_t>(lm.h) * 4);
        for (size_t k = 0; k * 3 + 2 < linear[i].size(); ++k) {
            for (size_t c = 0; c < 3; ++c) lm.rgba[k * 4 + c] = tonemap(linear[i][k * 3 + c] * st.exposure);
            lm.rgba[k * 4 + 3] = 255;
        }
        for (const StyleLinear& sl : styled[i]) {
            mesh::Lightmap::StyleLight o;
            o.style = sl.style;
            o.rgb.resize(sl.lin.size());
            bool any = false;
            for (size_t k = 0; k < sl.lin.size(); ++k) any = (o.rgb[k] = tonemap(sl.lin[k] * st.exposure)) || any;
            if (any) lm.styles.push_back(std::move(o));
        }
    }
}

}  // namespace bspmesh

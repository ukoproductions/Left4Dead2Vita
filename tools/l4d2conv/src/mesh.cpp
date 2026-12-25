// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mesh.h"

#include <cmath>
#include <cstdio>
#include <fstream>

#include "disp.h"

namespace mesh {

uint32_t Mesh::add_vertex(const Vec3& v) {
    const WeldKey key{std::llround(v.x * 256.0), std::llround(v.y * 256.0), std::llround(v.z * 256.0)};
    auto it = weld_.find(key);
    if (it != weld_.end()) return it->second;
    const uint32_t i = static_cast<uint32_t>(verts.size());
    verts.push_back(v);
    weld_.emplace(key, i);
    return i;
}

int32_t Mesh::cluster_set_index(const std::vector<uint16_t>& clusters) {
    if (clusters.empty()) return -1;
    auto it = cluster_index_.find(clusters);
    if (it != cluster_index_.end()) return it->second;
    const int32_t i = static_cast<int32_t>(cluster_sets.size());
    cluster_sets.push_back(clusters);
    cluster_index_.emplace(clusters, i);
    return i;
}

uint32_t Mesh::material_index(const std::string& m) {
    auto it = mat_index_.find(m);
    if (it != mat_index_.end()) return it->second;
    const uint32_t i = static_cast<uint32_t>(materials.size());
    materials.push_back(m);
    mat_index_.emplace(m, i);
    return i;
}

namespace {

void add_solid(Mesh& m, const vmf::Solid& s, const std::string& owner, const BuildOptions& opt,
               BuildStats& st) {
    const bool outside_centred = opt.bbox && !opt.bbox->contains(vmf::solid_centroid(s));
    if (outside_centred && !opt.clip_overlapping) return;
    geom::BrushPolys bp = geom::build_brush(s, opt.geom);
    if (opt.bbox && opt.clip_overlapping) {
        if (!bp.ok) return;  // only whole, valid brushes are worth clipping
        vmf::Bounds bb;
        for (const geom::Face& f : bp.faces)
            for (const Vec3& v : f.verts) bb.add(v);
        const vmf::Bounds& r = *opt.bbox;
        if (bb.hi.x <= r.lo.x || bb.lo.x >= r.hi.x || bb.hi.y <= r.lo.y || bb.lo.y >= r.hi.y || bb.hi.z <= r.lo.z || bb.lo.z >= r.hi.z)
            return;
        // Keep the part of each face inside the region box. Displacement surfaces that reach
        // into the region are kept whole (task 11c: highway road strips centred just outside
        // the box were missing); clipping a curved surface to the box is not worth it.
        const geom::Plane box[6] = {{{1, 0, 0}, r.hi.x}, {{-1, 0, 0}, -r.lo.x}, {{0, 1, 0}, r.hi.y},
                                    {{0, -1, 0}, -r.lo.y}, {{0, 0, 1}, r.hi.z}, {{0, 0, -1}, -r.lo.z}};
        std::vector<geom::Face> kept;
        for (geom::Face f : bp.faces) {
            if (s.sides[static_cast<size_t>(f.side_index)].disp) {
                kept.push_back(std::move(f));
                continue;
            }
            for (const geom::Plane& p : box) geom::clip_winding(f.verts, p, 1e-6);
            geom::clean_winding(f.verts, 1e-4);
            if (f.verts.size() >= 3) kept.push_back(std::move(f));
        }
        if (kept.empty()) return;
        bp.faces = std::move(kept);
        if (outside_centred) ++st.brushes_clipped;
    }
    ++st.brushes;
    st.redundant_sides += static_cast<size_t>(bp.redundant_sides);
    if (!bp.ok) {
        ++st.brushes_failed;
        if (st.failures.size() < 50)
            st.failures.push_back("solid " + std::to_string(s.id) + " (" + owner + "): " + bp.error);
        // Not emitted: an open brush can produce faces up to the base-winding extent
        // (tens of thousands of units), which would wreck the mesh. Reported instead.
        return;
    }
    // vbsp keeps only the displacement surface of a brush that has one: its other sides are
    // never drawn. Emitting them put flat, stretched strips of the terrain material along
    // displacement edges (task 11c, c2m1 grass).
    bool has_disp = false;
    for (const vmf::Side& sd : s.sides) has_disp = has_disp || sd.disp.has_value();
    for (const geom::Face& gf : bp.faces) {
        const vmf::Side& side = s.sides[static_cast<size_t>(gf.side_index)];
        if (has_disp && !side.disp) {
            ++st.disp_brush_sides_skipped;
            continue;
        }
        const bool tool = vmf::is_tool_material(side.material);
        if (tool && !opt.include_tools) {
            ++st.tool_faces_skipped;
            continue;
        }
        if (side.disp) {
            // Replace the flat base face with the tessellated displacement surface.
            disp::DispMesh dm;
            std::string err;
            if (!disp::build(side, gf, dm, &err)) {
                ++st.displacement_failed;
                if (st.failures.size() < 50)
                    st.failures.push_back("displacement on side " + std::to_string(side.id) + ": " + err);
                continue;
            }
            ++st.displacement_faces;
            const uint32_t mat = m.material_index(vmf::to_lower(side.material));
            std::vector<uint32_t> vidx(dm.pos.size());
            for (size_t k = 0; k < dm.pos.size(); ++k) vidx[k] = m.add_vertex(dm.pos[k]);
            for (size_t t = 0; t + 2 < dm.tris.size(); t += 3) {
                Face f;
                f.kind = FaceKind::Displacement;
                f.material = mat;
                f.solid_id = s.id;
                f.side_id = side.id;
                f.uaxis = side.uaxis;
                f.vaxis = side.vaxis;
                const uint32_t a = dm.tris[t], b = dm.tris[t + 1], c2 = dm.tris[t + 2];
                if (vidx[a] == vidx[b] || vidx[b] == vidx[c2] || vidx[a] == vidx[c2]) continue;  // collapsed
                const Vec3 fn = geom::cross(dm.pos[b] - dm.pos[a], dm.pos[c2] - dm.pos[a]);
                if (geom::length(fn) < 1e-9) continue;
                f.normal = geom::normalize(fn);
                for (uint32_t g : {a, b, c2}) {
                    f.idx.push_back(vidx[g]);
                    f.uv_pos.push_back(dm.flat[g]);
                    f.corner_normals.push_back(dm.normal[g]);
                    f.blend.push_back(dm.alpha[g] / 255.f);
                }
                m.faces.push_back(std::move(f));
                ++st.faces;
                ++st.displacement_tris;
            }
            continue;
        }
        if (!opt.brush_faces) continue;
        Face f;
        f.kind = tool ? FaceKind::Tool : FaceKind::Brush;
        f.material = m.material_index(vmf::to_lower(side.material));
        f.solid_id = s.id;
        f.side_id = side.id;
        f.normal = gf.plane.n;
        f.uaxis = side.uaxis;
        f.vaxis = side.vaxis;
        for (const Vec3& v : gf.verts) {
            const uint32_t i = m.add_vertex(v);
            if (f.idx.empty() || f.idx.back() != i) f.idx.push_back(i);
        }
        if (f.idx.size() > 1 && f.idx.front() == f.idx.back()) f.idx.pop_back();
        if (f.idx.size() < 3) continue;
        m.faces.push_back(std::move(f));
        ++st.faces;
    }
}

}  // namespace

Mesh build(const vmf::Map& map, const BuildOptions& opt, BuildStats& st) {
    Mesh m;
    for (const vmf::Solid& s : map.world_solids) add_solid(m, s, "world", opt, st);
    if (opt.include_entities)
        for (const vmf::Entity& e : map.entities)
            if (vmf::is_static_brush_class(e.classname))
                for (const vmf::Solid& s : e.solids) add_solid(m, s, e.classname, opt, st);
    return m;
}

void compute_uvs(Mesh& m, const std::vector<TexSize>& sizes) {
    for (Face& f : m.faces) {
        if (f.kind == FaceKind::Prop) continue;  // UVs come from the model
        TexSize ts = f.material < sizes.size() ? sizes[f.material] : TexSize{};
        const double w = ts.w > 0 ? ts.w : 512, h = ts.h > 0 ? ts.h : 512;
        const double us = f.uaxis.scale != 0 ? f.uaxis.scale : 0.25, vs = f.vaxis.scale != 0 ? f.vaxis.scale : 0.25;
        f.uv.clear();
        for (size_t c = 0; c < f.idx.size(); ++c) {
            const Vec3& p = f.uv_pos.size() == f.idx.size() ? f.uv_pos[c] : m.verts[f.idx[c]];
            const double u = (geom::dot(p, f.uaxis.axis) / us + f.uaxis.offset) / w;
            const double v = (geom::dot(p, f.vaxis.axis) / vs + f.vaxis.offset) / h;
            f.uv.push_back({static_cast<float>(u), static_cast<float>(v)});
        }
    }
}

void material_color(const std::string& name, double rgb[3]) {
    uint32_t h = 2166136261u;  // FNV-1a
    for (unsigned char c : name) { h ^= c; h *= 16777619u; }
    for (int i = 0; i < 3; ++i) {
        rgb[i] = 0.35 + 0.6 * static_cast<double>((h >> (i * 8)) & 0xFF) / 255.0;
    }
}

bool write_obj(const Mesh& m, const std::string& path, const ObjOptions& opt, std::string* error,
               const std::vector<std::string>* map_kd) {
    std::string mtl_path = path;
    const size_t dot = mtl_path.rfind('.');
    const size_t slash = mtl_path.find_last_of('/');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) mtl_path.resize(dot);
    mtl_path += ".mtl";
    const std::string mtl_name = mtl_path.substr(mtl_path.find_last_of('/') == std::string::npos ? 0 : mtl_path.find_last_of('/') + 1);

    std::ofstream obj(path), mtl(mtl_path);
    if (!obj || !mtl) {
        if (error) *error = "cannot write " + path + " / " + mtl_path;
        return false;
    }

    Vec3 centre;
    if (opt.recenter && !m.verts.empty()) {
        vmf::Bounds b;
        for (const Vec3& v : m.verts) b.add(v);
        centre = {(b.lo.x + b.hi.x) / 2, (b.lo.y + b.hi.y) / 2, (b.lo.z + b.hi.z) / 2};
    }

    char buf[160];
    obj << "# l4d2conv vmf2obj. Source units * " << opt.scale << (opt.y_up ? ", Y-up" : ", Z-up") << "\n";
    obj << "mtllib " << mtl_name << "\n";
    for (const Vec3& v0 : m.verts) {
        const Vec3 v = v0 - centre;
        if (opt.y_up)
            std::snprintf(buf, sizeof buf, "v %.6f %.6f %.6f\n", v.x * opt.scale, v.z * opt.scale, -v.y * opt.scale);
        else
            std::snprintf(buf, sizeof buf, "v %.6f %.6f %.6f\n", v.x * opt.scale, v.y * opt.scale, v.z * opt.scale);
        obj << buf;
    }
    // Texture coordinates: one vt per face corner, in face order (no dedupe; simple and exact).
    bool has_uv = !m.faces.empty();
    for (const Face& f : m.faces) if (f.uv.size() != f.idx.size()) { has_uv = false; break; }
    std::vector<size_t> vt_base(m.faces.size(), 0);
    if (has_uv) {
        size_t n = 0;
        for (size_t fi = 0; fi < m.faces.size(); ++fi) {
            vt_base[fi] = n;
            for (const auto& t : m.faces[fi].uv) {
                std::snprintf(buf, sizeof buf, "vt %.6f %.6f\n", t[0], 1.0f - t[1]);
                obj << buf;
                ++n;
            }
        }
    }
    // y_up maps (x,y,z) -> (x,z,-y), a proper rotation, so winding order is preserved.
    const struct { FaceKind kind; const char* group; } groups[] = {
        {FaceKind::Brush, "brushes"}, {FaceKind::Displacement, "displacements"}, {FaceKind::Tool, "tools"}, {FaceKind::Prop, "props"}};
    for (const auto& g : groups) {
        bool header = false;
        uint32_t cur_mat = UINT32_MAX;
        for (size_t fi = 0; fi < m.faces.size(); ++fi) {
            const Face& f = m.faces[fi];
            if (f.kind != g.kind) continue;
            if (!header) { obj << "g " << g.group << "\n"; header = true; }
            if (f.material != cur_mat) {
                obj << "usemtl " << m.materials[f.material] << "\n";
                cur_mat = f.material;
            }
            obj << "f";
            for (size_t k = 0; k < f.idx.size(); ++k) {
                obj << ' ' << (f.idx[k] + 1);
                if (has_uv) obj << '/' << (vt_base[fi] + k + 1);
            }
            obj << "\n";
        }
    }

    mtl << "# flat preview colours, one per VMF material\n";
    for (size_t mi = 0; mi < m.materials.size(); ++mi) {
        const std::string& name = m.materials[mi];
        const bool tex = map_kd && mi < map_kd->size() && !(*map_kd)[mi].empty();
        double c[3];
        material_color(name, c);
        if (tex) c[0] = c[1] = c[2] = 1.0;  // texture is shown unmodulated
        std::snprintf(buf, sizeof buf, "newmtl %s\nKd %.3f %.3f %.3f\nKa 0 0 0\nd 1\nillum 1\n", name.c_str(), c[0], c[1], c[2]);
        mtl << buf;
        if (tex) mtl << "map_Kd " << (*map_kd)[mi] << "\n";
        mtl << "\n";
    }
    if (!obj || !mtl) {
        if (error) *error = "write failed";
        return false;
    }
    return true;
}

}  // namespace mesh

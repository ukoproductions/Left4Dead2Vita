#include "props.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "bspmesh.h"

namespace props {

void angle_matrix(double pitch, double yaw, double roll, double m[3][3]) {
    const double d = 3.14159265358979323846 / 180.0;
    const double sp = std::sin(pitch * d), cp = std::cos(pitch * d);
    const double sy = std::sin(yaw * d), cy = std::cos(yaw * d);
    const double sr = std::sin(roll * d), cr = std::cos(roll * d);
    m[0][0] = cp * cy;  m[0][1] = sr * sp * cy - cr * sy;  m[0][2] = cr * sp * cy + sr * sy;
    m[1][0] = cp * sy;  m[1][1] = sr * sp * sy + cr * cy;  m[1][2] = cr * sp * sy - sr * cy;
    m[2][0] = -sp;      m[2][1] = sr * cp;                 m[2][2] = cr * cp;
}

double vertical_top(const std::vector<phy::Plane>& planes, double x, double y) {
    double lo = -1e300, hi = 1e300;
    for (const phy::Plane& q : planes) {
        const double rhs = q.d - q.n.x * x - q.n.y * y;  // n.z * z <= rhs
        if (std::fabs(q.n.z) < 1e-9) {
            if (rhs < -1e-6) return -1e300;  // the line misses this half-space
        } else if (q.n.z > 0) {
            hi = std::min(hi, rhs / q.n.z);
        } else {
            lo = std::max(lo, rhs / q.n.z);
        }
    }
    return lo <= hi ? hi : -1e300;
}

namespace {

vmf::Vec3 rotate(const double m[3][3], const vmf::Vec3& v) {
    return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
            m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
}

struct Cached {
    bool ok = false;
    std::string error;
    mdl::Model model;
    vmf::Bounds bounds;                    // model-space vertex bounds
    std::map<int, std::string> materials;  // texture index -> resolved material ("" = not found)
    bool phy_loaded = false, phy_ok = false;
    phy::Collision phy;
};

}  // namespace

void add_props(const vmf::Map& map, const gamefs::GameFS& fs, const Options& opt, mesh::Mesh& out, Stats& st,
               std::vector<CollisionHull>* hulls) {
    std::map<std::string, std::unique_ptr<Cached>> cache;
    std::vector<CollisionHull> local_hulls;  // for settling when the caller does not collect hulls
    std::vector<CollisionHull>& placed_hulls = (hulls && opt.collision) ? *hulls : local_hulls;
    // Pass 0: everything but physics props; pass 1: physics props (settled onto pass-0 props).
    for (int pass = 0; pass < 2; ++pass)
    for (const vmf::Entity& e : map.entities) {
        if (!opt.classes.count(e.classname) || !e.origin) continue;
        const bool physics = e.classname.rfind("prop_physics", 0) == 0;
        if (physics != (pass == 1)) continue;
        if (e.get("StartDisabled") == "1") {
            ++st.disabled;
            continue;
        }
        std::string model(e.get("model"));
        if (model.size() < 4) continue;
        for (char& c : model) c = static_cast<char>(c == '\\' ? '/' : std::tolower(static_cast<unsigned char>(c)));
        if (model.compare(model.size() - 4, 4, ".mdl") != 0) continue;

        auto& slot = cache[model];
        if (!slot) {
            slot = std::make_unique<Cached>();
            slot->ok = mdl::load(fs, model, &slot->model, &slot->error);
            if (slot->ok)
                for (const mdl::Vertex& v : slot->model.verts) slot->bounds.add(v.pos);
        }
        Cached& c = *slot;
        if (!c.ok || c.model.verts.empty()) {
            ++st.failed;
            if (st.failures.size() < 20) st.failures.push_back(model + ": " + (c.ok ? "no triangles" : c.error));
            continue;
        }

        double m[3][3];
        double ang[3] = {0, 0, 0};
        const std::string_view a = e.get("angles");
        if (!a.empty()) std::sscanf(std::string(a).c_str(), "%lf %lf %lf", &ang[0], &ang[1], &ang[2]);
        angle_matrix(ang[0], ang[1], ang[2], m);
        vmf::Vec3 o = *e.origin;

        // World bounds of the rotated model box, for the region test.
        vmf::Bounds wb;
        for (int k = 0; k < 8; ++k) {
            const vmf::Vec3 corner{(k & 1) ? c.bounds.hi.x : c.bounds.lo.x, (k & 2) ? c.bounds.hi.y : c.bounds.lo.y,
                                   (k & 4) ? c.bounds.hi.z : c.bounds.lo.z};
            wb.add(o + rotate(m, corner));
        }
        if (opt.bbox) {
            const vmf::Bounds& b = *opt.bbox;
            if (wb.hi.x < b.lo.x || wb.lo.x > b.hi.x || wb.hi.y < b.lo.y || wb.lo.y > b.hi.y || wb.hi.z < b.lo.z || wb.lo.z > b.hi.z) {
                ++st.outside;
                continue;
            }
        }

        if (physics && opt.settle_physics) {
            double bottom = 1e300;
            for (const mdl::Vertex& v : c.model.verts) bottom = std::min(bottom, (o + rotate(m, v.pos)).z);
            double ground = opt.ground_below ? opt.ground_below(o.x, o.y, bottom + 1.0) : -1e300;
            for (const CollisionHull& h : placed_hulls) {
                if (o.x < h.bounds.lo.x || o.x > h.bounds.hi.x || o.y < h.bounds.lo.y || o.y > h.bounds.hi.y) continue;
                const double top = vertical_top(h.planes, o.x, o.y);
                if (top <= bottom + 1.0) ground = std::max(ground, top);
            }
            const double drop = bottom - ground;
            if (drop > 0.05 && drop <= opt.max_settle) {
                o.z -= drop;
                ++st.settled;
                st.settled_max = std::max(st.settled_max, drop);
            }
        }

        const int skin = std::atoi(std::string(e.get("skin")).c_str());
        // Per-vertex lighting (baked .vhv or the ambient cube at the prop's centre).
        std::vector<std::vector<std::array<uint8_t, 4>>> vcol;  // per mesh, per triangle corner
        if (opt.lighting) {
            std::vector<std::vector<std::array<float, 3>>> lin;
            if (opt.lighting->vertex_light(e.classname, model, o, m, (wb.lo + wb.hi) * 0.5, c.model, lin)) {
                vcol.resize(lin.size());
                for (size_t mi = 0; mi < lin.size(); ++mi)
                    for (const auto& q : lin[mi])
                        vcol[mi].push_back({bspmesh::tonemap(q[0] * opt.exposure), bspmesh::tonemap(q[1] * opt.exposure),
                                            bspmesh::tonemap(q[2] * opt.exposure), 255});
            }
        }
        const std::vector<uint16_t> clusters = opt.clusters ? opt.clusters(e, wb) : std::vector<uint16_t>{};
        auto material_of = [&](const mdl::Mesh& me) {
            const int tex = c.model.texture_for(skin, me.material);
            auto it = c.materials.find(tex);
            if (it == c.materials.end()) it = c.materials.emplace(tex, mdl::resolve_material(fs, c.model, tex)).first;
            std::string mat = it->second;
            if (mat.empty()) {
                ++st.unresolved_materials;
                mat = "models/unresolved/" + (tex >= 0 && static_cast<size_t>(tex) < c.model.textures.size() ? c.model.textures[static_cast<size_t>(tex)] : "?");
            }
            return out.material_index(mat);
        };
        if (opt.instances && c.model.verts.size() <= 65536) {
            Instances& I = *opt.instances;
            const std::string key = model + "#" + std::to_string(skin);
            auto ki = I.index.find(key);
            if (ki == I.index.end()) {
                InstModel im;
                im.key = key;
                for (const mdl::Vertex& v : c.model.verts) {
                    im.pos.push_back(v.pos);
                    im.uv.push_back({v.u, v.v});
                }
                im.bounds = c.bounds;
                for (const mdl::Mesh& me : c.model.meshes) {
                    InstModel::Part part;
                    part.material = material_of(me);
                    for (size_t t = 0; t + 2 < me.tris.size(); t += 3) {
                        const uint32_t a = me.tris[t], b = me.tris[t + 1], c2 = me.tris[t + 2];
                        if (a == b || b == c2 || a == c2) continue;
                        part.idx.insert(part.idx.end(), {a, b, c2});
                    }
                    im.parts.push_back(std::move(part));  // kept even if empty: parallel to meshes
                }
                ki = I.index.emplace(key, static_cast<uint32_t>(I.models.size())).first;
                I.models.push_back(std::move(im));
            }
            Instance in;
            in.model = ki->second;
            std::memcpy(in.rot, m, sizeof m);
            in.origin = o;
            in.bounds = wb;
            in.clusters = clusters;
            // Colours per model vertex from the per-corner lighting (128 = 1.0 when unlit).
            in.colors.assign(c.model.verts.size(), {128, 128, 128, 255});
            std::vector<uint8_t> set(c.model.verts.size(), 0);
            for (size_t mi2 = 0; mi2 < c.model.meshes.size() && mi2 < vcol.size(); ++mi2) {
                const mdl::Mesh& me = c.model.meshes[mi2];
                if (vcol[mi2].size() != me.tris.size()) continue;
                for (size_t k = 0; k < me.tris.size(); ++k) {
                    const uint32_t vi = me.tris[k];
                    if (set[vi] && in.colors[vi] != vcol[mi2][k]) ++I.color_conflicts;
                    if (!set[vi]) { in.colors[vi] = vcol[mi2][k]; set[vi] = 1; }
                }
            }
            auto fkey = [&](const char* k, float def) {
                const std::string_view v = e.get(k);
                return v.empty() ? def : static_cast<float>(std::atof(std::string(v).c_str()));
            };
            in.fade_min = fkey("fademindist", -1.f);
            in.fade_max = fkey("fademaxdist", 0.f);
            in.fade_scale = fkey("fadescale", 1.f);
            size_t tris = 0;
            for (const InstModel::Part& part : I.models[in.model].parts) tris += part.idx.size() / 3;
            st.triangles += tris;
            st.tris_by_model[model] += tris;
            I.list.push_back(std::move(in));
            ++st.instanced;
        } else {
        const int32_t cl_set = out.cluster_set_index(clusters);
        size_t mesh_i = 0;
        std::vector<uint32_t> vidx(c.model.verts.size());
        for (size_t i = 0; i < c.model.verts.size(); ++i) vidx[i] = out.add_vertex(o + rotate(m, c.model.verts[i].pos));
        for (const mdl::Mesh& me : c.model.meshes) {
            const std::vector<std::array<uint8_t, 4>>* mc = mesh_i < vcol.size() && vcol[mesh_i].size() == me.tris.size() ? &vcol[mesh_i] : nullptr;
            ++mesh_i;
            const uint32_t mi = material_of(me);
            for (size_t t = 0; t + 2 < me.tris.size(); t += 3) {
                mesh::Face f;
                f.material = mi;
                f.kind = mesh::FaceKind::Prop;
                f.cluster_set = cl_set;
                if (mc) f.lightmap = mesh::Face::kVertexLit;
                for (int k = 0; k < 3; ++k) {
                    const mdl::Vertex& v = c.model.verts[me.tris[t + static_cast<size_t>(k)]];
                    if (mc) f.corner_rgba.push_back((*mc)[t + static_cast<size_t>(k)]);
                    f.idx.push_back(vidx[me.tris[t + static_cast<size_t>(k)]]);
                    f.uv.push_back({v.u, v.v});
                    f.corner_normals.push_back(rotate(m, v.normal));
                }
                const vmf::Vec3 p0 = out.verts[f.idx[0]], p1 = out.verts[f.idx[1]], p2 = out.verts[f.idx[2]];
                const vmf::Vec3 e1 = p1 - p0, e2 = p2 - p0;
                vmf::Vec3 n{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x};
                const double len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
                if (len < 1e-9) continue;  // degenerate after welding
                f.normal = n * (1.0 / len);
                out.faces.push_back(std::move(f));
                ++st.triangles;
                ++st.tris_by_model[model];
            }
        }
        }  // baked
        ++st.placed;
        ++st.by_class[e.classname];

        if (opt.collision || (opt.settle_physics && !physics)) {
            const bool door = e.classname.rfind("prop_door", 0) == 0;
            if (door || e.get("solid") == "0") {
                ++st.coll_not_solid;
                continue;
            }
            if (!c.phy_loaded) {
                std::string perr;
                c.phy_ok = phy::load(fs, model, &c.phy, &perr);
                c.phy_loaded = true;
            }
            if (!c.phy_ok) { ++st.coll_no_phy; continue; }
            if (c.phy.solid_count > 1) { ++st.coll_not_solid; continue; }  // ragdoll: pieces are in bone space
            if (physics) {  // small debris does not block (see Options::min_physics_collision_height)
                double lo = 1e300, hi = -1e300;
                for (const phy::Hull& h : c.phy.hulls)
                    for (const vmf::Vec3& p : h.points) {
                        const double z = (o + rotate(m, p)).z;
                        lo = std::min(lo, z);
                        hi = std::max(hi, z);
                    }
                if (hi - lo < opt.min_physics_collision_height) {
                    ++st.coll_debris;
                    continue;
                }
            }
            size_t added = 0;
            for (const phy::Hull& h : c.phy.hulls) {
                std::vector<vmf::Vec3> wp;
                wp.reserve(h.points.size());
                for (const vmf::Vec3& p : h.points) wp.push_back(o + rotate(m, p));
                CollisionHull ch;
                if (!phy::hull_planes(wp, h.tris, ch.planes)) { ++st.coll_bad_hulls; continue; }
                for (const vmf::Vec3& p : wp) ch.bounds.add(p);
                placed_hulls.push_back(std::move(ch));
                ++added;
            }
            st.coll_hulls += added;
            if (added) ++st.coll_props;
        }
    }
}

}  // namespace props

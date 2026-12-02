#include "props.h"

#include <cmath>
#include <cstdlib>
#include <memory>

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
};

}  // namespace

void add_props(const vmf::Map& map, const gamefs::GameFS& fs, const Options& opt, mesh::Mesh& out, Stats& st) {
    std::map<std::string, std::unique_ptr<Cached>> cache;
    for (const vmf::Entity& e : map.entities) {
        if (!opt.classes.count(e.classname) || !e.origin) continue;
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
        const vmf::Vec3 o = *e.origin;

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

        const int skin = std::atoi(std::string(e.get("skin")).c_str());
        std::vector<uint32_t> vidx(c.model.verts.size());
        for (size_t i = 0; i < c.model.verts.size(); ++i) vidx[i] = out.add_vertex(o + rotate(m, c.model.verts[i].pos));
        for (const mdl::Mesh& me : c.model.meshes) {
            const int tex = c.model.texture_for(skin, me.material);
            auto it = c.materials.find(tex);
            if (it == c.materials.end()) it = c.materials.emplace(tex, mdl::resolve_material(fs, c.model, tex)).first;
            std::string mat = it->second;
            if (mat.empty()) {
                ++st.unresolved_materials;
                mat = "models/unresolved/" + (tex >= 0 && static_cast<size_t>(tex) < c.model.textures.size() ? c.model.textures[static_cast<size_t>(tex)] : "?");
            }
            const uint32_t mi = out.material_index(mat);
            for (size_t t = 0; t + 2 < me.tris.size(); t += 3) {
                mesh::Face f;
                f.material = mi;
                f.kind = mesh::FaceKind::Prop;
                for (int k = 0; k < 3; ++k) {
                    const mdl::Vertex& v = c.model.verts[me.tris[t + static_cast<size_t>(k)]];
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
        ++st.placed;
        ++st.by_class[e.classname];
    }
}

}  // namespace props

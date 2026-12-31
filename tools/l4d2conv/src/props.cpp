// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "props.h"

#include "studio.h"
#include "kv.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "breakmodels.h"
#include "bspmesh.h"
#include "proplight.h"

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
// v0.66.4 What lamps with a style add to each vertex of a prop (its first corner's, as its own colour).
std::map<int, std::vector<std::array<uint8_t, 3>>> style_colors(const mdl::Model& md, const proplight::Styled& styled, double exposure) {
    std::map<int, std::vector<std::array<uint8_t, 3>>> out;
    for (const auto& [style, corners] : styled) {
        std::vector<std::array<uint8_t, 3>> v(md.verts.size(), {0, 0, 0});
        std::vector<uint8_t> set(md.verts.size(), 0);
        bool any = false;
        for (size_t mi = 0; mi < md.meshes.size() && mi < corners.size(); ++mi)
            for (size_t k = 0; k < md.meshes[mi].tris.size() && k < corners[mi].size(); ++k) {
                const uint32_t vi = md.meshes[mi].tris[k];
                if (set[vi]) continue;
                set[vi] = 1;
                for (size_t c = 0; c < 3; ++c) any = (v[vi][c] = bspmesh::tonemap(corners[mi][k][c] * exposure)) || any;
            }
        if (any) out.emplace(style, std::move(v));
    }
    return out;
}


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
    bool posed = false;                    // vertices moved to the default pose
};

// Models not compiled as static props are drawn by the game through their bones, in the pose
// of the sequence they play ([SDK] prop_dynamic and doors: sequence 0 unless told otherwise).
// Their .vvd vertices are in bind space, which for some (c1m1's metal_door_112: the root
// bone's reference frame turns x->y->z->x) is not where the model stands. Applies sequence 0,
// frame 0 to the vertices and normals. Returns true if anything moved.
bool apply_default_pose(const gamefs::GameFS& fs, const std::string& path, mdl::Model& md) {
    if ((md.flags & 0x10) || md.bones.empty()) return false;  // STUDIO_STATIC_PROP: already placed
    studio::Library lib;
    std::string err;
    if (!studio::load(fs, path, &lib, &err, true) || lib.sequences.empty() || lib.sequences[0].anims.empty()) return false;
    const int ai = lib.sequences[0].anims[0];
    if (ai < 0 || static_cast<size_t>(ai) >= lib.anims.size()) return false;
    const studio::Animation& an = lib.anims[static_cast<size_t>(ai)];
    const size_t nb = md.bones.size();
    if (an.frames < 1 || an.delta() || an.rot.size() < nb || an.pos.size() < nb || lib.bones.size() != nb) return false;
    std::vector<studio::Mat34> pose;
    studio::pose_to_model(md.bones, an.rot.data(), an.pos.data(), &pose);
    std::vector<studio::Mat34> skin(nb);
    for (size_t b = 0; b < nb; ++b) skin[b] = studio::skin_matrix(pose[b], md.bones[b]);
    bool moved = false;
    for (mdl::Vertex& v : md.verts) {
        mdl::Vec3 p{0, 0, 0}, n{0, 0, 0};
        for (int k = 0; k < v.bones && k < 3; ++k) {
            const studio::Mat34& m = skin[v.bone[k] < nb ? v.bone[k] : 0];
            const mdl::Vec3 tp = studio::transform(m, v.pos);
            const float w = v.weight[k];
            p.x += w * tp.x; p.y += w * tp.y; p.z += w * tp.z;
            n.x += w * (m.m[0][0] * v.normal.x + m.m[0][1] * v.normal.y + m.m[0][2] * v.normal.z);
            n.y += w * (m.m[1][0] * v.normal.x + m.m[1][1] * v.normal.y + m.m[1][2] * v.normal.z);
            n.z += w * (m.m[2][0] * v.normal.x + m.m[2][1] * v.normal.y + m.m[2][2] * v.normal.z);
        }
        const double nl = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        if (nl > 1e-9) { n.x /= nl; n.y /= nl; n.z /= nl; }
        if (std::fabs(p.x - v.pos.x) + std::fabs(p.y - v.pos.y) + std::fabs(p.z - v.pos.z) > 1e-3) moved = true;
        v.pos = p;
        v.normal = n;
    }
    return moved;
}

// [Data] a model's prop_data health: the "prop_data" block of the .mdl's keyvalues text, its
// "health" or else its "base" entry's in scripts/propdata.txt (following "base" links).
// 0 when there is none (not breakable).
int propdata_health(const gamefs::GameFS& fs, const std::string& model, bool* glass = nullptr) {
    static std::map<std::string, std::pair<int, bool>> cache;
    static std::unique_ptr<kv::Document> table;
    static bool table_tried = false;
    auto it = cache.find(model);
    if (it != cache.end()) {
        if (glass) *glass = it->second.second;
        return it->second.first;
    }
    int health = 0;
    std::string table_name;
    std::vector<uint8_t> b;
    if (fs.read(model, b)) {
        const std::string text(b.begin(), b.end());
        const size_t p = text.find("prop_data");
        const size_t open = p == std::string::npos ? p : text.find('{', p);
        const size_t close = open == std::string::npos ? open : text.find('}', open);
        if (close != std::string::npos) {
            try {
                const kv::Document d = kv::parse("prop_data " + text.substr(open, close - open + 1));
                const kv::Node* pd = d.root.find("prop_data");
                std::string hv = pd ? std::string(pd->get("health")) : std::string();
                std::string base = pd ? std::string(pd->get("base")) : std::string();
                table_name = pd ? std::string(pd->get("damage_table")) : std::string();
                if (!table_tried) {
                    table_tried = true;
                    std::vector<uint8_t> t;
                    if (fs.read("scripts/propdata.txt", t)) {
                        try { table = std::make_unique<kv::Document>(kv::parse(std::string(t.begin(), t.end()))); } catch (...) {}
                    }
                }
                for (int depth = 0; (hv.empty() || table_name.empty()) && !base.empty() && table && depth < 8; ++depth) {
                    // [Data] the table's root block is named "PropData.txt".
                    const kv::Node* pdt = table->root.find("PropData.txt");
                    if (!pdt) pdt = table->root.find("PropData");
                    const kv::Node* e = pdt ? pdt->find(base) : nullptr;
                    if (!e) break;
                    if (hv.empty()) hv = std::string(e->get("health"));
                    if (table_name.empty()) table_name = std::string(e->get("damage_table"));
                    base = std::string(e->get("base"));
                }
                if (!hv.empty()) health = std::atoi(hv.c_str());
            } catch (...) {
            }
        }
    }
    const bool g = table_name == "glass";
    cache[model] = {health, g};
    if (glass) *glass = g;
    return health;
}

// [Data] scripts/propdata.txt's blocks.
const kv::Node* propdata_table(const gamefs::GameFS& fs) {
    static std::unique_ptr<kv::Document> table;
    static bool tried = false;
    if (!tried) {
        tried = true;
        std::vector<uint8_t> t;
        if (fs.read("scripts/propdata.txt", t)) {
            try { table = std::make_unique<kv::Document>(kv::parse(std::string(t.begin(), t.end()))); } catch (...) {}
        }
    }
    if (!table) return nullptr;
    const kv::Node* n = table->root.find("PropData.txt");
    return n ? n : table->root.find("PropData");
}

// [Data] the named block of a model's keyvalues text, e.g. "door_options".
std::unique_ptr<kv::Document> model_block(const gamefs::GameFS& fs, const std::string& model, const char* name) {
    std::vector<uint8_t> b;
    if (!fs.read(model, b)) return nullptr;
    const std::string text(b.begin(), b.end());
    const size_t p = text.find(name), open = p == std::string::npos ? p : text.find('{', p);
    if (open == std::string::npos) return nullptr;
    size_t close = open;
    for (int depth = 0; close < text.size(); ++close) {
        if (text[close] == '{') ++depth;
        else if (text[close] == '}' && --depth == 0) break;
    }
    if (close == text.size()) return nullptr;
    try {
        return std::make_unique<kv::Document>(kv::parse(std::string(name) + " " + text.substr(open, close - open + 1)));
    } catch (...) {
        return nullptr;
    }
}

// v0.62.8 [Bin] CPropDoorRotatingBreakable: "damage1", "damage2", ... of door_options' block for
// the door's skin, else of "defaults", until one is missing.
std::vector<std::string> door_stages(const gamefs::GameFS& fs, const std::string& model, int skin) {
    std::vector<std::string> out;
    const std::unique_ptr<kv::Document> d = model_block(fs, model, "door_options");
    const kv::Node* o = d ? d->root.find("door_options") : nullptr;
    if (!o) return out;
    const kv::Node* b = o->find("skin" + std::to_string(skin));
    if (!b) b = o->find("defaults");
    for (int i = 1; b; ++i) {
        std::string m(b->get("damage" + std::to_string(i)));
        if (m.empty()) break;
        for (char& c : m) c = static_cast<char>(c == '\\' ? '/' : std::tolower(static_cast<unsigned char>(c)));
        out.push_back("models/" + m + ".mdl");
    }
    return out;
}

// v0.62.8 [SDK] CBasePropDoor::CalcDoorSounds: the door's own override keys, else door_options'
// block for its skin ("hardwareN" for the lock's), else "defaults". L4D2 adds "pound".
std::string door_sounds(const gamefs::GameFS& fs, const std::string& model, int skin, const vmf::Entity& e) {
    const std::unique_ptr<kv::Document> d = model_block(fs, model, "door_options");
    const kv::Node* o = d ? d->root.find("door_options") : nullptr;
    const kv::Node* sk = o ? o->find("skin" + std::to_string(skin)) : nullptr;
    const std::string hwk(e.get("hardware"));
    const kv::Node* hw = o ? o->find("hardware" + std::to_string(hwk.empty() ? 1 : std::atoi(hwk.c_str()))) : nullptr;
    const kv::Node* df = o ? o->find("defaults") : nullptr;
    std::string out;
    for (const char* k : {"open", "close", "move", "pound", "locked", "unlocked"}) {
        const std::string key(k);
        std::string v(e.get("sound" + key + "override"));
        const kv::Node* own = key == "locked" || key == "unlocked" ? hw : sk;
        if (v.empty() && own) v = std::string(own->get(key));
        if (v.empty() && df) v = std::string(df->get(key));
        if (!v.empty() && v != "DoorSound.Null") out += "\"_snd_" + key + "\" \"" + v + "\"\n";
    }
    return out;
}

// v0.65.0 what an entity prop that breaks says of itself, as extra keys of its entity (read by
// source/game/entities.cpp): [Data] its prop data, its own block first, then the bases it names.
//   "_dmg"     the scales of bullets, blows, blasts and fire ("dmg.bullets", "dmg.club",
//              "dmg.explosive", "dmg.fire"), when not all 1
//   "_nowalk"  "AIWalkable" 0: an infected smashes it rather than climb over it
//   "_only"    [Bin] game_interactions "only_breakable_by": "tank" or "mob"
//   "_burns"   fire_interactions "flammable"
std::string prop_keys(const gamefs::GameFS& fs, const std::string& model) {
    static std::map<std::string, std::string> cache;
    auto it = cache.find(model);
    if (it != cache.end()) return it->second;
    std::string out;
    const std::unique_ptr<kv::Document> d = model_block(fs, model, "prop_data");
    const kv::Node* own = d ? d->root.find("prop_data") : nullptr;
    auto value = [&](const char* k) {
        const kv::Node* n = own;
        for (int depth = 0; n && depth < 9; ++depth) {
            const std::string v(n->get(k));
            if (!v.empty()) return v;
            const std::string base(n->get("base"));
            const kv::Node* t = propdata_table(fs);
            n = base.empty() || !t ? nullptr : t->find(base);
        }
        return std::string();
    };
    float k[4] = {1, 1, 1, 1};
    static const char* const kScales[4] = {"dmg.bullets", "dmg.club", "dmg.explosive", "dmg.fire"};
    bool any = false;
    for (int i = 0; i < 4; ++i) {
        const std::string v = value(kScales[i]);
        if (!v.empty()) k[i] = static_cast<float>(std::atof(v.c_str()));
        any |= k[i] != 1.f;
    }
    if (any) {
        char b[96];
        std::snprintf(b, sizeof b, "\"_dmg\" \"%g %g %g %g\"\n", k[0], k[1], k[2], k[3]);
        out += b;
    }
    if (value("AIWalkable") == "0") out += "\"_nowalk\" \"1\"\n";
    const std::unique_ptr<kv::Document> g = model_block(fs, model, "game_interactions");
    const kv::Node* gi = g ? g->root.find("game_interactions") : nullptr;
    if (gi && !gi->get("only_breakable_by").empty()) out += "\"_only\" \"" + std::string(gi->get("only_breakable_by")) + "\"\n";
    const std::unique_ptr<kv::Document> f = model_block(fs, model, "fire_interactions");
    const kv::Node* fi = f ? f->root.find("fire_interactions") : nullptr;
    if (fi && kv::iequals(fi->get("flammable"), "yes")) out += "\"_burns\" \"1\"\n";
    cache[model] = out;
    return out;
}

// The damage scales of a damaged door's own prop_data, packed for vmapfmt::PROP_STAGE_SHIFT.
// [Bin] each key it does not give keeps the door's (Door.Standard: 1, 1.25, 1.5); blocklos if not given.
int stage_data(const gamefs::GameFS& fs, const std::string& model) {
    const std::unique_ptr<kv::Document> d = model_block(fs, model, "prop_data");
    const kv::Node* pd = d ? d->root.find("prop_data") : nullptr;
    auto scale = [&](const char* k, double def) {
        const std::string v = pd ? std::string(pd->get(k)) : std::string();
        const int q = static_cast<int>(std::lround((v.empty() ? def : std::atof(v.c_str())) * 8));
        return q < 0 ? 0 : q > 31 ? 31 : q;
    };
    const bool los = !pd || std::string(pd->get("blocklos")) != "0";
    return scale("dmg.bullets", 1.0) | scale("dmg.club", 1.25) << 5 | scale("dmg.explosive", 1.5) << 10 | (los ? 1 << 15 : 0);
}

}  // namespace

void add_props(const vmf::Map& map, const gamefs::GameFS& fs, const Options& opt, mesh::Mesh& out, Stats& st,
               std::vector<CollisionHull>* hulls) {
    std::map<std::string, std::unique_ptr<Cached>> cache;
    std::vector<CollisionHull> local_hulls;  // for settling when the caller does not collect hulls
    std::vector<CollisionHull>& placed_hulls = (hulls && opt.collision) ? *hulls : local_hulls;
    auto load_cached = [&](const std::string& path) -> Cached& {
        auto& slot = cache[path];
        if (!slot) {
            slot = std::make_unique<Cached>();
            slot->ok = mdl::load(fs, path, &slot->model, &slot->error);
            if (slot->ok) slot->posed = apply_default_pose(fs, path, slot->model);
            if (slot->ok)
                for (const mdl::Vertex& v : slot->model.verts) slot->bounds.add(v.pos);
        }
        return *slot;
    };
    auto load_phy = [&](const std::string& path, Cached& cc) {
        if (!cc.phy_loaded) {
            std::string perr;
            cc.phy_ok = phy::load(fs, path, &cc.phy, &perr);
            cc.phy_loaded = true;
        }
        return cc.phy_ok;
    };
    // [Data] surface properties, for the break sound and the pieces' bounce (loaded on first use).
    breakmodels::Surfaces surfaces;
    bool surfaces_loaded = false;
    // Pass 0: everything but physics props; pass 1: physics props (settled onto pass-0 props).
    // v0.62.9 pass 1: the physics props that lie still; pass 2: the awake ones, the lowest first.
    auto number = [](const vmf::Entity& e, const char* k) {
        const std::string_view v = e.get(k);
        return v.empty() ? 0.0 : std::atof(std::string(v).c_str());
    };
    std::map<std::string, const vmf::Entity*> by_name;  // v0.66.4 the first of each name
    for (const vmf::Entity& e : map.entities)
        if (e.origin && !e.get("targetname").empty()) by_name.emplace(vmf::to_lower(std::string(e.get("targetname"))), &e);
    std::set<std::string> held;  // what constraints hold
    for (const vmf::Entity& e : map.entities)
        for (const char* k : {"attach1", "attach2"})
            if (!e.get(k).empty()) held.insert(std::string(e.get(k)));
    // v1.1.0 [Bin] server.dll's type records: the alarm cars and the fuel barrels are CPhysicsProps as well.
    auto is_physics = [](const vmf::Entity& e) {
        return e.classname.rfind("prop_physics", 0) == 0 || e.classname == "prop_car_alarm" || e.classname == "prop_fuel_barrel";
    };
    auto pass_of = [&](const vmf::Entity& e) {
        if (!is_physics(e)) return 0;
        const int f = static_cast<int>(number(e, "spawnflags"));
        const bool stays = (f & (1 | 8)) || number(e, "damagetoenablemotion") > 0 || number(e, "forcetoenablemotion") > 0 ||
                           !e.get("parentname").empty() || held.count(std::string(e.get("targetname")));
        return stays ? 1 : 2;
    };
    // v1.1.0 what hangs on a physics prop goes along with it and is never in its way ([SDK] PhysicsEntitySolver, a
    // thing and its move parent don't collide): a car's own windows held it up in the air.
    std::map<std::string, const vmf::Entity*> movers;
    for (const vmf::Entity& e : map.entities)
        if (!e.get("targetname").empty()) movers.emplace(std::string(e.get("targetname")), &e);
    auto rides = [&](const vmf::Entity& e) {
        const vmf::Entity* at = &e;
        for (int k = 0; k < 8 && !at->get("parentname").empty(); ++k) {
            std::string up(at->get("parentname"));
            const auto it = movers.find(up.substr(0, up.find(',')));
            if (it == movers.end()) return false;
            at = it->second;
            if (pass_of(*at) == 2) return true;
        }
        return false;
    };
    std::vector<std::pair<int, const vmf::Entity*>> todo;
    for (const vmf::Entity& e : map.entities)
        if (opt.classes.count(e.classname) && e.origin) todo.push_back({pass_of(e), &e});
    std::stable_sort(todo.begin(), todo.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        return a.first == 2 && a.second->origin->z < b.second->origin->z;
    });
    std::map<std::string, std::pair<bool, settle::Body>> bodies;
    for (const auto& [pass, ep] : todo) {
        const vmf::Entity& e = *ep;
        const bool physics = pass > 0;
        // Task 24: an entity prop (it has a lump index) that starts disabled is still placed
        // as an instance, hidden until an Enable input; baked props cannot be shown later.
        const bool start_disabled = e.get("StartDisabled") == "1";
        const std::string_view ent_index = e.get("_ent_index");
        if (start_disabled && !(opt.instances && !ent_index.empty())) {
            ++st.disabled;
            continue;
        }
        std::string model(e.get("model"));
        if (model.size() < 4) continue;
        for (char& c : model) c = static_cast<char>(c == '\\' ? '/' : std::tolower(static_cast<unsigned char>(c)));
        if (model.compare(model.size() - 4, 4, ".mdl") != 0) continue;
        // v0.66.0 most of what speaks for a map is not seen.
        const bool orator = e.classname == "func_orator";
        if (orator && (e.get("rendermode") == "10" || e.get("renderamt") == "0")) continue;
        const bool cabinet = e.classname == "prop_health_cabinet", barrel = e.classname == "prop_fuel_barrel";

        auto& slot = cache[model];
        if (!slot) {
            slot = std::make_unique<Cached>();
            slot->ok = mdl::load(fs, model, &slot->model, &slot->error);
            if (slot->ok) slot->posed = apply_default_pose(fs, model, slot->model);
            if (slot->ok)
                for (const mdl::Vertex& v : slot->model.verts) slot->bounds.add(v.pos);
            if (slot->posed && std::getenv("PROPS_DEBUG"))
                std::printf("  posed %s: bounds %.0f %.0f %.0f .. %.0f %.0f %.0f\n", model.c_str(), slot->bounds.lo.x, slot->bounds.lo.y, slot->bounds.lo.z,
                            slot->bounds.hi.x, slot->bounds.hi.y, slot->bounds.hi.z);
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
        auto world_bounds = [&]() {
            wb = vmf::Bounds();
            for (int k = 0; k < 8; ++k) {
                const vmf::Vec3 corner{(k & 1) ? c.bounds.hi.x : c.bounds.lo.x, (k & 2) ? c.bounds.hi.y : c.bounds.lo.y,
                                       (k & 4) ? c.bounds.hi.z : c.bounds.lo.z};
                wb.add(o + rotate(m, corner));
            }
        };
        world_bounds();
        if (opt.bbox) {
            const vmf::Bounds& b = *opt.bbox;
            if (wb.hi.x < b.lo.x || wb.lo.x > b.hi.x || wb.hi.y < b.lo.y || wb.lo.y > b.hi.y || wb.hi.z < b.lo.z || wb.lo.z > b.hi.z) {
                ++st.outside;
                continue;
            }
        }

        const bool debris = physics && (static_cast<int>(number(e, "spawnflags")) & 4);
        if (opt.solids && physics) {
            auto bi = bodies.find(model);
            if (bi == bodies.end()) {
                bi = bodies.emplace(model, std::pair<bool, settle::Body>{false, {}}).first;
                bi->second.first = load_phy(model, c) && c.phy.solid_count == 1 && settle::make_body(c.phy, &bi->second.second);
            }
            if (bi->second.first) {
                if (pass == 2) {
                    double r[3][3];
                    std::memcpy(r, m, sizeof r);
                    vmf::Vec3 at = o;
                    const settle::Result res = settle::settle(*opt.solids, bi->second.second, debris, r, &at);
                    if (res == settle::Result::Embedded || res == settle::Result::Fell) {
                        ++st.settle_left;
                        if (std::getenv("PROPS_DEBUG"))
                            std::printf("  left alone (%s) %s at %.0f %.0f %.0f (flags %d)\n", res == settle::Result::Fell ? "nothing below" : "inside something", model.c_str(),
                                        o.x, o.y, o.z, static_cast<int>(number(e, "spawnflags")));
                    } else {
                        if (res == settle::Result::Restless) ++st.settle_restless;
                        ++st.settled;
                        double turn = -1;
                        for (int i = 0; i < 3; ++i)
                            for (int k = 0; k < 3; ++k) turn += r[i][k] * m[i][k];
                        const double dx = at.x - o.x, dy = at.y - o.y, dz = at.z - o.z;
                        const bool moved = dx * dx + dy * dy + dz * dz > 1 || turn * 0.5 < std::cos(5 * 3.14159265358979 / 180);
                        if (moved) ++st.settled_moved;
                        if (moved && std::getenv("PROPS_DEBUG"))
                            std::printf("  settled %s at %.0f %.0f %.0f (flags %d): %.1f %.1f %.1f, turned %.0f\n", model.c_str(), o.x, o.y, o.z,
                                        static_cast<int>(number(e, "spawnflags")), dx, dy, dz,
                                        std::acos(std::max(-1.0, std::min(1.0, turn * 0.5))) * 180 / 3.14159265358979);
                        std::memcpy(m, r, sizeof m);
                        o = at;
                        world_bounds();
                        // The engine leaves it there (entities.cpp settle_prop).
                        if (opt.instances && !ent_index.empty())
                            opt.instances->entity_keys[std::atoi(std::string(ent_index).c_str())] += "\"_settled\" \"1\"\n";
                    }
                }
                for (const phy::Hull& h : c.phy.hulls) {  // what comes after may lie on it
                    std::vector<vmf::Vec3> wp;
                    for (const vmf::Vec3& p : h.points) wp.push_back(o + rotate(m, p));
                    std::vector<phy::Plane> planes;
                    if (phy::hull_planes(wp, h.tris, planes)) opt.solids->add(std::move(planes), debris, &wp);
                }
            }
        }

        const int skin = std::atoi(std::string(e.get("skin")).c_str());
        // Per-vertex lighting (baked .vhv or the ambient cube at the prop's centre).
        std::vector<std::vector<std::array<uint8_t, 4>>> vcol;  // per mesh, per triangle corner
        proplight::Styled styled;
        if (opt.lighting) {
            std::vector<std::vector<std::array<float, 3>>> lin;
            // [SDK] "lightingorigin": lit from exactly where the entity of that name stands.
            const vmf::Vec3* lit_at = nullptr;
            const std::string_view lo = e.get("lightingorigin");
            if (!lo.empty()) {
                const auto li = by_name.find(vmf::to_lower(std::string(lo)));
                if (li != by_name.end()) lit_at = &*li->second->origin, ++st.lit_elsewhere;
            }
            if (opt.lighting->vertex_light(e.classname, model, o, m, (wb.lo + wb.hi) * 0.5, c.model, lin, &styled, lit_at)) {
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
                    im.normal.push_back(v.normal);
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
            in.style_colors = style_colors(c.model, styled, opt.exposure);
            auto fkey = [&](const char* k, float def) {
                const std::string_view v = e.get(k);
                return v.empty() ? def : static_cast<float>(std::atof(std::string(v).c_str()));
            };
            in.fade_min = fkey("fademindist", -1.f);
            in.fade_max = fkey("fademaxdist", 0.f);
            in.fade_scale = fkey("fadescale", 1.f);
            // [Bin] engine CStaticProp::Init: a static prop's fade scale is 0 (no screen-size
            // fade) when its model has STUDIOHDR_FLAGS_NO_FORCED_FADE (0x800).
            if (e.classname == "prop_static" && (c.model.flags & 0x800u)) in.fade_scale = 0.f;
            // [Bin] a static prop's render alpha is its alpha modulation (render mode 2, client
            // 0x100b89e0): the lump's diffuse alpha, written as "renderamt" by bsp.cpp.
            // v0.66.4 the same function for an entity: mode 0 whole, 6 and 10 not drawn, else its "renderamt".
            {
                const int mode = e.classname == "prop_static" ? 2 : std::atoi(std::string(e.get("rendermode")).c_str());
                const float ra = fkey("renderamt", 255.f);
                in.render_alpha = mode == 0 ? 255 : mode == 6 || mode == 10 ? 0 : ra < 0.f ? 0 : ra > 255.f ? 255 : static_cast<int>(ra);
                if (in.render_alpha == 0) ++st.unseen;
                int rgb[3] = {255, 255, 255};
                std::sscanf(std::string(e.get("rendercolor")).c_str(), "%d %d %d", &rgb[0], &rgb[1], &rgb[2]);
                for (int k = 0; k < 3; ++k) in.paint[static_cast<size_t>(k)] = static_cast<uint8_t>(rgb[k] < 0 ? 0 : rgb[k] > 255 ? 255 : rgb[k]);
            }
            if (!ent_index.empty()) in.entity = std::atoi(std::string(ent_index).c_str());
            in.start_disabled = start_disabled;
            const bool wall = e.classname == "prop_wall_breakable";  // v0.65.0 [Bin] a door's damage and stages
            if (!ent_index.empty() && (e.classname.rfind("prop_physics", 0) == 0 || e.classname.rfind("prop_dynamic", 0) == 0 ||
                                       e.classname == "prop_door_rotating" || wall)) {
                // [SDK] an entity's own "health" key overrides the model's prop_data.
                const std::string_view hk = e.get("health");
                in.health = !hk.empty() && std::atoi(std::string(hk).c_str()) > 0 ? std::atoi(std::string(hk).c_str()) : propdata_health(fs, model);
                propdata_health(fs, model, &in.damage_glass);
                if (in.health > 0) ++st.breakable;
                if (in.health > 0 && !wall && e.classname != "prop_door_rotating") {
                    const std::string own = prop_keys(fs, model);
                    if (!own.empty()) I.entity_keys[std::atoi(std::string(ent_index).c_str())] += own;
                }
                if (std::getenv("PROPS_DEBUG")) std::printf("  health: %s %s ent %s -> %d\n", e.classname.c_str(), model.c_str(), std::string(ent_index).c_str(), in.health);
            }
            if (barrel && !ent_index.empty()) {
                in.health = 20;  // v0.66.0 [Bin] fuel_barrel_health
                ++st.breakable;
            }
            size_t tris = 0;
            for (const InstModel::Part& part : I.models[in.model].parts) tris += part.idx.size() / 3;
            st.triangles += tris;
            st.tris_by_model[model] += tris;
            const bool breakable = in.health > 0 && in.entity >= 0;
            const uint32_t parent_index = static_cast<uint32_t>(I.list.size());
            I.list.push_back(std::move(in));
            ++st.instanced;
            if (opt.bodies && physics && !ent_index.empty() && load_phy(model, c))  // v1.1.0
                opt.bodies->add(std::atoi(std::string(ent_index).c_str()), parent_index, model, c.phy, 0);
            // v11: the pieces it breaks into ([Data] its .phy "break" blocks), each placed like
            // the prop itself ([SDK] PropBreakableCreateAll: the prop's angles, its origin plus
            // the piece's "offset"), hidden until the break.
            // A hidden instance placed like the prop itself; its index, or -1.
            auto place_hidden = [&](const std::string& path, const vmf::Vec3& offset) -> int {
                Cached& gc = load_cached(path);
                if (!gc.ok || gc.model.verts.empty() || gc.model.verts.size() > 65536) {
                    if (st.failures.size() < 20) st.failures.push_back(path + ": " + (gc.ok ? "no triangles" : gc.error));
                    return -1;
                }
                const std::string gkey = path + "#" + std::to_string(skin);
                auto gi = I.index.find(gkey);
                if (gi == I.index.end()) {
                    InstModel im;
                    im.key = gkey;
                    for (const mdl::Vertex& v : gc.model.verts) {
                        im.pos.push_back(v.pos);
                        im.uv.push_back({v.u, v.v});
                        im.normal.push_back(v.normal);
                    }
                    im.bounds = gc.bounds;
                    for (const mdl::Mesh& me : gc.model.meshes) {
                        InstModel::Part part;
                        const int tex = gc.model.texture_for(skin, me.material);
                        auto mt = gc.materials.find(tex);
                        if (mt == gc.materials.end()) mt = gc.materials.emplace(tex, mdl::resolve_material(fs, gc.model, tex)).first;
                        std::string mat = mt->second;
                        if (mat.empty()) {
                            ++st.unresolved_materials;
                            mat = "models/unresolved/" + (tex >= 0 && static_cast<size_t>(tex) < gc.model.textures.size() ? gc.model.textures[static_cast<size_t>(tex)] : "?");
                        }
                        part.material = out.material_index(mat);
                        for (size_t t = 0; t + 2 < me.tris.size(); t += 3) {
                            const uint32_t a = me.tris[t], b = me.tris[t + 1], c2 = me.tris[t + 2];
                            if (a == b || b == c2 || a == c2) continue;
                            part.idx.insert(part.idx.end(), {a, b, c2});
                        }
                        im.parts.push_back(std::move(part));
                    }
                    gi = I.index.emplace(gkey, static_cast<uint32_t>(I.models.size())).first;
                    I.models.push_back(std::move(im));
                }
                Instance g;
                g.model = gi->second;
                std::memcpy(g.rot, m, sizeof m);
                g.origin = o + rotate(m, offset);
                for (int k = 0; k < 8; ++k) {
                    const vmf::Vec3 corner{(k & 1) ? gc.bounds.hi.x : gc.bounds.lo.x, (k & 2) ? gc.bounds.hi.y : gc.bounds.lo.y,
                                           (k & 4) ? gc.bounds.hi.z : gc.bounds.lo.z};
                    g.bounds.add(g.origin + rotate(m, corner));
                }
                g.clusters = clusters;
                g.entity = I.list[parent_index].entity;
                g.break_piece = true;
                g.paint = I.list[parent_index].paint;
                // Lit where it starts, like the prop (128 = 1.0 when unlit).
                g.colors.assign(gc.model.verts.size(), {128, 128, 128, 255});
                if (opt.lighting) {
                    std::vector<std::vector<std::array<float, 3>>> lin;
                    proplight::Styled gstyled;
                    if (opt.lighting->vertex_light(e.classname, path, g.origin, m, (g.bounds.lo + g.bounds.hi) * 0.5, gc.model, lin, &gstyled)) {
                        g.style_colors = style_colors(gc.model, gstyled, opt.exposure);
                        std::vector<uint8_t> set(gc.model.verts.size(), 0);
                        for (size_t mi2 = 0; mi2 < gc.model.meshes.size() && mi2 < lin.size(); ++mi2) {
                            const mdl::Mesh& me = gc.model.meshes[mi2];
                            if (lin[mi2].size() != me.tris.size()) continue;
                            for (size_t k = 0; k < me.tris.size(); ++k) {
                                const uint32_t vi = me.tris[k];
                                if (set[vi]) continue;
                                const auto& q = lin[mi2][k];
                                g.colors[vi] = {bspmesh::tonemap(q[0] * opt.exposure), bspmesh::tonemap(q[1] * opt.exposure),
                                                bspmesh::tonemap(q[2] * opt.exposure), 255};
                                set[vi] = 1;
                            }
                        }
                    }
                }
                I.list.push_back(std::move(g));
                return static_cast<int>(I.list.size()) - 1;
            };
            auto place_pieces = [&](const std::string& of, Cached& oc, uint32_t parent) {
                if (!load_phy(of, oc)) return;
                const std::vector<breakmodels::Piece> list = breakmodels::pieces(oc.phy);
                if (!list.empty() && !surfaces_loaded) {
                    surfaces.load(fs);
                    surfaces_loaded = true;
                }
                const breakmodels::Surface parent_surface = surfaces.get(breakmodels::surfaceprop(oc.phy));
                for (const breakmodels::Piece& pc : list) {
                    const int placed = pc.ragdoll || !pc.placement.empty() ? -1 : place_hidden(pc.model, pc.offset);
                    if (placed < 0) { ++st.break_pieces_failed; continue; }
                    Cached& gc = load_cached(pc.model);
                    Break br;
                    br.parent = parent;
                    br.piece = static_cast<uint32_t>(placed);
                    br.fade_time = pc.fade_time;
                    br.burst = pc.burst >= 0 ? pc.burst : 100.f;  // [SDK] CBreakableProp::Break: defBurstScale 100
                    br.motion_disabled = pc.motion_disabled;
                    // The piece's own surface for its bounce; the prop's for the break sound
                    // ([SDK] PhysBreakSound plays the breaking prop's surface "break" sound).
                    breakmodels::Surface ps = parent_surface;
                    if (load_phy(pc.model, gc)) {
                        const std::string sp = breakmodels::surfaceprop(gc.phy);
                        if (!sp.empty()) ps = surfaces.get(sp);
                        if (opt.bodies) opt.bodies->add(I.list[parent].entity, br.piece, pc.model, gc.phy, vphysfmt::kPiece);  // v1.1.0
                    }
                    br.elasticity = ps.elasticity;
                    br.friction = ps.friction;
                    br.break_sound = parent_surface.break_sound;
                    I.breaks.push_back(std::move(br));
                    ++st.break_pieces;
                }
            };
            if (breakable) place_pieces(model, c, parent_index);
            if (breakable && barrel) {
                // v0.66.0 [Bin] CFuelBarrelProp (server.dll 0x102c0a40): the "basepiece" and four of the
                // "flyingpiece01", each starting at the barrel's middle, with its angles.
                if (!surfaces_loaded) {
                    surfaces.load(fs);
                    surfaces_loaded = true;
                }
                const breakmodels::Surface of = load_phy(model, c) ? surfaces.get(breakmodels::surfaceprop(c.phy)) : breakmodels::Surface();
                const vmf::Vec3 middle = (c.bounds.lo + c.bounds.hi) * 0.5;
                for (int k = 0; k < 5; ++k) {
                    std::string path(e.get(k == 0 ? "basepiece" : "flyingpiece01"));
                    for (char& ch : path) ch = static_cast<char>(ch == '\\' ? '/' : std::tolower(static_cast<unsigned char>(ch)));
                    if (path.empty()) continue;
                    const int placed = place_hidden(path, middle);
                    if (placed < 0) { ++st.break_pieces_failed; continue; }
                    Cached& gc = load_cached(path);
                    Break br;
                    br.parent = parent_index;
                    br.piece = static_cast<uint32_t>(placed);
                    br.fade_time = 0;  // it stays
                    br.fuel = k == 0 ? 1 : 2;
                    const breakmodels::Surface ps = load_phy(path, gc) ? surfaces.get(breakmodels::surfaceprop(gc.phy)) : of;
                    if (opt.bodies && gc.phy_ok) opt.bodies->add(I.list[parent_index].entity, br.piece, path, gc.phy, vphysfmt::kPiece);  // v1.1.0
                    br.elasticity = ps.elasticity;
                    br.friction = ps.friction;
                    br.break_sound = of.break_sound;
                    I.breaks.push_back(std::move(br));
                    ++st.break_pieces;
                }
            }
            if (!ent_index.empty() && (e.classname.rfind("prop_door", 0) == 0 || wall)) {
                const std::string snd = door_sounds(fs, model, skin, e);
                if (!snd.empty()) I.entity_keys[std::atoi(std::string(ent_index).c_str())] = snd;
            }
            // v0.62.8 [Bin] a door loses its health in steps: at each it becomes the next
            // "damageN" model of its door_options ([Data] holes in it, seen and shot through),
            // and the last one's pieces come off.
            if (breakable && (e.classname == "prop_door_rotating" || wall)) {
                int n = 0;
                for (const std::string& path : door_stages(fs, model, skin)) {
                    if (n == 15) break;
                    const int at = place_hidden(path, vmf::Vec3{});
                    if (at < 0) { ++st.break_pieces_failed; break; }
                    I.list[static_cast<size_t>(at)].stage = ++n;
                    I.list[static_cast<size_t>(at)].health = stage_data(fs, path);
                    ++st.door_stages;
                    Cached& sc = load_cached(path);
                    place_pieces(path, sc, static_cast<uint32_t>(at));
                    if (!opt.collision || !load_phy(path, sc) || sc.phy.solid_count > 1) continue;
                    const uint8_t sc_surf = opt.surfaces ? opt.surfaces->id(breakmodels::surfaceprop(sc.phy)) : uint8_t(0);
                    for (const phy::Hull& h : sc.phy.hulls) {
                        std::vector<vmf::Vec3> wp;
                        for (const vmf::Vec3& p : h.points) wp.push_back(o + rotate(m, p));
                        CollisionHull ch;
                        ch.surface = sc_surf;
                        ch.entity = I.list[parent_index].entity;
                        ch.stage = n;
                        ch.origin = o;
                        if (!phy::hull_planes(wp, h.tris, ch.planes)) { ++st.coll_bad_hulls; continue; }
                        for (const vmf::Vec3& p : wp) ch.bounds.add(p);
                        placed_hulls.push_back(std::move(ch));
                    }
                }
            }
        } else if (start_disabled) {
            ++st.disabled;  // too big to instance: cannot be shown later, so left out as before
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
        // v0.51.5: a prop that starts disabled keeps its collision ([SDK] Disable only stops
        // drawing; collision follows DisableCollision/EnableCollision). Before, its hulls were
        // left out, so c1m3's escalators (prop_dynamic "-lift", StartDisabled, which the map
        // makes solid with EnableCollision once a route is picked) had nothing to stand on. Named
        // props' hulls belong to their entity below, so the inputs switch them.

        if (opt.collision || (opt.solids && !physics)) {
            // Task 24b: doors collide now, as entity hulls that turn with the door.
            const bool door = e.classname.rfind("prop_door", 0) == 0;
            const bool ghost = orator && (static_cast<int>(number(e, "spawnflags")) & 1);  // v0.66.0 "not solid"
            if ((door && (ent_index.empty() || !opt.instances)) || (e.get("solid") == "0" && !cabinet) || ghost) {  // v1.1.0 [Bin] 0x102c1680: a cabinet always is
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
            if (debris) {  // v0.62.9 [SDK] COLLISION_GROUP_DEBRIS: never in a player's way
                ++st.coll_debris_flag;
                continue;
            }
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
            bool breakable_entity = cabinet || barrel;  // v0.66.0 used, and blown up: its own hull
            if (!ent_index.empty() && (e.classname.rfind("prop_physics", 0) == 0 || e.classname.rfind("prop_dynamic", 0) == 0 ||
                                       e.classname == "prop_door_rotating" || e.classname == "prop_wall_breakable")) {
                const std::string_view hk = e.get("health");
                breakable_entity = (!hk.empty() && std::atoi(std::string(hk).c_str()) > 0) || propdata_health(fs, model) > 0;
            }
            size_t added = 0;
            const uint8_t surf = opt.surfaces ? opt.surfaces->id(breakmodels::surfaceprop(c.phy)) : uint8_t(0);
            for (const phy::Hull& h : c.phy.hulls) {
                std::vector<vmf::Vec3> wp;
                wp.reserve(h.points.size());
                for (const vmf::Vec3& p : h.points) wp.push_back(o + rotate(m, p));
                CollisionHull ch;
                ch.surface = surf;
                // Doors move, and breakable props vanish when broken (task 19), so their hulls
                // belong to their entity. v0.43: so do any prop the map can address (named or
                // parented): it may be killed, hidden, moved or have its collision switched
                // (c1m2: the store's stand-in doors are killed when the real ones open; the
                // wrecked tanker starts with DisableCollision). Others stay in the static grid.
                const bool addressable = !e.get("targetname").empty() || !e.get("parentname").empty();
                // v1.1.0 and what the physics moves.
                if ((door || breakable_entity || addressable || (physics && opt.bodies)) && !ent_index.empty() && opt.instances) {
                    ch.entity = std::atoi(std::string(ent_index).c_str());
                    ch.origin = o;
                }
                if (!phy::hull_planes(wp, h.tris, ch.planes)) { ++st.coll_bad_hulls; continue; }
                for (const vmf::Vec3& p : wp) ch.bounds.add(p);
                if (opt.solids && !physics && !rides(e)) opt.solids->add(ch.planes, false, &wp);  // props come to rest on it
                placed_hulls.push_back(std::move(ch));
                ++added;
            }
            st.coll_hulls += added;
            if (added) ++st.coll_props;
        }
    }
}

}  // namespace props

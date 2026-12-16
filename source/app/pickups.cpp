#include "pickups.h"
#include "../anim/animator.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>

namespace {

constexpr float kUseRadius = 96.f;     // [Bin] player_use_radius
constexpr float kUseTolerance = 0.82f; // [Bin] z_use_tolerance (cosine)
constexpr float kDrawRange = 2000.f;   // [Ours] beyond this a lying item is not drawn
constexpr float kGlowNear = 100.f;     // [Bin] cl_glow_range_start
constexpr float kGlowFar = 1500.f;     // [Bin] cl_glow_range_end

uint32_t next(uint32_t* s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return s;
}

std::string stem_of(const std::string& model) {
    std::string r = lower(model);
    for (char& c : r)
        if (c == '\\') c = '/';
    size_t s = r.rfind('/');
    if (s != std::string::npos) r = r.substr(s + 1);
    if (r.size() > 4 && r.compare(r.size() - 4, 4, ".mdl") == 0) r.resize(r.size() - 4);
    return r;
}

// [SDK] mathlib AngleMatrix (pitch, yaw, roll in degrees), translation in the last column.
void angle_matrix(const float ang[3], const float org[3], float m[12]) {
    const float d = 3.14159265f / 180.f;
    const float sp = sinf(ang[0] * d), cp = cosf(ang[0] * d);
    const float sy = sinf(ang[1] * d), cy = cosf(ang[1] * d);
    const float sr = sinf(ang[2] * d), cr = cosf(ang[2] * d);
    m[0] = cp * cy; m[1] = sr * sp * cy - cr * sy; m[2] = cr * sp * cy + sr * sy; m[3] = org[0];
    m[4] = cp * sy; m[5] = sr * sp * sy + cr * cy; m[6] = cr * sp * sy - sr * cy; m[7] = org[1];
    m[8] = -sp;     m[9] = sr * cp;                m[10] = cr * cp;               m[11] = org[2];
}

// v0.54.3: the radius about the model origin of a sphere that holds the whole mesh, at any
// angle: the bind-pose bounds' corners through every bone's rest transform (3x4, row-major), or
// the corners themselves in the bind pose. Every vertex is skinned by those bones' transforms,
// so it lies within the hull of these points.
float rest_radius(const vchrfmt::VchrHeader& h, const std::vector<float>& rest) {
    float r2 = 0;
    const size_t nb = rest.empty() ? 1 : rest.size() / 12;
    for (size_t b = 0; b < nb; ++b)
        for (int c = 0; c < 8; ++c) {
            const float v[3] = {(c & 1) ? h.bounds_max[0] : h.bounds_min[0], (c & 2) ? h.bounds_max[1] : h.bounds_min[1],
                                (c & 4) ? h.bounds_max[2] : h.bounds_min[2]};
            float w[3] = {v[0], v[1], v[2]};
            if (!rest.empty()) {
                const float* r = &rest[b * 12];
                for (int i = 0; i < 3; ++i) w[i] = r[i * 4] * v[0] + r[i * 4 + 1] * v[1] + r[i * 4 + 2] * v[2] + r[i * 4 + 3];
            }
            r2 = fmaxf(r2, w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
        }
    return sqrtf(r2);
}

// v0.54.3: a sphere at least partly inside the view frustum of `vp` (planes from the clip-space
// rows, Gribb-Hartmann), as the infected are tested.
bool sphere_in_view(const rmath::Mat4& vp, const float c[3], float r) {
    for (int k = 0; k < 6; ++k) {
        const int row = k / 2;
        const float sg = (k & 1) ? -1.f : 1.f;
        const float a = vp.at(3, 0) + sg * vp.at(row, 0), b = vp.at(3, 1) + sg * vp.at(row, 1), cc = vp.at(3, 2) + sg * vp.at(row, 2),
                    d = vp.at(3, 3) + sg * vp.at(row, 3);
        if (a * c[0] + b * c[1] + cc * c[2] + d < -r * sqrtf(a * a + b * b + cc * cc)) return false;
    }
    return true;
}

}  // namespace

bool Pickups::init() {
    ready_ = renderer_.init();
    return ready_;
}

void Pickups::clear() {
    for (int i = 0; i < model_count_; ++i) models_[i].body.unload();
    model_count_ = 0;
    items_.clear();
}

int Pickups::model_index(const std::string& stem, const char* data_dir, render::TexFilter filter) {
    if (stem.empty()) return -1;
    for (int i = 0; i < model_count_; ++i)
        if (stem == models_[i].body.name) return models_[i].ok ? i : -1;
    if (model_count_ == kMaxModels) return -1;
    Model& m = models_[model_count_++];
    m.ok = m.body.load(data_dir, stem.c_str(), filter, "pickups");
    snprintf(m.body.name, sizeof m.body.name, "%s", stem.c_str());
    if (!m.ok && log_) log_("pickups: no pickups/%s.vchr (convert the weapons): not drawn", stem.c_str());
    if (m.ok && m.body.view.header->bones.count > render::kMaxSkinBones) m.ok = false;
    m.rest.clear();
    if (m.ok) {
        // The model's own animations, beside it; sequence 0 at its start is the rest pose.
        render::AnimLibrary lib;
        if (lib.load(data_dir, stem.c_str(), "pickups") && lib.view.header->sequences.count > 0) {
            static anim::Rig rig;  // [Ours] main thread only (models load there)
            const vchrfmt::VanmView* libs[1] = {&lib.view};
            if (rig.init(m.body.view, libs, 1)) {
                float params[anim::kMaxPoseParams];
                anim::default_params(lib.view, params);
                anim::bind_pose(m.body.view, &pose_);
                anim::accumulate(lib.view, 0, 0.f, 1.f, params, rig.map[0], m.body.view.header->bones.count, &pose_);
                const float origin[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
                anim::skin_matrices(m.body.view, pose_, origin, skin_);
                m.rest.assign(skin_, skin_ + m.body.view.header->bones.count * 12);
            }
        }
        lib.unload();
        m.radius = rest_radius(*m.body.view.header, m.rest);  // v0.54.3
    }
    return m.ok ? model_count_ - 1 : -1;
}

void Pickups::setup(ent::System& ents, const items::Catalog& cat, const navm::NavMesh* nav, const char* data_dir,
                    render::TexFilter filter, uint32_t seed, void (*log)(const char*, ...)) {
    log_ = log;
    items_.clear();  // the models stay loaded across rounds of the same map
    uint32_t rng = seed ? seed : 0x9E3779B9u;
    int counts[4] = {0, 0, 0, 0};  // weapons and items, carried props, ammo piles, unknown
    char cls[64];
    std::vector<Item> item_spawns;
    std::vector<std::vector<const items::Kind*>> spawn_opts;  // per item spawn: what it may hold
    bool finale = false;
    for (uint32_t e = 0; e < ents.count() && !finale; ++e)
        finale = strcmp(ents.classname(static_cast<int>(e), cls, sizeof cls), "trigger_finale") == 0;
    for (uint32_t e = 0; e < ents.count(); ++e) {
        const int ei = static_cast<int>(e);
        ents.classname(ei, cls, sizeof cls);
        const std::string c = lower(cls);
        if (c.rfind("weapon_", 0) != 0 && c.rfind("prop_physics", 0) != 0) continue;
        Item it;
        it.entity = ei;
        const std::string cnt = ents.value(ei, "count");
        it.count = cnt.empty() ? 1 : atoi(cnt.c_str());
        if (it.count <= 0) it.count = 1;
        if (c.rfind("prop_physics", 0) == 0) {
            it.kind = cat.carryable_by_model(ents.value(ei, "model"));
            if (!it.kind) continue;
            it.carry_prop = true;
            it.count = 1;
        } else if (c == "weapon_ammo_spawn") {
            it.ammo = true;
            it.model = model_index(stem_of(ents.value(ei, "model")), data_dir, filter);
        } else if (c == "weapon_spawn") {
            const auto opts = cat.selection(ents.value(ei, "weapon_selection"));
            if (!opts.empty()) it.kind = opts[next(&rng) % opts.size()];
        } else if (c == "weapon_item_spawn") {
            std::vector<const items::Kind*> opts;
            for (int id = 1; id < 40; ++id) {
                char key[16];
                snprintf(key, sizeof key, "item%d", id);
                if (atoi(ents.value(ei, key).c_str()) != 1) continue;
                if (const items::Kind* k = cat.find(items::weapon_by_id(id))) opts.push_back(k);
            }
            if (!opts.empty()) it.kind = opts[next(&rng) % opts.size()];
            spawn_opts.push_back(opts);
        } else if (c == "weapon_melee_spawn") {
            const std::string m = lower(ents.value(ei, "melee_weapon"));
            if (m.empty() || m == "any") {
                const auto opts = cat.melee_all();
                if (!opts.empty()) it.kind = opts[next(&rng) % opts.size()];
            } else {
                it.kind = cat.find("weapon_melee", m);
            }
        } else if (c == "weapon_scavenge_item_spawn") {
            it.kind = cat.find("weapon_gascan");
        } else if (c.size() > 6 && c.compare(c.size() - 6, 6, "_spawn") == 0) {
            it.kind = cat.find(c.substr(0, c.size() - 6));
        } else if (const items::Kind* k = cat.find(c)) {
            it.kind = k;  // a weapon placed as itself
        } else {
            continue;
        }
        if (!it.kind && !it.ammo) {
            if (c == "weapon_item_spawn") spawn_opts.pop_back();
            ++counts[3];
            continue;
        }
        if (it.kind && !it.carry_prop) it.model = model_index(it.kind->world, data_dir, filter);
        sscanf(ents.value(ei, "angles").c_str(), "%f %f %f", &it.ang[0], &it.ang[1], &it.ang[2]);
        if (c == "weapon_item_spawn") {  // thinned below
            item_spawns.push_back(it);
            continue;
        }
        ++counts[it.ammo ? 2 : it.carry_prop ? 1 : 0];
        items_.push_back(it);
    }
    // [Bin] director_item_cluster_range 50: item spawns this close together are one cluster, and
    // the director places one item per cluster (director_finale_item_cluster_count 3 on a finale
    // map). [Ours] which spawns of a cluster get the items: random.
    const int per_cluster = finale ? 3 : 1;
    std::vector<int> cluster(item_spawns.size(), -1);
    int clusters = 0;
    for (size_t a = 0; a < item_spawns.size(); ++a) {
        if (cluster[a] >= 0) continue;
        cluster[a] = clusters;
        std::vector<size_t> open{a};
        while (!open.empty()) {
            const size_t x = open.back();
            open.pop_back();
            float px[3];
            ents.position(item_spawns[x].entity, px);
            for (size_t b = 0; b < item_spawns.size(); ++b) {
                if (cluster[b] >= 0) continue;
                float pb[3];
                ents.position(item_spawns[b].entity, pb);
                const float d[3] = {px[0] - pb[0], px[1] - pb[1], px[2] - pb[2]};
                if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 50.f * 50.f) continue;
                cluster[b] = clusters;
                open.push_back(b);
            }
        }
        ++clusters;
    }
    // [Bin] director_*_density ("Items per 100 yards square", 6.48 for each kind of item; the
    // pistol's 4): how many of each kind the director places, from the map's walkable area
    // (100 yards = 3600 units; [Ours] the nav areas reachable from the start, start areas left
    // out). [Ours] each goes to a random free cluster with a spawn that allows it; a kind without
    // a density of its own uses 6.48.
    float area = 0;
    if (nav && nav->ok())
        for (uint32_t a = 0; a < nav->area_count(); ++a) {
            const int ai = static_cast<int>(a);
            if (nav->flow(ai) < 0 || (nav->spawn_attr(ai) & (navm::kNavPlayerStart | navm::kNavCheckpoint))) continue;
            const vnavfmt::VnavArea& na = nav->area(ai);
            area += (na.x1 - na.x0) * (na.y1 - na.y0);
        }
    const float scale = area / (3600.f * 3600.f);
    std::vector<const items::Kind*> kinds;
    for (const auto& o : spawn_opts)
        for (const items::Kind* k : o)
            if (std::find(kinds.begin(), kinds.end(), k) == kinds.end()) kinds.push_back(k);
    for (size_t a = kinds.size(); a > 1; --a) std::swap(kinds[a - 1], kinds[next(&rng) % a]);
    std::vector<int> used(static_cast<size_t>(clusters), 0);
    int placed = 0;
    for (const items::Kind* k : kinds) {
        const float density = k->cls == "weapon_pistol" ? 4.f : 6.48f;
        const float want_f = density * scale;
        int want = static_cast<int>(want_f);
        if (static_cast<float>(next(&rng) % 1000u) / 1000.f < want_f - static_cast<float>(want)) ++want;
        for (int n = 0; n < want; ++n) {
            std::vector<size_t> ok;  // spawns allowing k in a cluster with room
            for (size_t a = 0; a < item_spawns.size(); ++a)
                if (used[static_cast<size_t>(cluster[a])] < per_cluster && !item_spawns[a].gone &&
                    std::find(spawn_opts[a].begin(), spawn_opts[a].end(), k) != spawn_opts[a].end())
                    ok.push_back(a);
            if (ok.empty()) break;
            const size_t pick = ok[next(&rng) % ok.size()];
            Item it = item_spawns[pick];
            it.kind = k;
            it.model = model_index(k->world, data_dir, filter);
            items_.push_back(it);
            item_spawns[pick].gone = true;  // used
            ++used[static_cast<size_t>(cluster[pick])];
            ++counts[0];
            ++placed;
        }
    }
    if (log)
        log("pickups: %d weapons and items (%d placed at %u item spawns in %d clusters%s, %.2f x 100 yards square), %d carried props, %d ammo piles (%d spawns with "
            "nothing known), %d models",
            counts[0], placed, static_cast<unsigned>(item_spawns.size()), clusters, finale ? ", finale: 3 each" : "", scale, counts[1], counts[2],
            counts[3], model_count_);
}

bool Pickups::present(const Item& it, ent::System& ents) const {
    if (it.gone) return false;
    if (it.entity < 0) return true;
    return it.carry_prop ? ents.drawn(it.entity) : ents.alive(it.entity);
}

void Pickups::where(const Item& it, ent::System& ents, float pos[3]) const {
    if (it.entity >= 0) ents.position(it.entity, pos);
    else memcpy(pos, it.pos, sizeof it.pos);
}

int Pickups::target(const coll::World& world, ent::System& ents, const float eye[3], const float fwd[3]) const {
    int best = -1;
    float best_dot = kUseTolerance;
    for (size_t i = 0; i < items_.size(); ++i) {
        const Item& it = items_[i];
        if (!present(it, ents) || it.flying || it.live) continue;
        float p[3];
        where(it, ents, p);
        if (!it.carry_prop) p[2] += 4.f;  // [Ours] aim at the item, not the floor under its origin
        const float d[3] = {p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]};
        const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len > kUseRadius || len < 1e-3f) continue;
        const float dot = (d[0] * fwd[0] + d[1] * fwd[1] + d[2] * fwd[2]) / len;
        if (dot < best_dot) continue;
        const float zero[3] = {0, 0, 0};
        coll::Trace t;
        world.trace(eye, p, zero, zero, vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP, &t);
        if (t.fraction < 0.98f && t.fraction * len < len - 12.f) continue;  // hidden (its own prop hull may be in the way)
        best = static_cast<int>(i);
        best_dot = dot;
    }
    return best;
}

bool Pickups::take(int i, items::Inventory& inv, ent::System& ents, const char* data_dir, render::TexFilter filter) {
    if (i < 0 || static_cast<size_t>(i) >= items_.size()) return false;
    Item it = items_[static_cast<size_t>(i)];
    if (!present(it, ents) || it.flying || it.live || it.box) return false;
    if (it.ammo) return inv.refill();
    items::Held dropped;
    if (it.has_held) {
        // One put down earlier: its own clip and ammo come back with it.
        items::Held& h = inv.slot(it.kind->slot);
        const items::Held before = h;
        if (!inv.take(it.kind, &dropped)) return false;
        if (before.kind != it.kind || it.kind->slot != items::kSecondary) h.state = it.held.state;
    } else if (!inv.take(it.kind, &dropped)) {
        return false;
    }
    // v0.51.5 [SDK] a weapon spawn fires OnItemPickedUp when taken from ([Data] c1m4's gas
    // can spawns call the finale's GasCanTouched()). A can put down again has no spawn.
    if (it.entity >= 0 && !it.has_held && !it.carry_prop) ents.fire_output(it.entity, "OnItemPickedUp");
    float at[3];
    where(it, ents, at);
    if (it.carry_prop) {
        ents.kill_entity(it.entity);
        items_[static_cast<size_t>(i)].gone = true;
    } else if (--items_[static_cast<size_t>(i)].count <= 0) {
        items_[static_cast<size_t>(i)].gone = true;
    }
    if (dropped.kind) drop(dropped, at, it.ang[1], data_dir, filter);
    return true;
}

void Pickups::drop(const items::Held& h, const float pos[3], float yaw, const char* data_dir, render::TexFilter filter) {
    if (!h.kind) return;
    Item it;
    it.kind = h.kind;
    it.held = h;
    it.has_held = true;
    memcpy(it.pos, pos, sizeof it.pos);
    it.ang[1] = yaw;
    it.model = model_index(h.kind->world, data_dir, filter);
    items_.push_back(it);
}

void Pickups::draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], ent::System& ents, const float eye[3],
                   render::CharacterDrawStats* stats) {
    if (!ready_) return;
    bool begun = false;
    int in_range = 0, drawn = 0;  // v0.54.3
    for (Item& it : items_) {
        if (it.model < 0 || it.carry_prop || !present(it, ents)) continue;
        float p[3];
        where(it, ents, p);
        const float dx = p[0] - eye[0], dy = p[1] - eye[1], dz = p[2] - eye[2];
        if (dx * dx + dy * dy + dz * dz > kDrawRange * kDrawRange) continue;
        const Model& m = models_[it.model];
        if (it.skin.empty() || memcmp(it.skin_at, p, sizeof p) != 0) {
            float world[12];
            angle_matrix(it.ang, p, world);
            const uint32_t nb = m.body.view.header->bones.count;
            if (m.rest.empty()) {
                anim::bind_pose(m.body.view, &pose_);
                anim::skin_matrices(m.body.view, pose_, world, skin_);
            } else {
                for (uint32_t b = 0; b < nb; ++b) {  // world * rest (3x4 each)
                    const float* r = &m.rest[b * 12];
                    float* o = &skin_[b * 12];
                    for (int i = 0; i < 3; ++i)
                        for (int j = 0; j < 4; ++j)
                            o[i * 4 + j] = world[i * 4] * r[j] + world[i * 4 + 1] * r[4 + j] + world[i * 4 + 2] * r[8 + j] + (j == 3 ? world[i * 4 + 3] : 0.f);
                }
            }
            it.skin.assign(skin_, skin_ + nb * 12);
            memcpy(it.skin_at, p, sizeof p);
        }
        // v0.54.3: not drawn when its bounding sphere is outside the view or touches no leaf in
        // the camera's PVS ([SDK] the engine draws only entities in visible leaves). The sphere
        // holds the whole mesh ([Ours] a 4-unit margin), so nothing on screen is dropped. The
        // skin above is still kept current: the glow outlines below use it.
        ++in_range;
        const float rad = m.radius + 4.f;
        if (!sphere_in_view(vp, p, rad)) continue;
        if (in_pvs_) {
            const float mn[3] = {p[0] - rad, p[1] - rad, p[2] - rad}, mx[3] = {p[0] + rad, p[1] + rad, p[2] + rad};
            if (!in_pvs_(pvs_ctx_, mn, mx)) continue;
        }
        ++drawn;
        if (!begun) {
            renderer_.begin(vp, fog, fog_color);
            begun = true;
        }
        renderer_.light_at(p);  // v0.50
        renderer_.draw(m.body, it.skin.data(), 0, stats);
    }
    // v0.50: the glow rings, after every item so none draws over another's ring.
    bool outlining = false;
    for (Item& it : items_) {
        if (it.glow <= 0.f || it.model < 0 || it.carry_prop || it.skin.empty() || !present(it, ents)) continue;
        float p[3];
        where(it, ents, p);
        const float dx = p[0] - eye[0], dy = p[1] - eye[1], dz = p[2] - eye[2];
        const float d = sqrtf(dx * dx + dy * dy + dz * dz);
        // [Bin] cl_glow_item_r/g/b 0.7 0.7 1.0 near, cl_glow_item_far_r/g/b 0.3 0.4 1.0 far,
        // between cl_glow_range_start 100 and cl_glow_range_end 1500 (cl_glow_range_exp 1).
        float t = (d - kGlowNear) / (kGlowFar - kGlowNear);
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        float rgb[3] = {(0.7f + (0.3f - 0.7f) * t) * it.glow, (0.7f + (0.4f - 0.7f) * t) * it.glow, it.glow};
        // v0.51.6 [Bin] server.dll's CGasCan sets its glow colour override to 0x0080FF
        // (red 255, green 128, blue 0): gas cans glow orange-gold, not in the item colour.
        if (it.kind && it.kind->cls == "weapon_gascan") {
            rgb[0] = 1.f * it.glow;
            rgb[1] = (128.f / 255.f) * it.glow;
            rgb[2] = 0.f;
        }
        if (!outlining) {
            if (!begun) {
                renderer_.begin(vp, fog, fog_color);
                begun = true;
            }
            renderer_.outline_begin();
            outlining = true;
        }
        renderer_.outline(models_[it.model].body, it.skin.data(), rgb, stats);
    }
    if (outlining) renderer_.outline_end();
    if (begun) renderer_.end();
    last_in_range_ = in_range;
    last_drawn_ = drawn;
}

void Pickups::glow_update(float dt, const float eye[3], const coll::World& world, ent::System& ents) {
    if (items_.empty()) return;
    // [Ours] 8 sight lines a frame, round the list.
    for (int k = 0; k < 8 && k < static_cast<int>(items_.size()); ++k) {
        if (glow_next_ >= items_.size()) glow_next_ = 0;
        Item& it = items_[glow_next_++];
        if (it.gone || it.model < 0 || it.carry_prop || it.flying || !present(it, ents)) {
            it.in_sight = false;
            continue;
        }
        float p[3];
        where(it, ents, p);
        const float dx = p[0] - eye[0], dy = p[1] - eye[1], dz = p[2] - eye[2];
        if (dx * dx + dy * dy + dz * dz > kGlowFar * kGlowFar) {
            it.in_sight = false;
            continue;
        }
        const float at[3] = {p[0], p[1], p[2] + 4.f};  // [Ours] a little above where it lies
        coll::Trace t;
        const float zero[3] = {0, 0, 0};
        world.trace(eye, at, zero, zero, vmapfmt::MASK_SOLID, &t);  // [Ours] solid geometry blocks the sight line
        it.in_sight = t.fraction >= 0.99f;
    }
    for (Item& it : items_) {
        // [Bin] cl_glow_los_fade_in_time / cl_glow_los_fade_out_time 0.5 s.
        if (it.in_sight && !it.gone) it.glow = it.glow + dt / 0.5f > 1.f ? 1.f : it.glow + dt / 0.5f;
        else it.glow = it.glow - dt / 0.5f < 0.f ? 0.f : it.glow - dt / 0.5f;
    }
}

int Pickups::throw_item(const items::Held& h, const float from[3], const float vel[3], bool live, const char* data_dir,
                        render::TexFilter filter) {
    if (!h.kind) return -1;
    Item it;
    it.kind = h.kind;
    it.held = h;
    it.has_held = true;
    memcpy(it.pos, from, sizeof it.pos);
    memcpy(it.vel, vel, sizeof it.vel);
    it.flying = true;
    it.live = live;
    it.spin = live ? 540.f : 180.f;
    it.ang[1] = atan2f(vel[1], vel[0]) * 180.f / 3.14159265f;
    if (live && h.kind->cls == "weapon_pipe_bomb") {
        it.fuse = 6.f;          // [Bin] pipe_bomb_timer_duration
        it.beep_iv = 0.5f;      // [Bin] pipe_bomb_initial_beep_interval
        it.beep = 0;
    }
    it.model = model_index(h.kind->world, data_dir, filter);
    items_.push_back(it);
    return static_cast<int>(items_.size()) - 1;
}

void Pickups::update(float dt, const coll::World& world, ent::System& ents, std::vector<Event>* events) {
    (void)ents;
    const float mins[3] = {-2, -2, -2}, maxs[3] = {2, 2, 2};
    for (Item& it : items_) {
        if (it.gone) continue;
        if (it.fuse >= 0) {
            it.fuse -= dt;
            it.beep -= dt;
            if (it.beep <= 0) {
                events->push_back({Event::Beep, it.kind, {it.pos[0], it.pos[1], it.pos[2]}});
                // [Bin] pipe_bomb_beep_interval_delta 0.025 shorter each beep, down to
                // pipe_bomb_beep_min_interval 0.1.
                it.beep = it.beep_iv;
                it.beep_iv = it.beep_iv - 0.025f < 0.1f ? 0.1f : it.beep_iv - 0.025f;
            }
            if (it.fuse <= 0) {
                events->push_back({Event::Explode, it.kind, {it.pos[0], it.pos[1], it.pos[2]}});
                it.gone = true;
                continue;
            }
        }
        if (!it.flying) continue;
        it.vel[2] -= 800.f * dt;  // [SDK] sv_gravity
        it.ang[1] += it.spin * dt;
        const float to[3] = {it.pos[0] + it.vel[0] * dt, it.pos[1] + it.vel[1] * dt, it.pos[2] + it.vel[2] * dt};
        coll::Trace t;
        world.trace(it.pos, to, mins, maxs, vmapfmt::MASK_SOLID, &t);
        if (t.start_solid) {
            it.flying = false;
            continue;
        }
        memcpy(it.pos, t.end, sizeof it.pos);
        if (t.fraction >= 1.f) continue;
        const bool breaks = it.live && (it.kind->cls == "weapon_molotov" || it.kind->cls == "weapon_vomitjar");
        if (breaks) {
            events->push_back({Event::Burst, it.kind, {it.pos[0], it.pos[1], it.pos[2]}});
            it.gone = true;
            continue;
        }
        // [Ours] a bounce: the velocity reflected off the surface, 0.45 of it kept, slowed more along the floor.
        const float vn = it.vel[0] * t.normal[0] + it.vel[1] * t.normal[1] + it.vel[2] * t.normal[2];
        for (int k = 0; k < 3; ++k) it.vel[k] = (it.vel[k] - 2.f * vn * t.normal[k]) * 0.45f;
        const float speed = sqrtf(it.vel[0] * it.vel[0] + it.vel[1] * it.vel[1] + it.vel[2] * it.vel[2]);
        if (-vn > 60.f) events->push_back({Event::Bounce, it.kind, {it.pos[0], it.pos[1], it.pos[2]}});
        if (t.normal[2] > 0.7f && speed < 40.f) {
            it.flying = false;  // at rest: on the floor
            it.ang[0] = it.ang[2] = 0;
            it.pos[2] += 0.f;
            it.skin.clear();
        }
    }
}

bool Pickups::live_pipe_bomb(float pos[3]) const {
    for (const Item& it : items_)
        if (!it.gone && it.fuse >= 0) {
            memcpy(pos, it.pos, sizeof it.pos);
            return true;
        }
    return false;
}

int Pickups::trace_explosive(ent::System& ents, const float a[3], const float b[3], float* frac) const {
    const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float len2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    if (len2 < 1e-6f) return -1;
    int best = -1;
    float best_t = 2.f;
    for (size_t i = 0; i < items_.size(); ++i) {
        const Item& it = items_[i];
        if (!it.kind || !present(it, ents) || it.live) continue;
        const std::string& c = it.kind->cls;
        if (c != "weapon_gascan" && c != "weapon_propanetank" && c != "weapon_oxygentank" && c != "weapon_fireworkcrate") continue;
        float p[3];
        where(it, ents, p);
        if (!it.carry_prop) p[2] += 10.f;  // [Ours] the can's middle
        const float w[3] = {p[0] - a[0], p[1] - a[1], p[2] - a[2]};
        float t = (w[0] * d[0] + w[1] * d[1] + w[2] * d[2]) / len2;
        if (t < 0 || t > 1) continue;
        const float c2[3] = {a[0] + d[0] * t - p[0], a[1] + d[1] * t - p[1], a[2] + d[2] * t - p[2]};
        if (c2[0] * c2[0] + c2[1] * c2[1] + c2[2] * c2[2] > 14.f * 14.f) continue;  // [Ours] a 14-unit sphere
        if (t < best_t) {
            best_t = t;
            best = static_cast<int>(i);
        }
    }
    if (best >= 0) *frac = best_t;
    return best;
}

void Pickups::destroy(int i, ent::System& ents, float pos[3]) {
    if (i < 0 || static_cast<size_t>(i) >= items_.size()) return;
    Item& it = items_[static_cast<size_t>(i)];
    where(it, ents, pos);
    if (it.carry_prop) ents.kill_entity(it.entity);
    it.gone = true;
}

void Pickups::deploy_box(int type, const float pos[3], float yaw, const char* data_dir, render::TexFilter filter) {
    Item it;
    it.box = type;
    memcpy(it.pos, pos, sizeof it.pos);
    it.ang[1] = yaw;
    it.model = model_index(type == 1 ? "incendiary_ammo" : "exploding_ammo", data_dir, filter);
    items_.push_back(it);
}


// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pickups.h"
#include "../platform/aside.h"
#include "../anim/animator.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <algorithm>
#include <string>

#include "../game/carry.h"
#include "../game/convars.h"

namespace {

constexpr float kDrawRange = 2000.f;   // [Ours] beyond this a lying item is not drawn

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

bool spawner(const std::string& cls) { return cls.size() > 6 && cls.compare(cls.size() - 6, 6, "_spawn") == 0; }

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

using rmath::sphere_in_view;

}  // namespace

bool Pickups::init() {
    ready_ = renderer_.init();
    return ready_;
}

void Pickups::clear() {
    for (int i = 0; i < model_count_; ++i) models_[i].body.unload();
    model_count_ = 0;
    items_.clear();
    back_.clear();  // v0.67.0
    recorded_.clear();
    base_ = 0;
}

bool Pickups::foresee(const items::Kind* k, const char* data_dir, render::TexFilter filter) {
    if (!k || k->world.empty() || model_count_ == kMaxModels) return false;
    for (int i = 0; i < model_count_; ++i)
        if (k->world == models_[i].body.name) return false;
    const std::string base = std::string(data_dir) + "/pickups/" + k->world, body = base + ".vchr", anims = base + ".vanm";
    if (plat::ask_file_ahead(body.c_str()) | plat::ask_file_ahead(anims.c_str())) return true;
    if (plat::file_ahead(body.c_str()) != plat::Ahead::There || plat::file_ahead(anims.c_str()) == plat::Ahead::Coming) return false;
    return model_index(k->world, data_dir, filter) >= 0;
}

int Pickups::model_index(const std::string& stem, const char* data_dir, render::TexFilter filter) {
    if (stem.empty()) return -1;
    for (int i = 0; i < model_count_; ++i)
        if (stem == models_[i].body.name) return models_[i].ok ? i : -1;
    if (model_count_ == kMaxModels) return -1;
    Model& m = models_[model_count_++];
    m.ok = m.body.load(data_dir, stem.c_str(), filter, "pickups", true);  // (extent() measures the mesh)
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
        const float level[3] = {0, 0, 0};
        float lo[3], hi[3];
        if (extent(model_count_ - 1, level, lo, hi)) {  // v0.66.0
            memcpy(m.lo, lo, sizeof m.lo);
            memcpy(m.hi, hi, sizeof m.hi);
        }
    }
    return m.ok ? model_count_ - 1 : -1;
}

namespace {
bool explosive(const items::Kind* k) {
    return k && (k->cls == "weapon_gascan" || k->cls == "weapon_propanetank" || k->cls == "weapon_oxygentank" || k->cls == "weapon_fireworkcrate");
}
}  // namespace

bool Pickups::extent(int model, const float ang[3], float mins[3], float maxs[3]) const {
    if (model < 0 || model >= model_count_ || !models_[model].ok) return false;
    const Model& m = models_[model];
    const float zero[3] = {0, 0, 0};
    float world[12];
    angle_matrix(ang, zero, world);
    const vchrfmt::VchrView& v = m.body.view;
    for (int a = 0; a < 3; ++a) mins[a] = 1e30f, maxs[a] = -1e30f;
    for (uint32_t i = 0; i < v.header->vertices.count; ++i) {
        const vchrfmt::VchrVertex& x = v.vertices[i];
        float q[3] = {x.pos[0], x.pos[1], x.pos[2]};
        if (!m.rest.empty()) {
            q[0] = q[1] = q[2] = 0;
            for (int k = 0; k < 3; ++k) {
                if (!x.weight[k]) continue;
                const float* r = &m.rest[x.bone[k] * 12u];
                const float w = static_cast<float>(x.weight[k]) / 255.f;
                for (int j = 0; j < 3; ++j) q[j] += w * (r[j * 4] * x.pos[0] + r[j * 4 + 1] * x.pos[1] + r[j * 4 + 2] * x.pos[2] + r[j * 4 + 3]);
            }
        }
        for (int a = 0; a < 3; ++a) {
            const float at = world[a * 4] * q[0] + world[a * 4 + 1] * q[1] + world[a * 4 + 2] * q[2];
            mins[a] = fminf(mins[a], at);
            maxs[a] = fmaxf(maxs[a], at);
        }
    }
    return mins[2] < 1e29f;
}

float Pickups::lowest(int model, const float ang[3]) const {
    float mn[3], mx[3];
    return extent(model, ang, mn, mx) ? mn[2] : 0.f;
}

bool Pickups::settle(Item* it, const coll::World& world, const float from[3], float down) const {
    const float to[3] = {from[0], from[1], from[2] - down}, zero[3] = {0, 0, 0};
    coll::Trace t;
    world.trace(from, to, zero, zero, vmapfmt::MASK_SOLID, &t);
    if (t.start_solid || t.fraction >= 1.f) return false;
    for (int k = 0; k < 3; ++k) it->pos[k] = t.end[k];
    it->pos[2] = t.end[2] - lowest(it->model, it->ang);
    it->placed = true;
    return true;
}

bool Pickups::hold(ent::System& ents, const items::Catalog& cat, int e, const std::string& c, uint32_t* rng, const char* data_dir,
                   render::TexFilter filter, Item* it, std::string* cls) {
    static const mutation::Things kAll;
    const mutation::Things& words = round_ ? round_->words : kAll;
    *cls = c;
    if (c == "upgrade_laser_sight") {
        it->box = kLaserBox;
        it->model = model_index("w_laser_sights", data_dir, filter);  // [Bin] CUpgradeLaserSight's model
        if (!words.allows("upgrade_item")) cls->clear();
    } else if (c == "weapon_ammo_spawn") {
        it->ammo = true;
        const std::string mdl = ents.value(e, "model");
        it->model = model_index(mdl.empty() ? "ammo_stack" : stem_of(mdl), data_dir, filter);  // [Bin] the class's own model
        if (!words.allows("ammo")) cls->clear();
    } else if (c == "weapon_melee_spawn") {
        // [Bin] "any", or one of a comma-separated list of those this map has.
        std::vector<const items::Kind*> opts;
        const std::string l = lower(ents.value(e, "melee_weapon"));
        for (size_t a = 0; a < l.size();) {
            size_t b = l.find(',', a);
            if (b == std::string::npos) b = l.size();
            const items::Kind* k = cat.find("weapon_melee", l.substr(a, b - a));
            if (k && std::find(melee_.begin(), melee_.end(), k) != melee_.end()) opts.push_back(k);
            a = b + 1;
        }
        if (l.empty() || l == "any") opts = melee_;
        if (opts.empty()) return false;
        it->kind = opts[next(rng) % opts.size()];
        if (!words.allows("weapon_melee")) cls->clear();
    } else if (c == "weapon_scavenge_item_spawn") {
        it->kind = cat.find("weapon_gascan");
        it->scavenge = true;
        return it->kind != nullptr;
    } else if (c == "weapon_spawn") {  // one the scripts made (setup() arms the map's own)
        std::vector<const items::Kind*> opts;
        for (const items::Kind* k : cat.selection(ents.value(e, "weapon_selection")))
            if (words.allows(k->cls)) opts.push_back(k);
        it->kind = opts.empty() ? nullptr : cat.find(words.spawned(opts[next(rng) % opts.size()]->cls));
        if (!it->kind) cls->clear();
    } else if (spawner(c)) {
        it->kind = cat.find(c.substr(0, c.size() - 6));
        if (!it->kind) return false;
        const std::string is = words.spawned(it->kind->cls);
        if (is != it->kind->cls) {
            it->kind = is.empty() ? nullptr : cat.find(is);
            *cls = it->kind ? is + "_spawn" : std::string();
        }
    } else {
        it->kind = cat.find(c);  // a weapon placed as itself: nobody is asked
        return it->kind != nullptr;
    }
    return true;
}

void Pickups::setup(ent::System& ents, const items::Catalog& cat, const navm::NavMesh* nav, const coll::World& world,
                    const std::string& map_melee, const char* data_dir, render::TexFilter filter, uint32_t seed,
                    void (*log)(const char*, ...)) {
    log_ = log;
    items_.clear();  // the models stay loaded across rounds of the same map
    back_.clear();   // v0.67.0
    uint32_t rng = seed_ = seed ? seed : 0x9E3779B9u;
    world_ = &world;
    int unknown = 0;
    char cls[64];
    // [Data] the mission's "meleeweapons": the kinds "any" means on this map.
    melee_.clear();
    for (size_t a = 0; a < map_melee.size();) {
        size_t b = map_melee.find(';', a);
        if (b == std::string::npos) b = map_melee.size();
        if (b > a)
            if (const items::Kind* k = cat.find("weapon_melee", map_melee.substr(a, b - a))) melee_.push_back(k);
        a = b + 1;
    }
    if (melee_.empty()) melee_ = cat.melee_all();
    // v1.0.6 the map's own entities, and those of them that were there before the round's scripts ran.
    const uint32_t own = round_ && !round_->lived.empty() ? static_cast<uint32_t>(round_->lived.size()) : ents.count();
    auto lived = [&](int e) { return round_ && !round_->lived.empty() ? round_->lived[static_cast<size_t>(e)] != 0 : ents.alive(e); };
    // [Data] the map's item densities.
    params_ = place::Params();
    place::Params& params = params_;
    const bool by_convars = cvar::get_bool("director_scavenge_item_override", false);  // v1.0.6
    if (by_convars) params.from_convars([](const char* name, float def) { return cvar::get_float(name, def); });
    const char* params_of = "info_map_parameters";  // v1.1.0 [Bin] 0x102a97e0 Versus has its own, where the map has them
    for (uint32_t e = 0; e < own && versus_ && !by_convars; ++e)
        if (strcasecmp(ents.classname(static_cast<int>(e), cls, sizeof cls), "info_map_parameters_versus") == 0) params_of = "info_map_parameters_versus";
    for (uint32_t e = 0; e < own && !by_convars; ++e) {
        if (strcasecmp(ents.classname(static_cast<int>(e), cls, sizeof cls), params_of) != 0) continue;
        for (const char* key : {"PainPillDensity", "MolotovDensity", "AmmoDensity", "PipeBombDensity", "PistolDensity", "GasCanDensity",
                                "PropaneTankDensity", "OxygenTankDensity", "MeleeWeaponDensity", "AdrenalineDensity", "DefibrillatorDensity",
                                "VomitJarDensity", "UpgradepackDensity", "ChainsawDensity", "ConfigurableWeaponDensity",
                                "ConfigurableWeaponClusterRange", "MagnumDensity", "FinaleItemClusterCount"}) {
            const std::string v = ents.value(static_cast<int>(e), key);
            if (!v.empty()) params.set(key, static_cast<float>(atof(v.c_str())));
        }
    }

    std::vector<Item> all;
    std::vector<place::Spawn> spawns;  // one per item of `all`
    std::vector<int> guns;             // the weapon_spawns, armed below
    std::vector<int> spent;            // v1.0.6 spawners that are gone from now on
    int refused = 0, turned = 0;
    for (uint32_t e = 0; e < own; ++e) {
        const int ei = static_cast<int>(e);
        ents.classname(ei, cls, sizeof cls);
        std::string c = lower(cls);
        const bool prop = c.rfind("prop_physics", 0) == 0;
        if (c.rfind("weapon_", 0) != 0 && !prop && c != "upgrade_spawn" && c != "upgrade_laser_sight") continue;
        const int flags = atoi(ents.value(ei, "spawnflags").c_str());
        Item it;
        it.entity = ei;
        it.flags = flags;
        const std::string cnt = ents.value(ei, "count");
        it.count = cnt.empty() ? 1 : atoi(cnt.c_str());
        if (it.count <= 0) it.count = 1;
        sscanf(ents.value(ei, "angles").c_str(), "%f %f %f", &it.ang[0], &it.ang[1], &it.ang[2]);
        place::Spawn sp;
        ents.position(ei, sp.pos);
        sp.must_exist = (flags & 2) != 0;
        // [Bin] weapon_item_spawn and upgrade_spawn: each becomes one spawn of a random kind its
        // keys allow, on what lies up to 120 units below it.
        bool rests = false;
        std::string model;
        if (c == "weapon_item_spawn" || c == "upgrade_spawn") {
            std::vector<std::string> opts;
            if (c == "upgrade_spawn") {
                if (atoi(ents.value(ei, "laser_sight").c_str())) opts.push_back("upgrade_laser_sight");
                if (atoi(ents.value(ei, "upgradepack_incendiary").c_str())) opts.push_back("weapon_upgradepack_incendiary_spawn");
                if (atoi(ents.value(ei, "upgradepack_explosive").c_str())) opts.push_back("weapon_upgradepack_explosive_spawn");
            } else {
                for (int n = 1; n <= 18; ++n) {
                    char key[16];
                    snprintf(key, sizeof key, "item%d", n);
                    if (atoi(ents.value(ei, key).c_str()) && *place::item_spawn_class(n)) opts.push_back(place::item_spawn_class(n));
                }
                if (!ents.value(ei, "melee_weapon").empty()) opts.push_back("weapon_melee_spawn");
            }
            if (opts.empty()) continue;
            c = opts[next(&rng) % opts.size()];
            it.count = 1;
            rests = true;
            if (c == "weapon_melee_spawn") it.ang[2] -= 90.f;  // [Bin] lying flat
            if (c.rfind("models/", 0) == 0) model = c;
        }
        sp.pool = place::pool_of(model.empty() ? c : model);
        bool other = false;  // v1.0.6 another spawn has taken its place
        if (prop || !model.empty()) {
            it.kind = cat.carryable_by_model(prop ? ents.value(ei, "model") : model);
            if (!it.kind) continue;
            it.count = 1;
            sp.prop = prop;
            if (prop) {
                it.carry_prop = true;
                sp.pool = c == "prop_physics" ? place::pool_of(ents.value(ei, "model")) : place::kNoPool;
            }
        } else if (c == "weapon_spawn") {
            guns.push_back(static_cast<int>(all.size()));
            if (atoi(ents.value(ei, "spawn_without_director").c_str())) sp.must_exist = true;
        } else {
            std::string is;
            if (!hold(ents, cat, ei, c, &rng, data_dir, filter, &it, &is)) {
                unknown += spawner(c);
                continue;
            }
            if (is.empty()) {  // v1.0.6 not in this mode
                it.kind = nullptr;
                it.ammo = false;
                it.box = 0;
                sp.pool = place::kNoPool;
                ++refused;
            } else if (is != c) {
                sp.pool = place::pool_of(is);
                other = true;
                ++turned;
            }
        }
        it.falls = rests || (!prop && (flags & 1));
        if ((rests || other) && lived(ei) && ents.value(ei, "parentname").empty()) {
            it.entity = -1;  // the spawner is gone once it has made its spawn
            it.gone = !ents.alive(ei);  // ... unless a script took it away before
            spent.push_back(ei);
        }
        it.rests = rests;
        memcpy(it.pos, sp.pos, sizeof it.pos);
        if (!lived(ei)) sp.pool = place::kNoPool;  // a template's: not in the world to be thinned yet
        all.push_back(it);
        spawns.push_back(sp);
    }

    // [Bin] the weapon_spawns draw their guns cluster by cluster (ConfigurableWeaponClusterRange
    // apart): one tier per cluster, no gun twice.
    {
        std::vector<const float*> at;
        for (int g : guns) at.push_back(spawns[static_cast<size_t>(g)].pos);
        for (const std::vector<int>& cl : place::clusters(at, params.weapon_cluster_range)) {
            std::vector<const items::Kind*> used;
            int tier = 0;
            for (int m : cl) {
                Item& it = all[static_cast<size_t>(guns[static_cast<size_t>(m)])];
                std::vector<const items::Kind*> opts;
                for (const items::Kind* k : cat.selection(ents.value(it.entity, "weapon_selection")))
                    if ((!tier || k->tier == tier) && std::find(used.begin(), used.end(), k) == used.end() && (!round_ || round_->words.allows(k->cls)))
                        opts.push_back(k);
                if (opts.empty()) continue;  // nothing it may be: no gun
                it.kind = opts[next(&rng) % opts.size()];
                used.push_back(it.kind);
                if (!tier) tier = it.kind->tier;
                if (!round_) continue;
                const std::string is = round_->words.spawned(it.kind->cls);  // v1.0.6 [Bin] 0x102a0b19
                if (is == it.kind->cls) continue;
                it.kind = is.empty() ? nullptr : cat.find(is);
                ++turned;
            }
        }
    }
    place::thin(spawns, nav, params, &rng);

    int total = 0, settled = 0, no_floor = 0, carried = 0, piles = 0, hurt = 0;
    for (size_t i = 0; i < all.size(); ++i) {
        Item& it = all[i];
        if (spawns[i].removed || (!it.kind && !it.ammo && !it.box)) {
            // Not in this round; it keeps its place in the list, so that an index means the
            // same item on every Vita playing together.
            // v1.0.6 [Bin] its spawner is gone as well: the scripts, which look at what lies about once this is done, do
            // not find it.
            if (it.entity >= 0 && (it.carry_prop || lived(it.entity))) ents.kill_entity(it.entity);
            it.gone = it.never = true;
            it.full = 0;
            items_.push_back(it);
            ++total;
            continue;
        }
        if (it.kind && !it.carry_prop) it.model = model_index(it.kind->world, data_dir, filter);
        // [Bin] spawnflags 1 ("enable physics") and what a weapon_item_spawn makes fall to what is
        // under them when the map starts. [Ours] straight down onto it, at the map's angles,
        // in place of the physics.
        if (it.falls) {
            if (settle(&it, world, it.pos, it.rests ? 120.f : 1024.f)) ++settled;
            else if (it.rests) it.placed = true;  // where the map has it
            else ++no_floor;
        }
        if (it.carry_prop && explosive(it.kind)) ents.not_breakable(it.entity);  // v0.65.0 its health is ours (hurt_explosive)
        if (it.carry_prop) ++carried;
        else if (it.ammo) ++piles;
        else ++hurt;
        it.full = it.count;
        items_.push_back(it);
        if (it.gone) note_gone(static_cast<int>(items_.size()) - 1);  // the others' scripts may not have taken it
    }
    base_ = items_.size();  // v1.0.6
    for (const int e : spent)
        if (ents.alive(e)) ents.kill_entity(e);
    if (log)
        log("pickups: %d weapons and items, %d carried props, %d ammo piles of %u spawns (%d left out this round, %d with nothing known); %d rest on what is "
            "under them, %d found nothing; %d models",
            hurt, carried, piles, static_cast<unsigned>(all.size()), total, unknown, settled, no_floor, model_count_);
    if (log && (refused || turned || by_convars))
        log("pickups: this mode has %d of them taken away, %d are something else%s", refused, turned, by_convars ? ", how many there are is its own" : "");
}

void Pickups::past(const ent::System& ents, std::vector<Op>* out) const {
    for (size_t i = 0; i < items_.size(); ++i) {
        const Item& it = items_[i];
        if (it.never) continue;
        Op o;
        o.index = static_cast<int>(i);
        int full = it.full;  // how many the other Vita has once it is there
        if (i >= base_) {
            const bool made = it.entity >= 0 && !it.has_held && ents.alive(it.entity);  // by add_runtime
            if (!made && (it.gone || it.live || it.spent >= 0 || it.entity >= 0)) {
                // What burns, or an empty M60 on its way out, is nobody's to take: nor is it there for one who comes now.
                o.type = OpType::Blank;
                out->push_back(o);
                continue;
            }
            if (made) {
                o.type = OpType::AddRuntime;
                o.entity = it.entity;
            } else {
                o.kind = o.held.kind = it.kind;
                memcpy(o.pos, it.pos, sizeof o.pos);
                if (it.box) {
                    o.box = it.box;
                    o.vec[1] = it.ang[1];
                } else if (it.fall.flying && it.has_held) {
                    o.held = it.held;
                    o.has_held = o.flying = true;
                    memcpy(o.vec, it.fall.vel, sizeof o.vec);
                } else {  // as bring()
                    o.left = true;
                    o.has_held = it.has_held;
                    if (it.has_held) o.held = it.held;
                    o.held.kind = it.kind;
                    o.count = full = full > 0 ? full : 1;
                    o.flags = it.flags;
                    o.pile = pile_of(it);
                    memcpy(o.vec, it.ang, sizeof o.vec);
                }
            }
            out->push_back(o);
            o = Op();
            o.index = static_cast<int>(i);
        }
        if (it.gone) {
            o.type = OpType::Gone;
            out->push_back(o);
            continue;
        }
        if (it.turned && (i < base_ || it.entity >= 0)) {
            o.type = OpType::Turn;
            o.kind = o.held.kind = it.kind;
            out->push_back(o);
        }
        if (it.count != full && !it.has_held && !it.box && !it.ammo) {
            o.type = OpType::Count;
            o.count = it.count;
            out->push_back(o);
        }
    }
}

void Pickups::add_runtime(ent::System& ents, const items::Catalog& cat, int e, const char* data_dir, render::TexFilter filter) {
    if (blocked()) return;  // v0.62.0 the host's record adds it
    char cls[64];
    const std::string c = lower(ents.classname(e, cls, sizeof cls));
    if (c.rfind("weapon_", 0) != 0 && c != "upgrade_laser_sight") return;
    Item it;
    it.entity = e;
    const std::string cnt = ents.value(e, "count");
    it.count = cnt.empty() ? 1 : atoi(cnt.c_str());
    if (it.count <= 0) it.count = 1;
    // v1.0.6 as the map's own (a pile of ammunition, a melee weapon, what the mode's script says of it).
    uint32_t rng = (seed_ ^ (static_cast<uint32_t>(e) * 0x9E3779B9u)) | 1u;
    std::string is;
    if (!hold(ents, cat, e, c, &rng, data_dir, filter, &it, &is)) {
        if (log_) log_("pickups: run-time %s: not a pickup we know", c.c_str());
        return;
    }
    if (is.empty()) return;
    if (it.kind) it.model = model_index(it.kind->world, data_dir, filter);
    sscanf(ents.value(e, "angles").c_str(), "%f %f %f", &it.ang[0], &it.ang[1], &it.ang[2]);
    it.flags = atoi(ents.value(e, "spawnflags").c_str());
    it.full = it.count;
    if ((it.flags & 1) && world_ && ents.value(e, "parentname").empty()) {
        float at[3];
        ents.position(e, at);
        settle(&it, *world_, at, 1024.f);
    }
    items_.push_back(it);
    if (record_) {
        Op o;
        o.type = OpType::AddRuntime;
        o.index = static_cast<int>(items_.size()) - 1;
        o.entity = e;
        recorded_.push_back(o);
    }
}

void Pickups::fill_cabinet(ent::System& ents, const items::Catalog& cat, int e, bool kits, const float pos[4][3], const float ang[4][3], unsigned ok,
                           uint32_t seed, const char* data_dir, render::TexFilter filter) {
    const std::string cls = kits ? "weapon_first_aid_kit" : "weapon_pain_pills";
    const items::Kind* k = cat.find(round_ ? round_->words.spawned(cls) : cls);  // v1.0.6 [Bin] 0x102c1b6d, 0x102c1ba3
    if (!k) return;
    uint32_t rng = (seed ^ (static_cast<uint32_t>(e) * 0x9E3779B9u)) | 1u;
    int shelf[4] = {0, 1, 2, 3};
    for (int i = 0; i < 4; ++i) std::swap(shelf[i], shelf[next(&rng) % 4]);
    int n = atoi(ents.value(e, "HealthCount").c_str());
    n = n < 1 ? 1 : n > 4 ? 4 : n;
    float cab[2] = {0, 0}, out[2] = {0, 0};
    sscanf(ents.value(e, "angles").c_str(), "%f %f", &cab[0], &cab[1]);
    // [Data] medicalcabinet02 stands with its back to the wall and its doors forward (11 units deep).
    out[0] = cosf(cab[1] * 3.14159265f / 180.f);
    out[1] = sinf(cab[1] * 3.14159265f / 180.f);
    for (int i = 0; i < n; ++i) {
        const int s = shelf[i];
        if (!(ok & (1u << s))) continue;
        Item it;
        it.kind = k;
        it.model = model_index(k->world, data_dir, filter);
        it.flags = 2 | 0x8000;
        it.full = it.count = 1;
        it.placed = true;
        it.cabinet = e;
        memcpy(it.pos, pos[s], sizeof it.pos);
        memcpy(it.ang, ang[s], sizeof it.ang);
        it.front[0] = it.pos[0] + out[0] * 14.f;
        it.front[1] = it.pos[1] + out[1] * 14.f;
        it.front[2] = it.pos[2] + 4.f;
        items_.push_back(it);
    }
    base_ = items_.size();  // v1.0.6
}

bool Pickups::present(const Item& it, const ent::System& ents) const {
    if (it.gone) return false;
    if (it.cabinet >= 0) return ents.cabinet_open(it.cabinet);  // v0.66.0
    if (it.entity < 0) return true;
    return it.carry_prop ? ents.drawn(it.entity) : ents.alive(it.entity);
}

void Pickups::where(const Item& it, const ent::System& ents, float pos[3]) const {
    if (it.entity >= 0 && !it.placed) ents.position(it.entity, pos);
    else memcpy(pos, it.pos, sizeof it.pos);
}

void Pickups::list_usable(const ent::System& ents, std::vector<use::Thing>* out, const float about[3], float within) const {
    const float far = within + 48.f;  // [Ours] no item reaches farther from its middle
    for (size_t i = 0; i < items_.size(); ++i) {
        const Item& it = items_[i];
        if (it.gone || it.live || it.spent >= 0) continue;  // (v1.0.6 what still flies or rolls can be caught, as in the game)
        float where_[3];
        where(it, ents, where_);
        if (use::distance2(where_, about) > far * far || !present(it, ents)) continue;
        use::Thing t;
        if (it.carry_prop && !it.placed) {
            if (!ents.thing(it.entity, &t)) continue;
        } else {
            if (it.model >= 0) {
                memcpy(t.lo, models_[it.model].lo, sizeof t.lo);
                memcpy(t.hi, models_[it.model].hi, sizeof t.hi);
            } else {  // [Ours] not converted: a small box
                t.lo[0] = t.lo[1] = -8.f;
                t.hi[0] = t.hi[1] = t.hi[2] = 8.f;
            }
            angle_matrix(it.ang, where_, t.at);
        }
        t.kind = use::Kind::Item;
        t.id = static_cast<int>(i);
        // [Bin] a real gas can (one a scavenge spawn made, or one put down) goes before everything else;
        // a spawn's box counts for 1 unit more all round, a weapon's own for none.
        const bool can = it.kind && it.kind->cls == "weapon_gascan" && !it.carry_prop;
        t.priority = can && (it.has_held || it.scavenge) ? use::kOver : 1;
        t.wider = it.has_held || it.scavenge || it.carry_prop ? 0.f : 1.f;
        // [Bin] client.dll 0x100867c0: a physics prop is outlined only with its spawnflag 0x8000 (or with
        // cl_glow_physics_props, which is 0).
        t.glows = !it.carry_prop || (it.flags & 0x8000);
        if (it.cabinet >= 0) t.shell = ents.model_of(it.cabinet);
        out->push_back(t);
    }
}

bool Pickups::own_glow(const Item& it, const ent::System& ents, float rgb[3]) const {
    if (it.has_held) {
        if (!it.held.glows) return false;
        rgb[0] = 1.f, rgb[1] = 128.f / 255.f, rgb[2] = 0.f;  // [Bin] CGasCan's own colour, 0x0080FF
        return true;
    }
    if (!it.scavenge || !ents.spawn_glows(it.entity)) return false;
    rgb[0] = rgb[1] = rgb[2] = 1.f;  // [Bin] 0x1029e670
    return true;
}

namespace {
// The reserve after the rounds of a gun of the same kind go into it, up to `most`.
int with_its_rounds(int had, int most, const items::Held& gun) {
    const int clip = gun.state.clip > 0 ? gun.state.clip : 0;
    const int rest = gun.state.reserve > 0 ? gun.state.reserve : 0;
    const int sum = (had > 0 ? had : 0) + clip + rest;
    return sum < most ? sum : most;
}
}  // namespace

bool Pickups::take(int i, items::Inventory& inv, ent::System& ents, const char* data_dir, render::TexFilter filter) {
    if (i < 0 || static_cast<size_t>(i) >= items_.size() || blocked()) return false;
    Item it = items_[static_cast<size_t>(i)];
    if (!present(it, ents) || it.live || it.box || it.spent >= 0) return false;
    if (it.ammo) return inv.refill();
    // v0.62.8 [Bin] the gun the survivor already has: ammo for it, and the spawn keeps its count.
    items::Held dropped;
    if (it.kind->slot == items::kPrimary && inv.slot(items::kPrimary).kind == it.kind) {
        items::Held& h = inv.slot(items::kPrimary);
        const int had = h.state.reserve;
        if (!inv.take(it.kind, &dropped)) return false;
        if (it.has_held) {
            // One put down earlier holds only its own rounds ([SDK] Weapon_EquipAmmoOnly), and goes.
            h.state.reserve = with_its_rounds(had, h.state.reserve, it.held);
            items_[static_cast<size_t>(i)].gone = true;
            note_gone(i);
        }
        return true;
    }
    if (it.has_held) {
        // One put down earlier: its own clip and ammo come back with it.
        items::Held& h = inv.slot(it.kind->slot);
        const items::Held before = h;
        if (!inv.take(it.kind, &dropped)) return false;
        if (before.kind != it.kind || it.kind->slot != items::kSecondary) h.state = it.held.state;
        h.glows = it.held.glows;
        h.spawner = it.held.spawner;
    } else if (!inv.take(it.kind, &dropped)) {
        return false;
    } else if (it.scavenge) {
        inv.slot(it.kind->slot).glows = ents.spawn_glows(it.entity);  // v0.66.0
        inv.slot(it.kind->slot).spawner = it.entity;                  // v0.67.0
    }
    // v0.51.5 [SDK] a weapon spawn fires OnItemPickedUp when taken from ([Data] c1m4's gas
    // can spawns call the finale's GasCanTouched()). A can put down again has no spawn.
    if (it.entity >= 0 && !it.has_held && !it.carry_prop) ents.fire_output(it.entity, "OnItemPickedUp");
    float at[3];
    where(it, ents, at);
    if (it.carry_prop) {
        ents.kill_entity(it.entity);
        items_[static_cast<size_t>(i)].gone = true;
    } else if (!(it.flags & 8) && --items_[static_cast<size_t>(i)].count <= 0) {  // v0.62.8 [Bin] spawnflags 8: no end of them
        items_[static_cast<size_t>(i)].gone = true;
    }
    if (items_[static_cast<size_t>(i)].gone) {
        note_gone(i);
    } else if (record_) {
        Op o;
        o.type = OpType::Count;
        o.index = i;
        o.count = items_[static_cast<size_t>(i)].count;
        recorded_.push_back(o);
    }
    if (dropped.kind) drop(dropped, at, it.ang[1], data_dir, filter);
    return true;
}

bool Pickups::take_for(int i, const items::Held& give_back, bool same_gun, ent::System& ents, const char* data_dir, render::TexFilter filter,
                       items::Held* got, bool* ammo, int* box, int who) {
    *got = items::Held();
    *ammo = false;
    *box = 0;
    if (i < 0 || static_cast<size_t>(i) >= items_.size()) return false;
    Item& it = items_[static_cast<size_t>(i)];
    if (!present(it, ents) || it.live || it.spent >= 0) return false;
    if (it.box == kLaserBox) {  // v0.62.8 for everyone: it stays
        *box = it.box;
        return true;
    }
    if (it.box) {
        if (box_had(i, who)) return false;
        *box = it.box;
        box_used(i, who);
        return true;
    }
    if (it.ammo) {
        *ammo = true;
        return true;
    }
    got->kind = it.kind;
    if (same_gun && it.kind->slot == items::kPrimary) {  // v0.62.8 ammo only (as take() above)
        if (it.has_held) {
            got->state = give_back.state;
            got->state.reserve = with_its_rounds(give_back.state.reserve, items::ammo_max(it.kind->ammo), it.held);
            it.gone = true;
            note_gone(i);
        }
        return true;
    }
    if (it.has_held) got->state = it.held.state;
    got->glows = it.has_held ? it.held.glows : it.scavenge && ents.spawn_glows(it.entity);  // v0.66.0
    got->spawner = it.has_held ? it.held.spawner : it.scavenge ? it.entity : -1;             // v0.67.0
    if (it.entity >= 0 && !it.has_held && !it.carry_prop) ents.fire_output(it.entity, "OnItemPickedUp");
    float at[3];
    where(it, ents, at);
    const float yaw = it.ang[1];
    if (it.carry_prop) {
        ents.kill_entity(it.entity);
        it.gone = true;
    } else if (!(it.flags & 8) && --it.count <= 0) {
        it.gone = true;
    }
    if (it.gone) {
        note_gone(i);
    } else if (record_) {
        Op o;
        o.type = OpType::Count;
        o.index = i;
        o.count = it.count;
        recorded_.push_back(o);
    }
    if (give_back.kind) drop(give_back, at, yaw, data_dir, filter);
    return true;
}

bool Pickups::apply(const Op& op, ent::System& ents, const items::Catalog& cat, const char* data_dir, render::TexFilter filter) {
    applying_ = true;
    bool ok = true;
    const size_t n = items_.size();
    switch (op.type) {
        case OpType::Add:
        case OpType::AddRuntime:
            if (static_cast<size_t>(op.index) != n) {
                if (log_) log_("pickups: the host's item %d arrives as %d here (the lists differ)", op.index, static_cast<int>(n));
                ok = false;
            }
            if (op.type == OpType::AddRuntime) {
                add_runtime(ents, cat, op.entity, data_dir, filter);
            } else if (op.left) {  // v1.0.6
                Left l;
                l.kind = op.held.kind;
                l.pile = op.pile;
                l.put_down = op.has_held;
                l.held = op.held;
                l.count = op.count;
                l.flags = op.flags;
                memcpy(l.pos, op.pos, sizeof l.pos);
                memcpy(l.ang, op.vec, sizeof l.ang);
                bring(l, data_dir, filter);
            } else if (op.box) {
                deploy_box(op.box, op.pos, op.vec[1], data_dir, filter);
            } else if (op.flying) {
                throw_item(op.held, op.pos, op.vec, op.live, data_dir, filter);
            } else {
                drop(op.held, op.pos, op.vec[1], data_dir, filter);
            }
            ok = ok && items_.size() == n + 1;
            break;
        case OpType::Blank: {  // v1.0.6
            Item it;
            it.gone = true;
            items_.push_back(it);
            ok = static_cast<size_t>(op.index) == n;
            break;
        }
        case OpType::Turn:
            ok = op.index >= 0 && static_cast<size_t>(op.index) < n && op.held.kind;
            if (ok) turn(op.index, op.held.kind, data_dir, filter);
            break;
        case OpType::Gone:
        case OpType::Count:
            if (op.index < 0 || static_cast<size_t>(op.index) >= n) {
                ok = false;
                break;
            }
            if (op.type == OpType::Gone) {
                Item& it = items_[static_cast<size_t>(op.index)];
                // A carried prop's entity goes with it (on the host its take killed it).
                if (it.carry_prop && it.entity >= 0 && !it.gone) ents.kill_entity(it.entity);
                it.gone = true;
            } else {
                items_[static_cast<size_t>(op.index)].count = op.count;
                items_[static_cast<size_t>(op.index)].gone = op.count <= 0;  // v0.62.8 one given back
            }
            break;
    }
    applying_ = false;
    return ok;
}

namespace {
// [Data] the shipped maps' piles of ammunition have one of these.
constexpr const char* kPiles[] = {"ammo_stack", "coffeeammo"};
}  // namespace

int Pickups::pile_of(const Item& it) const {
    for (int k = 0; it.ammo && k < static_cast<int>(sizeof kPiles / sizeof kPiles[0]); ++k)
        if (it.model >= 0 && !strcmp(models_[it.model].body.name, kPiles[k])) return k;
    return 0;
}

void Pickups::leftovers(ent::System& ents, const handover::Box& in, std::vector<Left>* out) const {
    for (const Item& it : items_) {
        // What is in a cabinet is there whether its doors are open or not. Not an upgrade's box, or what still flies.
        if (!(it.cabinet >= 0 ? !it.gone : present(it, ents)) || it.box || it.live || it.scavenge || (!it.kind && !it.ammo)) continue;
        Left l;
        where(it, ents, l.pos);
        if (!in.holds(l.pos)) continue;
        const bool prop = it.kind && (it.carry_prop || (it.kind->slot == items::kCarried && it.kind->cls != "weapon_cola_bottles"));
        if (prop && !handover::prop_goes_along(it.kind->cls.c_str())) continue;
        l.kind = it.kind;
        l.put_down = prop || it.has_held;
        l.held = it.held;
        l.held.kind = it.kind;
        l.held.spawner = -1;
        l.count = it.count;
        l.flags = it.flags;
        memcpy(l.ang, it.ang, sizeof l.ang);
        l.pile = pile_of(it);
        out->push_back(l);
    }
}

int Pickups::make_room(ent::System& ents, const handover::Box& in) {
    if (blocked()) return 0;  // the host's record says so
    int n = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        Item& it = items_[i];
        if (it.gone || it.carry_prop || it.box || it.has_held || (!it.kind && !it.ammo)) continue;
        float at[3];
        where(it, ents, at);
        if (!in.holds(at)) continue;
        it.gone = true;
        it.full = 0;  // nothing is put back into it
        note_gone(static_cast<int>(i));
        ++n;
    }
    return n;
}

bool Pickups::nearest_spawn(const ent::System& ents, const float from[3], float out[3]) const {
    float least = 0;
    bool found = false;
    for (const Item& it : items_) {
        if (!it.kind || it.has_held || it.carry_prop || !present(it, ents)) continue;
        float at[3], d2 = 0;
        where(it, ents, at);
        for (int k = 0; k < 3; ++k) d2 += (at[k] - from[k]) * (at[k] - from[k]);
        if (found && d2 >= least) continue;
        found = true, least = d2;
        memcpy(out, at, sizeof at);
    }
    return found;
}

void Pickups::bring(const Left& l, const char* data_dir, render::TexFilter filter) {
    if (blocked()) return;
    if (l.in_hand) {
        const float still[3] = {0, 0, 0};
        throw_item(l.held, l.pos, still, false, data_dir, filter);
        return;
    }
    Item it;
    it.kind = l.kind;
    it.ammo = !l.kind;
    memcpy(it.pos, l.pos, sizeof it.pos);
    memcpy(it.ang, l.ang, sizeof it.ang);
    if (l.kind) it.model = model_index(l.kind->world, data_dir, filter);
    else it.model = model_index(kPiles[l.pile > 0 && l.pile < static_cast<int>(sizeof kPiles / sizeof kPiles[0]) ? l.pile : 0], data_dir, filter);
    it.placed = true;
    if (l.put_down) {
        it.held = l.held;
        it.has_held = true;
        it.fall.look = true;
    } else {
        it.count = it.full = l.count > 0 ? l.count : 1;
        it.flags = l.flags;
    }
    items_.push_back(it);
    if (!record_) return;
    Op o;
    o.type = OpType::Add;
    o.index = static_cast<int>(items_.size()) - 1;
    o.left = true;
    o.kind = l.kind;
    o.held = l.held;
    o.held.kind = l.kind;
    o.has_held = l.put_down;
    o.count = it.count;
    o.flags = l.flags;
    o.pile = l.pile;
    memcpy(o.pos, l.pos, sizeof o.pos);
    memcpy(o.vec, l.ang, sizeof o.vec);
    recorded_.push_back(o);
}

bool Pickups::lies(int i, const ent::System& ents) const {
    if (i < 0 || static_cast<size_t>(i) >= items_.size()) return false;
    const Item& it = items_[static_cast<size_t>(i)];
    return it.cabinet >= 0 ? !it.gone : present(it, ents);
}

void Pickups::turn(int i, const items::Kind* k, const char* data_dir, render::TexFilter filter) {
    if (blocked() || !k || i < 0 || static_cast<size_t>(i) >= items_.size()) return;
    Item& it = items_[static_cast<size_t>(i)];
    it.kind = k;
    it.model = model_index(k->world, data_dir, filter);
    it.held = items::Held();
    it.has_held = false;
    it.count = it.full = 1;
    it.turned = true;
    if (!record_) return;
    Op o;
    o.type = OpType::Turn;
    o.index = i;
    o.kind = o.held.kind = k;
    recorded_.push_back(o);
}

bool Pickups::give_back(const items::Held& h, const float at[3]) {
    for (size_t i = 0; i < items_.size(); ++i) {
        Item& it = items_[i];
        if (!it.full || it.has_held || it.carry_prop || it.ammo || it.box || it.fall.flying || !it.kind) continue;
        const bool any = (it.flags & 4) != 0;
        if (it.kind != h.kind && !any) continue;
        const float d[3] = {it.pos[0] - at[0], it.pos[1] - at[1], it.pos[2] - at[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] >= 200.f * 200.f) continue;
        const bool thrown = h.kind->slot == items::kThrowable;
        if ((!any || thrown) && (h.state.laser || h.state.upgrade)) continue;
        if (thrown && it.count == it.full) continue;
        ++it.count;
        it.gone = false;
        if (record_) {
            Op o;
            o.type = OpType::Count;
            o.index = static_cast<int>(i);
            o.count = it.count;
            recorded_.push_back(o);
        }
        return true;
    }
    return false;
}

void Pickups::drop(const items::Held& h, const float pos[3], float yaw, const char* data_dir, render::TexFilter filter) {
    if (!h.kind || blocked()) return;
    if (!applying_ && give_back(h, pos)) return;  // v0.62.8
    Item it;
    it.kind = h.kind;
    it.held = h;
    it.has_held = true;
    memcpy(it.pos, pos, sizeof it.pos);
    it.ang[1] = yaw;
    it.model = model_index(h.kind->world, data_dir, filter);
    it.fall.look = true;  // v1.0.6 in the air it falls; on a lift it goes along
    items_.push_back(it);
    if (record_) {
        Op o;
        o.type = OpType::Add;
        o.index = static_cast<int>(items_.size()) - 1;
        o.kind = h.kind;
        o.held = h;
        o.has_held = true;
        memcpy(o.pos, pos, sizeof o.pos);
        o.vec[1] = yaw;
        recorded_.push_back(o);
    }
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
        float rgb[3];
        const bool far = dx * dx + dy * dy + dz * dz > kDrawRange * kDrawRange;
        if (far && !own_glow(it, ents, rgb)) continue;  // v0.66.0 its ring shows at any distance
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
        if (far) continue;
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
    // v0.50: the outlines, after every item so none draws over another's. v0.66.0 [Bin] The one looked at,
    // and those that glow by themselves (their own colour goes before the looked-at one's).
    bool outlining = false;
    for (size_t i = 0; i < items_.size(); ++i) {
        const Item& it = items_[i];
        if (it.model < 0 || it.carry_prop || it.skin.empty() || !present(it, ents)) continue;
        float rgb[3];
        if (!own_glow(it, ents, rgb)) {
            if (static_cast<int>(i) != looked_) continue;
            memcpy(rgb, looked_rgb_, sizeof rgb);
        }
        if (!sphere_in_view(vp, it.skin_at, models_[it.model].radius + 4.f)) continue;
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

int Pickups::throw_item(const items::Held& h, const float from[3], const float vel[3], bool live, const char* data_dir,
                        render::TexFilter filter) {
    if (!h.kind || blocked()) return -1;
    Item it;
    it.kind = h.kind;
    it.held = h;
    it.has_held = true;
    memcpy(it.pos, from, sizeof it.pos);
    memcpy(it.fall.vel, vel, sizeof it.fall.vel);
    memcpy(it.thrown, vel, sizeof it.thrown);
    it.fall.flying = true;
    it.live = live;
    if (!live && h.kind->spent(h.state)) it.spent = items::Kind::kSpentFor;
    it.spin = live ? 540.f : 180.f;
    it.ang[1] = atan2f(vel[1], vel[0]) * 180.f / 3.14159265f;
    if (!live && h.kind->slot == items::kCarried && !carry::tossed(h.kind->cls.c_str())) it.spin = it.ang[1] = 0;  // v1.0.6 [Bin] a prop starts upright, and hardly turns
    if (live && h.kind->cls == "weapon_pipe_bomb") {
        it.fuse = 6.f;          // [Bin] pipe_bomb_timer_duration
        it.beep_iv = 0.5f;      // [Bin] pipe_bomb_initial_beep_interval
        it.beep = 0;
    }
    // v0.62.8 [Bin] a launcher fires its grenade, not itself.
    const bool grenade = live && h.kind->cls == "weapon_grenade_launcher";
    if (grenade) it.spin = 0;
    it.model = model_index(grenade ? "w_he_grenade" : h.kind->world, data_dir, filter);
    items_.push_back(it);
    if (record_) {
        Op o;
        o.type = OpType::Add;
        o.index = static_cast<int>(items_.size()) - 1;
        o.kind = h.kind;
        o.held = h;
        o.has_held = true;
        o.flying = true;
        o.live = live;
        memcpy(o.pos, from, sizeof o.pos);
        memcpy(o.vec, vel, sizeof o.vec);
        recorded_.push_back(o);
    }
    return static_cast<int>(items_.size()) - 1;
}

void Pickups::update(float dt, const coll::World& world, ent::System& ents, std::vector<Event>* events) {
    (void)ents;
    const float mins[3] = {-2, -2, -2}, maxs[3] = {2, 2, 2};
    for (size_t k = back_.size(); k-- > 0;) {  // v0.67.0
        if ((back_[k].left -= dt) > 0) continue;
        const int from = back_[k].spawner;
        back_.erase(back_.begin() + static_cast<long>(k));
        bring_back(from);
    }
    for (Item& it : items_) {
        if (it.gone) continue;
        if (it.spent >= 0 && (it.spent -= dt) < 0) {  // on every Vita by itself
            it.gone = true;
            continue;
        }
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
                events->push_back({Event::Explode, it.kind, {it.pos[0], it.pos[1], it.pos[2]}, 0, it.by});
                it.gone = true;
                continue;
            }
        }
        if (!it.fall.flying) {
            // v1.0.6 what somebody let go stays with what it lies on.
            if (it.has_held && !it.fall.flying && (it.fall.look || it.fall.on >= 0)) {
                const float was[3] = {it.pos[0], it.pos[1], it.pos[2]};
                if (!tossed::rest(it.fall, it.pos, world)) it.spin = 0;
                if (memcmp(was, it.pos, sizeof was) != 0) {
                    it.skin.clear();
                    it.boxed = false;
                }
            }
            if (!it.fall.flying) continue;
        }
        const bool grenade = it.live && it.kind->cls == "weapon_grenade_launcher";  // v0.62.8
        const float gravity = grenade ? 800.f * 0.4f : 800.f;  // [SDK] sv_gravity; [Bin] the grenade's gravity 0.4
        it.ang[1] += it.spin * dt;
        if (grenade) {
            // [Bin] it bursts on whatever it touches.
            it.fall.vel[2] -= gravity * dt;
            const float to[3] = {it.pos[0] + it.fall.vel[0] * dt, it.pos[1] + it.fall.vel[1] * dt, it.pos[2] + it.fall.vel[2] * dt};
            coll::Trace t;
            world.trace(it.pos, to, mins, maxs, vmapfmt::MASK_SOLID, &t);
            const float bf = body_hit ? body_hit(body_ctx, it.pos, to) : 2.f;
            if (t.start_solid || t.fraction < 1.f || bf <= 1.f) {
                const float f = t.start_solid ? 0.f : bf < t.fraction ? bf : t.fraction;
                Event e{Event::Burst, it.kind, {}, it.held.state.upgrade, it.by};
                for (int k = 0; k < 3; ++k) e.pos[k] = it.pos[k] + (to[k] - it.pos[k]) * f;
                events->push_back(e);
                it.gone = true;
            } else {
                memcpy(it.pos, to, sizeof it.pos);
            }
            continue;
        }
        const bool breaks = it.live && (it.kind->cls == "weapon_molotov" || it.kind->cls == "weapon_vomitjar");
        const tossed::Hit hit = tossed::step(it.fall, it.pos, dt, gravity, !breaks, world);
        if (breaks) {
            if (!hit.any) continue;
            // v0.66.2 [Bin] 0x103da0f0: what its fire is pushed by: its speed now, the way it was thrown.
            Event e{Event::Burst, it.kind, {it.pos[0], it.pos[1], it.pos[2]}, 0, it.by};
            memcpy(e.normal, hit.normal, sizeof e.normal);
            float v2 = 0, u2 = 0;
            for (int k = 0; k < 3; ++k) v2 += it.fall.vel[k] * it.fall.vel[k], u2 += it.thrown[k] * it.thrown[k];
            const float f = u2 > 0 ? sqrtf(v2 / u2) : 0.f;
            for (int k = 0; k < 3; ++k) e.push[k] = it.thrown[k] * f;
            events->push_back(e);
            it.gone = true;
            continue;
        }
        if (hit.any && hit.into > 60.f) events->push_back({Event::Bounce, it.kind, {it.pos[0], it.pos[1], it.pos[2]}});
        if (hit.rest && !hit.stuck) {
            it.ang[0] = it.ang[2] = 0;
            if (it.model >= 0) {  // v1.0.6 its underside on the floor
                const int on = it.fall.on;
                settle(&it, world, it.pos, 8.f);
                it.fall.on = on;
            }
            it.skin.clear();
            it.boxed = false;
        }
    }
}

void Pickups::list_loose(std::vector<ent::Loose>* out) const {
    for (size_t i = 0; i < items_.size(); ++i) {
        Item& it = const_cast<Item&>(items_[i]);  // (its box is worked out here, once)
        if (it.gone || it.live || !it.has_held || !it.kind || it.kind->slot != items::kCarried) continue;
        ent::Loose l;
        l.id = ent::loose_entity(static_cast<int>(i));
        memcpy(l.at, it.pos, sizeof l.at);
        if (!it.boxed && !it.fall.flying && extent(it.model, it.ang, it.box_lo, it.box_hi)) it.boxed = true;
        if (it.boxed && !it.fall.flying) {
            memcpy(l.mins, it.box_lo, sizeof l.mins);
            memcpy(l.maxs, it.box_hi, sizeof l.maxs);
        }
        l.model = it.kind->model.c_str();
        // [Bin] the cola and a can stay weapons; the rest becomes a prop again.
        l.classname = carry::tossed(it.kind->cls.c_str()) ? it.kind->cls.c_str() : "physics_prop";
        out->push_back(l);
    }
}

bool Pickups::attachment(int i, const char* name, float pos[3], float axis[3][3]) const {
    if (i < 0 || static_cast<size_t>(i) >= items_.size()) return false;
    const Item& it = items_[static_cast<size_t>(i)];
    if (it.gone || it.model < 0) return false;
    const vchrfmt::VchrView& v = models_[it.model].body.view;
    for (uint32_t a = 0; v.header && a < v.header->attachments.count; ++a) {
        const vchrfmt::VchrAttachment& at = v.attachments[a];
        if (at.bone < 0 || strcasecmp(v.str(at.name), name) != 0) continue;
        // [Ours] at rest: what is thrown has no clip. Its bones hang off each other in their bind pose.
        float m[12], t[12], w[12];
        memcpy(m, at.local, sizeof m);
        for (int b = at.bone; b >= 0; b = v.bones[b].parent) {
            anim::quat_to_matrix(v.bones[b].quat, v.bones[b].pos, t);
            anim::mul34(t, m, w);
            memcpy(m, w, sizeof m);
        }
        angle_matrix(it.ang, it.pos, t);
        anim::mul34(t, m, w);
        for (int k = 0; k < 3; ++k) {
            pos[k] = w[k * 4 + 3];
            for (int c = 0; c < 3; ++c) axis[c][k] = w[k * 4 + c];
        }
        return true;
    }
    return false;
}

bool Pickups::live_pipe_bomb(float pos[3]) const {
    for (const Item& it : items_)
        if (!it.gone && it.fuse >= 0) {
            memcpy(pos, it.pos, sizeof it.pos);
            return true;
        }
    return false;
}

bool Pickups::hurt_explosive(int i, float amount, int by) {
    if (i < 0 || static_cast<size_t>(i) >= items_.size() || amount <= 0) return false;
    Item& it = items_[static_cast<size_t>(i)];
    if (it.gone || it.health <= 0 || !explosive(it.kind)) return false;
    it.health -= amount;
    if (by != kNobody) it.by = by;
    return it.health <= 0;
}

int Pickups::explosives(ent::System& ents, int* out, int max) const {
    int n = 0;
    for (size_t i = 0; i < items_.size() && n < max; ++i)
        if (explosive(items_[i].kind) && !items_[i].live && items_[i].health > 0 && present(items_[i], ents)) out[n++] = static_cast<int>(i);
    return n;
}

bool Pickups::box(int i, ent::System& ents, float mins[3], float maxs[3]) const {
    if (i < 0 || static_cast<size_t>(i) >= items_.size()) return false;
    const Item& it = items_[static_cast<size_t>(i)];
    if (it.carry_prop && !it.placed) return ents.bounds(it.entity, mins, maxs);
    float at[3];
    if (!extent(it.model, it.ang, mins, maxs)) return false;
    where(it, ents, at);
    for (int k = 0; k < 3; ++k) mins[k] += at[k], maxs[k] += at[k];
    return true;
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
        if (!explosive(it.kind)) continue;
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
    if (blocked()) return;  // v0.62.0 the host sets it off (its position is still given)
    if (it.carry_prop) ents.kill_entity(it.entity);
    it.gone = true;
    note_gone(i);
    // v0.67.0 [Bin] server.dll 0x103cda00 (CGasCan killed): its spawner makes another after
    // `scavenge_item_respawn_delay` 20 s. Without that a finale could run out of cans.
    const int from = it.has_held ? it.held.spawner : it.scavenge ? it.entity : -1;
    if (from >= 0) back_.push_back({from, 20.f});
}

bool Pickups::clusters_begin(const ent::System& ents, const float at[3], float range2, uint32_t seed) {
    clusters_.clear();
    cluster_left_ = 0;
    cluster_rng_ = seed | 1u;
    struct Can {
        int spawner;
        float pos[3], far;
    };
    std::vector<Can> cans;
    auto dist2 = [](const float* a, const float* b) { return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]); };
    for (size_t i = 0; i < items_.size(); ++i) {
        Item& it = items_[i];
        if (!it.scavenge || !ents.alive(it.entity)) continue;
        Can c;
        c.spawner = it.entity;
        where(it, ents, c.pos);
        c.far = dist2(c.pos, at);
        cans.push_back(c);
        if (!it.gone) it.gone = true, note_gone(static_cast<int>(i));
    }
    if (cans.empty()) return false;
    std::sort(cans.begin(), cans.end(), [](const Can& a, const Can& b) { return a.far != b.far ? a.far < b.far : a.spawner < b.spawner; });
    std::vector<Can> first;
    for (const Can& c : cans) {
        int in = -1;
        float best = range2;
        for (size_t k = 0; k < first.size(); ++k)
            if (const float d = dist2(first[k].pos, c.pos); d < best) best = d, in = static_cast<int>(k);
        if (in < 0) in = static_cast<int>(first.size()), first.push_back(c), clusters_.push_back({});
        clusters_[static_cast<size_t>(in)].push_back(c.spawner);
    }
    if (log_) log_("scavenge: %d cans in %d clusters", static_cast<int>(cans.size()), static_cast<int>(clusters_.size()));
    return next_cluster();
}

bool Pickups::next_cluster() {
    if (clusters_.empty()) return false;
    const size_t k = next(&cluster_rng_) % ((clusters_.size() - 1) / 2 + 1);  // [Bin] 0x10287070 RandomInt(0, (count - 1) / 2)
    const std::vector<int> now = clusters_[k];
    clusters_.erase(clusters_.begin() + static_cast<long>(k));
    cluster_left_ = static_cast<int>(now.size());
    for (int s : now) bring_back(s);
    if (log_) log_("scavenge: the next cluster has %d cans, %d clusters after it", cluster_left_, static_cast<int>(clusters_.size()));
    return true;
}

bool Pickups::cluster_can_poured() {
    if (cluster_left_ <= 0 || --cluster_left_ > 0) return false;
    next_cluster();
    return true;
}

void Pickups::bring_back(int spawner) {
    for (size_t i = 0; i < items_.size(); ++i) {
        Item& it = items_[i];
        if (!it.scavenge || it.entity != spawner || !it.gone) continue;
        it.gone = false;
        it.count = 1;
        it.health = 20.f;
        it.by = kNobody;
        if (log_) log_("pickups: the gas can of entity %d is back", spawner);
        if (record_) {
            Op o;
            o.type = OpType::Count;
            o.index = static_cast<int>(i);
            o.count = 1;
            recorded_.push_back(o);
        }
        return;
    }
}

void Pickups::deploy_box(int type, const float pos[3], float yaw, const char* data_dir, render::TexFilter filter) {
    if (blocked()) return;
    Item it;
    it.box = type;
    memcpy(it.pos, pos, sizeof it.pos);
    it.ang[1] = yaw;
    it.model = model_index(type == 1 ? "incendiary_ammo" : "exploding_ammo", data_dir, filter);
    items_.push_back(it);
    if (record_) {
        Op o;
        o.type = OpType::Add;
        o.index = static_cast<int>(items_.size()) - 1;
        o.box = type;
        memcpy(o.pos, pos, sizeof o.pos);
        o.vec[1] = yaw;
        recorded_.push_back(o);
    }
}


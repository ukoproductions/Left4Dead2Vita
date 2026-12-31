// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "entities.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include "bot_path.h"
#include "damage.h"
#include "entity_util.h"

namespace ent {

using namespace eu;

namespace {
// v0.66.0 [Bin] client.dll 0x102732e0: what glows by itself shows in its "glowcolor", else in the far
// colour; anything else only while one looks at it (`looked`, look_at).
uint32_t glow_colour(bool glows, uint32_t own, uint32_t looked) { return !glows ? looked : own ? own : kGlowFar; }
// v0.66.4 "r g b" as PropState::paint.
uint32_t paint_of(const char* text) {
    int v[3] = {0, 0, 0};
    sscanf(text, "%d %d %d", &v[0], &v[1], &v[2]);
    return PropState::kPainted | uint32_t(v[0] & 255) | uint32_t(v[1] & 255) << 8 | uint32_t(v[2] & 255) << 16;
}
}  // namespace

// ---- setup ----------------------------------------------------------------------------

void System::clear() {
    ents_.clear();
    keys_.clear();
    outputs_.clear();
    no_ledges_.clear();
    owned_.clear();
    runtime_spawned_.clear();
    queue_.clear();
    order_.clear();
    prop_index_.clear();
    triggers_.clear();
    changelevels_.clear();
    level_change_.clear();
    changelevel_think_ = 0;
    needs_gnome_ = gnome_wanted_ = gnome_in_ = false;
    rescue_trigger_ = -1;
    nav_regions_.clear();
    borders_.clear();
    borders_changed_ = true;
    map_name_.clear();
    recorded_.clear();  // v0.61.0
    rescue_opened_.clear();
    follower_damage_.clear();
    cars_.clear();
    on_car_ = false;
    follower_outputs_.clear();
    net_names_.clear();
    follower_use_ = -1;
    movers_.clear();
    path_ = track::Path();  // v0.66.0
    rides_.clear();
    turns_.clear();
    usables_.clear();
    timers_.clear();  // v0.63.3
    models_.clear();
    props_.clear();
    prop_shown_.clear();  // v0.63.4
    prop_moved_.clear();
    prop_glow_.clear();
    prop_glows_ = 0;
    model_entity_.clear();
    followers_.clear();
    window_of_.clear();  // v0.63.3 (a new map with as many brush models took the last map's)
    window_bg_.clear();
    changed_flag_.clear();  // v0.63.3
    changed_list_.clear();
    ent_models_first_.clear();
    ent_models_.clear();
    offsets_full_ = true;
    offsets_always_ = offsets_loop_ = false;
    offsets_done_ = offsets_check_at_ = 0;
    ignored_.clear();
    events_.clear();
    particle_cmds_.clear();
    sound_cmds_.clear();
    shake_cmds_.clear();
    blown_.clear();
    script_cmds_.clear();
    view_cmds_.clear();
    survivor_cmds_.clear();
    scavenge_ = Scavenge();  // v0.67.0
    director_cmds_.clear();  // v0.66.0 (a new round kept these of the last)
    talk_cmds_.clear();
    anim_cmds_.clear();
    actor_cmds_.clear();
    touchers_.clear();
    inside_.clear();
    inside_now_.clear();
    hurt_last_.clear();
    scenes_.clear();  // v0.66.0 entities_small.cpp; not the journal
    scene_cmds_.clear();
    world_cmds_.clear();
    holds_.clear();
    boxes_.clear();
    small_.clear();
    reset_lamps();  // v0.66.4
    blockers_.clear();
    shuffles_.clear();
    hangs_.clear();
    looked_ = -1;
    escaping_ = false;
    bm_ = nullptr;
    world_ = nullptr;
    time_ = 0;
    seq_ = 0;
    started_ = false;
    stats_ = Stats();
}

Str System::own(const std::string& s) {
    owned_.push_back(s);
    Str r;
    r.p = owned_.back().c_str();
    r.n = static_cast<uint32_t>(owned_.back().size());
    return r;
}

void System::say(const char* fmt, ...) const {
    if (!log) return;
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    log(buf);
}

Str System::key(int e, const char* k) const {
    const Entity& en = ents_[static_cast<size_t>(e)];
    for (uint32_t i = 0; i < en.key_count; ++i)
        if (ieq(keys_[en.first_key + i].key, k)) return keys_[en.first_key + i].value;
    return Str();
}
float System::keyf(int e, const char* k, float def) const { return tof(key(e, k), def); }
int System::keyi(int e, const char* k, int def) const { return static_cast<int>(tof(key(e, k), static_cast<float>(def))); }

// The entity's outputs (On*, Out*, and trigger_finale's own) from its keys.
void System::add_outputs(int e) {
    const Entity& en = ents_[static_cast<size_t>(e)];
    for (uint32_t k = 0; k < en.key_count; ++k) {
        const KV& kv = keys_[en.first_key + k];
        // [SDK] trigger_finale's outputs are not named On*.
        static const char* const kFinaleOuts[] = {"FinaleStart", "FirstUseStart", "UseStart", "FinalePause", "FinaleEscapeStarted",
                                                  "FinaleWon", "FinaleLost", "EscapeVehicleLeaving"};
        bool finale_out = false;
        if (en.cls == Cls::TriggerFinale)
            for (const char* n : kFinaleOuts) finale_out = finale_out || ieq(kv.key, n);
        if (!(istarts(kv.key, "On") || istarts(kv.key, "Out") || finale_out)) continue;
        // Fields separated by ESC (compiled L4D2 lumps) or commas. [SDK]
        char sep = 0;
        int seps = 0;
        for (uint32_t c = 0; c < kv.value.n; ++c)
            if (kv.value.p[c] == 0x1b) { sep = 0x1b; ++seps; }
        if (!sep) {
            sep = ',';
            for (uint32_t c = 0; c < kv.value.n; ++c) seps += kv.value.p[c] == ',';
        }
        if (seps < 4) continue;
        Str f[5];
        uint32_t start = 0, fi = 0;
        for (uint32_t c = 0; c <= kv.value.n && fi < 5; ++c)
            if (c == kv.value.n || (kv.value.p[c] == sep && fi < 4)) {
                f[fi].p = kv.value.p + start;
                f[fi].n = c - start;
                ++fi;
                start = c + 1;
            }
        Output o;
        o.name = kv.key;
        o.target = f[0];
        o.input = f[1];
        o.param = f[2];
        o.delay = tof(f[3], 0);
        o.times = static_cast<int>(tof(f[4], -1));
        o.owner = e;
        outputs_.push_back(o);
    }
}

// v0.56.1 [SDK] SpawnEntityFromTable at run time: a point entity from "key" "value" lines (its
// outputs among them). Returns its index; it joins spawned_at_run_time().
int System::spawn(const char* cls, const char* kv_text) {
    const Str text = own(std::string("\"classname\" \"") + (cls ? cls : "") + "\"\n" + (kv_text ? kv_text : ""));
    const char* p = text.p;
    const char* end = text.p + text.n;
    Entity en;
    en.first_key = static_cast<uint32_t>(keys_.size());
    for (;;) {
        Str kv[2];
        bool ok = true;
        for (int k = 0; k < 2 && ok; ++k) {
            while (p < end && *p != '"') ++p;
            if (p >= end) { ok = false; break; }
            const char* st = ++p;
            while (p < end && *p != '"') ++p;
            if (p >= end) { ok = false; break; }
            kv[k].p = st;
            kv[k].n = static_cast<uint32_t>(p - st);
            ++p;
        }
        if (!ok) break;
        keys_.push_back({kv[0], kv[1]});
    }
    en.key_count = static_cast<uint32_t>(keys_.size()) - en.first_key;
    ents_.push_back(en);
    const int e = static_cast<int>(ents_.size()) - 1;
    Entity& ne = ents_.back();
    ne.classname = key(e, "classname");
    ne.targetname = key(e, "targetname");
    tovec(key(e, "origin"), ne.origin);
    ne.spawnflags = static_cast<uint32_t>(keyi(e, "spawnflags", 0));
    ne.enabled = keyi(e, "StartDisabled", 0) == 0;
    if (ieq(ne.classname, "weapon_scavenge_item_spawn")) ne.glow_type = keyi(e, "glowstate", 0);  // v0.66.0
    add_outputs(e);
    stats_.outputs = static_cast<uint32_t>(outputs_.size());
    // v0.67.0 What the map fixes put in people's way is an entity like the map's own: they name it, switch it, take it
    // away and hang it on things. Before it was a nameless box that stayed where it was: the one under the floor of No
    // Mercy 4's lift filled the whole shaft once the lift had come down, and nobody got in.
    if (ieq(ne.classname, "env_physics_blocker") || ieq(ne.classname, "env_player_blocker")) {
        ne.cls = Cls::Blocker;
        ne.visible = ne.solid = false;
        set_up_small(e);
    } else {
        runtime_spawned_.push_back(e);
    }
    changed(e);  // v0.63.3
    record(e, "_spawn", std::string());  // v0.62.0 the host sends it whole (keys_of)
    return e;
}

bool System::init(const vmapfmt::VmapView& v, coll::World* world, const char* map) {
    clear();
    map_name_ = map ? map : "";
    if (!v.entities || v.entities_size < 2) return false;
    world_ = world;
    bm_ = v.brush_models;
    // Parse the lump: { "key" "value" ... } blocks; entity index = block number. [SDK]
    const char* p = v.entities;
    const char* end = v.entities + v.entities_size - 1;
    while (p < end) {
        while (p < end && *p != '{') ++p;
        if (p >= end) break;
        ++p;
        Entity en;
        en.first_key = static_cast<uint32_t>(keys_.size());
        for (;;) {
            while (p < end && *p != '"' && *p != '}') ++p;
            if (p >= end || *p == '}') break;
            Str kv[2];
            bool ok = true;
            for (int k = 0; k < 2 && ok; ++k) {
                while (p < end && *p != '"') ++p;
                if (p >= end) { ok = false; break; }
                const char* s = ++p;
                while (p < end && *p != '"') ++p;
                if (p >= end) { ok = false; break; }
                kv[k].p = s;
                kv[k].n = static_cast<uint32_t>(p - s);
                ++p;
            }
            if (!ok) break;
            keys_.push_back({kv[0], kv[1]});
        }
        if (p < end && *p == '}') ++p;
        en.key_count = static_cast<uint32_t>(keys_.size()) - en.first_key;
        ents_.push_back(en);
    }
    stats_.entities = static_cast<uint32_t>(ents_.size());

    // Keys every class uses, outputs, class.
    struct ClsName {
        const char* name;
        Cls cls;
    };
    static const ClsName kClasses[] = {
        {"logic_auto", Cls::LogicAuto}, {"logic_relay", Cls::LogicRelay}, {"logic_timer", Cls::LogicTimer},
        {"logic_case", Cls::LogicCase}, {"logic_versus_random", Cls::VersusRandom}, {"math_counter", Cls::MathCounter}, {"logic_director_query", Cls::DirectorQuery},
        {"point_template", Cls::PointTemplate}, {"func_button", Cls::Button}, {"func_movelinear", Cls::MoveLinear},
        {"func_door", Cls::Door}, {"func_elevator", Cls::Elevator}, {"func_brush", Cls::Brush},
        {"func_wall_toggle", Cls::WallToggle}, {"func_illusionary", Cls::Illusionary}, {"func_breakable", Cls::Breakable},
        {"func_breakable_surf", Cls::Breakable}, {"trigger_once", Cls::TriggerOnce}, {"trigger_multiple", Cls::TriggerMultiple},
        {"trigger_active_weapon_detect", Cls::TriggerMultiple},
        {"trigger_hurt", Cls::TriggerHurt}, {"trigger_hurt_ghost", Cls::TriggerHurt},  // v1.1.0 [Bin] the same, but that ghosts die in it too
        {"trigger_push", Cls::TriggerPush}, {"info_changelevel", Cls::ChangeLevel}, {"trigger_changelevel", Cls::ChangeLevel}, {"prop_dynamic", Cls::PropDynamic},
        {"prop_dynamic_override", Cls::PropDynamic}, {"filter_activator_team", Cls::FilterTeam},
        {"prop_mounted_machine_gun", Cls::MountedGun}, {"prop_minigun", Cls::MountedGun}, {"prop_minigun_l4d1", Cls::MountedGun},
        {"prop_car_alarm", Cls::CarAlarm}, {"prop_car_glass", Cls::CarGlass},
        {"prop_door_rotating", Cls::PropDoor}, {"prop_door_rotating_checkpoint", Cls::PropDoor}, {"prop_wall_breakable", Cls::PropWall},
        {"prop_health_cabinet", Cls::Cabinet}, {"prop_fuel_barrel", Cls::FuelBarrel}, {"env_shake", Cls::Shake},
        {"func_door_rotating", Cls::DoorRotating}, {"info_game_event_proxy", Cls::EventProxy}, {"env_instructor_hint", Cls::InstructorHint},
        {"info_particle_system", Cls::ParticleSystem}, {"ambient_generic", Cls::AmbientGeneric}, {"ambient_music", Cls::AmbientMusic},
        {"info_director", Cls::InfoDirector}, {"trigger_finale", Cls::TriggerFinale},
        {"info_gamemode", Cls::InfoGamemode}, {"info_zombie_spawn", Cls::InfoZombieSpawn},
        {"func_areaportalwindow", Cls::AreaPortalWindow},
        {"logic_compare", Cls::LogicCompare}, {"logic_branch", Cls::LogicBranch},
        {"logic_branch_listener", Cls::BranchListener}, {"math_remap", Cls::MathRemap},
        {"func_nav_blocker", Cls::NavBlocker}, {"func_nav_attribute_region", Cls::NavRegion},
        {"info_zombie_border", Cls::ZombieBorder},
        {"func_tracktrain", Cls::Train}, {"path_track", Cls::PathTrack}, {"func_rotating", Cls::Rotating},
        // v0.66.0 entities_small.cpp. The "script_" ones are the update's own: the same, with a box for a volume.
        {"logic_choreographed_scene", Cls::Scene}, {"func_button_timed", Cls::ButtonTimed}, {"prop_physics", Cls::PropPhysics},
        {"prop_physics_override", Cls::PropPhysics}, {"prop_physics_multiplayer", Cls::PropPhysics}, {"trigger_look", Cls::TriggerLook},
        {"trigger_escape", Cls::TriggerEscape}, {"trigger_upgrade_laser_sight", Cls::TriggerLaser}, {"trigger_playermovement", Cls::TriggerMove},
        {"trigger_auto_crouch", Cls::TriggerMove}, {"func_extinguisher", Cls::Extinguisher}, {"point_hurt", Cls::PointHurt},
        {"env_explosion", Cls::Explosion}, {"env_physexplosion", Cls::PhysExplosion}, {"env_physimpact", Cls::PhysImpact}, {"env_rock_launcher", Cls::RockLauncher}, {"commentary_zombie_spawner", Cls::ZombieMaker},
        {"env_entity_maker", Cls::EntityMaker}, {"logic_game_event", Cls::EventMaker}, {"env_player_blocker", Cls::Blocker},
        {"env_physics_blocker", Cls::Blocker}, {"func_platrot", Cls::Plat}, {"script_trigger_multiple", Cls::TriggerMultiple},
        {"script_trigger_once", Cls::TriggerOnce}, {"script_trigger_hurt", Cls::TriggerHurt}, {"script_trigger_push", Cls::TriggerPush},
        {"script_func_button", Cls::Button}, {"script_nav_blocker", Cls::NavBlocker},
        // v0.66.4 entities_lamps.cpp
        {"light", Cls::Light}, {"light_spot", Cls::Light}, {"env_sprite", Cls::Sprite}, {"beam_spotlight", Cls::Spotlight},
        {"point_spotlight", Cls::Spotlight}, {"env_tonemap_controller", Cls::ToneMap},
    };
    for (size_t i = 0; i < ents_.size(); ++i) {
        const int e = static_cast<int>(i);
        Entity& en = ents_[i];
        en.classname = key(e, "classname");
        en.targetname = key(e, "targetname");
        en.parentname = key(e, "parentname");
        // "parent,attachment": the attachment is not used (no rotation or bones yet).
        for (uint32_t k = 0; k < en.parentname.n; ++k)
            if (en.parentname.p[k] == ',') { en.parentname.n = k; break; }
        tovec(key(e, "origin"), en.origin);
        en.spawnflags = static_cast<uint32_t>(keyi(e, "spawnflags", 0));
        for (const ClsName& c : kClasses)
            if (ieq(en.classname, c.name)) en.cls = c.cls;
        if (en.cls == Cls::Other && istarts(en.classname, "filter_")) en.cls = Cls::Filter;  // v0.66.0
        if (en.cls == Cls::LogicTimer) timers_.push_back(static_cast<int>(i));  // v0.63.3
        add_outputs(e);
    }
    stats_.outputs = static_cast<uint32_t>(outputs_.size());

    // Templates: entities named by a point_template wait for its ForceSpawn, unless the
    // template keeps them (spawnflag 1, "don't remove template entities"). [SDK]
    for (size_t i = 0; i < ents_.size(); ++i) {
        if (ents_[i].cls != Cls::PointTemplate || (ents_[i].spawnflags & 1)) continue;
        for (int t = 1; t <= 16; ++t) {
            char k[16];
            snprintf(k, sizeof k, "Template%02d", t);
            const Str name = key(static_cast<int>(i), k);
            if (name.empty()) continue;
            for (Entity& o : ents_)
                if (o.cls != Cls::PointTemplate && names_match(name, o.targetname) && o.spawned) {
                    o.spawned = false;
                    ++stats_.unspawned;
                }
        }
    }

    // Parents (first live entity of that name).
    for (size_t i = 0; i < ents_.size(); ++i) {
        Entity& en = ents_[i];
        if (en.parentname.empty()) continue;
        for (size_t j = 0; j < ents_.size(); ++j)
            if (j != i && names_match(en.parentname, ents_[j].targetname)) {
                en.parent = static_cast<int>(j);
                ents_[j].has_children = true;
                break;
            }
    }
    // Parents-first order (depth, guarding against loops).
    std::vector<int> depth(ents_.size(), 0);
    for (size_t i = 0; i < ents_.size(); ++i) {
        int d = 0;
        for (int q = ents_[i].parent; q >= 0 && d < 16; q = ents_[static_cast<size_t>(q)].parent) ++d;
        depth[i] = d;
    }
    for (size_t i = 0; i < ents_.size(); ++i) {
        if (ents_[i].parent >= 0) order_.push_back(static_cast<int>(i));
        if (depth[i] >= 16) offsets_loop_ = true;  // v0.63.3 a loop (or 16 deep): the order decides, do all
    }
    std::stable_sort(order_.begin(), order_.end(), [&](int a, int b) { return depth[static_cast<size_t>(a)] < depth[static_cast<size_t>(b)]; });

    // Brush models and prop instances.
    const uint32_t nm = v.header->brush_models.count;
    models_.assign(nm, ModelState());
    model_entity_.assign(nm, -1);
    model_stage_.assign(nm, 0);
    for (uint32_t m = 0; m < nm; ++m) {
        const uint32_t e = v.brush_models[m].entity;
        if (v.brush_models[m].flags & vmapfmt::BM_PROP)
            model_stage_[m] = static_cast<int>((v.brush_models[m].flags >> vmapfmt::BM_STAGE_SHIFT) & 0xFu);
        if (e < ents_.size()) {
            if (!model_stage_[m]) ents_[e].model = static_cast<int>(m);  // v0.62.8 a damaged door's hulls are extra
            model_entity_[m] = static_cast<int>(e);
            // [SDK] func_breakable breaks when its "health" runs out (0 = only by input).
        }
    }
    for (size_t e = 0; e < ents_.size(); ++e)
        if (ents_[e].cls == Cls::Breakable) ents_[e].health = keyf(static_cast<int>(e), "health", 0.f);
    const uint32_t np = v.header->prop_instances.count;
    pinst_ = v.prop_instances;
    pmodels_ = v.prop_models;
    vis_ = v;
    viewer_on_ = false;
    breakables_.clear();
    props_.assign(np, PropState());
    for (uint32_t i = 0; i < np; ++i)
        if (v.prop_instances[i].flags & vmapfmt::PROP_BREAK_PIECE) props_[i].visible = false;
    prop_shown_.assign((np + 31) / 32, 0u);  // v0.63.4
    prop_moved_.assign((np + 31) / 32, 0u);
    prop_glow_.assign((np + 31) / 32, 0u);
    prop_glows_ = 0;
    for (uint32_t i = 0; i < np; ++i) note_prop(i);
    for (uint32_t i = 0; i < np; ++i)
        if (v.prop_instances[i].entity != vmapfmt::kNone && v.prop_instances[i].entity < ents_.size() &&
            !(v.prop_instances[i].flags & vmapfmt::PROP_BREAK_PIECE))
            prop_index_.push_back(static_cast<int>(i));
    door_stages_.clear();
    for (uint32_t i = 0; i < np; ++i) {
        const vmapfmt::PropInstance& pi = v.prop_instances[i];
        const uint32_t st = vmapfmt::prop_stage(pi.flags);
        if (!st || pi.entity >= ents_.size()) continue;
        DoorStage d;
        d.door = static_cast<int>(pi.entity);
        d.inst = i;
        const uint32_t k = vmapfmt::prop_health(pi.flags);
        d.bullets = static_cast<float>(k & 31u) / 8.f;
        d.club = static_cast<float>((k >> 5) & 31u) / 8.f;
        d.blast = static_cast<float>((k >> 10) & 31u) / 8.f;
        for (uint32_t m = 0; m < nm; ++m)
            if (model_stage_[m] == static_cast<int>(st) && v.brush_models[m].entity == pi.entity) d.model = static_cast<int>(m);
        Entity& en = ents_[pi.entity];
        if (en.stage_count == 0) en.first_stage = static_cast<uint32_t>(door_stages_.size());
        ++en.stage_count;
        door_stages_.push_back(d);
    }
    // v11: break pieces, hidden until their prop breaks.
    pieces_.clear();
    bodies_.clear();
    for (uint32_t i = 0; i < v.header->prop_breaks.count; ++i) {
        const vmapfmt::PropBreak& b = v.prop_breaks[i];
        BreakPiece pc;
        pc.inst = b.piece;
        pc.parent = b.parent;
        pc.fade_time = b.fade_time;
        pc.burst = b.burst;
        pc.elasticity = b.elasticity;
        pc.friction = b.friction;
        pc.motion_disabled = (b.flags & vmapfmt::BREAK_MOTION_DISABLED) != 0;
        pc.fuel = b.flags & vmapfmt::BREAK_FUEL_BASE ? 1 : b.flags & vmapfmt::BREAK_FUEL_PIECE ? 2 : 0;
        pc.sound = b.break_sound;
        const vmapfmt::PropModel& pm = v.prop_models[v.prop_instances[b.piece].model];
        for (int a = 0; a < 3; ++a) {
            pc.cm[a] = (pm.bounds_min[a] + pm.bounds_max[a]) * 0.5f;
            pc.ext[a] = fmaxf(0.25f, (pm.bounds_max[a] - pm.bounds_min[a]) * 0.5f);
        }
        // A solid box of the piece's size, unit mass: I = (b^2 + c^2) / 3 for half extents. [Ours]
        const float x2 = pc.ext[0] * pc.ext[0], y2 = pc.ext[1] * pc.ext[1], z2 = pc.ext[2] * pc.ext[2];
        pc.inv_i[0] = 3.f / (y2 + z2);
        pc.inv_i[1] = 3.f / (x2 + z2);
        pc.inv_i[2] = 3.f / (x2 + y2);
        pieces_.push_back(pc);
    }
    std::stable_sort(prop_index_.begin(), prop_index_.end(),
                     [&](int a, int b) { return v.prop_instances[a].entity < v.prop_instances[b].entity; });
    for (size_t k = 0; k < prop_index_.size(); ++k) {
        Entity& en = ents_[v.prop_instances[prop_index_[k]].entity];
        if (en.prop_count == 0) en.first_prop = static_cast<uint32_t>(k);
        ++en.prop_count;
        if (v.prop_instances[prop_index_[k]].flags & vmapfmt::PROP_START_DISABLED) en.visible = false;
        if (const uint32_t hp = vmapfmt::prop_health(v.prop_instances[prop_index_[k]].flags)) {
            if (en.health <= 0) breakables_.push_back(static_cast<int>(v.prop_instances[prop_index_[k]].entity));
            en.health = en.max_health = static_cast<float>(hp);
        }
    }
    // v0.65.0 the brushes that break ([SDK] CBreakable::Spawn: no "health", or spawnflag 1, "only
    // break on trigger", takes no damage). Before, only bullets hurt them.
    for (size_t e = 0; e < ents_.size(); ++e) {
        Entity& en = ents_[e];
        if (en.cls != Cls::Breakable) continue;
        if (en.spawnflags & 1) en.health = 0;
        en.max_health = en.health;
        if (en.health > 0 && en.model >= 0 && !en.prop_count) breakables_.push_back(static_cast<int>(e));
    }
    for (size_t e = 0; e < ents_.size(); ++e) set_only(static_cast<int>(e));  // v1.0.6

    // Class set-up.
    for (size_t i = 0; i < ents_.size(); ++i) {
        const int e = static_cast<int>(i);
        Entity& en = ents_[i];
        en.enabled = keyi(e, "StartDisabled", 0) == 0;
        if (istarts(en.classname, "script_")) set_up_box(e);  // v0.66.0
        switch (en.cls) {
            case Cls::LogicTimer:
                en.t_lo = keyf(e, "LowerRandomBound", 0);
                en.t_hi = keyf(e, "UpperRandomBound", 0);
                en.wait = keyf(e, "RefireTime", 0);
                break;
            case Cls::NavBlocker:
                // v0.67.0 [Bin] CFuncNavBlocker::Spawn (0x1048c840), CScriptNavBlocker's (0x1048c930): open until BlockNav.
                // (The SDK's shuts at the start unless "StartDisabled"; this game's has no such key. 331 of them in 43
                // maps were shut from the start: nobody could walk into C1M1's lift.)
                en.enabled = false;
                en.visible = en.solid = false;
                nav_blocks_changed_ = true;
                break;
            case Cls::LogicCompare:  // [SDK] logicentities.cpp
                en.value = keyf(e, "InitialValue", 0);
                en.minv = keyf(e, "CompareValue", 0);
                break;
            case Cls::LogicBranch:
                en.value = keyi(e, "InitialValue", 0) ? 1.f : 0.f;
                break;
            case Cls::MathCounter:
                en.minv = keyf(e, "min", 0);
                en.maxv = keyf(e, "max", 0);
                en.value = keyf(e, "startvalue", 0);
                break;
            case Cls::TriggerFinale:
                // Used to start (radio finales); a scavenge finale (type 4) is started by the map.
                if (keyi(e, "type", 0) != 4) usables_.push_back(e);
                break;
            case Cls::Cabinet:
                usables_.push_back(e);
                break;
            case Cls::Shake:
                en.maxv = keyf(e, "amplitude", 0);
                en.speed = keyf(e, "frequency", 0);
                break;
            case Cls::Button: {
                // v0.66.0 [SDK] CBaseButton::Spawn, the same in the game ([Bin] server.dll 0x1008ae70).
                en.speed = keyf(e, "speed", 0);
                if (en.speed == 0) en.speed = 40;
                en.wait = keyf(e, "wait", 0);
                if (en.wait == 0) en.wait = 1;
                float lip = keyf(e, "lip", 0), ang[3] = {0, 0, 0}, dir[3];
                if (lip == 0) lip = 4;
                tovec(key(e, "movedir"), ang);
                angle_forward(ang, dir);
                en.travel = -lip;
                if (en.model >= 0)
                    for (int a = 0; a < 3; ++a) en.travel += fabsf(dir[a]) * (bm_[en.model].bounds_max[a] - bm_[en.model].bounds_min[a] - 2.f);
                if (en.model < 0 || fabsf(en.travel) < 1.f || (en.spawnflags & 1)) en.travel = 0;  // 1: does not move
                for (int a = 0; a < 3; ++a) en.pos2[a] = dir[a] * en.travel;
                en.travel = fabsf(en.travel);
                if (en.travel > 0) movers_.push_back(e);
                en.locked = (en.spawnflags & 2048) != 0;          // SF_BUTTON_LOCKED
                if (en.spawnflags & 1024) usables_.push_back(e);  // SF_BUTTON_USE_ACTIVATES
                // Shots, blows and blasts are for one that says so (damage(), hit_button).
                if ((en.spawnflags & 512) || keyi(e, "health", 0) || has_output(e, "OnDamaged")) breakables_.push_back(e);
                small_.push_back(e);  // it comes out again
                break;
            }
            case Cls::MoveLinear: {
                float ang[3] = {0, 0, 0}, dir[3];
                tovec(key(e, "movedir"), ang);
                angle_forward(ang, dir);
                const float dist = keyf(e, "movedistance", 100), startpos = keyf(e, "startposition", 0);
                // [SDK] position 1 = origin - dir * distance * startposition; 2 = 1 + dir * distance.
                for (int a = 0; a < 3; ++a) {
                    en.pos1[a] = -dir[a] * dist * startpos;
                    en.pos2[a] = en.pos1[a] + dir[a] * dist;
                }
                en.frac = en.target_frac = startpos;
                en.travel = dist;
                en.speed = keyf(e, "speed", 100);
                en.solid = !(en.spawnflags & 8);  // [SDK] SF_MOVELINEAR_NOTSOLID
                movers_.push_back(e);
                break;
            }
            case Cls::Door: {
                float ang[3] = {0, 0, 0}, dir[3];
                tovec(key(e, "movedir"), ang);
                angle_forward(ang, dir);
                float size[3] = {0, 0, 0};
                if (en.model >= 0)
                    for (int a = 0; a < 3; ++a) size[a] = bm_[en.model].bounds_max[a] - bm_[en.model].bounds_min[a];
                // [SDK] travel = the model's extent along the direction, minus lip.
                en.travel = fabsf(dir[0]) * size[0] + fabsf(dir[1]) * size[1] + fabsf(dir[2]) * size[2] - keyf(e, "lip", 0);
                for (int a = 0; a < 3; ++a) en.pos2[a] = dir[a] * en.travel;
                if (en.spawnflags & 1)  // [SDK] starts open: drawn at position 2, which becomes "closed"
                    for (int a = 0; a < 3; ++a) { en.pos1[a] = en.pos2[a]; en.pos2[a] = 0; }
                en.speed = keyf(e, "speed", 100);
                en.wait = keyf(e, "wait", 4);
                en.force_closed = keyi(e, "forceclosed", 0) != 0;  // [SDK] m_bForceClosed
                en.locked = (en.spawnflags & 2048) != 0;
                // v0.51.6 [SDK] CBaseDoor's "spawnpos" (m_eSpawnPosition): 1 spawns the door at
                // its open position, open (TS_AT_TOP), so a Close input closes it. [Data] C1M4's
                // elevator doors (door_elevator_top, door_elevator_inside) start open this way;
                // without it they stayed shut and the elevator could not be entered.
                if (keyi(e, "spawnpos", 0) == 1) {
                    en.frac = en.target_frac = 1.f;
                    for (int a = 0; a < 3; ++a) en.pos[a] = en.pos2[a];
                }
                if (en.spawnflags & 256) usables_.push_back(e);  // [SDK] SF_DOOR_PUSE
                movers_.push_back(e);
                break;
            }
            case Cls::Elevator: {
                float t[3] = {0, 0, 0}, b[3] = {0, 0, 0};
                const int nt = tovec(key(e, "top"), t), nb = tovec(key(e, "bottom"), b);
                en.has_top = nt >= 1;
                en.has_bottom = nb >= 1;
                en.top_z = nt >= 3 ? t[2] : t[0];
                en.bottom_z = nb >= 3 ? b[2] : b[0];
                en.speed = keyf(e, "speed", 100);
                en.accel = keyf(e, "acceleration", 0);
                if (en.accel <= 0) en.accel = en.speed;  // [Bin] 0x100e4840
                movers_.push_back(e);
                break;
            }
            case Cls::Brush: {
                const int solidity = keyi(e, "Solidity", 0);  // 0 toggle, 1 never, 2 always [SDK]
                en.visible = en.enabled;
                en.solid = solidity == 2 ? true : solidity == 1 ? false : en.enabled;
                break;
            }
            case Cls::WallToggle:
                en.enabled = !(en.spawnflags & 1);  // [SDK] starts invisible
                en.visible = en.solid = en.enabled;
                break;
            case Cls::Illusionary: en.solid = false; break;
            case Cls::AreaPortalWindow:
                // [SDK] CFuncAreaPortalWindow's key fields (no model of its own: it draws its target's).
                en.fade_start = keyf(e, "FadeStartDist", 0);
                en.fade_end = keyf(e, "FadeDist", 0);
                en.fade_limit = keyf(e, "TranslucencyLimit", 0);
                en.solid = false;
                break;
            case Cls::ParticleSystem: en.enabled = false; break;  // active once started
            case Cls::AmbientGeneric:
                en.enabled = false;  // playing
                en.value = keyf(e, "health", 10) / 10.f;  // [SDK] volume 0..10
                break;
            case Cls::TriggerOnce:
            case Cls::TriggerMultiple:
            case Cls::TriggerHurt:
            case Cls::TriggerPush: {
                en.visible = en.solid = false;
                en.wait = en.cls == Cls::TriggerOnce ? -1.f : keyf(e, "wait", 0.2f);
                if (en.cls == Cls::TriggerMultiple && en.wait <= 0) en.wait = 0.2f;  // [SDK]
                if (ieq(en.classname, "trigger_active_weapon_detect")) en.detect = key(e, "weaponclassname");
                en.damage = keyf(e, "damage", 10);
                en.damage_first = en.damage;
                en.damage_cap = keyf(e, "damagecap", 20);
                en.doubles = keyi(e, "damagemodel", 0) == 1;
                en.damage_type = static_cast<uint32_t>(keyi(e, "damagetype", 0));
                float ang[3] = {0, 0, 0};
                tovec(key(e, "pushdir"), ang);
                angle_forward(ang, en.push);
                float sp = keyf(e, "speed", 0);
                if (en.cls == Cls::TriggerPush && sp == 0) sp = 100.f;  // v0.66.0 [SDK] CTriggerPush::Spawn
                for (float& c : en.push) c *= sp;
                if (en.model >= 0 || en.box >= 0) triggers_.push_back(e);
                break;
            }
            case Cls::ChangeLevel: {
                en.visible = en.solid = false;
                // v0.66.0 [Bin] CChangeLevel::Spawn (server.dll 0x10256e40): one that names no map, this
                // very map or no landmark, or has spawnflag 2, removes itself. Those are what the
                // editors left in the start saferooms.
                const Str to = key(e, "map"), mark = key(e, "landmark");
                if (!to.n || !mark.n || ieq(to, map_name_.c_str()) || (en.spawnflags & 2)) {
                    say("info_changelevel %d to \"%.*s\": removed at the start", e, static_cast<int>(to.n), to.n ? to.p : "");
                    en.killed = true;
                    break;
                }
                if (en.model >= 0) changelevels_.push_back(e);
                break;
            }
            case Cls::NavRegion:  // v0.66.0 [Bin] applied as it comes into the world (0x102e8c20), whatever its name
                en.visible = en.solid = false;
                // v0.67.0 one that a point_template keeps is not there yet: those of Scavenge and Survival marked
                // battlefields and saferooms in about 30 maps of the campaign.
                if (en.spawned) nav_regions_.push_back(e);
                break;
            case Cls::ZombieBorder:
                borders_.push_back(e);
                borders_changed_ = true;
                break;
            case Cls::Train: {
                Ride r;
                r.entity = e;
                const float most = keyf(e, "startspeed", 0);  // [Bin] 0x101f60a0
                r.run.max_speed = most != 0 ? most : track::kDefaultSpeed;
                r.run.height = keyf(e, "height", 0);
                r.run.velocity_type = keyi(e, "velocitytype", 0);
                r.run.manual = keyi(e, "ManualSpeedChanges", 0) != 0;
                r.run.accel = keyf(e, "ManualAccelSpeed", 0);
                r.run.decel = keyf(e, "ManualDecelSpeed", 0);
                r.run.flags = en.spawnflags;
                en.solid = !(en.spawnflags & track::kPassable);
                rides_.push_back(r);
                break;
            }
            case Cls::Rotating: {
                Turn t;
                t.entity = e;
                const float most = fabsf(keyf(e, "maxspeed", 0));
                t.run.most = most != 0 ? most : spin::kDefaultSpeed;
                const float f = keyf(e, "fanfriction", 0) / 100.f;
                t.run.friction = f != 0 ? f : 1.f;
                t.run.ramps = (en.spawnflags & spin::kRamps) != 0;
                if (en.spawnflags & spin::kStartsOn) t.starts_at = spin::kStartDelay;
                t.hurts = keyf(e, "dmg", 0);
                const float way = en.spawnflags & spin::kBackwards ? -1.f : 1.f;
                const float axis[3] = {en.spawnflags & spin::kAboutX ? way : 0.f, en.spawnflags & spin::kAboutY ? way : 0.f,
                                       en.spawnflags & (spin::kAboutX | spin::kAboutY) ? 0.f : way};
                turned_axis(key(e, "angles"), axis, en.axis);
                en.solid = !(en.spawnflags & spin::kNotSolid);
                turns_.push_back(t);
                break;
            }
            case Cls::CarAlarm: cars_.push_back(e); break;
            case Cls::CarGlass:
            case Cls::PropDynamic:
                if (!en.enabled) en.visible = false;
                // [SDK] SOLID_NONE = 0; v0.62.8 SF_DYNAMICPROP_DISABLE_COLLISION = 256: not solid
                // until EnableCollision (c1m3's vending machines, hidden across both hallways).
                en.solid = keyi(e, "solid", 6) != 0 && !(en.spawnflags & 256);
                en.render_none = keyi(e, "rendermode", 0) == 10;  // [SDK] kRenderNone
                break;
            case Cls::PropDoor:
            case Cls::DoorRotating: {
                // [SDK] prop_door_rotating: open = closed angles +/- distance about the hinge
                // (the model's origin; "axis" gives another axis when its two points differ).
                // func_door_rotating: about its origin, z unless spawnflags 64 (x) / 128 (y).
                en.distance = keyf(e, "distance", 90);
                en.speed = keyf(e, "speed", 100);
                en.force_closed = keyi(e, "forceclosed", 0) != 0;  // [SDK] m_bForceClosed
                en.locked = (en.spawnflags & 2048) != 0;  // [SDK] SF_DOOR_LOCKED
                if (en.cls == Cls::PropDoor) {
                    en.unbreakable = (en.spawnflags & 524288) != 0;  // v0.62.8 [Bin]
                    en.opendir = keyi(e, "opendir", 0);   // 0 both ways, 1 forward only, 2 backward only
                    en.return_delay = keyf(e, "returndelay", -1);
                    // [SDK] CPropDoorRotating::Spawn: the hinge axis is always z (the "axis" key
                    // is overwritten); open forward = closed yaw - distance, open back = closed
                    // yaw + distance, swapped when the hinge is on the door's left (the 2D box
                    // corner farthest from the origin lies along the door's right vector).
                    // Here, a positive angle turns counter-clockwise about z (= yaw up), so
                    // "forward" is stored as the sign of en.distance.
                    en.distance = fabsf(en.distance) > 0 ? fabsf(en.distance) : 90.f;
                    float closed[3] = {0, 0, 0};
                    {
                        const Str as = key(e, "angles");
                        char buf[64];
                        const uint32_t n = as.n < 63 ? as.n : 63;
                        memcpy(buf, as.p ? as.p : "", n);
                        buf[n] = 0;
                        sscanf(buf, "%f %f %f", &closed[0], &closed[1], &closed[2]);
                    }
                    bool hinge_left = false;
                    if (en.model >= 0) {
                        const float* lo = bm_[en.model].bounds_min;
                        const float* hi = bm_[en.model].bounds_max;
                        const float l[2] = {lo[0] - en.origin[0], lo[1] - en.origin[1]};
                        const float h[2] = {hi[0] - en.origin[0], hi[1] - en.origin[1]};
                        const float* p = (l[0] * l[0] + l[1] * l[1] > h[0] * h[0] + h[1] * h[1]) ? l : h;
                        // Right vector of (pitch, yaw, roll) projected to 2D: (sin yaw, -cos yaw)
                        // for an upright door (roll 0) [SDK AngleVectors].
                        const float y = closed[1] * 3.14159265f / 180.f;
                        hinge_left = p[0] * sinf(y) - p[1] * cosf(y) > 0;
                    }
                    if (!hinge_left) en.distance = -en.distance;
                    const int sp = keyi(e, "spawnpos", 0);  // 1 open forward, 2 open back, 3 ajar
                    if (sp == 1) en.angle = en.distance;
                    else if (sp == 2) en.angle = -en.distance;
                    else if (sp == 3) {
                        float aj[3] = {0, 0, 0};
                        const Str as = key(e, "ajarangles");
                        char buf[64];
                        const uint32_t n = as.n < 63 ? as.n : 63;
                        memcpy(buf, as.p ? as.p : "", n);
                        buf[n] = 0;
                        sscanf(buf, "%f %f %f", &aj[0], &aj[1], &aj[2]);
                        en.angle = remainderf(aj[1] - closed[1], 360.f);
                    }
                    en.target_angle = en.angle;
                    if (!(en.spawnflags & 32768)) usables_.push_back(e);  // [SDK] SF_DOOR_IGNORE_USE
                    {   // v0.66.0 [Bin] client.dll 0x1008e940, 0x1008e9c0: of the prop doors only a saferoom's is
                        // outlined, and not one whose model can take its bar off (ACT_DOOR_ANIMTOUNLOCK).
                        // [Data] those are checkpoint_door_01, checkpoint_door_-01, checkpoint_door_lighthouse01.
                        const Str m = key(e, "model");
                        en.plain = !ieq(en.classname, "prop_door_rotating_checkpoint") || (m.n > 6 && strncasecmp(m.p + m.n - 6, "01.mdl", 6) == 0);
                    }
                } else {
                    const float axis[3] = {en.spawnflags & 64 ? 1.f : 0.f, (en.spawnflags & 192) == 128 ? 1.f : 0.f, en.spawnflags & 192 ? 0.f : 1.f};
                    turned_axis(key(e, "angles"), axis, en.axis);  // v0.66.0
                    if (en.spawnflags & 2) en.distance = -en.distance;  // [SDK] reverse direction
                    en.opendir = (en.spawnflags & 16) ? 1 : 0;           // [SDK] one-way
                    en.wait = keyf(e, "wait", -1);
                    // [SDK] CRotDoor::Spawn: it stands open at the start. [Data] c3m3's drawbridge, which a lever lets
                    // down, a refrigerator in c8m1, gates in c1m3 and c1m4 (v0.66.4: "spawnpos" was not read here).
                    if ((en.spawnflags & 1) || keyi(e, "spawnpos", 0) == 1) en.angle = en.target_angle = en.distance;
                    if (en.spawnflags & 256) usables_.push_back(e);  // [SDK] SF_DOOR_PUSE
                }
                movers_.push_back(e);
                break;
            }
            default: set_up_small(e); break;  // v0.66.0
        }
        // v0.62.9 [SDK] SF_PHYSPROP_DEBRIS (4): COLLISION_GROUP_DEBRIS, which never stops a player
        // (No Mercy's cinder blocks).
        if (istarts(en.classname, "prop_physics") && (en.spawnflags & 4)) en.solid = false;
    }
    // Filters.
    for (size_t i = 0; i < ents_.size(); ++i) {
        const Str df = key(static_cast<int>(i), "damagefilter");
        for (size_t j = 0; !df.empty() && j < ents_.size(); ++j)
            if (names_match(df, ents_[j].targetname)) { ents_[i].damage_filter = static_cast<int>(j); break; }
        // v0.66.0 [SDK] what a button lights up while somebody could press it.
        if (ents_[i].cls == Cls::Button || ents_[i].cls == Cls::ButtonTimed) {
            const Str g = key(static_cast<int>(i), "glow");
            for (size_t j = 0; !g.empty() && j < ents_.size(); ++j)
                if (names_match(g, ents_[j].targetname)) { ents_[i].lights = static_cast<int>(j); break; }
        }
        const Str f = key(static_cast<int>(i), "filtername");
        if (f.empty()) continue;
        for (size_t j = 0; j < ents_.size(); ++j)
            if (names_match(f, ents_[j].targetname)) { ents_[i].filter = static_cast<int>(j); break; }
    }
    glowers_.clear();
    for (size_t i = 0; i < ents_.size(); ++i) {
        Entity& en = ents_[i];
        if (ieq(en.classname, "weapon_scavenge_item_spawn")) en.glow_type = keyi(static_cast<int>(i), "glowstate", 0);  // v0.66.0 its can's
        if (!en.prop_count || istarts(en.classname, "weapon_")) continue;
        en.glow_type = keyi(static_cast<int>(i), "glowstate", 0);
        en.glow_range = keyf(static_cast<int>(i), "glowrange", 0);
        en.glow_min = keyf(static_cast<int>(i), "glowrangemin", 0);  // v0.66.0
        float rgb[3] = {0, 0, 0};
        if (tovec(key(static_cast<int>(i), "glowcolor"), rgb) == 3)
            en.glow_rgb = static_cast<uint32_t>(rgb[0]) | static_cast<uint32_t>(rgb[1]) << 8 | static_cast<uint32_t>(rgb[2]) << 16;
        en.glow = en.glow_type == 3;
        // One with a range is looked at every tick too: StartGlowing may make it a constant glow.
        if (en.glow_type == 1 || en.glow_type == 2 || en.glow_range > 0 || en.glow_min > 0) glowers_.push_back(static_cast<int>(i));
    }
    for (const Output& o : outputs_)  // v0.65.0
        if (ieq(o.input, "DisableLedgeHang") && ieq(o.target, "!activator") && (ents_[static_cast<size_t>(o.owner)].model >= 0 || ents_[static_cast<size_t>(o.owner)].box >= 0)) no_ledges_.push_back(o.owner);
    set_up_rides();
    set_up_rests();
    settle_props();
    update_world_offsets();
    say("entities: %u (%u outputs, %u in templates), %u brush models, %u prop instances owned, %u triggers, %u movers, %u usable",
        stats_.entities, stats_.outputs, stats_.unspawned, nm, static_cast<unsigned>(prop_index_.size()),
        static_cast<unsigned>(triggers_.size()), static_cast<unsigned>(movers_.size()), static_cast<unsigned>(usables_.size()));
    return true;
}

// ---- I/O ------------------------------------------------------------------------------

void System::match(const Str& target, int activator, int caller, std::vector<int>& out) const {
    out.clear();
    if (target.empty()) return;
    if (target.p[0] == '!') {
        int e = kWorld;
        if (ieq(target, "!activator")) e = activator;
        else if (ieq(target, "!caller") || ieq(target, "!self")) e = caller;
        else if (ieq(target, "!player")) e = kPlayer;
        if (e >= 0 || e == kPlayer || is_mate(e) || is_infected(e)) out.push_back(e);
        return;
    }
    for (size_t i = 0; i < ents_.size(); ++i) {
        const Entity& en = ents_[i];
        if (en.spawned && !en.killed && names_match(target, en.targetname)) out.push_back(static_cast<int>(i));
    }
    if (!out.empty()) return;
    // [SDK] no entity of that name: the target is tried as a classname.
    for (size_t i = 0; i < ents_.size(); ++i) {
        const Entity& en = ents_[i];
        if (en.spawned && !en.killed && names_match(target, en.classname)) out.push_back(static_cast<int>(i));
    }
}

void System::fire(int e, const char* output, int activator, const char* value) {
    if (follower_) return;  // v0.61.0 a client: the host's outputs come as its records
    for (Output& o : outputs_) {
        if (o.owner != e || o.times == 0 || !ieq(o.name, output)) continue;
        if (o.times > 0) --o.times;
        Event ev;
        ev.time = time_ + o.delay;
        ev.seq = seq_++;
        ev.target = o.target;
        ev.input = o.input;
        // [SDK] an output with no parameter of its own passes its value.
        ev.param = o.param.empty() && value ? std::string(value) : str(o.param);
        ev.activator = activator;
        ev.caller = e;
        queue_.push_back(ev);
    }
}

void System::post(const char* target, const char* input, const char* param, float delay, int caller) {
    if (follower_) return;  // v0.61.0
    Event ev;
    ev.time = time_ + delay;
    ev.seq = seq_++;
    ev.target = own(target);
    ev.input = own(input);
    ev.param = param ? param : "";
    ev.activator = kWorld;
    ev.caller = caller >= 0 && static_cast<size_t>(caller) < ents_.size() ? caller : kWorld;
    queue_.push_back(ev);
}

void System::ignored(int e, const Str& in) {
    ++stats_.inputs_ignored;
    std::string what = (e == kPlayer ? std::string("player") : str(ents_[static_cast<size_t>(e)].classname)) + "." + str(in);
    for (Count& c : ignored_)
        if (c.what == what) { ++c.n; return; }
    ignored_.push_back({what, 1});
}

void System::log_ignored() const {
    for (const Count& c : ignored_) say("entities: not acted on: %s x%u", c.what.c_str(), c.n);
}

void System::add_output(int e, const char* spec) {
    // [SDK] AddOutput "OnSomething target:input:param:delay:times", or "key value".
    const char* sp = strchr(spec, ' ');
    if (!sp) return;
    const std::string name(spec, static_cast<size_t>(sp - spec));
    std::string rest(sp + 1);
    if (rest.find(':') == std::string::npos) {
        ignored(e, own("AddOutput(key)"));
        return;
    }
    std::string f[5];
    size_t fi = 0, start = 0;
    for (size_t c = 0; c <= rest.size() && fi < 5; ++c)
        if (c == rest.size() || (rest[c] == ':' && fi < 4)) {
            f[fi++] = rest.substr(start, c - start);
            start = c + 1;
        }
    Output o;
    o.name = own(name);
    o.target = own(f[0]);
    o.input = own(f[1]);
    o.param = own(f[2]);
    o.delay = static_cast<float>(atof(f[3].c_str()));
    o.times = f[4].empty() ? -1 : atoi(f[4].c_str());
    o.owner = e;
    outputs_.push_back(o);
}

bool System::has_output(int e, const char* name) const {
    for (const Output& o : outputs_)
        if (o.owner == e && ieq(o.name, name)) return true;
    return false;
}

void System::start_finale(int e, int activator) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.finale_started) return;
    en.finale_started = true;
    escaping_ = false;
    fire(e, "FinaleStart", activator);
    director_cmds_.push_back({DirectorCommand::FinaleStart, keyi(e, "IsSacrificeFinale", 0) ? "sacrifice" : "", keyi(e, "type", 0)});
}

void System::use_finale(int e, int activator) {
    // [SDK, from memory] CFinaleTrigger: a finale with FirstUseStart outputs needs a first use
    // (then FirstUseDelay) and a second; the use that starts it fires UseStart, and the finale
    // begins UseDelay seconds later.
    Entity& en = ents_[static_cast<size_t>(e)];
    if (!en.enabled || en.finale_started || time_ < en.next_time) return;
    ++en.uses;
    if (en.uses == 1 && has_output(e, "FirstUseStart")) {
        fire(e, "FirstUseStart", activator);
        en.next_time = time_ + keyf(e, "FirstUseDelay", 0);
        return;
    }
    fire(e, "UseStart", activator);
    en.next_time = 1e30f;
    Event ev;
    ev.time = time_ + keyf(e, "UseDelay", 0);
    ev.seq = seq_++;
    ev.only = e;
    ev.input = own("_finale");
    ev.activator = activator;
    ev.caller = e;
    queue_.push_back(ev);
}

void System::fire_director(const char* output, const char* value) {
    for (size_t i = 0; i < ents_.size(); ++i)
        if (ents_[i].cls == Cls::InfoDirector && ents_[i].spawned && !ents_[i].killed) fire(static_cast<int>(i), output, kWorld, value);
}
void System::fire_gamemode(const char* output) {
    for (size_t i = 0; i < ents_.size(); ++i)
        if (ieq(ents_[i].classname, "info_gamemode") && ents_[i].spawned && !ents_[i].killed) fire(static_cast<int>(i), output, kWorld);
}

void System::fire_finale(const char* output) {
    for (size_t i = 0; i < ents_.size(); ++i)
        if (ents_[i].cls == Cls::TriggerFinale && ents_[i].finale_started) fire(static_cast<int>(i), output, kWorld);
}

void System::start_move(int e, float to) {
    Entity& en = ents_[static_cast<size_t>(e)];
    en.target_frac = to < 0 ? 0 : to > 1 ? 1 : to;
    record(e, "_move", std::to_string(en.target_frac));  // v0.61.0
    en.moving = en.target_frac != en.frac;
    if (!en.moving) return;
    move_sound(e, true);
    if (en.cls == Cls::Door) fire(e, en.target_frac > en.frac ? "OnOpen" : "OnClose", kWorld);
}

bool System::input(int e, const Str& in, const char* param, int activator, int caller) {
    changed(e);  // v0.63.3 an input may change what it is, where, or whether it is drawn or solid
    Entity& en = ents_[static_cast<size_t>(e)];
    // Inputs every entity has. [SDK]
    if (ieq(in, "SpeakResponseConcept")) {  // v0.43: the response system (game/talker.h)
        talk_cmds_.push_back({e, param ? param : "", activator});
        return true;
    }
    // v0.52 [SDK] script inputs, run in the entity's script scope (game/vscript.h). The
    // director keeps its own versions of its scripts until the VM runs them (below).
    if (en.cls != Cls::InfoDirector && (ieq(in, "RunScriptCode") || ieq(in, "RunScriptFile") || ieq(in, "CallScriptFunction"))) {
        ScriptCommand s;
        s.kind = ieq(in, "RunScriptCode") ? ScriptCommand::Code : ieq(in, "RunScriptFile") ? ScriptCommand::File : ScriptCommand::Call;
        s.entity = e;
        s.param = param ? param : "";
        s.activator = activator;
        script_cmds_.push_back(s);
        return true;
    }
    if (ieq(in, "SetDamageFilter")) {  // v0.62.8 [SDK] CBaseEntity: none with no name
        en.damage_filter = -1;
        for (size_t j = 0; param && *param && j < ents_.size(); ++j)
            if (ieq(ents_[j].targetname, param)) { en.damage_filter = static_cast<int>(j); break; }
        return true;
    }
    // v0.62.8 [SDK] a physics prop let go: it falls.
    if ((ieq(in, "DisableMotion") || ieq(in, "Sleep")) && physics_class(en.classname.p, en.classname.n)) {  // v1.1.0
        if (ieq(in, "DisableMotion")) en.spawnflags |= 8u;
        if (physics) physics->input(e, ieq(in, "Sleep") ? Physics::What::Sleep : Physics::What::DisableMotion);
        return true;
    }
    if ((ieq(in, "EnableMotion") || ieq(in, "Wake")) && physics_class(en.classname.p, en.classname.n)) {
        if (ieq(in, "EnableMotion")) en.spawnflags &= ~8u;
        if (physics) {  // v1.1.0
            physics->input(e, ieq(in, "Wake") ? Physics::What::Wake : Physics::What::EnableMotion);
            return true;
        }
        if (!(en.spawnflags & 8u) && key(e, "_settled").empty() && settle_prop(e)) update_world_offsets();
        return true;
    }
    // v1.1.0 [SDK] CRopeKeyframe::InputBreak: it lets go here, and so does every rope that ends here (the ropes ask rope_cut).
    if (ieq(in, "Break") && (ieq(en.classname, "keyframe_rope") || ieq(en.classname, "move_rope"))) {
        en.cut = true;
        return true;
    }
    // v0.56.1 [SDK] a weapon spawn's SpawnItem: [Ours] its item is there from the spawn on
    // (the pickups), so nothing more to do.
    if (ieq(in, "SpawnItem") && istarts(en.classname, "weapon_")) return true;
    // v0.66.0 [Bin] weapon_scavenge_item_spawn: whether the can it made glows ([Data] The Passing's finale).
    if (ieq(en.classname, "weapon_scavenge_item_spawn") && (ieq(in, "TurnGlowsOn") || ieq(in, "TurnGlowsOff"))) {
        en.glow_type = ieq(in, "TurnGlowsOn") ? 3 : 0;
        return true;
    }
    // v0.67.0 [Bin] CScavengeProgressDisplay: the counter of the cans. (Its SetTotalItems does nothing in a mode based on
    // scavenge, whose rules set the goal; that mode's rules are not here yet.)
    if (ieq(en.classname, "game_scavenge_progress_display") &&
        (ieq(in, "TurnOn") || ieq(in, "TurnOff") || ieq(in, "SetTotalItems"))) {
        if (ieq(in, "SetTotalItems")) {
            scavenge_.goal = param ? atoi(param) : 0;
        } else {
            scavenge_.on = ieq(in, "TurnOn");
            if (scavenge_.goal <= 0) scavenge_.goal = keyi(e, "max", 0);
        }
        note_scavenge(e);
        return true;
    }
    // v0.57.1 [SDK] info_l4d1_survivor_spawn: its character comes into the world (the app).
    if (ieq(in, "SpawnSurvivor") && ieq(en.classname, "info_l4d1_survivor_spawn")) {
        SurvivorCommand sc;
        sc.input = "SpawnSurvivor";
        sc.entity = e;
        survivor_cmds_.push_back(sc);
        return true;
    }
    // v0.66.4 [SDK] CBaseEntity: its render colour. [Data] the maps draw lots for the paint of the cars in the streets.
    if (ieq(in, "Color") && (en.prop_count || en.stage_count)) {
        en.paint = paint_of(param ? param : "");
        return true;
    }
    if (ieq(in, "Kill") || ieq(in, "KillHierarchy")) {
        removed(e);
        return true;
    }
    if (istarts(in, "FireUser") && in.n == 9) {
        char out[8] = "OnUser0";
        out[6] = in.p[8];
        fire(e, out, activator);
        return true;
    }
    if (ieq(in, "AddOutput")) {
        add_output(e, param);
        return true;
    }
    // v0.52 [SDK] env_fade's Fade input: the app fades the screen (game/screen_fade.h).
    if (ieq(in, "Fade") && ieq(en.classname, "env_fade")) {
        ViewCommand v;
        v.kind = ViewCommand::Fade;
        v.entity = e;
        view_cmds_.push_back(v);
        // v0.66.0 [SDK] CEnvFade::InputFade: with it, a cut to black calls the fade that ends it
        // ([Data] c7m1's intro, and thirteen escapes).
        fire(e, "OnBeginFade", activator);
        return true;
    }
    // v0.60.0 the escape's presentation, for the app: [SDK]-named inputs of
    // point_viewcontrol_multiplayer (Enable / Disable), func_timescale (Start / Stop / Reset)
    // and [Bin] env_outtro_stats (server.dll COuttroStats: InputRollStatsCrawl,
    // InputRollCredits) / env_credits (CEnvCredits InputRollCredits).
    {
        ViewCommand v;
        v.entity = e;
        bool got = false;
        if (ieq(en.classname, "point_viewcontrol_multiplayer") && (ieq(in, "Enable") || ieq(in, "Disable"))) {
            v.kind = ieq(in, "Enable") ? ViewCommand::CameraEnable : ViewCommand::CameraDisable;
            got = true;
        } else if (ieq(en.classname, "func_timescale") && (ieq(in, "Start") || ieq(in, "Stop") || ieq(in, "Reset"))) {
            v.kind = ViewCommand::TimeScale;
            v.param = ieq(in, "Start") ? "start" : ieq(in, "Stop") ? "stop" : "reset";
            got = true;
        } else if (ieq(en.classname, "env_outtro_stats") && ieq(in, "RollStatsCrawl")) {
            v.kind = ViewCommand::StatsCrawl;
            got = true;
        } else if ((ieq(en.classname, "env_outtro_stats") || ieq(en.classname, "env_credits")) && ieq(in, "RollCredits")) {
            v.kind = ViewCommand::Credits;
            got = true;
        }
        if (got) {
            view_cmds_.push_back(v);
            return true;
        }
    }
    // v0.62.9 [SDK] SetParent / ClearParent at run time. v0.66.0 whatever it is moves along from now on, from
    // the place it has (hang); an attachment is chosen after that. With no parent it stays where it is.
    if (ieq(in, "SetParent") || ieq(in, "ClearParent")) {
        std::vector<int> t;
        if (ieq(in, "SetParent")) match(own(param ? param : ""), activator, e, t);
        en.new_parent = t.empty() || t[0] < 0 || t[0] == e ? -1 : t[0];
        hang(e, en.new_parent, "", false);
        if (physics) physics->tied(e);  // v1.1.0
        return true;
    }
    if (ieq(in, "SetParentAttachment") || ieq(in, "SetParentAttachmentMaintainOffset")) {
        const bool snap = ieq(in, "SetParentAttachment");
        // The app places the cameras, and the effects that sit at an attachment, by itself (below).
        if (!snap || !(istarts(en.classname, "point_viewcontrol") || en.cls == Cls::ParticleSystem)) {
            hang(e, en.hang >= 0 ? hangs_[static_cast<size_t>(en.hang)].on : en.parent, param ? param : "", snap);
            if (!snap || en.cls != Cls::Other || en.prop_count || en.model >= 0) return true;
        }
    }
    // v0.47: the intro cameras, for the app.
    if (ieq(in, "SetParentAttachment") || ieq(in, "SetViewControl") || ieq(in, "StartMovement")) {
        ViewCommand v;
        v.kind = ieq(in, "SetParentAttachment") ? ViewCommand::ParentAttachment
                 : ieq(in, "SetViewControl")    ? ViewCommand::ViewControl
                                                : ViewCommand::StartMovement;
        v.entity = e;
        v.param = param ? param : "";
        view_cmds_.push_back(v);
        return true;
    }
    auto set_enabled = [&](bool on) {
        en.enabled = on;
        if (!on) en.touching = false;
    };
    switch (en.cls) {
        case Cls::LogicRelay:
            if (ieq(in, "Trigger")) {
                if (!en.enabled || time_ < en.next_time) return true;
                fire(e, "OnTrigger", activator);
                if (en.spawnflags & 1) en.killed = true;  // [SDK] only trigger once
                if (!(en.spawnflags & 2)) {               // [SDK] wait for its outputs before refiring
                    float last = 0;
                    for (const Output& o : outputs_)
                        if (o.owner == e && ieq(o.name, "OnTrigger") && o.delay > last) last = o.delay;
                    en.next_time = time_ + last;
                }
                return true;
            }
            if (ieq(in, "Enable")) { en.enabled = true; return true; }
            if (ieq(in, "Disable")) { en.enabled = false; return true; }
            if (ieq(in, "Toggle")) { en.enabled = !en.enabled; return true; }
            if (ieq(in, "EnableRefire")) { en.next_time = 0; return true; }
            if (ieq(in, "CancelPending")) {
                queue_.erase(std::remove_if(queue_.begin(), queue_.end(), [&](const Event& q) { return q.caller == e; }), queue_.end());
                en.next_time = 0;
                return true;
            }
            break;
        case Cls::LogicTimer:
            if (ieq(in, "Enable") || ieq(in, "Disable") || ieq(in, "Toggle")) {
                const bool on = ieq(in, "Enable") ? true : ieq(in, "Disable") ? false : !en.enabled;
                if (on && !en.enabled) en.next_time = 0;  // schedule on the next tick
                en.enabled = on;
                return true;
            }
            if (ieq(in, "RefireTime")) { en.wait = static_cast<float>(atof(param)); en.next_time = 0; return true; }
            if (ieq(in, "LowerRandomBound")) { en.t_lo = static_cast<float>(atof(param)); return true; }
            if (ieq(in, "UpperRandomBound")) { en.t_hi = static_cast<float>(atof(param)); return true; }
            if (ieq(in, "ResetTimer")) { en.next_time = 0; return true; }
            if (ieq(in, "FireTimer")) { fire(e, "OnTimer", activator); en.next_time = 0; return true; }
            if (ieq(in, "AddToTimer")) { en.next_time += static_cast<float>(atof(param)); return true; }
            if (ieq(in, "SubtractFromTimer")) { en.next_time -= static_cast<float>(atof(param)); return true; }
            break;
        case Cls::LogicCase:
            if (ieq(in, "InValue")) {
                for (int c = 1; c <= 16; ++c) {
                    char k[16];
                    snprintf(k, sizeof k, "Case%02d", c);
                    const Str cv = key(e, k);
                    if (!cv.empty() && ieq(cv, param)) {
                        snprintf(k, sizeof k, "OnCase%02d", c);
                        fire(e, k, activator, param);
                        return true;
                    }
                }
                fire(e, "OnDefault", activator, param);
                return true;
            }
            if (ieq(in, "PickRandom") || ieq(in, "PickRandomShuffle")) {
                uint8_t cases[16];  // those that lead anywhere
                int n = 0;
                for (int c = 1; c <= 16; ++c) {
                    char k[16];
                    snprintf(k, sizeof k, "OnCase%02d", c);
                    for (const Output& o : outputs_)
                        if (o.owner == e && ieq(o.name, k)) { cases[n++] = static_cast<uint8_t>(c); break; }
                }
                if (!n) return true;
                int pick;
                if (ieq(in, "PickRandom")) {
                    pick = cases[rand() % n];
                } else {
                    // v0.67.0 [Bin] 0x10112150, [SDK] CLogicCase::InputPickRandomShuffle: none twice before all have been
                    // picked, nor the last one of a round again as the first of the next. (Until now it was PickRandom:
                    // C1M4 needs 13 gas cans and got about nine.)
                    Shuffle* s = nullptr;
                    for (Shuffle& q : shuffles_)
                        if (q.entity == e) s = &q;
                    if (!s) shuffles_.push_back(Shuffle()), s = &shuffles_.back(), s->entity = e;
                    int free = s->n;
                    if (s->n == 0) {
                        memcpy(s->left, cases, sizeof s->left);
                        s->n = free = n;
                        if (n > 1 && s->last)
                            for (int k = 0; k < n; ++k)
                                if (s->left[k] == s->last) {
                                    std::swap(s->left[k], s->left[n - 1]);
                                    --free;
                                    break;
                                }
                    }
                    const int at = rand() % free;
                    pick = s->left[at];
                    s->left[at] = s->left[--s->n];
                    s->last = static_cast<uint8_t>(pick);
                }
                char k[16];
                snprintf(k, sizeof k, "OnCase%02d", pick);
                fire(e, k, activator);
                return true;
            }
            break;
        case Cls::VersusRandom:  // v1.1.0
            if (ieq(in, "PickRandom")) {
                uint8_t cases[16];
                int n = 0;
                for (int c = 1; c <= 16; ++c) {
                    char k[16];
                    snprintf(k, sizeof k, "OnRandom%02d", c);
                    for (const Output& o : outputs_)
                        if (o.owner == e && ieq(o.name, k)) { cases[n++] = static_cast<uint8_t>(c); break; }
                }
                if (!n) return true;
                int pick = cases[rand() % n];
                if (versus_picks_) {
                    VersusPicks::Of* of = nullptr;
                    for (VersusPicks::Of& q : versus_picks_->of)
                        if (q.entity == e) of = &q;
                    if (versus_picks_->second) {
                        if (of && of->at < of->picked.size()) pick = of->picked[of->at++];
                    } else {
                        if (!of) versus_picks_->of.push_back(VersusPicks::Of()), of = &versus_picks_->of.back(), of->entity = e;
                        of->picked.push_back(static_cast<uint8_t>(pick));
                    }
                }
                char k[16];
                snprintf(k, sizeof k, "OnRandom%02d", pick);
                fire(e, k, activator);
                return true;
            }
            break;
        case Cls::MathCounter: {
            const float x = static_cast<float>(atof(param));
            bool set = true, fire_out = true;
            float nv = en.value;
            if (ieq(in, "Add")) nv += x;
            else if (ieq(in, "Subtract")) nv -= x;
            else if (ieq(in, "Multiply")) nv *= x;
            else if (ieq(in, "Divide")) { if (x != 0) nv /= x; }
            else if (ieq(in, "SetValue")) nv = x;
            else if (ieq(in, "SetValueNoFire")) { nv = x; fire_out = false; }
            else if (ieq(in, "SetHitMax")) { en.maxv = x; set = false; }
            else if (ieq(in, "SetHitMin")) { en.minv = x; set = false; }
            else if (ieq(in, "Enable")) { en.enabled = true; return true; }
            else if (ieq(in, "Disable")) { en.enabled = false; return true; }
            else if (ieq(in, "GetValue")) {
                char b[32];
                snprintf(b, sizeof b, "%g", en.value);
                fire(e, "OnGetValue", activator, b);
                return true;
            } else break;
            if (!set) return true;
            if (!en.enabled) return true;
            if (en.minv != en.maxv) nv = nv < en.minv ? en.minv : nv > en.maxv ? en.maxv : nv;  // [SDK] clamped
            en.value = nv;
            if (fire_out) {
                char b[32];
                snprintf(b, sizeof b, "%g", en.value);
                fire(e, "OutValue", activator, b);
            }
            if (en.minv != en.maxv) {
                if (en.value >= en.maxv) { if (!en.hit_max) fire(e, "OnHitMax", activator); en.hit_max = true; } else en.hit_max = false;
                if (en.value <= en.minv) { if (!en.hit_min) fire(e, "OnHitMin", activator); en.hit_min = true; } else en.hit_min = false;
            }
            return true;
        }
        case Cls::InfoDirector: {
            DirectorCommand c;
            if (ieq(in, "PanicEvent")) c.kind = DirectorCommand::Panic;
            else if (ieq(in, "ForcePanicEvent")) c.kind = DirectorCommand::ForcePanic;
            else if (ieq(in, "ScriptedPanicEvent")) c.kind = DirectorCommand::ScriptedPanic;
            else if (ieq(in, "BeginScript")) c.kind = DirectorCommand::BeginScript;
            else if (ieq(in, "EndScript")) c.kind = DirectorCommand::EndScript;
            else if (ieq(in, "RunScriptCode") || ieq(in, "RunScriptFile")) c.kind = DirectorCommand::RunScript;
            else if (ieq(in, "EndCustomScriptedStage")) c.kind = DirectorCommand::EndCustomStage;
            else if (ieq(in, "ForceSurvivorPositions")) c.kind = DirectorCommand::ForceSurvivorPositions;
            else if (ieq(in, "ReleaseSurvivorPositions")) c.kind = DirectorCommand::ReleaseSurvivorPositions;
            else if (ieq(in, "StartIntro")) c.kind = DirectorCommand::StartIntro;
            else if (ieq(in, "FinishIntro")) c.kind = DirectorCommand::FinishIntro;
            else if (ieq(in, "FireConceptToAny")) c.kind = DirectorCommand::FireConcept;  // v0.66.0
            else if (small_input(e, in, param, activator)) return true;
            else break;
            c.activator = activator;
            c.param = param ? param : "";
            director_cmds_.push_back(c);
            return true;  // the director logs a script call it has no version of
        }
        case Cls::InfoZombieSpawn:
            // v0.51.3 [Bin] SpawnZombie: one of its "population" at its origin and angles;
            // StartleZombie: startles the Witch it spawned.
            if (ieq(in, "SpawnZombie") || ieq(in, "StartleZombie")) {
                DirectorCommand c;
                c.kind = ieq(in, "SpawnZombie") ? DirectorCommand::SpawnZombie : DirectorCommand::StartleZombie;
                c.param = str(key(e, "population"));
                c.value = e;
                director_cmds_.push_back(c);
                return true;
            }
            break;
        case Cls::TriggerFinale:
            if (ieq(in, "Enable")) { set_enabled(true); return true; }
            if (ieq(in, "Disable")) { set_enabled(false); return true; }
            if (ieq(in, "ForceFinaleStart")) { start_finale(e, activator); return true; }
            if (ieq(in, "GauntletStopPanic")) { director_cmds_.push_back({DirectorCommand::GauntletStopPanic, "", 0}); return true; }
            if (ieq(in, "FinaleEscapeFinished")) {
                escaping_ = false;  // v0.66.0 the rescue has left
                director_cmds_.push_back({DirectorCommand::EscapeFinished, "", 0});
                return true;
            }
            if (ieq(in, "AdvanceFinaleState")) {
                if (!en.enabled) return true;  // [Data] c7m3 enables the trigger around it
                director_cmds_.push_back({DirectorCommand::AdvanceFinale, "", 0});
                return true;
            }
            // v0.66.0 [Bin] The Sacrifice (server.dll 0x10295950, 0x102958c0, 0x10295610), a gauntlet's Tank
            // (0x10295590), and an escape the map itself declares (0x102954f0).
            if (ieq(in, "SacrificePlayerBeginsRun")) { director_cmds_.push_back({DirectorCommand::SacrificeRun, "", 0, activator}); return true; }
            if (ieq(in, "SacrificeEscapeSucceeded")) { director_cmds_.push_back({DirectorCommand::SacrificeSucceeded, "", 0, activator}); return true; }
            if (ieq(in, "SacrificeEscapeFailed")) { director_cmds_.push_back({DirectorCommand::SacrificeFailed, "", 0, activator}); return true; }
            if (ieq(in, "ForceTankSpawn")) { director_cmds_.push_back({DirectorCommand::ForceTank, "", 0, activator}); return true; }
            if (ieq(in, "FinaleEscapeStarted")) {
                director_cmds_.push_back({DirectorCommand::EscapeStarted, "", 0, activator});
                fire(e, "FinaleEscapeStarted", activator);
                return true;
            }
            // One survivor: nobody else to move into place or wait for.
            // v0.60.0 [Bin] FinaleEscapeForceSurvivorPositions (server.dll 0x10296a50): the
            // survivors in the escape are held for the outro.
            if (ieq(in, "FinaleEscapeForceSurvivorPositions")) {
                director_cmds_.push_back({DirectorCommand::EscapeForcePositions, "", 0});
                return true;
            }
            if (ieq(in, "FinaleEscapeVehicleReadyForSurvivors")) {
                escaping_ = true;  // v0.66.0 [Bin] 0x1025c810
                GameEvent ge;  // v0.63.0 [Data] modevents.res; the hints add the campaign
                ge.name = "finale_vehicle_ready";
                ge.subject = e;
                events_.push_back(ge);
                director_cmds_.push_back({DirectorCommand::VehicleReady, "", 0});
                return true;
            }
            break;
        case Cls::LogicCompare: {
            // [SDK] CLogicCompare: its value against the compare value.
            const float x = static_cast<float>(atof(param));
            bool test = false;
            if (ieq(in, "SetValue")) en.value = x;
            else if (ieq(in, "SetValueCompare")) { en.value = x; test = true; }
            else if (ieq(in, "SetCompareValue")) en.minv = x;
            else if (ieq(in, "Compare")) test = true;
            else break;
            if (test) {
                char b[32];
                snprintf(b, sizeof b, "%g", en.value);
                if (en.value == en.minv) {
                    fire(e, "OnEqualTo", activator, b);
                } else {
                    fire(e, "OnNotEqualTo", activator, b);
                    fire(e, en.value > en.minv ? "OnGreaterThan" : "OnLessThan", activator, b);
                }
            }
            return true;
        }
        case Cls::LogicBranch: {
            // [SDK] CLogicBranch: the "Test" inputs fire, the others only set.
            const float was = en.value;
            bool test = false;
            if (ieq(in, "SetValue")) en.value = atoi(param) ? 1.f : 0.f;
            else if (ieq(in, "SetValueTest")) { en.value = atoi(param) ? 1.f : 0.f; test = true; }
            else if (ieq(in, "Toggle")) en.value = en.value ? 0.f : 1.f;
            else if (ieq(in, "ToggleTest")) { en.value = en.value ? 0.f : 1.f; test = true; }
            else if (ieq(in, "Test")) test = true;
            else break;
            const bool changed = was != en.value;
            if (changed) branch_changed(e, activator);
            if (test) branch_test(e, activator);
            return true;
        }
        case Cls::BranchListener:
            if (ieq(in, "Test")) { branch_changed(-1 - e, activator); return true; }
            break;
        case Cls::NavBlocker:  // [Bin] 0x1048bd70, 0x1048c520
            if (ieq(in, "BlockNav") || ieq(in, "UnblockNav")) {
                en.enabled = ieq(in, "BlockNav");
                nav_blocks_changed_ = true;
                return true;
            }
            break;
        case Cls::NavRegion:
            if (ieq(in, "ApplyNavAttributes")) { nav_regions_.push_back(e); return true; }
            break;
        case Cls::ZombieBorder:
            if (ieq(in, "Enable") || ieq(in, "Disable")) {
                en.enabled = ieq(in, "Enable");
                borders_changed_ = true;
                return true;
            }
            break;
        case Cls::MathRemap:
            if (ieq(in, "Enable")) { en.enabled = true; return true; }
            if (ieq(in, "Disable")) { en.enabled = false; return true; }
            if (ieq(in, "InValue")) {
                if (!en.enabled) return true;
                // [SDK] CMathRemap; spawnflags 1 ignores a value out of range, 2 clamps the result.
                const float x = static_cast<float>(atof(param));
                const float i0 = keyf(e, "in1", 0), i1 = keyf(e, "in2", 1), o0 = keyf(e, "out1", 0), o1 = keyf(e, "out2", 0);
                if ((en.spawnflags & 1) && (x < i0 || x > i1)) return true;
                float y = i1 != i0 ? o0 + (x - i0) * (o1 - o0) / (i1 - i0) : o0;
                if (en.spawnflags & 2) y = fmaxf(fminf(o0, o1), fminf(fmaxf(o0, o1), y));
                char b[32];
                snprintf(b, sizeof b, "%g", y);
                fire(e, "OutValue", activator, b);
                return true;
            }
            break;
        case Cls::DirectorQuery:
            if (ieq(in, "HowAngry")) {
                // v0.62.8 [Bin] the healthier the team, the angrier: 1 + 49 x the team's health out
                // of 400; "noise" percent of the time any number at all instead; then onto
                // minAngerRange..maxAngerRange.
                const float share = fmaxf(0.f, fminf(1.f, team_health_ * 0.25f * 0.01f));
                int anger = static_cast<int>(share * 49.f + 1.f);
                const int roll = 1 + rand() % 100;
                if (roll <= keyi(e, "noise", 0)) anger = static_cast<int>(static_cast<float>(roll - 1) / 99.f * 50.f);
                const int lo = keyi(e, "minAngerRange", 1), hi = keyi(e, "maxAngerRange", 10);
                const float at = static_cast<float>(lo) + static_cast<float>(hi - lo) * (static_cast<float>(anger) - 1.f) / 49.f;
                int out = static_cast<int>(at);
                if (at - static_cast<float>(out) >= 0.5f && out < hi) ++out;
                char b[16];
                snprintf(b, sizeof b, "%d", out);
                fire(e, "OutAnger", activator, b);
                return true;
            }
            break;
        case Cls::PointTemplate:
            if (ieq(in, "ForceSpawn")) { force_spawn(e, activator); return true; }
            break;
        case Cls::Button:
        case Cls::ButtonTimed:
            if (small_input(e, in, param, activator)) return true;  // v0.66.0
            break;
        case Cls::MoveLinear:
            if (ieq(in, "Open")) { start_move(e, 1); return true; }
            if (ieq(in, "Close")) { start_move(e, 0); return true; }
            if (ieq(in, "SetPosition")) { start_move(e, static_cast<float>(atof(param))); return true; }
            if (ieq(in, "SetSpeed")) { en.speed = static_cast<float>(atof(param)); return true; }
            break;
        case Cls::Door:
            if (ieq(in, "Open")) { start_move(e, 1); return true; }
            if (ieq(in, "Close")) { start_move(e, 0); return true; }
            if (ieq(in, "Toggle")) { start_move(e, en.target_frac > 0.5f ? 0.f : 1.f); return true; }
            if (ieq(in, "Lock")) { en.locked = true; return true; }
            if (ieq(in, "Unlock")) { en.locked = false; return true; }
            if (ieq(in, "SetSpeed")) { en.speed = static_cast<float>(atof(param)); return true; }
            break;
        case Cls::Train:
            if (train_input(e, in, param)) return true;
            break;
        case Cls::PathTrack: {  // v0.66.0
            const int n = path_.find(e);
            if (ieq(in, "InPass")) { fire(e, "OnPass", activator); return true; }
            if (n < 0) break;
            uint32_t& f = path_.nodes[static_cast<size_t>(n)].flags;
            if (ieq(in, "EnablePath")) { f &= ~track::kDisabled; return true; }
            if (ieq(in, "DisablePath")) { f |= track::kDisabled; return true; }
            if (ieq(in, "TogglePath")) { f ^= track::kDisabled; return true; }
            if (ieq(in, "EnableAlternatePath")) { f |= track::kAlternate; return true; }
            if (ieq(in, "DisableAlternatePath")) { f &= ~track::kAlternate; return true; }
            if (ieq(in, "ToggleAlternatePath")) { f ^= track::kAlternate; return true; }
            break;
        }
        case Cls::Rotating:
            if (turn_input(e, in, param)) return true;
            break;
        case Cls::Elevator:
            // v0.67.0 [Bin] 0x100e5310: "top" and "bottom" are its own keys, any other name is that entity's place. Its
            // origin goes there. (Until now only info_elevator_floors were looked for, which The Sewers' and the hospital's
            // have none of: they never moved. And the car's highest point went there, not its origin: right for a flat
            // platform, wrong for a car with walls and for the drawbridges.)
            if (ieq(in, "MoveToFloor")) {
                if (!en.enabled) return true;
                const bool top = en.has_top && strcasecmp(param, "top") == 0, bottom = en.has_bottom && strcasecmp(param, "bottom") == 0;
                const int floor = top || bottom ? -1 : find(param);
                if (!top && !bottom && floor < 0) {
                    say("entities: %s MoveToFloor %s: no such floor", str(en.targetname).c_str(), param);
                    return true;
                }
                float at[3] = {0, 0, top ? en.top_z : en.bottom_z};
                if (floor >= 0) own_origin(floor, at);
                en.floor = floor;
                send_lift(e, at[2]);
                return true;
            }
            if (ieq(in, "SetMaxSpeed")) { en.speed = static_cast<float>(atof(param)); return true; }
            if (ieq(in, "Disable")) {  // [Bin] 0x100e56c0: where it is it stays, for good
                if (en.enabled && en.vel != 0) send_lift(e, en.origin[2] + en.world[2]);
                en.enabled = false;
                return true;
            }
            break;
        case Cls::AreaPortalWindow:  // [SDK] InputSetFadeStartDistance, InputSetFadeEndDistance
            if (ieq(in, "SetFadeStartDistance")) { en.fade_start = static_cast<float>(atof(param)); return true; }
            if (ieq(in, "SetFadeEndDistance")) { en.fade_end = static_cast<float>(atof(param)); return true; }
            break;
        case Cls::Brush:
        case Cls::WallToggle: {
            int on = -1;
            if (ieq(in, "Enable") || ieq(in, "TurnOn")) on = 1;
            else if (ieq(in, "Disable") || ieq(in, "TurnOff")) on = 0;
            else if (ieq(in, "Toggle")) on = en.enabled ? 0 : 1;
            if (on < 0) break;
            en.enabled = on != 0;
            en.visible = en.enabled;
            if (en.cls == Cls::WallToggle) en.solid = en.enabled;
            else {
                const int solidity = keyi(e, "Solidity", 0);
                en.solid = solidity == 2 ? true : solidity == 1 ? false : en.enabled;
            }
            return true;
        }
        case Cls::Breakable:
            if (ieq(in, "_snap")) {  // v0.65.0 stood on (stand_on)
                const obst::Only only = en.only;
                en.only = obst::Only::Anyone;  // v1.0.6 [SDK] BreakTouch: under anybody's weight
                damage(e, en.health, kDmgAny);
                ents_[static_cast<size_t>(e)].only = only;
                return true;
            }
            if (ieq(in, "Break")) {
                fire(e, "OnBreak", activator);
                removed(e);
                return true;
            }
            break;
        case Cls::TriggerOnce:
        case Cls::TriggerMultiple:
        case Cls::TriggerHurt:
        case Cls::TriggerPush:
        case Cls::TriggerLook:  // v0.66.0
        case Cls::TriggerEscape:
        case Cls::TriggerLaser:
        case Cls::TriggerMove:
        case Cls::Extinguisher:
            if (ieq(in, "Enable")) { set_enabled(true); return true; }
            if (ieq(in, "Disable")) { set_enabled(false); return true; }
            if (ieq(in, "Toggle")) { set_enabled(!en.enabled); return true; }
            if (ieq(in, "TouchTest")) { fire(e, en.touching ? "OnTouching" : "OnNotTouching", activator); return true; }
            if (en.cls == Cls::TriggerHurt && ieq(in, "SetDamage")) { en.damage = static_cast<float>(atof(param)); return true; }
            break;
        case Cls::CarAlarm:  // v0.62.8 armed or not
            if (ieq(in, "Enable")) { en.enabled = true; return true; }
            if (ieq(in, "Disable")) { en.enabled = false; return true; }
            if (ieq(in, "SurvivorStandingOnCar")) { car_alarm(e, activator); return true; }
            break;
        case Cls::CarGlass:
        case Cls::MountedGun:
        case Cls::PropDynamic:
            if (ieq(in, "Enable") || ieq(in, "TurnOn")) { en.visible = true; return true; }
            if (ieq(in, "Disable") || ieq(in, "TurnOff")) { en.visible = false; return true; }
            if (ieq(in, "StartGlowing")) { en.glow_type = 3; en.glow = true; return true; }
            if (ieq(in, "StopGlowing")) { en.glow_type = 0; en.glow = false; return true; }
            // v0.43: animation, played by the app (prop_anims).
            if (ieq(in, "SetAnimation") || ieq(in, "SetAnimationNoReset")) { anim_cmds_.push_back({AnimCommand::Set, e, param ? param : ""}); return true; }
            if (ieq(in, "SetDefaultAnimation")) { anim_cmds_.push_back({AnimCommand::SetDefault, e, param ? param : ""}); return true; }
            if (ieq(in, "SetPlaybackRate")) { anim_cmds_.push_back({AnimCommand::Rate, e, param ? param : ""}); return true; }
            // [SDK] collision is switched apart from drawing (Disable only hides).
            if (ieq(in, "DisableCollision")) { en.solid = false; return true; }
            if (ieq(in, "EnableCollision")) { en.solid = true; return true; }
            if (ieq(in, "Break")) { break_prop(e, activator); return true; }  // v0.66.0
            break;
        case Cls::PropDoor:
        case Cls::DoorRotating:
            if (ieq(in, "Open")) { open_door(e, en.opendir != 2); return true; }
            if (ieq(in, "OpenAwayFrom")) {
                const int from = find(param);
                if (from >= 0) {
                    float p[3];
                    position(from, p);
                    open_away(e, p, false);
                } else {
                    open_door(e, en.opendir != 2);
                }
                return true;
            }
            if (ieq(in, "Close")) {
                en.target_angle = 0;
                if (en.angle != 0) { en.moving = true; move_sound(e, true); fire(e, "OnClose", activator); }
                return true;
            }
            if (ieq(in, "Toggle")) {
                if (en.target_angle != 0) { en.target_angle = 0; en.moving = true; move_sound(e, true); fire(e, "OnClose", activator); }
                else open_door(e, en.opendir != 2);
                return true;
            }
            if (ieq(in, "Lock")) { en.locked = true; return true; }
            if (ieq(in, "Unlock")) { en.locked = false; return true; }
            if (ieq(in, "SetSpeed")) { en.speed = static_cast<float>(atof(param)); return true; }
            if (ieq(in, "SetBreakable")) { en.unbreakable = false; return true; }  // v0.62.8 [Bin]
            if (ieq(in, "SetUnbreakable")) { en.unbreakable = true; return true; }
            if (ieq(in, "SetRotationDistance")) { en.distance = copysignf(fabsf(static_cast<float>(atof(param))), en.distance); return true; }
            break;
        case Cls::ParticleSystem:
            // [SDK] CParticleSystem: Start does nothing while active; Stop ends the emission
            // and the particles live out; DestroyImmediately removes them too.
            if (ieq(in, "Start")) {
                if (!en.enabled) particles(e, ParticleCommand::Start);
                return true;
            }
            if (ieq(in, "Stop") || ieq(in, "StopPlayEndCap")) {
                if (en.enabled) particles(e, ParticleCommand::Stop);
                return true;
            }
            if (ieq(in, "DestroyImmediately")) {
                if (en.enabled) particles(e, ParticleCommand::Destroy);
                return true;
            }
            break;
        case Cls::Shake: {
            // v0.66.0 [SDK] CEnvShake. Spawnflags: 1 everywhere, 4 those in the air too, 8 physics (not
            // done), 32 not seen, 64 no rumble (both: nothing).
            ShakeCommand c;
            if (ieq(in, "StartShake")) c.kind = ShakeCommand::Start;
            else if (ieq(in, "StopShake")) c.kind = ShakeCommand::Stop;
            else if (ieq(in, "Amplitude")) c.kind = ShakeCommand::Amplitude;
            else if (ieq(in, "Frequency")) c.kind = ShakeCommand::Frequency;
            else break;
            if (c.kind == ShakeCommand::Amplitude) en.maxv = static_cast<float>(atof(param));
            if (c.kind == ShakeCommand::Frequency) en.speed = static_cast<float>(atof(param));
            if ((en.spawnflags & 96) == 96) return true;
            for (int a = 0; a < 3; ++a) c.at[a] = en.origin[a] + en.world[a];
            c.amplitude = en.maxv;
            c.frequency = en.speed;
            c.duration = keyf(e, "duration", 0);
            c.radius = en.spawnflags & 1 ? 0 : keyf(e, "radius", 0);
            c.in_air = (en.spawnflags & 4) != 0;
            c.seen = !(en.spawnflags & 32);
            if (shake_cmds_.size() < 64) shake_cmds_.push_back(c);
            return true;
        }
        case Cls::AmbientGeneric:
            // [SDK] CAmbientGeneric. PlaySound restarts a sound that is playing.
            if (ieq(in, "PlaySound")) { sound(e, SoundCommand::Play); return true; }
            if (ieq(in, "StopSound")) {
                if (en.enabled) sound(e, SoundCommand::Stop);
                return true;
            }
            if (ieq(in, "ToggleSound")) {
                sound(e, en.enabled ? SoundCommand::Stop : SoundCommand::Play);
                return true;
            }
            if (ieq(in, "Volume")) {
                const float v = static_cast<float>(atof(param)) / 10.f;
                en.value = v < 0 ? 0 : v > 1 ? 1 : v;
                if (en.enabled) sound(e, SoundCommand::Volume);
                return true;
            }
            if (ieq(in, "FadeIn")) { sound(e, SoundCommand::Play, static_cast<float>(atof(param))); return true; }
            if (ieq(in, "FadeOut")) {
                if (en.enabled) sound(e, SoundCommand::Stop, static_cast<float>(atof(param)));
                return true;
            }
            break;
        case Cls::AmbientMusic: {
            // v0.66.0 [Bin] 0x10251d60: every living player's music plays its "message" where it stands, or stops it.
            const bool plays = ieq(in, "PlaySound");
            if (!plays && !ieq(in, "StopSound")) break;
            SoundCommand c;
            c.kind = plays ? SoundCommand::Play : SoundCommand::Stop;
            c.entity = e;
            c.name = str(key(e, "message"));
            c.music = true;
            position(e, c.pos);
            sound_cmds_.push_back(c);
            return true;
        }
        case Cls::InstructorHint:
            // v0.63.0 [SDK] env_instructor_hint: its hint, on hint_target or who set it off.
            if (ieq(in, "ShowHint") || ieq(in, "EndHint")) {
                GameEvent ge;
                ge.hint = true;
                ge.name = ieq(in, "ShowHint") ? "instructor_server_hint_create" : "instructor_server_hint_stop";
                ge.userid = activator == kPlayer ? 1 : 0;
                ge.subject = e;
                const std::string t = str(key(e, "hint_target"));
                ge.targetid = t.empty() ? -1 : find(t.c_str());
                events_.push_back(ge);
                return true;
            }
            break;
        case Cls::EventProxy:
            if (ieq(in, "GenerateGameEvent")) {
                // [SDK] info_game_event_proxy: its event_name, with the activator as userid
                // and itself as subject.
                GameEvent ge;
                ge.name = str(key(e, "event_name"));
                ge.userid = activator == kPlayer ? 1 : 0;
                ge.subject = e;
                ge.classname = str(en.classname);
                events_.push_back(ge);
                return true;
            }
            break;
        default: return small_input(e, in, param, activator);  // v0.66.0
    }
    (void)caller;
    return false;
}

void System::particles(int e, ParticleCommand::Kind kind) {
    Entity& en = ents_[static_cast<size_t>(e)];
    en.enabled = kind == ParticleCommand::Start;
    ParticleCommand c;
    c.kind = kind;
    c.entity = e;
    if (kind == ParticleCommand::Start) {
        c.effect = str(key(e, "effect_name"));
        const std::string a = str(key(e, "angles"));
        sscanf(a.c_str(), "%f %f %f", &c.angles[0], &c.angles[1], &c.angles[2]);
        position(e, c.cp[0]);
        // [SDK] cpointN: the named entity's position is control point N; the highest named one
        // sets how many there are ([Ours] a gap takes control point 0's position).
        c.cp_count = 1;
        c.cp_entity[0] = e;
        for (int n = 1; n < ParticleCommand::kMaxPoints; ++n) {
            char k[16];
            snprintf(k, sizeof k, "cpoint%d", n);
            const Str name = key(e, k);
            if (name.empty()) continue;
            std::vector<int> t;
            match(name, e, e, t);
            if (t.empty()) continue;
            for (int g = c.cp_count; g < n; ++g) memcpy(c.cp[g], c.cp[0], sizeof c.cp[0]);
            position(t[0], c.cp[n]);
            c.cp_entity[n] = t[0];
            c.cp_count = n + 1;
        }
    }
    particle_cmds_.push_back(c);
}

std::string System::value(int e, const char* k) const { return e >= 0 && static_cast<size_t>(e) < ents_.size() ? str(key(e, k)) : std::string(); }

void System::emit(int e, const std::string& name) {
    if (name.empty() || name == "0") return;
    SoundCommand c;
    c.kind = SoundCommand::Play;
    c.entity = e;
    c.name = name;
    position(e, c.pos);
    sound_cmds_.push_back(c);
}

// [SDK] movers' sounds: CFuncMoveLinear "startsound" / "stopsound", CBaseDoor "noise1" (moving)
// / "noise2" (stopped); L4D2's func_elevator has "startsound" / "stopsound" too [Data]. The stop
// sound takes the start sound's place (it is stopped and the stop sound played).
void System::door_sound(int e, const char* k) {
    if (e < 0 || (ents_[static_cast<size_t>(e)].cls != Cls::PropDoor && ents_[static_cast<size_t>(e)].cls != Cls::PropWall)) return;
    const size_t had = sound_cmds_.size();
    emit(e, str(key(e, k)));
    // The lock's and the pounding go on beside the door's moving sound.
    if (sound_cmds_.size() > had) sound_cmds_.back().over = strstr(k, "lock") || strstr(k, "pound");
}

void System::move_sound(int e, bool start) {
    const Cls c = ents_[static_cast<size_t>(e)].cls;
    if (c == Cls::PropDoor) {
        // v0.62.8 [SDK] CBasePropDoor: opening plays the lock's sound, then the moving one; its
        // end the open or the close sound. Spawnflag 4096: silent but for the lock.
        const Entity& d = ents_[static_cast<size_t>(e)];
        if (start && d.target_angle != 0) door_sound(e, "_snd_unlocked");
        if (d.spawnflags & 4096) return;
        door_sound(e, start ? "_snd_move" : d.angle == 0 ? "_snd_close" : "_snd_open");
        return;
    }
    const bool noise = c == Cls::Door || c == Cls::DoorRotating;
    if (c != Cls::MoveLinear && c != Cls::Elevator && !noise) return;
    emit(e, str(key(e, noise ? (start ? "noise1" : "noise2") : (start ? "startsound" : "stopsound"))));
}

void System::sound(int e, SoundCommand::Kind kind, float fade) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (kind != SoundCommand::Volume) en.enabled = kind == SoundCommand::Play;
    SoundCommand c;
    c.kind = kind;
    c.entity = e;
    c.fade = fade;
    c.volume = en.value;
    if (kind == SoundCommand::Play) {
        c.name = str(key(e, "message"));
        // [SDK] SourceEntityName: the sound comes from that entity instead.
        std::vector<int> t;
        const Str src = key(e, "SourceEntityName");
        if (!src.empty()) match(src, e, e, t);
        position(t.empty() ? e : t[0], c.pos);
        c.everywhere = (en.spawnflags & 1) != 0;
        // [SDK, from memory] a radius makes the sound level that is 40 dB at the radius:
        // 40 + 20 log10(radius / 36). Used for bare waves; a script keeps its own level.
        const float radius = keyf(e, "radius", 1250);
        c.soundlevel = c.everywhere || radius <= 0 ? 0.f : 40.f + 20.f * log10f(radius / 36.f);
        const float pitch = keyf(e, "pitch", 100);
        c.pitch = pitch >= 1 && pitch <= 255 ? pitch : 100.f;  // [Ours] out of range: normal
    }
    sound_cmds_.push_back(c);
}

void System::deliver(int e, const Event& ev) {
    ++stats_.events_fired;
    if (trace_io)
        say("io %.2f: %s.%s(%s)", time_, e == kPlayer ? "player" : e < 0 ? "somebody" : str(ents_[static_cast<size_t>(e)].targetname).c_str(),
            str(ev.input).c_str(), ev.param.c_str());
    if (e < 0) {  // v0.66.0 whoever set it off, not the player alone
        if (ieq(ev.input, "SpeakResponseConcept") && !is_infected(e)) talk_cmds_.push_back({e, ev.param, ev.activator});
        else if (ieq(ev.input, "Kill") || ieq(ev.input, "SetHealth") || ieq(ev.input, "Ignite") || istarts(ev.input, "IgnoreFallDamage"))
            actor_cmds_.push_back({e, str(ev.input), ev.param});
        else if (!ieq(ev.input, "DisableLedgeHang") && !ieq(ev.input, "EnableLedgeHang")) ignored(kPlayer, ev.input);  // those two: no_ledges_here
        return;
    }
    record(e, str(ev.input).c_str(), ev.param);  // v0.61.0
    if (!input(e, ev.input, ev.param.c_str(), ev.activator, ev.caller)) ignored(e, ev.input);
}

// ---- simulation -----------------------------------------------------------------------

bool System::take_nav_blockers(std::vector<float>* boxes) {
    if (!nav_blocks_changed_) return false;
    nav_blocks_changed_ = false;
    boxes->clear();
    for (size_t i = 0; i < ents_.size(); ++i) {
        const Entity& en = ents_[i];
        if (en.cls != Cls::NavBlocker || !en.spawned || en.killed || !en.enabled || (en.model < 0 && en.box < 0)) continue;
        float lo[3], hi[3];
        volume_bounds(en, lo, hi);  // v0.66.0 where it is now, and the update's boxes
        for (float v : lo) boxes->push_back(v);
        for (float v : hi) boxes->push_back(v);
        const int team = keyi(static_cast<int>(i), "teamToBlock", -1);
        boxes->push_back(static_cast<float>(team ? team : -1));  // [Bin] 0 is anybody
        boxes->push_back(static_cast<float>(keyi(static_cast<int>(i), "affectsFlow", 0) != 0));
    }
    return true;
}

bool System::take_nav_regions(std::vector<NavRegion>* out) {
    out->clear();
    for (int e : nav_regions_) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (en.killed || !en.spawned || en.model < 0) continue;
        NavRegion r{};
        r.model = en.model;
        const vmapfmt::BrushModel& b = bm_[en.model];
        for (int k = 0; k < 3; ++k) r.mins[k] = b.bounds_min[k], r.maxs[k] = b.bounds_max[k];
        r.spawn = static_cast<uint32_t>(en.spawnflags);
        r.mesh = (keyi(e, "precise", 0) ? 0x4u : 0u) | (keyi(e, "crouch", 0) ? 0x1u : 0u) | (keyi(e, "stairs", 0) ? 0x1000u : 0u) |
                 (keyi(e, "tank_only", 0) ? 0x10000u : 0u) | (keyi(e, "mob_only", 0) ? 0x20000u : 0u);
        r.remove = keyi(e, "remove_attributes", 0) != 0;
        out->push_back(r);
    }
    nav_regions_.clear();
    return !out->empty();
}

bool System::take_zombie_borders(std::vector<float>* out) {
    if (!borders_changed_) return false;
    borders_changed_ = false;
    out->clear();
    for (int e : borders_) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (en.killed || !en.enabled) continue;
        float ang[3] = {0, 0, 0}, fwd[3];
        tovec(key(e, "angles"), ang);
        angle_forward(ang, fwd);
        for (float v : en.origin) out->push_back(v);
        for (float v : fwd) out->push_back(v);
    }
    return true;
}

void System::rescue_spots(std::vector<RescueSpot>* out) const {
    out->clear();
    for (int e = find_class("info_survivor_rescue"); e >= 0; e = find_class("info_survivor_rescue", e)) {
        RescueSpot s;
        s.entity = e;
        memcpy(s.pos, ents_[static_cast<size_t>(e)].origin, sizeof s.pos);
        float ang[3] = {0, 0, 0};
        tovec(key(e, "angles"), ang);
        s.yaw = ang[1];
        out->push_back(s);
    }
}

System::Leaf System::leaf(int door) const {
    if (door < 0 || static_cast<size_t>(door) >= ents_.size()) return Leaf::Gone;
    const Entity& d = ents_[static_cast<size_t>(door)];
    if (d.cls != Cls::PropDoor || !d.spawned || d.killed) return Leaf::Gone;
    return !d.moving && fabsf(d.angle) < 0.01f && d.target_angle == 0.f ? Leaf::Shut : Leaf::Open;
}

void System::set_rescue_door(int door) {
    if (leaf(door) != Leaf::Gone) ents_[static_cast<size_t>(door)].rescue = true;
}

void System::end_rescue_doors() {
    for (Entity& d : ents_) d.rescue = false;
}

void System::shut_door(int door) {
    if (leaf(door) == Leaf::Open && ents_[static_cast<size_t>(door)].target_angle != 0.f) close_door(door, kWorld);
}

int System::prop_door(const float lo[3], const float hi[3]) const {
    for (int e : usables_) {
        const Entity& d = ents_[static_cast<size_t>(e)];
        if (d.cls != Cls::PropDoor || d.model < 0 || d.killed || !d.spawned) continue;
        const float* a = bm_[d.model].bounds_min;  // as the map has it: shut
        const float* b = bm_[d.model].bounds_max;
        bool in = true;
        for (int k = 0; k < 3; ++k) in = in && a[k] + d.world[k] <= hi[k] && b[k] + d.world[k] >= lo[k];
        if (in) return e;
    }
    return -1;
}

void System::level_changes(std::vector<float>* middles) const {
    middles->clear();
    for (int e : changelevels_) {
        const vmapfmt::BrushModel& b = bm_[ents_[static_cast<size_t>(e)].model];
        for (int k = 0; k < 3; ++k) middles->push_back(0.5f * (b.bounds_min[k] + b.bounds_max[k]));
    }
}

int System::find_class(const char* cls, int after) const {
    for (size_t i = static_cast<size_t>(after + 1); i < ents_.size(); ++i)
        if (!ents_[i].killed && ents_[i].spawned && ieq(ents_[i].classname, cls)) return static_cast<int>(i);
    return -1;
}

void System::branch_test(int e, int activator) {
    const bool on = ents_[static_cast<size_t>(e)].value != 0;
    fire(e, on ? "OnTrue" : "OnFalse", activator, on ? "1" : "0");
}

// [SDK] CLogicBranchList: whenever one of its branches changes, and on Test, whether they are all
// true, all false or mixed. `e` is the branch that changed, or -1 - listener for its Test.
void System::branch_changed(int e, int activator) {
    for (size_t i = 0; i < ents_.size(); ++i) {
        const int li = static_cast<int>(i);
        if (ents_[i].cls != Cls::BranchListener || !ents_[i].spawned || ents_[i].killed) continue;
        if (e < 0 && li != -1 - e) continue;
        bool hears = e < 0, any_true = false, any_false = false;
        for (int n = 1; n <= 16; ++n) {
            char k[16];
            snprintf(k, sizeof k, "Branch%02d", n);
            const Str name = key(li, k);
            if (name.empty()) continue;
            for (size_t j = 0; j < ents_.size(); ++j) {
                const Entity& b = ents_[j];
                if (b.cls != Cls::LogicBranch || !b.spawned || b.killed || !names_match(name, b.targetname)) continue;
                hears = hears || static_cast<int>(j) == e;
                (b.value != 0 ? any_true : any_false) = true;
            }
        }
        if (!hears || (!any_true && !any_false)) continue;
        fire(li, any_true && any_false ? "OnMixed" : any_true ? "OnAllTrue" : "OnAllFalse", activator);
    }
}

bool System::passes_damage(int f, uint32_t type, int depth) const {
    if (f < 0 || type == kDmgAny || depth > 4) return true;
    const Entity& fe = ents_[static_cast<size_t>(f)];
    const Str neg = key(f, "Negated");
    const bool negated = ieq(neg, "1") || istarts(neg, "Disallow");
    bool ok = true;
    if (ieq(fe.classname, "filter_damage_type")) {
        ok = type == static_cast<uint32_t>(keyi(f, "damagetype", 0));  // [SDK] the same bits
    } else if (ieq(fe.classname, "filter_melee_damage")) {
        ok = (type & kDmgMelee) != 0;
    } else if (ieq(fe.classname, "filter_activator_name")) {
        ok = ieq(key(f, "filtername"), "!player");  // what the app damages with has no name
    } else if (ieq(fe.classname, "filter_activator_team")) {
        ok = keyi(f, "filterteam", 0) == 2;
    } else if (ieq(fe.classname, "filter_multi")) {  // [SDK] filtertype 0: all of them, 1: any
        const bool any = keyi(f, "filtertype", 0) == 1;
        ok = !any;
        for (int n = 1; n <= 10; ++n) {
            char k[16];
            snprintf(k, sizeof k, "Filter%02d", n);
            const Str name = key(f, k);
            if (name.empty()) continue;
            for (size_t j = 0; j < ents_.size(); ++j) {
                if (!names_match(name, ents_[j].targetname)) continue;
                const bool p = passes_damage(static_cast<int>(j), type, depth + 1);
                ok = any ? ok || p : ok && p;
                break;
            }
        }
    }
    return ok != negated;
}

// v0.66.0 [SDK] CBaseFilter::PassesFilter with the game's own kinds ([Bin] server.dll 0x100cc3e0; by
// team 0x100ccf00, infected class 0x100ccf30, model 0x100cce30, class 0x100cced0).
bool System::passes_filter(int f, const Toucher& t, int depth) const {
    if (f < 0 || depth > 4) return true;
    const Entity& fe = ents_[static_cast<size_t>(f)];
    bool ok;
    if (ieq(fe.classname, "filter_activator_team")) {
        ok = keyi(f, "filterteam", 0) == t.team;
    } else if (ieq(fe.classname, "filter_activator_infected_class")) {  // a living special or a Tank
        ok = t.player && t.team == 3 && keyi(f, "filterinfectedclass", 0) == t.cls;
    } else if (ieq(fe.classname, "filter_activator_name")) {  // nobody who walks about has a name
        ok = t.player && ieq(key(f, "filtername"), "!player");
    } else if (ieq(fe.classname, "filter_activator_model")) {
        ok = ieq(key(f, "model"), t.model);
    } else if (ieq(fe.classname, "filter_activator_class")) {
        ok = ieq(key(f, "filterclass"), t.classname ? t.classname : t.player ? "player" : t.cls == 7 ? "witch" : "infected");
    } else if (ieq(fe.classname, "filter_health")) {  // v0.66.0 [Bin] 0x100cd070: a player, with adrenaline or without
        ok = t.player && t.adrenaline == (keyi(f, "adrenalinepresence", 0) != 0) && t.health >= keyf(f, "healthmin", 0) &&
             t.health <= keyf(f, "healthmax", 100);
    } else if (ieq(fe.classname, "filter_multi")) {  // filtertype 0: all of them, 1: any
        const bool any = keyi(f, "filtertype", 0) == 1;
        ok = !any;
        for (int n = 1; n <= 10; ++n) {
            char k[16];
            snprintf(k, sizeof k, "Filter%02d", n);
            const Str name = key(f, k);
            if (name.empty()) continue;
            for (size_t j = 0; j < ents_.size(); ++j) {
                if (!names_match(name, ents_[j].targetname)) continue;
                const bool p = passes_filter(static_cast<int>(j), t, depth + 1);
                ok = any ? ok || p : ok && p;
                break;
            }
        }
    } else {
        return true;  // [Ours] not one the campaigns' triggers use
    }
    const Str neg = key(f, "Negated");
    return ok != (ieq(neg, "1") || istarts(neg, "Disallow"));
}

// [SDK] CBaseTrigger::PassesTriggerFilters ([Bin] 0x101fa820): spawnflags 1 the players, 2 the commons
// and the Witch, 64 anybody.
bool System::lets_touch(const Entity& en, const Toucher& t) const {
    return (en.spawnflags & (64u | (t.player ? 1u : 2u))) && passes_filter(en.filter, t);
}

bool System::usable(int e) const {
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls == Cls::TriggerFinale) return en.spawned && !en.killed && en.enabled && !en.finale_started;
    // v1.1.0 [Bin] 0x102c1680: a cabinet is solid whatever the map says ([Data] half of them say "solid" "0", and
    // maps converted before 1.1.0 have no body for those, so they never opened).
    if (en.cls == Cls::Cabinet) return en.spawned && !en.killed && !en.opened && (en.prop_count > 0 || en.model >= 0);
    if (en.cls == Cls::ButtonTimed && !en.enabled) return false;  // v0.66.0
    // v0.66.0 [Bin] 0x10089a20, 0x100881f0: once in, a button is no longer usable until it is out again,
    // but for one that is pressed out by hand (spawnflag 32).
    if (en.cls == Cls::Button && en.button > 1 && !(en.spawnflags & 32)) return false;
    return en.spawned && !en.killed && (en.model >= 0 || en.box >= 0);
}

// v0.66.0 the search itself is use_search.h's; the app looks among items and entities at once and gives
// the result as PlayerView::target. This is for the entities alone (tests, and maps without items).
int System::find_use_target(const PlayerView& pv, float reach) const {
    if (!pv.present || !pv.alive || !world_) return -1;
    static std::vector<use::Thing> things;
    static const std::vector<use::Box> nobody;
    things.clear();
    list_usable(&things);
    use::Query q;
    memcpy(q.eye, pv.eye, sizeof q.eye);
    memcpy(q.fwd, pv.fwd, sizeof q.fwd);
    memcpy(q.feet, pv.feet, sizeof q.feet);
    q.range = q.reach = reach;
    const use::Found f = use::Search(things, nobody, world_).find(q);
    return f.thing < 0 ? -1 : things[static_cast<size_t>(f.thing)].id;
}

void System::open_door(int e, bool forward) {
    Entity& en = ents_[static_cast<size_t>(e)];
    const float to = forward ? en.distance : -en.distance;
    if (en.target_angle == to) return;
    record(e, forward ? "_open" : "_openback", std::string());  // v0.61.0
    if (en.rescue) {  // v1.0.6
        en.rescue = false;
        rescue_opened_.push_back({e, opener_});
    }
    en.target_angle = to;
    en.moving = true;
    move_sound(e, true);
    fire(e, "OnOpen", kWorld);
}

bool System::bot_open_door(int model, const float from[3], int who) {
    const int e = model_entity(model);
    if (e < 0) return false;
    const Entity& en = ents_[static_cast<size_t>(e)];
    if ((en.cls != Cls::PropDoor && en.cls != Cls::DoorRotating) || !usable_model(model) || en.locked) return false;
    if (en.target_angle != 0.f || en.angle != 0.f) return false;  // open, or on its way
    opener_ = who;
    open_away(e, from);
    opener_ = kWorld;
    say("entities: a bot opens %s", str(en.targetname).c_str());
    return true;
}

void System::bot_use_door(int model, const float from[3], int who) {
    // v1.1.0 [SDK] CBaseDoor::Use, CBasePropDoor's caps: a use does nothing to a door that is not to be opened by hand
    // (SF_DOOR_PUSE, SF_DOOR_IGNORE_USE; usables_ holds the others). [Data] 75 doors: lifts', gates, barriers. Bots pulled
    // c8m4's lift shaft open and stood in it when the lift came down.
    const int e = model_entity(model);
    if (!usable_model(model)) return;
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls != Cls::PropDoor && en.cls != Cls::DoorRotating && en.cls != Cls::Door) return;
    if (en.locked) {
        door_sound(e, "_snd_locked");
        fire(e, "OnLockedUse", kPlayer);
    } else if (en.cls == Cls::Door) {
        if (en.target_frac <= 0.5f) start_move(e, 1.f);
    } else if (en.target_angle == 0.f) {
        opener_ = who;
        open_away(e, from);
        opener_ = kWorld;
    }
}

void System::open_away(int e, const float from[3], bool by_a_player) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.opendir == 1) { open_door(e, true); return; }
    if (en.opendir == 2) { open_door(e, false); return; }
    if (en.cls == Cls::PropDoor && en.model >= 0) {
        // [Bin] 0x101a3050 (CPropDoorRotating::BeginOpening): the activator's side of the line from the
        // hinge to the door's centre (2D cross product) against the side open-forward turns
        // to; on the same side the door opens back. v0.67.0 the leaf as it stands: one held up half way goes back.
        const float shut[2] = {(bm_[en.model].bounds_min[0] + bm_[en.model].bounds_max[0]) * 0.5f - en.origin[0],
                               (bm_[en.model].bounds_min[1] + bm_[en.model].bounds_max[1]) * 0.5f - en.origin[1]};
        const float turn = en.angle * 0.01745329252f, co = cosf(turn), si = sinf(turn);
        const float c[2] = {shut[0] * co - shut[1] * si, shut[0] * si + shut[1] * co};
        const float t[2] = {from[0] - en.origin[0] - en.world[0], from[1] - en.origin[1] - en.world[1]};
        const bool activator_left = c[0] * t[1] - c[1] * t[0] >= 0;
        const bool forward_left = remainderf(en.distance - en.angle, 360.f) >= 0;  // forward yaw change >= 0
        bool forward = activator_left != forward_left;
        // v0.67.0 [Bin] a player who opens it onto somebody, or something, opens it towards himself if that side is free.
        if (by_a_player && en.held_by == kNoBody && !swing_clear(e, forward, from) && swing_clear(e, !forward, from)) forward = !forward;
        open_door(e, forward);
        return;
    }
    // Both ways: the way that takes the door's middle away from the user. [Ours] rule
    float c[3] = {en.origin[0], en.origin[1], en.origin[2]};
    if (en.model >= 0)
        for (int a = 0; a < 3; ++a) c[a] = (bm_[en.model].bounds_min[a] + bm_[en.model].bounds_max[a]) * 0.5f;
    float best_d = -1;
    bool fwd = true;
    for (int k = 0; k < 2; ++k) {
        float R[9];
        axis_rotation(en.axis, k == 0 ? en.distance : -en.distance, R);
        const float rel[3] = {c[0] - en.origin[0], c[1] - en.origin[1], c[2] - en.origin[2]};
        float p[3];
        for (int r = 0; r < 3; ++r) p[r] = en.origin[r] + en.world[r] + R[r * 3] * rel[0] + R[r * 3 + 1] * rel[1] + R[r * 3 + 2] * rel[2];
        const float d = (p[0] - from[0]) * (p[0] - from[0]) + (p[1] - from[1]) * (p[1] - from[1]);
        if (d > best_d) { best_d = d; fwd = k == 0; }
    }
    open_door(e, fwd);
}

void System::use(const PlayerView& pv, Effects* fx) {
    fx->use_target = pv.target == PlayerView::kLookSelf ? find_use_target(pv)
                     : pv.target >= 0 && static_cast<size_t>(pv.target) < ents_.size() && usable(pv.target) ? pv.target : -1;
    if (pv.target == PlayerView::kLookSelf) look_at(fx->use_target, kGlowUse);  // v0.66.0 else the app says
    if (!pv.use || fx->use_target < 0) return;
    const int best = fx->use_target;
    const bool timed = ents_[static_cast<size_t>(best)].cls == Cls::ButtonTimed;
    if (timed && !pv.hands_free) return;
    fx->used = best;
    if (follower_) {  // v0.61.0 a client: the host does it (take_follower_use)
        follower_use_ = best;
        if (timed && !ents_[static_cast<size_t>(best)].locked) start_hold(best, kPlayer);  // v0.66.0 its bar and its hands
        return;
    }
    use_on(best, pv.feet, kPlayer);
}

bool System::use_entity(int e, const float feet[3], int who) {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size() || !usable(e)) return false;
    use_on(e, feet, who);
    return true;
}

void System::use_on(int best, const float feet[3], int activator) {
    GameEvent ge;  // [SDK] player_use: userid, targetid
    ge.name = "player_use";
    ge.userid = 1;
    ge.targetid = best;
    ge.classname = str(ents_[static_cast<size_t>(best)].classname);
    ge.entityname = str(ents_[static_cast<size_t>(best)].targetname);
    events_.push_back(ge);
    Entity& en = ents_[static_cast<size_t>(best)];
    if (en.cls == Cls::Button) {
        press(best, activator);
    } else if (en.cls == Cls::ButtonTimed) {  // v0.66.0
        if (en.locked) locked_press(best, activator);
        else start_hold(best, activator);
    } else if (en.cls == Cls::TriggerFinale) {
        use_finale(best, activator);
    } else if (en.cls == Cls::Cabinet) {
        open_cabinet(best);
    } else if (en.cls == Cls::Door) {
        if (en.locked) fire(best, "OnLockedUse", activator);
        else start_move(best, en.target_frac > 0.5f ? 0.f : 1.f);
    } else if (en.cls == Cls::PropDoor || en.cls == Cls::DoorRotating) {
        if (en.locked) {
            door_sound(best, "_snd_locked");
            fire(best, "OnLockedUse", activator);
        } else if (en.target_angle != 0) {
            // [SDK] SF_DOOR_USE_CLOSES (8192) lets use close an open prop door; brush doors close on use.
            if (en.cls == Cls::DoorRotating || (en.spawnflags & 8192)) {
                record(best, "_close", std::string());  // v0.61.0
                en.target_angle = 0;
                door_sound(best, "_snd_unlocked");  // [SDK] OnUse: closing too
                en.moving = true;
                move_sound(best, true);
                fire(best, "OnClose", activator);
            }
        } else {
            opener_ = activator;
            open_away(best, feet);
            opener_ = kWorld;
        }
    }
}

void System::open_cabinet(int e) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls != Cls::Cabinet || en.opened) return;
    en.opened = true;
    record(e, "_cabinet", std::string());
    emit(e, "Doors.Medkit_Cabinet");  // [Bin]
    anim_cmds_.push_back({AnimCommand::Set, e, "Open"});  // [Data] its ACT_DOOR_OPEN sequence, which holds
}

void System::cabinet_used(int e) {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return;
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls != Cls::Cabinet || en.opened) return;
    en.opened = true;
    record(e, "_cabinet", std::string());
    anim_cmds_.push_back({AnimCommand::Set, e, "Open"});
}

std::vector<int> System::cabinets() const {
    std::vector<int> out;
    for (size_t i = 0; i < ents_.size(); ++i)
        if (ents_[i].cls == Cls::Cabinet && ents_[i].spawned && !ents_[i].killed) out.push_back(static_cast<int>(i));
    return out;
}

bool System::apply_net(int e, const char* input, const char* param) {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size() || !input || !*input) return false;
    struct Applying {  // v0.62.0 the host's own damage goes through here
        bool& f;
        explicit Applying(bool& b) : f(b) { f = true; }
        ~Applying() { f = false; }
    } applying(net_applying_);
    Entity& en = ents_[static_cast<size_t>(e)];
    const bool door = en.cls == Cls::PropDoor || en.cls == Cls::DoorRotating;
    if (input[0] == '_') {
        if (!strcmp(input, "_open") || !strcmp(input, "_openback")) {
            if (!door) return false;
            open_door(e, input[5] == 0);
        } else if (!strcmp(input, "_close")) {
            if (!door) return false;
            en.target_angle = 0;
            en.moving = true;
            move_sound(e, true);
        } else if (!strcmp(input, "_move")) {
            // v0.62.2 func_movelinear moves the same way (the host records both).
            if (en.cls != Cls::Door && en.cls != Cls::MoveLinear && en.cls != Cls::Plat) return false;
            start_move(e, static_cast<float>(atof(param)));
        } else if (!strcmp(input, "_press")) {
            if (en.cls != Cls::Button) return false;
            press(e, kWorld);
        } else if (!strcmp(input, "_timeup")) {  // v0.66.0 a held button is done: the bar goes
            if (en.cls != Cls::ButtonTimed) return false;
            for (size_t i = holds_.size(); i-- > 0;)
                if (holds_[i].entity == e) holds_.erase(holds_.begin() + static_cast<long>(i));
            if (keyi(e, "auto_disable", 0)) en.enabled = false;
        } else if (!strcmp(input, "_scavenge")) {  // v0.67.0 the counter of the cans
            int on = 0, score = 0, goal = 0;
            if (sscanf(param ? param : "", "%d %d %d", &on, &score, &goal) != 3 || score < 0 || score > 999 || goal < 0 || goal > 999) return false;
            scavenge_.on = on != 0;
            scavenge_.score = score;
            scavenge_.goal = goal;
        } else if (!strcmp(input, "_cabinet")) {
            if (en.cls != Cls::Cabinet) return false;
            open_cabinet(e);
        } else if (!strcmp(input, "_pound")) {
            door_sound(e, "_snd_pound");
        } else if (!strcmp(input, "_damage")) {
            const float a = static_cast<float>(atof(param));
            if (!(a > 0 && a < 1e7f)) return false;
            damage(e, a);
        } else {
            return false;
        }
        return true;
    }
    // The input's name, interned once ([Ours] at most 512 different names: a host can't
    // grow this without bound).
    Str in;
    for (const auto& n : net_names_)
        if (n.first == input) in = n.second;
    if (in.empty()) {
        if (net_names_.size() >= 512) return false;
        in = own(input);
        net_names_.push_back({input, in});
    }
    ++stats_.events_fired;
    if (!this->input(e, in, param ? param : "", kWorld, kWorld)) ignored(e, in);
    return true;
}

// v0.66.0 [Bin] CTriggerMultiple's own ("entireteam", server.dll 0x101fc320): is everybody of that team
// inside who lives and, without "allowincap", is on their feet? Nobody of it anywhere: no.
bool System::whole_team(const std::vector<int>& inside, int team, bool with_down) const {
    bool any = false;
    for (const Toucher& t : touchers_) {
        if (!t.player || t.team != team) continue;
        any = true;
        if (t.down && !with_down) continue;
        if (std::find(inside.begin(), inside.end(), t.id) == inside.end()) return false;
    }
    return any;
}

// [SDK] CBaseTrigger: who comes in (OnStartTouch, and OnStartTouchAll for the first), who goes (OnEndTouch,
// OnEndTouchAll after the last), each output with whoever it was as the activator. v0.66.0 the teammates and
// the infected each for themselves; before, the player alone stood for the team, and nothing noticed an
// infected (the vents, skylights and covers they come through stayed whole).
void System::touch(float dt, const PlayerView& pv, Effects* fx) {
    (void)dt;
    touchers_.clear();
    if (pv.present && pv.alive)
        touchers_.push_back({kPlayer, pv.feet, pv.mins, pv.maxs, 2, 0, true, pv.incapacitated, pv.model, pv.eye, pv.fwd, pv.health, pv.adrenaline, true, nullptr,
                             pv.weapon && ieq(Str{pv.weapon, static_cast<uint32_t>(strlen(pv.weapon))}, "weapon_gnome")});
    static const float kMins[2][3] = {{-16, -16, 0}, {-13, -13, 0}};
    static const float kMaxs[3][3] = {{16, 16, 71}, {13, 13, 71}, {16, 16, 36}};  // the last: crouched
    for (int i = 0; i < pv.other_count; ++i) {
        const Body& b = pv.others[i];
        const bool thin = b.radius < 16.f;
        touchers_.push_back({b.id, b.feet, kMins[thin], kMaxs[thin ? 1 : b.height < 60.f ? 2 : 0], b.team, b.cls, b.player, b.down, b.model, b.eye, b.fwd,
                             b.health, b.adrenaline, b.human, nullptr, b.gnome});
    }
    bool specials = false;
    for (const Toucher& t : touchers_) specials = specials || (t.team == 3 && t.player);
    if (inside_.size() < triggers_.size()) inside_.resize(triggers_.size());
    for (size_t k = 0; k < triggers_.size(); ++k) {
        const int e = triggers_[k];
        Entity& en = ents_[static_cast<size_t>(e)];
        std::vector<int>& had = inside_[k];
        std::vector<int>& in = inside_now_;
        in.clear();
        if (en.spawned && !en.killed && en.enabled && world_) {
            const bool infected_too = (en.spawnflags & 66u) || (specials && (en.spawnflags & 1u));
            float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
            // v1.0.6 [SDK] SF_TRIGGER_ALLOW_PHYSICS 8, and 64 for anything: what a survivor let go.
            const bool things = pv.loose_count > 0 && (en.spawnflags & 72u) && !en.detect.n;
            if (!touchers_.empty() || things) volume_bounds(en, lo, hi);
            const bool survivors = en.cls == Cls::TriggerEscape || en.cls == Cls::TriggerLaser;  // v0.66.0
            for (const Toucher& t : touchers_) {
                if (t.team == 3 && (!infected_too || survivors)) break;  // they come last
                if (t.feet[0] + t.mins[0] > hi[0] || t.feet[0] + t.maxs[0] < lo[0] || t.feet[1] + t.mins[1] > hi[1] || t.feet[1] + t.maxs[1] < lo[1] ||
                    t.feet[2] > hi[2] || t.feet[2] + t.maxs[2] < lo[2])
                    continue;
                // v0.62.9 [Bin] trigger_active_weapon_detect: only a survivor with that weapon in hand
                // (c1m2: the cola carried into the gun shop goes, and a new one stands outside).
                if (en.detect.n && (t.id != kPlayer || !ieq(en.detect, pv.weapon ? pv.weapon : ""))) continue;
                if (lets_touch(en, t) && in_volume(en, t.feet, t.mins, t.maxs)) in.push_back(t.id);
            }
            for (int i = 0; things && !survivors && i < pv.loose_count; ++i) {
                const Loose& l = pv.loose[i];
                bool apart = false;
                for (int a = 0; a < 3; ++a) apart = apart || l.at[a] + l.mins[a] > hi[a] || l.at[a] + l.maxs[a] < lo[a];
                if (apart) continue;
                Toucher t{l.id, l.at, l.mins, l.maxs, 0, 0, false, false, l.model};
                t.classname = l.classname;
                if (passes_filter(en.filter, t) && in_volume(en, l.at, l.mins, l.maxs)) in.push_back(l.id);
            }
        }
        if (in.empty() && had.empty()) {
            en.touching = false;
            continue;
        }
        if (en.detect.n) {
            if (had.empty()) {
                for (const Output& o : outputs_)
                    if (o.owner == e && ieq(o.input, "StripWeaponByClassname")) fx->strip = true;
                fire_output(e, "OnTouchedActiveWeapon");
            }
            had = in;
            en.touching = !in.empty();
            continue;
        }
        const int team = keyi(e, "entireteam", 0);
        const bool with_down = team && keyi(e, "allowincap", 0) != 0;
        const bool gnome = needs_gnome_ && e == rescue_trigger_;  // v1.0.6 (below)
        auto team_of = [&](int id) {
            for (const Toucher& t : touchers_)
                if (t.id == id) return static_cast<int>(t.team);
            return id == kPlayer || is_mate(id) ? 2 : is_loose(id) ? 0 : 3;
        };
        // Gone. (One switched off, or removed, forgets them without a word.)
        for (size_t i = had.size(); i-- > 0;) {
            const int id = had[i];
            if (std::find(in.begin(), in.end(), id) != in.end()) continue;
            const bool all = team && team_of(id) == team && whole_team(had, team, with_down);
            had.erase(had.begin() + static_cast<long>(i));
            if (en.cls == Cls::TriggerLook) en.value = -1;  // v0.66.0 [SDK] they look all over again
            if (!en.enabled || en.killed) continue;
            if (en.cls == Cls::TriggerHurt) {  // [SDK] CTriggerHurt::EndTouch: nobody gets through unhurt
                std::vector<int>& last = hurt_last_[e];
                if (std::find(last.begin(), last.end(), id) == last.end()) hurt_one(e, id, pv, fx);
            }
            fire(e, "OnEndTouch", id);
            if (had.empty()) fire(e, "OnEndTouchAll", id);
            if (all && !gnome && !whole_team(had, team, with_down)) fire(e, "OnEntireTeamEndTouch", id);
        }
        // Come in.
        for (const int id : in) {
            if (std::find(had.begin(), had.end(), id) != had.end()) continue;
            const bool ours = team && team_of(id) == team, all = ours && whole_team(had, team, with_down);
            had.push_back(id);
            fire(e, "OnStartTouch", id);
            if (had.size() == 1) fire(e, "OnStartTouchAll", id);
            if (ours && !all && !gnome && whole_team(had, team, with_down)) {
                if (log) {
                    char line[160], tn[64];
                    targetname(e, tn, sizeof tn);
                    snprintf(line, sizeof line, "trigger %s (model *%d): the entire team (%u) is inside", tn, en.model, static_cast<unsigned>(had.size()));
                    log(line);
                }
                fire(e, "OnEntireTeamStartTouch", id);
            }
        }
        if (gnome) {  // v1.0.6 [Bin] 0x10276a72 the rescue: the whole team, and one of them with the gnome in the hands
            int who = -1;
            for (const Toucher& t : touchers_)
                if (t.gnome && std::find(had.begin(), had.end(), t.id) != had.end()) who = t.id;
            const bool in_now = who != -1 && team && whole_team(had, team, with_down);
            if (in_now != gnome_in_) {
                gnome_in_ = in_now;
                fire(e, in_now ? "OnEntireTeamStartTouch" : "OnEntireTeamEndTouch", in_now ? who : had.empty() ? static_cast<int>(kPlayer) : had[0]);
                say("the rescue, trigger %d: the team %s", e, in_now ? "is inside, and has the gnome" : "or its gnome is out again");
            }
        }
        en.touching = !had.empty();
        if (!en.touching || !en.enabled || en.killed) continue;
        switch (en.cls) {
            case Cls::TriggerHurt:
            case Cls::TriggerPush: hurt_and_push(e, had, pv, fx); break;
            case Cls::TriggerOnce:
                fire(e, "OnTrigger", had[0]);
                removed(e);  // [SDK] after firing
                break;
            case Cls::TriggerMultiple:
                if (time_ >= en.next_time) {
                    fire(e, "OnTrigger", had[0]);
                    en.next_time = time_ + en.wait;
                }
                break;
            case Cls::TriggerLook: look_trigger(e, had); break;  // v0.66.0
            case Cls::TriggerMove:
            case Cls::TriggerLaser: {
                const uint8_t hold = en.cls == Cls::TriggerMove ? static_cast<uint8_t>(en.damage_type) : uint8_t{0};
                const bool laser = en.cls == Cls::TriggerLaser;
                for (const int id : had) {
                    if (id == kPlayer) {
                        fx->hold |= hold;
                        fx->laser |= laser;
                        continue;
                    }
                    for (int i = 0; i < pv.other_count; ++i) {
                        if (pv.others[i].id != id) continue;
                        Effects::Other o;
                        o.who = i;
                        o.hold = hold;
                        o.laser = laser;
                        fx->others.push_back(o);
                        break;
                    }
                }
                break;
            }
            default: break;
        }
    }
}

// v0.66.0 [SDK] CTriggerHurt, CTriggerPush, on everybody inside. What hurts looks every half second as
// long as somebody is in it, and hurts the first one to come in at once. What pushes gives a base velocity
// (move::push) every tick, or with spawnflag 128 one push to the first it meets. [Bin] the commons and the
// Witch run on a movement that knows no base velocity (ZombieBotLocomotion, server.dll 0x106d8bf4, never
// reads it): nothing pushes them.
void System::hurt_one(int e, int who, const PlayerView& pv, Effects* fx) {
    const Entity& en = ents_[static_cast<size_t>(e)];
    bool is_player = who == kPlayer;
    if (who == kPlayer) {
        fx->damage += en.damage * kHurtInterval;
        fx->damage_type |= en.damage_type;
    }
    if (is_loose(who)) fx->loose_hurt.push_back({who, en.damage * kHurtInterval, en.damage_type});  // v1.0.6
    for (int i = 0; i < pv.other_count && who != kPlayer; ++i) {
        if (pv.others[i].id != who) continue;
        Effects::Other o;
        o.who = i;
        o.damage = en.damage * kHurtInterval;
        o.damage_type = en.damage_type;
        fx->others.push_back(o);
        is_player = pv.others[i].player;
        break;
    }
    fire(e, is_player ? "OnHurtPlayer" : "OnHurt", who);
}

void System::hurt_and_push(int e, const std::vector<int>& in, const PlayerView& pv, Effects* fx) {
    Entity& en = ents_[static_cast<size_t>(e)];
    const bool hurts = en.cls == Cls::TriggerHurt, once = !hurts && (en.spawnflags & 128u);
    if (hurts && time_ < en.next_time) return;
    bool done = false;
    auto hit = [&](float* push, float* impulse) {
        if (once && done) return;
        for (int a = 0; a < 3; ++a) (once ? impulse : push)[a] += en.push[a];
        done = true;
    };
    for (const int id : in) {
        if (hurts) {
            hurt_one(e, id, pv, fx);
            continue;
        }
        if (id == kPlayer) {
            hit(fx->push, fx->impulse);
            continue;
        }
        for (int i = 0; i < pv.other_count; ++i) {
            if (pv.others[i].id != id || !pv.others[i].player) continue;
            Effects::Other o;
            o.who = i;
            hit(o.push, o.impulse);
            fx->others.push_back(o);
            break;
        }
    }
    if (once && done) kill_entity(e);
    if (!hurts) return;
    hurt_last_[e] = in;
    en.next_time = time_ + kHurtInterval;
    if (en.doubles) {  // [SDK] the "doubling with forgiveness" model
        if (!in.empty()) {
            en.damage = fminf(en.damage * 2.f, en.damage_cap);
            en.damage_until = time_ + kHurtForgives;
        } else if (time_ > en.damage_until) {
            en.damage = en.damage_first;
        }
    }
}

// ---- trains, and what turns on the spot (v0.66.0) ----------------------------------------

struct System::TrackEvents : track::Events {
    System* s;
    int train;
    TrackEvents(System* sys, int e) : s(sys), train(e) {}
    void passed(int node) override { s->fire(s->path_.nodes[static_cast<size_t>(node)].entity, "OnPass", train); }
    void started() override { s->fire(train, "OnStart", train); }
};

void System::set_up_rides() {
    path_ = track::Path();
    for (size_t i = 0; i < ents_.size(); ++i) {
        if (ents_[i].cls != Cls::PathTrack) continue;
        track::Node n;
        n.entity = static_cast<int>(i);
        memcpy(n.at, ents_[i].origin, sizeof n.at);
        n.speed = keyf(n.entity, "speed", 0);
        n.flags = ents_[i].spawnflags;
        path_.nodes.push_back(n);
    }
    // [SDK] "target" and "altpath": the first entity of that name, if it is a path_track.
    auto named = [&](const Str& name) {
        for (size_t j = 0; !name.empty() && j < ents_.size(); ++j)
            if (names_match(name, ents_[j].targetname)) return path_.find(static_cast<int>(j));
        return -1;
    };
    for (const char* k : {"altpath", "target"})  // the branches first: one does not come before its own node
        for (size_t n = 0; n < path_.nodes.size(); ++n) path_.link(static_cast<int>(n), named(key(path_.nodes[n].entity, k)), k[0] == 'a');
    for (Ride& r : rides_) r.run.node = named(key(r.entity, "target"));
    auto hang = [&](int top, std::vector<int>* parts) {
        for (size_t m = 0; m < models_.size(); ++m) {
            int e = model_entity_[m];
            for (int guard = 0; e >= 0 && e != top && guard < 16; ++guard) e = ents_[static_cast<size_t>(e)].parent;
            if (e == top && !(bm_[m].flags & vmapfmt::BM_TRIGGER)) parts->push_back(static_cast<int>(m));
        }
    };
    for (Ride& r : rides_) hang(r.entity, &r.parts);
    for (Turn& t : turns_) hang(t.entity, &t.parts);
    door_parts_.clear();
    for (int e : movers_) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (en.model < 0 || (en.cls != Cls::Door && en.cls != Cls::PropDoor && en.cls != Cls::DoorRotating && en.cls != Cls::Elevator)) continue;
        door_parts_.push_back({e, {}});
        hang(e, &door_parts_.back().second);
    }
}

const std::vector<int>& System::door_parts(int e) {
    for (const auto& d : door_parts_)
        if (d.first == e) return d.second;
    only_part_.assign(1, ents_[static_cast<size_t>(e)].model);  // made while the map runs
    return only_part_;
}

bool System::train_input(int e, const Str& in, const char* param) {
    for (Ride& r : rides_) {
        if (r.entity != e) continue;
        TrackEvents ev(this, e);
        const float v = static_cast<float>(atof(param));
        if (ieq(in, "StartForward")) r.run.start(path_, true, ev);
        else if (ieq(in, "StartBackward")) r.run.start(path_, false, ev);
        else if (ieq(in, "Stop")) r.run.stop();
        else if (ieq(in, "Toggle")) r.run.toggle(path_, ev);
        else if (ieq(in, "Resume")) r.run.resume(path_, ev);
        else if (ieq(in, "Reverse")) r.run.reverse(path_, ev);
        else if (ieq(in, "SetSpeed")) r.run.set_share(path_, v, ev);
        else if (ieq(in, "SetSpeedReal")) r.run.set_real(path_, v, ev);
        else if (ieq(in, "SetSpeedDir")) r.run.set_directed(path_, v, false, ev);
        else if (ieq(in, "SetSpeedDirAccel")) r.run.set_directed(path_, v, true, ev);
        else return false;
        return true;
    }
    return false;
}

void System::step_rides(float dt, const PlayerView& pv, Effects* fx) {
    for (Ride& r : rides_) {
        Entity& en = ents_[static_cast<size_t>(r.entity)];
        en.moving = false;
        if (en.killed || !en.spawned) continue;
        TrackEvents ev(this, r.entity);
        const float was[3] = {r.run.at[0], r.run.at[1], r.run.at[2]};
        r.run.think(path_, dt, ev);
        if (r.run.moving()) {
            const float t = r.run.step(dt);
            Xf by;
            for (int a = 0; a < 3; ++a) by.m[a * 4 + 3] = r.run.vel[a] * t;
            // [Bin] 0x101f3b60: held up, it hurts nobody ("dmg" is 0 on every map) but an infected, 500.
            en.moving = clear_way(r.entity, r.parts, by, nullptr, (en.spawnflags & track::kPlayerCannotBlock) != 0, keyf(r.entity, "dmg", 0),
                                  track::kBlockerDamage, pv, fx);
            if (en.moving) r.run.moved(path_, t, ev);
        }
        if (memcmp(was, r.run.at, sizeof was) == 0) continue;
        for (int a = 0; a < 3; ++a) en.pos[a] = r.run.at[a] - en.origin[a];
        changed(r.entity);
    }
}

bool System::turn_input(int e, const Str& in, const char* param) {
    for (Turn& t : turns_) {
        if (t.entity != e) continue;
        const bool was = t.run.speed != 0;
        if (ieq(in, "Start")) t.run.start();
        else if (ieq(in, "Stop")) t.run.stop();
        else if (ieq(in, "StartForward")) t.run.start_forward();
        else if (ieq(in, "StartBackward")) t.run.start_backward();
        else if (ieq(in, "Toggle")) t.run.toggle();
        else if (ieq(in, "Reverse")) t.run.reverse();
        else if (ieq(in, "SetSpeed")) t.run.set_share(static_cast<float>(atof(param)));
        else return false;
        turn_sound(t, was);
        return true;
    }
    return false;
}

// [SDK] its "message" plays as long as it turns: at "Volume" / 10 (the script's own volume does not
// count), a pitch of 99 at full speed. [Data] none of those with a sound speeds up by steps, so neither
// changes on the way.
void System::turn_sound(const Turn& t, bool was_turning) {
    const bool on = t.run.speed != 0;
    const Str name = key(t.entity, "message");
    if (on == was_turning || name.empty()) return;
    SoundCommand c;
    c.kind = on ? SoundCommand::Play : SoundCommand::Stop;
    c.entity = t.entity;
    c.name = str(name);
    position(t.entity, c.pos);
    const float v = keyf(t.entity, "volume", 10) / 10.f;
    c.volume = v != 0 ? fminf(v, 1.f) : 1.f;
    c.pitch = 99;
    c.exact = true;
    sound_cmds_.push_back(c);
}

void System::step_turns(float dt, const PlayerView& pv, Effects* fx) {
    for (Turn& t : turns_) {
        Entity& en = ents_[static_cast<size_t>(t.entity)];
        en.moving = false;
        if (en.killed || !en.spawned) continue;
        if (t.starts_at > 0 && time_ >= t.starts_at) {
            t.starts_at = 0;
            t.run.toggle();  // [SDK] used
            turn_sound(t, false);
        }
        if (!t.run.turning()) continue;
        const spin::Rotator before = t.run;
        const float from = en.angle, by = t.run.turn(dt);
        if (by == 0) continue;
        en.angle = remainderf(en.angle + by, 360.f);
        const Xf now = placed(en, local_xf(en));
        const float around[2] = {en.axis[1] * by, en.axis[2] * by};  // [SDK] whoever goes round with it turns
        if (!clear_way(t.entity, t.parts, compose(now, inverse(en.xf)), around, false, t.hurts, t.hurts, pv, fx)) {
            t.run = before;
            en.angle = from;
            continue;
        }
        en.moving = true;
        changed(t.entity);
    }
}

// [SDK] CPhysicsPushedEntities, as PhysicsPushMove and PhysicsPushRotate use it; the game's own
// [Bin] server.dll 0x101441a0. Everybody who stands on a mover, or whom it runs into, goes along with it
// as far as there is room; one who then is still inside something holds it up. `by`: the mover's step,
// as a movement of the world; `turned`: by so many degrees (pitch, yaw), null when it does not turn.
// `unblockable` (a train's spawnflag 512): the players go the whole way, through anything. False: held
// up, and nobody has moved; the one who does it (`holds`: its number in pv.others, -1 the player) takes `hurt`,
// or an infected `crush`.
bool System::clear_way(int mover, const std::vector<int>& parts, const Xf& by, const float* turned, bool unblockable, float hurt, float crush,
                       const PlayerView& pv, Effects* fx, int* holds) {
    if (!world_) return true;
    // Everything solid it is made of, before and after.
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (int m : parts) {
        if (!models_[static_cast<size_t>(m)].solid) continue;
        float a[3], b[3];
        world_->model_bounds(static_cast<uint32_t>(m), a, b);
        for (int c = 0; c < 8; ++c) {
            const float p[3] = {c & 1 ? b[0] : a[0], c & 2 ? b[1] : a[1], c & 4 ? b[2] : a[2]};
            float q[3];
            by.apply(p, q);
            for (int k = 0; k < 3; ++k) {
                lo[k] = fminf(lo[k], fminf(p[k], q[k]));
                hi[k] = fmaxf(hi[k], fmaxf(p[k], q[k]));
            }
        }
    }
    if (lo[0] > hi[0]) return true;  // nothing solid
    struct Pushed {
        int who;  // -1 the player, else its number in pv.others
        const float* f;
        const float *mn, *mx;
        int ground;
        bool is_player;
        uint32_t mask;
        float crush;  // what it takes when it holds the mover up
    };
    // v0.67.0 those that turn are put where they will be, while this looks (before, a body's box was turned back
    // instead, and a door cut up to a unit into whoever it passed).
    struct Ahead {
        const System& s;
        const std::vector<int>& parts;
        bool on = false;
        void place(const Xf& by) {
            on = true;
            for (int m : parts) {
                const ModelState& ms = s.models_[static_cast<size_t>(m)];
                if (ms.solid) s.world_->set_model(static_cast<uint32_t>(m), compose(by, ms.xf).m, true);
            }
        }
        ~Ahead() {
            for (size_t k = 0; on && k < parts.size(); ++k) {
                const ModelState& ms = s.models_[static_cast<size_t>(parts[k])];
                if (ms.solid) s.world_->set_model(static_cast<uint32_t>(parts[k]), ms.xf.m, true);
            }
        }
    } ahead{*this, parts};
    // Is it inside one of the parts, where they will be? For those that only slide, taking the body back by the
    // step is the same as taking the parts on.
    auto in_parts = [&](const Pushed& b, const float f[3]) {
        float at[3] = {f[0], f[1], f[2]};
        for (int k = 0; k < 3 && !turned; ++k) at[k] -= by.m[k * 4 + 3];
        for (int m : parts) {
            if (!models_[static_cast<size_t>(m)].solid) continue;
            float mn[3], mx[3];
            world_->model_bounds(static_cast<uint32_t>(m), mn, mx);
            if (at[0] + b.mn[0] > mx[0] || at[0] + b.mx[0] < mn[0] || at[1] + b.mn[1] > mx[1] || at[1] + b.mx[1] < mn[1] || at[2] + b.mn[2] > mx[2] ||
                at[2] + b.mx[2] < mn[2])
                continue;
            if (world_->box_in_model(static_cast<uint32_t>(m), at, b.mn, b.mx, b.mask)) return true;
        }
        return false;
    };
    auto world_trace = [&](const Pushed& b, const float from[3], const float to[3], coll::Trace* t) {  // without the parts
        for (int m : parts) world_->set_hidden(static_cast<uint32_t>(m), true);
        world_->trace(from, to, b.mn, b.mx, b.mask, t);
        for (int m : parts) world_->set_hidden(static_cast<uint32_t>(m), false);
    };
    auto valid = [&](const Pushed& b, const float f[3]) {
        if (in_parts(b, f)) return false;
        coll::Trace t;
        world_trace(b, f, f, &t);
        return !t.start_solid;
    };
    // The way from the middle of model `m` (after the step) to the body, level; false when it is there.
    auto level_way = [&](const Pushed& b, const float f[3], int m, float out[3]) {
        float mn[3], mx[3], c[3], q[3];
        world_->model_bounds(static_cast<uint32_t>(m), mn, mx);
        for (int k = 0; k < 3; ++k) c[k] = (mn[k] + mx[k]) * 0.5f;
        memcpy(q, c, sizeof q);
        if (!turned && std::find(parts.begin(), parts.end(), m) != parts.end()) by.apply(c, q);
        out[0] = f[0] + (b.mn[0] + b.mx[0]) * 0.5f - q[0];
        out[1] = f[1] + (b.mn[1] + b.mx[1]) * 0.5f - q[1];
        out[2] = 0;
        if (fabsf(out[0]) < 0.01f && fabsf(out[1]) < 0.01f) return false;
        const float len = sqrtf(out[0] * out[0] + out[1] * out[1]);
        out[0] /= len;
        out[1] /= len;
        return true;
    };
    float carry[3] = {0, 0, 0};
    bool turn_player = false, free = true;
    std::vector<Effects::Other> others;
    auto body = [&](const Pushed& b) {
        const float* f = b.f;
        for (int k = 0; k < 3; ++k)
            if (f[k] + b.mn[k] > hi[k] + 2.f || f[k] + b.mx[k] < lo[k]) return;
        if (turned && !ahead.on) ahead.place(by);
        const bool rides = b.ground >= 0 && std::find(parts.begin(), parts.end(), b.ground) != parts.end();
        if (!rides && !in_parts(b, f)) return;
        const bool goes = unblockable && b.is_player;
        // How far it is taken: with a step along, the step; with a turn, as the corner of its box goes
        // that lies to the back of the way (the game leaves the choice for the first body to chance).
        float along[3], to[3], p[3], q[3];
        for (int pass = 0; pass < 2; ++pass) {
            for (int k = 0; k < 3; ++k) p[k] = f[k] + (pass == 0 || !turned ? 0.f : along[k] < 0 ? b.mx[k] : b.mn[k]);
            by.apply(p, q);
            for (int k = 0; k < 3; ++k) along[k] = q[k] - p[k];
            if (!turned) break;
        }
        for (int k = 0; k < 3; ++k) to[k] = f[k] + along[k];
        bool ok = true;
        if (goes) {
            ok = valid(b, to);
            // A little to either side for the errors that add up; else through whatever is there.
            const Xf& root = ents_[static_cast<size_t>(mover)].xf;
            for (int i = 0; i < 4 && !ok; ++i) {
                float n[3];
                for (int k = 0; k < 3; ++k) n[k] = to[k] + root.m[k * 4 + (i >> 1)] * (i & 1 ? -0.5f : 0.5f);
                ok = valid(b, n);
                if (ok) memcpy(to, n, sizeof to);
            }
            ok = true;
        } else {
            coll::Trace t;
            world_trace(b, f, to, &t);
            const bool whole = t.fraction >= 1.f && !t.all_solid;
            if (!whole) memcpy(to, t.all_solid ? f : t.end, sizeof to);
            if (!whole || turned) ok = valid(b, to);
            float w[3], n[3];
            if (!ok && b.ground >= 0 && level_way(b, to, b.ground, w)) {  // [Bin] 16 units towards the middle of what it stands on
                for (int k = 0; k < 3; ++k) n[k] = to[k] - 16.f * w[k];
                ok = valid(b, n);
                if (ok) memcpy(to, n, sizeof to);
            }
            if (!ok && b.is_player && ents_[static_cast<size_t>(mover)].model >= 0 && level_way(b, f, ents_[static_cast<size_t>(mover)].model, w)) {
                // [Bin] 0x102d74a0: a player walks 18 units out of the mover's way, up a step if there is one.
                for (const float up : {0.f, 18.f}) {
                    float a[3] = {f[0], f[1], f[2] + up};
                    if (up > 0) {
                        world_trace(b, f, a, &t);
                        memcpy(a, t.end, sizeof a);
                    }
                    for (int k = 0; k < 3; ++k) n[k] = a[k] + 18.f * w[k];
                    world_trace(b, a, n, &t);
                    memcpy(n, t.end, sizeof n);
                    if (up > 0) {
                        const float down[3] = {n[0], n[1], n[2] - (a[2] - f[2])};
                        world_trace(b, n, down, &t);
                        memcpy(n, t.end, sizeof n);
                    }
                    ok = valid(b, n);
                    if (ok) {
                        memcpy(to, n, sizeof to);
                        break;
                    }
                }
            }
        }
        Effects::Other o;
        o.who = b.who;
        if (!ok) {
            free = false;
            if (holds) *holds = b.who;
            o.damage = b.crush;
            o.damage_type = kDmgCrush;
            if (o.damage <= 0) return;
            if (b.who < 0) {
                fx->damage += o.damage;
                fx->damage_type |= o.damage_type;
            } else {
                fx->others.push_back(o);
            }
            return;
        }
        // What it stands on carries it already.
        by.apply(f, q);
        for (int k = 0; k < 3; ++k) o.carry[k] = to[k] - (rides ? q[k] : f[k]);
        if (turned) {
            o.turn[0] = b.is_player ? turned[0] : 0.f;
            o.turn[1] = turned[1];
        }
        if (o.carry[0] == 0 && o.carry[1] == 0 && o.carry[2] == 0 && !turned) return;
        if (b.who < 0) {
            memcpy(carry, o.carry, sizeof carry);
            turn_player = turned != nullptr;
        } else {
            others.push_back(o);
        }
    };
    if (pv.present && pv.alive) body({-1, pv.feet, pv.mins, pv.maxs, pv.ground_model, true, vmapfmt::MASK_PLAYERSOLID, hurt});
    for (int i = 0; i < pv.other_count && free; ++i) {
        const Body& b = pv.others[i];
        const float mn[3] = {-b.radius, -b.radius, 0}, mx[3] = {b.radius, b.radius, b.height};
        body({i, b.feet, mn, mx, b.ground, b.player, b.player ? vmapfmt::MASK_PLAYERSOLID : vmapfmt::MASK_NPCSOLID, b.team == 3 ? crush : hurt});
    }
    if (!free) return false;
    for (int k = 0; k < 3; ++k) fx->carry[k] += carry[k];
    if (turn_player) {
        fx->turn[0] += turned[0];
        fx->turn[1] += turned[1];
    }
    fx->others.insert(fx->others.end(), others.begin(), others.end());
    return true;
}

// v0.67.0 [Bin] 0x100e5f70: where a lift is `t` seconds after it set out: it gathers speed evenly, runs at `most`, and brakes
// as evenly, but is there with a small jolt once it would have been without braking.
static float lift_place(float t, float from, float to, float v0, float most, float accel, float* speed) {
    *speed = 0;
    if (t <= 0 || most <= 0 || accel <= 0) return from;
    const float v = from > to ? -most : most, gather = most / accel;
    if (t <= gather) {
        *speed = t / gather * v;
        return from + (v0 + *speed) * 0.5f * t;
    }
    const float first = from + (v0 + v) * 0.5f * gather, z = first + v * (t - gather), brake = v * 0.5f * gather;
    if (v > 0 ? z >= to : z <= to) return to;
    if (fabsf(to - z) >= fabsf(brake)) {
        *speed = v;
        return z;
    }
    const float at = to - brake, since = t - gather - (at - first) / v;
    if (since >= gather) return to;
    *speed = (1.f - since / gather) * v;
    return at + (v + *speed) * 0.5f * since;
}

// [Bin] 0x100e4fc0.
void System::send_lift(int e, float z) {
    Entity& en = ents_[static_cast<size_t>(e)];
    en.from_z = en.pos[2];
    en.dest_z = z - en.origin[2] - (en.world[2] - en.pos[2]);
    en.from_vel = en.vel;
    en.start_at = time_ + kElevatorMoveDelay;
    en.there_at = -1;
    if (!en.moving) move_sound(e, true);
    en.moving = true;
}

// v1.0.6 Those who do not stand on the car. [Bin] server.dll 0x100e4090: a common or a Witch whose box meets the car's,
// 71 units longer at the top and at the bottom, goes up or down with it as far as it does in this step, when there is
// room. A player does not: the movement code ("ElevatorPushPlayer", client.dll 0x10103f50) looks at every lift's parts,
// and one that would run into the player's box takes it along from where they touch. So the ceiling of a car on its way
// down pushes whoever jumps in it. (Before, it came down through them.)
void System::take_along(int car, float by, const PlayerView& pv, Effects* fx) {
    const Entity& en = ents_[static_cast<size_t>(car)];
    if (!world_ || by == 0 || en.model < 0) return;
    constexpr float kReach = 71.f;
    const std::vector<int>& parts = door_parts(car);
    float lo[3], hi[3];
    world_->model_bounds(static_cast<uint32_t>(en.model), lo, hi);
    lo[2] -= kReach;
    hi[2] += kReach;
    auto goes = [&](const float f[3], const float mn[3], const float mx[3], int ground, bool player) {
        if (ground >= 0 && std::find(parts.begin(), parts.end(), ground) != parts.end()) return 0.f;  // carried already (update, model_carry)
        for (int k = 0; k < 3 && !player; ++k)
            if (f[k] + mn[k] > hi[k] || f[k] + mx[k] < lo[k]) return 0.f;
        float dz = player ? 0.f : by;
        const float back[3] = {f[0], f[1], f[2] - by};  // to the car, they come to it
        for (size_t k = 0; player && k < parts.size(); ++k) {
            if (!models_[static_cast<size_t>(parts[k])].solid) continue;
            float a[3], b[3];
            world_->model_bounds(static_cast<uint32_t>(parts[k]), a, b);
            const float reach = fabsf(by) + 1.f;
            if (f[0] + mn[0] > b[0] || f[0] + mx[0] < a[0] || f[1] + mn[1] > b[1] || f[1] + mx[1] < a[1] || f[2] + mn[2] > b[2] + reach || f[2] + mx[2] < a[2] - reach) continue;
            coll::Trace t;
            world_->trace_model(static_cast<uint32_t>(parts[k]), f, back, mn, mx, &t);
            const float d = t.start_solid ? 0.f : by * (1.f - t.fraction);
            if (fabsf(d) > fabsf(dz)) dz = d;
        }
        if (dz == 0) return 0.f;
        // Only what does not go along can be in the way.
        const float to[3] = {f[0], f[1], f[2] + dz};
        coll::Trace t;
        for (int m : parts) world_->set_hidden(static_cast<uint32_t>(m), true);
        world_->trace(player ? f : to, to, mn, mx, player ? vmapfmt::MASK_PLAYERSOLID : vmapfmt::MASK_NPCSOLID, &t);
        for (int m : parts) world_->set_hidden(static_cast<uint32_t>(m), false);
        return t.start_solid ? 0.f : player ? t.end[2] - f[2] : dz;
    };
    if (pv.present && pv.alive) fx->carry[2] += goes(pv.feet, pv.mins, pv.maxs, pv.ground_model, true);
    for (int i = 0; i < pv.other_count; ++i) {
        const Body& b = pv.others[i];
        const float mn[3] = {-b.radius, -b.radius, 0}, mx[3] = {b.radius, b.radius, b.height};
        const float dz = goes(b.feet, mn, mx, b.ground, b.player);
        if (dz == 0) continue;
        Effects::Other o;
        o.who = i;
        o.carry[2] = dz;
        fx->others.push_back(o);
    }
}

void System::step_movers(float dt, const PlayerView& pv, Effects* fx) {
    for (int e : movers_) {
        Entity& en = ents_[static_cast<size_t>(e)];
        if (!en.moving || en.killed) continue;
        changed(e);  // v0.63.3 it moves
        if (en.cls == Cls::Elevator) {  // v0.67.0 [Bin] 0x100e4090
            if (time_ < en.start_at) continue;
            float z = lift_place(static_cast<float>(time_ - en.start_at), en.from_z, en.dest_z, en.from_vel, en.speed, en.accel, &en.vel);
            if (en.from_z == en.dest_z || (en.from_z > en.dest_z ? z <= en.dest_z : z >= en.dest_z)) {
                z = en.dest_z;
                en.vel = 0;
                if (en.there_at < 0) en.there_at = time_;
            }
            const float base = en.world[2] - en.pos[2];  // what it hangs on has moved so far
            take_along(e, z - en.pos[2], pv, fx);
            en.pos[2] = z;
            if (en.there_at < 0 || time_ < en.there_at + kElevatorMoveDelay) continue;
            // It says so as long after it stands as it waited before it went (0x100e5750).
            en.moving = false;
            en.there_at = -1;
            move_sound(e, false);
            const float at = en.origin[2] + base + z;
            if (en.has_top && at >= en.top_z - 0.01f) fire(e, "OnReachedTop", kWorld);
            else if (en.has_bottom && at <= en.bottom_z + 0.01f) fire(e, "OnReachedBottom", kWorld);
            else if (en.floor >= 0) fire(en.floor, "OnReachedFloor", kWorld);
            continue;
        }
        if (en.cls == Cls::PropDoor || en.cls == Cls::DoorRotating) {
            // Angular movers at constant speed (degrees per second). [SDK] AngularMove
            const float step = (en.speed > 0 ? en.speed : 100.f) * dt;
            const bool arrive = fabsf(en.target_angle - en.angle) <= step;
            const float next = arrive ? en.target_angle : en.angle + (en.target_angle > en.angle ? step : -step);
            if (door_blocked(e, next, en.frac, pv, fx)) continue;
            if (arrive) {
                en.angle = en.target_angle;
                en.moving = false;
                if (en.forcing) changed(e);
                en.forcing = false;
                en.close_tries = 0;
                move_sound(e, false);
                fire(e, en.angle == 0 ? "OnFullyClosed" : "OnFullyOpen", kWorld);
                const float delay = en.cls == Cls::PropDoor ? en.return_delay : ((en.spawnflags & 32) ? -1.f : en.wait);
                if (en.angle != 0 && delay >= 0) {  // [SDK] returns after its delay
                    Event ev;
                    ev.time = time_ + delay;
                    ev.seq = seq_++;
                    ev.only = e;
                    ev.input = own("Close");
                    ev.activator = ev.caller = e;
                    queue_.push_back(ev);
                }
            } else {
                en.angle += en.target_angle > en.angle ? step : -step;
            }
            continue;
        }
        // Linear movers at constant speed. [SDK] LinearMove
        const float span = en.travel > 0 ? en.travel : 1.f;
        const float df = en.speed * dt / span;
        if (en.cls == Cls::Door) {
            const float next = fabsf(en.target_frac - en.frac) <= df ? en.target_frac : en.frac + (en.target_frac > en.frac ? df : -df);
            if (door_blocked(e, en.angle, next, pv, fx)) continue;
        }
        if (fabsf(en.target_frac - en.frac) <= df) {
            en.frac = en.target_frac;
            en.moving = false;
        } else {
            en.frac += en.target_frac > en.frac ? df : -df;
        }
        for (int a = 0; a < 3; ++a) en.pos[a] = en.pos1[a] + (en.pos2[a] - en.pos1[a]) * en.frac;
        if (!en.moving && en.cls == Cls::Button) {  // v0.66.0
            button_there(e);
            continue;
        }
        if (!en.moving) {
            move_sound(e, false);
            if (en.frac >= 1.f) fire(e, "OnFullyOpen", kWorld);
            else if (en.frac <= 0.f) fire(e, "OnFullyClosed", kWorld);
            // [SDK] a door with a wait closes again after it (unless it is a toggle door, 32).
            if (en.cls == Cls::Door && en.frac >= 1.f && en.wait >= 0 && !(en.spawnflags & 32)) {
                Event ev;
                ev.time = time_ + en.wait;
                ev.seq = seq_++;
                ev.only = e;
                ev.input = own("Close");
                ev.activator = ev.caller = e;
                queue_.push_back(ev);
            }
        }
    }
}

// v1.1.0 [Bin] rtti: CPhysicsProp (prop_physics, _multiplayer, _override, _respawnable), CCarProp, CFuelBarrelProp; CPhysBox.
bool System::physics_class(const char* c, size_t n) {
    Str s;
    s.p = c, s.n = static_cast<uint32_t>(n);
    return istarts(s, "prop_physics") || ieq(s, "prop_car_alarm") || ieq(s, "prop_fuel_barrel") || istarts(s, "func_physbox");
}

void System::body_place(int e, const float placed[12], float out[12]) const {
    Xf p;
    memcpy(p.m, placed, sizeof p.m);
    const Xf now = compose(ents_[static_cast<size_t>(e)].xf, p);
    memcpy(out, now.m, sizeof now.m);
}

void System::set_body(int e, const float now[12], const float placed[12]) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.body < 0) en.body = static_cast<int>(bodies_.size()), bodies_.emplace_back();
    Xf n, p;
    memcpy(n.m, now, sizeof n.m);
    memcpy(p.m, placed, sizeof p.m);
    bodies_[static_cast<size_t>(en.body)] = compose(n, inverse(p));
    if (en.hang >= 0) bodies_[static_cast<size_t>(en.body)] = compose(inverse(hangs_[static_cast<size_t>(en.hang)].now), bodies_[static_cast<size_t>(en.body)]);  // (let go of again)
    changed(e);
}

void System::crash(int e, float amount, int by) {
    const int was = attacker_;
    attacker_ = by;
    damage(e, amount, kDmgCrush);
    attacker_ = was;
}

Xf System::local_xf(const Entity& en) const {
    if (en.body >= 0) return bodies_[static_cast<size_t>(en.body)];  // v1.1.0
    // Own placement: turned about the origin (doors), then moved by pos.
    Xf l;
    if (en.angle != 0) {
        float R[9];
        axis_rotation(en.axis, en.angle, R);
        for (int r = 0; r < 3; ++r) {
            for (int k = 0; k < 3; ++k) l.m[r * 4 + k] = R[r * 3 + k];
            l.m[r * 4 + 3] = en.origin[r] + en.pos[r] - (R[r * 3] * en.origin[0] + R[r * 3 + 1] * en.origin[1] + R[r * 3 + 2] * en.origin[2]);
        }
    } else {
        for (int r = 0; r < 3; ++r) l.m[r * 4 + 3] = en.pos[r];
    }
    return en.rest >= 0 ? compose(rests_[static_cast<size_t>(en.rest)], l) : l;
}

// v0.66.4 A physics prop's instance in the map file is where the converter let it come to rest (settle.h). What
// is attached to it goes with it, as when it falls in the game: a car's glass, light bar, sprites and beams.
void System::set_up_rests() {
    rests_.clear();
    std::vector<int> of(ents_.size(), -1);
    for (Entity& en : ents_) {
        en.rest = -1;
        const size_t p = static_cast<size_t>(en.parent);
        if (en.parent < 0 || !ents_[p].prop_count || key(en.parent, "_settled").empty()) continue;
        if (of[p] < 0) {
            Xf now;
            memcpy(now.m, pinst_[prop_index_[ents_[p].first_prop]].xform, sizeof now.m);
            of[p] = static_cast<int>(rests_.size());
            rests_.push_back(compose(now, inverse(spawn_place(ents_[p]))));
        }
        en.rest = of[p];
    }
}

// v0.67.0 [Bin] server.dll: how long a prop door that is held up waits before it turns back (z_door_retry_interval),
// how often it tries to shut before it does so through everybody (sv_prop_door_max_close_attempts), and what a common
// takes that is caught in a saferoom door.
constexpr float kDoorRetry = 1.f, kDoorCrush = 25.f;
constexpr int kDoorTries = 8;

// [Bin] Every door is a pusher, a prop door too (0x101a079d sets the move type), so it takes along whoever is in its
// way, as far as there is room (clear_way). When there is none it is held up. A brush door (0x100a61c0) then hurts by
// its "dmg" and turns back at once, with every door of its name, if it has a wait of 0 or more and is not
// "forceclosed"; else it stays. A prop door (0x1019bdb0, 0x101ab1b0) stays for a second and then goes the other way:
// open again, away from whoever is there, or shut; at the eighth try to shut it stops being solid until it is.
// Before v0.67.0 a door stopped at the bots and the infected but went through one it had touched, into the wall with it.
bool System::door_blocked(int e, float angle, float frac, const PlayerView& pv, Effects* fx) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (!world_ || en.model < 0 || !en.solid || en.forcing) return false;
    const bool prop = en.cls == Cls::PropDoor, slides = en.cls == Cls::Door;
    const bool closing = slides ? en.target_frac < en.frac : en.target_angle == 0.f;
    // Where it would be.
    const float a0 = en.angle, f0 = en.frac, p0[3] = {en.pos[0], en.pos[1], en.pos[2]};
    en.angle = angle;
    en.frac = frac;
    for (int a = 0; a < 3 && slides; ++a) en.pos[a] = en.pos1[a] + (en.pos2[a] - en.pos1[a]) * frac;
    const Xf by = compose(placed(en, local_xf(en)), inverse(en.xf));
    en.angle = a0;
    en.frac = f0;
    for (int a = 0; a < 3; ++a) en.pos[a] = p0[a];
    const float around[2] = {en.axis[1] * (angle - a0), en.axis[2] * (angle - a0)};
    int who = kNoBody;
    const bool free = clear_way(e, door_parts(e), by, slides ? nullptr : around, false, 0, 0, pv, fx, &who);
    const int id = who == kNoBody ? kNoBody : who < 0 ? kPlayer : pv.others[who].id;
    if (en.held_by != id) {
        if (en.held_by != kNoBody) fire(e, closing ? "OnUnblockedClosing" : "OnUnblockedOpening", kWorld);  // [SDK] EndBlocked
        if (id != kNoBody) {                                                                               // [SDK] StartBlocked
            fire(e, closing ? "OnBlockedClosing" : "OnBlockedOpening", id);
            en.retry_at = time_ + kDoorRetry;
        }
        en.held_by = id;
    }
    if (free) return false;
    if (follower_) return true;  // the host turns it back
    const Body* const b = who < 0 ? nullptr : &pv.others[who];
    const float hurts = !prop ? keyf(e, "dmg", 0) : closing && b && b->team == 3 && !b->player && ieq(en.classname, "prop_door_rotating_checkpoint") ? kDoorCrush : 0.f;
    if (hurts > 0) {
        if (b) {
            Effects::Other o;
            o.who = who;
            o.damage = hurts;
            o.damage_type = kDmgCrush;
            fx->others.push_back(o);
        } else {
            fx->damage += hurts;
            fx->damage_type |= kDmgCrush;
        }
    }
    if (!prop) {
        if (!en.force_closed && en.wait >= 0) turn_back(e);
        if (!en.force_closed && !en.targetname.empty())
            for (int d : movers_) {
                const Entity& o = ents_[static_cast<size_t>(d)];
                if (d != e && (o.cls == Cls::Door || o.cls == Cls::DoorRotating) && o.spawned && !o.killed && o.wait >= 0 && names_match(en.targetname, o.targetname)) turn_back(d);
            }
        return true;
    }
    if (time_ < en.retry_at) return true;
    en.retry_at = time_ + kDoorRetry;
    if (!closing) {
        close_door(e, kWorld);
    } else if (++en.close_tries >= kDoorTries) {
        en.forcing = true;
        changed(e);
        say("entities: door %d shuts through whoever holds it", e);
    } else {
        open_away(e, b ? b->feet : pv.feet, b ? b->player : true);
    }
    return true;
}

// [SDK] CBaseDoor: one that goes down goes up again; any other goes down.
void System::turn_back(int e) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls == Cls::Door) {
        start_move(e, en.moving && en.target_frac < en.frac ? 1.f : 0.f);
    } else if (en.moving && en.target_angle == 0.f) {
        open_door(e, (en.angle >= 0) == (en.distance >= 0));  // to the side it is on
    } else if (en.angle != 0) {
        close_door(e, kWorld);
    }
}

void System::close_door(int e, int activator) {
    Entity& en = ents_[static_cast<size_t>(e)];
    record(e, "_close", std::string());  // v0.61.0
    en.target_angle = 0;
    en.moving = true;
    move_sound(e, true);
    fire(e, "OnClose", activator);
}

// [Bin] 0x101a2b90 (CheckDoorClear): is anybody but its opener, or anything solid that is no part of the world itself,
// in the box round the leaf shut and the leaf open that way?
bool System::swing_clear(int e, bool forward, const float opener[3]) const {
    const Entity& en = ents_[static_cast<size_t>(e)];
    float R[9], lo[3], hi[3];
    axis_rotation(en.axis, forward ? en.distance : -en.distance, R);
    memcpy(lo, bm_[en.model].bounds_min, sizeof lo);
    memcpy(hi, bm_[en.model].bounds_max, sizeof hi);
    float open[2][3] = {{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
    for (int c = 0; c < 8; ++c) {
        const float p[3] = {(c & 1 ? hi : lo)[0] - en.origin[0], (c & 2 ? hi : lo)[1] - en.origin[1], (c & 4 ? hi : lo)[2] - en.origin[2]};
        for (int r = 0; r < 3; ++r) {
            const float q = en.origin[r] + R[r * 3] * p[0] + R[r * 3 + 1] * p[1] + R[r * 3 + 2] * p[2];
            open[0][r] = fminf(open[0][r], q);
            open[1][r] = fmaxf(open[1][r], q);
        }
    }
    for (int a = 0; a < 3; ++a) {
        lo[a] = fminf(lo[a], open[0][a]) + en.world[a];
        hi[a] = fmaxf(hi[a], open[1][a]) + en.world[a];
    }
    for (const Hull& n : about_) {
        if (fabsf(n.feet[0] - opener[0]) < 1.f && fabsf(n.feet[1] - opener[1]) < 1.f && fabsf(n.feet[2] - opener[2]) < 1.f) continue;
        if (n.lo[0] < hi[0] && n.hi[0] > lo[0] && n.lo[1] < hi[1] && n.hi[1] > lo[1] && n.lo[2] < hi[2] && n.hi[2] > lo[2]) return false;
    }
    const float at[3] = {0, 0, 0};
    for (size_t m = 0; world_ && m < models_.size(); ++m) {
        if (!models_[m].solid || !world_->model_solid(static_cast<uint32_t>(m))) continue;  // (no fog, no rain)
        int o = model_entity_[m];
        for (int guard = 0; o >= 0 && o != e && guard < 16; ++guard) o = ents_[static_cast<size_t>(o)].parent;
        if (o == e) continue;
        float a[3], b[3];
        world_->model_bounds(static_cast<uint32_t>(m), a, b);
        if (a[0] > hi[0] || b[0] < lo[0] || a[1] > hi[1] || b[1] < lo[1] || a[2] > hi[2] || b[2] < lo[2]) continue;
        if (world_->box_in_model(static_cast<uint32_t>(m), at, lo, hi, vmapfmt::MASK_SOLID)) return false;
    }
    return true;
}

bool System::lift(int e, float mn[3], float mx[3], std::vector<float>* floors) const {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return false;
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls != Cls::Elevator || en.model < 0) return false;
    memcpy(mn, bm_[en.model].bounds_min, 12);
    memcpy(mx, bm_[en.model].bounds_max, 12);
    floors->clear();
    auto add = [&](float z) {
        for (float f : *floors)
            if (fabsf(f - z) < 16.f) return;
        floors->push_back(z);
    };
    if (en.has_top) add(en.top_z);
    if (en.has_bottom) add(en.bottom_z);
    for (size_t i = 0; i < ents_.size(); ++i) {
        const Entity& f = ents_[i];
        if (!ieq(f.classname, "info_elevator_floor")) continue;
        if (f.origin[0] >= mn[0] && f.origin[0] <= mx[0] && f.origin[1] >= mn[1] && f.origin[1] <= mx[1]) add(f.origin[2]);
    }
    return floors->size() >= 2;
}

bool System::settle_prop(int e) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (!world_ || !en.spawned || en.killed || !en.solid || en.parent >= 0 || !en.prop_count) return false;
    if (!physics_class(en.classname.p, en.classname.n)) return false;
    const vmapfmt::PropInstance& pi = pinst_[prop_index_[en.first_prop]];
    // The box it takes up where it is now, a unit smaller all round so that what stands beside
    // it does not hold it up.
    float lo[3], hi[3];
    for (int a = 0; a < 3; ++a) {
        lo[a] = pi.bounds_min[a] + en.pos[a];
        hi[a] = pi.bounds_max[a] + en.pos[a];
    }
    Xf at;
    for (int a = 0; a < 3; ++a) at.m[a * 4 + 3] = en.pos[a];
    if (en.model >= 0) world_->set_model(static_cast<uint32_t>(en.model), at.m, false);  // not onto itself
    int with[coll::World::kMaxSkip], n = 0;  // v1.1.0 ... nor onto what goes with it (a car's glass)
    if (en.has_children)
        for (size_t k = 0; k < ents_.size() && n < coll::World::kMaxSkip; ++k)
            if (ents_[k].model >= 0 && carrier(static_cast<int>(k)) == e) with[n++] = ents_[k].model;
    world_->skip(with, n);
    bool moved = false;
    // The whole box; where something else is in that already, its middle.
    for (const float part : {1.f, 0.25f}) {
        const float h[2] = {fmaxf((hi[0] - lo[0]) * 0.5f * part - 1.f, 0.f), fmaxf((hi[1] - lo[1]) * 0.5f * part - 1.f, 0.f)};
        const float mins[3] = {-h[0], -h[1], 0}, maxs[3] = {h[0], h[1], 1};
        const float from[3] = {(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, lo[2] + 1.f};
        const float to[3] = {from[0], from[1], lo[2] - 2048.f};
        coll::Trace t;
        world_->trace(from, to, mins, maxs, vmapfmt::MASK_SOLID, &t);
        if (t.start_solid) continue;
        if (t.fraction < 1.f && t.end[2] < lo[2] - 0.1f) {
            en.pos[2] += t.end[2] - lo[2];
            moved = true;
            changed(e);
        }
        break;
    }
    world_->skip(nullptr, 0);
    at.m[11] = en.pos[2];
    if (en.model >= 0) world_->set_model(static_cast<uint32_t>(en.model), at.m, true);
    return moved;
}

void System::settle_props() {
    std::vector<Str> held;  // what the constraints hold
    std::vector<std::pair<float, int>> order;
    for (size_t i = 0; i < ents_.size(); ++i) {
        const int e = static_cast<int>(i);
        for (const char* k : {"attach1", "attach2"}) {
            const Str v = key(e, k);
            if (!v.empty()) held.push_back(v);
        }
        const Entity& en = ents_[i];
        // v0.62.9 the converter let it come to rest already (settle.h). [SDK] a damage or force
        // needed to enable its motion: it stays as well.
        if (!key(e, "_settled").empty() || keyf(e, "damagetoenablemotion", 0) > 0 || keyf(e, "forcetoenablemotion", 0) > 0) continue;
        if (en.prop_count && !(en.spawnflags & (1u | 8u)) && physics_class(en.classname.p, en.classname.n))
            order.push_back({pinst_[prop_index_[en.first_prop]].bounds_min[2], e});
    }
    // From the lowest up: what stands on another comes down after it.
    std::sort(order.begin(), order.end());
    unsigned moved = 0;
    for (const auto& o : order) {
        bool stays = false;
        for (const Str& h : held) stays = stays || names_match(h, ents_[static_cast<size_t>(o.second)].targetname);
        if (!stays && settle_prop(o.second)) ++moved;
    }
    say("entities: %u of %u awake physics props came down onto what is under them", moved, static_cast<unsigned>(order.size()));
}

void System::update_world_offsets() {
    // v0.62.8 the areaportal windows find their target and background models once (Activate).
    if (window_of_.size() != models_.size()) {
        window_of_.assign(models_.size(), -1);
        window_bg_.assign(models_.size(), -1);
        for (size_t i = 0; i < ents_.size(); ++i) {
            Entity& w = ents_[i];
            if (w.cls != Cls::AreaPortalWindow) continue;
            w.window_model = -1;
            auto named = [&](const char* k) {  // the first entity of that key's name
                const Str v = key(static_cast<int>(i), k);
                if (v.empty()) return -1;
                for (size_t j = 0; j < ents_.size(); ++j)
                    if (names_match(v, ents_[j].targetname)) return static_cast<int>(j);
                return -1;
            };
            const int t = named("target");
            if (t >= 0 && ents_[static_cast<size_t>(t)].model >= 0) {
                w.window_model = ents_[static_cast<size_t>(t)].model;
                window_of_[static_cast<size_t>(w.window_model)] = static_cast<int>(i);
            }
            const int b = named("BackgroundBModel");
            if (b >= 0 && ents_[static_cast<size_t>(b)].model >= 0) {
                w.window_background = ents_[static_cast<size_t>(b)].model;
                window_bg_[static_cast<size_t>(w.window_background)] = static_cast<int>(i);
            }
        }
    }
    if (ent_models_first_.size() != ents_.size() + 1 && window_of_.size() == models_.size()) {
        // v0.63.3 which brush models' states each entity decides: its own, and those of the
        // areaportal windows it is (target and background).
        std::vector<uint32_t> n(ents_.size() + 1, 0);
        auto each = [&](auto f) {
            for (size_t m = 0; m < models_.size(); ++m) {
                if (model_entity_[m] >= 0) f(model_entity_[m], m);
                if (window_of_[m] >= 0) f(window_of_[m], m);
                if (window_bg_[m] >= 0) f(window_bg_[m], m);
            }
        };
        each([&](int e, size_t) { ++n[static_cast<size_t>(e) + 1]; });
        for (size_t e = 1; e < n.size(); ++e) n[e] += n[e - 1];
        ent_models_first_ = n;
        ent_models_.assign(n.back(), -1);
        each([&](int e, size_t m) { ent_models_[n[static_cast<size_t>(e)]++] = static_cast<int>(m); });
        offsets_full_ = true;
    }
    if (changed_flag_.size() < ents_.size()) changed_flag_.resize(ents_.size(), 0);
    if (offsets_full_ || offsets_always_ || offsets_loop_ || offsets_reference_ || !started_) {
        for (Entity& en : ents_) en.xf = en.hang >= 0 ? placed(en, local_xf(en)) : local_xf(en);
        // Children follow their parent (parents first).
        for (int e : order_) {
            Entity& en = ents_[static_cast<size_t>(e)];
            if (en.hang < 0) en.xf = compose(ents_[static_cast<size_t>(en.parent)].xf, en.xf);
        }
        for (Entity& en : ents_) {
            float o[3];
            en.xf.apply(en.origin, o);
            for (int a = 0; a < 3; ++a) en.world[a] = o[a] - en.origin[a];
        }
        for (size_t m = 0; m < models_.size(); ++m) set_model_state(m);
        for (const Entity& en : ents_) set_prop_states(en);
        for (int e : changed_list_) changed_flag_[static_cast<size_t>(e)] = 0;
        changed_list_.clear();
        offsets_full_ = false;
        offsets_done_ = static_cast<uint32_t>(ents_.size());
        step_blockers();
        return;
    }
    // v0.63.3 only what changed, and the children of what changed; the same sums as above,
    // parents before children, so each comes out as the full pass would have it.
    offsets_done_ = 0;
    if (!changed_list_.empty()) {
        for (int e : order_) {
            const int p = ents_[static_cast<size_t>(e)].parent;
            if (!changed_flag_[static_cast<size_t>(e)] && changed_flag_[static_cast<size_t>(p)]) {
                changed_flag_[static_cast<size_t>(e)] = 1;
                changed_list_.push_back(e);
            }
        }
        for (int e : changed_list_) {
            Entity& en = ents_[static_cast<size_t>(e)];
            en.xf = en.hang >= 0 ? placed(en, local_xf(en)) : local_xf(en);
        }
        for (int e : order_) {
            Entity& en = ents_[static_cast<size_t>(e)];
            if (!changed_flag_[static_cast<size_t>(e)] || en.hang >= 0) continue;
            en.xf = compose(ents_[static_cast<size_t>(en.parent)].xf, en.xf);
        }
        for (int e : changed_list_) {
            Entity& en = ents_[static_cast<size_t>(e)];
            float o[3];
            en.xf.apply(en.origin, o);
            for (int a = 0; a < 3; ++a) en.world[a] = o[a] - en.origin[a];
        }
        for (int e : changed_list_) {
            if (static_cast<size_t>(e) + 1 < ent_models_first_.size())
                for (uint32_t k = ent_models_first_[static_cast<size_t>(e)]; k < ent_models_first_[static_cast<size_t>(e) + 1]; ++k)
                    set_model_state(static_cast<size_t>(ent_models_[k]));
            set_prop_states(ents_[static_cast<size_t>(e)]);
        }
        offsets_done_ = static_cast<uint32_t>(changed_list_.size());
        for (int e : changed_list_) changed_flag_[static_cast<size_t>(e)] = 0;
        changed_list_.clear();
        step_blockers();
    }
    // A few entities a tick against the full sums (every entity within a few seconds): one
    // that changed without being marked means a path that does not mark; then every entity is
    // done every tick on this map, starting now.
    constexpr uint32_t kChecks = 32;
    for (uint32_t k = 0; k < kChecks && !ents_.empty(); ++k) {
        const size_t e = offsets_check_at_++ % ents_.size();
        if (offsets_right(e)) continue;
        char cn[48];
        say("entities: entity %u (%s) changed unmarked; every entity is worked out each tick on this map from now", static_cast<unsigned>(e),
            classname(static_cast<int>(e), cn, sizeof cn));
        offsets_always_ = true;
        update_world_offsets();
        return;
    }
}

void System::changed(int e) {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return;
    if (changed_flag_.size() < ents_.size()) changed_flag_.resize(ents_.size(), 0);
    if (changed_flag_[static_cast<size_t>(e)]) return;
    changed_flag_[static_cast<size_t>(e)] = 1;
    changed_list_.push_back(e);
}

ModelState System::want_model(size_t m) const {
    const int e = model_entity_[m];
    ModelState ms;
    if (e >= 0) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        const bool live = en.spawned && !en.killed;
        ms.xf = en.xf;
        ms.visible = live && en.visible;
        ms.solid = live && en.solid && !en.forcing;
        if (en.stage_count) {  // v0.62.8 a damaged door has that model's hulls
            const DoorStage* d = en.stage ? &door_stages_[en.first_stage + static_cast<uint32_t>(en.stage) - 1] : nullptr;
            const int now = d && d->model >= 0 ? d->model : en.model;
            if (static_cast<int>(m) != now) ms.solid = false;
        }
        for (const Follower& f : followers_)
            if (f.model == static_cast<int>(m)) {
                if (f.none) ms.solid = false;
                else ms.xf = compose(ms.xf, f.xf);
            }
    }
    // v0.62.8 [SDK] CFuncAreaPortalWindow::Activate takes its target's brush model (and the
    // target is no longer drawn by itself: EF_NODRAW) and draws it faded; its background
    // model is drawn by it at full strength.
    if (e >= 0 && window_of_.size() == models_.size() && window_of_[m] >= 0) {
        const Entity& w = ents_[static_cast<size_t>(window_of_[m])];
        const bool live = w.spawned && !w.killed;
        ms.visible = live;
        ms.window = true;
        ms.fade_start = w.fade_start;
        ms.fade_end = w.fade_end;
        ms.fade_limit = w.fade_limit;
        for (int a = 0; a < 3; ++a) {
            ms.box_mn[a] = bm_[m].bounds_min[a];
            ms.box_mx[a] = bm_[m].bounds_max[a];
        }
    } else if (e >= 0 && window_bg_.size() == models_.size() && window_bg_[m] >= 0) {
        const Entity& w = ents_[static_cast<size_t>(window_bg_[m])];
        ms.visible = w.spawned && !w.killed;
    }
    return ms;
}

void System::set_model_state(size_t m) {
    const ModelState ms = want_model(m);
    ModelState& old = models_[m];
    bool differs = old.solid != ms.solid || !started_;
    for (int i = 0; i < 12 && !differs; ++i) differs = old.xf.m[i] != ms.xf.m[i];
    old = ms;
    if (!differs || !world_) return;
    // v1.1.0 what lies on it, or in its way, wakes: where it was, and where it is.
    const int e = model_entity_[m];
    const bool tell = physics && started_ && !(e >= 0 && ents_[static_cast<size_t>(e)].body >= 0);
    float lo[3], hi[3];
    if (tell) world_->model_bounds(static_cast<uint32_t>(m), lo, hi), physics->mover(lo, hi);
    world_->set_model(static_cast<uint32_t>(m), ms.xf.m, ms.solid);
    if (tell && ms.solid) world_->model_bounds(static_cast<uint32_t>(m), lo, hi), physics->mover(lo, hi);
}

void System::set_prop_states(const Entity& en) {
    for (uint32_t k = 0; k < en.prop_count; ++k) {
        const size_t i = static_cast<size_t>(prop_index_[en.first_prop + k]);
        PropState& ps = props_[i];
        ps.xf = en.xf;
        const bool live = en.spawned && !en.killed && en.visible;
        ps.visible = live && !en.render_none && !en.anim_drawn && !en.stage;
        ps.glow = live ? glow_colour(en.glow, en.glow_rgb, en.looked) : 0u;
        ps.paint = en.paint;
        note_prop(i);
    }
    for (uint32_t k = 0; k < en.stage_count; ++k) {  // v0.62.8 a damaged door is drawn as that model
        const size_t i = door_stages_[en.first_stage + k].inst;
        PropState& ps = props_[i];
        ps.xf = en.xf;
        ps.visible = en.spawned && !en.killed && en.visible && en.stage == static_cast<int>(k) + 1;
        ps.glow = 0;
        ps.paint = en.paint;
        note_prop(i);
    }
}

void System::note_prop(size_t i) {
    const PropState& ps = props_[i];
    const uint32_t bit = 1u << (i % 32);
    uint32_t& shown = prop_shown_[i / 32];
    uint32_t& moved = prop_moved_[i / 32];
    uint32_t& glow = prop_glow_[i / 32];
    shown = ps.visible ? shown | bit : shown & ~bit;
    moved = ps.xf.identity() ? moved & ~bit : moved | bit;
    if (((glow & bit) != 0) != (ps.glow != 0)) {
        glow ^= bit;
        if (ps.glow) ++prop_glows_;
        else --prop_glows_;
    }
}

// v0.63.3 entity e's transform, world offset, models' and props' states are what the full pass
// would make of them now (bit for bit).
bool System::offsets_right(size_t e) const {
    const Entity& en = ents_[e];
    const Xf x = placed(en, local_xf(en));
    if (memcmp(x.m, en.xf.m, sizeof x.m) != 0) return false;
    float o[3], w[3];
    x.apply(en.origin, o);
    for (int a = 0; a < 3; ++a) w[a] = o[a] - en.origin[a];
    if (memcmp(w, en.world, sizeof w) != 0) return false;
    if (e + 1 < ent_models_first_.size())
        for (uint32_t k = ent_models_first_[e]; k < ent_models_first_[e + 1]; ++k) {
            const size_t m = static_cast<size_t>(ent_models_[k]);
            const ModelState a = want_model(m);
            const ModelState& b = models_[m];
            if (memcmp(a.xf.m, b.xf.m, sizeof a.xf.m) != 0 || a.visible != b.visible || a.solid != b.solid || a.window != b.window ||
                a.fade_start != b.fade_start || a.fade_end != b.fade_end || a.fade_limit != b.fade_limit ||
                memcmp(a.box_mn, b.box_mn, sizeof a.box_mn) != 0 || memcmp(a.box_mx, b.box_mx, sizeof a.box_mx) != 0)
                return false;
        }
    const bool live = en.spawned && !en.killed && en.visible;
    for (uint32_t k = 0; k < en.prop_count; ++k) {
        const PropState& ps = props_[static_cast<size_t>(prop_index_[en.first_prop + k])];
        if (memcmp(ps.xf.m, x.m, sizeof x.m) != 0 || ps.visible != (live && !en.render_none && !en.anim_drawn && !en.stage) ||
            ps.glow != (live ? glow_colour(en.glow, en.glow_rgb, en.looked) : 0u) || ps.paint != en.paint)
            return false;
    }
    for (uint32_t k = 0; k < en.stage_count; ++k) {
        const PropState& ps = props_[door_stages_[en.first_stage + k].inst];
        if (memcmp(ps.xf.m, x.m, sizeof x.m) != 0 || ps.visible != (live && en.stage == static_cast<int>(k) + 1) || ps.glow || ps.paint != en.paint)
            return false;
    }
    return true;
}

void System::update_glows(const PlayerView& pv) {
    for (int e : glowers_) {
        Entity& en = ents_[static_cast<size_t>(e)];
        bool on = en.glow_type >= 1 && en.glow_type <= 3 && en.spawned && !en.killed && en.visible && (pv.present || en.glow_type == 3);
        if (on && pv.present) {
            // v0.66.0 [Bin] client.dll 0x10109520: from the survivor's feet to its origin, in whole units, not
            // farther than "glowrange" nor nearer than "glowrangemin" (0: no limit), a constant glow as well.
            float d2 = 0;
            for (int a = 0; a < 3; ++a) {
                const float d = en.origin[a] + en.world[a] - pv.feet[a];
                d2 += d * d;
            }
            const float d = floorf(sqrtf(d2));
            on = !(en.glow_range > 0 && d > en.glow_range) && !(en.glow_min > 0 && d < en.glow_min);
        }
        if (on && en.glow_type != 3 && world_) {
            // In sight: nothing solid but itself in the way (glass is no hindrance).
            const vmapfmt::PropInstance& pi = pinst_[prop_index_[en.first_prop]];
            float c[3], d2 = 0;
            for (int a = 0; a < 3; ++a) {
                c[a] = (pi.bounds_min[a] + pi.bounds_max[a]) * 0.5f + en.world[a];
                d2 += (c[a] - pv.eye[a]) * (c[a] - pv.eye[a]);
            }
            const float zero[3] = {0, 0, 0};
            coll::Trace t;
            world_->trace(pv.eye, c, zero, zero, vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE, &t);
            const float left = (1.f - t.fraction) * sqrtf(d2);
            on = t.fraction >= 1.f || (en.model >= 0 && t.model == en.model) || left < 16.f;
        }
        if (on == en.glow) continue;
        en.glow = on;
        changed(e);
        set_prop_states(en);
    }
}

void System::update(float dt, const PlayerView& pv, Effects* fx) {
    *fx = Effects();
    if (ents_.empty()) return;
    viewer_on_ = pv.present;
    memcpy(viewer_, pv.eye, sizeof viewer_);
    auto part = [&](const char* n) {  // v0.63.3 times each part (the app's frame laps)
        if (lap) lap(n);
    };
    update_glows(pv);
    part("ent glows");
    if (!started_) {
        // v0.66.0 [SDK] the trains go to the start of their paths on the first tick (CFuncTrackTrain::Find).
        for (Ride& r : rides_) {
            Entity& en = ents_[static_cast<size_t>(r.entity)];
            if (r.run.node < 0 || en.killed || !en.spawned) continue;
            TrackEvents ev(this, r.entity);
            r.run.place(path_, r.run.node, ev);
            for (int a = 0; a < 3; ++a) en.pos[a] = r.run.at[a] - en.origin[a];
        }
        update_world_offsets();
        started_ = true;
        // [SDK] logic_auto fires 0.2 s after spawn; OnNewGame because every map starts fresh
        // here; OnMultiNewMap / OnMultiNewRound because L4D2's rules are multiplayer [Ours].
        for (size_t i = 0; i < ents_.size(); ++i) {
            const int e = static_cast<int>(i);
            if (ents_[i].cls == Cls::LogicRelay) fire(e, "OnSpawn", kWorld);
            // [Ours] no intro camera or ready-up here: gameplay starts with the map.
            if (ents_[i].cls == Cls::InfoDirector) fire(e, "OnGameplayStart", kWorld);
            // v0.51.3 [Data] info_gamemode: On<Mode> then On<Mode>PostIO ([Ours] both as the map
            // starts, with the other start outputs). v0.56.0: the mode's own pair (set_mode_outputs).
            if (ents_[i].cls == Cls::InfoGamemode) {
                static const char* const kOut[5][2] = {{nullptr, nullptr},
                                                       {"OnCoop", "OnCoopPostIO"},
                                                       {"OnVersus", "OnVersusPostIO"},
                                                       {"OnSurvival", "OnSurvivalPostIO"},
                                                       {"OnScavenge", "OnScavengePostIO"}};
                const auto& o = kOut[static_cast<int>(mode_outputs_)];
                if (o[0]) {
                    fire(e, o[0], kWorld);
                    fire(e, o[1], kWorld);
                }
            }
            if (ents_[i].cls == Cls::ParticleSystem && ents_[i].spawned && keyi(e, "start_active", 0) != 0)
                particles(e, ParticleCommand::Start);
            // [SDK] a looped ambient_generic (spawnflags 32 clear) without "start silent" (16)
            // plays from the start.
            if (ents_[i].cls == Cls::AmbientGeneric && ents_[i].spawned && !(ents_[i].spawnflags & (16u | 32u)))
                sound(e, SoundCommand::Play);
            if (ents_[i].cls != Cls::LogicAuto) continue;
            Event ev;
            ev.time = 0.2f;
            ev.seq = seq_++;
            ev.only = e;
            ev.input = own("_auto");
            ev.activator = ev.caller = kWorld;
            queue_.push_back(ev);
        }
        if (match_begins_ && mode_outputs_ == ModeOutputs::Scavenge) fire_gamemode("OnScavengeMatchStart");
    }
    time_ += dt;
    about_.clear();  // v0.67.0
    auto about = [&](const float f[3], const float mn[3], const float mx[3]) {
        Hull n;
        for (int a = 0; a < 3; ++a) n.feet[a] = f[a], n.lo[a] = f[a] + mn[a], n.hi[a] = f[a] + mx[a];
        about_.push_back(n);
    };
    if (pv.present && pv.alive) about(pv.feet, pv.mins, pv.maxs);
    for (int i = 0; i < pv.other_count; ++i) {
        const Body& b = pv.others[i];
        const float mn[3] = {-b.radius, -b.radius, 0}, mx[3] = {b.radius, b.radius, b.height};
        about(b.feet, mn, mx);
    }
    models_before_.resize(models_.size());
    for (size_t i = 0; i < models_.size(); ++i) models_before_[i] = models_[i].xf;
    const bool on_model = pv.ground_model >= 0 && pv.ground_model < static_cast<int>(models_.size());
    const Xf ground_before = on_model ? models_[pv.ground_model].xf : Xf();

    part("ent setup");
    use(pv, fx);
    step_holds(pv);  // v0.66.0
    part("ent use");
    touch(dt, pv, fx);
    step_small(dt);  // v0.66.0
    step_lamps();    // v0.66.4
    part("ent touch");
    update_cars(pv);
    if (!follower_) check_level_change(pv, dt);  // v0.61.0 a client: the host ends the chapter
    part("ent cars");

    // Timers.
    // v0.63.3 the logic_timers only, in entity order (the class is fixed when the map loads).
    for (size_t k = 0; k < timers_.size() && !follower_; ++k) {
        const size_t i = static_cast<size_t>(timers_[k]);
        Entity& en = ents_[i];
        if (en.cls != Cls::LogicTimer || !en.enabled || !en.spawned || en.killed) continue;
        const bool random = keyi(static_cast<int>(i), "UseRandomTime", 0) != 0;
        auto interval = [&]() {
            if (!random) return en.wait > 0 ? en.wait : 0.1f;
            const float r = static_cast<float>(rand()) / static_cast<float>(RAND_MAX);
            return en.t_lo + (en.t_hi - en.t_lo) * r;
        };
        if (en.next_time <= 0) { en.next_time = time_ + interval(); continue; }
        if (time_ < en.next_time) continue;
        if (random && (en.spawnflags & 1)) {  // [SDK] oscillator: high, low, high, ...
            fire(static_cast<int>(i), en.hit_max ? "OnTimerLow" : "OnTimerHigh", kWorld);
            en.hit_max = !en.hit_max;
        } else {
            fire(static_cast<int>(i), "OnTimer", kWorld);
        }
        en.next_time = time_ + interval();
    }

    part("ent timers");
    // The event queue: everything due, in time order, ties in posting order; inputs posted
    // with no delay while servicing are delivered in the same tick. [SDK]
    std::vector<int> targets;
    for (int guard = 0; guard < 4096; ++guard) {
        size_t best = queue_.size();
        for (size_t i = 0; i < queue_.size(); ++i)
            if (queue_[i].time <= time_ &&
                (best == queue_.size() || queue_[i].time < queue_[best].time ||
                 (queue_[i].time == queue_[best].time && queue_[i].seq < queue_[best].seq)))
                best = i;
        if (best == queue_.size()) break;
        const Event ev = queue_[best];
        queue_.erase(queue_.begin() + static_cast<long>(best));
        if (ev.only >= 0) {
            Entity& en = ents_[static_cast<size_t>(ev.only)];
            if (en.killed || !en.spawned) continue;
            if (ieq(ev.input, "_finale")) {
                start_finale(ev.only, ev.activator);
            } else if (ieq(ev.input, "_auto")) {
                fire(ev.only, "OnMapSpawn", kWorld);
                fire(ev.only, "OnNewGame", kWorld);
                fire(ev.only, "OnMultiNewMap", kWorld);
                fire(ev.only, "OnMultiNewRound", kWorld);
                if (en.spawnflags & 1) {  // [SDK] remove on fire
                    en.killed = true;
                    changed(ev.only);
                }
            } else {
                deliver(ev.only, ev);
            }
            continue;
        }
        // v0.57.1: a survivor by name ("!francis"), for the app.
        if (ev.target.n > 1 && ev.target.p[0] == '!' && !ieq(ev.target, "!activator") && !ieq(ev.target, "!caller") &&
            !ieq(ev.target, "!self") && !ieq(ev.target, "!player")) {
            SurvivorCommand sc;
            sc.who = str(ev.target).substr(1);
            for (char& ch : sc.who) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
            sc.input = str(ev.input);
            sc.param = ev.param;
            survivor_cmds_.push_back(sc);
            ++stats_.events_fired;
            continue;
        }
        match(ev.target, ev.activator, ev.caller, targets);
        if (targets.empty()) {
            ++stats_.no_target;
            if (trace_io) say("io %.2f: no target %s (%s)", time_, str(ev.target).c_str(), str(ev.input).c_str());
        }
        for (int t : targets) deliver(t, ev);
    }

    part("ent queue");
    step_movers(dt, pv, fx);
    step_rides(dt, pv, fx);
    step_turns(dt, pv, fx);
    part("ent movers");
    update_world_offsets();
    for (int guard = 0; guard < 4 && step_hangs(); ++guard) update_world_offsets();  // v0.66.0 one may hang on another
    part("ent offsets");
    step_pieces(dt);
    part("ent pieces");
    if (on_model && carries(pv.ground_model)) {  // where the feet's spot on the model has gone
        float local[3], now[3];
        ground_before.apply_inverse(pv.feet, local);
        models_[pv.ground_model].xf.apply(local, now);
        for (int a = 0; a < 3; ++a) fx->carry[a] += now[a] - pv.feet[a];
    }
}

// ---- queries --------------------------------------------------------------------------

void System::model_carry(int m, const float p[3], float out[3]) const {
    out[0] = out[1] = out[2] = 0;
    if (m < 0 || m >= static_cast<int>(models_.size()) || m >= static_cast<int>(models_before_.size()) || !carries(m)) return;
    float local[3], now[3];
    models_before_[static_cast<size_t>(m)].apply_inverse(p, local);
    models_[static_cast<size_t>(m)].xf.apply(local, now);
    for (int a = 0; a < 3; ++a) out[a] = now[a] - p[a];
}

bool System::open_checkpoint_door_near(const float p[3], float range) const {
    for (const Entity& d : ents_) {
        if (d.cls != Cls::PropDoor || d.killed || !d.spawned || d.moving || fabsf(d.angle) <= 1.f) continue;
        if (!ieq(d.classname, "prop_door_rotating_checkpoint")) continue;
        const float x = d.origin[0] - p[0], y = d.origin[1] - p[1], z = d.origin[2] - p[2];
        if (x * x + y * y + z * z < range * range) return true;
    }
    return false;
}

int System::shut_door_near(const float p[3], float range) const {
    int best = -1;
    float bd = range * range;
    for (size_t m = 0; m < model_entity_.size(); ++m) {
        const int e = model_entity_[m];
        if (e < 0) continue;
        const Entity& d = ents_[static_cast<size_t>(e)];
        if (d.cls != Cls::PropDoor || d.killed || !d.spawned || !d.solid || d.moving || fabsf(d.angle) > 1.f) continue;
        const float x = d.origin[0] - p[0], y = d.origin[1] - p[1], z = d.origin[2] - p[2], dd = x * x + y * y + z * z;
        if (dd < bd) bd = dd, best = static_cast<int>(m);
    }
    return best;
}

int System::open_checkpoint_door(const float p[3], float range, float at[3]) const {
    int best = -1;
    float bd = range * range;
    for (size_t i = 0; i < ents_.size(); ++i) {
        const Entity& d = ents_[i];
        if (d.cls != Cls::PropDoor || d.killed || !d.spawned || d.moving || fabsf(d.angle) <= 1.f) continue;
        if (!ieq(d.classname, "prop_door_rotating_checkpoint")) continue;
        const float x = d.origin[0] - p[0], y = d.origin[1] - p[1], z = d.origin[2] - p[2];
        const float dd = x * x + y * y + z * z;
        if (dd >= bd) continue;
        bd = dd;
        best = static_cast<int>(i);
        memcpy(at, d.origin, 12);
    }
    return best;
}

int System::door_in(float x0, float y0, float x1, float y1, float z) const {
    for (int e : usables_) {
        const Entity& d = ents_[static_cast<size_t>(e)];
        if (d.cls != Cls::PropDoor || d.model < 0 || d.killed || !d.spawned) continue;
        const float* a = bm_[d.model].bounds_min;  // as the map has it: shut
        const float* b = bm_[d.model].bounds_max;
        const float x = (a[0] + b[0]) * 0.5f + d.world[0], y = (a[1] + b[1]) * 0.5f + d.world[1];
        if (x < x0 - 1.f || x > x1 + 1.f || y < y0 - 1.f || y > y1 + 1.f || fabsf(a[2] + d.world[2] - z) > 48.f) continue;
        return e;
    }
    return -1;
}

bool System::door_open(int e) const {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return false;
    const Entity& d = ents_[static_cast<size_t>(e)];
    return d.cls == Cls::PropDoor && d.spawned && !d.killed && !d.moving && fabsf(d.angle) > 1.f;
}

bool System::can_hang_from(int model) const {
    const int e = model_entity(model);
    if (e < 0) return true;
    const Str& c = ents_[static_cast<size_t>(e)].classname;
    return !istarts(c, "func_door") && !istarts(c, "prop_door") && !istarts(c, "prop_dynamic");
}

bool System::hurts_ghost(const float feet[3], const float mins[3], const float maxs[3]) const {
    for (const Entity& en : ents_)
        if (en.cls == Cls::TriggerHurt && ieq(en.classname, "trigger_hurt_ghost") && en.spawned && !en.killed && en.enabled && world_ &&
            in_volume(en, feet, mins, maxs))
            return true;
    return false;
}

bool System::no_ledges_here(const float feet[3], const float mins[3], const float maxs[3]) const {
    for (const int e : no_ledges_) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (en.spawned && !en.killed && en.enabled && world_ && in_volume(en, feet, mins, maxs)) return true;
    }
    return false;
}

// v1.0.6 obstacle.h, Only. ([Bin] a func_breakable goes by its name as well, a prop only by its "breakabletype".)
void System::set_only(int e) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls != Cls::Breakable && !en.prop_count) return;
    const int type = keyi(e, "breakabletype", 0);
    en.only = type == 2 ? obst::Only::Tank : type == 1 ? obst::Only::Infected : obst::Only::Anyone;
    if (en.cls != Cls::Breakable) return;
    if (ieq(en.targetname, "hulk") || ieq(en.targetname, "tank")) en.only = obst::Only::Tank;
    if (en.only == obst::Only::Anyone && icontains(en.targetname, "zombie")) en.only = obst::Only::Infected;
}

// ---- v0.65.0 what blocks the way, and what is done about it (obstacle.h) ----------------------
bool System::smashable(int e, obst::By by, uint32_t type) const {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return false;
    const Entity& en = ents_[static_cast<size_t>(e)];
    // [Bin] 0x1012a600: it takes damage, has 1 to 200 health left, is no door, is hurt by a blow at
    // all and does not shrug off less than 50 ("minhealthdmg"). [Data] a prop's scale for blows is
    // the third of its "_dmg" (converter; without it 1).
    if (!en.spawned || en.killed || en.health <= 0 || en.health > obst::kSmashableHealth) return false;
    if (en.cls == Cls::Door || en.cls == Cls::DoorRotating || en.cls == Cls::PropDoor || en.cls == Cls::CarAlarm || en.cls == Cls::CarGlass) return false;
    if (keyi(e, "minhealthdmg", 0) >= 50) return false;
    float k[4];
    scales(e, k);
    if (k[1] <= 0) return false;
    if (!obst::may_break(en.only, by)) return false;  // v1.0.6
    const Str only = key(e, "_only");  // [Data] game_interactions "only_breakable_by"
    if (ieq(only, "tank") && by != obst::By::Tank) return false;
    if (ieq(only, "mob") && by == obst::By::Survivor) return false;
    return !type || passes_damage(en.damage_filter, type);
}

bool System::usable_model(int model) const {
    const int e = model_entity(model);
    return e >= 0 && std::find(usables_.begin(), usables_.end(), e) != usables_.end() && usable(e);
}

// [SDK] ILocomotion::IsEntityTraversable ([Bin] 0x104ae900), SurvivorBot's IsAbleToBreak ([Bin] 0x1038d4c0, 0x104add30),
// IsAbleToClimbOnto and [Bin] 0x104bc030.
void System::way_thing(int model, bpath::Thing* out) const {
    *out = bpath::Thing();
    const int e = model_entity(model);
    if (e < 0) return;
    const Entity& en = ents_[static_cast<size_t>(e)];
    const Str& c = en.classname;
    const bool leaf = istarts(c, "prop_door"), door = leaf || istarts(c, "func_door");
    if (leaf && en.target_angle != 0 && en.angle == en.target_angle) {  // it stands open: round its far edge
        const float left[3] = {0, 1, 0};
        float at[3], R[9];
        turned_axis(key(e, "angles"), left, at);
        axis_rotation(en.axis, en.angle, R);
        out->leaf = true;
        for (int k = 0; k < 2; ++k) out->round[k] = en.origin[k] + en.world[k] + 100.f * (R[k * 3] * at[0] + R[k * 3 + 1] * at[1] + R[k * 3 + 2] * at[2]);
    } else if (door) {
        out->open = true;
    } else if (ieq(c, "func_brush")) {
        out->open = keyi(e, "Solidity", 0) != 2;  // [SDK] BRUSHSOLID_ALWAYS
    }
    const bool car = istarts(c, "prop_car"), prop = car || istarts(c, "prop_dynamic") || istarts(c, "prop_physics");
    out->climb = !door && key(e, "_nowalk").empty();
    out->loose = prop;
    // v1.0.6 the two spawnflags are what the game itself sets for what only a Tank, only the infected break (Only).
    out->breaks = en.health > 0 && !car && (prop || istarts(c, "func_breakable")) && !(en.spawnflags & 0x3000u) && en.only == obst::Only::Anyone;
    out->thin = en.health > 0 && en.health <= obst::kThinHealth && en.solid && smashable(e, obst::By::Infected);  // (before 1.0.6 never set)
    out->guarded = en.only != obst::Only::Anyone;
}

int System::platform(int model) const {
    const int e = model_entity(model);
    if (e < 0) return -1;
    const Entity& en = ents_[static_cast<size_t>(e)];
    return en.spawned && !en.killed && (en.cls == Cls::Elevator || en.cls == Cls::Train) ? e : -1;
}

bool System::under_way(int e) const {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return false;
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls == Cls::Elevator) return en.moving && en.vel != 0;
    for (const Ride& r : rides_)
        if (r.entity == e) return r.run.vel[0] != 0 || r.run.vel[1] != 0 || r.run.vel[2] != 0;
    return false;
}

bool System::obstacle(int model, obst::By by, obst::Obstacle* out) const {
    *out = obst::Obstacle();
    const int e = model_entity(model);
    if (e < 0) return false;
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (!en.spawned || en.killed || !en.solid || !world_) return false;
    const bool charger = by == obst::By::Charger;
    if (charger) by = obst::By::Infected;
    const bool turning = en.cls == Cls::PropDoor || en.cls == Cls::DoorRotating;
    if (turning || en.cls == Cls::Door) {
        out->kind = en.cls == Cls::PropDoor ? obst::Kind::PropDoor : obst::Kind::FuncDoor;
        const bool to_open = turning ? en.target_angle != 0 : en.target_frac > 0.5f;
        const bool there = turning ? en.angle == en.target_angle : en.frac == en.target_frac;
        out->door = to_open ? (there ? obst::Door::Open : obst::Door::Opening) : there ? obst::Door::Closed : obst::Door::Closing;
        out->locked = en.locked;
        out->checkpoint = is_class(e, "prop_door_rotating_checkpoint");
    } else if (en.cls == Cls::PropWall) {
        if (en.health <= 0) return false;
        out->kind = obst::Kind::Wall;
    } else if (smashable(e, by)) {
        out->kind = obst::Kind::Smashable;
        out->walkable = key(e, "_nowalk").empty();
        out->thin = en.health <= obst::kThinHealth;
    } else if ((charger || by == obst::By::Tank) && physics && physics->loose(e) >= 100.f) {  // ([Ours] what is lighter gives way to whoever walks into it)
        out->kind = obst::Kind::Loose;
    } else {
        return false;
    }
    out->entity = e;
    world_->model_bounds(static_cast<uint32_t>(model), out->mins, out->maxs);
    return true;
}

bool System::blow(int model, obst::Striker who, const float from[3], const char** sound) {
    *sound = "";
    obst::Obstacle o;
    using S = obst::Striker;
    const obst::By by = who == S::Tank ? obst::By::Tank : who == S::Charge ? obst::By::Charger : who == S::RunInto ? obst::By::Survivor : obst::By::Infected;
    if (!obstacle(model, by, &o)) return false;
    struct As {  // v1.0.6 for as long as this blow lasts
        obst::By& of;
        const obst::By was;
        As(obst::By& f, obst::By b) : of(f), was(f) { of = b; }
        ~As() { of = was; }
    } as(by_, by);
    const int e = o.entity;
    const Entity& en = ents_[static_cast<size_t>(e)];
    // v1.1.0 what it does to a body of the physics.
    if (const float mass = physics && from ? physics->loose(e) : 0.f; mass > 0 && !follower_) {
        float mid[3];
        o.centre(mid);
        const float feet = from[2];
        if (who == S::Tank) {
            // [Bin] 0x103e3f60: the way it looks, but up at least mass / 15000; 0x103e59f0, 0x103e3710: 999.9 a blow, and up
            // to four times the force for what is heavy.
            float d[3] = {mid[0] - from[0], mid[1] - from[1], 0};
            const float l = sqrtf(d[0] * d[0] + d[1] * d[1]);
            if (l > 1e-3f) d[0] /= l, d[1] /= l;
            else d[0] = 1;
            d[2] = mass / 15000.f;
            const float f = 999.9f * 300.f * (1.f + 3.f * (fminf(fmaxf(mass, 100.f), 1500.f) - 100.f) / 1400.f) / sqrtf(1.f + d[2] * d[2]);
            const float j[3] = {d[0] * f, d[1] * f, d[2] * f}, eye = feet + 64.f;
            const float at[3] = {fminf(fmaxf(from[0], o.mins[0]), o.maxs[0]), fminf(fmaxf(from[1], o.mins[1]), o.maxs[1]), fminf(fmaxf(eye, o.mins[2]), o.maxs[2])};
            physics->struck(e, j, at, pusher_);
        } else if (who == S::Charge) {  // [Bin] 0x10363400: z_charger_max_prop_force, from its middle to the prop's origin
            const float c[3] = {from[0], from[1], feet + 36.f};
            float d[3] = {en.origin[0] + en.world[0] - c[0], en.origin[1] + en.world[1] - c[1], en.origin[2] + en.world[2] - c[2]};
            const float l = fmaxf(sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), 1e-3f);
            const float j[3] = {d[0] / l * 3000.f, d[1] / l * 3000.f, d[2] / l * 3000.f};
            physics->struck(e, j, c, pusher_);
        }
    }
    if (o.kind == obst::Kind::Loose) {
        if (who == S::Tank) *sound = "HulkZombie.Punch", damage(e, obst::kTankBreakable, kDmgClub, from);  // (an alarm hears it)
        else if (who == S::Charge) damage(e, obst::kChargeProp, kDmgClub);
        return false;
    }
    if (who == S::Burst) return o.thin && damage(e, obst::kBurst, kDmgCrush);
    if (who == S::RunInto || who == S::Dash) return o.thin && damage(e, obst::kRunInto, kDmgCrush);
    if (who == S::Pounce) return o.kind == obst::Kind::PropDoor && !o.checkpoint && damage(e, obst::kPounceDoor, kDmgCrush);
    if (who == S::Charge) {
        if (is_class(e, "prop_door_rotating")) return damage(e, obst::kChargeDoor, kDmgClub);
        return is_class(e, "prop_physics") && damage(e, obst::kChargeProp, kDmgClub);
    }
    if (who == S::StuckOn) return o.kind == obst::Kind::PropDoor && !o.checkpoint && damage(e, obst::kStuckOn, kDmgClub);
    if (who == S::Use) {
        if (o.kind == obst::Kind::FuncDoor && !en.locked) use_on(e, from, kWorld);
        return false;
    }
    const float door = who == S::Common ? obst::kDoorPound : who == S::Claw ? obst::kDoorPound * obst::kClawDoor
                     : who == S::Tank ? obst::kDoorPound * obst::kTankDoor : obst::kWitchDoor;
    const uint32_t type = who == S::Witch ? kDmgSlash : kDmgClub;
    if (o.kind == obst::Kind::PropDoor || o.kind == obst::Kind::Wall) {
        // [Data] its "pound" sound (door_options); a saferoom's door is only pounded on.
        record(e, "_pound", std::string());
        door_sound(e, "_snd_pound");
        if (who == S::Witch) *sound = "Zombie.ClawScrape";
        return !o.checkpoint && damage(e, door, type);
    }
    if (o.kind == obst::Kind::FuncDoor) {
        if (who == S::Witch) {
            *sound = "Zombie.ClawScrape";
            return en.cls == Cls::DoorRotating && damage(e, door, type);
        }
        if (who != S::Common && !en.locked) {
            use_on(e, from, kWorld);
            return false;
        }
        *sound = "WoodenDoor.Pound";
        return damage(e, door, type);
    }
    *sound = who == S::Common ? "Zombie.Punch" : who == S::Witch ? "Zombie.ClawScrape" : "Claw.Hit";
    const float amount = who == S::Tank ? obst::kTankBreakable : who == S::Witch ? obst::kWitchBreakable : obst::kBreakable;
    return damage(e, amount, who == S::Common && is_class(e, "func_breakable_surf") ? kDmgSlash : type);
}

namespace {
constexpr uint32_t kBlastLine = vmapfmt::MASK_SHOT;  // [Bin] 0x46004003
// [Bin] server.dll's "glass" impact table: nothing under a speed squared of 64; then the damage of the
// last entry whose speed squared the impact reaches.
float glass_impact(float speed) {
    static const float kTable[][2] = {{625, 10}, {2500, 20}, {10000, 50}, {40000, 75}, {250000, 100}};
    const float s2 = speed * speed;
    float amount = 0;
    if (speed <= 0 || s2 < 64.f) return 0;
    for (const auto& t : kTable) {
        if (s2 < t[0]) break;
        amount = t[1];
    }
    return amount;
}
}  // namespace

bool System::run_into(int model, float speed, float into, float* hurt) {
    if (hurt) *hurt = 0;
    const int e = model_entity(model);
    if (e < 0) return false;
    if (speed > obst::kRunSpeed) {
        const char* sound;
        if (blow(model, obst::Striker::RunInto, nullptr, &sound)) return true;
    }
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (!en.spawned || en.killed || en.health <= 0) return false;
    if (en.prop_count && (pinst_[prop_index_[en.first_prop]].flags & vmapfmt::PROP_DAMAGE_GLASS)) {
        const float d = glass_impact(into);
        return d > 0 && damage(e, d);
    }
    if (en.cls != Cls::Breakable || !(en.spawnflags & 2)) return false;
    const float amount = speed * 0.01f;
    if (amount < en.health) return false;
    if (hurt) *hurt = amount * 0.25f;
    return damage(e, amount, kDmgCrush);
}

void System::stand_on(int model) {
    const int e = model_entity(model);
    if (e < 0 || follower_) return;
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls != Cls::Breakable || !(en.spawnflags & 4) || !en.spawned || en.killed || en.health <= 0 || en.touching) return;
    en.touching = true;  // it goes once
    Event ev;
    ev.time = time_ + keyf(e, "PressureDelay", 0);
    ev.seq = seq_++;
    ev.only = e;
    ev.input = own("_snap");
    ev.activator = kPlayer;
    ev.caller = e;
    queue_.push_back(ev);
}

float System::box_near(const Entity& en, uint32_t part, const float p[3], float near[3], float local[3]) const {
    // Asked in the entity's own placing, so a door is where it has turned to.
    const vmapfmt::PropInstance* pi = en.prop_count ? &pinst_[prop_index_[en.first_prop + part]] : nullptr;
    en.xf.apply_inverse(p, local);
    float d2 = 0;
    for (int a = 0; a < 3; ++a) {
        const float lo = pi ? pi->bounds_min[a] : bm_[en.model].bounds_min[a];
        const float hi = pi ? pi->bounds_max[a] : bm_[en.model].bounds_max[a];
        near[a] = local[a] < lo ? lo : local[a] > hi ? hi : local[a];
        d2 += (near[a] - local[a]) * (near[a] - local[a]);
    }
    return d2;
}

// The box around all of an entity's parts where they are now.
bool System::world_box(const Entity& en, float lo[3], float hi[3]) const {
    if (en.box >= 0) {
        volume_bounds(en, lo, hi);
        return true;
    }
    const uint32_t parts = en.prop_count ? en.prop_count : en.model >= 0 ? 1u : 0u;
    for (uint32_t k = 0; k < parts; ++k) {
        const vmapfmt::PropInstance* pi = en.prop_count ? &pinst_[prop_index_[en.first_prop + k]] : nullptr;
        const float* mn = pi ? pi->bounds_min : bm_[en.model].bounds_min;
        const float* mx = pi ? pi->bounds_max : bm_[en.model].bounds_max;
        for (int c = 0; c < 8; ++c) {
            const float v[3] = {(c & 1) ? mx[0] : mn[0], (c & 2) ? mx[1] : mn[1], (c & 4) ? mx[2] : mn[2]};
            float w[3];
            en.xf.apply(v, w);
            for (int a = 0; a < 3; ++a) {
                if ((k == 0 && c == 0) || w[a] < lo[a]) lo[a] = w[a];
                if ((k == 0 && c == 0) || w[a] > hi[a]) hi[a] = w[a];
            }
        }
    }
    return parts > 0;
}

int System::burn(const float (*points)[3], int n, float reach, const float mins[3], const float maxs[3], float amount) {
    if (n <= 0) return 0;
    int broke = 0;
    const std::vector<int> list = breakables_;  // damage() may change states
    for (const int e : list) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (!en.spawned || en.killed || (en.health <= 0 && en.cls != Cls::Button)) continue;  // v0.66.0 a button that hears it
        const uint32_t parts = en.prop_count ? en.prop_count : en.model >= 0 ? 1u : 0u;
        float lo[3], hi[3];
        if (!world_box(en, lo, hi) || lo[0] > maxs[0] || lo[1] > maxs[1] || lo[2] > maxs[2] || hi[0] < mins[0] || hi[1] < mins[1] || hi[2] < mins[2]) continue;
        bool hit = en.box >= 0;  // v0.66.0 [Ours] the bounds of a box are enough
        for (uint32_t k = 0; k < parts && !hit; ++k)
            for (int i = 0; i < n && !hit; ++i) {
                float c[3], l[3];
                hit = box_near(en, k, points[i], c, l) < reach * reach;
            }
        if (hit && damage(e, amount, kDmgBurn)) ++broke;
    }
    return broke;
}

int System::blast(const float at[3], float radius, float amount, uint32_t type, int spare) {
    if (!world_ || radius <= 0) return 0;
    const float src[3] = {at[0], at[1], at[2] + 1.f}, zero[3] = {0, 0, 0};
    int broke = 0;
    if (physics) physics->blast(at, radius, amount, attacker_);  // v1.1.0
    const std::vector<int> list = breakables_;  // damage() may change states
    for (const int e : list) {
        if (e == spare) continue;
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (!en.spawned || en.killed || (en.health <= 0 && en.cls != Cls::Button)) continue;  // v0.66.0 a button that hears it
        float lo[3], hi[3], mid[3], d2 = 0;
        if (!world_box(en, lo, hi)) continue;
        for (int k = 0; k < 3; ++k) {
            mid[k] = (lo[k] + hi[k]) * 0.5f;
            d2 += (mid[k] - src[k]) * (mid[k] - src[k]);
        }
        const float hurt = amount * (1.f - sqrtf(d2) / radius);
        if (hurt <= 0) continue;
        // [Ours] whatever is in between keeps all of it; in the game something that is not the world
        // lets a part through, by its density.
        coll::Trace t;
        world_->trace(src, mid, zero, zero, kBlastLine, &t);
        if (t.fraction < 1.f && model_entity(t.model) != e) continue;
        if (damage(e, hurt, type)) ++broke;
    }
    return broke;
}

void System::not_breakable(int e) {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return;
    ents_[static_cast<size_t>(e)].health = 0;
    for (size_t k = 0; k < breakables_.size(); ++k)
        if (breakables_[k] == e) {
            breakables_.erase(breakables_.begin() + static_cast<std::ptrdiff_t>(k));
            break;
        }
}

// What the damage of bullets, blows, blasts and fire is multiplied by for entity `e`, which is not
// a door. [SDK] func_breakdmg_bullet 0.5, func_breakdmg_club 1.5, func_breakdmg_explosive 1.25 for
// func_breakable; [Data] a prop's own from its prop data ("_dmg", written by the converter).
void System::scales(int e, float k[4]) const {
    k[0] = k[1] = k[2] = k[3] = 1.f;
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls == Cls::Breakable && ieq(en.classname, "func_breakable")) {
        k[0] = 0.5f;
        k[1] = 1.5f;
        k[2] = 1.25f;
        return;
    }
    const Str v = key(e, "_dmg");
    if (!v.empty()) sscanf(str(v).c_str(), "%f %f %f %f", &k[0], &k[1], &k[2], &k[3]);
}

int System::find_name_from(int start, const char* name) const {
    Str q;
    q.p = name;
    q.n = static_cast<uint32_t>(strlen(name));
    for (size_t i = start < 0 ? 0 : static_cast<size_t>(start); i < ents_.size(); ++i)
        if (ents_[i].spawned && !ents_[i].killed && names_match(q, ents_[i].targetname)) return static_cast<int>(i);
    return -1;
}

int System::find_class_from(int start, const char* cls) const {
    Str q;
    q.p = cls;
    q.n = static_cast<uint32_t>(strlen(cls));
    for (size_t i = start < 0 ? 0 : static_cast<size_t>(start); i < ents_.size(); ++i)
        if (ents_[i].spawned && !ents_[i].killed && names_match(q, ents_[i].classname)) return static_cast<int>(i);
    return -1;
}

int System::find(const char* name) const {
    Str q;
    q.p = name;
    q.n = static_cast<uint32_t>(strlen(name));
    for (size_t i = 0; i < ents_.size(); ++i)
        if (ents_[i].spawned && !ents_[i].killed && names_match(q, ents_[i].targetname)) return static_cast<int>(i);
    return -1;
}

bool System::glowing(int e) const {
    const Entity& en = ents_[static_cast<size_t>(e)];
    return glow_colour(en.glow, en.glow_rgb, en.looked) != 0;
}

float System::door_angle(int e) const { return ents_[static_cast<size_t>(e)].angle; }

bool System::is_class(int e, const char* cls) const { return e >= 0 && ieq(ents_[static_cast<size_t>(e)].classname, cls); }

void System::position(int e, float out[3]) const {
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (en.model >= 0 && world_) {
        float mn[3], mx[3];
        world_->model_bounds(static_cast<uint32_t>(en.model), mn, mx);
        for (int a = 0; a < 3; ++a) out[a] = (mn[a] + mx[a]) * 0.5f;
        return;
    }
    for (int a = 0; a < 3; ++a) out[a] = en.origin[a] + en.world[a];
}

void System::own_origin(int e, float out[3]) const {
    const Entity& en = ents_[static_cast<size_t>(e)];
    for (int a = 0; a < 3; ++a) out[a] = en.origin[a] + en.world[a];
}

bool System::sound_place(int e, float out[3]) const {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return false;
    int at = e;
    if (ieq(ents_[static_cast<size_t>(e)].classname, "ambient_generic")) {
        const Str src = key(e, "SourceEntityName");
        std::vector<int> t;
        if (!src.empty()) match(src, e, e, t);
        if (t.empty() || t[0] < 0) return false;
        at = t[0];
        // [SDK] an info_target is only there for the clients with spawnflag 1 or 2.
        if (ieq(ents_[static_cast<size_t>(at)].classname, "info_target") && !(ents_[static_cast<size_t>(at)].spawnflags & 3u)) return false;
    }
    position(at, out);
    return true;
}

bool System::in_sight(const float from[3], int e) const {
    if (!world_) return true;
    float p[3];
    position(e, p);
    const float zero[3] = {0, 0, 0};
    coll::Trace t;
    world_->trace(from, p, zero, zero, vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP, &t);
    const int m = ents_[static_cast<size_t>(e)].model;
    return t.fraction >= 0.99f || (m >= 0 && t.model == m);
}

const float* System::offset(int e) const { return ents_[static_cast<size_t>(e)].world; }
namespace {
// Inverse of a 3x4 affine transform (rows {R|t}).
bool invert34(const float m[12], float o[12]) {
    const float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (fabsf(det) < 1e-12f) return false;
    const float k = 1.f / det;
    const float r[9] = {(e * i - f * h) * k, (c * h - b * i) * k, (b * f - c * e) * k, (f * g - d * i) * k, (a * i - c * g) * k,
                        (c * d - a * f) * k, (d * h - e * g) * k, (b * g - a * h) * k, (a * e - b * d) * k};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) o[row * 4 + col] = r[row * 3 + col];
        o[row * 4 + 3] = -(r[row * 3] * m[3] + r[row * 3 + 1] * m[7] + r[row * 3 + 2] * m[11]);
    }
    return true;
}
void mul34(const float a[12], const float b[12], float o[12]) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c)
            o[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + (c == 3 ? a[r * 4 + 3] : 0.f);
}
}  // namespace

int System::trace_breakable(const float a[3], const float b[3], float* frac) const {
    int best = -1;
    float best_t = 2.f;
    for (int e : breakables_) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (!en.spawned || en.killed || (en.health <= 0 && en.cls != Cls::Button)) continue;  // v0.66.0 a button that hears it
        // v0.62.8 a door's own hulls stop shots, so they pass through the holes in a damaged one.
        if (en.cls == Cls::PropDoor && en.model >= 0) continue;
        float at = 2.f;
        if (en.box >= 0 && ray_in_volume(en, a, b, &at) && at < best_t) {  // v0.66.0 the update's box buttons
            best_t = at;
            best = e;
        }
        for (uint32_t k = 0; k < en.prop_count; ++k) {
            const vmapfmt::PropInstance& pi = pinst_[prop_index_[en.first_prop + k]];
            const vmapfmt::PropModel& pm = pmodels_[pi.model];
            float w[12], inv[12];
            mul34(en.xf.m, pi.xform, w);
            if (!invert34(w, inv)) continue;
            float la[3], lb[3];
            for (int r = 0; r < 3; ++r) {
                la[r] = inv[r * 4] * a[0] + inv[r * 4 + 1] * a[1] + inv[r * 4 + 2] * a[2] + inv[r * 4 + 3];
                lb[r] = inv[r * 4] * b[0] + inv[r * 4 + 1] * b[1] + inv[r * 4 + 2] * b[2] + inv[r * 4 + 3];
            }
            // Slab test against the model bounds (thin panes get a unit of thickness [Ours]).
            float t0 = 0.f, t1 = 1.f;
            bool hit = true;
            for (int ax = 0; ax < 3 && hit; ++ax) {
                float lo = pm.bounds_min[ax], hi = pm.bounds_max[ax];
                if (hi - lo < 1.f) { lo -= 0.5f; hi += 0.5f; }
                const float d = lb[ax] - la[ax];
                if (fabsf(d) < 1e-9f) {
                    if (la[ax] < lo || la[ax] > hi) hit = false;
                    continue;
                }
                float u0 = (lo - la[ax]) / d, u1 = (hi - la[ax]) / d;
                if (u0 > u1) { const float tmp = u0; u0 = u1; u1 = tmp; }
                if (u0 > t0) t0 = u0;
                if (u1 < t1) t1 = u1;
                if (t0 > t1) hit = false;
            }
            if (hit && t0 < best_t) {
                best_t = t0;
                best = e;
            }
        }
    }
    if (frac) *frac = best_t;
    return best;
}

void System::kill_entity(int e) {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return;
    removed(e);
    update_world_offsets();
}

void System::fire_output(int e, const char* output) {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return;
    if (follower_) {  // v0.62.0 the host fires it
        if (follower_outputs_.size() < 64) follower_outputs_.push_back({e, output ? output : ""});
        return;
    }
    if (output && !strcmp(output, "OnTeamScored")) {  // v0.67.0 [Bin] 0x1025dab0: a can poured is a point for the team
        ++scavenge_.score;
        note_scavenge(e);
    }
    fire(e, output, kPlayer);
}

void System::note_scavenge(int e) {
    say("scavenge: %d of %d, the counter %s", scavenge_.score, scavenge_.goal, scavenge_.on ? "on" : "off");
    record(e, "_scavenge", std::to_string(scavenge_.on ? 1 : 0) + " " + std::to_string(scavenge_.score) + " " + std::to_string(scavenge_.goal));
}

void System::keys_of(int e, std::vector<std::pair<std::string, std::string>>* out) const {
    out->clear();
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return;
    const Entity& en = ents_[static_cast<size_t>(e)];
    for (uint32_t k = 0; k < en.key_count; ++k) {
        const KV& kv = keys_[en.first_key + k];
        out->push_back({str(kv.key), str(kv.value)});
    }
}

// v0.62.8 [Bin] CCarProp: the alarm. Not a second time, not while disabled; the director's panic
// event with it (here always; the game leaves the car silent when the director refuses one).
void System::car_alarm(int e, int activator) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls != Cls::CarAlarm || !en.enabled || en.alarmed || !en.spawned || en.killed) return;
    en.alarmed = true;
    en.chirp_at = 0;
    if (en.chirping) {
        en.chirping = false;
        fire(e, "OnCarAlarmChirpEnd", kWorld);
    }
    fire(e, "OnCarAlarmStart", activator);
    GameEvent ge;  // v0.63.0 [Bin] 0x1019e8fd
    ge.name = "triggered_car_alarm";
    ge.userid = activator == kPlayer ? 1 : 0;
    events_.push_back(ge);
    en.alarm_end = time_ + 15.f;  // [Bin] car_alarm_duration
    DirectorCommand c;
    c.kind = DirectorCommand::Panic;
    director_cmds_.push_back(c);
    say("car alarm: entity %d", e);
}

void System::note_gunfire(const float at[3]) {
    if (follower_) return;
    for (int e : cars_) {
        Entity& en = ents_[static_cast<size_t>(e)];
        if (!en.enabled || en.alarmed || en.chirping || en.chirp_at > 0 || time_ < en.chirp_next || !en.spawned || en.killed) continue;
        float p[3];
        position(e, p);
        const float dx = p[0] - at[0], dy = p[1] - at[1], dz = p[2] - at[2];
        if (dx * dx + dy * dy + dz * dz < 350.f * 350.f) en.chirp_at = time_ + 0.2f;  // [Bin] car_alarm_chirp_distance
    }
}

bool System::alarm_car_ahead(const float eye[3], const float fwd[3], float range, float cone, float at[3]) const {
    for (int e : cars_) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (!en.enabled || en.alarmed || !en.spawned || en.killed) continue;
        float p[3];
        position(e, p);
        const float d[3] = {p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]};
        const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (l > range || d[0] * fwd[0] + d[1] * fwd[1] + d[2] * fwd[2] <= cone * l) continue;
        memcpy(at, p, sizeof p);
        return true;
    }
    return false;
}

bool System::melee_car(const float a[3], const float b[3]) {
    if (cars_.empty() || !world_) return false;
    const float zero[3] = {0, 0, 0};
    coll::Trace t;
    world_->trace(a, b, zero, zero, vmapfmt::MASK_SHOT, &t);
    const int e = t.fraction < 1.f && t.model >= 0 ? model_entity(t.model) : -1;
    if (e < 0 || (ents_[static_cast<size_t>(e)].cls != Cls::CarAlarm && ents_[static_cast<size_t>(e)].cls != Cls::CarGlass)) return false;
    damage(e, 1.f, kDmgMelee);
    return true;
}

void System::update_cars(const PlayerView& pv) {
    // [Bin] CTerrorPlayer tells the car it has come to stand on; a follower passes it to the host.
    bool on = false;
    if (pv.present && pv.alive && pv.ground_model >= 0 && !cars_.empty()) {
        const int e = model_entity(pv.ground_model);
        if (e >= 0 && ents_[static_cast<size_t>(e)].cls == Cls::CarAlarm) {
            on = true;
            if (!on_car_) damage(e, 1.f, kDmgMelee);
        }
    }
    on_car_ = on;
    if (follower_) return;
    for (int e : cars_) {
        Entity& en = ents_[static_cast<size_t>(e)];
        if (en.chirp_at > 0 && time_ >= en.chirp_at) {
            en.chirp_at = 0;
            en.chirping = true;
            en.chirp_next = time_ + 3.f;  // [Bin] car_alarm_chirp_interval
            en.chirp_end = time_ + 1.f;   // [Bin] car_alarm_chirp_duration
            fire(e, "OnCarAlarmChirpStart", kWorld);
        }
        if (en.chirping && time_ >= en.chirp_end) {
            en.chirping = false;
            fire(e, "OnCarAlarmChirpEnd", kWorld);
        }
        if (en.alarm_end > 0 && time_ >= en.alarm_end) {
            en.alarm_end = 0;
            fire(e, "OnCarAlarmEnd", kWorld);
        }
    }
}

float System::barrel_share(uint32_t type, float distance) {
    if (!(type & (kDmgBuckshot | kDmgBlast | kDmgBurn | kDmgBullet)) || (type & kDmgBarrel)) return 0;
    if (!(type & (kDmgBuckshot | kDmgBullet)) || distance < 0) return 1.f;
    const float full = type & kDmgBuckshot ? 600.f : 1000.f, none = type & kDmgBuckshot ? 1000.f : 1800.f;
    return distance <= full ? 1.f : distance >= none ? 0.f : 1.f - (distance - full) / (none - full);
}

bool System::damage_by_tank(int e, float amount, uint32_t type, const float* from) {
    by_ = obst::By::Tank;
    const bool broke = damage(e, amount, type, from);
    by_ = obst::By::Survivor;
    return broke;
}

bool System::damage(int e, float amount, uint32_t type, const float* from) {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return false;
    if (const Entity& oe = ents_[static_cast<size_t>(e)]; oe.only != obst::Only::Anyone && !net_applying_) {  // v1.0.6 (a joined player's damage too)
        if (!obst::may_break(oe.only, by_)) return false;
        if (oe.prop_count) amount = oe.health * 10.f;  // [Bin] 0x101a6b09: a prop goes with the first blow
    }
    if (type != kDmgAny && !net_applying_ && ents_[static_cast<size_t>(e)].cls == Cls::FuelBarrel) {  // v0.66.0
        const Entity& b = ents_[static_cast<size_t>(e)];
        float far = -1;
        if (from) {
            const float d[3] = {b.origin[0] + b.world[0] - from[0], b.origin[1] + b.world[1] - from[1], b.origin[2] + b.world[2] - from[2]};
            far = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }
        amount *= barrel_share(type, far);
        if (amount <= 0) return false;
    }
    {   // v0.62.8 a car with an alarm (or its glass): the hit sets it off, the car itself stays whole.
        const Entity& ce = ents_[static_cast<size_t>(e)];
        if (ce.cls == Cls::CarAlarm || ce.cls == Cls::CarGlass) {
            const int car = ce.cls == Cls::CarGlass ? ce.parent : e;
            if (car < 0 || (type != kDmgAny && !(type & (kDmgBullet | kDmgMelee)))) return false;
            const Entity& c = ents_[static_cast<size_t>(car)];
            if (c.cls != Cls::CarAlarm || !c.spawned || c.killed || c.alarmed) return false;
            if (follower_ && !net_applying_) {
                if (follower_damage_.size() < 64) follower_damage_.push_back({car, amount > 1.f ? amount : 1.f});
            } else if (!follower_) {
                car_alarm(car, attacker_);
            }
            return false;
        }
    }
    if (type != kDmgAny && !net_applying_) {  // v0.62.8 [SDK] CBreakable::OnTakeDamage
        const Entity& ce = ents_[static_cast<size_t>(e)];
        if (amount < static_cast<float>(keyi(e, "minhealthdmg", 0))) return false;
        if (!passes_damage(ce.damage_filter, type)) return false;
    }
    if (ents_[static_cast<size_t>(e)].cls == Cls::Button) {  // v0.66.0
        if (!ents_[static_cast<size_t>(e)].spawned || ents_[static_cast<size_t>(e)].killed) return false;
        if (!follower_ || net_applying_) hit_button(e, attacker_);
        else if (follower_damage_.size() < 64) follower_damage_.push_back({e, amount});
        return false;
    }
    if (type != kDmgAny && ents_[static_cast<size_t>(e)].cls != Cls::PropDoor && ents_[static_cast<size_t>(e)].cls != Cls::PropWall) {
        // v0.65.0 [Bin] 0x10197a80 ([SDK] GetBreakableDamage): by the kind of damage.
        if (is_class(e, "func_breakable_surf")) {  // [SDK] any hit breaks the pane; fire does not
            if (type & kDmgBurn) return false;
            amount = fmaxf(amount, ents_[static_cast<size_t>(e)].health);
        } else {
            float k[4];
            scales(e, k);
            if (type & kDmgBullet) amount *= type & kDmgBuckshot ? k[0] * 2.f : k[0];
            if (type & (kDmgClub | kDmgMelee)) amount *= k[1];
            if (type & kDmgBlast) amount *= k[2];
            if (type & kDmgBurn) amount *= k[3];
            if ((type & kDmgSlash) && (type & kDmgCrush)) amount *= 10.f;
        }
        if (amount <= 0) return false;
    }
    if (ents_[static_cast<size_t>(e)].cls == Cls::PropDoor || ents_[static_cast<size_t>(e)].cls == Cls::PropWall) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        // v0.62.8 [Bin] CPropDoorRotatingBreakable::OnTakeDamage (0x101a3990): a blast of 40 or more,
        // and any with DMG_BLAST_SURFACE (every grenade's), is the whole door's health; then the scales of the model it is now ([Data] Door.Standard while whole).
        if (en.unbreakable || en.rescue) return false;
        if (type != kDmgAny) {
            const DoorStage* d = en.stage ? &door_stages_[en.first_stage + static_cast<uint32_t>(en.stage) - 1] : nullptr;
            if ((type & kDmgBlast) && (amount >= 40.f || (type & kDmgBlastSurface))) amount = en.max_health;
            if (type & kDmgBlast) amount *= d ? d->blast : 1.5f;
            else if (type & kDmgBullet) amount *= (d ? d->bullets : 1.f) * (type & kDmgBuckshot ? 2.f : 1.f);
            else if (type & (kDmgClub | kDmgMelee)) amount *= d ? d->club : 1.25f;
            if (amount <= 0) return false;
        }
    }
    if (follower_ && !net_applying_) {  // v0.62.0 the host does it, and its record breaks it here
        const Entity& fe = ents_[static_cast<size_t>(e)];
        if (fe.spawned && !fe.killed && fe.health > 0 && follower_damage_.size() < 64) follower_damage_.push_back({e, amount});
        return false;
    }
    if (physics && type != kDmgAny) physics->damaged(e, amount);  // v1.1.0
    Entity& en = ents_[static_cast<size_t>(e)];
    if (!en.spawned || en.killed || en.health <= 0) return false;
    en.health -= amount;
    record(e, "_damage", std::to_string(amount));  // v0.61.0
    if (en.health > 0) {
        if (en.stage_count) door_damaged(e);
        return false;
    }
    fire(e, "OnBreak", attacker_);
    removed(e);
    update_world_offsets();
    break_pieces(e);
    char cn[48];
    say("break: entity %d (%s)", e, classname(e, cn, sizeof cn));
    if (en.cls == Cls::FuelBarrel && blown_.size() < 64) {
        Blown b;
        b.entity = e;
        b.by = attacker_;
        float lo[3], hi[3];
        if (world_box(en, lo, hi)) for (int a = 0; a < 3; ++a) b.at[a] = (lo[a] + hi[a]) * 0.5f;
        else for (int a = 0; a < 3; ++a) b.at[a] = en.origin[a] + en.world[a];
        blown_.push_back(b);
    }
    return true;
}

// v0.62.8 [Bin] a door with n damaged models takes the next each time its health falls by another
// max / (n + 1); the pieces of the model it was come off.
void System::door_damaged(int e) {
    Entity& en = ents_[static_cast<size_t>(e)];
    const int n = static_cast<int>(en.stage_count);
    const int step = static_cast<int>(en.max_health) / (n + 1);
    if (step <= 0) return;
    int want = 0;
    while (want < n && en.health < en.max_health - static_cast<float>(step * (want + 1))) ++want;
    if (want <= en.stage) return;
    while (en.stage < want) {
        break_pieces(e);
        ++en.stage;
    }
    changed(e);
    update_world_offsets();
    say("door: entity %d damaged to %d of %d", e, en.stage, n);
}

int System::damage_breakables_near(const float eye[3], const float fwd[3], float range, float cone_cos, float amount, uint32_t type) {
    int n = 0;
    const std::vector<int> list = breakables_;  // damage() may change states
    for (int e : list) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (!en.spawned || en.killed || (en.health <= 0 && en.cls != Cls::Button)) continue;  // v0.66.0 a button that hears it
        // v0.62.8: a func_breakable's brushes too (before, only props).
        const uint32_t parts = en.prop_count ? en.prop_count : en.model >= 0 ? 1u : 0u;
        if (en.box >= 0) {  // v0.66.0 the update's box buttons: what the blow points at
            const float end[3] = {eye[0] + fwd[0] * range, eye[1] + fwd[1] * range, eye[2] + fwd[2] * range};
            float f;
            if (ray_in_volume(en, eye, end, &f) && damage(e, amount, type)) ++n;
            continue;
        }
        for (uint32_t k = 0; k < parts; ++k) {
            float le[3], lf[3], c[3];
            const float tip[3] = {eye[0] + fwd[0], eye[1] + fwd[1], eye[2] + fwd[2]};
            en.xf.apply_inverse(tip, lf);
            const float d2 = box_near(en, k, eye, c, le);
            if (d2 > range * range) continue;
            for (int a = 0; a < 3; ++a) lf[a] -= le[a];
            const float d = sqrtf(d2);
            if (d > 1e-3f && ((c[0] - le[0]) * lf[0] + (c[1] - le[1]) * lf[1] + (c[2] - le[2]) * lf[2]) / d < cone_cos) continue;
            if (damage(e, amount, type)) ++n;
            break;
        }
    }
    if (physics && (type & (kDmgClub | kDmgMelee))) physics->swing(eye, fwd, range, cone_cos, amount, !(type & kDmgMelee), attacker_);  // v1.1.0
    return n;
}

bool System::alive(int e) const { return ents_[static_cast<size_t>(e)].spawned && !ents_[static_cast<size_t>(e)].killed; }
bool System::locked(int e) const { return ents_[static_cast<size_t>(e)].locked; }
const char* System::classname(int e, char* buf, int size) const {
    snprintf(buf, static_cast<size_t>(size), "%s", str(ents_[static_cast<size_t>(e)].classname).c_str());
    return buf;
}

const char* System::targetname(int e, char* buf, int size) const {
    snprintf(buf, static_cast<size_t>(size), "%s", str(ents_[static_cast<size_t>(e)].targetname).c_str());
    return buf;
}


// ---- break pieces (v11 glass shatter) ------------------------------------------------------
namespace {

void mat_mul(const float a[9], const float b[9], float o[9]) {
    float t[9];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) t[r * 3 + c] = a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] + a[r * 3 + 2] * b[6 + c];
    memcpy(o, t, sizeof t);
}
void mat_vec(const float m[9], const float v[3], float o[3]) {
    const float t[3] = {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
    memcpy(o, t, sizeof t);
}
void mat_tvec(const float m[9], const float v[3], float o[3]) {  // transpose times v
    const float t[3] = {m[0] * v[0] + m[3] * v[1] + m[6] * v[2], m[1] * v[0] + m[4] * v[1] + m[7] * v[2], m[2] * v[0] + m[5] * v[1] + m[8] * v[2]};
    memcpy(o, t, sizeof t);
}
void cross(const float a[3], const float b[3], float o[3]) {
    const float t[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    memcpy(o, t, sizeof t);
}
float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// Rotation by angle |w| dt about w (Rodrigues), rows.
void rotation_of(const float w[3], float dt, float R[9]) {
    const float l = sqrtf(dot(w, w));
    const float ang = l * dt;
    if (ang < 1e-6f) {
        const float id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        memcpy(R, id, sizeof id);
        return;
    }
    const float x = w[0] / l, y = w[1] / l, z = w[2] / l, c = cosf(ang), sn = sinf(ang), t = 1 - c;
    const float m[9] = {t * x * x + c,     t * x * y - sn * z, t * x * z + sn * y,
                        t * x * y + sn * z, t * y * y + c,     t * y * z - sn * x,
                        t * x * z - sn * y, t * y * z + sn * x, t * z * z + c};
    memcpy(R, m, sizeof m);
}

void orthonormalize(float q[9]) {
    float* a = q;
    float* b = q + 3;
    float la = sqrtf(dot(a, a));
    for (int k = 0; k < 3; ++k) a[k] /= la;
    const float d = dot(a, b);
    for (int k = 0; k < 3; ++k) b[k] -= d * a[k];
    float lb = sqrtf(dot(b, b));
    for (int k = 0; k < 3; ++k) b[k] /= lb;
    cross(a, b, q + 6);
}

}  // namespace

void System::piece_state(const BreakPiece& p) {
    // The renderer moves an instance by Xf from where it was placed: world = Xf * (R0 s + t0).
    // A piece is world = q (s - cm) + pos, so Xf = {q R0^T | pos - q cm - q R0^T t0}.
    PropState& ps = props_[p.inst];
    const float* x = pinst_[p.inst].xform;
    const float R0[9] = {x[0], x[1], x[2], x[4], x[5], x[6], x[8], x[9], x[10]};
    const float t0[3] = {x[3], x[7], x[11]};
    float R0t[9] = {R0[0], R0[3], R0[6], R0[1], R0[4], R0[7], R0[2], R0[5], R0[8]};
    float M[9];
    mat_mul(p.q, R0t, M);
    float qc[3], mt[3];
    mat_vec(p.q, p.cm, qc);
    mat_vec(M, t0, mt);
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k) ps.xf.m[r * 4 + k] = M[r * 3 + k];
        ps.xf.m[r * 4 + 3] = p.pos[r] - qc[r] - mt[r];
    }
    ps.visible = p.active && p.alpha > 0.f;
    ps.alpha = p.alpha;
    note_prop(p.inst);  // v0.63.4
}

bool System::viewer_hears(const float at[3]) const {
    return !viewer_on_ || vmapfmt::vis_heard(vis_, vmapfmt::vis_cluster(vis_, at), vmapfmt::vis_cluster(vis_, viewer_));
}

void System::break_pieces(int e) {
    bool sounded = false;
    {   // v0.66.6 [SDK] CBreakableProp::Break: each player's own game makes the pieces, and only those are told to whose
        // eyes are where the prop's middle could be heard (te->PhysicsProp through a CPASFilter). What a map breaks far
        // away leaves none. Nor what it breaks as it begins ([SDK] logic_auto, 0.2 s into it), when nobody's game has
        // finished loading it: c4m3 does away with its 27 windows and cups like that, 231 pieces. [Est] a second.
        // Not a fuel barrel's: those are things of the map's own.
        const Entity& en = ents_[static_cast<size_t>(e)];
        float lo[3], hi[3];
        if (viewer_on_ && time_ < 1.f && en.cls != Cls::FuelBarrel) return;
        if (en.cls != Cls::FuelBarrel && world_box(en, lo, hi)) {
            const float mid[3] = {0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]), 0.5f * (lo[2] + hi[2])};
            if (!viewer_hears(mid)) return;
        }
    }
    for (BreakPiece& p : pieces_) {
        if (p.active || pinst_[p.parent].entity != static_cast<uint32_t>(e)) continue;
        const Entity& en = ents_[static_cast<size_t>(e)];
        // v0.62.8 a door's: those of the model it is now; broken, of all it had left ([Bin] Break).
        const int of = static_cast<int>(vmapfmt::prop_stage(pinst_[p.parent].flags));
        if (en.killed ? of < en.stage : of != en.stage) continue;
        // [SDK] PropBreakableCreateAll: the piece starts where the prop is, with its angles.
        const float* x = pinst_[p.inst].xform;
        const float R0[9] = {x[0], x[1], x[2], x[4], x[5], x[6], x[8], x[9], x[10]};
        float c[3];
        mat_vec(R0, p.cm, c);
        for (int a = 0; a < 3; ++a) c[a] += x[a * 4 + 3];
        en.xf.apply(c, p.pos);
        const float Re[9] = {en.xf.m[0], en.xf.m[1], en.xf.m[2], en.xf.m[4], en.xf.m[5], en.xf.m[6], en.xf.m[8], en.xf.m[9], en.xf.m[10]};
        mat_mul(Re, R0, p.q);
        // ... and bursts out from the prop's origin through its own centre at `burst` units/s
        // (the prop itself is still: no velocity of its own).
        const float* px = pinst_[p.parent].xform;
        const float po[3] = {px[3], px[7], px[11]};
        float o[3];
        en.xf.apply(po, o);
        float d[3] = {p.pos[0] - o[0], p.pos[1] - o[1], p.pos[2] - o[2]};
        const float l = sqrtf(dot(d, d));
        for (int a = 0; a < 3; ++a) {
            p.vel[a] = l > 1e-4f && !p.motion_disabled ? d[a] / l * p.burst : 0.f;
            p.w[a] = 0.f;
        }
        // v0.66.0 [Bin] a fuel barrel's base goes down its axis, half as fast again downwards; its four
        // other pieces up. [Ours] the turning, 20 degrees a second at most, is left out: the first
        // bounce gives far more.
        auto some = [](float a, float b) { return a + (b - a) * static_cast<float>(rand()) / static_cast<float>(RAND_MAX); };
        if (p.fuel == 1) {
            const float v = some(700.f, 1000.f);
            for (int a = 0; a < 3; ++a) p.vel[a] = -p.q[a * 3 + 2] * v * (a == 2 ? 1.5f : 1.f);
        } else if (p.fuel == 2) {
            p.vel[0] = some(-200.f, 200.f);
            p.vel[1] = some(-200.f, 200.f);
            p.vel[2] = some(700.f, 1000.f);
        }
        p.active = true;
        p.resting = p.motion_disabled;
        p.body = false;
        if (physics && !p.fuel) {  // v1.1.0 [SDK] with the speed its owner had
            float v[3], w[3], at[12], cm[3];
            physics->speed(e, v, w);
            for (int a = 0; a < 3; ++a) v[a] += p.vel[a];
            mat_vec(p.q, p.cm, cm);
            for (int a = 0; a < 3; ++a) {
                memcpy(at + a * 4, p.q + a * 3, 12);
                at[a * 4 + 3] = p.pos[a] - cm[a];
            }
            p.body = physics->piece(p.inst, at, v, w, p.motion_disabled);
        }
        p.age = 0;
        p.alpha = 1;
        p.still = 0;
        props_[p.inst].paint = en.paint;  // v0.66.4 [Bin] client.dll 0x10176bb0: the colour its owner has now
        piece_state(p);
        // [SDK] PhysBreakSound: the prop's surface "break" sound, once.
        if (!sounded && p.sound[0]) {
            SoundCommand sc;
            sc.kind = SoundCommand::Play;
            sc.entity = e;
            sc.name = p.sound;
            position(e, sc.pos);
            sc.volume = 1.f;
            sound_cmds_.push_back(sc);
            sounded = true;
        }
    }
}

bool System::flying_piece(int i, bool* up, float pos[3]) const {
    int n = 0;
    for (const BreakPiece& p : pieces_) {
        if (p.fuel != 2 || n++ != i) continue;
        *up = p.active;
        memcpy(pos, p.pos, 12);
        return true;
    }
    return false;
}

uint32_t System::pieces_shown() const {
    uint32_t n = 0;
    for (const BreakPiece& p : pieces_) n += p.active;
    return n;
}

void System::step_pieces(float dt) {
    // [Ours] a small rigid-body stand-in for the game's physics (vphysics is not ours to copy):
    // each piece is a box the size of its model, unit mass, falling at sv_gravity 800 ([SDK]
    // default; = movement's gravity) and bouncing off the world at its corners with its
    // surface's elasticity and friction ([Data] surfaceproperties). It rests once still.
    const float kGravity = 800.f;
    for (BreakPiece& p : pieces_) {
        if (!p.active) continue;
        p.age += dt;
        // [SDK] SUB_StartFadeOut(fadetime) then SUB_PerformFadeOut: 256 alpha a second.
        if (p.fade_time > 0 && p.age > p.fade_time) {
            p.alpha -= fminf(dt, 0.1f) * 256.f / 255.f;
            if (p.alpha <= 0) {
                p.alpha = 0;
                p.active = false;
                if (p.body && physics) physics->piece_gone(p.inst);  // v1.1.0
            }
        }
        if (p.body && p.active && physics) {  // v1.1.0
            float at[12], cm[3];
            if (physics->piece_now(p.inst, at)) {
                for (int a = 0; a < 3; ++a) memcpy(p.q + a * 3, at + a * 4, 12);
                mat_vec(p.q, p.cm, cm);
                for (int a = 0; a < 3; ++a) p.pos[a] = at[a * 4 + 3] + cm[a];
            }
            piece_state(p);
            continue;
        }
        if (!p.resting && world_) {
            const int steps = dt > 1.f / 50.f ? 2 : 1;
            const float h = dt / static_cast<float>(steps);
            bool looked = false;  // v0.66.6 near_ is this piece's
            for (int sstep = 0; sstep < steps; ++sstep) {
                p.vel[2] -= kGravity * h;
                float np[3], R[9], nq[9];
                for (int a = 0; a < 3; ++a) np[a] = p.pos[a] + p.vel[a] * h;
                rotation_of(p.w, h, R);
                mat_mul(R, p.q, nq);
                // The corner that hits first, swept from its old place to its new one.
                float best = 2.f, hit_n[3] = {0, 0, 0}, hit_p[3] = {0, 0, 0};
                // Its eight corners and its centre (corners that start inside the wall it was set
                // in are skipped; the centre keeps it from passing through anything).
                float from[9][3], to[9][3], lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
                for (int k = 0; k < 9; ++k) {
                    float lc[3] = {(k & 1) ? p.ext[0] : -p.ext[0], (k & 2) ? p.ext[1] : -p.ext[1], (k & 4) ? p.ext[2] : -p.ext[2]};
                    if (k == 8) lc[0] = lc[1] = lc[2] = 0.f;
                    mat_vec(p.q, lc, from[k]);
                    mat_vec(nq, lc, to[k]);
                    for (int a = 0; a < 3; ++a) {
                        from[k][a] += p.pos[a];
                        to[k][a] += np[a];
                        lo[a] = fminf(lo[a], fminf(from[k][a], to[k][a]));
                        hi[a] = fmaxf(hi[a], fmaxf(from[k][a], to[k][a]));
                    }
                }
                // v0.66.6 what is there is looked up once for all nine, and for the frame's second step if that stays
                // in the same place: nine traces through the map's grid each step were 10 ms of a frame for a broken door.
                if (!looked || !near_.holds(lo, hi)) {
                    for (int a = 0; a < 3 && sstep + 1 < steps; ++a) {
                        const float on = fabsf(p.vel[a]) * h + 2.f;
                        lo[a] -= on;
                        hi[a] += on;
                    }
                    world_->gather(lo, hi, vmapfmt::MASK_SOLID, &near_);
                    looked = true;
                }
                for (int k = 0; k < 9 && !near_.empty(); ++k) {
                    coll::Trace tr;
                    world_->trace_near(near_, from[k], to[k], vmapfmt::MASK_SOLID, &tr);
                    if (tr.start_solid || tr.fraction >= 1.f || tr.fraction >= best) continue;
                    best = tr.fraction;
                    memcpy(hit_n, tr.normal, sizeof hit_n);
                    memcpy(hit_p, tr.end, sizeof hit_p);
                }
                if (best > 1.f) {
                    memcpy(p.pos, np, sizeof np);
                    memcpy(p.q, nq, sizeof nq);
                    continue;
                }
                // v0.66.0 [Bin] (server.dll 0x102c04b0) a barrel's flying piece breaks up on what it falls on.
                if (p.fuel == 2 && p.vel[2] < 0.f && hit_n[2] > 0.f) {
                    p.active = false;
                    break;
                }
                // Up to the contact, then an impulse at the corner: restitution along the
                // normal, Coulomb friction along the surface.
                for (int a = 0; a < 3; ++a) p.pos[a] += p.vel[a] * h * best + hit_n[a] * 0.03f;
                float r[3] = {hit_p[0] - p.pos[0], hit_p[1] - p.pos[1], hit_p[2] - p.pos[2]};
                auto inv_inertia = [&](const float v[3], float out[3]) {  // q I^-1 q^T v
                    float b[3];
                    mat_tvec(p.q, v, b);
                    for (int a = 0; a < 3; ++a) b[a] *= p.inv_i[a];
                    mat_vec(p.q, b, out);
                };
                float wr[3], vr[3];
                cross(p.w, r, wr);
                for (int a = 0; a < 3; ++a) vr[a] = p.vel[a] + wr[a];
                const float vn = dot(vr, hit_n);
                if (vn >= 0.f) continue;
                auto k_along = [&](const float dir[3]) {
                    float rn[3], t[3], u[3];
                    cross(r, dir, rn);
                    inv_inertia(rn, t);
                    cross(t, r, u);
                    return 1.f + dot(u, dir);
                };
                const float jn = -(1.f + p.elasticity) * vn / k_along(hit_n);
                float J[3] = {hit_n[0] * jn, hit_n[1] * jn, hit_n[2] * jn};
                float vt[3] = {vr[0] - vn * hit_n[0], vr[1] - vn * hit_n[1], vr[2] - vn * hit_n[2]};
                const float vtl = sqrtf(dot(vt, vt));
                if (vtl > 1e-4f) {
                    const float tdir[3] = {vt[0] / vtl, vt[1] / vtl, vt[2] / vtl};
                    const float jt = fminf(p.friction * jn, vtl / k_along(tdir));
                    for (int a = 0; a < 3; ++a) J[a] -= tdir[a] * jt;
                }
                float rj[3], dw[3];
                cross(r, J, rj);
                inv_inertia(rj, dw);
                for (int a = 0; a < 3; ++a) {
                    p.vel[a] += J[a];
                    p.w[a] += dw[a];
                }
            }
            orthonormalize(p.q);
            // Rest after half a second slow (no more simulation for it). [Ours]
            const float sp = dot(p.vel, p.vel), sw = dot(p.w, p.w);
            p.still = (sp < 15.f * 15.f && sw < 1.f) ? p.still + dt : 0.f;
            if (p.still > 0.5f) p.resting = true;
            if (p.age > 30.f) p.resting = true;  // never fell onto anything
        }
        piece_state(p);
    }
}

std::string System::landmark_to(const char* map) const {
    std::string any;
    for (size_t i = 0; i < ents_.size(); ++i) {
        if (ents_[i].cls != Cls::ChangeLevel) continue;
        const Str to = key(static_cast<int>(i), "map"), mark = key(static_cast<int>(i), "landmark");
        if (!mark.n || !ieq(to, map)) continue;
        if (!ents_[i].killed) return std::string(mark.p, mark.n);
        any.assign(mark.p, mark.n);
    }
    return any;
}

bool System::landmark(const char* name, float out[3]) const {
    if (!name || !*name) return false;
    for (size_t i = 0; i < ents_.size(); ++i) {
        if (!ieq(ents_[i].classname, "info_landmark") || !ieq(key(static_cast<int>(i), "targetname"), name)) continue;
        memcpy(out, ents_[i].origin, 3 * sizeof(float));
        return true;
    }
    return false;
}

// v1.0.6 [Bin] 0x10275fb0 the rescue's trigger: the trigger_multiple whose box holds `at` in x and y and whose origin is no
// lower. 0x1027ad80, 0x101f7ea0: what it does once the whole team is in, it does with the first one.
void System::set_rescue(bool gnome, bool first, const float* at) {
    needs_gnome_ = gnome;
    rescue_trigger_ = -1;
    for (size_t e = 0; at && e < ents_.size() && rescue_trigger_ < 0; ++e) {
        const Entity& en = ents_[e];
        if (en.cls != Cls::TriggerMultiple || en.killed || en.model < 0 || en.origin[2] < at[2]) continue;
        float lo[3], hi[3];
        volume_bounds(en, lo, hi);
        if (at[0] >= lo[0] && at[0] <= hi[0] && at[1] >= lo[1] && at[1] <= hi[1]) rescue_trigger_ = static_cast<int>(e);
    }
    if (rescue_trigger_ < 0 || (!gnome && !first)) return;
    int moved = 0;
    for (Output& o : outputs_)
        if (first && o.owner == rescue_trigger_ && ieq(o.name, "OnEntireTeamStartTouch")) o.name = Str{"OnStartTouch", 12}, ++moved;
    say("the rescue leaves by trigger %d%s%s", rescue_trigger_, gnome ? ", with the gnome" : "", moved ? ", with the first one in it" : "");
}

// The end saferoom. [Data] each chapter's info_changelevel is a volume over the end saferoom
// naming the next "map" (c1m1: c1m2_streets) and a landmark; spawnflags 1 = it does not fire on
// touch alone. [Obs] in the game the chapter ends when the survivors are inside and the saferoom
// door (prop_door_rotating_checkpoint) is shut, with every living survivor inside and no
// infected inside. [Ours] the volume's doors are the checkpoint doors within 64 units of it;
// with none, standing inside is enough. trigger_changelevel (c4m4) is the same entity.
// v0.60.0 [Bin] the check is CChangeLevel's ChangelevelThink (server.dll 0x10256a80), which
// sets its next think 1.0 s on each time it runs: the chapter ends at the first think after the
// door shuts with everyone inside, up to a second later ([Obs] "about a second").
void System::check_level_change(const PlayerView& pv, float dt) {
    if (!level_change_.empty() || !world_ || !pv.present || !pv.alive) return;
    changelevel_think_ -= dt;
    if (changelevel_think_ > 0) return;
    changelevel_think_ = 1.0f;
    for (int e : changelevels_) {
        Entity& en = ents_[static_cast<size_t>(e)];
        if (!en.spawned || en.killed || !en.enabled || en.value != 0) continue;
        const uint32_t m = static_cast<uint32_t>(en.model);
        if (!world_->box_in_model(m, pv.feet, pv.mins, pv.maxs)) continue;
        bool shut = true;
        static const float kMin[3] = {-64, -64, -64}, kMax[3] = {64, 64, 64};
        for (size_t d = 0; d < ents_.size() && shut; ++d) {
            const Entity& door = ents_[d];
            if (door.cls != Cls::PropDoor || door.killed || !door.spawned) continue;
            if (!ieq(door.classname, "prop_door_rotating_checkpoint")) continue;
            if (!world_->box_in_model(m, door.origin, kMin, kMax)) continue;
            if (door.moving || fabsf(door.angle) > 1.f) shut = false;
        }
        if (!shut) continue;
        // v0.50.1 [Obs] every living survivor inside and no infected inside.
        bool team_in = true;
        // A bot counts once its whole hull is in: the four corners of its footprint, 8 up. [Ours]
        static const float kPoint[3] = {0, 0, 0};
        for (int i = 0; i < pv.other_count && team_in; ++i)
            for (int c = 0; c < 4 && team_in && pv.others[i].team == 2; ++c) {
                const float* f = pv.others[i].feet;
                const float pt[3] = {f[0] + ((c & 1) ? 16.f : -16.f), f[1] + ((c & 2) ? 16.f : -16.f), f[2] + 8.f};
                if (!world_->box_in_model(m, pt, kPoint, kPoint)) team_in = false;
            }
        if (!team_in) continue;
        bool clear = true;
        static const float kInfMin[3] = {-16, -16, 0}, kInfMax[3] = {16, 16, 71};
        for (int i = 0; i < pv.other_count && clear; ++i)
            if (pv.others[i].team == 3 && world_->box_in_model(m, pv.others[i].feet, kInfMin, kInfMax)) clear = false;
        if (!clear) {
            if (!blocked_said_) say("info_changelevel %d: door shut but infected are inside", e);
            blocked_said_ = true;
            continue;
        }
        const Str mp = key(e, "map");
        if (!mp.n) continue;
        if (needs_gnome_) {  // v1.0.6 [Bin] 0x10275d90
            bool there = pv.weapon && !strcmp(pv.weapon, "weapon_gnome");
            for (int i = 0; i < pv.other_count; ++i) there = there || pv.others[i].gnome;
            if (!there) {
                gnome_wanted_ = true;
                continue;
            }
        }
        en.value = 1;  // once
        level_change_.assign(mp.p, mp.n);
        fire(e, "OnChangeLevel", kPlayer);
        say("info_changelevel %d: chapter over, next map %s", e, level_change_.c_str());
        return;
    }
}
}  // namespace ent

namespace ent {

std::vector<int> System::mounted_guns() const {
    std::vector<int> out;
    for (size_t i = 0; i < ents_.size(); ++i)
        if (ents_[i].cls == Cls::MountedGun && ents_[i].spawned && !ents_[i].killed) out.push_back(static_cast<int>(i));
    return out;
}

std::vector<int> System::animated_props() const {
    std::vector<int> out;
    for (size_t i = 0; i < ents_.size(); ++i) {
        const Entity& en = ents_[i];
        if (en.cls == Cls::MountedGun || en.cls == Cls::Cabinet) out.push_back(static_cast<int>(i));  // v0.62.8 posed by its aim; v0.66.0
        if (en.cls != Cls::PropDynamic) continue;
        bool want = key(static_cast<int>(i), "DefaultAnim").n > 0;
        for (size_t k = 0; !want && k < outputs_.size(); ++k) {
            const Output& o = outputs_[k];
            if (!(ieq(o.input, "SetAnimation") || ieq(o.input, "SetDefaultAnimation") || ieq(o.input, "SetAnimationNoReset"))) continue;
            if (en.targetname.n && names_match(o.target, en.targetname)) want = true;
        }
        if (want) out.push_back(static_cast<int>(i));
    }
    return out;
}

uint32_t System::paint(int e) const {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return 0;
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (en.paint) return en.paint;
    const Str rgb = key(e, "rendercolor");
    if (rgb.empty()) return 0;
    const uint32_t c = paint_of(str(rgb).c_str());
    return c == (PropState::kPainted | 0xFFFFFFu) ? 0 : c;
}

void System::set_follower(int e, const float* xf) {
    const int m = model_of(e);
    if (m < 0) return;
    Follower* f = nullptr;
    for (Follower& k : followers_)
        if (k.model == m) f = &k;
    if (!f) {
        followers_.push_back(Follower());
        f = &followers_.back();
        f->model = m;
    }
    f->none = !xf;
    if (xf) memcpy(f->xf.m, xf, sizeof f->xf.m);
    changed(e);
}

void System::set_anim_drawn(int e, bool on) {
    if (e >= 0 && static_cast<size_t>(e) < ents_.size()) {
        ents_[static_cast<size_t>(e)].anim_drawn = on;
        changed(e);
    }
}

bool System::drawn(int e) const {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return false;
    const Entity& en = ents_[static_cast<size_t>(e)];
    return en.spawned && !en.killed && en.visible && !en.render_none;
}

const Xf& System::transform(int e) const { return ents_[static_cast<size_t>(e)].xf; }

void System::animation_done(int e) {
    if (e >= 0 && static_cast<size_t>(e) < ents_.size()) fire(e, "OnAnimationDone", kWorld);
}

}  // namespace ent

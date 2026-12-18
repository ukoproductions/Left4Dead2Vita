#include "entities.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include "damage.h"

namespace ent {

namespace {

constexpr int kPlayer = -2;  // activator / caller id of the survivor
constexpr int kWorld = -1;
// [Bin] cvar elevator_movedelay, "Time delay for elevator movement start" (server.dll strings).
constexpr float kElevatorMoveDelay = 0.75f;
// [Bin] cvar z_use_tolerance (server.dll strings): how far from the view direction a usable
// entity may be, as a cosine.
constexpr float kUseTolerance = 0.82f;
// player_use_radius exists in server.dll [Bin] but its default was not found; 96 [Ours].
constexpr float kUseRadius = 96.f;
// [SDK] trigger_hurt hurts what touches it every half second, damage x 0.5 each time.
constexpr float kHurtInterval = 0.5f;

inline char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

bool ieq(const Str& a, const char* b) {
    const size_t n = strlen(b);
    if (a.n != n) return false;
    for (uint32_t i = 0; i < a.n; ++i)
        if (lower(a.p[i]) != lower(b[i])) return false;
    return true;
}
bool ieq(const Str& a, const Str& b) {
    if (a.n != b.n) return false;
    for (uint32_t i = 0; i < a.n; ++i)
        if (lower(a.p[i]) != lower(b.p[i])) return false;
    return true;
}
bool istarts(const Str& a, const char* b) {
    const size_t n = strlen(b);
    if (a.n < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (lower(a.p[i]) != lower(b[i])) return false;
    return true;
}
// [SDK] name matching: case-insensitive, a trailing '*' matches any rest.
bool names_match(const Str& query, const Str& name) {
    if (query.n && query.p[query.n - 1] == '*') {
        if (name.n < query.n - 1) return false;
        for (uint32_t i = 0; i + 1 < query.n; ++i)
            if (lower(query.p[i]) != lower(name.p[i])) return false;
        return true;
    }
    return ieq(query, name);
}
std::string str(const Str& s) { return std::string(s.p ? s.p : "", s.n); }
float tof(const Str& s, float def) {
    if (s.empty()) return def;
    char buf[64];
    const uint32_t n = s.n < 63 ? s.n : 63;
    memcpy(buf, s.p, n);
    buf[n] = 0;
    return static_cast<float>(atof(buf));
}
// "x y z" (or one number: z only).
int tovec(const Str& s, float out[3]) {
    char buf[96];
    const uint32_t n = s.n < 95 ? s.n : 95;
    memcpy(buf, s.p, n);
    buf[n] = 0;
    return sscanf(buf, "%f %f %f", &out[0], &out[1], &out[2]);
}
// [SDK] QAngle (pitch yaw roll, degrees) to its forward vector.
void angle_forward(const float ang[3], float f[3]) {
    const float p = ang[0] * 3.14159265f / 180.f, y = ang[1] * 3.14159265f / 180.f;
    f[0] = cosf(p) * cosf(y);
    f[1] = cosf(p) * sinf(y);
    f[2] = -sinf(p);
}

// Rotation by `deg` degrees about unit axis a (right-handed), rows.
void axis_rotation(const float a[3], float deg, float R[9]) {
    const float r = deg * 3.14159265f / 180.f, c = cosf(r), s = sinf(r), t = 1.f - c;
    R[0] = t * a[0] * a[0] + c;        R[1] = t * a[0] * a[1] - s * a[2]; R[2] = t * a[0] * a[2] + s * a[1];
    R[3] = t * a[0] * a[1] + s * a[2]; R[4] = t * a[1] * a[1] + c;        R[5] = t * a[1] * a[2] - s * a[0];
    R[6] = t * a[0] * a[2] - s * a[1]; R[7] = t * a[1] * a[2] + s * a[0]; R[8] = t * a[2] * a[2] + c;
}

// c = a then b... as transforms: c(p) = a(b(p)).
Xf compose(const Xf& a, const Xf& b) {
    Xf c;
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k)
            c.m[r * 4 + k] = a.m[r * 4] * b.m[k] + a.m[r * 4 + 1] * b.m[4 + k] + a.m[r * 4 + 2] * b.m[8 + k];
        c.m[r * 4 + 3] = a.m[r * 4] * b.m[3] + a.m[r * 4 + 1] * b.m[7] + a.m[r * 4 + 2] * b.m[11] + a.m[r * 4 + 3];
    }
    return c;
}

}  // namespace

// ---- setup ----------------------------------------------------------------------------

void System::clear() {
    ents_.clear();
    keys_.clear();
    outputs_.clear();
    owned_.clear();
    runtime_spawned_.clear();
    queue_.clear();
    order_.clear();
    prop_index_.clear();
    triggers_.clear();
    changelevels_.clear();
    level_change_.clear();
    seen_player_ = false;
    changelevel_think_ = 0;
    recorded_.clear();  // v0.61.0
    follower_damage_.clear();
    cars_.clear();
    on_car_ = false;
    follower_outputs_.clear();
    net_names_.clear();
    follower_use_ = -1;
    movers_.clear();
    usables_.clear();
    models_.clear();
    props_.clear();
    model_entity_.clear();
    ignored_.clear();
    events_.clear();
    particle_cmds_.clear();
    sound_cmds_.clear();
    script_cmds_.clear();
    view_cmds_.clear();
    survivor_cmds_.clear();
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
    add_outputs(e);
    stats_.outputs = static_cast<uint32_t>(outputs_.size());
    runtime_spawned_.push_back(e);
    record(e, "_spawn", std::string());  // v0.62.0 the host sends it whole (keys_of)
    return e;
}

bool System::init(const vmapfmt::VmapView& v, coll::World* world) {
    clear();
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
        {"logic_case", Cls::LogicCase}, {"math_counter", Cls::MathCounter}, {"logic_director_query", Cls::DirectorQuery},
        {"point_template", Cls::PointTemplate}, {"func_button", Cls::Button}, {"func_movelinear", Cls::MoveLinear},
        {"func_door", Cls::Door}, {"func_elevator", Cls::Elevator}, {"func_brush", Cls::Brush},
        {"func_wall_toggle", Cls::WallToggle}, {"func_illusionary", Cls::Illusionary}, {"func_breakable", Cls::Breakable},
        {"func_breakable_surf", Cls::Breakable}, {"trigger_once", Cls::TriggerOnce}, {"trigger_multiple", Cls::TriggerMultiple},
        {"trigger_hurt", Cls::TriggerHurt}, {"trigger_push", Cls::TriggerPush}, {"info_changelevel", Cls::ChangeLevel}, {"trigger_changelevel", Cls::ChangeLevel}, {"prop_dynamic", Cls::PropDynamic},
        {"prop_dynamic_override", Cls::PropDynamic}, {"filter_activator_team", Cls::FilterTeam},
        {"prop_mounted_machine_gun", Cls::MountedGun}, {"prop_minigun", Cls::MountedGun}, {"prop_minigun_l4d1", Cls::MountedGun},
        {"prop_car_alarm", Cls::CarAlarm}, {"prop_car_glass", Cls::CarGlass},
        {"prop_door_rotating", Cls::PropDoor}, {"prop_door_rotating_checkpoint", Cls::PropDoor},
        {"func_door_rotating", Cls::DoorRotating}, {"info_game_event_proxy", Cls::EventProxy},
        {"info_particle_system", Cls::ParticleSystem}, {"ambient_generic", Cls::AmbientGeneric},
        {"info_director", Cls::InfoDirector}, {"trigger_finale", Cls::TriggerFinale},
        {"info_gamemode", Cls::InfoGamemode}, {"info_zombie_spawn", Cls::InfoZombieSpawn},
        {"func_areaportalwindow", Cls::AreaPortalWindow},
        {"logic_compare", Cls::LogicCompare}, {"logic_branch", Cls::LogicBranch},
        {"logic_branch_listener", Cls::BranchListener}, {"math_remap", Cls::MathRemap},
        {"func_nav_blocker", Cls::NavBlocker},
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
            if (j != i && names_match(en.parentname, ents_[j].targetname)) { en.parent = static_cast<int>(j); break; }
    }
    // Parents-first order (depth, guarding against loops).
    std::vector<int> depth(ents_.size(), 0);
    for (size_t i = 0; i < ents_.size(); ++i) {
        int d = 0;
        for (int q = ents_[i].parent; q >= 0 && d < 16; q = ents_[static_cast<size_t>(q)].parent) ++d;
        depth[i] = d;
    }
    for (size_t i = 0; i < ents_.size(); ++i)
        if (ents_[i].parent >= 0) order_.push_back(static_cast<int>(i));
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
    breakables_.clear();
    props_.assign(np, PropState());
    for (uint32_t i = 0; i < np; ++i)
        if (v.prop_instances[i].flags & vmapfmt::PROP_BREAK_PIECE) props_[i].visible = false;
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

    // Class set-up.
    for (size_t i = 0; i < ents_.size(); ++i) {
        const int e = static_cast<int>(i);
        Entity& en = ents_[i];
        en.enabled = keyi(e, "StartDisabled", 0) == 0;
        switch (en.cls) {
            case Cls::LogicTimer:
                en.t_lo = keyf(e, "LowerRandomBound", 0);
                en.t_hi = keyf(e, "UpperRandomBound", 0);
                en.wait = keyf(e, "RefireTime", 0);
                break;
            case Cls::NavBlocker:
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
            case Cls::Button:
                en.wait = keyf(e, "wait", 3);
                en.locked = (en.spawnflags & 2048) != 0;  // [SDK] SF_BUTTON_LOCKED
                if (en.spawnflags & 1024) usables_.push_back(e);  // SF_BUTTON_USE_ACTIVATES
                break;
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
                // The car's floor surface: its top above the origin (c1m1: "top" = origin z + 4,
                // the platform's top face). [Obs] from the map data.
                if (en.model >= 0) en.top_extent = bm_[en.model].bounds_max[2] - en.origin[2];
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
                en.damage = keyf(e, "damage", 10);
                en.damage_cap = keyf(e, "damagecap", 20);
                en.damage_type = static_cast<uint32_t>(keyi(e, "damagetype", 0));
                float ang[3] = {0, 0, 0};
                tovec(key(e, "pushdir"), ang);
                angle_forward(ang, en.push);
                const float sp = keyf(e, "speed", 40);
                for (float& c : en.push) c *= sp;
                if (en.model >= 0) triggers_.push_back(e);
                break;
            }
            case Cls::ChangeLevel:
                en.visible = en.solid = false;
                if (en.model >= 0) changelevels_.push_back(e);
                break;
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
                } else {
                    if (en.spawnflags & 64) { en.axis[0] = 1; en.axis[1] = 0; en.axis[2] = 0; }
                    else if (en.spawnflags & 128) { en.axis[0] = 0; en.axis[1] = 1; en.axis[2] = 0; }
                    if (en.spawnflags & 2) en.distance = -en.distance;  // [SDK] reverse direction
                    en.opendir = (en.spawnflags & 16) ? 1 : 0;           // [SDK] one-way
                    en.wait = keyf(e, "wait", -1);
                    if (en.spawnflags & 1) en.angle = en.target_angle = en.distance;  // starts open
                    if (en.spawnflags & 256) usables_.push_back(e);  // [SDK] SF_DOOR_PUSE
                }
                movers_.push_back(e);
                break;
            }
            default: break;
        }
    }
    // Filters.
    for (size_t i = 0; i < ents_.size(); ++i) {
        const Str df = key(static_cast<int>(i), "damagefilter");
        for (size_t j = 0; !df.empty() && j < ents_.size(); ++j)
            if (names_match(df, ents_[j].targetname)) { ents_[i].damage_filter = static_cast<int>(j); break; }
        const Str f = key(static_cast<int>(i), "filtername");
        if (f.empty()) continue;
        for (size_t j = 0; j < ents_.size(); ++j)
            if (names_match(f, ents_[j].targetname)) { ents_[i].filter = static_cast<int>(j); break; }
    }
    glowers_.clear();
    for (size_t i = 0; i < ents_.size(); ++i) {
        Entity& en = ents_[i];
        if (!en.prop_count || istarts(en.classname, "weapon_")) continue;
        en.glow_type = keyi(static_cast<int>(i), "glowstate", 0);
        en.glow_range = keyf(static_cast<int>(i), "glowrange", 0);
        en.glow = en.glow_type == 3;
        if (en.glow_type == 1 || en.glow_type == 2) glowers_.push_back(static_cast<int>(i));
    }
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
        if (e >= 0 || e == kPlayer) out.push_back(e);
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
    fire(e, "FinaleStart", activator);
    director_cmds_.push_back({DirectorCommand::FinaleStart, "", keyi(e, "type", 0)});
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

void System::fire_director(const char* output) {
    for (size_t i = 0; i < ents_.size(); ++i)
        if (ents_[i].cls == Cls::InfoDirector && ents_[i].spawned && !ents_[i].killed) fire(static_cast<int>(i), output, kWorld);
}

void System::fire_finale(const char* output) {
    for (size_t i = 0; i < ents_.size(); ++i)
        if (ents_[i].cls == Cls::TriggerFinale && ents_[i].finale_started) fire(static_cast<int>(i), output, kWorld);
}

void System::press(int e, int activator) {
    Entity& en = ents_[static_cast<size_t>(e)];
    // [SDK] CBaseButton: "sounds" / "locked_sound" pick Buttons.snd<N> (0 = none).
    auto button_sound = [&](const char* k) {
        const int n = keyi(e, k, 0);
        if (n > 0) emit(e, "Buttons.snd" + std::to_string(n));
    };
    if (en.locked) {
        button_sound("locked_sound");
        fire(e, "OnUseLocked", activator);
        return;
    }
    if (time_ < en.next_time) return;  // still pressed (wait), or for good (wait -1)
    record(e, "_press", std::string());  // v0.61.0
    button_sound("sounds");
    fire(e, "OnPressed", activator);
    en.next_time = en.wait < 0 ? 1e30f : time_ + en.wait;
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
    if ((ieq(in, "EnableMotion") || ieq(in, "Wake")) && istarts(en.classname, "prop_physics")) {
        if (ieq(in, "EnableMotion")) en.spawnflags &= ~8u;
        if (!(en.spawnflags & 8u) && settle_prop(e)) update_world_offsets();
        return true;
    }
    // v0.56.1 [SDK] a weapon spawn's SpawnItem: [Ours] its item is there from the spawn on
    // (the pickups), so nothing more to do.
    if (ieq(in, "SpawnItem") && istarts(en.classname, "weapon_")) return true;
    // v0.57.1 [SDK] info_l4d1_survivor_spawn: its character comes into the world (the app).
    if (ieq(in, "SpawnSurvivor") && ieq(en.classname, "info_l4d1_survivor_spawn")) {
        SurvivorCommand sc;
        sc.input = "SpawnSurvivor";
        sc.entity = e;
        survivor_cmds_.push_back(sc);
        return true;
    }
    if (ieq(in, "Kill") || ieq(in, "KillHierarchy")) {
        // [SDK, from memory] a removed entity's particle effects end at once.
        if (en.cls == Cls::ParticleSystem && en.enabled) particles(e, ParticleCommand::Destroy);
        if (en.cls == Cls::AmbientGeneric && en.enabled) sound(e, SoundCommand::Stop);
        en.killed = true;
        if (ieq(in, "KillHierarchy"))
            for (size_t c = 0; c < ents_.size(); ++c)
                if (ents_[c].parent == e) {
                    if (ents_[c].cls == Cls::ParticleSystem && ents_[c].enabled) particles(static_cast<int>(c), ParticleCommand::Destroy);
                    ents_[c].killed = true;
                }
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
                // Shuffle without repeats is not kept yet: both pick at random. [Ours] debt
                int cases[16], n = 0;
                for (int c = 1; c <= 16; ++c) {
                    char k[16];
                    snprintf(k, sizeof k, "OnCase%02d", c);
                    for (const Output& o : outputs_)
                        if (o.owner == e && ieq(o.name, k)) { cases[n++] = c; break; }
                }
                if (n) {
                    char k[16];
                    snprintf(k, sizeof k, "OnCase%02d", cases[rand() % n]);
                    fire(e, k, activator);
                }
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
            else break;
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
            if (ieq(in, "FinaleEscapeFinished")) { director_cmds_.push_back({DirectorCommand::EscapeFinished, "", 0}); return true; }
            if (ieq(in, "AdvanceFinaleState")) {
                if (!en.enabled) return true;  // [Data] c7m3 enables the trigger around it
                director_cmds_.push_back({DirectorCommand::AdvanceFinale, "", 0});
                return true;
            }
            // One survivor: nobody else to move into place or wait for.
            // v0.60.0 [Bin] FinaleEscapeForceSurvivorPositions (server.dll 0x10296a50): the
            // survivors in the escape are held for the outro.
            if (ieq(in, "FinaleEscapeForceSurvivorPositions")) {
                director_cmds_.push_back({DirectorCommand::EscapeForcePositions, "", 0});
                return true;
            }
            if (ieq(in, "FinaleEscapeVehicleReadyForSurvivors")) return true;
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
        case Cls::NavBlocker:  // [SDK] CFuncNavBlocker
            if (ieq(in, "BlockNav") || ieq(in, "UnblockNav")) {
                en.enabled = ieq(in, "BlockNav");
                nav_blocks_changed_ = true;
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
            if (ieq(in, "ForceSpawn")) {
                for (int t = 1; t <= 16; ++t) {
                    char k[16];
                    snprintf(k, sizeof k, "Template%02d", t);
                    const Str name = key(e, k);
                    if (name.empty()) continue;
                    for (Entity& o : ents_)
                        if (o.cls != Cls::PointTemplate && names_match(name, o.targetname)) {
                            // One copy only: a second ForceSpawn re-spawns the same one. [Ours] debt
                            o.spawned = true;
                            o.killed = false;
                            if (!(o.spawnflags & (1u | 8u))) settle_prop(static_cast<int>(&o - ents_.data()));  // v0.62.8
                        }
                }
                fire(e, "OnEntitySpawned", activator);
                return true;
            }
            break;
        case Cls::Button:
            if (ieq(in, "Press") || ieq(in, "Use")) { press(e, activator); return true; }
            if (ieq(in, "Lock")) { en.locked = true; return true; }
            if (ieq(in, "Unlock")) { en.locked = false; return true; }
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
        case Cls::Elevator:
            if (ieq(in, "MoveToFloor")) {
                int floor = -1;
                for (size_t j = 0; j < ents_.size(); ++j)
                    if (ieq(ents_[j].targetname, param) && ieq(ents_[j].classname, "info_elevator_floor")) floor = static_cast<int>(j);
                if (floor < 0) {
                    say("entities: %s MoveToFloor %s: no such floor", str(en.targetname).c_str(), param);
                    return true;
                }
                // The car's floor surface stops at the marker. [Obs] (DESIGN_entity_io.md 2)
                const float parent_z = en.world[2] - en.pos[2];
                en.dest_z = ents_[static_cast<size_t>(floor)].origin[2] - en.top_extent - en.origin[2] - parent_z;
                en.start_at = time_ + kElevatorMoveDelay;
                en.vel = 0;
                en.moving = true;
                return true;
            }
            if (ieq(in, "SetMaxSpeed")) { en.speed = static_cast<float>(atof(param)); return true; }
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
            if (ieq(in, "Break")) {
                en.killed = true;
                fire(e, "OnBreak", activator);
                return true;
            }
            break;
        case Cls::TriggerOnce:
        case Cls::TriggerMultiple:
        case Cls::TriggerHurt:
        case Cls::TriggerPush:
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
            break;
        case Cls::PropDoor:
        case Cls::DoorRotating:
            if (ieq(in, "Open")) { open_door(e, en.opendir != 2); return true; }
            if (ieq(in, "OpenAwayFrom")) {
                const int from = find(param);
                if (from >= 0) {
                    float p[3];
                    position(from, p);
                    open_away(e, p);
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
        default: break;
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
    if (e < 0 || ents_[static_cast<size_t>(e)].cls != Cls::PropDoor) return;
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
        say("io %.2f: %s.%s(%s)", time_, e == kPlayer ? "player" : str(ents_[static_cast<size_t>(e)].targetname).c_str(),
            str(ev.input).c_str(), ev.param.c_str());
    if (e == kPlayer) {
        if (ieq(ev.input, "SpeakResponseConcept")) talk_cmds_.push_back({kPlayer, ev.param, ev.activator});
        else ignored(e, ev.input);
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
        if (en.cls != Cls::NavBlocker || !en.spawned || en.killed || !en.enabled || en.model < 0) continue;
        // [Data] teamToBlock: -1 everyone. [Ours] one team's own blockers are not kept apart.
        if (keyi(static_cast<int>(i), "teamToBlock", -1) > 1) continue;
        const vmapfmt::BrushModel& b = bm_[en.model];
        for (float v : b.bounds_min) boxes->push_back(v);
        for (float v : b.bounds_max) boxes->push_back(v);
    }
    return true;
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

bool System::passes_filter(int e) const {
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (en.filter < 0) return true;
    const int f = en.filter;
    const Entity& fe = ents_[static_cast<size_t>(f)];
    if (fe.cls != Cls::FilterTeam) return true;  // other filters: not evaluated yet, pass [Ours]
    const Str neg = key(f, "Negated");
    const bool negated = ieq(neg, "1") || istarts(neg, "Disallow");
    const bool match = keyi(f, "filterteam", 0) == 2;  // the player is a survivor (team 2) [SDK]
    return match != negated;
}

bool System::usable(int e) const {
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls == Cls::TriggerFinale) return en.spawned && !en.killed && en.enabled && !en.finale_started;
    return en.spawned && !en.killed && en.model >= 0;
}

int System::find_use_target(const PlayerView& pv) const {
    if (!pv.present || !pv.alive || !world_) return -1;
    const float end[3] = {pv.eye[0] + pv.fwd[0] * kUseRadius, pv.eye[1] + pv.fwd[1] * kUseRadius, pv.eye[2] + pv.fwd[2] * kUseRadius};
    const float zero[3] = {0, 0, 0};
    coll::Trace wt;
    world_->trace(pv.eye, end, zero, zero, vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP, &wt);
    // 1. What the view ray touches first.
    int best = -1;
    float best_f = 2.f;
    for (int e : usables_) {
        if (!usable(e) || ents_[static_cast<size_t>(e)].model < 0) continue;
        coll::Trace t;
        world_->trace_model(static_cast<uint32_t>(ents_[static_cast<size_t>(e)].model), pv.eye, end, zero, zero, &t);
        if (t.brush < 0 && !t.start_solid) continue;
        const float f = t.start_solid ? 0.f : t.fraction;
        if (f <= wt.fraction + 0.01f && f < best_f) { best = e; best_f = f; }
    }
    if (best >= 0) return best;
    // 2. Otherwise the usable entity closest to the view direction, within the radius and the
    // [Bin] z_use_tolerance cone, that the world does not hide.
    float best_dot = kUseTolerance;
    for (int e : usables_) {
        if (!usable(e)) continue;
        float mn[3], mx[3], c[3], d[3];
        const Entity& ue = ents_[static_cast<size_t>(e)];
        if (ue.model >= 0) {
            world_->model_bounds(static_cast<uint32_t>(ue.model), mn, mx);
        } else {
            // A studio-model entity (the finale's radio): a box on its origin. [Ours] size
            static const float lo[3] = {-16, -16, 0}, hi[3] = {16, 16, 48};
            for (int a = 0; a < 3; ++a) { mn[a] = ue.origin[a] + ue.world[a] + lo[a]; mx[a] = ue.origin[a] + ue.world[a] + hi[a]; }
        }
        for (int a = 0; a < 3; ++a) {
            c[a] = (mn[a] + mx[a]) * 0.5f;
            d[a] = c[a] - pv.eye[a];
        }
        const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len > kUseRadius || len < 1e-3f) continue;
        const float dot = (d[0] * pv.fwd[0] + d[1] * pv.fwd[1] + d[2] * pv.fwd[2]) / len;
        if (dot < best_dot) continue;
        coll::Trace los;
        world_->trace(pv.eye, c, zero, zero, vmapfmt::MASK_PLAYERSOLID & ~vmapfmt::CONTENTS_PLAYERCLIP, &los);
        const float half = 0.5f * sqrtf((mx[0] - mn[0]) * (mx[0] - mn[0]) + (mx[1] - mn[1]) * (mx[1] - mn[1]) + (mx[2] - mn[2]) * (mx[2] - mn[2]));
        if (los.fraction < 1.f && los.model != ents_[static_cast<size_t>(e)].model && los.fraction * len < len - half - 1.f) continue;
        best = e;
        best_dot = dot;
    }
    return best;
}

void System::open_door(int e, bool forward) {
    Entity& en = ents_[static_cast<size_t>(e)];
    const float to = forward ? en.distance : -en.distance;
    if (en.target_angle == to) return;
    record(e, forward ? "_open" : "_openback", std::string());  // v0.61.0
    en.target_angle = to;
    en.moving = true;
    move_sound(e, true);
    fire(e, "OnOpen", kWorld);
}

bool System::bot_open_door(int model, const float from[3]) {
    const int e = model_entity(model);
    if (e < 0) return false;
    const Entity& en = ents_[static_cast<size_t>(e)];
    if ((en.cls != Cls::PropDoor && en.cls != Cls::DoorRotating) || !usable(e) || en.locked) return false;
    if (en.target_angle != 0.f || en.angle != 0.f) return false;  // open, or on its way
    open_away(e, from);
    say("entities: a bot opens %s", str(en.targetname).c_str());
    return true;
}

void System::open_away(int e, const float from[3]) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.opendir == 1) { open_door(e, true); return; }
    if (en.opendir == 2) { open_door(e, false); return; }
    if (en.cls == Cls::PropDoor && en.model >= 0) {
        // [SDK] CPropDoorRotating::BeginOpening: the activator's side of the line from the
        // hinge to the door's centre (2D cross product) against the side open-forward turns
        // to; on the same side the door opens back.
        const float c[2] = {(bm_[en.model].bounds_min[0] + bm_[en.model].bounds_max[0]) * 0.5f - en.origin[0],
                            (bm_[en.model].bounds_min[1] + bm_[en.model].bounds_max[1]) * 0.5f - en.origin[1]};
        const float t[2] = {from[0] - en.origin[0] - en.world[0], from[1] - en.origin[1] - en.world[1]};
        const bool activator_left = c[0] * t[1] - c[1] * t[0] >= 0;
        const bool forward_left = en.distance >= 0;  // forward yaw change >= 0
        open_door(e, activator_left != forward_left);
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
    fx->use_target = find_use_target(pv);
    if (!pv.use || fx->use_target < 0) return;
    const int best = fx->use_target;
    fx->used = best;
    if (follower_) {  // v0.61.0 a client: the host does it (take_follower_use)
        follower_use_ = best;
        return;
    }
    use_on(best, pv.feet, kPlayer);
}

bool System::use_entity(int e, const float feet[3]) {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size() || !usable(e)) return false;
    use_on(e, feet, kPlayer);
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
    } else if (en.cls == Cls::TriggerFinale) {
        use_finale(best, activator);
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
            open_away(best, feet);
        }
    }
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
            if (en.cls != Cls::Door && en.cls != Cls::MoveLinear) return false;
            start_move(e, static_cast<float>(atof(param)));
        } else if (!strcmp(input, "_press")) {
            if (en.cls != Cls::Button) return false;
            press(e, kWorld);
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

void System::touch(float dt, const PlayerView& pv, Effects* fx) {
    (void)dt;
    for (int e : triggers_) {
        Entity& en = ents_[static_cast<size_t>(e)];
        bool inside = false;
        if (en.spawned && !en.killed && en.enabled && pv.present && pv.alive && (en.spawnflags & 1) && passes_filter(e)) {
            // allowincap 0: an incapacitated survivor does not count. (L4D2 key)
            if (!(pv.incapacitated && key(e, "allowincap").n && keyi(e, "allowincap", 1) == 0))
                inside = world_ && world_->box_in_model(static_cast<uint32_t>(en.model), pv.feet, pv.mins, pv.maxs);
        }
        if (inside && !en.touching) {
            en.touching = true;
            fire(e, "OnStartTouch", kPlayer);
            fire(e, "OnStartTouchAll", kPlayer);
            if (en.cls == Cls::TriggerHurt) en.next_time = time_;
        } else if (!inside && en.touching) {
            en.touching = false;
            fire(e, "OnEndTouch", kPlayer);
            fire(e, "OnEndTouchAll", kPlayer);
        }
        // v0.51.5: L4D2's "entire team" outputs fire when every living survivor (the player and
        // the living bots; [Data] c1m1's elevator trigger has "entireteam" 2, "allowincap" 1)
        // touches the trigger, and end when one leaves. Before, the player alone was the team.
        // A bot touches with the player's hull at its feet. [Ours] any "entireteam" value counts
        // the whole living team (what 1 and 2 tell apart is not decoded).
        {
            bool all = inside;
            for (int i = 0; i < pv.team_count && all; ++i)
                all = world_ && world_->box_in_model(static_cast<uint32_t>(en.model), pv.team + i * 3, pv.mins, pv.maxs);
            if (all && !en.team_touching) {
                en.team_touching = true;
                if (log && keyi(e, "entireteam", 0)) {
                    char line[160], tn[64];
                    targetname(e, tn, sizeof tn);
                    snprintf(line, sizeof line, "trigger %s (model *%d): the entire team (%d) is inside", tn, en.model, 1 + pv.team_count);
                    log(line);
                }
                fire(e, "OnEntireTeamStartTouch", kPlayer);
            } else if (!all && en.team_touching) {
                en.team_touching = false;
                fire(e, "OnEntireTeamEndTouch", kPlayer);
            }
        }
        if (!inside) continue;
        switch (en.cls) {
            case Cls::TriggerOnce:
                fire(e, "OnTrigger", kPlayer);
                en.killed = true;  // [SDK] removed after firing
                break;
            case Cls::TriggerMultiple:
                if (time_ >= en.next_time) {
                    fire(e, "OnTrigger", kPlayer);
                    en.next_time = time_ + en.wait;
                }
                break;
            case Cls::TriggerHurt:
                if (time_ >= en.next_time) {
                    fx->damage += en.damage * kHurtInterval;
                    fx->damage_type |= en.damage_type;
                    fire(e, "OnHurtPlayer", kPlayer);
                    fire(e, "OnHurt", kPlayer);
                    en.next_time = time_ + kHurtInterval;
                }
                break;
            case Cls::TriggerPush:
                for (int a = 0; a < 3; ++a) fx->push[a] += en.push[a];
                break;
            default: break;
        }
    }
}

void System::step_movers(float dt, const PlayerView& pv, Effects* fx) {
    for (int e : movers_) {
        Entity& en = ents_[static_cast<size_t>(e)];
        if (!en.moving || en.killed) continue;
        if (en.cls == Cls::Elevator) {
            if (time_ < en.start_at) continue;
            if (en.vel == 0) move_sound(e, true);
            const float rem = en.dest_z - en.pos[2];
            const float dist = fabsf(rem);
            // Accelerate to the speed, and brake so as to stop at the floor. [Ours] profile
            float vmax = en.speed;
            if (en.accel > 0) {
                const float brake = sqrtf(2.f * en.accel * dist);
                if (brake < vmax) vmax = brake;
                en.vel += en.accel * dt;
                if (en.vel > vmax) en.vel = vmax;
            } else {
                en.vel = vmax;
            }
            float step = en.vel * dt;
            if (step >= dist || dist < 0.01f) {
                en.pos[2] = en.dest_z;
                en.moving = false;
                en.vel = 0;
                const float surface = en.origin[2] + en.world[2] - en.pos[2] + en.dest_z + en.top_extent;
                move_sound(e, false);
                fire(e, "OnReachedFloor", kWorld);
                if (en.has_bottom && surface <= en.bottom_z + 0.5f) fire(e, "OnReachedBottom", kWorld);
                if (en.has_top && surface >= en.top_z - 0.5f) fire(e, "OnReachedTop", kWorld);
            } else {
                en.pos[2] += rem > 0 ? step : -step;
            }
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

Xf System::local_xf(const Entity& en) const {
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
    return l;
}

bool System::door_blocked(int e, float angle, float frac, const PlayerView& pv, Effects* fx) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (!pv.present || !pv.alive || !world_ || en.model < 0 || !en.solid || pv.ground_model == en.model) return false;
    const uint32_t m = static_cast<uint32_t>(en.model);
    const ModelState& ms = models_[m];
    if (!ms.solid) return false;
    // Where the door would be.
    const float a0 = en.angle, f0 = en.frac, p0[3] = {en.pos[0], en.pos[1], en.pos[2]};
    en.angle = angle;
    en.frac = frac;
    for (int a = 0; a < 3; ++a) en.pos[a] = en.pos1[a] + (en.pos2[a] - en.pos1[a]) * frac;
    Xf after = local_xf(en);
    if (en.parent >= 0) after = compose(ents_[static_cast<size_t>(en.parent)].xf, after);
    en.angle = a0;
    en.frac = f0;
    for (int a = 0; a < 3; ++a) en.pos[a] = p0[a];
    float feet[3];
    for (int a = 0; a < 3; ++a) feet[a] = pv.feet[a] + fx->carry[a];
    world_->set_model(m, after.m, true);
    const bool hits = world_->box_in_model(m, feet, pv.mins, pv.maxs);
    bool blocked = false;
    if (hits) {
        world_->set_model(m, ms.xf.m, true);
        const bool was_in = world_->box_in_model(m, feet, pv.mins, pv.maxs);
        if (!was_in && !en.force_closed) {
            blocked = true;
            // [SDK] func_door / func_door_rotating move as pushers: the player is carried along
            // with the door's movement at its centre, if there is room there. A prop door is a
            // physics door that the player holds back.
            if (en.cls != Cls::PropDoor) {
                const float c[3] = {feet[0] + (pv.mins[0] + pv.maxs[0]) * 0.5f, feet[1] + (pv.mins[1] + pv.maxs[1]) * 0.5f,
                                    feet[2] + (pv.mins[2] + pv.maxs[2]) * 0.5f};
                float local[3], moved[3];
                ms.xf.apply_inverse(c, local);
                after.apply(local, moved);
                float to[3];
                for (int a = 0; a < 3; ++a) to[a] = feet[a] + moved[a] - c[a];
                world_->set_model(m, after.m, true);
                coll::Trace tr;
                world_->trace(to, to, pv.mins, pv.maxs, vmapfmt::MASK_PLAYERSOLID, &tr);
                if (!tr.start_solid && !tr.all_solid) {
                    for (int a = 0; a < 3; ++a) fx->carry[a] += moved[a] - c[a];
                    blocked = false;
                }
            }
        }
    }
    world_->set_model(m, ms.xf.m, ms.solid);
    const bool closing = en.cls == Cls::Door ? en.target_frac < en.frac : fabsf(en.target_angle) < fabsf(en.angle);
    if (!blocked) {
        if (en.blocked) fire(e, closing ? "OnUnblockedClosing" : "OnUnblockedOpening", kPlayer);  // [SDK] EndBlocked
        en.blocked = false;
        return false;
    }
    if (!en.blocked) fire(e, closing ? "OnBlockedClosing" : "OnBlockedOpening", kPlayer);  // [SDK] StartBlocked
    en.blocked = true;
    // [SDK] CBaseDoor::Blocked: a door with a wait (>= 0) turns back; a prop door holds.
    if (en.cls != Cls::PropDoor && en.wait >= 0) {
        if (en.cls == Cls::Door) {
            en.target_frac = closing ? 1.f : 0.f;
        } else {
            en.target_angle = closing ? (en.angle >= 0 ? fabsf(en.distance) : -fabsf(en.distance)) : 0.f;
            if (closing && en.angle == 0) en.target_angle = 0;
        }
        if (en.target_angle == en.angle && en.target_frac == en.frac) en.moving = false;
    }
    return true;
}

bool System::settle_prop(int e) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (!world_ || !en.spawned || en.killed || !en.solid || en.parent >= 0 || !en.prop_count) return false;
    if (!istarts(en.classname, "prop_physics")) return false;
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
        }
        break;
    }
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
        if (en.prop_count && !(en.spawnflags & (1u | 8u)) && istarts(en.classname, "prop_physics"))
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
    for (Entity& en : ents_) en.xf = local_xf(en);
    // Children follow their parent (parents first).
    for (int e : order_) {
        Entity& en = ents_[static_cast<size_t>(e)];
        en.xf = compose(ents_[static_cast<size_t>(en.parent)].xf, en.xf);
    }
    for (Entity& en : ents_) {
        float o[3];
        en.xf.apply(en.origin, o);
        for (int a = 0; a < 3; ++a) en.world[a] = o[a] - en.origin[a];
    }
    for (size_t m = 0; m < models_.size(); ++m) {
        const int e = model_entity_[m];
        ModelState ms;
        if (e >= 0) {
            const Entity& en = ents_[static_cast<size_t>(e)];
            const bool live = en.spawned && !en.killed;
            ms.xf = en.xf;
            ms.visible = live && en.visible;
            ms.solid = live && en.solid;
            if (en.stage_count) {  // v0.62.8 a damaged door has that model's hulls
                const DoorStage* d = en.stage ? &door_stages_[en.first_stage + static_cast<uint32_t>(en.stage) - 1] : nullptr;
                const int now = d && d->model >= 0 ? d->model : en.model;
                if (static_cast<int>(m) != now) ms.solid = false;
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
        ModelState& old = models_[m];
        bool changed = old.solid != ms.solid || !started_;
        for (int i = 0; i < 12 && !changed; ++i) changed = old.xf.m[i] != ms.xf.m[i];
        old = ms;
        if (changed && world_) world_->set_model(static_cast<uint32_t>(m), ms.xf.m, ms.solid);
    }
    for (size_t e = 0; e < ents_.size(); ++e) {
        const Entity& en = ents_[e];
        for (uint32_t k = 0; k < en.prop_count; ++k) {
            PropState& ps = props_[static_cast<size_t>(prop_index_[en.first_prop + k])];
            ps.xf = en.xf;
            const bool live = en.spawned && !en.killed && en.visible;
            ps.visible = live && !en.render_none && !en.anim_drawn && !en.stage;
            ps.glow = live && en.glow;
        }
        for (uint32_t k = 0; k < en.stage_count; ++k) {  // v0.62.8 a damaged door is drawn as that model
            PropState& ps = props_[door_stages_[en.first_stage + k].inst];
            ps.xf = en.xf;
            ps.visible = en.spawned && !en.killed && en.visible && en.stage == static_cast<int>(k) + 1;
            ps.glow = false;
        }
    }
}

void System::update_glows(const PlayerView& pv) {
    for (int e : glowers_) {
        Entity& en = ents_[static_cast<size_t>(e)];
        if (en.glow_type != 1 && en.glow_type != 2) continue;
        bool on = false;
        if (en.spawned && !en.killed && en.visible && pv.present) {
            const vmapfmt::PropInstance& pi = pinst_[prop_index_[en.first_prop]];
            float c[3], d2 = 0;
            for (int a = 0; a < 3; ++a) {
                c[a] = (pi.bounds_min[a] + pi.bounds_max[a]) * 0.5f + en.world[a];
                d2 += (c[a] - pv.eye[a]) * (c[a] - pv.eye[a]);
            }
            on = en.glow_range <= 0 || d2 <= en.glow_range * en.glow_range;
            if (on && world_) {
                // In sight: nothing solid but itself in the way (glass is no hindrance).
                const float zero[3] = {0, 0, 0};
                coll::Trace t;
                world_->trace(pv.eye, c, zero, zero, vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE, &t);
                const float left = (1.f - t.fraction) * sqrtf(d2);
                on = t.fraction >= 1.f || (en.model >= 0 && t.model == en.model) || left < 16.f;
            }
        }
        if (on == en.glow) continue;
        en.glow = on;
        for (uint32_t k = 0; k < en.prop_count; ++k) props_[static_cast<size_t>(prop_index_[en.first_prop + k])].glow = on;
    }
}

void System::update(float dt, const PlayerView& pv, Effects* fx) {
    *fx = Effects();
    if (ents_.empty()) return;
    update_glows(pv);
    if (!started_) {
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
    }
    time_ += dt;
    models_before_.resize(models_.size());
    for (size_t i = 0; i < models_.size(); ++i) models_before_[i] = models_[i].xf;
    const bool on_model = pv.ground_model >= 0 && pv.ground_model < static_cast<int>(models_.size());
    const Xf ground_before = on_model ? models_[pv.ground_model].xf : Xf();

    use(pv, fx);
    touch(dt, pv, fx);
    update_cars(pv);
    if (!follower_) check_level_change(pv, dt);  // v0.61.0 a client: the host ends the chapter

    // Timers.
    for (size_t i = 0; i < ents_.size() && !follower_; ++i) {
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
                if (en.spawnflags & 1) en.killed = true;  // [SDK] remove on fire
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

    step_movers(dt, pv, fx);
    update_world_offsets();
    step_pieces(dt);
    if (on_model) {  // where the feet's spot on the model has gone
        float local[3], now[3];
        ground_before.apply_inverse(pv.feet, local);
        models_[pv.ground_model].xf.apply(local, now);
        for (int a = 0; a < 3; ++a) fx->carry[a] = now[a] - pv.feet[a];
    }
}

// ---- queries --------------------------------------------------------------------------

void System::model_carry(int m, const float p[3], float out[3]) const {
    out[0] = out[1] = out[2] = 0;
    if (m < 0 || m >= static_cast<int>(models_.size()) || m >= static_cast<int>(models_before_.size())) return;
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

bool System::breakable_door(int model) const {
    const int e = model_entity(model);
    if (e < 0) return false;
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (en.cls != Cls::PropDoor || !en.spawned || en.killed || en.health <= 0) return false;
    if (is_class(e, "prop_door_rotating_checkpoint") || en.unbreakable) return false;
    return en.angle == 0.f && en.target_angle == 0.f;  // closed
}

bool System::damage_door(int model, float amount) {
    if (!breakable_door(model)) return false;
    // v0.62.8 [Bin] each blow plays the door's "pound" sound.
    record(model_entity(model), "_pound", std::string());
    door_sound(model_entity(model), "_snd_pound");
    return damage(model_entity(model), amount);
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

bool System::glowing(int e) const { return ents_[static_cast<size_t>(e)].glow; }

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
        if (!en.spawned || en.killed || en.health <= 0) continue;
        // v0.62.8 a door's own hulls stop shots, so they pass through the holes in a damaged one.
        if (en.cls == Cls::PropDoor && en.model >= 0) continue;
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
    ents_[static_cast<size_t>(e)].killed = true;
    update_world_offsets();
}

void System::fire_output(int e, const char* output) {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return;
    if (follower_) {  // v0.62.0 the host fires it
        if (follower_outputs_.size() < 64) follower_outputs_.push_back({e, output ? output : ""});
        return;
    }
    fire(e, output, kPlayer);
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

bool System::damage(int e, float amount, uint32_t type) {
    if (e < 0 || static_cast<size_t>(e) >= ents_.size()) return false;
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
                car_alarm(car, kPlayer);
            }
            return false;
        }
    }
    if (type != kDmgAny && !net_applying_) {  // v0.62.8 [SDK] CBreakable::OnTakeDamage
        const Entity& ce = ents_[static_cast<size_t>(e)];
        if (amount < static_cast<float>(keyi(e, "minhealthdmg", 0))) return false;
        if (!passes_damage(ce.damage_filter, type)) return false;
    }
    if (ents_[static_cast<size_t>(e)].cls == Cls::PropDoor) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        // v0.62.8 [Bin] CPropDoorRotatingBreakable::OnTakeDamage: a blast of 40 or more is the whole
        // door's health; then the scales of the model it is now ([Data] Door.Standard while whole).
        if (en.unbreakable) return false;
        if (type != kDmgAny) {
            const DoorStage* d = en.stage ? &door_stages_[en.first_stage + static_cast<uint32_t>(en.stage) - 1] : nullptr;
            if ((type & kDmgBlast) && amount >= 40.f) amount = en.max_health;
            if (type & kDmgBlast) amount *= d ? d->blast : 1.5f;
            else if (type & kDmgBullet) amount *= d ? d->bullets : 1.f;
            else if (type & (kDmgClub | kDmgMelee)) amount *= d ? d->club : 1.25f;
            if (amount <= 0) return false;
        }
    }
    if (follower_ && !net_applying_) {  // v0.62.0 the host does it, and its record breaks it here
        const Entity& fe = ents_[static_cast<size_t>(e)];
        if (fe.spawned && !fe.killed && fe.health > 0 && follower_damage_.size() < 64) follower_damage_.push_back({e, amount});
        return false;
    }
    Entity& en = ents_[static_cast<size_t>(e)];
    if (!en.spawned || en.killed || en.health <= 0) return false;
    en.health -= amount;
    record(e, "_damage", std::to_string(amount));  // v0.61.0
    if (en.health > 0) {
        if (en.stage_count) door_damaged(e);
        return false;
    }
    en.killed = true;
    fire(e, "OnBreak", kPlayerEntity);
    update_world_offsets();
    break_pieces(e);
    char cn[48];
    say("break: entity %d (%s)", e, classname(e, cn, sizeof cn));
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
    update_world_offsets();
    say("door: entity %d damaged to %d of %d", e, en.stage, n);
}

int System::damage_breakables_near(const float eye[3], const float fwd[3], float range, float cone_cos, float amount, uint32_t type) {
    int n = 0;
    const std::vector<int> list = breakables_;  // damage() may change states
    for (int e : list) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (!en.spawned || en.killed || en.health <= 0) continue;
        // v0.62.8: a func_breakable's brushes too (before, only props).
        const uint32_t parts = en.prop_count ? en.prop_count : en.model >= 0 ? 1u : 0u;
        for (uint32_t k = 0; k < parts; ++k) {
            const vmapfmt::PropInstance* pi = en.prop_count ? &pinst_[prop_index_[en.first_prop + k]] : nullptr;
            // v0.62.8 asked in the entity's own placing, so a door is where it has turned to.
            float le[3], lf[3], c[3], d2 = 0;
            const float tip[3] = {eye[0] + fwd[0], eye[1] + fwd[1], eye[2] + fwd[2]};
            en.xf.apply_inverse(eye, le);
            en.xf.apply_inverse(tip, lf);
            for (int a = 0; a < 3; ++a) {
                lf[a] -= le[a];
                const float lo = pi ? pi->bounds_min[a] : bm_[en.model].bounds_min[a];
                const float hi = pi ? pi->bounds_max[a] : bm_[en.model].bounds_max[a];
                c[a] = le[a] < lo ? lo : le[a] > hi ? hi : le[a];
                d2 += (c[a] - le[a]) * (c[a] - le[a]);
            }
            if (d2 > range * range) continue;
            const float d = sqrtf(d2);
            if (d > 1e-3f && ((c[0] - le[0]) * lf[0] + (c[1] - le[1]) * lf[1] + (c[2] - le[2]) * lf[2]) / d < cone_cos) continue;
            if (damage(e, amount, type)) ++n;
            break;
        }
    }
    return n;
}

int System::impact_glass(const float mins[3], const float maxs[3], const float vel[3]) {
    // [Bin] server.dll's "glass" impact table: no damage under speed^2 64; then the damage of the
    // last entry whose speed^2 the impact reaches.
    static const float kTable[][2] = {{625, 10}, {2500, 20}, {10000, 50}, {40000, 75}, {250000, 100}};
    auto table = [&](float s2) {
        float dmg = 0;
        if (s2 < 64.f) return dmg;
        for (const auto& t : kTable) {
            if (s2 < t[0]) break;
            dmg = t[1];
        }
        return dmg;
    };
    int n = 0;
    const std::vector<int> list = breakables_;
    for (int e : list) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (!en.spawned || en.killed || en.health <= 0) continue;
        for (uint32_t k = 0; k < en.prop_count; ++k) {
            const vmapfmt::PropInstance& pi = pinst_[prop_index_[en.first_prop + k]];
            if (!(pi.flags & vmapfmt::PROP_DAMAGE_GLASS)) continue;
            bool overlap = true;
            for (int a = 0; a < 3; ++a)
                overlap = overlap && pi.bounds_min[a] + en.world[a] <= maxs[a] && pi.bounds_max[a] + en.world[a] >= mins[a];
            if (!overlap) continue;
            int thin = 0;
            for (int a = 1; a < 3; ++a)
                if (pi.bounds_max[a] - pi.bounds_min[a] < pi.bounds_max[thin] - pi.bounds_min[thin]) thin = a;
            const float pc = (pi.bounds_min[thin] + pi.bounds_max[thin]) * 0.5f + en.world[thin], bc = (mins[thin] + maxs[thin]) * 0.5f;
            const float into = vel[thin] * (pc >= bc ? 1.f : -1.f);
            const float dmg = into > 0 ? table(into * into) : 0.f;
            if (dmg > 0 && damage(e, dmg)) ++n;
            break;
        }
    }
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
}

void System::break_pieces(int e) {
    bool sounded = false;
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
        p.active = true;
        p.resting = p.motion_disabled;
        p.age = 0;
        p.alpha = 1;
        p.still = 0;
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
            }
        }
        if (!p.resting && world_) {
            const int steps = dt > 1.f / 50.f ? 2 : 1;
            const float h = dt / static_cast<float>(steps);
            for (int sstep = 0; sstep < steps; ++sstep) {
                p.vel[2] -= kGravity * h;
                float np[3], R[9], nq[9];
                for (int a = 0; a < 3; ++a) np[a] = p.pos[a] + p.vel[a] * h;
                rotation_of(p.w, h, R);
                mat_mul(R, p.q, nq);
                // The corner that hits first, swept from its old place to its new one.
                float best = 2.f, hit_n[3] = {0, 0, 0}, hit_p[3] = {0, 0, 0};
                const float zero[3] = {0, 0, 0};
                // Its eight corners and its centre (corners that start inside the wall it was set
                // in are skipped; the centre keeps it from passing through anything).
                for (int k = 0; k < 9; ++k) {
                    float lc[3] = {(k & 1) ? p.ext[0] : -p.ext[0], (k & 2) ? p.ext[1] : -p.ext[1], (k & 4) ? p.ext[2] : -p.ext[2]};
                    if (k == 8) lc[0] = lc[1] = lc[2] = 0.f;
                    float a0[3], a1[3];
                    mat_vec(p.q, lc, a0);
                    mat_vec(nq, lc, a1);
                    for (int a = 0; a < 3; ++a) {
                        a0[a] += p.pos[a];
                        a1[a] += np[a];
                    }
                    coll::Trace tr;
                    world_->trace(a0, a1, zero, zero, vmapfmt::MASK_SOLID, &tr);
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
    if (seen_player_ && changelevel_think_ > 0) return;
    changelevel_think_ = 1.0f;
    // [Data] many maps also have an info_changelevel in the start saferoom (c1m2's names
    // c1m2_streets itself, c2m2's names no map). [Ours] one the player is inside on the first
    // tick is the start saferoom's and never ends the chapter.
    if (!seen_player_) {
        seen_player_ = true;
        for (int e : changelevels_) {
            Entity& en = ents_[static_cast<size_t>(e)];
            if (world_->box_in_model(static_cast<uint32_t>(en.model), pv.feet, pv.mins, pv.maxs)) {
                en.value = 2;
                say("info_changelevel %d: the start saferoom's (player starts inside), never ends the chapter", e);
            }
        }
    }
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
        for (int i = 0; i < pv.team_count && team_in; ++i)
            for (int c = 0; c < 4 && team_in; ++c) {
                const float* f = pv.team + i * 3;
                const float pt[3] = {f[0] + ((c & 1) ? 16.f : -16.f), f[1] + ((c & 2) ? 16.f : -16.f), f[2] + 8.f};
                if (!world_->box_in_model(m, pt, kPoint, kPoint)) team_in = false;
            }
        if (!team_in) continue;
        bool clear = true;
        static const float kInfMin[3] = {-16, -16, 0}, kInfMax[3] = {16, 16, 71};
        for (int i = 0; i < pv.infected_count && clear; ++i)
            if (world_->box_in_model(m, pv.infected + i * 3, kInfMin, kInfMax)) clear = false;
        if (!clear) {
            if (!blocked_said_) say("info_changelevel %d: door shut but infected are inside", e);
            blocked_said_ = true;
            continue;
        }
        const Str mp = key(e, "map");
        if (!mp.n) continue;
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
        if (en.cls == Cls::MountedGun) out.push_back(static_cast<int>(i));  // v0.62.8 posed by its aim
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

void System::set_anim_drawn(int e, bool on) {
    if (e >= 0 && static_cast<size_t>(e) < ents_.size()) ents_[static_cast<size_t>(e)].anim_drawn = on;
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

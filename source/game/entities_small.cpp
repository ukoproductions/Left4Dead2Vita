// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 The entity system's smaller classes (entities.h): the scenes a map plays, buttons (pushed in,
// shot at, held down), volumes that are a box instead of brushes, things given to an animated prop at run
// time, and the triggers, spawners and hazards only a few chapters use. [Bin] facts read from server.dll,
// each at its function; [SDK] the public Source SDK 2013; [Data] the maps' entity lumps.
#include <algorithm>

#include "entity_util.h"

namespace ent {

using namespace eu;

// ---- set-up ---------------------------------------------------------------------------

void System::set_up_small(int e) {
    Entity& en = ents_[static_cast<size_t>(e)];
    switch (en.cls) {
        case Cls::ButtonTimed:  // [Bin] 0x1008b430: spawnflag 2048 starts locked, as CBaseButton
            en.locked = (en.spawnflags & 2048) != 0;
            en.wait = keyf(e, "use_time", 0);
            usables_.push_back(e);
            break;
        case Cls::TriggerLook:
        case Cls::TriggerEscape:
        case Cls::TriggerLaser:
        case Cls::TriggerMove:
            en.visible = en.solid = false;
            en.value = -1;  // TriggerLook: nobody looks yet; TriggerEscape: not known yet
            if (en.cls == Cls::TriggerLook) {
                en.wait = keyf(e, "LookTime", 0.5f);  // [SDK] CTriggerLook's own defaults
                en.minv = keyf(e, "FieldOfView", 0.9f);
            } else if (en.cls == Cls::TriggerMove) {
                // [Bin] 0x101fccd0: 2048 ducks, 4096 walks, 8192 does not jump. trigger_auto_crouch (0x10203140)
                // is for every player: the survivors and the special infected.
                if (ieq(en.classname, "trigger_auto_crouch")) {
                    en.spawnflags |= 1;
                    en.damage_type = Effects::kAutoDuck;
                } else {
                    if (en.spawnflags & 2048) en.damage_type |= Effects::kDuck;
                    if (en.spawnflags & 4096) en.damage_type |= Effects::kWalk;
                    if (en.spawnflags & 8192) en.damage_type |= Effects::kNoJump;
                }
            }
            if (en.model >= 0 || en.box >= 0) triggers_.push_back(e);
            if (en.cls == Cls::TriggerEscape) small_.push_back(e);
            break;
        case Cls::Extinguisher:
            en.visible = en.solid = false;
            small_.push_back(e);
            break;
        case Cls::PointHurt:  // [SDK] CPointHurt::Spawn, [Bin] 0x10193f90
            en.minv = keyf(e, "DamageRadius", 0);
            if (en.minv <= 0) en.minv = 128;
            en.damage = keyf(e, "Damage", 0);
            if (en.damage <= 0) en.damage = 2;
            en.wait = keyf(e, "DamageDelay", 0);
            if (en.wait <= 0) en.wait = 0.1f;
            en.damage_type = static_cast<uint32_t>(keyi(e, "DamageType", 0));
            en.enabled = (en.spawnflags & 1) != 0;
            en.next_time = 0.1f;
            small_.push_back(e);
            break;
        case Cls::Blocker:  // [Bin] CEnvPhysicsBlocker 0x100b8d00
            en.enabled = keyi(e, "initialstate", 0) != 0;
            blockers_.push_back({e, -1, false, {}, {}, {}});
            break;
        case Cls::Plat: {
            // [SDK] CFuncPlat::Setup, Spawn: one with a name starts at the top, where the map has it.
            float h = keyf(e, "height", 0);
            if (h == 0 && en.model >= 0) h = bm_[en.model].bounds_max[2] - bm_[en.model].bounds_min[2] - 8.f;
            en.speed = keyf(e, "speed", 0);
            if (en.speed == 0) en.speed = 150;
            en.pos2[2] = -h;
            en.travel = h;
            if (h > 0) movers_.push_back(e);
            break;
        }
        case Cls::RockLauncher:
            en.detect = key(e, "RockTargetName");
            break;
        default: set_up_lamp(e); break;  // v0.66.4
    }
}

void System::set_up_box(int e) {
    Entity& en = ents_[static_cast<size_t>(e)];
    Box b{};
    if (en.cls == Cls::Other || tovec(key(e, "extent"), b.half) != 3) return;
    const Xf s = spawn_place(en);
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) b.axes[c * 3 + r] = s.m[r * 4 + c];
    en.box = static_cast<int>(boxes_.size());
    boxes_.push_back(b);
}

// ---- volumes --------------------------------------------------------------------------

namespace {
// A box's axes (rows) as the entity's turn leaves them.
void turn_axes(const Xf& x, const float axes[9], float out[9]) {
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) out[c * 3 + r] = x.m[r * 4] * axes[c * 3] + x.m[r * 4 + 1] * axes[c * 3 + 1] + x.m[r * 4 + 2] * axes[c * 3 + 2];
}
}  // namespace

void System::volume_bounds(const Entity& en, float lo[3], float hi[3]) const {
    if (en.box >= 0) {
        const Box& b = boxes_[static_cast<size_t>(en.box)];
        float ax[9];
        turn_axes(en.xf, b.axes, ax);
        for (int a = 0; a < 3; ++a) {
            const float r = fabsf(ax[a]) * b.half[0] + fabsf(ax[3 + a]) * b.half[1] + fabsf(ax[6 + a]) * b.half[2];
            const float c = en.origin[a] + en.world[a];
            lo[a] = c - r;
            hi[a] = c + r;
        }
        return;
    }
    if (en.model < 0) {
        for (int a = 0; a < 3; ++a) lo[a] = hi[a] = en.origin[a] + en.world[a];
    } else if (world_) {
        world_->model_bounds(static_cast<uint32_t>(en.model), lo, hi);
    } else {
        for (int a = 0; a < 3; ++a) {
            lo[a] = bm_[en.model].bounds_min[a] + en.world[a];
            hi[a] = bm_[en.model].bounds_max[a] + en.world[a];
        }
    }
}

// Does a hull (its bottom's middle at `feet`) reach into the entity's volume?
bool System::in_volume(const Entity& en, const float feet[3], const float mins[3], const float maxs[3]) const {
    if (en.box < 0) return en.model >= 0 && world_ && world_->box_in_model(static_cast<uint32_t>(en.model), feet, mins, maxs);
    // Two boxes, one upright: apart along one of the 15 directions, or they touch.
    const Box& b = boxes_[static_cast<size_t>(en.box)];
    float ax[9], h[3], d[3];
    turn_axes(en.xf, b.axes, ax);
    for (int a = 0; a < 3; ++a) {
        h[a] = (maxs[a] - mins[a]) * 0.5f;
        d[a] = en.origin[a] + en.world[a] - (feet[a] + (mins[a] + maxs[a]) * 0.5f);
    }
    auto apart = [&](const float n[3]) {
        const float hull = h[0] * fabsf(n[0]) + h[1] * fabsf(n[1]) + h[2] * fabsf(n[2]);
        float box = 0;
        for (int c = 0; c < 3; ++c) box += b.half[c] * fabsf(ax[c * 3] * n[0] + ax[c * 3 + 1] * n[1] + ax[c * 3 + 2] * n[2]);
        return fabsf(d[0] * n[0] + d[1] * n[1] + d[2] * n[2]) > hull + box;
    };
    for (int a = 0; a < 3; ++a) {
        const float n[3] = {a == 0 ? 1.f : 0.f, a == 1 ? 1.f : 0.f, a == 2 ? 1.f : 0.f};
        if (apart(n) || apart(ax + a * 3)) return false;
        for (int c = 0; c < 3; ++c) {
            const float* u = ax + c * 3;
            const float x[3] = {n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2], n[0] * u[1] - n[1] * u[0]};
            if (apart(x)) return false;
        }
    }
    return true;
}

// Where the line a..b goes into the entity's box (0: it starts inside).
bool System::ray_in_volume(const Entity& en, const float a[3], const float b[3], float* frac) const {
    if (en.box < 0) return false;
    const Box& bx = boxes_[static_cast<size_t>(en.box)];
    float ax[9], t0 = 0, t1 = 1;
    turn_axes(en.xf, bx.axes, ax);
    for (int c = 0; c < 3; ++c) {
        float from = 0, along = 0;
        for (int k = 0; k < 3; ++k) {
            from += ax[c * 3 + k] * (a[k] - en.origin[k] - en.world[k]);
            along += ax[c * 3 + k] * (b[k] - a[k]);
        }
        if (fabsf(along) < 1e-9f) {
            if (fabsf(from) > bx.half[c]) return false;
            continue;
        }
        float u0 = (-bx.half[c] - from) / along, u1 = (bx.half[c] - from) / along;
        if (u0 > u1) std::swap(u0, u1);
        t0 = fmaxf(t0, u0);
        t1 = fminf(t1, u1);
        if (t0 > t1) return false;
    }
    *frac = t0;
    return true;
}

// ---- inputs ---------------------------------------------------------------------------

bool System::small_input(int e, const Str& in, const char* param, int activator) {
    Entity& en = ents_[static_cast<size_t>(e)];
    const char* p = param ? param : "";
    switch (en.cls) {
        case Cls::InfoDirector:
            // [Bin] 0x10264510: a page begun again loses what stood on it; 0x10271140: "target:input" goes
            // onto the page begun last; 0x10264690: each of a page's lines once, without a parameter.
            if (ieq(in, "CreateNewJournal")) {
                journal_page_ = p;
                journal_.erase(std::remove_if(journal_.begin(), journal_.end(), [&](const Entry& j) { return j.page == journal_page_; }), journal_.end());
                return true;
            }
            if (ieq(in, "WriteToJournal")) {
                const char* colon = strchr(p, ':');
                if (colon && journal_.size() < 256) journal_.push_back({journal_page_, std::string(p, static_cast<size_t>(colon - p)), std::string(colon + 1)});
                return true;
            }
            if (ieq(in, "ExecuteJournal")) {
                unsigned n = 0;
                for (size_t i = 0; i < journal_.size();) {
                    if (journal_[i].page != p) { ++i; continue; }
                    post(journal_[i].target.c_str(), journal_[i].input.c_str(), "", 0);
                    journal_.erase(journal_.begin() + static_cast<long>(i));
                    ++n;
                }
                say("entities: the journal's page %s: %u lines", p, n);
                return true;
            }
            return false;
        case Cls::Button: {
            // [SDK] CBaseButton::Press ([Bin] 0x10089da0): Press does nothing while it moves, PressIn when it is
            // in or on its way there, PressOut when it is out or on its way there. A locked one only sounds.
            if (ieq(in, "Lock")) { en.locked = true; return true; }
            if (ieq(in, "Unlock")) { en.locked = false; return true; }
            const bool any = ieq(in, "Press") || ieq(in, "Use"), to_in = ieq(in, "PressIn"), to_out = ieq(in, "PressOut");
            if (!any && !to_in && !to_out) return false;
            if (any && (en.button == 1 || en.button == 3)) return true;
            if ((to_in && (en.button == 1 || en.button == 2)) || (to_out && (en.button == 3 || en.button == 0))) return true;
            if (en.locked) {
                button_sound(e, "locked_sound");
                return true;
            }
            fire(e, "OnPressed", activator);
            en.presser = activator;
            button_goes(e, !(to_out || en.button == 2));
            return true;
        }
        case Cls::ButtonTimed:
            if (ieq(in, "Lock")) { en.locked = true; return true; }
            if (ieq(in, "Unlock")) { en.locked = false; return true; }
            if (ieq(in, "Enable")) { en.enabled = true; return true; }
            if (ieq(in, "Disable")) {  // [Bin] 0x10088be0
                for (size_t i = holds_.size(); i-- > 0;)
                    if (holds_[i].entity == e) end_hold(i, false);
                en.enabled = false;
                return true;
            }
            return false;
        case Cls::Scene: return scene_input(e, in, activator);
        case Cls::PropPhysics:
            if (ieq(in, "StartGlowing")) { en.glow_type = 3; en.glow = true; return true; }
            if (ieq(in, "StopGlowing")) { en.glow_type = 0; en.glow = false; return true; }
            if (ieq(in, "DisableMotion")) { en.spawnflags |= 8u; return true; }
            if (ieq(in, "Break")) { break_prop(e, activator); return true; }
            return false;
        case Cls::PointHurt:  // [SDK] CPointHurt
            if (ieq(in, "TurnOn") || ieq(in, "TurnOff") || ieq(in, "Toggle")) {
                en.enabled = ieq(in, "Toggle") ? !en.enabled : ieq(in, "TurnOn");
                en.next_time = time_ + 0.1f;
                en.presser = activator;  // [SDK] whose damage it is
                return true;
            }
            if (ieq(in, "Hurt")) { hurt_around(e, activator); return true; }
            return false;
        case Cls::Explosion:
            if (ieq(in, "Explode")) {
                // [Bin] CEnvExplosion::Explode 0x100cba90: it hurts from its own origin, its picture is 24 off
                // the ground within 32 under it. Spawnflag 2: more than once. [SDK] the reach is two and a half
                // times the damage unless the map says.
                WorldCommand c;
                c.kind = WorldCommand::Explode;
                c.entity = e;
                for (int a = 0; a < 3; ++a) c.at[a] = c.spot[a] = en.origin[a] + en.world[a];
                const float from[3] = {c.at[0], c.at[1], c.at[2] + 8.f}, to[3] = {c.at[0], c.at[1], c.at[2] - 32.f}, zero[3] = {0, 0, 0};
                coll::Trace t;
                if (world_) world_->trace(from, to, zero, zero, vmapfmt::MASK_SOLID, &t);
                if (world_ && t.fraction < 1.f && !t.start_solid)
                    for (int a = 0; a < 3; ++a) c.spot[a] = t.end[a] + t.normal[a] * 24.f;
                c.amount = en.spawnflags & 1 ? 0.f : keyf(e, "iMagnitude", 0);
                c.radius = keyf(e, "iRadiusOverride", 0);
                if (c.radius <= 0) c.radius = keyf(e, "iMagnitude", 0) * 2.5f;
                c.type = kDmgBlast | (en.spawnflags & 8192 ? kDmgBlastSurface : 0u);
                c.flags = en.spawnflags;
                c.spares = keyi(e, "ignoredClass", 0);
                world_cmds_.push_back(c);
                if (!(en.spawnflags & 2)) removed(e);
                return true;
            }
            return false;
        case Cls::PhysExplosion:  // v1.1.0 [SDK] physobj.cpp
            if (!ieq(in, "Explode") && !ieq(in, "ExplodeAndRemove")) return false;
            if (physics) {
                const float at[3] = {en.origin[0] + en.world[0], en.origin[1] + en.world[1], en.origin[2] + en.world[2]};
                const Str only = key(e, "targetentityname");
                physics->explosion(at, keyf(e, "radius", 0), keyf(e, "magnitude", 0), en.spawnflags, only.empty() ? -1 : find(str(only).c_str()));
            }
            if (ieq(in, "ExplodeAndRemove")) removed(e);
            return true;
        case Cls::PhysImpact:
            if (!ieq(in, "Impact")) return false;
            if (physics) {
                float deg[3] = {0, 0, 0};
                sscanf(str(key(e, "angles")).c_str(), "%f %f %f", &deg[0], &deg[1], &deg[2]);
                const float p0 = deg[0] * 0.01745329f, y0 = deg[1] * 0.01745329f;
                const float far = en.spawnflags & 2u || keyf(e, "distance", 0) <= 0 ? 16384.f : keyf(e, "distance", 0);
                const float a[3] = {en.origin[0] + en.world[0], en.origin[1] + en.world[1], en.origin[2] + en.world[2]};
                const float b[3] = {a[0] + cosf(p0) * cosf(y0) * far, a[1] + cosf(p0) * sinf(y0) * far, a[2] - sinf(p0) * far};
                physics->impact(a, b, keyf(e, "magnitude", 0), en.spawnflags);
            }
            return true;
        case Cls::RockLauncher:
            if (ieq(in, "SetTarget")) { en.detect = own(p); return true; }
            if (ieq(in, "LaunchRock")) {
                WorldCommand c;
                c.kind = WorldCommand::Rock;
                c.entity = e;
                for (int a = 0; a < 3; ++a) c.at[a] = en.origin[a] + en.world[a];
                std::vector<int> t;
                match(en.detect, activator, e, t);
                if (!t.empty() && t[0] >= 0) {
                    c.flags = 1;
                    position(t[0], c.spot);
                } else {
                    float ang[3] = {0, 0, 0};
                    tovec(key(e, "angles"), ang);
                    angle_forward(ang, c.spot);
                }
                c.amount = keyf(e, "RockDamageOverride", 0);
                world_cmds_.push_back(c);
                return true;
            }
            return false;
        case Cls::ZombieMaker:
            if (ieq(in, "SpawnZombie")) {
                // [Bin] 0x103820a0: "<type> [name]", cut at a space, a comma or a semicolon.
                WorldCommand c;
                c.kind = WorldCommand::SpawnZombie;
                c.entity = e;
                c.what = std::string(p, strcspn(p, " ,;"));
                float ang[3] = {0, 0, 0};
                tovec(key(e, "angles"), ang);
                c.yaw = ang[1];
                for (int a = 0; a < 3; ++a) c.at[a] = en.origin[a] + en.world[a];
                if (!c.what.empty()) world_cmds_.push_back(c);
                return true;
            }
            return false;
        case Cls::EntityMaker:
            if (ieq(in, "ForceSpawn")) {
                // [Bin] 0x100bbcb0: its template, set down where the maker stands. [Ours] no copies of entities
                // yet: only a template that stands there already (the car alarms', 60 of them in 22 maps); the
                // others move theirs (c1m3's mannequins).
                const Str name = key(e, "EntityTemplate");
                for (size_t i = 0; i < ents_.size(); ++i) {
                    const Entity& t = ents_[i];
                    if (t.cls != Cls::PointTemplate || t.killed || !names_match(name, t.targetname)) continue;
                    float d2 = 0;
                    for (int a = 0; a < 3; ++a) d2 += (t.origin[a] - en.origin[a]) * (t.origin[a] - en.origin[a]);
                    if (d2 > 1.f) return false;
                    force_spawn(static_cast<int>(i), activator);
                    fire(e, "OnEntitySpawned", activator);
                    return true;
                }
                return true;  // [Data] c5m3's two name templates the map has not
            }
            return false;
        case Cls::EventMaker:
            if (ieq(in, "FireEvent")) {
                GameEvent ge;
                ge.name = str(key(e, "eventName"));
                ge.userid = activator == kPlayer ? 1 : 0;
                ge.subject = e;
                ge.classname = str(en.classname);
                events_.push_back(ge);
                return true;
            }
            return false;
        case Cls::Filter:
        case Cls::FilterTeam:
            if (ieq(in, "TestActivator")) {  // [SDK] CBaseFilter::InputTestActivator
                const Toucher* t = toucher(activator);
                fire(e, t && passes_filter(e, *t) ? "OnPass" : "OnFail", activator);
                return true;
            }
            return false;
        case Cls::Blocker:
            if (ieq(in, "Enable")) { en.enabled = true; return true; }
            if (ieq(in, "Disable")) { en.enabled = false; return true; }
            return false;
        case Cls::Plat:  // [SDK] CFuncPlat
            if (en.travel <= 0) return ieq(in, "GoUp") || ieq(in, "GoDown") || ieq(in, "Toggle");
            if (ieq(in, "GoDown")) { start_move(e, 1); return true; }
            if (ieq(in, "GoUp")) { start_move(e, 0); return true; }
            if (ieq(in, "Toggle")) { start_move(e, en.target_frac > 0.5f ? 0.f : 1.f); return true; }
            return false;
        default: return lamp_input(e, in, param);  // v0.66.4
    }
}

const System::Toucher* System::toucher(int id) const {
    for (const Toucher& t : touchers_)
        if (t.id == id) return &t;
    return nullptr;
}

// [SDK] CPointHurt::HurtThink: the game rules' radius damage about itself.
void System::hurt_around(int e, int activator) {
    const Entity& en = ents_[static_cast<size_t>(e)];
    WorldCommand c;
    c.kind = WorldCommand::Hurt;
    c.entity = e;
    for (int a = 0; a < 3; ++a) c.at[a] = c.spot[a] = en.origin[a] + en.world[a];
    c.radius = en.minv;
    c.amount = en.damage;
    c.type = en.damage_type;
    c.activator = activator;
    world_cmds_.push_back(c);
}

// [SDK] CBreakableProp::InputBreak: whatever its health, even if it has none.
void System::break_prop(int e, int activator) {
    const Entity& en = ents_[static_cast<size_t>(e)];
    if (!en.spawned || en.killed) return;
    fire(e, "OnBreak", activator);
    removed(e);
    update_world_offsets();
    break_pieces(e);
}

// The point_template's entities come into the world.
void System::force_spawn(int e, int activator) {
    for (int t = 1; t <= 16; ++t) {
        char k[16];
        snprintf(k, sizeof k, "Template%02d", t);
        const Str name = key(e, k);
        if (name.empty()) continue;
        for (size_t i = 0; i < ents_.size(); ++i) {
            Entity& o = ents_[i];
            if (o.cls == Cls::PointTemplate || !names_match(name, o.targetname)) continue;
            // One copy only: a second ForceSpawn re-spawns the same one. [Ours] debt
            o.spawned = true;
            o.killed = false;
            if (o.max_health > 0) o.health = o.max_health;  // v0.66.0 whole again
            changed(static_cast<int>(i));
            nav_blocks_changed_ = nav_blocks_changed_ || o.cls == Cls::NavBlocker;
            if (o.cls == Cls::NavRegion) nav_regions_.push_back(static_cast<int>(i));  // v0.67.0
            borders_changed_ = borders_changed_ || o.cls == Cls::ZombieBorder;
            lamp_spawned(static_cast<int>(i));  // v0.66.4
            if (physics) update_world_offsets(), physics->back(static_cast<int>(i));  // v1.1.0
            else if (!(o.spawnflags & (1u | 8u))) settle_prop(static_cast<int>(i));  // v0.62.8
        }
    }
    fire(e, "OnEntitySpawned", activator);
}

// It leaves the world, and with it whatever hangs on it. [SDK] CBaseEntity::UpdateOnRemove, [Bin] 0x10065ece
// ("Deleting orphaned children"). Before 0.66.0 only KillHierarchy took the children along.
void System::removed(int e, int depth) {
    Entity& en = ents_[static_cast<size_t>(e)];
    // [SDK, from memory] a removed entity's particle effects end at once.
    if (en.cls == Cls::ParticleSystem && en.enabled) particles(e, ParticleCommand::Destroy);
    if (en.cls == Cls::AmbientGeneric && en.enabled) sound(e, SoundCommand::Stop);
    if (en.cls == Cls::Scene) stop_scene(e, nullptr);
    if (float lo[3], hi[3]; physics && !en.killed) {  // v1.1.0
        if (en.model < 0 || !world_) lo[0] = lo[1] = lo[2] = 1.f, hi[0] = hi[1] = hi[2] = 0.f;
        else world_->model_bounds(static_cast<uint32_t>(en.model), lo, hi);
        physics->gone(e, lo, hi);
    }
    en.killed = true;
    changed(e);
    nav_blocks_changed_ = nav_blocks_changed_ || en.cls == Cls::NavBlocker;
    borders_changed_ = borders_changed_ || en.cls == Cls::ZombieBorder;
    if (!en.has_children || depth > 16) return;
    for (size_t i = 0; i < ents_.size(); ++i) {
        const Entity& c = ents_[i];
        if (c.spawned && !c.killed && (c.hang >= 0 ? hangs_[static_cast<size_t>(c.hang)].on : c.parent) == e) removed(static_cast<int>(i), depth + 1);
    }
}

// ---- buttons --------------------------------------------------------------------------
// [SDK] CBaseButton (public), the same in the game: Use [Bin] 0x1008a170, on its way in 0x10089b80, there
// 0x10089a50, on its way out 0x10088cd0, hit 0x1008a000. One that does not move is there at once.

// [SDK] "sounds" and "locked_sound" pick Buttons.snd<N> (0: none).
void System::button_sound(int e, const char* k) {
    const int n = keyi(e, k, 0);
    if (n > 0) emit(e, "Buttons.snd" + std::to_string(n));
}

// [Bin] 0x100862e0: the sound and the output, each at most every half second.
void System::locked_press(int e, int activator) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (time_ < en.locked_next) return;
    en.locked_next = time_ + 0.5f;
    button_sound(e, "locked_sound");
    fire(e, "OnUseLocked", activator);
}

void System::press(int e, int activator) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.button == 1 || en.button == 3) return;  // it moves
    if (en.locked) {
        locked_press(e, activator);
        return;
    }
    en.presser = activator;
    if (en.button == 2 && !(en.spawnflags & 32)) return;  // in: only a toggle button comes out by it
    record(e, "_press", std::string());                   // v0.61.0
    fire(e, "OnPressed", activator);
    button_goes(e, en.button == 0);
}

// `by_itself`: its wait is over, it comes out without a sound.
void System::button_goes(int e, bool in, bool by_itself) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (!by_itself) button_sound(e, "sounds");
    en.button = in ? 1 : 3;
    en.next_time = 0;
    en.target_frac = in ? 1.f : 0.f;
    if (en.travel <= 0) {
        en.frac = en.target_frac;
        button_there(e);
        return;
    }
    en.moving = true;
    changed(e);
}

void System::button_there(int e) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.button == 1) {
        // One that was locked on its way in is never "in": it neither comes out again nor hears a use.
        if (en.locked) return;
        en.button = 2;
        if (en.wait >= 0 && !(en.spawnflags & 32)) en.next_time = time_ + fmaxf(en.wait, 1e-3f);
        fire(e, "OnIn", en.presser);
    } else if (en.button == 3) {
        en.button = 0;
        if (en.wait >= 0) fire(e, "OnOut", en.presser);  // not one that stays in until it is told
    }
}

void System::hit_button(int e, int activator) {
    Entity& en = ents_[static_cast<size_t>(e)];
    fire(e, "OnDamaged", en.presser);
    if (!(en.spawnflags & 512) && !keyi(e, "health", 0)) return;
    const bool back = en.button == 2 && (en.spawnflags & 32) && en.wait >= 0;
    if (en.button != 0 && !back) return;
    en.presser = activator;
    if (en.locked) return;
    record(e, "_press", std::string());
    fire(e, "OnPressed", activator);
    button_goes(e, !back);
}

// [Bin] CButtonTimed (vtable 0x105e4b3c; used 0x100873b0, thinks 0x10086c10, stops 0x10088a00, done
// 0x10086d20): USE held down on it for "use_time" seconds. OnPressed when it starts, OnTimeUp when it is
// done, OnUnPressed whenever it ends; it asks nothing of where the survivor stands or looks meanwhile, and a
// second one cannot help.
void System::start_hold(int e, int who) {
    for (const Hold& h : holds_)
        if (h.entity == e || h.who == who) return;
    holds_.push_back({e, who, time_, false});
    fire(e, "OnPressed", who);
}

void System::end_hold(size_t i, bool done) {
    const Hold h = holds_[i];
    holds_.erase(holds_.begin() + static_cast<long>(i));
    if (done) {
        record(h.entity, "_timeup", std::string());
        fire(h.entity, "OnTimeUp", h.who);
    }
    fire(h.entity, "OnUnPressed", h.who);
    if (done && keyi(h.entity, "auto_disable", 0)) {
        ents_[static_cast<size_t>(h.entity)].enabled = false;
        changed(h.entity);
    }
}

void System::step_holds(const PlayerView& pv) {
    for (size_t i = holds_.size(); i-- > 0;) {
        Hold& h = holds_[i];
        const Entity& b = ents_[static_cast<size_t>(h.entity)];
        if (!b.spawned || b.killed) {
            holds_.erase(holds_.begin() + static_cast<long>(i));
            continue;
        }
        bool on = b.enabled;
        if (h.who == kPlayer) {
            on = on && pv.present && pv.alive && !pv.incapacitated && pv.use_held && pv.hands_free;
        } else {
            const Body* m = nullptr;
            for (int k = 0; k < pv.other_count && !m; ++k)
                if (pv.others[k].id == h.who) m = &pv.others[k];
            on = on && m && !m->down;
            if (m && m->holding) h.seen = true;
            else if (h.seen || time_ > h.since + 1.f) on = false;  // [Ours] the word of another Vita takes a while
        }
        if (!on) end_hold(i, false);
        else if (time_ - h.since >= b.wait && !follower_) end_hold(i, true);  // a joined player waits for the host's word
    }
}

int System::held_button(int who, float* done) const {
    for (const Hold& h : holds_) {
        if (h.who != who) continue;
        const float t = ents_[static_cast<size_t>(h.entity)].wait;
        if (done) *done = t > 0 ? fminf(1.f, (time_ - h.since) / t) : 1.f;
        return h.entity;
    }
    return -1;
}

void System::button_texts(int e, std::string* title, std::string* line) const {
    *title = value(e, "use_string");
    *line = value(e, "use_sub_string");
}

void System::look_at(int e, uint32_t colour) {
    if (e >= 0 && static_cast<size_t>(e) < ents_.size() && (ents_[static_cast<size_t>(e)].cls == Cls::Button || ents_[static_cast<size_t>(e)].cls == Cls::ButtonTimed))
        e = ents_[static_cast<size_t>(e)].lights;
    if (e < 0 || static_cast<size_t>(e) >= ents_.size() || !colour) {
        e = -1;
        colour = 0;
    }
    for (const int k : {looked_, e}) {
        if (k < 0) continue;
        const uint32_t now = k == e ? colour : 0u;
        Entity& en = ents_[static_cast<size_t>(k)];
        if (en.looked == now) continue;
        en.looked = now;
        changed(k);
    }
    looked_ = e;
}

bool System::within_reach(const Entity& en, const float p[3], float range) const {
    const float *lo, *hi;
    float at[3], half[3] = {0, 0, 0}, scale = 1.f;
    if (en.prop_count && pinst_ && pmodels_) {
        const vmapfmt::PropInstance& pi = pinst_[prop_index_[en.first_prop]];
        lo = pmodels_[pi.model].bounds_min;
        hi = pmodels_[pi.model].bounds_max;
        const float o[3] = {pi.xform[3], pi.xform[7], pi.xform[11]};
        en.xf.apply(o, at);
        scale = sqrtf(pi.xform[0] * pi.xform[0] + pi.xform[4] * pi.xform[4] + pi.xform[8] * pi.xform[8]);
    } else if (en.box >= 0) {
        for (int k = 0; k < 3; ++k) at[k] = en.origin[k] + en.world[k];
        lo = hi = boxes_[static_cast<size_t>(en.box)].half;
    } else if (en.model >= 0) {
        lo = bm_[en.model].bounds_min;
        hi = bm_[en.model].bounds_max;
        const float c[3] = {(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
        en.xf.apply(c, at);
        for (int k = 0; k < 3; ++k) half[k] = (hi[k] - lo[k]) * 0.5f;
        lo = hi = half;
    } else {
        return false;
    }
    float r2 = 0;
    for (int k = 0; k < 3; ++k) {
        const float m = fmaxf(fabsf(lo[k]), fabsf(hi[k]));
        r2 += m * m;
    }
    const float far = range + sqrtf(r2) * scale;
    return use::distance2(at, p) <= far * far;
}

bool System::thing(int e, use::Thing* out) const {
    const Entity& en = ents_[static_cast<size_t>(e)];
    use::Thing t;
    t.kind = use::Kind::Entity;
    t.id = e;
    if (en.prop_count && pinst_ && pmodels_) {
        // The model's box as it stands: its place in the map, then what has moved since.
        const vmapfmt::PropInstance& pi = pinst_[prop_index_[en.first_prop]];
        const vmapfmt::PropModel& pm = pmodels_[pi.model];
        memcpy(t.lo, pm.bounds_min, sizeof t.lo);
        memcpy(t.hi, pm.bounds_max, sizeof t.hi);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
                t.at[r * 4 + c] = en.xf.m[r * 4] * pi.xform[c] + en.xf.m[r * 4 + 1] * pi.xform[4 + c] + en.xf.m[r * 4 + 2] * pi.xform[8 + c] +
                                  (c == 3 ? en.xf.m[r * 4 + 3] : 0.f);
        // A scale in the map's place goes into the box, so that the axes stay of length 1.
        for (int c = 0; c < 3; ++c) {
            const float len = sqrtf(t.at[c] * t.at[c] + t.at[4 + c] * t.at[4 + c] + t.at[8 + c] * t.at[8 + c]);
            if (len < 1e-4f || fabsf(len - 1.f) < 1e-3f) continue;
            t.lo[c] *= len;
            t.hi[c] *= len;
            for (int r = 0; r < 3; ++r) t.at[r * 4 + c] /= len;
        }
    } else if (en.box >= 0) {
        const Box& b = boxes_[static_cast<size_t>(en.box)];
        float ax[9];
        turn_axes(en.xf, b.axes, ax);
        for (int c = 0; c < 3; ++c) {
            t.lo[c] = -b.half[c];
            t.hi[c] = b.half[c];
            for (int r = 0; r < 3; ++r) t.at[r * 4 + c] = ax[c * 3 + r];
            t.at[c * 4 + 3] = en.origin[c] + en.world[c];
        }
    } else if (en.model >= 0) {
        memcpy(t.lo, bm_[en.model].bounds_min, sizeof t.lo);
        memcpy(t.hi, bm_[en.model].bounds_max, sizeof t.hi);
        memcpy(t.at, en.xf.m, sizeof t.at);
    } else {
        return false;
    }
    t.model = en.model;
    if (en.stage && en.stage_count) {  // a damaged door has that model's hulls
        const DoorStage& d = door_stages_[en.first_stage + static_cast<uint32_t>(en.stage) - 1];
        if (d.model >= 0) t.model = d.model;
    }
    *out = t;
    return true;
}

void System::list_usable(std::vector<use::Thing>* out, const float* about, float within) const {
    for (int e : usables_) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (!usable(e) || (about && !within_reach(en, about, within))) continue;
        use::Thing t;
        if (!thing(e, &t)) continue;
        // [Bin] client.dll, each class's priority: docs/SPEC_use.md.
        if (en.cls == Cls::PropDoor && ieq(en.classname, "prop_door_rotating_checkpoint")) t.priority = en.angle != 0 && !en.moving ? use::kOver : 0;
        else if (en.cls == Cls::Cabinet) t.priority = use::kOver;
        // [Bin] server.dll 0x102c16c0, 0x10295fc2.
        if (en.cls == Cls::Cabinet) t.wider = 24.f;
        else if (en.cls == Cls::TriggerFinale) t.wider = 16.f;
        t.known = en.cls != Cls::Door && en.cls != Cls::DoorRotating;
        t.glows = !en.plain && (en.lights >= 0 || (en.cls != Cls::Button && en.cls != Cls::ButtonTimed));
        out->push_back(t);
    }
}

void System::list_presses(std::vector<Press>* out) const {
    for (int e : usables_) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (en.cls != Cls::Button && en.cls != Cls::ButtonTimed && en.cls != Cls::TriggerFinale) continue;
        use::Thing t;
        if (en.locked || !usable(e) || !thing(e, &t)) continue;
        Press p;
        p.entity = e;
        p.timed = en.cls == Cls::ButtonTimed;
        for (int r = 0; r < 3; ++r) {
            p.at[r] = t.at[r * 4 + 3];
            for (int c = 0; c < 3; ++c) p.at[r] += t.at[r * 4 + c] * (t.lo[c] + t.hi[c]) * 0.5f;
        }
        out->push_back(p);
    }
}

// ---- scenes ---------------------------------------------------------------------------
// [Bin] CSceneEntity (map_scene.h). A joined player's runs from the host's Start by itself.

int System::scene_actor(int scene, const std::string& name) {
    if (name.empty()) return -1;
    Str q;
    q.p = name.c_str();
    q.n = static_cast<uint32_t>(name.size());
    if (name[0] == '!') {  // "!target1".."!target8": who the scene entity's key names
        const Str t = strncasecmp(name.c_str(), "!target", 7) == 0 ? key(scene, name.c_str() + 1) : Str();
        if (t.empty()) return -1;
        if (ieq(t, "!activator")) {
            for (const Scene& s : scenes_)
                if (s.entity == scene) return s.run.activator;
            return -1;
        }
        q = t;
    }
    std::vector<int> found;
    for (size_t i = 0; i < ents_.size(); ++i)
        if (ents_[i].spawned && !ents_[i].killed && names_match(q, ents_[i].targetname)) found.push_back(static_cast<int>(i));
    if (!found.empty()) return found[found.size() > 1 ? static_cast<size_t>(rand()) % found.size() : 0];
    const char* s = name[0] == '!' ? nullptr : mapscene::survivor_name(name.c_str());
    bool alive = true;
    return s && survivor ? survivor(s, &alive) : -1;
}

void System::start_scene(int e, int activator) {
    for (const Scene& s : scenes_)
        if (s.entity == e) return;  // it plays
    const std::string file = str(key(e, "SceneFile"));
    mapscene::Info info;
    const bool known = scene_info && scene_info(file, &info);
    if (known && info.missing) {
        say("scene %s: the game has no such scene", file.c_str());
        return;
    }
    if (!known) {
        // [Ours] the sounds were converted before 0.66.0: what the scene sets off, at once.
        say("scene %s: not among the converted dialogue (convert the sounds again)", file.c_str());
        fire(e, "OnStart", e);
        for (int n = 1; n <= 16; ++n) {
            char o[16];
            snprintf(o, sizeof o, "OnTrigger%d", n);
            fire(e, o, e);
        }
        fire(e, "OnCompletion", e);
        return;
    }
    for (const std::string& who : info.cast) {
        const char* s = mapscene::survivor_name(who.c_str());
        bool alive = true;
        if (s && survivor && scene_actor(e, who) < 0 && survivor(s, &alive) != -1 && !alive) {
            say("scene %s: %s is dead, it does not start", file.c_str(), s);
            return;
        }
    }
    say("scene %s: %.1f s, %u events", file.c_str(), info.seconds, static_cast<unsigned>(info.events.size()));
    fire(e, "OnStart", e);
    scenes_.push_back({e, {}});
    scenes_.back().run.start(std::move(info), activator);
    SceneCommand c;
    c.kind = SceneCommand::Start;
    c.scene = e;
    c.name = file;
    scene_cmds_.push_back(c);
}

void System::stop_scene(int e, const char* output) {
    for (size_t i = 0; i < scenes_.size(); ++i) {
        if (scenes_[i].entity != e) continue;
        scenes_.erase(scenes_.begin() + static_cast<long>(i));
        SceneCommand c;
        c.kind = SceneCommand::Stop;
        c.scene = e;
        scene_cmds_.push_back(c);
        if (output) fire(e, output, e);
        return;
    }
}

bool System::scene_input(int e, const Str& in, int activator) {
    if (ieq(in, "Start")) { start_scene(e, activator); return true; }
    if (ieq(in, "Cancel")) { stop_scene(e, "OnCanceled"); return true; }
    if (ieq(in, "Pause") || ieq(in, "Resume")) {
        for (Scene& s : scenes_) {
            if (s.entity != e || s.run.paused == ieq(in, "Pause")) continue;
            s.run.paused = ieq(in, "Pause");
            SceneCommand c;
            c.kind = s.run.paused ? SceneCommand::Pause : SceneCommand::Resume;
            c.scene = e;
            scene_cmds_.push_back(c);
        }
        return true;
    }
    return false;
}

// ---- given to something at run time ---------------------------------------------------

Xf System::spawn_place(const Entity& en) const {
    // [SDK] AngleMatrix: forward, left and up are its columns.
    float a[3] = {0, 0, 0};
    tovec(key(static_cast<int>(&en - ents_.data()), "angles"), a);
    const float d2r = 3.14159265f / 180.f;
    const float cp = cosf(a[0] * d2r), sp = sinf(a[0] * d2r), cy = cosf(a[1] * d2r), sy = sinf(a[1] * d2r), cr = cosf(a[2] * d2r), sr = sinf(a[2] * d2r);
    Xf x;
    const float R[9] = {cp * cy, sr * sp * cy - cr * sy, cr * sp * cy + sr * sy, cp * sy, sr * sp * sy + cr * cy, cr * sp * sy - sr * cy, -sp, sr * cp, cr * cp};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) x.m[r * 4 + c] = R[r * 3 + c];
        x.m[r * 4 + 3] = en.origin[r];
    }
    return x;
}

void System::asked_of(const char* input, std::vector<std::string>* params) const {
    for (const Output& o : outputs_) {
        if (!ieq(o.input, input) || o.param.empty()) continue;
        std::string v = str(o.param);
        if (std::find(params->begin(), params->end(), v) == params->end()) params->push_back(std::move(v));
    }
}

void System::placement(int e, float pos[3], float axis[3][3]) const {
    const Entity& en = ents_[static_cast<size_t>(e)];
    const Xf x = compose(en.xf, spawn_place(en));
    for (int r = 0; r < 3; ++r) {
        pos[r] = x.m[r * 4 + 3];
        for (int c = 0; c < 3; ++c) axis[c][r] = x.m[r * 4 + c];
    }
}

bool System::point_place(int e, const std::string& point, Xf* out) const {
    if (point.empty()) {
        *out = ents_[static_cast<size_t>(e)].xf;
        return true;
    }
    float pos[3], axis[3][3];
    if (!attachment || !attachment(e, point.c_str(), pos, axis)) return false;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) out->m[r * 4 + c] = axis[c][r];
        out->m[r * 4 + 3] = pos[r];
    }
    return true;
}

Xf System::placed(const Entity& en, const Xf& own) const {
    if (en.hang >= 0) return compose(hangs_[static_cast<size_t>(en.hang)].now, own);
    return en.parent >= 0 ? compose(ents_[static_cast<size_t>(en.parent)].xf, own) : own;
}

// [SDK] CBaseEntity::SetParent keeps the place an entity has; SetParentAttachment puts its origin and angles
// onto the point, with ...MaintainOffset it stays where it is. An attachment the prop has not: nothing
// happens. `on` -1: let go, it stays.
void System::hang(int e, int on, const std::string& point, bool snap) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (on < 0 && en.hang < 0 && en.parent < 0) return;
    Hang h;
    h.entity = e;
    h.on = on;
    h.point = point;
    h.now = en.hang >= 0 ? hangs_[static_cast<size_t>(en.hang)].now : en.parent >= 0 ? ents_[static_cast<size_t>(en.parent)].xf : Xf();
    if (on >= 0) {
        Xf p;
        if (!point_place(on, point, &p)) {
            say("entities: %s: %s has no attachment %s", str(en.targetname).c_str(), str(ents_[static_cast<size_t>(on)].targetname).c_str(), point.c_str());
            return;
        }
        h.from = snap ? inverse(compose(local_xf(en), spawn_place(en))) : compose(inverse(p), h.now);
        h.now = compose(p, h.from);
        ents_[static_cast<size_t>(on)].has_children = true;
    }
    if (en.hang >= 0) {
        hangs_[static_cast<size_t>(en.hang)] = h;
    } else {
        en.hang = static_cast<int>(hangs_.size());
        hangs_.push_back(h);
    }
    changed(e);
}

// [SDK] ragdoll magnets (server.dll 0x1009f2d0): towards it, "force" long; spawnflag 2: towards the nearest point of the line to "axis".
bool System::ragdoll_magnet(const float mid[3], float force[3]) const {
    float best = 1e30f;
    for (size_t i = 0; i < ents_.size(); ++i) {
        const Entity& en = ents_[i];
        if (!ieq(en.classname, "phys_ragdollmagnet") || !en.enabled || en.killed) continue;
        const int e = static_cast<int>(i);
        if (keyf(e, "StartDisabled", 0) != 0 || !value(e, "target").empty()) continue;
        float at[3] = {en.origin[0], en.origin[1], en.origin[2]};
        if (en.spawnflags & 2u) {
            float to[3] = {at[0], at[1], at[2]};
            sscanf(value(e, "axis").c_str(), "%f %f %f", &to[0], &to[1], &to[2]);
            float l2 = 0, along = 0;
            for (int a = 0; a < 3; ++a) l2 += (to[a] - at[a]) * (to[a] - at[a]), along += (mid[a] - at[a]) * (to[a] - at[a]);
            const float s = l2 > 0 ? fminf(1.f, fmaxf(0.f, along / l2)) : 0.f;
            for (int a = 0; a < 3; ++a) at[a] += (to[a] - at[a]) * s;
        }
        const float d[3] = {at[0] - mid[0], at[1] - mid[1], at[2] - mid[2]}, l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (l >= best || l > keyf(e, "radius", 0) || l < 1e-3f) continue;
        best = l;
        const float f = keyf(e, "force", 0);
        for (int a = 0; a < 3; ++a) force[a] = d[a] / l * f;
    }
    return best < 1e30f;
}

bool System::step_hangs() {
    bool moved = false;
    for (Hang& h : hangs_) {
        if (h.on < 0) continue;
        const Entity &en = ents_[static_cast<size_t>(h.entity)], &on = ents_[static_cast<size_t>(h.on)];
        Xf p;
        if (!en.spawned || en.killed || on.killed || !point_place(h.on, h.point, &p)) continue;
        const Xf now = compose(p, h.from);
        if (memcmp(now.m, h.now.m, sizeof now.m) == 0) continue;
        h.now = now;
        changed(h.entity);
        moved = true;
    }
    return moved;
}

// [SDK] only what moves as a pusher (doors, lifts, trains, and their children) carries what stands on it. A
// prop's attachment is none.
bool System::carries(int model) const {
    int e = model_entity(model);
    for (int guard = 0; e >= 0 && guard < 16; ++guard) {
        const Entity& en = ents_[static_cast<size_t>(e)];
        if (en.hang >= 0 && !hangs_[static_cast<size_t>(en.hang)].point.empty()) return false;
        e = en.hang >= 0 ? hangs_[static_cast<size_t>(en.hang)].on : en.parent;
    }
    return true;
}

// ---- every tick -----------------------------------------------------------------------

// [SDK] CTriggerLook::Touch ([Bin] 0x101fc440). One clock for all: whoever is inside and looks away sets it
// back. It goes off once.
void System::look_trigger(int e, const std::vector<int>& in) {
    Entity& en = ents_[static_cast<size_t>(e)];
    if (en.hit_max) return;  // it went off
    const Str name = key(e, "target");
    int target = -1;
    for (size_t i = 0; i < ents_.size() && target < 0 && !name.empty(); ++i)
        if (ents_[i].spawned && !ents_[i].killed && names_match(name, ents_[i].targetname)) target = static_cast<int>(i);
    if (target < 0) return;
    const Entity& to = ents_[static_cast<size_t>(target)];
    for (const int id : in) {
        const Toucher* t = toucher(id);
        if (!t || !t->player || !t->eye || !t->fwd) continue;
        float d[3], len = 0, along = 0;
        for (int a = 0; a < 3; ++a) {
            d[a] = to.origin[a] + to.world[a] - t->eye[a];
            len += d[a] * d[a];
            along += d[a] * t->fwd[a];
        }
        len = sqrtf(len);
        if (len > 0) along /= len;
        if (along <= en.minv) {
            en.value = -1;
            continue;
        }
        en.value = en.value < 0 ? 0.f : en.value + time_ - en.start_at;
        en.start_at = time_;
        if (en.value < en.wait) continue;
        fire(e, "OnTrigger", id);
        en.hit_max = true;
        return;
    }
}

void System::step_small(float dt) {
    for (size_t i = 0; i < scenes_.size();) {
        const int e = scenes_[i].entity;
        const bool over = scenes_[i].run.step(dt, [&](const mapscene::Event& ev) {
            const int who = scene_actor(e, ev.actor);
            if (who == -1 && !ev.actor.empty()) return;
            if (ev.output) {
                char o[16];
                snprintf(o, sizeof o, "OnTrigger%d", ev.output);
                fire(e, o, who == -1 ? e : who);
            } else if (who != -1) {
                SceneCommand c;
                c.kind = SceneCommand::Say;
                c.scene = e;
                c.actor = who;
                c.name = ev.sound;
                scene_cmds_.push_back(c);
            }
        });
        if (over) {
            fire(e, "OnCompletion", e);
            scenes_.erase(scenes_.begin() + static_cast<long>(i));
        } else {
            ++i;
        }
    }
    for (const int e : small_) {
        Entity& en = ents_[static_cast<size_t>(e)];
        if (!en.spawned || en.killed) continue;
        switch (en.cls) {
            case Cls::Button:  // its wait is over
                if (en.button == 2 && en.next_time > 0 && time_ >= en.next_time) button_goes(e, false, true);
                break;
            case Cls::TriggerEscape: {
                // [Bin] 0x101fe3e0, each second while the escape is under way: somebody is inside, and one a
                // player steers is on their feet, or inside. It tells whenever that changes.
                if (!en.enabled) { en.value = -1; break; }
                if (!escaping_ || time_ < en.next_time) break;
                en.next_time = time_ + 1.f;
                const size_t k = static_cast<size_t>(std::find(triggers_.begin(), triggers_.end(), e) - triggers_.begin());
                bool any = false, human_up = false, human_in = false;
                for (const Toucher& t : touchers_) {
                    if (t.team != 2) continue;
                    const bool in = k < inside_.size() && std::find(inside_[k].begin(), inside_[k].end(), t.id) != inside_[k].end();
                    any = any || in;
                    human_up = human_up || (t.human && !t.down);
                    human_in = human_in || (t.human && in);
                }
                const float now = any && (human_up || human_in) ? 1.f : 0.f;
                if (now == en.value) break;
                en.value = now;
                fire(e, now > 0 ? "OnEscapePossible" : "OnEscapeImpossible", kWorld);
                break;
            }
            case Cls::Extinguisher: {  // [Bin] 0x101fbea0
                if (!en.enabled || time_ < en.next_time) break;
                en.next_time = time_ + 1.f;
                WorldCommand c;
                c.kind = WorldCommand::PutOut;
                c.entity = e;
                volume_bounds(en, c.lo, c.hi);
                c.flags = en.spawnflags & 7u;
                world_cmds_.push_back(c);
                break;
            }
            case Cls::PointHurt:
                if (!en.enabled || time_ < en.next_time) break;
                en.next_time = time_ + en.wait;
                hurt_around(e, en.presser);
                break;
            default: break;
        }
    }
    step_blockers();
}

// [Bin] CEnvPhysicsBlocker::ShouldCollide 0x100b8a50: it only stops whoever plays. "BlockType" 0 all of them, 1 the
// survivors, 3 the special infected; 2 is infected steered by a player: nobody here. v0.67.0 From 4 on (4: physics too)
// all of them again. It is where its entity is, turned as that is ([Data] a sixth of the fixes' are turned), and goes
// along with what that hangs on, at the same time as a lift's own floor.
void System::step_blockers() {
    if (!world_ || !started_) return;
    for (Blocks& b : blockers_) {
        const Entity& en = ents_[static_cast<size_t>(b.entity)];
        const bool on = en.spawned && !en.killed && en.enabled, first = b.box < 0;
        if (first) {
            const bool person = ieq(en.classname, "env_player_blocker") || key(b.entity, "boxmins").empty();
            const int who = keyi(b.entity, "BlockType", 0);
            for (int a = 0; a < 3; ++a) b.lo[a] = b.hi[a] = 0;
            tovec(key(b.entity, person ? "mins" : "boxmins"), b.lo);
            tovec(key(b.entity, person ? "maxs" : "boxmaxs"), b.hi);
            const uint32_t stops = who == 1 ? vmapfmt::CONTENTS_PLAYERCLIP : who == 2 ? 0u : who == 3 ? vmapfmt::CONTENTS_TEAM2
                                   : vmapfmt::CONTENTS_PLAYERCLIP | vmapfmt::CONTENTS_TEAM2;
            b.box = world_->add_box(b.lo, b.hi, stops, on);
            b.on = on;
        }
        if (b.on != on) world_->set_box_enabled(b.box, b.on = on);
        if (!first && (!on || memcmp(en.xf.m, b.at.m, sizeof b.at.m) == 0)) continue;
        b.at = en.xf;
        const Xf now = compose(en.xf, spawn_place(en));
        world_->place_box(b.box, now.m, b.lo, b.hi);
    }
}

}  // namespace ent

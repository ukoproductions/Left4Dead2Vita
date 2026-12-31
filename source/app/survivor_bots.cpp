// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "survivor_bots.h"

#include "../game/area_state.h"
#include "../game/inferno.h"
#include "../game/penetration.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <algorithm>

#include "../game/infected.h"
#include "../platform/aside.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "game_feed.h"
#include "infected_crowd.h"
#include "ledge_map.h"
#include "pickups.h"
#include "vmap_format.h"


namespace {

constexpr float kDeg = 3.14159265f / 180.f;

float frand(uint32_t* s) {  // 0..1, xorshift32
    *s ^= *s << 13;
    *s ^= *s >> 17;
    *s ^= *s << 5;
    return static_cast<float>(*s & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
}

float dist3(const float a[3], const float b[3]) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

float dist2(const float a[3], const float b[3]) { return hypotf(a[0] - b[0], a[1] - b[1]); }

void model_matrix(const float pos[3], float yaw_deg, float out[12]) {
    const float c = cosf(yaw_deg * kDeg), s = sinf(yaw_deg * kDeg);
    const float m[12] = {c, -s, 0, pos[0], s, c, 0, pos[1], 0, 0, 1, pos[2]};
    memcpy(out, m, sizeof m);
}

// Distance along the ray (o, unit d) to where it passes within `r` of the segment a..b, or -1.
float ray_capsule(const float o[3], const float d[3], const float a[3], const float b[3], float r) {
    // Closest points between the ray and the segment (both as lines), then clamped.
    const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float w[3] = {o[0] - a[0], o[1] - a[1], o[2] - a[2]};
    const float uu = u[0] * u[0] + u[1] * u[1] + u[2] * u[2];
    const float ud = u[0] * d[0] + u[1] * d[1] + u[2] * d[2];
    const float uw = u[0] * w[0] + u[1] * w[1] + u[2] * w[2];
    const float dw = d[0] * w[0] + d[1] * w[1] + d[2] * w[2];
    const float den = uu - ud * ud;
    float s = den > 1e-4f ? (uw - ud * dw) / den : 0.f;  // along the segment (0..1 of u)
    if (uu > 1e-4f) s = s < 0 ? 0 : s > 1 ? 1 : s;
    const float q[3] = {a[0] + u[0] * s, a[1] + u[1] * s, a[2] + u[2] * s};
    const float t = (q[0] - o[0]) * d[0] + (q[1] - o[1]) * d[1] + (q[2] - o[2]) * d[2];
    if (t < 0) return -1.f;
    const float p[3] = {o[0] + d[0] * t - q[0], o[1] + d[1] * t - q[1], o[2] + d[2] * t - q[2]};
    return p[0] * p[0] + p[1] * p[1] + p[2] * p[2] <= r * r ? t : -1.f;
}

// A bone's bind transform in its parent's space: rotation (x y z w) and translation, 3x4 row-major.
void bone_local(const float q[4], const float p[3], float* m) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y - w * z);     m[2] = 2 * (x * z + w * y);     m[3] = p[0];
    m[4] = 2 * (x * y + w * z);     m[5] = 1 - 2 * (x * x + z * z); m[6] = 2 * (y * z - w * x);     m[7] = p[1];
    m[8] = 2 * (x * z - w * y);     m[9] = 2 * (y * z + w * x);     m[10] = 1 - 2 * (x * x + y * y); m[11] = p[2];
}

// Inverse of a rigid 3x4 transform.
void invert34(const float* a, float* o) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) o[r * 4 + c] = a[c * 4 + r];
    for (int r = 0; r < 3; ++r) o[r * 4 + 3] = -(o[r * 4 + 0] * a[3] + o[r * 4 + 1] * a[7] + o[r * 4 + 2] * a[11]);
}

}  // namespace

bool SurvivorBots::init() {
    if (!renderer_.init()) {
        LOGI("bots: skinning program unavailable");
        return false;
    }
    return true;
}

void SurvivorBots::clear() {
    settle();
    for (Waiting& w : waiting_) w.on = false;
    for (int i = 0; i < kMax; ++i) {
        Bot& b = bots_[i];
        drop_face(b);
        if (b.model.ok) b.model.unload();
        for (int k = 0; k < b.lib_count; ++k) b.libs[k].unload();
        b.lib_count = 0;
        b.ok = false;
    }
    for (int g = 0; g < gun_count_; ++g)
        if (guns_[g].ok) guns_[g].unload();
    gun_count_ = 0;
    back_can_ = -1;
    count_ = 0;
    reload_count_ = 0;
    wet_known_ = false;  // v0.66.3 the next map has its own water
    for (Bot& b : bots_) b.merge_gun = -1;  // v0.54.3: the gun indices are reused
}

int SurvivorBots::carry(Carried* out, int max) const {
    int n = 0;
    for (int i = 0; i < count_ && n < max; ++i) {
        const Bot& b = bots_[i];
        if (!b.ok) continue;
        carry(b.name, b.p, b.inv, &out[n++]);
    }
    return n;
}

void SurvivorBots::carry(const char* name, const player::Player& p, const items::Inventory& inv, Carried* out) {
    Carried c;
    snprintf(c.name, sizeof c.name, "%s", name);
    c.inv = inv;  // (what is in the hands leaves them: main.cpp's hand_on)
    c.inv.slot(items::kCarried) = items::Held();
    c.inv.get_up();
    for (int s = 0; s < items::kSlots; ++s) c.inv.slot(s).spawner = -1;  // an entity of the old map
    c.health = p.health;
    c.temp_health = p.temp_health;
    c.incap_count = p.incap_count;
    c.third = p.third;
    c.alive = p.life != player::Life::Dead;
    c.down = p.life == player::Life::Incapacitated;
    c.ducked = p.mv.ducked;
    memcpy(c.pos, p.mv.pos, sizeof c.pos);
    c.yaw = p.yaw;
    c.pitch = p.pitch;
    *out = c;
}

void SurvivorBots::give(const Carried& c, player::Player* p, items::Inventory* inv) {
    if (!c.alive) {
        p->health = handover::kRespawnHealth;
        return;
    }
    *inv = c.inv;
    if (!inv->slot(inv->active()).kind) {
        items::Held none;
        inv->select(items::kSecondary, &none);
    }
    p->health = c.health;
    p->temp_health = c.temp_health;
    p->incap_count = c.incap_count;
    p->third = c.third;
    if (!c.down) return;
    p->life = player::Life::Incapacitated;
    player::revive(*p);
}

void SurvivorBots::restore(const Carried* in, int n) {
    for (int k = 0; k < n; ++k) {
        for (int i = 0; i < count_; ++i) {
            Bot& b = bots_[i];
            if (strcmp(b.name, in[k].name) != 0) continue;
            give(in[k], &b.p, &b.inv);
            b.reload_left = -1;
        }
    }
}

int SurvivorBots::gun_model(const items::Kind* k) { return !k || k->world.empty() ? -1 : model_named(k->world.c_str()); }

int SurvivorBots::model_named(const char* world) {
    for (int g = 0; g < gun_count_; ++g)
        if (strcmp(guns_[g].name, world) == 0) return guns_[g].ok ? g : -1;
    if (gun_count_ == kMaxGuns) return -1;
    settle();
    render::CharacterModel& m = guns_[gun_count_++];
    if (!m.load(data_dir_, world, filter_, "pickups")) {
        snprintf(m.name, sizeof m.name, "%s", world);
        LOGI("bots: no pickups/%s.vchr: it is not drawn", world);
        return -1;
    }
    if (m.view.header->bones.count > render::kMaxSkinBones) {
        m.unload();
        snprintf(m.name, sizeof m.name, "%s", world);
        return -1;
    }
    return gun_count_ - 1;
}

// v1.1.0 [Bin] GasCansOnBacks: each survivor's addon bit 128 (server.dll 0x10311b70), a can at the attachment where a
// first aid kit hangs otherwise (client.dll's table at 0x106e27e0).
void SurvivorBots::set_back_cans(bool on) {
    if (!on || !data_dir_) {
        back_can_ = -1;
        return;
    }
    if (back_can_ >= 0) return;
    const int m = model_named("dieselcan");
    back_can_ = m >= 0 && guns_[m].view.header->bones.count <= 4 ? m : -1;
}

int SurvivorBots::spawn(int n, const char* const* models, const char* const* names, const float (*feet)[3], const float* yaw,
                        const coll::World& w, const char* data_dir, render::TexFilter filter, const items::Catalog& cat) {
    settle();
    cat_ = &cat;
    data_dir_ = data_dir;
    goal_nav_ = nullptr;  // v0.48: a new map: find its end saferoom again
    goal_area_ = exit_area_ = -1;
    for (Tried& t : tried_) t = Tried();  // v1.1.0
    far_flow_ = navm::NavMesh::kNoFlow, far_at_ = clock_;
    filter_ = filter;
    for (Waiting& x : waiting_) x.on = false;  // v1.0.6 a new round: nobody waits in a closet
    // The same team as last round (the same map or chapter): the models stay loaded and the
    // bots are only placed again.
    bool same = count_ == n;
    for (int i = 0; same && i < n; ++i) same = bots_[i].ok && strcmp(bots_[i].model.name, models[i]) == 0;
    if (same) {
        for (int i = 0; i < n; ++i) place(bots_[i], feet[i], yaw[i], w);
        return count_;
    }
    clear();
    for (int i = 0; i < n && count_ < kMax; ++i) {
        Bot& b = bots_[count_];
        b.lib_count = 0;
        b.ok = false;
        b.shown = true;  // v0.57.1
        b.hide_gun = false;
        b.look_set = false;
        snprintf(b.name, sizeof b.name, "%s", names[i]);
        // [Bin] the survivor character numbers: Gambler 0, Producer 1, Coach 2, Mechanic 3,
        // NamVet 4, TeenGirl 5, Biker 6, Manager 7.
        b.character = character_number(names[i]);
        if (!load_body(b, models[i])) continue;
        b.anim.reset(&b.rig);
        b.rng = 0x9E3779B9u ^ static_cast<uint32_t>(count_ * 7919 + 1);
        place(b, feet[i], yaw[i], w);
        b.ok = true;
        LOGI("bots: %s (%s), %u bones, %d animation libraries", b.name, models[i], b.model.view.header->bones.count, b.lib_count);
        ++count_;
    }
    return count_;
}

// v1.1.0 [Ours] a survivor's animations are few and shown soon: they may use more of the heap than a whole horde's.
constexpr size_t kAheadSpare = 12u << 20;

void SurvivorBots::read_ahead(Bot& b, const items::Kind* k, bool dual) {
    if (!k || !b.ok) return;
    for (int i = 0; i < b.ahead_n; ++i)
        if (b.ahead[i].kind == k && b.ahead[i].dual == dual) return;
    constexpr int kKeep = static_cast<int>(sizeof b.ahead / sizeof b.ahead[0]);
    if (b.ahead_n == kKeep) b.ahead_n = 0;
    b.ahead[b.ahead_n++] = {k, dual};
    std::vector<std::string> names;
    char s[64];
    for (int st = 0; st < items::Kind::kStances; ++st) {
        k->stance(static_cast<items::Kind::Stance>(st), dual, s, sizeof s);
        names.push_back(s);
    }
    names.push_back(k->fire_act(dual, false));
    names.push_back(k->fire_act(dual, true));
    names.push_back(k->reload_act(dual));
    for (const char* more : {"_LOOP", "_END"}) names.push_back(std::string(k->reload_act(dual)) + more);
    names.push_back("ACT_TERROR_JUMP_LANDING");
    names.push_back("ACT_MELEE_Shove_Rifle_IDLE");
    std::vector<const char*> acts;
    for (const std::string& n : names) acts.push_back(n.c_str());
    for (int i = 0; i < b.lib_count; ++i) b.libs[i].want(acts.data(), static_cast<int>(acts.size()), kAheadSpare);
}

// v1.1.0 What a survivor may have to show whatever is in hand, by what brings it about.
namespace {
enum : uint16_t { kAlways = 1, kWeak = 2, kMateWeak = 4, kMateDown = 8, kHang = 16, kSmoker = 32, kHunter = 64, kJockey = 128, kCharger = 256, kTank = 512, kShoves = 1024 };
struct Topic {
    uint16_t topic;
    const char* acts[8];
};
const Topic kTopics[] = {
    {kAlways, {"ACT_TERROR_FLINCH*", "ACT_TERROR_FIDGET*", "ACT_CLIMB_*", "ACT_TERROR_IDLE_LADDER", "ACT_TERROR_FALL*", "ACT_TERROR_JUMP_LANDING*", "ACT_MELEE_Shove_*"}},
    {kWeak, {"ACT_TERROR_HEAL_SELF", "ACT_TERROR_CROUCH_HEAL_SELF", "ACT_IDLE_INCAP_*", "ACT_DIE_INCAP"}},
    {kMateWeak, {"ACT_TERROR_HEAL_FRIEND", "ACT_TERROR_CROUCH_HEAL_FRIEND"}},
    {kMateDown, {"ACT_TERROR_HEAL_INCAPACITATED", "ACT_TERROR_CROUCH_HEAL_INCAPACITATED"}},
    {kHang, {"ACT_TERROR_LEDGE_*"}},
    {kSmoker, {"ACT_TERROR_DRAGGING_FROM_TONGUE", "ACT_TERROR_CHOKING_TONGUE_GROUND", "ACT_TERROR_STANDING_CHOKE_FROM_TONGUE"}},
    {kHunter, {"ACT_IDLE_POUNCED", "ACT_TERROR_POUNCED_TO_STAND"}},
    {kJockey, {"ACT_TERROR_JOCKEY_RIDDEN"}},
    {kCharger, {"ACT_TERROR_CARRIED", "ACT_TERROR_CHARGER_POUND*", "ACT_TERROR_CHARGERHIT_LAND_SLOW", "ACT_TERROR_HIT_BY_CHARGER", "ACT_TERROR_IDLE_FALL_FROM_CHARGERHIT", "ACT_TERROR_SLAMMED_*"}},
    {kTank, {"ACT_TERROR_TANKPUNCH_LAND", "ACT_TERROR_HIT_BY_TANKPUNCH", "ACT_TERROR_IDLE_FALL_FROM_TANKPUNCH", "ACT_TERROR_TANKROCK_TO_STAND"}},
    {kShoves, {"ACT_TERROR_SHOVED_*"}},
};
}  // namespace

void SurvivorBots::ask_topic(Bot& b, uint16_t topics) {
    for (const Topic& t : kTopics) {
        if (!(topics & t.topic) || (b.foreseen & t.topic)) continue;
        int n = 0;
        while (n < 8 && t.acts[n]) ++n;
        for (int l = 0; l < b.lib_count; ++l) b.libs[l].want(t.acts, n, kAheadSpare);
        b.foreseen |= t.topic;
        return;
    }
}

void SurvivorBots::read_ahead() {
    for (Bot& b : bots_)
        if (b.ok && b.shown) {
            read_ahead(b, gun(b).kind, gun(b).state.dual);
            for (int s : {items::kPrimary, items::kSecondary}) read_ahead(b, b.inv.slot(s).kind, b.inv.slot(s).state.dual);
            ask_topic(b, kAlways);
        }
}

// v1.1.0 (user's log: 864 animations read in the middle of a frame, 3.5 s of them in 25 minutes) What does not depend on
// the thing in hand, by what brings it about: flinches, fidgets, ladders and falls at once, the rest when it is near. One
// topic of one body a frame, so that the asking costs nothing one could see.
void SurvivorBots::foresee(const Context& c) {
    if (clock_ >= foresee_at_) {
        foresee_at_ = clock_ + 0.25f;
        soon_ = kAlways;
        for (Bot& b : bots_)  // the other weapon too, for when it is drawn
            if (b.ok && b.shown)
                for (int s : {items::kPrimary, items::kSecondary}) read_ahead(b, b.inv.slot(s).kind, b.inv.slot(s).state.dual);
        bool did = false;
        for (Bot& b : bots_) {
            if (!b.ok || !b.shown) continue;
            for (int s = 0; s < items::kSlots && !did; ++s) did = learn(b.inv.slot(s).kind, b.inv.slot(s).state.dual);
            if (did || b.mind.act != Act::Fetch || b.fetch < 0 || !c.pickups) continue;
            const items::Kind* const k = c.pickups->kind(b.fetch);
            did = learn(k, k && b.inv.slot(k->slot).kind == k);  // a second pistol beside the first
        }
        for (int i = 0; c.crowd && i < c.crowd->count(); ++i) {
            const infected::Agent& a = c.crowd->agent(i);
            if (a.cls == special::Class::None || !infected::alive(&a)) continue;
            switch (a.cls) {
                case special::Class::Smoker: soon_ |= kSmoker; break;
                case special::Class::Boomer: soon_ |= kShoves; break;
                case special::Class::Hunter: soon_ |= kHunter | kShoves; break;
                case special::Class::Jockey: soon_ |= kJockey; break;
                case special::Class::Charger: soon_ |= kCharger | kShoves; break;
                case special::Class::Tank: soon_ |= kTank | kShoves; break;
                default: break;
            }
        }
        // [Ours] below [Bin] the 40 points under which a survivor limps.
        for (int s = -1; s < count_; ++s) {
            const player::Player& p = s < 0 ? *c.human : bots_[s].p;
            if (p.life == player::Life::Alive && player::total_health(p) < 40.f) soon_ |= kMateWeak;
            if (p.life == player::Life::Incapacitated) soon_ |= kMateDown;
        }
    }
    for (Bot& b : bots_) {
        if (!b.ok || !b.shown) continue;
        uint16_t want = soon_;
        if (b.p.life == player::Life::Incapacitated || player::total_health(b.p) < 40.f) want |= kWeak;
        if (b.p.hang.on) want |= kHang;
        want &= static_cast<uint16_t>(~b.foreseen);
        if (!want) continue;
        ask_topic(b, want);
        return;
    }
}

bool SurvivorBots::load_body(Bot& b, const char* model) {
    b.merge_gun = -1;  // v0.54.3: a new body, a new bone-merge map
    b.ahead_n = 0;
    b.foreseen = 0;
    if (!b.model.load(data_dir_, model, filter_, "characters", true)) {  // the face is cut from the mesh first
        LOGI("bots: no characters/%s.vchr (convert the survivors): left out", model);
        return false;
    }
    const vchrfmt::VanmView* libs[anim::kMaxRigLibs];
    for (uint32_t k = 0; k < b.model.view.header->anim_libs.count && b.lib_count < anim::kMaxRigLibs; ++k) {
        render::AnimLibrary& l = b.libs[b.lib_count];
        if (!l.load(data_dir_, b.model.view.str(b.model.view.anim_libs[k]))) continue;
        libs[b.lib_count] = &l.view;
        ++b.lib_count;
    }
    if (b.model.view.header->bones.count > render::kMaxSkinBones || !b.rig.init(b.model.view, libs, b.lib_count)) {
        LOGI("bots: %s has no usable animations; left out", model);
        b.model.unload();
        for (int k = 0; k < b.lib_count; ++k) b.libs[k].unload();
        b.lib_count = 0;
        return false;
    }
    load_face(b, model);
    b.model.make_shell(1.f);  // v1.0.6
    b.model.drop_mesh();
    return true;
}

// v0.63.0 the face (chrconv's faces/<model>.vface): without one the survivor speaks with a still
// face, as before.
void SurvivorBots::load_face(Bot& b, const char* model) {
    drop_face(b);
    char path[192];
    snprintf(path, sizeof path, "%s/faces/%s.vface", data_dir_, model);
    if (!plat::read_file(path, &b.face_file)) {
        LOGI("bots: no faces/%s.vface: a still face", model);
        return;
    }
    const uint32_t nv = b.model.view.header->vertices.count;
    std::vector<uint8_t> flexed(nv, 0);
    if (!b.face_model.open(b.face_file.data, b.face_file.size, nv)) {
        LOGI("bots: faces/%s.vface is not for this model's file (convert the survivors again): a still face", model);
        b.face_file.release();
        return;
    }
    for (uint32_t k = 0; k < b.face_model.h->deltas.count; ++k) flexed[b.face_model.deltas[k].vertex] = 1;
    b.model.make_face(flexed.data());
    b.face.rng = static_cast<uint32_t>(plat::now_us()) | 1u;
    b.face.attach(face_scenes_, &b.face_model);
    LOGI("bots: %s's face: %u flexes, %u vertices", model, b.face_model.h->flexes.count, static_cast<unsigned>(b.model.face.from.size()));
}

void SurvivorBots::drop_face(Bot& b) {
    b.face.detach();
    b.face_model.close();
    b.face_file.release();
    b.gesture_name.clear();
}

void SurvivorBots::act_scene(int i, const face::Scene& scene, int actor, float at) {
    settle();
    Bot& b = bots_[i < 0 ? kSelf : i];
    if (i < kMax && b.ok && b.face.ok()) {
        // v1.1.0 its gestures are read while the first words are said.
        std::vector<const char*> g;
        for (const face::Event& e : scene.events)
            if (e.kind == vfacefmt::EV_GESTURE && e.actor == actor) g.push_back(e.name.c_str());
        for (int l = 0; l < b.lib_count && !g.empty(); ++l) b.libs[l].want_labels(g.data(), static_cast<int>(g.size()), kAheadSpare);
        b.face.play(scene, actor, at);
    }
}

void SurvivorBots::stop_scene(int i) {
    settle();
    if (i < kMax) bots_[i < 0 ? kSelf : i].face.stop();
}

void SurvivorBots::update_faces(float dt) {
    settle();
    for (Bot& b : bots_) {
        if (!b.ok || !b.face.ok()) continue;
        // [Ours] the dead do not blink.
        if (b.p.life == player::Life::Dead && !b.face.playing() && !b.face.moved()) continue;
        b.face.update(dt);
        float cycle = 0, weight = 0;
        const std::string* g = b.face.gesture(&cycle, &weight);
        if (g && *g != b.gesture_name) {
            b.gesture_name = *g;
            b.gesture_seq = anim::find_sequence(b.rig, g->c_str());
        }
        b.anim.set_scene_gesture(g ? b.gesture_seq : anim::SeqRef(), cycle, weight);
    }
}

bool SurvivorBots::load_self(const char* model) {
    settle();
    Bot& b = bots_[kSelf];
    self_shown_ = false;
    if (b.ok) b.face.stop();
    if (b.ok && strcmp(b.model.name, model) == 0) return true;
    drop_face(b);
    if (b.model.ok) b.model.unload();
    for (int k = 0; k < b.lib_count; ++k) b.libs[k].unload();
    b.lib_count = 0;
    b.ok = false;
    b.act[0] = 0;
    if (!load_body(b, model)) return false;
    b.anim.reset(&b.rig);
    b.ok = true;
    LOGI("bots: the player's own survivor %s loaded (third person)", model);
    return true;
}

void SurvivorBots::pose_self(const player::Player& p, const items::Inventory& inv, const Hold& hold, float dt) {
    settle();
    Bot& b = bots_[kSelf];
    if (!b.ok) return;
    b.p = p;
    b.inv = inv;
    b.aim_yaw = p.yaw;
    b.aim_pitch = p.pitch;
    b.held_as = hold;
    animate(kSelf, dt, nullptr);
    self_shown_ = true;
}

float SurvivorBots::act_length(const char* act) {
    for (int i = kSelf; i >= 0; --i) {
        Bot& b = bots_[i];
        if (!b.ok) continue;
        uint32_t r = 1;
        const anim::SeqRef s = anim::select_weighted(b.rig, act, &r);
        if (s.valid()) return seq_time(b, s);
    }
    return 0;
}

void SurvivorBots::hold_of(const player::Player& p, const demo::InfectedCrowd::PinInfo* by, Hold* h) {
    using P = held::Pin;
    *h = Hold();
    if (p.life == player::Life::Dead || p.hang.on) return;
    const bool down = p.life == player::Life::Incapacitated;
    const P pin = by ? by->pin : P::None;
    const char* a = "";
    switch (pin) {
        case P::Pounce: a = "ACT_IDLE_POUNCED"; break;
        case P::Tongue: a = !p.mv.on_ground ? "ACT_TERROR_HANGING_FROM_TONGUE" : by->speed > 0 ? "ACT_TERROR_DRAGGING_FROM_TONGUE" : "ACT_TERROR_CHOKING_TONGUE_GROUND"; break;
        case P::Choke: a = !p.mv.on_ground ? "ACT_TERROR_HANGING_FROM_TONGUE" : "ACT_TERROR_STANDING_CHOKE_FROM_TONGUE"; break;
        case P::Ride: a = "ACT_TERROR_JOCKEY_RIDDEN"; break;
        case P::Carry: a = "ACT_TERROR_CARRIED"; break;
        case P::Pound: a = held::pounded_clip(by->pound, down); break;
        default:
            if (p.flung || (p.getup > 0 && !down)) a = held::clip(p.rise, p.flung, p.rise_t);
            break;
    }
    snprintf(h->act, sizeof h->act, "%s", a);
    // [Bin] client.dll 0x10280d40, 0x10280a00: face to face with what holds it, and in step with it.
    if (pin == P::Pounce || pin == P::Ride || pin == P::Carry || pin == P::Pound) h->faces = true, h->yaw = by->yaw;
    else if (a[0] && p.body_held) h->faces = true, h->yaw = p.body_yaw;
    if (pin == P::Ride || pin == P::Carry || pin == P::Pound) h->cycle = by->cycle;
}

void SurvivorBots::let_go(player::Player& p, const demo::InfectedCrowd::PinInfo* by) {
    held::Pin was = held::Pin::None;
    if (!player::note_hold(p, by ? by->pin : held::Pin::None, &was) || p.life != player::Life::Alive || p.hang.on) return;
    if (was != held::Pin::Pounce && was != held::Pin::Pound) return;
    const held::Rise how = was == held::Pin::Pounce ? held::Rise::FromPounce : held::Rise::FromPound;
    player::lie(p, how, act_length(held::clip(how, false, 0)));
}

player::Result SurvivorBots::take_knock(player::Player& p, const demo::InfectedCrowd::Knock& k, const coll::World& w) {
    using K = demo::InfectedCrowd::Knock;
    if (p.life == player::Life::Alive && !p.hang.on) {
        if (k.kind == K::Thrown) {
            player::hurl(p, k.dir, k.force, held::Rise::ChargerThrown, act_length("ACT_TERROR_CHARGERHIT_LAND_SLOW"), w);
        } else if (k.kind == K::Rock) {  // v1.0.6
            player::lie(p, held::Rise::HitByRock, act_length(held::clip(held::Rise::HitByRock, false, 0)));
        } else {
            const held::Rise how = k.wall ? held::Rise::SlammedWall : held::Rise::SlammedGround;
            player::lie(p, how, act_length(held::clip(how, false, 0)));
            p.body_yaw = k.carried ? k.yaw : p.yaw;
            p.body_held = true;
        }
    }
    dmg::Info d;
    d.amount = k.damage;
    d.type = k.type;
    d.attacker = dmg::Attacker::Infected;
    d.has_from = true;
    memcpy(d.from, k.from, sizeof d.from);
    d.by = dmg::By::infected(k.uid);
    return player::take_damage(p, d);
}

bool SurvivorBots::stumble(int i, player::Player& p, const items::Kind* in_hand, const float* push, float dt, float vel[2], Hold* h) {
    Bot& b = bots_[i];
    vel[0] = vel[1] = 0;
    if (!push || !b.ok) {
        b.stumbles = anim::SeqRef();
        return false;
    }
    constexpr float kRad = 3.14159265f / 180.f;
    if (!b.stumbles.valid()) {
        const char* way = held::stumble_clip(atan2f(push[1], push[0]) / kRad, p.yaw);
        snprintf(b.stumble_act, sizeof b.stumble_act, "%s%s", way, in_hand ? in_hand->stumble_set() : "_MELEE");
        b.stumbles = find_act(b, b.stumble_act);
        b.stumble_t = 0;
        p.body_yaw = p.yaw;
    }
    const float len = seq_time(b, b.stumbles);
    if (len > 0 && dt > 0) {
        float from[3], to[3];
        anim::root_motion(b.rig, b.stumbles, fminf(b.stumble_t / len, 1.f), from);
        b.stumble_t += dt;
        anim::root_motion(b.rig, b.stumbles, fminf(b.stumble_t / len, 1.f), to);
        const float x = (to[0] - from[0]) / dt, y = (to[1] - from[1]) / dt, c = cosf(p.body_yaw * kRad), s = sinf(p.body_yaw * kRad);
        vel[0] = c * x - s * y;
        vel[1] = s * x + c * y;
    }
    *h = Hold();
    snprintf(h->act, sizeof h->act, "%s", b.stumble_act);
    h->faces = true;
    h->yaw = p.body_yaw;
    h->armed = true;
    return true;
}

void SurvivorBots::place(Bot& b, const float feet[3], float yaw, const coll::World& w) {
    player::spawn(b.p, feet, yaw, w);
    if (cat_) b.inv.reset(*cat_);  // [Obs] every survivor starts a round with one pistol
    items::Held& g = gun(b);
    if (g.kind && g.state.clip < 0) g.state.clip = weapon::clip_cap(g.state, g.kind->gun);
    b.aim_yaw = yaw;
    b.aim_pitch = 0;
    idle(b, yaw);
}

void SurvivorBots::idle(Bot& b, float yaw) {
    b.reload_left = -1;
    b.spread = 0;
    b.next_shot = b.next_shove = 0;
    b.strike_at = b.sawed = 0;  // v1.0.6
    b.swing.on = false;
    b.target = -1;
    forget(b, yaw);  // v0.65.0
    b.help_who = -2;
    b.help_for = 0;
    b.fetch = -1;
    b.fetch_for = 0;
    b.heal_left = -1;
    b.heal_who = -2;
    b.moving = false;
    b.legs.reset();
    b.legs_was = sbot::Legs::StayClose;
    b.seen_mate_at = clock_;
    b.station = -1;
    b.station_next = 0;
    b.unseen_far_for = 0;
    b.was = b.p.life;
    b.act[0] = 0;
    b.held_as = Hold();
    b.forget_net();  // v1.0.4
}

void SurvivorBots::forget(Bot& b, float yaw) {
    b.mind = Mind();
    b.mind.head.set(yaw, 0.f);
    b.order = Order();
    b.think_in = -1;
    b.step = 0;
    b.leaving = 0;
    b.calm_from = b.room_next = b.door_next = 0;
    b.room_walk = b.room_turn = false;
    b.behind = b.last_area = b.closing = -1;
    b.look_next = b.mate_look = b.stare_next = 0;
    b.stare_who = sbot::kNobody;
    b.backing = false;
    b.mates_seen = 0;
    b.riding = false;
    b.burnt_at = -1000.f;
    b.feet.stop();
    b.feet.put(b.p.mv.pos);
    b.trigger_until = 0;
    b.trigger_down = b.trigger_flip = b.press_spent = false;
    b.burst_left = 0;
    b.shells = 0;
    b.body.face(yaw);
    b.air_for = 0;
    b.fidget_at = 0;
}

net::BodyAction SurvivorBots::action(int i) const {
    if (i < 0 || i >= count_ || !bots_[i].ok) return net::BodyAction::None;
    const Bot& b = bots_[i];
    if (b.control != Control::Brain) return b.has_net ? b.net.action : net::BodyAction::None;
    if (b.help_who != -2 && b.help_for > 0) return net::BodyAction::Revive;
    if (b.heal_left >= 0) return b.heal_who == -3 ? net::BodyAction::HealSelf : net::BodyAction::HealFriend;
    if (b.mind.act == Act::Press && b.button_held) return net::BodyAction::PressButton;  // v1.1.0
    return b.p.sawing ? net::BodyAction::Saw : net::BodyAction::None;
}

const char* SurvivorBots::action_activity(net::BodyAction a) {  // [Data] anim_*.mdl
    switch (a) {
        case net::BodyAction::HealSelf: return "ACT_TERROR_HEAL_SELF";
        case net::BodyAction::HealFriend:
        case net::BodyAction::PressButton: return "ACT_TERROR_HEAL_FRIEND";  // v0.66.0 [Bin] 0x102fc350: the same motion
        case net::BodyAction::Revive: return "ACT_TERROR_HEAL_INCAPACITATED";
        case net::BodyAction::PourGas: return "ACT_TERROR_USE_GAS_CAN";
        case net::BodyAction::PlaceCola: return "ACT_TERROR_USE_COLA";
        case net::BodyAction::MountedGun: return "ACT_IDLE_MINIGUN";
        default: return "";
    }
}

bool SurvivorBots::laser_from(int i, float pos[3], float fwd[3]) const {
    settle();
    if (i < -1 || i >= count_) return false;
    const Bot& b = bots_[i < 0 ? kSelf : i];
    if (!b.ok || !b.laser_ok || b.hide_gun || (i < 0 ? !self_shown_ : !b.shown)) return false;
    for (int k = 0; k < 3; ++k) {
        pos[k] = b.laser_m[k * 4 + 3];
        fwd[k] = b.laser_m[k * 4];
    }
    return true;
}

bool SurvivorBots::gun_point(int i, GunPoint which, float pos[3], float axis[3][3]) const {
    settle();
    if (i < -1 || i >= count_) return false;
    const Bot& b = bots_[i < 0 ? kSelf : i];
    const int w = static_cast<int>(which);
    if (!b.ok || !b.point_ok[w] || b.hide_gun || (i < 0 ? !self_shown_ : !b.shown)) return false;
    for (int k = 0; k < 3; ++k) {
        pos[k] = b.point_m[w][k * 4 + 3];
        for (int a = 0; a < 3; ++a) axis[a][k] = b.point_m[w][k * 4 + a];
    }
    return true;
}

bool SurvivorBots::back_of(int i, const float feet[3], float pos[3]) const {
    settle();
    if (i < -1 || i >= count_) return false;
    const Bot& b = bots_[i < 0 ? kSelf : i];
    if (!b.ok || !b.back_ok || (i < 0 ? !self_shown_ : !b.shown)) return false;
    for (int k = 0; k < 3; ++k) pos[k] = feet[k] + b.back[k];
    return true;
}

items::Held& SurvivorBots::gun(Bot& b) {
    if (b.control != Control::Brain && b.net_held.kind) return b.net_held;  // v0.61.0
    if (&b == &bots_[kSelf]) {  // v0.65.0 the player's own body: what the player holds
        items::Held& h = b.inv.slot(b.inv.active());
        if (h.kind) return h;
    }
    items::Held& p = b.inv.slot(items::kPrimary);
    items::Held& s = b.inv.slot(items::kSecondary);
    // v0.65.0 the bot may prefer its pistol (sbot::best_gun).
    if (p.kind && p.kind->gun_like() && (p.state.clip != 0 || p.state.reserve != 0) && !(b.mind.pistol && s.kind)) return p;
    return s;
}

void SurvivorBots::play_shot(int i) {
    if (i < 0 || i >= count_ || !bots_[i].ok) return;
    settle();
    Bot& b = bots_[i];
    const items::Held& g = gun(b);
    if (!g.kind || b.p.life == player::Life::Dead) return;
    team_[i + 1].combat.fired_at = clock_;  // v0.65.0
    ++motion_.gestures;  // v0.62.7
    ++b.fired;
    b.anim.play_gesture(find_act(b, fire_act(b, g)));
}

anim::SeqRef SurvivorBots::find_act(Bot& b, const char* act) { return anim::select_weighted(b.rig, act, &b.rng); }

// v0.65.0 a pair of pistols fires them in turn.
const char* SurvivorBots::fire_act(Bot& b, const items::Held& g) {
    if (g.kind->cls == "weapon_chainsaw") return "ACT_SHOOT_CHAINSAW";
    if (!g.kind->swings.empty()) {  // v1.0.6 its swings in turn, from the first again after [Bin] melee_combo_reset_time 1.2 s
        b.combo = clock_ - b.swung_at <= 1.2f ? b.combo + 1 : 0;
        b.swung_at = clock_;
        const items::Kind::Swing& s = g.kind->swings[b.combo % g.kind->swings.size()];
        return (hypotf(b.p.mv.vel[0], b.p.mv.vel[1]) < 0.5f && !s.body_still.empty() ? s.body_still : s.body).c_str();
    }
    b.left_gun = g.state.dual && !b.left_gun;
    return g.kind->fire_act(g.state.dual, b.left_gun);
}

bool SurvivorBots::learn(const items::Kind* k, bool dual) {
    if (!k || k->world.empty() || !data_dir_) return false;
    dual = dual && !k->view_dual.empty();
    bool gun = gun_count_ == kMaxGuns, length = k->gun.clip_size <= 0 || reload_count_ == kMaxGuns;
    for (int g = 0; g < gun_count_; ++g) gun = gun || k->world == guns_[g].name;
    for (int n = 0; n < reload_count_; ++n) length = length || (reloads_[n].kind == k && reloads_[n].dual == dual);
    if (gun && length) return false;
    const std::string dir = data_dir_, body = dir + "/pickups/" + k->world + ".vchr", moves = dir + "/weapons/" + (dual ? k->view_dual : k->view) + ".vanm";
    if ((!gun && plat::ask_file_ahead(body.c_str())) || (!length && plat::ask_file_ahead(moves.c_str()))) return true;
    const auto ready = [](bool had, const std::string& path) { return had || plat::file_ahead(path.c_str()) == plat::Ahead::There; };
    if (!ready(gun, body) || !ready(length, moves)) return false;
    if (!gun) gun_model(k);
    if (!length) reload_len(k, dual);
    return true;
}

// v0.65.0 how long a reload takes: [SDK] the first-person model's sequence, a bot's as the player's
// (0.45 waited for the body's gesture, which goes on for up to twice as long). Read once for each
// kind of gun, when a bot first holds it.
const SurvivorBots::ReloadLen* SurvivorBots::reload_len(const items::Kind* k, bool dual) {
    if (!k || k->gun.clip_size <= 0) return nullptr;
    dual = dual && !k->view_dual.empty();
    for (int n = 0; n < reload_count_; ++n)
        if (reloads_[n].kind == k && reloads_[n].dual == dual) return &reloads_[n];
    if (reload_count_ == kMaxGuns) return nullptr;
    ReloadLen& r = reloads_[reload_count_++];
    r = ReloadLen();
    r.kind = k;
    r.dual = dual;
    render::AnimLibrary lib;
    if (!lib.load(data_dir_, (dual ? k->view_dual : k->view).c_str(), "weapons")) return &r;
    const vchrfmt::VanmView& v = lib.view;
    // [Data] a view model whose activities carry its own name (ACT_VM_RELOAD_SNIPER).
    char fam[32] = "";
    bool plain = false;
    for (uint32_t s = 0; s < v.header->sequences.count; ++s) {
        const char* a = v.str(v.sequences[s].activity);
        if (strcmp(a, "ACT_VM_IDLE") == 0) plain = true;
        if (!fam[0] && strncmp(a, "ACT_VM_IDLE_", 12) == 0 && !strstr(a, "_LAYER")) snprintf(fam, sizeof fam, "%s", a + 11);
    }
    if (plain) fam[0] = 0;
    auto length = [&](const char* act) {
        char want[64];
        snprintf(want, sizeof want, "%s%s", act, fam);
        for (uint32_t s = 0; s < v.header->sequences.count; ++s) {
            const vchrfmt::VanmSequence& q = v.sequences[s];
            if (strcmp(v.str(q.activity), want) != 0) continue;
            const vchrfmt::VanmAnim& an = v.anims[v.grid(q)[0]];
            return an.fps > 0 && an.frames > 1 ? static_cast<float>(an.frames - 1) / an.fps : 0.f;
        }
        return 0.f;
    };
    r.whole = length("ACT_VM_RELOAD");
    r.empty = length("ACT_VM_RELOAD_EMPTY");
    r.end = length("ACT_VM_RELOAD_END");
    lib.unload();
    LOGI("bots: %s%s reloads in %.2f s (empty %.2f, end %.2f)", k->cls.c_str(), dual ? " (two)" : "", r.whole, r.empty, r.end);
    return &r;
}

float SurvivorBots::seq_time(Bot& b, const anim::SeqRef s) {
    if (!s.valid()) return 0;
    const float rate = anim::cycle_rate(*b.rig.lib[s.lib], s.seq, b.anim.params(s.lib));
    return rate > 0 ? 1.f / rate : 0;
}

constexpr uint32_t kInTheWay = 0x40000000u;  // v0.65.0 the head's subject: what it ran into, by its model
constexpr float kThink = 0.1f;       // [Bin] nb_update_frequency
constexpr float kWalkSpeed = 85.f;   // [Bin] a constant in CTerrorPlayer's walking speed

// ---- v0.66.3 the way over the nav mesh (game/bot_path, game/bot_feet; docs/SPEC_survivor_bots.md section 12) ----

// What stands in a way, what a way costs, and what of that is the map's own.
// v1.0.6 bot i as the map's entities know it (who opened a door); -1 the four of The Passing, who are nobody there.
static int entity_of(int i, const SurvivorBots::Context& c) { return c.stationed ? -1 : ent::mate_entity(i); }

void SurvivorBots::ways_of_the_map(const Context& c) {
    way_world_.solid = c.world;
    way_world_.nav = c.nav;
    const ent::System* ents = c.ents;
    if (ents) {
        way_world_.thing = [ents](int model) {
            bpath::Thing t;
            ents->way_thing(model, &t);
            return t;
        };
    } else {
        way_world_.thing = nullptr;
    }
    way_cost_.nav = c.nav;
    way_cost_.light = c.area_light;
    way_cost_.seen = nullptr;
    way_cost_.burns = nullptr;
    way_cost_.water = nullptr;
    if (!c.nav || !c.nav->ok()) return;
    if (c.areas) way_cost_.seen = [this](int a) { return (now_->areas->seen_by(a) & humans_) != 0; };
    bool fire = c.crowd && !c.stationed && c.crowd->acid_count() > 0;
    for (int k = 0; k < c.fire_count; ++k) fire = fire || c.fires[k].active();
    if (fire) {
        way_cost_.burns = [this](int a) { return burns(a); };
        for (int a = 0; a < 3; ++a) fire_lo_[a] = 1e30f, fire_hi_[a] = -1e30f;
        auto round = [&](const fire::Inferno& f) {
            float lo[3], hi[3];
            if (!f.box(lo, hi)) return;
            for (int a = 0; a < 3; ++a) fire_lo_[a] = fminf(fire_lo_[a], lo[a]), fire_hi_[a] = fmaxf(fire_hi_[a], hi[a]);
        };
        for (int k = 0; k < c.fire_count; ++k)
            if (c.fires[k].active()) round(c.fires[k]);
        uint32_t id;
        for (int k = 0; c.crowd && !c.stationed && k < c.crowd->acid_count(); ++k) round(c.crowd->acid(k, &id));
    }
    if (!wet_known_) {  // [Bin] a nav area's water depth, up to 255 ([Ours] measured at its middle)
        wet_known_ = true;
        taste_.assign(static_cast<size_t>(count_), std::vector<float>(c.nav->area_count()));
        for (int i = 0; i < count_; ++i)
            for (uint32_t a = 0; a < c.nav->area_count(); ++a)
                taste_[static_cast<size_t>(i)][a] = bpath::Cost::taste_of(i + 2, c.nav->area(static_cast<int>(a)).nav_id);
        wet_.clear();
        if (c.world->has_water()) {
            wet_.assign(c.nav->area_count(), 0);
            const float zero[3] = {0, 0, 0};
            for (uint32_t a = 0; a < c.nav->area_count(); ++a) {
                float at[3];
                c.nav->middle(static_cast<int>(a), at);
                at[2] += 1.f;
                const float up[3] = {at[0], at[1], at[2] + 96.f};
                coll::Trace t;
                c.world->trace(at, at, zero, zero, vmapfmt::CONTENTS_WATER, &t);
                if (!t.start_solid) continue;
                c.world->trace(up, at, zero, zero, vmapfmt::CONTENTS_WATER, &t);
                wet_[a] = static_cast<uint8_t>(t.start_solid ? 97.f : t.end[2] - at[2] + 1.f);
            }
        }
    }
    if (!wet_.empty()) way_cost_.water = [this](int a) { return static_cast<size_t>(a) < wet_.size() ? static_cast<float>(wet_[static_cast<size_t>(a)]) : 0.f; };
}

// Fire or the Spitter's acid lies in this nav area ([Bin] both mark the areas they reach).
bool SurvivorBots::burns(int area) const {
    const Context& c = *now_;
    const vnavfmt::VnavArea& r = c.nav->area(area);
    const float mn[3] = {r.x0, r.y0, fminf(fminf(r.z_nw, r.z_ne), fminf(r.z_sw, r.z_se))};
    const float mx[3] = {r.x1, r.y1, fmaxf(fmaxf(r.z_nw, r.z_ne), fmaxf(r.z_sw, r.z_se)) + 32.f};
    for (int a = 0; a < 3; ++a)
        if (mn[a] > fire_hi_[a] || mx[a] < fire_lo_[a]) return false;
    for (int k = 0; k < c.fire_count; ++k)
        if (c.fires[k].active() && c.fires[k].touches(mn, mx)) return true;
    if (c.crowd && !c.stationed)
        for (int k = 0; k < c.crowd->acid_count(); ++k) {
            uint32_t id;
            if (c.crowd->acid(k, &id).touches(mn, mx)) return true;
        }
    return false;
}

// One thought of its legs: the way renewed, the next step along it, the keys until the next thought.
void SurvivorBots::walk_thought(int i, const Context& c, float dt) {
    Bot& b = bots_[i];
    const Survivor& me = team_[i + 1];
    const bpath::Walker& w = b.feet.walker;
    // [Bin] 0x103a3930: burnt within the last 10 s, it stands before what burns one step ahead of it.
    bool edge = false;
    if (way_cost_.burns && clock_ - b.burnt_at < 10.f && me.area >= 0 && w.has_route()) {
        const bpath::Segment& g = w.route.seg[static_cast<size_t>(w.goal)];
        edge = g.area >= 0 && dist2(g.pos, b.p.mv.pos) < 120.f && !burns(me.area) && burns(g.area);
    }
    const bpath::Errand none;
    const int was = b.feet.planned();
    b.feet.think(way_world_, way_shape_, cost_of(i), b.order.busy ? none : b.order.way, me.area, edge, b.p.yaw, dt, &b.rng, &b.p.mv);
    ways_.ways += b.feet.planned() - was;
    if (b.feet.want.stuck) put_on(i, c);
    if (!c.ents) return;
    // v0.52 [Bin] a closed door in the way (CBotDoorEnumerator, "Look at door to open it"): the hull swept toward
    // the next point, within the player's use reach ([Ours] 96, as ent::System's kUseRadius), hits a door's
    // brush; the bot opens it.
    const float* feet = b.p.mv.pos;
    if (b.feet.going() && w.has_route() && !b.feet.climbing()) {
        const float* q = w.route.seg[static_cast<size_t>(w.goal)].pos;
        const float dx = q[0] - feet[0], dy = q[1] - feet[1], d = hypotf(dx, dy);
        if (d > 1.f) {
            const float reach = d < 96.f ? 1.f : 96.f / d;  // of the way there
            const float lo[3] = {-16.f, -16.f, 0.f}, hi[3] = {16.f, 16.f, 71.f - b.p.mp.step_height};
            const float a0[3] = {feet[0], feet[1], feet[2] + b.p.mp.step_height};
            const float a1[3] = {feet[0] + dx * reach, feet[1] + dy * reach, a0[2]};
            coll::Trace tr;
            c.world->trace(a0, a1, lo, hi, vmapfmt::MASK_PLAYERSOLID, &tr);
            if (tr.fraction < 1.f && tr.model >= 0) c.ents->bot_open_door(tr.model, feet, entity_of(i, c));
        }
    }
    look_ahead(b, c);
}

// [Bin] what each of its actions does when its legs are stuck; ResolveStuckSituation (0x1038cdb0).
void SurvivorBots::put_on(int i, const Context& c) {
    Bot& b = bots_[i];
    if (b.order.stuck == Order::GiveUp) {
        if (b.mind.act == Act::Fetch) give_up_on(b, b.fetch);
        finish(i, "Giving up because I'm stuck");
        b.closing = -1;
        return;
    }
    if (b.order.stuck != Order::PutOn || !able_to_act(i) || clock_ - team_[i + 1].combat.hurt_at < 1.f || c.survival || c.escaping) return;
    bpath::Mate mate[kMax + 1];
    int n = 0;
    for (int s = 0; s <= count_; ++s) {
        const Survivor& t = team_[s];
        if (s == i + 1 || !t.here) continue;
        memcpy(mate[n].feet, t.feet, sizeof mate[n].feet);
        mate[n].yaw = atan2f(t.fwd[1], t.fwd[0]) / kDeg;
        mate[n++].hanging = t.hanging;
    }
    float to[3];
    bool along = false;
    const float* at = b.p.mv.pos;
    if (!bpath::unstick(way_world_, way_shape_, b.feet.walker, at, mate, n, &b.rng, to, &along)) return;
    // v0.67.0 and what stood in the way, at the knee.
    char what[112] = "nothing";
    {
        const float* dir = b.feet.want.dir;
        const float hmax[3] = {b.p.mp.hull_maxs[0], b.p.mp.hull_maxs[1], move::hull_height(b.p.mv, b.p.mp) - b.p.mp.step_height};
        const float from[3] = {at[0], at[1], at[2] + b.p.mp.step_height}, ahead[3] = {at[0] + dir[0] * 16.f, at[1] + dir[1] * 16.f, from[2]};
        coll::Trace tr;
        c.world->trace(from, ahead, b.p.mp.hull_mins, hmax, b.p.mp.mask, &tr);
        if (tr.fraction < 1.f || tr.start_solid) {
            const int e = c.ents && tr.model >= 0 ? c.ents->model_entity(tr.model) : -1;
            float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
            if (tr.brush >= 0) c.world->brush_bounds(static_cast<uint32_t>(tr.brush), lo, hi);
            snprintf(what, sizeof what, "%s %d, (%.0f %.0f %.0f) to (%.0f %.0f %.0f)", e >= 0 ? c.ents->value(e, "classname").c_str() : "the map",
                     e, lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
        }
    }
    LOGI("bots: %s is stuck at (%.0f %.0f %.0f): put on to (%.0f %.0f %.0f), %s; in the way: %s", b.name, at[0], at[1], at[2], to[0], to[1], to[2],
         along ? "further on" : "behind a teammate", what);
    move::spawn(b.p.mv, to, *c.world, b.p.mp);
    b.feet.put(b.p.mv.pos);
    ++ways_.put_on;
}

// [Bin] 0x103a3930: what lies 50 ahead of its middle, the way it is going, is looked at and shoved if a blow breaks it.
void SurvivorBots::look_ahead(Bot& b, const Context& c) {
    const float* d = b.feet.walker.heading();
    if (b.reply != Reply::None || (d[0] == 0 && d[1] == 0)) return;
    const float* feet = b.p.mv.pos;
    const float lo[3] = {-1.f, -1.f, -1.f}, hi[3] = {1.f, 1.f, 1.f};
    const float a[3] = {feet[0], feet[1], feet[2] + 35.5f}, z[3] = {a[0] + d[0] * 50.f, a[1] + d[1] * 50.f, a[2]};
    coll::Trace tr;
    c.world->trace(a, z, lo, hi, vmapfmt::MASK_PLAYERSOLID, &tr);
    obst::Obstacle o;
    if (tr.fraction >= 1.f || tr.model < 0 || !c.ents->obstacle(tr.model, obst::By::Survivor, &o) || o.is_door() || o.kind != obst::Kind::Smashable) return;
    if (!b.mind.head.look(z, sbot::Head::Critical, 0.5f, clock_, kInTheWay | static_cast<uint32_t>(tr.model))) return;
    b.reply = Reply::Shove;
    b.reply_model = tr.model;
}

// One frame of bot i: what the infected did to it, then ([Bin] nb_update_frequency 0.1) a thought
// ten times a second (app/survivor_minds.cpp), and every frame the body that carries it out: the
// legs, the head, the gun.
void SurvivorBots::think(int i, float dt, const Context& c, std::vector<Event>* ev) {
    phase(kPhaseReact);  // v0.54.2: claws, pins, staggers
    Bot& b = bots_[i];
    Mind& m = b.mind;
    player::Player& p = b.p;
    const bool brain = b.control == Control::Brain;
    p.difficulty = c.difficulty;
    p.witch_always_kills = c.witch_always_kills;  // v0.56.0
    p.bot = brain;  // v0.66.1
    p.keeps_pace = brain && c.gauntlet;
    if (!brain) p.sawing = b.has_net && b.net.action == net::BodyAction::Saw;  // v1.0.6
    // Claw hits from the crowd ([Bin] the same damage as on the player).
    {
        float from[32][3];
        special::Class cls[32];
        // v0.57.1: the stationed team (the L4D1 survivors) is not among the crowd's victims,
        // whose indices are the player's team's.
        uint32_t uids[32];  // v1.0.3
        const int nh = c.crowd && !c.stationed ? c.crowd->take_other_hits(i, from, 32, cls, uids) : 0;
        for (int h = 0; h < nh; ++h) {
            dmg::Info d;
            const bool down = p.life == player::Life::Incapacitated;
            // v0.51: the Tank's punch and the Witch's slashes ([Bin] as on the player).
            if (cls[h] == special::Class::Tank) {
                d.amount = down ? demo::InfectedCrowd::tank_damage_down(static_cast<int>(p.difficulty))  // v1.0.6
                                : demo::InfectedCrowd::tank_damage(static_cast<int>(p.difficulty));
                // v0.51.1 [Bin] a standing survivor is thrown (z_tank_throw_force).
                if (p.life == player::Life::Alive)
                    player::fling(p, from[h], c.crowd->tuning().sp.tank_throw_force, act_length("ACT_TERROR_TANKPUNCH_LAND"), *c.world);
            }
            else if (cls[h] == special::Class::Witch) {
                d.amount = down ? c.crowd->tuning().sp.witch_kill_hit : c.crowd->tuning().sp.witch_damage;
                d.from_witch = true;  // v0.56.0
            }
            else if (cls[h] != special::Class::None) {  // v1.1.0 a player's claws
                d.amount = demo::InfectedCrowd::claw_damage(cls[h]);
            }
            else {
                if (!player::mob_hit_allowed(p)) continue;  // v0.56.0 [Bin] z_throttle_hit_interval
                d.amount = tune::common_claw_damage(p.difficulty, down, c.claw);
                d.common = true;
            }
            d.type = dmg::kSlash | dmg::kClub;
            d.attacker = dmg::Attacker::Infected;
            d.has_from = true;
            memcpy(d.from, from[h], sizeof d.from);
            d.by = dmg::By::infected(uids[h]);
            const player::Result hit = player::take_damage(p, d);
            if (hit.taken > 0 && cls[h] != special::Class::Tank) flinch(i);  // v0.65.0
            if (brain) hurt_by(i, from[h]);  // v0.65.0
        }
        // v0.50: the specials' pins, spit and charges.
        const float sd = c.crowd && !c.stationed ? c.crowd->take_special_damage(i) : 0.f;
        if (sd > 0) {
            dmg::Info d;
            d.amount = sd;
            d.type = dmg::kSlash;
            d.attacker = dmg::Attacker::Infected;
            d.by = c.crowd->damage_by(i);
            if (player::take_damage(p, d).taken > 0) flinch(i);
        }
        float push[3];
        if (c.crowd && !c.stationed && c.crowd->take_run_aside(i, push) && brain && p.life == player::Life::Alive) player::run_aside(p, push);  // v0.66.6
        const float acid = c.crowd && !c.stationed ? c.crowd->take_acid_damage(i) : 0.f;
        if (acid > 0) {
            dmg::Info d;
            d.amount = acid;
            d.type = dmg::kAcid;
            d.attacker = dmg::Attacker::Infected;
            d.by = c.crowd->acid_by(i);
            if (player::take_damage(p, d).taken > 0) flinch(i);
        }
        demo::InfectedCrowd::Knock knock;  // v0.66.1
        if (c.crowd && !c.stationed && c.crowd->take_knock(i, &knock)) take_knock(p, knock, *c.world);
    }
    if (p.life != b.was) {
        Event e;
        e.type = p.life == player::Life::Incapacitated ? Event::Incapacitated : p.life == player::Life::Dead ? Event::Died : Event::Revived;
        e.bot = i;
        e.target = i;
        memcpy(e.pos, p.mv.pos, 12);
        if (p.life != player::Life::Alive) ev->push_back(e);
        if (p.life != player::Life::Alive && brain) finish(i, "it went down");
        b.was = p.life;
    }
    b.runner.ents = c.ents;  // v0.65.0 a pane it runs into gives way
    p.mp.gives_way = c.ents ? &ent::Runner::gives_way : nullptr;
    p.mp.gives_way_to = &b.runner;
    p.mp.usable = c.ents ? &ent::Runner::usable : nullptr;
    player::Input in;
    in.ladders = c.ladders;
    in.ladder_count = c.ladder_count;
    demo::InfectedCrowd::PinInfo held;
    const bool pinned = p.life != player::Life::Dead && c.crowd && !c.stationed && c.crowd->pin_of(i, &held);
    if (pinned && held.pin == infected::Pin::Ride) held.speed = player::ridden_speed(p, held.least);
    let_go(p, pinned ? &held : nullptr);  // v0.66.1
    // v0.65.0 hanging from ledges, and what being down goes by.
    in.standing = standing_;
    in.helped = lifted(i);
    in.pounced = pinned && held.pin == infected::Pin::Pounce;
    in.tongued = pinned && (held.pin == infected::Pin::Tongue || held.pin == infected::Pin::Choke);
    in.climb = climb(i);
    demo::LedgeMap ledge_map{c.ents, c.world, c.nav};
    ledge::Env ledges;
    if (c.ents && !c.stationed) {
        // v0.67.0 [Bin] whoever helps a friend up catches hold as well; the help ends with it.
        ledges = ledge_map.env(p, b.character, standing_, !pinned || in.tongued || held.pin == infected::Pin::Ride);
        in.ledges = &ledges;
    }
    // Whatever takes its body from it ends what it was doing.
    auto interrupted = [&](const char* why) {
        if (!brain) return;
        if (m.act != Act::None) finish(i, why);
        b.order = Order();
        b.trigger_down = false;
        b.reload_left = -1;
        b.shells = 0;
        b.feet.stop();
        b.backing = false;
    };
    // v0.65.0 what the step did with an edge.
    auto ledge_step = [&]() {
        using Did = player::Hang::Did;
        if (p.hang.did == Did::Nothing) return;
        Event e;
        e.type = p.hang.did == Did::Grabbed ? Event::LedgeGrab : p.hang.did == Did::Released ? Event::LedgeRelease : Event::LedgeFall;
        e.bot = e.target = i;
        memcpy(e.pos, p.mv.pos, sizeof e.pos);
        ev->push_back(e);
        b.was = p.life;
        put_by_host(b);
        if (p.hang.did == Did::Grabbed) {
            interrupted("it hangs from an edge");
            if (c.crowd && !c.stationed) c.crowd->let_go_of(i);
        }
    };
    b.held_as = Hold();
    if (p.hang.on || pinned || !player::controlled(p)) b.stumbles = anim::SeqRef();  // whatever has it now ends a stumble
    if (p.hang.on) {  // v0.65.0
        interrupted("it hangs from an edge");
        player::update(p, in, dt, *c.world);
        if (b.control == Control::Brain) p.yaw = player::hang_yaw(p), p.pitch = 0, b.mind.head.set(p.yaw, 0.f);
        ledge_step();
        return;
    }
    // v0.50: held by a special: the bot can do nothing; the special moves it.
    if (pinned) {
        interrupted("a special has it");
        const float was[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2]};
        player::update(p, in, dt, *c.world);
        ledge_step();
        if (p.hang.on) return;
        hold_of(p, &held, &b.held_as);
        if (held::together(held.pin, held.since, held.carried)) {
            // v0.66.1 [Bin] on the Charger's own spot (game/held.h), whatever stands there.
            memcpy(p.mv.pos, was, sizeof was);
            held::draw_in(held.pin, held.since, held.at, dt, p.mv.pos);
            p.mv.vel[0] = p.mv.vel[1] = p.mv.vel[2] = 0;
            p.mv.ladder = -1;
            return;
        }
        float to[3];
        memcpy(to, p.mv.pos, sizeof to);
        if (held.pin == infected::Pin::Tongue || held.pin == infected::Pin::Ride) {
            to[0] += held.dir[0] * held.speed * dt;
            to[1] += held.dir[1] * held.speed * dt;
        }
        coll::Trace tr;
        float hmax[3] = {p.mp.hull_maxs[0], p.mp.hull_maxs[1], move::hull_height(p.mv, p.mp)};
        c.world->trace(p.mv.pos, to, p.mp.hull_mins, hmax, p.mp.mask, &tr);
        if (!tr.start_solid) memcpy(p.mv.pos, tr.end, sizeof tr.end);
        p.mv.vel[0] = p.mv.vel[1] = 0;
        return;
    }
    if (p.life == player::Life::Dead || c.hold) {
        player::update(p, in, dt, *c.world);
        return;
    }
    // v0.61.0 played on another Vita: its movement and look come from that player.
    if (b.control == Control::Remote) {
        if (p.life == player::Life::Incapacitated) player::update(p, in, dt, *c.world);  // down: it stays
        else if (player::controlled(p)) {
            follow_net(b, c, dt);
            // v0.65.0 its health, timers, falls and edges are the host's to work out (before, a
            // client's survivor kept its temporary health, and only its first blow from the mob
            // counted: the time between two blows never passed). A ladder it catches by itself.
            in.ladders = nullptr;
            in.ladder_count = 0;
            if (clock_ < b.net_put_until) player::update(p, in, dt, *c.world);
            else player::follow(p, in, b.landed, dt, *c.world);
            b.landed = 0;
        } else {
            hold_of(p, nullptr, &b.held_as);
            player::update(p, in, dt, *c.world);
        }
        ledge_step();
        return;
    }
    // v0.51.1: thrown by a Tank: flying, then getting up (player::update keeps control away).
    if (!player::controlled(p)) {
        hold_of(p, nullptr, &b.held_as);
        interrupted("thrown");
        player::update(p, in, dt, *c.world);
        ledge_step();
        return;
    }
    // v0.50: it stumbles: no control. v0.66.1 its clip moves it, until the ground is gone.
    float push[2], sv[2];
    const bool stumbles = p.life == player::Life::Alive && c.crowd && !c.stationed && c.crowd->staggered(i, push);
    if (stumble(i, p, gun(b).kind, stumbles ? push : nullptr, dt, sv, &b.held_as)) {
        interrupted("staggered");
        p.mv.vel[0] = sv[0];
        p.mv.vel[1] = sv[1];
        const float friction = p.mp.friction;
        p.mp.friction = 0;
        player::update(p, in, dt, *c.world);
        p.mp.friction = friction;
        if (!p.mv.on_ground) c.crowd->end_stagger(i);
        ledge_step();
        return;
    }

    // The thought ([Ours] the bots a third of the period apart).
    if (b.think_in < 0) b.think_in = 0.0334f * static_cast<float>(i % 3);
    b.step += dt;
    b.think_in -= dt;
    const bool thought = b.think_in <= 0;
    if (thought) {
        b.think_in = fmaxf(b.think_in + kThink, 0.f);
        decide_all(i, b.step, c, ev);
        // [Bin] FireWeapon: a gun that fires on (SMG, rifle, chainsaw) has its trigger held for 0.1
        // to 0.15 s from each thought that wants it; any other is pulled and let go in turn.
        bool pull = false;
        if (b.order.trigger) {
            const items::Kind* k = gun(b).kind;
            if (k && (k->type == "smg" || k->type == "rifle" || k->type == "chainsaw")) {
                b.trigger_until = clock_ + 0.1f + 0.05f * frand(&b.rng);
                pull = true;
            } else {
                pull = !b.trigger_flip;
                b.trigger_flip = !b.trigger_flip;
            }
        }
        pull = pull || clock_ < b.trigger_until;
        if (!pull || !b.trigger_down) b.press_spent = false;
        b.trigger_down = pull;
    }

    // The legs.
    phase(kPhaseSteer);  // v0.54.2
    const Survivor& me = team_[i + 1];
    const bool up = p.life == player::Life::Alive;
    if (!up) b.feet.stop();
    else if (thought) walk_thought(i, c, b.step);
    if (thought) b.step = 0;
    b.moving = up && b.feet.going();
    const bpath::Keys keys = up ? b.feet.press(c.nav, p.mv, p.yaw, dt) : bpath::Keys();
    in.forward = keys.forward;
    in.right = keys.right;
    in.jump = keys.jump;
    phase(kPhaseAct);  // v0.54.2: aim, fire, shove, reload, the move
    // v0.66.3 [Bin] 0x102c8900: a bot crouches by itself wherever only a crouched hull gets on.
    in.auto_duck = true;
    in.duck = b.order.crouch || (b.hold & ent::Effects::kDuck);
    in.walk = b.order.walk || (b.hold & ent::Effects::kWalk) != 0;  // [Bin] no faster than 85
    if (b.hold & ent::Effects::kNoJump) in.jump = false;

    // [Bin] sb_enforce_proximity_range / _lookat_timeout: a bot farther than 1500 from the closest
    // human and out of every human's sight for 10 s is brought back to them.
    const int human = closest_human(p.mv.pos);
    if (thought && up && human != sbot::kNobody && !team_[human + 1].down && !c.stationed) {
        const Survivor& h = team_[human + 1];
        const float to_human = dist3(p.mv.pos, h.feet);
        const float chest[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + 48.f};
        bool lost = to_human > tune_.enforce_proximity_range;
        for (int s = 0; s <= count_ && lost; ++s) lost = !team_[s].here || !team_[s].human || !clear_line(c, team_[s].eye, chest);
        b.unseen_far_for = lost ? b.unseen_far_for + kThink : 0;
        if (b.unseen_far_for > tune_.enforce_proximity_timeout) {
            b.unseen_far_for = 0;
            move::spawn(p.mv, h.feet, *c.world, p.mp);  // v0.66.3 (it was healed as well)
            m.head.set(atan2f(h.fwd[1], h.fwd[0]) / kDeg, 0.f);
            b.feet.put(p.mv.pos);
            LOGI("bots: %s brought back to %s", b.name, human < 0 ? "the player" : bots_[human].name);
        }
    }

    // The head. [SDK] PathFollower: it faces along its path when nothing else wants its eyes.
    const float eye[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + player::eye_height(p)};
    if (thought && b.feet.want.look && !b.feet.climbing()) {
        const float at[3] = {b.feet.want.at[0], b.feet.want.at[1], eye[2]};
        if (hypotf(at[0] - eye[0], at[1] - eye[1]) > 24.f) m.head.look(at, sbot::Head::Boring, 0.1f, clock_);
    }
    track(i, c, dt);
    m.head.update(eye, me.fighting(clock_) ? tune_.combat_saccade_speed : tune_.normal_saccade_speed, clock_, dt);
    if (b.reply != Reply::None) {  // v0.65.0 what it ran into, looked at now
        if (m.head.subject() != (kInTheWay | static_cast<uint32_t>(b.reply_model))) b.reply = Reply::None;  // something else has its eyes
        else if (m.head.on_target()) {
            if (b.reply == Reply::Shove) b.order.shove = true;
            else if (c.ents) c.ents->bot_use_door(b.reply_model, p.mv.pos, entity_of(i, c));
            b.reply = Reply::None;
        }
    }
    if (keys.climbing) m.head.set(keys.yaw, keys.pitch);  // v0.62.8 it climbs where it looks
    p.yaw = b.aim_yaw = m.head.yaw;
    p.pitch = b.aim_pitch = m.head.pitch;

    work_gun(i, dt, c, ev);
    // Shove: [Bin] z_gun_range 75, z_gun_swing_interval 0.7.
    if (b.order.shove && up && clock_ >= b.next_shove) {
        b.next_shove = clock_ + shove_.interval;
        b.next_shot = fmaxf(b.next_shot, clock_ + shove_.duration);
        if (b.inv.current().kind) weapon::widen_by_shove(&b.spread, b.inv.current().kind->gun);  // v1.0.6
        const float yr = b.aim_yaw * kDeg;
        const float fwd[3] = {cosf(yr), sinf(yr), 0};
        if (c.crowd) {
            c.crowd->set_attacker(c.stationed ? -2 : i);
            c.crowd->shove(eye, fwd, shove_.range, shove_.cone_cos);
            c.crowd->set_attacker(-2);
        }
        if (c.ents) {  // v0.65.0 [Bin] a shove's z_gun_damage, as the player's does
            float at[3];
            m.head.forward(at);
            c.ents->damage_breakables_near(eye, at, shove_.range, shove_.cone_cos, shove_.damage, ent::System::kDmgClub);
        }
        Event e;
        e.type = Event::Shove;
        e.bot = i;
        memcpy(e.pos, eye, 12);
        ev->push_back(e);
        b.anim.play_gesture(anim::select_weighted(b.rig, "ACT_MELEE_Shove_Rifle_IDLE", &b.rng));
    }
    b.order.shove = false;  // once
    // v0.62.8 [Bin] player::avoid_teammates.
    if (!c.stationed && !b.order.busy && !keys.climbing) {
        player::Mate mate[kMax + 1];
        player::avoid_teammates(p, true, mate, mates(i, c.human, mate, kMax + 1), *c.world, &in);
    }
    player::update(p, in, dt, *c.world);
    ledge_step();
    ran_into(b, c);
}

// v0.65.0 [Bin] SurvivorBehavior::OnContact (server.dll 0x103aafb0). A door: locked, use is
// pressed at once; shut, it is looked at first (Critical, 1 s). Anything else that a blow breaks
// ([Bin] 0x1012a600, the test the infected use): looked at, then shoved.
void SurvivorBots::ran_into(Bot& b, const Context& c) {
    const move::State& mv = b.p.mv;
    if (c.ents && mv.on_ground && mv.ground_model >= 0) c.ents->stand_on(mv.ground_model);
    if (b.runner.hurt > 0) {
        dmg::Info d;
        d.amount = b.runner.hurt;
        d.type = dmg::kSlash;
        d.attacker = dmg::Attacker::World;
        player::take_damage(b.p, d);
        b.runner.hurt = 0;
    }
    if (!c.ents || mv.touched < 0 || b.reply != Reply::None) return;
    obst::Obstacle o;
    if (!c.ents->obstacle(mv.touched, obst::By::Survivor, &o)) return;
    const bool door = o.is_door();
    if (door && o.locked) {
        if (clock_ >= b.use_next) c.ents->bot_use_door(mv.touched, mv.pos, entity_of(static_cast<int>(&b - bots_), c));
        b.use_next = clock_ + 1.f;  // [Ours] the button is held, not pressed every frame
        return;
    }
    if (door ? o.door != obst::Door::Closed : o.kind != obst::Kind::Smashable) return;
    float at[3];
    o.centre(at);
    if (!b.mind.head.look(at, sbot::Head::Critical, 1.f, clock_, kInTheWay | static_cast<uint32_t>(mv.touched))) return;
    b.reply = door ? Reply::Use : Reply::Shove;
    b.reply_model = mv.touched;
}

// The gun in hand: [Data] its script's cycle time, clip, bullets, spread and range; reloads draw on
// the reserve ([Bin] ammo maximums; the pistol's never runs out). Incapacitated: the pistol, [Bin]
// survivor_incapacitated_cycle_time 0.3, 4 degrees of spread more, reload multiplier 1.25 (weapon.h).
void SurvivorBots::work_gun(int i, float dt, const Context& c, std::vector<Event>* ev) {
    Bot& b = bots_[i];
    const player::Player& p = b.p;
    const bool down = p.life == player::Life::Incapacitated;
    items::Held& g = down ? b.inv.slot(items::kSecondary) : gun(b);
    b.p.sawing = false;
    if (!g.kind) return;
    if (g.kind->blade()) return swing(i, dt, c, g, ev);  // v1.0.6
    b.strike_at = 0;
    b.swing.on = false;
    const weapon::Script& gs = g.kind->gun;
    const int cap = weapon::clip_cap(g.state, gs);
    if (g.state.clip < 0) g.state.clip = cap;
    if (c.endless_ammo && &g == &b.inv.slot(items::kPrimary)) g.state.reserve = -2;  // v1.0.6
    if (g.kind->spent(g.state)) {  // v1.0.6 [Bin] 0x103e0640
        Event e;
        e.type = Event::Spent;
        e.bot = i;
        e.kind = g.kind;
        eye(i, e.pos);
        ev->push_back(e);
        b.reload_left = -1;
        g = items::Held();
        return;
    }
    if (b.reload_left >= 0 && (b.reload_left -= dt * (down ? 1.f / weapon::kDownReload : 1.f)) < 0) {
        char act[48];
        if (b.shells == 0) {  // a magazine
            int need = cap - g.state.clip;
            if (g.state.reserve >= 0 && need > g.state.reserve) need = g.state.reserve;
            if (need > 0) {
                g.state.clip += need;
                if (g.state.reserve >= 0) g.state.reserve -= need;
            }
        } else if (b.shells == 3) {
            b.shells = 0;
        } else {  // v0.65.0 a shotgun, a shell at a time as the player's ([Data] ReloadDuration each)
            if (b.shells == 2 && g.state.clip < cap && g.state.reserve != 0) {
                ++g.state.clip;
                if (g.state.reserve > 0) --g.state.reserve;
            }
            const bool more = g.state.clip < cap && g.state.reserve != 0 && !b.shells_stop;
            snprintf(act, sizeof act, "%s_%s", g.kind->reload_act(g.state.dual), more ? "LOOP" : "END");
            b.anim.play_gesture(find_act(b, act));
            const ReloadLen* len = reload_len(g.kind, g.state.dual);
            b.reload_left += more ? gs.reload_duration : len && len->end > 0 ? len->end : 0.475f;
            if (b.reload_left < 0) b.reload_left = 0;
            b.shells = more ? 2 : 3;
        }
    }
    if (b.shells == 2 && b.trigger_down && g.state.clip > 0) b.shells_stop = true;  // [SDK] fire ends it after this shell
    // v1.0.6 the same rule as the player's (game/weapon.h)
    b.stance.speed = sqrtf(p.mv.vel[0] * p.mv.vel[0] + p.mv.vel[1] * p.mv.vel[1] + p.mv.vel[2] * p.mv.vel[2]);
    b.stance.on_ground = p.mv.on_ground;
    b.stance.ducked = p.mv.ducked;
    b.stance.down = p.life == player::Life::Incapacitated;
    b.stance.laser = g.state.laser;
    weapon::settle_spread(&b.spread, gs, b.stance, dt);
    if (g.state.clip <= 0 || b.reload_left >= 0) b.burst_left = 0;
    // v0.50.1 [Bin] a burst gun: a pull starts a burst, whose other shots follow by themselves.
    const bool pulled = b.trigger_down && !(gs.semi_auto && b.press_spent);
    const bool go = gs.burst > 0 ? b.burst_left > 0 || (b.trigger_down && clock_ >= b.burst_next) : pulled;
    if (go && c.crowd && b.reload_left < 0 && clock_ >= b.next_shot && !b.order.busy && g.state.clip > 0 && !b.hide_gun) {
        if (gs.burst > 0) {
            if (b.burst_left <= 0) {
                b.burst_left = gs.burst;
                b.burst_next = clock_ + weapon::kBurstInterval;
            }
            --b.burst_left;
        }
        b.press_spent = true;
        b.next_shot = clock_ + (down ? weapon::kDownCycle : gs.cycle_time);
        fire(i, c, g, ev);
    }
    if (b.reload_left >= 0 || clock_ < b.next_shot || b.order.busy) return;
    // [SDK] an empty gun reloads by itself. [Bin] a shotgun is topped up once it has not been fired
    // for a second; any other gun once not for five, and free of anything pressing.
    const float idle = clock_ - team_[i + 1].combat.fired_at;
    if (g.state.clip <= 0 || (g.kind->type == "shotgun" && idle > 1.f) || (idle > 5.f && free_to_help(i))) start_reload(i, g, ev);
}

// v1.0.6 A melee weapon or a chainsaw, with the player's own numbers (app/main.cpp): [Data] a swing every "refire_delay",
// which strikes at its "starttime"; a chainsaw cuts ten times a second for as long as the button is down and burns a unit of
// its fuel each second, and is gone with the last.
void SurvivorBots::swing(int i, float dt, const Context& c, items::Held& g, std::vector<Event>* ev) {
    Bot& b = bots_[i];
    const items::Kind& k = *g.kind;
    const bool able = b.p.life == player::Life::Alive && !b.order.busy && !b.hide_gun && c.crowd;
    float from[3];
    eye(i, from);
    auto strike = [&](float range, float cone, float damage) {
        const float yr = b.aim_yaw * kDeg, pr = b.aim_pitch * kDeg;
        const float fwd[3] = {cosf(pr) * cosf(yr), cosf(pr) * sinf(yr), -sinf(pr)};
        int hits = 0;
        c.crowd->set_attacker(c.stationed ? -2 : i);
        c.crowd->melee(from, fwd, range, cone, damage, 4, &hits);
        c.crowd->set_attacker(-2);
        if (c.ents) c.ents->damage_breakables_near(from, fwd, range, cone, k.damage > 0 ? k.damage : 50.f, ent::System::kDmgMelee);
        return hits > 0;
    };
    auto say_it = [&](Event::Type type, const char* sound) {
        Event e;
        e.type = type;
        e.bot = i;
        e.kind = g.kind;
        e.sound = sound;
        memcpy(e.pos, from, sizeof e.pos);
        ev->push_back(e);
    };
    if (k.cls == "weapon_chainsaw") {
        b.p.sawing = able && b.trigger_down && clock_ >= b.next_shot;
        if (!b.p.sawing) return;
        team_[i + 1].combat.fired_at = clock_;
        if (clock_ >= b.strike_at) {
            b.strike_at = clock_ + 0.1f;
            if (strike(50.f, cosf(30.f * kDeg), 100.f)) say_it(Event::Sound, "Chainsaw.Gore");
        }
        if (c.endless_fuel || (b.sawed += dt) < 1.f) return;
        b.sawed -= 1.f;
        if (--g.state.clip > 0) return;
        say_it(Event::Sound, "Chainsaw.Die");
        b.p.sawing = false;
        g = items::Held();
        items::Held none;
        if (cat_) b.inv.take(cat_->find("weapon_pistol"), &none);
        return;
    }
    if (!able) b.swing.on = false;
    if (b.swing.on) {  // v1.1.0 it sweeps, as the player's (game/melee_swing.h)
        static const float kNoForce[3] = {0, 0, 0};
        demo::InfectedCrowd::Swung hit;
        c.crowd->set_attacker(c.stationed ? -2 : i);
        c.crowd->swing(&b.swing, dt, from, b.aim_pitch, b.aim_yaw,
                       static_cast<uint8_t>((k.slashes ? blow::kSlash : 0) | (k.clubs ? blow::kClub : 0) | (k.decapitates ? blow::kHeads : 0)),
                       b.swing_of < k.swings.size() ? k.swings[b.swing_of].force : kNoForce, *c.world, &hit);
        c.crowd->set_attacker(-2);
        if (!b.broke && b.swing.t >= b.swing.start) {
            b.broke = true;
            const float yr = b.aim_yaw * kDeg, pr = b.aim_pitch * kDeg;
            const float fwd[3] = {cosf(pr) * cosf(yr), cosf(pr) * sinf(yr), -sinf(pr)};
            if (c.ents) c.ents->damage_breakables_near(from, fwd, 70.f, shove_.cone_cos, k.damage > 0 ? k.damage : 50.f, ent::System::kDmgMelee);
        }
        if (hit.met && !k.snd_hit.empty()) say_it(Event::Sound, k.snd_hit.c_str());
    }
    if (!able || !b.trigger_down || clock_ < b.next_shot) return;
    b.next_shot = clock_ + k.refire;
    team_[i + 1].combat.fired_at = clock_;
    ++b.fired;
    b.anim.play_gesture(find_act(b, fire_act(b, g)));
    b.swing_of = k.swings.empty() ? 0u : b.combo % static_cast<unsigned>(k.swings.size());
    if (k.swings.empty()) b.swing.begin(swing::Side::E, swing::Side::W, 0.f, 0.2f);
    else b.swing.begin(k.swings[b.swing_of].from, k.swings[b.swing_of].to, k.swings[b.swing_of].start, k.swings[b.swing_of].end);
    b.broke = false;
    if (!k.snd_miss.empty()) say_it(Event::Sound, k.snd_miss.c_str());
    say_it(Event::Swing, nullptr);
}

void SurvivorBots::start_reload(int i, items::Held& g, std::vector<Event>* ev) {
    Bot& b = bots_[i];
    const weapon::Script& gs = g.kind->gun;
    if (b.reload_left >= 0 || g.state.reserve == 0 || gs.clip_size <= 0 || g.state.clip >= weapon::clip_cap(g.state, gs)) return;
    // A shotgun's ([Data] _START, _LOOP for each shell, _END) goes on in work_gun.
    b.shells = gs.reload_duration > 0 ? 1 : 0;
    b.shells_stop = false;
    const ReloadLen* len = reload_len(g.kind, g.state.dual);
    b.reload_left = !len ? 0.f : g.state.clip <= 0 && len->empty > 0 ? len->empty : len->whole;
    if (b.reload_left <= 0) b.reload_left = b.shells ? 0.475f : 1.70f;  // weapon::State's defaults
    char act[48];
    snprintf(act, sizeof act, "%s%s", g.kind->reload_act(g.state.dual), b.shells ? "_START" : "");
    b.anim.play_gesture(find_act(b, act));
    Event r;
    r.type = Event::Reload;
    r.bot = i;
    r.kind = g.kind;
    eye(i, r.pos);
    ev->push_back(r);
}

// One shot of the gun in hand, along the head's aim.
void SurvivorBots::fire(int i, const Context& c, items::Held& g, std::vector<Event>* ev) {
    Bot& b = bots_[i];
    const player::Player& p = b.p;
    const weapon::Script& gs = g.kind->gun;
    const infected::Tuning& it = c.crowd->tuning();
    float from[3];
    eye(i, from);
    const float yr = b.aim_yaw * kDeg, pr = b.aim_pitch * kDeg;
    --g.state.clip;
    team_[i + 1].combat.fired_at = clock_;  // v0.65.0
    // v1.1.0 special rounds, one a shot; an explosive one is one slug that does what all the pellets do.
    const int rounds = g.state.upgrade_left > 0 ? g.state.upgrade : 0;
    if (rounds && --g.state.upgrade_left <= 0) g.state.upgrade = 0;
    const int all = gs.bullets > 0 ? gs.bullets : 1, pellets = rounds == 2 ? 1 : all;
    const float whole = static_cast<float>(all) / static_cast<float>(pellets);
    // v1.0.6 [Bin] 0x103e985f, as the player's: pitch and yaw of the shot each anywhere within the spread; v1.1.0 its pellets
    // round that (weapon::pellet). Then whichever living infected each meets first.
    const float off_yaw = (frand(&b.rng) * 2.f - 1.f) * b.spread, off_pitch = (frand(&b.rng) * 2.f - 1.f) * b.spread;
    for (int pl = 0; pl < pellets; ++pl) {
        if (!c.stationed) c.crowd->note_shot(i);  // v0.60.0 accuracy
        float side = off_yaw, down = off_pitch;
        const float one = frand(&b.rng), other = frand(&b.rng);
        weapon::pellet(gs, pl, one, other, &down, &side);
        const float dy = side * kDeg, dp = down * kDeg;
        const float dir[3] = {cosf(pr + dp) * cosf(yr + dy), cosf(pr + dp) * sinf(yr + dy), -sinf(pr + dp)};
        int hit = -1;
        float ht = gs.range;
        for (int k = 0; k < c.crowd->count(); ++k) {
            const infected::Agent& o = c.crowd->agent(k);
            if (!infected::alive(&o)) continue;
            const float ox = o.pos[0] - from[0], oy = o.pos[1] - from[1];
            if (ox * ox + oy * oy > ht * ht) continue;
            const float top[3] = {o.pos[0], o.pos[1], o.pos[2] + it.hull_height};
            const float t = ray_capsule(from, dir, o.pos, top, it.hull_radius);
            if (t > 0 && t < ht) {
                ht = t;
                hit = k;
            }
        }
        Flight fly;  // v1.1.0
        fly.bot = i;
        fly.rounds = static_cast<uint8_t>(rounds);
        fly.buckshot = gs.buckshot_ammo;
        auto lands = [&](const coll::Trace& t) {
            fly.met = t.fraction < 1.f ? Flight::World : Flight::Nothing;
            memcpy(fly.to, t.end, sizeof fly.to);
            memcpy(fly.normal, t.normal, sizeof fly.normal);
            if (rounds == 2 && fly.met == Flight::World) fly.burst = weapon::damage_at(gs, dist3(from, t.end)) * whole;
            flights_.push_back(fly);
        };
        if (hit < 0) {
            const float zero[3] = {0, 0, 0}, end[3] = {from[0] + dir[0] * gs.range, from[1] + dir[1] * gs.range, from[2] + dir[2] * gs.range};
            coll::Trace t;
            c.world->trace(from, end, zero, zero, vmapfmt::MASK_SHOT, &t);
            lands(t);
            continue;
        }
        const infected::Agent& o = c.crowd->agent(hit);
        const float at[3] = {from[0] + dir[0] * ht, from[1] + dir[1] * ht, from[2] + dir[2] * ht};
        {
            // v0.62.9 the walls and doors between, as the player's bullets.
            const float zero[3] = {0, 0, 0};
            float a0[3] = {from[0], from[1], from[2]};
            int layers = gs.penetration_layers > 0 && rounds != 2 ? gs.penetration_layers : 1;
            bool open = false;
            coll::Trace wt;
            for (int n = 0; n < 16; ++n) {
                c.world->trace(a0, at, zero, zero, vmapfmt::MASK_SHOT, &wt);
                if (wt.start_solid) break;
                if (wt.fraction >= 1.f) {
                    open = true;
                    break;
                }
                if (const int pe = c.ents && c.ents->physics && wt.model >= 0 ? c.ents->model_entity(wt.model) : -1; pe >= 0) {  // v1.1.0 what its bullet pushes
                    const float j[3] = {dir[0] * gs.push, dir[1] * gs.push, dir[2] * gs.push};
                    c.ents->physics->struck(pe, j, wt.end, ent::mate_entity(i));
                }
                float out[3];
                if (rounds == 2) break;  // it bursts there
                if (!pen::through(*c.world, wt, dir, dist3(from, wt.end), gs.penetration_power, gs.penetration_max_distance, c.material,
                                  c.material_ctx, &layers, out))
                    break;
                if (dist3(from, out) >= ht) break;  // the hit was inside the wall
                memcpy(a0, out, sizeof a0);
            }
            if (!open) {
                lands(wt);
                continue;
            }
        }
        // [Bin] away from the head: z_non_head_damage_factor_<difficulty>; the head
        // ([Ours] the top 8 units of the hull) kills a common outright.
        const bool head = at[2] > o.pos[2] + it.hull_height - 8.f;
        float bonus = 1.f;  // v0.56.1 [Bin] tune::shotgun_bonus
        if (gs.buckshot_ammo && (o.cls == special::Class::None || (o.cls == special::Class::Witch && c.witch_shotgun_bonus)))
            bonus = tune::shotgun_bonus(dist3(o.pos, p.mv.pos));
        const float hurt = weapon::damage_at(gs, ht) * whole * bonus *
                          infected::bullet_factor(o.cls, head ? 1 : 2, gs.buckshot_ammo,  // v0.62.9
                                                  tune::non_head_damage_factor(p.difficulty, c.next_difficulty_damage, c.non_head_multiplier));
        const float dmg = c.crowd->round_takes(hit, hurt, head, gs, c.realism);  // v1.0.6
        c.crowd->set_attacker(c.stationed ? -2 : i);  // v0.57.1 the stationed team: no feed line
        c.crowd->set_round(static_cast<uint8_t>((gs.buckshot_ammo ? demo::InfectedCrowd::kBuckshot : 0) |  // v0.66.1 theirs shoves too
                                                (rounds == 1 ? demo::InfectedCrowd::kFireRound : rounds ? demo::InfectedCrowd::kBlastRound : 0)));
        fly.met = Flight::Body;  // v1.1.0
        memcpy(fly.to, at, sizeof fly.to);
        for (int k = 0; k < 3; ++k) fly.normal[k] = -dir[k];
        fly.uid = c.crowd->uid(hit);
        if (rounds == 2) fly.burst = weapon::damage_at(gs, ht) * whole;
        flights_.push_back(fly);
        // v1.1.0 its blood and the wound it leaves, as the player's: what of the body the bullet goes through.
        blow::Blow bw;
        bw.kind = blow::Kind::Bullet;
        bw.flags = static_cast<uint8_t>((gs.wound_ammo ? blow::kWounds : 0) | (gs.sniper_ammo ? blow::kSniper : 0));
        bw.yaw = b.aim_yaw;
        bw.amount = hurt;
        memcpy(bw.at, at, sizeof bw.at);
        memcpy(bw.dir, dir, sizeof bw.dir);
        bw.hitbox = c.crowd->hitbox_on(hit, from, dir, ht + 2.f * it.hull_radius, bw.at);
        if (bw.hitbox < 0) bw.hitbox = head ? 14 : 9;  // [Ours] past its body, or unseen: the middle of what counts
        c.crowd->set_blow(&bw);
        c.crowd->damage(hit, dmg, head, from, head ? 1 : 2);
        c.crowd->set_blow(nullptr);
        c.crowd->set_round(0);
        c.crowd->set_attacker(-2);
    }
    weapon::widen_by_shot(&b.spread, gs, b.stance);
    Event e;
    e.type = Event::Shot;
    e.bot = i;
    e.kind = g.kind;
    memcpy(e.pos, from, 12);
    ev->push_back(e);
    ++b.fired;
    b.anim.play_gesture(find_act(b, fire_act(b, g)));
}

namespace {
// v0.49: [SDK] AE_CL_PLAYSOUND (event 5004 in older models) plays the sound script named in
// its options at the model. [Data] the survivors' gestures carry them: the reload sounds
// (SMG.ClipOut ...), Shotgun.Pump after a pump-shotgun shot, the unholster sounds.
struct GestureSounds : anim::EventSink {
    const char* names[8];
    int n = 0;
    bool feet[4];  // v0.65.0 AE_FOOTSTEP_LEFT / _RIGHT ([Data] the run and walk sequences): left?
    int nfeet = 0;
    void on_event(const char* name, int32_t id, const char* options) override {
        if (name && strncmp(name, "AE_FOOTSTEP_", 12) == 0 && nfeet < 4) feet[nfeet++] = strcmp(name + 12, "LEFT") == 0;
        const bool sound = id == 5004 || (name && (strcmp(name, "AE_CL_PLAYSOUND") == 0 || strcmp(name, "AE_SV_PLAYSOUND") == 0));
        if (sound && options && options[0] && n < 8) names[n++] = options;
    }
};
}  // namespace

void SurvivorBots::animate(int i, float dt, std::vector<Event>* events) {
    advance_anim(i, dt, events);
    pose_bot(i, 0);
}

void SurvivorBots::step_self(const player::Player& p, const items::Inventory& inv, float dt) {
    Bot& b = bots_[kSelf];
    if (!b.ok) return;
    b.p = p;
    b.inv = inv;
    b.aim_yaw = p.yaw;
    b.aim_pitch = p.pitch;
    b.held_as = Hold();
    advance_anim(kSelf, dt, nullptr, false);
}

// v0.65.0 [Bin] CTerrorPlayer's "calm" (survivor_calm_*): the guns come down when nothing has
// happened for a while: not hurt, firing or seeing an enemy for 5 s, nor changing guns for 2, nor
// with a flashlight on for 4; standing, never brought down since the last kit, and the survivor's
// own intensity under 0.25.
bool SurvivorBots::calm(int i) const {
    const Survivor& t = team_[i == kSelf ? 0 : i + 1];
    const Bot& b = bots_[i];
    return t.here && !t.down && t.by == special::Class::None && b.p.incap_count == 0 && t.intensity < 0.25f && clock_ - t.combat.fired_at >= 5.f &&
           clock_ - t.combat.hurt_at >= 5.f && clock_ - t.combat.sighted_at >= 5.f && clock_ - b.drawn_at >= 2.f && clock_ - lit_at_ >= 4.f;
}

// v0.65.0 [Bin] (0x103400b0) the poses of hanging: the grab once, then by the strength left, two
// thirds and one third of it; pulled up, the climb; and the fall after letting go.
const char* SurvivorBots::ledge_act(int i) {
    static const char* const kGrab = "ACT_TERROR_FALL_GRAB_LEDGE";
    const Bot& b = bots_[i];
    const player::Player& p = b.p;
    if (p.life == player::Life::Dead) return nullptr;
    if (!p.hang.on) return p.hang.falling && !p.mv.on_ground ? "ACT_TERROR_FALL" : nullptr;
    if (lifted(i == kSelf ? -1 : i)) return "ACT_TERROR_LEDGE_CLIMB";
    const bool hung = strncmp(b.act, "ACT_TERROR_LEDGE_", 17) == 0 || (strcmp(b.act, kGrab) == 0 && b.anim.finished());
    if (!hung) return kGrab;
    const float left = p.incap_health / p.tune.ledge_health;
    return left >= 2.f / 3.f ? "ACT_TERROR_LEDGE_HANG_FIRM" : left >= 1.f / 3.f ? "ACT_TERROR_LEDGE_HANG_WEAK" : "ACT_TERROR_LEDGE_HANG_DANGLE";
}

void SurvivorBots::advance_anim(int i, float dt, std::vector<Event>* events, bool drawn) {
    using S = items::Kind::Stance;
    static const items::Kind kBare;  // nothing in hand: held as a pistol
    Bot& b = bots_[i];
    const player::Player& p = b.p;
    const bool up = p.life == player::Life::Alive, down = p.life == player::Life::Incapacitated;
    const float speed = hypotf(p.mv.vel[0], p.mv.vel[1]);
    const bool moving = speed > 0.5f;  // [Bin]
    const items::Held& g = down ? b.inv.slot(items::kSecondary) : gun(b);
    const items::Kind& kd = g.kind ? *g.kind : kBare;
    if (b.in_hand != g.kind) {
        b.in_hand = g.kind;
        b.drawn_at = clock_;
        read_ahead(b, g.kind, g.state.dual);  // v1.0.1
        if (b.control == Control::Brain && i != kSelf) reload_len(g.kind, g.state.dual);  // read now, not in a fight
    }
    net::BodyAction doing = action(i);  // v0.62.8 (the other players' too)
    if (doing == net::BodyAction::Saw) {  // v1.0.6 over what the body does ([Ours] again and again while it cuts)
        doing = net::BodyAction::None;
        if (!b.anim.gesture_active()) b.anim.play_gesture(find_act(b, "ACT_SHOOT_CHAINSAW"));
    }
    const bool ladder = up && p.mv.ladder >= 0;
    // [Bin] the jump's clip lasts a second at the most; coming down after more than 0.2 s, a landing.
    const bool air = up && !p.mv.on_ground && !ladder;
    if (!air && b.air_for > 0.2f && up && !b.held_as.act[0] && !p.hang.on) b.anim.play_aside(find_act(b, "ACT_TERROR_JUMP_LANDING"));
    b.air_for = air ? b.air_for + dt : 0.f;
    // [Bin] walking is a key held (IN_SPEED), not a speed: only the bots do it here. On a client a
    // bot's is told from its speed.
    const bool walks = i != kSelf && b.control == Control::Brain ? b.order.walk
                                                                 : i != kSelf && b.control == Control::Puppet && !demo::survivor_has_player(b.name) && speed < kWalkSpeed * 1.1f;
    const bool hurt = player::limping(p);
    const S base = !moving ? S::Idle : walks ? S::Walk : S::Run;
    S st = base;
    if (air && b.air_for <= 1.f) st = S::Jump;
    else if (p.mv.ducked) st = moving ? S::RunCrouch : S::CrouchIdle;
    else if (hurt) st = base == S::Idle ? S::IdleInjured : base == S::Walk ? S::WalkInjured : S::RunInjured;
    else if (calm(i)) st = base == S::Idle ? S::IdleCalm : base == S::Walk ? S::WalkCalm : S::RunCalm;
    char act[48];
    float rate = 1.f;
    const char* edge = ledge_act(i);  // v0.65.0
    if (edge) snprintf(act, sizeof act, "%s", edge);
    else if (b.held_as.act[0]) snprintf(act, sizeof act, "%s", b.held_as.act);  // v0.51.1 held or flung
    else if (p.life == player::Life::Dead) snprintf(act, sizeof act, "ACT_DIE_INCAP");
    else if (down) snprintf(act, sizeof act, "ACT_IDLE_INCAP_%s", kd.stance_set(g.state.dual));
    else if (doing != net::BodyAction::None) {
        snprintf(act, sizeof act, "%s", action_activity(doing));
        if (p.mv.ducked && strncmp(act, "ACT_TERROR_HEAL_", 16) == 0) {  // [Data] ACT_TERROR_CROUCH_HEAL_...
            char low[48];
            snprintf(low, sizeof low, "ACT_TERROR_CROUCH_%.28s", act + 11);
            if (find_act(b, low).valid()) snprintf(act, sizeof act, "%s", low);
        }
    } else if (ladder) {  // [Bin] its clip runs at a hundredth of the climbing speed
        snprintf(act, sizeof act, "%s", p.mv.vel[2] < 0 ? "ACT_CLIMB_DOWN" : "ACT_CLIMB_UP");
        rate = fabsf(p.mv.vel[2]) * 0.01f;
    } else kd.stance(st, g.state.dual, act, sizeof act);
    if (strcmp(act, b.act) != 0) {
        anim::SeqRef s = find_act(b, act);
        // [Ours] a clip this survivor does not have: its plain one, then the pistol's, then standing.
        char alt[48];
        // (v0.65.0 converted before 0.65: nothing for the edge; the tongue's hanging stands in)
        if (!s.valid() && edge) s = find_act(b, "ACT_TERROR_HANGING_FROM_TONGUE");
        if (!s.valid() && edge) s = find_act(b, "ACT_JUMP_PISTOL");
        if (!s.valid() && down) s = find_act(b, "ACT_IDLE_INCAP_PISTOL");
        if (!s.valid() && up && st != base) {
            kd.stance(st == S::Jump || p.mv.ducked ? st : base, g.state.dual, alt, sizeof alt);
            s = find_act(b, alt);
        }
        if (!s.valid() && up && doing == net::BodyAction::None && !b.held_as.act[0]) {
            kBare.stance(st, false, alt, sizeof alt);
            s = find_act(b, alt);
        }
        if (!s.valid() && up) {
            kd.stance(S::Idle, g.state.dual, alt, sizeof alt);
            s = find_act(b, alt);
        }
        if (s.valid()) b.anim.play(s);
        if (b.control == Control::Puppet || b.control == Control::Remote) {  // v0.62.6
            ++motion_.act_changes;
            if (motion_.changes == NetMotion::kChanges) {  // full: the oldest goes
                for (int k = 0; k + 1 < NetMotion::kChanges; ++k) motion_.change[k] = motion_.change[k + 1];
                --motion_.changes;
            }
            NetMotion::Change& ch = motion_.change[motion_.changes++];
            ch.bot = i;
            ch.t = clock_;
            snprintf(ch.from, sizeof ch.from, "%s", b.act[0] ? b.act : "-");
            snprintf(ch.to, sizeof ch.to, "%s", act);
        }
        snprintf(b.act, sizeof b.act, "%s", act);
    }
    b.anim.set_rate(rate);
    if (ladder && !b.anim.aside_active()) b.anim.play_aside(find_act(b, "ACT_TERROR_IDLE_LADDER"));
    if (!ladder && b.on_ladder) b.anim.stop_aside();
    b.on_ladder = ladder;
    // [Bin] a fidget every 10 to 20 s, standing or walking, with nothing fired for 4 s.
    if (clock_ >= b.fidget_at) {
        const bool first = b.fidget_at == 0;
        b.fidget_at = clock_ + 10.f + floorf(frand(&b.rng) * 10.999f);
        if (!first && up && !b.held_as.act[0] && doing == net::BodyAction::None && !air && !ladder && (st == S::Idle || st == S::Walk || st == S::IdleCalm || st == S::WalkCalm || st == S::IdleInjured || st == S::WalkInjured) &&
            clock_ - team_[i == kSelf ? 0 : i + 1].combat.fired_at >= 4.f)
            b.anim.play_aside(find_act(b, "ACT_TERROR_FIDGET"));
    }
    // v0.65.0 the feet, the legs' blend and the turn of the body and the head (sbot::Body). Before,
    // the legs' blend came from the clip's own speed, which came from the blend: below a full run it
    // flipped every frame; steps to the side were the mirrored clips.
    if (b.held_as.act[0] || edge || p.life == player::Life::Dead) {
        b.body.face(p.hang.on ? player::hang_yaw(p) : b.held_as.faces ? b.held_as.yaw : b.aim_yaw);
        b.body.move_x = b.body.move_y = 0;
        b.body.body_pitch = b.body.head_pitch = 0;
    } else {
        sbot::Body::In in;
        in.eye_yaw = b.aim_yaw;
        in.eye_pitch = b.aim_pitch;
        memcpy(in.vel, p.mv.vel, sizeof in.vel);
        in.top_speed = !p.mv.ducked && base == S::Walk ? kWalkSpeed : player::current_max_speed(p);
        in.down = down;
        in.square = ladder || doing != net::BodyAction::None || (kd.blade() && b.anim.gesture_active());
        in.now = clock_;
        in.dt = dt;
        b.body.update(in);
    }
    b.anim.set_param("move_x", b.body.move_x);
    b.anim.set_param("move_y", b.body.move_y);
    b.anim.set_param("body_pitch", b.body.body_pitch);
    b.anim.set_param("body_yaw", b.body.body_yaw);
    b.anim.set_param("head_pitch", b.body.head_pitch);
    b.anim.set_param("head_yaw", b.body.head_yaw);
    GestureSounds gs_sink;
    const bool remote = b.control == Control::Puppet || b.control == Control::Remote;
    const anim::SeqRef seq_before = b.anim.current();
    const float cycle_before = b.anim.cycle();
    b.anim.advance(dt, &gs_sink);
    if (!edge && b.held_as.act[0] && b.held_as.cycle >= 0) b.anim.set_cycle(b.held_as.cycle);  // v0.66.1 in step with what holds it
    // v0.62.7 the main sequence's cycle stepping back with no new sequence and no loop round.
    if (remote && seq_before == b.anim.current() && b.anim.cycle() < cycle_before - 0.02f && !(cycle_before > 0.8f && b.anim.cycle() < 0.2f))
        ++motion_.cycle_back;
    for (int k = 0; events && k < gs_sink.n; ++k) {
        Event e;
        e.type = Event::Sound;
        e.bot = i;
        e.sound = gs_sink.names[k];  // points into the bot's animation library
        memcpy(e.pos, p.mv.pos, sizeof e.pos);
        e.pos[2] += 48.f;
        events->push_back(e);
    }
    if (p.life == player::Life::Alive)  // v0.65.0
        for (int k = 0; k < gs_sink.nfeet; ++k) feet_.push_back({i, gs_sink.feet[k]});
    // v0.65.0 where the clip that climbs up has carried it by now (player::update puts it there).
    b.climbs = p.hang.on && edge && strcmp(edge, "ACT_TERROR_LEDGE_CLIMB") == 0 && anim::root_motion(b.rig, b.anim.current(), b.anim.cycle(), b.climb);
    model_matrix(p.mv.pos, b.body.feet, b.world_m);
    // The gun drawn (loaded on first use, so here on the main thread); away while it hangs.
    drawn_gun_[i] = p.life == player::Life::Dead || !drawn || edge || (b.held_as.act[0] && !b.held_as.armed) ? -1 : gun_model(g.kind);
}

void SurvivorBots::pose_bot(int i, int worker) {
    const uint64_t t0 = plat::now_us();
    Bot& b = bots_[i];
    anim::Pose& pose = wpose_[worker];
    anim::PoseScratch& scratch = wscratch_[worker];
    const float* m = b.world_m;
    light_body(b.model, m, b.body.feet, b.cube);
    b.anim.pose(&pose, &scratch);
    b.loose.now = clock_;  // v1.1.0
    anim::skin_matrices(b.model.view, pose, m, b.skin, &scratch, &b.loose);
    if (b.back_body != b.model.view.header) {  // v1.0.1
        b.back_body = b.model.view.header;
        b.back_att = -1;
        for (uint32_t a = 0; a < b.model.view.header->attachments.count && b.back_att < 0; ++a)
            if (strcasecmp(b.model.view.str(b.model.view.attachments[a].name), "medkit") == 0 && b.model.view.attachments[a].bone >= 0) b.back_att = static_cast<int>(a);
    }
    b.back_ok = b.back_att >= 0;
    if (b.back_ok) {
        const vchrfmt::VchrAttachment& at = b.model.view.attachments[b.back_att];
        float w[12];
        anim::mul34(scratch.world + at.bone * 12, at.local, w);
        for (int k = 0; k < 3; ++k) b.back[k] = w[k * 4 + 3] - m[k * 4 + 3];
        // v1.1.0 [Data] dieselcan.mdl's first sequence turns its one bone by (0.5 -0.5 0.5 0.5), a quarter round Z from the pose its
        // vertices are in: so its flat side lies against the back.
        for (int k = 0; k < 4 && back_can_ >= 0; ++k)
            for (int r = 0; r < 3; ++r) {
                float* o = b.can_skin + k * 12 + r * 4;
                o[0] = w[r * 4 + 1], o[1] = -w[r * 4], o[2] = w[r * 4 + 2], o[3] = w[r * 4 + 3];
            }
    }
    b.model.face.moved = b.model.face.ok() && b.face.ok() && b.face.moved();
    if (b.model.face.moved) {  // v0.63.0
        b.model.reset_face();
        b.face.apply(reinterpret_cast<uint8_t*>(b.model.face.cur.data()), sizeof(vchrfmt::VchrVertex), offsetof(vchrfmt::VchrVertex, pos),
                     offsetof(vchrfmt::VchrVertex, normal), b.model.face.to.data());
    }
    // The gun, bone-merged ([SDK] EF_BONEMERGE): its bones follow the survivor's bones of the
    // same name (ValveBiped.weapon_bone and its parents).
    if (drawn_gun_[i] >= 0) {
        const render::CharacterModel& gm = guns_[drawn_gun_[i]];
        const float* world = scratch.world;
        // v0.54.3: the name match, once per gun and body (it was redone for every bone, every
        // frame). The first survivor bone whose name equals the gun bone's, ignoring case.
        if (b.merge_gun != drawn_gun_[i] || b.merge_body != b.model.view.header) {
            const uint32_t ng = gm.view.header->bones.count, ns = b.model.view.header->bones.count;
            for (uint32_t gb = 0; gb < ng && gb < render::kMaxSkinBones; ++gb) {
                const char* gn = gm.view.str(gm.view.bones[gb].name);
                int sb = -1;
                for (uint32_t k = 0; k < ns && sb < 0; ++k)
                    if (strcasecmp(gn, b.model.view.str(b.model.view.bones[k].name)) == 0) sb = static_cast<int>(k);
                b.merge_map[gb] = static_cast<int16_t>(sb);
            }
            b.laser_att = -1;
            for (uint32_t a = 0; a < gm.view.header->attachments.count && b.laser_att < 0; ++a)
                if (strcasecmp(gm.view.str(gm.view.attachments[a].name), "flashlight") == 0 && gm.view.attachments[a].bone >= 0)
                    b.laser_att = static_cast<int>(a);
            static const char* const kPoints[2] = {"muzzle_flash", "shell"};
            for (int w = 0; w < 2; ++w) {
                b.point_att[w] = -1;
                for (uint32_t a = 0; a < gm.view.header->attachments.count && b.point_att[w] < 0; ++a)
                    if (strcasecmp(gm.view.str(gm.view.attachments[a].name), kPoints[w]) == 0 && gm.view.attachments[a].bone >= 0) b.point_att[w] = static_cast<int>(a);
            }
            b.merge_gun = drawn_gun_[i];
            b.merge_body = b.model.view.header;
        }
        // v0.48: a bone the survivor lacks (the clip, the bolt, an extra root such as
        // ValveBiped.sg553) hangs off its own parent in its bind pose ([SDK] bone merge only
        // moves the bones whose names match). Before, those parts were drawn at the feet.
        float* gw = wgun_[worker];
        for (uint32_t gb = 0; gb < gm.view.header->bones.count; ++gb) {
            const vchrfmt::VchrBone& bn = gm.view.bones[gb];
            const int sb = b.merge_map[gb];
            if (sb >= 0) {
                memcpy(gw + gb * 12, world + sb * 12, 12 * sizeof(float));
            } else {
                float local[12];
                bone_local(bn.quat, bn.pos, local);
                const bool parent_ok = bn.parent >= 0 && static_cast<uint32_t>(bn.parent) < gb;
                anim::mul34(parent_ok ? gw + bn.parent * 12 : m, local, gw + gb * 12);
            }
        }
        // An unmatched root whose children are merged (ValveBiped.sg553 above weapon_bone):
        // place it from its child, so a mesh weighted to it goes with the gun.
        for (uint32_t gb = 0; gb < gm.view.header->bones.count; ++gb) {
            const vchrfmt::VchrBone& bn = gm.view.bones[gb];
            if (bn.parent >= 0) continue;
            for (uint32_t c = gb + 1; c < gm.view.header->bones.count; ++c) {
                const vchrfmt::VchrBone& cb = gm.view.bones[c];
                if (cb.parent != static_cast<int32_t>(gb)) continue;
                if (b.merge_map[c] < 0) continue;
                // root = child_world x inverse(child_local)
                float local[12], inv[12];
                bone_local(cb.quat, cb.pos, local);
                invert34(local, inv);
                anim::mul34(gw + c * 12, inv, gw + gb * 12);
                // its other unmatched descendants follow again
                for (uint32_t d = gb + 1; d < gm.view.header->bones.count; ++d) {
                    const vchrfmt::VchrBone& db = gm.view.bones[d];
                    const bool merged = b.merge_map[d] >= 0;
                    if (merged || db.parent < 0) continue;
                    float l2[12];
                    bone_local(db.quat, db.pos, l2);
                    anim::mul34(gw + db.parent * 12, l2, gw + d * 12);
                }
                break;
            }
        }
        for (uint32_t gb = 0; gb < gm.view.header->bones.count; ++gb)
            anim::mul34(gw + gb * 12, gm.view.bones[gb].pose_to_bone, b.gun_skin + gb * 12);
        b.laser_ok = b.laser_att >= 0;
        if (b.laser_ok) {
            const vchrfmt::VchrAttachment& la = gm.view.attachments[b.laser_att];
            anim::mul34(gw + la.bone * 12, la.local, b.laser_m);
        }
        for (int w = 0; w < 2; ++w) {
            b.point_ok[w] = b.point_att[w] >= 0;
            if (!b.point_ok[w]) continue;
            const vchrfmt::VchrAttachment& pa = gm.view.attachments[b.point_att[w]];
            anim::mul34(gw + pa.bone * 12, pa.local, b.point_m[w]);
        }
    } else {
        b.laser_ok = b.point_ok[0] = b.point_ok[1] = false;
    }
    pose_work_ms_[worker] += (plat::now_us() - t0) / 1000.0;
}

void SurvivorBots::find_goal(const navm::NavMesh& nav) {
    goal_nav_ = &nav;
    // v0.66.0 [Bin] what the flow is measured to. v0.67.0 nothing is guessed any more where it cannot be reached: in
    // C1M4 the guess was some "saferoom" on the ground floor, and near it the bots left the player at the lift.
    goal_area_ = nav.goal();
    for (Bot& b : bots_) b.far_end = -1, b.far_end_look = 0;
    exit_area_ = nav.exit() >= 0 && nav.has_flow(nav.exit()) ? nav.exit() : -1;
    if (goal_area_ >= 0) nav.middle(goal_area_, goal_pos_);
    if (exit_area_ >= 0) nav.middle(exit_area_, exit_pos_);
    LOGI("bots: the map's end at nav area %d (flow %.0f)%s", goal_area_, nav.flow(goal_area_), exit_area_ >= 0 ? ", a saferoom" : "");
    rescue_area_ = nav.rescue_area();  // v0.66.3
    meet_area_ = nav.rescue_wait(rescue_area_);
    if (rescue_area_ >= 0) {
        nav.middle(rescue_area_, rescue_pos_);
        if (meet_area_ >= 0) nav.middle(meet_area_, meet_pos_);
        LOGI("bots: the rescue is boarded at nav area %d (%.0f %.0f %.0f), waited for at %d (%.0f %.0f %.0f)", rescue_area_, rescue_pos_[0], rescue_pos_[1],
             rescue_pos_[2], meet_area_, meet_pos_[0], meet_pos_[1], meet_pos_[2]);
    }
}

// v0.48: [Bin] a battle station: an area of the arena (FINALE or BATTLEFIELD) within
// sb_max_battlestation_range_from_human (750) of the human, not taken by another bot, the
// nearest to the human. The station is chosen again only once the human has held a spot for
// sb_battlestation_human_hold_time (4 s), and dropped when the human is past
// sb_battlestation_give_up_range_from_human (1500).
void SurvivorBots::pick_station(int i, const navm::NavMesh& nav, const float human[3]) {
    Bot& b = bots_[i];
    auto centre = [&](int a, float out[3]) {
        const vnavfmt::VnavArea& r = nav.area(a);
        out[0] = (r.x0 + r.x1) * 0.5f;
        out[1] = (r.y0 + r.y1) * 0.5f;
        out[2] = nav.height(a, out[0], out[1]);
    };
    float c[3];
    if (b.station >= 0) {
        centre(b.station, c);
        const float d = dist3(c, human);
        if (d > tune_.battlestation_give_up_range) b.station = -1;
        // v0.66.3 [Bin] 0x103bb8f0: one it is still on its way to: also when it is taken, burns, is closed to the
        // team, or lies farther from the human than one is looked for.
        else if (team_[i + 1].area != b.station) {
            bool gone = d > tune_.max_range_from_human || nav.blocked(b.station, navm::NavMesh::kSurvivors) || (way_cost_.burns && burns(b.station));
            for (int k = 0; k < count_ && !gone; ++k) gone = k != i && bots_[k].station == b.station;
            if (gone) b.station = -1;
        }
    }
    if (b.station >= 0 && clock_ - human_still_since_ < tune_.battlestation_hold_time) return;
    const uint32_t arena = navm::kNavFinale | navm::kNavBattlefield;
    int best = -1;
    float bd = tune_.max_range_from_human;
    for (uint32_t a = 0; a < nav.area_count(); ++a) {
        if (!(nav.spawn_attr(static_cast<int>(a)) & arena)) continue;
        bool taken = false;
        for (int k = 0; k < count_ && !taken; ++k) taken = k != i && bots_[k].station == static_cast<int>(a);
        if (taken) continue;
        centre(static_cast<int>(a), c);
        const float d = dist3(c, human);
        if (d < bd) {
            bd = d;
            best = static_cast<int>(a);
        }
    }
    if (best >= 0) b.station = best;
}

const char* SurvivorBots::phase_name(int k) {
    static const char* const kNames[kPhaseCount] = {"pre", "react", "targets", "goals", "steer", "act", "animate", "pose"};
    return k >= 0 && k < kPhaseCount ? kNames[k] : "?";
}

void SurvivorBots::phase(int k) {
    const uint64_t now = plat::now_us();
    if (phase_ < kPhaseCount) phase_ms_[phase_] += (now - phase_t_) / 1000.0;
    phase_ = k;
    phase_t_ = now;
}

double SurvivorBots::take_pose_work_ms() {
    settle();
    double t = 0;
    for (double& w : pose_work_ms_) {
        t += w;
        w = 0;
    }
    return t;
}

void SurvivorBots::take_phase_ms(double out[kPhaseCount]) {
    for (int k = 0; k < kPhaseCount; ++k) {
        out[k] = phase_ms_[k];
        phase_ms_[k] = 0;
    }
}

void SurvivorBots::update(float dt, const Context& c, std::vector<Event>* events) {
    settle();
    clock_ += dt;
    flights_.clear();
    if (!c.world || !c.human) return;
    phase(kPhasePre);  // v0.54.2
    foresee(c);  // v1.1.0
    watch_team(c, dt);  // v0.65.0
    if (c.human_flashlight) lit_at_ = clock_;
    // v0.48: [Bin] sb_battlestation_human_hold_time: how long the human has held one spot
    // ([Ours] within 64 units).
    if (dist3(c.human->mv.pos, human_anchor_) > 64.f) {
        memcpy(human_anchor_, c.human->mv.pos, sizeof human_anchor_);
        human_still_since_ = clock_;
    }
    // v0.48: orphans. [Bin] (0x1034da40) every half second each survivor looks for a teammate in sight within
    // sb_neighbor_range; one that has seen none for sb_min_orphan_time_to_cover (1 s) is covered by the closest bot,
    // its survivor character number breaking ties (0x103a7060).
    if (clock_ >= alone_look_) {
        alone_look_ = clock_ + 0.5f;
        for (int s = 0; s <= count_; ++s) {
            Survivor& t = team_[s];
            bool near = !t.here;
            for (int o = 0; o <= count_ && !near; ++o)
                near = o != s && team_[o].here && dist3(t.feet, team_[o].feet) < tune_.neighbor_range && clear_line(c, t.eye, team_[o].eye);
            if (near) t.alone_since = -1;
            else if (t.alone_since < 0) t.alone_since = clock_;
        }
    }
    for (int k = 0; k < kMax; ++k) orphan_of_[k] = -2;
    for (int s = 0; s <= count_; ++s) {
        const Survivor& t = team_[s];
        if (!t.here || t.alone_since < 0 || clock_ - t.alone_since <= tune_.min_orphan_time) continue;
        int best = -1;
        float bd = 1e30f;
        for (int k = 0; k < count_; ++k) {
            if (k + 1 == s || !team_[k + 1].here || bots_[k].p.life != player::Life::Alive) continue;
            const float d = dist3(team_[k + 1].feet, t.feet) + static_cast<float>(bots_[k].character);
            if (d < bd) bd = d, best = k;
        }
        if (best >= 0 && orphan_of_[best] == -2) orphan_of_[best] = s - 1;
    }
    now_ = &c;
    ways_of_the_map(c);  // v0.66.3
    for (int i = 0; i < count_; ++i) {
        if (!bots_[i].ok || !bots_[i].shown) continue;
        if (bots_[i].control == Control::Puppet) {
            // v0.61.0 a client: where the host says, as the host says.
            Bot& b = bots_[i];
            // v0.62.5 where the host had it at the time shown (between two snapshots).
            NetState n;
            if (!b.has_net || !net_at(b, &n)) continue;
            memcpy(b.p.mv.pos, n.pos, 12);
            memcpy(b.p.mv.vel, n.vel, 12);
            b.p.mv.ducked = n.ducked;
            b.p.mv.on_ground = n.on_ground;
            b.p.yaw = b.aim_yaw = n.yaw;
            b.p.pitch = b.aim_pitch = n.pitch;
            b.p.life = n.life;
            b.p.health = n.health;
            b.p.temp_health = n.temp_health;
            b.p.incap_health = n.incap_health;
            b.p.incap_count = n.incap_count;
            hang_as_told(b.p, n.hanging, n.pos, n.yaw);  // v0.65.0
            b.p.hang.falling = n.life == player::Life::Alive && !n.on_ground && n.health <= 1.f && n.temp_health <= 0.f;
            set_net_lifted(i, n.helped);
            // v1.0.7 in the hands of a special, thrown, getting up or stumbling, as on the host (NetGame::show_holds): until
            // now it stood there in its ordinary pose.
            demo::InfectedCrowd::PinInfo held;
            const bool pinned = b.p.life != player::Life::Dead && c.crowd && c.crowd->pin_of(i, &held);
            hold_of(b.p, pinned ? &held : nullptr, &b.held_as);
            float push[2], sv[2];
            const bool stumbles = !b.held_as.act[0] && !b.p.hang.on && b.p.life == player::Life::Alive && c.crowd && c.crowd->staggered(i, push);
            stumble(i, b.p, gun(b).kind, stumbles ? push : nullptr, dt, sv, &b.held_as);
            continue;
        }
        think(i, dt, c, events);
    }
    // v0.54.4: each bot's animation advanced here, then all of them posed at once on the job
    // workers (each bot's pose touches only that bot): the same results as one after another.
    // v1.0.6 And without waiting for it: see settle().
    // v0.62.6 how the other players' survivors moved on screen (NetMotion).
    for (int i = 0; i < count_; ++i) {
        Bot& b = bots_[i];
        if (!b.ok || !b.shown || (b.control != Control::Puppet && b.control != Control::Remote) || !b.has_net) {
            b.shown_once = false;
            continue;
        }
        if (b.shown_once) {
            const float d[3] = {b.p.mv.pos[0] - b.shown_pos[0], b.p.mv.pos[1] - b.shown_pos[1], b.p.mv.pos[2] - b.shown_pos[2]};
            const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            const float along = d[0] * b.p.mv.vel[0] + d[1] * b.p.mv.vel[1];
            if (len > 1.f && along < 0.f) {
                ++motion_.back_steps;
                if (len > motion_.worst_back) motion_.worst_back = len;
            }
            // v0.62.7 uneven: moving (half a unit or more due this frame), the step across the
            // ground under half or over one and a half times what its velocity gives (at any
            // frame rate: 0.62.6 counted only steps 4 units off, under a whole frame's walk at 60).
            const float due = sqrtf(b.p.mv.vel[0] * b.p.mv.vel[0] + b.p.mv.vel[1] * b.p.mv.vel[1]) * dt;
            if (due >= 0.5f) {
                const float got = sqrtf(d[0] * d[0] + d[1] * d[1]);
                if (got < due * 0.5f || got > due * 1.5f) ++motion_.uneven;
            }
            // Up then down (or down then up), and one way then the other in its facing.
            if (fabsf(d[2]) > 0.25f && fabsf(b.shown_dz) > 0.25f && (d[2] > 0) != (b.shown_dz > 0)) {
                ++motion_.z_flips;
                motion_.worst_z = fmaxf(motion_.worst_z, fabsf(d[2]));
            }
            const float dyaw = fmodf(b.p.yaw - b.shown_yaw + 540.f, 360.f) - 180.f;
            if (fabsf(dyaw) > 0.5f && fabsf(b.shown_dyaw) > 0.5f && (dyaw > 0) != (b.shown_dyaw > 0)) {
                ++motion_.yaw_flips;
                motion_.worst_yaw = fmaxf(motion_.worst_yaw, fabsf(dyaw));
            }
            b.shown_dz = d[2];
            b.shown_dyaw = dyaw;
            ++motion_.frames;
        } else {
            b.shown_dz = b.shown_dyaw = 0;
        }
        memcpy(b.shown_pos, b.p.mv.pos, sizeof b.shown_pos);
        b.shown_yaw = b.p.yaw;
        b.shown_once = true;
    }
    phase(kPhaseAnimate);
    int n = 0;
    for (int i = 0; i < count_; ++i)
        if (bots_[i].ok && bots_[i].shown) {
            advance_anim(i, dt, events);
            posing_[n++] = i;
        }
    int all = n;
    for (int k = 0; k <= kMax; ++k)  // v1.0.6
        if (waiting_[k].on && bots_[k].ok) {
            advance_waiting(k, dt);
            posing_[all++] = kMax + 1 + k;
        }
    phase(kPhasePose);
    const bool parallel = jobs_ && all > 0;
    if (parallel) {
        jobs_->start(all, pose_job, this);
        posing_now_ = true;
    } else {
        for (int k = 0; k < all; ++k) pose_job(this, k, 0);
    }
    phase(kPhaseCount);
    if (parallel && pose_check_left_ > 0) {  // v0.54.4: the workers' poses against this thread's
        --pose_check_left_;
        settle();
        const double keep = pose_work_ms_[0];
        static float skin[render::kMaxSkinBones * 12], gun[render::kMaxSkinBones * 12];
        for (int k = 0; k < n; ++k) {
            Bot& b = bots_[posing_[k]];
            const size_t nb = b.model.view.header->bones.count * 12 * sizeof(float);
            const int gi = drawn_gun_[posing_[k]];
            const size_t ng = gi >= 0 ? guns_[gi].view.header->bones.count * 12 * sizeof(float) : 0;
            memcpy(skin, b.skin, nb);
            memcpy(gun, b.gun_skin, ng);
            pose_bot(posing_[k], 0);
            ++pose_check_poses_;
            if (memcmp(skin, b.skin, nb) == 0 && memcmp(gun, b.gun_skin, ng) == 0) ++pose_check_same_;
        }
        pose_work_ms_[0] = keep;
        if (pose_check_left_ == 0)
            LOGI("bots: posing on %d job workers checked against the main thread: %u of %u poses identical", jobs_->active(),
                 pose_check_same_, pose_check_poses_);
    }
}

// v0.61.0 [Ours] a client's movement, checked: it may go no faster than 1000 units/s (above
// any survivor's speed; a Tank's throw is the host's own) plus a 64-unit allowance for jitter,
// and never through the world (the hull is swept from where the body is). Its look and stance
// are taken as they come.
bool SurvivorBots::net_at(const Bot& b, NetState* out) const {
    const auto& h = b.hist;
    if (h.size() == 0) return false;
    int a, z;
    float f;
    h.around(b.net_show, &a, &z, &f);
    const NetState& s0 = h.at(a);
    const NetState& s1 = h.at(z);
    *out = h.newest();  // its life, health and weapon: the newest word
    for (int k = 0; k < 3; ++k) {
        out->pos[k] = s0.pos[k] + (s1.pos[k] - s0.pos[k]) * f;
        out->vel[k] = s0.vel[k] + (s1.vel[k] - s0.vel[k]) * f;
    }
    out->yaw = netinterp::lerp_angle(s0.yaw, s1.yaw, f);
    out->pitch = s0.pitch + (s1.pitch - s0.pitch) * f;
    out->ducked = f < 0.5f ? s0.ducked : s1.ducked;
    out->on_ground = f < 0.5f ? s0.on_ground : s1.on_ground;
    // Past the newest (a snapshot late): carried on by its velocity, for 0.1 s at most [Ours].
    if (a == z && a == h.size() - 1 && b.net_show > s0.t) {
        const float ahead = static_cast<float>(b.net_show - s0.t < 0.1 ? b.net_show - s0.t : 0.1);
        for (int k = 0; k < 3; ++k) out->pos[k] += s0.vel[k] * ahead;
    }
    return true;
}

void SurvivorBots::follow_net(Bot& b, const Context& c, float dt) {
    (void)dt;
    player::Player& p = b.p;
    if (!b.has_net) return;
    coll::Trace tr;
    float hmax[3] = {p.mp.hull_maxs[0], p.mp.hull_maxs[1], move::hull_height(p.mv, p.mp)};
    // v0.62.6 each of the client's places checked once, as it comes, from the last one checked:
    // no further than 1000 units/s for the time between them plus 64; where its hull fits there,
    // there (v0.62.1: a straight sweep stopped at every stair step and ledge); else as far as the
    // sweep from the last goes. Checking the place shown each frame instead (0.62.5) failed
    // whenever the point between two places cut a stair's edge or a corner, and the body jumped
    // between the client's place and a sweep's end, frame after frame: seen twice over.
    auto fits = [&](const float at[3]) {
        c.world->trace(at, at, p.mp.hull_mins, hmax, p.mp.mask, &tr);
        return !tr.start_solid && !tr.all_solid;
    };
    auto sweep = [&](const float a[3], const float z[3], float end[3]) {
        c.world->trace(a, z, p.mp.hull_mins, hmax, p.mp.mask, &tr);
        if (tr.start_solid) return false;
        memcpy(end, tr.end, 12);
        return true;
    };
    // v0.65.0 the host has just put it somewhere (pulled up, let go of an edge): what the client
    // sent before it knew is passed over.
    if (clock_ < b.net_put_until) {
        const float* at = b.hist.size() > 0 ? b.hist.newest().pos : b.net_put;
        if (b.hist.size() == 0 || dist3(at, p.mv.pos) > 48.f) return;
        b.net_put_until = 0;
        b.net_checked = false;
        while (b.hist.size() > 1) b.hist.drop_oldest();
        b.net_air = false;
    }
    for (int k = 0; k < b.hist.size(); ++k) {
        NetState& s = b.hist.at(k);
        if (b.net_checked && s.t <= b.net_checked_t) continue;
        // v0.65.0 how fast it landed: its last word in the air, and the rest of the way down.
        if (b.net_air && s.on_ground) b.landed = fmaxf(b.landed, sqrtf(b.net_down * b.net_down + 2.f * p.mp.gravity * fmaxf(b.net_z - s.pos[2], 0.f)));
        b.net_air = !s.on_ground;
        b.net_down = fmaxf(-s.vel[2], 0.f);
        b.net_z = s.pos[2];
        const float* from = b.net_checked ? b.net_checked_pos : p.mv.pos;
        float to[3];
        memcpy(to, s.pos, sizeof to);
        netinterp::check_place(from, to, b.net_checked ? s.t - b.net_checked_t : 0.0, !b.net_checked, fits, sweep);
        memcpy(s.pos, to, sizeof s.pos);
        memcpy(b.net_checked_pos, to, sizeof to);
        b.net_checked_t = s.t;
        b.net_checked = true;
    }
    NetState n;  // v0.62.5 where the client had it at the time shown, between two of its places
    if (!net_at(b, &n)) return;
    if (b.net_show > b.hist.newest().t) {
        // Carried on past the newest (net_at): swept from that checked place, never through the world.
        c.world->trace(b.hist.newest().pos, n.pos, p.mp.hull_mins, hmax, p.mp.mask, &tr);
        memcpy(p.mv.pos, tr.start_solid ? b.hist.newest().pos : tr.end, sizeof p.mv.pos);
    } else {
        memcpy(p.mv.pos, n.pos, sizeof p.mv.pos);
    }
    memcpy(p.mv.vel, n.vel, sizeof p.mv.vel);
    p.mv.ducked = n.ducked;
    p.mv.on_ground = n.on_ground;
    p.yaw = b.aim_yaw = n.yaw;
    p.pitch = b.aim_pitch = n.pitch;
}

// v0.65.0 the host moved a survivor played on another Vita: it stays there until that Vita has it
// there too, a second at the most.
void SurvivorBots::put_by_host(Bot& b) {
    if (b.control != Control::Remote) return;
    memcpy(b.net_put, b.p.mv.pos, sizeof b.net_put);
    b.net_put_until = clock_ + 1.f;
    b.landed = 0;
}

void SurvivorBots::revive(int i, const coll::World& w, const navm::NavMesh* nav) {
    if (i < 0 || i >= count_) return;
    Bot& b = bots_[i];
    player::revive(b.p, &w, nav);
    b.was = b.p.life;
    put_by_host(b);
}

void SurvivorBots::hang_as_told(player::Player& p, bool on, const float at[3], float yaw) {
    if (!on) {
        p.hang.on = false;
        return;
    }
    const float yr = yaw * kDeg;
    ledge::Hold h;
    h.normal[0] = -cosf(yr);
    h.normal[1] = -sinf(yr);
    memcpy(h.hang, at, sizeof h.hang);
    memcpy(h.drop, at, sizeof h.drop);
    for (int k = 0; k < 2; ++k) h.stand[k] = at[k] - h.normal[k] * 32.f;
    h.stand[2] = at[2] + p.mp.hull_maxs[2];
    p.hang.on = true;
    p.hang.hold = h;
    p.hang.check = p.drain_in = 1e9f;  // the host decides
}

void SurvivorBots::lift_point(const player::Player& p, float out[3]) {
    memcpy(out, p.mv.pos, 3 * sizeof(float));
    if (!p.hang.on) {
        out[2] += player::eye_height(p) * 0.5f;
        return;
    }
    const ledge::Hold& h = p.hang.hold;
    for (int k = 0; k < 3; ++k) out[k] = h.hang[k] - h.normal[k] * 32.f;
    out[2] += p.tune.ledge_eye_height;
}

int SurvivorBots::down_in_use(const float eye[3], const float fwd[3], int self, const coll::World& w, const player::Player* human) const {
    int best = sbot::kNobody;
    float cos_best = 0.85f;
    for (int id = -1; id < count_; ++id) {
        if (id == self || (id >= 0 && (!bots_[id].ok || !bots_[id].shown)) || (id < 0 && !human)) continue;
        const player::Player& p = id < 0 ? *human : bots_[id].p;
        if (p.life != player::Life::Incapacitated || team_[id + 1].by != special::Class::None) continue;  // v0.66.0 and free
        float at[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + 1.f};
        if (p.hang.on) at[2] += p.mp.eye_height;  // [Bin] a standing eye higher
        const float d[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
        const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (l >= 96.f || l < 1.f) continue;  // [Bin] player_incap_use_radius
        const float dot = (d[0] * fwd[0] + d[1] * fwd[1] + d[2] * fwd[2]) / l;
        if (dot <= cos_best) continue;
        if (!w.clear(at, eye, vmapfmt::MASK_SOLID, true)) continue;
        cos_best = dot;
        best = id;
    }
    return best;
}

void SurvivorBots::flinch(int who) {
    settle();
    Bot& b = bots_[who < 0 ? kSelf : who];
    if (!b.ok || b.p.life == player::Life::Dead) return;
    // [Bin] not again before the last one is half done.
    if (b.anim.aside_active() && b.anim.aside_cycle() < 0.5f) return;
    b.anim.play_aside(find_act(b, b.p.hang.on ? "ACT_TERROR_FLINCH_LEDGE" : "ACT_TERROR_FLINCH"));
}

void SurvivorBots::eye(int i, float out[3]) const {
    const player::Player& p = bots_[i].p;
    out[0] = p.mv.pos[0];
    out[1] = p.mv.pos[1];
    out[2] = p.mv.pos[2] + player::eye_height(p);
}

void SurvivorBots::forward(int i, float out[3]) const {
    const float yr = bots_[i].aim_yaw * kDeg, pr = bots_[i].aim_pitch * kDeg;
    out[0] = cosf(pr) * cosf(yr);
    out[1] = cosf(pr) * sinf(yr);
    out[2] = -sinf(pr);
}

void SurvivorBots::place(int i, const float feet[3], float yaw, bool hide_gun, const coll::World& w) {
    settle();
    if (i < 0 || i >= count_ || !bots_[i].ok) return;
    Bot& b = bots_[i];
    player::spawn(b.p, feet, yaw, w);
    b.aim_yaw = yaw;
    b.aim_pitch = 0;
    b.hide_gun = hide_gun;
    b.target = -1;
    forget(b, yaw);  // v0.65.0
}

void SurvivorBots::pose_job(void* self, int index, int worker) {
    SurvivorBots* sb = static_cast<SurvivorBots*>(self);
    const int i = sb->posing_[index];
    if (i <= kMax) sb->pose_bot(i, worker);
    else sb->pose_waiting(i - kMax - 1, worker);
}

// ---- v1.0.6 waiting in a rescue closet ----

void SurvivorBots::wait_at(int who, const float feet[3], float yaw) {
    settle();
    const int k = who < 0 ? kSelf : who;
    if (k > kMax || (who >= 0 && who >= count_)) return;
    Bot& b = bots_[k];
    Waiting& w = waiting_[k];
    memcpy(w.feet, feet, sizeof w.feet);
    w.yaw = yaw;
    if (w.on || !b.ok) return;
    w.on = true;
    w.anim.reset(&b.rig);
    const char* act = "ACT_CALL_FOR_RESCUE";
    for (int i = 0; i < b.lib_count; ++i) b.libs[i].want(&act, 1);  // read before the first frame that shows it
}

void SurvivorBots::wait_over(int who) {
    settle();
    const int k = who < 0 ? kSelf : who;
    if (k <= kMax) waiting_[k].on = false;
}

bool SurvivorBots::waits(int who, float feet[3], float* yaw) const {
    const int k = who < 0 ? kSelf : who;
    if (k > kMax || !waiting_[k].on) return false;
    if (feet) memcpy(feet, waiting_[k].feet, sizeof waiting_[k].feet);
    if (yaw) *yaw = waiting_[k].yaw;
    return true;
}

void SurvivorBots::advance_waiting(int k, float dt) {
    Bot& b = bots_[k];
    Waiting& w = waiting_[k];
    if (!w.anim.current().valid() || w.anim.finished()) w.anim.play(find_act(b, "ACT_CALL_FOR_RESCUE"));
    w.anim.advance(dt, nullptr);
    model_matrix(w.feet, w.yaw, w.world_m);
}

void SurvivorBots::pose_waiting(int k, int worker) {
    Waiting& w = waiting_[k];
    const render::CharacterModel& m = bots_[k].model;
    light_body(m, w.world_m, w.yaw, w.cube);
    w.anim.pose(&wpose_[worker], &wscratch_[worker]);
    w.loose.now = clock_;
    anim::skin_matrices(m.view, wpose_[worker], w.world_m, w.skin, &wscratch_[worker], &w.loose);
}

void SurvivorBots::lose(int i, std::vector<items::Held>* fall) {
    if (i >= 0 && i < count_ && cat_) bots_[i].inv.die(*cat_, fall);
}

void SurvivorBots::rescued(int i, const float feet[3], float yaw, bool bare, const coll::World& w) {
    settle();
    if (i < 0 || i >= count_ || !bots_[i].ok || !cat_) return;
    Bot& b = bots_[i];
    const items::Inventory had = b.inv;
    const Control by = b.control;
    const bool witch = b.p.witch_always_kills;
    place(b, feet, yaw, w);
    b.p.witch_always_kills = witch;
    b.control = by;
    b.inv = had;
    b.inv.rescued(*cat_, bare);
    put_by_host(b);
}

void SurvivorBots::changes_hands(int i) {
    settle();
    if (i < 0 || i >= count_ || !bots_[i].ok) return;
    Bot& b = bots_[i];
    if (b.control == Control::Brain) finish(i, "a player takes over");
    b.p.sawing = false;
    b.aim_yaw = b.p.yaw;
    b.aim_pitch = b.p.pitch;
    idle(b, b.p.yaw);
}

void SurvivorBots::set_things(int i, const items::Inventory::Whole& w) {
    if (i >= 0 && i < count_ && bots_[i].ok) bots_[i].inv.set_whole(w);
}

bool SurvivorBots::put_down(int i, items::Held* out) {
    if (i < 0 || i >= count_) return false;
    items::Inventory& inv = bots_[i].inv;
    items::Held& arms = inv.slot(items::kCarried);
    if (!arms.kind) return false;
    *out = arms;
    items::Held same;
    if (!inv.select(items::kPrimary, &same)) inv.select(items::kSecondary, &same);
    arms = items::Held();
    return true;
}

bool SurvivorBots::drawn_waiting(int who, Drawn* out) const {
    const int k = who < 0 ? kSelf : who;
    if (k > kMax || !waiting_[k].on || !bots_[k].ok) return false;
    settle();
    *out = Drawn();
    out->body = &bots_[k].model;
    out->skin = waiting_[k].skin;
    return true;
}

// v0.66.4 [Data] each survivor's model says where the game takes its light (studiohdr illumposition), and that
// it wants the raised ambient light (special::light_point). It was the body's middle.
void SurvivorBots::light_body(const render::CharacterModel& m, const float world[12], float yaw, float cube[6][3]) {
    const float feet[3] = {world[3], world[7], world[11]};
    struct Point {
        const char* model;
        float at[3];
    };
    static const Point kPoints[] = {{"survivor_gambler", {3.6f, 0.1f, 36.3f}},    {"survivor_producer", {-2.5f, -0.6f, 32.5f}},
                                    {"survivor_coach", {-0.2f, -0.3f, 37.5f}},    {"survivor_mechanic", {-0.3f, -1.4f, 34.7f}},
                                    {"survivor_namvet", {-0.2f, -0.4f, 36.1f}},   {"survivor_teenangst", {0.9f, 0, 33.4f}},
                                    {"survivor_manager", {1.3f, -1.8f, 37.6f}},   {"survivor_biker", {-0.1f, -2.4f, 38.2f}}};
    const float middle[3] = {feet[0], feet[1], feet[2] + 36.f};
    float at[3] = {feet[0], feet[1], feet[2] + 36.f};
    for (const Point& p : kPoints) {
        if (strncmp(m.name, p.model, strlen(p.model)) != 0) continue;
        const float a = yaw * kDeg, s = sinf(a), c = cosf(a);
        at[0] = feet[0] + p.at[0] * c - p.at[1] * s;
        at[1] = feet[1] + p.at[0] * s + p.at[1] * c;
        at[2] = feet[2] + p.at[2];
    }
    render::CharacterRenderer::light_cube(at, true, middle, cube);
}

bool SurvivorBots::drawn(int i, Drawn* out) const {
    if (i >= 0 ? !shown(i) || i == unseen : !self_shown_) return false;
    settle();
    const int k = i < 0 ? kSelf : i;
    const Bot& b = bots_[k];
    if (!b.ok) return false;
    out->body = &b.model;
    out->skin = b.skin;
    const bool gun = drawn_gun_[k] >= 0 && !b.hide_gun;
    out->gun = gun ? &guns_[drawn_gun_[k]] : nullptr;
    out->gun_skin = gun ? b.gun_skin : nullptr;
    return true;
}

// v1.0.6 [SDK] who is out of the view, or in no leaf that can be seen from the camera, is not drawn (as the infected: a box
// of 60 units each way round the middle, which holds one who lies, hangs or is thrown about too).
bool SurvivorBots::in_picture(const rmath::Mat4& vp, const float feet[3]) const {
    const float c[3] = {feet[0], feet[1], feet[2] + 36.f}, r = 60.f;
    if (!rmath::sphere_in_view(vp, c, r)) return false;
    const float mn[3] = {c[0] - r, c[1] - r, c[2] - r}, mx[3] = {c[0] + r, c[1] + r, c[2] + r};
    return !in_pvs_ || in_pvs_(pvs_ctx_, mn, mx);
}

void SurvivorBots::draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], render::CharacterDrawStats* stats) {
    if (!renderer_.ready() || (count_ == 0 && !self_shown_)) return;
    settle();
    renderer_.begin(vp, fog, fog_color);
    for (int i = 0; i < count_; ++i) {
        if (!bots_[i].ok || !bots_[i].shown || i == unseen || !in_picture(vp, bots_[i].p.mv.pos)) continue;
        renderer_.set_light(bots_[i].cube);
        bots_[i].model.upload_face();
        renderer_.draw(bots_[i].model, bots_[i].skin, 0, stats);
        if (drawn_gun_[i] >= 0 && !bots_[i].hide_gun) renderer_.draw(guns_[drawn_gun_[i]], bots_[i].gun_skin, 0, stats);
        if (back_can_ >= 0 && bots_[i].back_ok) renderer_.draw(guns_[back_can_], bots_[i].can_skin, 0, stats);
    }
    if (self_shown_ && bots_[kSelf].ok) {  // v0.51.1 the player's own survivor (third person)
        renderer_.set_light(bots_[kSelf].cube);
        bots_[kSelf].model.upload_face();
        renderer_.draw(bots_[kSelf].model, bots_[kSelf].skin, 0, stats);
        if (drawn_gun_[kSelf] >= 0) renderer_.draw(guns_[drawn_gun_[kSelf]], bots_[kSelf].gun_skin, 0, stats);
        if (back_can_ >= 0 && bots_[kSelf].back_ok) renderer_.draw(guns_[back_can_], bots_[kSelf].can_skin, 0, stats);
    }
    for (int k = 0; k <= kMax; ++k) {  // v1.0.6
        const Waiting& w = waiting_[k];
        if (!w.on || !bots_[k].ok || !in_picture(vp, w.feet)) continue;
        renderer_.set_light(w.cube);
        bots_[k].model.upload_face();
        renderer_.draw(bots_[k].model, w.skin, 0, stats);
    }
    renderer_.end();
}

int SurvivorBots::in_reach(const float eye[3], const float fwd[3], float range, player::Life life) const {
    int best = -1;
    float best_d = range;
    for (int i = 0; i < count_; ++i) {
        const Bot& b = bots_[i];
        if (!b.ok || !b.shown || b.p.life != life) continue;
        const float mid[3] = {b.p.mv.pos[0], b.p.mv.pos[1], b.p.mv.pos[2] + (life == player::Life::Alive ? 36.f : 12.f)};
        const float d[3] = {mid[0] - eye[0], mid[1] - eye[1], mid[2] - eye[2]};
        const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len > best_d || len < 1.f) continue;
        // [Bin] z_use_tolerance 0.82: within that cosine of the view.
        if ((d[0] * fwd[0] + d[1] * fwd[1] + d[2] * fwd[2]) / len < 0.82f) continue;
        best = i;
        best_d = len;
    }
    return best;
}

int SurvivorBots::trace(const float a[3], const float b[3], float* frac) const {
    const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len < 1.f) return -1;
    const float u[3] = {d[0] / len, d[1] / len, d[2] / len};
    int best = -1;
    float best_t = len;
    for (int i = 0; i < count_; ++i) {
        const Bot& bt = bots_[i];
        if (!bt.ok || !bt.shown || bt.p.life == player::Life::Dead) continue;
        const float* f = bt.p.mv.pos;
        const float top[3] = {f[0], f[1], f[2] + player::eye_height(bt.p)};
        const float t = ray_capsule(a, u, f, top, bt.p.mp.hull_maxs[0]);
        if (t >= 0 && t < best_t) {
            best_t = t;
            best = i;
        }
    }
    if (best >= 0) *frac = best_t / len;
    return best;
}

int SurvivorBots::mates(int self, const player::Player* human, player::Mate* out, int max) const {
    int n = 0;
    if (human && human->life != player::Life::Dead && n < max) out[n++] = {human->mv.pos, move::hull_height(human->mv, human->mp), false};
    for (int k = 0; k < count_ && n < max; ++k) {
        const Bot& o = bots_[k];
        if (k == self || !o.ok || !o.shown || o.p.life == player::Life::Dead) continue;
        const bool bot = o.control == Control::Brain || (o.control == Control::Puppet && !demo::survivor_has_player(o.name));
        out[n++] = {o.p.mv.pos, move::hull_height(o.p.mv, o.p.mp), bot};
    }
    return n;
}

int SurvivorBots::reviving_player(float* frac) const {
    for (int i = 0; i < count_; ++i)
        if (bots_[i].ok && bots_[i].help_who == -1 && bots_[i].help_for > 0) {
            if (frac) *frac = fminf(bots_[i].help_for / tune_.revive_duration, 1.f);
            return i;
        }
    return -1;
}

int SurvivorBots::character_number(const char* name) {
    static const char* const kChars[] = {"Gambler", "Producer", "Coach", "Mechanic", "NamVet", "TeenGirl", "Biker", "Manager"};
    for (int k = 0; k < 8; ++k)
        if (strcasecmp(name, kChars[k]) == 0) return k;
    return 0;
}

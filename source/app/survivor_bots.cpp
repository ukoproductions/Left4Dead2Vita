#include "survivor_bots.h"

#include "../game/bot_ladder.h"
#include "../game/inferno.h"
#include "../game/penetration.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <algorithm>

#include "../game/infected.h"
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
    count_ = 0;
    reload_count_ = 0;
    for (Bot& b : bots_) b.merge_gun = -1;  // v0.54.3: the gun indices are reused
}

int SurvivorBots::carry(Carried* out, int max) const {
    int n = 0;
    for (int i = 0; i < count_ && n < max; ++i) {
        const Bot& b = bots_[i];
        if (!b.ok) continue;
        Carried& c = out[n++];
        snprintf(c.name, sizeof c.name, "%s", b.name);
        c.inv = b.inv;
        c.inv.slot(items::kCarried) = items::Held();  // a carried prop stays behind
        c.health = b.p.health;
        c.incap_count = b.p.incap_count;
        c.alive = b.p.life == player::Life::Alive;
    }
    return n;
}

void SurvivorBots::restore(const Carried* in, int n) {
    for (int k = 0; k < n; ++k) {
        if (!in[k].alive) continue;  // [Ours] a bot down or dead at the end starts afresh
        for (int i = 0; i < count_; ++i) {
            Bot& b = bots_[i];
            if (strcmp(b.name, in[k].name) != 0) continue;
            b.inv = in[k].inv;
            if (!b.inv.slot(b.inv.active()).kind) {
                items::Held none;
                b.inv.select(items::kSecondary, &none);
            }
            b.p.health = in[k].health;
            b.p.incap_count = in[k].incap_count;
            b.reload_left = -1;
        }
    }
}

int SurvivorBots::gun_model(const items::Kind* k) {
    if (!k || k->world.empty()) return -1;
    for (int g = 0; g < gun_count_; ++g)
        if (strcmp(guns_[g].name, k->world.c_str()) == 0) return guns_[g].ok ? g : -1;
    if (gun_count_ == kMaxGuns) return -1;
    render::CharacterModel& m = guns_[gun_count_++];
    if (!m.load(data_dir_, k->world.c_str(), filter_, "pickups")) {
        snprintf(m.name, sizeof m.name, "%s", k->world.c_str());
        LOGI("bots: no pickups/%s.vchr: that gun is not drawn", k->world.c_str());
        return -1;
    }
    if (m.view.header->bones.count > render::kMaxSkinBones) {
        m.unload();
        snprintf(m.name, sizeof m.name, "%s", k->world.c_str());
        return -1;
    }
    return gun_count_ - 1;
}

int SurvivorBots::spawn(int n, const char* const* models, const char* const* names, const float (*feet)[3], const float* yaw,
                        const coll::World& w, const char* data_dir, render::TexFilter filter, const items::Catalog& cat) {
    cat_ = &cat;
    data_dir_ = data_dir;
    goal_nav_ = nullptr;  // v0.48: a new map: find its end saferoom again
    filter_ = filter;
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

bool SurvivorBots::load_body(Bot& b, const char* model) {
    b.merge_gun = -1;  // v0.54.3: a new body, a new bone-merge map
    if (!b.model.load(data_dir_, model, filter_)) {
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
    Bot& b = bots_[i < 0 ? kSelf : i];
    if (i < kMax && b.ok && b.face.ok()) b.face.play(scene, actor, at);
}

void SurvivorBots::stop_scene(int i) {
    if (i < kMax) bots_[i < 0 ? kSelf : i].face.stop();
}

void SurvivorBots::update_faces(float dt) {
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

void SurvivorBots::pose_self(const player::Player& p, const items::Inventory& inv, const char* act, float dt) {
    Bot& b = bots_[kSelf];
    if (!b.ok) return;
    b.p = p;
    b.inv = inv;
    b.aim_yaw = p.yaw;
    b.aim_pitch = p.pitch;
    snprintf(b.pin_act, sizeof b.pin_act, "%s", act ? act : "");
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

void SurvivorBots::held_activity(infected::Pin pin, bool moving, bool on_ground, char* act, size_t n) {
    using P = infected::Pin;
    const char* a = "";
    switch (pin) {
        case P::Pounce: a = "ACT_IDLE_POUNCED"; break;
        case P::Tongue: a = !on_ground ? "ACT_TERROR_HANGING_FROM_TONGUE" : moving ? "ACT_TERROR_DRAGGING_FROM_TONGUE" : "ACT_TERROR_CHOKING_TONGUE_GROUND"; break;
        case P::Choke: a = !on_ground ? "ACT_TERROR_HANGING_FROM_TONGUE" : "ACT_TERROR_STANDING_CHOKE_FROM_TONGUE"; break;
        case P::Ride: a = "ACT_TERROR_JOCKEY_RIDDEN"; break;
        case P::Carry: a = "ACT_TERROR_CARRIED"; break;
        case P::Pound: a = "ACT_TERROR_CHARGER_POUNDED"; break;
        default: break;
    }
    snprintf(act, n, "%s", a);
}

void SurvivorBots::flung_activity(const player::Player& p, char* act, size_t n) {
    snprintf(act, n, "%s", p.flung ? "ACT_TERROR_IDLE_FALL_FROM_TANKPUNCH" : p.getup > 0 ? "ACT_TERROR_TANKPUNCH_LAND" : "");
}

void SurvivorBots::place(Bot& b, const float feet[3], float yaw, const coll::World& w) {
    player::spawn(b.p, feet, yaw, w);
    if (cat_) b.inv.reset(*cat_);  // [Obs] every survivor starts a round with one pistol
    items::Held& g = gun(b);
    if (g.kind && g.state.clip < 0) g.state.clip = weapon::clip_cap(g.state, g.kind->gun);
    b.aim_yaw = yaw;
    b.aim_pitch = 0;
    b.reload_left = -1;
    b.spread = 0;
    b.next_shot = b.next_shove = 0;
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
    b.lonely_since = -1;
    b.path.count = 0;
    b.path_next = 0;
    b.repath_in = 0;
    b.stuck_for = b.unseen_far_for = b.blocked_for = b.progress_t = 0;
    b.progress_d = 1e30f;
    b.was = player::Life::Alive;
    b.act[0] = 0;
    memcpy(b.last_pos, b.p.mv.pos, sizeof b.last_pos);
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
    b.ahead = 0;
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
    return net::BodyAction::None;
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
    if (i < -1 || i >= count_) return false;
    const Bot& b = bots_[i < 0 ? kSelf : i];
    if (!b.ok || !b.laser_ok || b.hide_gun || (i < 0 ? !self_shown_ : !b.shown)) return false;
    for (int k = 0; k < 3; ++k) {
        pos[k] = b.laser_m[k * 4 + 3];
        fwd[k] = b.laser_m[k * 4];
    }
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
    Bot& b = bots_[i];
    const items::Held& g = gun(b);
    if (!g.kind || b.p.life == player::Life::Dead) return;
    team_[i + 1].combat.fired_at = clock_;  // v0.65.0
    ++motion_.gestures;  // v0.62.7
    b.anim.play_gesture(find_act(b, fire_act(b, g)));
}

anim::SeqRef SurvivorBots::find_act(Bot& b, const char* act) { return anim::select_weighted(b.rig, act, &b.rng); }

// v0.65.0 a pair of pistols fires them in turn.
const char* SurvivorBots::fire_act(Bot& b, const items::Held& g) {
    b.left_gun = g.state.dual && !b.left_gun;
    return g.kind->fire_act(g.state.dual, b.left_gun);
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
constexpr float kClimb = 48.f;
constexpr float kThink = 0.1f;       // [Bin] nb_update_frequency
constexpr float kWalkSpeed = 85.f;   // [Bin] a constant in CTerrorPlayer's walking speed

// Moves along a nav path toward `goal`: [Bin] sb_path_lookahead_range, the waypoint steered
// to is the farthest one within that range that the bot can walk straight to. `look`: this frame
// has a thought in it: that waypoint, and a door in the way, are looked for again.
void SurvivorBots::steer(Bot& b, const Context& c, const float goal[3], float dt, bool look, player::Input* in) {
    const float* feet = b.p.mv.pos;
    b.climbing = false;
    // v0.62.8 on a ladder: the same path until it is off it ([Ours] 15 s at the most).
    b.climb_for = b.p.mv.ladder >= 0 ? b.climb_for + dt : 0.f;
    const bool on_ladder = b.p.mv.ladder >= 0 && b.climb_for < 15.f && b.path.count > 0 && b.path.ladder[b.path_next];
    const bool kept = b.backing && b.path.count > 0;  // v0.65.0 a retreat's path is its own
    if (!kept && !on_ladder && ((b.repath_in -= dt) <= 0 || b.path.count == 0) && (b.p.mv.on_ground || b.path.count == 0 || !b.path.ladder[b.path_next])) {
        // [Ours] the infected's repath period (infected::Tuning::repath_period).
        b.repath_in = 0.5f;
        b.path.count = 0;
        b.path_next = 0;
        b.ahead = 0;
        look = true;
        // v0.47: rises a jump clears are on the way ([Ours] up to 48 units, under the ~56 of a
        // jump); before, any step over 18 units cut the bot off from the player.
        if (c.nav && c.nav->ok()) c.nav->find_path(feet, goal, b.p.mp.step_height, 16.f, &b.path, kClimb, true, navm::NavMesh::kSurvivors);
        if (b.path.count == 0) {  // no mesh or no path: straight at the goal
            memcpy(b.path.pts[0], goal, 12);
            b.path.count = 1;
            b.path.climb[0] = 0;
            b.path.ladder[0] = 0;
        }
    }
    // [Ours] reached: within the hull's width; the one steered at counts for those before it.
    auto reached = [&](int k) {
        const float* p = b.path.pts[k];
        const float dx = p[0] - feet[0], dy = p[1] - feet[1];
        return dx * dx + dy * dy <= 24.f * 24.f;
    };
    if (b.ahead > b.path_next && b.ahead < b.path.count && reached(b.ahead)) b.path_next = b.ahead;
    while (b.path_next < b.path.count - 1) {
        if (!reached(b.path_next)) break;
        if (b.path.ladder[b.path_next] && !(b.p.mv.on_ground && fabsf(b.path.pts[b.path_next][2] - feet[2]) < 24.f)) break;  // v0.62.8 and off the ladder
        ++b.path_next;
    }
    if (b.ahead <= b.path_next) {
        look = look || b.ahead < b.path_next || reached(b.ahead);
        b.ahead = b.path_next;
    }
    // v0.62.8 a ladder: up to it, then along it looking up or down, its face ahead.
    if (c.nav && b.path.ladder[b.path_next]) {
        const navm::NavMesh::LadderLink* L = nullptr;
        for (const navm::NavMesh::LadderLink& l : c.nav->ladder_links())
            if (l.ladder == b.path.ladder[b.path_next] - 1) L = &l;
        const float* to = b.path.pts[b.path_next];
        if (L) {
            const sbot::LadderStep st = sbot::ladder_step(*L, to, b.p.mv);
            b.climbing = st.climbing;
            b.climb_yaw = st.yaw;
            b.climb_pitch = st.pitch;
            in->jump = st.jump;
            const float yr = b.p.yaw * kDeg;
            in->forward = st.climbing ? 1.f : st.dir[0] * cosf(yr) + st.dir[1] * sinf(yr);
            in->right = st.climbing ? 0.f : st.dir[0] * sinf(yr) - st.dir[1] * cosf(yr);
            return;
        }
    }
    if (look && c.world) {
        const float lo[3] = {-16.f, -16.f, 0.f}, hi[3] = {16.f, 16.f, 71.f - b.p.mp.step_height};
        const float a0[3] = {feet[0], feet[1], feet[2] + b.p.mp.step_height};
        coll::Trace tr;
        int k = b.path_next;
        for (int j = b.path_next + 1; j < b.path.count; ++j) {
            const float* p = b.path.pts[j];
            const float dx = p[0] - feet[0], dy = p[1] - feet[1];
            if (dx * dx + dy * dy > tune_.path_lookahead * tune_.path_lookahead) break;
            if (b.path.ladder[j]) break;  // v0.62.8 to the ladder first
            // v0.51.5 [SDK] NextBot's PathFollower only skips ahead to a point its hull can move to
            // straight (a traversability test with the bot's hull), not one merely in sight: a
            // ray let the bots cut corners and catch on door frames and railings. The hull is
            // swept a step height up so stairs and kerbs do not count as blocking.
            const float a1[3] = {p[0], p[1], p[2] + b.p.mp.step_height};
            c.world->trace(a0, a1, lo, hi, vmapfmt::MASK_PLAYERSOLID, &tr);
            if (tr.fraction < 1.f || tr.start_solid) break;
            k = j;
        }
        b.ahead = k;
        // v0.52 [Bin] a closed door in the way (CBotDoorEnumerator, "Look at door to open it"):
        // the hull swept toward the next waypoint, within the player's use reach ([Ours] 96, as
        // ent::System's kUseRadius), hits a door's brush; the bot opens it.
        const float* q = b.path.pts[b.path_next];
        float dx = q[0] - feet[0], dy = q[1] - feet[1];
        const float d = sqrtf(dx * dx + dy * dy);
        if (c.ents && d > 1.f) {
            const float reach = d < 96.f ? d : 96.f;
            dx /= d;
            dy /= d;
            const float a1[3] = {feet[0] + dx * reach, feet[1] + dy * reach, a0[2]};
            c.world->trace(a0, a1, lo, hi, vmapfmt::MASK_PLAYERSOLID, &tr);
            if (tr.fraction < 1.f && tr.model >= 0) c.ents->bot_open_door(tr.model, feet);
        }
    }
    // A rise ahead: jump onto it once close.
    if (b.path.climb[b.path_next] && b.p.mv.on_ground) {
        const float* q = b.path.pts[b.path_next];
        const float qx = q[0] - feet[0], qy = q[1] - feet[1];
        if (qx * qx + qy * qy < 48.f * 48.f && q[2] > feet[2] + b.p.mp.step_height) in->jump = true;
    }
    const float* p = b.path.pts[b.ahead];
    const float dx = p[0] - feet[0], dy = p[1] - feet[1];
    const float len = sqrtf(dx * dx + dy * dy);
    if (len < 1.f) return;
    // [Ours] straight at it; the game's bots press the four movement keys, so theirs go in one of
    // eight directions from where they look ([SDK] PlayerLocomotion::Approach).
    const float wx = dx / len, wy = dy / len;
    const float yr = b.p.yaw * kDeg;
    in->forward = wx * cosf(yr) + wy * sinf(yr);
    in->right = wx * sinf(yr) - wy * cosf(yr);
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
    // Claw hits from the crowd ([Bin] the same damage as on the player).
    {
        float from[32][3];
        special::Class cls[32];
        // v0.57.1: the stationed team (the L4D1 survivors) is not among the crowd's victims,
        // whose indices are the player's team's.
        const int nh = c.crowd && !c.stationed ? c.crowd->take_other_hits(i, from, 32, cls) : 0;
        for (int h = 0; h < nh; ++h) {
            dmg::Info d;
            const bool down = p.life == player::Life::Incapacitated;
            // v0.51: the Tank's punch and the Witch's slashes ([Bin] as on the player).
            if (cls[h] == special::Class::Tank) {
                d.amount = demo::InfectedCrowd::tank_damage(static_cast<int>(p.difficulty));
                // v0.51.1 [Bin] a standing survivor is thrown (z_tank_throw_force).
                if (p.life == player::Life::Alive)
                    player::fling(p, from[h], c.crowd->tuning().sp.tank_throw_force, act_length("ACT_TERROR_TANKPUNCH_LAND"), *c.world);
            }
            else if (cls[h] == special::Class::Witch) {
                d.amount = down ? c.crowd->tuning().sp.witch_kill_hit : c.crowd->tuning().sp.witch_damage;
                d.from_witch = true;  // v0.56.0
            }
            else {
                if (!player::mob_hit_allowed(p)) continue;  // v0.56.0 [Bin] z_throttle_hit_interval
                d.amount = tune::common_claw_damage(p.difficulty, down);
            }
            d.type = dmg::kSlash | dmg::kClub;
            d.attacker = dmg::Attacker::Infected;
            d.has_from = true;
            memcpy(d.from, from[h], sizeof d.from);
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
            if (player::take_damage(p, d).taken > 0) flinch(i);
        }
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
    player::Input in;
    in.ladders = c.ladders;
    in.ladder_count = c.ladder_count;
    demo::InfectedCrowd::PinInfo held;
    const bool pinned = p.life != player::Life::Dead && c.crowd && !c.stationed && c.crowd->pin_of(i, &held);
    if (pinned && held.pin == infected::Pin::Ride) held.speed = player::ridden_speed(p, held.least);
    // v0.65.0 hanging from ledges, and what being down goes by.
    in.standing = standing_;
    in.helped = lifted(i);
    in.pounced = pinned && held.pin == infected::Pin::Pounce;
    in.tongued = pinned && (held.pin == infected::Pin::Tongue || held.pin == infected::Pin::Choke);
    in.climb = climb(i);
    demo::LedgeMap ledge_map{c.ents, c.world, c.nav};
    ledge::Env ledges;
    if (c.ents && !c.stationed) {
        ledges = ledge_map.env(p, b.character, standing_, !b.order.busy && (!pinned || in.tongued || held.pin == infected::Pin::Ride));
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
        b.path.count = 0;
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
    b.pin_act[0] = 0;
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
        held_activity(held.pin, held.speed > 0, p.mv.on_ground, b.pin_act, sizeof b.pin_act);
        player::update(p, in, dt, *c.world);
        ledge_step();
        if (p.hang.on) return;
        float to[3];
        memcpy(to, p.mv.pos, sizeof to);
        if (held.pin == infected::Pin::Tongue || held.pin == infected::Pin::Ride) {
            to[0] += held.dir[0] * held.speed * dt;
            to[1] += held.dir[1] * held.speed * dt;
        } else if (held.pin == infected::Pin::Carry || held.pin == infected::Pin::Pound) {
            to[0] = held.at[0];
            to[1] = held.at[1];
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
            flung_activity(p, b.pin_act, sizeof b.pin_act);
            player::update(p, in, dt, *c.world);
        }
        ledge_step();
        return;
    }
    // v0.51.1: thrown by a Tank: flying, then getting up (player::update keeps control away).
    if (!player::controlled(p)) {
        flung_activity(p, b.pin_act, sizeof b.pin_act);
        interrupted("thrown");
        player::update(p, in, dt, *c.world);
        ledge_step();
        return;
    }
    // v0.50: staggered or knocked aside: carried along, no control.
    float sv[2];
    if (p.life == player::Life::Alive && c.crowd && !c.stationed && c.crowd->staggered(i, sv)) {
        interrupted("staggered");
        p.mv.vel[0] = sv[0];
        p.mv.vel[1] = sv[1];
        player::update(p, in, dt, *c.world);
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
        b.step = 0;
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
    const float* goal = up && !b.order.busy ? b.order.goal : nullptr;
    b.moving = goal != nullptr;
    if (goal) {
        steer(b, c, goal, dt, thought, &in);
        if (b.order.walk) {  // [Bin] CTerrorPlayer's walking speed: 85
            const float k = fminf(1.f, kWalkSpeed / fmaxf(player::current_max_speed(p), 1.f));
            in.forward *= k;
            in.right *= k;
        }
        // Stuck: a jump ([Ours] after a second without progress).
        const float moved = dist3(p.mv.pos, b.last_pos);
        b.stuck_for = moved < 8.f * dt ? b.stuck_for + dt : 0;
        if (b.stuck_for > 1.f && p.mv.on_ground) {
            in.jump = true;
            b.stuck_for = 0;
            b.repath_in = 0;  // v0.51.5 [Ours] and a fresh path from where it stands
            b.backing = false;
        }
        // v0.47: no headway toward the goal, measured once a second ([Ours] 32 units), which a
        // jump does not reset (the stuck timer above did, so a bot against a wall was never
        // counted as stuck for long and never brought back).
        b.progress_t += dt;
        if (b.progress_t >= 1.f) {
            const float d = dist3(p.mv.pos, goal);
            b.blocked_for = d > b.progress_d - 32.f ? b.blocked_for + b.progress_t : 0;
            b.progress_d = d;
            b.progress_t = 0;
        }
    } else {
        b.stuck_for = 0;
        b.blocked_for = 0;
        b.progress_t = 0;
        b.progress_d = 1e30f;
        b.path.count = 0;
        b.climbing = false;
    }
    if (p.mv.ladder >= 0) b.blocked_for = 0;  // v0.62.8 climbing is headway
    memcpy(b.last_pos, p.mv.pos, sizeof b.last_pos);
    phase(kPhaseAct);  // v0.54.2: aim, fire, shove, reload, the move
    // v0.53.5 [SDK] trigger_auto_crouch (the map fixes' low gaps): a survivor inside ducks.
    const float probe[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + 1.f};
    in.duck = b.order.crouch || (b.hold & ent::Effects::kDuck) || (c.world && c.world->in_trigger(probe, 1));
    in.walk = (b.hold & ent::Effects::kWalk) != 0;
    if (b.hold & ent::Effects::kNoJump) in.jump = false;

    // [Bin] sb_enforce_proximity_range / _lookat_timeout: a bot farther than 1500 from the closest
    // human and out of every human's sight for 10 s is brought back to them.
    const int human = closest_human(p.mv.pos);
    if (thought && up && human != sbot::kNobody && !team_[human + 1].down && !c.stationed) {
        const Survivor& h = team_[human + 1];
        const float to_human = dist3(p.mv.pos, h.feet);
        const float chest[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + 48.f};
        bool lost = to_human > tune_.enforce_proximity_range || (b.blocked_for >= 2.f && to_human > tune_.max_range_from_human);
        for (int s = 0; s <= count_ && lost; ++s) lost = !team_[s].here || !team_[s].human || !clear_line(c, team_[s].eye, chest);
        b.unseen_far_for = lost ? b.unseen_far_for + kThink : 0;
        if (b.unseen_far_for > tune_.enforce_proximity_timeout) {
            b.unseen_far_for = 0;
            player::spawn(p, h.feet, atan2f(h.fwd[1], h.fwd[0]) / kDeg, *c.world);
            b.path.count = 0;
            b.blocked_for = 0;
            b.progress_d = 1e30f;
            LOGI("bots: %s brought back to %s", b.name, human < 0 ? "the player" : bots_[human].name);
        }
    }

    // The head. [SDK] PathFollower: it faces along its path when nothing else wants its eyes.
    const float eye[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + player::eye_height(p)};
    if (thought && goal && !b.climbing && b.ahead < b.path.count) {
        const float at[3] = {b.path.pts[b.ahead][0], b.path.pts[b.ahead][1], eye[2]};
        if (hypotf(at[0] - eye[0], at[1] - eye[1]) > 24.f) m.head.look(at, sbot::Head::Boring, 0.1f, clock_);
    }
    track(i, c, dt);
    m.head.update(eye, me.fighting(clock_) ? tune_.combat_saccade_speed : tune_.normal_saccade_speed, clock_, dt);
    if (b.reply != Reply::None) {  // v0.65.0 what it ran into, looked at now
        if (m.head.subject() != (kInTheWay | static_cast<uint32_t>(b.reply_model))) b.reply = Reply::None;  // something else has its eyes
        else if (m.head.on_target()) {
            if (b.reply == Reply::Shove) b.order.shove = true;
            else if (c.ents) c.ents->bot_use_door(b.reply_model, p.mv.pos);
            b.reply = Reply::None;
        }
    }
    if (b.climbing) m.head.set(b.climb_yaw, b.climb_pitch);  // v0.62.8 it climbs where it looks
    p.yaw = b.aim_yaw = m.head.yaw;
    p.pitch = b.aim_pitch = m.head.pitch;

    work_gun(i, dt, c, ev);
    // Shove: [Bin] z_gun_range 75, z_gun_swing_interval 0.7.
    if (b.order.shove && up && clock_ >= b.next_shove) {
        b.next_shove = clock_ + shove_.interval;
        b.next_shot = fmaxf(b.next_shot, clock_ + shove_.duration);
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
    if (!c.stationed && !b.order.busy && !b.climbing) {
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
        if (clock_ >= b.use_next) c.ents->bot_use_door(mv.touched, mv.pos);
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
// survivor_incapacitated_cycle_time 0.3 at the least, accuracy penalty 0.4, reload multiplier 1.25.
void SurvivorBots::work_gun(int i, float dt, const Context& c, std::vector<Event>* ev) {
    Bot& b = bots_[i];
    const player::Player& p = b.p;
    const bool down = p.life == player::Life::Incapacitated;
    items::Held& g = down ? b.inv.slot(items::kSecondary) : gun(b);
    if (!g.kind) return;
    const weapon::Script& gs = g.kind->gun;
    const int cap = weapon::clip_cap(g.state, gs);
    if (g.state.clip < 0) g.state.clip = cap;
    if (b.reload_left >= 0 && (b.reload_left -= dt * (down ? 1.f / 1.25f : 1.f)) < 0) {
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
    const bool moving = (p.mv.vel[0] * p.mv.vel[0] + p.mv.vel[1] * p.mv.vel[1]) > 100.f;
    const float rest = !p.mv.on_ground ? gs.min_in_air : moving ? gs.max_movement : p.mv.ducked ? gs.min_ducking : gs.min_standing;
    b.spread = fmaxf(b.spread - gs.spread_decay * dt, rest);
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
        b.next_shot = clock_ + (down && gs.cycle_time < 0.3f ? 0.3f : gs.cycle_time);
        fire(i, c, g, ev);
    }
    if (b.reload_left >= 0 || clock_ < b.next_shot || b.order.busy) return;
    // [SDK] an empty gun reloads by itself. [Bin] a shotgun is topped up once it has not been fired
    // for a second; any other gun once not for five, and free of anything pressing.
    const float idle = clock_ - team_[i + 1].combat.fired_at;
    if (g.state.clip <= 0 || (g.kind->type == "shotgun" && idle > 1.f) || (idle > 5.f && free_to_help(i))) start_reload(i, g, ev);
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
    const bool down = p.life == player::Life::Incapacitated;
    const weapon::Script& gs = g.kind->gun;
    const infected::Tuning& it = c.crowd->tuning();
    float from[3];
    eye(i, from);
    const float yr = b.aim_yaw * kDeg, pr = b.aim_pitch * kDeg;
    const float fwd[3] = {cosf(pr) * cosf(yr), cosf(pr) * sinf(yr), -sinf(pr)};
    --g.state.clip;
    team_[i + 1].combat.fired_at = clock_;  // v0.65.0
    const float rgt[3] = {sinf(yr), -cosf(yr), 0};
    const float upv[3] = {sinf(pr) * cosf(yr), sinf(pr) * sinf(yr), cosf(pr)};
    const float sp = (b.spread + (down ? 0.4f * b.spread : 0.f)) * (g.state.laser ? 0.4f : 1.f) * kDeg;  // v0.65.0 [Bin] upgrade_laser_sight_spread_factor 0.4
    const int pellets = gs.bullets > 0 ? gs.bullets : 1;
    // Each pellet: its own direction in the spread cone, then whichever living infected
    // it meets first ([SDK] a uniform cone of the current spread).
    for (int pl = 0; pl < pellets; ++pl) {
        if (!c.stationed) c.crowd->note_shot(i);  // v0.60.0 accuracy
        const float ang = frand(&b.rng) * 6.2831853f, r = sp * sqrtf(frand(&b.rng));
        float dir[3];
        for (int k = 0; k < 3; ++k) dir[k] = fwd[k] + rgt[k] * tanf(r) * cosf(ang) + upv[k] * tanf(r) * sinf(ang);
        const float dl = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        for (int k = 0; k < 3; ++k) dir[k] /= dl;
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
        if (hit < 0) continue;
        const infected::Agent& o = c.crowd->agent(hit);
        const float at[3] = {from[0] + dir[0] * ht, from[1] + dir[1] * ht, from[2] + dir[2] * ht};
        {
            // v0.62.9 the walls and doors between, as the player's bullets.
            const float zero[3] = {0, 0, 0};
            float a0[3] = {from[0], from[1], from[2]};
            int layers = gs.penetration_layers > 0 ? gs.penetration_layers : 1;
            bool open = false;
            for (int n = 0; n < 16; ++n) {
                coll::Trace wt;
                c.world->trace(a0, at, zero, zero, vmapfmt::MASK_SHOT, &wt);
                if (wt.start_solid) break;
                if (wt.fraction >= 1.f) {
                    open = true;
                    break;
                }
                float out[3];
                if (!pen::through(*c.world, wt, dir, dist3(from, wt.end), gs.penetration_power, gs.penetration_max_distance, c.material,
                                  c.material_ctx, &layers, out))
                    break;
                if (dist3(from, out) >= ht) break;  // the hit was inside the wall
                memcpy(a0, out, sizeof a0);
            }
            if (!open) continue;
        }
        // [Bin] away from the head: z_non_head_damage_factor_<difficulty>; the head
        // ([Ours] the top 8 units of the hull) kills a common outright.
        const bool head = at[2] > o.pos[2] + it.hull_height - 8.f;
        float bonus = 1.f;  // v0.56.1 [Bin] tune::shotgun_bonus
        if (gs.buckshot_ammo && (o.cls == special::Class::None || (o.cls == special::Class::Witch && c.witch_shotgun_bonus)))
            bonus = tune::shotgun_bonus(dist3(o.pos, p.mv.pos));
        const float dmg = weapon::damage_at(gs, ht) * bonus *
                          infected::bullet_factor(o.cls, head ? 1 : 2, gs.buckshot_ammo,  // v0.62.9
                                                  tune::non_head_damage_factor(p.difficulty, c.next_difficulty_damage, c.non_head_multiplier));
        c.crowd->set_attacker(c.stationed ? -2 : i);  // v0.57.1 the stationed team: no feed line
        c.crowd->damage(hit, dmg, head, from, head ? 1 : 2);
        c.crowd->set_attacker(-2);
    }
    b.spread = fminf(b.spread + gs.spread_per_shot, gs.max_spread);
    Event e;
    e.type = Event::Shot;
    e.bot = i;
    e.kind = g.kind;
    memcpy(e.pos, from, 12);
    ev->push_back(e);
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
    b.pin_act[0] = 0;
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
        if (b.control == Control::Brain && i != kSelf) reload_len(g.kind, g.state.dual);  // read now, not in a fight
    }
    const net::BodyAction doing = action(i);  // v0.62.8 (the other players' too)
    const bool ladder = up && p.mv.ladder >= 0;
    // [Bin] the jump's clip lasts a second at the most; coming down after more than 0.2 s, a landing.
    const bool air = up && !p.mv.on_ground && !ladder;
    if (!air && b.air_for > 0.2f && up && !b.pin_act[0] && !p.hang.on) b.anim.play_aside(find_act(b, "ACT_TERROR_JUMP_LANDING"));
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
    else if (b.pin_act[0]) snprintf(act, sizeof act, "%s", b.pin_act);  // v0.51.1 held or flung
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
        if (!s.valid() && up && doing == net::BodyAction::None && !b.pin_act[0]) {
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
        if (!first && up && !b.pin_act[0] && doing == net::BodyAction::None && !air && !ladder && (st == S::Idle || st == S::Walk || st == S::IdleCalm || st == S::WalkCalm || st == S::IdleInjured || st == S::WalkInjured) &&
            clock_ - team_[i == kSelf ? 0 : i + 1].combat.fired_at >= 4.f)
            b.anim.play_aside(find_act(b, "ACT_TERROR_FIDGET"));
    }
    // v0.65.0 the feet, the legs' blend and the turn of the body and the head (sbot::Body). Before,
    // the legs' blend came from the clip's own speed, which came from the blend: below a full run it
    // flipped every frame; steps to the side were the mirrored clips.
    if (b.pin_act[0] || edge || p.life == player::Life::Dead) {
        b.body.face(p.hang.on ? player::hang_yaw(p) : b.aim_yaw);
        b.body.move_x = b.body.move_y = 0;
        b.body.body_pitch = b.body.head_pitch = 0;
    } else {
        sbot::Body::In in;
        in.eye_yaw = b.aim_yaw;
        in.eye_pitch = b.aim_pitch;
        memcpy(in.vel, p.mv.vel, sizeof in.vel);
        in.top_speed = !p.mv.ducked && base == S::Walk ? kWalkSpeed : player::current_max_speed(p);
        in.down = down;
        in.square = ladder || doing != net::BodyAction::None || (!kd.melee.empty() && b.anim.gesture_active());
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
    drawn_gun_[i] = p.life == player::Life::Dead || !drawn || edge ? -1 : gun_model(g.kind);
}

void SurvivorBots::pose_bot(int i, int worker) {
    const uint64_t t0 = plat::now_us();
    Bot& b = bots_[i];
    anim::Pose& pose = wpose_[worker];
    anim::PoseScratch& scratch = wscratch_[worker];
    const float* m = b.world_m;
    b.anim.pose(&pose, &scratch);
    anim::skin_matrices(b.model.view, pose, m, b.skin, &scratch);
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
    } else {
        b.laser_ok = false;
    }
    pose_work_ms_[worker] += (plat::now_us() - t0) / 1000.0;
}

void SurvivorBots::find_goal(const navm::NavMesh& nav) {
    goal_nav_ = &nav;
    goal_area_ = nav.goal();  // v0.66.0 [Bin] what the flow is measured to
    float best = 0;
    // [Ours] a map whose end cannot be walked to: the largest saferoom reached, else the rescue's place.
    for (uint32_t a = 0; a < nav.area_count() && nav.goal() < 0; ++a) {
        const uint32_t f = nav.spawn_attr(static_cast<int>(a));
        if (!(f & navm::kNavCheckpoint) || (f & navm::kNavPlayerStart)) continue;
        const vnavfmt::VnavArea& r = nav.area(static_cast<int>(a));
        const float size = (r.x1 - r.x0) * (r.y1 - r.y0);
        if (size > best && nav.has_flow(static_cast<int>(a))) {
            best = size;
            goal_area_ = static_cast<int>(a);
        }
    }
    if (goal_area_ < 0) {
        best = 0;
        for (uint32_t a = 0; a < nav.area_count(); ++a) {
            if (!(nav.spawn_attr(static_cast<int>(a)) & navm::kNavRescueVehicle) || !nav.has_flow(static_cast<int>(a))) continue;
            const vnavfmt::VnavArea& r = nav.area(static_cast<int>(a));
            const float size = (r.x1 - r.x0) * (r.y1 - r.y0);
            if (size > best) {
                best = size;
                goal_area_ = static_cast<int>(a);
            }
        }
    }
    if (goal_area_ >= 0) {
        const vnavfmt::VnavArea& r = nav.area(goal_area_);
        goal_pos_[0] = (r.x0 + r.x1) * 0.5f;
        goal_pos_[1] = (r.y0 + r.y1) * 0.5f;
        goal_pos_[2] = nav.height(goal_area_, goal_pos_[0], goal_pos_[1]);
        LOGI("bots: the map's end at nav area %d (flow %.0f)", goal_area_, nav.flow(goal_area_));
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
        if (dist3(c, human) > tune_.battlestation_give_up_range) b.station = -1;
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
    clock_ += dt;
    if (!c.world || !c.human) return;
    phase(kPhasePre);  // v0.54.2
    watch_team(c, dt);  // v0.65.0
    if (c.human_flashlight) lit_at_ = clock_;
    // v0.48: [Bin] sb_battlestation_human_hold_time: how long the human has held one spot
    // ([Ours] within 64 units).
    if (dist3(c.human->mv.pos, human_anchor_) > 64.f) {
        memcpy(human_anchor_, c.human->mv.pos, sizeof human_anchor_);
        human_still_since_ = clock_;
    }
    // v0.48: orphans. [Bin] a teammate cut off for sb_min_orphan_time_to_cover (1 s) is covered by
    // the closest bot, its survivor character number breaking ties. [Ours] cut off: no other
    // living survivor within sb_neighbor_range.
    {
        const int n = count_ + 1;  // index 0 the human, k + 1 bot k
        auto pos_of = [&](int j) -> const player::Player& { return j == 0 ? *c.human : bots_[j - 1].p; };
        auto usable = [&](int j) { return j == 0 ? c.human->life != player::Life::Dead : bots_[j - 1].ok && bots_[j - 1].p.life != player::Life::Dead; };
        for (int k = 0; k < kMax; ++k) orphan_of_[k] = -2;
        for (int j = 0; j < n; ++j) {
            float& since = j == 0 ? human_lonely_since_ : bots_[j - 1].lonely_since;
            if (!usable(j)) {
                since = -1;
                continue;
            }
            bool near = false;
            for (int o = 0; o < n && !near; ++o)
                if (o != j && usable(o)) near = dist3(pos_of(j).mv.pos, pos_of(o).mv.pos) < tune_.neighbor_range;
            if (near) {
                since = -1;
                continue;
            }
            if (since < 0) since = clock_;
            if (clock_ - since <= tune_.min_orphan_time) continue;
            int best = -1;
            float bd = 1e30f;
            for (int k = 0; k < count_; ++k) {
                if (k + 1 == j || !bots_[k].ok || !bots_[k].shown || bots_[k].p.life != player::Life::Alive) continue;
                const float d = dist3(bots_[k].p.mv.pos, pos_of(j).mv.pos) + static_cast<float>(bots_[k].character);
                if (d < bd) {
                    bd = d;
                    best = k;
                }
            }
            if (best >= 0 && orphan_of_[best] == -2) orphan_of_[best] = j - 1;
        }
    }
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
            b.pin_act[0] = 0;
            continue;
        }
        think(i, dt, c, events);
    }
    // v0.54.4: each bot's animation advanced here, then all of them posed at once on the job
    // workers (each bot's pose touches only that bot): the same results as one after another.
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
    phase(kPhasePose);
    const bool parallel = jobs_ && n > 1;
    if (parallel) jobs_->parallel_for(n, pose_job, this);
    else
        for (int k = 0; k < n; ++k) pose_bot(posing_[k], 0);
    phase(kPhaseCount);
    if (parallel && pose_check_left_ > 0) {  // v0.54.4: the workers' poses against this thread's
        --pose_check_left_;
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
        const float zero[3] = {0, 0, 0};
        coll::Trace t;
        w.trace(at, eye, zero, zero, vmapfmt::MASK_SOLID, &t);
        if (t.start_solid || t.fraction < 1.f) continue;
        cos_best = dot;
        best = id;
    }
    return best;
}

void SurvivorBots::flinch(int who) {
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
    if (i < 0 || i >= count_ || !bots_[i].ok) return;
    Bot& b = bots_[i];
    player::spawn(b.p, feet, yaw, w);
    b.aim_yaw = yaw;
    b.aim_pitch = 0;
    b.hide_gun = hide_gun;
    b.path.count = 0;
    b.target = -1;
    forget(b, yaw);  // v0.65.0
}

void SurvivorBots::pose_job(void* self, int index, int worker) {
    SurvivorBots* sb = static_cast<SurvivorBots*>(self);
    sb->pose_bot(sb->posing_[index], worker);
}

void SurvivorBots::draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], render::CharacterDrawStats* stats) {
    if (!renderer_.ready() || (count_ == 0 && !self_shown_)) return;
    renderer_.begin(vp, fog, fog_color);
    for (int i = 0; i < count_; ++i) {
        if (!bots_[i].ok || !bots_[i].shown) continue;
        const float* bp = bots_[i].p.mv.pos;
        const float c[3] = {bp[0], bp[1], bp[2] + 36.f};  // v0.50 [Ours] the body's middle
        renderer_.light_at(c);
        bots_[i].model.upload_face();
        renderer_.draw(bots_[i].model, bots_[i].skin, 0, stats);
        if (drawn_gun_[i] >= 0 && !bots_[i].hide_gun) renderer_.draw(guns_[drawn_gun_[i]], bots_[i].gun_skin, 0, stats);
    }
    if (self_shown_ && bots_[kSelf].ok) {  // v0.51.1 the player's own survivor (third person)
        const float* bp = bots_[kSelf].p.mv.pos;
        const float c[3] = {bp[0], bp[1], bp[2] + 36.f};
        renderer_.light_at(c);
        bots_[kSelf].model.upload_face();
        renderer_.draw(bots_[kSelf].model, bots_[kSelf].skin, 0, stats);
        if (drawn_gun_[kSelf] >= 0) renderer_.draw(guns_[drawn_gun_[kSelf]], bots_[kSelf].gun_skin, 0, stats);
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

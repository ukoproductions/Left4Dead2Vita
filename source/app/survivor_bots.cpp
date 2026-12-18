#include "survivor_bots.h"

#include "../game/bot_ladder.h"
#include "../game/inferno.h"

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

// v0.51.5 the func_elevator a survivor stands on ([Bin] the bots' "leader on an elevator"
// test reads the platform under the leader's feet), or -1: a player hull dropped 8 units
// lands on a brush model that a func_elevator owns.
int elevator_under(const coll::World* w, ent::System* ents, const float feet[3]) {
    if (!w || !ents) return -1;
    // v0.51.6: the point under the centre of the feet, not the hull: the game's elevator test
    // is by nav area (GetElevatorAreas), which the centre decides. With the hull, a bot whose
    // edge just reached the platform counted as on it and stopped in the doorway.
    static const float mins[3] = {0.f, 0.f, 0.f}, maxs[3] = {0.f, 0.f, 0.f};
    const float a[3] = {feet[0], feet[1], feet[2] + 2.f}, z[3] = {feet[0], feet[1], feet[2] - 8.f};
    coll::Trace tr;
    w->trace(a, z, mins, maxs, vmapfmt::MASK_PLAYERSOLID, &tr);
    if (tr.fraction >= 1.f || tr.model < 0) return -1;
    const int e = ents->model_entity(tr.model);
    return e >= 0 && ents->is_class(e, "func_elevator") ? e : -1;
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
        if (b.model.ok) b.model.unload();
        for (int k = 0; k < b.lib_count; ++k) b.libs[k].unload();
        b.lib_count = 0;
        b.ok = false;
    }
    for (int g = 0; g < gun_count_; ++g)
        if (guns_[g].ok) guns_[g].unload();
    gun_count_ = 0;
    count_ = 0;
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
        {
            static const char* const kChars[] = {"Gambler", "Producer", "Coach", "Mechanic", "NamVet", "TeenGirl", "Biker", "Manager"};
            b.character = 0;
            for (int k = 0; k < 8; ++k)
                if (strcasecmp(names[i], kChars[k]) == 0) b.character = k;
        }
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
    return true;
}

bool SurvivorBots::load_self(const char* model) {
    Bot& b = bots_[kSelf];
    self_shown_ = false;
    if (b.ok && strcmp(b.model.name, model) == 0) return true;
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
    b.noticed_for = 0;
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
    b.reach = true;
    b.reach_at = -100.f;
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

net::BodyAction SurvivorBots::action(int i) const {
    if (i < 0 || i >= count_ || !bots_[i].ok) return net::BodyAction::None;
    const Bot& b = bots_[i];
    if (b.control != Control::Brain) return b.has_net ? b.net.action : net::BodyAction::None;
    if (b.help_who != -2 && b.help_for > 0) return net::BodyAction::Revive;
    if (b.heal_left >= 0) return b.heal_who == -1 ? net::BodyAction::HealFriend : net::BodyAction::HealSelf;
    return net::BodyAction::None;
}

const char* SurvivorBots::action_activity(net::BodyAction a) {  // [Data] anim_*.mdl
    switch (a) {
        case net::BodyAction::HealSelf: return "ACT_TERROR_HEAL_SELF";
        case net::BodyAction::HealFriend: return "ACT_TERROR_HEAL_FRIEND";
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
    items::Held& p = b.inv.slot(items::kPrimary);
    if (p.kind && p.kind->gun_like() && (p.state.clip != 0 || p.state.reserve != 0)) return p;
    return b.inv.slot(items::kSecondary);
}

// v0.45: `prefix` + the gun's suffix; where the survivors' libraries name that activity by
// another set ([Data] anim_*.mdl: ACT_PRIMARYATTACK_XM1014 / _M3S90 for the shotguns,
// ACT_RELOAD_SHOTGUN_START, the snipers firing and reloading with the RIFLE gestures), that one;
// then the pistol's.
void SurvivorBots::play_shot(int i) {
    if (i < 0 || i >= count_ || !bots_[i].ok) return;
    Bot& b = bots_[i];
    const items::Held& g = gun(b);
    if (!g.kind || b.p.life == player::Life::Dead) return;
    ++motion_.gestures;  // v0.62.7
    b.anim.play_gesture(find_act(b, "ACT_PRIMARYATTACK_", g.kind->survivor_suffix(g.state.dual)));
}

anim::SeqRef SurvivorBots::find_act(Bot& b, const char* prefix, const char* suf) {
    const char* alt[4] = {suf, nullptr, nullptr, "PISTOL"};
    if (!strcmp(suf, "SHOTGUN")) alt[1] = "XM1014", alt[2] = "SHOTGUN_START";
    else if (!strcmp(suf, "PUMPSHOTGUN")) alt[1] = "M3S90", alt[2] = "PUMPSHOTGUN_START";
    else if (!strcmp(suf, "SNIPER")) alt[1] = "RIFLE", alt[2] = "M4";
    else if (!strcmp(suf, "RIFLE")) alt[1] = "M4";
    else if (!strcmp(suf, "ELITES")) alt[1] = "ELITES_R";
    char act[48];
    for (const char* a : alt) {
        if (!a) continue;
        snprintf(act, sizeof act, "%s%s", prefix, a);
        const anim::SeqRef s = anim::select_weighted(b.rig, act, &b.rng);
        if (s.valid()) return s;
    }
    return anim::SeqRef();
}

float SurvivorBots::seq_time(Bot& b, const anim::SeqRef s) {
    if (!s.valid()) return 0;
    const float rate = anim::cycle_rate(*b.rig.lib[s.lib], s.seq, b.anim.params(s.lib));
    return rate > 0 ? 1.f / rate : 0;
}

bool SurvivorBots::sees(const Context& c, const float eye[3], const float to[3]) const {
    const float zero[3] = {0, 0, 0};
    coll::Trace t;
    c.world->trace(eye, to, zero, zero, vmapfmt::MASK_SHOT, &t);
    return !t.start_solid && t.fraction >= 1.f;
}

constexpr float kClimb = 48.f;

// Moves along a nav path toward `goal`: [Bin] sb_path_lookahead_range, the waypoint steered
// to is the farthest one within that range that the bot can walk straight to.
void SurvivorBots::steer(Bot& b, const Context& c, const float goal[3], float dt, player::Input* in) {
    const float* feet = b.p.mv.pos;
    b.climbing = false;
    // v0.62.8 on a ladder: the same path until it is off it ([Ours] 15 s at the most).
    b.climb_for = b.p.mv.ladder >= 0 ? b.climb_for + dt : 0.f;
    const bool on_ladder = b.p.mv.ladder >= 0 && b.climb_for < 15.f && b.path.count > 0 && b.path.ladder[b.path_next];
    if (!on_ladder && ((b.repath_in -= dt) <= 0 || b.path.count == 0) && (b.p.mv.on_ground || b.path.count == 0 || !b.path.ladder[b.path_next])) {
        // [Ours] the infected's repath period (infected::Tuning::repath_period).
        b.repath_in = 0.5f;
        b.path.count = 0;
        b.path_next = 0;
        // v0.47: rises a jump clears are on the way ([Ours] up to 48 units, under the ~56 of a
        // jump); before, any step over 18 units cut the bot off from the player.
        if (c.nav && c.nav->ok()) c.nav->find_path(feet, goal, b.p.mp.step_height, 16.f, &b.path, kClimb, true);
        if (b.path.count == 0) {  // no mesh or no path: straight at the goal
            memcpy(b.path.pts[0], goal, 12);
            b.path.count = 1;
            b.path.climb[0] = 0;
            b.path.ladder[0] = 0;
        }
    }
    while (b.path_next < b.path.count - 1) {
        const float* p = b.path.pts[b.path_next];
        const float dx = p[0] - feet[0], dy = p[1] - feet[1];
        if (dx * dx + dy * dy > 24.f * 24.f) break;  // [Ours] reached: within the hull's width
        if (b.path.ladder[b.path_next] && !(b.p.mv.on_ground && fabsf(p[2] - feet[2]) < 24.f)) break;  // v0.62.8 and off the ladder
        ++b.path_next;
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
    int k = b.path_next;
    const float eye[3] = {feet[0], feet[1], feet[2] + 36.f};
    for (int j = b.path_next + 1; j < b.path.count; ++j) {
        const float* p = b.path.pts[j];
        const float dx = p[0] - feet[0], dy = p[1] - feet[1];
        if (dx * dx + dy * dy > tune_.path_lookahead * tune_.path_lookahead) break;
        if (b.path.ladder[j]) break;  // v0.62.8 to the ladder first
        // v0.51.5 [SDK] NextBot's PathFollower only skips ahead to a point its hull can move to
        // straight (a traversability test with the bot's hull), not one merely in sight: a
        // ray let the bots cut corners and catch on door frames and railings. The hull is
        // swept a step height up so stairs and kerbs do not count as blocking.
        if (c.world) {
            const float lo[3] = {-16.f, -16.f, 0.f}, hi[3] = {16.f, 16.f, 71.f - b.p.mp.step_height};
            const float a0[3] = {feet[0], feet[1], feet[2] + b.p.mp.step_height};
            const float a1[3] = {p[0], p[1], p[2] + b.p.mp.step_height};
            coll::Trace tr;
            c.world->trace(a0, a1, lo, hi, vmapfmt::MASK_PLAYERSOLID, &tr);
            if (tr.fraction < 1.f || tr.start_solid) break;
        } else {
            const float to[3] = {p[0], p[1], p[2] + 36.f};
            if (!sees(c, eye, to)) break;
        }
        k = j;
    }
    // v0.52 [Bin] a closed door in the way (CBotDoorEnumerator, "Look at door to open it"):
    // the hull swept toward the next waypoint, within the player's use reach ([Ours] 96, as
    // ent::System's kUseRadius), hits a door's brush; the bot opens it.
    if (c.world && c.ents) {
        const float* q = b.path.pts[b.path_next];
        float dx = q[0] - feet[0], dy = q[1] - feet[1];
        const float d = sqrtf(dx * dx + dy * dy);
        if (d > 1.f) {
            const float reach = d < 96.f ? d : 96.f;
            dx /= d;
            dy /= d;
            const float lo[3] = {-16.f, -16.f, 0.f}, hi[3] = {16.f, 16.f, 71.f - b.p.mp.step_height};
            const float a0[3] = {feet[0], feet[1], feet[2] + b.p.mp.step_height};
            const float a1[3] = {feet[0] + dx * reach, feet[1] + dy * reach, a0[2]};
            coll::Trace tr;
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
    const float* p = b.path.pts[k];
    const float dx = p[0] - feet[0], dy = p[1] - feet[1];
    const float len = sqrtf(dx * dx + dy * dy);
    if (len < 1.f) return;
    const float wx = dx / len, wy = dy / len;
    const float yr = b.p.yaw * kDeg;
    in->forward = wx * cosf(yr) + wy * sinf(yr);
    in->right = wx * sinf(yr) - wy * cosf(yr);
}

// v0.45: items. A bot takes, from the items lying within sb_neighbor_range 300 of it (and
// within sb_max_battlestation_range_from_human 750 of the player), a gun of a higher "Tier"
// than its own, a kit or pills into an empty slot, and ammo when its primary is short. [Bin]
// sb_max_team_melee_weapons 0: no melee weapons. It uses a kit on itself below
// v0.49 the heal choice below (from the game's own thresholds).
void SurvivorBots::use_items(int i, float dt, const Context& c, bool threat, std::vector<Event>* ev, const float** goal) {
    Bot& b = bots_[i];
    player::Player& p = b.p;
    if (p.life != player::Life::Alive || !cat_) return;
    // Using a kit.
    if (b.heal_left >= 0) {
        player::Player& t = b.heal_who == -1 ? *c.human : p;
        if (threat || t.life != player::Life::Alive || (b.heal_who == -1 && dist3(p.mv.pos, t.mv.pos) > 96.f)) {
            b.heal_left = -1;  // interrupted ([Obs] letting go cancels)
        } else if ((b.heal_left -= dt) < 0) {
            // [Bin] first_aid_heal_percent 0.8 of what is missing; clears black and white.
            const float missing = t.tune.max_health - t.health;
            t.health += missing * 0.8f;
            t.temp_health = 0;
            t.incap_count = 0;
            b.inv.slot(items::kKit) = items::Held();
            Event e;
            e.type = Event::Healed;
            e.bot = i;
            e.target = b.heal_who == -1 ? -1 : i;
            memcpy(e.pos, t.mv.pos, 12);
            ev->push_back(e);
            b.heal_who = -2;
        }
        *goal = nullptr;
        return;
    }
    // v0.49 [Bin] the heal choice (SurvivorBehavior's item check), in this order:
    //   health counts temporary health at sb_temp_health_consider_factor 0.5;
    //   "safe": no Tank alive, the bot not fighting, and the player within 400;
    //   the player below 50 and below the bot's own health + sb_toughness_buffer 15:
    //     below 30, safe, the bot has a kit, within 1000: heal the player;
    //     else the bot has pills, within 1000: give the player the pills;
    //   the bot below 30, safe, with a kit: heal itself;
    //   the bot's real health + temporary below 50, with pills: take them.
    const items::Held& kit = b.inv.slot(items::kKit);
    const bool have_kit = kit.kind && kit.kind->cls == "weapon_first_aid_kit";
    items::Held& pills = b.inv.slot(items::kPills);
    auto effective = [&](const player::Player& x) { return x.health + x.temp_health * tune_.temp_health_consider; };
    const player::Player& h = *c.human;
    const float to_human = dist3(p.mv.pos, h.mv.pos);
    const bool safe = !c.tank_alive && !threat && to_human <= 400.f;
    const float mine = effective(p);
    if (h.life == player::Life::Alive) {
        const float theirs = effective(h);
        if (theirs < 50.f && theirs < mine + tune_.toughness_buffer && to_human < 1000.f) {
            if (theirs < 30.f && safe && have_kit) {
                if (to_human <= 96.f) {  // [Bin] player_use_radius
                    b.heal_left = 5.f;   // [Bin] first_aid_kit_use_duration
                    b.heal_who = -1;
                } else {
                    *goal = h.mv.pos;
                }
                return;
            }
            if (pills.kind && c.human_inv && !c.human_inv->slot(items::kPills).kind) {
                if (to_human <= 96.f) {
                    c.human_inv->slot(items::kPills) = pills;
                    pills = items::Held();
                    Event e;
                    e.type = Event::GavePills;
                    e.bot = i;
                    memcpy(e.pos, h.mv.pos, 12);
                    ev->push_back(e);
                } else {
                    *goal = h.mv.pos;
                    return;
                }
            }
        }
    }
    if (mine < 30.f && safe && have_kit) {
        b.heal_left = 5.f;
        b.heal_who = -3;
        return;
    }
    if (pills.kind && player::total_health(p) < 50.f) {
        // [Bin] pain_pills_health_value 50 temporary, up to 100 in all; adrenaline 25.
        const float add = pills.kind->cls == "weapon_adrenaline" ? 25.f : 50.f;
        p.temp_health += add;
        if (p.health + p.temp_health > 100.f) p.temp_health = 100.f - p.health;
        pills = items::Held();
        Event e;
        e.type = Event::Pills;
        e.bot = i;
        memcpy(e.pos, p.mv.pos, 12);
        ev->push_back(e);
    }
    // Fetching.
    if (!c.pickups || !c.ents || threat) {
        b.fetch = -1;
        return;
    }
    auto wanted = [&](int k) -> bool {
        const items::Kind* kd = c.pickups->kind(k);
        if (c.pickups->box_type(k)) return false;
        if (c.pickups->is_ammo(k)) {
            const items::Held& pr = b.inv.slot(items::kPrimary);
            const int m = pr.kind ? items::ammo_max(pr.kind->ammo) : -1;
            return m > 0 && pr.state.reserve < m / 2;
        }
        if (!kd || !kd->melee.empty() || kd->type == "melee" || kd->type == "chainsaw") return false;
        if (kd->slot == items::kPrimary && kd->gun_like() && kd->type != "carried_prop") {
            const items::Held& pr = b.inv.slot(items::kPrimary);
            return !pr.kind || kd->tier > pr.kind->tier;
        }
        if (kd->cls == "weapon_first_aid_kit") return !b.inv.slot(items::kKit).kind;
        if (kd->cls == "weapon_pain_pills" || kd->cls == "weapon_adrenaline") return !b.inv.slot(items::kPills).kind;
        return false;
    };
    if (b.fetch >= 0) {
        float at[3];
        b.fetch_for += dt;
        // Gone, taken by someone else, no longer wanted, or out of reach for too long
        // ([Ours] 10 s, the proximity timeout).
        const float eye_f[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + player::eye_height(p)};
        if (!c.pickups->position(b.fetch, *c.ents, at) || !wanted(b.fetch) || b.fetch_for > tune_.enforce_proximity_timeout) {
            if (b.fetch_for > tune_.enforce_proximity_timeout) {
                // v0.50 [Ours] out of reach: not tried again for 30 s. Before, the same item was
                // picked again the next frame, so bots circled under an item on a shelf or behind
                // a counter for good, the one stuck beneath it jumping (your reports).
                int slot = 0;
                for (int k = 1; k < 4; ++k)
                    if (b.given_up_until[k] < b.given_up_until[slot]) slot = k;
                b.given_up[slot] = b.fetch;
                b.given_up_until[slot] = clock_ + 30.f;
                LOGI("bots: %s gave up on reaching pickup %d", b.name, b.fetch);
            }
            b.fetch = -1;
        } else if (dist3(eye_f, at) <= 96.f) {  // [Bin] player_use_radius 96, from the eye as the player's use
            const items::Kind* kd = c.pickups->kind(b.fetch);
            const bool ammo = c.pickups->is_ammo(b.fetch);
            if (c.pickups->take(b.fetch, b.inv, *c.ents, c.data_dir, c.filter)) {
                items::Held& g = gun(b);
                if (g.kind && g.state.clip < 0) g.state.clip = weapon::clip_cap(g.state, g.kind->gun);
                b.reload_left = -1;
                Event e;
                e.type = Event::Took;
                e.bot = i;
                e.kind = ammo ? nullptr : kd;
                memcpy(e.pos, at, 12);
                ev->push_back(e);
            }
            b.fetch = -1;
        } else {
            static float fetch_at[kMax][3];
            memcpy(fetch_at[i], at, 12);
            *goal = fetch_at[i];
            return;
        }
    }
    if (b.fetch < 0 && c.human->life == player::Life::Alive && clock_ >= b.fetch_look) {
        b.fetch_look = clock_ + 0.5f;  // [Ours] look twice a second (a sight trace per item)
        const float eye[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + 64.f};
        float best = tune_.neighbor_range;
        for (int k = 0; k < c.pickups->count(); ++k) {
            float at[3];
            bool skip = false;
            for (int g = 0; g < 4; ++g) skip = skip || (b.given_up[g] == k && clock_ < b.given_up_until[g]);
            for (int o = 0; o < count_; ++o) skip = skip || (o != i && bots_[o].fetch == k);  // [Ours] one bot per item
            if (skip) continue;
            if (!c.pickups->position(k, *c.ents, at) || !wanted(k)) continue;
            const float d = dist3(p.mv.pos, at);
            if (d >= best || dist3(c.human->mv.pos, at) > tune_.max_range_from_human) continue;
            const float up[3] = {at[0], at[1], at[2] + 8.f};
            if (!sees(c, eye, up)) continue;
            best = d;
            b.fetch = k;
            b.fetch_for = 0;
        }
    }
}

void SurvivorBots::think(int i, float dt, const Context& c, std::vector<Event>* ev) {
    phase(kPhaseReact);  // v0.54.2: claws, pins, staggers
    Bot& b = bots_[i];
    player::Player& p = b.p;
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
            player::take_damage(p, d);
        }
        // v0.50: the specials' pins, spit and charges.
        const float sd = c.crowd && !c.stationed ? c.crowd->take_special_damage(i) : 0.f;
        if (sd > 0) {
            dmg::Info d;
            d.amount = sd;
            d.type = dmg::kSlash;
            d.attacker = dmg::Attacker::Infected;
            player::take_damage(p, d);
        }
    }
    if (p.life != b.was) {
        Event e;
        e.type = p.life == player::Life::Incapacitated ? Event::Incapacitated : p.life == player::Life::Dead ? Event::Died : Event::Revived;
        e.bot = i;
        e.target = i;
        memcpy(e.pos, p.mv.pos, 12);
        if (p.life != player::Life::Alive) ev->push_back(e);
        if (p.life != player::Life::Alive) b.heal_left = -1;
        b.was = p.life;
    }
    player::Input in;
    in.ladders = c.ladders;
    in.ladder_count = c.ladder_count;
    // v0.50: held by a special: the bot can do nothing; the special moves it.
    demo::InfectedCrowd::PinInfo held;
    b.pin_act[0] = 0;
    if (p.life != player::Life::Dead && c.crowd && !c.stationed && c.crowd->pin_of(i, &held)) {
        b.heal_left = -1;
        b.reload_left = -1;
        held_activity(held.pin, held.speed > 0, p.mv.on_ground, b.pin_act, sizeof b.pin_act);
        player::update(p, in, dt, *c.world);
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
        else if (player::controlled(p)) follow_net(b, c, dt);
        else {
            flung_activity(p, b.pin_act, sizeof b.pin_act);
            player::update(p, in, dt, *c.world);
        }
        return;
    }
    // v0.51.1: thrown by a Tank: flying, then getting up (player::update keeps control away).
    if (!player::controlled(p)) {
        flung_activity(p, b.pin_act, sizeof b.pin_act);
        b.heal_left = -1;
        b.reload_left = -1;
        player::update(p, in, dt, *c.world);
        return;
    }
    // v0.50: staggered or knocked aside: carried along, no control.
    float sv[2];
    if (p.life == player::Life::Alive && c.crowd && !c.stationed && c.crowd->staggered(i, sv)) {
        b.heal_left = -1;
        p.mv.vel[0] = sv[0];
        p.mv.vel[1] = sv[1];
        player::update(p, in, dt, *c.world);
        return;
    }
    const float eye_h = player::eye_height(p);
    const float eye[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + eye_h};
    const player::Player& h = *c.human;
    phase(kPhaseTargets);  // v0.54.2

    // Threats. v0.49 [Bin] the bot fires only at a threat that is dangerous to itself or to a
    // teammate (sbot::common_dangerous_if_seen; "seen" by that survivor). [Ours] the target is
    // the nearest such infected the bot can see, within sb_threat_very_far_range, looking at
    // no more than 8 that it can see (the game's own choice among threats is not read yet).
    int best = -1;
    // v0.49 hardware fix: the scan below (sorting, line-of-sight traces) runs every 0.2 s per
    // bot, the bots a frame or more apart; in between the bot keeps its target while that
    // infected lives. [Ours] (the c1m1 logs: bots 16-41 ms of a frame scanning every frame).
    constexpr float kThreatScanPeriod = 0.2f;
    if (b.scan_in < 0) b.scan_in = 0.067f * static_cast<float>(i % 3);
    b.scan_in -= dt;
    bool scan = b.scan_in <= 0;
    if (scan) b.scan_in += kThreatScanPeriod;
    if (b.scan_in < 0) b.scan_in = kThreatScanPeriod;  // a long frame: no catching up
    if (!scan && c.crowd && b.target_uid) {
        for (int k = 0; k < c.crowd->count(); ++k)
            if (c.crowd->uid(k) == b.target_uid) {
                if (infected::alive(&c.crowd->agent(k))) best = k;
                break;
            }
        if (best < 0) scan = true;  // the target died or went: look again now
    }
    if (scan && c.crowd) {
        const infected::Tuning& it = c.crowd->tuning();
        struct Cand {
            float d;
            int k;
        };
        static Cand cand[256];
        int nc = 0;
        for (int k = 0; k < c.crowd->count() && nc < 256; ++k) {
            const infected::Agent& a = c.crowd->agent(k);
            if (!infected::alive(&a)) continue;
            const float chest[3] = {a.pos[0], a.pos[1], a.pos[2] + it.hull_height * 0.7f};
            const float d = dist3(eye, chest);
            if (d <= tune_.threat_very_far) cand[nc++] = {d, k};
        }
        std::sort(cand, cand + nc, [](const Cand& x, const Cand& y) { return x.d < y.d; });
        // The survivors it may be dangerous to: this bot, the human, the other bots.
        struct Surv {
            float eye[3];
            bool self;
        };
        Surv sv[kMax + 1];
        int ns = 0;
        sv[ns++] = {{eye[0], eye[1], eye[2]}, true};
        if (h.life != player::Life::Dead) sv[ns++] = {{h.mv.pos[0], h.mv.pos[1], h.mv.pos[2] + player::eye_height(h)}, false};
        for (int k = 0; k < count_; ++k) {
            if (k == i || !bots_[k].ok || !bots_[k].shown || bots_[k].p.life == player::Life::Dead) continue;
            const player::Player& o = bots_[k].p;
            sv[ns++] = {{o.mv.pos[0], o.mv.pos[1], o.mv.pos[2] + player::eye_height(o)}, false};
        }
        // v0.49 hardware fix: every line-of-sight trace counts against a budget per bot per think
        // (c1m1 log: ~230 calm wanderers within 1500 behind walls cost 45 ms a frame for three
        // bots). A calm one farther than threat_far from every survivor can never be dangerous
        // (common_dangerous_if_seen), so it is skipped before any trace. [Ours]
        constexpr int kTraceBudget = 12;
        int looked = 0, traces = 0;
        for (int n = 0; n < nc && best < 0 && looked < 8 && traces < kTraceBudget; ++n) {
            const infected::Agent& a = c.crowd->agent(cand[n].k);
            const float chest[3] = {a.pos[0], a.pos[1], a.pos[2] + it.hull_height * 0.7f};
            const bool calm = infected::is_calm(a.state);
            if (calm) {
                bool near_someone = false;
                for (int s = 0; s < ns && !near_someone; ++s) near_someone = dist3(sv[s].eye, chest) < tune_.threat_far;
                if (!near_someone) continue;
            }
            ++traces;
            if (!sees(c, eye, chest)) continue;
            ++looked;
            int crowd = -1;  // counted when first needed
            for (int s = 0; s < ns && best < 0; ++s) {
                const float d = dist3(sv[s].eye, chest);
                if (calm && crowd < 0 && d >= tune_.threat_medium && d < tune_.threat_far) {
                    crowd = 0;
                    for (int k = 0; k < c.crowd->count() && crowd < sbot::kThreatCrowd; ++k) {
                        if (k == cand[n].k) continue;
                        const infected::Agent& o = c.crowd->agent(k);
                        if (infected::alive(&o) && dist3(o.pos, a.pos) < sbot::kThreatCrowdRange) ++crowd;
                    }
                }
                if (!sbot::common_dangerous_if_seen(d, calm, crowd < 0 ? 0 : crowd, tune_)) continue;
                if (sv[s].self) {
                    best = cand[n].k;
                } else if (traces < kTraceBudget) {
                    ++traces;
                    if (sees(c, sv[s].eye, chest)) best = cand[n].k;
                }
            }
        }
    }
    // v0.50 [Ours] a special holding a survivor comes first (the nearest the bot can see), then
    // any other special in sight within the far threat range, then the commons above.
    if (scan && c.crowd) {
        int pick = -1;
        float pd = 1e30f;
        bool pick_pins = false;
        for (int k = 0; k < c.crowd->count(); ++k) {
            const infected::Agent& a = c.crowd->agent(k);
            if (a.cls == special::Class::None || !infected::alive(&a)) continue;
            const bool pins = a.pin != infected::Pin::None;
            if (pick_pins && !pins) continue;
            const float chest[3] = {a.pos[0], a.pos[1], a.pos[2] + 40.f};
            const float d = dist3(eye, chest);
            if (d > tune_.threat_very_far || (!pins && d > tune_.threat_far)) continue;
            if ((pins == pick_pins && d >= pd) || !sees(c, eye, chest)) continue;
            pick = k;
            pd = d;
            pick_pins = pins;
        }
        if (pick >= 0) best = pick;
    }
    const uint32_t best_uid = best >= 0 && c.crowd ? c.crowd->uid(best) : 0;
    const bool same = best_uid == b.target_uid && (best >= 0) == (b.target >= 0);  // the same infected, index may differ
    b.target_uid = best_uid;
    if (!same) {
        b.target = best;
        b.noticed_for = 0;
    } else if (best >= 0) {
        b.target = best;
        b.noticed_for += dt;
    }

    phase(kPhaseGoals);  // v0.54.2: revives, items, the legs
    // Helping: an incapacitated survivor (the player first, then a bot) to revive.
    // v0.52 [Bin] SurvivorReviveFriend ends with "SurvivorBotSomeoneElseReviveFriend" once
    // another survivor has started the revive: a teammate someone else is reviving is left to
    // them, and the bot goes back to covering the team.
    auto revived_by_other = [&](int who) {
        for (int k = 0; k < count_; ++k)
            if (k != i && bots_[k].ok && bots_[k].help_who == who && bots_[k].help_for > 0) return true;
        return false;
    };
    int help = -2;
    const float* help_at = nullptr;
    // v0.57.1 [Bin] L4D1SurvivorLegsBattleStations: a stationed survivor (the L4D1 survivors)
    // holds its position and fights from there: no revives, items or following.
    if (p.life == player::Life::Alive && !c.stationed) {
        if (h.life == player::Life::Incapacitated && !revived_by_other(-1)) {
            help = -1;
            help_at = h.mv.pos;
        } else if (h.life != player::Life::Incapacitated) {
            float bd = 1e30f;
            for (int k = 0; k < count_; ++k) {
                if (k == i || bots_[k].p.life != player::Life::Incapacitated || revived_by_other(k)) continue;
                const float d = dist3(p.mv.pos, bots_[k].p.mv.pos);
                if (d < bd) {
                    bd = d;
                    help = k;
                    help_at = bots_[k].p.mv.pos;
                }
            }
        }
    }
    if (help != b.help_who) {
        b.help_who = help;
        b.help_for = 0;
    }

    // Movement goal: a revive first, then items, then the player.
    const float* goal = nullptr;
    const float to_human = dist3(p.mv.pos, h.mv.pos);
    bool reviving = false;
    if (help_at) {
        b.heal_left = -1;
        if (dist3(p.mv.pos, help_at) <= tune_.revive_friend_distance) {
            reviving = true;
            if (b.help_for == 0) {
                Event e;
                e.type = Event::ReviveStart;
                e.bot = i;
                e.target = help;
                memcpy(e.pos, p.mv.pos, 12);
                ev->push_back(e);
            }
            b.help_for += dt;
            if (b.help_for >= tune_.revive_duration) {
                player::Player& t = help < 0 ? *c.human : bots_[help].p;
                player::revive(t);
                if (help >= 0) bots_[help].was = player::Life::Alive;
                Event e;
                e.type = Event::Revived;
                e.bot = i;
                e.target = help;
                memcpy(e.pos, t.mv.pos, 12);
                ev->push_back(e);
                b.help_who = -2;
                b.help_for = 0;
            }
        } else {
            goal = help_at;
        }
    } else if (!c.stationed) {
        // v0.51.5 [Bin] SurvivorDislodgeVictim: a teammate held by a special is walked to (the
        // nearest such victim) until within shove range, looking at the attacker; the shove and
        // the shots below (which take a pinning special first) do the rest.
        if (p.life == player::Life::Alive && c.crowd && b.heal_left < 0) {
            float bd = 1e30f;
            for (int k = 0; k < c.crowd->count(); ++k) {
                const infected::Agent& a = c.crowd->agent(k);
                if (a.pin == infected::Pin::None || !infected::alive(&a) || a.victim == i || a.victim < -1) continue;
                const player::Player* v = a.victim == -1 ? &h : (a.victim < count_ && bots_[a.victim].ok ? &bots_[a.victim].p : nullptr);
                if (!v || v->life == player::Life::Dead) continue;
                const float d = dist3(p.mv.pos, v->mv.pos);
                if (d < bd) {
                    bd = d;
                    memcpy(b.legs_goal, v->mv.pos, sizeof b.legs_goal);
                }
            }
            if (bd < 1e29f && bd > shove_.range * 0.8f) goal = b.legs_goal;
            if (bd < 1e29f) b.moving = goal != nullptr;
        }
        const bool dislodging = goal != nullptr;
        if (!goal) use_items(i, dt, c, b.target >= 0, ev, &goal);
        // v0.51.6: before the legs and over item collecting ([Ours] the order): a bot left
        // collecting items kept a C1M4 elevator waiting.
        if (!dislodging && b.heal_left < 0 && p.life == player::Life::Alive) {
            // v0.51.5 [Bin] SurvivorLegsApproachElevator: the leader stands on an elevator
            // platform: walk to the leader until this bot stands on the same elevator ("I'm on
            // the elevator with the team leader"), then stand.
            {
                const int he = h.life != player::Life::Dead ? elevator_under(c.world, c.ents, h.mv.pos) : -1;
                int es = 0;
                if (he >= 0) {
                    // v0.62.8 [Ours] "on it" is the whole hull on the platform: the game stops a bot
                    // once any of it touches, and ours stopped dead in the doorway.
                    bool on = true;
                    for (int k = 0; k < 4 && on; ++k) {
                        const float at[3] = {p.mv.pos[0] + (k & 1 ? 16.f : -16.f), p.mv.pos[1] + (k & 2 ? 16.f : -16.f), p.mv.pos[2]};
                        on = elevator_under(c.world, c.ents, at) == he;
                    }
                    if (!on) {
                        memcpy(b.legs_goal, h.mv.pos, sizeof b.legs_goal);
                        goal = b.legs_goal;
                        b.moving = true;
                        es = 1;
                    } else {
                        goal = nullptr;
                        b.moving = false;
                        es = 2;
                    }
                }
                if (es != b.elev_state) {
                    LOGI("bots: %s %s (at %.0f %.0f %.0f)", b.name,
                         es == 1 ? "approaching the leader's elevator" : es == 2 ? "on the elevator with the team leader" : "leader not on an elevator",
                         p.mv.pos[0], p.mv.pos[1], p.mv.pos[2]);
                    b.elev_state = es;
                }
            }
        }
        const bool on_elevator_duty = b.elev_state != 0;
        if (!goal && b.heal_left < 0 && !on_elevator_duty) {
            // v0.48: the legs (game/survivor_legs, docs/SPEC_survivor_bots.md).
            sbot::LegsSense s;
            s.now = clock_;
            s.character = b.character;
            s.down = p.life != player::Life::Alive;
            s.in_combat = b.target >= 0;
            s.human = h.life != player::Life::Dead;
            s.human_alive = s.human;
            memcpy(s.human_pos, h.mv.pos, sizeof s.human_pos);
            s.human_dist = to_human;
            s.human_in_combat = human_in_combat_;
            // [Bin] sb_reachability_cache_lifetime: the walk test is kept 3 s.
            if (clock_ - b.reach_at >= tune_.reachability_cache_lifetime) {
                b.reach_at = clock_;
                static navm::Path probe;
                b.reach = !(c.nav && c.nav->ok()) || c.nav->find_path(p.mv.pos, h.mv.pos, p.mp.step_height, 16.f, &probe, kClimb, true);
            }
            s.human_reachable = b.reach;
            // A teammate in sight: the human first, then the other bots.
            {
                bool seen = false;
                if (h.life != player::Life::Dead) {
                    const float he[3] = {h.mv.pos[0], h.mv.pos[1], h.mv.pos[2] + player::eye_height(h)};
                    seen = sees(c, eye, he);
                }
                for (int k = 0; k < count_ && !seen; ++k) {
                    if (k == i || !bots_[k].ok || !bots_[k].shown || bots_[k].p.life == player::Life::Dead) continue;
                    const float be[3] = {bots_[k].p.mv.pos[0], bots_[k].p.mv.pos[1], bots_[k].p.mv.pos[2] + 48.f};
                    seen = sees(c, eye, be);
                }
                if (seen) b.seen_mate_at = clock_;
            }
            s.teammate_seen_ago = clock_ - b.seen_mate_at;
            // The end saferoom and the flows.
            if (c.nav && c.nav->ok()) {
                if (goal_nav_ != c.nav) find_goal(*c.nav);
                const float fs = c.nav->flow(c.nav->find_area(p.mv.pos));
                const float fh = h.life != player::Life::Dead ? c.nav->flow(c.nav->find_area(h.mv.pos)) : -1.f;
                s.flow_self = fs;
                s.flow_lead = fh;
                if (goal_area_ >= 0) {
                    const float fg = c.nav->flow(goal_area_);
                    s.goal = true;
                    memcpy(s.goal_pos, goal_pos_, sizeof s.goal_pos);
                    s.move_on = fg >= 0 && ((fs >= 0 && fg - fs < tune_.move_on_flow) || (fh >= 0 && fg - fh < tune_.move_on_flow));
                }
            }
            // The primary threat: the infected being shot. [Bin] a common one is dangerous when
            // rushing within 36 units, and makes a bot back off (within 125) only when five or
            // more are about within 500.
            if (b.target >= 0 && c.crowd) {
                const infected::Agent& a = c.crowd->agent(b.target);
                s.threat = true;
                s.threat_id = b.target;
                memcpy(s.threat_pos, a.pos, sizeof s.threat_pos);
                s.threat_dist = dist3(p.mv.pos, a.pos);
                s.threat_visible = true;  // targets are only kept while in sight
                s.threat_dangerous = s.threat_dist <= tune_.common_danger_close &&
                                     (a.state == infected::State::Chase || a.state == infected::State::Attack);
                if (s.threat_dangerous) {
                    int near = 0;
                    for (int k = 0; k < c.crowd->count() && near < tune_.common_danger_crowd; ++k) {
                        const infected::Agent& o = c.crowd->agent(k);
                        if (infected::alive(&o) && !infected::is_calm(o.state) && dist3(p.mv.pos, o.pos) < tune_.common_danger_crowd_range) ++near;
                    }
                    s.danger_range = near >= tune_.common_danger_crowd ? tune_.common_danger_range : 0.f;
                }
            }
            memcpy(s.self_pos, p.mv.pos, sizeof s.self_pos);
            // v0.48 battle stations and orphans.
            if (c.nav && c.nav->ok()) {
                const int ba = c.nav->find_area(p.mv.pos);
                const int ha = h.life != player::Life::Dead ? c.nav->find_area(h.mv.pos) : -1;
                const uint32_t arena = navm::kNavFinale | navm::kNavBattlefield;
                s.in_battlefield = ba >= 0 && (c.nav->spawn_attr(ba) & arena);
                s.human_in_battlefield = ha >= 0 && (c.nav->spawn_attr(ha) & arena);
                if (b.legs.current() == sbot::Legs::BattleStations || (s.in_battlefield && b.station < 0)) {
                    if (clock_ >= b.station_next) {
                        b.station_next = clock_ + 0.5f + 1.5f * frand(&b.rng);  // [Bin] every 0.5 to 2 s
                        pick_station(i, *c.nav, h.mv.pos);
                    }
                } else {
                    b.station = -1;
                }
                if (b.station >= 0) {
                    const vnavfmt::VnavArea& r = c.nav->area(b.station);
                    s.station = true;
                    s.station_pos[0] = (r.x0 + r.x1) * 0.5f;
                    s.station_pos[1] = (r.y0 + r.y1) * 0.5f;
                    s.station_pos[2] = c.nav->height(b.station, s.station_pos[0], s.station_pos[1]);
                }
            }
            if (orphan_of_[i] != -2) {
                const int o = orphan_of_[i];
                const player::Player& op = o < 0 ? h : bots_[o].p;
                s.orphan = true;
                s.orphan_id = o;
                memcpy(s.orphan_pos, op.mv.pos, sizeof s.orphan_pos);
                s.orphan_dist = dist3(p.mv.pos, op.mv.pos);
                s.orphan_alive = op.life != player::Life::Dead;
                const float oe[3] = {op.mv.pos[0], op.mv.pos[1], op.mv.pos[2] + 48.f};
                s.orphan_seen = sees(c, eye, oe);
            } else if (b.legs.current() == sbot::Legs::CoverOrphan) {
                s.orphan = true;  // still covering: was it reunited or did it stop being one?
                s.orphan_id = -3;
                s.orphan_still = false;
            }
            sbot::LegsOut lo;
            b.legs.update(s, tune_, &b.rng, &lo);
            if (b.legs.current() != b.legs_was) {
                LOGI("bots: %s legs %s -> %s (%s)", b.name, sbot::legs_name(b.legs_was), sbot::legs_name(b.legs.current()), lo.reason ? lo.reason : "");
                b.legs_was = b.legs.current();
            }
            if (lo.speak) {
                Event e;
                e.type = Event::Speak;
                e.bot = i;
                e.speech = lo.speak;
                memcpy(e.pos, p.mv.pos, 12);
                ev->push_back(e);
            }
            b.moving = lo.move != sbot::LegsOut::Stand;
            if (lo.move == sbot::LegsOut::To) {
                memcpy(b.legs_goal, lo.to, sizeof b.legs_goal);
                goal = b.legs_goal;
            } else if (lo.move == sbot::LegsOut::Away) {
                // [Ours] backing off: a point sb_separation_range away, straight from the threat.
                float dx = p.mv.pos[0] - lo.to[0], dy = p.mv.pos[1] - lo.to[1];
                const float l = sqrtf(dx * dx + dy * dy);
                dx = l > 1.f ? dx / l : 1.f;
                dy = l > 1.f ? dy / l : 0.f;
                b.legs_goal[0] = p.mv.pos[0] + dx * tune_.separation_range;
                b.legs_goal[1] = p.mv.pos[1] + dy * tune_.separation_range;
                b.legs_goal[2] = p.mv.pos[2];
                goal = b.legs_goal;
            }
            // v0.50.1 [Obs] once the human is in the end saferoom the bots walk all the way in.
            // v0.62.8 [Bin] SurvivorCheckpointReached: a bot inside waits there; every 1 to 2 s,
            // if the saferoom's open door is within 150 units, it walks to a random point of the
            // room's largest area, so none stands in the doorway.
            if (c.nav && c.nav->ok() && goal_area_ >= 0 && h.life != player::Life::Dead) {
                auto inside = [&](const float* at) {
                    const int ar = c.nav->find_area(at);
                    const uint32_t f = ar >= 0 ? c.nav->spawn_attr(ar) : 0u;
                    return (f & navm::kNavCheckpoint) && !(f & navm::kNavPlayerStart);
                };
                if (inside(p.mv.pos)) {
                    if (clock_ >= b.room_next) {
                        b.room_next = clock_ + 1.f + frand(&b.rng);
                        if (c.ents && c.ents->open_checkpoint_door_near(p.mv.pos, 150.f)) {
                            const vnavfmt::VnavArea& r = c.nav->area(goal_area_);
                            b.room_goal[0] = r.x0 + (r.x1 - r.x0) * frand(&b.rng);
                            b.room_goal[1] = r.y0 + (r.y1 - r.y0) * frand(&b.rng);
                            b.room_goal[2] = c.nav->height(goal_area_, b.room_goal[0], b.room_goal[1]);
                            b.room_walk = true;
                        }
                    }
                    const float dx = b.room_goal[0] - p.mv.pos[0], dy = b.room_goal[1] - p.mv.pos[1];
                    if (dx * dx + dy * dy < 24.f * 24.f) b.room_walk = false;
                    goal = b.room_walk ? b.room_goal : nullptr;
                    b.moving = goal != nullptr;
                } else {
                    b.room_walk = false;
                    b.room_next = 0;
                    if (inside(h.mv.pos)) {
                        memcpy(b.legs_goal, goal_pos_, sizeof b.legs_goal);
                        goal = b.legs_goal;
                        b.moving = true;
                    }
                }
            }
        }
    }
    // v0.56.1 [Ours] a bot in fire (within a flame's burn reach, fire::Inferno::burns) walks
    // straight away from the flames around it, two flame spacings, before anything else. The
    // game's own fire avoidance (nav areas marked damaging, [SDK]) is not done.
    if (p.life == player::Life::Alive && c.flames && c.flame_count > 0) {
        const float reach = fire::kSpacing * 0.5f + 16.f;
        float sx = 0, sy = 0;
        int n = 0;
        for (int k = 0; k < c.flame_count; ++k) {
            const float dx = p.mv.pos[0] - c.flames[k][0], dy = p.mv.pos[1] - c.flames[k][1], dz = p.mv.pos[2] - c.flames[k][2];
            if (dx * dx + dy * dy <= reach * reach && dz > -fire::kSurfaceOffset * 2.f && dz < 64.f) {
                sx += c.flames[k][0];
                sy += c.flames[k][1];
                ++n;
            }
        }
        if (n > 0) {
            float dx = p.mv.pos[0] - sx / n, dy = p.mv.pos[1] - sy / n;
            const float l = sqrtf(dx * dx + dy * dy);
            dx = l > 1.f ? dx / l : 1.f;
            dy = l > 1.f ? dy / l : 0.f;
            b.legs_goal[0] = p.mv.pos[0] + dx * fire::kSpacing * 2.f;
            b.legs_goal[1] = p.mv.pos[1] + dy * fire::kSpacing * 2.f;
            b.legs_goal[2] = p.mv.pos[2];
            goal = b.legs_goal;
            b.moving = true;
        }
    }
    phase(kPhaseSteer);  // v0.54.2
    const bool healing = b.heal_left >= 0;
    if (p.life == player::Life::Alive && goal && !reviving && !healing) {
        steer(b, c, goal, dt, &in);
        // Stuck: a jump ([Ours] after a second without progress).
        const float moved = dist3(p.mv.pos, b.last_pos);
        b.stuck_for = moved < 8.f * dt ? b.stuck_for + dt : 0;
        if (b.stuck_for > 1.f && p.mv.on_ground) {
            in.jump = true;
            b.stuck_for = 0;
            b.repath_in = 0;  // v0.51.5 [Ours] and a fresh path from where it stands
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
    in.duck = reviving || (c.world && c.world->in_trigger(probe, 1));

    // [Bin] sb_enforce_proximity_range / _lookat_timeout: a bot farther than 1500 from the player
    // and out of their sight for 10 s is brought back to them.
    if (p.life == player::Life::Alive && h.life == player::Life::Alive && c.human_eye && !c.stationed) {
        const float chest[3] = {p.mv.pos[0], p.mv.pos[1], p.mv.pos[2] + 48.f};
        const bool far = to_human > tune_.enforce_proximity_range || (b.blocked_for >= 2.f && to_human > tune_.max_range_from_human);
        b.unseen_far_for = far && !sees(c, c.human_eye, chest) ? b.unseen_far_for + dt : 0;
        if (b.unseen_far_for > tune_.enforce_proximity_timeout) {
            b.unseen_far_for = 0;
            player::spawn(p, h.mv.pos, h.yaw, *c.world);
            b.path.count = 0;
            b.blocked_for = 0;
            b.progress_d = 1e30f;
            LOGI("bots: %s brought back to the player", b.name);
        }
    }

    // Aim: at the threat (combat saccade), else where it is going or the player's view.
    float want_yaw = b.aim_yaw, want_pitch = 0;
    float speed = tune_.normal_saccade_speed;
    if (b.target >= 0 && c.crowd) {
        const infected::Agent& a = c.crowd->agent(b.target);
        const float chest[3] = {a.pos[0], a.pos[1], a.pos[2] + c.crowd->tuning().hull_height * 0.7f};
        const float d[3] = {chest[0] - eye[0], chest[1] - eye[1], chest[2] - eye[2]};
        want_yaw = atan2f(d[1], d[0]) / kDeg;
        want_pitch = -atan2f(d[2], sqrtf(d[0] * d[0] + d[1] * d[1])) / kDeg;
        speed = tune_.combat_saccade_speed;
    } else if (help_at) {
        want_yaw = atan2f(help_at[1] - p.mv.pos[1], help_at[0] - p.mv.pos[0]) / kDeg;
        want_pitch = 30.f;
    } else if (b.look_set) {  // v0.57.1
        const float d[3] = {b.look_at[0] - eye[0], b.look_at[1] - eye[1], b.look_at[2] - eye[2]};
        want_yaw = atan2f(d[1], d[0]) / kDeg;
        want_pitch = -atan2f(d[2], sqrtf(d[0] * d[0] + d[1] * d[1])) / kDeg;
    } else if (goal && (p.mv.vel[0] * p.mv.vel[0] + p.mv.vel[1] * p.mv.vel[1]) > 100.f) {
        want_yaw = atan2f(p.mv.vel[1], p.mv.vel[0]) / kDeg;
    } else {
        // v0.49 [Ours] idle glances: every 2 to 4 s the bot looks either at the player (their
        // face, when the player is in sight within 600) or somewhere around it. It used to copy
        // the player's own view, which made every bot stare where the player stared.
        if (clock_ >= b.look_next) {
            b.look_next = clock_ + 2.f + 2.f * frand(&b.rng);
            b.look_player = frand(&b.rng) < 0.6f;
            b.look_yaw = b.aim_yaw + (frand(&b.rng) - 0.5f) * 150.f;
        }
        bool at_player = false;
        if (b.look_player && h.life != player::Life::Dead && c.human_eye && dist3(p.mv.pos, h.mv.pos) < 600.f) {
            const float d[3] = {c.human_eye[0] - eye[0], c.human_eye[1] - eye[1], c.human_eye[2] - eye[2]};
            if (sees(c, eye, c.human_eye)) {
                want_yaw = atan2f(d[1], d[0]) / kDeg;
                want_pitch = -atan2f(d[2], sqrtf(d[0] * d[0] + d[1] * d[1])) / kDeg;
                at_player = true;
            }
        }
        if (!at_player) want_yaw = b.look_yaw;
    }
    b.aim_yaw = sbot::saccade(b.aim_yaw, want_yaw, speed, dt);
    b.aim_pitch = sbot::saccade(b.aim_pitch, want_pitch, speed, dt);
    if (b.climbing) b.aim_yaw = b.climb_yaw, b.aim_pitch = b.climb_pitch;  // v0.62.8 it climbs where it looks
    p.yaw = b.aim_yaw;
    p.pitch = b.aim_pitch;

    // The gun in hand: [Data] its script's cycle time, clip, bullets, spread and range;
    // reloads draw on the reserve ([Bin] ammo maximums; the pistol's never runs out).
    // Incapacitated: the pistol, [Bin] survivor_incapacitated_cycle_time 0.3 at the least,
    // accuracy penalty 0.4, reload multiplier 1.25.
    auto shoulder = [&] {  // v0.62.8 [Bin] player::avoid_teammates
        if (c.stationed || reviving || healing) return;
        if (b.climbing) return;
        player::Mate m[kMax + 1];
        player::avoid_teammates(p, true, m, mates(i, c.human, m, kMax + 1), *c.world, &in);
    };
    const bool down = p.life == player::Life::Incapacitated;
    items::Held& g = down ? b.inv.slot(items::kSecondary) : gun(b);
    if (!g.kind) {
        shoulder();
        player::update(p, in, dt, *c.world);
        return;
    }
    const weapon::Script& gs = g.kind->gun;
    const char* suf = g.kind->survivor_suffix(g.state.dual);
    if (g.state.clip < 0) g.state.clip = weapon::clip_cap(g.state, gs);
    const float now = clock_;
    if (b.reload_left >= 0) {
        b.reload_left -= dt * (down ? 1.f / 1.25f : 1.f);
        if (b.reload_left < 0) {
            int need = weapon::clip_cap(g.state, gs) - g.state.clip;
            if (g.state.reserve >= 0 && need > g.state.reserve) need = g.state.reserve;
            if (need > 0) {
                g.state.clip += need;
                if (g.state.reserve >= 0) g.state.reserve -= need;
            }
        }
    }
    const bool moving_now = (p.mv.vel[0] * p.mv.vel[0] + p.mv.vel[1] * p.mv.vel[1]) > 100.f;
    float floor_spread = p.mv.ducked ? gs.min_ducking : gs.min_standing;
    if (!p.mv.on_ground) floor_spread = gs.min_in_air;
    else if (moving_now) floor_spread = gs.max_movement;
    b.spread -= gs.spread_decay * dt;
    if (b.spread < floor_spread) b.spread = floor_spread;
    auto start_reload = [&]() {
        if (g.state.reserve == 0 || g.state.clip >= weapon::clip_cap(g.state, gs)) return;
        // [SDK] a reload lasts its sequence: here the survivor's own reload gesture; a shotgun's
        // ([Data] _START, _LOOP per shell, _END) the three for the shells it needs.
        const anim::SeqRef rs = find_act(b, "ACT_RELOAD_", suf);
        float t = seq_time(b, rs);
        if (!strcmp(suf, "SHOTGUN") || !strcmp(suf, "PUMPSHOTGUN")) {
            char la[48];
            snprintf(la, sizeof la, "ACT_RELOAD_%s_LOOP", suf);
            const float loop = seq_time(b, anim::select_weighted(b.rig, la, &b.rng));
            snprintf(la, sizeof la, "ACT_RELOAD_%s_END", suf);
            const float end = seq_time(b, anim::select_weighted(b.rig, la, &b.rng));
            int shells = weapon::clip_cap(g.state, gs) - g.state.clip;
            if (g.state.reserve >= 0 && shells > g.state.reserve) shells = g.state.reserve;
            t += loop * static_cast<float>(shells) + end;
        }
        if (t <= 0) t = 1.70f;  // v_pistolA's reload (weapon::State's default)
        b.reload_left = t;
        b.anim.play_gesture(rs);
        Event r;
        r.type = Event::Reload;
        r.bot = i;
        r.kind = g.kind;
        memcpy(r.pos, eye, 12);
        ev->push_back(r);
    };
    if (b.target >= 0 && c.crowd && b.noticed_for >= tune_.notice_time && b.reload_left < 0 && now >= b.next_shot && !reviving &&
        b.heal_left < 0 && g.state.clip > 0 && !b.hide_gun) {
        const infected::Agent& a = c.crowd->agent(b.target);
        const infected::Tuning& it = c.crowd->tuning();
        // On target when the aim is within the infected's width at that range.
        const float chest[3] = {a.pos[0], a.pos[1], a.pos[2] + it.hull_height * 0.7f};
        const float d = dist3(eye, chest);
        const float yr = b.aim_yaw * kDeg, pr = b.aim_pitch * kDeg;
        const float fwd[3] = {cosf(pr) * cosf(yr), cosf(pr) * sinf(yr), -sinf(pr)};
        const float to[3] = {(chest[0] - eye[0]) / d, (chest[1] - eye[1]) / d, (chest[2] - eye[2]) / d};
        const float dot = fwd[0] * to[0] + fwd[1] * to[1] + fwd[2] * to[2];
        if (dot > cosf(atan2f(it.hull_radius, d))) {
            const float cyc = down && gs.cycle_time < 0.3f ? 0.3f : gs.cycle_time;
            b.next_shot = now + cyc;
            --g.state.clip;
            const float rgt[3] = {sinf(yr), -cosf(yr), 0};
            const float upv[3] = {sinf(pr) * cosf(yr), sinf(pr) * sinf(yr), cosf(pr)};
            const float sp = (b.spread + (down ? 0.4f * b.spread : 0.f)) * kDeg;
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
                    const float ox = o.pos[0] - eye[0], oy = o.pos[1] - eye[1];
                    if (ox * ox + oy * oy > ht * ht) continue;
                    const float top[3] = {o.pos[0], o.pos[1], o.pos[2] + it.hull_height};
                    const float t = ray_capsule(eye, dir, o.pos, top, it.hull_radius);
                    if (t > 0 && t < ht) {
                        ht = t;
                        hit = k;
                    }
                }
                if (hit < 0) continue;
                const infected::Agent& o = c.crowd->agent(hit);
                const float at[3] = {eye[0] + dir[0] * ht, eye[1] + dir[1] * ht, eye[2] + dir[2] * ht};
                if (!sees(c, eye, at)) continue;
                // [Bin] away from the head: z_non_head_damage_factor_<difficulty>; the head
                // ([Ours] the top 8 units of the hull) kills a common outright.
                const bool head = at[2] > o.pos[2] + it.hull_height - 8.f;
                float bonus = 1.f;  // v0.56.1 [Bin] tune::shotgun_bonus
                if (gs.buckshot_ammo && (o.cls == special::Class::None || (o.cls == special::Class::Witch && c.witch_shotgun_bonus))) {
                    const float dx = o.pos[0] - p.mv.pos[0], dy = o.pos[1] - p.mv.pos[1], dz = o.pos[2] - p.mv.pos[2];
                    bonus = tune::shotgun_bonus(sqrtf(dx * dx + dy * dy + dz * dz));
                }
                const float dmg = weapon::damage_at(gs, ht) * bonus * (head ? 1.f : tune::non_head_damage_factor(p.difficulty, c.next_difficulty_damage, c.non_head_multiplier));
                c.crowd->set_attacker(c.stationed ? -2 : i);  // v0.57.1 the stationed team: no feed line
                c.crowd->damage(hit, dmg, head, eye, head ? 1 : 2);
                c.crowd->set_attacker(-2);
            }
            b.spread += gs.spread_per_shot;
            if (b.spread > gs.max_spread) b.spread = gs.max_spread;
            Event e;
            e.type = Event::Shot;
            e.bot = i;
            e.kind = g.kind;
            memcpy(e.pos, eye, 12);
            ev->push_back(e);
            b.anim.play_gesture(find_act(b, "ACT_PRIMARYATTACK_", suf));
            if (g.state.clip <= 0) start_reload();
        }
    }
    // Shove: [Bin] z_gun_range 75, z_gun_swing_interval 0.7, an attacking infected within the cone.
    if (p.life == player::Life::Alive && c.crowd && now >= b.next_shove && b.target >= 0) {
        const infected::Agent& a = c.crowd->agent(b.target);
        const float dx = a.pos[0] - p.mv.pos[0], dy = a.pos[1] - p.mv.pos[1];
        // v0.50: a special holding someone is shoved off ([Bin] z_gun_range), the Charger excepted.
        const bool pinning = a.pin != infected::Pin::None && a.cls != special::Class::Charger;
        if (dx * dx + dy * dy < shove_.range * shove_.range && (!infected::is_calm(a.state) || pinning)) {
            const float yr = b.aim_yaw * kDeg;
            const float fwd[3] = {cosf(yr), sinf(yr), 0};
            if (c.crowd->shove(eye, fwd, shove_.range, shove_.cone_cos) > 0) {
                b.next_shove = now + shove_.interval;
                Event e;
                e.type = Event::Shove;
                e.bot = i;
                memcpy(e.pos, eye, 12);
                ev->push_back(e);
                b.anim.play_gesture(anim::select_weighted(b.rig, "ACT_MELEE_Shove_Rifle_IDLE", &b.rng));
            }
        }
    }
    // Topping up the clip between fights ([Obs] bots reload when clear).
    if (p.life == player::Life::Alive && !reviving && b.reload_left < 0 && b.target < 0) start_reload();
    if (g.state.clip <= 0 && b.reload_left < 0 && g.state.reserve == 0) b.reload_left = -1;  // empty: the pistol next frame
    shoulder();
    player::update(p, in, dt, *c.world);
}

namespace {
// v0.49: [SDK] AE_CL_PLAYSOUND (event 5004 in older models) plays the sound script named in
// its options at the model. [Data] the survivors' gestures carry them: the reload sounds
// (SMG.ClipOut ...), Shotgun.Pump after a pump-shotgun shot, the unholster sounds.
struct GestureSounds : anim::EventSink {
    const char* names[8];
    int n = 0;
    void on_event(const char* name, int32_t id, const char* options) override {
        const bool sound = id == 5004 || (name && (strcmp(name, "AE_CL_PLAYSOUND") == 0 || strcmp(name, "AE_SV_PLAYSOUND") == 0));
        if (sound && options && options[0] && n < 8) names[n++] = options;
    }
};
}  // namespace

void SurvivorBots::animate(int i, float dt, std::vector<Event>* events) {
    advance_anim(i, dt, events);
    pose_bot(i, 0);
}

void SurvivorBots::advance_anim(int i, float dt, std::vector<Event>* events) {
    Bot& b = bots_[i];
    const player::Player& p = b.p;
    const float sp2 = p.mv.vel[0] * p.mv.vel[0] + p.mv.vel[1] * p.mv.vel[1];
    const bool hurt = player::limping(p);
    const items::Held& g = p.life == player::Life::Incapacitated ? b.inv.slot(items::kSecondary) : gun(b);
    const char* suf = g.kind ? g.kind->survivor_suffix(g.state.dual) : "PISTOL";
    const net::BodyAction doing = action(i);  // v0.62.8 (the other players' too)
    char act[48];
    if (b.pin_act[0]) snprintf(act, sizeof act, "%s", b.pin_act);  // v0.51.1 held or flung
    else if (p.life == player::Life::Dead) snprintf(act, sizeof act, "ACT_DIE_INCAP");
    else if (p.life == player::Life::Incapacitated) snprintf(act, sizeof act, "ACT_IDLE_INCAP_%s", suf);
    else if (doing != net::BodyAction::None) snprintf(act, sizeof act, "%s", action_activity(doing));
    else if (!p.mv.on_ground && p.mv.ladder < 0) snprintf(act, sizeof act, "ACT_JUMP_%s", suf);
    else if (p.mv.ducked) snprintf(act, sizeof act, sp2 > 100.f ? "ACT_RUN_CROUCH_%s" : "ACT_CROUCHIDLE_%s", suf);
    else if (sp2 > 100.f) snprintf(act, sizeof act, hurt ? "ACT_RUN_INJURED_%s" : "ACT_RUN_%s", suf);
    else snprintf(act, sizeof act, hurt ? "ACT_IDLE_INJURED_%s" : "ACT_IDLE_%s", suf);
    // v0.62.8 [Data] a melee weapon in hand: its script's third-person activities for the same
    // states (it was drawn with the pistol's; still the fallback when the survivor has none).
    char base_act[48];
    snprintf(base_act, sizeof base_act, "%s", act);
    if (g.kind && !g.kind->melee.empty() && p.life == player::Life::Alive && !b.pin_act[0] && doing == net::BodyAction::None) {
        const items::Kind::MeleeActs& ma = g.kind->melee_acts;
        const std::string* m = !p.mv.on_ground && p.mv.ladder < 0 ? &ma.jump
                               : p.mv.ducked ? (sp2 > 100.f ? &ma.crouchrun : &ma.crouchidle)
                               : sp2 > 100.f ? (hurt && !ma.runinjured.empty() ? &ma.runinjured : &ma.run)
                                             : (hurt && !ma.idleinjured.empty() ? &ma.idleinjured : &ma.idle);
        if (!m->empty()) snprintf(act, sizeof act, "%s", m->c_str());
    }
    if (strcmp(act, b.act) != 0) {
        anim::SeqRef s = anim::select_weighted(b.rig, act, &b.rng);
        char alt[48];
        if (!s.valid() && hurt) {  // no injured variant: the plain one
            snprintf(alt, sizeof alt, "%s", act);
            char* inj = strstr(alt, "INJURED_");
            if (inj) memmove(inj, inj + 8, strlen(inj + 8) + 1);
            s = anim::select_weighted(b.rig, alt, &b.rng);
        }
        if (!s.valid() && strcmp(suf, "PISTOL") != 0) {  // a set without this activity: the pistol's
            snprintf(alt, sizeof alt, "%s", act);
            char* at = strstr(alt, suf);
            if (at) {
                snprintf(at, sizeof alt - static_cast<size_t>(at - alt), "PISTOL");
                s = anim::select_weighted(b.rig, alt, &b.rng);
            }
        }
        if (!s.valid() && (doing != net::BodyAction::None || b.pin_act[0])) {  // not converted yet: standing
            snprintf(alt, sizeof alt, "ACT_IDLE_%s", suf);
            s = anim::select_weighted(b.rig, alt, &b.rng);
        }
        if (!s.valid() && strcmp(base_act, act) != 0) s = anim::select_weighted(b.rig, base_act, &b.rng);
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
    // [SDK] pose parameters: move_x / move_y from the velocity in the body's frame; the aim's
    // pitch on body_pitch (the body turns with the aim, so body_yaw stays 0).
    float mx = 0, my = 0;
    sbot::move_params(p.mv.vel, b.aim_yaw, b.anim.ground_speed(), &mx, &my);
    b.anim.set_param("move_x", mx);
    b.anim.set_param("move_y", my);
    b.anim.set_param("body_pitch", p.life == player::Life::Alive ? b.aim_pitch : 0.f);
    b.anim.set_param("body_yaw", 0.f);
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
    model_matrix(p.mv.pos, b.aim_yaw, b.world_m);
    // The gun drawn (loaded on first use, so here on the main thread).
    drawn_gun_[i] = p.life == player::Life::Dead ? -1 : gun_model(g.kind);
}

void SurvivorBots::pose_bot(int i, int worker) {
    const uint64_t t0 = plat::now_us();
    Bot& b = bots_[i];
    anim::Pose& pose = wpose_[worker];
    anim::PoseScratch& scratch = wscratch_[worker];
    const float* m = b.world_m;
    b.anim.pose(&pose, &scratch);
    anim::skin_matrices(b.model.view, pose, m, b.skin, &scratch);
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
    goal_area_ = -1;
    float best = 0;
    for (uint32_t a = 0; a < nav.area_count(); ++a) {
        const uint32_t f = nav.spawn_attr(static_cast<int>(a));
        if (!(f & navm::kNavCheckpoint) || (f & navm::kNavPlayerStart)) continue;
        const vnavfmt::VnavArea& r = nav.area(static_cast<int>(a));
        const float size = (r.x1 - r.x0) * (r.y1 - r.y0);
        if (size > best && nav.flow(static_cast<int>(a)) >= 0) {
            best = size;
            goal_area_ = static_cast<int>(a);
        }
    }
    // [Ours] a finale has no end saferoom: its rescue area, else the farthest flow.
    if (goal_area_ < 0) {
        best = 0;
        for (uint32_t a = 0; a < nav.area_count(); ++a) {
            if (!(nav.spawn_attr(static_cast<int>(a)) & navm::kNavRescueVehicle) || nav.flow(static_cast<int>(a)) < 0) continue;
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
        LOGI("bots: end saferoom at nav area %d (flow %.0f)", goal_area_, nav.flow(goal_area_));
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
    // [Ours] the human is fighting: an infected after the survivors within
    // sb_threat_medium_range of them.
    human_in_combat_ = false;
    if (c.crowd && c.human->life != player::Life::Dead) {
        for (int k = 0; k < c.crowd->count() && !human_in_combat_; ++k) {
            const infected::Agent& a = c.crowd->agent(k);
            human_in_combat_ = infected::alive(&a) && !infected::is_calm(a.state) && dist3(a.pos, c.human->mv.pos) < tune_.threat_medium;
        }
    }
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
    for (int k = 0; k < b.hist.size(); ++k) {
        NetState& s = b.hist.at(k);
        if (b.net_checked && s.t <= b.net_checked_t) continue;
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
        renderer_.draw(bots_[i].model, bots_[i].skin, 0, stats);
        if (drawn_gun_[i] >= 0 && !bots_[i].hide_gun) renderer_.draw(guns_[drawn_gun_[i]], bots_[i].gun_skin, 0, stats);
    }
    if (self_shown_ && bots_[kSelf].ok) {  // v0.51.1 the player's own survivor (third person)
        const float* bp = bots_[kSelf].p.mv.pos;
        const float c[3] = {bp[0], bp[1], bp[2] + 36.f};
        renderer_.light_at(c);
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

float SurvivorBots::reviving_player() const {
    for (int i = 0; i < count_; ++i)
        if (bots_[i].ok && bots_[i].help_who == -1 && bots_[i].help_for > 0) return bots_[i].help_for / tune_.revive_duration;
    return -1.f;
}

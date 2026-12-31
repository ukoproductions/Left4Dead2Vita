// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6: the crowd's rocks (game/rock.h): out of a Tank's hands or a map's launcher, through the air, at whoever is in
// the way, and drawn; and the effects a clip starts at a point of the model.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "../game/navmesh.h"
#include "../platform/log.h"
#include "infected_crowd.h"

namespace demo {

namespace {

constexpr float kDeg = 57.29578f;
constexpr uint32_t kInHands = 0x80000000u;  // in RockSeen::id: nobody's number is that high

// [SDK] MatrixAngles, AngleMatrix.
void angles_of(const float m[12], float ang[3]) {
    const float level = sqrtf(m[0] * m[0] + m[4] * m[4]);
    ang[0] = atan2f(-m[8], level) * kDeg;
    ang[1] = (level > 0.001f ? atan2f(m[4], m[0]) : atan2f(-m[1], m[5])) * kDeg;
    ang[2] = level > 0.001f ? atan2f(m[9], m[10]) * kDeg : 0.f;
}
void matrix_of(const float ang[3], const float at[3], float m[12]) {
    const float sp = sinf(ang[0] / kDeg), cp = cosf(ang[0] / kDeg), sy = sinf(ang[1] / kDeg), cy = cosf(ang[1] / kDeg);
    const float sr = sinf(ang[2] / kDeg), cr = cosf(ang[2] / kDeg);
    const float r[12] = {cp * cy, sp * sr * cy - cr * sy, sp * cr * cy + sr * sy, at[0],
                         cp * sy, sp * sr * sy + cr * cy, sp * cr * sy - sr * cy, at[1],
                         -sp,     sr * cp,                cr * cp,                at[2]};
    memcpy(m, r, sizeof r);
}

}  // namespace

// ---- points on a model ----------------------------------------------------------------------------------------------

void InfectedCrowd::where(int i, int point, float w[12]) {
    const infected::Agent& a = agents_[i];
    const vchrfmt::VchrView& body = models_[a.model].view;
    const vchrfmt::VchrAttachment& at = body.attachments[point];
    static float skin[render::kMaxSkinBones * 12];
    float m[12];
    a.model_matrix(m);
    a.anim.pose(&pose_[0], &scratch_[0]);
    anim::skin_matrices(body, pose_[0], m, skin, &scratch_[0]);
    anim::mul34(scratch_[0].world + at.bone * 12, at.local, w);
}

bool InfectedCrowd::point_on(uint32_t uid, int point, float at[3], float axis[3][3], bool on_body) {
    const int i = by_uid(uid);
    if (i < 0 || !visible_[i] || (!on_body && (rag_on_[i] || !infected::alive(&agents_[i])))) return false;
    const vchrfmt::VchrView& body = models_[agents_[i].model].view;
    if (point < 0 || static_cast<uint32_t>(point) >= body.header->attachments.count) return false;
    const vchrfmt::VchrAttachment& p = body.attachments[point];
    // Its bone as it was drawn: the skinning matrix has the model's own pose in it, which is taken out again.
    const float* q = body.bones[p.bone].pose_to_bone;
    float back[12], bone[12], w[12];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) back[r * 4 + c] = q[c * 4 + r];
        back[r * 4 + 3] = -(q[r] * q[3] + q[4 + r] * q[7] + q[8 + r] * q[11]);
    }
    anim::mul34(skin_[i] + p.bone * 12, back, bone);
    anim::mul34(bone, p.local, w);
    for (int k = 0; k < 3; ++k) {
        at[k] = w[k * 4 + 3];
        for (int c = 0; c < 3; ++c) axis[c][k] = w[k * 4 + c];
    }
    return true;
}

// [SDK] AE_CL_CREATE_PARTICLE_EFFECT: "<effect> start_at_attachment|follow_attachment <point>".
void InfectedCrowd::take_clip_fx(int i) {
    infected::Agent& a = agents_[i];
    const int n = a.clip_fx_n;
    a.clip_fx_n = 0;
    if (!visible_[i]) return;
    const vchrfmt::VchrView& body = models_[a.model].view;
    for (int k = 0; k < n; ++k) {
        char name[64], how[32], point[32];
        if (sscanf(a.clip_fx[k], "%63s %31s %31s", name, how, point) != 3 || fx_count_ == 16) continue;
        int p = -1;
        for (uint32_t q = 0; q < body.header->attachments.count && p < 0; ++q)
            if (body.attachments[q].bone >= 0 && strcasecmp(body.str(body.attachments[q].name), point) == 0) p = static_cast<int>(q);
        FxEvent e;
        if (p < 0 || !point_on(uid_[i], p, e.pos, e.axis)) continue;
        e.name = fx_names_.insert(name).first->c_str();
        e.yaw = a.yaw_deg;
        e.turned = true;
        e.uid = strncasecmp(how, "follow", 6) == 0 ? uid_[i] : 0;
        e.point = p;
        fx_[fx_count_++] = e;
    }
}

// ---- the rocks ------------------------------------------------------------------------------------------------------

int InfectedCrowd::rock_part(rock::Kind k) {
    static const char* const kModels[2] = {"concrete_chunk01a", "tree_trunk"};
    int& p = rock_part_[k == rock::Kind::Trunk];
    if (p == -2) p = part(kModels[k == rock::Kind::Trunk]);
    return p < 0 && k == rock::Kind::Trunk ? rock_part(rock::Kind::Chunk) : p;  // (a card converted before 1.0.6)
}

rock::Kind InfectedCrowd::held_kind(int i) {
    infected::Agent& a = agents_[i];
    if (!a.rock_kind) a.rock_kind = ground_under && rock::kind_on(ground_under(a.pos)) == rock::Kind::Trunk ? 2 : 1;
    return a.rock_kind == 2 ? rock::Kind::Trunk : rock::Kind::Chunk;
}

void InfectedCrowd::let_go_of_rock(int i, const coll::World& world) {
    infected::Agent& a = agents_[i];
    a.shots &= ~16;
    if (rock_count_ == kMaxRocks) return;
    rock::Rock& r = rock_[rock_count_++] = rock::Rock();
    r.id = next_uid_++;
    r.by = uid_[i];
    r.kind = held_kind(i);
    float hand[3] = {a.pos[0], a.pos[1], a.pos[2] + 96.f}, ang[3] = {0, a.yaw_deg, 0};  // [Ours] a model without the point
    if (hands_[a.model] >= 0) {
        float w[12];
        where(i, hands_[a.model], w);
        for (int k = 0; k < 3; ++k) hand[k] = w[k * 4 + 3];
        angles_of(w, ang);
    }
    const float middle[3] = {a.pos[0], a.pos[1], a.pos[2] + 36.f}, own[3] = {0, 0, 0};  // he stands still
    float look[3] = {a.rock_at[0] - a.pos[0], a.rock_at[1] - a.pos[1], a.rock_at[2] - a.pos[2] - tuning_.eye_height};
    const float l = sqrtf(look[0] * look[0] + look[1] * look[1] + look[2] * look[2]);
    for (float& v : look) v = l > 0 ? v / l : 0.f;
    rock::launch(&r, hand, middle, ang, look, own, random01(), world, tuning_.sp.tank_throw_force);
    r.health = tuning_.sp.rock_health;
    LOGI("tank: throws %s from (%.0f %.0f %.0f), %.0f over his feet", r.kind == rock::Kind::Trunk ? "a tree trunk" : "a rock", r.pos[0], r.pos[1], r.pos[2],
         r.pos[2] - a.pos[2]);
}

void InfectedCrowd::throw_rock(const float from[3], const float* to, const float dir[3], float damage) {
    if (rock_count_ == kMaxRocks) return;
    rock::Rock& r = rock_[rock_count_++] = rock::Rock();
    r.id = next_uid_++;
    r.damage = damage;
    rock::launch_at(&r, from, to, dir, tuning_.sp.gravity, random01());
}

void InfectedCrowd::burst_rock(int k) {
    const rock::Rock& r = rock_[k];
    add_fx(r.kind == rock::Kind::Trunk ? "tank_rock_throw_impact_stump" : "tank_rock_throw_impact", r.pos, 0);
    RockEnd& e = rock_end_[rock_end_next_++ % kMaxRocks];
    e.id = r.id;
    memcpy(e.at, r.pos, sizeof e.at);
    rock_[k] = rock_[--rock_count_];
}

bool InfectedCrowd::rock_end(uint32_t id, float at[3]) const {
    for (const RockEnd& e : rock_end_)
        if (e.id == id) {
            memcpy(at, e.at, sizeof e.at);
            return true;
        }
    return false;
}

// Its own kind in the way ([Bin] 0x102661a0): it goes on through them.
void InfectedCrowd::rock_through_infected(rock::Rock& r, const float from[3]) {
    const float h = rock::half(r.age), tall = tuning_.hull_height * 0.5f;
    const float wide[3] = {tuning_.hull_radius + h, tuning_.hull_radius + h, tall + h};
    for (int i = 0; i < agent_count_; ++i) {
        const infected::Agent& a = agents_[i];
        if (uid_[i] == r.by || !infected::alive(&a)) continue;
        const float middle[3] = {a.pos[0], a.pos[1], a.pos[2] + tall};
        if (rock::meets(from, r.pos, middle, wide) > 1.f) continue;
        bool had = false;
        for (int k = 0; k < r.met_n; ++k) had = had || r.met[k] == uid_[i];
        if (had) continue;
        if (r.met_n < 8) r.met[r.met_n++] = uid_[i];
        const bool one_of_seven = a.cls != special::Class::None && a.cls != special::Class::Witch;  // the player's kinds
        damage(i, one_of_seven ? 250.f : rock::kInfected, false, r.pos, 0, false, r.by);
        thud(r.pos);
    }
}

void InfectedCrowd::thud(const float at[3]) {
    if (fx_count_ == 16) return;
    FxEvent& e = fx_[fx_count_++] = FxEvent();
    e.name = nullptr;
    e.yaw = 0;
    memcpy(e.pos, at, sizeof e.pos);
    e.thud = true;
}

void InfectedCrowd::step_rocks(float dt, const coll::World& world) {
    if (!rock_count_) return;
    rock::Body team[kSurvivors];
    int n = 0;
    for (int sl = 0; sl < kSurvivors && !puppet_; ++sl) {
        if (!survivor_alive(sl)) continue;
        rock::Body& b = team[n++];
        const float tall = sl == 0 ? player_height_ : others_[sl - 1].height;
        survivor_feet(sl, b.centre);
        if (nav_now_ && nav_now_->ok()) {  // [Bin] not at one in a saferoom
            const int area = nav_now_->nearest_area(b.centre, 120.f);
            b.sheltered = area >= 0 && (nav_now_->spawn_attr(area) & navm::kNavCheckpoint);
        }
        b.centre[2] += tall * 0.5f;
        b.half[2] = tall * 0.5f;
        b.slot = sl;
        b.down = sl == 0 ? player_down_ : others_[sl - 1].down;
    }
    const float radius = rock::kRadius * (difficulty_ == 0 ? 0.75f : 1.f);
    for (int k = 0; k < rock_count_;) {
        rock::Rock& r = rock_[k];
        float from[3];
        memcpy(from, r.pos, sizeof from);
        rock::Event ev;
        rock::fly(&r, dt, tuning_.sp.gravity, radius, world, team, n, puppet_, &ev);
        if (r.age > 20.f || r.pos[2] < -65536.f) {  // out of the world, or never told that it ended
            rock_[k] = rock_[--rock_count_];
            continue;
        }
        if (puppet_) {
            ++k;
            continue;
        }
        rock_through_infected(r, from);
        if (!ev.stops && door_near) {
            ev.model = door_near(r.pos, rock::kDoor);
            ev.stops = ev.model >= 0;
        }
        if (!ev.stops) {
            ++k;
            continue;
        }
        thud(r.pos);
        if (ev.body >= 0) {
            if (ev.hurts) {  // [Bin] it knocks them flat
                Knock& kn = knock_[ev.body];
                kn = Knock();
                kn.kind = Knock::Rock;
                kn.damage = r.damage > 0 ? r.damage : tank_damage(difficulty_);
                kn.type = r.by ? dmg::kClub : dmg::kBlast;
                memcpy(kn.from, r.pos, sizeof kn.from);
                kn.uid = r.by;
            }
        } else if (ev.model >= 0 && rock_on && rock_on(ev.model, r.pos)) {
            ++k;  // that is in pieces: on it flies
            continue;
        }
        burst_rock(k);
    }
}

int InfectedCrowd::trace_rock(const float a[3], const float b[3], float* frac) const {
    int best = -1;
    float f = 1.f;
    for (int k = 0; k < rock_count_; ++k) {
        if (!rock::can_be_shot(rock_[k])) continue;
        const float t = rock::ray(rock_[k], a, b);
        if (t <= f) f = t, best = k;
    }
    if (frac) *frac = f;
    return best;
}

bool InfectedCrowd::hurt_rock(uint32_t id, float amount, const float from[3]) {
    for (int k = 0; k < rock_count_; ++k) {
        rock::Rock& r = rock_[k];
        if (r.id != id) continue;
        if (puppet_) {  // the host's to break
            if (net_damage && amount > 0) net_damage(id, amount, false, from, 0, 0, nullptr);
            return false;
        }
        if (!rock::can_be_shot(r) || (r.health -= amount) > 0) return false;
        LOGI("tank: a rock shot to pieces");
        burst_rock(k);
        return true;
    }
    return false;
}

void InfectedCrowd::puppet_rock(const rock::Rock& r) {
    int k = 0;
    while (k < rock_count_ && rock_[k].id != r.id) ++k;
    if (k == kMaxRocks) return;
    if (k == rock_count_) ++rock_count_;
    rock_[k] = r;
}

void InfectedCrowd::puppet_rock_gone(uint32_t id, const float at[3]) {
    for (int k = 0; k < rock_count_; ++k)
        if (rock_[k].id == id) {
            memcpy(rock_[k].pos, at, sizeof rock_[k].pos);
            thud(at);
            burst_rock(k);
            return;
        }
}

int InfectedCrowd::rocks_seen(RockSeen* out, int max) {
    int n = 0;
    for (int k = 0; k < rock_count_ && n < max; ++k, ++n) {
        out[n].id = rock_[k].id;
        memcpy(out[n].pos, rock_[k].pos, sizeof out[n].pos);
        out[n].trunk = rock_[k].kind == rock::Kind::Trunk;
        out[n].flies = true;
    }
    for (int i = 0; i < agent_count_ && n < max; ++i) {
        const infected::Agent& a = agents_[i];
        float axis[3][3];
        if (a.cls != special::Class::Tank || !infected::holds_rock(a) || !point_on(uid_[i], hands_[a.model], out[n].pos, axis)) continue;
        out[n].id = uid_[i] | kInHands;
        out[n].trunk = held_kind(i) == rock::Kind::Trunk;
        out[n++].flies = false;
    }
    return n;
}

void InfectedCrowd::draw_held_rock(int i, render::CharacterDrawStats* stats) {
    const int p = rock_part(held_kind(i));
    if (p < 0) return;
    static float skin[render::kMaxSkinBones * 12];
    part_skin(p, agents_[i].model, skin_[i], skin);  // [Bin] its one bone is his ValveBiped.debris_bone
    renderer_.draw(parts_[static_cast<size_t>(p)]->m, skin, 0, stats);
}

void InfectedCrowd::draw_rocks(render::CharacterDrawStats* stats) {
    static float skin[render::kMaxSkinBones * 12];
    for (int k = 0; k < rock_count_; ++k) {
        const rock::Rock& r = rock_[k];
        const int p = rock_part(r.kind);
        if (p < 0) continue;
        const render::CharacterModel& m = parts_[static_cast<size_t>(p)]->m;
        float at[12];
        matrix_of(r.ang, r.pos, at);
        for (uint32_t b = 0; b < m.view.header->bones.count && b < render::kMaxSkinBones; ++b) anim::mul34(at, m.view.bones[b].pose_to_bone, skin + b * 12);
        renderer_.light_at(r.pos);
        renderer_.draw(m, skin, 0, stats);
    }
}

}  // namespace demo

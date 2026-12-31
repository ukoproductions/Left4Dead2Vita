// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "viewmodel.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <vitaGL.h>

#include "../platform/aside.h"
#include "../platform/log.h"
#include "../platform/timer.h"

namespace demo {

namespace {

// 3x4 row-major helpers (rigid transforms).
void mul34(const float* a, const float* b, float* o) {
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) o[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c];
        o[r * 4 + 3] = a[r * 4] * b[3] + a[r * 4 + 1] * b[7] + a[r * 4 + 2] * b[11] + a[r * 4 + 3];
    }
}

void quat_pos(const float q[4], const float p[3], float* m) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    m[0] = 1 - 2 * (y * y + z * z), m[1] = 2 * (x * y - w * z), m[2] = 2 * (x * z + w * y), m[3] = p[0];
    m[4] = 2 * (x * y + w * z), m[5] = 1 - 2 * (x * x + z * z), m[6] = 2 * (y * z - w * x), m[7] = p[1];
    m[8] = 2 * (x * z - w * y), m[9] = 2 * (y * z + w * x), m[10] = 1 - 2 * (x * x + y * y), m[11] = p[2];
}

// Duration of a sequence: its first grid animation's frames over its frame rate.
float seq_seconds(const vchrfmt::VanmView& v, int seq) {
    const vchrfmt::VanmSequence& s = v.sequences[seq];
    const vchrfmt::VanmAnim& a = v.anims[v.grid(s)[0]];
    return a.fps > 0 && a.frames > 1 ? static_cast<float>(a.frames - 1) / a.fps : 0.f;
}

}  // namespace

void ViewModel::unload(Gun* g) {
    g->rig = anim::Rig();
    for (int i = 0; i < g->lib_count; ++i) g->lib[i].unload();
    g->lib_count = 0;
    g->model.unload();
    g->model.name[0] = 0;
    g->used = g->arms = 0;
    g->family[0] = 0;
}

ViewModel::Gun* ViewModel::load_gun(const char* data_dir, const char* name, render::TexFilter filter) {
    Gun* to = nullptr;
    for (Gun& g : guns_) {
        if (g.model.ok && strcmp(g.model.name, name) == 0) return &g;
        if (&g != gun_ && (!to || g.used < to->used)) to = &g;  // an empty one, or the one unused for longest
    }
    unload(to);
    if (!to->model.load(data_dir, name, filter, "weapons")) {
        LOGI("viewmodel: no weapons/%s.vchr (run chrconv --dir weapons)", name);
        return nullptr;
    }
    const vchrfmt::VanmView* libs[anim::kMaxRigLibs];
    const vchrfmt::VchrView& v = to->model.view;
    for (uint32_t k = 0; k < v.header->anim_libs.count && to->lib_count < anim::kMaxRigLibs; ++k) {
        render::AnimLibrary& l = to->lib[to->lib_count];
        if (l.load(data_dir, v.str(v.anim_libs[k]), "weapons")) libs[to->lib_count++] = &l.view;
    }
    if (!to->rig.init(v, libs, to->lib_count)) {
        LOGI("viewmodel %s: no animation library binds", name);
        unload(to);
        return nullptr;
    }
    for (int k = 0; k < to->lib_count; ++k) to->lib[k].want_all();
    anim::viewmodel_family(to->rig, to->family, sizeof to->family);
    if (to->family[0]) LOGI("viewmodel %s: activities named with %s", name, to->family);
    return to;
}

ViewModel::Arms* ViewModel::load_arms(const char* data_dir, const char* name, render::TexFilter filter) {
    if (!name) return nullptr;
    Arms* to = nullptr;
    for (Arms& a : arm_) {
        if (a.model.ok && strcmp(a.model.name, name) == 0) return &a;
        if (&a != arms_ && (!to || a.used < to->used)) to = &a;
    }
    to->used = 0;
    if (!to->model.load(data_dir, name, filter, "weapons")) return nullptr;
    to->serial = ++serial_;
    return to;
}

bool ViewModel::ready(const char* data_dir, const char* gun, const char* arms, render::TexFilter filter) {
    for (Gun& g : guns_)
        if (g.model.ok && strcmp(g.model.name, gun) == 0) return true;
    // [Ours] not into the last of the GPU's memory (the largest viewmodel takes 1.5 MB with its picture).
    if (vglMemFree(VGL_MEM_VRAM) + vglMemFree(VGL_MEM_RAM) < 12u << 20) return false;
    Gun* const g = load_gun(data_dir, gun, filter);
    if (g) g->used = ++clock_;
    if (Arms* const a = load_arms(data_dir, arms, filter)) a->used = ++clock_;
    return g != nullptr;
}

bool ViewModel::foresee(const char* data_dir, const char* gun, const char* arms, render::TexFilter filter, bool now) {
    for (Gun& g : guns_)
        if (g.model.ok && strcmp(g.model.name, gun) == 0) return false;
    char body[192], anims[192];
    snprintf(body, sizeof body, "%s/weapons/%s.vchr", data_dir, gun);
    snprintf(anims, sizeof anims, "%s/weapons/%s.vanm", data_dir, gun);  // ([Data] each has its own, of its name)
    if (plat::ask_file_ahead(body) | plat::ask_file_ahead(anims)) return true;
    if (!now || plat::file_ahead(body) != plat::Ahead::There || plat::file_ahead(anims) == plat::Ahead::Coming) return false;
    // [Ours] It will be in hand sooner or later and then takes this memory anyway; the last of it is kept for the rest of the
    // map. What the card's own memory has no room for goes where the pictures go that found none (phycont).
    if (vglMemFree(VGL_MEM_VRAM) + vglMemFree(VGL_MEM_RAM) + vglMemFree(VGL_MEM_PHYCONT) < 12u << 20) return false;
    const uint64_t t0 = plat::now_us();
    Gun* const g = load_gun(data_dir, gun, filter);
    if (g) g->used = ++clock_;
    if (Arms* const a = load_arms(data_dir, arms, filter)) a->used = ++clock_;
    LOGI("viewmodel %s: ready before it is needed, %.1f ms", gun, (plat::now_us() - t0) / 1000.0);
    return true;
}

void ViewModel::drop_others() {
    for (Gun& g : guns_)
        if (&g != gun_ && g.model.ok) unload(&g);
    for (Arms& a : arm_)
        if (&a != arms_ && a.model.ok) {
            a.model.unload();
            a.used = 0;
        }
}

bool ViewModel::init(const char* data_dir, const char* gun, const char* arms, render::TexFilter filter) {
    ok_ = false;
    posed_ = false;
    idle_base_ = false;
    if (!renderer_.ready() && !renderer_.init()) return false;
    snprintf(idle_, sizeof idle_, "ACT_VM_IDLE");
    // [Ours] short of memory: what is not in hand goes first.
    if (vglMemFree(VGL_MEM_VRAM) + vglMemFree(VGL_MEM_RAM) < 4u << 20) drop_others();
    Gun* const g = load_gun(data_dir, gun, filter);
    if (!g) return false;
    if (gun_ != g) swing_.reset();
    gun_ = g;
    g->used = ++clock_;
    anim_.reset(&g->rig);
    arms_ = load_arms(data_dir, arms, filter);
    if (arms_) {
        arms_->used = ++clock_;
        if (g->arms != arms_->serial) {
            int bound = 0;
            const vchrfmt::VchrView &av = arms_->model.view, &gv = g->model.view;
            const uint32_t na = av.header->bones.count, ng = gv.header->bones.count;
            for (uint32_t b = 0; b < na; ++b) {
                g->arms_map[b] = -1;
                const char* n = av.str(av.bones[b].name);
                for (uint32_t k = 0; k < ng; ++k)
                    if (strcasecmp(n, gv.str(gv.bones[k].name)) == 0) {
                        g->arms_map[b] = static_cast<int16_t>(k);
                        ++bound;
                        break;
                    }
            }
            g->arms = arms_->serial;
            LOGI("viewmodel: arms %s, %d of %u bones follow the weapon", arms, bound, na);
        }
    }
    ok_ = true;
    play("ACT_VM_DEPLOY");
    return true;
}

// v0.49: [Data] every L4D2 viewmodel sequence comes twice: the bare motion ("reload",
// ACT_VM_RELOAD) and the one the game shows ("reload_layer", ACT_VM_RELOAD_LAYER: the same
// motion with the look-pose layer and the sound events: the clip, slide, shell and pump
// sounds, the deploy sounds). The family suffix goes before "_LAYER" (ACT_VM_RELOAD_SNIPER_LAYER);
// the snipers' shot layer is ACT_VM_SHOOT_SNIPER_LAYER. Falls back to the bare sequence.
anim::SeqRef ViewModel::layered(const char* activity, uint32_t* rng) const {
    static const char* const kAlias[][2] = {
        {"ACT_VM_DEPLOY", "ACT_VM_DRAW"},      {"ACT_VM_DRAW", "ACT_VM_DEPLOY"},
        {"ACT_VM_RELOAD_EMPTY", "ACT_VM_RELOAD"}, {"ACT_VM_PRIMARYATTACK", "ACT_VM_SHOOT"},
        {"ACT_VM_MELEE", "ACT_VM_SECONDARYATTACK"},
    };
    char n[80];
    snprintf(n, sizeof n, "%s%s_LAYER", activity, gun_->family);
    anim::SeqRef s = anim::select_weighted(gun_->rig, n, rng);
    for (const auto& a : kAlias) {
        if (s.valid()) break;
        if (strcmp(activity, a[0]) != 0) continue;
        snprintf(n, sizeof n, "%s%s_LAYER", a[1], gun_->family);
        s = anim::select_weighted(gun_->rig, n, rng);
    }
    return s;
}

bool ViewModel::play(const char* activity, const char* label, float rate) {
    if (!ok_) return false;
    uint32_t rng = 1;
    anim::SeqRef s;
    if (label) {
        char ln[80];
        snprintf(ln, sizeof ln, "%s_layer", label);
        s = anim::find_sequence(gun_->rig, ln);
        if (!s.valid()) s = anim::find_sequence(gun_->rig, label);
    }
    // [Data] two kinds of "_layer" copy: a full sequence (the shotguns' reload start, loop and
    // end; their bare versions hold only the reference pose, off screen) replaces the bare one;
    // an additive one (STUDIO_DELTA: deploy, fire, reload, melee: the bare motion less
    // "idle_raw") goes on top of the idle, which keeps playing under it. v0.50: it went on top
    // of the bare motion before, which played every move twice over: the left hand left the
    // gun (v_smg's reload took it 36 units away, the bare motion 17; idle plus the layer, 17).
    anim::SeqRef overlay;
    if (!s.valid()) {
        const anim::SeqRef ly = layered(activity, &rng);
        if (ly.valid() && (gun_->rig.lib[ly.lib]->sequences[ly.seq].flags & vchrfmt::VANMS_DELTA)) overlay = ly;
        else s = ly;
    }
    // v0.50 [Data] the melee viewmodels' own swings (v_bat swing_ne2sw_02, ACT_VM_HITRIGHT) and
    // draws are additive themselves: over the idle too (as the main sequence they put the bat
    // 80 to 114 units away from its place).
    if (!overlay.valid() && !s.valid()) {
        const anim::SeqRef b = anim::select_viewmodel(gun_->rig, activity, gun_->family, &rng);
        if (b.valid() && (gun_->rig.lib[b.lib]->sequences[b.seq].flags & vchrfmt::VANMS_DELTA)) overlay = b;
        else s = b;
    }
    if (s.valid() && !overlay.valid() && (gun_->rig.lib[s.lib]->sequences[s.seq].flags & vchrfmt::VANMS_DELTA)) {
        overlay = s;
        s = anim::SeqRef();
    }
    if (overlay.valid()) {
        // The idle under it: kept going if it already plays, else started.
        if (!idle_base_) {
            anim::SeqRef base = anim::select_viewmodel(gun_->rig, idle_, gun_->family, &rng);
            if (!base.valid()) base = anim::select_viewmodel(gun_->rig, "ACT_VM_IDLE", gun_->family, &rng);
            if (base.valid()) {
                anim_.play(base);
                idle_base_ = true;
            } else {
                s = anim::select_viewmodel(gun_->rig, activity, gun_->family, &rng);  // no idle: the bare motion alone
                if (!s.valid()) return false;
                anim_.play(s);
                anim_.stop_gesture();
                anim_.set_rate(rate > 0 ? rate : 1.f);
                idle_base_ = false;
                return true;
            }
        }
        anim_.set_rate(1.f);
        anim_.play_gesture(overlay);
        return true;
    }
    if (!s.valid()) s = anim::select_viewmodel(gun_->rig, activity, gun_->family, &rng);
    if (!s.valid()) return false;
    anim_.stop_gesture();
    anim_.play(s);
    anim_.set_rate(rate > 0 ? rate : 1.f);
    idle_base_ = s.valid() && is_idle(activity);
    return true;
}

float ViewModel::duration(const char* activity) const {
    if (!ok_) return 0;
    uint32_t rng = 1;
    anim::SeqRef s = layered(activity, &rng);
    if (s.valid() && (gun_->rig.lib[s.lib]->sequences[s.seq].flags & vchrfmt::VANMS_DELTA)) s = anim::SeqRef();
    if (!s.valid()) s = anim::select_viewmodel(gun_->rig, activity, gun_->family, &rng);
    return s.valid() ? seq_seconds(*gun_->rig.lib[s.lib], s.seq) : 0.f;
}

bool ViewModel::is_idle(const char* activity) const {
    return strcmp(activity, idle_) == 0 || strcmp(activity, "ACT_VM_IDLE") == 0;
}

void ViewModel::carry(float dt, const float vel[2], float yaw_deg, float pitch_deg, float run, float walk, float standing) {
    if (!ok_) return;
    auto range = [&](const char* name, float* lo, float* hi) {
        for (int l = 0; l < gun_->rig.lib_count; ++l) {
            const vchrfmt::VanmView& v = *gun_->rig.lib[l];
            for (uint32_t p = 0; p < v.header->pose_params.count; ++p)
                if (strcmp(v.str(v.pose_params[p].name), name) == 0) {
                    *lo = v.pose_params[p].start;
                    *hi = v.pose_params[p].end;
                    return true;
                }
        }
        return false;
    };
    float lo, hi;
    if (range("move_x", &lo, &hi)) anim_.set_param("move_x", carry_.step_move(dt, vel, yaw_deg, run, walk, lo, hi));
    if (range("ver_aims", &lo, &hi)) anim_.set_param("ver_aims", carry_.step_aim(dt, pitch_deg, standing, lo, hi));
}

void ViewModel::update(float dt) {
    if (!ok_) return;
    sink_.n = sink_.casings = 0;
    swing_t_ += dt;
    anim_.advance(dt, &sink_);
    if (!anim_.looping() && anim_.finished() && !play(idle_)) play("ACT_VM_IDLE");
}

bool ViewModel::busy() const { return anim_.gesture_active() || !idle_base_; }

void ViewModel::draw(const rmath::Mat4& proj, const rmath::Mat4& view, const float eye[3], const float fwd[3], const float right[3],
                     const float up[3], render::CharacterDrawStats* stats) {
    if (!ok_) return;
    // [SDK] the viewmodel's model space: +X forward, +Y left, +Z up, origin at the eye.
    const float model[12] = {fwd[0], -right[0], up[0], eye[0], fwd[1], -right[1], up[1], eye[1], fwd[2], -right[2], up[2], eye[2]};
    anim_.pose(&pose_, &scratch_);
    swing_.now = arms_swing_.now = swing_t_;
    anim::skin_matrices(gun_->model.view, pose_, model, gun_skin_, &scratch_, &swing_);
    memcpy(gun_world_, scratch_.world, gun_->model.view.header->bones.count * 12 * sizeof(float));
    memcpy(model_, model, sizeof model_);
    posed_ = true;
    if (arms_) {
        // scratch_.world holds the weapon's bone transforms; arms bones without a match hang
        // off their parent in their own bind pose.
        static float world[render::kMaxSkinBones * 12];
        const uint32_t na = arms_->model.view.header->bones.count;
        uint32_t hang = 0;
        for (uint32_t b = 0; b < na; ++b) {
            const vchrfmt::VchrBone& bn = arms_->model.view.bones[b];
            if (gun_->arms_map[b] >= 0) {
                memcpy(world + b * 12, scratch_.world + gun_->arms_map[b] * 12, 12 * sizeof(float));
            } else {
                float local[12];
                quat_pos(bn.quat, bn.pos, local);
                mul34(bn.parent >= 0 ? world + bn.parent * 12 : model, local, world + b * 12);
            }
            if (hang < arms_->model.view.jiggle_count && hang < jiggle::Body::kMax && static_cast<uint32_t>(arms_->model.view.jiggles[hang].bone) == b) {  // v1.1.0
                float goal[12];
                memcpy(goal, world + b * 12, sizeof goal);
                jiggle::step(arms_->model.view.jiggles[hang], arms_swing_.s[hang], arms_swing_.now, goal, world + b * 12);
                ++hang;
            }
            mul34(world + b * 12, bn.pose_to_bone, arms_skin_ + b * 12);
        }
    }
    glClear(GL_DEPTH_BUFFER_BIT);
    const float no_fog[3] = {0, 0, 0}, black[3] = {0, 0, 0};
    renderer_.begin(rmath::mul(proj, view), no_fog, black);
    renderer_.light_at(eye);  // v0.50: the map's light where the player stands
    if (arms_) renderer_.draw(arms_->model, arms_skin_, 0, stats);
    renderer_.draw(gun_->model, gun_skin_, 0, stats);
    renderer_.end();
}

bool ViewModel::attachment(const char* name, float pos[3], float axis[3][3]) const {
    if (!ok_ || !posed_) return false;
    const vchrfmt::VchrView& v = gun_->model.view;
    for (uint32_t i = 0; i < v.header->attachments.count; ++i) {
        const vchrfmt::VchrAttachment& a = v.attachments[i];
        if (strcasecmp(v.str(a.name), name) != 0) continue;
        float m[12];
        if (a.bone >= 0) mul34(gun_world_ + a.bone * 12, a.local, m);
        else memcpy(m, a.local, sizeof m);
        for (int r = 0; r < 3; ++r) {
            pos[r] = m[r * 4 + 3];
            for (int c = 0; c < 3; ++c) axis[c][r] = m[r * 4 + c];
        }
        return true;
    }
    return false;
}

bool ViewModel::attachment_at(const char* name, const float eye[3], const float fwd[3], const float right[3], const float up[3],
                              float pos[3], float axis[3][3]) const {
    float p[3], a[3][3];
    if (!attachment(name, p, a)) return false;
    // Into the last draw's eye frame (columns fwd, left, up; orthonormal), then out of this one.
    const float now[12] = {fwd[0], -right[0], up[0], eye[0], fwd[1], -right[1], up[1], eye[1], fwd[2], -right[2], up[2], eye[2]};
    auto to_local = [&](const float v[3], bool point, float out[3]) {
        float d[3];
        for (int r = 0; r < 3; ++r) d[r] = v[r] - (point ? model_[r * 4 + 3] : 0.f);
        for (int c = 0; c < 3; ++c) out[c] = model_[c] * d[0] + model_[4 + c] * d[1] + model_[8 + c] * d[2];
    };
    auto to_world = [&](const float l[3], bool point, float out[3]) {
        for (int r = 0; r < 3; ++r)
            out[r] = now[r * 4] * l[0] + now[r * 4 + 1] * l[1] + now[r * 4 + 2] * l[2] + (point ? now[r * 4 + 3] : 0.f);
    };
    float l[3];
    to_local(p, true, l);
    to_world(l, true, pos);
    for (int c = 0; c < 3; ++c) {
        to_local(a[c], false, l);
        to_world(l, false, axis[c]);
    }
    return true;
}

}  // namespace demo

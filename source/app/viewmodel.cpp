// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "viewmodel.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <vitaGL.h>

#include "../platform/log.h"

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

bool ViewModel::init(const char* data_dir, const char* gun, const char* arms, render::TexFilter filter) {
    ok_ = false;
    posed_ = false;
    idle_base_ = false;
    if (!renderer_.ready() && !renderer_.init()) return false;
    // v0.44: a weapon switch loads another viewmodel in place of this one.
    for (int i = 0; i < anim::kMaxRigLibs; ++i) lib_[i].unload();
    arms_.unload();
    snprintf(idle_, sizeof idle_, "ACT_VM_IDLE");
    if (!gun_.load(data_dir, gun, filter, "weapons")) {
        LOGI("viewmodel: no weapons/%s.vchr (run chrconv --dir weapons)", gun);
        return false;
    }
    const vchrfmt::VanmView* libs[anim::kMaxRigLibs];
    lib_count_ = 0;
    for (uint32_t k = 0; k < gun_.view.header->anim_libs.count && lib_count_ < anim::kMaxRigLibs; ++k) {
        render::AnimLibrary& l = lib_[lib_count_];
        if (l.load(data_dir, gun_.view.str(gun_.view.anim_libs[k]), "weapons")) libs[lib_count_++] = &l.view;
    }
    if (!rig_.init(gun_.view, libs, lib_count_)) {
        LOGI("viewmodel %s: no animation library binds", gun);
        return false;
    }
    anim_.reset(&rig_);
    anim::viewmodel_family(rig_, family_, sizeof family_);
    if (family_[0]) LOGI("viewmodel %s: activities named with %s", gun, family_);
    arms_ok_ = arms && arms_.load(data_dir, arms, filter, "weapons");
    if (arms_ok_) {
        int bound = 0;
        const uint32_t na = arms_.view.header->bones.count, ng = gun_.view.header->bones.count;
        for (uint32_t b = 0; b < na; ++b) {
            arms_map_[b] = -1;
            const char* n = arms_.view.str(arms_.view.bones[b].name);
            for (uint32_t g = 0; g < ng; ++g)
                if (strcasecmp(n, gun_.view.str(gun_.view.bones[g].name)) == 0) {
                    arms_map_[b] = static_cast<int16_t>(g);
                    ++bound;
                    break;
                }
        }
        LOGI("viewmodel: arms %s, %d of %u bones follow the weapon", arms, bound, na);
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
    snprintf(n, sizeof n, "%s%s_LAYER", activity, family_);
    anim::SeqRef s = anim::select_weighted(rig_, n, rng);
    for (const auto& a : kAlias) {
        if (s.valid()) break;
        if (strcmp(activity, a[0]) != 0) continue;
        snprintf(n, sizeof n, "%s%s_LAYER", a[1], family_);
        s = anim::select_weighted(rig_, n, rng);
    }
    return s;
}

bool ViewModel::play(const char* activity, const char* label, float rate) {
    uint32_t rng = 1;
    anim::SeqRef s;
    if (label) {
        char ln[80];
        snprintf(ln, sizeof ln, "%s_layer", label);
        s = anim::find_sequence(rig_, ln);
        if (!s.valid()) s = anim::find_sequence(rig_, label);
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
        if (ly.valid() && (rig_.lib[ly.lib]->sequences[ly.seq].flags & vchrfmt::VANMS_DELTA)) overlay = ly;
        else s = ly;
    }
    // v0.50 [Data] the melee viewmodels' own swings (v_bat swing_ne2sw_02, ACT_VM_HITRIGHT) and
    // draws are additive themselves: over the idle too (as the main sequence they put the bat
    // 80 to 114 units away from its place).
    if (!overlay.valid() && !s.valid()) {
        const anim::SeqRef b = anim::select_viewmodel(rig_, activity, family_, &rng);
        if (b.valid() && (rig_.lib[b.lib]->sequences[b.seq].flags & vchrfmt::VANMS_DELTA)) overlay = b;
        else s = b;
    }
    if (s.valid() && !overlay.valid() && (rig_.lib[s.lib]->sequences[s.seq].flags & vchrfmt::VANMS_DELTA)) {
        overlay = s;
        s = anim::SeqRef();
    }
    if (overlay.valid()) {
        // The idle under it: kept going if it already plays, else started.
        if (!idle_base_) {
            anim::SeqRef base = anim::select_viewmodel(rig_, idle_, family_, &rng);
            if (!base.valid()) base = anim::select_viewmodel(rig_, "ACT_VM_IDLE", family_, &rng);
            if (base.valid()) {
                anim_.play(base);
                idle_base_ = true;
            } else {
                s = anim::select_viewmodel(rig_, activity, family_, &rng);  // no idle: the bare motion alone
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
    if (!s.valid()) s = anim::select_viewmodel(rig_, activity, family_, &rng);
    if (!s.valid()) return false;
    anim_.stop_gesture();
    anim_.play(s);
    anim_.set_rate(rate > 0 ? rate : 1.f);
    idle_base_ = s.valid() && is_idle(activity);
    return true;
}

float ViewModel::duration(const char* activity) const {
    uint32_t rng = 1;
    anim::SeqRef s = layered(activity, &rng);
    if (s.valid() && (rig_.lib[s.lib]->sequences[s.seq].flags & vchrfmt::VANMS_DELTA)) s = anim::SeqRef();
    if (!s.valid()) s = anim::select_viewmodel(rig_, activity, family_, &rng);
    return s.valid() ? seq_seconds(*rig_.lib[s.lib], s.seq) : 0.f;
}

bool ViewModel::is_idle(const char* activity) const {
    return strcmp(activity, idle_) == 0 || strcmp(activity, "ACT_VM_IDLE") == 0;
}

void ViewModel::update(float dt) {
    if (!ok_) return;
    sink_.n = 0;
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
    anim::skin_matrices(gun_.view, pose_, model, gun_skin_, &scratch_);
    memcpy(gun_world_, scratch_.world, gun_.view.header->bones.count * 12 * sizeof(float));
    memcpy(model_, model, sizeof model_);
    posed_ = true;
    if (arms_ok_) {
        // scratch_.world holds the weapon's bone transforms; arms bones without a match hang
        // off their parent in their own bind pose.
        static float world[render::kMaxSkinBones * 12];
        const uint32_t na = arms_.view.header->bones.count;
        for (uint32_t b = 0; b < na; ++b) {
            const vchrfmt::VchrBone& bn = arms_.view.bones[b];
            if (arms_map_[b] >= 0) {
                memcpy(world + b * 12, scratch_.world + arms_map_[b] * 12, 12 * sizeof(float));
            } else {
                float local[12];
                quat_pos(bn.quat, bn.pos, local);
                mul34(bn.parent >= 0 ? world + bn.parent * 12 : model, local, world + b * 12);
            }
            mul34(world + b * 12, bn.pose_to_bone, arms_skin_ + b * 12);
        }
    }
    glClear(GL_DEPTH_BUFFER_BIT);
    const float no_fog[3] = {0, 0, 0}, black[3] = {0, 0, 0};
    renderer_.begin(rmath::mul(proj, view), no_fog, black);
    renderer_.light_at(eye);  // v0.50: the map's light where the player stands
    if (arms_ok_) renderer_.draw(arms_, arms_skin_, 0, stats);
    renderer_.draw(gun_, gun_skin_, 0, stats);
    renderer_.end();
}

bool ViewModel::attachment(const char* name, float pos[3], float axis[3][3]) const {
    if (!ok_ || !posed_) return false;
    const vchrfmt::VchrView& v = gun_.view;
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

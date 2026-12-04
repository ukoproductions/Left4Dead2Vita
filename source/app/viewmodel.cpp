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
    if (!renderer_.init()) return false;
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

bool ViewModel::play(const char* activity, const char* label) {
    uint32_t rng = 1;
    anim::SeqRef s;
    if (label) s = anim::find_sequence(rig_, label);
    if (!s.valid()) s = anim::select_weighted(rig_, activity, &rng);
    if (!s.valid()) return false;
    anim_.play(s);
    return true;
}

float ViewModel::duration(const char* activity) const {
    uint32_t rng = 1;
    const anim::SeqRef s = anim::select_weighted(rig_, activity, &rng);
    return s.valid() ? seq_seconds(*rig_.lib[s.lib], s.seq) : 0.f;
}

void ViewModel::update(float dt) {
    if (!ok_) return;
    anim_.advance(dt, nullptr);
    if (!anim_.looping() && anim_.finished()) play("ACT_VM_IDLE");
}

void ViewModel::draw(const rmath::Mat4& proj, const rmath::Mat4& view, const float eye[3], const float fwd[3], const float right[3],
                     const float up[3], render::CharacterDrawStats* stats) {
    if (!ok_) return;
    // [SDK] the viewmodel's model space: +X forward, +Y left, +Z up, origin at the eye.
    const float model[12] = {fwd[0], -right[0], up[0], eye[0], fwd[1], -right[1], up[1], eye[1], fwd[2], -right[2], up[2], eye[2]};
    anim_.pose(&pose_, &scratch_);
    anim::skin_matrices(gun_.view, pose_, model, gun_skin_, &scratch_);
    memcpy(gun_world_, scratch_.world, gun_.view.header->bones.count * 12 * sizeof(float));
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

}  // namespace demo

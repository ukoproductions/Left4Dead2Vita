#include "character_demo.h"

#include <math.h>
#include <psp2/io/dirent.h>
#include <stdio.h>
#include <string.h>

#include "../platform/log.h"
#include "../platform/timer.h"
#include "vmap_format.h"

namespace demo {

bool CharacterDemo::init(const char* data_dir, render::TexFilter filter) {
    data_dir_ = data_dir;
    filter_ = filter;
    if (!renderer_.init()) {
        LOGI("characters: skinning program unavailable");
        return false;
    }
    char dir[160];
    snprintf(dir, sizeof dir, "%s/characters", data_dir);
    const SceUID d = sceIoDopen(dir);
    if (d < 0) {
        LOGI("characters: no %s (run chrconv)", dir);
        return false;
    }
    SceIoDirent e;
    while (name_count_ < kMaxModels && sceIoDread(d, &e) > 0) {
        const size_t n = strlen(e.d_name);
        if (n > 5 && n - 5 < sizeof names_[0] && strcmp(e.d_name + n - 5, ".vchr") == 0) {
            memcpy(names_[name_count_], e.d_name, n - 5);
            names_[name_count_][n - 5] = 0;
            ++name_count_;
        }
    }
    sceIoDclose(d);
    for (int i = 0; i < name_count_; ++i)  // stable order; commons first alphabetically
        for (int j = i + 1; j < name_count_; ++j)
            if (strcmp(names_[j], names_[i]) < 0) {
                char t[64];
                memcpy(t, names_[i], 64);
                memcpy(names_[i], names_[j], 64);
                memcpy(names_[j], t, 64);
            }
    LOGI("characters: %d model(s)", name_count_);
    for (int i = 0; i < name_count_; ++i)
        if (load_model(i)) return true;
    return false;
}

int CharacterDemo::lib_index(const char* name) {
    for (int i = 0; i < lib_count_; ++i)
        if (strcmp(libs_[i].name, name) == 0) return libs_[i].ok ? i : -1;
    if (lib_count_ == kMaxLibs) return -1;
    render::AnimLibrary& l = libs_[lib_count_++];
    l.load(data_dir_, name);
    snprintf(l.name, sizeof l.name, "%s", name);  // remembered even on failure
    return l.ok ? lib_count_ - 1 : -1;
}

bool CharacterDemo::sequence_ok(int lib, int seq) const {
    const vchrfmt::VanmView& v = libs_[model_libs_[lib]].view;
    const vchrfmt::VanmSequence& s = v.sequences[seq];
    // Looping, not an additive layer, and with at least two frames in its first animation.
    return (s.flags & vchrfmt::VANMS_LOOPING) && !(s.flags & vchrfmt::VANMS_DELTA) && v.anims[v.grid(s)[0]].frames > 1;
}

bool CharacterDemo::load_model(int idx) {
    model_ok_ = false;
    model_idx_ = idx;
    variant_ = 0;
    if (!model_.load(data_dir_, names_[idx], filter_)) return false;
    model_lib_count_ = 0;
    const vchrfmt::VchrView& v = model_.view;
    for (uint32_t i = 0; i < v.header->anim_libs.count && model_lib_count_ < kMaxLibsPerModel; ++i) {
        const int li = lib_index(v.str(v.anim_libs[i]));
        if (li < 0) continue;
        const uint32_t bound = anim::bind(v, libs_[li].view, map_[model_lib_count_]);
        LOGI("character %s: library %s binds %u/%u bones", names_[idx], libs_[li].name, bound, v.header->bones.count);
        anim::default_params(libs_[li].view, params_[model_lib_count_]);
        anim::set_param(libs_[li].view, params_[model_lib_count_], "move_x", 1.f);
        model_libs_[model_lib_count_++] = li;
    }
    anim::bind_pose(v, &pose_);
    // Start on an idle: the first looping sequence whose activity is an idle.
    cur_lib_ = cur_seq_ = -1;
    for (int l = 0; l < model_lib_count_ && cur_seq_ < 0; ++l) {
        const vchrfmt::VanmView& lv = libs_[model_libs_[l]].view;
        for (uint32_t s = 0; s < lv.header->sequences.count; ++s)
            if (sequence_ok(l, static_cast<int>(s)) && strstr(lv.str(lv.sequences[s].activity), "IDLE")) {
                cur_lib_ = l;
                cur_seq_ = static_cast<int>(s);
                break;
            }
    }
    if (cur_seq_ < 0) next_sequence();
    cycle_ = 0;
    model_ok_ = true;
    return true;
}

void CharacterDemo::next_sequence() {
    if (model_lib_count_ == 0) return;
    int l = cur_lib_ < 0 ? 0 : cur_lib_, s = cur_seq_;
    for (int guard = 0; guard < 4096; ++guard) {
        ++s;
        if (s >= static_cast<int>(libs_[model_libs_[l]].view.header->sequences.count)) {
            s = 0;
            l = (l + 1) % model_lib_count_;
        }
        if (sequence_ok(l, s)) {
            cur_lib_ = l;
            cur_seq_ = s;
            cycle_ = 0;
            const vchrfmt::VanmView& v = libs_[model_libs_[l]].view;
            LOGI("character sequence -> %s / %s (%s)", libs_[model_libs_[l]].name, v.str(v.sequences[s].label),
                 v.str(v.sequences[s].activity));
            return;
        }
    }
}

void CharacterDemo::next_variant_or_model() {
    if (!model_ok_) return;
    if (variant_ + 1 < model_.view.header->variant_count) {
        ++variant_;
        return;
    }
    if (name_count_ > 1) {
        for (int k = 1; k <= name_count_; ++k)
            if (load_model((model_idx_ + k) % name_count_)) return;
    } else {
        variant_ = 0;
    }
}

void CharacterDemo::place(const coll::World& world, const float feet[3], float yaw_deg, float distance) {
    const float yr = yaw_deg * 3.14159265f / 180.f;
    const float x = feet[0] + cosf(yr) * distance, y = feet[1] + sinf(yr) * distance;
    const float start[3] = {x, y, feet[2] + 48.f}, end[3] = {x, y, feet[2] - 512.f}, zero[3] = {0, 0, 0};
    coll::Trace tr;
    world.trace(start, end, zero, zero, vmapfmt::MASK_PLAYERSOLID, &tr);
    pos_[0] = x;
    pos_[1] = y;
    pos_[2] = tr.fraction < 1.f && !tr.start_solid ? tr.end[2] : feet[2];
    yaw_deg_ = yaw_deg + 180.f;  // face the player
    LOGI("character placed at (%.0f %.0f %.0f) yaw %.0f (ground trace fraction %.2f)", pos_[0], pos_[1], pos_[2], yaw_deg_, tr.fraction);
}

float CharacterDemo::update(float dt) {
    if (!model_ok_) return 0;
    const uint64_t t0 = plat::now_us();
    if (cur_seq_ >= 0) {
        const vchrfmt::VanmView& v = libs_[model_libs_[cur_lib_]].view;
        const float* params = params_[cur_lib_];
        // The whole sequence: blend grid at the pose parameters, bone weights and auto layers.
        cycle_ += dt * anim::cycle_rate(v, cur_seq_, params);
        cycle_ -= floorf(cycle_);
        anim::bind_pose(model_.view, &pose_);
        anim::accumulate(v, cur_seq_, cycle_, 1.f, params, map_[cur_lib_], model_.view.header->bones.count, &pose_);
    }
    const float yr = yaw_deg_ * 3.14159265f / 180.f, c = cosf(yr), sn = sinf(yr);
    const float model[12] = {c, -sn, 0, pos_[0], sn, c, 0, pos_[1], 0, 0, 1, pos_[2]};
    anim::skin_matrices(model_.view, pose_, model, skin_);
    return (plat::now_us() - t0) / 1000.f;
}

void CharacterDemo::draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], render::CharacterDrawStats* stats) {
    if (!model_ok_) return;
    renderer_.begin(vp, fog, fog_color);
    renderer_.draw(model_, skin_, variant_, stats);
    renderer_.end();
}

void CharacterDemo::describe(char* out, int n) const {
    if (!model_ok_) {
        snprintf(out, static_cast<size_t>(n), "NO CHARACTERS");
        return;
    }
    const char* seq = "BIND POSE";
    uint32_t frames = 0;
    if (cur_seq_ >= 0) {
        const vchrfmt::VanmView& v = libs_[model_libs_[cur_lib_]].view;
        seq = v.str(v.sequences[cur_seq_].label);
        frames = v.anims[v.grid(v.sequences[cur_seq_])[0]].frames;
    }
    snprintf(out, static_cast<size_t>(n), "%s V%u  %s %.0f/%u", names_[model_idx_], variant_, seq,
             cycle_ * static_cast<float>(frames > 1 ? frames - 1 : 0), frames);
}

}  // namespace demo

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 18: the survivor's first-person weapon. The weapon's viewmodel (scripts/weapon_<name>.txt
// "viewmodel", [Data]) with the character's arms (scripts' CharacterViewmodelAddon, [Data]),
// both converted by chrconv into <data>/weapons/. [SDK] the arms are bone-merged: each arms
// bone with the same name as a viewmodel bone takes that bone's transform; the viewmodel sits
// at the eye with the view's angles and is drawn with its own field of view
// (cl_viewmodelfovsurvivor, [Bin] client default 51) over the world.
#pragma once

#include <stdio.h>
#include <string.h>

#include "../anim/animator.h"
#include "../anim/jiggle.h"
#include "../anim/pose.h"
#include "../game/view_motion.h"
#include "../render/character_renderer.h"
#include "../render/mat4.h"

namespace demo {

class ViewModel {
public:
    // Takes them in hand, loaded if they are not. `gun` and `arms`: file stems in <data_dir>/weapons/ (e.g. "v_pistolA",
    // "v_arms_gambler_new").
    bool init(const char* data_dir, const char* gun, const char* arms, render::TexFilter filter);
    // v1.0.1 [Ours] the game loads every viewmodel of a map with the map. Here the last kGuns that were in hand or made ready stay
    // loaded: switching between what a survivor carries reads nothing (each switch froze the picture for 70 to 310 ms).
    // Loads one without taking it in hand; false: it is not there, or the GPU's memory is short.
    bool ready(const char* data_dir, const char* gun, const char* arms, render::TexFilter filter);
    // v1.1.0 This one may be needed soon: its files are read beside the game (platform/aside.h), and then it is loaded, a step a
    // call. `now`: it is carried; one that only lies near stays with its files read. False: nothing was left to do.
    bool foresee(const char* data_dir, const char* gun, const char* arms, render::TexFilter filter, bool now);
    // Unloads all but what is in hand, before another map takes the memory.
    void drop_others();
    static constexpr int kGuns = 10, kArms = 2;
    bool active() const { return ok_; }
    // Starts the sequence labelled `label` if given and present, else the one tagged
    // `activity`; false if neither exists.
    // `rate`: the playback rate (v0.47: a shotgun's shell loop is played one cycle per shell).
    bool play(const char* activity, const char* label = nullptr, float rate = 1.f);
    // v0.44: what a finished one-shot falls back to ([Data] the pills' own ACT_VM_IDLE_PAINPILLS).
    void set_idle(const char* activity) {
        if (strcmp(idle_, activity) != 0) idle_base_ = false;  // the next action starts the new idle under it
        snprintf(idle_, sizeof idle_, "%s", activity);
    }
    // v0.44: the sounds the playing sequence's events asked for since the last call ([SDK]
    // AE_CL_PLAYSOUND, event 5004 in old models: its options are a sound script name; the
    // viewmodels' reload, pump and deploy sounds). Valid until the next update().
    int take_sounds(const char* const** names) {
        *names = sink_.ptr;
        const int n = sink_.n;
        sink_.n = 0;
        return n;
    }
    // v1.1.0 [Data] AE_CL_CREATE_PARTICLE_BRASS: the casings its clips threw out since the last call, each an effect and the
    // attachment it leaves by, with a space between.
    int take_casings(const char (**names)[64]) {
        *names = sink_.casing;
        const int n = sink_.casings;
        sink_.casings = 0;
        return n;
    }
    // Advances the animation; a finished one-shot falls back to ACT_VM_IDLE.
    void update(float dt);
    // v1.0.6 how whoever holds it walks and looks (game/view_motion.h); once a frame, before update().
    void carry(float dt, const float vel[2], float yaw_deg, float pitch_deg, float run, float walk, float standing);
    // v0.50: an action is playing (not just the idle).
    bool busy() const;
    // Duration in seconds of the sequence tagged `activity` (0 if none).
    float duration(const char* activity) const;
    // Draws at the eye (`eye`, basis fwd/right/up) with `proj` (the viewmodel projection) and
    // `view` (the world view matrix). Clears depth first so the weapon is never inside walls.
    void draw(const rmath::Mat4& proj, const rmath::Mat4& view, const float eye[3], const float fwd[3], const float right[3],
              const float up[3], render::CharacterDrawStats* stats);

    // The weapon's attachment `name` in world space as of the last draw(): position and axes
    // (forward, left, up = the attachment matrix's columns). False if absent or not drawn yet.
    bool attachment(const char* name, float pos[3], float axis[3][3]) const;
    // v0.51.2: the same, placed relative to the eye as of the last draw and carried to this eye
    // and basis (the weapon rides at the eye: [SDK] the viewmodel's origin is the eye).
    bool attachment_at(const char* name, const float eye[3], const float fwd[3], const float right[3], const float up[3],
                       float pos[3], float axis[3][3]) const;

private:
    struct Arms {
        render::CharacterModel model;
        uint32_t used = 0;    // the later, the more recently
        uint32_t serial = 0;  // each load is another
    };
    struct Gun {
        render::CharacterModel model;
        render::AnimLibrary lib[anim::kMaxRigLibs];
        int lib_count = 0;
        anim::Rig rig;
        char family[24] = "";  // v0.48: [Data] the activities' family suffix ("_SNIPER"), "" if none
        uint32_t used = 0;
        uint32_t arms = 0;                                   // the Arms::serial arms_map is for
        int16_t arms_map[render::kMaxSkinBones] = {};        // arms bone -> gun bone (-1: own bind pose)
    };
    Gun guns_[kGuns];
    Arms arm_[kArms];
    Gun* gun_ = nullptr;    // in hand
    Arms* arms_ = nullptr;  // null: none
    uint32_t clock_ = 0, serial_ = 0;
    Gun* load_gun(const char* data_dir, const char* name, render::TexFilter filter);
    Arms* load_arms(const char* data_dir, const char* name, render::TexFilter filter);
    static void unload(Gun* g);
    render::CharacterRenderer renderer_;
    anim::Animator anim_;
    viewmotion::Carry carry_;
    float gun_skin_[render::kMaxSkinBones * 12] = {};
    float arms_skin_[render::kMaxSkinBones * 12] = {};
    float gun_world_[render::kMaxSkinBones * 12] = {};
    float model_[12] = {};  // v0.51.2: the last draw's eye frame  // the weapon's bones in world space (last draw)
    anim::Pose pose_;
    anim::PoseScratch scratch_;
    jiggle::Body swing_, arms_swing_;  // v1.1.0 straps, a rag, a bracelet
    double swing_t_ = 0;
    bool ok_ = false, posed_ = false;
    bool idle_base_ = false;  // v0.50: the main sequence is the idle (the layers go over it)
    bool is_idle(const char* activity) const;
    char idle_[48] = "ACT_VM_IDLE";
    anim::SeqRef layered(const char* activity, uint32_t* rng) const;
    struct SoundSink : anim::EventSink {
        char names[8][64];
        const char* ptr[8];
        int n = 0;
        char casing[4][64];
        int casings = 0;
        void on_event(const char* name, int32_t id, const char* options) override {
            if (name && options && casings < 4 && strcmp(name, "AE_CL_CREATE_PARTICLE_BRASS") == 0) snprintf(casing[casings++], sizeof casing[0], "%s", options);
            const bool sound = id == 5004 || (name && (strcmp(name, "AE_CL_PLAYSOUND") == 0 || strcmp(name, "AE_SV_PLAYSOUND") == 0));
            if (!sound || !options || !options[0] || n >= 8) return;
            snprintf(names[n], sizeof names[n], "%s", options);
            ptr[n] = names[n];
            ++n;
        }
    } sink_;
};

}  // namespace demo

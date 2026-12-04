// Task 18: the survivor's first-person weapon. The weapon's viewmodel (scripts/weapon_<name>.txt
// "viewmodel", [Data]) with the character's arms (scripts' CharacterViewmodelAddon, [Data]),
// both converted by chrconv into <data>/weapons/. [SDK] the arms are bone-merged: each arms
// bone with the same name as a viewmodel bone takes that bone's transform; the viewmodel sits
// at the eye with the view's angles and is drawn with its own field of view
// (cl_viewmodelfovsurvivor, [Bin] client default 51) over the world.
#pragma once

#include "../anim/animator.h"
#include "../anim/pose.h"
#include "../render/character_renderer.h"
#include "../render/mat4.h"

namespace demo {

class ViewModel {
public:
    // `gun` and `arms`: file stems in <data_dir>/weapons/ (e.g. "v_pistolA", "v_arms_gambler_new").
    bool init(const char* data_dir, const char* gun, const char* arms, render::TexFilter filter);
    bool active() const { return ok_; }
    // Starts the sequence labelled `label` if given and present, else the one tagged
    // `activity`; false if neither exists.
    bool play(const char* activity, const char* label = nullptr);
    // Advances the animation; a finished one-shot falls back to ACT_VM_IDLE.
    void update(float dt);
    // Duration in seconds of the sequence tagged `activity` (0 if none).
    float duration(const char* activity) const;
    // Draws at the eye (`eye`, basis fwd/right/up) with `proj` (the viewmodel projection) and
    // `view` (the world view matrix). Clears depth first so the weapon is never inside walls.
    void draw(const rmath::Mat4& proj, const rmath::Mat4& view, const float eye[3], const float fwd[3], const float right[3],
              const float up[3], render::CharacterDrawStats* stats);

    // The weapon's attachment `name` in world space as of the last draw(): position and axes
    // (forward, left, up = the attachment matrix's columns). False if absent or not drawn yet.
    bool attachment(const char* name, float pos[3], float axis[3][3]) const;

private:
    render::CharacterRenderer renderer_;
    render::CharacterModel gun_, arms_;
    render::AnimLibrary lib_[anim::kMaxRigLibs];
    int lib_count_ = 0;
    anim::Rig rig_;
    anim::Animator anim_;
    int16_t arms_map_[render::kMaxSkinBones] = {};  // arms bone -> gun bone (-1: own bind pose)
    float gun_skin_[render::kMaxSkinBones * 12] = {};
    float arms_skin_[render::kMaxSkinBones * 12] = {};
    float gun_world_[render::kMaxSkinBones * 12] = {};  // the weapon's bones in world space (last draw)
    anim::Pose pose_;
    anim::PoseScratch scratch_;
    bool ok_ = false, arms_ok_ = false, posed_ = false;
};

}  // namespace demo

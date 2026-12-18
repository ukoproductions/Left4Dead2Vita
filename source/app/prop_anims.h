// v0.43: animated prop_dynamic entities. The map's prop_dynamic models that animate (a
// "DefaultAnim", or named by a SetAnimation output: c1m1's rescue helicopter, c1m2's tanker
// debris and gun shop door) are converted by chrconv into <data>/props/<model>.vchr with their
// sequences; here they are posed and drawn skinned, and their baked static copy is hidden.
//
// [SDK] prop_dynamic: SetAnimation plays a sequence once (or looping, if the sequence loops)
// and fires OnAnimationDone when a non-looping one ends; then the default animation (if any)
// plays again, otherwise the last frame holds. SetDefaultAnimation changes the default;
// SetPlaybackRate scales time.
#pragma once

#include <stdint.h>

#include "../anim/animator.h"
#include "../anim/pose.h"
#include "../game/entities.h"
#include "../render/character_renderer.h"
#include "../render/mat4.h"

class PropAnims {
public:
    static constexpr int kMaxModels = 24, kMaxLibs = 24, kMaxProps = 48;

    bool init();  // the skinning program
    // A new map: loads the models its animated props use (missing ones are logged and the
    // baked static copy keeps being drawn).
    void setup(ent::System& ents, const char* data_dir, render::TexFilter filter, void (*log)(const char*, ...));
    void clear();
    // Animation inputs, time, OnAnimationDone.
    void update(float dt, ent::System& ents);
    void draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], ent::System& ents, render::CharacterDrawStats* stats);
    int count() const { return prop_count_; }
    // v0.62.8 a mounted gun's aim (degrees from where it rests), for its pose.
    void set_aim(int e, float yaw, float pitch);
    // v0.47: the attachment `name` of animated prop entity `e` as it is posed now: world
    // position and axes (forward, left, up). False if `e` is not one of ours or has no such
    // attachment ([Data] c1m1's intro cameras ride ghostanim_intro's "Attachment_1").
    bool attachment(int e, const char* name, ent::System& ents, float pos[3], float axis[3][3]);

private:
    struct Model {
        render::CharacterModel body;
        anim::Rig rig;
        bool ok = false;
    };
    struct Prop {
        int entity = -1;
        int model = -1;
        anim::Animator anim;
        anim::SeqRef def;      // default animation
        bool playing_set = false;  // a SetAnimation sequence is playing
        float place[12];       // model -> spawn space (origin and angles)
    };
    int model_index(const char* stem, const char* data_dir, render::TexFilter filter, void (*log)(const char*, ...));
    int lib_index(const char* name, const char* data_dir);

    render::CharacterRenderer renderer_;
    bool ready_ = false;
    Model models_[kMaxModels];
    int model_count_ = 0;
    render::AnimLibrary libs_[kMaxLibs];
    int lib_count_ = 0;
    Prop props_[kMaxProps];
    int prop_count_ = 0;
    anim::Pose pose_;
    anim::PoseScratch scratch_;
    float skin_[render::kMaxSkinBones * 12];
};

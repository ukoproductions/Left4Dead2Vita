// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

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

#include <string>
#include <vector>

#include "../anim/animator.h"
#include "../anim/pose.h"
#include "../game/bone_follower.h"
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
    // v0.66.0 `in_pvs`: those outside the view or the camera's PVS are not drawn (all were, before).
    void draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], ent::System& ents, render::CharacterDrawStats* stats,
              bool (*in_pvs)(void* ctx, const float mn[3], const float mx[3]) = nullptr, void* ctx = nullptr);
    int count() const { return prop_count_; }
    // v0.62.9 [SDK] the sequences' own events since the last call: AE_CL_CREATE_PARTICLE_EFFECT
    // ("<effect> <how> <attachment>") and AE_CL_PLAYSOUND (a sound script).
    struct Event {
        int entity = -1;
        bool sound = false;
        bool follow = false;    // follow_attachment / follow_origin: moves with it
        std::string name;       // the effect or the sound script
        std::string attachment; // "" = the prop's origin
    };
    std::vector<Event>& events() { return events_; }
    // Where entity `e` (one of ours) stands now: its origin and axes.
    bool origin(int e, ent::System& ents, float pos[3], float axis[3][3]) const;
    // v0.62.8 a mounted gun's aim (degrees from where it rests), for its pose.
    void set_aim(int e, float yaw, float pitch);
    // v0.47: the attachment `name` of animated prop entity `e` as it is posed now: world
    // position and axes (forward, left, up). False if `e` is not one of ours or has no such
    // attachment ([Data] c1m1's intro cameras ride ghostanim_intro's "Attachment_1").
    bool attachment(int e, const char* name, ent::System& ents, float pos[3], float axis[3][3]);
    // v1.0.0 the middle of its bones as they are posed now (the test camera follows a helicopter by it).
    bool middle(int e, ent::System& ents, float pos[3]);

private:
    struct Model {
        render::CharacterModel body;
        anim::Rig rig;
        bool ok = false;
        std::vector<float> reach;  // v0.66.0 per bone: from its origin to the farthest corner of the mesh at bind
    };
    struct Prop {
        int entity = -1;
        int model = -1;
        anim::Animator anim;
        anim::SeqRef def;      // default animation
        bool playing_set = false;  // a SetAnimation sequence is playing
        float place[12];       // model -> spawn space (origin and angles)
        uint32_t paint = 0;     // v0.66.4 its own colour as it was placed
        int bone = -1;         // v0.67.0 the one its collision hangs on (bone_follower.h), and when that is looked at next
        float follow_in = 0;
        bool rests = false;    // its clip has ended, and the collision is there
        float hung[12] = {};
        bool lit_at = false;   // v0.62.9 "lightingorigin": lit where that entity stands
        float light[3] = {0, 0, 0};
        // v1.1.0 as it was drawn or looked at last: its bones, the box round them, and what they were worked out from. Most of
        // them stand still nearly all the time (c5m3's bridge until it is hit: 1.0 to 1.7 ms a frame for nothing).
        anim::Animator shown;
        float shown_at[12] = {};
        float mn[3] = {}, mx[3] = {};
        std::vector<float> skin;  // empty: not yet
    };
    int model_index(const char* stem, const char* data_dir, render::TexFilter filter, void (*log)(const char*, ...));
    int lib_index(const char* name, const char* data_dir);
    void follow(ent::System& ents, Prop& p);  // v0.67.0
    anim::SeqRef default_clip(ent::System& ents, int e, const anim::Rig& rig) const;

    render::CharacterRenderer renderer_;
    bool ready_ = false;
    Model models_[kMaxModels];
    int model_count_ = 0;
    render::AnimLibrary libs_[kMaxLibs];
    int lib_count_ = 0;
    Prop props_[kMaxProps];
    int prop_count_ = 0;
    std::vector<Event> events_;
    anim::Pose pose_;
    anim::PoseScratch scratch_;
    // v0.66.0 which prop's pose scratch_ holds (-1 none), and where it stood: the next question about it
    // is answered from there.
    int posed_ = -1;
    float posed_at_[12] = {};
    float skin_[render::kMaxSkinBones * 12];
};

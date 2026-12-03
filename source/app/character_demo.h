// Task 14b: one real infected character standing in the map, playing its real looping
// sequences. Models are the converted .vchr files found in <data>/characters/ (task 14a,
// chrconv), animated by the .vanm libraries they name. This is the test harness for skinned
// rendering; the animation runtime (activities, blending, spawning) is task 14c.
#pragma once

#include <stdint.h>

#include "../game/collision.h"
#include "../render/character_renderer.h"
#include "../render/mat4.h"
#include "pose.h"

namespace demo {

constexpr int kMaxModels = 16, kMaxLibs = 8, kMaxLibsPerModel = 4;

class CharacterDemo {
public:
    // Finds the converted characters and compiles the skinning program.
    bool init(const char* data_dir, render::TexFilter filter);
    bool active() const { return model_ok_; }
    // Stands the character `distance` units in front of (x, y, z feet) facing back along yaw.
    void place(const coll::World& world, const float feet[3], float yaw_deg, float distance = 96.f);
    void next_sequence();         // next looping sequence of the model's libraries
    void next_variant_or_model(); // next colour variant; after the last, the next model
    // Advances the animation and builds the skinning matrices; returns CPU ms spent posing.
    float update(float dt);
    void draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], render::CharacterDrawStats* stats);
    // "<model> V<k> <sequence> <frame>/<frames>" for the overlay.
    void describe(char* out, int n) const;

private:
    bool load_model(int idx);
    int lib_index(const char* name);  // loads on first use; -1 on failure
    bool sequence_ok(int lib, int seq) const;

    const char* data_dir_ = nullptr;
    render::TexFilter filter_ = render::TexFilter::Bilinear;
    render::CharacterRenderer renderer_;
    char names_[kMaxModels][64] = {};
    int name_count_ = 0;
    render::CharacterModel model_;
    bool model_ok_ = false;
    int model_idx_ = 0;
    uint32_t variant_ = 0;
    render::AnimLibrary libs_[kMaxLibs];
    int lib_count_ = 0;
    int model_libs_[kMaxLibsPerModel] = {};
    int model_lib_count_ = 0;
    int16_t map_[kMaxLibsPerModel][anim::kMaxBones] = {};
    // Pose parameters per bound library: neutral (0) except move_x = 1 (moving forward), so
    // locomotion blend grids show their forward cell.
    float params_[kMaxLibsPerModel][anim::kMaxPoseParams] = {};
    int cur_lib_ = -1, cur_seq_ = -1;  // index into model_libs_ and that library's sequences
    float cycle_ = 0;
    float pos_[3] = {0, 0, 0};
    float yaw_deg_ = 0;
    anim::Pose pose_;
    float skin_[render::kMaxSkinBones * 12] = {};
};

}  // namespace demo

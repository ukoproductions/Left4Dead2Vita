// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.63.0 A speaking character's face, as the game moves it ([SDK] C_BaseFlex): the scene's
// expressions and the spoken wave's phonemes set the model's flex controllers, its flex rules
// turn those into flex weights, and the weights move its vertices. Data: shared/vface_format.h.
// Pure logic; app/face_feed and the renderer own files and buffers.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "vface_format.h"

namespace face {

struct Sample {
    float time = 0, value = 0;
};
struct Event {
    vfacefmt::EventKind kind = vfacefmt::EV_EXPRESSION;
    int actor = 0;
    float start = 0, end = 0;
    uint32_t setting = 0;          // an expression's
    std::string name;              // a gesture's sequence, a spoken sound
    std::vector<Sample> ramp;
    struct Tag {
        float playback = 0, original = 0;
    };
    std::vector<Tag> tags;
    float length = 0;              // the wave's
    std::vector<Sample> emphasis;
    struct Phoneme {
        uint16_t viseme = 0;
        float start = 0, end = 0;
    };
    std::vector<Phoneme> phonemes;
};
struct Scene {
    std::vector<std::string> actors;
    std::vector<Event> events;
    bool empty() const { return events.empty(); }
};

// scenes/faces.vfsc. Its tables stay in memory; a scene's events are read when it plays.
class SceneFile {
public:
    // The file's first bytes: how many to read for open(), 0 if it is not one.
    static uint32_t tables_size(const uint8_t* head, size_t n);
    bool open(const uint8_t* tables, size_t n);  // kept, not copied
    void close() { h_ = nullptr; }
    bool ok() const { return h_ != nullptr; }
    // Where a scene's events are: by its name, or the first one a sound is spoken in.
    bool scene(const std::string& name, uint32_t* offset, uint32_t* size) const;
    bool spoken(const std::string& sound, uint32_t* offset, uint32_t* size) const;
    bool parse(const uint8_t* blob, size_t n, Scene* out) const;

    uint32_t controllers() const { return h_ ? h_->controllers.count : 0; }
    const char* controller(uint32_t k) const { return strings_ + names_[k]; }
    const vfacefmt::FaceSetting& setting(uint32_t k) const { return settings_[k]; }
    uint32_t settings() const { return h_ ? h_->settings.count : 0; }
    const vfacefmt::FaceWeight* weights(const vfacefmt::FaceSetting& s) const { return weights_ + s.first; }
    const vfacefmt::FaceViseme& viseme(uint32_t k) const { return visemes_[k]; }

private:
    const vfacefmt::SceneHeader* h_ = nullptr;
    const char* strings_ = nullptr;
    const uint32_t* names_ = nullptr;
    const vfacefmt::FaceSetting* settings_ = nullptr;
    const vfacefmt::FaceWeight* weights_ = nullptr;
    const vfacefmt::FaceViseme* visemes_ = nullptr;
    const vfacefmt::SceneRef* scenes_ = nullptr;
    const vfacefmt::SoundRef* sounds_ = nullptr;
};

// faces/<model>.vface.
class Model {
public:
    bool open(const uint8_t* bytes, size_t n, uint32_t vertices);  // kept, not copied
    void close() { h = nullptr; }
    bool ok() const { return h != nullptr; }
    int controller(const char* name) const;
    // The flex rules and the eyelids: `ctl` per controller, `out` per descriptor.
    void run(const float* ctl, float* out) const;

    const vfacefmt::FaceHeader* h = nullptr;
    const char* strings = nullptr;
    const vfacefmt::FaceController* ctl = nullptr;
    const vfacefmt::FaceRule* rules = nullptr;
    const vfacefmt::FaceOp* ops = nullptr;
    const vfacefmt::FaceLid* lids = nullptr;
    const vfacefmt::FaceFlex* flexes = nullptr;
    const vfacefmt::FaceDelta* deltas = nullptr;
};

// [SDK] CChoreoEvent::GetIntensity: a ramp's value `t` seconds into an event `length` long.
float ramp(const std::vector<Sample>& r, float t, float length);
// [SDK] CSentence::GetIntensity: how strongly the words are spoken, 0.5 as usual.
float emphasis(const std::vector<Sample>& e, float t, float length);
// [SDK] GetOriginalPercentageFromPlaybackPercentage: a gesture's cycle from how far its event is.
float gesture_cycle(const std::vector<Event::Tag>& tags, float t);
// [SDK] a flex's own weight from its descriptor's: in over targets 0-1, out over 2-3.
float target_ramp(float w, const float target[4]);

class Face {
public:
    void attach(const SceneFile* scenes, const Model* model);
    void detach() { scenes_ = nullptr, model_ = nullptr, scene_ = Scene(); }
    bool ok() const { return scenes_ && scenes_->ok() && model_ && model_->ok(); }
    // Plays `actor`'s part of a scene from `at` seconds in (negative: it starts later).
    void play(Scene scene, int actor, float at);
    void stop() { scene_ = Scene(); }
    bool playing() const { return !scene_.empty(); }
    void update(float dt);
    // Whether the face differs from its bind pose (else the model is drawn as it is).
    bool moved() const { return moved_; }
    // The gesture playing: its sequence, cycle and weight. Null: none.
    const std::string* gesture(float* cycle, float* weight) const;
    // Adds to `count` vertices, `stride` bytes apart, the flexes' moves of their position (3
    // floats at pos) and normal; vertex k of them is the model's `to[k]`th (-1: not among them).
    void apply(uint8_t* vertices, size_t stride, size_t pos_at, size_t normal_at, const int16_t* to) const;

    const std::vector<float>& weights() const { return now_; }
    const std::vector<float>& controls() const { return ctl_; }
    uint32_t rng = 0x2F6E2B1u;

private:
    void add_expression(const vfacefmt::FaceSetting& s, float scale);
    void add_viseme(const vfacefmt::FaceSetting& s, float scale);
    void speak(const Event& e);
    float random(float lo, float hi);
    const SceneFile* scenes_ = nullptr;
    const Model* model_ = nullptr;
    std::vector<int16_t> to_model_;  // the scene file's controllers in this model
    Scene scene_;
    int actor_ = 0, blink_ctl_ = -1;
    float time_ = 0, length_ = 0, blink_in_ = 1, blink_t_ = -1;
    bool moved_ = false;
    std::vector<float> ctl_, now_, slow_;
    std::vector<float> ran_;  // v1.1.0 the controllers now_ was worked out from
};

}  // namespace face

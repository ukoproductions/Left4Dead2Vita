// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.63.0: scenes/scenes.image ([SDK] SceneImageFile.h, CChoreoScene::RestoreFromBinaryBuffer):
// the game's scenes compiled into one file, each "bvcd" (most of them LZMA-compressed).
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace scenes {

struct Sample {
    float time = 0, value = 0;
};
struct Tag {
    float at = 0;         // 0..1
    bool linear = false;
};
struct Event {
    int type = 0;         // [SDK] CChoreoEvent::EVENTTYPE
    std::string name, param, param2, param3;
    float start = 0, end = -1;
    std::vector<Sample> ramp;
    std::vector<Tag> playback, original;
};
enum { EXPRESSION = 2, LOOKAT = 3, SPEAK = 5, GESTURE = 6, SEQUENCE = 7, FIRETRIGGER = 9, FLEXANIM = 10, LOOP = 12 };
// v0.66.0 the file marks channels, actors and events active or not; [Bin] the game reads the marks and
// asks for none of them (241 scenes, the radio voices among them, have their lines in "inactive" ones).
struct Actor {
    std::string name;
    std::vector<Event> events;  // of all its channels
};
struct Scene {
    uint32_t ms = 0, last_speech_ms = 0;
    std::vector<Event> events;  // v0.66.0 those of no actor
    std::vector<Actor> actors;
};

class Image {
public:
    bool open(std::vector<uint8_t> bytes);
    bool ok() const { return !b_.empty(); }
    size_t count() const { return entry_.size(); }
    // By name, any case, '/' or '\\'. False: not in the file (*err empty) or malformed (*err).
    bool find(const std::string& name, Scene* out, std::string* err) const;

    // Every scene in the file (they have no names in it).
    template <class F>
    void each(F f) const {
        for (const auto& e : entry_) {
            Scene s;
            std::string err;
            if (read(e.second, &s, &err)) f(s);
        }
    }

private:
    bool read(uint32_t entry, Scene* out, std::string* err) const;
    std::string str(int i) const;
    std::vector<uint8_t> b_;
    std::vector<uint32_t> str_;
    std::map<uint32_t, uint32_t> entry_;  // crc -> entry
    uint32_t version_ = 0;
};

// A raw LZMA1 stream (props: the 5 property bytes) of known output size.
bool lzma(const uint8_t* props, const uint8_t* in, size_t in_size, std::vector<uint8_t>* out, size_t out_size);

}  // namespace scenes

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 26: soundscapes ([Data] scripts/soundscapes_*.txt, as sndconv writes the ones a map uses
// to sound/soundscapes.txt; [SDK] env_soundscape). The map's env_soundscape entities choose the
// player's soundscape; it plays its looping beds and its random one-shots (wind gusts, groans,
// debris), with the soundscapes it includes ("playsoundscape", volume scaled), and crossfades
// to the next one over its "fadetime".
//
// [SDK, from memory] an env_soundscape is a candidate when the listener is within its radius
// and it can see the listener; the closest candidate wins, and the current soundscape stays
// when there is none. [Ours] candidates are checked four times a second; "position random"
// plays without distance attenuation (a loop centred, a one-shot panned to a random side);
// the default fade is 3 s; DSP ("dsp") is not applied.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "kv_text.h"
#include "sound.h"

namespace snd {

class Soundscapes {
public:
    struct Emitter {               // an env_soundscape
        float pos[3] = {0, 0, 0};
        float radius = -1;         // -1: everywhere
        std::string soundscape;
        float positions[8][3] = {};  // its position0..7 targets
        bool has_position[8] = {};
    };
    // Parses soundscapes.txt. False if it has no definitions.
    bool load(const char* text, size_t size);
    void set_emitters(std::vector<Emitter> e);
    // `visible(a, b)`: nothing solid between the points.
    void update(float dt, Sounds& s, const float listener[3], const std::function<bool(const float*, const float*)>& visible);
    void stop(Sounds& s);          // everything off at once (map change)
    const std::string& current() const { return current_; }
    int definitions() const { return static_cast<int>(defs_.size()); }

private:
    struct Loop {
        std::string wave;
        bool placed = false;
        float pos[3] = {0, 0, 0};
        float level = 0, pitch = 100;
        float volume = 0, target = 0, rate = 0;  // rate: volume per second
        int id = 0;
        bool keep = false;
    };
    struct Random {
        std::vector<std::string> waves;
        float time[2] = {5, 10}, volume[2] = {1, 1}, pitch[2] = {100, 100};
        float level = 0;
        int position = -2;         // -2 none (everywhere), -1 random, 0..7 the emitter's
        float next = 0;
    };
    const kvt::Node* find(const std::string& name) const;
    void start(const Emitter& em, Sounds& s);
    // [Bin client.dll] a playsoundscape's "position" offsets its sounds' position numbers;
    // "positionoverride" sets both overrides, "ambientpositionoverride" the ambient one only, and
    // an outer override wins. A sound with a position takes the override, one without takes the
    // ambient override ("random" stays random).
    struct PosRule {
        int base = 0, over = -1, ambient = -1;
    };
    void collect(const kvt::Node& def, float vol, const Emitter& em, PosRule pr, int depth, float fade);
    float rnd();

    std::vector<kvt::Node> defs_;
    std::vector<Emitter> emitters_;
    std::vector<Loop> loops_;
    std::vector<Random> randoms_;
    std::string current_;
    int current_emitter_ = -1;
    float check_in_ = 0, now_ = 0;
    float lpos_[3] = {0, 0, 0};
    uint32_t rng_ = 0x6b8b4567u;
};

}  // namespace snd

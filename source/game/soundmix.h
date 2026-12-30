// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Sound mix groups, mix layers and their triggers ([Data] scripts/soundmixers.txt, copied by
// sndconv to sound/soundmixers.txt), combined as engine.dll does ([Bin], read from its code).
//
// [Data] "MixGroups" lists rules in order, least general first; a sound belongs to every group
// whose rule it matches (wave name substring, source classname substring, channel, sound level
// range), up to 8. "SoundMixers" gives the active mixer's ("Default_Mix") volume, level, dsp,
// solo and mute per group; "MixLayers" the same per layer; "LayerTriggers" which layer a group's
// sounds bring in: threshold, amount, attack and release seconds.
//
// [Bin engine.dll]
// - A sound's mix group is the first of its groups the active mixer sets. Its volume there is
//   scaled by the layers' volume, by 1 - (1 - layer mute) x mute, and by 1 - T + s: T is the
//   largest solo of any group in the mixer and the layers, s this group's (the larger of its
//   mixer and layer solo). Default_Mix solos the survivors' voices (0.35, the player's own 0.1),
//   so everything else plays at 65% of its volume under them. A sound with no mix group keeps 1.
// - A layer counts with weight amount^2 / (the amounts of all layers setting the group): volume,
//   level and dsp move from 1 towards the layer's value (kept in 0..1), solo and mute add up.
// - A triggered layer moves every 0.1 s towards its amount while the summed volume of its
//   trigger group is over the threshold, by amount / attack a second, else back to 0 by amount /
//   release (0 seconds: at once).
// - The level scales the sound's level in dB for distance fall-off: the level, truncated to a
//   whole dB, times the column, truncated again (75 dB at 1.35: 101 dB).
// Not used: the dsp column (no room effects here), ducking (no L4D2 group has it on; the
// engine's other ducker, snd_ducktovolume, answers voice chat only: v1.0.6 app/voice_chat). The game's own layers
// (mobBeatingLayer and the horde music's, set by the client's dynamic music) can be set with
// set_layer().
//
// Platform-independent (host tests and the Vita).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace snd {

struct MixSource {
    const char* wave = "";       // the wave's path under sound/, e.g. "music/stmusic/x.wav"
    const char* classname = "";  // the emitting entity's class ("" unknown)
    bool local_player = false;   // emitted by the local player ([Data] classname "localPlayer")
    int channel = -1;
    float soundlevel = 0;
    int wave_id = -1;            // v1.0.6 the wave's number in the bank, if it has one (match() keeps what it finds by it)
};

constexpr int kMaxMixGroups = 8;  // [Data] a sound may be in up to 8 groups

struct MixMatch {
    int16_t mix = -1;                  // the mix group, -1: none (volume 1)
    int16_t groups[kMaxMixGroups];     // every group of the sound (for the layer triggers)
    uint8_t count = 0;
};

class SoundMixers {
public:
    // Parses the text; `mixer` is the active mixer's name. Returns false if it has no groups.
    bool load(const char* text, size_t size, const char* mixer = "Default_Mix");
    bool ready() const { return !rules_.empty(); }
    // One thread at a time (Sounds holds its lock).
    MixMatch match(const MixSource& s) const;
    // The volume factor of a mix group now (layers, solo and mute included); 1 for -1.
    float factor(int mix) const;
    // The sound level factor of a mix group now; 1 for -1.
    float level(int mix) const;
    // Convenience for one sound: factor(match(s).mix), and in `level` its level factor.
    float volume(const MixSource& s, float* level = nullptr) const;
    // [Bin] the layers' amounts, at most every 0.1 s: `totals` is group_count() sums of the
    // playing voices' volumes, one per group. Then the groups' factors for this frame.
    void update(const float* totals, double now);
    void set_layer(const char* name, float amount);
    float layer(const char* name) const;
    size_t group_count() const { return groups_.size(); }
    const std::string& group_name(size_t k) const { return groups_[k].name; }
    float solo_total() const { return solo_total_; }

private:
    struct Rule {
        std::string group, wave, classname, channel;
        float lvl_min = -1, lvl_max = -1;
        int index = -1;  // into groups_
    };
    struct Group {
        std::string name;
        float vol = -1;  // in the active mixer; < 0: the mixer has no entry for this group
        float level = 1, dsp = 1, solo = 0, mute = 0;
        // This frame's layer sums ([Bin] the engine's per-group arrays).
        float lvol = 1, llevel = 1, lsolo = 0, lmute = 0;
    };
    struct LayerGroup {
        int group;
        float vol, level, dsp, solo, mute;
    };
    struct Trigger {
        int group;
        float threshold, amount, attack, release;
    };
    struct Layer {
        std::string name;
        std::vector<LayerGroup> groups;
        std::vector<Trigger> triggers;
        float amount = 0;
    };
    int group_index(const std::string& name);
    Layer* find_layer(const char* name);
    void apply_layers();
    void rules_of(const char* wave, std::vector<uint16_t>* out) const;
    // v1.0.6 The rules whose wave text is part of a wave's path, in their order: they were looked for in each of the 130
    // groups' rules at every start of a sound, 25 us on a PC and about a millisecond on the Vita (every shot, every step
    // of every infected). Now once a wave: `set_of_` holds, by the wave's number, which of the few different lists it
    // has (0: not asked for yet).
    mutable std::vector<uint16_t> set_of_;
    mutable std::vector<std::vector<uint16_t>> sets_;

    std::vector<Rule> rules_;
    std::vector<Group> groups_;
    std::vector<Layer> layers_;
    float solo_total_ = 0;
    double last_update_ = -1;
};

}  // namespace snd

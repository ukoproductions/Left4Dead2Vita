// Sound mix groups ([Data] scripts/soundmixers.txt, copied by sndconv to sound/soundmixers.txt).
//
// [Data] the file's own notes: "MixGroups" lists rules in order, least general first; a sound
// belongs to every group whose rule it matches (wave name substring, source classname
// substring, channel, sound level range), and "the mix value of a sound will be set to the
// value referenced by the least general group found that includes the sound" in the active
// mixer ("Default_Mix" unless a soundscape names another). Here: the volume and level columns;
// ducking (no L4D2 group uses it), mix layers and the dsp, solo and mute columns are not used [Ours].
// [Bin engine.dll] "level" scales the sound's level in dB for distance fall-off: the level,
// truncated to a whole dB, times the column, truncated again (75 dB at 1.35: 101 dB).
//
// Platform-independent (host tests and the Vita).
#pragma once

#include <stddef.h>

#include <string>
#include <vector>

namespace snd {

struct MixSource {
    const char* wave = "";       // the wave's path under sound/, e.g. "music/stmusic/x.wav"
    const char* classname = "";  // the emitting entity's class ("" unknown)
    bool local_player = false;   // emitted by the local player ([Data] classname "localPlayer")
    int channel = -1;
    float soundlevel = 0;
};

class SoundMixers {
public:
    // Parses the text; `mixer` is the active mixer's name. Returns false if it has no groups.
    bool load(const char* text, size_t size, const char* mixer = "Default_Mix");
    bool ready() const { return !rules_.empty(); }
    // The volume factor for a sound (1 when no group of the active mixer includes it), and in
    // `level` the factor for its sound level (1 likewise).
    float volume(const MixSource& s, float* level = nullptr) const;
    size_t group_count() const { return rules_.size(); }

private:
    struct Rule {
        std::string group, wave, classname, channel;
        float lvl_min = -1, lvl_max = -1;
        float vol = -1;  // in the active mixer; < 0: the mixer has no entry for this group
        float level = 1;
    };
    std::vector<Rule> rules_;
};

}  // namespace snd

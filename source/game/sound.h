// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 26: sound. Plays the game's sound scripts from sound/sounds.vsnd (sndconv): picks one of
// a script's waves, its volume and pitch in the script's ranges, places it in the world with
// Source's distance attenuation for its sound level and a stereo pan, and mixes the voices to
// 48 kHz stereo for the platform's audio thread.
//
// Memory ([Data] the manifest): waves of scripts from a "preload_file" stay in memory; others
// load on demand into a bounded cache by the loader thread (service()); long waves (music)
// stream through a ring buffer. A voice whose data is not loaded yet waits for it.
//
// Threads: the game thread calls play/move/stop/set_listener/update; the audio thread calls
// mix(); the loader thread calls service(). One mutex guards the voices.
//
// Platform-independent (host tests and the Vita).
#pragma once

#include <stdint.h>
#include <stdio.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "../platform/mutex.h"
#include "soundmix.h"
#include "vsnd_format.h"

namespace snd {

constexpr int kRate = 48000;
constexpr int kMaxVoices = 64;  // [Bin engine.dll] its dynamic channels

struct PlayParams {
    int entity = -1;               // the sound's owner: a new sound on its channel replaces the old one ([SDK])
    int channel = -1;              // -1: the script's
    const float* pos = nullptr;    // world position; nullptr: at the listener (no attenuation, centred)
    const char* gender = nullptr;  // "male" / "female" for "$gender" scripts; v0.65.0 the survivor for "$survivor" ones
    float volume = 1.f;            // x the script's volume
    bool exact_volume = false;     // v0.66.0 `volume` in place of the script's
    float soundlevel = -1.f;       // dB; < 0: the script's
    float pitch = -1.f;            // percent; < 0: the script's
    const char* classname = "";    // the owner's class, for the mix groups (soundmix.h)
    bool local_player = false;     // the owner is the local player
    bool held = false;             // v0.66.0 made ready, but silent until go()
    bool music = false;            // v0.66.0 its voice is never taken for another sound
};

// v1.0.6 What is heard over all of the game's sounds (voice chat): the sound's thread hands it the frames as they are, two
// floats each at kRate, before they are cut to 16 bits. It changes them in place.
struct Over {
    virtual void over(float* stereo, int frames) = 0;

protected:
    ~Over() = default;
};

struct Stats {
    int voices = 0, waiting = 0, streams = 0;
    uint32_t cache_bytes = 0, resident_bytes = 0, loads = 0, underruns = 0, missing = 0;
};

class Sounds {
public:
    ~Sounds();
    // Reads the bank's tables. The file stays open for the loader. Nothing is preloaded until
    // precache().
    bool open(const char* path, const char** err);
    // v0.62.8 adds another bank's scripts and waves (sound/sounds2.vsnd; v0.65.0 also
    // sound/footsteps.vsnd) to the open one; a name both have stays the first's. Before anything plays. False (and *err) changes nothing.
    bool add(const char* path, const char** err);
    // [SDK] per-map precache: the waves of the named scripts that are "preload_file" stay in
    // memory; every other preloaded wave nobody is playing is freed. Call it with no names before
    // loading a map (frees the last map's), then with the new map's names. Unknown names are
    // skipped. Game thread. Returns the resident bytes.
    // v0.66.6 [Ours] with no names the waves loaded on demand go too: a new map begins with none of the last one's.
    uint32_t precache(const char* const* names, size_t count);
    // v0.66.6 [Ours] memory is short: frees waves nobody plays, the longest unused first, those loaded on demand
    // before the map's own, until `need` bytes are free. They are read again when they are next played. Any
    // thread; it never waits: *busy when somebody holds the sounds just now (then nothing is freed).
    size_t give_back(size_t need, bool* busy);
    bool ready() const { return f_ != nullptr; }
    // Returns a voice id (> 0) or 0 (no such script, or no voice free).
    int play(const char* name, const PlayParams& p);
    // v1.0.1 the next name asked for that is not here, each once ("" for none).
    std::string next_unknown();
    void move(int id, const float pos[3]);
    void set_volume(int id, float volume);
    void set_share(int id, float share);  // v0.66.0 times the volume it was played with
    // Stops a voice; with fade > 0 it fades out over that many seconds.
    void stop(int id, float fade = 0.f);
    bool playing(int id) const;
    // v0.66.0 starts a voice that was played with PlayParams::held.
    void go(int id);
    // v0.66.0 where a voice is: seconds since it began to sound (loops counted), -1 while it is held or
    // its wave is not there yet; its wave's length; whether that loops. False: it has ended.
    struct Clock {
        double played = -1, length = 0;
        bool loops = false;
    };
    bool clock(int id, Clock* out) const;
    // The listener (camera): position and right axis. Recomputes every placed voice's gains.
    void set_listener(const float pos[3], const float right[3]);
    bool known(const char* name) const;  // v0.56.1: a sound script of that name exists
    bool loops(const char* name) const;  // v1.0.6 it goes on until it is stopped (its first wave does)
    // Game thread, once a frame: the mix layers ([Bin] at most every 0.1 s: `now` in seconds) and every
    // voice's gains.
    void update(double now = 0);
    // [Data] the mix groups' volumes, layers and solo (soundmix.h). The object must outlive the
    // calls; nullptr: none (every sound at its script volume).
    void set_mixers(SoundMixers* m) { mixers_ = m; }
    void set_layer(const char* name, float amount);  // a layer the game drives (soundmix.h)
    // Audio thread: `frames` stereo frames (interleaved) at kRate.
    void mix(int16_t* out, int frames);
    void set_over(Over* o) { over_.store(o); }  // v1.0.6; it must outlive the sounds
    // Loader thread: loads waiting waves and refills streams. Returns true if it did work.
    bool service();
    Stats stats() const;
    const vsnd::View& view() const { return v_; }

private:
    struct Clip {
        int16_t* data = nullptr;
        uint32_t samples = 0;
        bool resident = false, ready = false, failed = false;
        bool wanted = false;           // v1.0.1 in wanted_
        uint32_t users = 0, last_use = 0;
    };
    struct Stream {
        std::vector<int16_t> ring;     // interleaved frames
        uint32_t cap = 0;              // frames
        uint64_t written = 0;          // frames written since the start (stream time)
        uint32_t src = 0;              // next wave frame to read
        uint64_t end = ~0ull;          // stream frame at which the wave ends (no loop)
        uint32_t serial = 0;           // v1.0.1 which sound has this place, counted up (0: none)
    };
    struct Voice {
        int id = 0;                    // 0: free
        int script = -1, wave = -1, entity = -1, channel = 0;
        bool placed = false;
        float pos[3] = {0, 0, 0};
        float volume = 1.f, own = 1.f, soundlevel = 75.f;  // own: as it was played (v0.66.0)
        MixMatch match;                // its mix groups (v0.65.0)
        float mult = 0, comp_p = 2.5f, comp_y = 0;  // distance_gain's constants for soundlevel
        double t = 0;                  // position: wave frames (clip) or stream frames
        double step = 1;
        float gl = 0, gr = 0;          // current gains
        float tl = 0, tr = 0;          // target gains
        float fade = 1.f, fade_rate = 0.f;
        int stream = -1;               // into streams_, or -1 (a clip)
        bool music = false;
        bool done = false;
        bool held = false, begun = false;  // v0.66.0
        uint64_t turned = 0;               // v0.66.0 the frames its loops have gone back so far
    };
    int oldest(bool resident) const;      // v0.66.6 the clip nobody plays that was used last the longest ago, or -1
    size_t drop(int clip);                // v0.66.6 its bytes
    void list(int clip);                  // v1.0.1 into loaded_
    void gains(Voice& v) const;
    static void set_level(Voice& v, float soundlevel);
    void release(Voice& v);
    bool read_wave(int wave, uint32_t frame, uint32_t frames, int16_t* out);
    plat::Mutex fm_;                   // f_: the game thread (precache) and the loader both read
    int start_voice(int script, int wave, const PlayParams& p, float vol, float lvl, float pitch);

    std::vector<uint8_t> table_;
    vsnd::View v_;
    FILE* f_ = nullptr;
    int fd_ = -1;  // Vita: the same file for 64-bit positioned reads
    uint32_t samples_offset_ = 0;
    // v0.62.8 / v0.65.0 the banks added after the first: waves from first_wave on are read from it.
    struct Extra {
        FILE* f = nullptr;
        int fd = -1;
        uint32_t samples_offset = 0, first_wave = 0;
    };
    std::vector<Extra> extra_;
    std::vector<Clip> clips_;          // per wave
    // v1.0.1 the clips a voice waits for, in the order they were asked for, and those in memory. The loader went
    // through all 22,000 waves for them, two hundred times a second.
    std::vector<int> wanted_, loaded_;
    std::vector<Stream> streams_;
    uint32_t serial_ = 0;
    std::vector<int16_t> refill_;      // the loader's own
    Voice voices_[kMaxVoices];
    float lpos_[3] = {0, 0, 0}, lright_[3] = {0, 1, 0};
    int next_id_ = 1;
    uint32_t tick_ = 0, rng_ = 0x2545F491u;
    SoundMixers* mixers_ = nullptr;
    std::vector<float> group_vol_;  // update()'s sums
    mutable plat::Mutex m_;  // v1.0.1 a real one (platform/mutex.h); held for a moment only: the mixer takes it voice by voice
    Stats st_;
    std::atomic<Over*> over_{nullptr};
    std::vector<std::string> unknown_;  // at most 64
    size_t unknown_told_ = 0;
};

// [SDK, from memory] Source's gain for a sound level at a distance: 1 / (distance x the level's
// distance multiplier), the multiplier 10^((60 - level) / 20) / 36; at most 1; 0 = everywhere.
float distance_gain(float soundlevel, float dist);

}  // namespace snd

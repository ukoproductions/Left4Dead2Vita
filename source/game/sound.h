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

#include <mutex>
#include <vector>

#include "soundmix.h"
#include "vsnd_format.h"

namespace snd {

constexpr int kRate = 48000;
constexpr int kMaxVoices = 32;

struct PlayParams {
    int entity = -1;               // the sound's owner: a new sound on its channel replaces the old one ([SDK])
    int channel = -1;              // -1: the script's
    const float* pos = nullptr;    // world position; nullptr: at the listener (no attenuation, centred)
    const char* gender = nullptr;  // "male" / "female" for "$gender" scripts
    float volume = 1.f;            // x the script's volume
    float soundlevel = -1.f;       // dB; < 0: the script's
    float pitch = -1.f;            // percent; < 0: the script's
    const char* classname = "";    // the owner's class, for the mix groups (soundmix.h)
    bool local_player = false;     // the owner is the local player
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
    // v0.62.8 adds a second bank's scripts and waves (sound/sounds2.vsnd) to the open one; a
    // name both have stays the first's. Before anything plays. False (and *err) changes nothing.
    bool add(const char* path, const char** err);
    // [SDK] per-map precache: the waves of the named scripts that are "preload_file" stay in
    // memory; every other preloaded wave nobody is playing is freed. Call it with no names before
    // loading a map (frees the last map's), then with the new map's names. Unknown names are
    // skipped. Game thread. Returns the resident bytes.
    uint32_t precache(const char* const* names, size_t count);
    bool ready() const { return f_ != nullptr; }
    // Returns a voice id (> 0) or 0 (no such script, or no voice free).
    int play(const char* name, const PlayParams& p);
    void move(int id, const float pos[3]);
    void set_volume(int id, float volume);
    // Stops a voice; with fade > 0 it fades out over that many seconds.
    void stop(int id, float fade = 0.f);
    bool playing(int id) const;
    // The listener (camera): position and right axis. Recomputes every placed voice's gains.
    void set_listener(const float pos[3], const float right[3]);
    // Music ([Data] GameData): plays `name` on the music voice, fading the current track by its
    // MusicFadeOut; at its end a track's MusicAutoQueue follows.
    void music(const char* name);
    bool known(const char* name) const;  // v0.56.1: a sound script of that name exists
    void update();                 // game thread, once a frame: music queue
    // [Data] the mix groups' volumes (soundmix.h), applied to sounds started from now on. The
    // object must outlive the calls; nullptr: none (every sound at its script volume).
    void set_mixers(const SoundMixers* m) { mixers_ = m; }
    // Audio thread: `frames` stereo frames (interleaved) at kRate.
    void mix(int16_t* out, int frames);
    // Loader thread: loads waiting waves and refills streams. Returns true if it did work.
    bool service();
    Stats stats() const;
    const vsnd::View& view() const { return v_; }

private:
    struct Clip {
        int16_t* data = nullptr;
        uint32_t samples = 0;
        bool resident = false, ready = false, failed = false;
        uint32_t users = 0, last_use = 0;
    };
    struct Stream {
        std::vector<int16_t> ring;     // interleaved frames
        uint32_t cap = 0;              // frames
        uint64_t written = 0;          // frames written since the start (stream time)
        uint32_t src = 0;              // next wave frame to read
        uint64_t end = ~0ull;          // stream frame at which the wave ends (no loop)
    };
    struct Voice {
        int id = 0;                    // 0: free
        int script = -1, wave = -1, entity = -1, channel = 0;
        bool placed = false;
        float pos[3] = {0, 0, 0};
        float volume = 1.f, soundlevel = 75.f;
        float mix = 1.f;               // the mix group's volume
        double t = 0;                  // position: wave frames (clip) or stream frames
        double step = 1;
        float gl = 0, gr = 0;          // current gains
        float tl = 0, tr = 0;          // target gains
        float fade = 1.f, fade_rate = 0.f;
        int stream = -1;               // into streams_, or -1 (a clip)
        bool music = false;
        bool done = false;
    };
    void gains(Voice& v) const;
    void release(Voice& v);
    bool read_wave(int wave, uint32_t frame, uint32_t frames, int16_t* out);
    std::mutex fm_;                    // f_: the game thread (precache) and the loader both read
    int start_voice(int script, int wave, const PlayParams& p, float vol, float lvl, float pitch);

    std::vector<uint8_t> table_;
    vsnd::View v_;
    FILE* f_ = nullptr;
    int fd_ = -1;  // Vita: the same file for 64-bit positioned reads
    uint32_t samples_offset_ = 0;
    FILE* f2_ = nullptr;  // v0.62.8 the second bank: waves from wave2_ on are read from it
    int fd2_ = -1;
    uint32_t samples2_offset_ = 0, wave2_ = 0xFFFFFFFFu;
    std::vector<Clip> clips_;          // per wave
    std::vector<Stream> streams_;
    Voice voices_[kMaxVoices];
    float lpos_[3] = {0, 0, 0}, lright_[3] = {0, 1, 0};
    int next_id_ = 1;
    uint32_t tick_ = 0, rng_ = 0x2545F491u;
    int music_voice_ = 0, music_script_ = -1;
    const SoundMixers* mixers_ = nullptr;
    mutable std::mutex m_;
    Stats st_;
};

// [SDK, from memory] Source's gain for a sound level at a distance: 1 / (distance x the level's
// distance multiplier), the multiplier 10^((60 - level) / 20) / 36; at most 1; 0 = everywhere.
float distance_gain(float soundlevel, float dist);

}  // namespace snd

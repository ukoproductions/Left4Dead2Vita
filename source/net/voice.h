// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 Voice chat: what a voice looks like on its way, and how the pieces become sound again. [Ours]
//
// All of this is our own code; no codec library is used, and nothing of Source's (its Speex and Miles modules).
//
// - The Vita's microphone hands over blocks of 256 samples, 16,000 a second (platform/microphone.h).
// - Gain brings every speaker to the same loudness, as the original does ([Bin] engine.dll 0x10045a40: see there).
// - Coder splits a block into the halves of its spectrum, 0 to 4 kHz and 4 to 8 kHz, with a pair of mirror filters (the 24
//   numbers of [ITU-T G.722]). Each half needs half the samples. The lower one, where speech is, is sent as the steps from
//   what the two samples before let one expect to the sample itself, 4 bits a step ([IMA] ADPCM's public tables; four ways to
//   expect it, the best for each 4 ms); the upper one, which is the hiss of s and f, as coarse levels of 2 bits. That makes
//   103 bytes for 16 ms: 6.4 kilobytes a second.
// - Every block stands alone: it begins with where both halves stood. One that is lost is a gap of 16 ms, no more.
// - No block is malformed: whatever its 103 bytes are, Decoder reads exactly those, keeps every number in its range and
//   fills exactly 256 samples.
// - Line puts one speaker's blocks in order and holds the first ones back for a moment, so that a late packet is no gap.
//
// Platform-independent (tests/host/voice_test.cpp and the Vita).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace voice {

constexpr int kRate = 16000, kBlock = 256;               // [Vita] sceAudioIn's voice port gives just this
constexpr int kBytes = 7 + kBlock / 4 + kBlock / 8;      // a block on its way
constexpr double kBlockSeconds = static_cast<double>(kBlock) / kRate;

// [Bin] engine.dll 0x10045a40, 0x10045aa0, with its settings voice_maxgain 10, voice_avggain 0.5 and voice_scale 0.7: after
// every 128 samples the gain is 32767 / (their mean + half of what the loudest is above it), at most 10, times 0.7; it is
// reached over the next 128. (The original does it where a voice is heard. Here the speaker does, before the coder, so that a
// quiet microphone does not drown in the coder's own noise.)
class Gain {
public:
    void apply(int16_t* s, int n);
    float now() const { return to_; }

private:
    static constexpr int kStep = 128;
    static constexpr float kMost = 10.f, kPeak = 0.5f, kScale = 0.7f;
    float from_ = 1.f, to_ = 1.f;
    int at_ = 0, sum_ = 0, top_ = 0;
};

class Coder {
public:
    void code(const int16_t in[kBlock], uint8_t out[kBytes]);

private:
    float past_[24] = {};
    int low_[2] = {}, low_step_ = 0, high_step_ = 0;  // low_: the last sample and the one before it
};

class Decoder {
public:
    void decode(const uint8_t in[kBytes], int16_t out[kBlock]);
    // A block that never came: the filters run empty (a soft end in place of a click).
    void gap(int16_t out[kBlock]);

private:
    void join(const float* low, const float* high, int16_t* out);
    float sum_[12] = {}, diff_[12] = {};
};

// What goes over the network, as the body of a kVoiceUp (to the host) or kVoiceDown message (net/protocol.h).
//   Hello: "I understand voices". Whoever has not said it is sent none: versions before 1.0.6 know nothing of them.
//   Speech: a few blocks that follow each other. The host says whose they are; a client only ever speaks for itself.
constexpr int kMostBlocks = 4;                                    // [Ours] in one message
constexpr size_t kMostBody = 5 + size_t{kMostBlocks} * kBytes;
struct Packet {
    enum What : uint8_t { Hello = 1, Speech = 2 } what = Hello;
    uint8_t speaker = 0;          // Speech: the lobby's place 0..3 (0 to the host, who knows it better)
    uint16_t first = 0;           // the first block's number; the next ones follow
    uint8_t count = 0;            // 1..kMostBlocks
    uint8_t blocks[kMostBlocks][kBytes];
};
size_t write(const Packet& p, uint8_t* out, size_t cap);           // 0: does not fit
bool read(const uint8_t* body, size_t n, Packet* out);              // false: not one of these, to the byte

// One speaker, as heard. put() is for the thread the packets come in on, take() for the sound's; the caller keeps them apart
// (a lock). A block is decoded when its time has come, so packets may overtake each other.
class Line {
public:
    // Block number `n`. One whose time is over, or that is here already, is passed over.
    void put(uint16_t n, const uint8_t block[kBytes], double now);
    // Adds `frames` samples at 48,000 a second to `out` (one channel), times `volume`: blocks that are missing are silence.
    // Returns the loudest of them, 0..1 (more, if volume is more).
    float take(float* out, int frames, float volume);
    // Somebody is speaking: blocks came in the last moment.
    bool speaking(double now) const { return any_ && now - heard_ < kHold; }
    int waiting() const { return any_ ? static_cast<int16_t>(static_cast<uint16_t>(newest_ - next_)) + 1 : 0; }  // blocks
    uint32_t late() const { return late_; }
    uint32_t missing() const { return missing_; }
    void clear() { *this = Line(); }

private:
    static constexpr double kHold = 0.25;                 // [Ours] the symbol stays through a short pause
    static constexpr int kPlaces = 32;                    // half a second; a power of two
    static constexpr int kStart = 5;                      // [Ours] 80 ms are held back before a voice begins...
    static constexpr float kStartAnyway = 0.12f;          // ... or, for a short word, this long
    static constexpr int kTooMuch = 20, kKeep = 6;        // [Ours] 320 ms behind: on to the newest 96 ms
    bool next_block();

    Decoder dec_;
    struct Place {
        bool here = false;
        uint8_t block[kBytes];
    } places_[kPlaces];
    uint16_t next_ = 0, newest_ = 0;                      // the block to be heard next; the last that came
    int16_t pcm_[8 + kBlock] = {};                        // the end of the block before, and the one being heard
    int at_ = kBlock, third_ = 0;                         // 48,000 = 3 x 16,000: which sample, and which third of it
    bool any_ = false, running_ = false;
    float age_ = 0;                                       // since the first block that waits
    double heard_ = -1;
    uint32_t late_ = 0, missing_ = 0;
};

// The lobby's open microphone: is somebody speaking? [Bin] engine.dll 0x1004376e passes over whatever stays under voice_threshold
// (2000), which each player sets for their own microphone. [Ours] Nobody can set the Vita's, so the room's own noise is followed
// (it falls at once and rises slowly) and speech is what is far above it. Whoever already talks when it opens is heard from
// their first breath on: until then the voice is all there is to call the room.
// v1.0.7 The Vita's microphone sits beside its speakers, and in the game those are never silent: without more, every shot and
// every friend's voice would go back to the friends. How much of what is played comes back is learnt while it plays (nothing
// with headphones on), and speech has to be well above that too: second by second how loud the microphone was against the
// speakers, and of the last minute's the least, for in that second nobody spoke. (Not block by block: what is played comes
// back later, so at the start of every shot there is nothing yet. And a whole minute, never above what is taken for
// granted at first: whoever talks on and on must not be taken for the speakers.) [Ours]
class Gate {
public:
    // One block; true while somebody speaks, and for a moment after. How loud the speakers are (the samples' mean size,
    // 0..32767): `played` now, `held` the most of the last moment, going down slowly.
    bool open(const int16_t* s, int n, float played = 0, float held = 0);
    void close() { *this = Gate(); }
    float room() const { return room_; }  // for the log
    float echo() const { return echo_; }

private:
    static constexpr float kAbove = 4.f, kLeast = 90.f;  // times the noise's loudness (the samples' mean size), and no less than
    static constexpr int kSure = 2, kHold = 40;          // blocks: 32 ms of it to open, 0.64 s of silence to close
    static constexpr float kPlays = 60.f, kOver = 2.5f;  // [Ours] quieter than that is not played; times what comes back of it
    float room_ = -1;
    static constexpr int kSecond = 62, kSeconds = 60;    // blocks; and how many seconds are remembered
    static constexpr float kMostEcho = 0.25f;            // [Ours] more than expected
    float echo_ = kMostEcho;                             // the share that comes back
    float mic_sum_ = 0, played_sum_ = 0, shares_[kSeconds] = {};
    int blocks_ = 0, share_n_ = 0;
    int loud_ = 0, left_ = 0;
};

// [Bin] engine.dll 0x1000f800, 0x1001c7e2: while a voice is louder than snd_duckerthreshold (0.15 of full), everything else goes
// down to snd_ducktovolume (0.55) in snd_duckerattacktime (0.5 s), and comes back in snd_duckerreleasetime (2.5 s).
class Ducker {
public:
    float step(float loudest, float dt);
    float now() const { return at_; }

private:
    float at_ = 1.f;
};

}  // namespace voice

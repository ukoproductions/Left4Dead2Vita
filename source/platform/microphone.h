// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 The Vita's microphone, for voice chat (net/voice.h).
//
// It is open only while somebody holds the button to speak (or has opened it in the lobby): set(false) lets it go, and nothing
// is recorded, kept or written anywhere. A thread of its own waits for its samples, for sceAudioInInput returns only when a
// block is full.
#pragma once

#include <stdint.h>

#include <atomic>

#include "mutex.h"

namespace plat {

class Microphone {
public:
    static constexpr int kBlock = 256;  // samples, 16 ms: what the voice port hands over ([VitaSDK] audioin.h; 16,000 a second)

    // Every frame: whether it is to listen. Returns at once. When nobody has asked for half a second it closes by itself.
    void set(bool on);
    // It could not be opened (another program has it, or there is none); tried again with the next press.
    bool failed() const { return failed_.load(); }
    // The blocks that came since the last time, the oldest first, at most `most`. Returns how many.
    int take(int16_t (*out)[kBlock], int most);

private:
    static int entry(unsigned size, void* arg);
    void listen();
    bool wanted() const;

    static constexpr int kWaiting = 16;  // [Ours] a quarter of a second; the oldest go
    Mutex m_;
    int16_t ring_[kWaiting][kBlock] = {};
    unsigned written_ = 0, read_ = 0;
    std::atomic<bool> want_{false}, runs_{false}, failed_{false};
    std::atomic<uint32_t> asked_{0};  // the clock's microseconds
};

}  // namespace plat

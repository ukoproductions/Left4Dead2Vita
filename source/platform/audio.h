// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 26: the Vita's sound output. An audio thread pulls 48 kHz stereo from snd::Sounds::mix()
// into an SceAudio BGM port; a loader thread runs snd::Sounds::service() (wave loading and
// streaming from the memory card) so the game thread never waits on file reads.
#pragma once

#include <psp2/types.h>

namespace snd {
class Sounds;
}

namespace plat {

class Audio {
public:
    // False if the port or a thread could not be created (the game then runs silent).
    bool init(snd::Sounds* sounds);
    void shutdown();
    int port() const { return port_; }
    // v0.49 diagnostics: the mixer and loader threads.
    SceUID out_thread() const { return out_; }
    SceUID load_thread() const { return load_; }

private:
    static int out_entry(SceSize, void* argp);
    static int load_entry(SceSize, void* argp);

    snd::Sounds* sounds_ = nullptr;
    int port_ = -1;
    SceUID out_ = -1, load_ = -1;
    volatile bool stop_ = false;
};

}  // namespace plat

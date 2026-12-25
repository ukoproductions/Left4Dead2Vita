// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the music's pieces (music.h) through the mixer (sound.h): made ready ahead of their beat, their
// clocks the mixer's own.
//
// Platform-independent (host tests and the Vita).
#pragma once

#include "music.h"
#include "sound.h"

namespace music {

class MixerOutput final : public Output {
public:
    void open(snd::Sounds* s) { s_ = s; }
    int prepare(const char* script, const float* at) override {
        if (!s_) return 0;
        snd::PlayParams p;
        p.channel = vsnd::CHAN_STATIC;  // [Data] some pieces name another channel; none cuts another off here
        p.pos = at;
        p.held = p.music = true;
        return s_->play(script, p);
    }
    void go(int id) override { s_->go(id); }
    void stop(int id, float fade) override { s_->stop(id, fade); }
    void volume(int id, float v) override { s_->set_share(id, v); }
    Clock clock(int id) override {
        Clock c;
        snd::Sounds::Clock k;
        if (!s_ || !s_->clock(id, &k)) return c;
        c.playing = true;
        c.played = k.played;
        c.length = k.length;
        c.loops = k.loops;
        return c;
    }

private:
    snd::Sounds* s_ = nullptr;
};

}  // namespace music

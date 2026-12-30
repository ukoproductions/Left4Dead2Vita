// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "voice_chat.h"

#include <math.h>
#include <string.h>

#include <algorithm>
#include <mutex>

#include "../platform/log.h"

namespace demo {

bool VoiceChat::muted(const std::string& name) const { return std::find(muted_.begin(), muted_.end(), name) != muted_.end(); }

void VoiceChat::mute(const std::string& name, bool on) {
    if (name.empty() || muted(name) == on) return;
    if (on) muted_.push_back(name);
    else muted_.erase(std::find(muted_.begin(), muted_.end(), name));
}

void VoiceChat::update(double now, mp::Multiplayer& mp, Speak speak) {
    net::Host* const host = mp.host_session();
    net::Client* const client = mp.joined() ? mp.client_session() : nullptr;
    const net::Lobby* const lobby = host ? &host->lobby() : client ? &client->lobby() : nullptr;
    const int self = host ? 0 : client ? client->slot() : -1;
    possible_ = false;
    for (int s = 1; host && s < net::kMaxPlayers; ++s) possible_ = possible_ || host->hears(s);
    if (client) possible_ = client->heard();

    // Whose voice is whose: a place somebody else has now begins anew.
    for (int s = 0; s < net::kMaxPlayers; ++s) {
        const char* const name = lobby && lobby->players[s].present ? lobby->players[s].name : "";
        if (names_[s] == name) continue;
        names_[s] = name;
        std::lock_guard<plat::Mutex> l(m_);
        lines_[s].clear();
    }

    // What came.
    voice::Packet p;
    while (host ? host->poll_voice(&p) : client ? client->poll_voice(&p) : false) {
        if (!on_ || p.speaker >= net::kMaxPlayers || p.speaker == self || names_[p.speaker].empty() || muted(names_[p.speaker])) continue;
        std::lock_guard<plat::Mutex> l(m_);
        for (int i = 0; i < p.count; ++i) lines_[p.speaker].put(static_cast<uint16_t>(p.first + i), p.blocks[i], now);
    }

    // This player's own.
    const bool listen = speak != Speak::No && on_ && possible_;
    mic_.set(listen);
    if (listening_ && !listen)
        LOGI("voice chat: %u of %u blocks sent, the room %.0f, %.3f of the speakers comes back", sent_blocks_, heard_, static_cast<double>(gate_.room()),
             static_cast<double>(gate_.echo()));
    if (listen && !listening_) {
        LOGI("voice chat: %s", speak == Speak::Held ? "the button is held" : "the microphone is open");
        heard_ = sent_blocks_ = 0;
        gain_ = voice::Gain();
        coder_ = voice::Coder();
        gate_.close();
        earlies_ = 0;
    }
    listening_ = listen;
    int16_t pcm[4][plat::Microphone::kBlock];
    static_assert(plat::Microphone::kBlock == voice::kBlock, "one block of the microphone is one of the coder's");
    out_ = voice::Packet();
    int n;
    while (listen && (n = mic_.take(pcm, 4)) > 0) {
        for (int i = 0; i < n; ++i) {
            const bool speech = gate_.open(pcm[i], voice::kBlock, played_.load(), held_.load());  // before the gain, which lifts the noise too
            ++heard_;
            gain_.apply(pcm[i], voice::kBlock);
            if (speak == Speak::Held || speech) {
                for (int e = 0; e < earlies_; ++e) {
                    code(early_[e]);
                    if (out_.count == voice::kMostBlocks) flush(host, client);
                }
                earlies_ = 0;
                code(pcm[i]);
                if (out_.count == voice::kMostBlocks) flush(host, client);
                sent_ = now;
                continue;
            }
            if (earlies_ == kEarly) memmove(early_[0], early_[1], sizeof early_[0] * static_cast<size_t>(--earlies_));
            memcpy(early_[earlies_++], pcm[i], sizeof early_[0]);
        }
    }
    flush(host, client);

    bool any = false;
    {
        std::lock_guard<plat::Mutex> l(m_);
        for (int s = 0; s < net::kMaxPlayers; ++s) {
            speaks_[s] = s == self ? listen && now - sent_ < 0.25 : !names_[s].empty() && lines_[s].speaking(now);
            any = any || lines_[s].waiting() > 0 || lines_[s].speaking(now);
        }
    }
    any_.store(any);
    own_.store(self >= 0 && speaks_[self]);
}

void VoiceChat::code(const int16_t* pcm) {
    if (!out_.count) out_.first = next_;
    coder_.code(pcm, out_.blocks[out_.count++]);
    ++next_;
    ++sent_blocks_;
}

void VoiceChat::flush(net::Host* host, net::Client* client) {
    if (!out_.count) return;
    out_.what = voice::Packet::Speech;
    if (host) host->send_voice(out_);
    else if (client) client->send_voice(out_);
    out_.count = 0;
}

void VoiceChat::over(float* stereo, int frames) {
    constexpr int kMost = 2048;
    static float mono[kMost];
    if (frames > kMost) frames = kMost;
    float top = 0;
    if (any_.load()) {
        memset(mono, 0, sizeof(float) * static_cast<size_t>(frames));
        std::lock_guard<plat::Mutex> l(m_);
        for (voice::Line& v : lines_) top = std::max(top, v.take(mono, frames, 1.f));
    }
    // The others' sounds make room for a voice; [Ours] for one's own too, for the Vita's microphone sits beside its speakers.
    const float from = duck_.now(), to = duck_.step(own_.load() ? 1.f : top, static_cast<float>(frames) / snd::kRate);
    if (from < 1.f || to < 1.f)
        for (int i = 0; i < frames; ++i) {
            const float g = from + (to - from) * static_cast<float>(i) / static_cast<float>(frames);
            stereo[2 * i] *= g;
            stereo[2 * i + 1] *= g;
        }
    if (top > 0)
        for (int i = 0; i < frames; ++i) {
            stereo[2 * i] += mono[i];
            stereo[2 * i + 1] += mono[i];
        }
    // v1.0.7 how loud this is: at once up, down to a third in a quarter of a second, for it is heard, and comes back, later.
    if (frames <= 0) return;
    float size = 0;
    for (int i = 0; i < frames; ++i) size += fabsf(stereo[2 * i] + stereo[2 * i + 1]) * 0.5f;
    size = std::min(size / static_cast<float>(frames), 32767.f);
    played_.store(size);
    held_.store(std::max(size, held_.load() * expf(-static_cast<float>(frames) / snd::kRate / 0.25f)));
}

}  // namespace demo

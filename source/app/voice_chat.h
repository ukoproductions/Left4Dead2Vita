// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 Voice chat in lobbies and in the game: this player's microphone to the others, and their voices to the speakers.
//
// [Data] The PC game has "Push to Talk" and, in the lobby, a button START VOICE CHAT / STOP VOICE CHAT (gamelobby.res
// BtnVoiceButton); the 360 leaves it to its headset. Here both are the PC's:
// - in the lobby that button, or holding the lower left corner of the screen;
// - in the game holding the lower left corner of the screen (a short touch still makes the survivor speak), or the microphone
//   that was opened in the lobby: v1.0.7 it stays open until it is stopped, there or in the options (menu.h voice_open). Until
//   1.0.6 it closed without a word when the map began, and nobody heard anybody.
// [Data] Who speaks has the symbol "V" of the game's icon font in their panel (health_panel.h) and by their name in the lobby.
// Every player can be muted there ("Mute Player"), and voice chat can be turned off in the options.
//
// Nothing is recorded unless the player asks for it, and nothing is kept: the microphone is closed at any other time, while a
// map loads, and when nobody is there who could hear it. An open one sends only while somebody speaks (voice::Gate). How a
// voice travels is in net/voice.h.
#pragma once

#include <stdint.h>

#include <atomic>
#include <string>
#include <vector>

#include "../game/sound.h"
#include "../net/voice.h"
#include "../platform/microphone.h"
#include "../platform/mutex.h"
#include "multiplayer.h"

namespace demo {

class VoiceChat final : public snd::Over {
public:
    // The player's choice, kept in settings.txt. Off: nothing is sent and nothing is heard.
    void set_on(bool on) { on_ = on; }
    bool on() const { return on_; }
    enum class Speak {
        No,
        Open,  // START VOICE CHAT: sent while somebody speaks
        Held,  // the button is held: all of it
    };
    // Every frame, after the network was read.
    void update(double now, mp::Multiplayer& mp, Speak speak);
    // The main thread is about to do something long (a map loads): nothing is sent, so nothing is recorded.
    void pause() { mic_.set(false); }
    // Somebody is there who can hear this player (all from version 1.0.6 on).
    bool possible() const { return possible_; }
    bool microphone_failed() const { return mic_.failed(); }
    // The player at place `slot` of the lobby is heard now; this player's own place: is sending.
    bool speaks(int slot) const { return slot >= 0 && slot < net::kMaxPlayers && speaks_[slot]; }
    // By PSN name, until the game is closed.
    bool muted(const std::string& name) const;
    void mute(const std::string& name, bool on);

    void over(float* stereo, int frames) override;

private:
    bool on_ = true, possible_ = false;
    bool speaks_[net::kMaxPlayers] = {};
    std::vector<std::string> muted_;
    std::string names_[net::kMaxPlayers];

    plat::Microphone mic_;
    voice::Gain gain_;
    voice::Coder coder_;
    voice::Gate gate_;
    static constexpr int kEarly = 4;  // [Ours] 64 ms from before the gate opened go first, or words would lose their beginning
    int16_t early_[kEarly][voice::kBlock] = {};
    int earlies_ = 0;
    void code(const int16_t* pcm);
    void flush(net::Host* host, net::Client* client);
    voice::Packet out_;
    uint16_t next_ = 0;
    bool listening_ = false;
    unsigned heard_ = 0, sent_blocks_ = 0;  // for the log: since the microphone was opened
    double sent_ = -1;

    plat::Mutex m_;  // lines_: the main thread puts in what came, the sound's takes it out
    voice::Line lines_[net::kMaxPlayers];
    std::atomic<bool> any_{false}, own_{false};
    std::atomic<float> played_{0.f}, held_{0.f};  // v1.0.7 how loud the speakers are, and the most of the last moment (voice::Gate)
    voice::Ducker duck_;  // the sound's thread only
};

}  // namespace demo

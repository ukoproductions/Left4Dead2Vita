// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Hosting, joining and finding games. [Ours]
//
// Joining (docs/PLAN_multiplayer.md):
//   client -> ConnectRequest (padded); host -> Challenge (a cookie keyed to the client's
//   address); client -> ChallengeResponse with the cookie; host -> Accept (a slot and the
//   connection's salt) or Reject. The host keeps no state for a client until the cookie comes
//   back right, so spoofed addresses can't take slots.
// The lobby is the host's: it sends the whole lobby, reliably, each time it changes. Clients
// send their own name, character and ready flag.
// Finding games: a Query broadcast on the local link; each host answers with an Info.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <vector>

#include "connection.h"
#include "protocol.h"
#include "socket.h"
#include "voice.h"

namespace net {

constexpr double kTimeout = 10.0;          // [Ours] seconds without a packet before a peer is gone
constexpr double kSendInterval = 1.0 / 30;  // [Ours] packets per second to each peer, in the lobby
constexpr double kConnectRetry = 0.5;       // [Ours] the handshake's resend interval
constexpr double kConnectGiveUp = 8.0;      // [Ours] seconds before joining fails

// v0.61.0 a game message (net/game_msgs.h) as it came in: who sent it (the host's slot; 0 at a
// client), its type, and a copy of its body.
struct GameMessage {
    int slot = 0;
    uint8_t type = 0;
    bool reliable = false;
    std::vector<uint8_t> body;
};
constexpr size_t kMaxGameInbox = 512;  // [Ours] waiting messages; past this the sender floods
constexpr double kGameTimeout = 60.0;  // [Ours] in a game: a map can take this long to load
constexpr double kStillHere = 1.0;     // v0.67.0 [Ours] how often one that is loading sends a sign of life

// v1.0.6 the voice messages that wait to be heard, and how many a speaker may send. What is too much goes, the oldest first: a
// voice that has waited is of no use to anybody.
class VoiceBox {
public:
    void put(const voice::Packet& p) {
        if (n_ == kMost) first_ = (first_ + 1) % kMost, --n_;
        mail_[(first_ + n_++) % kMost] = p;
    }
    bool take(voice::Packet* out) {
        if (!n_) return false;
        *out = mail_[first_];
        first_ = (first_ + 1) % kMost;
        --n_;
        return true;
    }

private:
    static constexpr int kMost = 24;  // [Ours] of up to four blocks: more than a second of one voice
    voice::Packet mail_[kMost];
    int first_ = 0, n_ = 0;
};
class VoiceShare {
public:
    bool allows(int blocks, double now) {
        if (t_ >= 0) left_ += (now - t_) * kASecond;
        if (left_ > kAtOnce) left_ = kAtOnce;
        t_ = now;
        if (left_ < blocks) return false;
        left_ -= blocks;
        return true;
    }

private:
    static constexpr double kASecond = 80, kAtOnce = 40;  // [Ours] a voice is 62.5 blocks a second
    double left_ = kAtOnce, t_ = -1;
};

struct HostConfig {
    uint32_t build = 0;                 // must match the clients' exactly
    uint8_t max_players = kMaxPlayers;  // including the host
    char name[kNameMax + 1] = {};       // the host player's
    uint8_t character = 4;              // Random
    uint64_t secret[2] = {};            // the cookie key: random per run
    uint8_t network = 0;                // v0.59.2: Info::network
    uint32_t lobby = 0;                 // v0.67.0: Info::lobby: random per lobby
};

class Host {
public:
    struct Event {
        enum Type { Joined, Left, Changed } type;
        int slot;
        DisconnectReason reason;
    };

    bool start(Socket* socket, const HostConfig& config, double now);
    bool running() const { return socket_ != nullptr; }
    // Reads every waiting packet, then sends what is due.
    void update(double now);
    // v0.67.0 for one that is busy loading a map and cannot update(): a packet to everybody, once a second, and nothing
    // is read. So nobody takes it for gone, the routers in between keep the way open, and what was not answered yet
    // (the start of the game was a single packet) goes again.
    void still_here(double now);
    // Tells everyone the game is over (sent at once), and stops.
    void stop(double now);

    // The lobby. Change it, then call lobby_changed() to send it.
    Lobby& lobby() { return lobby_; }
    Info info() const;  // v1.0.1 what the lists show of it
    void lobby_changed() { lobby_dirty_ = true; }
    void start_game(const Start& start);
    // v1.0.6 somebody may come in while the game is on: Event::Joined, then the lobby says which survivor they asked for
    // (kAnyCharacter, kInfectedChoice: any). The game gives them one, in lobby(), and start_for tells them, and only them, to begin.
    void let_in(bool on) { let_in_ = on; }
    // ... the lobby is for `n` players now (another mode was chosen); who is in it stays.
    void set_most(int n);
    void start_for(int slot, const Start& start);
    // v0.67.0 whoever was kicked stays out of this lobby ([Ours] told by the address, whatever the port).
    void kick(int slot, double now);
    // v1.0.3 a private lobby shows itself to those `f` knows: who was invited (net/meet.h).
    void expect(std::function<bool(const Address&)> f) { expects_ = std::move(f); }

    bool poll_event(Event* e);
    // v0.61.0 the game's messages. send_game queues one for `slot` (false: too big, or the
    // reliable queue is full); flush sends what is queued at once (snapshots, a packet each).
    bool send_game(int slot, uint8_t type, const uint8_t* body, size_t n, bool reliable);
    void flush(int slot, double now) {
        if (slot > 0 && slot < kMaxPlayers && peers_[slot].used) send_now(slot, now);
    }
    bool poll_game(GameMessage* out);
    // v1.0.6 voices: the host's own to everybody who hears them, and the next one that has come (Packet::speaker says whose
    // it is). The clients' go on to the other clients by themselves.
    void send_voice(voice::Packet p);
    bool poll_voice(voice::Packet* out) { return voices_.take(out); }
    bool hears(int slot) const { return connected(slot) && peers_[slot].hears; }
    bool connected(int slot) const { return slot > 0 && slot < kMaxPlayers && peers_[slot].used; }
    size_t reliable_queued(int slot) const { return connected(slot) ? peers_[slot].conn.reliable_queued() : 0; }
    float rtt(int slot) const { return connected(slot) ? peers_[slot].conn.rtt() : 0.f; }  // v0.62.1
    void set_timeout(double t) { timeout_ = t; }
    // Counters, for the log and the tests.
    uint32_t dropped() const { return dropped_; }
    uint32_t rate_limited() const { return rate_limited_; }

private:
    struct Peer {
        bool used = false;
        uint32_t nonce = 0;
        Connection conn;
        double next_send = 0;
        bool hears = false;  // v1.0.6 it has said that it understands voices
        VoiceShare share;
    };
    void on_voice(int slot, const Message& m, double now);
    void on_oob(const Address& from, Reader& r, Oob type, double now);
    bool survivor_free(int slot, int character) const;
    bool kicked(const Address& a) const;
    void on_connected(const Address& from, Reader& r, double now);
    bool allow_oob(const Address& from, double now);
    void drop(int slot, DisconnectReason why, double now, bool tell);
    void send_now(int slot, double now);
    void send_reliable_all(Msg type, const uint8_t* body, size_t n);
    void reply(const Address& to, const uint8_t* p, size_t n);
    uint32_t next_salt();

    Socket* socket_ = nullptr;
    HostConfig cfg_;
    Lobby lobby_;
    bool lobby_dirty_ = false;
    double next_lobby_ = 0;  // [Ours] the whole lobby goes at most once a send interval
    Peer peers_[kMaxPlayers];  // slot 0 is the host's own player: never used
    std::vector<Event> events_;
    // [Ours] a token bucket per sender address for out-of-band packets: 8 a second, 16 at once.
    struct Bucket {
        Address addr;
        float tokens = 0;
        double t = -1;
    };
    Bucket buckets_[32];
    std::vector<Address> kicked_;
    std::function<bool(const Address&)> expects_;
    bool let_in_ = false;  // v1.0.6
    uint64_t salt_state_ = 0;
    uint32_t dropped_ = 0, rate_limited_ = 0;
    std::vector<GameMessage> inbox_;  // v0.61.0
    size_t inbox_read_ = 0;
    double timeout_ = kTimeout;
    double sign_at_ = 0;  // v0.67.0 the next sign of life
    VoiceBox voices_;
};

struct ClientConfig {
    uint32_t build = 0;
    char name[kNameMax + 1] = {};
    uint8_t character = 4;
    uint32_t nonce = 0;  // random per attempt
    bool voices = true;  // v1.0.6 it wants to hear the others; false: as versions before 1.0.6, it is sent none
};

class Client {
public:
    enum class State { Idle, Requesting, Challenged, Connected, Rejected, Failed, Disconnected };

    bool connect(Socket* socket, const Address& host, const ClientConfig& config, double now);
    void update(double now);
    void still_here(double now);  // v0.67.0 (see Host)
    // Tells the host (sent at once) and stops.
    void disconnect(double now);

    State state() const { return state_; }
    RejectReason reject_reason() const { return reject_; }
    DisconnectReason disconnect_reason() const { return why_; }
    int slot() const { return slot_; }
    const Lobby& lobby() const { return lobby_; }
    // True once after each new lobby from the host.
    bool take_lobby_changed() {
        const bool c = lobby_changed_;
        lobby_changed_ = false;
        return c;
    }
    bool take_start(Start* out);
    void set_info(const PlayerInfo& info);
    float rtt() const { return conn_.rtt(); }
    // v0.61.0 the game's messages (see Host).
    bool send_game(uint8_t type, const uint8_t* body, size_t n, bool reliable);
    void flush(double now);
    bool poll_game(GameMessage* out);
    // v1.0.6 voices (see Host); the host is from before 1.0.6 while it does not hear them.
    void send_voice(voice::Packet p);
    bool poll_voice(voice::Packet* out) { return voices_.take(out); }
    bool heard() const { return state_ == State::Connected && heard_; }
    void want_voices();  // ... after all, if ClientConfig::voices said no
    size_t reliable_queued() const { return conn_.reliable_queued(); }
    void set_timeout(double t) { timeout_ = t; }

private:
    void on_packet(const Address& from, const uint8_t* p, size_t n, double now);
    void send_handshake(double now);

    Socket* socket_ = nullptr;
    Address host_;
    ClientConfig cfg_;
    State state_ = State::Idle;
    RejectReason reject_ = RejectReason::None;
    DisconnectReason why_ = DisconnectReason::None;
    uint32_t cookie_ = 0;
    int slot_ = -1;
    double started_ = 0, next_send_ = 0;
    Connection conn_;
    Lobby lobby_;
    bool lobby_changed_ = false;
    bool have_start_ = false;
    Start start_;
    std::vector<GameMessage> inbox_;  // v0.61.0
    size_t inbox_read_ = 0;
    double timeout_ = kTimeout;
    double sign_at_ = 0;  // v0.67.0
    VoiceBox voices_;
    bool heard_ = false;  // the host understands voices
};

// Finds games: on the local link by asking everybody there, elsewhere (v0.67.0) by asking the addresses it is given
// (net/online.h).
class Browser {
public:
    struct Game {
        Address addr;
        Info info;
        double seen = 0;
        float ping = 0;  // v0.67.0 seconds from the question to the answer
    };
    // v0.59.2: only games made on `network` (Info::network) are listed.
    void start(Socket* socket, uint16_t port, double now, uint8_t network = 0);
    void stop() { socket_ = nullptr; }
    void update(double now);  // asks again every second; forgets games not heard from in 4
    const std::vector<Game>& games() const { return games_; }
    // v0.67.0 there may be a game at `a`: it is asked itself, again and again but ever less often while nothing
    // comes back. v1.0.1 `sure`: its host has just given this address and knocks at ours now, so ask in quick succession.
    void ask(const Address& a, double now, bool sure = false);
    size_t asked() const { return asked_.size(); }

private:
    struct Asked {
        Address addr;
        double first = 0, next = 0, last = -1, answered = -1;
        bool sure = false;
    };
    void question(const Address& to);
    std::vector<Asked> asked_;
    double broadcast_ = -1;
    Socket* socket_ = nullptr;
    uint16_t port_ = kDefaultPort;
    uint8_t network_ = 0;
    double next_query_ = 0;
    std::vector<Game> games_;
};

}  // namespace net

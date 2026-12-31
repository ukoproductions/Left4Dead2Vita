// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Our multiplayer protocol: packet kinds, the handshake, discovery and lobby messages. [Ours]
//
// Everything here is our own design (docs/PLAN_multiplayer.md). Source's layout was read as a
// reference only: a challenge before a connect, a reliable stream beside unreliable data,
// sequence/ack headers. None of its wire format or code is reproduced.
//
// Every decoder is strict: a message must be exactly as long as its fields (and any padding),
// all values in range, and strings printable UTF-8. Otherwise it fails, and the packet is
// dropped.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wire.h"

namespace net {

constexpr uint32_t kMagic = 0x564E344Cu;  // "L4NV" on the wire
// v0.59.2: Info carries its network; v0.61.0 in-game messages; v0.62.0 items, spawns, help,
// speech (4); v0.62.5 timestamped snapshots and commands (5); v0.62.8 body actions, melee
// weapons by their own names (6); v0.63.0 the host has every survivor's lines, clients ask (8);
// v0.65.0 survivors hanging from ledges, and being lifted (9); v0.66.0 buttons held down, gas cans
// that glow (10); v0.66.2 the Spitters' spit and acid (11); v0.67.0 online games: Knock, and Info says which lobby
// it is (12); v1.0.1 the Smokers' tongues, and lobbies by message servers (14); v1.1.0 players as the infected, rounds,
// ghosts, the score table (15), what struck an infected and where (16).
constexpr uint16_t kProtocolVersion = 16;
// [SDK] Source's default game port (hostport 27015). Ours listens there too, so a LAN search
// can find hosts by broadcasting to one port.
constexpr uint16_t kDefaultPort = 27015;
constexpr int kMaxPlayers = 4;  // co-op: the four survivors
constexpr size_t kNameMax = 31, kModeMax = 31, kMapMax = 63;
constexpr int kAnyCharacter = 4;    // menu::kCharacters: four survivors, then Random
constexpr int kInfectedChoice = 5;  // v1.1.0 to play the infected first, in a mode with two teams
constexpr int kCharacterCount = 6;
constexpr int kDifficultyCount = 4;

enum class Kind : uint8_t { Oob = 1, Connected = 2 };

// Out-of-band packets: before a connection exists.
enum class Oob : uint8_t {
    ConnectRequest = 1,  // client -> host: protocol, build, nonce (padded)
    Challenge,           // host -> client: nonce, cookie
    ChallengeResponse,   // client -> host: protocol, build, nonce, cookie, name, character (padded)
    Accept,              // host -> client: nonce, salt, slot, max players
    Reject,              // host -> client: nonce, reason
    Query,               // anyone -> host (LAN broadcast): protocol (padded)
    Info,                // host -> asker: the game's summary
    Knock,               // v0.67.0 host -> somebody looking for a game: opens the host's router for their Query
};

enum class RejectReason : uint8_t { None, Version, Full, InGame, BadChallenge, Shutdown, Kicked, Finale, kCount };
enum class DisconnectReason : uint8_t { None, Left, TimedOut, Kicked, HostQuit, Protocol, kCount };

// Messages on a connection.
enum class Msg : uint8_t {
    Disconnect = 1,  // unreliable, sent a few times: reason
    PlayerInfo,      // client -> host, reliable: name, character, ready
    Lobby,           // host -> clients, reliable: the lobby as it stands
    Start,           // host -> clients, reliable: the game starts
    kCount
};
// v0.61.0 the game's own messages (net/game_msgs.h) use types kGameFirst..kGameLast; the
// session hands them on untouched, and the game's decoders check them.
constexpr uint8_t kGameFirst = 16, kGameLast = 63;
// v1.0.6 voices (net/voice.h), in the lobby and in the game: to the host, and from it. The session keeps them apart from the
// game's. The numbers are the last of the game's, which older versions pass over; and since those would keep every message
// that comes while they are in the lobby, voices go only to who has said that it understands them.
constexpr uint8_t kVoiceUp = 62, kVoiceDown = 63;

// Requests that cause a reply are padded to at least the reply's size, so nobody can use a
// host to send someone else more than they sent ([Ours] anti-amplification).
constexpr size_t kConnectRequestSize = 300;
constexpr size_t kQuerySize = 200;

struct ConnectRequest {
    uint16_t protocol = kProtocolVersion;
    uint32_t build = 0;
    uint32_t nonce = 0;
};
struct Challenge {
    uint32_t nonce = 0, cookie = 0;
};
struct ChallengeResponse {
    uint16_t protocol = kProtocolVersion;
    uint32_t build = 0;
    uint32_t nonce = 0, cookie = 0;
    char name[kNameMax + 1] = {};
    uint8_t character = 0;
};
struct Accept {
    uint32_t nonce = 0, salt = 0;
    uint8_t slot = 0, max_players = 0;
};
struct Reject {
    uint32_t nonce = 0;
    RejectReason reason = RejectReason::None;
};
struct Query {
    uint16_t protocol = kProtocolVersion;
};
// v1.0.6 Finale: [Bin] matchmaking.dll 0x100036a0, gameui.dll 0x1004676a: nobody joins a game from "finale_start" on, until the
// round starts again or another map has loaded.
enum class LobbyState : uint8_t { Lobby, InGame, Finale, kCount };
struct Info {
    uint16_t protocol = kProtocolVersion;
    uint32_t build = 0;
    char host_name[kNameMax + 1] = {};
    char mode[kModeMax + 1] = {};
    char map[kMapMax + 1] = {};
    uint8_t players = 0, max_players = 0, difficulty = 0;
    LobbyState state = LobbyState::Lobby;
    // v0.59.2: where the game was made: 0 the Vitas' own link (LAN, ad hoc), 1 Wi-Fi (Public).
    // [Ours] Without an ad hoc link the Vita's ad hoc sockets reach Wi-Fi askers too, so the
    // browser keeps only the network it is looking on.
    uint8_t network = 0;
    // v0.67.0 which lobby this is (random): one that answers at two addresses is listed once.
    uint32_t lobby = 0;
};
// v0.67.0 as small as can be: it may go to somebody who is long gone (net/online.h).
struct Knock {
    uint16_t protocol = kProtocolVersion;
};

struct LobbyPlayer {
    bool present = false;
    char name[kNameMax + 1] = {};
    uint8_t character = 0;
    bool ready = false;
};
struct Lobby {
    char mode[kModeMax + 1] = {};
    char map[kMapMax + 1] = {};
    uint8_t difficulty = 1;
    LobbyState state = LobbyState::Lobby;
    bool listed = true;  // v1.0.0 a private game's is not: its host answers nobody who looks for games
    LobbyPlayer players[kMaxPlayers];
    int count() const {
        int n = 0;
        for (const LobbyPlayer& p : players) n += p.present;
        return n;
    }
};
struct PlayerInfo {
    char name[kNameMax + 1] = {};
    uint8_t character = 0;
    bool ready = false;
};
struct Start {
    char mode[kModeMax + 1] = {};
    char map[kMapMax + 1] = {};
    uint8_t difficulty = 1;
    uint32_t seed = 0;
};
struct Disconnect {
    DisconnectReason reason = DisconnectReason::None;
};

// Out-of-band packets: the header (magic, kind, type), then the body. write_* return the size
// (0 if it did not fit).
size_t write_oob(uint8_t* out, size_t cap, const ConnectRequest& m);
size_t write_oob(uint8_t* out, size_t cap, const Challenge& m);
size_t write_oob(uint8_t* out, size_t cap, const ChallengeResponse& m);
size_t write_oob(uint8_t* out, size_t cap, const Accept& m);
size_t write_oob(uint8_t* out, size_t cap, const Reject& m);
size_t write_oob(uint8_t* out, size_t cap, const Query& m);
size_t write_oob(uint8_t* out, size_t cap, const Info& m);
size_t write_oob(uint8_t* out, size_t cap, const Knock& m);

// The packet's kind, after the magic; false if it is not ours.
bool read_kind(Reader& r, Kind* kind);
// An out-of-band packet's type (after read_kind gave Kind::Oob).
bool read_oob_type(Reader& r, Oob* type);
bool read(Reader& r, ConnectRequest* m);
bool read(Reader& r, Challenge* m);
bool read(Reader& r, ChallengeResponse* m);
bool read(Reader& r, Accept* m);
bool read(Reader& r, Reject* m);
bool read(Reader& r, Query* m);
bool read(Reader& r, Info* m);
bool read(Reader& r, Knock* m);

// Message bodies (inside a connected packet).
void write(Writer& w, const Lobby& m);
void write(Writer& w, const PlayerInfo& m);
void write(Writer& w, const Start& m);
void write(Writer& w, const Disconnect& m);
bool read(Reader& r, Lobby* m);
bool read(Reader& r, PlayerInfo* m);
bool read(Reader& r, Start* m);
bool read(Reader& r, Disconnect* m);

// The handshake cookie: a keyed hash (SipHash-2-4) of the sender's address and nonce under
// the host's secret, so only someone who receives at that address can answer the challenge.
struct Address;
uint32_t cookie(const uint64_t key[2], const Address& from, uint32_t nonce);
uint64_t siphash24(const uint64_t key[2], const uint8_t* data, size_t n);

}  // namespace net

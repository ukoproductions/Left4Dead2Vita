// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// [Ours] See protocol.h.
#include "protocol.h"

#include <stdio.h>
#include <stdlib.h>

#include "socket.h"

namespace net {

namespace {

void header(Writer& w, Oob type) {
    w.u32(kMagic);
    w.u8(static_cast<uint8_t>(Kind::Oob));
    w.u8(static_cast<uint8_t>(type));
}
// Pads a request out to `size` bytes.
size_t finish(Writer& w, size_t size) {
    if (w.size() < size) w.zeros(size - w.size());
    return w.ok() ? w.size() : 0;
}
// Padding must be zeros, and the packet must end there.
bool padded(Reader& r, size_t size) {
    if (!r.ok() || r.pos() > size) return false;
    const size_t pad = size - r.pos();
    if (r.left() != pad) return false;
    for (size_t i = 0; i < pad; ++i)
        if (r.u8() != 0) return false;
    return r.at_end();
}

}  // namespace

size_t write_oob(uint8_t* out, size_t cap, const ConnectRequest& m) {
    Writer w(out, cap);
    header(w, Oob::ConnectRequest);
    w.u16(m.protocol);
    w.u32(m.build);
    w.u32(m.nonce);
    return finish(w, kConnectRequestSize);
}
size_t write_oob(uint8_t* out, size_t cap, const Challenge& m) {
    Writer w(out, cap);
    header(w, Oob::Challenge);
    w.u32(m.nonce);
    w.u32(m.cookie);
    return w.ok() ? w.size() : 0;
}
size_t write_oob(uint8_t* out, size_t cap, const ChallengeResponse& m) {
    Writer w(out, cap);
    header(w, Oob::ChallengeResponse);
    w.u16(m.protocol);
    w.u32(m.build);
    w.u32(m.nonce);
    w.u32(m.cookie);
    w.str(m.name, kNameMax);
    w.u8(m.character);
    return finish(w, kConnectRequestSize);
}
size_t write_oob(uint8_t* out, size_t cap, const Accept& m) {
    Writer w(out, cap);
    header(w, Oob::Accept);
    w.u32(m.nonce);
    w.u32(m.salt);
    w.u8(m.slot);
    w.u8(m.max_players);
    return w.ok() ? w.size() : 0;
}
size_t write_oob(uint8_t* out, size_t cap, const Reject& m) {
    Writer w(out, cap);
    header(w, Oob::Reject);
    w.u32(m.nonce);
    w.u8(static_cast<uint8_t>(m.reason));
    return w.ok() ? w.size() : 0;
}
size_t write_oob(uint8_t* out, size_t cap, const Query& m) {
    Writer w(out, cap);
    header(w, Oob::Query);
    w.u16(m.protocol);
    return finish(w, kQuerySize);
}
size_t write_oob(uint8_t* out, size_t cap, const Info& m) {
    Writer w(out, cap);
    header(w, Oob::Info);
    w.u16(m.protocol);
    w.u32(m.build);
    w.str(m.host_name, kNameMax);
    w.str(m.mode, kModeMax);
    w.str(m.map, kMapMax);
    w.u8(m.players);
    w.u8(m.max_players);
    w.u8(m.difficulty);
    w.u8(static_cast<uint8_t>(m.state));
    w.u8(m.network);
    w.u32(m.lobby);
    return w.ok() ? w.size() : 0;
}
size_t write_oob(uint8_t* out, size_t cap, const Knock& m) {
    Writer w(out, cap);
    header(w, Oob::Knock);
    w.u16(m.protocol);
    return w.ok() ? w.size() : 0;
}

bool read_kind(Reader& r, Kind* kind) {
    if (r.u32() != kMagic) return false;
    const uint8_t k = r.u8();
    if (!r.ok() || (k != static_cast<uint8_t>(Kind::Oob) && k != static_cast<uint8_t>(Kind::Connected))) return false;
    *kind = static_cast<Kind>(k);
    return true;
}
bool read_oob_type(Reader& r, Oob* type) {
    const uint8_t t = r.u8();
    if (!r.ok() || t < static_cast<uint8_t>(Oob::ConnectRequest) || t > static_cast<uint8_t>(Oob::Knock)) return false;
    *type = static_cast<Oob>(t);
    return true;
}
bool read(Reader& r, ConnectRequest* m) {
    m->protocol = r.u16();
    m->build = r.u32();
    m->nonce = r.u32();
    return padded(r, kConnectRequestSize);
}
bool read(Reader& r, Challenge* m) {
    m->nonce = r.u32();
    m->cookie = r.u32();
    return r.at_end();
}
bool read(Reader& r, ChallengeResponse* m) {
    m->protocol = r.u16();
    m->build = r.u32();
    m->nonce = r.u32();
    m->cookie = r.u32();
    r.str(m->name, sizeof m->name, kNameMax);
    m->character = r.u8_max(kCharacterCount - 1);
    return padded(r, kConnectRequestSize);
}
bool read(Reader& r, Accept* m) {
    m->nonce = r.u32();
    m->salt = r.u32();
    m->slot = r.u8_max(kMaxPlayers - 1);
    m->max_players = r.u8();
    if (m->max_players < 1 || m->max_players > kMaxPlayers || m->slot >= m->max_players) r.fail();
    return r.at_end();
}
bool read(Reader& r, Reject* m) {
    m->nonce = r.u32();
    m->reason = static_cast<RejectReason>(r.u8_max(static_cast<uint8_t>(RejectReason::kCount) - 1));
    return r.at_end();
}
bool read(Reader& r, Query* m) {
    m->protocol = r.u16();
    return padded(r, kQuerySize);
}
bool read(Reader& r, Info* m) {
    m->protocol = r.u16();
    m->build = r.u32();
    r.str(m->host_name, sizeof m->host_name, kNameMax);
    r.str(m->mode, sizeof m->mode, kModeMax);
    r.str(m->map, sizeof m->map, kMapMax);
    m->max_players = 0;
    m->players = r.u8_max(kMaxPlayers);
    m->max_players = r.u8_max(kMaxPlayers);
    m->difficulty = r.u8_max(kDifficultyCount - 1);
    m->state = static_cast<LobbyState>(r.u8_max(static_cast<uint8_t>(LobbyState::kCount) - 1));
    m->network = r.u8_max(1);
    m->lobby = r.u32();
    if (m->players > m->max_players) r.fail();
    return r.at_end();
}
bool read(Reader& r, Knock* m) {
    m->protocol = r.u16();
    return r.at_end();
}

void write(Writer& w, const Lobby& m) {
    w.str(m.mode, kModeMax);
    w.str(m.map, kMapMax);
    w.u8(m.difficulty);
    w.u8(static_cast<uint8_t>(m.state));
    w.u8(m.listed ? 1 : 0);
    uint8_t present = 0;
    for (int i = 0; i < kMaxPlayers; ++i)
        if (m.players[i].present) present |= static_cast<uint8_t>(1u << i);
    w.u8(present);
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (!m.players[i].present) continue;
        w.str(m.players[i].name, kNameMax);
        w.u8(m.players[i].character);
        w.u8(m.players[i].ready ? 1 : 0);
    }
}
bool read(Reader& r, Lobby* m) {
    *m = Lobby();
    r.str(m->mode, sizeof m->mode, kModeMax);
    r.str(m->map, sizeof m->map, kMapMax);
    m->difficulty = r.u8_max(kDifficultyCount - 1);
    m->state = static_cast<LobbyState>(r.u8_max(static_cast<uint8_t>(LobbyState::kCount) - 1));
    m->listed = r.boolean();
    const uint8_t present = r.u8_max((1u << kMaxPlayers) - 1);
    for (int i = 0; i < kMaxPlayers && r.ok(); ++i) {
        if (!(present & (1u << i))) continue;
        LobbyPlayer& p = m->players[i];
        p.present = true;
        r.str(p.name, sizeof p.name, kNameMax);
        p.character = r.u8_max(kCharacterCount - 1);
        p.ready = r.boolean();
    }
    return r.at_end();
}
void write(Writer& w, const PlayerInfo& m) {
    w.str(m.name, kNameMax);
    w.u8(m.character);
    w.u8(m.ready ? 1 : 0);
}
bool read(Reader& r, PlayerInfo* m) {
    r.str(m->name, sizeof m->name, kNameMax);
    m->character = r.u8_max(kCharacterCount - 1);
    m->ready = r.boolean();
    return r.at_end();
}
void write(Writer& w, const Start& m) {
    w.str(m.mode, kModeMax);
    w.str(m.map, kMapMax);
    w.u8(m.difficulty);
    w.u32(m.seed);
}
bool read(Reader& r, Start* m) {
    r.str(m->mode, sizeof m->mode, kModeMax);
    r.str(m->map, sizeof m->map, kMapMax);
    m->difficulty = r.u8_max(kDifficultyCount - 1);
    m->seed = r.u32();
    return r.at_end();
}
void write(Writer& w, const Disconnect& m) { w.u8(static_cast<uint8_t>(m.reason)); }
bool read(Reader& r, Disconnect* m) {
    m->reason = static_cast<DisconnectReason>(r.u8_max(static_cast<uint8_t>(DisconnectReason::kCount) - 1));
    return r.at_end();
}

// SipHash-2-4 (Aumasson and Bernstein's published algorithm), written from its description.
uint64_t siphash24(const uint64_t key[2], const uint8_t* data, size_t n) {
    auto rotl = [](uint64_t x, int b) { return (x << b) | (x >> (64 - b)); };
    uint64_t v0 = 0x736f6d6570736575ull ^ key[0], v1 = 0x646f72616e646f6dull ^ key[1];
    uint64_t v2 = 0x6c7967656e657261ull ^ key[0], v3 = 0x7465646279746573ull ^ key[1];
    auto round = [&]() {
        v0 += v1;
        v1 = rotl(v1, 13);
        v1 ^= v0;
        v0 = rotl(v0, 32);
        v2 += v3;
        v3 = rotl(v3, 16);
        v3 ^= v2;
        v0 += v3;
        v3 = rotl(v3, 21);
        v3 ^= v0;
        v2 += v1;
        v1 = rotl(v1, 17);
        v1 ^= v2;
        v2 = rotl(v2, 32);
    };
    auto load = [](const uint8_t* p, size_t k) {
        uint64_t m = 0;
        for (size_t i = 0; i < k; ++i) m |= static_cast<uint64_t>(p[i]) << (8 * i);
        return m;
    };
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        const uint64_t m = load(data + i, 8);
        v3 ^= m;
        round();
        round();
        v0 ^= m;
    }
    const uint64_t last = (static_cast<uint64_t>(n & 0xFF) << 56) | load(data + i, n - i);
    v3 ^= last;
    round();
    round();
    v0 ^= last;
    v2 ^= 0xFF;
    for (int k = 0; k < 4; ++k) round();
    return v0 ^ v1 ^ v2 ^ v3;
}

uint32_t cookie(const uint64_t key[2], const Address& from, uint32_t nonce) {
    uint8_t b[17];
    Writer w(b, sizeof b);
    w.u8(from.adhoc ? 1 : 0);
    w.u32(from.adhoc ? 0 : from.ip);
    w.bytes(from.adhoc ? from.mac : reinterpret_cast<const uint8_t*>("\0\0\0\0\0\0"), 6);
    w.u16(from.port);
    w.u32(nonce);
    const uint64_t h = siphash24(key, b, sizeof b);
    return static_cast<uint32_t>(h ^ (h >> 32));
}

bool parse_address(const char* text, uint16_t default_port, Address* out) {
    if (!text) return false;
    uint32_t parts[4];
    const char* p = text;
    for (int i = 0; i < 4; ++i) {
        if (*p < '0' || *p > '9') return false;
        uint32_t v = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            v = v * 10 + static_cast<uint32_t>(*p - '0');
            if (++digits > 3 || v > 255) return false;
            ++p;
        }
        parts[i] = v;
        if (i < 3) {
            if (*p != '.') return false;
            ++p;
        }
    }
    uint32_t port = default_port;
    if (*p == ':') {
        ++p;
        if (*p < '0' || *p > '9') return false;
        port = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            port = port * 10 + static_cast<uint32_t>(*p - '0');
            if (++digits > 5 || port > 65535) return false;
            ++p;
        }
    }
    if (*p != 0 || port == 0) return false;
    Address a;
    a.ip = (parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3];
    a.port = static_cast<uint16_t>(port);
    if (!a.valid()) return false;
    *out = a;
    return true;
}

bool on_internet(const Address& a) {
    if (a.adhoc || a.port < 1024) return false;
    const uint8_t p = static_cast<uint8_t>(a.ip >> 24), q = static_cast<uint8_t>(a.ip >> 16), r = static_cast<uint8_t>(a.ip >> 8);
    if (p == 0 || p == 10 || p == 127 || p >= 224) return false;       // this net, private, the machine itself, many at once, reserved
    if (p == 100 && q >= 64 && q < 128) return false;                  // shared by a provider's customers
    if (p == 169 && q == 254) return false;                            // given to itself
    if (p == 172 && q >= 16 && q < 32) return false;                   // private
    if (p == 192 && (q == 168 || (q == 0 && (r == 0 || r == 2)))) return false;  // private; protocols, examples
    if (p == 198 && (q == 18 || q == 19 || (q == 51 && r == 100))) return false;  // measurements, examples
    return !(p == 203 && q == 0 && r == 113);                          // examples
}

void format_address(const Address& a, char* out, size_t cap) {
    if (a.adhoc) {
        snprintf(out, cap, "%02x:%02x:%02x:%02x:%02x:%02x/%u", a.mac[0], a.mac[1], a.mac[2], a.mac[3], a.mac[4], a.mac[5],
                 static_cast<unsigned>(a.port));
        return;
    }
    snprintf(out, cap, "%u.%u.%u.%u:%u", (a.ip >> 24) & 255u, (a.ip >> 16) & 255u, (a.ip >> 8) & 255u, a.ip & 255u,
             static_cast<unsigned>(a.port));
}

}  // namespace net

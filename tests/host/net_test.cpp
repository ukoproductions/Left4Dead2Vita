// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Our multiplayer protocol (source/net) over an in-memory network that loses, repeats, delays
// and reorders packets; and fuzzing of every decoder. Built with AddressSanitizer and UBSan.
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "connection.h"
#include "protocol.h"
#include "session.h"
#include "socket.h"
#include "test.h"
#include "wire.h"

namespace {

struct Rng {
    uint32_t s;
    uint32_t next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float unit() { return static_cast<float>(next() >> 8) / 16777216.f; }
};

class MemSocket;

// The network: packets in flight arrive after a latency with jitter (so they reorder); some are
// lost, some arrive twice.
struct Hub {
    struct Flying {
        net::Address from, to;
        std::vector<uint8_t> data;
        double at;
    };
    std::vector<Flying> flight;
    std::vector<MemSocket*> sockets;
    double now = 0;
    float loss = 0, dup = 0;
    double latency = 0.02, jitter = 0;
    Rng rng{12345};
    uint32_t sent = 0;
    void put(const net::Address& from, const net::Address& to, const uint8_t* p, size_t n);
    void step(double dt);
};

class MemSocket : public net::Socket {
public:
    MemSocket(Hub* hub, uint32_t ip, uint16_t port) : hub_(hub) {
        addr_.ip = ip;
        addr_.port = port;
        hub->sockets.push_back(this);
    }
    bool send(const net::Address& to, const uint8_t* data, size_t n) override {
        if (n > net::kMaxPacket) return false;
        hub_->put(addr_, to, data, n);
        return true;
    }
    int recv(net::Address* from, uint8_t* buf, size_t cap) override {
        while (!inbox.empty()) {
            auto p = std::move(inbox.front());
            inbox.pop_front();
            if (p.second.size() > cap) continue;
            *from = p.first;
            if (!p.second.empty()) memcpy(buf, p.second.data(), p.second.size());
            return static_cast<int>(p.second.size());
        }
        return -1;
    }
    bool broadcast(uint16_t port, const uint8_t* data, size_t n) override {
        for (MemSocket* s : hub_->sockets)
            if (s != this && s->addr_.port == port) hub_->put(addr_, s->addr_, data, n);
        return true;
    }
    net::Address local() const override { return addr_; }
    std::deque<std::pair<net::Address, std::vector<uint8_t>>> inbox;

private:
    Hub* hub_;
    net::Address addr_;
};

void Hub::put(const net::Address& from, const net::Address& to, const uint8_t* p, size_t n) {
    ++sent;
    if (rng.unit() < loss) return;
    const int copies = rng.unit() < dup ? 2 : 1;
    for (int i = 0; i < copies; ++i) {
        Flying f;
        f.from = from;
        f.to = to;
        f.data.assign(p, p + n);
        f.at = now + latency + jitter * rng.unit();
        flight.push_back(std::move(f));
    }
}

void Hub::step(double dt) {
    now += dt;
    for (size_t i = 0; i < flight.size();) {
        if (flight[i].at > now) {
            ++i;
            continue;
        }
        for (MemSocket* s : sockets)
            if (s->local() == flight[i].to) s->inbox.push_back({flight[i].from, flight[i].data});
        flight.erase(flight.begin() + static_cast<long>(i));
    }
}

constexpr uint32_t kBuild = 5800;
constexpr uint32_t kHostIp = 0xC0A80001u;  // 192.168.0.1

net::HostConfig host_config() {
    net::HostConfig c;
    c.build = kBuild;
    strcpy(c.name, "Host");
    c.secret[0] = 0x1122334455667788ull;
    c.secret[1] = 0x99AABBCCDDEEFF00ull;
    return c;
}
net::ClientConfig client_config(const char* name, uint32_t nonce) {
    net::ClientConfig c;
    c.build = kBuild;
    strcpy(c.name, name);
    c.character = 1;
    c.nonce = nonce;
    return c;
}
net::Address host_addr() {
    net::Address a;
    a.ip = kHostIp;
    a.port = net::kDefaultPort;
    return a;
}

// Runs the network and everyone's updates for `secs` (60 steps a second).
template <class F>
void run(Hub& hub, double secs, F&& each) {
    for (int i = 0; i < static_cast<int>(secs * 60); ++i) {
        hub.step(1.0 / 60);
        each(hub.now);
    }
}

}  // namespace

TEST(wire_round_trips_and_refuses_bad_strings) {
    uint8_t buf[64];
    net::Writer w(buf, sizeof buf);
    w.u8(7);
    w.u16(0xBEEF);
    w.u32(0xDEADBEEF);
    w.f32(-1.5f);
    w.str("Zoë", 31);
    w.angle16(-90.f);
    w.unorm16(0.25f, 0.f, 1.f);
    CHECK(w.ok());
    net::Reader r(buf, w.size());
    CHECK(r.u8() == 7 && r.u16() == 0xBEEF && r.u32() == 0xDEADBEEFu && r.f32() == -1.5f);
    char s[32];
    r.str(s, sizeof s, 31);
    CHECK(!strcmp(s, "Zoë"));
    CHECK(std::fabs(r.angle16() - 270.f) < 0.01f);
    CHECK(std::fabs(r.unorm16(0.f, 1.f) - 0.25f) < 0.0001f);
    CHECK(r.at_end());
    // Past the end: fails, and stays failed.
    CHECK(r.u8() == 0 && !r.ok() && r.u32() == 0);
    // A writer that runs out of room fails.
    net::Writer small(buf, 3);
    small.u32(1);
    CHECK(!small.ok() && small.size() == 0);
    // Strings: control characters, bad UTF-8, overlong forms, surrogates and over-long ones fail.
    const char* bad[] = {"a\nb", "\x7f", "\xC0\xAF", "\xE0\x80\xAF", "\xED\xA0\x80", "\xC2\x85", "\xFF", "\xE2\x82"};
    for (const char* b : bad) {
        uint8_t p[16];
        p[0] = static_cast<uint8_t>(strlen(b));
        memcpy(p + 1, b, strlen(b));
        net::Reader br(p, 1 + strlen(b));
        char o[16];
        br.str(o, sizeof o, 15);
        CHECK(!br.ok());
    }
    uint8_t longs[40];
    longs[0] = 39;
    memset(longs + 1, 'a', 39);
    net::Reader lr(longs, sizeof longs);
    lr.str(s, sizeof s, 31);
    CHECK(!lr.ok() && s[0] == 0);
    // NaN floats fail.
    uint8_t nan[4] = {0, 0, 0xC0, 0x7F};
    net::Reader nr(nan, 4);
    nr.f32();
    CHECK(!nr.ok());
    // Writing cuts a long string on a character boundary.
    net::Writer cw(buf, sizeof buf);
    cw.str("abcé", 4);  // 'é' is two bytes: cut before it
    net::Reader cr(buf, cw.size());
    cr.str(s, sizeof s, 31);
    CHECK(cr.ok() && !strcmp(s, "abc"));
}

TEST(siphash_matches_the_published_test_vector) {
    // SipHash-2-4, key 00..0f, message 00..0e: the paper's 64-bit result a129ca6149be45e5.
    uint64_t key[2] = {0x0706050403020100ull, 0x0f0e0d0c0b0a0908ull};
    uint8_t msg[15];
    for (int i = 0; i < 15; ++i) msg[i] = static_cast<uint8_t>(i);
    CHECK(net::siphash24(key, msg, 15) == 0xa129ca6149be45e5ull);
    // Empty message: 726fdb47dd0e0e31.
    CHECK(net::siphash24(key, msg, 0) == 0x726fdb47dd0e0e31ull);
}

TEST(addresses_parse_strictly) {
    net::Address a;
    CHECK(net::parse_address("192.0.2.10", 27015, &a) && a.ip == 0xC000020Au && a.port == 27015);
    CHECK(net::parse_address("10.0.0.2:1337", 27015, &a) && a.ip == 0x0A000002u && a.port == 1337);
    const char* bad[] = {"", "1.2.3", "1.2.3.4.5", "256.1.1.1", "1.2.3.4:", "1.2.3.4:70000", "1.2.3.4:0", "a.b.c.d",
                         "1.2.3.4 ", "0.0.0.0", "1..2.3", "1.2.3.4:12ab", "0001.2.3.4"};
    for (const char* b : bad) CHECK(!net::parse_address(b, 27015, &a));
    char t[32];
    net::Address f;
    f.ip = 0xC000020Au;
    f.port = 27015;
    net::format_address(f, t, sizeof t);
    CHECK(!strcmp(t, "192.0.2.10:27015"));
}

TEST(ad_hoc_addresses_compare_by_mac_and_port) {
    net::Address a, b;
    a.adhoc = b.adhoc = true;
    const uint8_t mac[6] = {0x00, 0x1f, 0xa7, 0x12, 0x34, 0x56};
    memcpy(a.mac, mac, 6);
    memcpy(b.mac, mac, 6);
    a.port = b.port = net::kDefaultPort;
    CHECK(a.valid() && a == b);
    b.mac[5] ^= 1;
    CHECK(a != b);
    net::Address ip;
    ip.ip = 0x001fa712u;
    ip.port = net::kDefaultPort;
    CHECK(ip != a);
    net::Address none;
    none.adhoc = true;
    none.port = 1;
    CHECK(!none.valid());
    char t[32];
    net::format_address(a, t, sizeof t);
    CHECK(!strcmp(t, "00:1f:a7:12:34:56/27015"));
    // The cookie depends on the whole address.
    const uint64_t key[2] = {1, 2};
    CHECK(net::cookie(key, a, 5) != net::cookie(key, b, 5) && net::cookie(key, a, 5) == net::cookie(key, a, 5));
}

TEST(requests_are_padded_and_decoders_are_exact) {
    uint8_t p[net::kMaxPacket];
    net::ConnectRequest cr;
    cr.build = kBuild;
    cr.nonce = 42;
    const size_t n = net::write_oob(p, sizeof p, cr);
    CHECK(n == net::kConnectRequestSize);
    net::Challenge ch;
    uint8_t q[net::kMaxPacket];
    CHECK(net::write_oob(q, sizeof q, ch) < n);  // the reply is smaller than the request
    net::Info info;
    strcpy(info.host_name, "0123456789012345678901234567890");
    strcpy(info.mode, "0123456789012345678901234567890");
    memset(info.map, 'm', net::kMapMax);
    info.map[net::kMapMax] = 0;
    CHECK(net::write_oob(q, sizeof q, info) <= net::kQuerySize);  // even the largest Info
    // Truncated, padded with a non-zero, or one byte longer: refused.
    for (size_t cut : {n - 1, n + 1}) {
        uint8_t t[net::kMaxPacket] = {};
        memcpy(t, p, n < cut ? n : cut);
        net::Reader r(t, cut);
        net::Kind k;
        net::Oob o;
        net::ConnectRequest m;
        CHECK(net::read_kind(r, &k) && net::read_oob_type(r, &o));
        CHECK(!net::read(r, &m));
    }
    p[100] = 1;
    net::Reader r(p, n);
    net::Kind k;
    net::Oob o;
    net::ConnectRequest m;
    CHECK(net::read_kind(r, &k) && net::read_oob_type(r, &o) && !net::read(r, &m));
    // Lobby: a player with an out-of-range character is refused.
    net::Lobby l;
    strcpy(l.map, "c1m1_hotel");
    l.players[2].present = true;
    strcpy(l.players[2].name, "Ellis");
    uint8_t b[256];
    net::Writer w(b, sizeof b);
    net::write(w, l);
    net::Lobby back;
    net::Reader lr(b, w.size());
    CHECK(net::read(lr, &back) && back.players[2].present && !strcmp(back.players[2].name, "Ellis") && back.count() == 1);
    b[w.size() - 2] = 9;  // the character
    net::Reader lr2(b, w.size());
    CHECK(!net::read(lr2, &back));
}

TEST(players_join_the_lobby_and_the_fifth_is_turned_away) {
    Hub hub;
    MemSocket hs(&hub, kHostIp, net::kDefaultPort);
    net::Host host;
    CHECK(host.start(&hs, host_config(), 0));
    strcpy(host.lobby().map, "c1m1_hotel");
    strcpy(host.lobby().mode, "coop");
    std::vector<MemSocket*> socks;
    std::vector<net::Client> clients(4);
    const char* names[4] = {"Nick", "Rochelle", "Coach", "Ellis"};
    for (int i = 0; i < 4; ++i) {
        socks.push_back(new MemSocket(&hub, 0xC0A80010u + static_cast<uint32_t>(i), 50000));
        CHECK(clients[static_cast<size_t>(i)].connect(socks.back(), host_addr(), client_config(names[i], 100u + static_cast<uint32_t>(i)), 0));
    }
    run(hub, 2.0, [&](double now) {
        host.update(now);
        for (net::Client& c : clients) c.update(now);
    });
    int joined = 0, full = 0;
    for (net::Client& c : clients) {
        joined += c.state() == net::Client::State::Connected;
        full += c.state() == net::Client::State::Rejected && c.reject_reason() == net::RejectReason::Full;
    }
    CHECK_EQ(joined, 3);
    CHECK_EQ(full, 1);
    CHECK_EQ(host.lobby().count(), 4);
    // Every client sees the same lobby: the host and the three who got in, with their names.
    for (net::Client& c : clients) {
        if (c.state() != net::Client::State::Connected) continue;
        CHECK_EQ(c.lobby().count(), 4);
        CHECK(!strcmp(c.lobby().players[0].name, "Host") && !strcmp(c.lobby().map, "c1m1_hotel"));
        CHECK(!strcmp(c.lobby().players[c.slot()].name, names[&c - &clients[0]]));
    }
    for (MemSocket* s : socks) delete s;
}

// v0.67.0 whoever the host sends away stays out of that lobby, from another port too; the others don't notice.
TEST(a_kicked_player_stays_out) {
    Hub hub;
    MemSocket hs(&hub, kHostIp, net::kDefaultPort), a(&hub, 0xCB007110u, 50000), b(&hub, 0xCB007120u, 50000), again(&hub, 0xCB007110u, 50001);
    net::Host host;
    CHECK(host.start(&hs, host_config(), 0));
    net::Client ca, cb, cc;
    ca.connect(&a, host_addr(), client_config("Nuisance", 5), 0);
    cb.connect(&b, host_addr(), client_config("Friend", 6), 0);
    auto both = [&](double now) {
        host.update(now);
        ca.update(now);
        cb.update(now);
        cc.update(now);
    };
    run(hub, 1.0, both);
    CHECK_EQ(host.lobby().count(), 3);
    host.kick(0, hub.now);  // the host's own place, an empty one: nothing happens
    host.kick(3, hub.now);
    host.kick(9, hub.now);
    CHECK_EQ(host.lobby().count(), 3);
    host.kick(ca.slot(), hub.now);
    run(hub, 1.0, both);
    CHECK(ca.state() == net::Client::State::Disconnected && ca.disconnect_reason() == net::DisconnectReason::Kicked);
    CHECK(host.lobby().count() == 2 && cb.state() == net::Client::State::Connected);
    cc.connect(&again, host_addr(), client_config("Somebody else", 7), hub.now);
    run(hub, 1.0, both);
    CHECK(cc.state() == net::Client::State::Rejected && cc.reject_reason() == net::RejectReason::Kicked);
    CHECK(host.lobby().count() == 2 && cb.state() == net::Client::State::Connected);
    // Another lobby lets them in again.
    host.stop(hub.now);
    net::Host next;
    CHECK(next.start(&hs, host_config(), hub.now));
    cc.connect(&again, host_addr(), client_config("Nuisance", 8), hub.now);
    run(hub, 1.0, [&](double now) {
        next.update(now);
        cc.update(now);
    });
    CHECK(cc.state() == net::Client::State::Connected);
}

TEST(a_different_build_is_refused) {
    Hub hub;
    MemSocket hs(&hub, kHostIp, net::kDefaultPort), cs(&hub, 0x0A000002u, 50000);
    net::Host host;
    host.start(&hs, host_config(), 0);
    net::Client c;
    net::ClientConfig cc = client_config("Old", 7);
    cc.build = kBuild - 1;
    c.connect(&cs, host_addr(), cc, 0);
    run(hub, 1.0, [&](double now) {
        host.update(now);
        c.update(now);
    });
    CHECK(c.state() == net::Client::State::Rejected && c.reject_reason() == net::RejectReason::Version);
    CHECK_EQ(host.lobby().count(), 1);
}

TEST(a_spoofed_address_cannot_take_a_slot) {
    Hub hub;
    MemSocket hs(&hub, kHostIp, net::kDefaultPort), attacker(&hub, 0x0A0000FFu, 4444);
    net::Host host;
    host.start(&hs, host_config(), 0);
    // Challenge responses with guessed cookies, from many claimed addresses: none gets in.
    Rng rng{99};
    for (int i = 0; i < 2000; ++i) {
        net::ChallengeResponse m;
        m.build = kBuild;
        m.nonce = rng.next();
        m.cookie = rng.next();
        strcpy(m.name, "spoof");
        uint8_t p[net::kMaxPacket];
        const size_t n = net::write_oob(p, sizeof p, m);
        net::Address from;
        from.ip = 0x0A000000u + (rng.next() & 0xFFFF);
        from.port = 1000;
        hs.inbox.push_back({from, std::vector<uint8_t>(p, p + n)});
        if (i % 50 == 0) host.update(i * 0.01);
    }
    host.update(100);
    CHECK_EQ(host.lobby().count(), 1);
    CHECK(host.dropped() > 0);
    // One address flooding requests is limited to its bucket.
    for (int i = 0; i < 500; ++i) {
        net::ConnectRequest m;
        m.build = kBuild;
        uint8_t p[net::kMaxPacket];
        const size_t n = net::write_oob(p, sizeof p, m);
        hs.inbox.push_back({attacker.local(), std::vector<uint8_t>(p, p + n)});
    }
    const uint32_t before = hub.sent;
    for (int k = 0; k < 3; ++k) host.update(101);  // (an update reads at most 256)
    CHECK(hub.sent - before <= 16);  // at most a full bucket of challenges went out
    CHECK(host.rate_limited() > 400);
}

TEST(the_lobby_keeps_in_step_over_a_bad_network) {
    Hub hub;
    hub.loss = 0.3f;
    hub.dup = 0.1f;
    hub.latency = 0.05;
    hub.jitter = 0.15;  // reorders
    MemSocket hs(&hub, kHostIp, net::kDefaultPort);
    net::Host host;
    host.start(&hs, host_config(), 0);
    std::vector<MemSocket*> socks;
    std::vector<net::Client> clients(3);
    for (int i = 0; i < 3; ++i) {
        socks.push_back(new MemSocket(&hub, 0xC0A80020u + static_cast<uint32_t>(i), 50000));
        clients[static_cast<size_t>(i)].connect(socks.back(), host_addr(), client_config("P", 500u + static_cast<uint32_t>(i)), 0);
    }
    auto tick = [&](double now) {
        host.update(now);
        for (net::Client& c : clients) c.update(now);
    };
    run(hub, 5.0, tick);
    for (net::Client& c : clients) CHECK(c.state() == net::Client::State::Connected);
    // Clients change their details many times; the host ends with the last of each.
    for (int k = 0; k < 20; ++k) {
        for (size_t i = 0; i < clients.size(); ++i) {
            net::PlayerInfo pi;
            snprintf(pi.name, sizeof pi.name, "P%zu-%d", i, k);
            pi.character = static_cast<uint8_t>(k % 5);
            pi.ready = k == 19;
            clients[i].set_info(pi);
        }
        run(hub, 0.1, tick);
    }
    // The host changes the map many times too.
    for (int k = 0; k < 20; ++k) {
        snprintf(host.lobby().map, sizeof host.lobby().map, "map%d", k);
        host.lobby_changed();
        run(hub, 0.05, tick);
    }
    run(hub, 5.0, tick);
    for (net::Client& c : clients) CHECK(c.state() == net::Client::State::Connected);
    for (size_t i = 0; i < clients.size(); ++i) {
        const net::LobbyPlayer& lp = host.lobby().players[clients[i].slot()];
        char want[32];
        snprintf(want, sizeof want, "P%zu-19", i);
        CHECK(!strcmp(lp.name, want) && lp.ready && lp.character == 19 % 5);
        CHECK(!strcmp(clients[i].lobby().map, "map19"));
        CHECK(!strcmp(clients[i].lobby().players[clients[0].slot()].name, "P0-19"));
    }
    // v0.62.8 a survivor goes to the first who takes it; the next keeps what they had.
    auto pick = [&](size_t i, int character) {
        net::PlayerInfo pi;
        snprintf(pi.name, sizeof pi.name, "P%zu", i);
        pi.character = static_cast<uint8_t>(character);
        clients[i].set_info(pi);
        run(hub, 2.0, tick);
        return static_cast<int>(host.lobby().players[clients[i].slot()].character);
    };
    CHECK_EQ(pick(0, 3), 3);
    CHECK_EQ(pick(1, 3), 4);
    CHECK_EQ(pick(1, 2), 2);
    CHECK_EQ(pick(0, 2), 3);
    // The start arrives once for everyone.
    net::Start st;
    strcpy(st.map, "c2m1_highway");
    strcpy(st.mode, "realism");
    st.seed = 77;
    host.start_game(st);
    int starts[3] = {};
    run(hub, 5.0, [&](double now) {
        tick(now);
        for (size_t i = 0; i < clients.size(); ++i) {
            net::Start got;
            if (clients[i].take_start(&got)) {
                ++starts[i];
                CHECK(!strcmp(got.map, "c2m1_highway") && got.seed == 77);
            }
        }
    });
    for (int s : starts) CHECK_EQ(s, 1);
    for (net::Client& c : clients) CHECK(c.lobby().state == net::LobbyState::InGame);
    std::printf("  bad network: %u packets sent, rtt %.0f ms\n", hub.sent, clients[0].rtt() * 1000.f);
    for (MemSocket* s : socks) delete s;
}

TEST(reliable_messages_arrive_once_and_in_order) {
    Hub hub;
    hub.loss = 0.4f;
    hub.dup = 0.2f;
    hub.jitter = 0.2;
    net::Address a, b;
    a.ip = 1;
    a.port = 1;
    b.ip = 2;
    b.port = 2;
    MemSocket sa(&hub, a.ip, a.port), sb(&hub, b.ip, b.port);
    net::Connection ca, cb;
    ca.reset(b, 0xABCD, 0);
    cb.reset(a, 0xABCD, 0);
    std::vector<uint32_t> got;
    int unreliable = 0;
    uint32_t next = 0;
    for (int frame = 0; frame < 3000; ++frame) {
        hub.step(1.0 / 60);
        // A few reliable messages a frame while the queue has room.
        for (int k = 0; k < 2 && ca.reliable_queued() < net::kMaxReliableQueue && next < 2000; ++k) {
            uint8_t body[4];
            net::Writer w(body, 4);
            w.u32(next);
            CHECK(ca.send_reliable(9, body, 4));
            ++next;
        }
        uint8_t u = 1;
        ca.send_unreliable(10, &u, 1);
        uint8_t p[net::kMaxPacket];
        size_t n = ca.write_packet(p, sizeof p, hub.now);
        sa.send(b, p, n);
        n = cb.write_packet(p, sizeof p, hub.now);
        sb.send(a, p, n);
        net::Address from;
        int len;
        while ((len = sb.recv(&from, p, sizeof p)) >= 0) {
            net::Reader r(p, static_cast<size_t>(len));
            net::Kind kind;
            CHECK(net::read_kind(r, &kind));
            CHECK(cb.read_packet(r, hub.now, [&](const net::Message& m) {
                if (m.type == 9) {
                    net::Reader br(m.body, m.size);
                    got.push_back(br.u32());
                } else {
                    ++unreliable;
                }
            }));
        }
        while ((len = sa.recv(&from, p, sizeof p)) >= 0) {
            net::Reader r(p, static_cast<size_t>(len));
            net::Kind kind;
            CHECK(net::read_kind(r, &kind));
            CHECK(ca.read_packet(r, hub.now, [](const net::Message&) {}));
        }
    }
    CHECK_EQ(next, 2000u);
    CHECK_EQ(got.size(), static_cast<size_t>(2000));
    bool in_order = true;
    for (size_t i = 0; i < got.size(); ++i) in_order &= got[i] == i;
    CHECK(in_order);
    CHECK(unreliable > 0 && unreliable < 3000);  // some lost, none doubled past the frames sent
    std::printf("  2000 reliable over 40%% loss: in order; %d of 3000 unreliable arrived; rtt %.0f ms\n", unreliable,
                ca.rtt() * 1000.f);
}

// v0.62.1 a frame's snapshots together are larger than one packet: a flush writes packets
// until nothing is left (before, the second snapshot was dropped every time).
TEST(a_flush_sends_every_snapshot_of_the_frame) {
    Hub hub;
    net::Address a, b;
    a.ip = 1;
    a.port = 1;
    b.ip = 2;
    b.port = 2;
    MemSocket sa(&hub, a.ip, a.port), sb(&hub, b.ip, b.port);
    net::Connection ca, cb;
    ca.reset(b, 0x1234, 0);
    cb.reset(a, 0x1234, 0);
    int got_big = 0, got_rel = 0;
    for (int frame = 0; frame < 30; ++frame) {
        hub.step(1.0 / 60);
        uint8_t big[960];
        memset(big, frame, sizeof big);
        CHECK(ca.send_unreliable(33, big, sizeof big));  // the infected
        CHECK(ca.send_unreliable(32, big, 370));          // the survivors
        uint8_t r[600] = {};
        CHECK(ca.send_reliable(35, r, sizeof r));        // the map's inputs
        uint8_t p[net::kMaxPacket];
        int packets = 0;
        for (int k = 0; k < 16; ++k) {
            const size_t n = ca.write_packet(p, sizeof p, hub.now);
            sa.send(b, p, n);
            ++packets;
            if (!ca.has_output(hub.now)) break;
        }
        ca.drop_unsent();
        CHECK(packets >= 2);
        hub.step(0.0);
        net::Address from;
        int len;
        while ((len = sb.recv(&from, p, sizeof p)) >= 0) {
            net::Reader rd(p, static_cast<size_t>(len));
            net::Kind kind;
            CHECK(net::read_kind(rd, &kind));
            CHECK(cb.read_packet(rd, hub.now, [&](const net::Message& m) {
                if (m.type == 33 || m.type == 32) ++got_big;
                else ++got_rel;
            }));
        }
        const size_t n = cb.write_packet(p, sizeof p, hub.now);  // the acks
        sb.send(a, p, n);
        while ((len = sa.recv(&from, p, sizeof p)) >= 0) {
            net::Reader rd(p, static_cast<size_t>(len));
            net::Kind kind;
            CHECK(net::read_kind(rd, &kind));
            CHECK(ca.read_packet(rd, hub.now, [](const net::Message&) {}));
        }
    }
    hub.step(1.0);  // what is still on the way
    {
        uint8_t p[net::kMaxPacket];
        net::Address from;
        int len;
        while ((len = sb.recv(&from, p, sizeof p)) >= 0) {
            net::Reader rd(p, static_cast<size_t>(len));
            net::Kind kind;
            CHECK(net::read_kind(rd, &kind));
            CHECK(cb.read_packet(rd, hub.now, [&](const net::Message& m) {
                if (m.type == 33 || m.type == 32) ++got_big;
                else ++got_rel;
            }));
        }
    }
    CHECK_EQ(got_big, 60);
    CHECK_EQ(got_rel, 30);
}

// v1.0.6 a game that is already on: whoever comes is turned away, or let in and given a survivor; the others keep theirs.
TEST(somebody_comes_into_a_running_game) {
    Hub hub;
    MemSocket hs(&hub, kHostIp, net::kDefaultPort), as(&hub, 0xC0A80010u, 50000), bs(&hub, 0xC0A80011u, 50000), cs(&hub, 0xC0A80012u, 50000), ds(&hub, 0xC0A80013u, 50000);
    net::Host host;
    CHECK(host.start(&hs, host_config(), 0));
    net::Client a, b, c, d;
    CHECK(a.connect(&as, host_addr(), client_config("Rochelle", 1), 0));
    auto all = [&](double now) {
        host.update(now);
        a.update(now);
        b.update(now);
        c.update(now);
        d.update(now);
    };
    run(hub, 1.0, all);
    net::Host::Event e;
    while (host.poll_event(&e)) {
    }
    host.lobby().players[0].character = 0;
    host.lobby().players[a.slot()].character = 1;
    net::Start st;
    strcpy(st.mode, "coop");
    strcpy(st.map, "c1m1_hotel");
    st.difficulty = 2;
    host.start_game(st);
    run(hub, 1.0, all);
    net::Start got;
    CHECK(a.take_start(&got));
    // Not allowed: turned away, and nobody notices.
    CHECK(b.connect(&bs, host_addr(), client_config("Ellis", 2), hub.now));
    run(hub, 1.0, all);
    CHECK(b.state() == net::Client::State::Rejected && b.reject_reason() == net::RejectReason::InGame);
    CHECK(!host.poll_event(&e) && host.lobby().count() == 2);
    // Allowed: it asks for the one Rochelle plays (client_config's wish), so the lobby says "any"; the game gives Coach.
    host.let_in(true);
    CHECK(b.connect(&bs, host_addr(), client_config("Ellis", 3), hub.now));
    run(hub, 1.0, all);
    CHECK(b.state() == net::Client::State::Connected);
    CHECK(host.poll_event(&e) && e.type == net::Host::Event::Joined && e.slot == b.slot());
    CHECK(!host.poll_event(&e));  // what it says about itself afterwards changes nothing
    CHECK_EQ(static_cast<int>(host.lobby().players[b.slot()].character), net::kCharacterCount - 1);
    CHECK(!b.take_start(&got));  // it waits to be told
    host.lobby().players[b.slot()].character = 2;
    host.lobby_changed();
    strcpy(st.map, "c1m2_streets");
    host.start_for(b.slot(), st);
    host.start_for(0, st);  // no such guest: nothing happens
    host.start_for(3, st);
    host.start_for(9, st);
    run(hub, 1.0, all);
    CHECK(b.take_start(&got) && !strcmp(got.map, "c1m2_streets") && got.difficulty == 2);
    CHECK_EQ(static_cast<int>(b.lobby().players[b.slot()].character), 2);
    CHECK(b.lobby().state == net::LobbyState::InGame);
    CHECK(!a.take_start(&got));  // the other one is not started again, and knows the newcomer
    CHECK(a.lobby().count() == 3 && !strcmp(a.lobby().players[b.slot()].name, "Ellis") && a.lobby().players[a.slot()].character == 1);
    // The game's messages go both ways, as for everybody.
    const uint8_t word[3] = {7, 8, 9};
    CHECK(host.send_game(b.slot(), net::kGameFirst + 20, word, 3, true) && b.send_game(net::kGameFirst + 5, word, 3, true));
    run(hub, 0.5, all);
    net::GameMessage g;
    CHECK(b.poll_game(&g) && g.type == net::kGameFirst + 20 && g.body.size() == 3);
    CHECK(host.poll_game(&g) && g.slot == b.slot() && g.type == net::kGameFirst + 5);
    // Four are enough; when one leaves there is room again.
    CHECK(c.connect(&cs, host_addr(), client_config("Coach", 4), hub.now));
    run(hub, 1.0, all);
    CHECK(d.connect(&ds, host_addr(), client_config("Fifth", 5), hub.now));
    run(hub, 1.0, all);
    CHECK(c.state() == net::Client::State::Connected && d.state() == net::Client::State::Rejected && d.reject_reason() == net::RejectReason::Full);
    a.disconnect(hub.now);
    run(hub, 1.0, all);
    CHECK_EQ(host.lobby().count(), 3);
    CHECK(d.connect(&ds, host_addr(), client_config("Fifth", 6), hub.now));
    run(hub, 1.0, all);
    CHECK(d.state() == net::Client::State::Connected && host.lobby().count() == 4);
    // From the finale's start nobody comes in, whatever room there is; the others go on, and the lists say why.
    d.disconnect(hub.now);
    host.lobby().state = net::LobbyState::Finale;
    host.lobby_changed();
    run(hub, 1.0, all);
    CHECK(host.info().state == net::LobbyState::Finale && b.lobby().state == net::LobbyState::Finale && host.lobby().count() == 3);
    CHECK(d.connect(&ds, host_addr(), client_config("Fifth", 7), hub.now));
    run(hub, 1.0, all);
    CHECK(d.state() == net::Client::State::Rejected && d.reject_reason() == net::RejectReason::Finale);
    CHECK(b.state() == net::Client::State::Connected);
}

// v1.0.6 a mode for one player: the lobby is full with its leader; one for two, chosen while three are in it, keeps them.
TEST(a_lobby_has_room_for_as_many_as_its_mode) {
    Hub hub;
    MemSocket hs(&hub, kHostIp, net::kDefaultPort), as(&hub, 0xC0A80010u, 50000), bs(&hub, 0xC0A80011u, 50000), cs(&hub, 0xC0A80012u, 50000);
    net::Host host;
    CHECK(host.start(&hs, host_config(), 0));
    net::Client a, b, c;
    auto all = [&](double now) {
        host.update(now);
        a.update(now);
        b.update(now);
        c.update(now);
    };
    host.set_most(1);
    CHECK(host.info().max_players == 1 && host.info().players == 1);
    CHECK(a.connect(&as, host_addr(), client_config("Rochelle", 1), 0));
    run(hub, 1.0, all);
    CHECK(a.state() == net::Client::State::Rejected && a.reject_reason() == net::RejectReason::Full);
    host.set_most(4);
    CHECK(a.connect(&as, host_addr(), client_config("Rochelle", 2), hub.now) && b.connect(&bs, host_addr(), client_config("Ellis", 3), hub.now));
    run(hub, 1.0, all);
    CHECK_EQ(host.lobby().count(), 3);
    host.set_most(2);
    CHECK(host.info().max_players == 3 && host.lobby().count() == 3);
    CHECK(c.connect(&cs, host_addr(), client_config("Coach", 4), hub.now));
    run(hub, 1.0, all);
    CHECK(c.state() == net::Client::State::Rejected && c.reject_reason() == net::RejectReason::Full);
    host.set_most(99);
    CHECK_EQ(static_cast<int>(host.info().max_players), net::kMaxPlayers);
}

// v0.67.0 a program that loads a map cannot update(): it sends a sign of life instead (net::Host::still_here), over a
// network that loses the packet with the start of the game.
TEST(a_long_load_loses_nobody) {
    for (int lost = 0; lost < 2; ++lost) {
        Hub hub;
        MemSocket hs(&hub, kHostIp, net::kDefaultPort), cs(&hub, 0xC0A80030u, 50000);
        net::Host host;
        host.start(&hs, host_config(), 0);
        net::Client c;
        c.connect(&cs, host_addr(), client_config("C", 1), 0);
        run(hub, 1.0, [&](double now) {
            host.update(now);
            c.update(now);
        });
        CHECK(c.state() == net::Client::State::Connected);
        // The host starts the game and loads for 70 s; the first packets with the start are lost.
        net::Start st;
        strcpy(st.mode, "coop");
        strcpy(st.map, "c1m1_hotel");
        host.start_game(st);
        host.set_timeout(net::kGameTimeout);
        hub.loss = lost ? 1.f : 0.f;
        host.update(hub.now);
        run(hub, 2.5, [&](double now) {
            if (now > 2.0) host.still_here(now);
            c.update(now);
        });
        hub.loss = 0;
        net::Start got;
        run(hub, 2.0, [&](double now) {
            host.still_here(now);
            c.update(now);
        });
        CHECK(c.state() == net::Client::State::Connected);
        CHECK(c.take_start(&got) && !strcmp(got.map, "c1m1_hotel"));
        c.set_timeout(net::kGameTimeout);
        // Now both load, the guest far longer than anybody waits for one that is silent.
        const uint32_t before = hub.sent;
        run(hub, 65.0, [&](double now) {
            host.still_here(now);
            c.still_here(now);
        });
        CHECK(hub.sent - before >= 125 && hub.sent - before <= 135);  // one a second each
        run(hub, net::kGameTimeout + 20, [&](double now) {
            host.update(now);
            c.still_here(now);
        });
        CHECK_EQ(host.lobby().count(), 2);
        run(hub, 1.0, [&](double now) {
            host.update(now);
            c.update(now);
        });
        CHECK(c.state() == net::Client::State::Connected && host.connected(1));
        // Without it the host lets it go.
        run(hub, net::kGameTimeout + 1, [&](double now) { host.update(now); });
        CHECK_EQ(host.lobby().count(), 1);
    }
}

TEST(silence_and_quitting_end_connections) {
    Hub hub;
    MemSocket hs(&hub, kHostIp, net::kDefaultPort), cs(&hub, 0xC0A80030u, 50000), ds(&hub, 0xC0A80031u, 50000);
    net::Host host;
    host.start(&hs, host_config(), 0);
    net::Client c, d;
    c.connect(&cs, host_addr(), client_config("C", 1), 0);
    d.connect(&ds, host_addr(), client_config("D", 2), 0);
    run(hub, 1.0, [&](double now) {
        host.update(now);
        c.update(now);
        d.update(now);
    });
    CHECK(c.state() == net::Client::State::Connected && d.state() == net::Client::State::Connected);
    net::Host::Event e;
    while (host.poll_event(&e)) {
    }
    // C goes quiet: after the timeout the host lets it go.
    run(hub, net::kTimeout + 1, [&](double now) {
        host.update(now);
        d.update(now);
    });
    bool left = false;
    while (host.poll_event(&e)) left |= e.type == net::Host::Event::Left && e.reason == net::DisconnectReason::TimedOut;
    CHECK(left && host.lobby().count() == 2);
    // D leaves: the host hears it at once.
    d.disconnect(hub.now);
    run(hub, 0.2, [&](double now) { host.update(now); });
    CHECK_EQ(host.lobby().count(), 1);
    // A new client joins, then the host quits: the client is told.
    net::Client f;
    MemSocket fs(&hub, 0xC0A80032u, 50000);
    f.connect(&fs, host_addr(), client_config("F", 3), hub.now);
    run(hub, 1.0, [&](double now) {
        host.update(now);
        f.update(now);
    });
    CHECK(f.state() == net::Client::State::Connected);
    host.stop(hub.now);
    run(hub, 0.2, [&](double now) { f.update(now); });
    CHECK(f.state() == net::Client::State::Disconnected && f.disconnect_reason() == net::DisconnectReason::HostQuit);
    // A client with no host gives up.
    net::Client g;
    MemSocket gs(&hub, 0xC0A80033u, 50000);
    g.connect(&gs, host_addr(), client_config("G", 4), hub.now);
    run(hub, net::kConnectGiveUp + 1, [&](double now) { g.update(now); });
    CHECK(g.state() == net::Client::State::Failed);
}

TEST(the_browser_finds_games_on_the_link) {
    Hub hub;
    MemSocket h1(&hub, 0xC0A80001u, net::kDefaultPort), h2(&hub, 0xC0A80002u, net::kDefaultPort), bs(&hub, 0xC0A80009u, 50001);
    net::Host a, b;
    net::HostConfig ca = host_config(), cb = host_config();
    strcpy(cb.name, "Second");
    a.start(&h1, ca, 0);
    b.start(&h2, cb, 0);
    strcpy(b.lobby().map, "c5m1_waterfront");
    net::Browser br;
    br.start(&bs, net::kDefaultPort, 0);
    run(hub, 1.5, [&](double now) {
        a.update(now);
        b.update(now);
        br.update(now);
    });
    CHECK_EQ(br.games().size(), static_cast<size_t>(2));
    bool second = false;
    for (const auto& g : br.games()) second |= !strcmp(g.info.host_name, "Second") && !strcmp(g.info.map, "c5m1_waterfront");
    CHECK(second);
    // A host that goes away drops off the list.
    b.stop(hub.now);
    run(hub, 6.0, [&](double now) {
        a.update(now);
        br.update(now);
    });
    CHECK_EQ(br.games().size(), static_cast<size_t>(1));
}

// v1.0.0 a private game is on nobody's list. Who has its address gets in, and the leader's changes reach them.
TEST(a_private_lobby_is_joined_by_its_address_only) {
    Hub hub;
    MemSocket hs(&hub, 0xC0A80001u, net::kDefaultPort), cs(&hub, 0xC0A80002u, 50000), bs(&hub, 0xC0A80009u, 50001);
    net::Host h;
    h.start(&hs, host_config(), 0);
    net::Browser br;
    br.start(&bs, net::kDefaultPort, 0);
    net::Client c;
    auto all = [&](double now) {
        h.update(now);
        br.update(now);
        if (c.state() != net::Client::State::Idle) c.update(now);
    };
    run(hub, 1.5, all);
    CHECK_EQ(br.games().size(), static_cast<size_t>(1));
    h.lobby().listed = false;
    h.lobby_changed();
    run(hub, 6.0, all);
    CHECK_EQ(br.games().size(), static_cast<size_t>(0));
    CHECK(c.connect(&cs, hs.local(), client_config("Friend", 7), hub.now));
    run(hub, 2.0, all);
    CHECK(c.state() == net::Client::State::Connected && !c.lobby().listed);
    CHECK_EQ(br.games().size(), static_cast<size_t>(0));
    strcpy(h.lobby().map, "c5m1_waterfront");
    h.lobby().difficulty = 3;
    h.lobby_changed();
    run(hub, 1.0, all);
    CHECK(!strcmp(c.lobby().map, "c5m1_waterfront") && c.lobby().difficulty == 3);
    h.lobby().listed = true;
    h.lobby_changed();
    run(hub, 2.0, all);
    CHECK_EQ(br.games().size(), static_cast<size_t>(1));
    CHECK(c.lobby().listed && c.state() == net::Client::State::Connected);
}

// v0.59.2: a browser lists only games made on the network it looks on (a LAN game answering a
// Wi-Fi search is left out).
TEST(the_browser_keeps_to_its_network) {
    Hub hub;
    MemSocket h1(&hub, 0xC0A80001u, net::kDefaultPort), h2(&hub, 0xC0A80002u, net::kDefaultPort), bs(&hub, 0xC0A80009u, 50001);
    net::Host lan, pub;
    net::HostConfig cl = host_config(), cp = host_config();
    cl.network = 0;
    cp.network = 1;
    strcpy(cp.name, "Public");
    lan.start(&h1, cl, 0);
    pub.start(&h2, cp, 0);
    net::Browser br;
    br.start(&bs, net::kDefaultPort, 0, 1);
    run(hub, 1.5, [&](double now) {
        lan.update(now);
        pub.update(now);
        br.update(now);
    });
    CHECK_EQ(br.games().size(), static_cast<size_t>(1));
    CHECK(!br.games().empty() && !strcmp(br.games()[0].info.host_name, "Public"));
}

// Random packets, and valid packets with random damage, into the host and a client: nothing
// crashes (AddressSanitizer and UBSan watch), the lobby stays valid, and connected players
// stay connected unless their own packets were broken.
// v1.0.6 a voice reaches everybody who understands voices, under the speaker's own place, and nobody else.
TEST(voices_go_to_those_who_hear_them) {
    Hub hub;
    hub.jitter = 0.01;
    MemSocket hs(&hub, kHostIp, net::kDefaultPort), s1(&hub, 0xC0A80011u, 50000), s2(&hub, 0xC0A80012u, 50000), s3(&hub, 0xC0A80013u, 50000);
    net::Host host;
    host.start(&hs, host_config(), 0);
    net::Client a, b, old;
    a.connect(&s1, host_addr(), client_config("A", 1), 0);
    b.connect(&s2, host_addr(), client_config("B", 2), 0);
    net::ClientConfig oc = client_config("Old", 3);
    oc.voices = false;  // as a version before 1.0.6
    old.connect(&s3, host_addr(), oc, 0);
    voice::Packet p;
    p.what = voice::Packet::Speech;
    p.count = 2;
    memset(p.blocks, 0, sizeof p.blocks);
    a.send_voice(p);  // not joined yet: goes nowhere
    auto all = [&](double now) { host.update(now), a.update(now), b.update(now), old.update(now); };
    run(hub, 1.0, all);
    CHECK(a.heard() && b.heard() && !old.heard());
    CHECK(host.hears(a.slot()) && host.hears(b.slot()) && !host.hears(old.slot()));
    p.speaker = 3;  // it can say what it likes
    p.first = 700;
    p.blocks[1][5] = 77;
    a.send_voice(p);
    old.send_voice(p);  // its host has not said that it hears it
    run(hub, 0.2, all);
    voice::Packet q;
    CHECK(host.poll_voice(&q) && q.speaker == a.slot() && q.first == 700 && q.count == 2 && q.blocks[1][5] == 77);
    CHECK(!host.poll_voice(&q));
    CHECK(b.poll_voice(&q) && q.speaker == a.slot() && q.first == 700 && q.blocks[1][5] == 77);
    CHECK(!a.poll_voice(&q) && !old.poll_voice(&q));
    p.first = 9;
    host.send_voice(p);
    run(hub, 0.2, all);
    CHECK(a.poll_voice(&q) && q.speaker == 0 && q.first == 9);
    CHECK(b.poll_voice(&q) && q.speaker == 0);
    CHECK(!old.poll_voice(&q));
    net::GameMessage g;
    CHECK(!host.poll_game(&g) && !a.poll_game(&g) && !b.poll_game(&g) && !old.poll_game(&g));  // the game sees none of it
    // Later it wants to hear them after all.
    old.want_voices();
    run(hub, 0.2, all);
    host.send_voice(p);
    run(hub, 0.2, all);
    CHECK(old.heard() && old.poll_voice(&q) && q.speaker == 0);
    while (a.poll_voice(&q) || b.poll_voice(&q)) {}
    // A second of speech over a bad network, all three at once and the host: what is not lost is heard.
    hub.loss = 0.05f;
    int got[4] = {};
    double next = hub.now;
    run(hub, 1.0, [&](double now) {
        all(now);
        for (; next <= now; next += 0.032) {
            p.first = static_cast<uint16_t>(p.first + 2);
            host.send_voice(p), a.send_voice(p), b.send_voice(p), old.send_voice(p);
        }
        while (host.poll_voice(&q)) got[0] += q.count;
        while (a.poll_voice(&q)) got[1] += q.count;
        while (b.poll_voice(&q)) got[2] += q.count;
        while (old.poll_voice(&q)) got[3] += q.count;
    });
    std::printf("  a second of four voices, 5%% lost: %d %d %d %d blocks of 186 heard\n", got[0], got[1], got[2], got[3]);
    for (int g4 : got) CHECK(g4 > 150 && g4 <= 192);
    // Far too much at once: passed over, and nobody loses the connection.
    hub.loss = 0;
    const uint32_t before = host.rate_limited();
    run(hub, 1.0, [&](double now) {
        all(now);
        p.count = 4;
        for (int i = 0; i < 20; ++i) a.send_voice(p);
        while (host.poll_voice(&q) || b.poll_voice(&q)) {}
    });
    CHECK(host.rate_limited() > before + 20);
    CHECK(a.state() == net::Client::State::Connected && b.state() == net::Client::State::Connected);
}

TEST(fuzzed_packets_are_dropped_safely) {
    Hub hub;
    MemSocket hs(&hub, kHostIp, net::kDefaultPort), cs(&hub, 0xC0A80040u, 50000);
    net::Host host;
    host.start(&hs, host_config(), 0);
    net::Client c;
    c.connect(&cs, host_addr(), client_config("Fuzz", 11), 0);
    // Real traffic to damage: capture what each side sends.
    std::vector<std::vector<uint8_t>> to_host, to_client;
    run(hub, 1.0, [&](double now) {
        for (const auto& f : hub.flight) (f.to == host_addr() ? to_host : to_client).push_back(f.data);
        host.update(now);
        c.update(now);
        voice::Packet v;  // v1.0.6
        v.what = voice::Packet::Speech;
        v.count = 1;
        memset(v.blocks, 0x5a, sizeof v.blocks);
        c.send_voice(v);
        host.send_voice(v);
    });
    CHECK(c.state() == net::Client::State::Connected);
    Rng rng{2024};
    // Extra samples of every out-of-band kind.
    uint8_t p[net::kMaxPacket];
    {
        net::Info info;
        to_client.push_back(std::vector<uint8_t>(p, p + net::write_oob(p, sizeof p, info)));
        to_host.push_back(std::vector<uint8_t>(p, p + net::write_oob(p, sizeof p, net::Query())));
        net::Accept ac;
        ac.max_players = 4;
        ac.slot = 1;
        to_client.push_back(std::vector<uint8_t>(p, p + net::write_oob(p, sizeof p, ac)));
    }
    to_host.push_back(std::vector<uint8_t>(p, p + net::write_oob(p, sizeof p, net::Knock())));  // v0.67.0
    const int kRounds = 200000;
    for (int i = 0; i < kRounds; ++i) {
        std::vector<uint8_t> pkt;
        const bool host_side = rng.next() & 1;
        auto& pool = host_side ? to_host : to_client;
        const uint32_t how = rng.next() % 4;
        if (how == 0 || pool.empty()) {
            pkt.resize(rng.next() % (net::kMaxPacket + 8));
            for (uint8_t& b : pkt) b = static_cast<uint8_t>(rng.next());
            if (pkt.size() >= 5 && (rng.next() & 1)) {  // ours, so it gets past the magic
                pkt[0] = 'L';
                pkt[1] = '4';
                pkt[2] = 'N';
                pkt[3] = 'V';
                pkt[4] = static_cast<uint8_t>(1 + (rng.next() & 1));
            }
        } else {
            pkt = pool[rng.next() % pool.size()];
            const int flips = 1 + static_cast<int>(rng.next() % 4);
            for (int k = 0; k < flips && !pkt.empty(); ++k) {
                const uint32_t op = rng.next() % 3;
                const size_t at = rng.next() % pkt.size();
                if (op == 0) pkt[at] = static_cast<uint8_t>(rng.next());
                else if (op == 1) pkt.resize(at);
                else pkt.insert(pkt.begin() + static_cast<long>(at), static_cast<uint8_t>(rng.next()));
            }
        }
        if (host_side) hs.inbox.push_back({rng.next() & 3 ? cs.local() : [&] {
            net::Address a;
            a.ip = rng.next() | 1;
            a.port = 9;
            return a;
        }(), pkt});
        else cs.inbox.push_back({host_addr(), pkt});
        if (i % 64 == 0) {
            hub.step(1.0 / 60);
            host.update(hub.now);
            c.update(hub.now);
            CHECK(host.lobby().count() >= 1 && host.lobby().count() <= net::kMaxPlayers);
        }
    }
    std::printf("  %d fuzzed packets: host dropped %u, rate-limited %u; client %s\n", kRounds, host.dropped(),
                host.rate_limited(), c.state() == net::Client::State::Connected ? "still connected" : "disconnected");
}

TEST_MAIN()

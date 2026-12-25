// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.67.0 online games: the DHT's client (net/dht.h), and hosts and seekers meeting through it (net/online.h), in a
// small internet of our own: computers that hold the table (some gone, slow or lying), home routers of every kind,
// packets that take their time, get lost or overtake each other. Nothing leaves this process.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../../source/net/bencode.h"
#include "../../source/net/dht.h"
#include "../../source/net/online.h"
#include "../../source/net/session.h"
#include "test.h"

namespace {

struct Rng {
    uint64_t s;
    uint32_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return static_cast<uint32_t>((z ^ (z >> 31)) >> 16);
    }
    float unit() { return static_cast<float>(next() % 1000000u) / 1000000.f; }
    uint32_t below(uint32_t n) { return next() % n; }
};

net::Address at(uint32_t ip, uint16_t port) {
    net::Address a;
    a.ip = ip;
    a.port = port;
    return a;
}

std::string bytes(const uint8_t* p, size_t n) { return std::string(reinterpret_cast<const char*>(p), n); }
std::string bstr(const std::string& s) { return std::to_string(s.size()) + ":" + s; }
std::string compact(const net::Address& a) {
    const char b[6] = {static_cast<char>(a.ip >> 24), static_cast<char>(a.ip >> 16), static_cast<char>(a.ip >> 8), static_cast<char>(a.ip),
                       static_cast<char>(a.port >> 8), static_cast<char>(a.port)};
    return std::string(b, 6);
}

// Whoever receives at an address.
struct Machine {
    virtual ~Machine() {}
    virtual void take(const net::Address& from, const net::Address& to, const std::string& data) = 0;
};

struct Internet {
    struct Flying {
        net::Address from, to;
        std::string data;
        double at;
    };
    std::vector<Flying> flight;
    std::map<uint32_t, Machine*> who;  // by address on the internet
    double now = 0;
    float loss = 0;
    double least = 0.02, most = 0.12;
    Rng rng{99};
    uint64_t packets = 0;
    std::map<uint32_t, int> to;  // packets by receiver

    void put(const net::Address& from, const net::Address& dst, const std::string& data, double later = 0) {
        ++packets;
        ++to[dst.ip];
        if (rng.unit() < loss) return;
        flight.push_back({from, dst, data, now + later + least + (most - least) * rng.unit()});
    }
    void step(double dt) {
        now += dt;
        std::vector<Flying> due;
        for (size_t i = 0; i < flight.size();) {
            if (flight[i].at > now) {
                ++i;
                continue;
            }
            due.push_back(std::move(flight[i]));
            flight[i] = std::move(flight.back());
            flight.pop_back();
        }
        for (Flying& f : due) {
            auto w = who.find(f.to.ip);
            if (w != who.end()) w->second->take(f.from, f.to, f.data);
        }
    }
};

// A computer that holds a part of the table, as BEP 5 lays it down.
struct TableNode : Machine {
    enum Kind { Good, Silent, Liar, Strict, Guide };  // Guide: well known, names others, holds nothing
    Internet* net = nullptr;
    std::vector<TableNode*>* all = nullptr;
    net::DhtId id;
    net::Address me;
    Kind kind = Good;
    double wait = 0;  // a slow one
    uint64_t secret = 0;
    std::vector<int> knows;
    std::map<std::string, std::vector<std::pair<net::Address, double>>> noted;
    int asked = 0, bad = 0, refused = 0;

    std::string token(uint32_t ip) const {
        const uint64_t key[2] = {secret, 7};
        const uint8_t b[4] = {static_cast<uint8_t>(ip >> 24), static_cast<uint8_t>(ip >> 16), static_cast<uint8_t>(ip >> 8), static_cast<uint8_t>(ip)};
        const uint64_t h = net::siphash24(key, b, 4);
        return std::string(reinterpret_cast<const char*>(&h), 8);
    }
    static bool nearer(const std::string& key, const net::DhtId& a, const net::DhtId& b) {
        for (int k = 0; k < 20; ++k) {
            const uint8_t x = a.b[k] ^ static_cast<uint8_t>(key[static_cast<size_t>(k)]), y = b.b[k] ^ static_cast<uint8_t>(key[static_cast<size_t>(k)]);
            if (x != y) return x < y;
        }
        return false;
    }
    void take(const net::Address& from, const net::Address& to, const std::string& data) override {
        if (kind == Silent || !(to == me)) return;
        ++asked;
        const uint8_t* p = reinterpret_cast<const uint8_t*>(data.data());
        const uint8_t* e = p + data.size();
        net::ben::Item top, a, v, t, q;
        if (!net::ben::read(p, e, &top) || p != e || !net::ben::find(top, "t", &t) || !net::ben::find(top, "y", &v) || !v.is("q") || !net::ben::find(top, "q", &q) ||
            !net::ben::find(top, "a", &a) || !net::ben::find(a, "id", &v) || v.n != 20) {
            ++bad;
            return;
        }
        net::DhtId his;
        memcpy(his.b, v.p, 20);
        if (!net::ben::find(top, "ro", &v) || v.i != 1) ++bad;  // ours always say that they only read
        const std::string tail = "2:ip" + bstr(compact(from)) + "1:t" + bstr(bytes(t.p, t.n));
        const std::string head = "1:rd2:id" + bstr(bytes(id.b, 20));
        if (kind == Strict) {  // [BEP 42] refuses ids that don't go with the address
            net::DhtId should = his;
            net::dht_id_for(from.ip, his.b[19], &should);
            if (memcmp(should.b, his.b, 2) != 0 || (should.b[2] & 0xF8) != (his.b[2] & 0xF8)) {
                ++refused;
                answer(from, "d1:eli508e15:invalid node ide" + tail + "1:y1:ee");
                return;
            }
        }
        const bool names = q.is("find_node");
        if (names != (kind == Guide) || !net::ben::find(a, names ? "target" : "info_hash", &v) || v.n != 20) {
            ++bad;
            return;
        }
        const std::string key = bytes(v.p, 20);
        if (kind == Liar) {
            // Addresses in home networks, of well-known services, of itself; ids next to the key; wrong lengths.
            std::string nodes;
            for (int k = 0; k < 8; ++k) {
                std::string n = key;
                n[19] = static_cast<char>(n[19] ^ (k + 1));
                nodes += n + compact(k % 4 == 0 ? at(0xC0A80001u, 6881) : k % 4 == 1 ? at(0x08080808u, 53) : k % 4 == 2 ? me : at(0x7F000001u, 6881));
            }
            answer(from, "d" + head + "5:nodes" + bstr(nodes + "xx") + "5:token4:liar6:valuesl" + bstr(compact(at(0xC0A80005u, 27015))) + bstr(compact(at(0x01010101u, 53))) + "3:abc" +
                             "18:123456789012345678ee" + tail + "1:y1:re");
            return;
        }
        if (q.is("get_peers") || names) {
            std::vector<int> best = knows;
            std::sort(best.begin(), best.end(), [&](int x, int y) { return nearer(key, (*all)[static_cast<size_t>(x)]->id, (*all)[static_cast<size_t>(y)]->id); });
            std::string nodes;
            for (size_t k = 0; k < best.size() && k < 8; ++k) {
                const TableNode* n = (*all)[static_cast<size_t>(best[k])];
                nodes += bytes(n->id.b, 20) + compact(n->me);
            }
            if (names) {
                answer(from, "d" + head + "5:nodes" + bstr(nodes) + "e" + tail + "1:y1:re");
                return;
            }
            std::string values;
            auto& l = noted[key];
            for (const auto& x : l)
                if (x.second > net->now) values += bstr(compact(x.first));
            answer(from, "d" + head + "5:nodes" + bstr(nodes) + "5:token" + bstr(token(from.ip)) + (values.empty() ? "" : "6:valuesl" + values + "e") + "e" + tail + "1:y1:re");
        } else if (q.is("announce_peer")) {
            net::ben::Item port, implied;
            if (!net::ben::find(a, "token", &v) || bytes(v.p, v.n) != token(from.ip) || !net::ben::find(a, "port", &port)) {
                ++bad;
                answer(from, "d1:eli203e9:bad tokene" + tail + "1:y1:ee");
                return;
            }
            const bool here = net::ben::find(a, "implied_port", &implied) && implied.i == 1;
            const net::Address who = at(from.ip, here ? from.port : static_cast<uint16_t>(port.i));
            auto& l = noted[key];
            for (auto& x : l)
                if (x.first == who) {
                    x.second = net->now + 1800;
                    answer(from, "d" + head + "e" + tail + "1:y1:re");
                    return;
                }
            l.push_back({who, net->now + 1800});
            answer(from, "d" + head + "e" + tail + "1:y1:re");
        } else {
            ++bad;
        }
    }
    void answer(const net::Address& to, const std::string& s) { net->put(me, to, s, wait); }
};

// A home router: the inside has one Vita.
struct Router : Machine {
    enum Filter { Open, ByAddress, ByPort };
    Internet* net = nullptr;
    uint32_t ip = 0;
    bool varies = false;  // another port to everybody ("symmetric")
    Filter filter = ByPort;
    uint16_t next_port = 40000;
    struct Way {
        uint16_t in, out;
        net::Address to;  // only if it varies
        double used;
        std::vector<std::pair<net::Address, double>> sent;  // where to, when
    };
    std::vector<Way> ways;
    std::map<uint16_t, std::deque<std::pair<net::Address, std::string>>*> inside;  // by the inner port
    int kept_out = 0;

    void out(uint16_t port, const net::Address& to, const std::string& data) {
        Way* w = nullptr;
        for (Way& k : ways)
            if (k.in == port && net->now - k.used < 60 && (!varies || k.to == to)) w = &k;
        if (!w) {
            ways.push_back({port, next_port, to, net->now, {}});
            next_port = static_cast<uint16_t>(next_port + 7);
            w = &ways.back();
        }
        w->used = net->now;
        bool had = false;
        for (auto& s : w->sent)
            if (s.first == to) s.second = net->now, had = true;
        if (!had) w->sent.push_back({to, net->now});
        net->put(at(ip, w->out), to, data);
    }
    void take(const net::Address& from, const net::Address& to, const std::string& data) override {
        for (Way& k : ways) {
            if (k.out != to.port || net->now - k.used >= 60) continue;
            bool may = filter == Open && !varies;
            for (auto& s : k.sent)
                if (net->now - s.second < 60 && s.first.ip == from.ip && (filter != ByPort || s.first.port == from.port)) may = true;
            if (!may) {
                ++kept_out;
                return;
            }
            auto i = inside.find(k.in);
            if (i != inside.end()) i->second->push_back({from, data});
            return;
        }
        ++kept_out;
    }
};

// The Vita's socket behind that router.
struct HomeSocket : net::Socket {
    Router* r;
    uint16_t port;
    std::deque<std::pair<net::Address, std::string>> inbox;
    uint64_t sent = 0, sent_bytes = 0;
    HomeSocket(Router* router, uint16_t p) : r(router), port(p) { r->inside[p] = &inbox; }
    ~HomeSocket() override { r->inside.erase(port); }
    bool send(const net::Address& to, const uint8_t* data, size_t n) override {
        ++sent;
        sent_bytes += n;
        r->out(port, to, bytes(data, n));
        return true;
    }
    int recv(net::Address* from, uint8_t* buf, size_t cap) override {
        while (!inbox.empty()) {
            const auto p = inbox.front();
            inbox.pop_front();
            if (p.second.size() > cap) continue;
            *from = p.first;
            memcpy(buf, p.second.data(), p.second.size());
            return static_cast<int>(p.second.size());
        }
        return -1;
    }
    bool broadcast(uint16_t, const uint8_t*, size_t) override { return true; }  // nobody else at home
    net::Address local() const override { return at(0xC0A80002u, port); }
};

// The whole of it.
struct Setup {
    Internet net;
    std::vector<std::unique_ptr<TableNode>> table;
    std::vector<TableNode*> all, guides;
    std::vector<net::Address> begin;  // the guides'

    // `silent`, `liars`, `strict`: of a hundred.
    explicit Setup(int n, int silent = 0, int liars = 0, int strict = 0, uint64_t seed = 5) {
        net.rng.s = seed;
        Rng& g = net.rng;
        for (int i = 0; i < n; ++i) {
            auto t = std::make_unique<TableNode>();
            t->net = &net;
            t->all = &all;
            t->me = at(0x2D000001u + static_cast<uint32_t>(i) * 0x101u, static_cast<uint16_t>(6881 + g.below(20000)));
            for (uint8_t& b : t->id.b) b = static_cast<uint8_t>(g.next());
            t->secret = g.next();
            const int r = static_cast<int>(g.below(100));
            t->kind = r < silent ? TableNode::Silent : r < silent + liars ? TableNode::Liar : r < silent + liars + strict ? TableNode::Strict : TableNode::Good;
            if (g.below(10) == 0) t->wait = 1.0;
            all.push_back(t.get());
            net.who[t->me.ip] = t.get();
            table.push_back(std::move(t));
        }
        // Each knows some others at random and those closest to itself.
        for (int i = 0; i < n; ++i) {
            std::vector<int> o;
            for (int k = 0; k < n; ++k)
                if (k != i) o.push_back(k);
            const std::string me = bytes(all[static_cast<size_t>(i)]->id.b, 20);
            std::sort(o.begin(), o.end(), [&](int x, int y) { return TableNode::nearer(me, all[static_cast<size_t>(x)]->id, all[static_cast<size_t>(y)]->id); });
            auto& l = all[static_cast<size_t>(i)]->knows;
            for (int k = 0; k < 12 && k < static_cast<int>(o.size()); ++k) l.push_back(o[static_cast<size_t>(k)]);
            for (int k = 0; k < 24; ++k) l.push_back(static_cast<int>(g.below(static_cast<uint32_t>(n))));
        }
        for (int i = 0; i < 2 && silent < 100; ++i) {
            auto t = std::make_unique<TableNode>();
            t->net = &net;
            t->all = &all;
            t->me = at(0x2E000001u + static_cast<uint32_t>(i) * 0x101u, 6881);
            t->kind = TableNode::Guide;
            for (uint8_t& b : t->id.b) b = static_cast<uint8_t>(g.next());
            for (int k = 0; k < 60; ++k) t->knows.push_back(static_cast<int>(g.below(static_cast<uint32_t>(n))));
            guides.push_back(t.get());
            begin.push_back(t->me);
            net.who[t->me.ip] = t.get();
            table.push_back(std::move(t));
        }
    }
    void router(Router* r, uint32_t ip, bool varies, Router::Filter f) {
        r->net = &net;
        r->ip = ip;
        r->varies = varies;
        r->filter = f;
        net.who[ip] = r;
    }
};

constexpr uint32_t kBuild = 6700;

net::HostConfig host_config(const char* name, uint32_t lobby) {
    net::HostConfig c;
    c.build = kBuild;
    strcpy(c.name, name);
    c.secret[0] = 11;
    c.secret[1] = 12;
    c.network = 1;
    c.lobby = lobby;
    return c;
}

// One home with a host, one with somebody who looks for a game.
struct Pair {
    Setup& s;
    Router hr, gr;
    HomeSocket hs, gs;
    net::Online honl, gonl;
    net::Host host;
    net::Browser list;
    net::Client client;
    bool joining = false;
    std::vector<net::Address> kept;  // the host knows these from the last time
    Pair(Setup& setup, bool hv, Router::Filter hf, bool gv, Router::Filter gf) : s(setup), hs(&hr, 27015), gs(&gr, 50001) {
        s.router(&hr, 0x50010203u, hv, hf);
        s.router(&gr, 0x5B0A0B0Cu, gv, gf);
        honl.carry(&hs);
        gonl.carry(&gs);
        host.start(&honl, host_config("Zoey", 777), s.net.now);
        strcpy(host.lobby().map, "c8m1_apartment");
        strcpy(host.lobby().mode, "coop");
    }
    void open_host() {
        honl.begin(net::Online::Role::Host, 1234, false, s.net.now);
        for (const net::Address& a : s.begin) honl.guide(a);
        for (const net::Address& a : kept) honl.node(a);
    }
    void open_list() {
        list.start(&gonl, net::kDefaultPort, s.net.now, 1);
        gonl.begin(net::Online::Role::Seeker, 4321, false, s.net.now);
        for (const net::Address& a : s.begin) gonl.guide(a);
    }
    void step() {
        s.net.step(1.0 / 30);
        const double now = s.net.now;
        honl.update(now, nullptr);
        host.update(now);
        gonl.update(now, &list);
        if (joining) client.update(now);
        else list.update(now);
    }
    // Seconds until the game is on the list, or -1.
    double find(double most) {
        const double t0 = s.net.now;
        while (s.net.now - t0 < most) {
            step();
            if (!list.games().empty()) return s.net.now - t0;
        }
        return -1;
    }
    bool join() {
        net::ClientConfig c;
        c.build = kBuild;
        strcpy(c.name, "Louis");
        c.nonce = 99;
        const net::Address to = list.games()[0].addr;
        list.stop();
        gonl.end();
        joining = true;
        client.connect(&gonl, to, c, s.net.now);
        for (int i = 0; i < 90 && client.state() != net::Client::State::Connected; ++i) step();
        return client.state() == net::Client::State::Connected;
    }
};

}  // namespace

TEST(bencoded_messages_are_read_and_bad_ones_refused) {
    auto whole = [](const std::string& s, net::ben::Item* v) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(s.data());
        return net::ben::read(p, p + s.size(), v) && p == reinterpret_cast<const uint8_t*>(s.data()) + s.size();
    };
    net::ben::Item v, r, x;
    // [BEP 5] its own examples.
    const std::string m = "d1:rd2:id20:abcdefghij01234567895:token8:aoeusnth6:valuesl6:axje.u6:idhtnmee1:t2:aa1:y1:re";
    CHECK(whole(m, &v) && v.type == net::ben::Item::Dict);
    CHECK(net::ben::find(v, "y", &x) && x.is("r"));
    CHECK(net::ben::find(v, "r", &r) && net::ben::find(r, "token", &x) && x.is("aoeusnth"));
    CHECK(net::ben::find(r, "values", &x) && x.type == net::ben::Item::List);
    CHECK(!net::ben::find(r, "nodes", &x));
    CHECK(whole("d1:eli201e23:A Generic Error Ocurrede1:t2:aa1:y1:ee", &v) && net::ben::find(v, "e", &x) && x.type == net::ben::Item::List);
    CHECK(whole("i-42e", &v) && v.i == -42);
    CHECK(whole("de", &v) && whole("le", &v) && whole("0:", &v) && v.n == 0);
    for (const char* bad : {"", "i", "ie", "i-e", "i12", "5:abcd", "99999:x", "123456:x", ":", "l", "d", "d1:a", "d1:ae", "di1ei2ee", "x", "l1:a", "lllllllllleeeeeeeeee", "i1234567890123456789e"})
        CHECK(!whole(bad, &v));
    // Cut short anywhere: never a value.
    for (size_t n = 0; n < m.size(); ++n) CHECK(!whole(m.substr(0, n), &v));
    uint8_t buf[16];
    net::ben::Out o(buf, sizeof buf);
    o.str("hello world");
    CHECK(o.ok() && o.size() == 14 && !memcmp(buf, "11:hello world", 14));
    o.str("x");
    CHECK(!o.ok() && o.size() == 0);
}

TEST(a_node_id_goes_with_its_address) {
    // [BEP 42] its example table: the first 21 bits and the last byte.
    const struct {
        uint32_t ip;
        uint8_t rand;
        uint32_t first;
    } k[] = {{0x7C1F4B15u, 1, 0x5fbfbfu}, {0x154B1F7Cu, 86, 0x5a3ce9u}, {0x411733AAu, 22, 0xa5d432u}, {0x547C490Eu, 65, 0x1b0321u}, {0x2BD53553u, 90, 0xe56f6cu}};
    for (const auto& e : k) {
        net::DhtId id;
        net::dht_id_for(e.ip, e.rand, &id);
        const uint32_t got = static_cast<uint32_t>(id.b[0]) << 16 | static_cast<uint32_t>(id.b[1]) << 8 | id.b[2];
        CHECK((got & 0xFFFFF8u) == (e.first & 0xFFFFF8u) && id.b[19] == e.rand);
    }
}

TEST(only_addresses_a_stranger_can_have_are_used) {
    for (const char* no : {"10.0.0.1:5000", "192.168.0.5:5000", "172.16.0.1:5000", "172.31.255.1:5000", "127.0.0.1:5000", "169.254.3.4:5000", "100.64.0.1:5000", "224.0.0.1:5000",
                           "255.255.255.255:5000", "240.0.0.1:5000", "192.0.2.1:5000", "198.18.0.1:5000", "203.0.113.9:5000", "8.8.8.8:53", "8.8.8.8:1023"}) {
        net::Address a;
        CHECK(net::parse_address(no, 1, &a) && !net::on_internet(a));
    }
    for (const char* yes : {"8.8.8.8:1024", "172.15.0.1:5000", "172.32.0.1:5000", "100.63.0.1:5000", "100.128.0.1:5000", "192.167.0.1:5000", "223.1.2.3:65535"}) {
        net::Address a;
        CHECK(net::parse_address(yes, 1, &a) && net::on_internet(a));
    }
}

TEST(a_host_and_a_seeker_meet_through_every_kind_of_router_that_allows_it) {
    const Router::Filter f[3] = {Router::Open, Router::ByAddress, Router::ByPort};
    const char* const name[3] = {"open", "by address", "by port"};
    for (int hv = 0; hv < 2; ++hv)
        for (int hf = 0; hf < 3; ++hf)
            for (int gv = 0; gv < 2; ++gv)
                for (int gf = 0; gf < 3; ++gf) {
                    if ((hv && !hf) || (gv && !gf)) continue;  // a router that varies has something to go by
                    Setup s(120, 20, 5, 5, static_cast<uint64_t>(hv * 27 + hf * 9 + gv * 3 + gf + 1));
                    Pair p(s, hv, f[hf], gv, f[gf]);
                    p.open_host();
                    for (int i = 0; i < 30 * 15; ++i) p.step();
                    CHECK(p.honl.state(s.net.now) == net::Online::State::Up);
                    p.open_list();
                    const double took = p.find(40);
                    // One side varies: the other side must let in what comes from another port of a known address.
                    // Both do: neither can tell the other where to write to.
                    const bool can = (!hv && !gv) || (hv && !gv && gf != 2) || (gv && !hv && hf != 2);
                    if (can != (took >= 0)) std::printf("  host %s%s, seeker %s%s: %.1f s\n", hv ? "varies, " : "", name[hf], gv ? "varies, " : "", name[gf], took);
                    if (can) {
                        CHECK(took >= 0);
                        if (took < 0) continue;
                        CHECK(!strcmp(p.list.games()[0].info.host_name, "Zoey") && p.list.games()[0].ping > 0.03f && p.list.games()[0].ping < 0.6f);
                        CHECK(p.join());
                    } else {
                        CHECK(took < 0);
                        CHECK(p.honl.strict() || p.gonl.strict());  // and the player is told why
                    }
                    CHECK(p.honl.strict() == (hv != 0));
                }
}

TEST(finding_a_game_is_quick_and_survives_loss_and_dead_nodes) {
    double worst = 0, sum = 0;
    for (uint64_t seed = 1; seed <= 6; ++seed) {
        Setup s(200, 30, 5, 5, seed * 31);
        s.net.loss = 0.1f;
        Pair p(s, false, Router::ByPort, false, Router::ByPort);
        p.open_host();
        for (int i = 0; i < 30 * 20; ++i) p.step();
        CHECK(p.honl.dht().told(0) >= 5);
        p.open_list();
        const double t = p.find(60);
        CHECK(t >= 0);
        worst = std::max(worst, t);
        sum += t;
        // It stays on the list, and the table's load stays small.
        const uint64_t before = p.gs.sent;
        int gone = 0;
        for (int i = 0; i < 30 * 30; ++i) {
            p.step();
            gone += p.list.games().empty();
        }
        if (gone) std::printf("  seed %d: off the list for %.1f s of 30\n", static_cast<int>(seed), gone / 30.0);
        CHECK(gone == 0);
        CHECK(p.gs.sent - before < 30 * 6);
        CHECK(p.join());
        // The table is left alone from then on; the game goes on through the same openings.
        p.honl.end();
        int bad = 0;
        for (TableNode* n : s.all) bad += n->bad;
        CHECK(bad == 0);
        for (int i = 0; i < 30 * 90; ++i) p.step();
        CHECK(p.client.state() == net::Client::State::Connected && p.host.lobby().count() == 2);
        CHECK(p.honl.state(s.net.now) == net::Online::State::Off);
    }
    std::printf("  on the list after %.1f s on average, %.1f s at most\n", sum / 6, worst);
    CHECK(worst < 30);
}

// The nodes that hold the keys are the ones that a player remembers from the last time. They must be used again: a
// new player finds the closest ones too, and both have to look at the same places.
TEST(a_host_who_returns_is_noted_at_the_same_places) {
    Setup s(300, 0, 0, 0, 99);
    Pair p(s, false, Router::ByPort, false, Router::ByPort);
    p.open_host();
    for (int i = 0; i < 30 * 12; ++i) p.step();
    CHECK(p.honl.dht().told(0) == 8);
    net::Address good[32];
    const int n = p.honl.dht().good(good, 32);
    p.honl.end();
    auto holders = [&] {
        std::vector<TableNode*> out;
        for (TableNode* t : s.all)
            for (const auto& l : t->noted)
                if (!l.second.empty()) out.push_back(t);
        return out;
    };
    const std::vector<TableNode*> first = holders();
    CHECK(first.size() == 8);
    int known = 0;
    for (TableNode* t : first) known += std::count(good, good + n, t->me) > 0;
    CHECK(known == 8);
    // Again, with all of them remembered, without and with the guides (whose table has forgotten everything).
    for (const bool guided : {false, true}) {
        for (TableNode* t : s.all) t->noted.clear();
        const std::vector<net::Address> guides = s.begin;
        p.kept.assign(good, good + n);
        if (!guided) s.begin.clear();
        p.open_host();
        s.begin = guides;
        for (int i = 0; i < 30 * 12; ++i) p.step();
        int same = 0;
        const std::vector<TableNode*> now = holders();
        for (TableNode* t : now) same += std::count(first.begin(), first.end(), t) > 0;
        CHECK(now.size() == 8 && same >= 6);  // one that was slow the first time may take a farther one's place
        p.honl.end();
    }
    p.open_host();
    for (int i = 0; i < 30 * 8; ++i) p.step();
    p.open_list();
    const double t = p.find(30);
    std::printf("  a new player sees the returned host after %.1f s\n", t);
    CHECK(t >= 0 && t < 12);
    int bad = 0;
    for (TableNode* g : s.guides) bad += g->bad + !g->noted.empty();
    CHECK(bad == 0);
}

TEST(a_seeker_who_was_there_first_sees_a_new_lobby) {
    Setup s(120, 20, 5, 5, 77);
    Pair p(s, false, Router::ByPort, false, Router::ByPort);
    p.open_list();
    for (int i = 0; i < 30 * 40; ++i) p.step();
    CHECK(p.list.games().empty() && p.gonl.state(s.net.now) == net::Online::State::Up);
    p.open_host();
    const double t = p.find(60);
    std::printf("  after %.1f s\n", t);
    CHECK(t >= 0 && t < 25);
    // The host goes: the game leaves the list.
    p.host.stop(s.net.now);
    p.honl.end();
    for (int i = 0; i < 30 * 12; ++i) p.step();
    CHECK(p.list.games().empty());
}

TEST(without_a_way_to_the_internet_it_says_so) {
    Setup s(10, 100);  // nobody answers
    Pair p(s, false, Router::ByPort, false, Router::ByPort);
    s.begin.push_back(s.all[0]->me);
    p.open_host();
    p.open_list();
    for (int i = 0; i < 30 * 10; ++i) p.step();
    CHECK(p.honl.state(s.net.now) == net::Online::State::Looking);
    for (int i = 0; i < 30 * 15; ++i) p.step();
    CHECK(p.honl.state(s.net.now) == net::Online::State::Nobody && p.gonl.state(s.net.now) == net::Online::State::Nobody);
    CHECK(p.hs.sent < 60);  // and doesn't flood the line meanwhile
}

TEST(many_seekers_and_requests_stay_within_their_limits) {
    Setup s(150, 10, 10, 0, 3);
    Pair p(s, false, Router::ByPort, false, Router::ByPort);
    p.open_host();
    // The table lists 500 seekers that are not there.
    for (int i = 0; i < 30 * 10; ++i) p.step();
    std::string key;
    for (TableNode* n : s.all)
        for (auto& l : n->noted)
            if (l.second.empty()) key = l.first;  // asked for, nobody noted: the seekers' key
    CHECK(!key.empty());
    for (TableNode* n : s.all)
        for (uint32_t k = 0; k < 90; ++k) n->noted[key].push_back({at(0x60000000u + s.net.rng.below(500) * 0x10101u, 30000), 1e9});
    uint64_t sent = p.hs.sent, size = p.hs.sent_bytes;
    double worst = 0;
    for (int sec = 0; sec < 60; ++sec) {
        const uint64_t a = p.hs.sent;
        for (int i = 0; i < 30; ++i) p.step();
        worst = std::max(worst, static_cast<double>(p.hs.sent - a));
    }
    sent = p.hs.sent - sent;
    size = p.hs.sent_bytes - size;
    std::printf("  %llu packets and %llu bytes in a minute, %.0f packets in the busiest second\n", static_cast<unsigned long long>(sent), static_cast<unsigned long long>(size), worst);
    CHECK(p.honl.people() <= 64);
    CHECK(sent < 60 * 9 && size < 60 * 400 && worst < 40);
}

TEST(answers_nobody_asked_for_change_nothing) {
    Setup s(60);
    Pair p(s, false, Router::Open, false, Router::Open);
    p.open_host();
    for (int i = 0; i < 30 * 5; ++i) p.step();
    // Forged answers: from strangers with any number, from a node we know with the wrong number.
    const int answers = p.honl.dht().answers();
    for (int k = 0; k < 2000; ++k) {
        const std::string t = {static_cast<char>(s.net.rng.next()), static_cast<char>(s.net.rng.next()), static_cast<char>(s.net.rng.next()), static_cast<char>(s.net.rng.next())};
        const std::string m = "d1:rd2:id20:abcdefghij01234567895:token4:evil6:valuesl" + bstr(compact(at(0x61010101u, 4000))) + "ee1:t" + bstr(t) + "1:y1:re";
        p.hs.inbox.push_back({k & 1 ? s.all[static_cast<size_t>(k) % 60]->me : at(0x62000001u + static_cast<uint32_t>(k), 5000), m});
    }
    p.step();
    CHECK(p.honl.dht().answers() - answers < 30);
    CHECK(p.honl.people() == 0);
}

TEST(mangled_packets_never_break_anything) {
    // Real traffic, with every third answer mangled on its way.
    int games = 0;
    for (uint64_t seed = 1; seed <= 3; ++seed) {
        Setup s(80, 0, 10, 0, seed * 7);
        Pair p(s, false, Router::ByPort, false, Router::ByPort);
        p.open_host();
        p.open_list();
        Rng g{seed};
        for (int i = 0; i < 30 * 40; ++i) {
            for (auto& f : s.net.flight) {
                if (f.data.empty() || g.below(3) || (f.to.ip != p.hr.ip && f.to.ip != p.gr.ip) || f.at - s.net.now > 0.034) continue;
                for (uint32_t k = 0, flips = 1 + g.below(3); k < flips && !f.data.empty(); ++k) {
                    const size_t where = g.below(static_cast<uint32_t>(f.data.size()));
                    switch (g.below(4)) {
                        case 0: f.data[where] = static_cast<char>(g.next()); break;
                        case 1: f.data.resize(where); break;
                        case 2: f.data.insert(where, 1, static_cast<char>('0' + g.below(10))); break;
                        default: f.data.insert(where, f.data.substr(0, where)); break;
                    }
                }
            }
            p.step();
        }
        games += !p.list.games().empty();
    }
    std::printf("  %d of 3 found each other all the same\n", games);
    CHECK(games >= 2);
}

TEST_MAIN()

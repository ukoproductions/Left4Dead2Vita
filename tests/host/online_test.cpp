// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.67.0 online games: the DHT's client (net/dht.h), and hosts and seekers meeting through it (net/online.h), in a
// small internet of our own: computers that hold the table (some gone, slow or lying), home routers of every kind,
// packets that take their time, get lost or overtake each other. v1.0.1 and the open message servers (net/meet.h), which
// are written here straight from MQTT 5's specification. v1.0.2 and Quick Match (net/quick.h). Nothing leaves this process.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../../source/net/bencode.h"
#include "../../source/net/dht.h"
#include "../../source/net/online.h"
#include "../../source/net/quick.h"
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

struct Secret {
    uint8_t b[32];
    explicit Secret(uint64_t seed) {
        Rng g{seed};
        for (uint8_t& x : b) x = static_cast<uint8_t>(g.next());
    }
};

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
    // v1.0.6 As those built on Linux may do: what a stranger sends to a port is kept in the table as a session of its own.
    // While it stands, what goes out to that stranger can't have that port and gets another one.
    bool jealous = false;
    struct Early {
        net::Address from;
        uint16_t port;
        double at;
    };
    std::vector<Early> early;
    uint16_t next_port = 40000;
    struct Way {
        uint16_t in, out;
        net::Address to;  // only if it varies, or `own`
        double used;
        std::vector<std::pair<net::Address, double>> sent;  // where to, when
        bool own = false;                                   // to this one alone, because the usual port was not free
    };
    std::vector<Way> ways;
    std::map<uint16_t, std::deque<std::pair<net::Address, std::string>>*> inside;  // by the inner port
    int kept_out = 0;

    // `far`: false if the packet ends on its way.
    void out(uint16_t port, const net::Address& to, const std::string& data, bool far = true) {
        Way* w = nullptr;
        for (Way& k : ways)
            if (k.in == port && net->now - k.used < 60 && !k.own && (!varies || k.to == to)) w = &k;
        for (Way& k : ways)
            if (k.in == port && net->now - k.used < 60 && k.own && k.to == to) w = &k;
        if (w && !w->own && jealous) {
            bool taken = false, before = false;
            for (const Early& e : early) taken |= e.from == to && e.port == w->out && net->now - e.at < 30;
            for (const auto& s : w->sent) before |= s.first == to && net->now - s.second < 60;
            if (taken && !before) {
                ways.push_back({port, next_port, to, net->now, {}, true});
                next_port = static_cast<uint16_t>(next_port + 7);
                w = &ways.back();
            }
        }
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
        if (far) net->put(at(ip, w->out), to, data);
    }
    void take(const net::Address& from, const net::Address& to, const std::string& data) override {
        for (Way& k : ways) {
            if (k.out != to.port || net->now - k.used >= 60) continue;
            bool may = filter == Open && !varies;
            for (auto& s : k.sent)
                if (net->now - s.second < 60 && s.first.ip == from.ip && (filter != ByPort || s.first.port == from.port)) may = true;
            if (!may) {
                ++kept_out;
                bool known = false;
                for (Early& e : early)
                    if (e.from == from && e.port == to.port) e.at = net->now, known = true;
                if (jealous && !known) early.push_back({from, to.port, net->now});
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
    enum Short { Dies, Arrives, Never } shorts = Dies;  // v1.0.6 send_short: as it should; as 1.0.5 sent; not possible
    HomeSocket(Router* router, uint16_t p) : r(router), port(p) { r->inside[p] = &inbox; }
    ~HomeSocket() override { r->inside.erase(port); }
    bool send(const net::Address& to, const uint8_t* data, size_t n) override {
        ++sent;
        sent_bytes += n;
        r->out(port, to, bytes(data, n));
        return true;
    }
    bool send_short(const net::Address& to, const uint8_t* data, size_t n) override {
        if (shorts == Never) return false;
        ++sent;
        sent_bytes += n;
        r->out(port, to, bytes(data, n), shorts == Arrives);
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
        for (int i = 0; i < 2 && n > 0 && silent < 100; ++i) {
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
        honl.begin(net::Online::Role::Host, Secret(1234).b, false, s.net.now);
        for (const net::Address& a : s.begin) honl.guide(a);
        for (const net::Address& a : kept) honl.node(a);
    }
    void open_list() {
        list.start(&gonl, net::kDefaultPort, s.net.now, 1);
        gonl.begin(net::Online::Role::Seeker, Secret(4321).b, false, s.net.now);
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

// ---- v1.0.1 the message servers and the mirrors ----

// One connection: what is on its way in each direction, with the time it arrives.
struct Wire {
    struct End {
        std::deque<std::pair<double, std::string>> coming;
        bool gone = false;     // this end hung up...
        double gone_at = 0;    // ... which the other one notices then
    };
    End client, server;
    double made = 0;  // the connection stands
};

// [MQTT 5] a server, strict: whatever a client may not send is counted as an error of ours.
struct MessageServer {
    Internet* net = nullptr;
    net::Address me;
    // Deaf: takes the connection and never answers. Forgets: keeps nothing and says so. PassesOn: keeps nothing, but says that it does
    enum Kind { Good, Dead, Refuses, Deaf, Forgets, PassesOn } kind = Good;
    double wait = 0;
    struct Session {
        std::shared_ptr<Wire> w;
        std::string in, id, will_topic, will;
        bool greeted = false, has_will = false, will_keep = false;
        double heard = 0, alive = 0;
        uint32_t most = 0;
        std::vector<std::string> topics;
        double tokens = 10, at = 0;
    };
    std::vector<Session> sessions;
    struct Kept {
        std::string data;
        double until;
    };
    std::map<std::string, Kept> kept;
    int errors = 0, published = 0, dropped = 0, greetings = 0;
    std::vector<std::pair<std::string, std::string>> all;  // everything ever published
    std::function<void(std::string*)> mangle;               // what is sent to clients

    static std::string text(const std::string& t) { return std::string(1, static_cast<char>(t.size() >> 8)) + static_cast<char>(t.size()) + t; }
    static std::string whole(int first, const std::string& body) {
        std::string s(1, static_cast<char>(first));
        size_t n = body.size();
        do {
            s += static_cast<char>((n & 127) | (n > 127 ? 128 : 0));
            n >>= 7;
        } while (n);
        return s + body;
    }
    void say(Session& c, std::string s) {
        if (c.most && s.size() > c.most) return;  // [3.1.2.11.4] a client is not sent what it said is too long
        if (mangle) mangle(&s);
        for (size_t at = 0; at < s.size();) {  // in pieces, as they come over the internet
            const size_t n = 1 + net->rng.below(200);
            c.w->client.coming.push_back({std::max(net->now + 0.03 + 0.05 * net->rng.unit(), c.w->client.coming.empty() ? 0 : c.w->client.coming.back().first), s.substr(at, n)});
            at += n;
        }
    }
    static bool fits(const std::string& filter, const std::string& topic) {
        size_t a = 0, b = 0;
        while (a < filter.size() && b < topic.size()) {
            if (filter[a] == '+') {
                while (b < topic.size() && topic[b] != '/') ++b;
                ++a;
            } else if (filter[a++] != topic[b++]) {
                return false;
            }
        }
        return a == filter.size() && b == topic.size();
    }
    void send_message(Session& c, const std::string& topic, const std::string& data, bool was_kept, double until) {
        std::string props;
        if (until > 0) {
            const uint32_t left = static_cast<uint32_t>(std::max(1.0, until - net->now));
            props += std::string(1, 0x02) + static_cast<char>(left >> 24) + static_cast<char>(left >> 16) + static_cast<char>(left >> 8) + static_cast<char>(left);
        }
        if (net->rng.below(3) == 0) props += std::string(1, 0x26) + text("via") + text("a public server");  // others' properties come along
        say(c, whole(0x30 | (was_kept ? 1 : 0), text(topic) + static_cast<char>(props.size()) + props + data));
    }
    void publish(const std::string& topic, const std::string& data, bool keep, double until) {
        ++published;
        all.push_back({topic, data});
        if (keep) {
            if (data.empty()) kept.erase(topic);
            else kept[topic] = {data, until > 0 ? until : 1e18};
        }
        for (Session& c : sessions)
            for (const std::string& t : c.topics)
                if (fits(t, topic)) {
                    send_message(c, topic, data, false, until);
                    break;
                }
    }
    void over(Session& c) {
        if (c.greeted && c.has_will) publish(c.will_topic, c.will, c.will_keep, 0);
        c.has_will = false;
        c.greeted = false;
        c.w->server.gone = true;
        c.w->server.gone_at = net->now + 0.05;
    }
    // One packet of a client's. False: against the rules.
    bool take(Session& c, int first, const std::string& b) {
        size_t at = 0;
        bool ok = true;
        auto u8 = [&]() -> unsigned { return at < b.size() ? static_cast<uint8_t>(b[at++]) : (ok = false, 0u); };
        auto u16 = [&]() -> unsigned { const unsigned h = u8(); return h << 8 | u8(); };
        auto str = [&]() -> std::string { const unsigned n = u16(); if (at + n > b.size()) { ok = false; return ""; } at += n; return b.substr(at - n, n); };
        c.heard = net->now;
        switch (first >> 4) {
            case 1: {  // [3.1]
                if (c.greeted || first != 0x10 || str() != "MQTT" || u8() != 5) return false;
                const unsigned flags = u8();
                c.alive = u16();
                const size_t props_end = u8() + at;
                while (ok && at < props_end) {
                    if (u8() != 0x27) return false;
                    const uint32_t hi = u16();
                    c.most = hi << 16 | u16();
                }
                if (at != props_end || (flags & 1) || !(flags & 2) || (flags & 0xC0) || (flags & 0x18)) return false;
                c.id = str();
                for (const char ch : c.id) ok &= isalnum(static_cast<unsigned char>(ch)) != 0;  // [3.1.3-5] what every server must take
                ok &= !c.id.empty() && c.id.size() <= 23;
                if (flags & 4) {
                    if (u8() != 0) return false;
                    c.will_topic = str();
                    c.will = str();
                    c.has_will = true;
                    c.will_keep = flags & 0x20;
                }
                if (!ok || at != b.size()) return false;
                ++greetings;
                for (Session& o : sessions)
                    if (&o != &c && o.greeted && o.id == c.id) return false;  // two with one name
                if (kind == Refuses) {
                    say(c, whole(0x20, std::string(1, 0) + static_cast<char>(0x87) + std::string(1, 0)));
                    over(c);
                    return true;
                }
                c.greeted = true;
                std::string props = std::string("\x21", 1) + std::string("\x00\x20", 2) + std::string("\x22\x00\x0a", 3);
                if (kind == Forgets) props += std::string("\x25\x00", 2);
                say(c, whole(0x20, std::string(2, 0) + static_cast<char>(props.size()) + props));
                return true;
            }
            case 3: {  // [3.3]
                if (!c.greeted || (first & 0x0E)) return false;
                const std::string topic = str();
                double until = 0;
                const size_t props_end = u8() + at;
                while (ok && at < props_end) {
                    if (u8() != 0x02) return false;
                    const uint32_t hi = u16();
                    until = net->now + static_cast<double>(hi << 16 | u16());
                }
                if (!ok || at != props_end || topic.empty() || topic.find_first_of("+#") != std::string::npos) return false;
                c.tokens = std::min(10.0, c.tokens + (net->now - c.at) * 10.0);
                c.at = net->now;
                if (c.tokens < 1) {
                    ++dropped;  // [Obs] as one of the public ones does, without a word
                    return true;
                }
                c.tokens -= 1;
                publish(topic, b.substr(at), first & 1, until);
                return true;
            }
            case 8: {  // [3.8]
                if (!c.greeted || first != 0x82) return false;
                const unsigned id = u16();
                if (!id || u8() != 0) return false;
                const std::string t = str();
                if (u8() != 0 || !ok || at != b.size() || t.empty()) return false;
                c.topics.push_back(t);
                say(c, whole(0x90, std::string(1, static_cast<char>(id >> 8)) + static_cast<char>(id) + std::string(2, 0)));
                if (kind != Forgets && kind != PassesOn)
                    for (const auto& k : kept)
                        if (fits(t, k.first) && k.second.until > net->now) send_message(c, k.first, k.second.data, true, k.second.until > 1e17 ? 0 : k.second.until);
                return true;
            }
            case 12:
                if (!c.greeted || first != 0xC0 || !b.empty()) return false;
                say(c, whole(0xD0, ""));
                return true;
            default: return false;
        }
    }
    void step() {
        for (auto k = kept.begin(); k != kept.end();) k = k->second.until <= net->now ? kept.erase(k) : std::next(k);
        for (size_t i = 0; i < sessions.size(); ++i) {  // (more may come in meanwhile)
            if (sessions[i].w->server.gone) continue;
            auto& q = sessions[i].w->server.coming;
            while (!q.empty() && q.front().first <= net->now) {
                sessions[i].in += q.front().second;
                q.pop_front();
            }
            while (kind != Deaf) {
                std::string& in = sessions[i].in;
                size_t n = 0, head = 1;
                bool full = false;
                for (int k = 0; k < 4 && head < in.size(); ++k) {
                    const uint8_t v = static_cast<uint8_t>(in[head++]);
                    n |= static_cast<size_t>(v & 127) << (7 * k);
                    if (!(v & 128)) {
                        full = true;
                        break;
                    }
                }
                if (!full || in.size() < head + n) break;
                const std::string b = in.substr(head, n);
                const int first = static_cast<uint8_t>(in[0]);
                in.erase(0, head + n);
                if (!take(sessions[i], first, b)) {
                    ++errors;
                    over(sessions[i]);
                    break;
                }
            }
            Session& c = sessions[i];
            if (c.w->server.gone) continue;
            if (c.w->client.gone && net->now >= c.w->client.gone_at && q.empty()) over(c);
            else if (c.greeted && c.alive > 0 && net->now - c.heard > 1.5 * c.alive) over(c);  // [3.1.2.10]
        }
        for (size_t i = 0; i < sessions.size();)
            if (sessions[i].w->server.gone && net->now - sessions[i].w->server.gone_at > 5) sessions.erase(sessions.begin() + static_cast<long>(i));
            else ++i;
    }
};

struct HomeStream : net::Stream {
    std::shared_ptr<Wire> w;
    Internet* net;
    bool* cut;  // the home's line is dead
    uint64_t* sent;
    int send(const uint8_t* p, size_t n) override {
        if (w->server.gone && net->now >= w->server.gone_at) return -1;
        if (*cut || net->now < w->made) return 0;
        n = std::min<size_t>(n, 1 + net->rng.below(300));  // not always everything at once
        *sent += n;
        auto& q = w->server.coming;
        q.push_back({std::max(net->now + 0.03 + 0.05 * net->rng.unit(), q.empty() ? 0 : q.back().first), bytes(p, n)});
        return static_cast<int>(n);
    }
    int recv(uint8_t* p, size_t cap) override {
        if (*cut) return 0;
        auto& q = w->client.coming;
        if (q.empty() || q.front().first > net->now) return w->server.gone && net->now >= w->server.gone_at && q.empty() ? -1 : 0;
        std::string& s = q.front().second;
        const size_t n = std::min(cap, s.size());
        memcpy(p, s.data(), n);
        if (n == s.size()) q.pop_front();
        else s.erase(0, n);
        return static_cast<int>(n);
    }
    ~HomeStream() override {
        w->client.gone = true;
        w->client.gone_at = *cut ? 1e18 : net->now + 0.05;
    }
};

struct HomeDialer : net::Dialer {
    Internet* net = nullptr;
    std::vector<MessageServer*> servers;
    bool cut = false;
    uint64_t sent = 0;
    int dialled = 0;
    net::Stream* dial(const net::Address& to) override {
        ++dialled;
        auto w = std::make_shared<Wire>();
        w->made = 1e18;
        for (MessageServer* m : servers)
            if (m->me == to && m->kind != MessageServer::Dead && !cut) {
                w->made = net->now + 0.05 + m->wait;
                MessageServer::Session c;
                c.w = w;
                c.heard = c.at = net->now;
                m->sessions.push_back(c);
            }
        HomeStream* h = new HomeStream;
        h->w = w;
        h->net = net;
        h->cut = &cut;
        h->sent = &sent;
        return h;
    }
};

// [RFC 8489] says what address it sees a question come from.
struct Mirror : Machine {
    Internet* net = nullptr;
    net::Address me;
    bool dead = false;
    int asked = 0, bad = 0;
    void take(const net::Address& from, const net::Address& to, const std::string& d) override {
        if (dead || !(to == me)) return;
        ++asked;
        if (d.size() != 20 || d.compare(0, 8, std::string("\x00\x01\x00\x00\x21\x12\xA4\x42", 8)) != 0) {
            ++bad;
            return;
        }
        const uint16_t port = from.port ^ 0x2112;
        const uint32_t ip = from.ip ^ 0x2112A442u;
        std::string a("\x80\x22\x00\x05Test!\x00\x00\x00", 12);  // something else first (SOFTWARE), filled up to four
        a += std::string("\x00\x20\x00\x08\x00\x01", 6) + static_cast<char>(port >> 8) + static_cast<char>(port);
        for (int k = 24; k >= 0; k -= 8) a += static_cast<char>(ip >> k);
        net->put(me, from, std::string("\x01\x01\x00", 3) + static_cast<char>(a.size()) + d.substr(4, 16) + a);
    }
};

// Servers and mirrors, homes and players.
struct Party {
    Setup s;
    std::vector<std::unique_ptr<MessageServer>> servers;
    std::vector<std::unique_ptr<Mirror>> mirrors;
    struct Player {
        Party& p;
        std::unique_ptr<Router> own;
        Router* r;
        HomeSocket socket;
        HomeDialer dialer;
        net::Online onl;
        net::Host host;
        net::Browser list;
        net::Client client;
        bool hosting = false, looking = false, joining = false, frozen = false, guided = false, playing = false;
        double online_at = 0;
        net::Meet ear;  // v1.0.3 waits to be invited
        std::vector<net::Meet::Invitation> got;
        // At home behind a router of their own, or behind somebody's.
        Player(Party& party, uint32_t ip, bool varies, Router::Filter f, uint16_t port, Router* shared = nullptr)
            : p(party), own(shared ? nullptr : new Router), r(shared ? shared : own.get()), socket(r, port) {
            if (own) p.s.router(own.get(), ip, varies, f);
            dialer.net = &p.s.net;
            for (auto& m : p.servers) dialer.servers.push_back(m.get());
            onl.carry(&socket);
            onl.dialer(&dialer);
            onl.maker([](void* c) -> net::Socket* {
                Player& me = *static_cast<Player*>(c);
                HomeSocket* s = new HomeSocket(me.r, static_cast<uint16_t>(me.socket.port + 1000));
                s->shorts = me.socket.shorts;
                return s;
            }, this);
        }
        void begin(net::Online::Role role, uint64_t seed) {
            onl.begin(role, Secret(seed).b, false, p.s.net.now);
            for (auto& m : p.servers) onl.server(m->me);
            for (auto& m : p.mirrors) onl.mirror(m->me);
        }
        void open_lobby(const char* name, uint32_t lobby, uint64_t seed) {
            host.start(&onl, host_config(name, lobby), p.s.net.now);
            strcpy(host.lobby().map, "c8m1_apartment");
            strcpy(host.lobby().mode, "coop");
            begin(net::Online::Role::Host, seed);
            hosting = true;
        }
        void open_list(uint64_t seed) {
            list.start(&onl, net::kDefaultPort, p.s.net.now, 1);
            begin(net::Online::Role::Seeker, seed);
            looking = true;
        }
        void step() {
            if (frozen) return;
            const double now = p.s.net.now;
            if (now >= online_at) {  // v1.0.6 (ten times a second while the game is on)
                online_at = playing ? now + 0.1 : 0;
                if (hosting) onl.offer(host.info());
                if (onl.table() && !guided) {
                    guided = true;
                    for (const net::Address& a : p.s.begin) onl.guide(a);
                }
                onl.update(now, looking ? &list : nullptr);
            }
            if (hosting) host.update(now);
            if (looking) list.update(now);
            if (joining) client.update(now);
            if (ear.on()) ear.update(now, nullptr);
            net::Meet::Invitation v;
            while (ear.take_invitation(&v)) got.push_back(v);
        }
        void listen(const char* name, uint64_t seed) {
            ear.call_me(name);
            ear.start(net::Meet::Role::Listener, nullptr, &dialer, Secret(seed).b, false, p.s.net.now);
            for (auto& m : p.servers) ear.server(m->me);
        }
        // A lobby that is on no list.
        void open_private(const char* name, uint32_t lobby, uint64_t seed) {
            open_lobby(name, lobby, seed);
            host.lobby().listed = false;
            host.expect([this](const net::Address& a) { return onl.meet().expects(a); });
            onl.invites().hide(true);
            onl.only_servers(true);
        }
        // To the game of the last invite. Seconds until its host has answered this Vita itself, or -1.
        double accept(uint64_t seed) {
            const net::Meet::Invitation v = got.back();
            ear.stop();
            open_list(seed);
            onl.only_servers(true);
            onl.invites().want(v.key, v.info);
            return p.until(12, [&] {
                for (const auto& g : list.games())
                    if (g.info.lobby == v.info.lobby) return true;
                return false;
            });
        }
        bool join() {
            net::ClientConfig c;
            c.build = kBuild;
            strcpy(c.name, "Louis");
            c.nonce = 99;
            const net::Address to = list.games()[0].addr;
            list.stop();
            onl.end();
            looking = false;
            joining = true;
            client.connect(&onl, to, c, p.s.net.now);
            for (int i = 0; i < 90 && client.state() != net::Client::State::Connected; ++i) p.step();
            return client.state() == net::Client::State::Connected;
        }
    };
    std::vector<std::unique_ptr<Player>> players;
    Party(int n_servers, int n_mirrors, int table = 0, uint64_t seed = 5) : s(table, 0, 0, 0, seed) {
        for (int i = 0; i < n_servers; ++i) {
            servers.push_back(std::make_unique<MessageServer>());
            servers.back()->net = &s.net;
            servers.back()->me = at(0x2F000001u + static_cast<uint32_t>(i) * 0x101u, 1883);
        }
        for (int i = 0; i < n_mirrors; ++i) {
            mirrors.push_back(std::make_unique<Mirror>());
            mirrors.back()->net = &s.net;
            mirrors.back()->me = at(0x30000001u + static_cast<uint32_t>(i) * 0x101u, 3478);
            s.net.who[mirrors.back()->me.ip] = mirrors.back().get();
        }
    }
    Player& player(uint32_t ip, bool varies, Router::Filter f, uint16_t port, Router* shared = nullptr) {
        players.push_back(std::make_unique<Player>(*this, ip, varies, f, port, shared));
        return *players.back();
    }
    void step() {
        s.net.step(1.0 / 30);
        for (auto& m : servers) m->step();
        for (auto& p : players) p->step();
    }
    void run(double seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 30 + 0.5); ++i) step();
    }
    double until(double most, const std::function<bool()>& done) {
        const double t0 = s.net.now;
        while (s.net.now - t0 < most) {
            step();
            if (done()) return s.net.now - t0;
        }
        return -1;
    }
    int errors() const {
        int n = 0;
        for (auto& m : servers) n += m->errors;
        for (auto& m : mirrors) n += m->bad;
        return n;
    }
};

// Several Vitas in one home. They reach each other, and a broadcast reaches them all. Their router does not lead back in
// what they send to its outer address.
struct House {
    struct Socket : HomeSocket {
        House& h;
        uint32_t ip;
        uint16_t mine;  // (`port` only tells the router's ways apart)
        Socket(House& house, uint32_t i, uint16_t p) : HomeSocket(&house.router, ++house.ways), h(house), ip(i), mine(p) { h.all.push_back(this); }
        ~Socket() override { h.all.erase(std::find(h.all.begin(), h.all.end(), this)); }
        bool send(const net::Address& to, const uint8_t* d, size_t n) override {
            bool here = to.ip == h.router.ip;
            for (Socket* o : h.all) {
                here |= o->ip == to.ip;
                if (o->ip == to.ip && o->mine == to.port) o->inbox.push_back({local(), bytes(d, n)});
            }
            return here || HomeSocket::send(to, d, n);
        }
        bool broadcast(uint16_t p, const uint8_t* d, size_t n) override {
            for (Socket* o : h.all)
                if (o->mine == p) o->inbox.push_back({local(), bytes(d, n)});
            return true;
        }
        net::Address local() const override { return at(ip, mine); }
    };
    Router router;
    std::vector<Socket*> all;
    uint16_t ways = 100;
};

// v1.0.2 somebody who presses Quick Match, as app/multiplayer.cpp plays it: another socket for each role.
struct Presser {
    Party& p;
    Party::Player& me;
    House* house = nullptr;
    uint32_t ip = 0;
    bool online = true, old = false;  // old: as 1.0.1 did it, the first lobby is the last
    std::unique_ptr<HomeSocket> socket, near_socket;
    uint16_t next = 30000;
    net::Browser near;
    net::Quick q;
    Rng rng;
    int lobbies = 0;
    double pressed = 0, settled = -1;

    Presser(Party& party, uint32_t outer, uint64_t seed, bool varies = false, Router::Filter f = Router::ByPort)
        : p(party), me(party.player(outer, varies, f, 1)), rng{seed} {}
    Presser(Party& party, House& h, uint32_t at_home, uint64_t seed) : p(party), me(party.player(0, false, Router::ByPort, ++h.ways, &h.router)), house(&h), ip(at_home), rng{seed} {}
    HomeSocket* open(uint16_t port) {
        if (house) return new House::Socket(*house, ip, port);
        return new HomeSocket(me.r, port);
    }
    void change(uint16_t port) {
        near_socket.reset();
        me.onl.carry(nullptr);
        socket.reset();
        socket.reset(open(port));
        me.onl.carry(socket.get());
        me.hosting = me.looking = me.joining = false;
    }
    void look() {
        if (me.hosting) me.host.stop(p.s.net.now);
        change(++next);
        if (online) me.open_list(rng.next());
        else me.list.start(&me.onl, net::kDefaultPort, p.s.net.now, 1), me.looking = true;
    }
    void press() {
        look();
        pressed = p.s.net.now;
        q.start(online, rng.next(), pressed);
    }
    static bool fits(const net::Info& i) { return i.build == kBuild && i.state != net::LobbyState::Finale && i.players < i.max_players && !strcmp(i.mode, "coop"); }
    void step() {
        using Do = net::Quick::Do;
        if (!q.on()) return;
        const double now = p.s.net.now;
        if (me.joining) {
            const auto st = me.client.state();
            if (st == net::Client::State::Connected) q.stop(), settled = now;
            if (st != net::Client::State::Rejected && st != net::Client::State::Failed) return;
            q.refused(now);
            look();
        } else if (me.hosting) {
            near.update(now);
            std::vector<net::Info> others = me.onl.meet().listed();
            for (const auto& g : near.games()) others.push_back(g.info);
            const Do d = old ? Do::Stay : q.host(now, me.host.info().lobby, me.host.lobby().count(), !me.onl.on() || me.onl.meet().shown() > 0, others, fits);
            if (d == Do::Stay) {
                q.stop();
                settled = now;
                near.stop();
                near_socket.reset();
            }
            if (d == Do::Again) look();
        }
        if (!me.looking) return;
        net::Browser::Game g;
        const Do d = q.look(now, me.list, me.onl.meet(), fits, &g);
        if (d == Do::Join) {
            net::ClientConfig c;
            c.build = kBuild;
            strcpy(c.name, "Louis");
            c.nonce = rng.next();
            me.list.stop();
            me.onl.end();
            me.looking = false;
            me.joining = true;
            me.client.connect(&me.onl, g.addr, c, now);
        } else if (d == Do::Host) {
            me.list.stop();
            change(27015);
            ++lobbies;
            const uint32_t id = rng.next() | 1u;
            if (online) {
                me.open_lobby("Zoey", id, rng.next());
            } else {
                me.host.start(&me.onl, host_config("Zoey", id), now);
                strcpy(me.host.lobby().map, "c8m1_apartment");
                strcpy(me.host.lobby().mode, "coop");
                me.hosting = true;
            }
            near_socket.reset(open(++next));
            near.start(near_socket.get(), net::kDefaultPort, now, 1);
        }
    }
    int company() const { return me.hosting ? me.host.lobby().count() - 1 : me.joining && me.client.state() == net::Client::State::Connected ? me.client.lobby().count() - 1 : 0; }
};

// They press one after another, each that many seconds after the start; then until all have settled.
void press_all(Party& p, std::vector<std::unique_ptr<Presser>>& who, const std::vector<double>& when, double most = 90) {
    const double t0 = p.s.net.now;
    std::vector<bool> done(who.size(), false);
    while (p.s.net.now - t0 < most) {
        bool all = true;
        for (size_t i = 0; i < who.size(); ++i) {
            if (!done[i] && p.s.net.now - t0 >= when[i]) done[i] = true, who[i]->press();
            all &= done[i] && !who[i]->q.on();
        }
        if (all) break;
        p.step();
        for (auto& w : who) w->step();
    }
    for (int i = 0; i < 60; ++i) p.step();  // the last ones' names get round
}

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

// ---- v1.0.1 through the message servers ----

TEST(players_meet_within_seconds_through_every_kind_of_router_that_allows_it) {
    const Router::Filter f[3] = {Router::Open, Router::ByAddress, Router::ByPort};
    const char* const name[3] = {"open", "by address", "by port"};
    double worst = 0, sum = 0;
    int met = 0;
    for (int hv = 0; hv < 2; ++hv)
        for (int hf = 0; hf < 3; ++hf)
            for (int gv = 0; gv < 2; ++gv)
                for (int gf = 0; gf < 3; ++gf) {
                    if ((hv && !hf) || (gv && !gf)) continue;
                    Party p(4, 2, 0, static_cast<uint64_t>(hv * 27 + hf * 9 + gv * 3 + gf + 1));
                    auto& h = p.player(0x50010203u, hv, f[hf], 27015);
                    auto& g = p.player(0x5B0A0B0Cu, gv, f[gf], 50001);
                    h.open_lobby("Zoey", 777, 1);
                    p.run(3);
                    CHECK(h.onl.state(p.s.net.now) == net::Online::State::Up && h.onl.meet().shown() == 4 && !h.onl.table());
                    CHECK(h.onl.strict() == (hv != 0));
                    g.open_list(2);
                    const double took = p.until(12, [&] { return !g.list.games().empty(); });
                    const bool can = (!hv && !gv) || (hv && !gv && gf != 2) || (gv && !hv && hf != 2);
                    if (can != (took >= 0)) std::printf("  host %s%s, seeker %s%s: %.1f s\n", hv ? "varies, " : "", name[hf], gv ? "varies, " : "", name[gf], took);
                    CHECK(can == (took >= 0));
                    const auto far = g.onl.meet().far(p.s.net.now, g.list);
                    if (can && took >= 0) {
                        worst = std::max(worst, took);
                        sum += took;
                        ++met;
                        CHECK(!strcmp(g.list.games()[0].info.host_name, "Zoey") && g.list.games()[0].ping > 0.03f && g.list.games()[0].ping < 0.4f);
                        CHECK(far.empty());
                        CHECK(g.join());
                        p.run(5);
                        CHECK(h.host.lobby().count() == 2);
                    } else {
                        // The player is told that there is a game, and that there is no way to it.
                        CHECK(far.size() == 1 && far[0].hopeless && !strcmp(far[0].info.host_name, "Zoey"));
                        CHECK(h.onl.strict() || g.onl.strict());
                    }
                    CHECK(p.errors() == 0);
                }
    std::printf("  on the list after %.1f s on average, %.1f s at most\n", sum / met, worst);
    CHECK(worst < 3.5);
}

// v1.0.6 [Obs] A player could not join somebody who could join them: the host's answer came, and then nothing. A router that
// keeps an early packet of the host in mind (Router::jealous) does that. Whoever's it is, they come together; also with a
// host of 1.0.5, who knocks aloud at once, and where a packet's way can't be made short.
TEST(a_router_that_keeps_an_early_packet_in_mind_is_got_past) {
    for (int host_minds = 0; host_minds < 2; ++host_minds)
        for (int seeker_minds = 0; seeker_minds < 2; ++seeker_minds)
            for (const HomeSocket::Short host_does : {HomeSocket::Dies, HomeSocket::Arrives, HomeSocket::Never}) {
              double least = 1e9, most = 0;
              int met = 0;
              constexpr int kRuns = 6;
              for (int run = 0; run < kRuns; ++run) {
                Party p(4, 2, 0, static_cast<uint64_t>(run * 100 + host_minds * 9 + seeker_minds * 3 + host_does + 1));
                auto& h = p.player(0x50010203u, false, Router::ByPort, 27015);
                auto& g = p.player(0x5B0A0B0Cu, false, Router::ByPort, 50001);
                h.r->jealous = host_minds;
                g.r->jealous = seeker_minds;
                h.socket.shorts = host_does;
                h.open_lobby("Zoey", 777, 1);
                p.run(3);
                g.open_list(2);
                const double took = p.until(12, [&] { return !g.list.games().empty(); });
                CHECK(took >= 0);
                if (took < 0) continue;
                ++met;
                least = std::min(least, took);
                most = std::max(most, took);
                CHECK(g.join());
                p.run(5);
                CHECK(h.host.lobby().count() == 2 && g.client.state() == net::Client::State::Connected);
                CHECK(p.errors() == 0);
              }
              static const char* const kWhat[] = {"unheard", "aloud (as 1.0.5)", "aloud (no other way)"};
              std::printf("  %-22s the first knocks go %-22s %d of %d met, after %.1f to %.1f s\n",
                          host_minds && seeker_minds ? "both routers mind," : host_minds ? "the host's minds," : seeker_minds ? "the seeker's minds," : "neither minds,", kWhat[host_does], met, kRuns,
                          met ? least : -1., met ? most : -1.);
            }
}

TEST(two_players_of_one_home_meet) {
    // (Without the broadcast: a list that asks on another port.)
    House home;  // (first: the players' sockets are in it)
    Party p(3, 2);
    p.s.router(&home.router, 0x50010203u, false, Router::ByPort);
    House::Socket a(home, 0xC0A80005u, 27016), b(home, 0xC0A80009u, 50002);
    auto& h = p.player(0, false, Router::ByPort, 1, &home.router);
    auto& g = p.player(0, false, Router::ByPort, 2, &home.router);
    h.onl.carry(&a);
    g.onl.carry(&b);
    h.open_lobby("Zoey", 777, 1);
    g.open_list(2);
    const double t = p.until(10, [&] { return !g.list.games().empty(); });
    std::printf("  after %.1f s\n", t);
    CHECK(t >= 0 && g.list.games()[0].addr == at(0xC0A80005u, 27016));
    CHECK(g.join());
}

TEST(a_new_lobby_and_one_that_closes_show_at_once) {
    Party p(4, 2);
    auto& h = p.player(0x50010203u, false, Router::ByPort, 27015);
    auto& g = p.player(0x5B0A0B0Cu, false, Router::ByPort, 50001);
    g.open_list(2);
    p.run(20);
    CHECK(g.list.games().empty() && g.onl.state(p.s.net.now) == net::Online::State::Up && !g.onl.table());
    h.open_lobby("Zoey", 777, 1);
    double t = p.until(10, [&] { return !g.list.games().empty(); });
    std::printf("  a new one after %.1f s", t);
    CHECK(t >= 0 && t < 3);
    p.run(100);  // said again now and then, and the way stays open
    CHECK(g.list.games().size() == 1 && g.onl.meet().games() == 1);
    CHECK(h.onl.meet().keeping() == 4);
    // The game's settings change.
    strcpy(h.host.lobby().map, "c1m1_hotel");
    h.host.lobby_changed();
    p.run(1.5);
    for (auto& m : p.servers) CHECK(m->kept.size() == 1 && m->kept.begin()->second.data.find("c1m1_hotel") != std::string::npos);
    h.host.stop(p.s.net.now);
    h.onl.end();
    h.hosting = false;
    t = p.until(10, [&] { return g.onl.meet().games() == 0; });
    std::printf(", gone from the servers after %.1f s\n", t);
    CHECK(t >= 0 && t < 1);
    for (auto& m : p.servers) CHECK(m->kept.empty());
    CHECK(p.errors() == 0);
    // One whose Vita is switched off: the servers notice by themselves.
    p.run(10);
    CHECK(g.list.games().empty());
    h.open_lobby("Zoey", 778, 3);
    CHECK(p.until(10, [&] { return !g.list.games().empty() && g.onl.meet().games() == 1; }) >= 0);
    h.frozen = true;
    h.dialer.cut = true;
    t = p.until(120, [&] { return g.onl.meet().games() == 0; });
    std::printf("  one that was switched off is gone after %.0f s\n", t);
    CHECK(t > 0 && t < 60 && g.list.games().empty());
    CHECK(g.onl.meet().far(p.s.net.now, g.list).empty());
}

TEST(some_servers_may_fail_and_the_table_is_there_if_all_do) {
    using K = MessageServer;
    // Only one of five is of any use.
    Party p(5, 2);
    p.servers[0]->kind = K::Dead;
    p.servers[1]->kind = K::Refuses;
    p.servers[2]->kind = K::Deaf;
    p.servers[3]->kind = K::Forgets;
    auto& h = p.player(0x50010203u, false, Router::ByPort, 27015);
    auto& g = p.player(0x5B0A0B0Cu, false, Router::ByPort, 50001);
    h.open_lobby("Zoey", 777, 1);
    p.run(4);
    g.open_list(2);
    double t = p.until(10, [&] { return !g.list.games().empty(); });
    std::printf("  with one server of five: %.1f s", t);
    CHECK(t >= 0 && t < 4 && !g.onl.table() && !h.onl.table());
    p.run(120);
    CHECK(g.list.games().size() == 1);
    CHECK(g.dialer.dialled < 40);  // the others are tried again, but not all the time
    CHECK(p.errors() == 0);
    // That one stops too, for a while: whoever has met stays in sight; then it goes on as before.
    p.servers[4]->kind = K::Dead;
    for (auto& c : p.servers[4]->sessions) p.servers[4]->over(c);
    p.servers[4]->kept.clear();
    p.run(5);
    CHECK(g.list.games().size() == 1 && g.onl.meet().up() == 0);
    p.servers[4]->kind = K::Good;
    p.run(40);
    CHECK(h.onl.meet().shown() == 1 && g.onl.meet().games() == 1);
    // None at all: the table.
    Party q(3, 2, 150, 9);
    for (auto& m : q.servers) m->kind = K::Dead;
    auto& h2 = q.player(0x50010203u, false, Router::ByPort, 27015);
    auto& g2 = q.player(0x5B0A0B0Cu, false, Router::ByPort, 50001);
    h2.open_lobby("Zoey", 777, 1);
    q.run(20);
    CHECK(h2.onl.table() && h2.onl.state(q.s.net.now) == net::Online::State::Up);
    g2.open_list(2);
    t = q.until(60, [&] { return !g2.list.games().empty(); });
    std::printf(", with none, by the table: %.1f s\n", t);
    CHECK(t >= 0 && t < 40);
    // Nothing answers anywhere.
    Party r(2, 2);
    r.servers[0]->kind = r.servers[1]->kind = K::Dead;
    for (auto& m : r.mirrors) m->dead = true;
    auto& h3 = r.player(0x50010203u, false, Router::ByPort, 27015);
    h3.open_lobby("Zoey", 777, 1);
    r.run(5);
    CHECK(h3.onl.state(r.s.net.now) == net::Online::State::Looking);
    r.run(30);
    CHECK(h3.onl.state(r.s.net.now) == net::Online::State::Nobody);
}

// v1.0.2 [Obs, 2026-12-26] EMQX's public server says that it keeps messages, and hands none to anybody who comes later.
TEST(a_server_that_only_passes_messages_on_will_do) {
    using K = MessageServer;
    double worst = 0;
    // The seeker comes before the host, with it, while the host finds out about the server, and long after.
    for (int i = 0; i < 24; ++i) {
        Party p(1, 2, 0, 100 + static_cast<uint64_t>(i));
        p.servers[0]->kind = K::PassesOn;
        auto& h = p.player(0x50010203u, false, Router::ByPort, 27015);
        auto& g = p.player(0x5B0A0B0Cu, false, Router::ByPort, 50001);
        const double after = i < 20 ? i * 0.25 - 1.0 : (i - 19) * 11.0;
        if (after < 0) g.open_list(2), p.run(-after);
        h.open_lobby("Zoey", 777, 1);
        if (after >= 0) p.run(after), g.open_list(2);
        const double t = p.until(15, [&] { return !g.list.games().empty(); });
        CHECK(t >= 0 && t < 4.5);
        worst = std::max(worst, t);
        p.run(5);
        CHECK(h.onl.meet().shown() == 1 && h.onl.meet().keeping() == 0 && p.errors() == 0);
        if (i == 23) CHECK(g.join());
    }
    // However many ask, and however often: the lobby is said once a second at most.
    Party p(3, 2);
    p.servers[1]->kind = K::PassesOn;
    auto& h = p.player(0x50010203u, false, Router::ByPort, 27015);
    h.open_lobby("Zoey", 777, 1);
    p.run(6);
    CHECK(h.onl.meet().shown() == 3 && h.onl.meet().keeping() == 2);
    const auto said = [&](int k) {
        int n = 0;
        for (const auto& m : p.servers[static_cast<size_t>(k)]->all) n += m.first.compare(0, 13, "l4d2vita/1/g/") == 0;
        return n;
    };
    const int good = said(0), other = said(1);
    for (int i = 0; i < 20 * 30; ++i) {
        for (int k = 0; k < 3; ++k) p.servers[static_cast<size_t>(k)]->publish("l4d2vita/1/q/" + std::string(32, "0123456789abcdef"[i & 15]), std::string(1, 1), false, 0);
        p.step();
    }
    std::printf("  found after %.1f s at most; asked 600 times in 20 s: said %d times, at a server that keeps it %d\n", worst, said(1) - other, said(0) - good);
    CHECK(said(1) - other <= 21 && said(1) - other >= 15 && said(0) - good <= 1);
    CHECK(p.errors() == 0);
}

// v1.0.2 [Obs, 2026-12-26] the first try on the real internet: both gave up looking within the same second, and each waited alone.
TEST(two_who_press_quick_match_together_meet) {
    for (int old = 1; old >= 0; --old)
        for (int kind = 0; kind < 4; ++kind) {
            const char* const name[4] = {"over the internet", "through a server that keeps nothing", "in one home, online", "in one home, on its Wi-Fi only"};
            const int n = old ? 40 : 60;
            int alone = 0;
            double longest = 0, sum = 0;
            for (int i = 0; i < n; ++i) {
                House home;
                Party p(kind == 1 ? 1 : 3, 2, 0, 1000 + static_cast<uint64_t>(i));
                if (kind == 1) p.servers[0]->kind = MessageServer::PassesOn;
                p.s.router(&home.router, 0x50010203u, false, Router::ByPort);
                std::vector<std::unique_ptr<Presser>> who;
                for (int k = 0; k < 2; ++k) {
                    const uint64_t seed = static_cast<uint64_t>(i * 100 + k * 7 + kind);
                    if (kind < 2) who.push_back(std::make_unique<Presser>(p, 0x5B0A0B0Cu + static_cast<uint32_t>(k) * 0x101u, seed));
                    else who.push_back(std::make_unique<Presser>(p, home, 0xC0A80005u + static_cast<uint32_t>(k), seed));
                    who.back()->old = old != 0;
                    who.back()->online = kind != 3;
                }
                press_all(p, who, {0, (i % 20) * 0.15});
                const bool met = who[0]->company() == 1 && who[1]->company() == 1;
                alone += !met;
                CHECK(p.errors() == 0);
                if (old) continue;
                CHECK(met);
                for (auto& w : who) {
                    CHECK(!w->q.on() && w->lobbies <= 2);
                    longest = std::max(longest, w->settled - w->pressed);
                    sum += w->settled - w->pressed;
                }
            }
            if (old) std::printf("  %s: 1.0.1 left %d of %d pairs apart", name[kind], alone, n);
            else std::printf("  %s: %d of %d apart now; settled after %.1f s, %.1f s at most", name[kind], alone, n, sum / n / 2, longest);
            std::printf("\n");
            if (!old) CHECK(longest < 25);
        }
}

TEST(a_crowd_that_presses_quick_match_fills_lobbies) {
    int worst = 0;
    double longest = 0;
    for (int n = 3; n <= 9; ++n)
        for (int i = 0; i < 4; ++i) {
            Party p(3, 2, 0, 2000 + static_cast<uint64_t>(n * 10 + i));
            std::vector<std::unique_ptr<Presser>> who;
            std::vector<double> when;
            for (int k = 0; k < n; ++k) {
                who.push_back(std::make_unique<Presser>(p, 0x5B0A0B0Cu + static_cast<uint32_t>(k) * 0x101u, static_cast<uint64_t>(n * 1000 + i * 100 + k)));
                when.push_back(p.s.net.rng.unit() * 4.0);
            }
            press_all(p, who, when);
            int alone = 0, hosts = 0, players = 0;
            for (auto& w : who) {
                CHECK(!w->q.on() && w->lobbies <= 5);
                alone += w->company() == 0;
                hosts += w->me.hosting;
                if (w->me.hosting) players += w->me.host.lobby().count();
                longest = std::max(longest, w->settled - w->pressed);
            }
            CHECK(players == n);              // everybody is in exactly one
            CHECK(alone <= (n % 4 == 1));     // (the fifth of five has nobody left)
            worst = std::max(worst, hosts - (n + 3) / 4);
            CHECK(p.errors() == 0);
        }
    std::printf("  %d lobbies more than it takes, at most; settled after %.1f s at most\n", worst, longest);
    CHECK(worst <= 1 && longest < 45);
}

TEST(quick_match_goes_to_a_lobby_that_was_opened_by_hand) {
    // Its owner stays where they are. It opens before, while and shortly after somebody gives up looking.
    int went = 0;
    const int n = 40;
    for (int i = 0; i < n; ++i) {
        Party p(3, 2, 0, 3000 + static_cast<uint64_t>(i));
        auto& h = p.player(0x50010203u, false, Router::ByPort, 27015);
        std::vector<std::unique_ptr<Presser>> who;
        who.push_back(std::make_unique<Presser>(p, 0x5B0A0B0Cu, static_cast<uint64_t>(i) + 50));
        who[0]->press();
        double opened = -1;
        while (who[0]->q.on() && p.s.net.now < 60) {
            // (a second before it gives up looking, to two seconds after that)
            if (opened < 0 && (who[0]->lobbies ? p.s.net.now - who[0]->settled : who[0]->q.left(p.s.net.now) < 1.0 - (i % 10) * 0.1)) {
                opened = p.s.net.now;
                h.open_lobby("Bill", i & 1 ? 1u : 0xFFFFFFFFu, 5);
            }
            p.step();
            who[0]->step();
        }
        p.run(2);
        went += h.host.lobby().count() == 2 && who[0]->company() == 1;
    }
    std::printf("  %d of %d times\n", went, n);
    CHECK(went == n);
}

// v1.0.6 A game that is on stays on the lists: people come into it by hand and by Quick Match, whatever their routers, until
// its finale begins.
TEST(a_game_that_is_on_is_joined_until_its_finale) {
    int by_hand = 0, by_button = 0, late = 0;
    double longest = 0;
    const int n = 24;
    for (int i = 0; i < n; ++i) {
        Party p(3, 2, 0, 7000 + static_cast<uint64_t>(i));
        auto& h = p.player(0x50010203u, false, i % 3 ? Router::ByPort : Router::Open, 27015);
        h.open_lobby("Bill", 77, 5);
        p.run(4);
        net::Start st;
        strcpy(st.map, "c8m1_apartment");
        strcpy(st.mode, "coop");
        h.host.start_game(st);
        h.host.let_in(true);
        h.playing = true;
        p.run(5);
        auto& g = p.player(0x5B0A0B0Cu, false, Router::ByPort, 28000);
        g.open_list(static_cast<uint64_t>(i) + 9);
        const double t = p.until(30, [&] { return g.list.games().size() == 1; });
        longest = fmax(longest, t);
        const bool seen = t >= 0 && g.list.games()[0].info.state == net::LobbyState::InGame;
        by_hand += seen && g.join();
        std::vector<std::unique_ptr<Presser>> who;
        who.push_back(std::make_unique<Presser>(p, 0x5D0A0B0Cu, static_cast<uint64_t>(i) + 50));
        press_all(p, who, {0});
        by_button += h.host.lobby().count() == 3 && who[0]->company() == 2 && who[0]->lobbies == 0;
        // The finale: the lists say so, nobody is let in, and Quick Match opens a lobby of its own.
        h.host.lobby().state = net::LobbyState::Finale;
        h.host.lobby_changed();
        who.push_back(std::make_unique<Presser>(p, 0x5E0A0B0Cu, static_cast<uint64_t>(i) + 90));
        auto& l = p.player(0x5F0A0B0Cu, false, Router::ByPort, 28001);
        l.open_list(static_cast<uint64_t>(i) + 19);
        p.run(6);
        for (const auto& game : l.list.games()) late += game.info.state != net::LobbyState::Finale;
        who[1]->press();
        while (who[1]->q.on() && p.s.net.now < 200) {
            p.step();
            who[1]->step();
        }
        late += h.host.lobby().count() != 3 || who[1]->lobbies != 1;
        CHECK(p.errors() == 0);
    }
    std::printf("  by hand %d, by Quick Match %d of %d, on the list after %.1f s at most; %d came into a finale\n", by_hand, by_button, n, longest, late);
    CHECK(by_hand == n && by_button == n && late == 0 && longest < 8);
}

TEST(quick_match_gives_up_on_one_it_cannot_reach) {
    // Two whose routers don't let them come together: each ends up in a lobby of their own, for others to join.
    for (int i = 0; i < 6; ++i) {
        Party p(3, 2, 0, 4000 + static_cast<uint64_t>(i));
        std::vector<std::unique_ptr<Presser>> who;
        who.push_back(std::make_unique<Presser>(p, 0x5B0A0B0Cu, static_cast<uint64_t>(i) + 1, true));
        who.push_back(std::make_unique<Presser>(p, 0x5C0A0B0Cu, static_cast<uint64_t>(i) + 9, true));
        press_all(p, who, {0, i * 0.4}, 120);
        for (auto& w : who) {
            CHECK(!w->q.on() && w->me.hosting && w->lobbies <= 3);
            CHECK(w->settled - w->pressed < 60);
        }
        p.run(3);
        CHECK(who[0]->me.onl.meet().shown() == 3 && who[1]->me.onl.meet().shown() == 3 && p.errors() == 0);
    }
}

// ---- v1.0.3 invites by name ----

TEST(a_friend_is_invited_by_name_to_a_private_lobby) {
    using Word = net::Meet::Word;
    CHECK(net::Meet::plain_name("  Louis_99 ") == "louis_99" && net::Meet::plain_name("   ").empty() && net::Meet::plain_name("a\nb").empty());
    CHECK(net::Meet::plain_name(std::string(40, 'x')).empty());
    const Router::Filter f[3] = {Router::Open, Router::ByAddress, Router::ByPort};
    double worst = 0, worst_in = 0;
    for (int hv = 0; hv < 2; ++hv)
        for (int hf = 0; hf < 3; ++hf)
            for (int gv = 0; gv < 2; ++gv)
                for (int gf = 0; gf < 3; ++gf) {
                    if ((hv && !hf) || (gv && !gf)) continue;
                    Party p(4, 2, 0, static_cast<uint64_t>(hv * 27 + hf * 9 + gv * 3 + gf + 1));
                    auto& h = p.player(0x50010203u, hv, f[hf], 27015);
                    auto& g = p.player(0x5B0A0B0Cu, gv, f[gf], 50001);
                    auto& other = p.player(0x5C0A0B0Cu, false, Router::Open, 50002);
                    auto& nosy = p.player(0x5D0A0B0Cu, false, Router::Open, 50003);
                    g.listen("Louis_99", 5);
                    other.listen("Louis_9", 6);
                    h.open_private("Zoey", 777, 1);
                    nosy.open_list(7);
                    p.run(8);
                    CHECK(g.got.empty() && h.onl.meet().up() == 4 && g.ear.up() == 2);
                    CHECK(h.onl.meet().invited("louis_99") == Word::None && !h.onl.invites().invite("  "));
                    CHECK(h.onl.invites().invite(" louis_99") && h.onl.meet().invited("LOUIS_99") == Word::Sent);
                    const double t = p.until(5, [&] { return !g.got.empty(); });
                    CHECK(t >= 0 && !strcmp(g.got[0].info.host_name, "Zoey") && g.got[0].info.lobby == 777 && !strcmp(g.got[0].info.map, "c8m1_apartment") && !g.got[0].gone);
                    worst = std::max(worst, t);
                    CHECK(p.until(3, [&] { return h.onl.meet().invited("louis_99") == Word::Has; }) >= 0);
                    CHECK(other.got.empty());
                    const bool can = (!hv && !gv) || (hv && !gv && gf != 2) || (gv && !hv && hf != 2);
                    const double in = g.accept(8);
                    CHECK(can == (in >= 0));
                    if (in >= 0) {
                        worst_in = std::max(worst_in, in);
                        CHECK(g.join());
                        p.run(3);
                        CHECK(h.host.lobby().count() == 2);
                    }
                    // Nobody else: not by the list, not by asking the host's own address.
                    nosy.list.ask(at(0x50010203u, 27015), p.s.net.now, true);
                    p.run(5);
                    CHECK(nosy.list.games().empty() && nosy.onl.meet().games() == 0);
                    CHECK(p.errors() == 0);
                }
    std::printf("  the invite is there after %.1f s at most, and who accepts reaches the lobby after %.1f s at most\n", worst, worst_in);
    CHECK(worst < 1.0 && worst_in < 4.0);
}

TEST(an_invite_waits_and_ends_with_the_lobby) {
    using Word = net::Meet::Word;
    Party p(3, 2);
    p.servers[0]->kind = MessageServer::Dead;
    p.servers[1]->kind = MessageServer::PassesOn;
    auto& h = p.player(0x50010203u, false, Router::ByPort, 27015);
    auto& g = p.player(0x5B0A0B0Cu, false, Router::ByPort, 50001);
    h.open_lobby("Zoey", 777, 1);  // (a public one: inviting works there too)
    p.run(3);
    CHECK(h.onl.invites().invite("Louis"));
    p.run(95);
    CHECK(h.onl.meet().invited("Louis") == Word::Sent);
    g.listen("louis", 5);
    const double t = p.until(20, [&] { return !g.got.empty(); });
    std::printf("  a friend who comes a minute and a half later has it after %.1f s\n", t);
    CHECK(t >= 0 && t < 12);
    p.run(1);
    CHECK(h.onl.meet().invited("Louis") == Word::Has);
    // It goes on being said, so they know that the lobby is there, with who is in it.
    g.got.clear();
    p.run(31);
    CHECK(g.got.size() == 2 && !g.got[1].gone);
    // Once more by the host: the next round.
    const uint8_t round = g.got[1].round;
    CHECK(h.onl.invites().invite("Louis") && h.onl.meet().invited("Louis") == Word::Sent);
    p.run(2);
    CHECK(g.got.back().round == round + 1 && h.onl.meet().invited("Louis") == Word::Has);
    // The lobby closes.
    h.onl.end();
    p.run(1);
    CHECK(g.got.back().gone);
    // Hidden and shown again, the list follows.
    auto& w = p.player(0x5C0A0B0Cu, false, Router::ByPort, 50001);
    w.open_list(9);
    h.open_lobby("Zoey", 778, 2);
    p.run(4);
    CHECK(w.onl.meet().games() == 1);
    h.onl.invites().hide(true);
    p.run(1);
    CHECK(w.onl.meet().games() == 0);
    p.run(60);
    CHECK(w.onl.meet().games() == 0);
    h.onl.invites().hide(false);
    p.run(2);
    CHECK(w.onl.meet().games() == 1);
    // Eight at most.
    int n = 0;
    for (int i = 0; i < 20; ++i) n += h.onl.invites().invite("friend" + std::to_string(i));
    CHECK(n == static_cast<int>(net::Meet::kGuests));
    CHECK(p.errors() == 0);
}

TEST(invites_say_nothing_to_strangers_and_bad_ones_do_no_harm) {
    Party p(2, 2);
    auto& h = p.player(0x50010203u, false, Router::ByPort, 27015);
    auto& g = p.player(0x5B0A0B0Cu, false, Router::ByPort, 50001);
    h.open_private("Zoey", 777, 1);
    g.listen("Louis_99", 5);
    p.run(2);
    CHECK(h.onl.invites().invite("Louis_99"));
    p.run(120);
    std::string box, call, has;
    std::set<std::string> heads;
    for (auto& m : p.servers)
        for (const auto& a : m->all) {
            for (const char* word : {"ouis", "oey", "apartment", "coop"}) CHECK(a.first.find(word) == std::string::npos && a.second.find(word) == std::string::npos);
            if (a.first[11] == 'i') box = a.first, call = a.second;
            if (a.first[11] == 'h') has = a.first;
            if (&m == &p.servers[0]) CHECK(a.first[11] == 'q' || heads.insert(a.second.substr(0, 38)).second);
        }
    CHECK(!box.empty() && !has.empty());
    // Junk and mangled ones where the friend listens, and in the host's letters.
    Rng r{7};
    g.got.clear();
    const std::string key = call.substr(2, 32);
    for (int i = 0; i < 30 * 60; ++i) {
        for (int k = 0; k < 4; ++k) {
            std::string s = call;
            if (r.below(2)) {
                s.clear();
                for (uint32_t n = r.below(400); n; --n) s += static_cast<char>(r.next());
                if (s.size() > 2) s[0] = 1, s[1] = static_cast<char>(3 + r.below(2));
            } else {
                s[r.below(static_cast<uint32_t>(s.size()))] ^= static_cast<char>(1 + r.below(255));
                if (r.below(3) == 0) s.resize(r.below(static_cast<uint32_t>(s.size())));
            }
            p.servers[r.below(2)]->publish(r.below(3) ? box : has, s, false, 0);
        }
        p.step();
    }
    for (const auto& v : g.got) CHECK(std::string(reinterpret_cast<const char*>(v.key), 32) == key && v.info.lobby == 777);
    CHECK(g.got.size() >= 3 && h.onl.meet().people() == 0);
    // Somebody who knows the name and is a nuisance: a new host every tenth of a second. They come in, but only so many
    // are answered, and the friend's own invite still gets through.
    std::vector<std::unique_ptr<net::Meet>> many;
    HomeDialer d;
    d.net = &p.s.net;
    for (auto& m : p.servers) d.servers.push_back(m.get());
    HomeSocket sock(g.r, 50009);
    const int before = p.servers[0]->published;
    g.got.clear();
    for (int i = 0; i < 300; ++i) {
        many.push_back(std::make_unique<net::Meet>());
        many.back()->start(net::Meet::Role::Host, &sock, &d, Secret(static_cast<uint64_t>(1000 + i)).b, false, p.s.net.now);
        many.back()->server(p.servers[0]->me);
        net::Info info = h.host.info();
        info.lobby = static_cast<uint32_t>(5000 + i);
        many.back()->offer(info);
        many.back()->hide(true);
        CHECK(many.back()->invite("louis_99"));
        for (int k = 0; k < 3; ++k) {
            for (size_t m = many.size() > 20 ? many.size() - 20 : 0; m < many.size(); ++m) many[m]->update(p.s.net.now, nullptr);
            p.step();
        }
    }
    std::set<uint32_t> lobbies;
    for (const auto& v : g.got) lobbies.insert(v.info.lobby);
    std::printf("  300 strangers in 30 s: %d invites seen, %d messages in all\n", static_cast<int>(lobbies.size()), p.servers[0]->published - before);
    CHECK(lobbies.count(777) == 1 && lobbies.size() > 200);
    for (auto& m : many) m->stop();
    CHECK(p.errors() == 0);
}

TEST(nobody_else_can_read_the_addresses) {
    Party p(2, 2);
    auto& h = p.player(0x50010203u, true, Router::ByAddress, 27015);
    auto& g = p.player(0x5B0A0B0Cu, false, Router::Open, 50001);
    h.open_lobby("Zoey", 777, 1);
    g.open_list(2);
    CHECK(p.until(10, [&] { return !g.list.games().empty(); }) >= 0);
    p.run(60);
    int messages = 0;
    for (auto& m : p.servers)
        for (const auto& a : m->all) {
            ++messages;
            for (const uint32_t ip : {0x50010203u, 0x5B0A0B0Cu, 0xC0A80002u}) {
                const std::string be = {static_cast<char>(ip >> 24), static_cast<char>(ip >> 16), static_cast<char>(ip >> 8), static_cast<char>(ip)};
                const std::string le(be.rbegin(), be.rend());
                CHECK(a.first.find(be) == std::string::npos && a.second.find(be) == std::string::npos && a.second.find(le) == std::string::npos);
            }
        }
    CHECK(messages > 4);
    // Letters never repeat a number under the same key.
    std::set<std::string> heads;
    for (const auto& a : p.servers[0]->all)
        if (a.first[11] == 'h' || a.first[11] == 's') CHECK(heads.insert(a.second.substr(0, 38)).second);
    CHECK(!heads.empty());
}

TEST(a_crowd_and_a_vandal_stay_within_their_limits) {
    Party p(2, 2);
    auto& h = p.player(0x50010203u, false, Router::ByPort, 27015);
    h.open_lobby("Zoey", 777, 1);
    p.run(3);
    // Quiet company: what one lobby costs the servers in ten minutes.
    const int before = p.servers[0]->published;
    p.run(600);
    std::printf("  a lobby: %d messages in ten minutes at each server", p.servers[0]->published - before);
    CHECK(p.servers[0]->published - before <= 22);
    // Twelve look at once.
    for (int i = 0; i < 12; ++i) p.player(0x60000001u + static_cast<uint32_t>(i) * 0x10101u, false, Router::ByPort, 50001).open_list(static_cast<uint64_t>(100 + i));
    double t = p.until(20, [&] {
        for (size_t i = 1; i < p.players.size(); ++i)
            if (p.players[i]->list.games().empty()) return false;
        return true;
    });
    std::printf(", twelve at once all see it after %.1f s\n", t);
    CHECK(t >= 0 && t < 5 && h.onl.meet().people() == 12);
    // Garbage under the host's name and in the list, as fast as the servers pass it on.
    Rng g{7};
    const std::string door = "l4d2vita/1/h/" + p.servers[0]->kept.begin()->first.substr(13);
    const std::string real = p.servers[0]->kept.begin()->second.data;
    for (int i = 0; i < 30 * 30; ++i) {
        for (int k = 0; k < 6; ++k) {
            std::string junk;
            for (uint32_t n = g.below(120); n; --n) junk += static_cast<char>(g.next());
            if (junk.size() > 40 && g.below(2)) junk[0] = 1, junk[1] = 1;  // looks like a letter
            p.servers[g.below(2)]->publish(door, junk, false, 0);
            std::string name;
            for (int c = 0; c < 32; ++c) name += "0123456789abcdef"[g.below(16)];
            std::string list = g.below(2) ? junk : real;
            if (!list.empty() && g.below(2)) list[g.below(static_cast<uint32_t>(list.size()))] ^= 4;
            p.servers[g.below(2)]->publish("l4d2vita/1/g/" + name, list, true, p.s.net.now + 60);
        }
        p.step();
    }
    int see = 0;
    for (size_t i = 1; i < p.players.size(); ++i) see += !p.players[i]->list.games().empty();
    CHECK(see == 12);
    CHECK(p.players[1]->onl.meet().games() <= 64);
    CHECK(h.onl.meet().people() <= 64);
    CHECK(p.errors() == 0);
}

TEST(what_a_broken_server_sends_never_breaks_anything) {
    int met = 0, sessions = 0;
    for (uint64_t seed = 1; seed <= 12; ++seed) {
        Party p(3, 2, 0, seed * 13);
        auto& h = p.player(0x50010203u, false, Router::ByPort, 27015);
        auto& g = p.player(0x5B0A0B0Cu, false, Router::ByPort, 50001);
        Rng r{seed};
        for (int k = 0; k < 2; ++k)  // the third one is sound
            p.servers[static_cast<size_t>(k)]->mangle = [&r](std::string* s) {
                if (s->empty() || r.below(4)) return;
                const size_t where = r.below(static_cast<uint32_t>(s->size()));
                switch (r.below(5)) {
                    case 0: (*s)[where] = static_cast<char>(r.next()); break;
                    case 1: s->resize(where); break;
                    case 2: s->insert(where, 1, static_cast<char>(r.next())); break;
                    case 3: s->insert(where, s->substr(0, where)); break;
                    default: (*s)[std::min<size_t>(where, 4)] = static_cast<char>(0xFF); break;
                }
            };
        h.open_lobby("Zoey", 777, seed);
        g.open_list(seed + 100);
        p.run(60);
        met += !g.list.games().empty() && !strcmp(g.list.games()[0].info.host_name, "Zoey");
        for (auto& m : p.servers) sessions += m->greetings;
        CHECK(p.errors() == 0);
    }
    std::printf("  %d of 12 met all the same, %d connections\n", met, sessions);
    CHECK(met == 12);
}

TEST(a_mirror_only_counts_when_it_was_asked) {
    Party p(1, 1);
    auto& h = p.player(0x50010203u, false, Router::Open, 27015);
    p.mirrors[0]->dead = true;
    h.open_lobby("Zoey", 777, 1);
    p.run(1);
    Rng r{3};
    for (int i = 0; i < 5000; ++i) {  // answers with any number, from the mirror's address and from others
        std::string s("\x01\x01\x00\x0c\x21\x12\xA4\x42", 8);
        for (int k = 0; k < 12; ++k) s += static_cast<char>(r.next());
        s += std::string("\x00\x01\x00\x08\x00\x01\x30\x39\x61\x01\x01\x01", 12);
        if (r.below(3) == 0) s.resize(r.below(static_cast<uint32_t>(s.size())));
        h.socket.inbox.push_back({i & 1 ? p.mirrors[0]->me : at(0x62000001u, 3478), s});
    }
    p.run(1);
    CHECK(!h.onl.meet().found_self());
    p.mirrors[0]->dead = false;
    p.run(11);
    CHECK(h.onl.meet().found_self() && !h.onl.strict());
}

TEST_MAIN()

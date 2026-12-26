// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.67.0 a client of the BitTorrent DHT: a public table spread over millions of computers, in which anyone can
// note under a key of 20 bytes "it can be had at my address", and read who else has (BEP 5). Online games are
// found through it (net/online.h), so no server of ours has to run anywhere. [Ours]; [BEP n]: what
// bittorrent.org/beps/bep_00nn.html lays down.
//
// A client only. It says so in every request ([BEP 43] "ro"), so the others don't ask it anything, and it answers
// nothing. It keeps up to two keys. Each is looked up: the nodes whose ids lie closest to the key (their XOR) are
// asked, name closer ones, and so on until the eight closest have answered. Those hold what is noted under the key;
// they are told our address, asked again now and then, or both.
//
// What comes in is checked: only answers to our own requests count (a random number of 32 bits and the address
// asked must both match), addresses nobody on the internet can have are refused, and so are ports below 1024, so
// nobody can use us to bother well-known services. Lists are capped, requests are at most 20 a second.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <vector>

#include "socket.h"

namespace net {

struct DhtId {
    uint8_t b[20] = {};
    bool operator==(const DhtId& o) const { return memcmp(b, o.b, sizeof b) == 0; }
};

// [BEP 42] the part of a node's id that goes with its address on the internet: the first 21 bits and the last byte.
void dht_id_for(uint32_t ip, uint8_t rand, DhtId* id);

class Dht {
public:
    static constexpr int kTopics = 2;
    static constexpr int kClosest = 8;   // [BEP 5] K: as many nodes hold a key
    static constexpr int kTokenMax = 40;  // [Ours] a longer token than this is not kept (4 to 20 bytes are usual)

    // `anywhere`: addresses of a home network and of this machine count too (for tests).
    void start(Socket* out, uint64_t seed, bool anywhere, double now);
    void stop() { out_ = nullptr; }
    bool on() const { return out_ != nullptr; }
    // A node to ask first. `guide`: one of the well-known computers that only name others: it is asked for nodes
    // (find_node, which each of them answers) and never told anything.
    void begin_at(const Address& node, bool guide = false);
    // Looks after key `i` from now on. `announce`: its nodes are told that it can be had here; `poll`: seconds
    // between asking them again who else said so (0: only when the key is looked up).
    void topic(int i, const DhtId& key, bool announce, double poll, double now);
    void update(double now);
    // One received packet: true if it is one of the DHT's (then it is dealt with).
    bool packet(const Address& from, const uint8_t* p, size_t n, double now);
    // An address noted under a key, as they come in; the same ones come again and again.
    bool next(int* topic, Address* at);

    // How it goes.
    int answers() const { return answers_; }
    bool found_nodes(int i) const { return topics_[i].keep_n > 0; }  // the key was looked up
    int told(int i) const;                                          // nodes that have noted our address
    // How the router shows us to others ([BEP 42] "ip"): the same address to everybody, or one for each.
    enum class Router : uint8_t { Unknown, Same, Varies };
    Router router() const;
    int good(Address* out, int cap) const;  // nodes that answered, to begin at the next time
    uint32_t sent() const { return sent_; }

private:
    struct Node {
        enum State : uint8_t { New, Asked, Answered, Gone };
        DhtId id;
        Address at;
        State state = New;
        bool named = false;  // its id is known; a place to begin at gets its name with its first answer
        bool guide = false;
        uint8_t token_n = 0, token[kTokenMax] = {};
        double asked = 0;
    };
    struct Keeper {  // one of the eight
        Node node;
        double next = 0, tell = 0;
        uint8_t missed = 0, tries = 0;
        bool told = false;
    };
    struct Topic {
        bool on = false, announce = false, searching = false;
        DhtId key;
        double poll = 0, next = 0;
        std::vector<Node> pool;  // the search under way, the closest first
        Keeper keep[kClosest];
        int keep_n = 0;
        uint8_t thin = 0;        // v1.0.1 lookups in a row that found fewer than eight
    };
    enum Kind : uint8_t { Search, Poll, Tell };
    struct Request {
        bool used = false;
        Kind kind = Search;
        uint8_t topic = 0;
        uint32_t t = 0;
        Address to;
        double at = 0;
    };
    struct Good {
        DhtId id;
        Address at;
    };
    struct Seen {  // our address as a node sees it
        Address by, me;
    };

    uint32_t random();
    bool fit(const Address& a) const { return anywhere_ ? a.valid() && !a.adhoc : on_internet(a); }
    bool same_place(const Address& a, const Address& b) const { return a.ip == b.ip && (!anywhere_ || a.port == b.port); }
    bool closer(const DhtId& key, const DhtId& a, const DhtId& b) const;
    void offer(Topic& t, const DhtId* id, const Address& at, bool guide = false);
    void begin_search(Topic& t);
    Node* give_name(Topic& t, Node* n, const DhtId& id);
    void step(int i, double now);
    void look_after(int i, double now);
    bool ask(int i, Kind k, const Node& to, double now);
    void seen_as(const Address& by, const Address& me);
    void remember(const DhtId& id, const Address& at);

    Socket* out_ = nullptr;
    bool anywhere_ = false;
    uint64_t rng_ = 1;
    DhtId id_;
    uint32_t id_ip_ = 0;  // the address id_ goes with
    Topic topics_[kTopics];
    Request requests_[64];
    struct Start {
        Address at;
        bool guide = false;
    };
    std::vector<Start> begin_;
    std::vector<Good> good_;    // nodes that answered lately
    std::vector<std::pair<int, Address>> found_;
    size_t found_read_ = 0;
    Seen seen_[8];
    int seen_n_ = 0, seen_at_ = 0;
    int answers_ = 0;
    uint32_t sent_ = 0;
    float allow_ = 0;
    double last_ = 0;
};

}  // namespace net

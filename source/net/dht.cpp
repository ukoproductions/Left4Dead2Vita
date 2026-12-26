// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See dht.h.
#include "dht.h"

#include <algorithm>

#include "bencode.h"

namespace net {

namespace {

constexpr int kWide = 5;             // [Ours] requests of a search under way at once
constexpr double kSlow = 0.8;        // [Ours] a node that takes longer no longer holds a search up...
constexpr double kGivenUp = 3.0;     // ... and after this it is taken for gone
constexpr double kAgain = 5.0;       // [Ours] a search that found nobody is done over after this
constexpr double kRenew = 300.0;     // [Ours] a key is looked up (and noted) again; [BEP 5] tokens last ten minutes
constexpr double kRenewPoll = 120.0;  // ... one that is asked for more often: whoever holds it may have changed
constexpr size_t kPool = 48, kGood = 64, kFound = 256, kBegin = 48;
constexpr float kRate = 20.f, kBurst = 12.f;  // [Ours] requests a second, and at once

uint64_t splitmix(uint64_t* s) {
    uint64_t z = (*s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

// [BEP 5] "compact" addresses: four bytes and the port, both the big end first.
Address compact(const uint8_t* p) {
    Address a;
    a.ip = static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
    a.port = static_cast<uint16_t>(p[4] << 8 | p[5]);
    return a;
}

uint32_t crc32c(const uint8_t* p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0x82F63B78u & (0u - (c & 1u)));
    }
    return ~c;
}

}  // namespace

void dht_id_for(uint32_t ip, uint8_t rand, DhtId* id) {
    const uint32_t v = (ip & 0x030F3FFFu) | static_cast<uint32_t>(rand & 7) << 29;
    const uint8_t be[4] = {static_cast<uint8_t>(v >> 24), static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v)};
    const uint32_t c = crc32c(be, 4);
    id->b[0] = static_cast<uint8_t>(c >> 24);
    id->b[1] = static_cast<uint8_t>(c >> 16);
    id->b[2] = static_cast<uint8_t>(((c >> 8) & 0xF8) | (id->b[2] & 7));
    id->b[19] = rand;
}

uint32_t Dht::random() { return static_cast<uint32_t>(splitmix(&rng_) >> 16); }

void Dht::start(Socket* out, uint64_t seed, bool anywhere, double now) {
    *this = Dht();
    out_ = out;
    anywhere_ = anywhere;
    rng_ = seed;
    for (uint8_t& b : id_.b) b = static_cast<uint8_t>(random());
    allow_ = kBurst;
    last_ = now;
}

void Dht::begin_at(const Address& node, bool guide) {
    if (!fit(node) || begin_.size() >= kBegin) return;
    for (const Start& a : begin_)
        if (a.at == node) return;
    Start b;
    b.at = node;
    b.guide = guide;
    begin_.push_back(b);
    // A search that has nobody to ask yet can go on at once.
    for (Topic& t : topics_)
        if (t.searching) offer(t, nullptr, node, guide);
}

void Dht::topic(int i, const DhtId& key, bool announce, double poll, double now) {
    if (i < 0 || i >= kTopics) return;
    Topic& t = topics_[i];
    t = Topic();
    t.on = true;
    t.key = key;
    t.announce = announce;
    t.poll = poll;
    t.next = now;
}

bool Dht::closer(const DhtId& key, const DhtId& a, const DhtId& b) const {
    for (int k = 0; k < 20; ++k) {
        const uint8_t x = a.b[k] ^ key.b[k], y = b.b[k] ^ key.b[k];
        if (x != y) return x < y;
    }
    return false;
}

// Somebody to ask for a key: in its place by distance, those without a name last.
void Dht::offer(Topic& t, const DhtId* id, const Address& at, bool guide) {
    if (!fit(at) || (id && *id == id_)) return;
    for (Node& n : t.pool)
        if (same_place(n.at, at)) {  // [Ours] one for each computer: nobody gets several places
            // Known from the last time, and now somebody says its name: it is asked in its turn.
            if (id && !n.named && !n.guide && n.at == at) give_name(t, &n, *id);
            return;
        }
    Node n;
    n.at = at;
    n.guide = guide;
    if (id) n.id = *id, n.named = true;
    size_t k = t.pool.size();
    if (id)
        while (k > 0 && (!t.pool[k - 1].named || closer(t.key, *id, t.pool[k - 1].id))) --k;
    if (t.pool.size() >= kPool) {
        // The farthest that has not been asked makes room, if this one is closer.
        size_t w = t.pool.size();
        while (w > k && t.pool[w - 1].state != Node::New && t.pool[w - 1].state != Node::Gone) --w;
        if (w <= k) return;
        t.pool.erase(t.pool.begin() + static_cast<long>(w - 1));
    }
    t.pool.insert(t.pool.begin() + static_cast<long>(k), n);
}

// A place to begin at has a name now, or another one than somebody said: it goes where that belongs. Those kept from
// the last time are often the very ones that hold the key.
Dht::Node* Dht::give_name(Topic& t, Node* n, const DhtId& id) {
    Node m = *n;
    m.id = id;
    m.named = true;
    t.pool.erase(t.pool.begin() + (n - t.pool.data()));
    size_t k = t.pool.size();
    while (k > 0 && (!t.pool[k - 1].named || closer(t.key, id, t.pool[k - 1].id))) --k;
    t.pool.insert(t.pool.begin() + static_cast<long>(k), m);
    return &t.pool[k];
}

void Dht::begin_search(Topic& t) {
    t.searching = true;
    t.pool.clear();
    for (int k = 0; k < t.keep_n; ++k) offer(t, &t.keep[k].node.id, t.keep[k].node.at);
    for (const Good& g : good_) offer(t, &g.id, g.at);
    for (const Start& a : begin_) offer(t, nullptr, a.at, a.guide);
}

bool Dht::ask(int i, Kind kind, const Node& to, double now) {
    if (allow_ < 1.f || !out_) return false;
    Request* q = nullptr;
    for (Request& r : requests_)
        if (!r.used) {
            q = &r;
            break;
        }
    if (!q) return false;
    q->used = true;
    q->kind = kind;
    q->topic = static_cast<uint8_t>(i);
    q->t = random();
    q->to = to.at;
    q->at = now;
    uint8_t buf[320];
    ben::Out o(buf, sizeof buf);
    const Topic& t = topics_[i];
    const uint8_t id4[4] = {static_cast<uint8_t>(q->t >> 24), static_cast<uint8_t>(q->t >> 16), static_cast<uint8_t>(q->t >> 8), static_cast<uint8_t>(q->t)};
    o.raw("d1:ad2:id");
    o.str(id_.b, sizeof id_.b);
    if (kind == Tell) o.raw("12:implied_porti1e");  // [BEP 5] the port it comes from: a router may have changed it
    o.raw(to.guide ? "6:target" : "9:info_hash");
    o.str(t.key.b, sizeof t.key.b);
    if (kind == Tell) {
        o.raw("4:porti");
        char port[8];
        size_t k = sizeof port;
        for (unsigned v = out_->local().port; k && (v || k == sizeof port); v /= 10) port[--k] = static_cast<char>('0' + v % 10);
        char text[9] = {};
        memcpy(text, port + k, sizeof port - k);
        o.raw(text);
        o.raw("e5:token");
        o.str(to.token, to.token_n);
        o.raw("e1:q13:announce_peer");
    } else {
        o.raw(to.guide ? "e1:q9:find_node" : "e1:q9:get_peers");
    }
    o.raw("2:roi1e1:t");
    o.str(id4, sizeof id4);
    o.raw("1:y1:qe");
    if (o.ok()) out_->send(to.at, buf, o.size());
    allow_ -= 1.f;
    ++sent_;
    return true;
}

// A search goes on: the closest that nobody has asked yet are asked, a few at once.
void Dht::step(int i, double now) {
    Topic& t = topics_[i];
    int busy = 0;
    bool waits = false;
    for (Node& n : t.pool) {
        if (n.state != Node::Asked) continue;
        if (now - n.asked > kGivenUp) {
            n.state = Node::Gone;
            continue;
        }
        waits = true;
        busy += now - n.asked < kSlow;
    }
    // Nobody has answered yet: the places to begin at come first, whatever else is known from the last time.
    if (answers_ == 0)
        for (Node& n : t.pool)
            if (!n.named && n.state == Node::New && ask(i, Search, n, now)) n.state = Node::Asked, n.asked = now, waits = true;
    int places = 0;
    bool open = false;
    for (Node& n : t.pool) {
        if (places >= kClosest) break;
        if (n.state == Node::Gone) continue;
        if (n.state == Node::Answered) {
            places += n.named;
            continue;
        }
        if (n.state == Node::New) {
            open = true;
            if (busy >= kWide || !ask(i, Search, n, now)) break;
            n.state = Node::Asked;
            n.asked = now;
            ++busy;
        }
        if (now - n.asked < kSlow) open = true, ++places;
    }
    if (open || (places < kClosest && waits)) return;
    // The eight closest have answered (or all there are).
    Keeper old[kClosest];
    const int old_n = t.keep_n;
    for (int k = 0; k < old_n; ++k) old[k] = t.keep[k];
    t.keep_n = 0;
    for (const Node& n : t.pool) {
        if (t.keep_n >= kClosest) break;
        if (n.state != Node::Answered || !n.named) continue;
        Keeper k;
        k.node = n;
        k.next = now + t.poll * (t.keep_n + 1) / kClosest;  // one after another, not all at once
        k.tell = now;
        t.keep[t.keep_n++] = k;
    }
    if (!t.keep_n)
        for (int k = 0; k < old_n; ++k) t.keep[t.keep_n++] = old[k];  // better than none
    // v1.0.1 fewer than eight: answers were lost, and the others may have found other places. Looked up again soon,
    // then less and less often (perhaps there are no more).
    const double whole = t.poll > 0 ? kRenewPoll : kRenew;
    t.thin = t.keep_n >= kClosest ? 0 : t.keep_n && t.thin < 8 ? static_cast<uint8_t>(t.thin + 1) : t.thin;
    t.next = now + (!t.keep_n ? kAgain : t.thin ? std::min(whole, kAgain * (1 << (t.thin - 1))) : whole);
    t.searching = false;
    t.pool.clear();
}

// Those that hold a key: told our address, asked again who else is there.
void Dht::look_after(int i, double now) {
    Topic& t = topics_[i];
    for (int k = 0; k < t.keep_n;) {
        Keeper& h = t.keep[k];
        if (h.missed >= 3) {
            for (int m = k; m + 1 < t.keep_n; ++m) t.keep[m] = t.keep[m + 1];
            if (--t.keep_n < kClosest / 2 && t.next > now + kAgain) t.next = now + kAgain;
            continue;
        }
        if (t.announce && !h.told && h.tries < 3 && h.node.token_n && now >= h.tell && ask(i, Tell, h.node, now)) {
            ++h.tries;
            h.tell = now + 2.0;
        }
        if (t.poll > 0 && now >= h.next && ask(i, Poll, h.node, now)) h.next = now + t.poll;
        ++k;
    }
}

void Dht::update(double now) {
    if (!out_) return;
    allow_ += static_cast<float>(now - last_) * kRate;
    if (allow_ > kBurst) allow_ = kBurst;
    last_ = now;
    for (Request& r : requests_) {
        if (!r.used || now - r.at <= kGivenUp) continue;
        r.used = false;
        Topic& t = topics_[r.topic];
        if (r.kind == Poll)
            for (int k = 0; k < t.keep_n; ++k)
                if (t.keep[k].node.at == r.to) ++t.keep[k].missed;
    }
    for (int i = 0; i < kTopics; ++i) {
        Topic& t = topics_[i];
        if (!t.on) continue;
        if (!t.searching && now >= t.next) begin_search(t);
        if (t.searching) step(i, now);
        look_after(i, now);
    }
}

bool Dht::next(int* topic, Address* at) {
    if (found_read_ >= found_.size()) {
        found_.clear();
        found_read_ = 0;
        return false;
    }
    *topic = found_[found_read_].first;
    *at = found_[found_read_++].second;
    return true;
}

bool Dht::packet(const Address& from, const uint8_t* p, size_t n, double now) {
    (void)now;
    if (!n || p[0] != 'd') return false;
    if (!out_) return true;
    ben::Item top, v, r;
    const uint8_t* at = p;
    if (!ben::read(at, p + n, &top) || !ben::find(top, "t", &v) || v.type != ben::Item::Str || v.n != 4) return true;
    const uint32_t id4 = static_cast<uint32_t>(v.p[0]) << 24 | static_cast<uint32_t>(v.p[1]) << 16 | static_cast<uint32_t>(v.p[2]) << 8 | v.p[3];
    Request* q = nullptr;
    for (Request& k : requests_)
        if (k.used && k.t == id4 && k.to == from) q = &k;
    if (!q || !ben::find(top, "y", &v)) return true;  // not an answer to anything we asked there
    Topic& t = topics_[q->topic];
    Node* node = nullptr;
    Keeper* keeper = nullptr;
    if (q->kind == Search) {
        for (Node& k : t.pool)
            if (k.at == from) node = &k;
    } else {
        for (int k = 0; k < t.keep_n; ++k)
            if (t.keep[k].node.at == from) keeper = &t.keep[k];
    }
    const bool refused = v.is("e");
    if (!refused && !v.is("r")) return true;
    const Kind kind = q->kind;
    const int topic = q->topic;
    q->used = false;
    DhtId id;
    const bool fine = !refused && ben::find(top, "r", &r) && r.type == ben::Item::Dict && ben::find(r, "id", &v) && v.type == ben::Item::Str && v.n == sizeof id.b;
    if (fine) memcpy(id.b, v.p, sizeof id.b);
    if (!fine) {
        if (node) node->state = Node::Gone;
        if (keeper && kind == Poll) ++keeper->missed;
        return true;
    }
    ++answers_;
    remember(id, from);
    if (ben::find(top, "ip", &v) && v.type == ben::Item::Str && v.n == 6) seen_as(from, compact(v.p));
    // Its own word for its name counts: otherwise one liar could shut out others by naming them wrongly.
    if (node && !node->guide && (!node->named || !(node->id == id))) node = give_name(t, node, id);
    if (node) node->state = Node::Answered;
    if (keeper) keeper->missed = 0;
    if (kind == Tell) {
        if (keeper) keeper->told = true;
        return true;
    }
    if (ben::find(r, "token", &v) && v.type == ben::Item::Str && v.n && v.n <= kTokenMax) {
        Node* k = node ? node : keeper ? &keeper->node : nullptr;
        if (k) memcpy(k->token, v.p, v.n), k->token_n = static_cast<uint8_t>(v.n);
    }
    if (ben::find(r, "values", &v) && v.type == ben::Item::List) {
        const uint8_t* e = v.p;
        ben::Item one;
        for (int k = 0; k < 100 && ben::read(e, v.p + v.n, &one); ++k) {
            if (one.type != ben::Item::Str || one.n != 6) continue;
            const Address a = compact(one.p);
            if (fit(a) && found_.size() < kFound) found_.push_back({topic, a});
        }
    }
    if (node && t.searching && ben::find(r, "nodes", &v) && v.type == ben::Item::Str) {
        for (size_t k = 0; k + 26 <= v.n && k < 26 * 16; k += 26) {
            DhtId nid;
            memcpy(nid.b, v.p + k, sizeof nid.b);
            offer(t, &nid, compact(v.p + k + 20));  // `node` is not to be used after this
        }
    }
    return true;
}

void Dht::remember(const DhtId& id, const Address& at) {
    for (Good& g : good_)
        if (same_place(g.at, at)) {
            g.id = id;
            return;
        }
    if (good_.size() >= kGood) good_.erase(good_.begin() + static_cast<long>(random() % kGood));
    Good g;
    g.id = id;
    g.at = at;
    good_.push_back(g);
}

int Dht::good(Address* out, int cap) const {
    int n = 0;
    for (size_t k = good_.size(); k > 0 && n < cap; --k) out[n++] = good_[k - 1].at;
    return n;
}

int Dht::told(int i) const {
    int n = 0;
    if (i >= 0 && i < kTopics)
        for (int k = 0; k < topics_[i].keep_n; ++k) n += topics_[i].keep[k].told;
    return n;
}

void Dht::seen_as(const Address& by, const Address& me) {
    if (!me.valid()) return;
    int k = 0;
    while (k < seen_n_ && !same_place(seen_[k].by, by)) ++k;
    if (k == seen_n_) {
        if (seen_n_ < 8) ++seen_n_;
        else k = seen_at_, seen_at_ = (seen_at_ + 1) % 8;
    }
    seen_[k].by = by;
    seen_[k].me = me;
    // [BEP 42] three that agree: from now on an id that goes with that address (some refuse others).
    int same = 0;
    for (int j = 0; j < seen_n_; ++j) same += seen_[j].me.ip == me.ip;
    if (same >= 3 && me.ip != id_ip_) {
        id_ip_ = me.ip;
        dht_id_for(me.ip, static_cast<uint8_t>(random()), &id_);
    }
}

Dht::Router Dht::router() const {
    if (seen_n_ < 4) return Router::Unknown;
    int most = 0;
    for (int k = 0; k < seen_n_; ++k) {
        int same = 0;
        for (int j = 0; j < seen_n_; ++j) same += seen_[j].me == seen_[k].me;
        if (same > most) most = same;
    }
    return most * 2 > seen_n_ ? Router::Same : Router::Varies;  // one or two may be wrong
}

}  // namespace net

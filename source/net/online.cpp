// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See online.h.
#include "online.h"

#include "protocol.h"

namespace net {

namespace {

constexpr int kHosts = 0, kSeekers = 1;  // the two topics
constexpr double kLook = 4.0;            // [Ours] how often the table is asked who is new
constexpr size_t kPeople = 64;           // [Ours] of those who look, this many are kept in mind...
constexpr double kPatience = 30.0;       // ... each at least this long, so false entries can't make us write to everybody
constexpr float kKnocks = 5.f;           // [Ours] knocks a second, and at once
constexpr double kKeepOpen = 25.0;       // [Est] a router forgets an opening for UDP after 30 s at the earliest
constexpr double kNobody = 20.0;         // [Ours]
constexpr double kFallback = 7.0;        // [Ours] v1.0.1 so long without any message server, and the table is used too

// The two keys: 20 bytes made from what they are for and the protocol (others could not read each other anyway).
DhtId key_of(int topic) {
    static const uint64_t kSecret[2] = {0x4C34443256495441ull, 0x4F4E4C494E45ull};  // no secret at all: a fixed mix
    DhtId id;
    for (uint8_t part = 0; part < 3; ++part) {
        const uint8_t what[4] = {static_cast<uint8_t>(topic), part, static_cast<uint8_t>(kProtocolVersion), static_cast<uint8_t>(kProtocolVersion >> 8)};
        const uint64_t v = siphash24(kSecret, what, sizeof what);
        for (int k = 0; k < 8 && part * 8 + k < 20; ++k) id.b[part * 8 + k] = static_cast<uint8_t>(v >> (8 * k));
    }
    return id;
}

}  // namespace

void Online::carry(Socket* s) {
    s_ = s;
    if (!s) end();
    by_second_.clear();
    second_.reset();
}

void Online::by_second(const Address& a) {
    for (const Address& k : by_second_)
        if (k == a) return;
    if (by_second_.size() >= 32) by_second_.erase(by_second_.begin());  // [Ours]
    by_second_.push_back(a);
}

void Online::begin(Role r, const uint8_t secret[32], bool anywhere, double now) {
    end();
    by_second_.clear();
    second_.reset();
    if (!s_ || r == Role::None) return;
    role_ = r;
    anywhere_ = anywhere;
    memcpy(&seed_, secret, sizeof seed_);
    now_ = since_ = last_ = served_ = now;
    allow_ = kKnocks;
    meet_.start(r == Role::Host ? Meet::Role::Host : Meet::Role::Seeker, s_, dial_, secret, anywhere, now);
    if (!meet_.on()) begin_table(now);
}

void Online::begin_table(double now) {
    table_ = true;
    table_since_ = now;
    dht_.start(s_, seed_, anywhere_, now);
    // A host is noted as one and looks for seekers; a seeker the other way round.
    dht_.topic(kHosts, key_of(kHosts), role_ == Role::Host, role_ == Role::Host ? 0 : kLook, now);
    dht_.topic(kSeekers, key_of(kSeekers), role_ == Role::Seeker, role_ == Role::Seeker ? 0 : kLook, now);
}

void Online::end() {
    meet_.stop();
    dht_.stop();
    table_ = quiet_ = false;
    role_ = Role::None;
    people_.clear();
    knocks_ = 0;
}

int Online::recv(Address* from, uint8_t* buf, size_t cap) {
    if (!s_) return -1;
    uint8_t in[1500];  // the table's answers may be longer than our own packets
    for (int budget = 256; budget > 0; --budget) {
        int n = s_->recv(from, in, sizeof in);
        if (n < 0 && second_) {
            n = second_->recv(from, in, sizeof in);
            if (n >= 0 && !from->adhoc) by_second(*from);  // (its answer goes the same way)
        }
        if (n < 0) return -1;
        if (!from->adhoc && meet_.packet(*from, in, static_cast<size_t>(n), now_)) continue;
        if (!from->adhoc && table_ && dht_.packet(*from, in, static_cast<size_t>(n), now_)) continue;
        if (static_cast<size_t>(n) > cap) continue;
        if (n) memcpy(buf, in, static_cast<size_t>(n));
        return n;
    }
    return -1;
}

Online::State Online::state(double now) const {
    if (role_ == Role::None) return State::Off;
    if (meet_.up()) return State::Up;
    if (!table_) return State::Looking;
    if (role_ == Role::Host ? dht_.told(kHosts) > 0 : dht_.found_nodes(kHosts)) return State::Up;
    return now - table_since_ < kNobody || dht_.answers() ? State::Looking : State::Nobody;
}

void Online::update(double now, Browser* list) {
    now_ = now;
    if (role_ == Role::None || !s_) return;
    meet_.update(now, list);
    if (meet_.wants_second() && !second_ && make_) {
        second_.reset(make_(make_ctx_));
        meet_.second(second_.get());
    }
    for (Address a; meet_.goes_by_second(&a);) by_second(a);
    if (meet_.up()) served_ = now;
    if (!table_ && !quiet_ && now - served_ > kFallback) begin_table(now);
    if (!table_) return;
    dht_.update(now);
    int topic;
    Address a;
    while (dht_.next(&topic, &a)) {
        if (role_ == Role::Seeker && topic == kHosts && list) list->ask(a, now);
        if (role_ != Role::Host || topic != kSeekers) continue;
        bool known = false;
        for (const Person& p : people_) known |= p.at == a;
        if (known) continue;
        if (people_.size() >= kPeople) {
            if (now - people_.front().since < kPatience) continue;
            people_.erase(people_.begin());  // the one known longest
        }
        Person p;
        p.at = a;
        p.since = p.next = now;
        people_.push_back(p);
    }
    // Knocks: at once, after one and three more seconds (one may be lost, or come before the other side's
    // router lets it in), then now and then so the opening stays.
    allow_ += static_cast<float>(now - last_) * kKnocks;
    if (allow_ > kKnocks) allow_ = kKnocks;
    last_ = now;
    for (Person& p : people_) {
        if (now < p.next || allow_ < 1.f) continue;
        uint8_t out[32];
        const size_t n = write_oob(out, sizeof out, Knock());
        if (n) s_->send(p.at, out, n);
        allow_ -= 1.f;
        ++knocks_;
        p.next = now + (p.knocked == 0 ? 1.0 : p.knocked == 1 ? 3.0 : kKeepOpen);
        ++p.knocked;
    }
}

}  // namespace net

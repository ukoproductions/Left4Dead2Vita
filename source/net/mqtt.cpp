// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See mqtt.h.
#include "mqtt.h"

#include <string.h>

namespace net {

namespace {

constexpr double kPatience = 10.0;    // [Ours] for the connection and the greeting, and for the answer to "are you there"
constexpr uint16_t kKeepAlive = 30;   // [Ours] seconds: a player who vanishes is off the list after half as many more ([MQTT 3.1.2.10])
constexpr float kBurst = 8.f;         // [Obs] one of the public servers drops what comes faster than about ten a second
constexpr size_t kQueue = 96;         // [Ours]

enum Packet : uint8_t { kConnect = 1, kConnack, kPublish, kSubscribe = 8, kSuback, kPingreq = 12, kPingresp, kDisconnect };

// ---- writing ----

void put16(std::string* s, unsigned v) {
    *s += static_cast<char>(v >> 8);
    *s += static_cast<char>(v);
}
void put32(std::string* s, uint32_t v) {
    put16(s, v >> 16);
    put16(s, v & 0xffffu);
}
void put_text(std::string* s, const std::string& t) {
    put16(s, static_cast<unsigned>(t.size()));
    *s += t;
}
// [MQTT 1.5.5] a length: seven bits a byte, the lowest first.
void put_length(std::string* s, size_t n) {
    do {
        *s += static_cast<char>((n & 127) | (n > 127 ? 128 : 0));
        n >>= 7;
    } while (n);
}
std::string whole(uint8_t first, const std::string& body) {
    std::string s(1, static_cast<char>(first));
    put_length(&s, body.size());
    return s + body;
}

// ---- reading ----

struct In {
    const uint8_t* p;
    const uint8_t* end;
    bool ok = true;
    size_t left() const { return static_cast<size_t>(end - p); }
    const uint8_t* take(size_t n) {
        if (!ok || left() < n) {
            ok = false;
            return nullptr;
        }
        const uint8_t* q = p;
        p += n;
        return q;
    }
    unsigned u8() {
        const uint8_t* q = take(1);
        return q ? q[0] : 0;
    }
    unsigned u16() {
        const uint8_t* q = take(2);
        return q ? static_cast<unsigned>(q[0] << 8 | q[1]) : 0;
    }
    uint32_t length() {
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k) {
            const unsigned b = u8();
            v |= (b & 127u) << (7 * k);
            if (!(b & 128)) return v;
        }
        ok = false;
        return 0;
    }
};

struct Told {  // the properties that matter here
    int alive = -1, alias = 0;
    bool keeps = true;
};

// [MQTT 2.2.2.2] the properties of a packet, each of a known shape.
bool properties(In* r, Told* t) {
    const uint32_t n = r->length();
    const uint8_t* q = r->take(n);
    if (!q && n) return false;
    In in{q, q + n};
    while (in.ok && in.left()) {
        const unsigned id = in.u8();
        switch (id) {
            case 0x01: case 0x17: case 0x19: case 0x24: case 0x28: case 0x29: case 0x2A: in.u8(); break;
            case 0x25: t->keeps = in.u8() != 0; break;
            case 0x13: t->alive = static_cast<int>(in.u16()); break;
            case 0x23: t->alias = static_cast<int>(in.u16()); break;
            case 0x21: case 0x22: in.u16(); break;
            case 0x02: case 0x11: case 0x18: case 0x27: in.take(4); break;
            case 0x0B: in.length(); break;
            case 0x26: in.take(in.u16()); in.take(in.u16()); break;
            case 0x03: case 0x08: case 0x09: case 0x12: case 0x15: case 0x16: case 0x1A: case 0x1C: case 0x1F: in.take(in.u16()); break;
            default: return false;
        }
    }
    return in.ok && r->ok;
}

}  // namespace

void Mqtt::open(std::unique_ptr<Stream> s, const std::string& id, const std::string& will, double now) {
    s_ = std::move(s);
    state_ = State::Greeting;
    in_n_ = 0;
    out_.clear();
    queue_.clear();
    allow_ = kBurst;
    since_ = last_ = sent_ = heard_ = now;
    asked_ = -1;
    every_ = kKeepAlive / 2.0;
    keeps_ = true;
    why_ = 0;
    // [MQTT 3.1]
    std::string b;
    put_text(&b, "MQTT");
    b += static_cast<char>(5);
    b += static_cast<char>(0x02 | (will.empty() ? 0 : 0x04 | 0x20));  // a clean start; a will that is kept (empty: it clears)
    put16(&b, kKeepAlive);
    put_length(&b, 5);
    b += static_cast<char>(0x27);
    put32(&b, kPacketMax);
    put_text(&b, id);
    if (!will.empty()) {
        put_length(&b, 0);
        put_text(&b, will);
        put16(&b, 0);
    }
    put(whole(kConnect << 4, b));
}

void Mqtt::close() {
    if (state_ == State::Up) {
        for (const std::string& q : queue_) out_ += q;
        flush(sent_);
    }
    s_.reset();  // [MQTT 3.14.4] without a word of goodbye the server carries out the will, which is what we want
    state_ = State::Off;
    queue_.clear();
    out_.clear();
}

bool Mqtt::lost(int why) {
    why_ = why;
    s_.reset();
    state_ = State::Off;
    queue_.clear();
    out_.clear();
    return false;
}

bool Mqtt::flush(double now) {
    while (!out_.empty()) {
        const int k = s_->send(reinterpret_cast<const uint8_t*>(out_.data()), out_.size());
        if (k < 0) return false;
        if (k == 0) break;
        out_.erase(0, static_cast<size_t>(k));
        sent_ = now;
    }
    return true;
}

void Mqtt::subscribe(const std::string& topic) {
    if (state_ == State::Off) return;
    std::string b;  // [MQTT 3.8]
    put16(&b, next_id_);
    next_id_ = next_id_ == 0xffff ? 1 : static_cast<uint16_t>(next_id_ + 1);
    put_length(&b, 0);
    put_text(&b, topic);
    b += static_cast<char>(0);
    put(whole(kSubscribe << 4 | 2, b));
}

void Mqtt::publish(const std::string& topic, const uint8_t* p, size_t n, bool keep, uint32_t seconds) {
    if (state_ == State::Off || queue_.size() >= kQueue) return;
    std::string b;  // [MQTT 3.3]
    put_text(&b, topic);
    if (seconds) {
        put_length(&b, 5);
        b += static_cast<char>(0x02);
        put32(&b, seconds);
    } else {
        put_length(&b, 0);
    }
    if (n) b.append(reinterpret_cast<const char*>(p), n);
    queue_.push_back(whole(static_cast<uint8_t>(kPublish << 4 | (keep ? 1 : 0)), b));
}

bool Mqtt::packet(uint8_t first, const uint8_t* p, size_t n, const Sink& got) {
    In r{p, p + n};
    Told t;
    const uint8_t kind = first >> 4, flags = first & 15;
    if (state_ == State::Greeting) {  // [MQTT 3.2] nothing else may come first
        if (kind != kConnack || flags) return lost(kBroken);
        const unsigned session = r.u8(), reason = r.u8();
        if (!r.ok || session > 1) return lost(kBroken);
        if (reason) return lost(static_cast<int>(reason));
        if (!properties(&r, &t) || r.left()) return lost(kBroken);
        if (t.alive > 0 && t.alive / 2.0 < every_) every_ = t.alive / 2.0;
        keeps_ = t.keeps;
        state_ = State::Up;
        return true;
    }
    switch (kind) {
        case kPublish: {
            if (flags & ~1) return lost(kBroken);  // only "at most once" was asked for
            const size_t k = r.u16();
            const uint8_t* topic = r.take(k);
            if (!topic || !k || !properties(&r, &t) || t.alias) return lost(kBroken);
            Message m;
            m.topic.assign(reinterpret_cast<const char*>(topic), k);
            m.data = r.p;
            m.n = r.left();
            m.kept = flags & 1;
            got(m);
            return true;
        }
        case kSuback: {
            r.u16();
            if (flags || !properties(&r, &t) || !r.left()) return lost(kBroken);
            while (r.left())
                if (r.u8() >= 0x80) return lost(kRefusedTopic);
            return true;
        }
        case kPingresp: return flags || n ? lost(kBroken) : true;
        case kDisconnect: return lost(n ? static_cast<int>(p[0]) : static_cast<int>(kHungUp));
        default: return lost(kBroken);
    }
}

bool Mqtt::update(double now, const Sink& got) {
    if (state_ == State::Off) return true;
    if (state_ == State::Up) {
        allow_ += static_cast<float>(now - last_) * kBurst;
        if (allow_ > kBurst) allow_ = kBurst;
        size_t k = 0;
        for (; k < queue_.size() && allow_ >= 1.f; ++k, allow_ -= 1.f) out_ += queue_[k];
        queue_.erase(queue_.begin(), queue_.begin() + static_cast<long>(k));
        if (out_.empty() && now - sent_ > every_) {
            put(whole(kPingreq << 4, ""));
            if (asked_ < 0) asked_ = now;
        }
    }
    last_ = now;
    if (!flush(now)) return lost(kHungUp);
    for (int round = 0; round < 16; ++round) {  // [Ours] so much at once at most
        const int k = s_->recv(in_ + in_n_, sizeof in_ - in_n_);
        if (k < 0) return lost(kHungUp);
        if (k == 0) break;
        in_n_ += static_cast<size_t>(k);
        heard_ = now;
        asked_ = -1;
        size_t at = 0;
        while (in_n_ - at >= 2) {
            // [MQTT 2.1.4] how long the rest is: up to four bytes, of which two must do here.
            In r{in_ + at + 1, in_ + in_n_};
            const uint32_t n = r.length();
            if (!r.ok) {
                if (in_n_ - at >= 5) return lost(kBroken);
                break;
            }
            if (n > kPacketMax) return lost(kBroken);
            if (r.left() < n) break;
            if (!packet(in_[at], r.p, n, got)) return false;
            if (state_ == State::Off) return true;  // closed by whoever got the message
            at = static_cast<size_t>(r.p - in_) + n;
        }
        in_n_ -= at;
        memmove(in_, in_ + at, in_n_);
    }
    if (state_ == State::Greeting ? now - since_ > kPatience : (asked_ >= 0 && now - asked_ > kPatience) || (!out_.empty() && now - sent_ > kPatience + every_)) return lost(kNoAnswer);
    return true;
}

}  // namespace net

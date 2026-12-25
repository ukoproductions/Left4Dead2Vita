// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// [Ours] See connection.h.
#include "connection.h"

#include "protocol.h"

namespace net {

void Connection::reset(const Address& peer, uint32_t salt, double now) {
    *this = Connection();
    peer_ = peer;
    salt_ = salt;
    last_recv_ = now;
}

bool Connection::send_reliable(uint8_t type, const uint8_t* body, size_t n) {
    if (n > kMaxMessage || out_.size() >= kMaxReliableQueue) return false;
    Pending p;
    p.id = next_rel_out_++;
    p.type = type;
    p.body.assign(body, body + n);
    out_.push_back(std::move(p));
    return true;
}

bool Connection::send_unreliable(uint8_t type, const uint8_t* body, size_t n) {
    if (n > kMaxMessage) return false;
    Unreliable u;
    u.type = type;
    u.body.assign(body, body + n);
    unreliable_.push_back(std::move(u));
    return true;
}

size_t Connection::write_packet(uint8_t* out, size_t cap, double now) {
    if (cap > kMaxPacket) cap = kMaxPacket;
    Writer w(out, cap);
    const uint16_t seq = seq_out_++;
    w.u32(kMagic);
    w.u8(static_cast<uint8_t>(Kind::Connected));
    w.u32(salt_);
    w.u16(seq);
    w.u8(any_in_ ? 1 : 0);
    w.u16(newest_in_);
    w.u32(any_in_ ? bits_in_ : 0);  // (newest_in_ is 0 until then)
    w.u16(next_rel_in_);
    if (!w.ok()) return 0;
    sent_at_[seq & 255] = now;
    acked_[seq & 255] = false;
    std::vector<uint16_t>& ids = sent_ids_[seq & 255];
    ids.clear();
    // [Ours] a reliable message goes again once 1.25 round trips (at least 40 ms) have passed.
    const float wait = resend_wait();
    for (Pending& p : out_) {
        if (p.acked || (p.sent >= 0 && now - p.sent < wait)) continue;
        const size_t need = 1 + 1 + 2 + 2 + p.body.size();
        if (need > w.left()) break;  // in order: a later one never goes before an earlier one
        w.u8(p.type);
        w.u8(1);
        w.u16(p.id);
        w.u16(static_cast<uint16_t>(p.body.size()));
        w.bytes(p.body.data(), p.body.size());
        p.sent = now;
        ids.push_back(p.id);
    }
    // v0.62.1 what doesn't fit waits for the next packet of the same flush (before, it was
    // dropped: a frame's infected and survivors snapshots together are over one packet, so the
    // survivors never arrived).
    std::vector<Unreliable> left;
    for (Unreliable& u : unreliable_) {
        const size_t need = 1 + 1 + 2 + u.body.size();
        if (need > w.left()) {
            left.push_back(std::move(u));
            continue;
        }
        w.u8(u.type);
        w.u8(0);
        w.u16(static_cast<uint16_t>(u.body.size()));
        w.bytes(u.body.data(), u.body.size());
    }
    unreliable_.swap(left);
    return w.ok() ? w.size() : 0;
}

float Connection::resend_wait() const {
    float wait = rtt_ * 1.25f;
    return wait < 0.04f ? 0.04f : wait;
}

bool Connection::has_output(double now) const {
    if (!unreliable_.empty()) return true;
    const float wait = resend_wait();
    for (const Pending& p : out_)
        if (!p.acked && (p.sent < 0 || now - p.sent >= wait)) return true;
    return false;
}

void Connection::acked(uint16_t seq, double now) {
    // Only packets sent in the last 256 are known; older acks tell us nothing new.
    if (static_cast<uint16_t>(seq_out_ - seq) > 255 || seq_out_ == seq) return;
    if (acked_[seq & 255]) return;
    acked_[seq & 255] = true;
    // The messages it carried are with the peer (held, if not yet handed on).
    if (!out_.empty()) {
        const uint16_t first = out_.front().id;
        for (uint16_t id : sent_ids_[seq & 255]) {
            const uint16_t k = static_cast<uint16_t>(id - first);
            if (k < out_.size()) out_[k].acked = true;
        }
    }
    const double sample = now - sent_at_[seq & 255];
    if (sample >= 0 && sample < 5.0) rtt_ += (static_cast<float>(sample) - rtt_) * 0.1f;
}

bool Connection::parse(Reader& r, double now, std::vector<Message>* msgs) {
    if (r.u32() != salt_ || !r.ok()) return false;
    const uint16_t seq = r.u16();
    const bool has_ack = r.u8_max(1) != 0;
    const uint16_t ack = r.u16();
    const uint32_t ack_bits = r.u32();
    const uint16_t rel_ack = r.u16();
    if (!r.ok()) return false;
    // The peer can't acknowledge a reliable id we haven't given out yet (an older one is a
    // reordered packet's, and is ignored below).
    if (seq_newer(rel_ack, next_rel_out_)) return false;
    // Nor a packet we haven't sent.
    if (has_ack && !seq_newer(seq_out_, ack)) return false;
    if (!has_ack && (ack != 0 || ack_bits != 0)) return false;

    // The messages: all of them checked before anything is acted on.
    struct Raw {
        uint8_t type;
        bool reliable;
        uint16_t id;
        const uint8_t* body;
        size_t size;
    };
    Raw raw[64];
    size_t nraw = 0;
    while (r.left() > 0) {
        if (nraw == 64) return false;
        Raw m;
        m.type = r.u8();
        m.reliable = r.u8_max(1) != 0;
        m.id = m.reliable ? r.u16() : 0;
        m.size = r.u16();
        if (!r.ok() || m.type == 0 || m.size > kMaxMessage) return false;
        m.body = r.take(m.size);
        if (!r.ok()) return false;
        raw[nraw++] = m;
    }
    if (!r.at_end()) return false;

    // Duplicates and very old packets: their acks still count, but nothing in them is new.
    bool fresh = true;
    if (any_in_) {
        if (seq == newest_in_) fresh = false;
        else if (!seq_newer(seq, newest_in_)) {
            const uint16_t back = static_cast<uint16_t>(newest_in_ - seq);
            if (back > 32 || (bits_in_ & (1u << (back - 1)))) fresh = false;
        }
    }

    // Our packets the peer has seen.
    if (has_ack) {
        acked(ack, now);
        for (int i = 0; i < 32; ++i)
            if (ack_bits & (1u << i)) acked(static_cast<uint16_t>(ack - 1 - i), now);
    }
    while (!out_.empty() && seq_newer(rel_ack, out_.front().id)) out_.pop_front();

    last_recv_ = now;
    ++received_;
    // Reliable messages: only the one expected next, then the next, and so on (a packet may
    // carry a run of them); earlier ids are copies, later ones will come again in order.
    // Those ahead of the one expected wait in the window (a fixed number of slots).
    delivered_.clear();
    for (size_t i = 0; i < nraw; ++i) {
        if (!raw[i].reliable) continue;
        const uint16_t ahead = static_cast<uint16_t>(raw[i].id - next_rel_in_);
        if (ahead >= kMaxReliableQueue) continue;  // a copy of one already handed on, or too far ahead
        Held& h = held_[raw[i].id % kMaxReliableQueue];
        if (h.have) continue;
        h.have = true;
        h.type = raw[i].type;
        h.body.assign(raw[i].body, raw[i].body + raw[i].size);
    }
    for (;;) {
        Held& h = held_[next_rel_in_ % kMaxReliableQueue];
        if (!h.have) break;
        delivered_.push_back(std::move(h.body));
        h.body = std::vector<uint8_t>();
        h.have = false;
        msgs->push_back(Message{h.type, true, nullptr, delivered_.back().size()});
        ++next_rel_in_;
    }
    // (The bodies' pointers are set once delivered_ has stopped growing.)
    for (size_t i = 0, k = 0; i < msgs->size(); ++i)
        if ((*msgs)[i].reliable) (*msgs)[i].body = delivered_[k++].data();
    if (!fresh) return true;
    for (size_t i = 0; i < nraw; ++i)
        if (!raw[i].reliable) msgs->push_back(Message{raw[i].type, false, raw[i].body, raw[i].size});
    if (!any_in_) {
        any_in_ = true;
        newest_in_ = seq;
        bits_in_ = 0;
    } else if (seq_newer(seq, newest_in_)) {
        const uint16_t shift = static_cast<uint16_t>(seq - newest_in_);
        bits_in_ = shift >= 32 ? 0 : (bits_in_ << shift);
        if (shift <= 32) bits_in_ |= 1u << (shift - 1);
        newest_in_ = seq;
    } else {
        bits_in_ |= 1u << (static_cast<uint16_t>(newest_in_ - seq) - 1);
    }
    return true;
}

}  // namespace net

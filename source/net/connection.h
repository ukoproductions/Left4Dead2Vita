// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// One end of a connection: packet sequence numbers and acks, round-trip time, a reliable
// ordered message stream, and unreliable messages. [Ours]
//
// A connected packet:
//   u32 magic, u8 Kind::Connected, u32 salt (the connection's id, from Accept),
//   u16 seq, u8 flags (bit 0: the acks are set), u16 ack (the newest seq received),
//   u32 ack_bits (the 32 before it),
//   u16 rel_ack (the next reliable id this end expects),
//   then messages: u8 type, u8 flags (bit 0: reliable), [u16 reliable id], u16 length, body.
//
// Reliable messages are kept until the peer's rel_ack passes them, or until a packet that
// carried them is acknowledged. A message neither has acknowledged is sent again, oldest first,
// once 1.25 round trips have gone by. The receiver keeps ids up to kMaxReliableQueue ahead of
// the one it expects (a fixed window) and hands them on in order, so the stream arrives whole,
// once, and in order. Unreliable messages go in the next packet only.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <deque>
#include <vector>

#include "socket.h"
#include "wire.h"

namespace net {

constexpr size_t kMaxMessage = 1000;      // one message's body, at most
constexpr size_t kMaxReliableQueue = 64;  // queued reliable messages; past this the peer is too far behind
constexpr size_t kPacketHeader = 4 + 1 + 4 + 2 + 1 + 2 + 4 + 2;

struct Message {
    uint8_t type = 0;
    bool reliable = false;
    const uint8_t* body = nullptr;
    size_t size = 0;
};

class Connection {
public:
    void reset(const Address& peer, uint32_t salt, double now);
    const Address& peer() const { return peer_; }
    uint32_t salt() const { return salt_; }

    // False when the message is too big or the queue is full (the caller ends the connection).
    bool send_reliable(uint8_t type, const uint8_t* body, size_t n);
    bool send_unreliable(uint8_t type, const uint8_t* body, size_t n);

    // Builds the next packet (reliable messages that are due, then the unreliable ones that
    // fit). Its size, or 0 if the buffer is too small for the header.
    size_t write_packet(uint8_t* out, size_t cap, double now);
    // v0.62.1 more to send now: an unreliable message that did not fit the last packet, or a
    // reliable one due. A flush writes packets until this is false (so nothing queued for this
    // frame is lost for want of room in one packet); drop_unsent() then clears what is left.
    bool has_output(double now) const;
    void drop_unsent() { unreliable_.clear(); }

    // One received packet, after its magic and kind (the reader stands at the salt). Each
    // message is handed to `on_message` (as `void(const Message&)`); a reliable one only when
    // it is the next in order. False if the packet is malformed or not this connection's; then
    // nothing in it was handed on.
    template <class F>
    bool read_packet(Reader& r, double now, F&& on_message);

    double last_received() const { return last_recv_; }
    float rtt() const { return rtt_; }  // seconds, smoothed
    size_t reliable_queued() const { return out_.size(); }
    uint32_t packets_received() const { return received_; }

private:
    struct Pending {
        uint16_t id;
        uint8_t type;
        std::vector<uint8_t> body;
        double sent = -1;
        bool acked = false;  // a packet that carried it was acknowledged
    };
    struct Held {  // a reliable message that came ahead of a gap
        bool have = false;
        uint8_t type = 0;
        std::vector<uint8_t> body;
    };
    struct Unreliable {
        uint8_t type;
        std::vector<uint8_t> body;
    };
    bool parse(Reader& r, double now, std::vector<Message>* out);
    void acked(uint16_t seq, double now);

    Address peer_;
    uint32_t salt_ = 0;
    uint16_t seq_out_ = 0;
    // Received packets: the newest sequence number and a bit for each of the 32 before it.
    uint16_t newest_in_ = 0;
    uint32_t bits_in_ = 0;
    bool any_in_ = false;
    // Our packets' send times, by sequence number (for the round trip).
    double sent_at_[256] = {};
    bool acked_[256] = {};
    std::vector<uint16_t> sent_ids_[256];  // the reliable ids each packet carried
    uint16_t next_rel_out_ = 0;  // the id the next queued reliable message gets
    uint16_t next_rel_in_ = 0;   // the id expected next from the peer
    std::deque<Pending> out_;
    Held held_[kMaxReliableQueue];  // by id % kMaxReliableQueue
    std::vector<std::vector<uint8_t>> delivered_;  // this packet's in-order bodies (stable storage)
    std::vector<Unreliable> unreliable_;
    float resend_wait() const;
    double last_recv_ = 0;
    float rtt_ = 0.1f;
    uint32_t received_ = 0;
    std::vector<Message> scratch_;
};

// Is sequence number a newer than b (with wrap-around)?
inline bool seq_newer(uint16_t a, uint16_t b) { return static_cast<int16_t>(static_cast<uint16_t>(a - b)) > 0; }

template <class F>
bool Connection::read_packet(Reader& r, double now, F&& on_message) {
    scratch_.clear();
    if (!parse(r, now, &scratch_)) return false;
    for (const Message& m : scratch_) on_message(m);
    return true;
}

}  // namespace net

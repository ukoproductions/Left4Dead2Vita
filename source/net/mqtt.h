// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.1 a small client for MQTT 5 servers, over a connection that never waits. [Ours]; [MQTT n]: the section of
// docs.oasis-open.org/mqtt/mqtt/v5.0/mqtt-v5.0.html that lays it down.
//
// Such a server passes short messages on: whoever asked for a topic gets what others send under it, and the last
// message of a topic can be kept for those who come later. Online games are listed through some that are open to
// everybody (net/meet.h). Only what that needs is here: messages sent "at most once" (QoS 0), without a name or password.
//
// What comes in is checked strictly, and a server that breaks a rule is hung up on: packets have a fixed upper size,
// every length must fit, and only the kinds of packet that can follow from what was asked are taken.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "socket.h"

namespace net {

class Mqtt {
public:
    static constexpr size_t kPacketMax = 2048;  // [Ours] told to the server, which leaves out longer messages ([MQTT 3.1.2.11.4])
    enum class State : uint8_t { Off, Greeting, Up };
    struct Message {
        std::string topic;
        const uint8_t* data;
        size_t n;
        bool kept;  // it was there before we asked
    };
    using Sink = std::function<void(const Message&)>;

    // Takes `s` over. `id`: up to 23 letters and digits, no two clients the same. `will`: the topic whose kept message the
    // server takes away when this connection ends, whatever the reason ("": none).
    void open(std::unique_ptr<Stream> s, const std::string& id, const std::string& will, double now);
    // Hangs up; what was given to publish() goes out first as far as the connection takes it now.
    void close();
    // Every frame. False once when the connection is lost or refused (why(): a reason of [MQTT 2.4], or one of below).
    bool update(double now, const Sink& got);

    void subscribe(const std::string& topic);  // "+" stands for any one level
    // `keep`: for `seconds` (0: for good), until another one is sent there; one without data takes it away.
    void publish(const std::string& topic, const uint8_t* p, size_t n, bool keep, uint32_t seconds);

    State state() const { return state_; }
    bool up() const { return state_ == State::Up; }
    bool keeps() const { return keeps_; }  // it keeps messages for later ones
    size_t waiting() const { return queue_.size(); }
    int why() const { return why_; }
    enum Why : int { kNoAnswer = 1000, kHungUp, kBroken, kRefusedTopic };

private:
    bool packet(uint8_t first, const uint8_t* p, size_t n, const Sink& got);
    void put(const std::string& packet) { out_ += packet; }
    bool lost(int why);
    bool flush(double now);

    std::unique_ptr<Stream> s_;
    State state_ = State::Off;
    uint8_t in_[kPacketMax + 5];
    size_t in_n_ = 0;
    std::string out_;
    std::vector<std::string> queue_;  // messages that wait for their turn
    float allow_ = 0;
    uint16_t next_id_ = 1;
    double since_ = 0, last_ = 0, sent_ = 0, heard_ = 0, asked_ = -1, every_ = 0;
    bool keeps_ = true;
    int why_ = 0;
};

}  // namespace net

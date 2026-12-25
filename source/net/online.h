// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.67.0 online games: people who don't know each other's address find each other over the internet, without a
// server of ours. [Ours]
//
// Two keys of a public table (net/dht.h) are the meeting place. Hosts of public lobbies note their address under
// one, people who look for a game under the other. The game itself then runs between the Vitas alone.
//
// Home routers let a packet in only from where something was sent to before. So a host looks every few seconds who
// is looking, and sends each of them a tiny packet (Oob::Knock). From then on their question (Oob::Query) reaches
// the host, and its answer (Oob::Info) puts the game on their list. That is why everything goes over one socket:
// the opening in the router belongs to it, and the game is then played through it.
// Where a router shows a different port to everybody ("strict"), the knock tells the other side which one to use;
// if both sides are strict, they can't meet: joining by address with a forwarded port is left.
//
// Who takes part shows their internet address to the computers that hold the table and to anybody who reads it
// there, for up to about an hour ([Ours] the app asks first, docs/PLAN_multiplayer.md). Our menus never show it.
//
// `Online` is a socket around the real one: it takes the table's packets out and hands on the game's.
#pragma once

#include <stdint.h>

#include <vector>

#include "dht.h"
#include "session.h"
#include "socket.h"

namespace net {

class Online : public Socket {
public:
    enum class Role : uint8_t { None, Host, Seeker };
    // Off: not used. Looking: nobody has answered yet. Up: the table is reached (a host: noted there).
    // Nobody: no answer for 20 s: no way to the internet, or a network that lets nothing through.
    enum class State : uint8_t { Off, Looking, Up, Nobody };

    // The socket everything goes over (null: none any more; ends the search too).
    void carry(Socket* s);
    // Begins to note this address and to look for the others. `seed` is random.
    void begin(Role r, uint64_t seed, bool anywhere, double now);
    void node(const Address& a) { dht_.begin_at(a); }  // one of the table's computers, to begin at (from the last time)
    void guide(const Address& a) { dht_.begin_at(a, true); }  // a well-known one that only names others
    void end();                                        // leaves the table alone; the game's packets go on passing
    bool on() const { return role_ != Role::None; }
    // Every frame, before the host's or the list's own update. A seeker's finds go to `list`.
    void update(double now, Browser* list);

    State state(double now) const;
    bool strict() const { return dht_.router() == Dht::Router::Varies; }  // some will not be able to join
    const Dht& dht() const { return dht_; }
    int people() const { return static_cast<int>(people_.size()); }  // a host: how many look for a game
    int knocks() const { return knocks_; }

    // Socket
    bool send(const Address& to, const uint8_t* data, size_t n) override { return s_ && s_->send(to, data, n); }
    int recv(Address* from, uint8_t* buf, size_t cap) override;
    bool broadcast(uint16_t port, const uint8_t* data, size_t n) override { return s_ && s_->broadcast(port, data, n); }
    Address local() const override { return s_ ? s_->local() : Address(); }

private:
    struct Person {
        Address at;
        double since = 0, next = 0;
        int knocked = 0;
    };
    Socket* s_ = nullptr;
    Dht dht_;
    Role role_ = Role::None;
    double now_ = 0, since_ = 0, last_ = 0;
    float allow_ = 0;
    std::vector<Person> people_;
    int knocks_ = 0;
};

}  // namespace net

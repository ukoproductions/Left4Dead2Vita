// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.67.0 online games: people who don't know each other's address find each other over the internet, without a
// server of ours. [Ours]
//
// v1.0.1 They meet through message servers that are open to everybody (net/meet.h): that takes a second or two, and both
// know of each other at the same moment. In 1.0 the only way was a public table (below). It takes long, holds the
// addresses of people who left an hour ago, and nobody is told when somebody comes. It is what is left when none of the
// servers can be reached.
//
// Two keys of that table (net/dht.h) are the meeting place. Hosts of public lobbies note their address under
// one, people who look for a game under the other. The game itself then runs between the Vitas alone.
//
// Home routers let a packet in only from where something was sent to before. So a host looks every few seconds who
// is looking, and sends each of them a tiny packet (Oob::Knock). From then on their question (Oob::Query) reaches
// the host, and its answer (Oob::Info) puts the game on their list. That is why everything goes over one socket:
// the opening in the router belongs to it, and the game is then played through it.
// Where a router shows a different port to everybody ("strict"), the knock tells the other side which one to use;
// if both sides are strict, they can't meet: joining by address with a forwarded port is left.
//
// Who takes part in the table shows their internet address to the computers that hold it and to anybody who reads it
// there, for up to about an hour ([Ours] the app asks first, docs/PLAN_multiplayer.md). Our menus never show it.
//
// `Online` is a socket around the real one: it takes the table's and the mirrors' packets out and hands on the game's.
#pragma once

#include <stdint.h>

#include <memory>
#include <vector>

#include "dht.h"
#include "meet.h"
#include "session.h"
#include "socket.h"

namespace net {

class Online : public Socket {
public:
    enum class Role : uint8_t { None, Host, Seeker };
    // Off: not used. Looking: nobody has answered yet. Up: a server or the table is reached (a host: noted there).
    // Nobody: no answer for a while: no way to the internet, or a network that lets nothing through.
    enum class State : uint8_t { Off, Looking, Up, Nobody };

    // The socket everything goes over (null: none any more; ends the search too).
    void carry(Socket* s);
    // v1.0.1 makes the connections to the message servers (null: the table is all there is).
    void dialer(Dialer* d) { dial_ = d; }
    // v1.0.6 makes another socket like the one carried, on any free port, for a second try at a host (net/meet.h).
    void maker(Socket* (*make)(void*), void* ctx) { make_ = make, make_ctx_ = ctx; }
    // Begins to list this lobby, or to look for the others'. `secret`: 32 random bytes, new each time.
    void begin(Role r, const uint8_t secret[32], bool anywhere, double now);
    void server(const Address& a) { meet_.server(a); }  // (after begin)
    void mirror(const Address& a) { meet_.mirror(a); }
    Meet& invites() { return meet_; }                      // v1.0.3 (net/meet.h)
    void only_servers(bool on) { quiet_ = on; }            // (after begin) never by the table: a hidden lobby, or the way to one
    void offer(const Info& game) { meet_.offer(game); }  // a host: what the lists show of it
    bool table() const { return table_; }                // the table is used: it wants places to begin at (node, guide)
    void node(const Address& a) { dht_.begin_at(a); }  // one of the table's computers, to begin at (from the last time)
    void guide(const Address& a) { dht_.begin_at(a, true); }  // a well-known one that only names others
    void end();                                        // leaves the table alone; the game's packets go on passing
    bool on() const { return role_ != Role::None; }
    // Every frame, before the host's or the list's own update. A seeker's finds go to `list`.
    void update(double now, Browser* list);

    State state(double now) const;
    bool strict() const { return meet_.strict() || (table_ && dht_.router() == Dht::Router::Varies); }  // some will not be able to join
    const Dht& dht() const { return dht_; }
    const Meet& meet() const { return meet_; }
    int people() const { return static_cast<int>(people_.size()); }  // a host: how many look for a game
    int knocks() const { return knocks_; }

    // Socket
    bool send(const Address& to, const uint8_t* data, size_t n) override {
        Socket* s = way(to);
        return s && s->send(to, data, n);
    }
    int recv(Address* from, uint8_t* buf, size_t cap) override;
    bool broadcast(uint16_t port, const uint8_t* data, size_t n) override { return s_ && s_->broadcast(port, data, n); }
    Address local() const override { return s_ ? s_->local() : Address(); }

private:
    struct Person {
        Address at;
        double since = 0, next = 0;
        int knocked = 0;
    };
    void begin_table(double now);
    Socket* way(const Address& to) const {
        if (second_)
            for (const Address& a : by_second_)
                if (a == to) return second_.get();
        return s_;
    }
    void by_second(const Address& a);
    Socket* s_ = nullptr;
    // v1.0.6 stays while the game that was reached through it is played.
    Socket* (*make_)(void*) = nullptr;
    void* make_ctx_ = nullptr;
    std::unique_ptr<Socket> second_;
    std::vector<Address> by_second_;
    Dialer* dial_ = nullptr;
    Meet meet_;
    Dht dht_;
    bool table_ = false, anywhere_ = false, quiet_ = false;
    uint64_t seed_ = 0;
    double served_ = 0, table_since_ = 0;
    Role role_ = Role::None;
    double now_ = 0, since_ = 0, last_ = 0;
    float allow_ = 0;
    std::vector<Person> people_;
    int knocks_ = 0;
};

}  // namespace net

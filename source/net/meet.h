// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.1 how two players who don't know each other's address meet over the internet, without a server of ours. [Ours]
// The way is the one that Halo CE Vita found to work between Vitas (its README and notes: public MQTT servers to find
// each other, then straight from Vita to Vita); the messages, their layout and all of this code are our own.
//
// Some MQTT servers are open to everybody (net/mqtt.h). On every one of them that can be reached, all at once:
//   - a host keeps a message under l4d2vita/1/g/<name>: its game as the list shows it, and a key to write to it with.
//     The server drops it when the host is gone, at the latest 90 s after it was last heard of.
//     v1.0.2 One of the public servers says that it keeps such messages and doesn't ([Obs] EMQX's, 2026-12-26: it only
//     passes them on). A host finds that out by asking for its own once more, and then listens to l4d2vita/1/q/+: whoever
//     comes asks there who is open, and the hosts say it again.
//   - who looks for a game reads all of l4d2vita/1/g/+, and writes to each host under l4d2vita/1/h/<name>: "I am at
//     these addresses". The host answers under l4d2vita/1/s/<name> with its own.
//   - at that moment both send small packets to each other's addresses. That opens the routers of both homes, and
//     from then on they talk straight to each other, through the socket that the game goes over too.
// The addresses are sealed (net/seal.h): neither the servers nor others who listen there can read them. A server does see
// the address that somebody connects from, as every server does.
//
// v1.0.3 Inviting somebody by name. Whoever may be invited listens to l4d2vita/1/i/<their name, scrambled>, in the menus
// and while playing alone. A host writes there: "come to my game", with its key, again and again until their game says that
// it has it, and then now and then, so that they see whether the lobby is still there. Such a letter is sealed with the name
// and the host's key: who doesn't know the name learns nothing from it. The host's lobby need not be on the list (hide):
// then only who was invited can find it. Nobody checks names here, neither the invited one's nor the host's, and somebody who
// knows a name can find out whether that player's game is on. Addresses are told only once the invited one comes.
//
// What the router makes of this Vita's own address is asked of two public computers that tell it ("STUN", [RFC 8489]). If
// each of them sees another port, the router is strict: it shows everybody a different one, and nobody can be told where
// to knock. Two strict routers, or one and a careful one, don't come together; the list says so.
//
// v1.0.6 Some routers (those built on Linux among them) keep in mind what a stranger sent to a port of theirs before anything
// went out to him, and then give our own packets to him another port than the one that we have told him: his router lets none
// of them in ([Obs] a player whom a friend could join, but who could not join that friend; [Est] how such a router's table
// works). So the host's first knocks go only a few routers far: they open its own and never arrive. Those that arrive come
// when the other side has had the time to send first. And who looks for a game and has an answer but no way to the host after
// a few seconds tries once more from a second socket, whose port nobody has sent to yet: that also helps with hosts of
// earlier versions.
//
// Everything that comes in is a stranger's: strict decoders, fixed upper limits for all lists, and limits for how often
// a stranger can make us calculate, answer or send.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "mqtt.h"
#include "protocol.h"
#include "session.h"
#include "socket.h"

namespace net {

class Meet {
public:
    enum class Role : uint8_t { None, Host, Seeker, Listener };  // v1.0.3 Listener: only waits to be invited (needs no `out`)
    static constexpr int kServers = 6, kMirrors = 4;
    static constexpr size_t kGames = 64, kPeople = 64;  // [Ours] so many are kept in mind

    // `out`: the game's socket. `secret`: 32 random bytes, new for every lobby and every search. `anywhere`: addresses of a
    // home network and of this machine count too (for tests).
    void start(Role r, Socket* out, Dialer* dialer, const uint8_t secret[32], bool anywhere, double now);
    void stop();  // a host's game leaves the list
    bool on() const { return role_ != Role::None; }
    void server(const Address& a);  // an open MQTT server
    void mirror(const Address& a);  // a computer that says what address it sees us at
    void offer(const Info& game);   // a host: what the list shows; every frame if need be
    void update(double now, Browser* list);
    bool packet(const Address& from, const uint8_t* p, size_t n, double now);  // true: a mirror's answer, dealt with
    // v1.0.6 a seeker: a second socket is wanted; here it is; the next address that is reached through it from now on.
    bool wants_second() const { return want_second_ && !line_[1].out; }
    void second(Socket* s) { line_[1].out = s; }
    bool goes_by_second(Address* a);

    // Games whose host has answered, but which `list` has not reached itself.
    struct Far {
        Info info;
        bool hopeless;  // both have knocked for a while: the routers don't let them come together
        // v1.0.6 for the log: what the host says of its own router, how many addresses it has, and whether the second socket was tried.
        bool strict;
        int ways;
        bool second;
    };
    std::vector<Far> far(double now, const Browser& list) const;

    // v1.0.3 invites.
    static constexpr size_t kGuests = 8;  // [Ours] so many can be invited to a lobby at a time
    void call_me(const std::string& name);        // the name this Vita's player is invited by; before start(), and it stays
    void hide(bool on);                           // a host: off the list, or on it again
    bool invite(const std::string& name);         // a host: also once more. False: no name, or too many
    enum class Word : uint8_t { None, Sent, Has };  // not invited; no answer (yet); their game has it
    Word invited(const std::string& name) const;
    bool inviting() const { return !guests_.empty(); }
    bool expects(const Address& from) const;      // a host: somebody at this address has written to it
    struct Invitation {
        Info info;
        uint8_t key[32];
        uint8_t round = 0;  // the host's how manieth to this name
        bool gone = false;  // it is over: the lobby has closed, or its game has begun
    };
    bool take_invitation(Invitation* out);        // what has come in, one after the other; a lobby's comes again and again
    void want(const uint8_t key[32], const Info& info);  // a seeker: the game it was invited to
    static std::string plain_name(const std::string& name);  // as names are compared ("" if it can't be one)

    // How it goes.
    int up() const;                                               // servers reached
    int shown() const;                                            // a host: on how many of them its game was seen
    int keeping() const;                                          // v1.0.2 ... and is kept for those who come later
    int games() const { return static_cast<int>(games_.size()); }  // open somewhere (a host: apart from its own)
    std::vector<Info> listed() const;                             // v1.0.2 ... and which
    int people() const { return static_cast<int>(people_.size()); }  // a host: who wrote to it lately
    int answered() const;                                         // a seeker: how many hosts have answered
    int knocks() const { return knocks_; }
    bool found_self() const { return !line_[0].mine.empty(); }
    bool strict() const { return line_[0].strict; }
    int why(int server) const { return server < servers_n_ ? servers_[server].why : 0; }  // Mqtt::why of the last failure

private:
    struct Keys {
        uint8_t ask[32], answer[32];
    };
    struct Server {
        Address at;
        Mqtt m;
        bool greeted = false;
        double next = 0, told = -100, seen = -1;
        int failures = 0, shown = -1, why = 0;
        // v1.0.2 a host: it keeps our listing (1), only passes it on (0), not known yet (-1); asked for it since; somebody
        // asked who is open. `question`: when we ask that ourselves (again).
        int keeps = -1;
        double checked = -1, question = -1;
        bool wanted = false;
    };
    struct Mirror {
        Address at, seen;
        double next = 0, heard = -1;
        int tries = 0;
        uint8_t id[12];
    };
    struct Game {
        std::string name;
        uint8_t key[32];
        Info info;
        uint32_t servers = 0;  // a bit for each where it stands
        double seen = 0;
        bool keyed = false;
        Keys keys;
        double next = 0, answered = -1;
        int tries = 0, version = -1;
        uint32_t last = 0;
        bool wanted = false;  // v1.0.3 invited: it need not be on the list
        int line = 0;         // v1.0.6 the socket that is tried
        std::vector<Address> at;  // where its host says it is
        bool strict = false;
    };
    struct Person {
        uint8_t key[32];
        std::string name;
        Keys keys;
        std::vector<Address> at;
        double since = 0, first = 0, next = 0;
        int knocked = 0;
        uint32_t last = 0;
    };
    struct Guest {  // v1.0.3 a host: whom it invites
        std::string name, box;  // plain_name, and where their game listens
        uint8_t key[32];
        uint8_t round = 0;
        bool has = false;
        int told = 0;
        double next = 0;
    };
    struct Caller {  // who invites this Vita's player
        uint8_t key[32];
        uint32_t last = 0;
        bool keyed = false;
        Keys keys;
        double told = -100;
    };
    void serve(int k, double now);
    void message(int k, const Mqtt::Message& m, double now);
    void listing(int k, const std::string& name, const uint8_t* p, size_t n, bool kept, double now);
    void letter(int k, const uint8_t* p, size_t n, double now);
    void tell_all(double now);
    void call(Guest& g, bool gone);
    void call_guests(double now);
    void invitation(const uint8_t* p, size_t n, double now);
    void has_it(const uint8_t* p, size_t n, double now);
    void to_all(const std::string& topic, const std::string& letter);
    void knock(double now);
    void ask(double now, Browser* list);
    void ask_mirrors(double now);
    struct Line;
    void look_at_self(Line& l, double now);
    std::string write_letter(uint8_t kind, const uint8_t key[32], const Line& l);
    bool read_letter(const uint8_t key[32], const uint8_t* p, size_t n, std::vector<Address>* at, bool* strict) const;
    uint32_t random();

    // A socket and what the mirrors say of it: the game's, and v1.0.6 a seeker's second one.
    struct Line {
        Socket* out = nullptr;
        Mirror mirrors[kMirrors];
        std::vector<Address> mine;  // this end as others see it
        int version = 0;            // of `mine`
        bool strict = false;
    };
    Line line_[2];
    bool want_second_ = false;
    std::vector<Address> second_ways_;

    Role role_ = Role::None;
    Dialer* dial_ = nullptr;
    bool anywhere_ = false;
    uint8_t secret_[32], me_[32];
    std::string name_;
    double since_ = 0, now_ = 0, last_ = 0;
    uint64_t rng_ = 0;
    uint32_t number_ = 0;
    Server servers_[kServers];
    int servers_n_ = 0;
    int mirrors_n_ = 0;
    std::string offer_;
    int offer_version_ = 0;
    Browser* list_ = nullptr;  // while update() runs
    std::vector<Game> games_;
    std::vector<Person> people_;
    std::string called_, box_;  // v1.0.3 this Vita's player
    bool hidden_ = false;
    std::vector<Guest> guests_;
    std::vector<Caller> callers_;
    std::vector<Invitation> came_;
    float reckon_ = 0, reply_ = 0, send_ = 0;  // what may be done now
    int knocks_ = 0;
};

}  // namespace net

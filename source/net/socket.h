// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// A datagram transport: where packets go and come from. [Ours]
//
// Implementations: the Vita's UDP socket (Direct IP and LAN), the Vita's ad hoc PDP socket
// (a MAC address and a port), and an in-memory hub for the host tests.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace net {

struct Address {
    bool adhoc = false;   // an ad hoc peer: `mac`; otherwise IPv4: `ip`
    uint32_t ip = 0;      // IPv4, host byte order (a.b.c.d is a << 24 | ... | d)
    uint8_t mac[6] = {};  // ad hoc
    uint16_t port = 0;
    bool valid() const {
        if (port == 0) return false;
        if (!adhoc) return ip != 0;
        static const uint8_t zero[6] = {};
        return memcmp(mac, zero, 6) != 0;
    }
    bool operator==(const Address& o) const {
        return adhoc == o.adhoc && port == o.port && (adhoc ? memcmp(mac, o.mac, 6) == 0 : ip == o.ip);
    }
    bool operator!=(const Address& o) const { return !(*this == o); }
};

// "a.b.c.d" or "a.b.c.d:port" (a missing port is `default_port`). False for anything else.
bool parse_address(const char* text, uint16_t default_port, Address* out);
// "a.b.c.d:port", or "aa:bb:cc:dd:ee:ff/port" for ad hoc, into out (at least 24 bytes).
void format_address(const Address& a, char* out, size_t cap);
// v0.67.0 whether a stranger on the internet can have this address: not one of a home network, of the machine
// itself, of many at once or a reserved one, and no port below 1024 (where well-known services are).
bool on_internet(const Address& a);

class Socket {
public:
    virtual ~Socket() {}
    // One datagram (at most kMaxPacket bytes). False if it could not be sent now.
    virtual bool send(const Address& to, const uint8_t* data, size_t n) = 0;
    // v1.0.6 like send, but the packet is given up after a few routers: this home's own opens for what `to` sends, and
    // `to` never gets it. False: can't be done here.
    virtual bool send_short(const Address&, const uint8_t*, size_t) { return false; }
    // The next waiting datagram, without blocking: its size, or -1 when none waits. Longer
    // datagrams than `cap` are dropped.
    virtual int recv(Address* from, uint8_t* buf, size_t cap) = 0;
    // To everyone on the local link on `port` (discovery).
    virtual bool broadcast(uint16_t port, const uint8_t* data, size_t n) = 0;
    // This end's address (its port is the one bound).
    virtual Address local() const = 0;
};

// v1.0.1 a connection whose bytes arrive in order (TCP), and who makes them. Nothing here waits.
class Stream {
public:
    virtual ~Stream() {}
    // How many of the bytes were taken: 0 while it is being made or has no room now, -1 when it is broken.
    virtual int send(const uint8_t* p, size_t n) = 0;
    // How many bytes came in: 0 when none wait, -1 when it is closed or broken.
    virtual int recv(uint8_t* p, size_t cap) = 0;
};
class Dialer {
public:
    virtual ~Dialer() {}
    virtual Stream* dial(const Address& to) = 0;  // null: not now. Whoever asked deletes it.
};

}  // namespace net

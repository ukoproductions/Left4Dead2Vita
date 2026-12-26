// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The Vita's transports for our protocol (source/net/socket.h). [Ours]
//
// - UDP over Wi-Fi: Direct IP and LAN games (an access point's network).
// - Ad hoc: the Vitas' own link with no access point, the PSP-style PDP datagram sockets
//   (a MAC address and a port), as vitaQuake uses on the Vita.
//
// Nothing is set up until a multiplayer screen asks: the network stack takes a memory pool of
// its own (kNetPoolSize), which is freed again when multiplayer is left.
#pragma once

#include <stdint.h>

#include "socket.h"

namespace net {

// [Est] vitaQuake's figure (1 MiB) for sceNetInit's pool.
constexpr int kNetPoolSize = 1024 * 1024;

// Brings up the network stack (the Net module, sceNetInit, sceNetCtlInit). True when it is up.
bool vita_net_up();
// Takes it down again (after every socket is closed).
void vita_net_down();
// Wi-Fi's IPv4 address (host byte order), or 0 when not connected to an access point.
uint32_t vita_wifi_ip();

// A UDP socket on `port` (0: any free port), non-blocking, allowed to broadcast. Null on failure.
Socket* open_udp(uint16_t port);
// v0.59.2 [vitaQuake] The ad hoc link: the PSP ad hoc module, sceNetAdhocInit,
// sceNetAdhocctlInit with our title id, then the system's network check dialog in PSP ad hoc
// mode, which joins (or forms) the link. Until it has, nothing sent reaches the other Vitas.
// adhoc_connect starts it (true: already joined, or the dialog opened); adhoc_poll each frame:
// 0 still connecting, 1 joined, -1 failed or cancelled. While adhoc_dialog_active(), the frame
// must be swapped with vglSwapBuffers(GL_TRUE).
bool adhoc_connect();
int adhoc_poll();
bool adhoc_dialog_active();
// A PDP socket on `port` (the link must be joined). Null on failure.
Socket* open_adhoc(uint16_t port);
// v0.59.2: packets sent, failed and received by the open sockets, and the last send error (for
// the log; no addresses).
struct Traffic {
    uint32_t sent = 0, send_failed = 0, received = 0;
    int last_error = 0;
};
Traffic traffic();
void close_socket(Socket* s);

// v0.67.0 the addresses of up to 8 computers known by name, looked up on threads of their own (the system's call
// waits for the answer). v1.0.1 three at a time, each name up to three times: a lookup fails now and then, and one that
// hangs holds nobody else up. vita_resolved: each frame, the next address found and whose it is; false: none (yet).
// vita_resolving: they are still at it. Only `places` of static storage. vita_net_down() ends it.
struct NamedPlace {
    const char* host;
    uint16_t port;
};
void vita_resolve(const NamedPlace* places, int n);
bool vita_resolved(int* which, Address* out);
bool vita_resolving();

// v1.0.1 TCP, for the message servers (net/meet.h). Nothing in it waits.
Dialer* vita_dialer();

}  // namespace net

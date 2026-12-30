// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// [Ours] See socket_vita.h.
#include "socket_vita.h"

#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/pspnet_adhoc.h>
#include <psp2/pspnet_adhocctl.h>
#include <psp2/netcheck_dialog.h>
#include <psp2/sysmodule.h>
#include <psp2/kernel/threadmgr.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>

#include "../platform/log.h"
#include "wire.h"

namespace net {

namespace {

void* s_pool = nullptr;
bool s_net = false, s_ctl = false, s_adhoc = false;
bool s_linked = false, s_dialog = false;  // v0.59.2: joined the ad hoc link; its dialog open
Traffic s_traffic;

// v0.67.0 looking up names (vita_resolve).
constexpr int kNames = 8, kNameThreads = 3, kNameTries = 3;
const NamedPlace* s_names = nullptr;
int s_names_n = 0;
Address s_named[kNames];
std::atomic<int> s_named_state[kNames];  // 0 not found, 1 found, 2 handed out
std::atomic<int> s_names_next{0}, s_names_busy{0};
std::atomic<bool> s_names_stop{false};
std::atomic<int> s_resolver[kNameThreads];
SceUID s_names_thread[kNameThreads] = {-1, -1, -1};

int resolve_entry(SceSize, void* arg) {
    const int me = *static_cast<const int*>(arg);
    const int rid = sceNetResolverCreate("l4d2vita_names", nullptr, 0);
    if (rid >= 0) {
        s_resolver[me] = rid;
        while (!s_names_stop) {
            const int turn = s_names_next++;
            if (turn >= s_names_n * kNameTries) break;
            const int k = turn % s_names_n;
            if (s_named_state[k]) continue;
            if (turn >= s_names_n) sceKernelDelayThread(700 * 1000);
            SceNetInAddr a;
            memset(&a, 0, sizeof a);
            if (s_names_stop || sceNetResolverStartNtoa(rid, s_names[k].host, &a, 2 * 1000 * 1000, 2, 0) < 0 || !a.s_addr) continue;  // [Obs] 2 s, twice
            s_named[k].ip = sceNetNtohl(a.s_addr);
            s_named[k].port = s_names[k].port;
            s_named_state[k] = 1;
        }
        s_resolver[me] = -1;
        sceNetResolverDestroy(rid);
    }
    --s_names_busy;
    return 0;
}

void end_resolve() {
    s_names_stop = true;
    for (int t = 0; t < kNameThreads; ++t) {
        if (s_names_thread[t] < 0) continue;
        const int rid = s_resolver[t];
        if (rid >= 0) sceNetResolverAbort(rid, 0);
        sceKernelWaitThreadEnd(s_names_thread[t], nullptr, nullptr);
        sceKernelDeleteThread(s_names_thread[t]);
        s_names_thread[t] = -1;
    }
}

int count_send(int r, size_t n) {
    if (r == static_cast<int>(n) || (r >= 0 && n == 0)) {
        ++s_traffic.sent;
        return 1;
    }
    ++s_traffic.send_failed;
    s_traffic.last_error = r;
    return 0;
}

class UdpSocket : public Socket {
public:
    explicit UdpSocket(int fd, uint16_t port) : fd_(fd), port_(port) {}
    ~UdpSocket() override { sceNetSocketClose(fd_); }
    bool send(const Address& to, const uint8_t* data, size_t n) override {
        if (to.adhoc || n > kMaxPacket) return false;
        SceNetSockaddrIn a;
        memset(&a, 0, sizeof a);
        a.sin_len = sizeof a;
        a.sin_family = SCE_NET_AF_INET;
        a.sin_port = sceNetHtons(to.port);
        a.sin_addr.s_addr = sceNetHtonl(to.ip);
        return count_send(sceNetSendto(fd_, data, static_cast<unsigned>(n), 0, reinterpret_cast<SceNetSockaddr*>(&a), sizeof a), n) != 0;
    }
    bool send_short(const Address& to, const uint8_t* data, size_t n) override {
        // [Ours] four routers: this home's own and, where the provider has one of his own for many homes, that one; between
        // two homes there are more. (ZeroTier's program does the same with two.)
        const int few = 4;
        int usual = 64;  // [RFC 1700]
        unsigned int len = sizeof usual;
        sceNetGetsockopt(fd_, SCE_NET_IPPROTO_IP, SCE_NET_IP_TTL, &usual, &len);
        if (usual <= few || sceNetSetsockopt(fd_, SCE_NET_IPPROTO_IP, SCE_NET_IP_TTL, &few, sizeof few) < 0) return false;
        const bool sent = send(to, data, n);
        if (sceNetSetsockopt(fd_, SCE_NET_IPPROTO_IP, SCE_NET_IP_TTL, &usual, sizeof usual) < 0) LOGI("net: a packet's way can't be made long again");
        return sent;
    }
    int recv(Address* from, uint8_t* buf, size_t cap) override {
        SceNetSockaddrIn a;
        unsigned int len = sizeof a;
        const int n = sceNetRecvfrom(fd_, buf, static_cast<unsigned>(cap), 0, reinterpret_cast<SceNetSockaddr*>(&a), &len);
        if (n < 0) return -1;  // nothing waiting (non-blocking), or an error
        ++s_traffic.received;
        *from = Address();
        from->ip = sceNetNtohl(a.sin_addr.s_addr);
        from->port = sceNetNtohs(a.sin_port);
        return n;
    }
    bool broadcast(uint16_t port, const uint8_t* data, size_t n) override {
        Address to;
        to.ip = SCE_NET_INADDR_BROADCAST;
        to.port = port;
        return send(to, data, n);
    }
    Address local() const override {
        Address a;
        a.ip = vita_wifi_ip();
        a.port = port_;
        return a;
    }

private:
    int fd_;
    uint16_t port_;
};

// v1.0.1 [Obs] the errors of this stack are BSD's: while a connection is being made, sending and receiving say that
// there is none yet; what became of it is reported by the next call after.
class TcpStream : public Stream {
public:
    explicit TcpStream(int fd) : fd_(fd) {}
    ~TcpStream() override { sceNetSocketClose(fd_); }
    int send(const uint8_t* p, size_t n) override {
        const int r = sceNetSend(fd_, p, static_cast<unsigned>(n), 0);
        if (r > 0) stands_ = true;
        return r >= 0 ? r : not_now(r) ? 0 : -1;
    }
    int recv(uint8_t* p, size_t cap) override {
        const int r = sceNetRecv(fd_, p, static_cast<unsigned>(cap), 0);
        if (r > 0) return r;
        return r == 0 ? (stands_ ? -1 : 0) : not_now(r) ? 0 : -1;
    }

private:
    bool not_now(int r) const {
        const unsigned e = static_cast<unsigned>(r);
        return e == SCE_NET_ERROR_EAGAIN || e == SCE_NET_ERROR_EINTR || e == SCE_NET_ERROR_ENOBUFS ||
               (!stands_ && (e == SCE_NET_ERROR_EINPROGRESS || e == SCE_NET_ERROR_EALREADY || e == SCE_NET_ERROR_ENOTCONN));
    }
    int fd_;
    bool stands_ = false;
};

class TcpDialer : public Dialer {
public:
    Stream* dial(const Address& to) override {
        if (to.adhoc || !vita_net_up()) return nullptr;
        const int fd = sceNetSocket("l4d2vita_tcp", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, SCE_NET_IPPROTO_TCP);
        if (fd < 0) return nullptr;
        int on = 1, room = 16 * 1024;  // [Ours] small messages only: four of these must fit into the pool with the game's socket
        sceNetSetsockopt(fd, SCE_NET_SOL_SOCKET, SCE_NET_SO_NBIO, &on, sizeof on);
        sceNetSetsockopt(fd, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVBUF, &room, sizeof room);
        sceNetSetsockopt(fd, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDBUF, &room, sizeof room);
        sceNetSetsockopt(fd, SCE_NET_IPPROTO_TCP, SCE_NET_TCP_NODELAY, &on, sizeof on);
        SceNetSockaddrIn a;
        memset(&a, 0, sizeof a);
        a.sin_len = sizeof a;
        a.sin_family = SCE_NET_AF_INET;
#ifdef L4D2VITA_ONLINE_TEST  // a test program in an emulator (never a release): nothing leaves that computer
        a.sin_addr.s_addr = sceNetHtonl(0x7F000001u);
        sceNetBind(fd, reinterpret_cast<SceNetSockaddr*>(&a), sizeof a);
#endif
        a.sin_port = sceNetHtons(to.port);
        a.sin_addr.s_addr = sceNetHtonl(to.ip);
        const int r = sceNetConnect(fd, reinterpret_cast<SceNetSockaddr*>(&a), sizeof a);
        const unsigned e = static_cast<unsigned>(r);
        if (r < 0 && e != SCE_NET_ERROR_EINPROGRESS && e != SCE_NET_ERROR_EAGAIN && e != SCE_NET_ERROR_EALREADY) {
            LOGI("net: no connection (0x%08X)", e);
            sceNetSocketClose(fd);
            return nullptr;
        }
        return new TcpStream(fd);
    }
};

class AdhocSocket : public Socket {
public:
    AdhocSocket(int id, const SceNetEtherAddr& mac, uint16_t port) : id_(id), mac_(mac), port_(port) {}
    ~AdhocSocket() override { sceNetAdhocPdpDelete(id_, 0); }
    bool send(const Address& to, const uint8_t* data, size_t n) override {
        if (!to.adhoc || n > kMaxPacket) return false;
        SceNetEtherAddr dst;
        memcpy(dst.data, to.mac, 6);
        const int r = sceNetAdhocPdpSend(id_, &dst, to.port, data, static_cast<int>(n), 0, SCE_NET_ADHOC_F_NONBLOCK);
        return count_send(r >= 0 ? static_cast<int>(n) : r, n) != 0;
    }
    int recv(Address* from, uint8_t* buf, size_t cap) override {
        SceNetEtherAddr src;
        SceUShort16 port = 0;
        int len = static_cast<int>(cap);
        const int r = sceNetAdhocPdpRecv(id_, &src, &port, buf, &len, 0, SCE_NET_ADHOC_F_NONBLOCK);
        if (r < 0 || len < 0) return -1;
        ++s_traffic.received;
        *from = Address();
        from->adhoc = true;
        memcpy(from->mac, src.data, 6);
        from->port = port;
        return len;
    }
    bool broadcast(uint16_t port, const uint8_t* data, size_t n) override {
        Address to;
        to.adhoc = true;
        memset(to.mac, 0xFF, 6);
        to.port = port;
        return send(to, data, n);
    }
    Address local() const override {
        Address a;
        a.adhoc = true;
        memcpy(a.mac, mac_.data, 6);
        a.port = port_;
        return a;
    }

private:
    int id_;
    SceNetEtherAddr mac_;
    uint16_t port_;
};

}  // namespace

bool vita_net_up() {
    if (s_net && s_ctl) return true;
    if (sceSysmoduleLoadModule(SCE_SYSMODULE_NET) < 0) {
        LOGI("net: the Net module did not load");
        return false;
    }
    if (!s_net) {
        if (!s_pool) s_pool = malloc(kNetPoolSize);
        if (!s_pool) {
            LOGI("net: no memory for the network pool");
            return false;
        }
        SceNetInitParam p;
        p.memory = s_pool;
        p.size = kNetPoolSize;
        p.flags = 0;
        const int r = sceNetInit(&p);
        if (r < 0) {
            LOGI("net: sceNetInit failed (0x%08X)", static_cast<unsigned>(r));
            free(s_pool);
            s_pool = nullptr;
            return false;
        }
        s_net = true;
    }
    if (!s_ctl) {
        const int r = sceNetCtlInit();
        if (r < 0) {
            LOGI("net: sceNetCtlInit failed (0x%08X)", static_cast<unsigned>(r));
            return false;
        }
        s_ctl = true;
    }
    LOGI("net: up (pool %d KB)", kNetPoolSize / 1024);
    return true;
}

void vita_resolve(const NamedPlace* places, int n) {
    end_resolve();
    // v1.0.4 the network first, from here: the threads call straight into its module, and a call into a module that is not
    // loaded stops the program. 1.0.3 did so at every start with the invites on, before anything else had used the
    // network; and later, between two lobbies, with the network down, no name was found.
    s_names_n = 0;
    if (!vita_net_up()) return;
    s_names = places;
    s_names_n = n < kNames ? n : kNames;
    for (std::atomic<int>& k : s_named_state) k = 0;
    s_names_next = 0;
    s_names_stop = false;
    static const int which[kNameThreads] = {0, 1, 2};
    for (int t = 0; t < kNameThreads; ++t) {
        s_resolver[t] = -1;
        SceUID id = sceKernelCreateThread("net_names", resolve_entry, 0x10000100 + 20, 0x10000, 0, SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, nullptr);
        ++s_names_busy;
        if (id < 0 || sceKernelStartThread(id, sizeof which[t], const_cast<int*>(&which[t])) < 0) {
            LOGI("net: no thread to look up names");
            if (id >= 0) sceKernelDeleteThread(id);
            id = -1;
            --s_names_busy;
        }
        s_names_thread[t] = id;
    }
}

bool vita_resolved(int* which, Address* out) {
    for (int k = 0; k < s_names_n; ++k) {
        if (s_named_state[k] != 1) continue;
        s_named_state[k] = 2;
        *which = k;
        *out = s_named[k];
        return true;
    }
    return false;
}

bool vita_resolving() { return s_names_busy > 0; }

Dialer* vita_dialer() {
    static TcpDialer d;
    return &d;
}

void vita_net_down() {
    end_resolve();
    if (s_dialog) {
        sceNetCheckDialogAbort();
        sceNetCheckDialogTerm();
        s_dialog = false;
    }
    if (s_linked) {
        sceNetCtlAdhocDisconnect();
        s_linked = false;
    }
    if (s_adhoc) {
        sceNetAdhocctlTerm();
        sceNetAdhocTerm();
        s_adhoc = false;
    }
    if (s_ctl) {
        sceNetCtlTerm();
        s_ctl = false;
    }
    if (s_net) {
        sceNetTerm();
        s_net = false;
    }
    free(s_pool);
    s_pool = nullptr;
    LOGI("net: down");
}

uint32_t vita_wifi_ip() {
    if (!s_ctl) return 0;
    int state = 0;
    if (sceNetCtlInetGetState(&state) < 0 || state != SCE_NETCTL_STATE_CONNECTED) return 0;
    SceNetCtlInfo info;
    if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) < 0) return 0;
    SceNetInAddr a;
    if (sceNetInetPton(SCE_NET_AF_INET, info.ip_address, &a) <= 0) return 0;
    return sceNetNtohl(a.s_addr);
}

Socket* open_udp(uint16_t port) {
    if (!vita_net_up()) return nullptr;
    const int fd = sceNetSocket("l4d2vita", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, SCE_NET_IPPROTO_UDP);
    if (fd < 0) {
        LOGI("net: no UDP socket (0x%08X)", static_cast<unsigned>(fd));
        return nullptr;
    }
    int on = 1;
    sceNetSetsockopt(fd, SCE_NET_SOL_SOCKET, SCE_NET_SO_NBIO, &on, sizeof on);
    sceNetSetsockopt(fd, SCE_NET_SOL_SOCKET, SCE_NET_SO_BROADCAST, &on, sizeof on);
    SceNetSockaddrIn a;
    memset(&a, 0, sizeof a);
    a.sin_len = sizeof a;
    a.sin_family = SCE_NET_AF_INET;
    a.sin_port = sceNetHtons(port);
    a.sin_addr.s_addr = 0;  // any
#ifdef L4D2VITA_ONLINE_TEST  // v0.67.0 a test program in an emulator (never a release): nothing leaves that computer
    a.sin_addr.s_addr = sceNetHtonl(0x7F000001u);
#endif
    if (sceNetBind(fd, reinterpret_cast<SceNetSockaddr*>(&a), sizeof a) < 0) {
        LOGI("net: UDP port %u is taken", static_cast<unsigned>(port));
        sceNetSocketClose(fd);
        return nullptr;
    }
    unsigned int len = sizeof a;
    if (sceNetGetsockname(fd, reinterpret_cast<SceNetSockaddr*>(&a), &len) >= 0) port = sceNetNtohs(a.sin_port);
    LOGI("net: UDP socket on port %u", static_cast<unsigned>(port));
    return new UdpSocket(fd, port);
}

bool adhoc_connect() {
    if (s_linked) return true;
    if (s_dialog) return true;
    if (!vita_net_up()) return false;
    if (!s_adhoc) {
        if (sceSysmoduleLoadModule(SCE_SYSMODULE_PSPNET_ADHOC) < 0) {
            LOGI("net: the ad hoc module did not load");
            return false;
        }
        int r = sceNetAdhocInit();
        if (r < 0) {
            LOGI("net: sceNetAdhocInit failed (0x%08X)", static_cast<unsigned>(r));
            return false;
        }
        // [vitaQuake] the title id as the ad hoc id (reserved type), so only this game's Vitas meet.
        SceNetAdhocctlAdhocId id;
        memset(&id, 0, sizeof id);
        id.type = SCE_NET_ADHOCCTL_ADHOCTYPE_RESERVED;
        memcpy(id.data, "LFDV00010", SCE_NET_ADHOCCTL_ADHOCID_LEN);
        r = sceNetAdhocctlInit(&id);
        if (r < 0) {
            LOGI("net: sceNetAdhocctlInit failed (0x%08X)", static_cast<unsigned>(r));
            sceNetAdhocTerm();
            return false;
        }
        s_adhoc = true;
    }
    // [vitaQuake] the system's dialog joins the link: PSP ad hoc mode, no group name, no
    // time-out, the title id as the communication id.
    static SceNetAdhocctlGroupName group;
    memset(group.data, 0, sizeof group.data);
    SceNetCheckDialogParam p;
    sceNetCheckDialogParamInit(&p);
    p.groupName = &group;
    memcpy(&p.npCommunicationId.data, "LFDV00010", 9);
    p.npCommunicationId.term = '\0';
    p.npCommunicationId.num = 0;
    p.mode = SCE_NETCHECK_DIALOG_MODE_PSP_ADHOC_CONN;
    p.timeoutUs = 0;
    const int r = sceNetCheckDialogInit(&p);
    if (r < 0) {
        LOGI("net: the ad hoc dialog did not open (0x%08X)", static_cast<unsigned>(r));
        return false;
    }
    s_dialog = true;
    LOGI("net: joining the ad hoc link");
    return true;
}

int adhoc_poll() {
    if (s_linked) return 1;
    if (!s_dialog) return -1;
    if (sceNetCheckDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED) return 0;
    SceNetCheckDialogResult res;
    memset(&res, 0, sizeof res);
    sceNetCheckDialogGetResult(&res);
    sceNetCheckDialogTerm();
    s_dialog = false;
    int state = 0;
    sceNetCtlAdhocGetState(&state);
    LOGI("net: ad hoc dialog done (result 0x%08X, state %d)", static_cast<unsigned>(res.result), state);
    if (res.result < 0) return -1;
    s_linked = true;
    return 1;
}

bool adhoc_dialog_active() { return s_dialog; }

Traffic traffic() { return s_traffic; }

Socket* open_adhoc(uint16_t port) {
    if (!s_linked) {
        LOGI("net: not on the ad hoc link yet");
        return nullptr;
    }
    SceNetEtherAddr mac;
    if (sceNetAdhocctlGetEtherAddr(&mac) < 0) {
        LOGI("net: no ad hoc address");
        return nullptr;
    }
    // [vitaQuake] a PDP socket with a 0x2000-byte buffer.
    const int sock = sceNetAdhocPdpCreate(&mac, port, 0x2000, 0);
    if (sock < 0) {
        LOGI("net: no ad hoc socket on port %u (0x%08X)", static_cast<unsigned>(port), static_cast<unsigned>(sock));
        return nullptr;
    }
    LOGI("net: ad hoc socket on port %u", static_cast<unsigned>(port));
    return new AdhocSocket(sock, mac, port);
}

void close_socket(Socket* s) { delete s; }

}  // namespace net

// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// [Ours] See multiplayer.h.
#include "multiplayer.h"

#include <stdio.h>

#include <psp2/kernel/rng.h>
#include <string.h>

#include "../net/socket_vita.h"
#include "../platform/file.h"
#include "../platform/log.h"

namespace mp {

namespace {

// [Ours] the port a game finder or a joining Vita uses on the ad hoc link (the host is on
// net::kDefaultPort); UDP takes any free port.
constexpr uint16_t kAdhocClientPort = net::kDefaultPort + 1;

// v0.67.0 [Ours] seconds: a list that is empty for this long says so; Quick Match looks for a game for a time in
// this range (by lot: of two who look at once, the first to give up hosts and the other finds it).
// v1.0.1 kQuickServed: through the message servers (net/meet.h), once one of them is reached: all lobbies there are known
// at once, and a new one within a second.
constexpr double kNoneFound = 25.0, kNoneServed = 6.0;
constexpr double kQuickOnline[2] = {14.0, 24.0}, kQuickHere[2] = {3.0, 7.0}, kQuickServed[2] = {4.0, 9.0};
constexpr double kQuickPick = 1.5;  // after the first game that fits: a better one may answer
constexpr double kReach = 12.0;     // v1.0.1 so long a chosen game's way is waited for

#ifdef L4D2VITA_ONLINE_TEST
// A test program (never a release): its table is the one on this computer that online_test.txt names, a line
// "a.b.c.d:port" each. It looks up no names and asks nobody else.
constexpr bool kAnywhere = true;
#else
constexpr bool kAnywhere = false;
// v1.0.1 where players meet (net/meet.h): MQTT servers open to everybody without a name or password ([Obs] their makers' pages:
// HiveMQ, EMQX, Eclipse Mosquitto and Eclipse), then two that tell a computer its address (Google's and Cloudflare's).
// They are other people's and promise nothing: any one of them is enough, and without any of them the table below is used.
const net::NamedPlace kServers[] = {{"broker.hivemq.com", 1883}, {"broker.emqx.io", 1883}, {"test.mosquitto.org", 1883}, {"mqtt.eclipseprojects.io", 1883},
                                    {"stun.l.google.com", 19302}, {"stun.cloudflare.com", 3478}};
constexpr int kServersN = static_cast<int>(sizeof kServers / sizeof kServers[0]), kMirrorsFrom = 4;
// [Obs] where clients of the table begin when they know nobody yet: run for everybody by the makers of BitTorrent,
// Transmission, uTorrent and libtorrent (each in its own program's sources or manual).
const net::NamedPlace kPlaces[] = {{"router.bittorrent.com", 6881},
                                   {"dht.transmissionbt.com", 6881},
                                   {"router.utorrent.com", 6881},
                                   {"dht.libtorrent.org", 25401}};
#endif

void copy(char* out, size_t cap, const std::string& s) {
    size_t n = s.size() < cap - 1 ? s.size() : cap - 1;
    memcpy(out, s.data(), n);
    out[n] = 0;
}

uint32_t random32() {
    uint32_t v = 0;
    sceKernelGetRandomNumber(&v, sizeof v);
    return v;
}

// [Data] the game's words for why a join failed or a lobby ended (l4d360ui_english.txt).
const char* failure_token(const net::Client& c) {
    using S = net::Client::State;
    if (c.state() == S::Rejected) {
        switch (c.reject_reason()) {
            case net::RejectReason::Full: return "#L4D360UI_WaitScreen_GameFull";
            case net::RejectReason::Version: return "#L4D360UI_SystemLink_OldClient_Title";
            case net::RejectReason::InGame: return "Game in progress";  // [Ours] no string in the game
            case net::RejectReason::Kicked: return "#L4D360UI_MsgBx_KickedFromSession";  // v0.67.0
            default: return "#L4D360UI_WaitScreen_SystemLinkFailed";
        }
    }
    if (c.state() == S::Failed) return "#L4D360UI_WaitScreen_SystemLinkFailed";
    switch (c.disconnect_reason()) {
        case net::DisconnectReason::TimedOut: return "#L4D360UI_MsgBx_DisconnectedFromServer";
        case net::DisconnectReason::Kicked: return "#L4D360UI_MsgBx_KickedFromSession";
        default: return "#L4D360UI_MsgBx_DisconnectedFromSession";
    }
}

void fill_lobby(const net::Lobby& l, menu::LobbyView* v) {
    v->mode = l.mode;
    v->map = l.map;
    v->difficulty = l.difficulty;
    for (int i = 0; i < 4; ++i) {
        menu::LobbyView::Player& p = v->players[i];
        p.present = l.players[i].present;
        p.name = l.players[i].name;
        p.character = l.players[i].character;
        p.ready = l.players[i].ready;
    }
}

}  // namespace

void Multiplayer::set_identity(uint32_t build, const std::string& name) {
    build_ = build;
    name_ = name.empty() ? std::string("Player") : name;  // [Ours] when the system won't say
}

bool Multiplayer::has_map(const char* name) const {
    for (const std::string& m : maps_)
        if (strcasecmp(m.c_str(), name) == 0) return true;
    return maps_.empty();
}

bool Multiplayer::open_socket(int access, bool hosting) {
    if (socket_ && access_ == access && socket_hosting_ == hosting) return true;
    close_socket();
    access_ = access;
    socket_hosting_ = hosting;
    if (access == menu::kAccessLan) socket_ = net::open_adhoc(hosting ? net::kDefaultPort : kAdhocClientPort);
    else socket_ = net::open_udp(hosting ? net::kDefaultPort : 0);
    if (!socket_ && access != menu::kAccessLan && hosting) socket_ = net::open_udp(0);  // v0.67.0 [Ours] the port is taken: any
    online_.carry(socket_);
    return socket_ != nullptr;
}

void Multiplayer::close_socket() {
    leave_online();
    online_.carry(nullptr);
    if (socket_) net::close_socket(socket_);
    socket_ = nullptr;
}

// ---- v0.67.0 the internet ----

void Multiplayer::go_online(net::Online::Role role, double now) {
    leave_online();
    if (!allowed_ || access_ != menu::kAccessPublic || !socket_) return;
    uint8_t secret[32];
    sceKernelGetRandomNumber(secret, sizeof secret);
    online_.dialer(net::vita_dialer());
    online_.begin(role, secret, kAnywhere, now);
    places_known_ = false;
    named_at_ = online_since_ = now;
#ifdef L4D2VITA_ONLINE_TEST
    // Lines "server a.b.c.d:port", "mirror a.b.c.d:port"; those without a word are the table's.
    plat::FileData f;
    const std::string list = places_.substr(0, places_.rfind('/')) + "/online_test.txt";
    if (plat::read_file(list.c_str(), &f)) {
        test_list_.assign(reinterpret_cast<const char*>(f.data), f.size);
        f.release();
    }
    for (size_t at = 0; at < test_list_.size();) {
        const size_t end = test_list_.find_first_of("\r\n", at);
        const std::string line = test_list_.substr(at, end - at);
        net::Address a;
        if (line.size() > 7 && net::parse_address(line.c_str() + 7, 1, &a)) {
            if (line.compare(0, 7, "server ") == 0) online_.server(a);
            if (line.compare(0, 7, "mirror ") == 0) online_.mirror(a);
        }
        if (end == std::string::npos) break;
        at = end + 1;
    }
#else
    net::vita_resolve(kServers, kServersN);
#endif
    LOGI("mp: online as %s", role == net::Online::Role::Host ? "host" : "seeker");
}

void Multiplayer::begin_places() {
    places_known_ = true;
    int known = 0;
#ifdef L4D2VITA_ONLINE_TEST
    for (size_t at = 0; at < test_list_.size();) {
        const size_t end = test_list_.find_first_of("\r\n", at);
        net::Address a;
        if (net::parse_address(test_list_.substr(at, end - at).c_str(), 1, &a)) online_.node(a), ++known;
        if (end == std::string::npos) break;
        at = end + 1;
    }
#else
    // Those that answered the last time, 6 bytes each, and the well-known ones.
    plat::FileData f;
    if (plat::read_file(places_.c_str(), &f)) {
        for (size_t at = 0; at + 6 <= f.size && known < 32; at += 6, ++known) {
            const uint8_t* b = f.data + at;
            net::Address a;
            a.ip = static_cast<uint32_t>(b[0]) << 24 | static_cast<uint32_t>(b[1]) << 16 | static_cast<uint32_t>(b[2]) << 8 | b[3];
            a.port = static_cast<uint16_t>(b[4] << 8 | b[5]);
            online_.node(a);
        }
        f.release();
    }
    net::vita_resolve(kPlaces, static_cast<int>(sizeof kPlaces / sizeof kPlaces[0]));
#endif
    LOGI("mp: no message server answers: by the table, %d places known", known);
}

void Multiplayer::leave_online() {
    if (!online_.on()) return;
    const net::Meet& t = online_.meet();
    LOGI("mp: no longer online: %d servers, %d games, %d answered, %d people, %d knocks, own address %s%s", t.up(), t.games(), t.answered(), t.people(), t.knocks(),
         t.found_self() ? "known" : "unknown", t.strict() ? ", strict router" : "");
    net::Address good[32];
    const int n = online_.table() ? online_.dht().good(good, 32) : 0;
    if (online_.table())
        LOGI("mp: the table: %d answers, %u requests, %d places kept, router %d", online_.dht().answers(), static_cast<unsigned>(online_.dht().sent()), n,
             static_cast<int>(online_.dht().router()));
#ifndef L4D2VITA_ONLINE_TEST
    if (n >= 4) {
        uint8_t b[32 * 6];
        for (int i = 0; i < n; ++i) {
            for (int k = 0; k < 4; ++k) b[i * 6 + k] = static_cast<uint8_t>(good[i].ip >> (24 - 8 * k));
            b[i * 6 + 4] = static_cast<uint8_t>(good[i].port >> 8);
            b[i * 6 + 5] = static_cast<uint8_t>(good[i].port);
        }
        plat::write_file(places_.c_str(), b, static_cast<size_t>(n) * 6);
    }
#endif
    online_.end();
}

// [Ours] the words: the game has none for this.
std::string Multiplayer::online_line() const {
    if (access_ != menu::kAccessPublic) return "";
    const bool host = role_ == Role::Hosting;
    if (!online_.on()) return host ? "" : "Games on this Wi-Fi only";
    switch (online_.state(clock_)) {
        case net::Online::State::Looking: return online_.table() ? "The game servers don't answer: looking another way..." : "Going online...";
        case net::Online::State::Nobody:
            return host ? "Can't reach the internet: only players on this Wi-Fi see this lobby" : "Can't reach the internet: games on this Wi-Fi only";
        default: break;
    }
    std::string s = "Online";
    const net::Meet& t = online_.meet();
    if (!t.up()) s = "Online by the slow way: it can take half a minute";
    else if (!t.found_self() && clock_ - online_since_ > 6.0) return "Online, but this network lets nobody through to this Vita";
    if (online_.strict()) return s + (host ? ". Your router is strict: some players can't join" : ". Your router is strict: some games can't be joined");
    if (host && t.up()) {
        s = t.shown() ? "Online: everyone can find this lobby" : "Online: putting this lobby on the list...";
        const int n = t.games();
        if (t.shown() && n) s += n == 1 ? " (1 other is open)" : " (" + std::to_string(n) + " others are open)";
    }
    return s;
}

// Quick Match: the best of the games that fit, or a lobby of one's own ([Data] "#L4D360UI_QuickMatch_Tip": "Join a
// game online that best matches your experience level"; [Ours] there are no levels here: the fullest, then the nearest).
bool Multiplayer::quick_match(const menu::Menu& m, double now) {
    host_mode_ = m.game_mode();
    host_map_ = m.start_map();
    host_difficulty_ = m.difficulty();
    host_access_ = menu::kAccessPublic;
    character_ = m.character();
    browse(menu::kAccessPublic, m.online(), now);
    if (!socket_) return false;
    const double* const t = m.online() ? kQuickOnline : kQuickHere;
    quick_ = true;
    const double lot = (random32() % 1024) / 1023.0;
    quick_until_ = now + t[0] + (t[1] - t[0]) * lot;
    quick_more_ = m.online() ? kQuickServed[0] + (kQuickServed[1] - kQuickServed[0]) * lot : 0;
    quick_seen_ = 0;
    quick_no_.clear();
    LOGI("mp: quick match (%s), looking for %.0f s", host_mode_.c_str(), quick_until_ - now);
    return true;
}

void Multiplayer::quick_update(double now, menu::Menu* m) {
    menu::LobbyView& v = m->lobby;
    if (role_ == Role::Joining) {
        const net::Client::State st = client_.state();
        if (st == net::Client::State::Connected) quick_ = false;  // in
        if (st != net::Client::State::Rejected && st != net::Client::State::Failed) return;
        // Full by now, or out of reach: on with the search.
        quick_no_.push_back(joining_);
        const double until = quick_until_;
        browse(menu::kAccessPublic, allowed_, now);
        quick_ = true;
        quick_until_ = until > now + 5.0 ? until : now + 5.0;
        quick_seen_ = 0;
    }
    if (role_ != Role::Browsing) return;
    v = menu::LobbyView();
    v.state = menu::LobbyView::State::Searching;
    v.access = access_;
    if (quick_more_ > 0 && online_.meet().up()) {  // v1.0.1 a message server is there: it won't be long now
        if (quick_until_ > now + quick_more_) quick_until_ = now + quick_more_;
        quick_more_ = 0;
    }
    const net::Browser::Game* best = nullptr;
    for (const net::Browser::Game& g : browser_.games()) {
        if (g.info.protocol != net::kProtocolVersion || g.info.build != build_ || g.info.state != net::LobbyState::Lobby) continue;
        if (g.info.players >= g.info.max_players || host_mode_ != g.info.mode || !has_map(g.info.map)) continue;
        bool no = false;
        for (const net::Address& a : quick_no_) no |= a == g.addr;
        if (no) continue;
        if (!best || g.info.players > best->info.players || (g.info.players == best->info.players && g.ping < best->ping)) best = &g;
    }
    if (best) {
        if (quick_seen_ <= 0) quick_seen_ = now;
        if (now - quick_seen_ < kQuickPick) return;
        const net::Address to = best->addr;
        const std::string name = best->info.host_name;
        LOGI("mp: quick match found %s's game", name.c_str());
        start_client(to, name, now);
        return;
    }
    if (now < quick_until_) return;
    for (const net::Meet::Far& g : online_.meet().far(now, browser_))  // v1.0.1 the way to one that fits is just being opened
        if (!g.hopeless && g.info.build == build_ && g.info.players < g.info.max_players && host_mode_ == g.info.mode && has_map(g.info.map)) return;
    // Nobody has one: this Vita hosts.
    quick_ = false;
    LOGI("mp: quick match found no game: hosting");
    browser_.stop();
    role_ = Role::Hosting;
    if (!start_host(now)) {
        v.state = menu::LobbyView::State::Failed;
        v.failure = "#L4D360UI_WaitScreen_SystemLinkFailed";
        close_socket();
        net::vita_net_down();
        role_ = Role::None;
    }
}

void Multiplayer::kick(int slot, double now) {
    if (!hosting() || !host_.connected(slot)) return;
    LOGI("mp: %s was sent away", host_.lobby().players[slot].name);
    host_.kick(slot, now);
}

void Multiplayer::browse(int access, bool online, double now) {
    if (role_ == Role::Hosting) host_.stop(now);
    if (role_ == Role::Joining) client_.disconnect(now);
    role_ = Role::Browsing;
    allowed_ = online;
    quick_ = false;
    looking_since_ = now;
    found_.clear();
    found_lobby_.clear();
    wanted_ = 0;
    pending_ = Pending::None;
    if (access == menu::kAccessLan && net::adhoc_poll() != 1) {
        // v0.59.2: join the ad hoc link first (the system's dialog); update() goes on.
        close_socket();
        access_ = access;
        if (net::adhoc_connect()) pending_ = Pending::Browse;
        else LOGI("mp: can't join the ad hoc link");
        return;
    }
    if (!open_socket(access, false)) {
        LOGI("mp: can't look for games (%s)", access == menu::kAccessLan ? "ad hoc" : "Wi-Fi");
        return;
    }
    browser_.start(&online_, net::kDefaultPort, now, access == menu::kAccessLan ? 0 : 1);
    LOGI("mp: looking for %s games", access == menu::kAccessLan ? "LAN (ad hoc)" : "Wi-Fi");
    go_online(net::Online::Role::Seeker, now);
}

bool Multiplayer::host(const menu::Menu& m, double now) {
    browser_.stop();
    if (role_ == Role::Joining) client_.disconnect(now);
    role_ = Role::Hosting;
    pending_ = Pending::None;
    host_mode_ = m.game_mode();
    host_map_ = m.start_map();
    host_difficulty_ = m.difficulty();
    host_access_ = m.access();
    character_ = m.character();
    allowed_ = m.online();
    quick_ = false;
    if (host_access_ == menu::kAccessLan && net::adhoc_poll() != 1) {
        // v0.59.2: join the ad hoc link first; update() opens the lobby once it is joined.
        close_socket();
        access_ = host_access_;
        if (!net::adhoc_connect()) {
            LOGI("mp: can't join the ad hoc link");
            return false;
        }
        pending_ = Pending::Host;
        return true;
    }
    return start_host(now);
}

bool Multiplayer::start_host(double now) {
    if (!open_socket(host_access_ == menu::kAccessLan ? menu::kAccessLan : menu::kAccessPublic, true)) {
        LOGI("mp: can't host (no socket)");
        return false;
    }
    net::HostConfig c;
    c.build = build_;
    copy(c.name, sizeof c.name, name_);
    c.character = static_cast<uint8_t>(character_);
    sceKernelGetRandomNumber(c.secret, sizeof c.secret);
    c.network = host_access_ == menu::kAccessLan ? 0 : 1;
    c.lobby = random32() | 1u;  // v0.67.0
    if (!host_.start(&online_, c, now)) return false;
    share_at_ = 0;
    net::Lobby& l = host_.lobby();
    copy(l.mode, sizeof l.mode, host_mode_);
    copy(l.map, sizeof l.map, host_map_);
    l.difficulty = static_cast<uint8_t>(host_difficulty_);
    l.listed = host_access_ != menu::kAccessPrivate;
    LOGI("mp: hosting %s on %s, %s (build %u)", l.map,
         host_access_ == menu::kAccessLan ? "LAN (ad hoc)" : l.listed ? "Public (Wi-Fi)" : "Private (Wi-Fi)", l.mode, static_cast<unsigned>(build_));
    if (l.listed) go_online(net::Online::Role::Host, now);
    return true;
}

// v1.0.0 the leader's EDIT GAME SETTINGS and PERMISSIONS, while the lobby is open.
void Multiplayer::change_settings(const menu::Menu& m) {
    if (!hosting() || host_.lobby().state != net::LobbyState::Lobby || !*m.start_map()) return;
    host_mode_ = m.game_mode();
    host_map_ = m.start_map();
    host_difficulty_ = m.difficulty();
    net::Lobby& l = host_.lobby();
    copy(l.mode, sizeof l.mode, host_mode_);
    copy(l.map, sizeof l.map, host_map_);
    l.difficulty = static_cast<uint8_t>(host_difficulty_);
    host_.lobby_changed();
    LOGI("mp: the lobby is for %s %s now, difficulty %d", l.mode, l.map, host_difficulty_);
}

void Multiplayer::change_access(const menu::Menu& m, double now) {
    if (!hosting() || access_ == menu::kAccessLan || m.access() == menu::kAccessLan) return;  // [Data] a LAN game's stays
    host_access_ = m.access();
    allowed_ = m.online();
    net::Lobby& l = host_.lobby();
    l.listed = host_access_ != menu::kAccessPrivate;
    host_.lobby_changed();
    if (l.listed) go_online(net::Online::Role::Host, now);
    else leave_online();
    LOGI("mp: the lobby is %s now", l.listed ? "public" : "private");
}

// v0.59.2: every 5 s while active, what went over the network (counts only, no addresses).
void Multiplayer::log_traffic(double now) {
    if (now < traffic_at_) return;
    traffic_at_ = now + 5.0;
    const net::Traffic t = net::traffic();
    LOGI("mp: role %d, packets sent %u (failed %u, last error 0x%08X), received %u", static_cast<int>(role_),
         static_cast<unsigned>(t.sent), static_cast<unsigned>(t.send_failed), static_cast<unsigned>(t.last_error),
         static_cast<unsigned>(t.received));
    if (!online_.on()) return;
    const net::Meet& w = online_.meet();  // v1.0.1
    LOGI("mp: online: state %d, servers %d (last failures %d %d %d %d), shown on %d, %d games, %d answered, %d people, %d knocks, own address %s, router %s",
         static_cast<int>(online_.state(now)), w.up(), w.why(0), w.why(1), w.why(2), w.why(3), w.shown(), w.games(), w.answered(), w.people(), w.knocks(),
         w.found_self() ? "known" : "unknown", w.strict() ? "strict" : "fine");
    if (online_.table())
        LOGI("mp: the table: %d answers, %u requests, noted at %d+%d places, %d looking, %d knocks, router %d", online_.dht().answers(),
             static_cast<unsigned>(online_.dht().sent()), online_.dht().told(0), online_.dht().told(1), online_.people(), online_.knocks(),
             static_cast<int>(online_.dht().router()));
}

void Multiplayer::start_client(const net::Address& to, const std::string& host_name, double now) {
    browser_.stop();
    leave_online();  // v0.67.0 found: the table is left alone, the opening in the routers stays
    role_ = Role::Joining;
    joining_ = to;
    joining_host_ = host_name;
    ready_ = false;
    net::ClientConfig c;
    c.build = build_;
    copy(c.name, sizeof c.name, name_);
    c.character = static_cast<uint8_t>(character_);
    c.nonce = random32();
    client_.connect(&online_, to, c, now);
}

bool Multiplayer::join_found(int index, double now) {
    if (role_ != Role::Browsing || index < 0 || index >= static_cast<int>(found_.size()) || !socket_) return false;
    const net::Address to = found_[static_cast<size_t>(index)];
    if (!to.valid()) {  // v1.0.1 its host has answered, the way is still being opened: update() goes on
        wanted_ = found_lobby_[static_cast<size_t>(index)];
        wanted_until_ = now + kReach;
        joining_host_.clear();
        for (const net::Meet::Far& g : online_.meet().far(now, browser_))
            if (g.info.lobby == wanted_) joining_host_ = g.info.host_name;
        LOGI("mp: joining %s's game, once there is a way to it", joining_host_.c_str());
        return true;
    }
    std::string name;
    for (const auto& g : browser_.games())
        if (g.addr == to) name = g.info.host_name;
    LOGI("mp: joining %s's game", name.c_str());
    start_client(to, name, now);
    return true;
}

bool Multiplayer::join_address(const char* text, double now) {
    net::Address a;
    if (!net::parse_address(text, net::kDefaultPort, &a)) {
        LOGI("mp: not an address");
        return false;
    }
    if (!open_socket(menu::kAccessPublic, false)) return false;
    LOGI("mp: joining by address");  // the address itself is not logged
    start_client(a, std::string(), now);
    return true;
}

void Multiplayer::set_info(int character, bool ready) {
    character_ = character;
    ready_ = ready;
    if (role_ == Role::Hosting) {
        host_.lobby().players[0].character = static_cast<uint8_t>(character);
        host_.lobby_changed();
    } else if (role_ == Role::Joining) {
        net::PlayerInfo pi;
        copy(pi.name, sizeof pi.name, name_);
        pi.character = static_cast<uint8_t>(character);
        pi.ready = ready;
        client_.set_info(pi);
    }
}

bool Multiplayer::start_game(double now, net::Start* out, int* host_character) {
    const char* mode = host_mode_.c_str();
    const char* map = host_map_.c_str();
    const int difficulty = host_difficulty_;
    if (!hosting()) return false;
    net::Lobby& l = host_.lobby();
    // [Ours] each player's survivor: their own choice if no one before them (by slot) took
    // it, then the survivors left in order for the rest (Random included).
    bool taken[4] = {false, false, false, false};
    int got[net::kMaxPlayers];
    for (int s = 0; s < net::kMaxPlayers; ++s) {
        got[s] = -1;
        if (!l.players[s].present) continue;
        const int c = l.players[s].character;
        if (c >= 0 && c < 4 && !taken[c]) {
            got[s] = c;
            taken[c] = true;
        }
    }
    for (int s = 0; s < net::kMaxPlayers; ++s) {
        if (!l.players[s].present || got[s] >= 0) continue;
        for (int c = 0; c < 4 && got[s] < 0; ++c)
            if (!taken[c]) {
                got[s] = c;
                taken[c] = true;
            }
    }
    for (int s = 0; s < net::kMaxPlayers; ++s)
        if (l.players[s].present && got[s] >= 0) l.players[s].character = static_cast<uint8_t>(got[s]);
    *host_character = got[0] >= 0 ? got[0] : 0;
    net::Start st;
    snprintf(st.mode, sizeof st.mode, "%s", mode);
    snprintf(st.map, sizeof st.map, "%s", map);
    st.difficulty = static_cast<uint8_t>(difficulty < 0 ? 0 : difficulty > 3 ? 3 : difficulty);
    st.seed = static_cast<uint32_t>(now * 1000.0) | 1u;
    host_.start_game(st);
    leave_online();  // v0.67.0 nobody can join any more
    *out = st;
    host_.set_timeout(net::kGameTimeout);
    host_.update(now);
    LOGI("mp: game started: %s %s, %d players", mode, map, players());
    return true;
}

bool Multiplayer::take_start(net::Start* out, int* character) {
    if (!have_start_ || role_ != Role::Joining) return false;
    have_start_ = false;
    *out = start_;
    const int slot = client_.slot();
    const int c = slot >= 0 && slot < net::kMaxPlayers ? client_.lobby().players[slot].character : 0;
    *character = c >= 0 && c < 4 ? c : 0;
    client_.set_timeout(net::kGameTimeout);
    return true;
}

// v0.67.0 while a map loads.
void Multiplayer::still_here(double now) {
    if (role_ == Role::Hosting && pending_ == Pending::None) host_.still_here(now);
    if (role_ == Role::Joining) client_.still_here(now);
}

void Multiplayer::update_game(double now) {
    log_traffic(now);
    if (role_ == Role::Hosting && pending_ == Pending::None) host_.update(now);
    if (role_ == Role::Joining) client_.update(now);
}

const char* Multiplayer::name_of(int character) {
    if (role_ != Role::Hosting && role_ != Role::Joining) return "";
    const net::Lobby& l = role_ == Role::Hosting ? host_.lobby() : client_.lobby();
    for (const net::LobbyPlayer& p : l.players)
        if (p.present && p.character == character) return p.name;
    return "";
}

int Multiplayer::players() {
    const net::Lobby& l = role_ == Role::Hosting ? host_.lobby() : client_.lobby();
    return l.count();
}

void Multiplayer::leave(double now) {
    have_start_ = false;
    quick_ = false;
    if (role_ == Role::Hosting) host_.stop(now);
    if (role_ == Role::Joining) client_.disconnect(now);
    browser_.stop();
    close_socket();
    if (role_ != Role::None) net::vita_net_down();  // gives back the network pool (and leaves the ad hoc link)
    role_ = Role::None;
    pending_ = Pending::None;
    found_.clear();
    found_lobby_.clear();
    wanted_ = 0;
}

void Multiplayer::update(double now, menu::Menu* m) {
    if (role_ == Role::None) return;
    if (pending_ != Pending::None) {
        const int r = net::adhoc_poll();
        if (r == 0) {
            if (pending_ == Pending::Host) m->lobby.state = menu::LobbyView::State::Joining;
            return;
        }
        const Pending p = pending_;
        pending_ = Pending::None;
        if (r < 0) {
            LOGI("mp: the ad hoc link was not joined");
            if (p == Pending::Host) {
                m->lobby.state = menu::LobbyView::State::Failed;
                m->lobby.failure = "#L4D360UI_WaitScreen_SystemLinkFailed";
            }
            close_socket();
            net::vita_net_down();
            role_ = Role::None;
            return;
        }
        if (p == Pending::Browse) {
            browse(menu::kAccessLan, false, now);
        } else if (!start_host(now)) {
            m->lobby.state = menu::LobbyView::State::Failed;
            m->lobby.failure = "#L4D360UI_WaitScreen_SystemLinkFailed";
            close_socket();
            net::vita_net_down();
            role_ = Role::None;
            return;
        }
    }
    log_traffic(now);
    if (online_.on()) {  // v0.67.0
#ifndef L4D2VITA_ONLINE_TEST
        net::Address a;
        int which;
        while (net::vita_resolved(&which, &a)) {
            if (places_known_) online_.guide(a);
            else if (which < kMirrorsFrom) online_.server(a);
            else online_.mirror(a);
        }
        // v1.0.1 no name was found (no Wi-Fi yet?): again.
        if (!places_known_ && !online_.meet().up() && now - named_at_ > 20.0 && !net::vita_resolving()) {
            named_at_ = now;
            net::vita_resolve(kServers, kServersN);
        }
        if (online_.table() && !places_known_ && !net::vita_resolving()) begin_places();
#else
        if (online_.table() && !places_known_) begin_places();
#endif
        if (role_ == Role::Hosting && host_.running()) online_.offer(host_.info());
        online_.update(now, role_ == Role::Browsing ? &browser_ : nullptr);
    }
    clock_ = now;
    m->net_line = role_ == Role::Joining ? std::string() : online_line();
    switch (role_) {
        case Role::None: return;
        case Role::Browsing: {
            browser_.update(now);
            if (quick_) {
                quick_update(now, m);
                return;
            }
            if (wanted_) {  // v1.0.1
                menu::LobbyView& v = m->lobby;
                for (const auto& g : browser_.games())
                    if (g.info.lobby == wanted_) {
                        wanted_ = 0;
                        start_client(net::Address(g.addr), std::string(g.info.host_name), now);
                        return;
                    }
                bool there = false;
                for (const net::Meet::Far& g : online_.meet().far(now, browser_)) there |= g.info.lobby == wanted_;
                v.state = menu::LobbyView::State::Joining;
                v.access = access_;
                v.players[0].name = joining_host_;
                if (there && now < wanted_until_) return;
                LOGI("mp: join ended (%s)", there ? "no way through" : "the lobby is gone");
                leave(now);
                v.state = menu::LobbyView::State::Failed;
                v.failure = there ? "The two routers don't let you connect to this player. Another game may work, or another network."  // [Ours]
                                  : "#L4D360UI_MsgBx_DisconnectedFromSession";
                return;
            }
            m->none_found = now - looking_since_ > (online_.meet().up() ? kNoneServed : kNoneFound);
            m->games.clear();
            found_.clear();
            found_lobby_.clear();
            auto show = [&](const net::Info& i, const net::Address& at, float ping, int reach) {
                menu::FoundGame f;
                f.host = i.host_name;  // the host's PSN name
                f.mode = i.mode;
                f.map = i.map;
                f.players = i.players;
                f.max_players = i.max_players;
                f.difficulty = i.difficulty;
                f.in_game = i.state == net::LobbyState::InGame;
                f.ping = static_cast<int>(ping * 1000.f + 0.5f);
                f.compatible = i.protocol == net::kProtocolVersion && i.build == build_;
                f.reach = reach;
                m->games.push_back(f);
                found_.push_back(at);
                found_lobby_.push_back(i.lobby);
            };
            for (const auto& g : browser_.games()) show(g.info, g.addr, g.ping, 0);
            // v1.0.1 then those whose host has answered, but which this Vita doesn't reach itself (yet).
            for (const net::Meet::Far& g : online_.meet().far(now, browser_)) show(g.info, net::Address(), 0, g.hopeless ? 2 : 1);
            return;
        }
        case Role::Hosting: {
            host_.update(now);
            net::Host::Event e;
            while (host_.poll_event(&e)) {
                const char* who = host_.lobby().players[e.slot].name;
                if (e.type == net::Host::Event::Joined) LOGI("mp: %s joined", who);
                else if (e.type == net::Host::Event::Left) LOGI("mp: a player left (slot %d, reason %d)", e.slot, static_cast<int>(e.reason));
            }
            menu::LobbyView& v = m->lobby;
            v.state = menu::LobbyView::State::In;
            v.host = true;
            v.you = 0;
            v.access = host_access_;
            fill_lobby(host_.lobby(), &v);
            if (access_ != menu::kAccessPublic) {
                share_.clear();
            } else if (host_.lobby().state == net::LobbyState::Lobby && now >= share_at_) {
                // The host's own address, for them to give friends. v0.67.0 every other second and only in the lobby:
                // asking the system takes 2 ms in Vita3K, and this did it on every frame of the game.
                share_at_ = now + 2.0;
                share_.clear();
                net::Address me;
                me.ip = net::vita_wifi_ip();
                me.port = net::kDefaultPort;
                if (me.ip) {
                    char t[32];
                    net::format_address(me, t, sizeof t);
                    share_ = t;
                }
            }
            v.share = share_;
            return;
        }
        case Role::Joining: {
            client_.update(now);
            if (quick_) {  // v0.67.0
                quick_update(now, m);
                if (role_ != Role::Joining) return;
            }
            menu::LobbyView& v = m->lobby;
            v.host = false;
            v.access = access_ == menu::kAccessPublic && !client_.lobby().listed ? menu::kAccessPrivate : access_;
            using S = net::Client::State;
            const S st = client_.state();
            if (st == S::Requesting || st == S::Challenged) {
                v.state = menu::LobbyView::State::Joining;
                v.players[0].name = joining_host_;
            } else if (st == S::Connected) {
                v.state = menu::LobbyView::State::In;
                v.you = client_.slot();
                fill_lobby(client_.lobby(), &v);
                if (!has_map(client_.lobby().map)) {  // [Data] as the game does with a campaign that isn't installed
                    LOGI("mp: %s is not on this Vita: out of the lobby", client_.lobby().map);
                    leave(now);
                    v.state = menu::LobbyView::State::Failed;
                    v.failure = "#L4D360UI_Lobby_MissingContent_Message";
                    return;
                }
                net::Start s;
                if (client_.take_start(&s)) {
                    LOGI("mp: the host started %s", s.map);
                    start_ = s;  // v0.61.0 for take_start
                    have_start_ = true;
                }
            } else {
                if (v.state != menu::LobbyView::State::Failed) LOGI("mp: join ended (%s)", failure_token(client_));
                v.state = menu::LobbyView::State::Failed;
                v.failure = failure_token(client_);
            }
            return;
        }
    }
}

}  // namespace mp

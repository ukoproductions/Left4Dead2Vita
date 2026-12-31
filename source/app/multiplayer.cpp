// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// [Ours] See multiplayer.h.
#include "multiplayer.h"

#include <algorithm>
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

// v0.67.0 [Ours] seconds: a list that is empty for this long says so (v1.0.1 kNoneServed: once a message server is reached).
constexpr double kNoneFound = 25.0, kNoneServed = 6.0;
constexpr double kReach = 12.0;  // v1.0.1 so long a chosen game's way is waited for
// v1.0.3 [Ours] the way to a lobby one was invited to (the servers have to be reached first); an invite that is not said again
// is over (the host says it every 15 s at the least); a friend who has not answered for so long is not there.
constexpr double kReachInvited = 18.0, kCallStays = 40.0, kNoAnswer = 6.0;
constexpr size_t kFriends = 20, kCalled = 4;
constexpr int kEnough = 3, kFarTooMuch = 8;  // refusals: of one name, and of all; then no more questions until the game is started again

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
            case net::RejectReason::Finale: return "#L4D360UI_WaitScreen_GameInFinale";   // v1.0.6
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
    v->in_game = l.state != net::LobbyState::Lobby;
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
    ear_.call_me(name);  // v1.0.3
    online_.invites().call_me(name);
}

void Multiplayer::set_data_dir(const char* dir) {
    places_ = std::string(dir) + "/online.dat";
    friends_file_ = std::string(dir) + "/friends.txt";
    plat::FileData f;
    if (!plat::read_file(friends_file_.c_str(), &f)) return;
    const std::string all(reinterpret_cast<const char*>(f.data), f.size);
    f.release();
    for (size_t at = 0; at < all.size() && friends_.size() < kFriends;) {
        const size_t end = all.find_first_of("\r\n", at);
        Friend fr;
        fr.name = all.substr(at, end - at);
        if (!net::Meet::plain_name(fr.name).empty()) friends_.push_back(fr);
        if (end == std::string::npos) break;
        at = end + 1;
    }
}

bool Multiplayer::has_map(const char* name) const {
    for (const std::string& m : maps_)
        if (strcasecmp(m.c_str(), name) == 0) return true;
    return maps_.empty();
}

bool Multiplayer::open_socket(int access, bool hosting) {
    ear_.stop();  // v1.0.3 whatever this is for hears invites itself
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
    near_stop();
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
    online_.maker([](void*) { return net::open_udp(0); }, nullptr);  // v1.0.6
    online_.begin(role, secret, kAnywhere, now);
    if (role == net::Online::Role::Host && host_access_ == menu::kAccessPrivate) {  // v1.0.3 for those who are invited
        online_.invites().hide(true);
        online_.only_servers(true);
    }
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
    const bool host = role_ == Role::Hosting && !quick_.on();  // (Quick Match's isn't settled yet)
    if (!online_.on()) return host ? "" : "Games on this Wi-Fi only";
    if (host && host_access_ == menu::kAccessPrivate) {  // v1.0.3
        if (online_.meet().up()) return "Private: only players you invite can join";
        return clock_ - online_since_ > 8.0 ? "The game servers don't answer: invites can't be sent" : "Going online...";
    }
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

// Quick Match: the best of the games that fit, or a lobby of one's own (net/quick.h decides).
bool Multiplayer::quick_match(const menu::Menu& m, double now) {
    host_mode_ = m.game_mode();
    host_map_ = m.start_map();
    host_difficulty_ = m.difficulty();
    host_access_ = menu::kAccessPublic;
    character_ = m.character();
    browse(menu::kAccessPublic, m.online(), now);
    if (!socket_) return false;
    quick_.start(m.online(), random32(), now);
    LOGI("mp: quick match (%s), looking for %.0f s", host_mode_.c_str(), quick_.left(now));
    return true;
}

void Multiplayer::look_again(double now) {
    const net::Quick q = quick_;
    browse(menu::kAccessPublic, allowed_, now);
    quick_ = q;
}

// v1.0.2 the lobbies on this Wi-Fi, while one's own is open: over a socket of its own, the lobby's has the players.
void Multiplayer::near_start(double now) {
    near_stop();
    near_socket_ = net::open_udp(0);
    if (near_socket_) near_.start(near_socket_, net::kDefaultPort, now, 1);
}

void Multiplayer::near_stop() {
    near_.stop();
    if (near_socket_) net::close_socket(near_socket_);
    near_socket_ = nullptr;
}

void Multiplayer::quick_update(double now, menu::Menu* m) {
    using Do = net::Quick::Do;
    menu::LobbyView& v = m->lobby;
    const net::Quick::Fits fits = [this](const net::Info& i) {
        return i.protocol == net::kProtocolVersion && i.build == build_ && i.state != net::LobbyState::Finale && i.players < i.max_players && host_mode_ == i.mode &&
               has_map(i.map);
    };
    if (role_ == Role::Joining) {
        const net::Client::State st = client_.state();
        if (st == net::Client::State::Connected) quick_.stop();  // in
        if (st != net::Client::State::Rejected && st != net::Client::State::Failed) return;
        quick_.refused(now);
        look_again(now);
    } else if (role_ == Role::Hosting) {  // v1.0.2 the lobby is open; is there another one to go to?
        near_.update(now);
        std::vector<net::Info> others = online_.meet().listed();
        if (near_socket_)
            for (const net::Browser::Game& g : near_.games()) others.push_back(g.info);
        const Do d = quick_.host(now, host_.info().lobby, players(), !online_.on() || online_.meet().shown() > 0, others, fits);
        if (d == Do::Stay) {
            quick_.stop();
            near_stop();
            return;
        }
        if (d == Do::Again) {
            LOGI("mp: quick match: somebody else has one open too: going there");
            look_again(now);
        }
    }
    v = menu::LobbyView();
    v.state = menu::LobbyView::State::Searching;
    v.access = access_;
    if (role_ != Role::Browsing) return;
    net::Browser::Game g;
    const Do d = quick_.look(now, browser_, online_.meet(), fits, &g);
    if (d == Do::Join) {
        LOGI("mp: quick match found %s's game", g.info.host_name);
        start_client(g.addr, g.info.host_name, now);
    } else if (d == Do::Host) {
        LOGI("mp: quick match found no game: hosting");
        browser_.stop();
        role_ = Role::Hosting;
        if (start_host(now)) {
            near_start(now);
            return;
        }
        quick_.stop();
        v.state = menu::LobbyView::State::Failed;
        v.failure = "#L4D360UI_WaitScreen_SystemLinkFailed";
        close_socket();
        net::vita_net_down();
        role_ = Role::None;
    }
}

// ---- v1.0.3 invites ----

void Multiplayer::listen(bool agreed, bool playing, double now) {
    if (role_ != Role::None) return;
    if (!agreed) {
        if (ear_.on()) {
            ear_.stop();
            net::vita_net_down();
        }
        called_.clear();
        return;
    }
    if (!ear_.on()) {
        uint8_t secret[32];
        sceKernelGetRandomNumber(secret, sizeof secret);
        ear_.start(net::Meet::Role::Listener, nullptr, net::vita_dialer(), secret, kAnywhere, now);
        if (!ear_.on()) return;
        ear_named_ = now;
        ear_at_ = 0;
#ifdef L4D2VITA_ONLINE_TEST
        plat::FileData f;
        const std::string list = places_.substr(0, places_.rfind('/')) + "/online_test.txt";
        if (plat::read_file(list.c_str(), &f)) {
            test_list_.assign(reinterpret_cast<const char*>(f.data), f.size);
            f.release();
        }
        for (size_t at = 0; at < test_list_.size();) {
            const size_t end = test_list_.find_first_of("\r\n", at);
            net::Address a;
            if (test_list_.compare(at, 7, "server ") == 0 && net::parse_address(test_list_.substr(at + 7, end - at - 7).c_str(), 1, &a)) ear_.server(a);
            if (end == std::string::npos) break;
            at = end + 1;
        }
        static const net::NamedPlace kHere[] = {{"localhost", 1883}};  // v1.0.4 the names are looked up as in the game; this one is this computer
        net::vita_resolve(kHere, 1);
#else
        net::vita_resolve(kServers, kMirrorsFrom);
#endif
        LOGI("mp: friends can invite this player now");
    }
#ifndef L4D2VITA_ONLINE_TEST
    net::Address a;
    int which;
    while (net::vita_resolved(&which, &a))
        if (which < kMirrorsFrom) ear_.server(a);
    // No Wi-Fi yet? Asked again now and then, seldom while a map is on.
    if (!ear_.up() && now - ear_named_ > (playing ? 300.0 : 30.0) && !net::vita_resolving()) {
        ear_named_ = now;
        net::vita_resolve(kServers, kMirrorsFrom);
    }
#endif
    if (now < ear_at_) return;
    ear_at_ = playing ? now + 0.25 : now;  // [Ours] four times a second does while a map is on
    ear_.update(now, nullptr);
    hear(ear_, now);
}

void Multiplayer::hear(net::Meet& from, double now) {
    net::Meet::Invitation v;
    while (from.take_invitation(&v)) {
        size_t i = 0;
        while (i < called_.size() && memcmp(called_[i].v.key, v.key, sizeof v.key) != 0) ++i;
        if (v.gone) {  // v1.0.6 (a game that is on can be joined)
            if (i < called_.size()) called_.erase(called_.begin() + static_cast<long>(i));
            continue;
        }
        if (i == called_.size()) {
            if (called_.size() >= kCalled) continue;
            called_.push_back(Called());
            called_[i].id = ++called_id_;
            LOGI("mp: %s invites this player", v.info.host_name);
        } else if (called_[i].v.round != v.round) {
            called_[i].id = ++called_id_;  // once more
        }
        called_[i].v = v;
        called_[i].heard = now;
    }
}

void Multiplayer::show_invite(double now, menu::Menu* m) {
    if (online_.on()) hear(online_.invites(), now);
    asked_id_ = 0;
    for (size_t i = 0; i < called_.size();) {
        const Called& c = called_[i];
        if (now - c.heard > kCallStays) {
            called_.erase(called_.begin() + static_cast<long>(i));
            continue;
        }
        ++i;
        int of_this_name = 0;
        bool no = refused_.size() >= static_cast<size_t>(kFarTooMuch);
        for (const Refused& r : refused_) {
            no |= memcmp(r.v.key, c.v.key, sizeof c.v.key) == 0 && r.v.round == c.v.round;
            of_this_name += strcmp(r.v.info.host_name, c.v.info.host_name) == 0;
        }
        if (no || of_this_name >= kEnough || asked_id_) continue;
        asked_id_ = c.id;
        menu::Invite& o = m->invite;
        const net::Info& f = c.v.info;
        o.id = c.id;
        o.from = f.host_name;
        o.mode = f.mode;
        o.map = f.map;
        o.players = f.players;
        o.max_players = f.max_players;
        o.difficulty = f.difficulty;
        o.compatible = f.protocol == net::kProtocolVersion && f.build == build_;
        o.have_map = has_map(f.map);
        o.in_finale = f.state == net::LobbyState::Finale;
    }
    m->invite.on = asked_id_ != 0;
}

void Multiplayer::refuse_invite() {
    for (const Called& c : called_)
        if (c.id == asked_id_) refused_.push_back({c.v});
}

bool Multiplayer::join_invite(double now) {
    net::Meet::Invitation v;
    bool there = false;
    for (size_t i = 0; i < called_.size() && !there; ++i)
        if (called_[i].id == asked_id_) {
            v = called_[i].v;
            called_.erase(called_.begin() + static_cast<long>(i));
            there = true;
        }
    if (!there) return false;
    refused_.clear();
    LOGI("mp: joining %s's game, by invite", v.info.host_name);
    browse(menu::kAccessPublic, true, now);
    if (!online_.on()) return false;
    online_.only_servers(true);
    online_.invites().want(v.key, v.info);
    wanted_ = v.info.lobby;
    wanted_until_ = now + kReachInvited;
    by_invite_ = true;
    joining_host_ = v.info.host_name;
    return true;
}

bool Multiplayer::invite(const std::string& typed, double now) {
    size_t a = typed.find_first_not_of(' ');
    const std::string name = a == std::string::npos ? std::string() : typed.substr(a, typed.find_last_not_of(' ') + 1 - a);
    const std::string plain = net::Meet::plain_name(name);
    if (plain.empty() || plain == net::Meet::plain_name(name_) || !hosting() || access_ == menu::kAccessLan) return false;
    allowed_ = true;
    if (!online_.on()) go_online(net::Online::Role::Host, now);
    if (!online_.on() || !online_.invites().invite(name)) return false;
    remember(name, now);
    LOGI("mp: %s is invited", name.c_str());
    return true;
}

void Multiplayer::remember(const std::string& name, double now) {
    const std::string plain = net::Meet::plain_name(name);
    for (size_t i = 0; i < friends_.size(); ++i)
        if (net::Meet::plain_name(friends_[i].name) == plain) {
            friends_[i].sent = now;
            return;  // it keeps its place while the list is on the screen
        }
    Friend f;
    f.name = name;
    f.sent = now;
    friends_.insert(friends_.begin(), f);
    if (friends_.size() > kFriends) friends_.pop_back();
    save_friends();
}

void Multiplayer::forget(const std::string& name) {
    for (size_t i = 0; i < friends_.size(); ++i)
        if (friends_[i].name == name) {
            friends_.erase(friends_.begin() + static_cast<long>(i));
            break;
        }
    save_friends();
}

void Multiplayer::save_friends() const {
    std::string all;
    for (const Friend& o : friends_) all += o.name + "\n";
    if (!friends_file_.empty() && !plat::write_file(friends_file_.c_str(), all.data(), all.size())) LOGI("mp: could not write %s", friends_file_.c_str());
}

void Multiplayer::show_friends(double now, menu::Menu* m) const {
    using Word = net::Meet::Word;
    m->friends.resize(friends_.size());
    for (size_t i = 0; i < friends_.size(); ++i) {
        menu::Friend& o = m->friends[i];
        o.name = friends_[i].name;
        const Word w = online_.meet().invited(o.name);
        o.word = w == Word::None ? menu::Friend::Word::None : w == Word::Has ? menu::Friend::Word::Has : now - friends_[i].sent > kNoAnswer ? menu::Friend::Word::Away : menu::Friend::Word::Sent;
        const std::string plain = net::Meet::plain_name(o.name);
        for (const menu::LobbyView::Player& p : m->lobby.players)
            if (p.present && net::Meet::plain_name(p.name) == plain) o.word = menu::Friend::Word::Here;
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
    end_play();
    role_ = Role::Browsing;
    ear_.stop();
    by_invite_ = false;
    allowed_ = online;
    quick_.stop();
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

int Multiplayer::most(const std::string& mode) const {
    const int n = most_ ? most_(mode.c_str()) : 0;
    return n < 1 || n > net::kMaxPlayers ? net::kMaxPlayers : n;
}

bool Multiplayer::host(const menu::Menu& m, double now) {
    browser_.stop();
    end_play();
    if (role_ == Role::Joining) client_.disconnect(now);
    role_ = Role::Hosting;
    ear_.stop();
    pending_ = Pending::None;
    host_mode_ = m.game_mode();
    host_map_ = m.start_map();
    host_difficulty_ = m.difficulty();
    host_access_ = m.access();
    character_ = m.character();
    allowed_ = m.online();
    quick_.stop();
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
    c.max_players = static_cast<uint8_t>(most(host_mode_));  // v1.0.6
    if (!host_.start(&online_, c, now)) return false;
    host_.expect([this](const net::Address& a) { return online_.on() && online_.meet().expects(a); });  // v1.0.3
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
    host_.set_most(most(host_mode_));  // v1.0.6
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
    const bool stays = online_.on() && !online_.table() && allowed_;
    if (stays && (l.listed || online_.meet().inviting())) {  // v1.0.3 the invites go on
        online_.invites().hide(!l.listed);
        online_.only_servers(!l.listed);
    } else if (l.listed) {
        go_online(net::Online::Role::Host, now);
    } else {
        leave_online();
    }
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

bool Multiplayer::start_game(double now, net::Start* out, int* host_character, bool sides) {
    const char* mode = host_mode_.c_str();
    const char* map = host_map_.c_str();
    const int difficulty = host_difficulty_;
    if (!hosting()) return false;
    net::Lobby& l = host_.lobby();
    // [Ours] each player's survivor: their own choice if no one before them (by slot) took
    // it, then the survivors left in order for the rest (Random included).
    bool taken[4] = {false, false, false, false};
    // v1.1.0 Who wants the infected plays them first (they have a survivor too, for when the teams change); [Ours] who leaves it
    // open goes where fewer are, the survivors before the infected.
    int in[2] = {0, 0};
    for (int s = 0; s < net::kMaxPlayers; ++s) {
        const net::LobbyPlayer& p = l.players[s];
        team_[s] = sides && p.present && p.character == net::kInfectedChoice ? 1 : 0;
        if (p.present && p.character != net::kAnyCharacter) ++in[team_[s]];
    }
    for (int s = 0; s < net::kMaxPlayers && sides; ++s)
        if (l.players[s].present && l.players[s].character == net::kAnyCharacter) team_[s] = in[1] < in[0] ? 1 : 0, ++in[team_[s]];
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
    host_.let_in(true);  // v1.0.6 who comes now takes a bot's place: the lobby stays on the lists
    begin_play(l);
    start_ = st;
    for (int s = 0; s < net::kMaxPlayers; ++s)
        if (got[s] >= 0) plays_[s] = got[s], note_had(names_[s], got[s]);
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
    begin_play(client_.lobby());  // v1.0.6
    return true;
}

// ---- v1.0.6 people come and go while a game is on ----

void Multiplayer::begin_play(const net::Lobby& l) {
    end_play();
    playing_ = true;
    for (int s = 0; s < net::kMaxPlayers; ++s) names_[s] = l.players[s].present ? l.players[s].name : "";
}

void Multiplayer::end_play() {
    playing_ = false;
    online_at_ = 0;
    guests_.clear();
    had_.clear();
    for (int s = 0; s < net::kMaxPlayers; ++s) names_[s].clear(), plays_[s] = -1;
}

void Multiplayer::note_had(const std::string& name, int character) {
    for (size_t i = 0; i < had_.size(); ++i)
        if (had_[i].name == name) had_.erase(had_.begin() + static_cast<long>(i--));
    if (had_.size() >= 32) had_.erase(had_.begin());  // [Ours]
    had_.push_back({name, character});
}

bool Multiplayer::take_guest(Guest* out) {
    if (guests_.empty()) return false;
    *out = guests_.front();
    guests_.erase(guests_.begin());
    return true;
}

int Multiplayer::seat(int slot, const bool there[4], const bool alive[4]) {
    if (!hosting() || !playing_ || !host_.connected(slot)) return -1;
    net::LobbyPlayer& p = host_.lobby().players[slot];
    bool left[4];
    for (int c = 0; c < 4; ++c) {
        left[c] = there[c];
        for (int s = 0; s < net::kMaxPlayers; ++s) left[c] = left[c] && (s == slot || plays_[s] != c);
    }
    int got = -1;
    for (const Had& h : had_)
        if (h.name == p.name && left[h.character]) got = h.character;
    if (got < 0 && p.character < 4 && left[p.character]) got = p.character;
    for (int k = 0; k < 8 && got < 0; ++k)
        if (left[k & 3] && (alive[k & 3] || k >= 4)) got = k & 3;
    if (got < 0) return -1;
    p.character = static_cast<uint8_t>(got);
    plays_[slot] = got;
    note_had(p.name, got);
    host_.lobby_changed();
    net::Start st = start_;
    copy(st.map, sizeof st.map, host_.lobby().map);
    host_.start_for(slot, st);
    LOGI("mp: %s plays survivor %d", p.name, got);
    return got;
}

void Multiplayer::now_on(const char* map) {
    if (!hosting() || !playing_) return;
    net::Lobby& l = host_.lobby();
    if (l.state == net::LobbyState::InGame && strcasecmp(l.map, map) == 0) return;
    copy(l.map, sizeof l.map, map);
    l.state = net::LobbyState::InGame;
    host_.lobby_changed();
}

void Multiplayer::finale() {
    if (!hosting() || !playing_ || host_.lobby().state == net::LobbyState::Finale) return;
    host_.lobby().state = net::LobbyState::Finale;
    host_.lobby_changed();
    LOGI("mp: the finale has begun: nobody comes in any more");
}

// v0.67.0 while a map loads.
void Multiplayer::still_here(double now) {
    if (role_ == Role::Hosting && pending_ == Pending::None) host_.still_here(now);
    if (role_ == Role::Joining) client_.still_here(now);
}

int Multiplayer::slot_of(int character) {
    if (role_ != Role::Hosting && role_ != Role::Joining) return -1;
    const net::Lobby& l = role_ == Role::Hosting ? host_.lobby() : client_.lobby();
    for (int s = 0; s < net::kMaxPlayers; ++s)
        if (l.players[s].present && l.players[s].character == character) return s;
    return -1;
}

const char* Multiplayer::name_at(int slot) {
    if ((role_ != Role::Hosting && role_ != Role::Joining) || slot < 0 || slot >= net::kMaxPlayers) return "";
    const net::LobbyPlayer& p = (role_ == Role::Hosting ? host_.lobby() : client_.lobby()).players[slot];
    return p.present ? p.name : "";
}

const char* Multiplayer::name_of(int character) {
    const int s = slot_of(character);
    return s < 0 ? "" : (role_ == Role::Hosting ? host_.lobby() : client_.lobby()).players[s].name;
}

int Multiplayer::players() {
    const net::Lobby& l = role_ == Role::Hosting ? host_.lobby() : client_.lobby();
    return l.count();
}

void Multiplayer::leave(double now) {
    have_start_ = false;
    end_play();
    quick_.stop();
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
    if (online_.on() && now >= online_at_) {  // v0.67.0
        if (playing_) online_at_ = now + 0.1;  // v1.0.6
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
    const bool looked_at = !playing_ || m->active();  // v1.0.6 the menu's words cost time
    if (looked_at) m->net_line = role_ == Role::Joining ? std::string() : online_line();
    switch (role_) {
        case Role::None: return;
        case Role::Browsing: {
            browser_.update(now);
            if (quick_.on()) {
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
                net::Meet::Far way{};
                for (const net::Meet::Far& g : online_.meet().far(now, browser_))
                    if (g.info.lobby == wanted_) there = true, way = g;
                v.state = menu::LobbyView::State::Joining;
                v.access = access_;
                v.players[0].name = joining_host_;
                if ((there || by_invite_) && now < wanted_until_) return;
                const bool served = online_.meet().up() > 0;
                LOGI("mp: join ended (%s)", there ? "no way through" : served ? "the lobby is gone" : "no server");
                if (there)  // v1.0.6 (what is needed to find out why; no addresses)
                    LOGI("mp: this router %s, theirs %s and has %d addresses; the second socket was %s", online_.strict() ? "is strict" : online_.meet().found_self() ? "is not strict" : "is not known",
                         way.strict ? "is strict" : "is not", way.ways, way.second ? "tried too" : "not tried");
                leave(now);
                v.state = menu::LobbyView::State::Failed;
                v.failure = there ? "The two routers don't let you connect to this player. Another game may work, or another network."  // [Ours]
                            : by_invite_ && !served ? "The game servers don't answer. Check your Wi-Fi and try again."  // v1.0.3 [Ours]
                            : by_invite_ ? "This lobby doesn't answer any more. It may have closed."
                                  : "#L4D360UI_MsgBx_DisconnectedFromSession";
                return;
            }
            m->none_found = now - looking_since_ > (online_.meet().up() ? kNoneServed : kNoneFound);
            m->games.clear();
            found_.clear();
            found_lobby_.clear();
            struct Found {
                menu::FoundGame f;
                net::Address at;
            };
            std::vector<Found> list;
            auto show = [&](const net::Info& i, const net::Address& at, float ping, int reach) {
                menu::FoundGame f;
                f.host = i.host_name;  // the host's PSN name
                f.mode = i.mode;
                f.map = i.map;
                f.players = i.players;
                f.max_players = i.max_players;
                f.difficulty = i.difficulty;
                f.in_game = i.state != net::LobbyState::Lobby;
                f.in_finale = i.state == net::LobbyState::Finale;  // v1.0.6
                f.ping = static_cast<int>(ping * 1000.f + 0.5f);
                f.compatible = i.protocol == net::kProtocolVersion && i.build == build_;
                f.reach = reach;
                f.id = i.lobby;  // v1.0.3
                f.have_map = has_map(i.map);
                list.push_back({f, at});
            };
            for (const auto& g : browser_.games()) show(g.info, g.addr, g.ping, 0);
            // v1.0.1 then those whose host has answered, but which this Vita doesn't reach itself (yet).
            for (const net::Meet::Far& g : online_.meet().far(now, browser_)) show(g.info, net::Address(), 0, g.hopeless ? 2 : 1);
            // v1.0.3 the ones that can be joined first.
            std::stable_partition(list.begin(), list.end(), [](const Found& o) { return o.f.open(); });
            for (const Found& o : list) {
                m->games.push_back(o.f);
                found_.push_back(o.at);
                found_lobby_.push_back(o.f.id);
            }
            return;
        }
        case Role::Hosting: {
            host_.update(now);
            net::Host::Event e;
            while (host_.poll_event(&e)) {
                const bool came = e.type == net::Host::Event::Joined;
                if (!came && e.type != net::Host::Event::Left) continue;
                if (came) names_[e.slot] = host_.lobby().players[e.slot].name;
                else plays_[e.slot] = -1;
                if (came) LOGI("mp: %s joined", names_[e.slot].c_str());
                else LOGI("mp: a player left (slot %d, reason %d)", e.slot, static_cast<int>(e.reason));
                if (playing_) guests_.push_back({e.slot, came, names_[e.slot]});  // v1.0.6
            }
            if (quick_.on()) {  // v1.0.2 it is new, and Quick Match may still go to somebody else's
                quick_update(now, m);
                if (quick_.on() || role_ != Role::Hosting) return;
            }
            if (!looked_at) return;
            menu::LobbyView& v = m->lobby;
            v.state = menu::LobbyView::State::In;
            v.host = true;
            v.you = 0;
            v.access = host_access_;
            fill_lobby(host_.lobby(), &v);
            show_friends(now, m);  // v1.0.3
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
            if (quick_.on()) {  // v0.67.0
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
                if (looked_at) fill_lobby(client_.lobby(), &v);
                for (int s = 0; s < net::kMaxPlayers && playing_; ++s) {  // v1.0.6 who came, who left, by the host's list
                    const net::LobbyPlayer& p = client_.lobby().players[s];
                    const char* const is = p.present ? p.name : "";
                    if (names_[s] == is) continue;
                    if (!names_[s].empty()) guests_.push_back({s, false, names_[s]});
                    if (*is) guests_.push_back({s, true, is});
                    names_[s] = is;
                }
                if (!playing_ && !has_map(client_.lobby().map)) {  // [Data] as the game does with a campaign that isn't installed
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

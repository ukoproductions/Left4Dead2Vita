// [Ours] See multiplayer.h.
#include "multiplayer.h"

#include <stdio.h>

#include <psp2/kernel/rng.h>
#include <string.h>

#include "../net/socket_vita.h"
#include "../platform/log.h"

namespace mp {

namespace {

// [Ours] the port a game finder or a joining Vita uses on the ad hoc link (the host is on
// net::kDefaultPort); UDP takes any free port.
constexpr uint16_t kAdhocClientPort = net::kDefaultPort + 1;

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

bool Multiplayer::open_socket(int access, bool hosting) {
    if (socket_ && access_ == access && socket_hosting_ == hosting) return true;
    close_socket();
    access_ = access;
    socket_hosting_ = hosting;
    if (access == menu::kAccessLan) socket_ = net::open_adhoc(hosting ? net::kDefaultPort : kAdhocClientPort);
    else socket_ = net::open_udp(hosting ? net::kDefaultPort : 0);
    return socket_ != nullptr;
}

void Multiplayer::close_socket() {
    if (socket_) net::close_socket(socket_);
    socket_ = nullptr;
}

void Multiplayer::browse(int access, double now) {
    if (role_ == Role::Hosting) host_.stop(now);
    if (role_ == Role::Joining) client_.disconnect(now);
    role_ = Role::Browsing;
    found_.clear();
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
    browser_.start(socket_, net::kDefaultPort, now, access == menu::kAccessLan ? 0 : 1);
    LOGI("mp: looking for %s games", access == menu::kAccessLan ? "LAN (ad hoc)" : "Wi-Fi");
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
    if (!open_socket(host_access_, true)) {
        LOGI("mp: can't host (no socket)");
        return false;
    }
    net::HostConfig c;
    c.build = build_;
    copy(c.name, sizeof c.name, name_);
    c.character = static_cast<uint8_t>(character_);
    sceKernelGetRandomNumber(c.secret, sizeof c.secret);
    c.network = host_access_ == menu::kAccessLan ? 0 : 1;
    if (!host_.start(socket_, c, now)) return false;
    net::Lobby& l = host_.lobby();
    copy(l.mode, sizeof l.mode, host_mode_);
    copy(l.map, sizeof l.map, host_map_);
    l.difficulty = static_cast<uint8_t>(host_difficulty_);
    LOGI("mp: hosting %s on %s, %s (build %u)", l.map, host_access_ == menu::kAccessLan ? "LAN (ad hoc)" : "Public (Wi-Fi)", l.mode,
         static_cast<unsigned>(build_));
    return true;
}

// v0.59.2: every 5 s while active, what went over the network (counts only, no addresses).
void Multiplayer::log_traffic(double now) {
    if (now < traffic_at_) return;
    traffic_at_ = now + 5.0;
    const net::Traffic t = net::traffic();
    LOGI("mp: role %d, packets sent %u (failed %u, last error 0x%08X), received %u", static_cast<int>(role_),
         static_cast<unsigned>(t.sent), static_cast<unsigned>(t.send_failed), static_cast<unsigned>(t.last_error),
         static_cast<unsigned>(t.received));
}

void Multiplayer::start_client(const net::Address& to, const std::string& host_name, double now) {
    browser_.stop();
    role_ = Role::Joining;
    joining_host_ = host_name;
    ready_ = false;
    net::ClientConfig c;
    c.build = build_;
    copy(c.name, sizeof c.name, name_);
    c.character = static_cast<uint8_t>(character_);
    c.nonce = random32();
    client_.connect(socket_, to, c, now);
}

bool Multiplayer::join_found(int index, double now) {
    if (role_ != Role::Browsing || index < 0 || index >= static_cast<int>(found_.size()) || !socket_) return false;
    const auto& games = browser_.games();
    std::string name;
    for (const auto& g : games)
        if (g.addr == found_[static_cast<size_t>(index)]) name = g.info.host_name;
    LOGI("mp: joining %s's game", name.c_str());
    start_client(found_[static_cast<size_t>(index)], name, now);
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
    if (role_ == Role::Hosting) host_.stop(now);
    if (role_ == Role::Joining) client_.disconnect(now);
    browser_.stop();
    close_socket();
    if (role_ != Role::None) net::vita_net_down();  // gives back the network pool (and leaves the ad hoc link)
    role_ = Role::None;
    pending_ = Pending::None;
    found_.clear();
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
            browse(menu::kAccessLan, now);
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
    switch (role_) {
        case Role::None: return;
        case Role::Browsing: {
            browser_.update(now);
            m->games.clear();
            found_.clear();
            for (const auto& g : browser_.games()) {
                menu::FoundGame f;
                f.host = g.info.host_name;  // the host's PSN name
                f.mode = g.info.mode;
                f.map = g.info.map;
                f.players = g.info.players;
                f.max_players = g.info.max_players;
                f.difficulty = g.info.difficulty;
                f.in_game = g.info.state == net::LobbyState::InGame;
                f.compatible = g.info.protocol == net::kProtocolVersion && g.info.build == build_;
                m->games.push_back(f);
                found_.push_back(g.addr);
            }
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
            v.access = access_;
            fill_lobby(host_.lobby(), &v);
            v.share.clear();
            if (access_ == menu::kAccessPublic) {
                // The host's own address, for them to give friends.
                net::Address me;
                me.ip = net::vita_wifi_ip();
                me.port = net::kDefaultPort;
                if (me.ip) {
                    char t[32];
                    net::format_address(me, t, sizeof t);
                    v.share = t;
                }
            }
            return;
        }
        case Role::Joining: {
            client_.update(now);
            menu::LobbyView& v = m->lobby;
            v.host = false;
            v.access = access_;
            using S = net::Client::State;
            const S st = client_.state();
            if (st == S::Requesting || st == S::Challenged) {
                v.state = menu::LobbyView::State::Joining;
                v.players[0].name = joining_host_;
            } else if (st == S::Connected) {
                v.state = menu::LobbyView::State::In;
                v.you = client_.slot();
                fill_lobby(client_.lobby(), &v);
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

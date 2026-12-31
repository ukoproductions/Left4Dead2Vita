// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.59.0: the menus' multiplayer: one socket, and our host, client or game finder on it
// (source/net), feeding the menu's found games and lobby (menu::FoundGame, menu::LobbyView).
// [Ours]
//
// People are shown by their PSN names (the Vita's account name), never by address. The one
// exception is the host's own address on their Public lobby, which they give to friends.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "../net/online.h"
#include "../net/quick.h"
#include "../net/session.h"
#include "menu.h"

namespace mp {

class Multiplayer {
public:
    // The build number both ends must share, and this Vita's PSN name.
    void set_identity(uint32_t build, const std::string& name);
    // v0.67.0 where the addresses to begin at the next time are kept (net/online.h).
    void set_data_dir(const char* dir);  // v1.0.3 ... and the names of the friends who were invited
    bool active() const { return role_ != Role::None; }

    // The menu's actions.
    // v0.67.0 `online`: the player agreed to go on the internet (menu::Menu::online()); else Public is this Wi-Fi.
    void browse(int access, bool online, double now);  // Action::Browse
    bool quick_match(const menu::Menu& m, double now);  // Action::QuickMatch
    void kick(int slot, double now);                    // Action::LobbyKick
    void change_settings(const menu::Menu& m);          // v1.0.0 Action::LobbySettings
    void change_access(const menu::Menu& m, double now);  // v1.0.0 Action::LobbyAccess
    bool host(const menu::Menu& m, double now);     // Action::CreateLobby (m.access(), its settings)
    bool join_found(int index, double now);         // Action::Join (an index into the games shown)
    bool join_address(const char* text, double now);  // after Action::JoinByAddress's dialog
    void set_info(int character, bool ready);       // Action::LobbyChanged
    void leave(double now);                         // Action::LeaveLobby
    // Every frame while active(): runs the network and fills m->games or m->lobby.
    void update(double now, menu::Menu* m);

    // v1.0.0 the maps on this Vita's card. Quick Match passes over games on others, and a lobby whose leader picks
    // one of those is left with the game's own message. Without a list every map counts as there.
    void add_map(const char* name) { maps_.push_back(name); }
    bool has_map(const char* name) const;
    // v1.0.6 [Data] gamemodes.txt "maxplayers": how many can play a mode together (0: not known).
    void set_most(std::function<int(const char* mode)> f) { most_ = std::move(f); }

    // v1.0.3 invites by PSN name (net/meet.h). The host's lobby screen shows how they fare (m->friends).
    // Every frame while !active(): waits to be invited, if the player `agreed` to go online. `playing`: a map is on.
    void listen(bool agreed, bool playing, double now);
    bool invite(const std::string& name, double now);  // Action::InviteFriend, or a name that was typed. False: it can't be now
    void forget(const std::string& name);              // Action::InviteForget
    void show_invite(double now, menu::Menu* m);        // the invite to ask about, into m->invite; every frame
    bool join_invite(double now);                       // Action::InviteJoin: the one shown
    void refuse_invite();                               // Action::InviteLater

    // v0.61.0 the game itself (app/net_game.h).
    bool hosting() const { return role_ == Role::Hosting && pending_ == Pending::None; }
    bool joined() const { return role_ == Role::Joining && client_.state() == net::Client::State::Connected; }
    net::Host* host_session() { return hosting() ? &host_ : nullptr; }
    net::Client* client_session() { return role_ == Role::Joining ? &client_ : nullptr; }
    // The host's START THE GAME: each player's survivor settled (their choice where nobody
    // else made it first, else one left over; 0..3), then the lobby and the start sent. The
    // host's own survivor in *host_character.
    // The lobby's own mode, map and difficulty (as made) go in *out.
    // v1.1.0 `sides`: a mode with two teams; which one each place of the lobby begins in (0 the survivors) is in team_of().
    bool start_game(double now, net::Start* out, int* host_character, bool sides = false);
    int team_of(int slot) const { return slot >= 0 && slot < net::kMaxPlayers ? team_[slot] : 0; }
    const char* name_at(int slot);  // the PSN name in that place, "" nobody's
    // A client: the host's start, once, with this player's survivor.
    bool take_start(net::Start* out, int* character);
    // v1.0.6 While a game is on people come and go. The host and everybody else: who, since the last call, one at a time.
    struct Guest {
        int slot = 0;
        bool came = false;  // else they left
        std::string name;
    };
    bool take_guest(Guest* out);
    // The host: the survivor for whoever came into `slot`, and they are told to begin. The one they had in this game, if a
    // bot has it since ([Bin] server.dll 0x1032b1a0); else the one they asked for; else the first that is left, before
    // the dead ([Ours]). `there`, `alive`: the four, by character. -1: none is left, or they are gone already.
    int seat(int slot, const bool there[4], const bool alive[4]);
    // ... a round of `map` begins: the lists say so. Then its finale does, and nobody comes in any more (net::LobbyState).
    void now_on(const char* map);
    void finale();
    // v0.67.0 while a map loads and nothing else runs: a sign of life, once a second (net::Host::still_here).
    void still_here(double now);
    // v0.62.8 the PSN name of the player playing survivor `character` (0..3), "" = a bot.
    const char* name_of(int character);
    int slot_of(int character);  // v1.0.6 whose survivor that is: their place in the lobby, -1 nobody's
    int players();  // in the lobby / game, the host included

private:
    enum class Role { None, Browsing, Hosting, Joining };
    // v0.59.2: a LAN action waiting for the ad hoc link (net::adhoc_connect's dialog).
    enum class Pending { None, Browse, Host };
    bool open_socket(int access, bool hosting);
    bool start_host(double now);
    int most(const std::string& mode) const;
    void begin_play(const net::Lobby& l);  // v1.0.6
    void end_play();
    // v0.67.0 the internet, over the socket that is open (net/online.h).
    void go_online(net::Online::Role role, double now);
    void leave_online();
    void begin_places();  // v1.0.1 no message server answers: where the table (net/dht.h) is begun at
    std::string online_line() const;  // how it goes, in words
    void quick_update(double now, menu::Menu* m);
    void look_again(double now);
    void hear(net::Meet& from, double now);
    void show_friends(double now, menu::Menu* m) const;
    void remember(const std::string& name, double now);
    void save_friends() const;
    void near_start(double now);
    void near_stop();
    void log_traffic(double now);
    void close_socket();
    void start_client(const net::Address& to, const std::string& host_name, double now);

    uint32_t build_ = 0;
    std::string name_ = "Player";
    std::vector<std::string> maps_;
    Role role_ = Role::None;
    net::Socket* socket_ = nullptr;
    int access_ = menu::kAccessLan;  // the network: LAN (ad hoc) or Public (Wi-Fi), a private game's too
    bool socket_hosting_ = false;
    net::Host host_;
    net::Client client_;
    net::Browser browser_;
    std::vector<net::Address> found_;  // the found games' addresses, by the menu's index
    // v1.0.1 ... and which lobbies they are. Some have no address yet (their host has answered, the way to it is still being
    // opened): joining one of those (wanted_) waits for it until wanted_until_.
    std::vector<uint32_t> found_lobby_;
    uint32_t wanted_ = 0;
    double wanted_until_ = 0;
    std::string joining_host_;          // the host's PSN name while joining (from the list)
    int character_ = 4;
    int team_[net::kMaxPlayers] = {};
    bool ready_ = false;
    Pending pending_ = Pending::None;
    // The lobby's settings kept while a LAN host waits for the link.
    std::string host_mode_, host_map_;
    int host_difficulty_ = 1, host_access_ = menu::kAccessLan;
    double traffic_at_ = 0;
    // v0.67.0
    net::Online online_;       // around socket_: the sessions below use it
    bool allowed_ = false;     // the player agreed to go online
    std::string places_;
    std::string test_list_;    // (test programs) online_test.txt
    double looking_since_ = 0, clock_ = 0;
    std::string share_;        // a Public host's own address, and when to look at it again
    double share_at_ = 0;
    net::Quick quick_;  // Quick Match, while it isn't settled
    // v1.0.2 ... and the lobbies on this Wi-Fi, while its own is open already.
    net::Socket* near_socket_ = nullptr;
    net::Browser near_;
    bool places_known_ = false;  // v1.0.1 begin_places was called
    // v1.0.3
    struct Friend {
        std::string name;
        double sent = -1;
    };
    std::vector<Friend> friends_;  // who was invited last comes first; kept in friends.txt
    std::string friends_file_;
    net::Meet ear_;  // waits to be invited while nothing else is online
    double ear_at_ = 0, ear_named_ = 0;
    struct Called {
        net::Meet::Invitation v;
        double heard = 0;
        uint32_t id = 0;
    };
    std::vector<Called> called_;  // the invites that stand
    struct Refused {
        net::Meet::Invitation v;
    };
    std::vector<Refused> refused_;
    uint32_t called_id_ = 0, asked_id_ = 0;
    bool by_invite_ = false;  // wanted_ is where this player was invited to
    double named_at_ = 0, online_since_ = 0;  // the servers' names were looked up last; go_online
    bool have_start_ = false;  // v0.61.0 a client: the host's start, kept for take_start
    net::Start start_;         // v1.0.6 (the host: its own, for who comes later)
    // v1.0.6
    std::function<int(const char*)> most_;
    bool playing_ = false;     // the game is on
    double online_at_ = 0;     // ... and the internet's lists are looked after ten times a second
    std::string names_[net::kMaxPlayers];  // who is in it, by slot
    int plays_[net::kMaxPlayers] = {-1, -1, -1, -1};  // the host: the survivor of each
    std::vector<Guest> guests_;
    struct Had {
        std::string name;
        int character;
    };
    std::vector<Had> had_;     // the host: who had which survivor in this game, the last one last
    void note_had(const std::string& name, int character);
};

}  // namespace mp

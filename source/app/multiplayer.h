// v0.59.0: the menus' multiplayer: one socket, and our host, client or game finder on it
// (source/net), feeding the menu's found games and lobby (menu::FoundGame, menu::LobbyView).
// [Ours]
//
// People are shown by their PSN names (the Vita's account name), never by address. The one
// exception is the host's own address on their Public lobby, which they give to friends.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "../net/session.h"
#include "menu.h"

namespace mp {

class Multiplayer {
public:
    // The build number both ends must share, and this Vita's PSN name.
    void set_identity(uint32_t build, const std::string& name);
    bool active() const { return role_ != Role::None; }

    // The menu's actions.
    void browse(int access, double now);            // Action::Browse
    bool host(const menu::Menu& m, double now);     // Action::CreateLobby (m.access(), its settings)
    bool join_found(int index, double now);         // Action::Join (an index into the games shown)
    bool join_address(const char* text, double now);  // after Action::JoinByAddress's dialog
    void set_info(int character, bool ready);       // Action::LobbyChanged
    void leave(double now);                         // Action::LeaveLobby
    // Every frame while active(): runs the network and fills m->games or m->lobby.
    void update(double now, menu::Menu* m);

    // v0.61.0 the game itself (app/net_game.h).
    bool hosting() const { return role_ == Role::Hosting && pending_ == Pending::None; }
    bool joined() const { return role_ == Role::Joining && client_.state() == net::Client::State::Connected; }
    net::Host* host_session() { return hosting() ? &host_ : nullptr; }
    net::Client* client_session() { return role_ == Role::Joining ? &client_ : nullptr; }
    // The host's START THE GAME: each player's survivor settled (their choice where nobody
    // else made it first, else one left over; 0..3), then the lobby and the start sent. The
    // host's own survivor in *host_character.
    // The lobby's own mode, map and difficulty (as made) go in *out.
    bool start_game(double now, net::Start* out, int* host_character);
    // A client: the host's start, once, with this player's survivor.
    bool take_start(net::Start* out, int* character);
    // In a game: the network alone (the menu is not shown).
    void update_game(double now);
    // v0.62.8 the PSN name of the player playing survivor `character` (0..3), "" = a bot.
    const char* name_of(int character);
    int players();  // in the lobby / game, the host included

private:
    enum class Role { None, Browsing, Hosting, Joining };
    // v0.59.2: a LAN action waiting for the ad hoc link (net::adhoc_connect's dialog).
    enum class Pending { None, Browse, Host };
    bool open_socket(int access, bool hosting);
    bool start_host(double now);
    void log_traffic(double now);
    void close_socket();
    void start_client(const net::Address& to, const std::string& host_name, double now);

    uint32_t build_ = 0;
    std::string name_ = "Player";
    Role role_ = Role::None;
    net::Socket* socket_ = nullptr;
    int access_ = menu::kAccessLan;
    bool socket_hosting_ = false;
    net::Host host_;
    net::Client client_;
    net::Browser browser_;
    std::vector<net::Address> found_;  // the found games' addresses, by the menu's index
    std::string joining_host_;          // the host's PSN name while joining (from the list)
    int character_ = 4;
    bool ready_ = false;
    Pending pending_ = Pending::None;
    // The lobby's settings kept while a LAN host waits for the link.
    std::string host_mode_, host_map_;
    int host_difficulty_ = 1, host_access_ = menu::kAccessLan;
    double traffic_at_ = 0;
    bool have_start_ = false;  // v0.61.0 a client: the host's start, kept for take_start
    net::Start start_;
};

}  // namespace mp

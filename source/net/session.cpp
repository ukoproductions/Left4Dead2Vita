// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// [Ours] See session.h.
#include "session.h"

#include <string.h>

namespace net {

namespace {

uint64_t splitmix(uint64_t* s) {
    uint64_t z = (*s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

void copy_str(char* out, size_t cap, const char* s) {
    if (!cap) return;
    size_t n = s ? strlen(s) : 0;
    if (n >= cap) n = cap - 1;
    if (n) memcpy(out, s, n);
    out[n] = 0;
}

// A message body into a buffer; its size, or 0 if it did not fit.
template <class T>
size_t body_of(const T& m, uint8_t* buf, size_t cap) {
    Writer w(buf, cap);
    write(w, m);
    return w.ok() ? w.size() : 0;
}

}  // namespace

// ---- Host ----

bool Host::start(Socket* socket, const HostConfig& config, double now) {
    (void)now;
    if (!socket || config.max_players < 1 || config.max_players > kMaxPlayers) return false;
    *this = Host();
    socket_ = socket;
    cfg_ = config;
    salt_state_ = config.secret[0] ^ (config.secret[1] << 1);
    LobbyPlayer& me = lobby_.players[0];
    me.present = true;
    copy_str(me.name, sizeof me.name, config.name);
    me.character = config.character < kCharacterCount ? config.character : kAnyCharacter;
    me.ready = true;
    return true;
}

uint32_t Host::next_salt() {
    uint32_t s = 0;
    while (s == 0) s = static_cast<uint32_t>(splitmix(&salt_state_));
    return s;
}

bool Host::allow_oob(const Address& from, double now) {
    Bucket* b = nullptr;
    Bucket* oldest = &buckets_[0];
    for (Bucket& k : buckets_) {
        if (k.t >= 0 && k.addr == from) {
            b = &k;
            break;
        }
        if (k.t < oldest->t) oldest = &k;
    }
    if (!b) {
        b = oldest;
        b->addr = from;
        b->tokens = 16.f;
        b->t = now;
    }
    b->tokens += static_cast<float>(now - b->t) * 8.f;
    if (b->tokens > 16.f) b->tokens = 16.f;
    b->t = now;
    if (b->tokens < 1.f) return false;
    b->tokens -= 1.f;
    return true;
}

void Host::reply(const Address& to, const uint8_t* p, size_t n) {
    if (n) socket_->send(to, p, n);
}

void Host::update(double now) {
    if (!socket_) return;
    uint8_t buf[kMaxPacket + 1];
    Address from;
    for (int budget = 256; budget > 0; --budget) {
        const int n = socket_->recv(&from, buf, sizeof buf);
        if (n < 0) break;
        if (static_cast<size_t>(n) > kMaxPacket || !from.valid()) {
            ++dropped_;
            continue;
        }
        Reader r(buf, static_cast<size_t>(n));
        Kind kind;
        if (!read_kind(r, &kind)) {
            ++dropped_;
            continue;
        }
        if (kind == Kind::Oob) {
            if (!allow_oob(from, now)) {
                ++rate_limited_;
                continue;
            }
            Oob type;
            if (!read_oob_type(r, &type)) {
                ++dropped_;
                continue;
            }
            on_oob(from, r, type, now);
        } else {
            on_connected(from, r, now);
        }
    }
    for (int s = 1; s < kMaxPlayers; ++s)
        if (peers_[s].used && now - peers_[s].conn.last_received() > timeout_) drop(s, DisconnectReason::TimedOut, now, true);
    if (lobby_dirty_ && now >= next_lobby_) {
        lobby_dirty_ = false;
        next_lobby_ = now + kSendInterval;
        uint8_t body[kMaxMessage];
        const size_t n = body_of(lobby_, body, sizeof body);
        if (n) send_reliable_all(Msg::Lobby, body, n);
    }
    for (int s = 1; s < kMaxPlayers; ++s)
        if (peers_[s].used && now >= peers_[s].next_send) send_now(s, now);
}

void Host::on_oob(const Address& from, Reader& r, Oob type, double now) {
    uint8_t out[kMaxPacket];
    switch (type) {
        case Oob::ConnectRequest: {
            ConnectRequest m;
            if (!read(r, &m)) break;
            if (m.protocol != kProtocolVersion || m.build != cfg_.build) {
                Reject rj;
                rj.nonce = m.nonce;
                rj.reason = RejectReason::Version;
                reply(from, out, write_oob(out, sizeof out, rj));
                return;
            }
            if (kicked(from)) {
                Reject rj;
                rj.nonce = m.nonce;
                rj.reason = RejectReason::Kicked;
                reply(from, out, write_oob(out, sizeof out, rj));
                return;
            }
            Challenge c;
            c.nonce = m.nonce;
            c.cookie = cookie(cfg_.secret, from, m.nonce);
            reply(from, out, write_oob(out, sizeof out, c));
            return;
        }
        case Oob::ChallengeResponse: {
            ChallengeResponse m;
            if (!read(r, &m)) break;
            if (m.cookie != cookie(cfg_.secret, from, m.nonce)) break;
            Reject rj;
            rj.nonce = m.nonce;
            if (m.protocol != kProtocolVersion || m.build != cfg_.build) {
                rj.reason = RejectReason::Version;
                reply(from, out, write_oob(out, sizeof out, rj));
                return;
            }
            if (kicked(from)) {
                rj.reason = RejectReason::Kicked;
                reply(from, out, write_oob(out, sizeof out, rj));
                return;
            }
            // Already in: the Accept was lost (the same nonce), or the client started over.
            int slot = -1;
            for (int s = 1; s < kMaxPlayers; ++s) {
                if (!peers_[s].used || peers_[s].conn.peer() != from) continue;
                if (peers_[s].nonce == m.nonce) slot = s;
                else drop(s, DisconnectReason::Left, now, false);
            }
            if (slot < 0) {
                if (lobby_.state != LobbyState::Lobby && (!let_in_ || lobby_.state == LobbyState::Finale)) {
                    rj.reason = lobby_.state == LobbyState::Finale ? RejectReason::Finale : RejectReason::InGame;
                    reply(from, out, write_oob(out, sizeof out, rj));
                    return;
                }
                for (int s = 1; s < cfg_.max_players && slot < 0; ++s)
                    if (!peers_[s].used) slot = s;
                if (slot < 0) {
                    rj.reason = RejectReason::Full;
                    reply(from, out, write_oob(out, sizeof out, rj));
                    return;
                }
                Peer& p = peers_[slot];
                p.used = true;
                p.nonce = m.nonce;
                p.conn.reset(from, next_salt(), now);
                p.next_send = now;
                LobbyPlayer& lp = lobby_.players[slot];
                lp = LobbyPlayer();
                lp.present = true;
                copy_str(lp.name, sizeof lp.name, m.name);
                lp.character = survivor_free(slot, m.character) ? m.character : kAnyCharacter;
                events_.push_back(Event{Event::Joined, slot, DisconnectReason::None});
                lobby_dirty_ = true;
            }
            Accept a;
            a.nonce = m.nonce;
            a.salt = peers_[slot].conn.salt();
            a.slot = static_cast<uint8_t>(slot);
            a.max_players = cfg_.max_players;
            reply(from, out, write_oob(out, sizeof out, a));
            return;
        }
        case Oob::Query: {
            Query m;
            if (!read(r, &m) || (!lobby_.listed && !(expects_ && expects_(from)))) break;  // v1.0.0 a private game is not for the lists
            reply(from, out, write_oob(out, sizeof out, info()));
            return;
        }
        default:
            break;  // only clients get the others
    }
    ++dropped_;
}

Info Host::info() const {
    Info i;
    i.build = cfg_.build;
    copy_str(i.host_name, sizeof i.host_name, cfg_.name);
    copy_str(i.mode, sizeof i.mode, lobby_.mode);
    copy_str(i.map, sizeof i.map, lobby_.map);
    i.players = static_cast<uint8_t>(lobby_.count());
    i.max_players = cfg_.max_players;
    i.difficulty = lobby_.difficulty;
    i.state = lobby_.state;
    i.network = cfg_.network;
    i.lobby = cfg_.lobby;
    return i;
}

// v0.62.8 a survivor is one player's: the first to take it has it. Random is anyone's.
bool Host::survivor_free(int slot, int character) const {
    if (character >= kAnyCharacter) return true;  // v1.1.0 any number can want the infected
    for (int s = 0; s < kMaxPlayers; ++s)
        if (s != slot && lobby_.players[s].present && lobby_.players[s].character == character) return false;
    return true;
}

void Host::on_connected(const Address& from, Reader& r, double now) {
    int slot = -1;
    for (int s = 1; s < kMaxPlayers && slot < 0; ++s)
        if (peers_[s].used && peers_[s].conn.peer() == from) slot = s;
    if (slot < 0) {
        ++dropped_;
        return;
    }
    // What the messages ask for is done after the packet is read (dropping the peer resets
    // the connection that is reading).
    DisconnectReason end = DisconnectReason::None;
    bool tell = true;
    const bool ok = peers_[slot].conn.read_packet(r, now, [&](const Message& m) {
        if (end != DisconnectReason::None) return;
        Reader body(m.body, m.size);
        switch (static_cast<Msg>(m.type)) {
            case Msg::PlayerInfo: {
                PlayerInfo pi;
                if (!m.reliable || !read(body, &pi)) {
                    end = DisconnectReason::Protocol;
                    return;
                }
                if (lobby_.state != LobbyState::Lobby) return;  // v1.0.6 who came in late says this too: the game has given them theirs
                LobbyPlayer& lp = lobby_.players[slot];
                copy_str(lp.name, sizeof lp.name, pi.name);
                if (survivor_free(slot, pi.character)) lp.character = pi.character;  // else keeps its own
                lp.ready = pi.ready;
                events_.push_back(Event{Event::Changed, slot, DisconnectReason::None});
                lobby_dirty_ = true;
                return;
            }
            case Msg::Disconnect: {
                Disconnect d;
                if (!read(body, &d)) return;  // unreliable: a damaged one is just ignored
                end = DisconnectReason::Left;
                tell = false;
                return;
            }
            default:
                if (m.type == kVoiceUp) {
                    on_voice(slot, m, now);
                    return;
                }
                // v0.61.0 the game's messages, kept for the game to read and check.
                if (m.type >= kGameFirst && m.type <= kGameLast) {
                    if (inbox_.size() - inbox_read_ >= kMaxGameInbox) {
                        end = DisconnectReason::Protocol;  // flooding
                        return;
                    }
                    GameMessage g;
                    g.slot = slot;
                    g.type = m.type;
                    g.reliable = m.reliable;
                    g.body.assign(m.body, m.body + m.size);
                    inbox_.push_back(std::move(g));
                    return;
                }
                end = DisconnectReason::Protocol;  // clients don't send anything else
                return;
        }
    });
    if (!ok) ++dropped_;
    if (end != DisconnectReason::None) drop(slot, end, now, tell);
}

// v1.0.6 a client's voice: to be heard here, and on to the others.
void Host::on_voice(int slot, const Message& m, double now) {
    voice::Packet p;
    if (!voice::read(m.body, m.size, &p)) {
        ++dropped_;
        return;
    }
    if (p.what == voice::Packet::Hello) {
        if (peers_[slot].hears) return;
        peers_[slot].hears = true;
        uint8_t b[1];
        const size_t n = voice::write(p, b, sizeof b);
        peers_[slot].conn.send_reliable(kVoiceDown, b, n);
        return;
    }
    if (!peers_[slot].share.allows(p.count, now)) {
        ++rate_limited_;
        return;
    }
    p.speaker = static_cast<uint8_t>(slot);  // whatever it said
    voices_.put(p);
    uint8_t b[voice::kMostBody];
    const size_t n = voice::write(p, b, sizeof b);
    for (int s = 1; s < kMaxPlayers; ++s)
        if (s != slot && hears(s)) peers_[s].conn.send_unreliable(kVoiceDown, b, n);
}

void Host::send_voice(voice::Packet p) {
    p.speaker = 0;
    uint8_t b[voice::kMostBody];
    const size_t n = voice::write(p, b, sizeof b);
    for (int s = 1; n && s < kMaxPlayers; ++s)
        if (hears(s)) peers_[s].conn.send_unreliable(kVoiceDown, b, n);
}

bool Host::send_game(int slot, uint8_t type, const uint8_t* body, size_t n, bool reliable) {
    if (!connected(slot) || type < kGameFirst || type > kGameLast) return false;
    Connection& c = peers_[slot].conn;
    return reliable ? c.send_reliable(type, body, n) : c.send_unreliable(type, body, n);
}

bool Host::poll_game(GameMessage* out) {
    if (inbox_read_ >= inbox_.size()) {
        inbox_.clear();
        inbox_read_ = 0;
        return false;
    }
    *out = std::move(inbox_[inbox_read_++]);
    return true;
}

void Host::still_here(double now) {
    if (!socket_ || now < sign_at_) return;
    sign_at_ = now + kStillHere;
    for (int s = 1; s < kMaxPlayers; ++s)
        if (peers_[s].used) send_now(s, now);
}

void Host::send_now(int slot, double now) {
    uint8_t buf[kMaxPacket];
    Peer& p = peers_[slot];
    // v0.62.1 as many packets as it takes ([Ours] at most 16 a flush, about 19 KB).
    for (int k = 0; k < 16; ++k) {
        const size_t n = p.conn.write_packet(buf, sizeof buf, now);
        if (n) socket_->send(p.conn.peer(), buf, n);
        if (!n || !p.conn.has_output(now)) break;
    }
    p.conn.drop_unsent();
    p.next_send = now + kSendInterval;
}

void Host::send_reliable_all(Msg type, const uint8_t* body, size_t n) {
    for (int s = 1; s < kMaxPlayers; ++s) {
        if (!peers_[s].used) continue;
        // A peer too far behind to queue more is dropped at the next update.
        if (!peers_[s].conn.send_reliable(static_cast<uint8_t>(type), body, n)) drop(s, DisconnectReason::TimedOut, 0, false);
    }
}

void Host::drop(int slot, DisconnectReason why, double now, bool tell) {
    Peer& p = peers_[slot];
    if (!p.used) return;
    if (tell && socket_) {
        // Unreliable, so it is sent a few times.
        uint8_t body[4];
        Disconnect d;
        d.reason = why;
        const size_t n = body_of(d, body, sizeof body);
        for (int i = 0; i < 3; ++i) {
            p.conn.send_unreliable(static_cast<uint8_t>(Msg::Disconnect), body, n);
            send_now(slot, now);
        }
    }
    p = Peer();
    lobby_.players[slot] = LobbyPlayer();
    events_.push_back(Event{Event::Left, slot, why});
    lobby_dirty_ = true;
}

void Host::start_game(const Start& start) {
    lobby_.state = LobbyState::InGame;
    copy_str(lobby_.mode, sizeof lobby_.mode, start.mode);
    copy_str(lobby_.map, sizeof lobby_.map, start.map);
    lobby_.difficulty = start.difficulty;
    uint8_t body[kMaxMessage];
    size_t n = body_of(lobby_, body, sizeof body);
    if (n) send_reliable_all(Msg::Lobby, body, n);
    lobby_dirty_ = false;
    n = body_of(start, body, sizeof body);
    if (n) send_reliable_all(Msg::Start, body, n);
}

void Host::set_most(int n) {
    for (int s = 0; s < kMaxPlayers; ++s)
        if (lobby_.players[s].present && n <= s) n = s + 1;
    cfg_.max_players = static_cast<uint8_t>(n < 1 ? 1 : n > kMaxPlayers ? kMaxPlayers : n);
}

void Host::start_for(int slot, const Start& start) {
    if (!connected(slot)) return;
    uint8_t lobby[kMaxMessage], begin[kMaxMessage];
    const size_t n = body_of(lobby_, lobby, sizeof lobby), k = body_of(start, begin, sizeof begin);
    Connection& c = peers_[slot].conn;
    if (!n || !k || !c.send_reliable(static_cast<uint8_t>(Msg::Lobby), lobby, n) || !c.send_reliable(static_cast<uint8_t>(Msg::Start), begin, k))
        drop(slot, DisconnectReason::TimedOut, 0, false);
}

void Host::kick(int slot, double now) {
    if (slot < 1 || slot >= kMaxPlayers || !peers_[slot].used) return;
    if (kicked_.size() >= 64) kicked_.erase(kicked_.begin());  // [Ours]
    kicked_.push_back(peers_[slot].conn.peer());
    drop(slot, DisconnectReason::Kicked, now, true);
}

bool Host::kicked(const Address& a) const {
    for (const Address& k : kicked_)
        if (k.adhoc == a.adhoc && (a.adhoc ? memcmp(k.mac, a.mac, sizeof a.mac) == 0 : k.ip == a.ip)) return true;
    return false;
}

void Host::stop(double now) {
    for (int s = 1; s < kMaxPlayers; ++s)
        if (peers_[s].used) drop(s, DisconnectReason::HostQuit, now, true);
    socket_ = nullptr;
}

bool Host::poll_event(Event* e) {
    if (events_.empty()) return false;
    *e = events_.front();
    events_.erase(events_.begin());
    return true;
}

// ---- Client ----

bool Client::connect(Socket* socket, const Address& host, const ClientConfig& config, double now) {
    if (!socket || !host.valid()) return false;
    *this = Client();
    socket_ = socket;
    host_ = host;
    cfg_ = config;
    if (cfg_.character >= kCharacterCount) cfg_.character = kAnyCharacter;
    state_ = State::Requesting;
    started_ = next_send_ = now;
    return true;
}

void Client::send_handshake(double now) {
    (void)now;
    uint8_t out[kMaxPacket];
    size_t n = 0;
    if (state_ == State::Requesting) {
        ConnectRequest m;
        m.build = cfg_.build;
        m.nonce = cfg_.nonce;
        n = write_oob(out, sizeof out, m);
    } else if (state_ == State::Challenged) {
        ChallengeResponse m;
        m.build = cfg_.build;
        m.nonce = cfg_.nonce;
        m.cookie = cookie_;
        copy_str(m.name, sizeof m.name, cfg_.name);
        m.character = cfg_.character;
        n = write_oob(out, sizeof out, m);
    }
    if (n) socket_->send(host_, out, n);
}

void Client::update(double now) {
    if (!socket_) return;
    uint8_t buf[kMaxPacket + 1];
    Address from;
    for (int budget = 256; budget > 0; --budget) {
        const int n = socket_->recv(&from, buf, sizeof buf);
        if (n < 0) break;
        if (from != host_ || static_cast<size_t>(n) > kMaxPacket) continue;  // only the host is listened to
        on_packet(from, buf, static_cast<size_t>(n), now);
    }
    if (state_ == State::Requesting || state_ == State::Challenged) {
        if (now - started_ > kConnectGiveUp) {
            state_ = State::Failed;
            return;
        }
        if (now >= next_send_) {
            send_handshake(now);
            next_send_ = now + kConnectRetry;
        }
    } else if (state_ == State::Connected) {
        if (now - conn_.last_received() > timeout_) {
            state_ = State::Disconnected;
            why_ = DisconnectReason::TimedOut;
            return;
        }
        if (now >= next_send_) {
            uint8_t out[kMaxPacket];
            const size_t n = conn_.write_packet(out, sizeof out, now);
            if (n) socket_->send(host_, out, n);
            next_send_ = now + kSendInterval;
        }
    }
}

void Client::still_here(double now) {
    if (!socket_ || state_ != State::Connected || now < sign_at_) return;
    sign_at_ = now + kStillHere;
    uint8_t out[kMaxPacket];
    const size_t n = conn_.write_packet(out, sizeof out, now);
    if (n) socket_->send(host_, out, n);
}

void Client::on_packet(const Address& from, const uint8_t* p, size_t n, double now) {
    (void)from;
    Reader r(p, n);
    Kind kind;
    if (!read_kind(r, &kind)) return;
    if (kind == Kind::Oob) {
        Oob type;
        if (!read_oob_type(r, &type)) return;
        if (type == Oob::Challenge && (state_ == State::Requesting || state_ == State::Challenged)) {
            Challenge m;
            if (!read(r, &m) || m.nonce != cfg_.nonce) return;
            cookie_ = m.cookie;
            state_ = State::Challenged;
            send_handshake(now);
            next_send_ = now + kConnectRetry;
        } else if (type == Oob::Accept && state_ == State::Challenged) {
            Accept m;
            if (!read(r, &m) || m.nonce != cfg_.nonce || m.slot == 0) return;
            state_ = State::Connected;
            slot_ = m.slot;
            conn_.reset(host_, m.salt, now);
            next_send_ = now;
            PlayerInfo pi;
            copy_str(pi.name, sizeof pi.name, cfg_.name);
            pi.character = cfg_.character;
            set_info(pi);
            if (cfg_.voices) {
                cfg_.voices = false;
                want_voices();
            }
        } else if (type == Oob::Reject && (state_ == State::Requesting || state_ == State::Challenged)) {
            Reject m;
            if (!read(r, &m) || m.nonce != cfg_.nonce) return;
            state_ = State::Rejected;
            reject_ = m.reason;
        }
        return;
    }
    if (state_ != State::Connected) return;
    DisconnectReason end = DisconnectReason::None;
    conn_.read_packet(r, now, [&](const Message& m) {
        if (end != DisconnectReason::None) return;
        Reader body(m.body, m.size);
        switch (static_cast<Msg>(m.type)) {
            case Msg::Lobby: {
                Lobby l;
                if (!m.reliable || !read(body, &l)) {
                    end = DisconnectReason::Protocol;
                    return;
                }
                lobby_ = l;
                lobby_changed_ = true;
                return;
            }
            case Msg::Start: {
                Start s;
                if (!m.reliable || !read(body, &s)) {
                    end = DisconnectReason::Protocol;
                    return;
                }
                start_ = s;
                have_start_ = true;
                return;
            }
            case Msg::Disconnect: {
                Disconnect d;
                if (!read(body, &d)) return;
                end = d.reason == DisconnectReason::None ? DisconnectReason::HostQuit : d.reason;
                return;
            }
            default:
                if (m.type == kVoiceDown) {  // v1.0.6
                    voice::Packet p;
                    if (!voice::read(m.body, m.size, &p)) return;
                    if (p.what == voice::Packet::Hello) heard_ = true;
                    else if (p.speaker != slot_) voices_.put(p);
                    return;
                }
                // v0.61.0 the game's messages, kept for the game to read and check.
                if (m.type >= kGameFirst && m.type <= kGameLast) {
                    if (inbox_.size() - inbox_read_ >= kMaxGameInbox) {
                        end = DisconnectReason::Protocol;
                        return;
                    }
                    GameMessage g;
                    g.type = m.type;
                    g.reliable = m.reliable;
                    g.body.assign(m.body, m.body + m.size);
                    inbox_.push_back(std::move(g));
                    return;
                }
                end = DisconnectReason::Protocol;
                return;
        }
    });
    if (end != DisconnectReason::None) {
        if (end == DisconnectReason::Protocol) disconnect(now);
        state_ = State::Disconnected;
        why_ = end;
    }
}

void Client::set_info(const PlayerInfo& info) {
    if (state_ != State::Connected) return;
    uint8_t body[kMaxMessage];
    const size_t n = body_of(info, body, sizeof body);
    if (n && !conn_.send_reliable(static_cast<uint8_t>(Msg::PlayerInfo), body, n)) {
        state_ = State::Disconnected;
        why_ = DisconnectReason::TimedOut;
    }
}

bool Client::take_start(Start* out) {
    if (!have_start_) return false;
    *out = start_;
    have_start_ = false;
    return true;
}

void Client::disconnect(double now) {
    if (state_ == State::Connected && socket_) {
        uint8_t body[4], out[kMaxPacket];
        Disconnect d;
        d.reason = DisconnectReason::Left;
        const size_t n = body_of(d, body, sizeof body);
        for (int i = 0; i < 3; ++i) {
            conn_.send_unreliable(static_cast<uint8_t>(Msg::Disconnect), body, n);
            const size_t k = conn_.write_packet(out, sizeof out, now);
            if (k) socket_->send(host_, out, k);
        }
    }
    if (state_ != State::Disconnected) why_ = DisconnectReason::Left;
    state_ = State::Disconnected;
}

// ---- Browser ----

bool Client::send_game(uint8_t type, const uint8_t* body, size_t n, bool reliable) {
    if (state_ != State::Connected || type < kGameFirst || type > kGameLast) return false;
    return reliable ? conn_.send_reliable(type, body, n) : conn_.send_unreliable(type, body, n);
}

void Client::flush(double now) {
    if (state_ != State::Connected || !socket_) return;
    uint8_t out[kMaxPacket];
    for (int k = 0; k < 16; ++k) {  // v0.62.1 as the host's
        const size_t n = conn_.write_packet(out, sizeof out, now);
        if (n) socket_->send(host_, out, n);
        if (!n || !conn_.has_output(now)) break;
    }
    conn_.drop_unsent();
    next_send_ = now + kSendInterval;
}

void Client::want_voices() {
    if (state_ != State::Connected || cfg_.voices) return;
    cfg_.voices = true;
    uint8_t b[1];
    conn_.send_reliable(kVoiceUp, b, voice::write(voice::Packet(), b, sizeof b));
}

void Client::send_voice(voice::Packet p) {
    if (!heard()) return;
    p.speaker = 0;
    uint8_t b[voice::kMostBody];
    const size_t n = voice::write(p, b, sizeof b);
    if (n) conn_.send_unreliable(kVoiceUp, b, n);
}

bool Client::poll_game(GameMessage* out) {
    if (inbox_read_ >= inbox_.size()) {
        inbox_.clear();
        inbox_read_ = 0;
        return false;
    }
    *out = std::move(inbox_[inbox_read_++]);
    return true;
}

void Browser::start(Socket* socket, uint16_t port, double now, uint8_t network) {
    socket_ = socket;
    network_ = network;
    port_ = port;
    next_query_ = now;
    broadcast_ = -1;
    games_.clear();
    asked_.clear();
}

void Browser::question(const Address& to) {
    uint8_t out[kMaxPacket];
    const size_t n = write_oob(out, sizeof out, Query());
    if (n) socket_->send(to, out, n);
}

void Browser::ask(const Address& a, double now, bool sure) {
    if (!socket_ || !a.valid()) return;
    for (Asked& k : asked_) {
        if (k.addr != a) continue;
        if (sure && (k.answered < 0 || now - k.answered > 8.0)) {  // v1.0.1 another try from the start
            k.sure = true;
            k.first = k.next = now;
        }
        return;
    }
    if (asked_.size() >= 96) {  // [Ours] a fixed cap: the one that has been silent longest goes
        size_t w = asked_.size();
        for (size_t i = 0; i < asked_.size(); ++i)
            if (asked_[i].answered < 0 && (w == asked_.size() || asked_[i].first < asked_[w].first)) w = i;
        if (w == asked_.size()) return;
        asked_.erase(asked_.begin() + static_cast<long>(w));
    }
    Asked k;
    k.addr = a;
    k.first = k.next = now;
    k.sure = sure;
    asked_.push_back(k);
}

void Browser::update(double now) {
    if (!socket_) return;
    uint8_t buf[kMaxPacket + 1];
    Address from;
    for (int budget = 256; budget > 0; --budget) {
        const int n = socket_->recv(&from, buf, sizeof buf);
        if (n < 0) break;
        if (static_cast<size_t>(n) > kMaxPacket || !from.valid()) continue;
        Reader r(buf, static_cast<size_t>(n));
        Kind kind;
        Oob type;
        Info info;
        if (!read_kind(r, &kind) || kind != Kind::Oob || !read_oob_type(r, &type)) continue;
        Asked* q = nullptr;
        for (Asked& k : asked_)
            if (k.addr == from) q = &k;
        if (type == Oob::Knock) {
            // v0.67.0 a host knows about us, and its router lets us in from now on: asked at once. Its router may
            // show us another port than the one that is noted for it.
            Knock m;
            if (!read(r, &m) || m.protocol != kProtocolVersion) continue;
            if (!q) ask(from, now);
            else if (q->answered < 0 && now - q->last > 0.2) q->next = now;
            continue;
        }
        if (type != Oob::Info || !read(r, &info)) continue;
        if (info.network != network_) continue;  // v0.59.2: made on the other network
        const double sent = q ? q->last : broadcast_;
        const float ping = sent >= 0 ? static_cast<float>(now - sent) : 0.f;
        if (q) q->answered = now;
        Game* g = nullptr;
        for (Game& k : games_)
            if (k.addr == from) g = &k;
        if (!g && info.lobby) {
            // v0.67.0 the same lobby at its own address in this home and at the router's: listed once, at its own.
            // Only then: nobody out there can put himself in another lobby's place.
            for (Game& k : games_)
                if (k.info.lobby == info.lobby && on_internet(k.addr) != on_internet(from)) g = &k;
            if (g && on_internet(from)) continue;
            if (g) g->addr = from, g->ping = ping;
        }
        if (!g) {
            if (games_.size() >= 64) continue;  // [Ours] a fixed cap on what is listed (v1.0.3 as many as net/meet.h keeps)
            games_.push_back(Game());
            g = &games_.back();
            g->addr = from;
            g->ping = ping;
        }
        g->info = info;
        g->seen = now;
        g->ping += (ping - g->ping) * 0.3f;
    }
    for (Asked& k : asked_) {
        if (now < k.next) continue;
        const bool heard = k.answered >= k.last;  // the last question was answered
        question(k.addr);
        k.last = now;
        const double age = now - k.first;
        // [Ours] one that answers keeps its place in the list (asked again sooner if a packet was lost); the others
        // are tried ever less often.
        k.next = now + (k.answered >= 0 && now - k.answered < 8.0 ? (heard ? 2.0 : 0.7) : k.sure && age < 3.0 ? 0.2 : age < 4.0 ? 1.0 : age < 12.0 ? 2.0 : age < 60.0 ? 5.0 : 15.0);
    }
    for (size_t i = 0; i < games_.size();) {
        bool direct = false;
        for (const Asked& k : asked_) direct |= k.addr == games_[i].addr;
        if (now - games_[i].seen > (direct ? 8.0 : 4.0)) games_.erase(games_.begin() + static_cast<long>(i));
        else ++i;
    }
    if (now >= next_query_) {
        uint8_t out[kMaxPacket];
        const size_t n = write_oob(out, sizeof out, Query());
        if (n) socket_->broadcast(port_, out, n);
        broadcast_ = now;
        next_query_ = now + 1.0;
    }
}

}  // namespace net

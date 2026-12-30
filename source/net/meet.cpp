// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See meet.h.
#include "meet.h"

#include <string.h>

#include <algorithm>

#include "seal.h"

namespace net {

namespace {

constexpr uint8_t kVersion = 1;  // of what is written under the topics
const char* const kRoot = "l4d2vita/1/";
constexpr size_t kRootN = 11, kNameN = 32;
enum Kind : uint8_t { kAsk = 1, kAnswer = 2, kInvite = 3, kHasIt = 4 };
constexpr size_t kHead = 1 + 1 + 32 + 4;  // of a letter: version, kind, the writer's key, its number

// [Ours] seconds
constexpr uint32_t kKept = 90;       // a listing lives this long without being said again...
constexpr double kAgain = 30.0;      // ... which happens this often,
constexpr double kUnseen = 5.0;      // and sooner where it was not seen to have arrived
constexpr double kCheck = 2.0;       // v1.0.2 what a server keeps comes back within this time ([Obs] 0.1 s)
constexpr double kAskAgain = 2.5;    // v1.0.2 who is open is asked twice: such a server is many computers, and each hears of us in its time
constexpr double kSelf = 2.0;        // so long the mirrors have before we go on without knowing our own address
constexpr double kHopeless = 10.0;   // both have been knocking for so long
constexpr double kRefresh = 20.0;    // [Est] a router forgets an opening for UDP after 30 s at the earliest
constexpr double kPersonStays = 120.0;
// v1.0.3 an invite is said again after so long: at first, while nobody answers, and once their game has it.
constexpr double kCallSoon = 1.5, kCallAgain = 10.0, kCallStill = 15.0;
constexpr int kEars = 2;  // servers a listener stays with; a host calls through all
enum Flag : uint8_t { kHeardYou = 1, kGone = 2 };  // of an invite
constexpr size_t kCallers = 16;
const double kKnocks[] = {0.0, 0.15, 0.4, 0.8, 1.4, 2.2, 3.2, 4.5};  // after a letter
constexpr int kKnocksN = static_cast<int>(sizeof kKnocks / sizeof kKnocks[0]);
constexpr int kKnocksShort = 4;       // v1.0.6 of these, so many go only a few routers far
constexpr double kSecondSoon = 2.5;   // v1.0.6 no way to a host that has answered: the second socket is made...
constexpr double kSecondTry = 4.0;    // ... and tried

std::string name_of(const uint8_t key[32]) {
    uint8_t h[32];
    sha256(key, 32, h);
    std::string s;
    for (size_t i = 0; i < kNameN / 2; ++i) s += "0123456789abcdef"[h[i] >> 4], s += "0123456789abcdef"[h[i] & 15];
    return s;
}

std::string topic(char what, const std::string& name) { return std::string(kRoot) + what + '/' + name; }

uint32_t number_of(const uint8_t* letter) {
    Reader r(letter + kHead - 4, 4);
    return r.u32();
}

// An address inside a home. Nothing that many listen to.
bool at_home(const Address& a, bool anywhere) {
    if (a.adhoc || a.port < 1024 || (a.ip & 255) == 255 || (a.ip & 255) == 0) return false;
    const uint32_t n = a.ip >> 24;
    return n == 10 || a.ip >> 20 == 0xAC1u || a.ip >> 16 == 0xC0A8u || (anywhere && n == 127);
}

// v1.0.3 what is made of a player's name: where their game listens, and what their invites are sealed with.
void name_hash(const char (&what)[17], const std::string& name, const uint8_t* host, uint8_t out[32]) {
    uint8_t b[16 + 32 + 32] = {};
    memcpy(b, what, 16);
    memcpy(b + 16, name.data(), std::min<size_t>(name.size(), 32));
    if (host) memcpy(b + 48, host, 32);
    sha256(b, sizeof b, out);
}
std::string box_of(const std::string& name) {
    uint8_t h[32];
    name_hash("l4d2vita at home", name, nullptr, h);
    std::string s;
    for (size_t i = 0; i < kNameN / 2; ++i) s += "0123456789abcdef"[h[i] >> 4], s += "0123456789abcdef"[h[i] & 15];
    return s;
}

bool reached(const Browser& list, uint32_t lobby) {
    for (const Browser::Game& g : list.games())
        if (g.info.lobby == lobby) return true;
    return false;
}

}  // namespace

uint32_t Meet::random() {  // for the numbers of our questions to the mirrors
    uint64_t z = (rng_ += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return static_cast<uint32_t>((z ^ (z >> 31)) >> 16);
}

void Meet::start(Role r, Socket* out, Dialer* dialer, const uint8_t secret[32], bool anywhere, double now) {
    stop();
    if (r == Role::None || (!out && r != Role::Listener) || !dialer) return;
    role_ = r;
    line_[0].out = out;
    dial_ = dialer;
    anywhere_ = anywhere;
    memcpy(secret_, secret, 32);
    x25519_public(me_, secret_);
    name_ = name_of(me_);
    uint8_t seed[33], h[32];
    memcpy(seed, secret, 32);
    seed[32] = 'r';
    sha256(seed, sizeof seed, h);
    memcpy(&rng_, h, sizeof rng_);
    since_ = now_ = last_ = now;
    reckon_ = reply_ = send_ = 0;
}

void Meet::stop() {
    if (role_ == Role::Host)
        for (Guest& g : guests_) call(g, true);  // v1.0.3
    for (int k = 0; k < servers_n_; ++k) {
        Server& s = servers_[k];
        if (role_ == Role::Host && s.m.up() && s.told >= 0) s.m.publish(topic('g', name_), nullptr, 0, true, 0);
        s.m.close();
        s = Server();
    }
    for (Line& l : line_) l = Line();
    want_second_ = false;
    second_ways_.clear();
    role_ = Role::None;
    servers_n_ = mirrors_n_ = 0;
    number_ = 0;
    offer_.clear();
    offer_version_ = 0;
    games_.clear();
    people_.clear();
    knocks_ = 0;
    hidden_ = false;
    guests_.clear();
    callers_.clear();
    came_.clear();
}

void Meet::server(const Address& a) {
    if (role_ == Role::None || servers_n_ >= kServers || !a.valid()) return;
    for (int k = 0; k < servers_n_; ++k)
        if (servers_[k].at == a) return;
    servers_[servers_n_++].at = a;
}

void Meet::mirror(const Address& a) {
    if (role_ == Role::None || mirrors_n_ >= kMirrors || !a.valid()) return;
    for (int k = 0; k < mirrors_n_; ++k)
        if (line_[0].mirrors[k].at == a) return;
    for (Line& l : line_) l.mirrors[mirrors_n_].at = a;
    ++mirrors_n_;
}

int Meet::up() const {
    int n = 0;
    for (int k = 0; k < servers_n_; ++k) n += servers_[k].m.up();
    return n;
}
int Meet::shown() const {
    int n = 0;
    for (int k = 0; k < servers_n_; ++k) n += servers_[k].m.up() && servers_[k].seen >= 0;
    return n;
}
int Meet::keeping() const {
    int n = 0;
    for (int k = 0; k < servers_n_; ++k) n += servers_[k].m.up() && servers_[k].keeps == 1;
    return n;
}
std::vector<Info> Meet::listed() const {
    std::vector<Info> v;
    for (const Game& g : games_) v.push_back(g.info);
    return v;
}
int Meet::answered() const {
    int n = 0;
    for (const Game& g : games_) n += g.answered >= 0;
    return n;
}

std::vector<Meet::Far> Meet::far(double now, const Browser& list) const {
    std::vector<Far> v;
    for (const Game& g : games_)
        if (g.answered >= 0 && !reached(list, g.info.lobby)) v.push_back({g.info, now - g.answered > kHopeless, g.strict, static_cast<int>(g.at.size()), g.line == 1});
    return v;
}

// The keys of the letters between a host and somebody else, one for each way.
namespace {
void keys_of(const uint8_t secret[32], const uint8_t theirs[32], const uint8_t host[32], const uint8_t seeker[32], uint8_t ask[32], uint8_t answer[32]) {
    uint8_t b[16 + 1 + 3 * 32] = "l4d2vita letter";
    x25519(b + 17, secret, theirs);
    memcpy(b + 49, host, 32);
    memcpy(b + 81, seeker, 32);
    b[16] = kAsk;
    sha256(b, sizeof b, ask);
    b[16] = kAnswer;
    sha256(b, sizeof b, answer);
}
}  // namespace

// ---- v1.0.3 invites ----

std::string Meet::plain_name(const std::string& name) {
    size_t a = 0, n = name.size();
    while (a < n && name[a] == ' ') ++a;
    while (n > a && name[n - 1] == ' ') --n;
    std::string s = name.substr(a, n - a);
    if (s.size() > kNameMax) return "";
    for (char& c : s) {
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) return "";
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

void Meet::call_me(const std::string& name) {
    called_ = plain_name(name);
    box_ = called_.empty() ? std::string() : box_of(called_);
}

void Meet::hide(bool on) {
    if (role_ != Role::Host || hidden_ == on) return;
    hidden_ = on;
    for (int k = 0; k < servers_n_; ++k) {
        Server& s = servers_[k];
        if (on && s.m.up() && s.told >= 0) s.m.publish(topic('g', name_), nullptr, 0, true, 0);
        s.told = -100;
        s.shown = -1;
        s.seen = -1;
    }
}

bool Meet::invite(const std::string& name) {
    const std::string n = plain_name(name);
    if (role_ != Role::Host || n.empty() || n == called_) return false;
    Guest* g = nullptr;
    for (Guest& o : guests_)
        if (o.name == n) g = &o;
    if (!g) {
        if (guests_.size() >= kGuests) return false;
        guests_.push_back(Guest());
        g = &guests_.back();
        g->name = n;
        g->box = box_of(n);
        name_hash("l4d2vita invites", n, me_, g->key);
    }
    ++g->round;
    g->has = false;
    g->told = 0;
    g->next = 0;
    return true;
}

Meet::Word Meet::invited(const std::string& name) const {
    const std::string n = plain_name(name);
    for (const Guest& g : guests_)
        if (g.name == n) return g.has ? Word::Has : Word::Sent;
    return Word::None;
}

bool Meet::expects(const Address& from) const {
    for (const Person& p : people_)
        for (const Address& a : p.at)
            if (!from.adhoc && a.ip == from.ip) return true;  // (whatever the port: a strict router shows another one)
    return false;
}

bool Meet::take_invitation(Invitation* out) {
    if (came_.empty()) return false;
    *out = came_.front();
    came_.erase(came_.begin());
    return true;
}

void Meet::want(const uint8_t key[32], const Info& info) {
    if (role_ != Role::Seeker) return;
    Game g;
    g.name = name_of(key);
    memcpy(g.key, key, 32);
    g.info = info;
    g.wanted = true;
    games_.insert(games_.begin(), g);
}

void Meet::to_all(const std::string& topic, const std::string& letter) {
    for (int k = 0; k < servers_n_; ++k)
        if (servers_[k].m.up()) servers_[k].m.publish(topic, reinterpret_cast<const uint8_t*>(letter.data()), letter.size(), false, 10);
}

void Meet::call(Guest& g, bool gone) {
    if (offer_.size() < 34) return;
    uint8_t plain[256], out[320], nonce[12] = {};
    Writer w(plain, sizeof plain);
    w.u8(static_cast<uint8_t>((g.has ? kHeardYou : 0) | (gone ? kGone : 0)));
    w.u8(g.round);
    w.bytes(reinterpret_cast<const uint8_t*>(offer_.data()) + 34, offer_.size() - 34);  // the game, as on the list
    Writer o(out, sizeof out);
    o.u8(kVersion);
    o.u8(kInvite);
    o.bytes(me_, 32);
    o.u32(++number_);
    if (!w.ok() || kHead + w.size() + kSealTag > sizeof out) return;
    memcpy(nonce + 8, out + kHead - 4, 4);
    seal(g.key, nonce, out, kHead, plain, w.size(), out + kHead);
    to_all(topic('i', g.box), std::string(reinterpret_cast<const char*>(out), kHead + w.size() + kSealTag));
}

void Meet::call_guests(double now) {
    if (!up()) return;
    for (Guest& g : guests_) {
        if (now < g.next) continue;
        call(g, false);
        ++g.told;
        g.next = now + (g.has ? kCallStill : g.told <= 3 ? kCallSoon : kCallAgain);
    }
}

// Somebody's invite. It comes by way of every server that both are at.
void Meet::invitation(const uint8_t* p, size_t n, double now) {
    if (n < kHead + kSealTag || p[0] != kVersion || p[1] != kInvite || memcmp(p + 2, me_, 32) == 0) return;
    Caller* c = nullptr;
    for (Caller& o : callers_)
        if (memcmp(o.key, p + 2, 32) == 0) c = &o;
    const uint32_t number = number_of(p);
    if (c && number <= c->last) return;
    uint8_t key[32], plain[256], nonce[12] = {};
    const size_t len = n - kHead - kSealTag;
    if (len > sizeof plain) return;
    name_hash("l4d2vita invites", called_, p + 2, key);
    memcpy(nonce + 8, p + kHead - 4, 4);
    if (!unseal(key, nonce, p, kHead, p + kHead, n - kHead, plain)) return;
    Reader r(plain, len);
    const uint8_t flags = r.u8();
    Invitation v;
    v.round = r.u8();
    v.gone = flags & kGone;
    net::Kind kind;
    Oob type;
    if (!r.ok() || !read_kind(r, &kind) || kind != net::Kind::Oob || !read_oob_type(r, &type) || type != Oob::Info || !read(r, &v.info)) return;
    if (v.info.network != 1 || !v.info.lobby) return;
    memcpy(v.key, p + 2, 32);
    if (!c) {
        if (callers_.size() >= kCallers) callers_.erase(callers_.begin());
        callers_.push_back(Caller());
        c = &callers_.back();
        memcpy(c->key, p + 2, 32);
    }
    c->last = number;
    if (came_.size() >= kCallers) came_.erase(came_.begin());
    came_.push_back(v);
    // "Your invite is here." Said until the host has heard it.
    if ((flags & (kHeardYou | kGone)) || now - c->told < 1.0 || reply_ < 1.f || (!c->keyed && reckon_ < 1.f)) return;
    if (!c->keyed) {
        reckon_ -= 1.f;
        c->keyed = true;
        keys_of(secret_, c->key, c->key, me_, c->keys.ask, c->keys.answer);
    }
    reply_ -= 1.f;
    c->told = now;
    uint8_t out[kHead + 1 + kNameN + kSealTag], what[1 + kNameN];
    what[0] = v.round;
    memcpy(what + 1, box_.data(), kNameN);
    Writer o(out, sizeof out);
    o.u8(kVersion);
    o.u8(kHasIt);
    o.bytes(me_, 32);
    o.u32(++number_);
    memcpy(nonce + 8, out + kHead - 4, 4);
    seal(c->keys.ask, nonce, out, kHead, what, sizeof what, out + kHead);
    to_all(topic('h', name_of(c->key)), std::string(reinterpret_cast<const char*>(out), sizeof out));
}

// A host: somebody's game has the invite.
void Meet::has_it(const uint8_t* p, size_t n, double now) {
    bool waiting = false;
    for (const Guest& g : guests_) waiting |= !g.has;
    uint8_t plain[1 + kNameN], nonce[12] = {};
    if (!waiting || reckon_ < 1.f || n != kHead + sizeof plain + kSealTag) return;
    reckon_ -= 1.f;
    Keys keys;
    keys_of(secret_, p + 2, me_, p + 2, keys.ask, keys.answer);
    memcpy(nonce + 8, p + kHead - 4, 4);
    if (!unseal(keys.ask, nonce, p, kHead, p + kHead, n - kHead, plain)) return;
    for (Guest& g : guests_)
        if (!g.has && g.round == plain[0] && memcmp(g.box.data(), plain + 1, kNameN) == 0) {
            g.has = true;
            g.next = now + kCallStill;
        }
}

// ---- our own address: [RFC 8489] a "binding" question is a header alone; the answer has the address, mixed with the cookie ----

void Meet::ask_mirrors(double now) {
    for (int k = 0; k < 2 * mirrors_n_; ++k) {
        Line& l = line_[k / mirrors_n_];
        Mirror& m = l.mirrors[k % mirrors_n_];
        if (!l.out || now < m.next) continue;
        uint8_t q[20] = {0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xA4, 0x42};
        if (m.tries == 0)
            for (int i = 0; i < 12; i += 4) {
                const uint32_t v = random();
                memcpy(m.id + i, &v, 4);
            }
        memcpy(q + 8, m.id, 12);
        l.out->send(m.at, q, sizeof q);
        ++m.tries;
        m.next = now + (m.tries <= 6 ? 0.5 : 10.0);
    }
}

bool Meet::packet(const Address& from, const uint8_t* p, size_t n, double now) {
    if (role_ == Role::None || n < 20 || p[0] != 0x01 || (p[1] != 0x01 && p[1] != 0x11) || p[4] != 0x21 || p[5] != 0x12 || p[6] != 0xA4 || p[7] != 0x42) return false;
    for (int k = 0; k < 2 * mirrors_n_; ++k) {
        Line& l = line_[k / mirrors_n_];  // (the number says which socket the question came from)
        Mirror& m = l.mirrors[k % mirrors_n_];
        if (!l.out || m.at != from || memcmp(m.id, p + 8, 12) != 0 || p[1] != 0x01 || static_cast<size_t>(p[2] << 8 | p[3]) + 20 != n) continue;
        for (size_t at = 20; at + 4 <= n;) {
            const unsigned type = static_cast<unsigned>(p[at] << 8 | p[at + 1]), len = static_cast<unsigned>(p[at + 2] << 8 | p[at + 3]);
            const uint8_t* v = p + at + 4;
            if (at + 4 + len > n) break;
            if ((type == 0x0020 || type == 0x0001) && len == 8 && v[1] == 1) {
                const bool mixed = type == 0x0020;
                Address a;
                a.port = static_cast<uint16_t>((v[2] << 8 | v[3]) ^ (mixed ? 0x2112 : 0));
                a.ip = (static_cast<uint32_t>(v[4]) << 24 | static_cast<uint32_t>(v[5]) << 16 | static_cast<uint32_t>(v[6]) << 8 | v[7]) ^ (mixed ? 0x2112A442u : 0u);
                if (anywhere_ ? a.valid() : on_internet(a)) {
                    m.seen = a;
                    m.heard = now;
                    m.tries = 0;
                    m.next = now + kRefresh;
                    look_at_self(l, now);
                }
                if (mixed) break;
            }
            at += 4 + ((len + 3) & ~3u);
        }
        break;
    }
    return true;
}

void Meet::look_at_self(Line& l, double now) {
    std::vector<Address> a;
    bool strict = false;
    for (int k = 0; k < mirrors_n_; ++k) {
        const Mirror& m = l.mirrors[k];
        if (m.heard < 0 || now - m.heard > 3 * kRefresh || std::count(a.begin(), a.end(), m.seen)) continue;
        strict |= !a.empty();
        if (a.size() < 2) a.push_back(m.seen);
    }
    if (strict && role_ == Role::Host) {  // behind a strict router the game's port may have been opened by hand
        Address f = a[0];
        f.port = l.out->local().port;
        if (!std::count(a.begin(), a.end(), f)) a.push_back(f);
    }
    if (a != l.mine) ++l.version;
    l.mine = a;
    l.strict = strict;
}

bool Meet::goes_by_second(Address* a) {
    if (second_ways_.empty()) return false;
    *a = second_ways_.back();
    second_ways_.pop_back();
    return true;
}

// ---- letters ----

std::string Meet::write_letter(uint8_t kind, const uint8_t key[32], const Line& l) {
    uint8_t plain[64], out[160], nonce[12] = {};
    Writer w(plain, sizeof plain);
    w.u16(kProtocolVersion);
    w.u8(l.strict ? 1 : 0);
    w.u8(static_cast<uint8_t>(l.mine.size()));
    for (const Address& a : l.mine) {
        w.u32(a.ip);
        w.u16(a.port);
    }
    const Address home = l.out->local();
    w.u32(home.adhoc ? 0 : home.ip);
    w.u16(home.port);
    Writer o(out, sizeof out);
    o.u8(kVersion);
    o.u8(kind);
    o.bytes(me_, 32);
    o.u32(++number_);  // never the same one twice under a key
    memcpy(nonce + 8, out + kHead - 4, 4);
    seal(key, nonce, out, kHead, plain, w.size(), out + kHead);
    return std::string(reinterpret_cast<const char*>(out), kHead + w.size() + kSealTag);
}

bool Meet::read_letter(const uint8_t key[32], const uint8_t* p, size_t n, std::vector<Address>* at, bool* strict) const {
    uint8_t plain[64], nonce[12] = {};
    if (n < kHead + kSealTag || n - kHead - kSealTag > sizeof plain) return false;
    memcpy(nonce + 8, p + kHead - 4, 4);
    if (!unseal(key, nonce, p, kHead, p + kHead, n - kHead, plain)) return false;
    Reader r(plain, n - kHead - kSealTag);
    r.u16();
    *strict = r.u8() != 0;
    const int count = r.u8_max(4);
    const std::vector<Address>& mine = line_[0].mine;
    bool same = count == 0 && mine.empty();
    for (int i = 0; i < count; ++i) {
        Address a;
        a.ip = r.u32();
        a.port = r.u16();
        for (const Address& m : mine) same |= m.ip == a.ip;
        if (r.ok() && a.valid() && (anywhere_ || on_internet(a)) && !std::count(at->begin(), at->end(), a)) at->push_back(a);
    }
    Address home;
    home.ip = r.u32();
    home.port = r.u16();
    if (!r.at_end()) return false;
    // Behind the same router: many of those don't lead back in what was sent to their own outer address.
    if (same && at_home(home, anywhere_) && !std::count(at->begin(), at->end(), home)) at->push_back(home);
    return true;
}

void Meet::letter(int k, const uint8_t* p, size_t n, double now) {
    if (n >= kHead + kSealTag && p[0] == kVersion && p[1] == kHasIt && role_ == Role::Host) return has_it(p, n, now);
    if (n < kHead + kSealTag || p[0] != kVersion || p[1] != (role_ == Role::Host ? kAsk : kAnswer)) return;
    const uint8_t* const from = p + 2;
    const uint32_t number = number_of(p);
    std::vector<Address> at;
    bool strict = false;
    if (role_ == Role::Seeker) {
        for (Game& g : games_) {
            if (memcmp(g.key, from, 32) != 0) continue;
            if (!g.keyed || number <= g.last || !read_letter(g.keys.answer, p, n, &at, &strict)) return;
            g.last = number;
            g.at = at;
            g.strict = strict;
            if (g.answered < 0) {
                g.answered = now;
                g.tries = 0;
            }
            g.next = now + 3.0;
            if (g.line) second_ways_.insert(second_ways_.end(), at.begin(), at.end());
            if (list_)
                for (const Address& a : at) list_->ask(a, now, true);
            return;
        }
        return;
    }
    Person* q = nullptr;
    for (Person& o : people_)
        if (memcmp(o.key, from, 32) == 0) q = &o;
    Person fresh;
    if (!q) {
        if (reckon_ < 1.f) return;  // this takes a few milliseconds: not as often as a stranger likes
        reckon_ -= 1.f;
        memcpy(fresh.key, from, 32);
        keys_of(secret_, from, me_, from, fresh.keys.ask, fresh.keys.answer);
    } else if (number <= q->last) {
        return;  // the same one by way of another server, or an old one
    }
    if (!read_letter(q ? q->keys.ask : fresh.keys.ask, p, n, &at, &strict)) return;
    if (!q) {
        if (people_.size() >= kPeople) people_.erase(people_.begin());
        fresh.name = name_of(from);
        people_.push_back(fresh);
        q = &people_.back();
    }
    q->last = number;
    q->at = at;
    q->since = q->first = q->next = now;
    q->knocked = 0;
    if (reply_ < 1.f) return;
    reply_ -= 1.f;
    const std::string s = write_letter(kAnswer, q->keys.answer, line_[0]);
    servers_[k].m.publish(topic('s', q->name), reinterpret_cast<const uint8_t*>(s.data()), s.size(), false, 10);
}

void Meet::listing(int k, const std::string& name, const uint8_t* p, size_t n, bool kept, double now) {
    if (name == name_) {  // our own comes back: it stands there
        servers_[k].seen = n ? now : -1;
        if (n && kept) servers_[k].keeps = 1;
        return;
    }
    size_t i = 0;
    while (i < games_.size() && games_[i].name != name) ++i;
    if (!n) {
        if (i < games_.size() && !(games_[i].servers &= ~(1u << k)) && !games_[i].wanted) games_.erase(games_.begin() + static_cast<long>(i));
        return;
    }
    Reader r(p, n);
    uint8_t key[32];
    net::Kind kind;
    Oob type;
    Info info;
    if (r.u8() != kVersion) return;
    r.bytes(key, 32);
    r.u8();  // a strict router's
    if (!r.ok() || name_of(key) != name || !read_kind(r, &kind) || kind != net::Kind::Oob || !read_oob_type(r, &type) || type != Oob::Info || !read(r, &info)) return;
    if (info.network != 1 || !info.lobby) return;
    if (i == games_.size()) {
        if (games_.size() >= kGames) return;
        games_.push_back(Game());
        games_[i].name = name;
        memcpy(games_[i].key, key, 32);
    }
    Game& g = games_[i];
    g.info = info;
    g.servers |= 1u << k;
    g.seen = now;
}

void Meet::message(int k, const Mqtt::Message& m, double now) {
    if (m.topic.size() != kRootN + 2 + kNameN || m.topic.compare(0, kRootN, kRoot) != 0 || m.topic[kRootN + 1] != '/') return;
    const std::string name = m.topic.substr(kRootN + 2);
    const char what = m.topic[kRootN];
    if (what == 'i' && !box_.empty() && name == box_) return invitation(m.data, m.n, now);  // v1.0.3
    if (role_ == Role::Listener) return;
    if (what == 'g') listing(k, name, m.data, m.n, m.kept, now);
    else if (what == 'q' && role_ == Role::Host) servers_[k].wanted = true;
    else if (what == (role_ == Role::Host ? 'h' : 's') && name == name_) letter(k, m.data, m.n, now);
}

void Meet::serve(int k, double now) {
    Server& s = servers_[k];
    auto failed = [&](int why) {
        s.why = why;
        ++s.failures;
        s.next = now + (s.failures < 4 ? 3.0 * (1 << (s.failures - 1)) : 30.0);
        s.greeted = s.wanted = false;
        s.shown = s.keeps = -1;
        s.told = -100;
        s.seen = s.checked = s.question = -1;
        for (size_t i = 0; i < games_.size();)
            if (!(games_[i].servers &= ~(1u << k)) && !games_[i].wanted) games_.erase(games_.begin() + static_cast<long>(i));
            else ++i;
    };
    if (s.m.state() == Mqtt::State::Off) {
        if (now < s.next) return;
        if (role_ == Role::Listener) {
            int n = 0;
            for (int o = 0; o < servers_n_; ++o) n += servers_[o].m.state() != Mqtt::State::Off;
            if (n >= kEars) return;
        }
        std::unique_ptr<Stream> c(dial_->dial(s.at));
        if (!c) {
            failed(Mqtt::kHungUp);
            return;
        }
        s.m.open(std::move(c), name_.substr(0, 22), role_ == Role::Host ? topic('g', name_) : std::string(), now);
    }
    if (!s.m.update(now, [&](const Mqtt::Message& m) { message(k, m, now); })) {
        failed(s.m.why());
        return;
    }
    if (s.greeted && s.question >= 0 && now >= s.question) {
        s.question = -1;
        s.m.publish(topic('q', name_), &kVersion, 1, false, 10);
    }
    if (!s.m.up() || s.greeted) return;
    s.greeted = true;
    if (!box_.empty()) s.m.subscribe(topic('i', box_));
    if (role_ == Role::Listener) {
        s.failures = 0;
        return;
    }
    if (!s.m.keeps()) {  // no use for a list
        s.m.close();
        failed(0);
        s.next = now + 600.0;
        return;
    }
    s.failures = 0;
    s.m.subscribe(topic(role_ == Role::Host ? 'h' : 's', name_));
    s.m.subscribe(topic('g', "+"));
    s.m.publish(topic('q', name_), &kVersion, 1, false, 10);  // (a host too: Quick Match's may go to another one, net/quick.h)
    s.question = now + kAskAgain;
}

void Meet::offer(const Info& game) {
    if (role_ != Role::Host) return;
    uint8_t b[300];
    b[0] = kVersion;
    memcpy(b + 1, me_, 32);
    b[33] = strict() ? 1 : 0;
    const size_t n = write_oob(b + 34, sizeof b - 34, game);
    if (!n || (offer_.size() == n + 34 && memcmp(offer_.data(), b, n + 34) == 0)) return;
    offer_.assign(reinterpret_cast<const char*>(b), n + 34);
    ++offer_version_;
}

void Meet::tell_all(double now) {
    if (hidden_ || offer_.empty() || (line_[0].mine.empty() && now - since_ < kSelf)) return;
    for (int k = 0; k < servers_n_; ++k) {
        Server& s = servers_[k];
        if (!s.m.up()) continue;
        if (s.keeps < 0 && s.seen >= 0) {  // [MQTT 3.8.4] asked for once more, it sends what it keeps
            if (s.checked < 0) {
                s.m.subscribe(topic('g', name_));
                s.checked = now;
            } else if (now - s.checked > kCheck) {  // it only passes on: who comes from now on asks...
                s.keeps = 0;
                s.m.subscribe(topic('q', "+"));
                s.wanted = true;  // ... and who is there already hears it now
            }
        }
        if (now - s.told < 1.0) continue;  // (however many ask)
        if (!s.wanted && s.shown == offer_version_ && now - s.told < kAgain && (s.seen >= s.told || now - s.told < kUnseen)) continue;
        s.m.publish(topic('g', name_), reinterpret_cast<const uint8_t*>(offer_.data()), offer_.size(), true, kKept);
        s.shown = offer_version_;
        s.told = now;
        s.wanted = false;
    }
}

void Meet::knock(double now) {
    uint8_t b[32];
    const size_t n = write_oob(b, sizeof b, Knock());
    for (size_t i = 0; i < people_.size();) {
        Person& p = people_[i];
        if (now - p.since > kPersonStays) {
            people_.erase(people_.begin() + static_cast<long>(i));
            continue;
        }
        ++i;
        const float cost = static_cast<float>(p.at.size());
        if (p.knocked >= kKnocksN || now < p.next || send_ < cost) continue;
        for (const Address& a : p.at)
            if (p.knocked >= kKnocksShort || !line_[0].out->send_short(a, b, n)) line_[0].out->send(a, b, n);
        send_ -= cost;
        ++knocks_;
        if (++p.knocked < kKnocksN) p.next = p.first + kKnocks[p.knocked];
    }
}

void Meet::ask(double now, Browser* list) {
    bool reckoned = false;
    want_second_ = false;
    for (size_t i = 0; i < games_.size();) {
        Game& g = games_[i];
        if (!g.wanted && now - g.seen > kKept + 5.0) {  // nobody says it any more
            games_.erase(games_.begin() + static_cast<long>(i));
            continue;
        }
        ++i;
        if (!g.keyed) {
            if (reckoned) continue;  // one a frame
            reckoned = g.keyed = true;
            keys_of(secret_, g.key, g.key, me_, g.keys.ask, g.keys.answer);
        }
        if (list && reached(*list, g.info.lobby)) {
            g.tries = 0;
            g.next = now + 3.0;
            continue;
        }
        // v1.0.6 It has answered, and no way to it: once more from the second socket, as soon as that one's address is known.
        want_second_ |= g.answered >= 0 && now - g.answered > kSecondSoon;
        if (!g.line && g.answered >= 0 && now - g.answered > kSecondTry && !line_[1].mine.empty() && !g.at.empty()) {
            g.line = 1;
            g.version = -1;
            g.tries = 0;
        }
        const Line& l = line_[g.line];
        if (l.mine.empty() && now - since_ < kSelf) continue;
        if ((now < g.next && g.version == l.version) || (g.wanted && !up())) continue;
        if (g.line) {  // our router hears of the host before the host hears of this port
            uint8_t b[32];
            const size_t bn = write_oob(b, sizeof b, Knock());
            for (const Address& a : g.at)
                if (!l.out->send_short(a, b, bn)) l.out->send(a, b, bn);
            // (The list's questions go this way when the host has answered: before that they could be what its router minds.)
        }
        const std::string s = write_letter(kAsk, g.keys.ask, l);
        for (int k = 0; k < servers_n_; ++k) {
            if ((!(g.servers >> k & 1) && !g.wanted) || !servers_[k].m.up()) continue;
            servers_[k].m.publish(topic('h', g.name), reinterpret_cast<const uint8_t*>(s.data()), s.size(), false, 10);
            if (g.tries == 0 && !g.wanted) break;  // through one of them first, then through all
        }
        g.version = l.version;
        ++g.tries;
        g.next = now + (g.answered < 0 ? (g.tries <= 3 ? 1.5 : g.tries <= 6 ? 5.0 : 20.0) : (g.tries <= 3 ? 3.0 : 15.0));
    }
}

void Meet::update(double now, Browser* list) {
    if (role_ == Role::None) return;
    now_ = now;
    const float dt = static_cast<float>(now - last_);
    last_ = now;
    const float most = role_ == Role::Listener ? 2.f : 10.f;  // v1.0.3 (a game may be running)
    reckon_ = std::min(5.f, reckon_ + dt * most);  // [Ours] what strangers can make us do: at once, a second
    reply_ = std::min(10.f, reply_ + dt * 10.f);
    send_ = std::min(40.f, send_ + dt * 40.f);
    list_ = list;
    if (role_ != Role::Listener) ask_mirrors(now);
    for (int k = 0; k < servers_n_; ++k) serve(k, now);
    if (role_ == Role::Host) {
        tell_all(now);
        call_guests(now);
        knock(now);
    } else if (role_ == Role::Seeker) {
        ask(now, list);
    }
    list_ = nullptr;
}

}  // namespace net

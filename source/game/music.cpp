// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0: see music.h. Addresses are server.dll's class Music and client.dll's music tracks.
#include "music.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

namespace music {

namespace {

inline float clamp01(float x) { return x < 0.f ? 0.f : x > 1.f ? 1.f : x; }
// x from lo..hi to 0..1.
inline float share(float x, float lo, float hi) { return hi > lo ? clamp01((x - lo) / (hi - lo)) : x >= hi ? 1.f : 0.f; }

int compare(const char* a, const char* b) {  // letters of either case alike
    for (;; ++a, ++b) {
        const int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y || !x) return x - y;
    }
}
inline bool same(const char* a, const char* b) { return compare(a, b) == 0; }

// [Bin] the settings (music_... and director_music_...), at their defaults.
constexpr double kInterval = 0.1;             // music_dynamic_update_interval
constexpr float kCalmInterval = 45.f;         // music_calm_min_interval
constexpr double kWish = 3.0;                 // music_min_safe_time: a change of atmosphere has to stand this long
constexpr float kDamageStep = .1f, kDamageDecay = 10.f;
constexpr float kFireStep = .4f, kFireDecay = 1.f, kSlowFireStep = .3f, kSlowFireDecay = 3.f;
constexpr float kDealtStep = .02f, kDealtDecay = 4.f;
constexpr float kSightDecay = 8.f;            // music_dynamic_CI_sight_decay
constexpr int kMobSize = 2;                   // z_mob_music_size
constexpr float kNumber = 30.f;               // music_dynamic_attack_CI_num
constexpr float kRange = 2400.f, kNearRange = 300.f, kClose = 600.f, kVeryClose = 94.f;
constexpr float kCloseStep = .2f;             // ..._close_decay, ..._veryclose_decay
constexpr float kDuckFrom = .5f, kDuckTo = 1.f, kDuckMax = .37f;      // music_dynamic_damage_duck_...
constexpr float kMobbedFrom = .6f, kMobbedTo = 1.f, kMobbedMin = .5f, kMobbedMax = 1.f, kMobbedDecay = 15.f;
constexpr float kActionDecay = 10.f, kThreatDecay = 6.f, kCalmDecay = 15.f, kAmbientDecay = 7.f;
constexpr float kAmbientFrom = .5f, kAmbientTo = .8f;
constexpr float kZombat3To = .42f;            // music_dynamic_mob_action_close_max
constexpr float kChoirFrom = .2f, kChoirBeats = 16.f, kChoirBpm = 90.f;
constexpr int kChoirTimes = 3;
constexpr float kAlertBeats = 5.f, kAlertBpm = 80.f;  // music_dynamic_specials_interval_beats, ..._PZ_BPM
constexpr int kAlertTimes = 5;                // music_dynamic_PZ_interval_randmultmax
constexpr float kAlertClose = 1200.f, kAlertFar = 1800.f;
constexpr float kWitchNear = 360.f, kWitchFar = 1800.f;
constexpr double kWitchWarning = 2.5;
constexpr double kRevealAgain = 60.0;

}  // namespace

// ---- The pieces ----------------------------------------------------------------------------------

bool lists(const char* list, const char* track) {
    if (!list || !*list) return false;
    if (same(list, "all")) return true;
    const size_t n = strlen(track);
    for (const char* p = list; *p;) {
        while (*p == ' ' || *p == ',') ++p;
        const char* e = p;
        while (*e && *e != ',') ++e;
        size_t len = static_cast<size_t>(e - p);
        while (len && p[len - 1] == ' ') --len;
        if (len == n && n) {
            size_t k = 0;
            for (; k < n; ++k) {
                const char a = p[k] >= 'A' && p[k] <= 'Z' ? static_cast<char>(p[k] + 32) : p[k];
                const char b = track[k] >= 'A' && track[k] <= 'Z' ? static_cast<char>(track[k] + 32) : track[k];
                if (a != b) break;
            }
            if (k == n) return true;
        }
        p = e;
    }
    return false;
}

bool Table::load(const char* text, size_t size) {
    pieces_.clear();
    text_.assign(text, text + size);
    text_.push_back('\0');
    char* p = text_.data();
    auto range = [](const char* v, float out[2]) {
        char* e = nullptr;
        out[0] = out[1] = strtof(v, &e);
        while (e && (*e == ' ' || *e == ',')) ++e;
        if (e && *e) out[1] = strtof(e, nullptr);
    };
    while (*p) {
        char* line = p;
        char* end = strchr(p, '\n');
        if (end) *end = '\0', p = end + 1;
        else p += strlen(p);
        if (char* cr = strchr(line, '\r')) *cr = '\0';
        if (!*line || *line == '#') continue;
        Piece q;
        char* at = strchr(line, '\t');
        if (at) *at++ = '\0';
        q.name = line;
        while (at && *at) {
            char* next = strchr(at, '\t');
            if (next) *next++ = '\0';
            char* v = strchr(at, '=');
            if (v) {
                *v++ = '\0';
                if (!strcmp(at, "track")) q.track = v;
                else if (!strcmp(at, "queue")) q.queue = v;
                else if (!strcmp(at, "tagtrack")) q.tag_track = v;
                else if (!strcmp(at, "block")) q.block = v;
                else if (!strcmp(at, "duck")) q.duck = v;
                else if (!strcmp(at, "stop")) q.stop = v;
                else if (!strcmp(at, "priority")) q.priority = same(v, "CRITICAL") ? kCritical : same(v, "HIGH") ? kHigh : same(v, "MEDIUM") ? kMedium : kLow;
                else if (!strcmp(at, "div")) q.div = static_cast<uint8_t>(atoi(v));
                else if (!strcmp(at, "index")) q.tag_index = atoi(v);
                else if (!strcmp(at, "tagdelay")) range(v, q.tag_delay);
                else if (!strcmp(at, "tagmult")) q.tag_mult = strtof(v, nullptr);
                else if (!strcmp(at, "delay")) range(v, q.delay);
                else if (!strcmp(at, "fade")) q.fade = strtof(v, nullptr);
                else if (!strcmp(at, "tags")) {
                    for (char* c = v; *c && q.tag_count < 8;) {
                        char* e = nullptr;
                        const float f = strtof(c, &e);
                        if (e == c) break;
                        q.tags[q.tag_count++] = f;
                        c = *e == ',' ? e + 1 : e;
                    }
                } else if (!strcmp(at, "is")) {
                    q.to_end = lists(v, "to_end");
                    q.after_death = lists(v, "after_death");
                    q.after_end = lists(v, "after_end");
                    q.silent = lists(v, "silent");
                }
            }
            at = next;
        }
        pieces_.push_back(q);
    }
    std::sort(pieces_.begin(), pieces_.end(), [](const Piece& a, const Piece& b) { return compare(a.name, b.name) < 0; });
    return !pieces_.empty();
}

const Piece* Table::find(const char* name) const {
    auto it = std::lower_bound(pieces_.begin(), pieces_.end(), name, [](const Piece& a, const char* n) { return compare(a.name, n) < 0; });
    return it != pieces_.end() && same(it->name, name) ? &*it : nullptr;
}

// ---- The tracks ----------------------------------------------------------------------------------

float Deck::random(float lo, float hi) {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return lo + (hi - lo) * static_cast<float>(rng_ >> 8) / 16777216.f;
}

Deck::Track* Deck::find(const char* name) {
    for (Track& t : tracks_)
        if (same(t.name.c_str(), name)) return &t;
    return nullptr;
}

Deck::Track& Deck::track(const char* name) {
    if (Track* t = find(name)) return *t;
    tracks_.emplace_back();
    tracks_.back().name = name;
    return tracks_.back();
}

const char* Deck::playing(const char* name) const {
    const Track* t = const_cast<Deck*>(this)->find(name);
    return t && t->on ? t->clip.name.c_str() : "";
}

const char* Deck::queued(const char* name) const {
    const Track* t = const_cast<Deck*>(this)->find(name);
    return t && !t->queue.empty() ? t->queue.front().name.c_str() : "";
}

std::vector<std::string> Deck::take_started() {
    std::vector<std::string> s;
    s.swap(started_);
    return s;
}

Deck::Clip Deck::make(const char* name, const Piece& p, const float* at) const {
    Clip c;
    c.name = name;
    c.p = p;
    c.placed = at != nullptr;
    if (at) memcpy(c.at, at, sizeof c.at);
    return c;
}

// (0x1024f1e0) something playing keeps everything off that track.
bool Deck::blocked(const char* name) const {
    for (const Track& t : tracks_)
        if (t.on && lists(t.clip.p.block, name)) return true;
    return false;
}

// (0x1024c5b0) a piece of its own fade that plays to its end is not cut off by a stop without a time.
void Deck::end(Track& t, float fade) {
    if (!t.on) return;
    t.on = false;
    const int id = t.clip.id;
    const Output::Clock c = out_->clock(id);
    if (!c.playing) return;
    if (fade < 0.f && t.clip.p.to_end && !c.loops) {
        t.ending.push_back(id);
        return;
    }
    double f = fade >= 0.f ? fade : t.clip.p.fade;
    if (!c.loops && c.length > 0) f = std::min(f, c.length - std::max(c.played, 0.0));
    if (f > 0) t.ending.push_back(id);
    out_->stop(id, static_cast<float>(std::max(f, 0.0)));
}

void Deck::clear_queue(Track& t) {
    for (Clip& c : t.queue)
        if (c.id) out_->stop(c.id, 0.f);
    t.queue.clear();
}

// (0x10250b60) onto the queue, and the track looks at it at once.
void Deck::put(Track& t, const char* name, const Piece& p, const float* at) {
    if (p.silent) return;
    if (t.on && t.clip.p.priority > p.priority && !*p.tag_track) return;
    t.queue.push_back(make(name, p, at));
    step(t);
}

// (0x1024acc0, 0x10250d00)
void Deck::play(const char* name, const float* at) {
    if (!out_ || !name || !*name) return;
    const Piece* known = table_ ? table_->find(name) : nullptr;
    const Piece p = known ? *known : Piece();
    if ((dead_ && !p.after_death) || (over_ && !p.after_end)) return;
    if (blocked(p.track)) return;
    Track& t = track(p.track);
    for (const Clip& c : t.queue)
        if (same(c.name.c_str(), name)) return;
    if (t.on && same(t.clip.name.c_str(), name)) return;
    put(t, name, p, at);
}

void Deck::stop(const char* name, float fade) {
    if (!out_) return;
    if (same(name, "all")) {
        for (Track& t : tracks_) {
            end(t, fade);
            clear_queue(t);
        }
        return;
    }
    for (Track& t : tracks_) {
        if (t.on && same(t.clip.name.c_str(), name)) end(t, fade);
        for (size_t k = 0; k < t.queue.size();) {
            if (!same(t.queue[k].name.c_str(), name)) {
                ++k;
                continue;
            }
            if (t.queue[k].id) out_->stop(t.queue[k].id, 0.f);
            t.queue.erase(t.queue.begin() + static_cast<long>(k));
        }
    }
}

void Deck::stop_track(const char* name, float fade) {
    Track* t = out_ ? find(name) : nullptr;
    if (!t) return;
    end(*t, fade);
    clear_queue(*t);
}

void Deck::track_volume(const char* name, float v) { track(name).volume = v; }

void Deck::reset() {
    if (out_)
        for (Track& t : tracks_) {
            if (t.on) out_->stop(t.clip.id, 0.f);
            for (int id : t.ending) out_->stop(id, 0.f);
            clear_queue(t);
        }
    tracks_.clear();
    dead_ = over_ = false;
}

// (0x1024d430) the time of the beat a queued piece starts on, from what its tag track plays.
double Deck::beat(const Clip& waits, const Clip& on, const Output::Clock& c) {
    const double length = c.length > 0 ? c.length : 1e-3;
    const double turns = c.loops ? floor(c.played / length) : 0.0;
    const double p = c.played - turns * length;
    double tags[8 + 256];
    int n = 0;
    for (int k = 0; k < on.p.tag_count; ++k) tags[n++] = on.p.tags[k];
    for (int k = 1; k <= on.p.div; ++k) tags[n++] = length / on.p.div * k;
    double t;
    if (waits.p.tag_index >= 0 && n) {
        t = tags[std::min(waits.p.tag_index, n - 1)];
    } else {
        const int k = static_cast<int>(static_cast<float>(static_cast<int>(random(waits.p.tag_delay[0], waits.p.tag_delay[1]))) * waits.p.tag_mult);
        if (!n) {
            t = (k + 1) * length;
        } else {
            int i = 0;
            while (i < n && tags[i] <= p) ++i;
            if (i == n) i = 0;
            t = k <= 0 ? tags[i] : i + k < n ? tags[i + k] : (i + k) / n * length + tags[(i + k) % n];
        }
    }
    return now_ - c.played + turns * length + t + (t < p ? length : 0.0);
}

// (0x1024fa50) the first of the queue takes the track over.
void Deck::start(Track& t) {
    Clip next = std::move(t.queue.front());
    t.queue.erase(t.queue.begin());
    if (!next.id) next.id = out_->prepare(next.name.c_str(), next.placed ? next.at : nullptr);
    end(t, -1.f);
    if (!next.id) return;  // no such sound here, or no voice free
    started_.push_back(next.name);
    if (started_.size() > 64) started_.erase(started_.begin());
    t.on = true;
    t.clip = std::move(next);
    out_->volume(t.clip.id, loudness(t));
    out_->go(t.clip.id);
    const Piece p = t.clip.p;
    const std::string me = t.name;
    if (*p.stop)
        for (Track& o : tracks_)
            if (!same(o.name.c_str(), me.c_str()) && lists(p.stop, o.name.c_str())) {
                end(o, -1.f);
                clear_queue(o);
            }
    if (!*p.queue || depth_ >= 4) return;  // [Ours] pieces that follow each other without a beat end there
    // (0x10250d90) what follows it waits from now on.
    const Piece* q = table_ ? table_->find(p.queue) : nullptr;
    const Piece piece = q ? *q : Piece();
    if (blocked(piece.track)) return;
    Track& on = track(piece.track);
    for (const Clip& c : on.queue)
        if (same(c.name.c_str(), p.queue)) return;
    if (on.on && same(on.clip.name.c_str(), p.queue)) return;
    ++depth_;
    put(on, p.queue, piece, nullptr);
    --depth_;
}

// (0x102505d0, 0x10250440) one track's turn.
void Deck::step(Track& t) {
    if (t.on && !out_->clock(t.clip.id).playing) t.on = false;
    if (t.queue.empty()) return;
    Clip& c = t.queue.front();
    if (c.due < 0) c.due = now_ + random(c.p.delay[0], c.p.delay[1]);
    if (now_ < c.due) return;
    if (*c.p.tag_track) {
        Track* m = find(c.p.tag_track);
        const Output::Clock mc = m && m->on ? out_->clock(m->clip.id) : Output::Clock();
        if (c.target < 0) {
            if (!m || !m->on || mc.played < 0) return;  // it waits for that track to sound
            c.target = beat(c, m->clip, mc);
        }
        // [Ours] its wave is read ahead, so that it is there on the beat.
        if (!c.id && c.target - now_ < 3.0) c.id = out_->prepare(c.name.c_str(), c.placed ? c.at : nullptr);
        if (m && m->on && mc.playing && now_ < c.target) return;
    }
    start(t);
}

void Deck::update(double now) {
    now_ = now;
    if (!out_) return;
    for (size_t k = 0; k < tracks_.size(); ++k) {  // (a start may add a track)
        std::vector<int>& e = tracks_[k].ending;
        for (size_t i = 0; i < e.size();) {
            if (out_->clock(e[i]).playing) ++i;
            else e.erase(e.begin() + static_cast<long>(i));
        }
        step(tracks_[k]);
    }
    for (Track& t : tracks_)
        if (t.on) out_->volume(t.clip.id, loudness(t));
}

// (0x1024f260) a piece is all but silent while another one that quietens its track plays, unless it
// quietens everything itself.
float Deck::loudness(const Track& t) const {
    if (!same(t.clip.p.duck, "all"))
        for (const Track& o : tracks_)
            if (o.on && lists(o.clip.p.duck, t.name.c_str())) return t.volume * 0.05f;
    return t.volume;
}

// ---- A survivor's music ---------------------------------------------------------------------------

bool ahead(const float eye[3], const float forward[3], const float target[3]) {
    float d[3];
    for (int k = 0; k < 3; ++k) d[k] = (target[k] - eye[k]) - eye[k];
    return d[0] * forward[0] + d[1] * forward[1] + d[2] * forward[2] >= 0.f;
}

float Player::random(float lo, float hi) {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return lo + (hi - lo) * static_cast<float>(rng_ >> 8) / 16777216.f;
}

int Player::random_int(int lo, int hi) {
    const int v = lo + static_cast<int>(random(0.f, static_cast<float>(hi - lo + 1)));
    return v > hi ? hi : v;
}

// (0x102abd30) up by what happened, down over `decay` seconds. Returns how far it moved.
float Player::push(Level& l, float count, float step, float decay) const {
    const float was = l.value;
    if (count > 0.f) {
        l.value = clamp01(l.value + count * step);
        l.until = now_ + l.value * decay;
    } else {
        l.value = clamp01(static_cast<float>(l.until - now_) / decay);
    }
    return l.value - was;
}

// At once up to x, down over `decay` seconds.
void Player::rise(Level& l, float x, float decay) const {
    if (x > l.value) {
        l.value = clamp01(x);
        l.until = now_ + l.value * decay;
    } else {
        l.value = clamp01(static_cast<float>(l.until - now_) / decay);
    }
}

// At once down to x, up again within `decay` seconds.
void Player::sink(Level& l, float x, float decay) const {
    if (x < l.value) {
        l.value = clamp01(x);
        l.until = now_ + (1.f - l.value) * decay;
    } else {
        l.value = 1.f - clamp01(static_cast<float>(l.until - now_) / decay);
    }
}

// (0x102ab9f0) "<piece>_<the map's own>".
const char* Player::named(const char* piece, char out[96]) const {
    size_t n = strlen(piece);
    if (n > 60) n = 60;
    memcpy(out, piece, n);
    out[n++] = '_';
    size_t m = std::min<size_t>(postfix_.size(), 95 - n);
    memcpy(out + n, postfix_.c_str(), m);
    out[n + m] = '\0';
    return out;
}

// (0x102aebf0)
void Player::fresh(double now) {
    Player p;
    p.postfix_ = postfix_;
    p.start_type_ = start_type_;
    p.l4d1_ = l4d1_;
    p.rng_ = rng_;
    p.now_ = now;
    *this = p;
}

// (0x102af680, 0x102afa50, 0x102afac0, 0x102af8f0; the client's part 0x1024a530)
void Player::enter(Deck& d, int kind, double now) {
    fresh(now);
    d.reset();
    d.update(now);
    if (kind == 4) {
        postfix_ = "Survival";
        d.play("Event.MissionStart_Survival");
        d.play("Event.LeavingSafety_Survival");
        calm_at_ = now + kCalmInterval + 10.f;
        danger_at_ = now + kCalmInterval;
        return;
    }
    if (kind <= 0) return;
    char n[96];
    d.play(named(start_type_ == 0 ? "Event.MissionStart" : "Event.CheckPointIntro", n));
}

// (0x102af6f0, 0x102afb30) The saferoom's own piece fades over the 5 s the client gives it.
void Player::leave(Deck& d, bool first, const World& w) {
    d.stop_track("checkpoint", 5.f);
    if (!first && w.scavenge) return;
    char n[96];
    d.play(named("Event.LeavingSafety", n));
    d.play(named("Event.StartAtmosphere", n));
    calm_at_ = w.now + kCalmInterval + 10.f;
    danger_at_ = w.now + kCalmInterval;
}

void Player::safe_room(Deck& d) {
    d.stop("all", 1.f);
    d.set_game_over();
    d.play(l4d1_ ? "Event.SafeRoom_L4D1" : "Event.SafeRoom");
}
void Player::survival_start(Deck& d) {
    d.stop("all", 1.f);
    d.play("Event.SurvivalStart");
}
// v1.1.0 [Bin] server.dll 0x102ac810 to 0x102aca50 (docs/SPEC_modes.md).
void Player::scavenge(Deck& d, Scavenge what, int level) {
    switch (what) {
        case Scavenge::Start: d.stop("all", 1.f), d.play("Event.ScavengeRoundStart"); break;
        case Scavenge::Half: d.stop("all", 1.f), d.play("Event.ScavengeRoundHalftime"); break;
        case Scavenge::End: d.stop("all", 1.f), d.play("Event.ScavengeRoundEnd"); break;
        case Scavenge::Overtime: d.stop("all", 1.f), d.play("Event.ScavengeOvertimeStart"); break;
        case Scavenge::OvertimeEnd: d.stop("all", 1.f), d.play("Event.ScavengeOvertimeTimeAdded"); break;
        case Scavenge::Level: {
            if (level < 1) return d.stop("all", 1.f);
            char n[40];
            snprintf(n, sizeof n, "Event.ScavengeLevel_%02d", level > 10 ? 10 : level);
            d.play(n);
            break;
        }
    }
}
void Player::final_battle(Deck& d) { d.play(l4d1_ ? "Event.FinalBattle_L4D1" : "Event.FinalBattle"); }
void Player::won(Deck& d) {
    d.stop("all", -1.f);
    d.set_game_over();
    d.play(l4d1_ ? "Event.ScenarioWin_L4D1" : "Event.ScenarioWin");
}
void Player::lost(Deck& d) {
    d.stop("all", -1.f);
    d.set_game_over();
    d.play(l4d1_ ? "Event.ScenarioLose_L4D1" : "Event.ScenarioLose");
}
void Player::credits(Deck& d) { d.stop(l4d1_ ? "Event.ScenarioWin_L4D1" : "Event.ScenarioWin", 2.f); }

// (0x102ae8e0) Not in a finale.
void Player::mob(Deck& d, const World& w, bool behind) {
    if (w.finale) return;
    char n[96];
    d.play(named(behind ? "Event.MobSignal2" : "Event.MobSignal1", n));
}
void Player::ambient_mob(Deck& d) { d.play("Event.AmbientMob"); }
void Player::revealed(Deck& d, double now) {
    if (now < revealed_at_ + kRevealAgain) return;
    revealed_at_ = now;
    d.play(l4d1_ ? "Event.LargeAreaRevealed_L4D1" : "Event.LargeAreaRevealed");
}
void Player::wandering_witch(Deck& d, const float at[3]) { d.play("Event.WanderingWitch", at); }

// (0x102ac240, 0x102ac2c0, 0x102ac340, 0x102ac3c0)
void Player::ledge(Deck& d, int stage, const float* at) {
    static const char* const kOwn[] = {"Event.LedgeHangTwoHands", "Event.LedgeHangOneHand", "Event.LedgeHangFingers", "Event.LedgeHangAboutToFall"};
    static const char* const kHit[] = {"Event.LedgeHangTwoHandsHit", "Event.LedgeHangOneHandHit", "Event.LedgeHangFingersHit", "Event.LedgeHangAboutToFallHit"};
    if (stage < 0 || stage > 3) return;
    if (at) return d.play(kHit[stage], at);
    if (stage == 0) horde_over_ = true;
    d.play(kOwn[stage]);
}
void Player::ledge_fall(Deck& d) { d.play("Event.LedgeHangFalling"); }  // (0x102ac440)
void Player::ledge_done(Deck& d) {                                      // (0x102ab2a0)
    for (const char* n : {"Event.LedgeHangTwoHands", "Event.LedgeHangOneHand", "Event.LedgeHangFingers", "Event.LedgeHangAboutToFall", "Event.LedgeHangFalling"})
        d.stop(n, 2.f);
}
void Player::down(Deck& d, const float* at) {  // (0x102ac060)
    if (at) return d.play(l4d1_ ? "Event.DownHit_L4D1" : "Event.DownHit", at);
    horde_over_ = true;
    d.play(l4d1_ ? "Event.Down_L4D1" : "Event.Down");
}
void Player::bleeding(Deck& d, const float* at) {  // (0x102ac140)
    if (at) return d.play(l4d1_ ? "Event.BleedingOutHit_L4D1" : "Event.BleedingOutHit", at);
    horde_over_ = true;
    d.stop(l4d1_ ? "Event.OnDown_L4D1" : "Event.OnDown", -1.f);  // [Bin] a name no piece has
    d.play(l4d1_ ? "Event.BleedingOut_L4D1" : "Event.BleedingOut");
}
void Player::up(Deck& d) {  // (0x102ab1f0, 0x102ab250)
    d.stop(l4d1_ ? "Event.Down_L4D1" : "Event.Down", 2.f);
    d.stop(l4d1_ ? "Event.BleedingOut_L4D1" : "Event.BleedingOut", 1.f);
    ledge_done(d);
}
void Player::killed(Deck& d, const float* at, bool was_bleeding) {  // (0x102ac480)
    if (at) return d.play(l4d1_ ? "Event.SurvivorDeathHit_L4D1" : "Event.SurvivorDeathHit", at);
    d.stop("all", 2.f);
    d.set_dead(true);
    if (was_bleeding) d.play(l4d1_ ? "Event.BleedingOutEnd_L4D1" : "Event.BleedingOutEnd");
    d.play(l4d1_ ? "Event.SurvivorDeath_L4D1" : "Event.SurvivorDeath");
}
void Player::back(Deck& d) {  // (0x102ab3e0)
    d.set_dead(false);
    d.stop(l4d1_ ? "Event.SurvivorDeath_L4D1" : "Event.SurvivorDeath", 1.f);
    d.stop(l4d1_ ? "Event.ScenarioWin_L4D1" : "Event.ScenarioWin", 2.f);
}
void Player::biled(Deck& d, const float* at) {  // (0x102ad080)
    if (at) return d.play("Event.BoomerHit", at);
    held_[0] = true;
    d.play("Event.VomitInTheFace");
}
void Player::bile_gone(Deck& d) {  // (0x102ab470)
    held_[0] = false;
    d.stop("Event.VomitInTheFace", -1.f);
}
void Player::tongue(Deck& d, const float* at) {  // (0x102ad510)
    if (at) return d.play("Event.SmokerDragHit", at);
    d.play("Event.SmokerDrag");
    horde_over_ = true;
}
void Player::choke(Deck& d, const float* at) {  // (0x102ad590)
    if (at) return d.play("Event.SmokerChokeHit", at);
    held_[1] = true;
    d.play("Event.SmokerChoke");
}
void Player::tongue_gone(Deck& d) {  // (0x102ab4c0)
    held_[1] = false;
    d.stop("Event.SmokerChoke", -1.f);
    d.stop("Event.SmokerDrag", -1.f);
}
void Player::pounced(Deck& d, const float* at) {  // (0x102ada20)
    if (at) return d.play("Event.HunterHit", at);
    held_[2] = true;
    d.play("Event.HunterPounce");
}
void Player::pounce_gone(Deck& d) {
    held_[2] = false;
    d.stop("Event.HunterPounce", -1.f);
}
void Player::ridden(Deck& d, const float* at) {  // (0x102adeb0)
    if (at) return d.play("Event.JockeyHit", at);
    held_[3] = true;
    d.play("Event.JockeyRide");
}
void Player::ride_gone(Deck& d) {
    held_[3] = false;
    d.stop("Event.JockeyRide", -1.f);
}
void Player::charged(Deck& d, const float* at) {  // (0x102ae340)
    if (at) return d.play("Event.ChargerHit", at);
    d.play("Event.ChargerSmash");
}
void Player::charge_gone(Deck& d) { d.stop("Event.ChargerSmash", 1.f); }
void Player::pummeled(Deck& d, const float* at) {  // (0x102ae3c0)
    if (at) return d.play("Event.ChargerSlamHit", at);
    held_[4] = true;
    d.play("Event.ChargerSlam");
}
void Player::pummel_gone(Deck& d) {
    held_[4] = false;
    d.stop("Event.ChargerSlam", -1.f);
}

// The calls are made where the game makes them: 0x10320830 (ledge), 0x1033ff40 (its stages), 0x10333120
// (let go), 0x1032eaf0 (down), 0x1034a3a0 (bleeding), 0x1031fa20 (lifted), 0x10336120 (killed), 0x1031f580
// (back), 0x103150a0 and 0x103498b0 (bile), 0x1036d960, 0x1036d410, 0x1036e9c0 (tongue), 0x1032e340 and
// 0x10313750 (Hunter), 0x103348c0 and 0x10313340 (Jockey), 0x10362f70, 0x1032def0 and 0x1030d480 (Charger),
// 0x10302060 and 0x10346550 (spit).
void befall(Deck& d, Player& p, const Fate& was_in, const Fate& now, bool self) {
    if (!now.here) return;
    Fate was = was_in;
    if (!was.here) {  // new: as if nothing had happened to it before
        was = Fate();
        if (!self) return;
    }
    const float* at = self ? nullptr : now.pos;
    if (now.dead) {
        if (!was.dead) p.killed(d, at, was.down && was.fading && !was.hanging);
        return;
    }
    if (was.dead) {
        if (self) p.back(d);
        was = Fate();
    }
    auto stage = [](const Fate& f) { return f.fading ? 3 : f.grip < 1.f / 3.f ? 2 : f.grip < 2.f / 3.f ? 1 : 0; };
    if (now.hanging) {
        if (!was.hanging || stage(was) != stage(now)) p.ledge(d, stage(now), at);
    } else if (self && was.hanging) {
        if (now.falling) p.ledge_fall(d);
        else p.ledge_done(d);
    }
    if (self && was.falling && !now.falling) p.ledge_done(d);
    const bool lay = was.down && !was.hanging, lies = now.down && !now.hanging;
    if (lies && !lay) p.down(d, at);
    if (lies && now.fading && !(lay && was.fading)) p.bleeding(d, at);
    if (self && lay && !lies) p.up(d);
    if (now.held != was.held) {
        const bool tongue_was = was.held == Fate::Dragged || was.held == Fate::Choked, tongue_is = now.held == Fate::Dragged || now.held == Fate::Choked;
        if (self) {
            if (tongue_was && !tongue_is) p.tongue_gone(d);
            if (was.held == Fate::Pounced) p.pounce_gone(d);
            if (was.held == Fate::Ridden) p.ride_gone(d);
            if (was.held == Fate::Carried) p.charge_gone(d);
            if (was.held == Fate::Pummeled) p.pummel_gone(d);
        }
        switch (now.held) {
            case Fate::Dragged: p.tongue(d, at); break;
            case Fate::Choked: p.choke(d, at); break;
            case Fate::Pounced: p.pounced(d, at); break;
            case Fate::Ridden: p.ridden(d, at); break;
            case Fate::Carried: p.charged(d, at); break;
            case Fate::Pummeled: p.pummeled(d, at); break;
            default: break;
        }
    }
    if (now.biled != was.biled) {
        if (now.biled) p.biled(d, at);
        else if (self) p.bile_gone(d);
    }
    if (self && now.burned != was.burned) {
        if (now.burned) p.spit_burns(d);
        else p.spit_gone(d);
    }
}

// (0x1034cdc0) how many commons that are not calm the survivor notices: every 0.1 s until there are
// enough for the horde's music, then every second.
void Player::sighted(const World& w) {
    if (w.now < sight_at_) return;
    sight_at_ = w.now + (horde_ ? 1.0 : 0.1);
    if (!horde_ && w.living <= w.mob_spawn) return;
    const int limit = horde_ ? w.scan_stop : kMobSize;
    int n = 0;
    for (int k = 0; k < w.common_count && n < limit; ++k) {
        const Common& c = w.commons[k];
        if (c.calm || c.distance > kRange) continue;
        if (!w.noticed || w.noticed(w.ctx, k)) ++n;
    }
    if (horde_ || n >= kMobSize) sighted_ = n;
}

// (0x102b1ad0–0x102b22b0) the Witches: her theme while one is there (not by day), the attack's and the
// burning one's; by day the warnings of one somebody stands too close to.
void Player::witches(Deck& d, const World& w) {
    const bool here = witch_here_, attacked = witch_attacks_, burned = witch_burns_;
    witch_here_ = witch_attacks_ = witch_burns_ = false;
    float nearest = 1e9f, patience = 1.f;
    int angry = 0;
    const Witch* theme = nullptr;
    for (int k = 0; k < w.witch_count; ++k) {
        const Witch& x = w.witches[k];
        witch_here_ = true;
        if (!theme) theme = &x;
        if (x.attacking) {
            witch_attacks_ = true;
            witch_burns_ = witch_burns_ || x.burning;
        } else if (x.patience <= 1.f) {
            ++angry;
            patience = std::min(patience, x.patience);
        }
        if (!w.day && x.walk < nearest) {
            nearest = x.walk;
            theme = &x;
        }
    }
    witch_rage_ = 0.f;
    if (witch_here_) {
        // 1 within 360 units, down to 0.01 at 1800.
        const float rest = 1.f - share(nearest, kWitchNear, kWitchFar);
        witch_rage_ = rest < 0.01f ? 0.01f : rest;
        if (witch_burns_) {
            if (!burned) d.play("Event.WitchBurning");
        } else if (witch_attacks_) {
            if (!attacked || burned) d.play("Event.WitchAttack");
        } else if (!here && !w.day && theme) {
            d.play(theme->bride ? "Event.WitchRageBride" : "Event.WitchRage", theme->pos);
        }
    } else if (here && !w.day) {
        d.stop("Event.WitchRage", 1.f);
        d.stop("Event.WitchRageBride", 1.f);
    }
    if (burned && !witch_burns_) d.stop("Event.WitchBurning", 2.f);
    if (attacked && (!witch_attacks_ || witch_burns_)) d.stop("Event.WitchAttack", 2.f);
    if (!w.day || witch_burns_ || witch_attacks_) return;
    if (angry) {
        if (w.now < warning_at_) return;
        d.play(patience < .25f ? "Event.WanderingAngryWitch4" : patience < .5f ? "Event.WanderingAngryWitch3" : patience < .75f ? "Event.WanderingAngryWitch2" : "Event.WanderingAngryWitch");
        warning_at_ = w.now + kWitchWarning;
        choir_on_ = true;
    } else if (choir_on_) {
        d.stop_track("witchChoir", -1.f);
        choir_on_ = false;
    }
}

// (0x102aca60 and the six around it) the notes that tell a special infected is about, by how far it is.
void Player::alerts(Deck& d, const World& w) {
    // The order they are kept apart in.
    static const Special kNext[] = {Special::Smoker, Special::Hunter, Special::Jockey, Special::Spitter, Special::Charger, Special::Boomer};
    static const char* const kName[] = {"", "Smoker", "Boomer", "Hunter", "Spitter", "Jockey", "Charger"};
    special_near_ = false;
    for (int k = 0; k < w.special_count; ++k) {
        const Near& s = w.specials[k];
        if (s.distance > kRange) continue;
        special_near_ = true;
        double& mine = alert_at_[static_cast<int>(s.kind)];
        if (w.versus || mine - w.now >= 0.1 || ambient_volume_ <= 0.1f) continue;
        const bool close = s.distance <= kAlertClose, far = s.distance > kAlertFar;
        const int lo = far ? 2 * kAlertTimes : kAlertTimes;
        const int hi = close ? 7 : far ? 12 : 2 * kAlertTimes;  // 1.4, 2.5 and 2 times kAlertTimes
        const std::string n = std::string("Event.") + kName[static_cast<int>(s.kind)] + (close ? "AlertClose" : far ? "AlertFar" : "Alert");
        d.play(n.c_str(), s.pos);
        mine = w.now + static_cast<float>(random_int(lo, hi)) * kAlertBeats * (60.f / kAlertBpm);
        // The others wait their turn: this kind half a second at least, the next ones 1.5, 1.6, ... 1.9 s.
        if (mine - w.now < 0.5) mine = w.now + random(0.5f, 1.f);
        int at = 0;
        while (kNext[at] != s.kind) ++at;
        for (int j = 1; j < 6; ++j) {
            double& o = alert_at_[static_cast<int>(kNext[(at + j) % 6])];
            const double least = 1.4 + 0.1 * j;
            if (o - w.now < least) o = w.now + least;
        }
    }
}

// (0x102b3717) the horde's drums, slayers and strings.
void Player::horde_music(Deck& d, const World& w) {
    const bool passing = same(postfix_.c_str(), "ThePassing");
    if (sighted_ > 0 && !w.scavenge && !horde_ && !w.down && w.tanks <= 0 && !witch_attacks_) {
        horde_ = true;
        horde_over_ = false;
        dealt_level_ = Level();
        char n[96];
        if (l4d1_) {
            d.play("Event.ZombatIntro_L4D1");
        } else {
            char intro[32] = "Event.Zombat_Intro_";
            const int k = random_int(1, 11);
            char* e = intro + strlen(intro);
            if (k >= 10) *e++ = '1';
            *e++ = static_cast<char>('0' + k % 10);
            *e = '\0';
            d.play(intro);
        }
        if (passing) d.play("Event.Zombat_ThePassing");
        d.play(l4d1_ ? "Event.Zombat2_L4D1" : named("Event.Zombat2_Intro", n));
        d.play(l4d1_ ? "Event.Zombat3_L4D1" : named("Event.Zombat3_Intro", n));
    }
    if (!horde_) return;
    const bool quiet = std::max(sight_.value, slow_fire_.value) < 0.01f;
    const bool gone = attackers_ <= w.mob_stop && attackers_seeing_ <= w.scan_stop;
    if (!quiet && !horde_over_ && !w.down && w.tanks <= 0 && !witch_attacks_ && !gone) return;
    sighted_ = 0;
    horde_ = false;
    horde_over_ = true;
    if (passing) d.stop_track("zombat_tp", 2.f);
    for (const char* t : {"zombat", "zombat2", "zombat2c", "zombat3"}) d.stop_track(t, 2.f);
}

// (0x102b3e61) between fights: the calm piece once nothing threatens, the uneasy one while the quiet
// lasts beside a threat; a change of mind has to stand for three seconds.
void Player::atmosphere(Deck& d, const World& w) {
    const bool calm = (threat_.value == 0.f || w.resting) && w.now >= calm_at_;
    const bool danger = ambient_volume_ > 0.f && w.now >= danger_at_ && !w.survival && !w.scavenge;
    char n[96];
    if (danger_ && ambient_volume_ == 0.f) {
        danger_ = false;
        d.stop(named("Event.DangerAtmosphere", n), 0.f);
    }
    if (calm || danger) {
        if (w.now < wish_at_) return;
        if (calm) {
            d.play(named("Event.SafeAtmosphere", n));
            calm_at_ = w.now + kCalmInterval + 10.f;
        } else {
            d.play(named("Event.DangerAtmosphere", n));
            danger_ = true;
            danger_at_ = w.now + kCalmInterval;
        }
    }
    wish_at_ = w.now + kWish;
}

// (0x102ac000) and its end (0x102aafe0).
void Player::tank(Deck& d, const World& w) {
    if (w.tanks > 0) {
        tank_here_ = true;
        if (tank_told_) return;
        tank_told_ = true;
        horde_over_ = true;
        if (w.boss_music) d.play("Event.Tank");
    } else if (tank_here_) {
        tank_here_ = tank_told_ = false;
        d.stop_track("tank", 2.f);
        d.stop_track("tank2", 2.f);
    }
}

// (0x102b3d00, 0x102b0dd0, 0x102b1800)
bool Player::think(Deck& d, const World& w) {
    now_ = w.now;
    if (w.now < think_at_) return false;
    think_at_ = w.now + kInterval;
    tank(d, w);
    sighted(w);

    // The commons around, the nearest first.
    attackers_ = attackers_near_ = attackers_seeing_ = calm_near_ = raging_n_ = 0;
    float close = 0, very_close = 0;
    int calm_at[64];
    for (int k = 0; k < w.common_count; ++k) {
        const Common& c = w.commons[k];
        const bool in = c.distance <= kRange;
        if (c.intense) {
            ++attackers_;
            if (c.sees) ++attackers_seeing_;
            if (in) {
                ++attackers_near_;
                if (raging_n_ < 3) raging_[raging_n_++] = k;
            }
            if (c.distance <= kClose) close += (1.f - c.distance / kClose) / kNumber;
            if (c.distance <= kVeryClose) very_close += (1.f - c.distance / kVeryClose) / kNumber;
        } else if (c.calm && in) {
            if (calm_near_ < 64) calm_at[calm_near_] = k;
            ++calm_near_;
        }
    }
    const float attacking = static_cast<float>(attackers_near_) / kNumber, resting = static_cast<float>(calm_near_) / kNumber;

    // What the survivor suffers and does.
    // (0x102b1f3c: a think after one without health records nothing.)
    damage_moved_ = health_ > 0.f ? push(damage_, health_ - w.health, kDamageStep, kDamageDecay) : 0.f;
    health_ = w.health;
    push(fire_, fired_, kFireStep, kFireDecay);
    push(slow_fire_, fired_, kSlowFireStep, kSlowFireDecay);
    push(dealt_level_, dealt_, kDealtStep, kDealtDecay);
    fired_ = dealt_ = 0.f;
    rise(sight_, static_cast<float>(sighted_) / static_cast<float>(kMobSize), kSightDecay);

    witches(d, w);
    close_now_ = close;
    close_ += (close - close_) * kCloseStep;
    very_close_ += (very_close - very_close_) * kCloseStep;
    alerts(d, w);

    // Blows quieten everything else: both need the attackers near and the damage they do.
    duck_ = 1.f;
    if (damage_moved_ != 0.f) duck_ = 1.f - share(std::min(very_close_ * 5.f, damage_.value), kDuckFrom, kDuckTo) * kDuckMax;
    const float beaten = std::min(very_close_ * 4.f, damage_.value);
    rise(mobbed_, beaten < kMobbedFrom ? 0.f : kMobbedMin + share(beaten, kMobbedFrom, kMobbedTo) * (kMobbedMax - kMobbedMin), kMobbedDecay);
    if (mobbed_.value < 0.1f) mobbed_.value = 0.f;
    const float before = rules_;
    rules_ = w.down ? 0.f : mobbed_.value;
    if (rules_ == 0.f && before != 0.f) d.stop("Event.Mobbed", -1.f);
    else if (rules_ != 0.f && before == 0.f) {
        horde_over_ = true;
        d.play("Event.Mobbed");
    }

    const bool held = held_[0] || held_[1] || held_[2] || held_[3] || held_[4];
    const float act = w.finale || held || w.tanks > 0 || witch_attacks_ ? 1.f : std::max(std::min(attacking * 5.f, 1.f), fire_.value);
    rise(action_, act, kActionDecay);
    sink(threat_, special_near_ || tank_here_ || witch_here_ ? 1.f : std::max(resting, attacking * 2.f), kThreatDecay);
    sink(calm_, 1.f - act, kCalmDecay);
    rise(ambient_, (calm_.value - .3f) * 1.42857f, kAmbientDecay);
    ambient_volume_ = share(ambient_.value, kAmbientFrom, kAmbientTo) * clamp01(1.f - witch_rage_);

    // The choir: in the quiet, now and then, from one of the calm ones.
    if (ambient_.value > kChoirFrom) {
        if (w.now >= choir_at_ && calm_near_ > 0 && !choir_waits_) {
            choir_at_ = w.now + static_cast<float>(random_int(1, kChoirTimes)) * kChoirBeats * (60.f / kChoirBpm);
            memcpy(choir_pos_, w.commons[calm_at[random_int(0, std::min(calm_near_, 64) - 1)]].pos, sizeof choir_pos_);
            choir_waits_ = true;
            choir_in_ = w.now + 0.1;
        } else if (choir_waits_ && w.now >= choir_in_) {
            choir_waits_ = false;
            d.play(l4d1_ ? "Event.ZombieChoir_L4D1" : "Event.ZombieChoir", choir_pos_);
        }
    }

    horde_music(d, w);
    d.track_volume("ambient", ambient_volume_);
    if (w.left_start) atmosphere(d, w);
    return true;
}

int Player::raging(int out[3]) const {
    for (int k = 0; k < raging_n_; ++k) out[k] = raging_[k];
    return raging_n_;
}

Levels Player::levels() const {
    Levels l;
    l.beating = 1.f - duck_;
    l.rules = 1.f - rules_;
    l.witch = 1.f - witch_rage_;
    l.zombat = 0.f;  // [Bin] the first track's is only ever set to 1
    l.zombat2 = 1.f - clamp01(dealt_level_.value * 2.f);
    l.zombat3 = 1.f - share(close_now_, 0.f, kZombat3To);
    l.adrenaline = adrenaline_ ? 1.f : 0.f;
    return l;
}

}  // namespace music

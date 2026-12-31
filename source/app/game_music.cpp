// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "game_music.h"

#include <ctype.h>
#include <math.h>
#include <string.h>
#include <strings.h>

#include <algorithm>

#include "../platform/file.h"
#include "../platform/log.h"
#include "spawning.h"

namespace demo {

void GameMusic::open(const char* table_path, snd::Sounds* sounds) {
    sounds_ = sounds;
    out_.open(sounds);
    plat::FileData f;
    if (plat::read_file(table_path, &f)) table_.load(reinterpret_cast<const char*>(f.data), f.size);
    f.release();
    deck_.open(&table_, &out_);
    LOGI("music: %u pieces%s", static_cast<unsigned>(table_.size()), table_.size() ? "" : " (none: run the converter's Dialogue and music step)");
}

void GameMusic::start(const Map& m, double now) {
    map_ = m;
    state_ = net::MusicMsg();
    left_ = false;
    area_ = -1;
    for (music::Fate& f : was_) f = music::Fate();
    was_[0].here = true;
    for (Way& w : way_) w = Way();
    for (Told& t : told_) t = Told();
    tell_at_ = 0;
    raging_[0] = raging_[1] = raging_[2] = 0;
    playing_ = ready();
    if (!playing_) return;
    player_.set_map(m.postfix.c_str(), m.start_type);
    player_.set_l4d1(m.l4d1);
    player_.set_seed(static_cast<uint32_t>(now * 1000.0) | 1u);
    player_.enter(deck_, m.late ? 0 : m.survival ? 4 : 1, now);
}

void GameMusic::silence() {
    deck_.reset();
    playing_ = false;
    if (!sounds_) return;
    sounds_->set_layer("mobBeatingLayer", 0.f);
    sounds_->set_layer("adrenalineLayer", 0.f);
}

uint32_t GameMusic::hash(const char* name) {
    uint32_t h = 2166136261u;
    for (; *name; ++name) h = (h ^ static_cast<uint8_t>(tolower(static_cast<unsigned char>(*name)))) * 16777619u;
    return h;
}

void GameMusic::cue(const net::MusicMsg& m, double now) {
    if (m.cue == net::Cue::State) state_ = m;
    if (!playing_) return;
    const bool alive = !was_[0].dead;
    w_.finale = state_.finale;
    switch (m.cue) {
        case net::Cue::Mob:
        case net::Cue::MobBehind:
            if (alive) player_.mob(deck_, w_, m.cue == net::Cue::MobBehind);
            break;
        case net::Cue::Revealed:
            if (alive && m.piece == hash(map_.survivor.c_str())) player_.revealed(deck_, now);  // before whose eyes
            break;
        case net::Cue::Stage:
            for (size_t k = 0; k < table_.size(); ++k)
                if (hash(table_.at(k).name) == m.piece) {
                    player_.finale_stage(deck_, table_.at(k).name);
                    break;
                }
            break;
        case net::Cue::FinalBattle: player_.final_battle(deck_); break;
        case net::Cue::SafeRoom:
            if (alive) player_.safe_room(deck_);
            break;
        case net::Cue::SurvivalStart: player_.survival_start(deck_); break;
        case net::Cue::Won: player_.won(deck_); break;
        case net::Cue::Lost: player_.lost(deck_); break;
        case net::Cue::ScavengeStart: player_.scavenge(deck_, music::Scavenge::Start); break;  // v1.1.0
        case net::Cue::ScavengeHalf: player_.scavenge(deck_, music::Scavenge::Half); break;
        case net::Cue::ScavengeEnd: player_.scavenge(deck_, music::Scavenge::End); break;
        case net::Cue::ScavengeOvertime: player_.scavenge(deck_, music::Scavenge::Overtime); break;
        case net::Cue::ScavengeOvertimeEnd: player_.scavenge(deck_, music::Scavenge::OvertimeEnd); break;
        case net::Cue::ScavengeLevel: player_.scavenge(deck_, music::Scavenge::Level, static_cast<int>(m.piece)); break;
        case net::Cue::State:
        case net::Cue::MegaMob:
        case net::Cue::kCount: break;
    }
}

void GameMusic::map_piece(const ent::SoundCommand& c) {
    if (!playing_ || was_[0].dead) return;
    if (c.kind == ent::SoundCommand::Play) deck_.play(c.name.c_str(), c.pos);
    else deck_.stop(c.name.c_str(), -1.f);
}

music::Fate GameMusic::fate_of(const InfectedCrowd& crowd, int who, const player::Player& p) {
    music::Fate f;
    f.here = true;
    f.dead = p.life == player::Life::Dead;
    f.down = p.life == player::Life::Incapacitated;
    f.hanging = p.hang.on;
    f.falling = p.life == player::Life::Alive && p.hang.falling && !p.mv.on_ground;
    f.grip = p.tune.incap_health > 0 ? p.incap_health / p.tune.incap_health : 1.f;
    f.fading = f.down && p.incap_health < p.tune.incap_decay_rate * 10.f;
    memcpy(f.pos, p.mv.pos, sizeof f.pos);
    InfectedCrowd::PinInfo pin;
    if (crowd.pin_of(who, &pin)) {
        using F = music::Fate;
        using P = infected::Pin;
        f.held = pin.pin == P::Tongue ? F::Dragged : pin.pin == P::Choke ? F::Choked : pin.pin == P::Pounce ? F::Pounced : pin.pin == P::Ride ? F::Ridden
               : pin.pin == P::Carry || (pin.pin == P::Slam && pin.carried) ? F::Carried : pin.pin == P::Pound ? F::Pummeled : F::Free;
    }
    f.biled = crowd.bile_left(who) > 0;
    f.burned = crowd.in_acid(who);
    return f;
}

bool GameMusic::noticed(void* self, int k) {
    GameMusic& m = *static_cast<GameMusic*>(self);
    const Frame& f = *m.frame_;
    const float* at = m.commons_[k].pos;
    const float eye[3] = {at[0], at[1], at[2] + 64.f};
    if (!music::ahead(f.eye, f.look, eye)) return false;
    const int seen = f.spawning && f.nav ? f.spawning->in_sight(m.area_, f.nav->find_area(at)) : -1;
    if (seen >= 0) return seen > 0;
    if (!f.world) return true;  // [Ours] without the map's list: a line between their eyes
    return f.world->clear(f.eye, eye, vmapfmt::CONTENTS_SOLID);
}

// The way to infected `i` along the mesh, huge when there is none or it is too far to be heard.
float GameMusic::walk_to(const Frame& f, int i) {
    const infected::Agent& a = f.crowd->agent(i);
    const float* me = f.team[0].pos;
    const float d[3] = {a.pos[0] - me[0], a.pos[1] - me[1], a.pos[2] - me[2]};
    if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] >= 1800.f * 1800.f) return 1e9f;
    Way& w = way_[i];
    const float since = static_cast<float>(f.now - looked_at_);
    if (w.uid == f.crowd->uid(i) && (w.in -= since) > 0.f) return w.length;
    w.uid = f.crowd->uid(i);
    w.in = 0.5f;
    w.length = 1e9f;
    static navm::Path p;
    if (!f.nav || !f.nav->find_path(me, a.pos, 18.f, 16.f, &p, 72.f)) return w.length;
    float len = 0, at[3] = {me[0], me[1], me[2]};
    for (int k = 0; k <= p.count; ++k) {
        const float* q = k < p.count ? p.pts[k] : a.pos;
        len += sqrtf((q[0] - at[0]) * (q[0] - at[0]) + (q[1] - at[1]) * (q[1] - at[1]) + (q[2] - at[2]) * (q[2] - at[2]));
        memcpy(at, q, sizeof at);
    }
    return w.length = len;
}

void GameMusic::look_round(const Frame& f) {
    const InfectedCrowd& c = *f.crowd;
    const float* me = f.team[0].pos;
    w_ = music::World();
    int order[kMaxAgents];
    float far[kMaxAgents];
    int n = 0;
    const bool bride = strstr(c.special_model(special::Class::Witch), "bride") != nullptr;
    for (int i = 0; i < c.count(); ++i) {
        const infected::Agent& a = c.agent(i);
        if (!infected::alive(&a)) continue;
        const float d[3] = {a.pos[0] - me[0], a.pos[1] - me[1], a.pos[2] - me[2]};
        const float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const infected::Mood mood = c.mood(i);
        if (a.cls == special::Class::None) {
            far[i] = dist;
            order[n++] = i;
        } else if (a.cls == special::Class::Tank) {
            ++w_.tanks;
        } else if (a.cls == special::Class::Witch) {
            if (w_.witch_count >= 8) continue;
            music::Witch& x = witches_[w_.witch_count++];
            using M = infected::Mood;
            x = music::Witch();
            x.attacking = mood == M::Enraged;
            x.burning = a.burning;
            x.bride = bride;
            x.patience = mood == M::Alert ? 0.9f : mood == M::Uneasy ? 0.6f : mood == M::Angry ? 0.4f : mood == M::Furious ? 0.1f : 2.f;
            x.walk = walk_to(f, i);
            memcpy(x.pos, a.pos, sizeof x.pos);
        } else {
            static_assert(static_cast<int>(special::Class::Charger) == static_cast<int>(music::Special::Charger), "the classes' numbers");
            music::Near& s = specials_[w_.special_count++];
            s.kind = static_cast<music::Special>(a.cls);
            s.distance = dist;
            memcpy(s.pos, a.pos, sizeof s.pos);
        }
    }
    std::sort(order, order + n, [&](int a, int b) { return far[a] < far[b]; });
    for (int k = 0; k < n; ++k) {
        const int i = order[k];
        const infected::Mood mood = c.mood(i);
        music::Common& m = commons_[k];
        m.distance = far[i];
        m.intense = mood == infected::Mood::Enraged || mood == infected::Mood::Punching;
        m.calm = mood == infected::Mood::Calm || mood == infected::Mood::Resting;
        m.sees = c.sees(i);
        memcpy(m.pos, c.agent(i).pos, sizeof m.pos);
        common_uid_[k] = c.uid(i);
    }
    w_.now = f.now;
    w_.health = floorf(f.health);
    w_.alive = !f.team[0].dead;
    w_.down = f.team[0].down;
    w_.left_start = left_;
    w_.finale = state_.finale;
    w_.resting = state_.resting;
    w_.survival = map_.survival;
    w_.scavenge = map_.scavenge;
    w_.versus = map_.versus;
    w_.day = c.witches_wander();
    w_.boss_music = !state_.finale;  // [Bin] 0x1025d740: a map's script may say (ShouldPlayBossMusic); none does
    w_.commons = commons_;
    w_.common_count = w_.living = n;
    w_.specials = specials_;
    w_.witches = witches_;
    w_.mob_spawn = state_.spawn;
    w_.mob_stop = state_.stop;
    w_.scan_stop = state_.scan;
    w_.noticed = &GameMusic::noticed;
    w_.ctx = this;
}

// [Bin] 0x104243bd: a Witch who walks about by day, with nobody too close, is heard again and again: every 3 s
// with somebody 300 units away, every 20 s at 1414 units, and never two of them within a quarter of a second.
void GameMusic::wandering(const Frame& f) {
    if (!f.crowd->witches_wander()) return;
    auto rnd = [&] {
        rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
        return static_cast<float>(rng_ >> 8) / 16777216.f;
    };
    for (int i = 0; i < f.crowd->count(); ++i) {
        const infected::Agent& a = f.crowd->agent(i);
        if (a.cls != special::Class::Witch || !infected::alive(&a) || f.crowd->mood(i) != infected::Mood::Calm) continue;
        float near = 1e8f;
        for (int s = 0; s < f.team_n; ++s) {
            if (!f.team[s].here || f.team[s].dead) continue;
            const float d[3] = {f.team[s].pos[0] - a.pos[0], f.team[s].pos[1] - a.pos[1], f.team[s].pos[2] + 36.f - a.pos[2]};
            near = std::min(near, d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }
        Told* t = nullptr;
        for (Told& o : told_)
            if (o.uid == f.crowd->uid(i)) t = &o;
        if (!t) {
            for (Told& o : told_)
                if (!t || o.at < t->at) t = &o;
            *t = {f.crowd->uid(i), f.now};  // the time runs from when she begins to walk
        }
        const float every = 3.f + (near - 90000.f) * 17.f / (2000000.f - 90000.f);
        if (f.now - t->at <= every || f.now < tell_at_) continue;
        t->at = f.now;
        tell_at_ = f.now + 0.25f + 0.75f * rnd();
        if (!f.team[0].dead) player_.wandering_witch(deck_, a.pos);
    }
}

void GameMusic::update(const Frame& f) {
    raging_[0] = raging_[1] = raging_[2] = 0;
    if (!playing_ || !f.crowd || f.team_n < 1) return;
    frame_ = &f;
    deck_.update(f.now);
    if (f.nav)
        if (const int a = f.nav->find_area(f.team[0].pos); a >= 0) area_ = a;
    for (int s = 0; s < f.team_n && s < InfectedCrowd::kSurvivors; ++s) {
        music::befall(deck_, player_, was_[s], f.team[s], s == 0);
        was_[s] = f.team[s];
    }
    player_.adrenaline(f.adrenaline);
    if (f.now >= looked_at_ + 0.1 || f.now < looked_at_) {  // [Bin] music_dynamic_update_interval
        look_round(f);
        looked_at_ = f.now;
        // [Bin] 0x102fc5d0: out of the saferoom, once: the first step onto an area that is none of one.
        if (!left_ && !map_.survival && area_ >= 0 && !(f.nav->spawn_attr(area_) & navm::kNavCheckpoint) && !f.team[0].dead) {
            left_ = w_.left_start = true;
            player_.leave(deck_, map_.first_chapter, w_);
        }
        wandering(f);
        if (player_.think(deck_, w_)) {
            int k[3];
            const int n = player_.raging(k);
            for (int j = 0; j < n; ++j) raging_[j] = common_uid_[k[j]];
        }
    }
    const music::Levels l = player_.levels();
    sounds_->set_layer("mobBeatingLayer", l.beating);
    sounds_->set_layer("mobRulesLayer", l.rules);
    sounds_->set_layer("witchRageLayer", l.witch);
    sounds_->set_layer("zombatMusicLayer", l.zombat);
    sounds_->set_layer("zombatMusic2Layer", l.zombat2);
    sounds_->set_layer("zombatMusic3Layer", l.zombat3);
    sounds_->set_layer("adrenalineLayer", l.adrenaline);
    for (const std::string& s : deck_.take_started())
        if (strncasecmp(s.c_str(), "Event.Zombat", 12) != 0 || s.find("Intro") != std::string::npos) LOGI("music: %s", s.c_str());  // (a horde's go on and on)
    frame_ = nullptr;
}

bool GameMusic::raging(uint32_t uid) const { return uid && (uid == raging_[0] || uid == raging_[1] || uid == raging_[2]); }

}  // namespace demo

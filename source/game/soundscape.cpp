// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 26: see soundscape.h.
#include "soundscape.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace snd {

namespace {

// "a,b" or "a": a range.
void range(const std::string& v, float def, float out[2]) {
    out[0] = out[1] = def;
    if (v.empty()) return;
    const char* c = strchr(v.c_str(), ',');
    out[0] = static_cast<float>(atof(v.c_str()));
    out[1] = c ? static_cast<float>(atof(c + 1)) : out[0];
}

const std::string* get(const kvt::Node& n, const char* k) {
    for (const kvt::Node& c : n.kids)
        if (!c.block && strcasecmp(c.key.c_str(), k) == 0) return &c.value;
    return nullptr;
}

// [SDK] soundlevel names (SNDLVL_NORM, SNDLVL_70dB, ...) or a number.
float level(const std::string* v, float def) {
    if (!v || v->empty()) return def;
    const char* s = v->c_str();
    if (strncasecmp(s, "SNDLVL_", 7) == 0) {
        s += 7;
        if (strcasecmp(s, "NONE") == 0) return 0;
        if (strcasecmp(s, "NORM") == 0) return 75;
        if (strcasecmp(s, "IDLE") == 0) return 60;
        if (strcasecmp(s, "STATIC") == 0) return 66;
        if (strcasecmp(s, "TALKING") == 0) return 80;
        if (strcasecmp(s, "GUNFIRE") == 0) return 140;
        return static_cast<float>(atof(s));  // "70dB"
    }
    return static_cast<float>(atof(s));
}

// The wave path without its prefix characters (the bank's name for a bare wave).
std::string bare(const std::string& w) {
    size_t i = 0;
    while (i < w.size() && strchr(")^*#@<>!?&~`+%(", w[i])) ++i;
    return w.substr(i);
}

// [Bin client.dll] a sound's level from its keys in file order, the last one counting:
// "soundlevel", or "attenuation" a as the whole dB 50 + 20 / a (0: everywhere).
float sound_level(const kvt::Node& r, float def) {
    float lv = def;
    for (const kvt::Node& c : r.kids) {
        if (c.block) continue;
        if (strcasecmp(c.key.c_str(), "soundlevel") == 0) {
            lv = level(&c.value, def);
        } else if (strcasecmp(c.key.c_str(), "attenuation") == 0) {
            const float a = static_cast<float>(atof(c.value.c_str()));
            lv = a != 0.f ? static_cast<float>(static_cast<int>(50.f + 20.f / a)) : 0.f;
        }
    }
    return lv;
}

}  // namespace

bool Soundscapes::load(const char* text, size_t size) {
    defs_.clear();
    kvt::KvLexer lx(text, text + size);
    kvt::parse_block(lx, defs_, 0);
    return !defs_.empty();
}

void Soundscapes::set_emitters(std::vector<Emitter> e) {
    emitters_ = std::move(e);
    current_emitter_ = -1;
    check_in_ = 0;
}

const kvt::Node* Soundscapes::find(const std::string& name) const {
    for (const kvt::Node& d : defs_)
        if (d.block && strcasecmp(d.key.c_str(), name.c_str()) == 0) return &d;
    return nullptr;
}

float Soundscapes::rnd() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return static_cast<float>(rng_ >> 8) * (1.f / 16777216.f);
}

void Soundscapes::collect(const kvt::Node& def, float vol, const Emitter& em, PosRule pr, int depth, float fade) {
    for (const kvt::Node& r : def.kids) {
        if (!r.block) continue;
        if (strcasecmp(r.key.c_str(), "playsoundscape") == 0) {
            const std::string* n = get(r, "name");
            const kvt::Node* sub = n ? find(*n) : nullptr;
            float v[2];
            range(get(r, "volume") ? *get(r, "volume") : std::string(), 1.f, v);
            PosRule in = pr;
            if (const std::string* p = get(r, "position")) in.base = pr.base + atoi(p->c_str());
            if (const std::string* p = get(r, "positionoverride")) {
                if (pr.over < 0) in.over = in.ambient = pr.base + atoi(p->c_str());
            } else if (const std::string* p = get(r, "ambientpositionoverride")) {
                if (pr.ambient < 0) in.ambient = pr.base + atoi(p->c_str());
            }
            if (sub && depth < 8) collect(*sub, vol * v[0], em, in, depth + 1, fade);
            continue;
        }
        const std::string* pv = get(r, "position");
        int position = -2;  // -2: none (everywhere), -1: random
        if (pv) position = strcasecmp(pv->c_str(), "random") == 0 ? -1 : pr.base + atoi(pv->c_str());
        if (position >= 0 && pr.over >= 0) position = pr.over;
        if (position == -2 && pr.ambient >= 0) position = pr.ambient;
        if (strcasecmp(r.key.c_str(), "playlooping") == 0) {
            const std::string* w = get(r, "wave");
            if (!w) continue;
            Loop l;
            l.wave = bare(*w);
            float v[2], p[2];
            range(get(r, "volume") ? *get(r, "volume") : std::string(), 1.f, v);
            range(get(r, "pitch") ? *get(r, "pitch") : std::string(), 100.f, p);
            l.pitch = p[0];
            l.level = sound_level(r, 75.f);
            if (const std::string* o = get(r, "origin")) {
                l.placed = sscanf(o->c_str(), "%f , %f , %f", &l.pos[0], &l.pos[1], &l.pos[2]) == 3;
            } else if (position >= 0 && position < 8 && em.has_position[position]) {
                l.placed = true;
                memcpy(l.pos, em.positions[position], sizeof l.pos);
            }
            if (!l.placed) l.level = 0;
            l.target = vol * v[0];
            // The same loop already playing keeps going at the new volume.
            bool found = false;
            for (Loop& o : loops_)
                if (!o.keep && o.wave == l.wave && o.placed == l.placed && (!l.placed || memcmp(o.pos, l.pos, sizeof l.pos) == 0)) {
                    o.keep = true;
                    o.target = l.target;
                    o.rate = fabsf(o.target - o.volume) / fade;
                    found = true;
                    break;
                }
            if (!found) {
                l.keep = true;
                l.rate = l.target / fade;
                loops_.push_back(l);
            }
        } else if (strcasecmp(r.key.c_str(), "playrandom") == 0) {
            Random rd;
            for (const kvt::Node& c : r.kids) {
                if (!c.block && strcasecmp(c.key.c_str(), "wave") == 0) rd.waves.push_back(bare(c.value));
                if (c.block && strcasecmp(c.key.c_str(), "rndwave") == 0)
                    for (const kvt::Node& w : c.kids)  // [SDK] every value in it, whatever its key (two waves in a line: the second)
                        if (!w.block && !w.value.empty()) rd.waves.push_back(bare(w.value));
            }
            if (rd.waves.empty()) continue;
            range(get(r, "time") ? *get(r, "time") : std::string(), 5.f, rd.time);
            range(get(r, "volume") ? *get(r, "volume") : std::string(), 1.f, rd.volume);
            range(get(r, "pitch") ? *get(r, "pitch") : std::string(), 100.f, rd.pitch);
            rd.volume[0] *= vol;
            rd.volume[1] *= vol;
            rd.level = sound_level(r, 75.f);
            rd.position = position >= 0 && !(position < 8 && em.has_position[position]) ? -2 : position;
            randoms_.push_back(rd);
            Random& b = randoms_.back();
            b.next = now_ + b.time[0] + (b.time[1] - b.time[0]) * rnd();
        }
    }
}

void Soundscapes::start(const Emitter& em, Sounds& s) {
    const kvt::Node* def = find(em.soundscape);
    float fade = 3.f;
    if (def)
        if (const std::string* f = get(*def, "fadetime")) fade = static_cast<float>(atof(f->c_str()));
    if (fade < 0.05f) fade = 0.05f;
    for (Loop& l : loops_) l.keep = false;
    randoms_.clear();
    if (def) collect(*def, 1.f, em, PosRule(), 0, fade);
    for (Loop& l : loops_)
        if (!l.keep) {
            l.target = 0;
            l.rate = l.volume / fade;
        }
    // New loops start silent and fade in.
    for (Loop& l : loops_)
        if (!l.id && l.keep) {
            PlayParams p;
            p.pos = l.placed ? l.pos : nullptr;
            p.soundlevel = l.level;
            p.pitch = l.pitch;
            p.volume = 0;
            l.id = s.play(l.wave.c_str(), p);
        }
    current_ = em.soundscape;
}

void Soundscapes::update(float dt, Sounds& s, const float listener[3], const std::function<bool(const float*, const float*)>& visible) {
    now_ += dt;
    memcpy(lpos_, listener, sizeof lpos_);
    if ((check_in_ -= dt) <= 0.f && !emitters_.empty()) {
        check_in_ = 0.25f;
        int best = -1;
        float best_d = 1e30f;
        for (size_t i = 0; i < emitters_.size(); ++i) {
            const Emitter& e = emitters_[i];
            const float d[3] = {e.pos[0] - listener[0], e.pos[1] - listener[1], e.pos[2] - listener[2]};
            const float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (e.radius >= 0 && dist > e.radius) continue;
            if (dist >= best_d || !visible(e.pos, listener)) continue;
            best = static_cast<int>(i);
            best_d = dist;
        }
        if (best >= 0 && best != current_emitter_) {
            const bool same = current_emitter_ >= 0 && strcasecmp(emitters_[best].soundscape.c_str(), current_.c_str()) == 0;
            current_emitter_ = best;
            if (!same) start(emitters_[best], s);
        }
    }
    // Fades.
    for (size_t i = 0; i < loops_.size();) {
        Loop& l = loops_[i];
        if (l.volume != l.target) {
            const float step = l.rate * dt;
            l.volume = l.volume < l.target ? fminf(l.target, l.volume + step) : fmaxf(l.target, l.volume - step);
            if (l.id) s.set_volume(l.id, l.volume);
        }
        if (!l.keep && l.volume <= 0.f) {
            if (l.id) s.stop(l.id);
            loops_.erase(loops_.begin() + static_cast<long>(i));
            continue;
        }
        ++i;
    }
    // Random one-shots.
    for (Random& r : randoms_) {
        if (now_ < r.next) continue;
        r.next = now_ + r.time[0] + (r.time[1] - r.time[0]) * rnd();
        size_t k = static_cast<size_t>(rnd() * static_cast<float>(r.waves.size()));
        if (k >= r.waves.size()) k = r.waves.size() - 1;
        PlayParams p;
        float pos[3];
        p.volume = r.volume[0] + (r.volume[1] - r.volume[0]) * rnd();
        p.pitch = r.pitch[0] + (r.pitch[1] - r.pitch[0]) * rnd();
        if (r.position == -1) {
            const float a = rnd() * 6.2831853f;
            pos[0] = listener[0] + cosf(a) * 100.f;
            pos[1] = listener[1] + sinf(a) * 100.f;
            pos[2] = listener[2];
            p.pos = pos;
            p.soundlevel = 0;  // panned, not attenuated
        } else if (r.position >= 0) {
            const Emitter& em = emitters_[static_cast<size_t>(current_emitter_)];
            memcpy(pos, em.positions[r.position], sizeof pos);
            p.pos = pos;
            p.soundlevel = r.level;
        } else {
            p.soundlevel = 0;
        }
        s.play(r.waves[k].c_str(), p);
    }
}

void Soundscapes::stop(Sounds& s) {
    for (Loop& l : loops_)
        if (l.id) s.stop(l.id);
    loops_.clear();
    randoms_.clear();
    current_.clear();
    current_emitter_ = -1;
}

}  // namespace snd

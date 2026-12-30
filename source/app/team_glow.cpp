// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "team_glow.h"

#include <initializer_list>
#include <math.h>
#include <string.h>

namespace demo {

namespace {

constexpr float kFullBody = 250.f;  // [Ours] nearer than that the whole model gives the outline, else its shell

bool lit(const float rgb[3]) { return rgb[0] + rgb[1] + rgb[2] > 1.f / 255.f; }

float distance(const float a[3], const float b[3]) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

}  // namespace

void TeamGlow::rest() {
    for (sglow::Glow& g : team_) g.clear();
    for (sglow::Glow& g : guest_) g.clear();
    memset(team_rgb_, 0, sizeof team_rgb_);
    memset(guest_rgb_, 0, sizeof guest_rgb_);
    specials_ = shown_ = 0;
}

void TeamGlow::reset() {
    rest();
    for (int k = 0; k < kTeam; ++k) team_on_[k] = guest_on_[k] = true;
}

int TeamGlow::holder(const InfectedCrowd& c, int who, const music::Fate& f) {
    InfectedCrowd::PinInfo pin;
    if (c.pin_of(who, &pin)) return sglow::shows_itself(pin.pin) ? pin.agent : -1;
    using F = music::Fate;
    const special::Class cls = f.held == F::Pounced ? special::Class::Hunter : f.held == F::Ridden ? special::Class::Jockey
                             : f.held == F::Carried || f.held == F::Pummeled ? special::Class::Charger : special::Class::None;
    if (cls == special::Class::None) return -1;
    int best = -1;
    float near = 200.f;
    for (int i = 0; i < c.count(); ++i) {
        const infected::Agent& a = c.agent(i);
        if (a.cls != cls || !infected::alive(&a)) continue;
        const float d = distance(a.pos, f.pos);
        if (d < near) near = d, best = i;
    }
    return best;
}

void TeamGlow::update(const Frame& f) {
    const auto free = [&](const float to[3]) { return f.world->clear(f.by.eye, to, sglow::kSightMask); };
    const auto mate = [](const player::Player& p) {
        sglow::Mate m;
        m.down = p.life == player::Life::Incapacitated;
        m.hanging = p.hang.on;
        m.eye[0] = p.mv.pos[0], m.eye[1] = p.mv.pos[1];
        m.eye[2] = p.mv.pos[2] + player::eye_height(p);
        return m;
    };
    const auto one = [&](sglow::Glow& g, const sglow::Mate& m, float rgb[3]) {
        g.update(f.by, m, m.waits || f.by.down || free(m.eye), f.dt);
        g.color(m, rgb);
    };
    shown_ = 0;
    specials_ = 0;
    for (int k = 0; k < kTeam; ++k) {
        float* rgb = team_rgb_[k];
        SurvivorBots::Drawn d;
        // The dead only where they wait to be freed; never the body.
        float place[3];
        const player::Player* p = k >= f.team ? nullptr : k == 0 ? f.self : &f.bots->body(k - 1);
        const bool dead = p && p->life == player::Life::Dead, waits = dead && f.bots->waits(k - 1, place);
        if (!p || k == f.whose || !team_on_[k] || (dead ? !waits : !f.bots->drawn(k - 1, &d))) {
            team_[k].clear();
            rgb[0] = rgb[1] = rgb[2] = 0;
        } else {
            sglow::Mate m = mate(*p);
            m.waits = waits;
            if (waits) memcpy(m.eye, place, sizeof m.eye);
            using F = music::Fate;
            m.held = f.fate[k].held != F::Free && f.fate[k].held != F::Carried;
            m.biled = f.fate[k].biled;
            one(team_[k], m, rgb);
            shown_ += lit(rgb);
        }
        // Whoever has hold of a teammate shows itself.
        if (k < f.team && k != f.whose && f.fate[k].held != music::Fate::Free) {
            const int i = holder(*f.crowd, k - 1, f.fate[k]);
            if (i >= 0 && specials_ < 8) {
                special_[specials_].agent = i;
                memcpy(special_[specials_++].rgb, sglow::kAbility, sizeof sglow::kAbility);
            }
        }
    }
    for (int k = 0; k < kGuests; ++k) {
        SurvivorBots::Drawn d;
        if (!f.guests || k >= f.guests->count() || !guest_on_[k] || f.guests->body(k).life == player::Life::Dead || !f.guests->drawn(k, &d)) {
            guest_[k].clear();
            guest_rgb_[k][0] = guest_rgb_[k][1] = guest_rgb_[k][2] = 0;
        } else {
            one(guest_[k], mate(f.guests->body(k)), guest_rgb_[k]);
            shown_ += lit(guest_rgb_[k]);
        }
    }
    // [Bin] covered in bile: a special infected is seen by it wherever it stands.
    for (int i = 0; i < f.crowd->count() && specials_ < 8; ++i) {
        if (f.crowd->agent(i).cls == special::Class::None || !infected::alive(&f.crowd->agent(i)) || !f.crowd->in_bile(i)) continue;
        bool there = false;
        for (int k = 0; k < specials_; ++k) there = there || special_[k].agent == i;
        if (there) continue;
        special_[specials_].agent = i;
        memcpy(special_[specials_++].rgb, sglow::kInfectedBile, sizeof sglow::kInfectedBile);
    }
    int through[8];
    for (int k = 0; k < specials_; ++k) through[k] = special_[k].agent;
    f.crowd->show_through(through, specials_);  // they are posed though nothing of them can be seen
    shown_ += specials_;
}

void TeamGlow::draw(const rmath::Mat4& vp, const Frame& f, render::CharacterDrawStats* stats) {
    if (!shown_ || !renderer_.ready()) return;
    const float no_fog[3] = {0, 0, 0};
    bool begun = false;
    // All of them marked, then the rings: none runs across another's body.
    for (const bool rings : {false, true}) {
        const auto one = [&](const render::CharacterModel* m, const float* skin, const float rgb[3], bool coarse) {
            if (!m || !skin) return;
            if (!begun) {
                renderer_.begin(vp, no_fog, no_fog);
                renderer_.outline_begin();
                begun = true;
            }
            if (rings) renderer_.outline_ring(*m, skin, rgb, coarse, stats);
            else renderer_.outline_mark(*m, skin, coarse, stats);
        };
        const auto survivor = [&](const SurvivorBots& of, int i, const float* feet, const float rgb[3]) {
            float place[3];
            const bool waits = of.waits(i, place);
            if (waits) feet = place;
            const float c[3] = {feet[0], feet[1], feet[2] + 36.f};
            SurvivorBots::Drawn d;
            if (!lit(rgb) || !rmath::sphere_in_view(vp, c, 64.f) || !(waits ? of.drawn_waiting(i, &d) : of.drawn(i, &d))) return;
            one(d.body, d.skin, rgb, distance(c, f.by.view) > kFullBody);
            one(d.gun, d.gun_skin, rgb, false);
        };
        for (int k = 0; k < f.team && k < kTeam; ++k) survivor(*f.bots, k - 1, k == 0 ? f.self->mv.pos : f.bots->body(k - 1).mv.pos, team_rgb_[k]);
        for (int k = 0; f.guests && k < kGuests && k < f.guests->count(); ++k) survivor(*f.guests, k, f.guests->body(k).mv.pos, guest_rgb_[k]);
        for (int k = 0; k < specials_; ++k) {
            const float* skin = nullptr;
            const render::CharacterModel* m = f.crowd->posed_body(special_[k].agent, &skin);
            one(m, skin, special_[k].rgb, false);
        }
    }
    if (begun) {
        renderer_.outline_end();
        renderer_.end();
    }
}

}  // namespace demo

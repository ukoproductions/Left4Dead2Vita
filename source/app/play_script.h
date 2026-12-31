// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.65.0 a round played by a script (bench.txt "play <map> <seconds> ..."): the player walks the
// map's own route to its end, standing still now and then, so that the bots, the director and the
// frame rate can be watched in real play and compared between builds. [Ours] diagnostic; nothing
// of it runs without bench.txt.
#pragma once

#include <math.h>
#include <string.h>

#include <psp2/ctrl.h>

#include "bench.h"
#include "controls.h"
#include "../platform/input.h"
#include "../game/navmesh.h"
#include "../game/player.h"

namespace demo {

// A button by its name in bench.txt; 0: none is called that.
inline uint32_t button_named(const char* name) {
    static const struct { const char* name; uint32_t bit; } kButtons[] = {
        {"up", SCE_CTRL_UP}, {"down", SCE_CTRL_DOWN}, {"left", SCE_CTRL_LEFT}, {"right", SCE_CTRL_RIGHT}, {"cross", SCE_CTRL_CROSS}, {"circle", SCE_CTRL_CIRCLE},
        {"square", SCE_CTRL_SQUARE}, {"triangle", SCE_CTRL_TRIANGLE}, {"l", SCE_CTRL_LTRIGGER}, {"r", SCE_CTRL_RTRIGGER}, {"start", SCE_CTRL_START}, {"select", SCE_CTRL_SELECT},
        {"lb", btn::kCrouch}, {"rb", btn::kTurnAround}, {"ls", btn::kSpeak}, {"rs", btn::kZoom}};
    for (const auto& b : kButtons)
        if (!strcmp(name, b.name)) return b.bit;
    return 0;
}

// v0.67.0 bench.txt "keys": the pad by the clock, for the menus and for games of more than one Vita.
class KeyScript {
public:
    explicit KeyScript(const bench::Script& s) : s_(s) {}
    bool on() const { return s_.key_count > 0; }
    bool over() const {
        const bench::Key& last = s_.keys[s_.key_count - 1];
        return t_ > last.at + last.seconds + 1.f;
    }
    float time() const { return t_; }
    // This frame's controls; *shot: a picture is wanted.
    plat::InputState drive(float dt, bool* shot) {
        const float was = t_;
        t_ += dt;
        plat::InputState in;
        *shot = false;
        for (int i = 0; i < s_.key_count; ++i) {
            const bench::Key& k = s_.keys[i];
            if (t_ < k.at || was >= k.at + k.seconds) continue;
            const bool first = was < k.at;
            const uint32_t bit = button_named(k.what);
            in.held |= bit;
            if (first) in.pressed |= bit;
            if (!strcmp(k.what, "fwd")) in.ly = -1.f;
            if (!strcmp(k.what, "back")) in.ly = 1.f;
            if (!strcmp(k.what, "stepl")) in.lx = -1.f;
            if (!strcmp(k.what, "stepr")) in.lx = 1.f;
            if (!strcmp(k.what, "turnl")) in.rx = -0.6f;
            if (!strcmp(k.what, "turnr")) in.rx = 0.6f;
            if (!strcmp(k.what, "lookup")) in.ry = -0.5f;
            if (!strcmp(k.what, "lookdown")) in.ry = 0.5f;
            if (!strcmp(k.what, "shot") && first) *shot = true;
            if (first && k.put[0]) {
                put_ = bench::Play::Put();
                put_.what = k.put[0];
                if (k.put[1] == ':') snprintf(put_.name, sizeof put_.name, "%s", k.put + 2);
                has_put_ = true;
            }
            if (first) say(k.what);
        }
        return in;
    }
    // v1.0.6 what "put=" asks for now; once.
    const bench::Play::Put* put_due() {
        const bool had = has_put_;
        has_put_ = false;
        return had ? &put_ : nullptr;
    }
    // One of the words below.
    void say(const char* word) {
        static const char* const kLosses[] = {"die", "lose", "people", "bodies", "specials", "mob", "mates", "sides"};
        if (!strcmp(word, "chapter")) chapter_ = true;
        if (!strcmp(word, "aim")) aim_ = 8.f;
        if (!strcmp(word, "board")) board = 4.f;
        if (!strcmp(word, "ghosts")) ghosts = 20.f;
        if (!strcmp(word, "heal")) heal = !heal;
        for (int k = 0; k < 8; ++k)
            if (!strcmp(word, kLosses[k])) lose_ = k + 1;
        static const char* const kClasses[] = {"smoker", "boomer", "hunter", "spitter", "jockey", "charger", "tank"};
        for (int k = 0; k < 7; ++k)
            if (!strcmp(word, kClasses[k])) hatch_ = k + 1;
    }
    // "chapter": the chapter is to be over now; once. Only the test program asks (L4D2VITA_ONLINE_TEST).
    // v1.0.0 "lose" (2): the whole team is to be dead now; v1.0.1 "die" (1): this player, "people" (3):
    // everybody but the bots, on the host. v1.0.3 on the host too: "bodies" (4) four dead infected before the
    // player, "specials" (5) one of each, "mob" (6) four infected alive; v1.0.4 "mates" (7):
    // whoever joined is dead. v1.1.0 "sides" (8): this player changes the team, and the round starts again. Once, and only in a test build.
    int take_loss() {
        const int l = lose_;
        lose_ = 0;
        return l;
    }
    // v1.1.0 "hunter", "tank", ...: this player's ghost comes to life as one, wherever it is; its class (special::Class), 0: not asked.
    int take_hatch() {
        const int h = hatch_;
        hatch_ = 0;
        return h;
    }
    // v1.1.0 "aim": for 8 seconds this player's infected looks at the nearest survivor.
    float board = 0, ghosts = 0;  // v1.1.0 seconds: the score table is up; an infected player sees three ghosts that are not there
    bool heal = false;  // "heal": from now on (or no longer) the bots don't lose any health; only in a test build
    bool aiming(float dt) { return aim_ > 0 && (aim_ -= dt, true); }
    bool take_chapter() {
        const bool c = chapter_;
        chapter_ = false;
        return c;
    }

private:
    const bench::Script& s_;
    float t_ = 0;
    bool chapter_ = false, has_put_ = false;
    int lose_ = 0, hatch_ = 0;
    float aim_ = 0;
    bench::Play::Put put_;
};

class PlayScript {
public:
    void start(const bench::Play& p) {
        run_ = p;
        t_ = 0;
        way_.count = 0;
        next_ = 0;
        repath_ = still_ = 0;
        shot_at_ = p.shots;
        dropped_ = put_ = ran_ = done_ = 0;
        push_ = 0;
        use_ = fire_ = 0;
        press_ = 0;
    }
    // The trigger, again and again, for this long; or held down.
    void hold_fire(float seconds, bool down = false) {
        fire_ = seconds;
        down_ = down;
    }
    // v1.0.1 a button, pressed once.
    void press(const char* name) { press_ = button_named(name); }
    // USE is held down from now on, for this long.
    void hold_use(float seconds) { use_ = seconds; }
    // v0.67.0 the place it is seen from now (bench::Play::Eye); null: the player's own eye.
    const bench::Play::Eye* eye() const {
        const bench::Play::Eye* e = nullptr;
        for (int i = 0; i < run_.eye_count; ++i)
            if (t_ >= run_.eyes[i].at) e = &run_.eyes[i];
        return e;
    }
    void watch(const float pos[3], float yaw, float pitch) {  // v1.0.1 from now on, from there
        bench::Play::Eye& e = run_.eyes[run_.eye_count < 6 ? run_.eye_count++ : 5];
        e = bench::Play::Eye();
        e.at = t_;
        for (int c = 0; c < 3; ++c) e.pos[c] = pos[c];
        e.yaw = yaw, e.pitch = pitch;
    }
    const bench::Play::Do* do_due() {
        return done_ < run_.do_count && t_ >= run_.dos[done_].at ? &run_.dos[done_++] : nullptr;
    }
    // A survivor to put at an edge now (bench::Play::Drop), once each; null: none.
    const bench::Play::Drop* drop_due() {
        if (dropped_ >= run_.drop_count || t_ < run_.drops[dropped_].at) return nullptr;
        const bench::Play::Drop* d = &run_.drops[dropped_++];
        if (d->who == 0) push_ = 1.5f;
        return d;
    }
    // v0.66.0 what to do to the player now (bench::Play::Put), or 0.
    const bench::Play::Put* put_due() {
        if (put_ >= run_.put_count || t_ < run_.puts[put_].at) return nullptr;
        return &run_.puts[put_++];
    }
    bool over() const { return t_ >= run_.seconds; }
    // v1.0.6 it goes on in the next chapter.
    bool changes_chapter() const {
        for (int i = 0; i < run_.put_count; ++i)
            if (run_.puts[i].what == 'q' && !strcmp(run_.puts[i].name, "chapter")) return true;
        return false;
    }
    bool active() const { return run_.map[0] && !over(); }  // v0.67.0
    float time() const { return t_; }
    float shots() const { return run_.shots; }
    // In the part of each round where the player walks (the rest of it: stands and looks at `look`).
    bool walking() const { return fmodf(t_, run_.walk + run_.stand) < run_.walk; }
    // A picture is due (once each time).
    bool shot_due() {
        if (run_.shots <= 0 || t_ < shot_at_) return false;
        shot_at_ += run_.shots;
        return true;
    }

    // This frame's controls, toward `goal` along the nav mesh; turns the player's view.
    plat::InputState drive(float dt, const navm::NavMesh& nav, const float* goal, player::Player& pl, const float* look, bool steers = false) {  // v1.1.0 steers: an infected, though their survivor is dead
        plat::InputState in;
        t_ += dt;
        const float* at = pl.mv.pos;
        const float moved = hypotf(at[0] - was_[0], at[1] - was_[1]);
        memcpy(was_, at, sizeof was_);
        if (pl.life != player::Life::Alive && !steers) {
            push_ = 0;  // it hangs: no more pushing once it is pulled up
            if (pl.life == player::Life::Dead && !steers) return in;
            if (press_) {  // v1.0.1 down on the ground the buttons work
                in.held = in.pressed = press_;
                press_ = 0;
            } else if (fire_ > 0) {
                fire_ -= dt;
                if (down_ || fmodf(fire_ + 1.f, 0.2f) > 0.1f) in.held = SCE_CTRL_RTRIGGER;
            }
            return in;
        }
        if (press_) {
            in.held = in.pressed = press_;
            press_ = 0;
            return in;
        }
        if (use_ > 0) {
            in.held = btn::kUse;
            if (!using_) in.pressed = btn::kUse;
            using_ = true;
            use_ -= dt;
            return in;
        }
        using_ = false;
        if (fire_ > 0) {
            fire_ -= dt;
            const bool pull = down_ || fmodf(fire_ + 1.f, 0.2f) > 0.1f;
            if (pull) in.held = SCE_CTRL_RTRIGGER;
            if (pull && !pulls_) in.pressed = SCE_CTRL_RTRIGGER;
            pulls_ = pull;
            return in;
        }
        if (ran_ < run_.run_count && t_ >= run_.runs[ran_].at) {
            push_ = run_.runs[ran_].seconds;
            pl.yaw = run_.runs[ran_++].yaw;
        }
        if (push_ > 0) {  // straight on, over the edge
            push_ -= dt;
            in.ly = -1.f;
            return in;
        }
        if (!walking() || !goal) {
            if (run_.look_set) pl.pitch = run_.look;
            else if (look) turn(pl, look, dt);
            still_ = 0;
            return in;
        }
        repath_ -= dt;
        if (repath_ <= 0 || next_ >= way_.count) {
            repath_ = 2.f;
            next_ = 0;
            if (!ahead(nav, at) && !nav.find_path(at, goal, 18.f, 16.f, &way_, 48.f, true)) way_.count = 0;
        }
        while (next_ < way_.count && hypotf(way_.pts[next_][0] - at[0], way_.pts[next_][1] - at[1]) < 24.f) ++next_;
        if (next_ >= way_.count) return in;
        const float* to = way_.pts[next_];
        const float eye[3] = {to[0], to[1], at[2] + player::eye_height(pl)};
        turn(pl, eye, dt);
        in.ly = -1.f;
        // Held up: a door to open, something to climb over.
        still_ = moved < 60.f * dt ? still_ + dt : 0.f;
        if (still_ > 0.5f) {
            stuck_ = true;
            in.pressed = in.held = SCE_CTRL_CROSS;
            still_ = 0;
        }
        return in;
    }
    bool looks() const { return run_.look_set; }
    // Runs straight on just now (bench::Play::Run).
    bool running() const { return push_ > 0; }
    // Held up since the last call: there may be a door to open.
    bool take_stuck() {
        const bool was = stuck_;
        stuck_ = false;
        return was;
    }

private:
    // A way to a spot farther along the map's flow (the map's end may be shut off until an event).
    bool ahead(const navm::NavMesh& nav, const float at[3]) {
        const float here = nav.flow(nav.find_area(at));
        if (here <= navm::NavMesh::kNoFlow) return false;
        for (float on : {900.f, 600.f, 400.f, 200.f}) {
            int best = -1;
            float off = 100.f;
            for (uint32_t a = 0; a < nav.area_count(); ++a) {
                const float f = nav.flow(static_cast<int>(a));
                if (f <= navm::NavMesh::kNoFlow || nav.blocked(static_cast<int>(a)) || fabsf(f - here - on) >= off) continue;
                off = fabsf(f - here - on);
                best = static_cast<int>(a);
            }
            if (best < 0) continue;
            const vnavfmt::VnavArea& r = nav.area(best);
            const float to[3] = {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f, nav.height(best, (r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f)};
            if (nav.find_path(at, to, 18.f, 16.f, &way_, 48.f, true)) return true;
        }
        return false;
    }
    static void turn(player::Player& pl, const float at[3], float dt) {
        const float dx = at[0] - pl.mv.pos[0], dy = at[1] - pl.mv.pos[1], dz = at[2] - (pl.mv.pos[2] + player::eye_height(pl));
        const float yaw = atan2f(dy, dx) * 57.29578f, pitch = -atan2f(dz, hypotf(dx, dy)) * 57.29578f;
        const float most = 240.f * dt, d = remainderf(yaw - pl.yaw, 360.f), p = pitch - pl.pitch;
        pl.yaw = remainderf(pl.yaw + fminf(fmaxf(d, -most), most), 360.f);
        pl.pitch += fminf(fmaxf(p, -most), most);
    }
    bench::Play run_;
    navm::Path way_;
    int next_ = 0, dropped_ = 0, put_ = 0, ran_ = 0, done_ = 0;
    float push_ = 0, use_ = 0, fire_ = 0;
    uint32_t press_ = 0;
    bool stuck_ = false, using_ = false, pulls_ = false;
    bool down_ = false;  // held, not pulled again and again
    float t_ = 0, repath_ = 0, still_ = 0, shot_at_ = 0, was_[3] = {0, 0, 0};
};

}  // namespace demo

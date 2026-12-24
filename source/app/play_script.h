// v0.65.0 a round played by a script (bench.txt "play <map> <seconds> ..."): the player walks the
// map's own route to its end, standing still now and then, so that the bots, the director and the
// frame rate can be watched in real play and compared between builds. [Ours] diagnostic; nothing
// of it runs without bench.txt.
#pragma once

#include <math.h>
#include <string.h>

#include <psp2/ctrl.h>

#include "bench.h"
#include "../platform/input.h"
#include "../game/navmesh.h"
#include "../game/player.h"

namespace demo {

class PlayScript {
public:
    void start(const bench::Play& p) {
        run_ = p;
        t_ = 0;
        way_.count = 0;
        next_ = 0;
        repath_ = still_ = 0;
        shot_at_ = p.shots;
        dropped_ = put_ = 0;
        push_ = 0;
        use_ = 0;
    }
    // USE is held down from now on, for this long.
    void hold_use(float seconds) { use_ = seconds; }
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
    float time() const { return t_; }
    // In the part of each round where the player walks (the rest of it: stands and looks at `look`).
    bool walking() const { return fmodf(t_, run_.walk + run_.stand) < run_.walk; }
    // A picture is due (once each time).
    bool shot_due() {
        if (run_.shots <= 0 || t_ < shot_at_) return false;
        shot_at_ += run_.shots;
        return true;
    }

    // This frame's controls, toward `goal` along the nav mesh; turns the player's view.
    plat::InputState drive(float dt, const navm::NavMesh& nav, const float* goal, player::Player& pl, const float* look) {
        plat::InputState in;
        t_ += dt;
        const float* at = pl.mv.pos;
        const float moved = hypotf(at[0] - was_[0], at[1] - was_[1]);
        memcpy(was_, at, sizeof was_);
        if (pl.life != player::Life::Alive) {
            push_ = 0;  // it hangs: no more pushing once it is pulled up
            return in;
        }
        if (use_ > 0) {
            in.held = SCE_CTRL_CIRCLE;
            if (!using_) in.pressed = SCE_CTRL_CIRCLE;
            using_ = true;
            use_ -= dt;
            return in;
        }
        using_ = false;
        if (push_ > 0) {  // straight on, over the edge
            push_ -= dt;
            in.ly = -1.f;
            return in;
        }
        if (!walking() || !goal) {
            if (look) turn(pl, look, dt);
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
    int next_ = 0, dropped_ = 0, put_ = 0;
    float push_ = 0, use_ = 0;
    bool stuck_ = false, using_ = false;
    float t_ = 0, repath_ = 0, still_ = 0, shot_at_ = 0, was_[3] = {0, 0, 0};
};

}  // namespace demo
